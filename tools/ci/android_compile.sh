#!/usr/bin/env bash
# S103 AC1 and AC2 (docs/specs/S103-android-compile-in-editor.md): an Android game with C++ scripts
# built in the editor without Gradle. tools/fixtures/prefab-runtime (C++ scripts) is built with
# --platform android in each package format, by the editor in the Android image, with the tools the
# editor installed from tools/toolchains/android.json into an empty toolchains folder, and with a
# `gradle`/`gradlew` stand-in on PATH that fails and logs. Then:
#   - no stand-in ran, and every build printed method: compile and android_route: repack;
#   - apksigner verify, zipalign -c -P 16 4 and bundletool validate pass;
#   - unzip -l shows the selected ABIs;
#   - the game's library is 16 KB aligned on the 64-bit ABIs;
#   - with an engine library archive (ENGINE_LIBS_DIR, AC2), engine_library: prebuilt and Ninja's
#     log of the native build holds the game's units only; with ENGINE_LIBRARY=local, engine_library: local.
#
#   tools/build.sh linux                                                   # the editor install
#   PLAYER_PLATFORM=android PLAYER_FLAVOURS=release PLAYER_ANDROID_ABIS=<abis> tools/build.sh players
#   [ENGINE_LIBS_DIR=<folder of enginelib archives>] [ENGINE_LIBRARY=local] [ABIS="arm64-v8a x86_64"] \
#       [FORMATS="aab apk-per-abi apk"] [TOOLCHAINS_DIR=<installed tools>] [CACHE_DIR=<editor cache>] tools/ci/android_compile.sh
#
# Results in build/android-compile[-local]/. The x86_64 APK is the emulator check's input (AC3:
# tools/android-emulator-test.sh <apk> --relaunch --forbid E/JasperEngine).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"
ABIS="${ABIS:-x86_64}"
FORMATS="${FORMATS:-aab apk-per-abi apk}"
ENGINE_LIBRARY="${ENGINE_LIBRARY:-auto}"
[[ -d build/players/android-universal-gles3-release ]] || { echo "no android-universal-gles3-release runtime in build/players" >&2; exit 2; }
[[ -x build/linux/editor-install/bin/jasperengine-editor ]] || { echo "no editor install: tools/build.sh linux" >&2; exit 2; }
OUT=build/android-compile
[[ "$ENGINE_LIBRARY" == local ]] && OUT=build/android-compile-local
rm -rf "$OUT"
mkdir -p "$OUT/stubs"
cp -r tools/fixtures/prefab-runtime "$OUT/project"
{
    echo "android:"
    echo "  packageName: com.jasperengine.compiled"
    echo "  architectures:"
    for abi in armeabi-v7a arm64-v8a x86 x86_64; do
        if [[ " $ABIS " == *" $abi "* ]]; then echo "    $abi: true"; else echo "    $abi: false"; fi
    done
} >> "$OUT/project/project.yaml"
for tool in gradle gradlew; do
    printf '#!/bin/sh\necho "S103 AC1: %s was run: $*" >> /src/%s/stubs/ran.log\nexit 99\n' "$tool" "$OUT" > "$OUT/stubs/$tool"
    chmod +x "$OUT/stubs/$tool"
done
TOOLCHAINS="${TOOLCHAINS_DIR:-$OUT/toolchains}"
LIBS_FLAG=""
[[ -n "${ENGINE_LIBS_DIR:-}" ]] && LIBS_FLAG="--engine-libs-dir /src/${ENGINE_LIBS_DIR#/src/}"
EXPECTED_ABIS="$(echo $ABIS | tr ' ' '\n' | sort | paste -sd' ')"

tools/build.sh exec android bash -euo pipefail -c "
    export PATH=/src/$OUT/stubs:\$PATH JASPER_TOOLCHAINS_DIR=/src/$TOOLCHAINS JASPER_PLAYERS_DIR=/src/build/players
    # the shared compile tree and the downloads in the job's folder (CACHE_DIR keeps them between runs)
    export XDG_CACHE_HOME=/src/${CACHE_DIR:-$OUT/cache}
    EDITOR=build/linux/editor-install/bin/jasperengine-editor
    # the managed tools, from android.json into an empty folder (the job accepts the SDK licences, as the image does)
    yes | dbus-run-session -- \$EDITOR toolchains install android > $OUT/toolchains.log 2>&1 \
        || { tail -n 30 $OUT/toolchains.log; echo 'FAIL: toolchains install android'; exit 1; }
    for format in $FORMATS; do
        start=\$(date +%s)
        dbus-run-session -- \$EDITOR build --project $OUT/project --platform android --android-format \$format \
            --engine-library $ENGINE_LIBRARY $LIBS_FLAG --out $OUT/\$format > $OUT/\$format.log 2>&1 \
            || { tail -n 40 $OUT/\$format.log; echo \"FAIL: the \$format build\"; exit 1; }
        echo \"\$format: \$(( \$(date +%s) - start )) s\" | tee -a $OUT/times.txt
        grep -q '^method: compile' $OUT/\$format.log || { echo \"FAIL: \$format was not compiled\"; exit 1; }
        grep -q '^android_route: repack' $OUT/\$format.log || { echo \"FAIL: \$format did not take the fast route\"; exit 1; }
        grep '^engine_library: ' $OUT/\$format.log | tee -a $OUT/engine-library.txt
    done
    if [[ '$ENGINE_LIBRARY' == local ]]; then
        grep -q '^engine_library: local' $OUT/engine-library.txt || { echo 'FAIL: not compiled locally'; exit 1; }
    elif [[ -n '${ENGINE_LIBS_DIR:-}' ]]; then
        if grep -q '^engine_library: local' $OUT/engine-library.txt; then echo 'FAIL: the archive was not linked'; exit 1; fi
    fi
    BT=\$(ls -d \$ANDROID_HOME/build-tools/* | sort -V | tail -n 1)
    READELF=\$(ls -d /src/$TOOLCHAINS/android/sdk/ndk/*/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf 2>/dev/null | head -n 1)
    check_apk() {  # apk, the ABIs it must hold
        \$BT/apksigner verify --verbose \"\$1\" | grep -q 'Verified using v2 scheme (APK Signature Scheme v2): true' \
            || { echo \"FAIL: \$1 is not v2 signed\"; exit 1; }
        \$BT/zipalign -c -P 16 4 \"\$1\" || { echo \"FAIL: \$1 is not aligned (zipalign -c -P 16 4)\"; exit 1; }
        \$BT/aapt2 dump badging \"\$1\" | grep -q \"package: name='com.jasperengine.compiled'\" || { echo \"FAIL: \$1 badging\"; exit 1; }
        abis=\$(unzip -l \"\$1\" | sed -n 's|.* lib/\\([^/]*\\)/.*|\\1|p' | sort -u | paste -sd' ')
        [[ \"\$abis\" == \"\$2\" ]] || { echo \"FAIL: \$1 holds the ABIs '\$abis', not '\$2'\"; exit 1; }
        for abi in \$abis; do
            [[ \$abi == arm64-v8a || \$abi == x86_64 ]] || continue
            tmp=\$(mktemp -d); unzip -q -o \"\$1\" \"lib/\$abi/libjasperengine-android.so\" -d \$tmp
            align=\$(\$READELF -lW \$tmp/lib/\$abi/libjasperengine-android.so | awk '\$1==\"LOAD\" {print \$NF}' | sort -u | paste -sd' ')
            [[ \"\$align\" == 0x4000 ]] || { echo \"FAIL: \$1 lib/\$abi is aligned to '\$align', not 16 KB\"; exit 1; }
            rm -rf \$tmp
        done
        echo \"ok: \$(basename \"\$1\"): v2 signed, aligned, ABIs \$abis, 16 KB pages on the 64-bit ABIs\"
    }
    for format in $FORMATS; do
        case \$format in
            apk) check_apk $OUT/apk/PrefabRuntime.apk '$EXPECTED_ABIS' ;;
            apk-per-abi) for abi in $ABIS; do check_apk $OUT/apk-per-abi/PrefabRuntime-\$abi.apk \$abi; done ;;
            aab)
                JAR=\$(find / -name 'bundletool*.jar' -not -path '/proc/*' 2>/dev/null | head -n 1 || true)
                [[ -n \"\$JAR\" ]] || { echo 'FAIL: no bundletool jar'; exit 1; }
                java -jar \"\$JAR\" validate --bundle=$OUT/aab/PrefabRuntime.aab > $OUT/aab-validate.txt || { cat $OUT/aab-validate.txt; echo 'FAIL: bundletool validate'; exit 1; }
                abis=\$(unzip -l $OUT/aab/PrefabRuntime.aab | sed -n 's|.* base/lib/\\([^/]*\\)/.*|\\1|p' | sort -u | paste -sd' ')
                [[ \"\$abis\" == '$EXPECTED_ABIS' ]] || { echo \"FAIL: the bundle holds the ABIs '\$abis'\"; exit 1; }
                unzip -l $OUT/aab/PrefabRuntime.aab | grep -q 'BUNDLE-METADATA/com.android.tools.build.debugsymbols/' \
                    || { echo 'FAIL: the release bundle has no native debug metadata'; exit 1; }
                echo \"ok: PrefabRuntime.aab: bundletool validate passes, ABIs \$abis, native debug metadata\" ;;
        esac
    done
"
if [[ -s "$OUT/stubs/ran.log" ]]; then
    cat "$OUT/stubs/ran.log"
    echo "FAIL: the build ran Gradle" >&2
    exit 1
fi
# AC2: with the archive, Ninja built the game's units only (no engine or vendored library object)
if [[ -n "${ENGINE_LIBS_DIR:-}" && "$ENGINE_LIBRARY" != local ]]; then
    logs="$(find "$OUT" "${CACHE_DIR:-$OUT/cache}" -path '*build-android-*-prebuilt/.ninja_log' 2>/dev/null | sort -u || true)"
    [[ -n "$logs" ]] || { echo "FAIL: no prebuilt native build's .ninja_log" >&2; exit 1; }
    for log in $logs; do
        objects="$(awk -F'\t' 'NR>1 && $4 ~ /\.o$/ {print $4}' "$log" | sort -u)"
        engine="$(echo "$objects" | grep -E '/(jasperengine|rmlui|joltphysics|lexbor|box2d|lua|soloud)[^/]*\.dir/' || true)"
        echo "$log: $(echo "$objects" | grep -c . || true) objects"
        echo "$objects" > "$OUT/ninja-objects-$(basename "$(dirname "$log")").txt"
        [[ -z "$engine" ]] || { echo "$engine" | head -n 20; echo "FAIL: the prebuilt build compiled engine units" >&2; exit 1; }
    done
fi
echo "PASS: S103 AC1${ENGINE_LIBS_DIR:+, AC2 (prebuilt)}$([[ "$ENGINE_LIBRARY" == local ]] && echo ', AC2 (local)')"
