#!/bin/sh
# Plant each reserved private path in a temporary repository and expect
# tools/check-public-tree.sh to refuse it.
set -eu
export LC_ALL=C

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/geeks4k-public-tree.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE

refusal='Public Git contains a reserved private path'
cases=0

repo_git() {
    git -c user.name=test -c user.email=test@example.invalid \
        -c commit.gpgsign=false -c core.hooksPath=/dev/null \
        -c core.excludesFile=/dev/null "$@"
}

new_repo() {
    repo=$(mktemp -d "$work/repo.XXXXXX")
    cd "$repo"
    repo_git init -q
    echo public > README.md
    repo_git add README.md
    repo_git commit -q -m initial
}

plant() { # path
    mkdir -p "$(dirname -- "$1")"
    echo planted > "$1"
    repo_git add -f -- "$1"
}

die() {
    printf 'public tree gate: %s\n' "$1" >&2
    exit 1
}

accept() { # case name, guard arguments
    name=$1
    shift
    out=$("$root/tools/check-public-tree.sh" "$@" 2>&1) || die "$name: expected accept, got: $out"
    cases=$((cases + 1))
}

refuse() { # case name, guard arguments
    name=$1
    shift
    if out=$("$root/tools/check-public-tree.sh" "$@" 2>&1); then
        die "$name: expected refuse, got accept"
    fi
    printf '%s\n' "$out" | grep -Fq -- "$refusal" || die "$name: refused for another reason: $out"
    cases=$((cases + 1))
}

new_repo
accept 'clean index' --index
accept 'clean history' --history HEAD

new_repo
plant .planning/STATE.md
refuse 'staged .planning file' --index

new_repo
plant .local/notes.txt
repo_git commit -q -m planted
refuse 'committed .local file, index' --index
refuse 'committed .local file, history' --history HEAD

new_repo
plant .gsd/state.json
repo_git commit -q -m planted
repo_git rm -q .gsd/state.json
repo_git commit -q -m removed
accept 'removed .gsd file, index' --index
refuse 'removed .gsd file, history' --history HEAD

for path in .Planning/STATE.md .Local/notes.txt .GSD/state.json; do
    new_repo
    plant "$path"
    refuse "differently cased $path, index" --index
    repo_git commit -q -m planted
    refuse "differently cased $path, history" --history HEAD
done

# A side branch that adds and removes a private file leaves no net change, so
# only a full history walk sees it after the merge.
new_repo
main=$(repo_git symbolic-ref --short HEAD)
repo_git checkout -q -b side
plant .local/notes.txt
repo_git commit -q -m planted
repo_git rm -q .local/notes.txt
repo_git commit -q -m removed
repo_git checkout -q "$main"
echo more >> README.md
repo_git commit -q -am advance
repo_git merge -q --no-ff -m merged side
accept 'merged side branch, index' --index
refuse 'merged side branch, history' --history HEAD

printf 'public tree gate: %s cases passed\n' "$cases"
