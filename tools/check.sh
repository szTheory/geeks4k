#!/bin/sh
set -eu

for program in cmake ctest; do
    if ! command -v "$program" >/dev/null 2>&1; then
        printf '%s is required\n' "$program" >&2
        exit 1
    fi
done

source_root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
"$source_root/tools/check-consistency.sh"
build_dir=$(mktemp -d "${TMPDIR:-/tmp}/geeks4k-check.XXXXXX")
trap 'rm -rf "$build_dir"' EXIT
trap 'exit 1' HUP INT TERM

cmake -S "$source_root" -B "$build_dir" -DCMAKE_BUILD_TYPE=Release
cmake --build "$build_dir" --parallel
ctest --test-dir "$build_dir" --build-config Release --output-on-failure --no-tests=error
