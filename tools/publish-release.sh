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

hash_file() { # file
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1" | cut -d' ' -f1
    elif command -v shasum >/dev/null 2>&1; then
        shasum -a 256 "$1" | cut -d' ' -f1
    else
        printf '%s\n' 'sha256sum or shasum is required' >&2
        exit 1
    fi
}

check_sidecar() { # archive sidecar
    [ -f "$2" ] || { printf '%s has no .sha256 sidecar\n' "$1" >&2; exit 1; }
    [ -s "$2" ] || { printf '%s is empty\n' "$2" >&2; exit 1; }
    line=$(cat "$2")
    digest=${line%%  *}
    name=${line#*  }
    case "$digest" in
        '' | *[!0-9a-f]*) printf '%s is not a sha256 sidecar\n' "$2" >&2; exit 1 ;;
    esac
    [ "${#digest}" -eq 64 ] ||
        { printf '%s is not a sha256 sidecar\n' "$2" >&2; exit 1; }
    [ "$name" = "$(basename "$1")" ] ||
        { printf '%s does not name %s\n' "$2" "$1" >&2; exit 1; }
    [ "$digest" = "$(hash_file "$1")" ] ||
        { printf '%s does not match %s\n' "$2" "$1" >&2; exit 1; }
}

# Each archive must carry a sidecar naming that archive with its digest. The
# sidecar may be passed as an asset or sit next to the archive; either way it
# is uploaded with the release.
for asset; do
    case "$asset" in
        *.tar)
            sidecar=
            for candidate; do
                if [ "$(basename "$candidate")" = "$(basename "$asset").sha256" ]; then
                    sidecar=$candidate
                fi
            done
            if [ -z "$sidecar" ] && [ -f "$asset.sha256" ]; then
                sidecar=$asset.sha256
                # The for list was expanded at entry, so this only grows the
                # asset list that gh release create uploads below.
                set -- "$@" "$sidecar"
            fi
            [ -n "$sidecar" ] ||
                { printf '%s has no .sha256 sidecar\n' "$asset" >&2; exit 1; }
            check_sidecar "$asset" "$sidecar" ;;
    esac
done

gh release create "$tag" --repo "$repo" --verify-tag --prerelease \
    --title "$tag Experimental Linux Prerelease" --notes-file "$notes" "$@"
