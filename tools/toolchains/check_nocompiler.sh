#!/usr/bin/env bash
# AC4 of docs/specs/S102-prebuilt-engine-library.md: a Linux player built in a container with no system compiler
# at all (tools/toolchains/nocompiler/Dockerfile), with only the pinned toolchain, which proves the sysroot holds
# everything the engine's Linux link needs. The runtime goes into <players-dir> like tools/build.sh players'.
#
#   tools/toolchains/check_nocompiler.sh <toolchain dir> [<backend> [<flavour> [<variant> [<players-dir>]]]]
#
#   toolchain dir  an install of the description file's toolchain (linux_toolchain.py install)
#   defaults       glcore release full build/players-nocompiler
# JOBS caps the build's parallelism.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
[[ $# -ge 1 && -d "$1" ]] || { sed -n '2,10p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//' >&2; exit 2; }
TOOLCHAIN="$(cd "$1" && pwd)"
BACKEND="${2:-glcore}" FLAVOUR="${3:-release}" VARIANT="${4:-full}" PLAYERS="${5:-build/players-nocompiler}"
IMAGE="$(docker build -q -t jasperengine/nocompiler -f "$ROOT/tools/toolchains/nocompiler/Dockerfile" "$ROOT/tools/toolchains/nocompiler")"
mkdir -p "$ROOT/build"
JOBS_FLAG=()
[[ -n "${JOBS:-}" ]] && JOBS_FLAG=(--jobs "$JOBS")
docker run --rm --user "$(id -u):$(id -g)" -v "$ROOT:/src" -v "$TOOLCHAIN:/toolchain:ro" -w /src \
    -e JASPER_LINUX_TOOLCHAIN_DIR=/toolchain -e HOME=/tmp "$IMAGE" bash -euo pipefail -c '
        for tool in gcc g++ cc c++ cpp as ld; do
            if command -v "$tool"; then echo "check_nocompiler: $tool is installed: not the container AC4 needs" >&2; exit 1; fi
        done
        echo "check_nocompiler: no system compiler, assembler or linker; building with $(/toolchain/bin/clang --version | head -1)"
        tree=build/players-build/nocompiler-linux-x64-'"$BACKEND-$FLAVOUR-$VARIANT"'
        rm -rf "$tree"
        tools/players/build_linux_player.sh '"${JOBS_FLAG[*]}"' --variant '"$VARIANT"' '"$BACKEND $FLAVOUR"' "$tree" '"$PLAYERS"'
        # the compiler and linker that made it: the pinned Clang and lld (the sysroot's glibc and libgcc
        # start files keep their own GCC lines)
        comment="$(/toolchain/bin/llvm-readelf -p .comment "$tree/jasperengine-player")"
        echo "$comment"
        grep -q "clang version '"$(python3 -I -c 'import json; print(json.load(open("tools/toolchains/linux-clang.json"))["llvm_version"])')"'" <<< "$comment"
        grep -q "Linker: LLD" <<< "$comment"
        rm -rf "$tree"
    '
echo "check_nocompiler: built $PLAYERS/linux-x64-$BACKEND-$FLAVOUR with only the pinned toolchain"
