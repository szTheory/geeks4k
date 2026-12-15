#!/bin/sh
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
core="$build/geeks4k_libretro.so"
diagnostic="$build/libretro_diagnostic"
if [ ! -f "$core" ] || [ ! -x "$diagnostic" ] ||
   [ ! -f "$build/libretro-av.cpr" ] || [ ! -f "$build/libretro-asic.cpr" ] ||
   [ ! -f "$build/libretro-ay.cpr" ] || [ ! -f "$build/libretro-dma.cpr" ] ||
   [ ! -f "$build/libretro-split.cpr" ]; then
    printf 'Build the libretro module and CTest targets first\n' >&2
    exit 1
fi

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
source_root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
stage="$source_root/.local/libretro/$digest"
mkdir -p "$stage"

temporary=$(mktemp "$stage/.staging.XXXXXX")
trap 'rm -f "$temporary"' EXIT
trap 'exit 1' HUP INT TERM

cp "$core" "$temporary"
cmp "$core" "$temporary"
"$diagnostic" "$temporary" "$build/libretro-av.cpr" "$build/libretro-asic.cpr" >&2
"$diagnostic" --ay "$temporary" "$build/libretro-ay.cpr" >&2
"$diagnostic" --dma "$temporary" "$build/libretro-dma.cpr" >&2
"$diagnostic" --split "$temporary" "$build/libretro-split.cpr" >&2
artifact="$stage/geeks4k_libretro.so"
if [ -e "$artifact" ]; then
    cmp "$core" "$artifact"
else
    mv "$temporary" "$artifact"
fi
cmp "$core" "$artifact"
printf '%s\n' "$artifact"
