#!/bin/sh
set -eu

if [ "$#" -ne 2 ]; then
    printf 'Usage: %s /path/to/linux-x86_64-build source-commit\n' "$0" >&2
    exit 2
fi

build=$(CDPATH='' cd -- "$1" && pwd)
revision=$2
case "$revision" in
    *[!0-9a-f]*) exit 2 ;;
esac
if [ "${#revision}" -ne 40 ]; then
    printf 'Supply the full source commit ID\n' >&2
    exit 2
fi

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
core=$("$root/tools/stage-libretro.sh" "$build")
stage=$(dirname "$core")
work=$(mktemp -d "$stage/.playtest.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

cp "$core" "$build/libretro-av.cpr" "$build/libretro-asic.cpr" "$work/"
cp "$root/docs/playtest.md" "$work/README.md"
{
    printf 'Source commit %s\n' "$revision"
    printf 'Target Linux x86_64\n'
    printf 'Build CMake Release\n'
} > "$work/BUILD.txt"
{
    printf 'Z80 core (chips)\n'
    sed -n '206,225p' "$root/src/third_party/z80.h"
    printf '\nLibretro ABI header\n'
    sed -n '9,28p' "$root/src/third_party/libretro.h"
} > "$work/THIRD-PARTY-NOTICES.txt"

(
    cd "$work"
    sha256sum geeks4k_libretro.so libretro-av.cpr libretro-asic.cpr > SHA256SUMS
    tar --format=ustar --owner=0 --group=0 --numeric-owner --mtime=@0 --mode=0644 \
        -cf playtest.tar BUILD.txt README.md SHA256SUMS THIRD-PARTY-NOTICES.txt \
        geeks4k_libretro.so libretro-av.cpr libretro-asic.cpr
)
digest_line=$(sha256sum "$work/playtest.tar")
bundle="$stage/geeks4k-playtest-${digest_line%% *}.tar"
if [ -e "$bundle" ]; then
    cmp "$work/playtest.tar" "$bundle"
else
    mv "$work/playtest.tar" "$bundle"
fi
printf '%s\n' "$bundle"
