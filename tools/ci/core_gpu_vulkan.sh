#!/usr/bin/env bash
# The core tests' GPU suites on Vulkan in the runtime image, whose Mesa the exported players run on in CI
# (docker/runtime.Dockerfile; the build image, which unit-tests uses, has an older one): a shader that only
# the newer llvmpipe gets wrong passed every other lane (#1617, #1620).
#
#   GRAPHIC_BACKEND=vulkan UNIT_SUITE=core RUN=0 tools/build.sh unit-tests
#   tools/build.sh exec runtime tools/ci/core_gpu_vulkan.sh [--gtest_filter=...]
#
# PARALLEL processes at a time (default: half the CPUs, each with 2 llvmpipe threads); a crash is named by the
# test it was in. Fails on a failed, crashed or skipped test, when too few tests ran (a filter
# that matches nothing), and when a process drew on anything but llvmpipe through Vulkan.
# Results: build/test-results/core-vulkan-runtime-*.xml, the output in core-vulkan-runtime.txt.
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/../.."
binary=build/linux/core-tests-vulkan/tests/core/jasperengine-core-tests
[[ -x "$binary" ]] || { echo "no $binary: build it first (see the top of $0)" >&2; exit 2; }
parallel="${PARALLEL:-$(( ($(nproc) + 1) / 2 ))}"
icd=(/usr/share/vulkan/icd.d/lvp_icd*.json)
export VK_ICD_FILENAMES="${icd[0]}"

results=build/test-results
log="$results/core-vulkan-runtime.txt"
mkdir -p "$results"
rm -f "$results"/core-vulkan-runtime*
echo "Mesa $(dpkg-query -W -f '${Version}' mesa-vulkan-drivers), $parallel processes at a time"
status=0
run() { # <name> <min tests> <test args...>: its results in core-vulkan-runtime-<name>-<k>.xml
    local name="$1" min="$2"
    shift 2
    python3 -I tools/ci/unit_split.py run --binary "$binary" --result-prefix "$results/core-vulkan-runtime-$name" \
        --parallel "$parallel" --shards "$((parallel * 4))" --timings tools/ci/unit-timings.json --min-tests "$min" \
        --max-skipped 0 --xvfb --lp-threads 2 --timeout "${TIMEOUT:-1800}" -- "$@" 2>&1 | tee -a "$log" || status=1
}
if [[ $# -gt 0 ]]; then
    run chosen 1 "$@"
else
    # alone it is split by its tests: a third of the whole run, in one process it held an idle machine for minutes
    run atmosphere 30 '--gtest_filter=AtmosphereGpu.*'
    run suites 1000 '--gtest_filter=*Gpu*:*Golden*:*Render*-AtmosphereGpu.*'
fi

# the device of every process, as the engine logs it
drivers="$(grep -ao 'Graphics: .*' "$log" | sort | uniq -c || true)"
echo "Devices (processes, driver):"
echo "${drivers:-  none}"
if [[ -z "$drivers" ]] || grep -v 'Graphics: Vulkan;.*llvmpipe' <<< "$drivers"; then
    echo "::error::the core GPU suites must run on llvmpipe through Vulkan"
    status=1
fi
exit "$status"
