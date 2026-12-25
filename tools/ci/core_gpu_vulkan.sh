#!/usr/bin/env bash
# The core tests' GPU suites on Vulkan in the runtime image, whose Mesa the exported players run on in CI
# (docker/runtime.Dockerfile; the build image, which unit-tests uses, has an older one): a shader that only
# the newer llvmpipe gets wrong passed every other lane (#1617, #1620).
#
#   GRAPHIC_BACKEND=vulkan UNIT_SUITE=core RUN=0 tools/build.sh unit-tests
#   tools/build.sh exec runtime tools/ci/core_gpu_vulkan.sh [--gtest_filter=...]
#
# PARALLEL processes at a time (default: half the CPUs, each with 2 llvmpipe threads), whole suites in each;
# a crash is named by the test it was in. Fails on a failed, crashed or skipped test, when fewer than
# MIN_TESTS ran (default 1000, 1 with a filter of your own), and when a process drew on anything but
# llvmpipe through Vulkan. Results: build/test-results/core-vulkan-runtime-<k>.xml, the output beside them.
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/../.."
binary=build/linux/core-tests-vulkan/tests/core/jasperengine-core-tests
[[ -x "$binary" ]] || { echo "no $binary: build it first (see the top of $0)" >&2; exit 2; }
filter='--gtest_filter=*Gpu*:*Golden*:*Render*'
min="${MIN_TESTS:-1000}"
if [[ $# -gt 0 ]]; then
    filter="$1"
    min="${MIN_TESTS:-1}"
fi
parallel="${PARALLEL:-$(( ($(nproc) + 1) / 2 ))}"
icd=(/usr/share/vulkan/icd.d/lvp_icd*.json)
export VK_ICD_FILENAMES="${icd[0]}"

results=build/test-results
log="$results/core-vulkan-runtime.txt"
mkdir -p "$results"
rm -f "$results"/core-vulkan-runtime*
echo "Mesa $(dpkg-query -W -f '${Version}' mesa-vulkan-drivers), $parallel processes at a time"
status=0
python3 -I tools/ci/unit_split.py run --binary "$binary" --result-prefix "$results/core-vulkan-runtime" \
    --parallel "$parallel" --shards "$((parallel * 4))" --timings tools/ci/unit-timings.json \
    --min-tests "$min" --max-skipped 0 --xvfb --lp-threads 2 --timeout "${TIMEOUT:-1800}" -- "$filter" 2>&1 | tee "$log" || status=1

# the device of every process, as the engine logs it
drivers="$(grep -ao 'Graphics: .*' "$log" | sort | uniq -c || true)"
echo "Devices (processes, driver):"
echo "${drivers:-  none}"
if [[ -z "$drivers" ]] || grep -v 'Graphics: Vulkan;.*llvmpipe' <<< "$drivers"; then
    echo "::error::the core GPU suites must run on llvmpipe through Vulkan"
    status=1
fi
exit "$status"
