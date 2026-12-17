#!/bin/sh
# Publish a prerelease for a pushed tag, only after the platform gate passes and
# the tag and every .tar asset match the tagged commit.
set -eu

[ "$#" -ge 3 ] || { printf '%s\n' "Usage: $0 <tag> <notes file> <asset>..." >&2; exit 2; }
tag=$1
notes=$2
shift 2
repo=${GEEKS4K_REPO:-szTheory/geeks4k}

commit=$(gh api "repos/$repo/commits/tags/$tag" --jq .sha)
"$(dirname -- "$0")/require-platforms.sh" "$commit" "$repo"
version=$(gh api "repos/$repo/contents/VERSION?ref=$commit" \
    -H 'Accept: application/vnd.github.raw+json')
[ "$tag" = "v$version" ] ||
    { printf 'Tag %s does not match VERSION %s\n' "$tag" "$version" >&2; exit 1; }
for asset; do
    case "$asset" in
        *.tar) tar -xOf "$asset" BUILD.txt | grep -Fxq "Source commit $commit" ||
            { printf '%s was not built from %s\n' "$asset" "$commit" >&2; exit 1; } ;;
    esac
done
gh release create "$tag" --repo "$repo" --verify-tag --prerelease \
    --title "$tag Experimental Linux Prerelease" --notes-file "$notes" "$@"
