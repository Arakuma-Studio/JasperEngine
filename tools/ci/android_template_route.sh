#!/usr/bin/env bash
# S103's template route (docs/specs/S103-android-compile-in-editor.md R7-R12, AC4, AC7): an Android project with SDKs
# built by the editor in the Android image. tools/fixtures/prefab-runtime (C++ scripts) gains a Kotlin and a Java
# plugin class, a local AAR (a class, a resource, a jni/arm64-v8a library, a manifest entry), one Maven dependency and
# a tools:replace manifest rule. Then:
#   1. the first build makes the template with Gradle (android_template: built <fingerprint>);
#   0. the editor installs its tools (toolchains install android-template) into an empty folder, and its builds run with no
#      system JDK, Gradle or SDK (AC4);
#   2. after a Lua and a C++ edit, and a version code and label change, the build reuses it without Gradle: the
#      wrapper jar Gradle would run is a stand-in that fails and logs, and `gradle`/`gradlew` stand-ins are on PATH;
#   3. an applicationId change, then a minSdk change, each build a new template;
#   4. AC7: in release and Development, the repacked APK and AAB equal a full Gradle build of the same inputs
#      (JASPER_TEST_ANDROID_GRADLE_REFERENCE, tools/ci/android_template_parity.py).
#
#   tools/build.sh linux                     # the editor install
#   [TEMPLATE_ABI=arm64-v8a|x86_64] [TOOLCHAINS_DIR=<installed tools>] [CACHE_DIR=<editor cache>] tools/ci/android_template_route.sh
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"
[[ -x build/linux/editor-install/bin/jasperengine-editor ]] || { echo "no editor install: tools/build.sh linux" >&2; exit 2; }
ABI="${TEMPLATE_ABI:-arm64-v8a}"
OUT=build/android-template-route
rm -rf "$OUT"
mkdir -p "$OUT/stubs" "$OUT/aar"
P="$OUT/project"
cp -r tools/fixtures/prefab-runtime "$P"
case "$ABI" in arm64-v8a) A64=true; X64=false ;; x86_64) A64=false; X64=true ;; *) echo "TEMPLATE_ABI is arm64-v8a or x86_64" >&2; exit 2 ;; esac
cat >> "$P/project.yaml" <<YAML
android:
  packageName: com.jasperengine.templateroute
  applicationName: Template Route
  versionCode: 3
  versionName: "3.0"
  architectures:
    armeabi-v7a: false
    arm64-v8a: $A64
    x86: false
    x86_64: $X64
  gradleDependencies:
    - com.google.code.gson:gson:2.11.0
  manifestApplicationXml: |
    <meta-data android:name="jasper.test.meta" android:value="from-project" tools:replace="android:value" />
YAML
PLUGINS="$P/plugins/native/android"
mkdir -p "$PLUGINS/com/jasperengine/templateroute" "$PLUGINS/libs"
cat > "$PLUGINS/com/jasperengine/templateroute/KotlinGreeter.kt" <<'KT'
package com.jasperengine.templateroute

import com.google.gson.Gson

object KotlinGreeter {
    @JvmStatic
    fun greet(name: String): String = Gson().toJson(mapOf("hello" to name))
}
KT
cat > "$PLUGINS/com/jasperengine/templateroute/JavaCounter.java" <<'JAVA'
package com.jasperengine.templateroute;

public class JavaCounter {
    public static int count(String text) { return text.length() + com.jasperengine.localsdk.LocalSdk.version(); }
}
JAVA

# the local AAR, made in the image: a class, a string resource, an arm64-v8a library and a manifest entry
mkdir -p "$OUT/aar/src/com/jasperengine/localsdk" "$OUT/aar/pkg/res/values" "$OUT/aar/pkg/jni/arm64-v8a"
cat > "$OUT/aar/src/com/jasperengine/localsdk/LocalSdk.java" <<'JAVA'
package com.jasperengine.localsdk;

public final class LocalSdk {
    public static int version() { return 7; }
}
JAVA
cat > "$OUT/aar/pkg/AndroidManifest.xml" <<'XML'
<?xml version="1.0" encoding="utf-8"?>
<manifest xmlns:android="http://schemas.android.com/apk/res/android" package="com.jasperengine.localsdk">
    <application>
        <meta-data android:name="jasper.test.meta" android:value="from-aar" />
    </application>
</manifest>
XML
cat > "$OUT/aar/pkg/res/values/values.xml" <<'XML'
<?xml version="1.0" encoding="utf-8"?>
<resources>
    <string name="localsdk_name">Local SDK</string>
</resources>
XML
printf 'int string localsdk_name 0x7f010000\n' > "$OUT/aar/pkg/R.txt"
printf 'int sdk_answer(void) { return 42; }\n' > "$OUT/aar/sdk.c"

for tool in gradle gradlew; do
    printf '#!/bin/sh\necho "template route: %s was run: $*" >> /src/%s/stubs/ran.log\nexit 99\n' "$tool" "$OUT" > "$OUT/stubs/$tool"
    chmod +x "$OUT/stubs/$tool"
done
mkdir -p "$OUT/stubs/jar/src"
cat > "$OUT/stubs/jar/src/GradleStandIn.java" <<JAVA
public class GradleStandIn {
    public static void main(String[] args) throws Exception {
        java.nio.file.Files.writeString(java.nio.file.Path.of("/src/$OUT/stubs/ran.log"), "template route: Gradle's wrapper was run\n",
            java.nio.file.StandardOpenOption.CREATE, java.nio.file.StandardOpenOption.APPEND);
        System.exit(99);
    }
}
JAVA

TOOLCHAINS="${TOOLCHAINS_DIR:-$OUT/toolchains}"
tools/build.sh exec android bash -euo pipefail -c "
    OUT=$OUT; P=$P; ABI=$ABI
    # the editor's tools from android.json into an empty folder, its caches (the compile tree, Gradle's home, bundletool)
    # in the job's (the job accepts the SDK licences, as the image does)
    export JASPER_TOOLCHAINS_DIR=/src/$TOOLCHAINS XDG_CACHE_HOME=/src/${CACHE_DIR:-$OUT/cache}
    NDK=\$ANDROID_HOME/ndk/28.2.13676358/toolchains/llvm/prebuilt/linux-x86_64/bin
    javac --release 11 -d \$OUT/aar/classes \$OUT/aar/src/com/jasperengine/localsdk/LocalSdk.java
    jar cf \$OUT/aar/pkg/classes.jar -C \$OUT/aar/classes .
    \$NDK/aarch64-linux-android21-clang -shared -fPIC -o \$OUT/aar/pkg/jni/arm64-v8a/liblocalsdk.so \$OUT/aar/sdk.c
    (cd \$OUT/aar/pkg && python3 -c 'import os,zipfile; z=zipfile.ZipFile(\"../localsdk.aar\",\"w\",zipfile.ZIP_DEFLATED); [z.write(os.path.join(d,f), os.path.relpath(os.path.join(d,f))) for d,_,fs in os.walk(\".\") for f in fs]; z.close()')
    cp \$OUT/aar/localsdk.aar \$P/plugins/native/android/libs/localsdk.aar
    javac -d \$OUT/stubs/jar/classes \$OUT/stubs/jar/src/GradleStandIn.java
    printf 'Main-Class: GradleStandIn\n' > \$OUT/stubs/jar/manifest.txt
    jar cfm \$OUT/stubs/gradle-wrapper.jar \$OUT/stubs/jar/manifest.txt -C \$OUT/stubs/jar/classes .

    E=build/linux/editor-install/bin/jasperengine-editor
    yes | dbus-run-session -- \$E toolchains install android-template > \$OUT/toolchains.log 2>&1 \
        || { tail -n 30 \$OUT/toolchains.log; echo 'FAIL: toolchains install android-template'; exit 1; }
    # AC4: the editor's builds see no JDK, Gradle or SDK of the system's
    BARE=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
    ! env PATH=\$BARE bash -c 'command -v java || command -v gradle || command -v sdkmanager' || { echo 'FAIL: a system JDK, Gradle or SDK on the bare PATH'; exit 1; }
    WRAPPER=\$(dirname \$E)/engine/workspaces/androidstudio/gradle/wrapper/gradle-wrapper.jar
    [[ -f \$WRAPPER ]] || { echo \"FAIL: no gradle-wrapper.jar in the editor install\"; exit 1; }
    cp \$WRAPPER \$OUT/wrapper-real.jar
    build() {  # name, format, extra arguments...
        local name=\$1 format=\$2; shift 2
        local started=\$(date +%s)
        env -u JAVA_HOME -u ANDROID_HOME -u ANDROID_SDK_ROOT -u GRADLE_USER_HOME PATH=\${BUILD_PATH:-\$BARE} \
            dbus-run-session -- \$E build --project \$P --platform android --android-format \$format --out \$OUT/\$name \"\$@\" > \$OUT/\$name.log 2>&1 \
            || { tail -n 60 \$OUT/\$name.log; echo \"FAIL: the \$name build\"; exit 1; }
        echo \"\$name: \$(( \$(date +%s) - started )) s, \$(grep -E '^android_template:' \$OUT/\$name.log)\"
        grep -oE 'Android template [0-9a-f]+ built in [0-9.]+ s|fingerprint and check: [0-9.]+ s|Android template repack: [0-9.]+ s' \$OUT/\$name.log | sed 's/^/  /' || true
        grep -q '^android_route: template' \$OUT/\$name.log || { grep -E '^(method|android_route|compile_reason)' \$OUT/\$name.log; echo \"FAIL: \$name did not take the template route\"; exit 1; }
    }
    fingerprint() { sed -n 's/^android_template: [a-z]* //p' \$OUT/\$1.log; }
    expect() {  # name, built|cached
        grep -q \"^android_template: \$2 \" \$OUT/\$1.log || { grep -E '^android_template' \$OUT/\$1.log; echo \"FAIL: \$1's template was not \$2\"; exit 1; }
    }

    # 1. the first build makes the template
    build first apk
    expect first built
    unzip -l \$OUT/first/*.apk | grep -q 'lib/'\$ABI'/libjasperengine-android.so' || { echo 'FAIL: no engine library in the APK'; exit 1; }

    # 2. Lua, C++, version code and label: no Gradle
    echo '-- template route edit' >> \$(ls \$P/scripts/*.lua | head -n 1)
    CPP=\$(ls \$P/cpp/*.cpp 2>/dev/null | head -n 1); [[ -n \$CPP ]] && echo '// template route edit' >> \$CPP
    sed -i 's/^  versionCode: 3/  versionCode: 4/; s/^  applicationName: Template Route/  applicationName: Template Route Edited/' \$P/project.yaml
    cp \$OUT/stubs/gradle-wrapper.jar \$WRAPPER
    BUILD_PATH=/src/\$OUT/stubs:\$BARE build second apk || { cp \$OUT/wrapper-real.jar \$WRAPPER; exit 1; }
    cp \$OUT/wrapper-real.jar \$WRAPPER
    expect second cached
    [[ \$(fingerprint first) == \$(fingerprint second) ]] || { echo 'FAIL: the fingerprint changed'; exit 1; }
    [[ ! -s \$OUT/stubs/ran.log ]] || { cat \$OUT/stubs/ran.log; echo 'FAIL: Gradle ran for a build whose SDKs did not change'; exit 1; }
    BT=\$(ls -d \$ANDROID_HOME/build-tools/* | sort -V | tail -n 1)
    \$BT/aapt2 dump badging \$OUT/second/*.apk | grep -q \"versionCode='4'\" || { echo 'FAIL: the version code was not applied'; exit 1; }
    \$BT/aapt2 dump badging \$OUT/second/*.apk | grep -q \"application-label:'Template Route Edited'\" || { echo 'FAIL: the label was not applied'; exit 1; }
    \$BT/aapt2 dump xmltree --file AndroidManifest.xml \$OUT/second/*.apk | grep -q 'from-project' || { echo 'FAIL: the tools:replace rule did not apply'; exit 1; }
    echo 'ok: Lua, C++, version code and label changes reuse the template without Gradle'

    # 3. applicationId, then minSdk: a new template each
    sed -i 's/^  packageName: com.jasperengine.templateroute/  packageName: com.jasperengine.templateroute2/' \$P/project.yaml
    build appid apk
    expect appid built
    [[ \$(fingerprint appid) != \$(fingerprint second) ]] || { echo 'FAIL: the applicationId kept the fingerprint'; exit 1; }
    sed -i 's/^android:/android:\n  minSdk: 26/' \$P/project.yaml
    build minsdk apk
    expect minsdk built
    [[ \$(fingerprint minsdk) != \$(fingerprint appid) ]] || { echo 'FAIL: minSdk kept the fingerprint'; exit 1; }
    \$BT/aapt2 dump badging \$OUT/minsdk/*.apk | grep -q \"minSdkVersion:'26'\" || { echo 'FAIL: minSdk 26 is not in the package'; exit 1; }
    echo 'ok: an applicationId and a minSdk change each build a new template'

    # R8: Rebuild Android Template offline, from Gradle's cache; an unresolvable dependency names its coordinates and
    # leaves the cached templates as they were
    JASPER_TEST_GRADLE_ARGS=--offline build offline apk --rebuild-android-template
    expect offline built
    [[ \$(fingerprint offline) == \$(fingerprint minsdk) ]] || { echo 'FAIL: the rebuild changed the fingerprint'; exit 1; }
    cp \$P/project.yaml \$OUT/project.yaml.good
    sed -i 's/^  gradleDependencies:/  gradleDependencies:\n    - com.jasperengine.missing:nothing:1.0/' \$P/project.yaml
    before=\$(ls \$P/.jasperengine/android-templates | sort | paste -sd' ')
    if env -u JAVA_HOME -u ANDROID_HOME PATH=\$BARE dbus-run-session -- \$E build --project \$P --platform android --android-format apk \
        --out \$OUT/missing > \$OUT/missing.log 2>&1; then echo 'FAIL: a missing dependency built'; exit 1; fi
    grep -q 'cannot resolve com.jasperengine.missing:nothing:1.0' \$OUT/missing.log || { tail -n 40 \$OUT/missing.log; echo 'FAIL: the error does not name the coordinates'; exit 1; }
    grep -E 'cannot resolve|searched' \$OUT/missing.log | head -n 5
    [[ \$(ls \$P/.jasperengine/android-templates | sort | paste -sd' ') == \$before ]] || { echo 'FAIL: the failed build changed the cache'; exit 1; }
    cp \$OUT/project.yaml.good \$P/project.yaml
    echo 'ok: an offline rebuild from Gradle cache, an unresolvable dependency named, the cache kept'
    ls \$P/.jasperengine/android-templates/

    # 4. AC7, release and Development, APK and bundle
    export BUNDLETOOL=\$(find / -name 'bundletool*.jar' -not -path '/proc/*' 2>/dev/null | head -n 1 || true)
    [[ -n \$BUNDLETOOL ]] || { echo 'FAIL: no bundletool jar'; exit 1; }
    for flavour in release development; do
        extra=; [[ \$flavour == development ]] && extra=--development
        for format in apk aab; do
            JASPER_TEST_ANDROID_GRADLE_REFERENCE=1 build parity-\$flavour-\$format \$format \$extra
            python3 tools/ci/android_template_parity.py \$format \$OUT/parity-\$flavour-\$format/*.\$format \$OUT/*.gradle-unsigned.\$format --min-sdk 26
            rm -f \$OUT/*.gradle-unsigned.\$format
        done
    done
    # R12: three templates kept (first, appid, minsdk, then the Development one evicted the oldest)
    kept=\$(ls -d \$P/.jasperengine/android-templates/*/ | wc -l)
    [[ \$kept == 3 ]] || { ls \$P/.jasperengine/android-templates; echo \"FAIL: \$kept templates kept, not 3\"; exit 1; }
    echo 'ok: the cache keeps the 3 newest templates'
"
echo "PASS: S103 template route (template once per dependency set, repack without Gradle, AC7 parity)"
