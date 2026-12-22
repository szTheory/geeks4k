#!/bin/sh
# Cheap consistency check: runs without a build and finishes in about a second.
# It reads the repository files and reports every disagreement before exiting.
set -eu
export LC_ALL=C

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"

status=0
fail() {
    printf 'consistency: %s\n' "$1" >&2
    status=1
}

tmp=$(mktemp -d "${TMPDIR:-/tmp}/geeks4k-consistency.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM

# exact_count FILE LINE: lines equal to LINE after stripping blanks at both ends.
exact_count() {
    # An unreadable file prints nothing, so num refuses it instead of reading 0.
    [ -r "$1" ] || return 0
    sed -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//' "$1" 2>/dev/null |
        grep -Fxc -- "$2" || true
}

# ere_count FILE ERE: lines matching the pattern.
ere_count() {
    [ -r "$1" ] || return 0
    grep -Ec -- "$2" "$1" 2>/dev/null || true
}

# num LABEL VALUE: refuse an empty or non-numeric count (unreadable file).
num() {
    case "$2" in
        '' | *[!0-9]*)
            fail "$1: could not count (file missing or unreadable)"
            return 1
            ;;
    esac
    return 0
}

# want LABEL COUNT EXPECTED
want() {
    if num "$1" "$2" && [ "$2" -ne "$3" ]; then
        fail "$1: found $2, expected $3"
    fi
}

# --- Section: version source -------------------------------------------------
version=''
if [ ! -f VERSION ]; then
    fail 'VERSION is missing'
elif [ "$(wc -l <VERSION | tr -d ' ')" != 1 ]; then
    fail 'VERSION must hold exactly one line'
else
    version=$(cat VERSION)
    if ! printf '%s\n' "$version" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+$'; then
        fail 'VERSION must be three dot-separated numbers'
        version=''
    fi
fi

# --- Section: version-statement helpers --------------------------------------
# norm FILE: the file's text on one line with blanks squeezed, so wrapping
# never hides or invents a match.
norm() {
    tr '\n' ' ' <"$1" 2>/dev/null | tr -s ' '
}

# version_token_re: one word carrying the version, any suffix and the trailing
# delimiter, so a suffixed statement cannot pass as the version statement.
version_token_re='[^ ]+'

# version_statement FILE PATTERN EXPECTED MISSING_MESSAGE DISAGREE_MESSAGE:
# every occurrence of PATTERN in FILE must equal EXPECTED exactly.
version_statement() {
    vs_found=$(norm "$1" | grep -Eo -- "$2" || true)
    if [ -z "$vs_found" ]; then
        fail "$4"
    elif printf '%s\n' "$vs_found" | grep -vFx -- "$3" | grep -q .; then
        fail "$5"
    fi
}

# --- Section: guide version statements ---------------------------------------
if [ -n "$version" ]; then
    guide=docs/playtest.md
    version_statement "$guide" "This bundle is geeks4k version $version_token_re," \
        "This bundle is geeks4k version $version," \
        "guide has no statement: This bundle is geeks4k version $version," \
        "guide statement disagrees with VERSION ($version): geeks4k version"
    version_statement "$guide" "\`geeks4k \($version_token_re\)\`" \
        "\`geeks4k ($version)\`" \
        "guide has no statement: \`geeks4k ($version)\`" \
        "guide statement disagrees with VERSION ($version): geeks4k core label"
fi

# --- Section: source use sites and CMake wiring ------------------------------
guard='#ifndef GEEKS4K_VERSION'
define_re='#[[:space:]]*(define|undef)[[:space:]]+GEEKS4K_VERSION'
literal_re='"[^"]*[0-9]\.[0-9][^"]*"'

f=src/libretro.c
want "$f version line" "$(exact_count $f '.library_version = GEEKS4K_VERSION,')" 1
want "$f library_version mentions" "$(ere_count $f 'library_version')" 1
want "$f define or undef" "$(ere_count $f "$define_re")" 0
want "$f quoted version literal" "$(ere_count $f "$literal_re")" 0
want "$f macro guard" "$(exact_count $f "$guard")" 1

f=tests/libretro_diagnostic.c
want "$f version check" "$(exact_count $f 'CHECK(info.library_version != NULL && strcmp(info.library_version, GEEKS4K_VERSION) == 0);')" 1
want "$f library_version strcmp" "$(ere_count $f 'strcmp.*library_version')" 1
want "$f define or undef" "$(ere_count $f "$define_re")" 0
want "$f quoted version literal" "$(ere_count $f "$literal_re")" 0
want "$f macro guard" "$(exact_count $f "$guard")" 1

if [ -f CMakeLists.txt ]; then
    grep -v '^[[:space:]]*#' CMakeLists.txt >"$tmp/cmake.txt" || true
else
    : >"$tmp/cmake.txt"
    fail 'CMakeLists.txt is missing'
fi
f=$tmp/cmake.txt
want 'CMake geeks4k_libretro definition' "$(exact_count "$f" 'target_compile_definitions(geeks4k_libretro PRIVATE GEEKS4K_VERSION=\"${GEEKS4K_VERSION}\")')" 1
want 'CMake libretro_diagnostic definition' "$(exact_count "$f" 'target_compile_definitions(libretro_diagnostic PRIVATE GEEKS4K_VERSION=\"${GEEKS4K_VERSION}\")')" 1
want 'CMake GEEKS4K_VERSION= lines' "$(ere_count "$f" 'GEEKS4K_VERSION=')" 2
want 'CMake VERSION read' "$(exact_count "$f" 'file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" GEEKS4K_VERSION LIMIT_COUNT 1)')" 1
want 'CMake file(STRINGS) lines' "$(ere_count "$f" 'file\(STRINGS.*GEEKS4K_VERSION')" 1
want 'CMake other assignments' "$(ere_count "$f" '^[[:space:]]*(set|string|list|unset)\(.*GEEKS4K_VERSION')" 0
want 'CMake crtc-read registration' "$(ere_count "$f" 'crtc-read')" 1
want 'CMake ppi-port-b registration' "$(ere_count "$f" 'gx4000_ppi_port_b COMMAND cartridge_diagnostic ppi-port-b')" 1
want 'CMake c1-fix registration' "$(ere_count "$f" 'gx4000_c1_fix COMMAND cartridge_diagnostic c1-fix')" 1
want 'CMake vsync-edge case' "$(ere_count "$f" 'vsync-edge')" 1
want 'CMake io-counter target' "$(ere_count "$f" 'add_executable\(io_counter_diagnostic')" 1
want 'CMake io-counter self-check' "$(ere_count "$f" 'gx4000_io_counter COMMAND io_counter_diagnostic self-check')" 1
want 'CMake io-counter equivalence' "$(ere_count "$f" 'gx4000_io_counter_equivalence COMMAND io_counter_diagnostic equivalence')" 1
want 'CMake io-counter boundaries' "$(ere_count "$f" 'gx4000_io_counter_boundaries COMMAND io_counter_diagnostic boundaries')" 1
want 'CMake io-counter machine source' "$(ere_count "$f" 'src/io_counter.c')" 1

# --- Section: state save contract -------------------------------------------
# The size, format version and magic are the release-facing compatibility
# contract. Pin the value, not only the name, so a table edit that changes the
# total cannot pass; the tests prove the serializer and the pins agree.
want 'gx4000.h state size' \
    "$(exact_count include/geeks4k/gx4000.h 'GX4000_STATE_SIZE = 1323676')" 1
want 'src/state.c format version' \
    "$(exact_count src/state.c 'STATE_FORMAT_VERSION = 1,')" 1
want 'src/state.c magic' "$(ere_count src/state.c 'GX4KSTAT')" 1
want 'CMake state source' "$(ere_count "$f" 'src/state.c')" 1
want 'CMake state diagnostic target' "$(ere_count "$f" 'add_executable\(state_diagnostic')" 1
for name in gx4000_state_round_trip gx4000_state_fresh gx4000_state_hostile \
    gx4000_state_mid_frame gx4000_state_omit gx4000_state_size_pin \
    gx4000_state_tick_sweep gx4000_libretro_state; do
    want "CMake $name" "$(ere_count "$f" "$name")" 1
done
want 'src/libretro.c serialize size' \
    "$(exact_count src/libretro.c 'return GX4000_STATE_SIZE;')" 1
want 'src/libretro.c serialization quirks' \
    "$(ere_count src/libretro.c 'SET_SERIALIZATION_QUIRKS')" 0
# Secondary check only: the tick-0 late-retrace test is the behavioral proof
# that a successful restore clears the presentation cache.
want 'src/libretro.c xrgb clear' \
    "$(exact_count src/libretro.c 'memset(xrgb, 0, sizeof(xrgb));')" 3

# --- Section: core info file -------------------------------------------------
# The info file repeats what the core reports, so both sides are pinned.
info=src/geeks4k_libretro.info
for line in 'display_name = "Amstrad - GX4000 (geeks4k)"' \
    'supported_extensions = "cpr"' 'corename = "geeks4k"'; do
    want "$info line: $line" "$(exact_count $info "$line")" 1
done
want "$info display_name lines" "$(ere_count $info '^[[:space:]]*display_name')" 1
want "$info savestate" "$(exact_count $info 'savestate = "true"')" 1
want "$info savestate_features" "$(exact_count $info 'savestate_features = "basic"')" 1
for line in '.library_name = "geeks4k",' '.valid_extensions = "cpr",'; do
    want "src/libretro.c line: $line" "$(exact_count src/libretro.c "$line")" 1
done

# --- Section: ES-DE custom-system snippet ------------------------------------
# The snippet replaces the bundled gx4000 system, so ES-DE skips the bundled
# entry and every mandatory element must be present. xmllint proves only that
# the XML is well-formed; the pins below are what refuse an entry ES-DE would
# skip for a missing mandatory tag.
snippet=docs/es-de/es_systems.xml
if ! command -v xmllint >/dev/null 2>&1; then
    fail 'xmllint is missing; install libxml2-utils on Debian/Ubuntu (macOS includes it)'
elif ! xmllint --noout --nonet "$snippet" 2>/dev/null; then
    fail "$snippet is not well-formed XML"
fi
want 'snippet name' "$(exact_count "$snippet" '<name>gx4000</name>')" 1
want 'snippet fullname' "$(exact_count "$snippet" '<fullname>Amstrad GX4000</fullname>')" 1
want 'snippet path' "$(exact_count "$snippet" '<path>%ROMPATH%/gx4000</path>')" 1
want 'snippet extension' "$(exact_count "$snippet" '<extension>.cpr .CPR</extension>')" 1
want 'snippet command' "$(exact_count "$snippet" '<command label="geeks4k">%EMULATOR_RETROARCH% -L %CORE_RETROARCH%/geeks4k_libretro.so %ROM%</command>')" 1
want 'snippet platform' "$(exact_count "$snippet" '<platform>gx4000</platform>')" 1
want 'snippet theme' "$(exact_count "$snippet" '<theme>gx4000</theme>')" 1
want 'snippet core' "$(ere_count "$snippet" 'geeks4k_libretro\.so')" 1
# Override only the bundled gx4000 system; a second system must be refused.
# A structural count also sees a second system written on one line.
want 'snippet systems' \
    "$(xmllint --xpath 'count(/systemList/system)' "$snippet" 2>/dev/null)" 1
want 'snippet system list close' "$(exact_count "$snippet" '</systemList>')" 1

# --- Section: shared helpers for the sections below --------------------------
# has_token FILE NAME: NAME as a whole token in the non-comment lines of FILE.
# The delimiter class includes the hyphen and the dot, so a short name inside
# a longer one does not count.
has_token() {
    ht_pat=$(printf '%s\n' "$2" | sed 's/\./\\./g')
    grep -v '^[[:space:]]*#' "$1" 2>/dev/null |
        grep -Eq "(^|[^A-Za-z0-9._-])${ht_pat}(\$|[^A-Za-z0-9._-])"
}

# set_line: turn sorted names on stdin into one line for a failure message.
set_line() {
    sort | tr '\n' ' '
}

# --- Section: cartridge list shape -------------------------------------------
list=tools/cartridges.list
cartridges=''
list_ok=0
if [ ! -f "$list" ]; then
    fail "$list is missing"
else
    # shellcheck source=tools/cartridges.list
    . "$root/$list"
    count=0
    for name in $cartridges; do
        count=$((count + 1))
        if ! printf '%s\n' "$name" | grep -Eq '^libretro-[a-z0-9-]+\.cpr$'; then
            fail "list entry is not a libretro cartridge name: $name"
        fi
    done
    if [ "$count" -eq 0 ]; then
        fail "$list names no cartridges"
    else
        list_ok=1
        dups=$(for name in $cartridges; do printf '%s\n' "$name"; done | sort | uniq -d | tr '\n' ' ')
        [ -z "$dups" ] || fail "$list repeats: $dups"
        for name in $cartridges; do
            [ "$name" != libretro-timing.cpr ] || fail "$list must not name the timing cartridge"
        done
    fi
fi

# --- Section: counter wrapper -------------------------------------------------
# The wrapper sources the one authored list and must not hard-code a cartridge
# path, so cartridges.list stays the single source of the bundle.
wrapper=tools/run-io-counter.sh
if [ ! -f "$wrapper" ]; then
    fail "$wrapper is missing"
else
    want 'run-io-counter sources the list' \
        "$(grep -v '^[[:space:]]*#' "$wrapper" 2>/dev/null | grep -Fc -- 'cartridges.list' || true)" 1
    want 'run-io-counter hard-codes a cartridge name in a path' \
        "$(grep -v '^[[:space:]]*#' "$wrapper" 2>/dev/null | grep -c '/libretro-' || true)" 0
fi

# --- Section: guide cartridge bullets ----------------------------------------
guide=docs/playtest.md
if [ "$list_ok" -eq 1 ] && [ -f "$guide" ]; then
    want_set=$(for name in $cartridges; do printf '%s\n' "$name"; done | sort | set_line)
    have_set=$(grep '^- .libretro-[a-z0-9-]*\.cpr.' "$guide" |
        sed 's/^- .\(libretro-[a-z0-9-]*\.cpr\).*/\1/' | sort | set_line)
    if [ "$want_set" != "$have_set" ]; then
        fail "guide bullets differ from the list: list [ $want_set] guide [ $have_set]"
    fi

    # --- Section: guide file table and the packager's fixed members ---------
    fixed_members='geeks4k_libretro.so geeks4k_libretro.info BUILD.txt LICENSE NOTICE README.md SHA256SUMS THIRD-PARTY-NOTICES.txt'
    want_set=$({ for name in $cartridges $fixed_members; do printf '%s\n' "$name"; done; } | sort | set_line)
    have_set=$(grep '^| `' "$guide" | sed 's/^| `\([^`]*\)`.*/\1/' | sort | set_line)
    if [ "$want_set" != "$have_set" ]; then
        fail "guide file table differs from the archive members: expected [ $want_set] guide [ $have_set]"
    fi
    for name in $fixed_members; do
        has_token tools/package-playtest.sh "$name" ||
            fail "tools/package-playtest.sh does not name the archive member $name"
    done

    # --- Section: count words ------------------------------------------------
    case "$count" in
        5) word=five ;;
        6) word=six ;;
        7) word=seven ;;
        8) word=eight ;;
        9) word=nine ;;
        *) word=''; fail "extend the count table for $count cartridges" ;;
    esac
    if [ -n "$word" ]; then
        norm "$guide" | grep -qF -- "all $word cartridges" ||
            fail "guide does not say: all $word cartridges"
        norm README.md | grep -qF -- "$word authored cartridges" ||
            fail "README.md does not say: $word authored cartridges"
        # The release notes start a sentence with the count, so ignore case.
        norm docs/release-notes.md | grep -qiF -- "$word authored cartridges" ||
            fail "docs/release-notes.md does not say: $word authored cartridges"
    fi

    # --- Section: scripts use the list and the runner -----------------------
    for f in tools/stage-libretro.sh tools/package-playtest.sh; do
        for use in cartridges.list run-libretro-checks; do
            grep -v '^[[:space:]]*#' "$f" 2>/dev/null | grep -Fq -- "$use" ||
                fail "$f does not use $use"
        done
        hard=$(grep -v '^[[:space:]]*#' "$f" 2>/dev/null | grep -c '/libretro-' || true)
        [ "$hard" = 0 ] || fail "$f hard-codes a cartridge name in a path"
    done
    runner=tools/run-libretro-checks.sh
    grep -v '^[[:space:]]*#' "$runner" 2>/dev/null | grep -Fq 'cartridges.list' ||
        fail "$runner does not source the list"
    for name in $cartridges; do
        has_token "$runner" "$name" || fail "$runner has no arm for $name"
    done
fi

# --- Section: documents and unmeasured claims --------------------------------
notes=docs/release-notes.md

# --- Section: ES-DE guide ----------------------------------------------------
# The guide is the only install instruction for the ES-DE route.
if [ -f "$guide" ]; then
    norm "$guide" | grep -qF -- '~/.var/app/org.libretro.RetroArch/config/retroarch/cores' ||
        fail 'guide does not name the Flatpak core path'
    norm "$guide" | grep -qF -- '~/ES-DE/custom_systems/es_systems.xml' ||
        fail 'guide does not say where to save the file: ~/ES-DE/custom_systems/es_systems.xml'
    norm "$guide" | grep -qF -- 'defaults to Caprice32' ||
        fail 'guide does not say the bundled gx4000 system defaults to Caprice32'
    norm "$guide" | grep -qF -- '/app/share/libretro/info' ||
        fail 'guide does not name the core info path'
    norm "$guide" | grep -qF -- 'started again' ||
        fail 'guide does not say ES-DE must be started again'
    for line in '<name>gx4000</name>' '<extension>.cpr .CPR</extension>' \
        '<command label="geeks4k">%EMULATOR_RETROARCH% -L %CORE_RETROARCH%/geeks4k_libretro.so %ROM%</command>'; do
        want "guide inline XML line: $line" "$(exact_count "$guide" "$line")" 1
    done
    # The fenced block is the copy a player saves, so it must be the same file
    # as the validated snippet, not just carry the same key lines.
    awk '/^```xml$/{on=1;next} /^```$/{on=0} on' "$guide" \
        >"$tmp/guide-es_systems.xml"
    if command -v xmllint >/dev/null 2>&1 &&
        ! xmllint --noout --nonet "$tmp/guide-es_systems.xml" 2>/dev/null; then
        fail 'guide inline XML is not well-formed'
    elif ! cmp -s "$tmp/guide-es_systems.xml" "$snippet"; then
        fail 'guide inline XML differs from docs/es-de/es_systems.xml'
    fi
fi

phrases='two-channel spacing|pause count of 1 with a nonzero prescaler|ROM select 7|live pacing on this build is not yet measured|loaded and unloaded two of its authored cartridges|DMA interrupt behaviour was measured|ASIC relock|soft scroll behaviour was measured|Write timing is an inference|low three raster bits|specification says they hold random data|unresolved between emulators|placement was not measured on hardware|A started VSYNC pulse is now counted to its width|VSYNC length follows documented CRTC 3/4 behaviour and was not measured on hardware|quieter high tones remain unlistened|not a GX4000 recording'
stale='not part of the playtest bundle'
if [ ! -f "$notes" ]; then
    fail "$notes is missing"
fi
oldifs=$IFS
IFS='|'
for phrase in $phrases; do
    IFS=$oldifs
    for f in "$guide" "$notes"; do
        [ -f "$f" ] || continue
        norm "$f" | grep -qF -- "$phrase" || fail "$f lacks the phrase: $phrase"
    done
    IFS='|'
done
IFS=$oldifs
# The corrected notes sentence pins the rising-edge rule. The guide states the
# same rule with a different subject, so this stays out of the shared list.
norm "$notes" | grep -qF -- 'resynchronises only on a VSYNC rising edge' ||
    fail "$notes lacks the phrase: resynchronises only on a VSYNC rising edge"
# The guide states the same rule with a different subject. Pin it separately so
# an edit that flips or drops the guide's clause is refused, not only the
# notes'.
norm "$guide" | grep -qF -- 'resynchronise the raster interrupt divider only on a VSYNC rising edge' ||
    fail "$guide lacks the phrase: resynchronise the raster interrupt divider only on a VSYNC rising edge"
# The phrase above would still match with the negation deleted.
for f in "$guide" "$notes"; do
    [ -f "$f" ] || continue
    norm "$f" | grep -Eq 'None of (this|the following) DMA interrupt behaviour was measured' ||
        fail "$f does not say the DMA interrupt behaviour is unmeasured"
done
for f in "$guide" "$notes"; do
    [ -f "$f" ] || continue
    norm "$f" | grep -qF 'None of the following soft scroll behaviour was measured' ||
        fail "$f does not say the soft scroll behaviour is unmeasured"
done
for sentence in 'None of this DMA interrupt behaviour was measured' 'None of this was measured' \
    'placement was not measured on hardware'; do
    norm README.md | grep -qF -- "$sentence" || fail "README.md does not say: $sentence"
done
# The reference-derived limits are additive to the unmeasured sentences above.
# README and the guide each carry their own phrase, so neither can silently
# lose it; the shared guide-and-notes `phrases` list above stays untouched.
norm README.md | grep -qF -- 'reference-derived' ||
    fail 'README.md does not say: reference-derived'
norm "$guide" | grep -qF -- 'reference-derived' ||
    fail 'docs/playtest.md does not say: reference-derived'
# The negation is the substance the phase added. Pin each document's phrase so
# an edit that flips it to "measured" is refused, not only one that drops the
# word reference-derived.
norm README.md | grep -qF -- 'none was measured on GX4000 hardware' ||
    fail 'README.md does not say: none was measured on GX4000 hardware'
norm "$guide" | grep -qF -- 'were not measured on hardware' ||
    fail 'docs/playtest.md does not say: were not measured on hardware'
# The 0.14.0 files predate these source changes, so refuse a sentence that
# claims 0.14.0 contains them. The 0.15.0 files carry the CRTC/VSYNC work and
# save states but not the I/O/ASIC counter, so refuse a 0.15.0 counter claim
# too.
#
# Sentence scope is load-bearing: norm() joins a document into one line, so a
# bare grep lets one negated sentence excuse a false claim elsewhere. Each
# candidate sentence is tested on its own.
#
# A true sentence that negates the object must pass — "0.14.0 contains no save
# states", "0.15.0 contains the changes but not the I/O counter". The negation
# is therefore matched inside the same sentence, word-bounded so "no" inside
# "north" or "cannot" does not silence a real claim.
#
# The verb and noun forms are the ones prose actually uses: contain/contains,
# include/includes, and save state / save-state / savestate. A bare "changes"
# is deliberately absent — "0.14.0 contains bug fixes and other changes" is
# true and must not be refused; only the release's own change names count.
claim_014='0\.14\.0[^.]*(contains?|includes?)[^.]*((the|these|those) changes?|either change|phase 3[45]|crtc|vsync|counter|i/o|save[ -]?states?|savestates?)'
claim_015='0\.15\.0[^.]*(contains?|includes?)[^.]*(counter|i/o|asic counter)'
claim_neg='(^|[^a-z])(no|not|none|never|without)([^a-z]|$)'
# Print every sentence that makes an affirmative claim.
claim_sentences() {
    norm "$1" | awk -v claim="$2" -v neg="$3" '
        {
            n = split(tolower($0), parts, /\. /)
            for (i = 1; i <= n; i++)
                if (parts[i] ~ claim && parts[i] !~ neg) print parts[i]
        }'
}
for f in README.md "$guide" "$notes"; do
    [ -f "$f" ] || continue
    [ -z "$(claim_sentences "$f" "$claim_014" "$claim_neg")" ] ||
        fail '0.14.0 release claim: README.md, docs/playtest.md or docs/release-notes.md claims 0.14.0 contains the changes'
    [ -z "$(claim_sentences "$f" "$claim_015" "$claim_neg")" ] ||
        fail '0.15.0 release claim: README.md, docs/playtest.md or docs/release-notes.md claims 0.15.0 contains the counter'
done
if [ -f "$notes" ] && [ -n "$version" ]; then
    version_statement "$notes" "This is geeks4k version $version_token_re\." \
        "This is geeks4k version $version." \
        "$notes has no statement: This is geeks4k version $version." \
        "$notes version statement disagrees with VERSION ($version)"
fi
# The per-release Deck sentence names the archive actually tested, not the
# bytes being handed over: the 2026-12-21 run used an earlier 0.15.0 archive
# whose core and bundled documentation both differ from these files. Pin the
# archive token and refuse a sentence that moves that run onto this version.
if [ -n "$version" ]; then
    for f in "$guide" "$notes"; do
        [ -f "$f" ] || continue
        norm "$f" | grep -qF -- 'Deck QA ran an earlier 0.15.0 archive' ||
            fail "$f has no statement: Deck QA ran an earlier 0.15.0 archive"
        if norm "$f" | grep -Eq -- "Deck QA ran [^.]*$version[^.]*(files|bytes)"; then
            fail "$f Deck statement names the wrong archive: Deck QA ran $version files"
        fi
    done
fi
# section FILE HEADING: the text under that heading, up to the next one.
section() {
    awk -v want="## $2" '/^## / { on = ($0 == want); next } on' "$1" 2>/dev/null |
        tr '\n' ' ' | tr -s ' '
}

# What this release adds: a name is added for each change of a release, and
# older names stay while their statements stay true. The guide's v0.14.0-era
# picture and sound names moved out of its change list, so each pin follows the
# fact into the section that still carries it.
for name in 768x272 177:136 'high tones are quieter'; do
    section "$guide" 'Limits' | grep -qF -- "$name" ||
        fail "$guide limits lack: $name"
done
for name in 768x272 177:136; do
    section "$notes" 'The picture' | grep -qF -- "$name" ||
        fail "$notes picture lacks: $name"
done
section "$notes" 'Sound' | grep -qF -- 'High tones are quieter' ||
    fail "$notes sound lacks: High tones are quieter"
# The notes' v0.14.0-era facts and the VSYNC rules moved out of its change list
# into the sections that still state them, so each pin follows its fact.
for name in 'stride of 2304' 'A started VSYNC pulse is now counted to its width' \
    'resynchronises only on a VSYNC rising edge' 'Plus/GX4000 level' \
    'half-bright colours are darker' 'value 6 of 15' \
    'no GX4000 hardware was measured'; do
    section "$notes" 'The picture' | grep -qF -- "$name" ||
        fail "$notes picture lacks: $name"
done
# The guide's change list names only the 0.15.0 to 0.16.0 changes. The seven
# v0.14.0-era bullets must not return there; the same facts legitimately live
# in ## Limits, so the check is scoped to the change-list section rather than
# the whole document.
for name in 'fixed 768x272 canvas with border' \
    'HSYNC and VSYNC now place the picture' \
    'blanked after the first picture now shows border colour' \
    'Native frames are now 768x272' \
    'A started VSYNC pulse is now counted to its width' \
    'average of the AY output over its interval' \
    'half-bright colours are darker'; do
    if section "$guide" 'Changes since the previous playtest bundle' |
        grep -Fq -- "$name"; then
        fail "$guide change list repeats a v0.14.0 bullet: $name"
    fi
done
grep -Fxq '## What changed since 0.15.0' "$notes" ||
    fail "$notes heading is not: ## What changed since 0.15.0"
norm "$notes" | grep -qF 'reset stack' ||
    fail "$notes omits the C2 support boundary: reset stack"

# Wordings that would claim more than the recorded evidence. The negated
# sentences the documents carry do not match them.
overclaim='(have|has) been (run|tested|verified) on (a |the )?Steam Deck'
overclaim="$overclaim|(was|were) (run|tested|verified) on (a |the )?Steam Deck"
overclaim="$overclaim|commercial (game|cartridge)s? (runs?|plays?|works?|loads?)"
overclaim="$overclaim|commercial compatibility (is |was |has been )?(verified|confirmed)"
overclaim="$overclaim|pacing (is|was|has been) (verified|confirmed|measured)"
for f in "$guide" "$notes" README.md; do
    if [ -f "$f" ] && norm "$f" | grep -Eiq -- "$overclaim"; then
        fail "$f claims more than was observed"
    fi
done

# The inverse of claim_neg: the 2026-12-21 Deck QA run is a RetroArch run of
# 0.15.0 bytes, so a sentence that denies any such run is false. Keep the match
# sentence-scoped with [^.]* and require the run verb and "RetroArch" so a true
# sentence naming the earlier 0.15.0 archive passes. The alternation covers
# both orders of the version and the run, and both orders inside the run
# phrase, so wording order cannot hide the claim.
fn_neg='(^|[^a-z])(no|never|none|not|without)([^a-z]|$)'
fn_arch='retroarch[^.]*(run|ran|tested|used)|(run|ran|tested|used)[^.]*retroarch'
false_neg_015="($fn_neg)[^.]*($fn_arch)[^.]*0\.15\.0"
false_neg_015="$false_neg_015|($fn_neg)[^.]*0\.15\.0[^.]*($fn_arch)"
false_neg_015="$false_neg_015|0\.15\.0[^.]*($fn_neg)[^.]*($fn_arch)"
false_neg_015="$false_neg_015|retroarch[^.]*($fn_neg)[^.]*(run|ran|tested|used)[^.]*0\.15\.0"
for f in README.md "$guide" "$notes"; do
    if [ -f "$f" ] && norm "$f" | grep -Eiq -- "$false_neg_015"; then
        fail "$f denies a RetroArch run of 0.15.0 bytes"
    fi
done

# --- Section: measured wording and the publish order -------------------------
# The measured facts and the publish order are the public record, so the cheap
# gate pins them. The retired audibility wording must not return.
for f in "$guide" "$notes"; do
    [ -f "$f" ] || continue
    for phrase in 'Plus/GX4000 level' 'half-bright colours are darker' \
        'value 6 of 15' 'no GX4000 hardware was measured'; do
        norm "$f" | grep -qF -- "$phrase" ||
            fail "$f lacks the colour phrase: $phrase"
    done
    norm "$f" | grep -qF -- 'power above 12 kHz fell from 87.5 percent to 3.2 percent of full-scale total power' ||
        fail "$f lacks the measured high-band sentence"
done
workflow=docs/maintainer-workflow.md
for phrase in 'tag the pull request' 'gh workflow run platforms.yml --ref' '.sha256 sidecar'; do
    norm "$workflow" | grep -qF -- "$phrase" ||
        fail "$workflow lacks the publish-order phrase: $phrase"
done
retired='barely audible|quieter and cleaner'
for f in "$guide" "$notes"; do
    [ -f "$f" ] || continue
    if norm "$f" | grep -Eiq -- "$retired"; then
        fail "$f carries the retired audibility wording"
    fi
done
# The retired R12 wording presented a non-gap as a gap. The video path masks
# page bits 7-6 into a 14-bit display start; the unmodelled case is the 32K
# managed-size carry, so refuse the old sentence wherever it returns.
retired_r12='R12 page bits[^.]*(are |is |was |were )?not (modelled|modeled)'
for f in README.md "$guide" "$notes"; do
    [ -f "$f" ] || continue
    if norm "$f" | grep -Eiq -- "$retired_r12"; then
        fail "$f presents R12 page bits as a gap"
    fi
done

# --- Section: hosted checks --------------------------------------------------
# Both Linux jobs that run tools/check.sh install xmllint first; the macOS job
# already has the system copy and the Windows job does not run the check.
f=.github/workflows/public-history.yml
for line in '- run: tools/check-public-tree.sh --history HEAD' \
    'run: sudo apt-get update && sudo apt-get install -y libxml2-utils' \
    'CFLAGS: -fsanitize=address,undefined -fno-sanitize-recover=all -g' \
    'run: tests/platform_gate.sh' 'run: tests/public_tree_gate.sh'; do
    want "$f line: $line" "$(exact_count $f "$line")" 1
done
f=.github/workflows/platforms.yml
want "$f line: xmllint install" \
    "$(exact_count "$f" 'run: sudo apt-get update && sudo apt-get install -y libxml2-utils')" 1

for f in "$guide" README.md; do
    if [ -f "$f" ] && norm "$f" | grep -qF -- "$stale"; then
        fail "$f places a cartridge outside the playtest bundle"
    fi
done

if [ "$status" -eq 0 ]; then
    printf 'consistency: ok (version %s)\n' "$version"
fi
exit "$status"
