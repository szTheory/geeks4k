#!/bin/sh
# Cheap consistency check: runs without a build and finishes in about a second.
# It reads the repository files and reports every disagreement before exiting.
set -eu
export LC_ALL=C

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"

status=0
fail() {
    printf 'consistency: %s\n' "$1" >&2
    status=1
}

tmp=$(mktemp -d "${TMPDIR:-/tmp}/geeks4k-consistency.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM

# exact_count FILE LINE: lines equal to LINE after stripping blanks at both ends.
exact_count() {
    sed -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//' "$1" 2>/dev/null |
        grep -Fxc -- "$2" || true
}

# ere_count FILE ERE: lines matching the pattern.
ere_count() {
    grep -Ec -- "$2" "$1" 2>/dev/null || true
}

# num LABEL VALUE: refuse an empty or non-numeric count (unreadable file).
num() {
    case "$2" in
        '' | *[!0-9]*)
            fail "$1: could not count (file missing or unreadable)"
            return 1
            ;;
    esac
    return 0
}

# want LABEL COUNT EXPECTED
want() {
    if num "$1" "$2" && [ "$2" -ne "$3" ]; then
        fail "$1: found $2, expected $3"
    fi
}

# --- Section: version source -------------------------------------------------
version=''
if [ ! -f VERSION ]; then
    fail 'VERSION is missing'
elif [ "$(wc -l <VERSION | tr -d ' ')" != 1 ]; then
    fail 'VERSION must hold exactly one line'
else
    version=$(cat VERSION)
    if ! printf '%s\n' "$version" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+$'; then
        fail 'VERSION must be three dot-separated numbers'
        version=''
    fi
fi

# --- Section: guide version statements ---------------------------------------
if [ -n "$version" ]; then
    version_re=$(printf '%s\n' "$version" | sed 's/\./\\./g')
    guide=docs/playtest.md
    for shape in 'geeks4k version [0-9]' '`geeks4k \([0-9]'; do
        all=$(ere_count "$guide" "$shape")
        good=$(grep -E -- "$shape" "$guide" 2>/dev/null |
            grep -Ec -- "$version_re" || true)
        num "guide statements" "$all" || continue
        num "guide matching statements" "$good" || continue
        if [ "$all" -lt 1 ]; then
            fail "guide has no statement shaped like: $shape"
        elif [ "$all" -ne "$good" ]; then
            fail "guide statement disagrees with VERSION ($version): $shape"
        fi
    done
fi

# --- Section: source use sites and CMake wiring ------------------------------
guard='#ifndef GEEKS4K_VERSION'
define_re='#[[:space:]]*(define|undef)[[:space:]]+GEEKS4K_VERSION'
literal_re='"[^"]*[0-9]\.[0-9][^"]*"'

f=src/libretro.c
want "$f version line" "$(exact_count $f '.library_version = GEEKS4K_VERSION,')" 1
want "$f library_version mentions" "$(ere_count $f 'library_version')" 1
want "$f define or undef" "$(ere_count $f "$define_re")" 0
want "$f quoted version literal" "$(ere_count $f "$literal_re")" 0
want "$f macro guard" "$(exact_count $f "$guard")" 1

f=tests/libretro_diagnostic.c
want "$f version check" "$(exact_count $f 'CHECK(info.library_version != NULL && strcmp(info.library_version, GEEKS4K_VERSION) == 0);')" 1
want "$f library_version strcmp" "$(ere_count $f 'strcmp.*library_version')" 1
want "$f define or undef" "$(ere_count $f "$define_re")" 0
want "$f quoted version literal" "$(ere_count $f "$literal_re")" 0
want "$f macro guard" "$(exact_count $f "$guard")" 1

if [ -f CMakeLists.txt ]; then
    grep -v '^[[:space:]]*#' CMakeLists.txt >"$tmp/cmake.txt" || true
else
    : >"$tmp/cmake.txt"
    fail 'CMakeLists.txt is missing'
fi
f=$tmp/cmake.txt
want 'CMake geeks4k_libretro definition' "$(exact_count "$f" 'target_compile_definitions(geeks4k_libretro PRIVATE GEEKS4K_VERSION=\"${GEEKS4K_VERSION}\")')" 1
want 'CMake libretro_diagnostic definition' "$(exact_count "$f" 'target_compile_definitions(libretro_diagnostic PRIVATE GEEKS4K_VERSION=\"${GEEKS4K_VERSION}\")')" 1
want 'CMake GEEKS4K_VERSION= lines' "$(ere_count "$f" 'GEEKS4K_VERSION=')" 2
want 'CMake VERSION read' "$(exact_count "$f" 'file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" GEEKS4K_VERSION LIMIT_COUNT 1)')" 1
want 'CMake file(STRINGS) lines' "$(ere_count "$f" 'file\(STRINGS.*GEEKS4K_VERSION')" 1
want 'CMake other assignments' "$(ere_count "$f" '^[[:space:]]*(set|string|list|unset)\(.*GEEKS4K_VERSION')" 0

# sections for later plans

if [ "$status" -eq 0 ]; then
    printf 'consistency: ok (version %s)\n' "$version"
fi
exit "$status"
