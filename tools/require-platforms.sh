#!/bin/sh
# Succeed only if one weekly or manual run of platforms.yml passed both the
# Linux, macOS and Windows jobs for this exact commit. A skipped job does not count.
set -eu

[ "$#" -ge 1 ] || { printf '%s\n' "Usage: $0 <40-hex commit> [owner/repo]" >&2; exit 2; }
commit=$1
repo=${2:-szTheory/geeks4k}
if [ "${#commit}" -ne 40 ] || [ -n "$(printf '%s' "$commit" | tr -d '0-9a-f')" ]; then
    printf '%s\n' 'Give the full 40 character commit.' >&2
    exit 2
fi

runs=$(gh api "repos/$repo/actions/workflows/platforms.yml/runs?head_sha=$commit&status=success&per_page=100")
ids=$(printf '%s' "$runs" | jq -r --arg commit "$commit" '.workflow_runs[]
    | select(.head_sha == $commit and .conclusion == "success")
    | select(.event == "schedule" or .event == "workflow_dispatch")
    | .id')

for id in $ids; do
    jobs=$(gh api "repos/$repo/actions/runs/$id/jobs?filter=latest&per_page=100")
    if printf '%s' "$jobs" | jq -e '(["linux", "macos", "windows"]
            - [.jobs[] | select(.conclusion == "success") | .name]) == []' >/dev/null; then
        printf 'Linux, macOS and Windows passed for %s in run %s\n' "$commit" "$id"
        exit 0
    fi
done

printf 'No run passed Linux, macOS and Windows for %s.\n' "$commit" >&2
printf 'Run: gh workflow run platforms.yml --repo %s --ref <branch or tag at that commit>\n' "$repo" >&2
exit 1
