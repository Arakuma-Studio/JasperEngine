#!/usr/bin/env bash
# tools/ci/llvmpipe_watch.sh <executable-name> [seconds]: a measurement trial's probe (the draft PR of
# ci/trial-llvmpipe-single-thread, not for merging). Every <seconds> (default 15) until it is stopped, looks at
# each live process whose executable is named <executable-name>: LP_NUM_THREADS in its own environment
# (/proc/<pid>/environ) and how many rasterizer threads llvmpipe started in it (threads named llvmpipe-<k>).
# Stopped (SIGTERM, SIGINT), it prints one line: the processes seen, the LP_NUM_THREADS values they had and
# the most llvmpipe threads one of them had. Runs in the image beside the tests; never fails.
set -uo pipefail
[[ $# -ge 1 ]] || { echo "usage: tools/ci/llvmpipe_watch.sh <executable-name> [seconds]" >&2; exit 2; }
name="$1"
interval="${2:-15}"
declare -A seen=() values=()
most=0
samples=0
report() {
    local found="${!values[*]}"
    echo "llvmpipe-watch: $name: ${#seen[@]} processes over $samples samples; LP_NUM_THREADS in their environment: ${found:-none seen}; most llvmpipe threads in one: $most"
    exit 0
}
trap report TERM INT
while :; do
    samples=$((samples + 1))
    for dir in /proc/[0-9]*; do
        exe="$(readlink "$dir/exe" 2> /dev/null)" || continue
        [[ "${exe##*/}" == "$name" ]] || continue
        pid="${dir#/proc/}"
        value="$(tr '\0' '\n' < "$dir/environ" 2> /dev/null | sed -n 's/^LP_NUM_THREADS=//p')"
        [[ -n "${seen[$pid]:-}" ]] || values["${value:-unset}"]=1
        seen[$pid]=1
        threads="$(cat "$dir"/task/*/comm 2> /dev/null | grep -c '^llvmpipe-')"
        (( threads > most )) && most=$threads
    done
    sleep "$interval" &
    wait $!
done
