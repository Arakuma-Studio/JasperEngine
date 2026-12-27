#!/usr/bin/env bash
# Deletes the lane's older Actions-cache entries (action.yml's prune) once the one just saved is there.
# actions/cache/save only warns when GitHub refuses the entry (over the repository's cache budget the cache is
# read-only), and the older entry is then the only seed the lane has.
#
#   LANE=<lane> .github/actions/ccache-save/prune.sh
set -euo pipefail
entries="$(gh cache list --repo "$GITHUB_REPOSITORY" --ref "$GITHUB_REF" --key "ccache-$LANE-" --limit 100 \
    --json id,key --jq '.[] | "\(.id) \(.key)"')"
if ! awk -v key="$JASPER_CCACHE_KEY" '$2 == key { found = 1 } END { exit !found }' <<< "$entries"; then
    echo "::warning::ccache-save: the Actions cache did not take $JASPER_CCACHE_KEY (the save step says why): the lane's older entries stay"
    exit 0
fi
# (gh lists by prefix, and ccache-linux- also starts linux-clang's keys: the whole <toolchain>-<run>-<attempt>)
lane_key="^ccache-$LANE-[^-]+-[0-9]+-[0-9]+\$"
while read -r id key; do
    [[ "$key" == "$JASPER_CCACHE_KEY" || ! "$key" =~ $lane_key ]] || gh cache delete --repo "$GITHUB_REPOSITORY" "$id"
done <<< "$entries"
