#!/bin/sh
# Mutation test for the release tooling. Each case edits a fresh copy of the
# tree and expects tools/check-consistency.sh to refuse it.
set -eu
export LC_ALL=C

if [ "$#" -ne 1 ]; then
    printf 'Usage: %s <cmake-build-dir>\n' "$0" >&2
    exit 2
fi
# Later release sections read the build directory; the version sections do not.
build_dir=$1
: "$build_dir"

source_root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/geeks4k-release-tooling.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

failures=''
rejected=0
cases=0

fresh_copy() {
    cases=$((cases + 1))
    copy=$work/case$cases
    mkdir "$copy"
    for item in VERSION CMakeLists.txt README.md tools docs src tests include; do
        cp -R "$source_root/$item" "$copy/$item"
    done
}

# edit FILE SED_EXPRESSION: portable in-place edit.
edit() {
    sed -e "$2" "$1" >"$1.new" && mv "$1.new" "$1"
}

expect_accept() {
    fresh_copy
    if ! (cd "$copy" && tools/check-consistency.sh >/dev/null 2>&1); then
        failures="$failures
unmutated copy was refused"
    fi
}

expect_reject() {
    fresh_copy
    (cd "$copy" && eval "$2")
    if (cd "$copy" && tools/check-consistency.sh >/dev/null 2>&1); then
        failures="$failures
mutation survived: $1"
    else
        rejected=$((rejected + 1))
    fi
}

expect_accept

expect_reject 'VERSION changed alone' 'echo 0.9.1 >VERSION'
expect_reject 'VERSION malformed' 'echo 0.9 >VERSION'
expect_reject 'VERSION removed' 'rm VERSION'
expect_reject 'guide statement changed alone' 'edit docs/playtest.md "s/geeks4k version 0.9.0/geeks4k version 0.9.1/"'
expect_reject 'guide menu title changed alone' 'edit docs/playtest.md "s/geeks4k (0.9.0)/geeks4k (0.9.1)/"'
expect_reject 'core plain literal' 'edit src/libretro.c "s/GEEKS4K_VERSION,/\"0.9.0\",/"'
expect_reject 'test plain literal' 'edit tests/libretro_diagnostic.c "s/, GEEKS4K_VERSION)/, \"0.9.0\")/"'
expect_reject 'cmake definitions deleted' 'edit CMakeLists.txt "/target_compile_definitions.*GEEKS4K_VERSION/d"'
expect_reject 'core suffixed literal' 'edit src/libretro.c "s/GEEKS4K_VERSION,/\"0.9.0-dev\",/"'
expect_reject 'test two-number literal' 'edit tests/libretro_diagnostic.c "s/, GEEKS4K_VERSION)/, \"9.1\")/"'
expect_reject 'cmake literal values' 'edit CMakeLists.txt "/target_compile_definitions/s/\${GEEKS4K_VERSION}/0.9.0-dev/"'

if [ -n "$failures" ]; then
    printf '%s\n' "release tooling failures:$failures" >&2
    exit 1
fi
printf 'release tooling: %s mutations rejected\n' "$rejected"
