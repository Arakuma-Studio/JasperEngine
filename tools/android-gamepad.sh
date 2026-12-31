#!/usr/bin/env bash
# A controller plugged into the running emulator, every stick, trigger and d-pad direction moved on its own, and
# unplugged with a button held; then two others: Android's own `hid` command, whose device lives as long as
# the command. They name their triggers and right stick differently, as real ones do: gas and brake,
# or an Xbox 360 controller's left and right trigger (Android's key layout of that name). The last has sticks only.
# tools/android-emulator-test.sh --gamepad runs it inside its container, after the launch
# (tools/test-projects/input/android-gamepad-expect.txt).
set -euo pipefail

DIR="$(mktemp -d)"
trap 'rm -rf "$DIR"' EXIT
python3 -I - "$DIR" <<'PY'
import json
import sys

# usages of the right stick and of the left and right trigger (none: no d-pad either)
CONTROLLERS = [
    ("Test Controller", 0x18d1, 0x2c40, "0932 0935", "05 02 09c5 09c4"),
    ("Xbox Layout Controller", 0x045e, 0x028e, "0933 0934", "0932 0935"),
    ("Sticks Only Controller", 0x18d1, 0x2c40, "0932 0935", ""),
]
HAT = {"up": 1, "right": 3, "down": 5, "left": 7}


def descriptor(right_stick, triggers):
    # the hat is 0 at rest
    more = "9502" + triggers + "8102" "0501 0939 1501 2508 7504 9501 8142" "7504 9501 8103" if triggers else ""
    return bytes.fromhex(
        "0501 0905 a101"
        "0509 1901 2910 1500 2501 7501 9510 8102"  # 16 buttons
        "0501 1500 26ff00 7508 9504 0930 0931" + right_stick + "8102" + more + "c0")


def report(size, buttons=0, hat=0, **axes):
    values = [axes.get(name, 128) for name in ("x", "y", "rx", "ry")] + [axes.get(name, 0) for name in ("left", "right")]
    return {"id": 1, "command": "report", "report": [buttons & 255, buttons >> 8, *values, hat][:size]}


def delay(ms):
    return {"id": 1, "command": "delay", "duration": ms}


for number, (name, vid, pid, right_stick, triggers) in enumerate(CONTROLLERS, 1):
    size = 9 if triggers else 6
    # Android sets the new device up before it reads its reports
    steps = [{"id": 1, "command": "register", "name": name, "vid": vid, "pid": pid, "bus": "usb",
              "descriptor": list(descriptor(right_stick, triggers))}, delay(3000), report(size), delay(500)]
    moves = [{axis: end} for axis in ("x", "y", "rx", "ry") for end in (0, 255)]
    if triggers:
        moves += [{"left": 255}, {"right": 255}] + [{"hat": HAT[direction]} for direction in ("up", "right", "down", "left")]
    for move in moves:
        steps += [report(size, **move), delay(250), report(size), delay(250)]
    # the end of the command unplugs it with A down
    steps += [report(size, buttons=1), delay(1500)]
    with open(f"{sys.argv[1]}/{number}.json", "w") as out:
        out.write("\n".join(json.dumps(step) for step in steps) + "\n")
PY
for controller in 1 2 3; do
    adb push "$DIR/$controller.json" /data/local/tmp/gamepad.json
    echo "android-gamepad: controller $controller"
    adb shell hid /data/local/tmp/gamepad.json
    sleep 3
done
