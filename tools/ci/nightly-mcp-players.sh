#!/usr/bin/env bash
# The release's Linux player runtimes for the nightly's MCP shards (.github/workflows/nightly.yml mcp,
# tools/ci/mcp_shard.sh MCP_RELEASE_PLAYERS): the archives build-release.yml's players-linux job built
# from the same commit, so the shards' export tests run games on those instead of compiling their own
# (tools/mcp/build_cache.py JASPER_MCP_RELEASE_PLAYERS installs and takes them). One archive per runtime id
# (default linux-x64-glcore-release; the full runtime only, no module variant):
#
#   tools/ci/nightly-mcp-players.sh run <run id> <version> <dir> [<runtime id>...]
#       that run's player-full-<flavour>-linux-<backend> (else player-archives-linux-<backend>) artifacts, waited for
#   tools/ci/nightly-mcp-players.sh published <version> <dir> [<runtime id>...]
#       the published release <version> (the nightly job's decide found it is of this commit), each file
#       checked against its SHA256SUMS
#
# <dir>/pending lists the ids at once; <dir>/status.json is written last, whatever happened:
# {"version", "from", "archives": {<id>: "archives/<file>"}, "why"}, an id it could not fetch left out
# and "why" saying so. A run's artifact is waited for until it is there, its Players (Linux <backend>)
# job ended without it, or MCP_PLAYERS_WAIT_MINUTES passed (default 60: the full one comes about 20 min into the
# job, and a shard that falls back to its own build still ends inside its 180; polled every
# MCP_PLAYERS_POLL seconds, default 30). gh on the host (GITHUB_REPOSITORY, GH_TOKEN). Exit 0 with
# status.json written (an archive missing is the tests' fallback, a build, not a failure), 2 on bad arguments.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"

usage() { sed -n '2,20p' "${BASH_SOURCE[0]}" | sed 's/^# \{0,1\}//' >&2; exit 2; }
say() { echo "nightly-mcp-players: $*" >&2; }

[[ $# -ge 3 ]] || usage
MODE="$1"
shift
case "$MODE" in
run)
    [[ $# -ge 3 && "$1" =~ ^[0-9]+$ ]] || usage
    RUN="$1"
    shift ;;
published) ;;
*) usage ;;
esac
VERSION="$1" DIR="$2"
shift 2
[[ "$VERSION" =~ ^[A-Za-z0-9][A-Za-z0-9._+-]*$ ]] || usage
IDS=("$@")
[[ ${#IDS[@]} -gt 0 ]] || IDS=(linux-x64-glcore-release)
for id in "${IDS[@]}"; do
    [[ "$id" =~ ^linux-x64-(glcore|gles3|vulkan)-(release|development)$ ]] || { say "not a Linux runtime id: $id"; usage; }
done
REPO="${GITHUB_REPOSITORY:?GITHUB_REPOSITORY (owner/name) names the repository}"

rm -rf "$DIR"
mkdir -p "$DIR/archives"
printf '%s\n' "${IDS[@]}" > "$DIR/pending.new"
mv "$DIR/pending.new" "$DIR/pending"
WHY=()
FROM="$MODE${RUN:+ $RUN}"

# status.json, on every exit: the runner's tests wait for it
write_status() {
    python3 -I - "$DIR" "$VERSION" "$FROM" "${WHY[*]-}" <<'PYSTATUS'
import json, os, sys
directory, version, source, why = sys.argv[1:5]
archives = {}
for name in sorted(os.listdir(os.path.join(directory, "archives"))):
    prefix, suffix = "jasperengine-player-", f"-{version}.zip"
    if name.startswith(prefix) and name.endswith(suffix):
        archives[name[len(prefix):-len(suffix)]] = f"archives/{name}"
status = {"version": version, "from": source, "archives": archives, "why": why}
with open(os.path.join(directory, "status.json.new"), "w") as f:
    json.dump(status, f, indent=1, sort_keys=True)
os.replace(os.path.join(directory, "status.json.new"), os.path.join(directory, "status.json"))
print(f"nightly-mcp-players: {len(archives)} runtime(s) of {version} ({source}): {', '.join(archives) or 'none'}"
      + (f"; {why}" if why else ""), file=sys.stderr)
PYSTATUS
}
trap write_status EXIT

backend_of() { local rest="${1#linux-x64-}"; echo "${rest%-*}"; }

# the artifact's (or the release's) archive of the id, moved into archives/
take() {
    local id="$1" from="$2" file="jasperengine-player-$1-$VERSION.zip"
    if [[ -f "$from/$file" ]]; then
        mv "$from/$file" "$DIR/archives/"
    else
        WHY+=("$id: no $file in $from")
    fi
}

case "$MODE" in
run)
    WAIT="${MCP_PLAYERS_WAIT_MINUTES:-60}" POLL="${MCP_PLAYERS_POLL:-30}"
    [[ "$WAIT" =~ ^[0-9]+$ && "$POLL" =~ ^[0-9]+$ ]] || usage
    deadline=$(( $(date +%s) + WAIT * 60 ))
    left=("${IDS[@]}")
    while [[ ${#left[@]} -gt 0 ]]; do
        have="$(gh api "repos/$REPO/actions/runs/$RUN/artifacts" --paginate \
            --jq '.artifacts[] | select(.expired | not) | .name' 2>/dev/null || true)"
        # "<name>\t<status>\t<conclusion>" of the run's jobs (a reusable workflow's carry the caller's prefix)
        jobs="$(gh api "repos/$REPO/actions/runs/$RUN/jobs" --paginate \
            --jq '.jobs[] | "\(.name)\t\(.status)\t\(.conclusion // "")"' 2>/dev/null || true)"
        still=()
        for id in "${left[@]}"; do
            # the job's full runtime of the flavour, uploaded alone as soon as it is built (26 MB, about 20 min into
            # the job), else the backend's whole artifact (every flavour and variant, 1.5 GB, at the job's end)
            backend="$(backend_of "$id")" name=""
            for candidate in "player-full-${id##*-}-linux-$backend" "player-archives-linux-$backend"; do
                if grep -qx "$candidate" <<< "$have"; then name="$candidate"; break; fi
            done
            if [[ -n "$name" ]]; then
                # (once per artifact; a folder of its own, emptied before a retry: gh refuses to overwrite a file)
                # shellcheck disable=SC2016  # (the inner script's own arguments)
                if [[ -f "$DIR/download/$name.done" ]] || tools/ci/retry.sh bash -c \
                        'rm -rf "$4" && gh run download "$1" --repo "$2" -n "$3" -D "$4" && touch "$4.done"' _ \
                        "$RUN" "$REPO" "$name" "$DIR/download/$name"; then
                    take "$id" "$DIR/download/$name"
                else
                    WHY+=("$id: $name did not download")
                fi
            elif awk -F'\t' -v b="Players (Linux $backend)" 'index($1, b) && $2 == "completed" { found = 1 } END { exit !found }' <<< "$jobs"; then
                WHY+=("$id: the run's Players (Linux $backend) job ended without player-archives-linux-$backend")
            else
                still+=("$id")
            fi
        done
        left=(${still[@]+"${still[@]}"})
        [[ ${#left[@]} -eq 0 ]] && break
        if [[ $(date +%s) -ge $deadline ]]; then
            WHY+=("not in run $RUN after $WAIT min: ${left[*]}")
            break
        fi
        sleep "$POLL"
    done
    ;;
published)
    patterns=(-p SHA256SUMS)
    for id in "${IDS[@]}"; do patterns+=(-p "jasperengine-player-$id-$VERSION.zip"); done
    mkdir -p "$DIR/download"
    if ! tools/ci/retry.sh gh release download "$VERSION" --repo "$REPO" -D "$DIR/download" --clobber "${patterns[@]}"; then
        WHY+=("the release $VERSION did not download")
        exit 0
    fi
    # every archive at the hash the release lists, or none of them
    if ! (cd "$DIR/download" && for f in jasperengine-player-*.zip; do
            [[ -f "$f" ]] || continue
            grep -q "  $f\$" SHA256SUMS || { echo "SHA256SUMS of $VERSION lists no $f"; exit 1; }
        done && sha256sum -c --ignore-missing --quiet SHA256SUMS); then
        WHY+=("the archives of $VERSION do not match its SHA256SUMS")
        exit 0
    fi
    for id in "${IDS[@]}"; do take "$id" "$DIR/download"; done
    ;;
esac
rm -rf "$DIR/download"
