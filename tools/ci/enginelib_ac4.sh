#!/usr/bin/env bash
# AC4 of docs/specs/S102-prebuilt-engine-library.md: the Linux archive linked with the pinned toolchain alone (R18),
# its negatives, and the toolchain's reproducible build. Run on the host (it starts the images itself), with the
# release editor at build/linux/editor-install and the run's Linux archives:
#   1. in the no-compiler image (`! command -v gcc g++ cc c++`), the editor installs the pinned toolchain into an
#      empty user-data folder (`toolchains install linux`), then builds and runs AC3's game against the archive
#      (tools/ci/enginelib_link.py): the sysroot is complete;
#   2. in the Linux image (which has the system GCC), each R8 toolchain rule broken stops the build with its
#      reason and the install command (R5, D9: a toolchain reason offers the fix rather than compile): the
#      toolchain absent; a toolchain of another revision; and a toolchain archive with one byte changed, which
#      `toolchains install linux --from <file>` refuses with a sha256 error, leaving no directory behind;
#   3. tools/toolchains/build_linux_toolchain.sh run twice gives byte-identical archives, whose sha256 values are
#      tools/toolchains/linux-clang.json's.
#
#   tools/ci/enginelib_ac4.sh <archive dir>
#
# GH_TOKEN for the toolchain release's archive (step 2). Results in build/enginelib-ac4/. Exit 1 on a failure.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"
[[ $# -eq 1 ]] || { sed -n '2,20p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//' >&2; exit 2; }
ARCHIVES="$1"
EDITOR=build/linux/editor-install/bin/jasperengine-editor
DESCRIPTION=tools/toolchains/linux-clang.json
OUT=build/enginelib-ac4
fail() { echo "FAIL: $*" >&2; exit 1; }
[[ -x "$EDITOR" ]] || fail "no editor at $EDITOR"
[[ -f "$DESCRIPTION" ]] || fail "no $DESCRIPTION (R18's description file)"
rm -rf "$OUT" && mkdir -p "$OUT"

# 1. the pinned toolchain alone, in the image with no compiler
tools/build.sh exec runtime bash -c 'for c in gcc g++ cc c++; do if command -v "$c"; then echo "FAIL: $c is in the no-compiler image"; exit 1; fi; done' \
    || fail "the runtime image has a system compiler: AC4 proves nothing there"
echo "ok: the runtime image has no gcc, g++, cc or c++"
tools/build.sh exec runtime bash -euo pipefail -c "
    export XDG_DATA_HOME=/src/$OUT/data HOME=/src/$OUT/home
    $EDITOR toolchains install linux 2>&1 | tee /src/$OUT/install.log
    python3 tools/ci/enginelib_link.py --platform linux --backend glcore --archives $ARCHIVES --data-home /src/$OUT/data --out /src/$OUT/no-compiler
" || fail "the archive did not link and run with the pinned toolchain alone"
installed="$(find "$OUT/data" -maxdepth 4 -type d -name 'linux-x64-clang-*-r*' | head -n 1)"
[[ -n "$installed" ]] || fail "toolchains install linux left no linux-x64-clang-<llvm>-r<N> directory under the user data"
echo "ok: linked and ran in the no-compiler image with $(basename "$installed")"

# 2. the negatives (the Linux image: the system GCC is there)
blocked() {  # name, data home: a prebuilt build stops with the Linux toolchain reason and its install command
    local name="$1" data="$2" dir="$OUT/$name"
    rm -rf "$dir" && mkdir -p "$dir" && cp -R tools/fixtures/prefab-runtime "$dir/project"
    status=0
    tools/build.sh exec linux bash -c "cd /src/$dir && XDG_DATA_HOME=/src/$data HOME=/src/$dir/home JASPER_ENGINE_LIBS_DIR=/src/$OUT/no-compiler/engine-libs \
        /src/$EDITOR build --project project --platform linux --method compile --engine-library auto --out game-out" > "$dir/build.log" 2>&1 || status=$?
    [[ $status != 0 ]] || { tail -n 30 "$dir/build.log"; fail "$name: the build went on (R5: a toolchain reason stops the build and offers the fix)"; }
    grep -q "toolchains install linux" "$dir/build.log" || { tail -n 30 "$dir/build.log"; fail "$name: the refusal does not name 'toolchains install linux'"; }
    grep -q "method: compile" "$dir/build.log" && grep -q "engine_library: local" "$dir/build.log" \
        && fail "$name: it compiled the engine instead of offering the toolchain (R5, D9)"
    echo "ok: $name: the build stops with the Linux toolchain reason: $(grep -m1 -i 'toolchain' "$dir/build.log")"
}
mkdir -p "$OUT/absent"
blocked toolchain-absent "$OUT/absent"
other="$OUT/other-revision"
mkdir -p "$other"
cp -R "$OUT/data/." "$other/"
moved="$(find "$other" -maxdepth 4 -type d -name 'linux-x64-clang-*-r*' | head -n 1)"
mv "$moved" "${moved%-r*}-r9999"
blocked toolchain-other-revision "$other"

release="$(python3 -c "import json, sys; d = json.load(open(sys.argv[1])); print(d.get('release') or d.get('tag') or '')" "$DESCRIPTION")"
[[ -n "$release" ]] || release="toolchain-$(basename "$installed")"
mkdir -p "$OUT/tampered"
tools/ci/retry.sh gh release download "$release" --pattern 'linux-x64-clang-*.tar.zst' --dir "$OUT/tampered" \
    || fail "could not download the toolchain archive of $release"
archive="$(ls "$OUT/tampered"/linux-x64-clang-*.tar.zst | head -n 1)"
printf '\0' >> "$archive"
status=0
tools/build.sh exec linux bash -c "XDG_DATA_HOME=/src/$OUT/tampered/data HOME=/src/$OUT/tampered/home /src/$EDITOR toolchains install linux \
    --from /src/$archive" > "$OUT/tampered/install.log" 2>&1 || status=$?
[[ $status != 0 ]] || fail "a toolchain archive with one byte more was installed"
grep -qi "sha256" "$OUT/tampered/install.log" || { cat "$OUT/tampered/install.log"; fail "the refusal does not say sha256"; }
if [[ -d "$OUT/tampered/data" ]] && [[ -n "$(find "$OUT/tampered/data" -mindepth 3 -path '*toolchains*' -print -quit)" ]]; then
    find "$OUT/tampered/data" -path '*toolchains*'
    fail "the refused install left something under the toolchains folder"
fi
echo "ok: a toolchain archive with one byte more is refused (sha256), nothing left behind"

# 3. the toolchain built twice, byte for byte, its description's sha256 values
for n in 1 2; do
    tools/build.sh exec linux tools/toolchains/build_linux_toolchain.sh --out "$OUT/toolchain-$n" > "$OUT/toolchain-$n.log" 2>&1 \
        || { tail -n 40 "$OUT/toolchain-$n.log"; fail "build_linux_toolchain.sh (run $n)"; }
done
built=0
for a in "$OUT"/toolchain-1/*.tar.zst; do
    b="$OUT/toolchain-2/$(basename "$a")"
    cmp -s "$a" "$b" || fail "$(basename "$a") differs between two runs of build_linux_toolchain.sh"
    sum="$(sha256sum "$a" | cut -d' ' -f1)"
    grep -q "$sum" "$DESCRIPTION" || fail "$(basename "$a") is $sum, not a sha256 of $DESCRIPTION"
    echo "ok: $(basename "$a"): byte-identical twice, $sum as $DESCRIPTION says"
    built=$((built + 1))
done
[[ $built == 2 ]] || fail "build_linux_toolchain.sh wrote $built archive(s), not the toolchain and the sysroot"
echo "PASS: AC4"
