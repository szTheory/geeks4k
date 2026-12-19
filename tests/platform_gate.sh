#!/bin/sh
# Plant each way the release platform gate could be fooled, using a stand-in gh.
set -eu

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/geeks4k-gate.XXXXXX")
trap 'rm -rf "$work"' EXIT

cat > "$work/gh" <<'STUB'
#!/bin/sh
case "$1 $2" in
    "release create") : > "$GATE_DIR/published" ;;
    "api "*/commits/tags/*) echo 0123456789abcdef0123456789abcdef01234567 ;;
    "api "*/public-history.yml/runs*) cat "$GATE_DIR/pr-runs" ;;
    "api "*/jobs*) cat "$GATE_DIR/jobs.json" ;;
    "api "*/runs*) cat "$GATE_DIR/runs.json" ;;
    "api "*/contents/VERSION*) echo 0.0.0 ;;
    *) exit 3 ;;
esac
STUB
chmod +x "$work/gh"
export PATH="$work:$PATH" GATE_DIR="$work"

sha=0123456789abcdef0123456789abcdef01234567
run() { # event, head commit
    printf '{"workflow_runs":[{"id":1,"event":"%s","head_sha":"%s","conclusion":"success"}]}' "$1" "$2"
}
jobs() { # macos conclusion, windows conclusion
    printf '{"jobs":[{"name":"linux","conclusion":"%s"},{"name":"macos","conclusion":"%s"},{"name":"windows","conclusion":"%s"}]}' "${3:-success}" "$1" "$2"
}
archive() { # file name, source commit
    printf 'Source commit %s\n' "$2" > "$work/BUILD.txt"
    tar -cf "$work/$1" -C "$work" BUILD.txt
}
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
sidecar() { # archive
    printf '%s  %s\n' "$(hash_file "$1")" "$(basename "$1")" > "$1.sha256"
}
archive good.tar $sha
archive stale.tar ffffffffffffffffffffffffffffffffffffffff
tar -cf "$work/unmarked.tar" -C "$work" gh
sidecar "$work/good.tar"
sidecar "$work/stale.tar"
sidecar "$work/unmarked.tar"
tag=v0.0.0
assets=
echo 1 > "$work/pr-runs"
expect() { # pass|refuse, case name, expected message if it matters
    rm -f "$work/published"
    # shellcheck disable=SC2086
    if "$root/tools/publish-release.sh" "$tag" notes $assets \
        >/dev/null 2>"$work/err"; then got=pass; else got=refuse; fi
    if [ "$got" = pass ]; then [ -f "$work/published" ] || got=unpublished
    else [ ! -f "$work/published" ] || got=published; fi
    [ "$got" = "$1" ] || { printf 'platform gate: %s: expected %s, got %s\n' "$2" "$1" "$got" >&2; exit 1; }
    [ -z "${3:-}" ] || grep -Fq -- "$3" "$work/err" ||
        { printf 'platform gate: %s: refused without: %s\n' "$2" "$3" >&2; exit 1; }
}

run workflow_dispatch $sha > "$work/runs.json"; jobs success success > "$work/jobs.json"
assets="$work/good.tar $work/good.tar.sha256"
expect pass 'all passed'
assets="$work/good.tar"
expect pass 'sidecar next to the archive'
assets="$work/good.tar $work/good.tar.sha256 $work/stale.tar $work/stale.tar.sha256"
expect refuse 'stale archive' 'was not built from'
assets="$work/good.tar $work/good.tar.sha256 $work/unmarked.tar $work/unmarked.tar.sha256"
expect refuse 'archive without BUILD.txt' 'was not built from'
assets="$work/good.tar.sha256"
expect refuse 'no archive' 'at least one .tar'
assets="$work/good.tar $work/good.tar.sha256"
echo 0 > "$work/pr-runs"; expect refuse 'no pull request run' 'No pull request run'
echo 1 > "$work/pr-runs"
tag=v0.0.1; expect refuse 'tag differs from VERSION' 'does not match VERSION'
tag=v0.0.0
jobs success success failure > "$work/jobs.json"; expect refuse 'linux failed'
jobs success skipped > "$work/jobs.json"; expect refuse 'windows skipped'
jobs skipped skipped > "$work/jobs.json"; expect refuse 'nothing changed skip'
jobs failure success > "$work/jobs.json"; expect refuse 'macos failed'
echo '{"jobs":[{"name":"linux","conclusion":"success"},{"name":"macos","conclusion":"success"}]}' > "$work/jobs.json"
expect refuse 'windows job removed'
jobs success success > "$work/jobs.json"
run pull_request $sha > "$work/runs.json"; expect refuse 'pull request run'
run schedule ffffffffffffffffffffffffffffffffffffffff > "$work/runs.json"; expect refuse 'other commit'
echo '{"workflow_runs":[]}' > "$work/runs.json"; expect refuse 'no runs'
run workflow_dispatch $sha > "$work/runs.json"

archive missing.tar $sha
assets="$work/missing.tar"
expect refuse 'missing sidecar' 'has no .sha256 sidecar'

archive empty.tar $sha
: > "$work/empty.tar.sha256"
assets="$work/empty.tar $work/empty.tar.sha256"
expect refuse 'empty sidecar' 'is empty'

archive unparseable.tar $sha
printf 'not-a-digest  %s\n' "$(basename "$work/unparseable.tar")" > "$work/unparseable.tar.sha256"
assets="$work/unparseable.tar $work/unparseable.tar.sha256"
expect refuse 'unparseable sidecar' 'is not a sha256 sidecar'

archive mismatch.tar $sha
printf '%064d  %s\n' 0 "$(basename "$work/mismatch.tar")" > "$work/mismatch.tar.sha256"
assets="$work/mismatch.tar $work/mismatch.tar.sha256"
expect refuse 'digest mismatch' 'does not match'

archive wrongname.tar $sha
printf '%s  %s\n' "$(hash_file "$work/wrongname.tar")" 'another.tar' > "$work/wrongname.tar.sha256"
assets="$work/wrongname.tar $work/wrongname.tar.sha256"
expect refuse 'wrong name' 'does not name'

archive length.tar $sha
printf '%s0  %s\n' "$(hash_file "$work/length.tar")" "$(basename "$work/length.tar")" > "$work/length.tar.sha256"
assets="$work/length.tar $work/length.tar.sha256"
expect refuse '65-digit digest' 'is not a sha256 sidecar'

echo 'platform gate: 21 cases passed'
