#!/bin/sh
# The cartridge list is sourced from cartridges.list; shellcheck does not follow it.
# shellcheck disable=SC2154
set -eu

if [ "$#" -ne 1 ]; then
    printf 'Usage: %s /path/to/linux-x86_64-build\n' "$0" >&2
    exit 2
fi

export LC_ALL=C
for program in readelf sha256sum cmp; do
    if ! command -v "$program" >/dev/null 2>&1; then
        printf '%s is required\n' "$program" >&2
        exit 1
    fi
done

build=$(CDPATH='' cd -- "$1" && pwd)
source_root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
# shellcheck source=tools/cartridges.list
. "$source_root/tools/cartridges.list"
core="$build/geeks4k_libretro.so"
diagnostic="$build/libretro_diagnostic"
advice='Build the libretro module and CTest targets first'
if [ ! -f "$core" ] || [ ! -x "$diagnostic" ]; then
    printf '%s\n' "$advice" >&2
    exit 1
fi
for name in $cartridges; do
    if [ ! -f "$build/$name" ]; then
        printf '%s is missing. %s\n' "$name" "$advice" >&2
        exit 1
    fi
done

header=$(readelf -h "$core")
case "$header" in
    *'Class:'*ELF64*'Type:'*DYN*'Machine:'*X86-64*) ;;
    *)
        printf 'Expected a Linux x86_64 ELF shared object\n' >&2
        exit 1
        ;;
esac
deps=$(readelf -d "$core")
printf '%s\n' "$deps" | awk '/NEEDED/ { print }' >&2
digest_line=$(sha256sum "$core")
digest=${digest_line%% *}
stage="$source_root/.local/libretro/$digest"
mkdir -p "$stage"

temporary=$(mktemp "$stage/.staging.XXXXXX")
trap 'rm -f "$temporary"' EXIT
trap 'exit 1' HUP INT TERM

cp "$core" "$temporary"
cmp "$core" "$temporary"
"$source_root/tools/run-libretro-checks.sh" "$diagnostic" "$temporary" "$build"
artifact="$stage/geeks4k_libretro.so"
if [ -e "$artifact" ]; then
    cmp "$core" "$artifact"
else
    mv "$temporary" "$artifact"
fi
cmp "$core" "$artifact"
printf '%s\n' "$artifact"
