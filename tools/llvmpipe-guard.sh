# shellcheck shell=bash
# Sourced by what starts a program that draws with Mesa's software drivers in the images: preloads their guard
# against llvmpipe freeing a fence another of its threads still uses (#1634, docker/llvmpipe-guard/guard.c).
# JASPER_LLVMPIPE_GUARD names it; empty outside the images, and in a sanitizer run (tools/build.sh,
# tools/run-sanitizer-tests.sh), whose runtime must load first. The dynamic loader only warns about a library
# it cannot find: a missing one fails here.
if [[ -n "${JASPER_LLVMPIPE_GUARD:-}" && " ${LD_PRELOAD:-} " != *" $JASPER_LLVMPIPE_GUARD "* ]]; then
    [[ -r "$JASPER_LLVMPIPE_GUARD" ]] || { echo "no llvmpipe guard at $JASPER_LLVMPIPE_GUARD (JASPER_LLVMPIPE_GUARD)" >&2; exit 2; }
    export LD_PRELOAD="$JASPER_LLVMPIPE_GUARD${LD_PRELOAD:+ $LD_PRELOAD}"
fi
