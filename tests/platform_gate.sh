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
    "api "*/commits/*) echo 0123456789abcdef0123456789abcdef01234567 ;;
    "api "*/jobs*) cat "$GATE_DIR/jobs.json" ;;
    "api "*/runs*) cat "$GATE_DIR/runs.json" ;;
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
expect() { # pass|refuse, case name
    rm -f "$work/published"
    if "$root/tools/publish-release.sh" v0.0.0 notes asset >/dev/null 2>&1; then got=pass; else got=refuse; fi
    if [ "$got" = pass ]; then [ -f "$work/published" ] || got=unpublished
    else [ ! -f "$work/published" ] || got=published; fi
    [ "$got" = "$1" ] || { printf 'platform gate: %s: expected %s, got %s\n' "$2" "$1" "$got" >&2; exit 1; }
}

run workflow_dispatch $sha > "$work/runs.json"; jobs success success > "$work/jobs.json"
expect pass 'all passed'
jobs success success failure > "$work/jobs.json"; expect refuse 'linux failed'
jobs success skipped > "$work/jobs.json"; expect refuse 'windows skipped'
jobs skipped skipped > "$work/jobs.json"; expect refuse 'nothing changed skip'
jobs failure success > "$work/jobs.json"; expect refuse 'macos failed'
echo '{"jobs":[{"name":"linux","conclusion":"%s"},{"name":"macos","conclusion":"success"}]}' > "$work/jobs.json"
expect refuse 'windows job removed'
jobs success success > "$work/jobs.json"
run pull_request $sha > "$work/runs.json"; expect refuse 'pull request run'
run schedule ffffffffffffffffffffffffffffffffffffffff > "$work/runs.json"; expect refuse 'other commit'
echo '{"workflow_runs":[]}' > "$work/runs.json"; expect refuse 'no runs'
echo 'platform gate: 8 cases passed'
