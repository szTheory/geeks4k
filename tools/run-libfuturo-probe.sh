#!/bin/sh
set -eu

if [ "$#" -ne 1 ]; then
    printf 'Usage: %s /path/to/libfuturo-checkout\n' "$0" >&2
    exit 2
fi

for program in git cmake tar; do
    if ! command -v "$program" >/dev/null 2>&1; then
        printf '%s is required\n' "$program" >&2
        exit 1
    fi
done

revision=784e6295262390b7d3d45006604e3fbb9a09c95a
if ! git -C "$1" cat-file -e "$revision^{commit}"; then
    printf 'libfuturo checkout must contain %s\n' "$revision" >&2
    exit 1
fi

probe_c=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)/libfuturo-probe.c
work=$(mktemp -d "${TMPDIR:-/tmp}/geeks4k-libfuturo.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

mkdir "$work/sdk"
git -C "$1" archive --format=tar -o "$work/sdk.tar" "$revision"
tar -xf "$work/sdk.tar" -C "$work/sdk"
rm "$work/sdk.tar"

cat > "$work/CMakeLists.txt" <<'CMAKE'
cmake_minimum_required(VERSION 3.20)
project(geeks4k_libfuturo_probe LANGUAGES C)
add_subdirectory(sdk)
add_executable(geeks4k_probe "${GEEKS4K_PROBE_C}")
target_compile_features(geeks4k_probe PRIVATE c_std_11)
target_link_libraries(geeks4k_probe PRIVATE libfuturo::libfuturo)
CMAKE

printf 'libfuturo revision %s\n' "$revision"
cmake -S "$work" -B "$work/build" -DCMAKE_BUILD_TYPE=Release \
    -DGEEKS4K_PROBE_C="$probe_c" -DBUILD_TESTING=OFF \
    -DLIBFUTURO_ENABLE_MUHTARI=OFF -DLIBFUTURO_ENABLE_GABBABOY=OFF \
    -DLIBFUTURO_BUILD_WEB=OFF -DLIBFUTURO_NESTURBATOR_EXPERIMENTAL_PACKAGE=OFF
cmake --build "$work/build" --config Release --target geeks4k_probe --parallel
if [ -x "$work/build/Release/geeks4k_probe" ]; then
    "$work/build/Release/geeks4k_probe"
else
    "$work/build/geeks4k_probe"
fi
