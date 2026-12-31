#!/usr/bin/env bash
# A controller plugged into the running emulator and unplugged with a button held, twice: Android's own
# `hid` command, whose device lives as long as the command. The second one is a new device to Android.
# tools/android-emulator-test.sh --gamepad runs it inside its container, after the launch
# (tools/test-projects/input/android-gamepad-expect.txt).
set -euo pipefail

FILE="$(mktemp)"
trap 'rm -f "$FILE"' EXIT
python3 -I - > "$FILE" <<'PY'
import json

descriptor = bytes.fromhex(
    "05010905a101"
    "05091901291015002501750195108102"          # 16 buttons
    "050109300931093209351500 26ff007508950481 02"  # X, Y, Z, Rz
    "050209c409c5150026ff00750895028102"        # accelerator, brake
    "0501093915012508750495018142"              # hat
    "7504950181 03"
    "c0")


def report(buttons=0, x=128, y=128, z=128, rz=128, gas=0, brake=0, hat=0):
    return {"id": 1, "command": "report", "report": [buttons & 255, buttons >> 8, x, y, z, rz, gas, brake, hat]}


def delay(ms):
    return {"id": 1, "command": "delay", "duration": ms}


steps = [{"id": 1, "command": "register", "name": "Test Controller", "vid": 0x18d1, "pid": 0x2c40, "bus": "usb",
          "descriptor": list(descriptor)},
         # Android sets the new device up before it reads its reports
         delay(3000), report(), delay(500),
         # the end of the command unplugs it with A down
         report(buttons=1), delay(1500)]
print("\n".join(json.dumps(step) for step in steps))
PY
adb push "$FILE" /data/local/tmp/gamepad.json
for turn in 1 2; do
    echo "android-gamepad: controller $turn"
    adb shell hid /data/local/tmp/gamepad.json
    sleep 3
done
