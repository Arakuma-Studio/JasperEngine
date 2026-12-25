#!/usr/bin/env bash
# Builds and installs the llvmpipe guard (guard.c) in an image that has a C compiler, Mesa's software
# drivers and the EGL and GL headers, and fails the image when the guard does not do its work with the
# image's Mesa: a driver of another name, or one that destroys its fences another way.
#   install.sh <where the library goes>
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
guard="$1"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
gcc -O2 -Wall -Werror -shared -fPIC -o "$guard" guard.c -ldl -lpthread
gcc -O2 -Wall -Werror -shared -fPIC -o "$work/probe.so" probe.c -ldl -lpthread
gcc -O2 -Wall -Werror -o "$work/scenes" scenes.c -lEGL -lGL -ldl -lpthread
export LIBGL_ALWAYS_SOFTWARE=1 LP_NUM_THREADS=4

# a count the program printed, -1 when it did not get there
value() { local n; n="$(sed -n "s/.*$2=\([0-9]*\).*/\1/p" <<< "$1" | tail -1)"; echo "${n:--1}"; }
fail() { echo "llvmpipe guard: $1" >&2; exit 1; }

# Both draw until they have met the race, up to 2 minutes: how often a scene does depends on the machine.
# without the guard: the probe sees fences destroyed while held. The damaged heap may end the program
# before it prints: that is the bug too
status=0
bare="$(LD_PRELOAD="$work/probe.so" "$work/scenes" 120 held 2>&1)" || status=$?
echo "without the guard: exit $status, $bare"
(( status >= 128 || $(value "$bare" held) > 0 )) \
    || fail "this Mesa freed no fence while it was held: if it has the fix of #1634, the guard can go; if not, probe.c no longer meets the race"
# with it: none, and the guard says it waited
guarded="$(LD_PRELOAD="$guard $work/probe.so" "$work/scenes" 120 waited 2>"$work/err")" || fail "the program failed with the guard: $guarded $(tail -3 "$work/err")"
waited="$(grep -c '^\[llvmpipe guard\]' "$work/err" || true)"
echo "with the guard: $guarded, waited $waited times"
[[ "$(value "$guarded" held)" == 0 ]] || fail "a fence was still freed while held"
(( waited > 0 )) || fail "it never waited: is the driver's library still named as in guard.c?"
# a held mutex destroyed by the program itself is not the guard's business
own="$(LD_PRELOAD="$guard $work/probe.so" "$work/scenes" 1 own 2>/dev/null)"
[[ "$(value "$own" held)" == 1 ]] || fail "the program's own held mutex was not left alone: $own"
echo "ok: $guard"
