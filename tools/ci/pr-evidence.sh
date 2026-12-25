#!/usr/bin/env bash
# Attaches evidence (screenshots, logs) to a pull request without committing it: gh has no
# attachment upload, so the files become assets of a rolling prerelease, `pr-evidence`, which is
# created when missing and never marked latest (the AppImage's zsync updates follow "latest"). GitHub
# holds 1000 assets per release: when one is full the next is `pr-evidence-2`, and so on. Nothing is
# deleted, merged pull requests link the old assets.
#
#   tools/ci/pr-evidence.sh <pr-number> <file>...
#
# Each file is uploaded as pr<N>-<basename> (characters GitHub would rewrite become '-'), replacing
# an earlier upload of the same name in the release that has it. Prints one Markdown line per file for the PR body: an image
# for .png/.jpg/.jpeg/.gif/.webp, else a link. GH_REPO / -R work as for any gh command.
set -euo pipefail

MAX_ASSETS=1000

usage() {
    echo "usage: tools/ci/pr-evidence.sh <pr-number> <file>..." >&2
    exit 2
}

[[ $# -ge 2 ]] || usage
PR="$1"
shift
[[ "$PR" =~ ^[1-9][0-9]*$ ]] || { echo "pr-evidence: '$PR' is not a pull request number" >&2; exit 2; }
command -v gh >/dev/null || { echo "pr-evidence: gh is not on PATH" >&2; exit 2; }

STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT

# Stage every file under its asset name first, so a missing file or a name clash uploads nothing.
NAMES=()
for file in "$@"; do
    [[ -f "$file" ]] || { echo "pr-evidence: $file is not a file" >&2; exit 2; }
    base="$(basename -- "$file")"
    name="pr${PR}-${base//[^A-Za-z0-9._-]/-}"
    if [[ -e "$STAGE/$name" ]]; then
        echo "pr-evidence: two files would both upload as $name; rename one" >&2
        exit 2
    fi
    cp -- "$file" "$STAGE/$name"
    NAMES+=("$name")
done

evidence_tag() {
    if (($1 == 1)); then echo pr-evidence; else echo "pr-evidence-$1"; fi
}

# "<is a prerelease>", then "<asset>\t<url>" per asset; fails when there is no such release
read_release() {
    gh release view "$1" --json isPrerelease,assets --jq '.isPrerelease, (.assets[] | "\(.name)\t\(.url)")' 2>/dev/null
}

create_release() {
    gh release create "$1" --prerelease --latest=false --title "PR evidence${1#pr-evidence}" \
        --notes "Screenshots and logs attached to pull requests by tools/ci/pr-evidence.sh. Not a release." \
        >/dev/null && return 0
    # Another upload may have created it meanwhile.
    read_release "$1" >/dev/null
}

# The releases there are, how many assets each has, and which has an earlier upload of a file
declare -A COUNT=() TAG_OF=()
TAGS=()
while tag="$(evidence_tag $((${#TAGS[@]} + 1)))"; release="$(read_release "$tag")"; do
    if [[ "$(head -n 1 <<<"$release")" != "true" ]]; then
        echo "pr-evidence: release $tag exists but is not a prerelease; mark it a prerelease first" >&2
        exit 1
    fi
    TAGS+=("$tag")
    COUNT[$tag]=$(($(wc -l <<<"$release") - 1))
    for name in "${NAMES[@]}"; do
        if awk -F '\t' -v n="$name" 'NR > 1 && $1 == n { found = 1 } END { exit !found }' <<<"$release"; then
            TAG_OF[$name]="$tag"
        fi
    done
done

# A new file goes to the first release with room
for name in "${NAMES[@]}"; do
    [[ -z "${TAG_OF[$name]:-}" ]] || continue
    for tag in "${TAGS[@]}"; do
        ((COUNT[$tag] < MAX_ASSETS)) && break
    done
    if ((${#TAGS[@]} == 0 || COUNT[$tag] >= MAX_ASSETS)); then
        tag="$(evidence_tag $((${#TAGS[@]} + 1)))"
        create_release "$tag"
        TAGS+=("$tag")
        COUNT[$tag]=0
    fi
    TAG_OF[$name]="$tag"
    COUNT[$tag]=$((COUNT[$tag] + 1))
done

ASSETS=""
for tag in "${TAGS[@]}"; do
    files=()
    for name in "${NAMES[@]}"; do
        [[ "${TAG_OF[$name]}" != "$tag" ]] || files+=("$STAGE/$name")
    done
    ((${#files[@]})) || continue
    # by path from here, not from inside the staging dir: gh finds the repository from the working
    # directory's git remote, and the staging dir is not a checkout
    gh release upload "$tag" --clobber "${files[@]}" >/dev/null
    ASSETS+="$(read_release "$tag")"$'\n'
done

status=0
for name in "${NAMES[@]}"; do
    url="$(awk -F '\t' -v n="$name" -v t="/${TAG_OF[$name]}/" '$1 == n && index($2, t) { print $2; exit }' <<<"$ASSETS")"
    if [[ -z "$url" ]]; then
        echo "pr-evidence: $name is not among the assets of ${TAG_OF[$name]} after the upload" >&2
        status=1
        continue
    fi
    case "${name,,}" in
        *.png|*.jpg|*.jpeg|*.gif|*.webp) echo "![${name}](${url})" ;;
        *) echo "[${name}](${url})" ;;
    esac
done
exit "$status"
