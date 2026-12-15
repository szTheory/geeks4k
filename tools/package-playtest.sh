#!/bin/sh
# The cartridge list is sourced from cartridges.list; shellcheck does not follow it.
# shellcheck disable=SC2154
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
# shellcheck source=tools/cartridges.list
. "$root/tools/cartridges.list"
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
# A stale build directory would ship a core that disagrees with the guide.
version=$(cat "$root/VERSION") || exit 1
if ! grep -Fxq "geeks4k $version" "$build/playtest-build.txt"; then
    printf 'Build directory was configured for a different VERSION than %s; rebuild\n' \
        "$version" >&2
    exit 1
fi
core=$("$root/tools/stage-libretro.sh" "$build")
stage=$(dirname "$core")
work=$(mktemp -d "$stage/.playtest.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

cp "$core" "$work/"
for name in $cartridges; do
    cp "$build/$name" "$work/"
done
cp "$root/docs/playtest.md" "$work/README.md"
cp "$root/LICENSE" "$root/NOTICE" "$root/THIRD-PARTY-NOTICES.txt" "$work/"
{
    printf 'Source commit %s\n' "$revision"
    printf 'Target Linux x86_64\n'
    cat "$build/playtest-build.txt"
} > "$work/BUILD.txt"

(
    cd "$work"
    # The list holds project-owned names without spaces or glob characters.
    # shellcheck disable=SC2086
    sha256sum geeks4k_libretro.so $cartridges > SHA256SUMS
    # shellcheck disable=SC2086
    tar --format=ustar --owner=0 --group=0 --numeric-owner --mtime=@0 --mode=0644 \
        -cf playtest.tar BUILD.txt LICENSE NOTICE README.md SHA256SUMS THIRD-PARTY-NOTICES.txt \
        geeks4k_libretro.so $cartridges
)
expected=$(
    {
        printf '%s\n' BUILD.txt LICENSE NOTICE README.md SHA256SUMS THIRD-PARTY-NOTICES.txt \
            geeks4k_libretro.so
        for name in $cartridges; do
            printf '%s\n' "$name"
        done
    } | sort
)
members=$(tar -tf "$work/playtest.tar" | sort)
if [ "$members" != "$expected" ]; then
    printf 'Archive members differ from the expected set\nexpected:\n%s\nfound:\n%s\n' \
        "$expected" "$members" >&2
    exit 1
fi
mkdir "$work/extracted"
tar -xf "$work/playtest.tar" -C "$work/extracted"
(
    cd "$work/extracted"
    sha256sum -c SHA256SUMS
    "$root/tools/run-libretro-checks.sh" "$build/libretro_diagnostic" \
        "$work/extracted/geeks4k_libretro.so" "$work/extracted"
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
