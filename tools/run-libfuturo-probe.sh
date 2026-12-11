#!/bin/sh
set -eu

mode=source
if [ "${1:-}" = --installed ]; then
    mode=installed
    shift
fi
if [ "$#" -ne 1 ]; then
    printf 'Usage: %s [--installed] /path/to/libfuturo-checkout\n' "$0" >&2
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
if [ "$mode" = installed ]; then
    cmake --build "$work/build" --config Release --target libfuturo --parallel
    cmake --install "$work/build" --config Release --prefix "$work/staging"
    mkdir "$work/relocated" "$work/consumer"
    mv "$work/staging" "$work/relocated/sdk"
    rm -rf "$work/sdk" "$work/build"
    for original in sdk build staging; do
        if [ -e "$work/$original" ]; then
            printf 'Original SDK path still exists: %s\n' "$original" >&2
            exit 1
        fi
    done
    printf 'Installed SDK consumer on %s; original SDK source, build and staging paths are absent\n' "$(uname -sm)"
    cp "$probe_c" "$work/consumer/probe.c"
    cat > "$work/consumer/CMakeLists.txt" <<'CMAKE'
cmake_minimum_required(VERSION 3.20)
project(geeks4k_installed_probe LANGUAGES C)
find_package(libfuturo CONFIG REQUIRED PATHS "${SDK_PREFIX}" NO_DEFAULT_PATH)
file(REAL_PATH "${libfuturo_DIR}" package_dir)
cmake_path(IS_PREFIX SDK_PREFIX "${package_dir}" NORMALIZE in_prefix)
if(NOT in_prefix)
    message(FATAL_ERROR "Resolved libfuturo outside the relocated prefix")
endif()
message(STATUS "Relocated libfuturo package: ${package_dir}")
add_executable(geeks4k_probe probe.c)
target_compile_features(geeks4k_probe PRIVATE c_std_11)
target_link_libraries(geeks4k_probe PRIVATE libfuturo::libfuturo)
CMAKE
    # Canonicalize the relocated prefix for platforms with a symlinked TMPDIR.
    sdk_prefix=$(CDPATH='' cd -- "$work/relocated/sdk" && pwd -P)
    find "$sdk_prefix" -type f -name liblibfuturo.a -exec cmake -E sha256sum {} \;
    probe_build="$work/consumer-build"
    cmake -S "$work/consumer" -B "$probe_build" -DCMAKE_BUILD_TYPE=Release \
        -DSDK_PREFIX="$sdk_prefix" -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF \
        -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF
else
    probe_build="$work/build"
fi

cmake --build "$probe_build" --config Release --target geeks4k_probe --parallel
if [ -x "$probe_build/Release/geeks4k_probe" ]; then
    "$probe_build/Release/geeks4k_probe"
else
    "$probe_build/geeks4k_probe"
fi
