#!/bin/sh
# Runs the I/O/ASIC counter over every authored cartridge and, optionally, one
# retail CPR that must resolve inside .local/. Raw output and any retail-derived
# report stay under .local/io-counter/; the public record is a label, a digest
# and the totals line. A zero-finding run is a success.
# The cartridge list is sourced from cartridges.list; shellcheck cannot follow it.
# shellcheck disable=SC2154
set -eu
export LC_ALL=C

usage() {
    printf 'Usage: %s <build-dir> [--retail <path>] [--label <name>] [--frames <n>]\n' "$0" >&2
    exit 2
}

[ "$#" -ge 1 ] || usage
build_input=$1
shift
retail=''
label=retail-1
frames=300
while [ "$#" -gt 0 ]; do
    case "$1" in
        --retail)
            [ "$#" -ge 2 ] || usage
            retail=$2
            shift 2
            ;;
        --label)
            [ "$#" -ge 2 ] || usage
            label=$2
            shift 2
            ;;
        --frames)
            [ "$#" -ge 2 ] || usage
            frames=$2
            shift 2
            ;;
        *) usage ;;
    esac
done

case "$label" in
    '' | *[!A-Za-z0-9._-]*)
        printf 'invalid label\n' >&2
        exit 2
        ;;
esac
case "$frames" in
    '' | *[!0-9]*) usage ;;
esac
[ "$frames" -ge 1 ] && [ "$frames" -le 10000 ] || usage

# pwd -P keeps the containment prefix physical, so a retail file under a
# symlinked temp root is compared against the same real path.
here=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
source_root=$(CDPATH='' cd -- "$here/.." && pwd -P)
if ! build=$(CDPATH='' cd -- "$build_input" 2>/dev/null && pwd -P); then
    printf 'build directory is missing: %s\n' "$build_input" >&2
    exit 1
fi

# shellcheck source=tools/cartridges.list
. "$here/cartridges.list"

count=0
for name in $cartridges; do
    count=$((count + 1))
done
if [ "$count" -eq 0 ]; then
    printf 'No cartridges to check\n' >&2
    exit 1
fi

# Authored logs are $out/<name>.log and the retail log is $out/<label>.log, so
# a label equal to an authored cartridge name would overwrite that evidence.
for name in $cartridges; do
    if [ "$label" = "$name" ]; then
        printf 'invalid label: collides with an authored cartridge\n' >&2
        exit 2
    fi
done

diagnostic="$build/io_counter_diagnostic"
if [ ! -x "$diagnostic" ]; then
    printf 'io_counter_diagnostic is missing from %s\n' "$build" >&2
    exit 1
fi
for name in $cartridges; do
    if [ ! -f "$build/$name" ]; then
        printf '%s is missing from %s\n' "$name" "$build" >&2
        exit 1
    fi
done

sha256_file() {
    # Only a readable regular file is hashed; a digest tool prints the path on
    # stderr for anything else, which must never reach the wrapper's output.
    [ -f "$1" ] && [ -r "$1" ] || return 1
    if command -v sha256sum >/dev/null 2>&1; then
        result=$(sha256sum "$1" 2>/dev/null) || return 1
    elif command -v shasum >/dev/null 2>&1; then
        result=$(shasum -a 256 "$1" 2>/dev/null) || return 1
    else
        printf 'io counter: sha256sum or shasum -a 256 is required\n' >&2
        return 1
    fi
    digest=${result%% *}
    case "$digest" in
        *[!0123456789abcdef]*)
            printf 'io counter: digest utility returned an invalid SHA-256\n' >&2
            return 1
            ;;
    esac
    [ "${#digest}" -eq 64 ] || return 1
    printf '%s\n' "$digest"
}

out=$source_root/.local/io-counter
mkdir -p "$out"

for name in $cartridges; do
    digest=$(sha256_file "$build/$name") || exit 1
    if ! "$diagnostic" run "$build/$name" "$frames" >"$out/$name.log" 2>&1; then
        printf 'ERROR %s\n' "$name" >&2
        exit 1
    fi
    printf 'LABEL %s sha256=%s log=.local/io-counter/%s.log\n' "$name" "$digest" "$name"
    grep '^IO-COUNTER totals ' "$out/$name.log"
done

if [ -z "$retail" ]; then
    printf 'RETAIL none\n'
else
    reason=''
    if retail_dir=$(CDPATH='' cd -- "$(dirname -- "$retail")" 2>/dev/null && pwd -P); then
        retail_path="$retail_dir/$(basename -- "$retail")"
        case "$retail_path" in
            "$source_root/.local/"*) ;;
            *) reason=outside-local ;;
        esac
    else
        reason=outside-local
    fi
    # A symlink inside .local/ can still point outside it, so resolve the file
    # itself and require the target to stay contained. Never echo the path.
    if [ -z "$reason" ] && [ -L "$retail_path" ]; then
        resolved=''
        if resolved=$(readlink -f "$retail_path" 2>/dev/null) && [ -n "$resolved" ]; then
            :
        elif resolved=$(realpath "$retail_path" 2>/dev/null) && [ -n "$resolved" ]; then
            :
        else
            resolved=''
        fi
        if [ -z "$resolved" ]; then
            reason=unresolved-symlink
        else
            case "$resolved" in
                "$source_root/.local/"*) retail_path=$resolved ;;
                *) reason=symlink-escape ;;
            esac
        fi
    fi
    # A contained path that is a directory or unreadable has no digest to
    # record; refuse it with a neutral reason and never echo the path.
    if [ -z "$reason" ] && { [ ! -f "$retail_path" ] || [ ! -r "$retail_path" ]; }; then
        reason=not-readable
    fi
    if [ -n "$reason" ]; then
        printf 'RETAIL refused reason=%s\n' "$reason"
    else
        digest=$(sha256_file "$retail_path") || exit 1
        if ! "$diagnostic" run "$retail_path" "$frames" >"$out/$label.log" 2>&1; then
            printf 'ERROR %s\n' "$label" >&2
            exit 1
        fi
        printf 'LABEL %s sha256=%s log=.local/io-counter/%s.log\n' "$label" "$digest" "$label"
        grep '^IO-COUNTER totals ' "$out/$label.log"
    fi
fi

printf 'COUNTER-RUN format=1 cartridges=%s frames=%s gating=none\n' "$count" "$frames"
