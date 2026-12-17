#!/bin/sh
# The cartridge list is sourced from cartridges.list; shellcheck does not follow it.
# shellcheck disable=SC2154
# Runs the libretro diagnostic once per listed cartridge.
set -eu
export LC_ALL=C

if [ "$#" -ne 3 ]; then
    printf 'Usage: %s diagnostic core cartridge-directory\n' "$0" >&2
    exit 2
fi
diagnostic=$1
core=$2
directory=$3

here=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
# shellcheck source=tools/cartridges.list
. "$here/cartridges.list"

for name in $cartridges; do
    if [ ! -f "$directory/$name" ]; then
        printf '%s is missing from %s\n' "$name" "$directory" >&2
        exit 1
    fi
done

count=0
pair_av=''
pair_asic=''
for name in $cartridges; do
    case "$name" in
        libretro-av.cpr) pair_av=$directory/$name ;;
        libretro-asic.cpr) pair_asic=$directory/$name ;;
        libretro-ay.cpr) "$diagnostic" --ay "$core" "$directory/$name" >&2 ;;
        libretro-dma.cpr) "$diagnostic" --dma "$core" "$directory/$name" >&2 ;;
        libretro-dma-list.cpr) "$diagnostic" --dma-list "$core" "$directory/$name" >&2 ;;
        libretro-dma-channels.cpr) "$diagnostic" --dma-channels "$core" "$directory/$name" >&2 ;;
        libretro-dma-irq.cpr) "$diagnostic" --dma-irq "$core" "$directory/$name" >&2 ;;
        libretro-scroll.cpr) "$diagnostic" --scroll "$core" "$directory/$name" >&2 ;;
        libretro-split.cpr) "$diagnostic" --split "$core" "$directory/$name" >&2 ;;
        *)
            printf 'No libretro check is defined for %s\n' "$name" >&2
            exit 1
            ;;
    esac
    count=$((count + 1))
done

if [ "$count" -eq 0 ]; then
    printf 'No cartridges to check\n' >&2
    exit 1
fi

if [ -n "$pair_av" ] || [ -n "$pair_asic" ]; then
    if [ -z "$pair_av" ] || [ -z "$pair_asic" ]; then
        printf 'The av and asic cartridges are checked together; list both or neither\n' >&2
        exit 1
    fi
    "$diagnostic" "$core" "$pair_av" "$pair_asic" >&2
fi
printf 'libretro checks passed for %s cartridges\n' "$count" >&2
