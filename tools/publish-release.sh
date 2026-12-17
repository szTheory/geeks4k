#!/bin/sh
# Publish a prerelease for a pushed tag, only after the platform gate and the
# pull request checks passed for the tagged commit, and the tag and every .tar
# asset match it. At least one .tar asset is required.
set -eu

[ "$#" -ge 3 ] || { printf '%s\n' "Usage: $0 <tag> <notes file> <asset>..." >&2; exit 2; }
tag=$1
notes=$2
shift 2
repo=${GEEKS4K_REPO:-szTheory/geeks4k}

commit=$(gh api "repos/$repo/commits/tags/$tag" --jq .sha)
"$(dirname -- "$0")/require-platforms.sh" "$commit" "$repo"
# Only the pull request run includes the sanitizer step.
runs=$(gh api "repos/$repo/actions/workflows/public-history.yml/runs?head_sha=$commit&event=pull_request&status=success" --jq .total_count)
[ "$runs" -gt 0 ] ||
    { printf 'No pull request run of Public history passed for %s\n' "$commit" >&2; exit 1; }
version=$(gh api "repos/$repo/contents/VERSION?ref=$commit" \
    -H 'Accept: application/vnd.github.raw+json')
[ "$tag" = "v$version" ] ||
    { printf 'Tag %s does not match VERSION %s\n' "$tag" "$version" >&2; exit 1; }
archives=0
for asset; do
    case "$asset" in
        *.tar) archives=$((archives + 1))
            tar -xOf "$asset" BUILD.txt | grep -Fxq "Source commit $commit" ||
            { printf '%s was not built from %s\n' "$asset" "$commit" >&2; exit 1; } ;;
    esac
done
[ "$archives" -gt 0 ] || { printf '%s\n' 'Give at least one .tar asset.' >&2; exit 1; }
gh release create "$tag" --repo "$repo" --verify-tag --prerelease \
    --title "$tag Experimental Linux Prerelease" --notes-file "$notes" "$@"
