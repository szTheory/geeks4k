#!/bin/sh
set -eu

usage() {
    echo "usage: $0 {paced|unpaced|verify} CORE RUNNER CPR" >&2
    exit 2
}

[ "$#" -eq 4 ] || usage
mode=$1
core=$2
runner=$3
fixture=$4
case "$mode" in
    paced|unpaced|verify) ;;
    *) usage ;;
esac

[ -f "$core" ] || { echo "timing diagnostic: core is not a regular file: $core" >&2; exit 1; }
[ -f "$runner" ] && [ -x "$runner" ] || {
    echo "timing diagnostic: runner must be a regular executable file: $runner" >&2
    exit 1
}
[ -f "$fixture" ] || { echo "timing diagnostic: fixture is not a regular file: $fixture" >&2; exit 1; }

task_tmp=$(mktemp -d "${TMPDIR:-/tmp}/geeks4k-timing.XXXXXX")
trap 'rm -rf "$task_tmp"' EXIT
trap 'exit 1' HUP INT TERM

# Hash and load the same copies, even if the original build is replaced.
cp -- "$core" "$task_tmp/core.so"
cp -p -- "$runner" "$task_tmp/runner"
cp -- "$fixture" "$task_tmp/fixture.cpr"
core=$task_tmp/core.so
runner=$task_tmp/runner
fixture=$task_tmp/fixture.cpr

sha256_file() {
    if command -v sha256sum >/dev/null 2>&1; then
        result=$(sha256sum "$1") || return 1
    elif command -v shasum >/dev/null 2>&1; then
        result=$(shasum -a 256 "$1") || return 1
    else
        echo "timing diagnostic: sha256sum or shasum -a 256 is required" >&2
        return 1
    fi
    digest=${result%% *}
    case "$digest" in
        *[!0123456789abcdef]*)
            echo "timing diagnostic: digest utility returned an invalid SHA-256" >&2
            return 1
            ;;
    esac
    [ "${#digest}" -eq 64 ] || return 1
    printf '%s\n' "$digest"
}

core_hash=$(sha256_file "$core") || exit 1
runner_hash=$(sha256_file "$runner") || exit 1
fixture_hash=$(sha256_file "$fixture") || exit 1
printf 'ARTIFACTS format=1 core_sha256=%s runner_sha256=%s fixture_sha256=%s\n' \
    "$core_hash" "$runner_hash" "$fixture_hash"

run_child() {
    child_mode=$1
    child_fixture=$2
    child_log=$3
    if "$runner" --timing "$child_mode" "$core" "$child_fixture" >"$child_log" 2>&1; then
        return 0
    fi
    cat "$child_log" >&2
    return 1
}

if [ "$mode" != verify ]; then
    log="$task_tmp/run.log"
    run_child "$mode" "$fixture" "$log" || exit 1
    cat "$log"
    exit 0
fi

run_child unpaced "$fixture" "$task_tmp/unpaced-1.log" || exit 1
run_child unpaced "$fixture" "$task_tmp/unpaced-2.log" || exit 1
run_child paced "$fixture" "$task_tmp/paced.log" || exit 1

for log in "$task_tmp/unpaced-1.log" "$task_tmp/unpaced-2.log" "$task_tmp/paced.log"; do
    grep -q '^REPORT format=1 .*presentation=unavailable ' "$log" || {
        echo "timing diagnostic: runner report is missing its version or presentation status" >&2
        exit 1
    }
    grep -q '^FINAL run=56 .*progress=39 fire1=0 presentation=unavailable$' "$log" || {
        echo "timing diagnostic: fresh run did not reach the expected released 39-step witness" >&2
        exit 1
    }
    grep -q '^CHECKPOINT run=48 .*frame_delta=39 progress=38 expected_increments=39 render_lag_frames=1 fire1=1 repeated_nonzero=1$' "$log" || {
        echo "timing diagnostic: held interval did not match the independent raster expectation" >&2
        exit 1
    }
    grep -Eq '^INTERVAL start_run=8 end_run=48 elapsed_ns=[1-9][0-9]* run_delta=40 video_delta=40 frame_delta=39 progress_delta=38 expected_counter_delta=39 fire1_start=0 fire1_end=1 render_lag_frames=1$' "$log" || {
        echo "timing diagnostic: interval deltas do not match the independent raster expectation" >&2
        exit 1
    }
done

awk '/^TRACE / { print }' "$task_tmp/unpaced-1.log" > "$task_tmp/unpaced-1.trace"
awk '/^TRACE / { print }' "$task_tmp/unpaced-2.log" > "$task_tmp/unpaced-2.trace"
awk '/^TRACE / { print }' "$task_tmp/paced.log" > "$task_tmp/paced.trace"
if ! cmp -s "$task_tmp/unpaced-1.trace" "$task_tmp/unpaced-2.trace" ||
   ! cmp -s "$task_tmp/unpaced-1.trace" "$task_tmp/paced.trace"; then
    echo "timing diagnostic: deterministic run/frame/progress/input traces differ" >&2
    diff -u "$task_tmp/unpaced-1.trace" "$task_tmp/unpaced-2.trace" >&2 || true
    diff -u "$task_tmp/unpaced-1.trace" "$task_tmp/paced.trace" >&2 || true
    exit 1
fi

missing_fixture="$task_tmp/missing-witness.cpr"
if "$runner" --timing unpaced "$core" "$missing_fixture" >"$task_tmp/negative.log" 2>&1; then
    echo "timing diagnostic: missing-fixture negative control unexpectedly succeeded" >&2
    exit 1
fi
[ -s "$task_tmp/negative.log" ] || {
    echo "timing diagnostic: negative control failed without a diagnostic" >&2
    exit 1
}

echo "REPLAY fresh_processes=3 deterministic_trace=agreed negative_control=missing_fixture_rejected presentation=unavailable"
for log in "$task_tmp/unpaced-1.log" "$task_tmp/unpaced-2.log" "$task_tmp/paced.log"; do
    grep -E '^(REPORT|CHECKPOINT|INTERVAL|FINAL) ' "$log"
done
printf 'NEGATIVE_CONTROL result=rejected diagnostic=%s\n' "$(sed -n '1p' "$task_tmp/negative.log")"
