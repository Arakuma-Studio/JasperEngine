# The container of docs/specs/S102-prebuilt-engine-library.md AC4: CMake, Ninja and Python, and no compiler,
# assembler or linker at all, so a build that succeeds in it used only the pinned Linux toolchain mounted at
# run time (tools/toolchains/check_nocompiler.sh). CMake is docker/linux.Dockerfile's pinned Kitware release.
FROM ubuntu:22.04@sha256:b000e69a50ff940390233025e7a337fb8469b509e2334fa4d018ac30f3e18cdb

ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        ninja-build python3 git ca-certificates wget gpg zstd file \
    && wget --tries=5 --waitretry=10 --timeout=60 --retry-connrefused -qO- https://apt.kitware.com/keys/kitware-archive-latest.asc \
        | gpg --dearmor -o /usr/share/keyrings/kitware-archive-keyring.gpg \
    && echo 'deb [signed-by=/usr/share/keyrings/kitware-archive-keyring.gpg] https://apt.kitware.com/ubuntu/ jammy main' \
        > /etc/apt/sources.list.d/kitware.list \
    && apt-get update && apt-get install -y --no-install-recommends \
        cmake=4.4.5-0kitware1ubuntu22.04.1 cmake-data=4.4.5-0kitware1ubuntu22.04.1 \
    && rm -rf /var/lib/apt/lists/* \
    && git config --system --add safe.directory '*' \
    && for tool in gcc g++ cc c++ cpp clang clang++ as ld ld.bfd ld.gold ld.lld; do \
           if command -v "$tool"; then echo "nocompiler: $tool is installed" >&2; exit 1; fi; \
       done
