#!/usr/bin/env bash
# The Xcode every Apple archive, player and AC3 job builds with (docs/specs/S102-prebuilt-engine-library.md R19, AC5,
# §10): Xcode 26.1.1, selected by the job's DEVELOPER_DIR, the Xcode that Namespace's macOS images ship. Nothing is
# installed and no Apple ID is used. This fails, rather than let a build use another Xcode, when DEVELOPER_DIR is
# not the pinned one, when the image no longer has it, or when its xcodebuild reads another version: the floor then
# moves with the next editor release, in a PR that says so (S102 §9), and an installed editor keeps its own floor.
#
#   DEVELOPER_DIR=/Applications/Xcode_26.1.1.app/Contents/Developer tools/ci/xcode_pin.sh
#
# Prints the Xcode and its SDKs. XCODE_PIN_ROOT (default /Applications) is where the pinned app lives (the
# self-test's). Exit 0 when the pinned Xcode is the one selected, 1 when not, 2 on usage.
set -euo pipefail
[[ $# -eq 0 ]] || { sed -n '2,12p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//' >&2; exit 2; }
XCODE_PIN=26.1.1
WANT="${XCODE_PIN_ROOT:-/Applications}/Xcode_$XCODE_PIN.app/Contents/Developer"
fail() { echo "FAIL: $* (S102 R19: Apple builds use Xcode $XCODE_PIN and nothing else)" >&2; exit 1; }

[[ "${DEVELOPER_DIR:-}" == "$WANT" ]] || fail "DEVELOPER_DIR is '${DEVELOPER_DIR:-}', not $WANT"
[[ -d "$DEVELOPER_DIR" ]] || fail "this image has no $WANT: Namespace dropped Xcode $XCODE_PIN, so the Apple floor moves in a PR of its own (ls /Applications: $(ls -d /Applications/Xcode*.app 2>/dev/null | tr '\n' ' '))"
version="$(xcodebuild -version 2>&1)" || fail "xcodebuild -version failed under DEVELOPER_DIR: $version"
echo "$version"
first="$(head -n 1 <<< "$version")"
[[ "$first" == "Xcode $XCODE_PIN" ]] || fail "xcodebuild -version reads '$first', not 'Xcode $XCODE_PIN'"
xcodebuild -showsdks 2>/dev/null | grep -E -- '-sdk (macosx|iphoneos|iphonesimulator)' || true
echo "ok: Xcode $XCODE_PIN at $DEVELOPER_DIR"
