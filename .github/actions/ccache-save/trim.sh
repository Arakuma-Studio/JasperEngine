#!/usr/bin/env bash
# ccache-save's work (action.yml): prints the run's ccache statistics, evicts every entry the run neither
# used nor wrote (a hit refreshes an entry's mtime), so what remains is the lane's working set, and decides
# whether to save it: on push to main or a schedule, when the run wrote something, after cutting it to the
# lane's cap, recompressing it smaller and zeroing the statistics (the next run's are then its own). The
# build itself runs without a cap (ccache-restore): a cleanup in the middle of a build evicts the restored
# entries it has not reached yet, and every miss after that evicts more.
#
#   LANE=<lane> EVENT=<event> REF=<ref> [JOB_STATUS=<job.status>] [ADVISORY_SEED=true] .github/actions/ccache-save/trim.sh
#
# A Namespace cache volume (ccache-restore's JASPER_CCACHE_VOLUME) is trimmed and cut the same way, in
# place: Namespace commits the volume as the job ends, from the jobs of a push and of the merge queue
# (tools/ci/plan_lanes.py namespace_labels; the queue builds what main gets next, and its Actions-cache
# entries, scoped to its own branch, would reach no other run, so off a volume it saves nothing). A job
# that failed or was cancelled (JOB_STATUS) keeps its volume whole, only cut to the cap: its working set
# lacks what the build did not reach, all of it when a step before the build failed, and Namespace
# commits a job whose runner exits cleanly, a failed one too. On a push, and in ci.yml's advisory run on
# main and cache-seeds.yml where the lane asks for it (ADVISORY_SEED: what a push does not build), the volume's most recently
# used files that fit the entry's cap (max-size; seed.py) are also uploaded, as the lane's Actions-cache
# entry, when that entry, the seed of an empty volume and of a run on GitHub's runners (ccache-restore), is
# missing or SEED_MAX_AGE old; `gh` lists the entries. What is kept names the run that kept it (SAVED_BY,
# which ccache-restore prints).
# A read-only cache (ccache-restore's JASPER_CCACHE_READONLY: a CI lane's, which the nightly reads) gets
# its statistics printed and nothing else: no eviction, cut or save.
#
# Run from the repository root after ccache-restore. Writes save=true|false to $GITHUB_OUTPUT.
set -euo pipefail

stop_proxy() {
    if [[ -n "${JASPER_CCACHE_PROXY_PID:-}" ]]; then
        kill "$JASPER_CCACHE_PROXY_PID" 2> /dev/null || true
    fi
}
trap stop_proxy EXIT

DIR=build/.cache/ccache
# (macOS and Windows: the volume's own directory; Linux binds it at DIR, which its image mounts)
[[ "${JASPER_CCACHE_VOLUME:-}" == 1 && "$RUNNER_OS" != Linux ]] && DIR="$CCACHE_DIR"
# the level a saved entry is recompressed to (below)
RECOMPRESS_LEVEL=9
# a volume's Actions-cache seed older than this (s) is replaced: a lost volume restarts from at most a day
# of changes, for one upload a day per lane
SEED_MAX_AGE=86400
# (ccache leaves files at its top level alone: it works in its 16 subdirectories)
SAVED_BY=saved-by.txt
out() { echo "save=$1" >> "${GITHUB_OUTPUT:-/dev/stdout}"; }
# bytes of a ccache size (0.95G, 1Gi, a bare number in G as ccache reads it), empty when unreadable
bytes() {
    awk -v s="$1" 'BEGIN {
        if (!match(s, /^[0-9.]+/)) exit
        n = substr(s, 1, RLENGTH); u = substr(s, RLENGTH + 1)
        m["k"] = 1e3; m["M"] = 1e6; m["G"] = 1e9; m["T"] = 1e12; m[""] = 1e9
        m["Ki"] = 2^10; m["Mi"] = 2^20; m["Gi"] = 2^30; m["Ti"] = 2^40
        if (u in m) printf "%.0f\n", n * m[u] }'
}

# which run made what main keeps: a restore that came up empty or older than the pushes before it (6 of 105
# volume restores, 2026-11-28) could not be traced to one
saved_by() {
    printf 'run %s attempt %s (%s %s), commit %s, lane %s, %s%s\n' "${GITHUB_RUN_ID:-?}" "${GITHUB_RUN_ATTEMPT:-?}" \
        "${GITHUB_WORKFLOW:-?}" "$EVENT" "${GITHUB_SHA:-?}" "$LANE" "$(date -u +%Y-%m-%dT%H:%M:%SZ)" "${1:-}"
}

# whether the seed in <dir> keeps the repository's Actions cache within SEED_LIMIT_GB (none: no check), without
# the lane's older entries, which prune.sh deletes right after the save. Past what GitHub gives free the cache
# costs money or, once the organization's budget for it is spent, every save is refused, main's lanes' too
seed_fits() {
    [[ -n "${SEED_LIMIT_GB:-}" ]] || return 0
    local used size
    used="$(gh cache list --repo "${GITHUB_REPOSITORY:-}" --limit 1000 --json key,sizeInBytes \
        --jq "map(select(.key | test(\"^ccache-$LANE-[^-]+-[0-9]+-[0-9]+\$\") | not) | .sizeInBytes) | add // 0" 2>&1)"
    [[ "$used" =~ ^[0-9]+$ ]] || { echo "ccache-save: the Actions cache's size could not be read ($used)"; return 1; }
    size="$(( $(du -sk "$1" | cut -f1) * 1024 ))"
    awk -v used="$used" -v size="$size" -v limit="$SEED_LIMIT_GB" 'BEGIN {
        fits = used + size <= limit * 1e9
        printf "ccache-save: the Actions cache holds %.2f GB of other entries, this seed %.2f GB, the limit is %s GB: %s\n",
            used / 1e9, size / 1e9, limit, fits ? "it fits" : "no room"
        exit !fits }'
}

if [[ -z "${JASPER_CCACHE_LANE:-}" ]]; then
    echo "ccache-save: ccache-restore did not run"; out false; exit 0
fi
if [[ "$JASPER_CCACHE_LANE" != "$LANE" ]]; then
    echo "::error::ccache-save: lane $LANE, but ccache-restore ran for '$JASPER_CCACHE_LANE'"; exit 1
fi

# an overflow runner's own cache (ccache-restore): capped by CCACHE_MAXSIZE as it builds, kept whole,
# never saved (the run-start eviction below would empty it of every other job's entries)
if [[ "${JASPER_CCACHE_LOCAL:-}" == 1 ]]; then
    ccache --show-stats | grep -E 'Hits|Misses|Cache size' || true
    echo "ccache-save: the runner's own cache at $CCACHE_DIR: kept, not saved"; out false; exit 0
fi

# ccache of the lane: the runner's on Windows and macOS (ccache-restore installs it), the lane's build
# image's on Linux, whose runner has none (and whose ccache wrote the entries); CAP is its max size
CAP=0
# the cache's size in bytes by ccache's count
cache_bytes() { run_ccache --print-stats | awk '$1 == "cache_size_kibibyte" { printf "%.0f\n", $2 * 1024 }'; }
run_ccache() {
    if [[ "$RUNNER_OS" == Linux ]]; then
        [[ -n "${JASPER_DOCKER_IMAGE:-}" ]] || { echo "ccache-save: no build image to run ccache in"; return 1; }
        docker run --rm --user "$(id -u):$(id -g)" -v "$PWD/$DIR:/ccache" -e CCACHE_DIR=/ccache \
            -e CCACHE_MAXSIZE="$CAP" "$JASPER_DOCKER_IMAGE" ccache "$@"
    else
        CCACHE_MAXSIZE="$CAP" ccache "$@"
    fi
}

if [[ "${JASPER_CCACHE_READONLY:-}" == 1 ]]; then
    echo "ccache-save: read-only, the $LANE lane's cache: restored $JASPER_CCACHE_RESTORED_SIZE, nothing trimmed or saved; this run's statistics:"
    run_ccache --show-stats --verbose || echo "ccache-save: ccache did not run"
    out false; exit 0
fi

save=false
kept=false   # whether this run's cache is kept (a volume Namespace commits, or an entry)
if [[ "$EVENT" == schedule || ( "$EVENT" == push && "$REF" == refs/heads/main ) \
    || ( "$EVENT" == merge_group && "${JASPER_CCACHE_VOLUME:-}" == 1 ) ]]; then
    kept=true
    # an object or manifest written since the restore (ccache rewrites its stats files on every hit)
    new="$(find "$DIR" -type f -newer "$JASPER_CCACHE_MARKER" ! -name stats ! -name '*.lock' \
        ! -name ccache.conf ! -path "$DIR/tmp/*" -print -quit 2> /dev/null || true)"
    if [[ -n "$new" ]]; then save=true; else echo "ccache-save: nothing new since the restore"; fi
else
    echo "ccache-save: $EVENT runs restore only"
fi

echo "ccache-save: restored $JASPER_CCACHE_RESTORED_SIZE; this run's statistics:"
run_ccache --show-stats --verbose || { echo "ccache-save: ccache did not run; nothing saved"; out false; exit 0; }
du -sh "$DIR"

whole=""   # the job's status when a volume it ended without success is kept whole (above)
if [[ "${JASPER_CCACHE_VOLUME:-}" == 1 ]]; then
    # Namespace cache volumes have 20 GiB and hold multiple recent commits' working sets (plus
    # editor-tests objects when a merge_group builds with EDITOR_TESTS_BUILD=0). Never run
    # --evict-older-than on a volume: only prune by LRU when over the volume cap below.
    if [[ "$kept" == true && -n "${JOB_STATUS:-}" && "$JOB_STATUS" != success ]]; then
        whole="$JOB_STATUS"
        echo "ccache-save: the job's status is $JOB_STATUS: the volume keeps what it restored and what the run added, cut to $JASPER_CCACHE_CAP at most"
    else
        echo "ccache-save: Namespace volume keeps multi-commit cache, cap $JASPER_CCACHE_CAP:"
        du -sh "$DIR"
    fi
else
    # Actions-cache entry: evict unused entries so the uploaded archive stays small.
    # (one second more: an entry touched in the restore's second stays)
    age=$(( $(date +%s) - JASPER_CCACHE_START + 1 ))
    run_ccache --evict-older-than "${age}s" > /dev/null || { echo "ccache-save: eviction failed; nothing saved"; out false; exit 0; }
    echo "ccache-save: the run's working set (entries used or written), cap $JASPER_CCACHE_CAP:"
    du -sh "$DIR"
fi

if [[ "$save" == true ]]; then
    # only a working set over the cap is cut: ccache's cleanup holds each of its 16 subdirectories to a
    # 16th of the cap and cuts one over that to 80 % of it, so under the cap it still evicted the
    # fullest subdirectories' entries, which the next run missed (linux, 0.85 GB under a 0.95G cap: 240
    # of 5,312 objects went, and the next build of the same commit missed 238 of its 5,284 compiles)
    used="$(cache_bytes)"
    cap="$(bytes "$JASPER_CCACHE_CAP")"
    CAP="$JASPER_CCACHE_CAP"
    if [[ -n "$used" && -n "$cap" ]] && (( used <= cap )); then
        echo "ccache-save: the working set is within the cap; nothing cut"
    else
        # the oldest-used entries go first
        run_ccache --cleanup > /dev/null \
            || { echo "ccache-save: the cut to $JASPER_CCACHE_CAP failed; nothing saved"; out false; exit 0; }
    fi
    if [[ "${JASPER_CCACHE_VOLUME:-}" == 1 ]]; then
        # Skip --recompress 9 on Namespace volumes (20 GiB NVMe): saves 15-30s on every merge_group/push.
        run_ccache --zero-stats > /dev/null \
            || { echo "ccache-save: zeroing the statistics failed; nothing saved"; out false; exit 0; }
        du -sh "$DIR"
        echo "ccache-save: kept on the Namespace cache volume, which Namespace commits as the job ends"
        save=false
    else
        # zstd level 9 instead of the level 1 a build writes: 14 % smaller (a linux entry's 296 MB: 255 MB,
        # 23 s on 2 CPUs; level 19, 22 % in 277 s), room in the repository's budget for every lane's entry
        # (docs/testing.md "CI"). After the cut: ccache 4.5 gives each rewritten file a new mtime,
        # which would lose the order the cut evicts by. A hit decompresses at the same speed
        run_ccache --recompress "$RECOMPRESS_LEVEL" > /dev/null \
            || { echo "ccache-save: recompressing failed; nothing saved"; out false; exit 0; }
        run_ccache --zero-stats > /dev/null \
            || { echo "ccache-save: zeroing the statistics failed; nothing saved"; out false; exit 0; }
        du -sh "$DIR"
        echo "ccache-save: saving"
    fi
fi

if [[ "$kept" == true && ( "$save" == true || "${JASPER_CCACHE_VOLUME:-}" == 1 ) ]]; then
    saved_by "${whole:+, untrimmed: the job $whole}" > "$DIR/$SAVED_BY"
    echo "ccache-save: kept by $(cat "$DIR/$SAVED_BY")"
fi

# (main's only: the nightly's own volumes keep no Actions-cache entry, which would crowd CI's out)
if [[ "${JASPER_CCACHE_VOLUME:-}" == 1 && "$REF" == refs/heads/main && ( "$EVENT" == push || "${ADVISORY_SEED:-}" == true ) ]]; then
    seed=false
    # the newest entry's age in seconds, empty when there is none
    age="$(gh cache list --repo "${GITHUB_REPOSITORY:-}" --ref "$REF" --key "${JASPER_CCACHE_PREFIX:-}" --sort created_at \
        --order desc --limit 1 --json createdAt \
        --jq '.[0].createdAt // "" | if . == "" then "" else now - (sub("\\.[0-9]+"; "") | fromdateiso8601) | floor end' 2>&1)" \
        || { echo "ccache-save: the Actions cache could not be listed ($age); no seed"; age=fail; }
    if [[ -z "$age" ]]; then
        echo "ccache-save: the Actions cache holds no seed of ${JASPER_CCACHE_PREFIX:-}"; seed=true
    elif [[ "$age" =~ ^[0-9]+$ ]] && (( age >= SEED_MAX_AGE )); then
        echo "ccache-save: the lane's seed is $(( age / 3600 )) h old"; seed=true
    elif [[ "$age" =~ ^[0-9]+$ ]]; then
        echo "ccache-save: the lane's seed is $(( age / 3600 )) h old: kept"
    elif [[ "$age" != fail ]]; then
        echo "ccache-save: the Actions cache listed no age ($age); no seed"
    fi
    # (a volume that came up empty holds the seed itself: without a build of its own it has nothing newer)
    if [[ "$seed" == true && "${JASPER_CCACHE_SEED:-}" == 1 \
        && -z "$(find "$DIR" -mindepth 2 -type f -newer "$JASPER_CCACHE_MARKER" -print -quit 2> /dev/null)" ]]; then
        echo "ccache-save: the volume was empty and this run compiled nothing: no seed"; seed=false
    fi
    if [[ "$seed" == true ]]; then
        cap="$(bytes "${JASPER_CCACHE_ENTRY_CAP:-}")"
        # the entry's path, part of its version: every OS restores it there. Linux has the volume bound on it,
        # which nothing reads after this (Namespace commits the volume, not the mount); rmdir, so that a
        # volume still there is never deleted
        entry=build/.cache/ccache
        copy="$entry-seed"
        py=python3
        # (run, not only found: Windows has a python3 that only opens its store)
        python3 -c '' > /dev/null 2>&1 || py=python
        rm -rf "$copy" && mkdir -p "$copy"
        if [[ -z "$cap" ]] || ! copied="$("$py" -I "$(dirname "${BASH_SOURCE[0]}")/seed.py" "$DIR" "$copy" "$cap")"; then
            echo "ccache-save: nothing copied under the Actions-cache cap ${JASPER_CCACHE_ENTRY_CAP:-?} (${copied:-no output}): no seed"
        elif ! seed_fits "$copy"; then
            echo "ccache-save: no seed"
        elif [[ "$RUNNER_OS" == Linux ]] && ! { sudo umount "$entry" && rmdir "$entry"; }; then
            echo "ccache-save: the volume could not be unmounted from $entry: no seed"
        else
            rm -rf "$entry" && mv "$copy" "$entry"
            saved_by > "$entry/$SAVED_BY"
            # ccache counts the copy's files (its statistics stayed behind); no cap: nothing is cut
            DIR="$entry"
            CAP=0
            CCACHE_DIR="$PWD/$entry" run_ccache --cleanup > /dev/null || echo "ccache-save: ccache did not count the seed"
            echo "ccache-save: saving $copied as the lane's Actions-cache seed"
            save=true
        fi
        rm -rf "$copy"
    fi
fi
out "$save"
