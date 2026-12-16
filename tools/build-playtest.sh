#!/bin/sh
# Build the inputs for package-playtest.sh from a fresh Git snapshot.
set -eu

if [ "$#" -ne 1 ]; then
    printf 'Usage: %s /path/to/new-playtest-build\n' "$0" >&2
    exit 2
fi

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
revision=$(git -C "$root" rev-parse --verify HEAD) || exit 1
changes=$(git -C "$root" status --porcelain --untracked-files=normal) || exit 1
if [ -n "$changes" ]; then
    printf 'Run tools/build-playtest.sh from a clean Git checkout of the desired commit\n' >&2
    exit 1
fi

output=$1
if [ -e "$output" ] || [ -L "$output" ]; then
    printf 'Choose a new output directory for tools/build-playtest.sh\n' >&2
    exit 1
fi
work=$(mktemp -d "${TMPDIR:-/tmp}/geeks4k-playtest-build.XXXXXX")
output_created=no
trap 'rm -rf -- "$work"; if [ "$output_created" = yes ]; then rm -rf -- "$output"; fi' EXIT
trap 'exit 1' HUP INT TERM

git -C "$root" archive --format=tar --output="$work/source.tar" "$revision"
mkdir "$work/source"
tar -xf "$work/source.tar" -C "$work/source"

# shellcheck source=tools/cartridges.list
. "$work/source/tools/cartridges.list"
cmake -S "$work/source" -B "$work/build" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build "$work/build" --config Release --target libretro_diagnostic --parallel
# A multi-config generator places the executables under Release. The authored
# fixtures use the build root with either generator.
artifact_dir=$work/build
if [ -d "$artifact_dir/Release" ]; then
    artifact_dir=$artifact_dir/Release
fi
mkdir "$work/inputs"
cp "$artifact_dir/geeks4k_libretro.so" "$artifact_dir/libretro_diagnostic" \
    "$artifact_dir/playtest-build.txt" "$work/inputs/"
for name in $cartridges; do
    cp "$work/build/$name" "$work/inputs/"
done
printf 'Source commit %s\n' "$revision" > "$work/inputs/playtest-source.txt"
(
    cd "$work/inputs"
    # The list contains fixed names without spaces or glob characters.
    # shellcheck disable=SC2086
    sha256sum playtest-source.txt playtest-build.txt geeks4k_libretro.so \
        libretro_diagnostic $cartridges > playtest-inputs.sha256
)

mkdir -- "$output"
output_created=yes
cp "$work/inputs/"* "$output/"
output_created=no
