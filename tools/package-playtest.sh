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
# Assigned first so that a failed git call cannot pass the comparison.
head=$(git -C "$root" rev-parse HEAD) || exit 1
changes=$(git -C "$root" status --porcelain --untracked-files=normal) || exit 1
if [ "$head" != "$revision" ] || [ -n "$changes" ]; then
    printf 'Package from a clean checkout of the named commit\n' >&2
    exit 1
fi
if [ ! -f "$build/playtest-build.txt" ]; then
    printf 'Configure and build the libretro module and CTest targets first\n' >&2
    exit 1
fi
core=$("$root/tools/stage-libretro.sh" "$build")
stage=$(dirname "$core")
work=$(mktemp -d "$stage/.playtest.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

cp "$core" "$build/libretro-av.cpr" "$build/libretro-asic.cpr" "$build/libretro-ay.cpr" \
    "$build/libretro-dma.cpr" "$build/libretro-split.cpr" "$work/"
cp "$root/docs/playtest.md" "$work/README.md"
cp "$root/LICENSE" "$root/NOTICE" "$root/THIRD-PARTY-NOTICES.txt" "$work/"
{
    printf 'Source commit %s\n' "$revision"
    printf 'Target Linux x86_64\n'
    cat "$build/playtest-build.txt"
} > "$work/BUILD.txt"

(
    cd "$work"
    sha256sum geeks4k_libretro.so libretro-av.cpr libretro-asic.cpr libretro-ay.cpr \
        libretro-dma.cpr libretro-split.cpr > SHA256SUMS
    tar --format=ustar --owner=0 --group=0 --numeric-owner --mtime=@0 --mode=0644 \
        -cf playtest.tar BUILD.txt LICENSE NOTICE README.md SHA256SUMS THIRD-PARTY-NOTICES.txt \
        geeks4k_libretro.so libretro-av.cpr libretro-asic.cpr libretro-ay.cpr libretro-dma.cpr \
        libretro-split.cpr
)
mkdir "$work/extracted"
tar -xf "$work/playtest.tar" -C "$work/extracted"
(
    cd "$work/extracted"
    sha256sum -c SHA256SUMS
    "$build/libretro_diagnostic" "$work/extracted/geeks4k_libretro.so" \
        "$work/extracted/libretro-av.cpr" "$work/extracted/libretro-asic.cpr"
    "$build/libretro_diagnostic" --ay "$work/extracted/geeks4k_libretro.so" \
        "$work/extracted/libretro-ay.cpr"
    "$build/libretro_diagnostic" --dma "$work/extracted/geeks4k_libretro.so" \
        "$work/extracted/libretro-dma.cpr"
    "$build/libretro_diagnostic" --split "$work/extracted/geeks4k_libretro.so" \
        "$work/extracted/libretro-split.cpr"
) >&2
digest_line=$(sha256sum "$work/playtest.tar")
digest=${digest_line%% *}
archive="geeks4k-playtest-$digest.tar"
bundle="$stage/$archive"
if [ -e "$bundle" ]; then
    cmp "$work/playtest.tar" "$bundle"
else
    mv "$work/playtest.tar" "$bundle"
fi
printf '%s  %s\n' "$digest" "$archive" > "$work/archive.sha256"
mv "$work/archive.sha256" "$bundle.sha256"
printf '%s\n' "$bundle"
