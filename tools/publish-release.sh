#!/bin/sh
# Publish a prerelease for a pushed tag, only after the platform gate passes.
set -eu

[ "$#" -ge 3 ] || { printf '%s\n' "Usage: $0 <tag> <notes file> <asset>..." >&2; exit 2; }
tag=$1
notes=$2
shift 2
repo=${GEEKS4K_REPO:-szTheory/geeks4k}

commit=$(gh api "repos/$repo/commits/$tag" --jq .sha)
"$(dirname -- "$0")/require-platforms.sh" "$commit" "$repo"
gh release create "$tag" --repo "$repo" --verify-tag --prerelease \
    --title "$tag Experimental Linux Prerelease" --notes-file "$notes" "$@"
