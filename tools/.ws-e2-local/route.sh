#!/usr/bin/env bash
# WS-E2 local verification (not committed): S103's template route on tools/fixtures/android-sdk-plugins in the
# Android image, with the editor's own tools (toolchains install android-template) and no system JDK/Gradle/SDK on the
# builds' PATH. One ABI (TEMPLATE_ABI, default arm64-v8a) to keep the native compiles short.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"
[[ -x build/linux/editor-install/bin/jasperengine-editor ]] || { echo "no editor install" >&2; exit 2; }
ABI="${TEMPLATE_ABI:-arm64-v8a}"
OUT=build/android-template-route
rm -rf "$OUT"
mkdir -p "$OUT/stubs/jar/src"
P="$OUT/project"
cp -r tools/fixtures/android-sdk-plugins "$P"
for other in arm64-v8a x86_64; do
    [[ $other == "$ABI" ]] && v=true || v=false
    sed -i "s/^    $other: .*/    $other: $v/" "$P/project.yaml"
done
for tool in gradle gradlew; do
    printf '#!/bin/sh\necho "template route: %s was run: $*" >> /src/%s/stubs/ran.log\nexit 99\n' "$tool" "$OUT" > "$OUT/stubs/$tool"
    chmod +x "$OUT/stubs/$tool"
done
cat > "$OUT/stubs/jar/src/GradleStandIn.java" <<JAVA
public class GradleStandIn {
    public static void main(String[] args) throws Exception {
        java.nio.file.Files.writeString(java.nio.file.Path.of("/src/$OUT/stubs/ran.log"), "template route: Gradle's wrapper was run\n",
            java.nio.file.StandardOpenOption.CREATE, java.nio.file.StandardOpenOption.APPEND);
        System.exit(99);
    }
}
JAVA

echo "route: starting the android image"
# the Linux build image (slot.sh's JASPER_DOCKER_IMAGE): no JDK, Gradle or SDK of its own, as AC4 asks
tools/build.sh exec android bash -eu -c "
    OUT=$OUT; P=$P; ABI=$ABI
    export JASPER_TOOLCHAINS_DIR=/src/\$OUT/toolchains XDG_CACHE_HOME=/src/\$OUT/cache
    export JASPER_ANDROID_KS_PASS=parity1 JASPER_ANDROID_KEY_PASS=parity1
    E=build/linux/editor-install/bin/jasperengine-editor
    started=\$(date +%s)
    printf 'y\\n%.0s' {1..60} | dbus-run-session -- \$E toolchains install android-template > \$OUT/toolchains.log 2>&1 \
        || { tail -n 30 \$OUT/toolchains.log; echo 'FAIL: toolchains install android-template'; exit 1; }
    echo \"toolchains install android-template: \$(( \$(date +%s) - started )) s\"
    TOOLS=\$OUT/toolchains/android
    JDKBIN=\$(dirname \$(find \$TOOLS -maxdepth 4 -type f -path '*/jdk-*/bin/keytool' | head -n 1))
    BT=\$(find \$TOOLS/sdk/build-tools -mindepth 1 -maxdepth 1 -type d | sort -V | tail -n 1)
    [[ -x \$JDKBIN/javac && -x \$BT/aapt2 ]] || { find \$TOOLS -maxdepth 3 | head -n 30; echo 'FAIL: no installed JDK or build-tools'; exit 1; }
    echo \"the editor's JDK: \$JDKBIN, build-tools: \$BT\"
    \$JDKBIN/keytool -genkeypair -keystore \$P/parity.keystore -alias parity -storepass parity1 -keypass parity1 -keyalg RSA -keysize 2048 \
        -validity 3650 -dname CN=parity 2>&1 | tail -n 2
    \$JDKBIN/javac -d \$OUT/stubs/jar/classes \$OUT/stubs/jar/src/GradleStandIn.java
    printf 'Main-Class: GradleStandIn\n' > \$OUT/stubs/jar/manifest.txt
    \$JDKBIN/jar cfm \$OUT/stubs/gradle-wrapper.jar \$OUT/stubs/jar/manifest.txt -C \$OUT/stubs/jar/classes .
    WRAPPER=\$(dirname \$E)/engine/workspaces/androidstudio/gradle/wrapper/gradle-wrapper.jar
    [[ -f \$WRAPPER ]] || { echo 'FAIL: no gradle-wrapper.jar in the editor install'; exit 1; }
    cp \$WRAPPER \$OUT/wrapper-real.jar
    BARE=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
    ! env PATH=\$BARE bash -c 'command -v java || command -v gradle || command -v sdkmanager' || { echo 'FAIL: a system JDK, Gradle or SDK on the bare PATH'; exit 1; }
    run_editor() {  # log, arguments...
        local log=\$1; shift
        env -u JAVA_HOME -u ANDROID_HOME -u ANDROID_SDK_ROOT -u GRADLE_USER_HOME PATH=\${BUILD_PATH:-\$BARE} \
            dbus-run-session -- \$E build --project \$P --platform android --method compile \"\$@\" > \$log 2>&1
    }
    build() {  # name, format, extra arguments...
        local name=\$1 format=\$2; shift 2
        local t=\$(date +%s)
        run_editor \$OUT/\$name.log --android-format \$format --out \$OUT/\$name \"\$@\" || { tail -n 80 \$OUT/\$name.log; echo \"FAIL: the \$name build\"; exit 1; }
        echo \"\$name: \$(( \$(date +%s) - t )) s, \$(grep -E '^android_template:' \$OUT/\$name.log || echo 'no android_template line')\"
        grep -oE 'Android template [0-9a-f]+ built in [0-9.]+ s|fingerprint and check: [0-9.]+ s|Android template repack: [0-9.]+ s' \$OUT/\$name.log | sed 's/^/  /' || true
        grep -q '^android_route: template' \$OUT/\$name.log || { grep -E '^(method|android_route|compile_reason)' \$OUT/\$name.log; echo \"FAIL: \$name did not take the template route\"; exit 1; }
    }
    fingerprint() { sed -n 's/^android_template: [a-z]* //p' \$OUT/\$1.log; }
    expect() { grep -q \"^android_template: \$2 \" \$OUT/\$1.log || { grep -E '^android_template' \$OUT/\$1.log; echo \"FAIL: \$1's template was not \$2\"; exit 1; }; }

    # 1. the first build makes the template
    build first apk
    expect first built
    unzip -l \$OUT/first/*.apk | grep -q \"lib/\$ABI/libjasperengine-android.so\" || { echo 'FAIL: no engine library in the APK'; exit 1; }
    \$BT/aapt2 dump xmltree --file AndroidManifest.xml \$OUT/first/*.apk | grep -q 'from-project' || { echo 'FAIL: the tools:replace rule did not apply'; exit 1; }
    \$BT/aapt2 dump resources \$OUT/first/*.apk | grep -q 'localsdk_name' || { echo \"FAIL: the AAR's resource is not in the package\"; exit 1; }
    \$BT/aapt2 dump resources \$OUT/first/*.apk | grep -q 'google_app_id' || { echo \"FAIL: google-services' resources are not in the package\"; exit 1; }
    [[ \$ABI != arm64-v8a ]] || unzip -l \$OUT/first/*.apk | grep -q 'lib/arm64-v8a/liblocalsdk.so' || { echo \"FAIL: the AAR's library is not in the package\"; exit 1; }
    echo 'ok: the first build made the template (tools:replace applied, the AAR and google-services in the package)'

    # 2. Lua, C++, the version code, the label and the icon: no Gradle (its wrapper and PATH launchers fail)
    echo '-- template route edit' >> \$P/scripts/PrefabRuntimeTest.lua
    echo '// template route edit' >> \$P/cpp/CppBullet.cpp
    sed -i 's/^  versionCode: 1/  versionCode: 4/; s/^name: .*/name: Template Route Relabelled/' \$P/project.yaml
    printf '\0' >> \$P/icons/icon.png
    cp \$OUT/stubs/gradle-wrapper.jar \$WRAPPER
    GRADLES=\$(find \$TOOLS/gradle-home -path '*/bin/gradle' -type f)
    [[ -n \$GRADLES ]] || { echo 'FAIL: no unpacked Gradle to stand in for'; exit 1; }
    for g in \$GRADLES; do mv \$g \$g.real; cp \$OUT/stubs/gradle \$g; done
    gradle_on() { cp \$OUT/wrapper-real.jar \$WRAPPER; for g in \$GRADLES; do mv -f \$g.real \$g; done; }
    BUILD_PATH=/src/\$OUT/stubs:\$BARE build second apk || { gradle_on; exit 1; }
    gradle_on
    expect second cached
    [[ \$(fingerprint first) == \$(fingerprint second) ]] || { echo 'FAIL: the fingerprint changed'; exit 1; }
    [[ ! -s \$OUT/stubs/ran.log ]] || { cat \$OUT/stubs/ran.log; echo 'FAIL: Gradle ran for a build whose SDKs did not change'; exit 1; }
    \$BT/aapt2 dump badging \$OUT/second/*.apk | grep -q \"versionCode='4'\" || { echo 'FAIL: the version code was not applied'; exit 1; }
    \$BT/aapt2 dump badging \$OUT/second/*.apk | grep -q \"application-label:'Template Route Relabelled'\" || { echo 'FAIL: the label was not applied'; exit 1; }
    echo 'ok: Lua, C++, version code, label and icon changes reuse the template without Gradle'

    # 3. applicationId, then minSdk: a new template each
    sed -i 's/^  packageName: com.jasperengine.acfour/  packageName: com.jasperengine.acfour.other/' \$P/project.yaml
    build appid apk
    expect appid built
    [[ \$(fingerprint appid) != \$(fingerprint second) ]] || { echo 'FAIL: the applicationId kept the fingerprint'; exit 1; }
    sed -i 's/^  minSdk: 24/  minSdk: 26/' \$P/project.yaml
    build minsdk apk
    expect minsdk built
    [[ \$(fingerprint minsdk) != \$(fingerprint appid) ]] || { echo 'FAIL: minSdk kept the fingerprint'; exit 1; }
    \$BT/aapt2 dump badging \$OUT/minsdk/*.apk | grep -q \"minSdkVersion:'26'\" || { echo 'FAIL: minSdk 26 is not in the package'; exit 1; }
    echo 'ok: an applicationId and a minSdk change each build a new template'

    # R8: offline (every connection refused) the same fingerprint from Gradle's cache; an unresolvable dependency
    GRADLE_OPTS='-Dhttp.proxyHost=127.0.0.1 -Dhttp.proxyPort=9 -Dhttps.proxyHost=127.0.0.1 -Dhttps.proxyPort=9' build offline apk --rebuild-android-template
    expect offline built
    [[ \$(fingerprint offline) == \$(fingerprint minsdk) ]] || { echo 'FAIL: the rebuild changed the fingerprint'; exit 1; }
    cp \$P/project.yaml \$OUT/project.yaml.good
    sed -i 's/com.google.code.gson:gson:2.11.0/com.google.code.gson:gson:999.999.999-missing/' \$P/project.yaml
    before=\$(ls \$P/.jasperengine/android-templates | sort | paste -sd' ')
    if run_editor \$OUT/missing.log --android-format apk --out \$OUT/missing; then echo 'FAIL: a missing dependency built'; exit 1; fi
    grep -q 'com.google.code.gson:gson:999.999.999-missing' \$OUT/missing.log || { tail -n 40 \$OUT/missing.log; echo 'FAIL: the error does not name the coordinates'; exit 1; }
    grep -E 'cannot resolve|searched' \$OUT/missing.log | head -n 4
    [[ \$(ls \$P/.jasperengine/android-templates | sort | paste -sd' ') == \$before ]] || { echo 'FAIL: the failed build changed the cache'; exit 1; }
    cp \$OUT/project.yaml.good \$P/project.yaml
    echo 'ok: an offline rebuild from Gradle cache, an unresolvable dependency named, the cache kept'

    # AC7: release and Development, APK and bundle, the repack against a full Gradle build
    BUNDLETOOL=\$(find /src/\$OUT/cache -name 'bundletool*.jar' | head -n 1)
    parity() {  # label, extra arguments
        local label=\$1; shift
        for format in apk aab; do
            build parity-\$label-\$format \$format \"\$@\"
            local t=\$(date +%s)
            run_editor \$OUT/parity-\$label-\$format-gradle.log --android-full-gradle --android-format \$format --out \$OUT/parity-\$label-\$format-gradle \"\$@\" \
                || { tail -n 80 \$OUT/parity-\$label-\$format-gradle.log; echo \"FAIL: the full Gradle build (\$label \$format)\"; exit 1; }
            echo \"parity-\$label-\$format-gradle: \$(( \$(date +%s) - t )) s\"
            PATH=\$JDKBIN:\$PATH python3 tools/.ws-e2-local/android_parity.py \$format \$OUT/parity-\$label-\$format/*.\$format \$OUT/parity-\$label-\$format-gradle/*.\$format \
                --build-tools \$BT --bundletool \$BUNDLETOOL --keystore \$P/parity.keystore --ks-pass parity1 --ks-alias parity \
                > \$OUT/parity-\$label-\$format.txt 2>&1 || echo \"\$label \$format\" >> \$OUT/parity-failures
            tail -n 45 \$OUT/parity-\$label-\$format.txt
        done
    }
    parity release
    parity development --development
    # the sentinel: an SDK manifest giving the player's activity an orientation moves it into the fingerprint (R10)
    sed -i 's|    <application>|    <application>\n        <activity android:name=\"com.jaspergameengine.jasperengine.MainActivity\" android:screenOrientation=\"portrait\" />|' \
        \$P/plugins/native/android/AndroidManifest.xml
    build sentinel apk
    expect sentinel built
    grep -q 'moves the orientation setting' \$OUT/sentinel.log || { grep -i orientation \$OUT/sentinel.log | head; echo 'FAIL: the orientation did not move into the fingerprint'; exit 1; }
    grep -m1 'moves the orientation setting' \$OUT/sentinel.log
    \$BT/aapt2 dump xmltree --file AndroidManifest.xml \$OUT/sentinel/*.apk | grep -c 'screenOrientation' | grep -qx 1 || { echo 'FAIL: not one screenOrientation'; exit 1; }
    parity sentinel
    # AC8 / AC9 on a plain prefab-runtime: the TestAds plugin folder alone takes the template route; its dependency's and
    # its own classes in the dex, its permission and substituted meta-data in the manifest; reused; deleted, gone
    P2=\$OUT/plain
    cp -r tools/fixtures/prefab-runtime \$P2
    printf 'android:\n  packageName: com.jasperengine.aceight\n  architectures:\n    armeabi-v7a: false\n    arm64-v8a: %s\n    x86_64: %s\nnativePlugins:\n  TestAds:\n    TEST_APP_ID: ca-app-test-8\n' \
        \$([[ \$ABI == arm64-v8a ]] && echo true || echo false) \$([[ \$ABI == x86_64 ]] && echo true || echo false) >> \$P2/project.yaml
    mkdir -p \$P2/plugins/native && cp -r tools/fixtures/native-plugin-folders/TestAds \$P2/plugins/native/
    P_SAVE=\$P; P=\$P2
    build ac8 apk
    expect ac8 built
    \$BT/aapt2 dump xmltree --file AndroidManifest.xml \$OUT/ac8/*.apk > \$OUT/ac8-manifest.txt
    grep -q 'com.google.android.gms.permission.AD_ID' \$OUT/ac8-manifest.txt && grep -q 'ca-app-test-8' \$OUT/ac8-manifest.txt \
        || { echo 'FAIL: AC8: the permission or the substituted meta-data is not in the manifest'; exit 1; }
    unzip -p \$OUT/ac8/*.apk 'classes*.dex' > /dev/null
    rm -rf \$OUT/ac8-dex && mkdir -p \$OUT/ac8-dex && (cd \$OUT/ac8-dex && unzip -q ../ac8/*.apk 'classes*.dex')
    for dex in \$OUT/ac8-dex/classes*.dex; do \$BT/dexdump \$dex; done 2>/dev/null | grep -E \"Class descriptor *: 'L(com/example/testads/TestAds|com/google/gson/Gson);'\" | sort -u | tee \$OUT/ac8-classes.txt
    grep -q 'com/example/testads/TestAds' \$OUT/ac8-classes.txt || { echo 'FAIL: AC8: the plugin class is not in the dex'; exit 1; }
    # (R8 may rename gson's classes: its mapping says where they went)
    grep -q 'com/google/gson/Gson' \$OUT/ac8-classes.txt || grep -h '^com.google.gson.Gson -> ' \$P2/.jasperengine/android-templates/*/dex/mapping.txt \
        || { echo 'FAIL: AC8: the dependency (gson) is not in the dex'; exit 1; }
    build ac8-again apk
    expect ac8-again cached
    rm -rf \$P2/plugins/native/TestAds
    build_any() { run_editor \$OUT/\$1.log --android-format apk --out \$OUT/\$1 || { tail -n 60 \$OUT/\$1.log; echo \"FAIL: \$1\"; exit 1; }; }
    build_any ac9
    grep -E '^android_route' \$OUT/ac9.log || true
    \$BT/aapt2 dump xmltree --file AndroidManifest.xml \$OUT/ac9/*.apk | grep -q 'AD_ID\|ca-app-test-8' && { echo 'FAIL: AC9: the deleted plugin is still in the manifest'; exit 1; }
    echo 'ok: AC8 (a plugin folder builds the template once, its items in the package) and AC9 (deleted, gone)'
    P=\$P_SAVE
    kept=\$(ls -d \$P/.jasperengine/android-templates/*/ | wc -l)
    echo \"templates kept: \$kept\"
    [[ \$kept -le 3 ]] || { ls \$P/.jasperengine/android-templates; echo 'FAIL: more than 3 templates kept'; exit 1; }
    [[ ! -s \$OUT/parity-failures ]] || { cat \$OUT/parity-failures; echo 'FAIL: AC7 parity'; exit 1; }
"
echo "PASS: S103 template route"
