#!/usr/bin/env bash
# The iOS leg of tools/ci/enginelib_link.py (docs/specs/S102-prebuilt-engine-library.md AC3, R9, R19): the Xcode
# project the editor exported for a C++-script game, built for the simulator with xcodebuild into fresh derived
# data (so its log's CompileC lines are every unit it compiled), then run on a simulator device of this script's
# own until the engine's `Engine ready:` line, with a screenshot.
#
#   tools/ci/enginelib_ios.sh build <game output dir> <xcodebuild log>
#   tools/ci/enginelib_ios.sh run <game output dir> <screenshot.png>
#
# Xcode: DEVELOPER_DIR, which the nightly's iOS job pins to Xcode 26.1.1 (tools/ci/xcode_pin.sh). Exit 0 when
# it built (ran to its ready line), 1 when not, 2 on usage.
set -euo pipefail
[[ $# -eq 3 && ( "$1" == build || "$1" == run ) ]] || { sed -n '2,12p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//' >&2; exit 2; }
MODE="$1" OUT="$2" ARG="$3"
fail() { echo "FAIL: $*" >&2; exit 1; }

project="$(find "$OUT" -maxdepth 3 -name '*.xcodeproj' -type d | head -n 1)"
[[ -n "$project" ]] || fail "no Xcode project under $OUT"
derived="$OUT/derived-data"

if [[ "$MODE" == build ]]; then
    rm -rf "$derived"
    scheme="$(xcodebuild -list -json -project "$project" | python3 -c 'import json, sys; print(json.load(sys.stdin)["project"]["schemes"][0])')"
    xcodebuild -project "$project" -scheme "$scheme" -configuration Release -sdk iphonesimulator -destination 'generic/platform=iOS Simulator' \
        -derivedDataPath "$derived" CODE_SIGNING_ALLOWED=NO build > "$ARG" 2>&1 || { tail -n 60 "$ARG"; fail "xcodebuild"; }
    echo "ok: xcodebuild built $(basename "$project") for the simulator ($(grep -c '^CompileC ' "$ARG" || true) units compiled)"
    exit 0
fi

APP="$(find "$derived/Build/Products" -maxdepth 2 -name '*.app' -type d | head -n 1)"
[[ -n "$APP" ]] || fail "no .app under $derived (build first)"
BUNDLE="$(plutil -extract CFBundleIdentifier raw "$APP/Info.plist")"
EXECUTABLE="$(plutil -extract CFBundleExecutable raw "$APP/Info.plist")"
RUNTIME="$(xcrun simctl list runtimes -j | python3 -c "
import json, sys
ios = [r for r in json.load(sys.stdin)['runtimes'] if r['platform'] == 'iOS' and r['isAvailable']]
print(ios[-1]['identifier'] if ios else '')")"
[[ -n "$RUNTIME" ]] || fail "no iOS simulator runtime in this Xcode"
DEVICE_TYPE="$(xcrun simctl list devicetypes -j | python3 -c "
import json, sys
names = [t for t in json.load(sys.stdin)['devicetypes'] if t['name'].startswith('iPhone')]
print(names[-1]['identifier'] if names else '')")"
UDID="$(xcrun simctl create "je-enginelib-$$" "$DEVICE_TYPE" "$RUNTIME")"
LOGS="$(dirname "$ARG")"
LOG_STREAM=""
cleanup() {
    [[ -n "$LOG_STREAM" ]] && kill "$LOG_STREAM" >/dev/null 2>&1 || true
    xcrun simctl shutdown "$UDID" >/dev/null 2>&1 || true
    xcrun simctl delete "$UDID" >/dev/null 2>&1 || true
}
trap cleanup EXIT
xcrun simctl boot "$UDID"
xcrun simctl bootstatus "$UDID" -b > "$LOGS/simulator-boot.log" 2>&1 || fail "the simulator did not boot"
xcrun simctl install "$UDID" "$APP" || fail "simctl install"
# the engine logs to the unified log on iOS (AppleLogSink)
xcrun simctl spawn "$UDID" log stream --level info --style compact --predicate "process == \"$EXECUTABLE\"" > "$LOGS/game-log.txt" 2>&1 &
LOG_STREAM=$!
sleep 2
xcrun simctl launch "$UDID" "$BUNDLE" > "$LOGS/launch.txt" 2>&1 || { cat "$LOGS/launch.txt"; fail "simctl launch"; }
waited=0
until grep -qs "Engine ready:" "$LOGS/game-log.txt"; do
    sleep 2
    waited=$((waited + 2))
    (( waited <= 300 )) || { tail -n 30 "$LOGS/game-log.txt" || true; fail "no 'Engine ready:' line after ${waited}s"; }
done
echo "ok: the engine is ready after ${waited}s: $(grep -m1 'Engine ready:' "$LOGS/game-log.txt" | sed 's/.*Engine ready/Engine ready/')"
sleep 5
xcrun simctl io "$UDID" screenshot "$ARG" > "$LOGS/screenshot.txt" 2>&1 || { cat "$LOGS/screenshot.txt"; fail "simctl io screenshot"; }
