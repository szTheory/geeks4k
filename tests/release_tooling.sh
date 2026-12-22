#!/bin/sh
# Mutation test for the release tooling. Each case edits a fresh copy of the
# tree and expects tools/check-consistency.sh to refuse it.
# The cartridge list is sourced later; shellcheck does not follow it.
# shellcheck disable=SC2154
set -eu
export LC_ALL=C

if [ "$#" -ne 1 ]; then
    printf 'Usage: %s <cmake-build-dir>\n' "$0" >&2
    exit 2
fi
build_dir=$(CDPATH='' cd -- "$1" && pwd)

source_root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/geeks4k-release-tooling.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

failures=''
rejected=0
cases=0

# The cases follow VERSION: its value, a form for sed patterns, and the next
# patch number as a version that disagrees with it.
version=$(cat "$source_root/VERSION")
version_re=$(printf '%s\n' "$version" | sed 's/\./\\./g')
next=${version%.*}.$((${version##*.} + 1))

fail() {
    failures="$failures
$1"
}

fresh_copy() {
    cases=$((cases + 1))
    copy=$work/case$cases
    mkdir "$copy"
    for item in VERSION CMakeLists.txt README.md .github tools docs src tests include; do
        cp -R "$source_root/$item" "$copy/$item"
    done
}

# edit FILE SED_EXPRESSION: portable in-place edit that must change the file.
edit() {
    sed -e "$2" "$1" >"$1.new" || return 1
    if cmp -s "$1" "$1.new"; then
        printf 'mutation edit matched nothing: %s %s\n' "$1" "$2" >&2
        rm -f "$1.new"
        return 1
    fi
    mv "$1.new" "$1"
}

expect_accept() {
    fresh_copy
    if ! (cd "$copy" && tools/check-consistency.sh >/dev/null 2>&1); then
        failures="$failures
unmutated copy was refused"
    fi
}

# expect_reject NAME MESSAGE COMMAND: the mutated copy must be refused, and
# the refusal must carry MESSAGE, so an unrelated check cannot stand in for it.
expect_reject() {
    fresh_copy
    if ! (cd "$copy" && eval "$3"); then
        fail "mutation edit failed: $1"
        return 0
    fi
    if out=$(cd "$copy" && tools/check-consistency.sh 2>&1 >/dev/null); then
        failures="$failures
mutation survived: $1"
    elif ! printf '%s\n' "$out" | grep -Fq -- "$2"; then
        failures="$failures
mutation rejected for another reason: $1 (wanted: $2)"
    else
        rejected=$((rejected + 1))
    fi
}

# expect_ok NAME COMMAND: the mutated copy must still pass. Use it for a true
# sentence the gate must not refuse, so a later tightening cannot start
# refusing accurate prose.
expect_ok() {
    fresh_copy
    if ! (cd "$copy" && eval "$2"); then
        fail "mutation edit failed: $1"
        return 0
    fi
    if ! (cd "$copy" && tools/check-consistency.sh >/dev/null 2>&1); then
        failures="$failures
true sentence refused: $1"
    fi
}

expect_accept

# A stale expression must not pass as a mutation.
fresh_copy
if (cd "$copy" && edit VERSION 's/absent-from-VERSION/x/' 2>/dev/null); then
    fail 'edit accepted an expression that matched nothing'
fi

expect_reject 'VERSION changed alone' "guide statement disagrees with VERSION ($next)" 'echo $next >VERSION'
expect_reject 'VERSION malformed' 'VERSION must be three dot-separated numbers' 'echo 0.9 >VERSION'
expect_reject 'VERSION removed' 'VERSION is missing' 'rm VERSION'
expect_reject 'guide statement changed alone' "guide statement disagrees with VERSION ($version): geeks4k version" 'edit docs/playtest.md "s/geeks4k version $version/geeks4k version $next/"'
expect_reject 'guide menu footer changed alone' "guide statement disagrees with VERSION ($version)" 'edit docs/playtest.md "s/geeks4k ($version)/geeks4k ($next)/"'
expect_reject 'core plain literal' 'src/libretro.c quoted version literal: found 1, expected 0' 'edit src/libretro.c "s/GEEKS4K_VERSION,/\"$version\",/"'
expect_reject 'test plain literal' 'tests/libretro_diagnostic.c quoted version literal: found 1, expected 0' 'edit tests/libretro_diagnostic.c "s/, GEEKS4K_VERSION)/, \"$version\")/"'
expect_reject 'cmake definitions deleted' 'CMake geeks4k_libretro definition: found 0, expected 1' 'edit CMakeLists.txt "/target_compile_definitions.*GEEKS4K_VERSION/d"'
expect_reject 'core suffixed literal' 'src/libretro.c quoted version literal: found 1, expected 0' 'edit src/libretro.c "s/GEEKS4K_VERSION,/\"$version-dev\",/"'
expect_reject 'test two-number literal' 'tests/libretro_diagnostic.c quoted version literal: found 1, expected 0' 'edit tests/libretro_diagnostic.c "s/, GEEKS4K_VERSION)/, \"9.1\")/"'
expect_reject 'cmake literal values' 'CMake geeks4k_libretro definition: found 0, expected 1' 'edit CMakeLists.txt "/target_compile_definitions/s/\${GEEKS4K_VERSION}/$version-dev/"'
expect_reject 'cmake crtc-read registration deleted' 'CMake crtc-read registration: found 0, expected 1' 'edit CMakeLists.txt "/crtc-read/d"'
expect_reject 'cmake vsync-edge case deleted' 'CMake vsync-edge case: found 0, expected 1' 'edit CMakeLists.txt "s/ vsync-edge//"'
expect_reject 'cmake io-counter target deleted' 'CMake io-counter target: found 0, expected 1' 'edit CMakeLists.txt "/add_executable(io_counter_diagnostic/d"'
expect_reject 'cmake io-counter self-check deleted' 'CMake io-counter self-check: found 0, expected 1' 'edit CMakeLists.txt "/gx4000_io_counter COMMAND io_counter_diagnostic self-check/d"'
expect_reject 'cmake io-counter equivalence deleted' 'CMake io-counter equivalence: found 0, expected 1' 'edit CMakeLists.txt "/gx4000_io_counter_equivalence COMMAND io_counter_diagnostic equivalence/d"'
expect_reject 'cmake io-counter boundaries deleted' 'CMake io-counter boundaries: found 0, expected 1' 'edit CMakeLists.txt "/gx4000_io_counter_boundaries COMMAND io_counter_diagnostic boundaries/d"'
expect_reject 'cmake io-counter machine source removed' 'CMake io-counter machine source: found 0, expected 1' 'edit CMakeLists.txt "s/ src\/io_counter\.c//"'

# ---- cartridge, guide, script and document sections ----

expect_reject 'guide bullet removed' 'guide bullets differ from the list' 'edit docs/playtest.md "/^- .libretro-dma-channels\.cpr/d"'
expect_reject 'guide bullet for an unlisted cartridge' 'guide bullets differ from the list' 'printf "%s\n" "- \`libretro-extra.cpr\` is an extra." >>docs/playtest.md'
expect_reject 'guide table cartridge row removed' 'guide file table differs from the archive members' 'edit docs/playtest.md "/^| \`libretro-ay\.cpr\`/d"'
expect_reject 'guide table NOTICE row removed' 'guide file table differs from the archive members' 'edit docs/playtest.md "/^| \`NOTICE\`/d"'
expect_reject 'list loses its last name' 'guide bullets differ from the list' 'edit tools/cartridges.list "s/ libretro-split\.cpr\"/\"/"'
expect_reject 'list emptied' 'tools/cartridges.list names no cartridges' 'edit tools/cartridges.list "s/^cartridges=\".*\"\$/cartridges=\"\"/"'
expect_reject 'list gains a name' 'guide bullets differ from the list' 'edit tools/cartridges.list "s/^\(cartridges=\".*\)\"\$/\1 libretro-extra.cpr\"/"'
expect_reject 'guide count word stale' 'guide does not say: all nine cartridges' 'edit docs/playtest.md "s/all nine/all five/"'
expect_reject 'README count word stale' 'README.md does not say: nine authored cartridges' 'edit README.md "s/nine authored cartridges/five authored cartridges/"'
expect_reject 'release notes count word stale' 'docs/release-notes.md does not say: nine authored cartridges' 'edit docs/release-notes.md "s/Nine authored cartridges/Five authored cartridges/"'
expect_reject 'stage hard-codes a cartridge path' 'tools/stage-libretro.sh hard-codes a cartridge name in a path' 'printf "%s\n" "ls /libretro-av.cpr" >>tools/stage-libretro.sh'
expect_reject 'package hard-codes a cartridge path' 'tools/package-playtest.sh hard-codes a cartridge name in a path' 'printf "%s\n" "ls /libretro-av.cpr" >>tools/package-playtest.sh'
expect_reject 'run-io-counter stops sourcing the list' 'run-io-counter sources the list: found 0, expected 1' 'edit tools/run-io-counter.sh "s/cartridges\.list/cartridges.lst/g"'
expect_reject 'run-io-counter hard-codes a cartridge path' 'run-io-counter hard-codes a cartridge name in a path: found 1, expected 0' 'printf "%s\n" "ls /libretro-av.cpr" >>tools/run-io-counter.sh'
expect_reject 'package stops naming a fixed member' 'does not name the archive member THIRD-PARTY-NOTICES.txt' 'edit tools/package-playtest.sh "/^[[:space:]]*#/!s/THIRD-PARTY-NOTICES\.txt/THIRD-PARTY-NOTICES.TXT/g"'
expect_reject 'guide loses a required phrase' 'docs/playtest.md lacks the phrase: two-channel spacing' 'edit docs/playtest.md "s/two-channel spacing/two-channel gap/g"'
expect_reject 'notes lose a required phrase' 'docs/release-notes.md lacks the phrase: two-channel spacing' 'edit docs/release-notes.md "s/two-channel spacing/two-channel gap/g"'
expect_reject 'guide loses the relock limit' 'docs/playtest.md lacks the phrase: ASIC relock' 'edit docs/playtest.md "s/ASIC relock/relock/g"'
expect_reject 'notes lose the relock limit' 'docs/release-notes.md lacks the phrase: ASIC relock' 'edit docs/release-notes.md "s/ASIC relock/relock/g"'
expect_reject 'release notes deleted' 'docs/release-notes.md is missing' 'rm docs/release-notes.md'
expect_reject 'notes version changed alone' 'docs/release-notes.md version statement disagrees with VERSION' 'edit docs/release-notes.md "s/version $version_re/version $next/"'
# The Deck statement names the archive actually tested, so the archive token is
# pinned instead of the current version, and a sentence that moves the run onto
# the current archive is refused.
for f in docs/playtest.md docs/release-notes.md; do
    expect_reject "$f Deck archive token changed alone" \
        "$f has no statement: Deck QA ran an earlier 0.15.0 archive" \
        "edit $f 's/an earlier 0\.15\.0 archive/an earlier 0.14.0 archive/'"
    expect_reject "$f Deck sentence names the current archive" \
        "$f Deck statement names the wrong archive" \
        "printf '%s\n' 'Deck QA ran these $version files on a Steam Deck.' >>$f"
done
expect_reject 'guide bundle suffixed statement' "guide statement disagrees with VERSION ($version): geeks4k version" 'edit docs/playtest.md "s/geeks4k version $version_re,/geeks4k version $version-dev,/"'
expect_reject 'guide core-label suffixed statement' "guide statement disagrees with VERSION ($version): geeks4k core label" 'edit docs/playtest.md "s/geeks4k ($version_re)/geeks4k ($version-dev)/"'
expect_reject 'notes document suffixed statement' "docs/release-notes.md version statement disagrees with VERSION ($version)" 'edit docs/release-notes.md "s/version $version_re/version $version-dev/"'
expect_reject 'runner loses a list name arm' 'has no arm for libretro-dma-list.cpr' 'edit tools/run-libretro-checks.sh "s/libretro-dma-list\.cpr)/libretro-dma-lizt.cpr)/"'
expect_reject 'stale outside-the-bundle sentence in the guide' 'docs/playtest.md places a cartridge outside the playtest bundle' 'printf "%s\n" "These cartridges are not part of the playtest bundle." >>docs/playtest.md'
expect_reject 'stale outside-the-bundle sentence in README' 'README.md places a cartridge outside the playtest bundle' 'printf "%s\n" "These cartridges are not part of the playtest bundle." >>README.md'
expect_reject 'stage stops using the runner' 'tools/stage-libretro.sh does not use run-libretro-checks' 'edit tools/stage-libretro.sh "s/run-libretro-checks/run-other-checks/g"'
expect_reject 'package stops using the list' 'tools/package-playtest.sh does not use cartridges.list' 'edit tools/package-playtest.sh "s/cartridges\.list/cartridges.lst/g"'
expect_reject 'package drops NOTICE but keeps THIRD-PARTY-NOTICES.txt' 'does not name the archive member NOTICE' 'edit tools/package-playtest.sh "s/\([^A-Za-z0-9._-]\)NOTICE\([^A-Za-z0-9._-]\)/\1\2/g"'

for f in docs/playtest.md docs/release-notes.md; do
    for phrase in 'soft scroll behaviour was measured' 'low three raster bits' \
        'unresolved between emulators' '768x272' '177:136' 'live pacing on this build is not yet measured' \
        'placement was not measured on hardware' \
        'loaded and unloaded two of its authored cartridges' \
        'DMA interrupt behaviour was measured' \
        'high tones are quieter' 'never been listened to' 'not a GX4000 recording'; do
        # Join wrapped lines first, so the phrase is removed wherever it breaks.
        needle=$phrase
        case $phrase in
            768x272|177:136)
                case $f in
                    docs/playtest.md) want="$f limits lack: $phrase" ;;
                    *) want="$f picture lacks: $phrase" ;;
                esac ;;
            'high tones are quieter')
                case $f in
                    docs/playtest.md) want="$f limits lack: $phrase" ;;
                    docs/release-notes.md)
                        needle='High tones are quieter'
                        want="$f sound lacks: $needle" ;;
                esac ;;
            'never been listened to')
                needle='quieter high tones remain unlistened'
                want="$f lacks the phrase: $needle" ;;
            *) want="$f lacks the phrase: $phrase" ;;
        esac
        expect_reject "$f loses $phrase" "$want" \
            "awk '/^#/ { print \"\"; print; next } /^\$/ { print \"\"; print; next } { sub(/^ +/, \"\"); printf \"%s \", \$0 } END { print \"\" }' $f >$f.joined && mv $f.joined $f && edit $f 's/$needle/removed/g'"
    done
done
for f in docs/playtest.md docs/release-notes.md; do
    # The VSYNC length sentence contains a slash, so these use a vertical bar
    # delimiter; the join above is repeated so the phrase is removed wherever
    # it wraps.
    length='VSYNC length follows documented CRTC 3/4 behaviour and was not measured on hardware'
    join="awk '/^#/ { print \"\"; print; next } /^\$/ { print \"\"; print; next } { sub(/^ +/, \"\"); printf \"%s \", \$0 } END { print \"\" }' $f >$f.joined && mv $f.joined $f && edit $f "
    expect_reject "$f loses the VSYNC pulse sentence" "$f lacks the phrase: A started VSYNC pulse is now counted to its width" \
        "${join}'s|A started VSYNC pulse is now counted to its width|removed|'"
    expect_reject "$f loses the VSYNC length sentence" "$f lacks the phrase: $length" \
        "${join}'s|$length|removed|'"
    expect_reject "$f affirms VSYNC measurement" "$f lacks the phrase: $length" \
        "${join}'s|CRTC 3/4 behaviour and was not measured|CRTC 3/4 behaviour and was measured|'"
done
# The notes pin the rising-edge rule; the sentence wraps, so join before editing.
expect_reject 'notes lose the VSYNC rising-edge correction' \
    'docs/release-notes.md lacks the phrase: resynchronises only on a VSYNC rising edge' \
    "awk '/^#/ { print \"\"; print; next } /^\$/ { print \"\"; print; next } { sub(/^ +/, \"\"); printf \"%s \", \$0 } END { print \"\" }' docs/release-notes.md >docs/release-notes.md.joined && mv docs/release-notes.md.joined docs/release-notes.md && edit docs/release-notes.md 's/resynchronises only on a VSYNC rising edge/resynchronises as a pulse starts/'"
for f in docs/playtest.md docs/release-notes.md; do
    expect_reject "$f affirms soft scroll measurement" "$f does not say the soft scroll behaviour is unmeasured" \
        "edit $f 's/None of the following soft scroll/All of the following soft scroll/'"
done
# The notes baseline and the C2 support boundary are part of the public record,
# so a reverted heading or a dropped boundary is refused by name.
expect_reject 'notes heading names the wrong baseline' \
    'docs/release-notes.md heading is not: ## What changed since 0.15.0' \
    'edit docs/release-notes.md "s/^## What changed since 0.15.0/## What changed since 0.11.0/"'
expect_reject 'notes lose the C2 support boundary' \
    'docs/release-notes.md omits the C2 support boundary: reset stack' \
    "awk '/^#/ { print \"\"; print; next } /^\$/ { print \"\"; print; next } { sub(/^ +/, \"\"); printf \"%s \", \$0 } END { print \"\" }' docs/release-notes.md >docs/release-notes.md.joined && mv docs/release-notes.md.joined docs/release-notes.md && edit docs/release-notes.md 's/reset stack/reset state/'"
# The guide change list keeps the 0.15.0 to 0.16.0 scope. A re-added v0.14.0
# bullet is refused by name, scoped to that section, so the same fact can still
# live in ## Limits.
expect_reject 'guide change list repeats a v0.14.0 bullet' \
    'docs/playtest.md change list repeats a v0.14.0 bullet: fixed 768x272 canvas with border' \
    'awk "/^## Changes since the previous playtest bundle\$/ { print; print \"- The picture is now a fixed 768x272 canvas with border, at aspect 177:136.\"; next } { print }" docs/playtest.md >docs/playtest.md.new && mv docs/playtest.md.new docs/playtest.md'
expect_reject 'guide affirms interrupt measurement' 'docs/playtest.md does not say the DMA interrupt behaviour is unmeasured' 'edit docs/playtest.md "s/None of this DMA interrupt/All of this DMA interrupt/"'
expect_reject 'README affirms interrupt measurement' 'README.md does not say: None of this DMA interrupt' 'edit README.md "s/None of this$/All of this/"'
expect_reject 'README affirms soft scroll measurement' 'README.md does not say: None of this was measured' 'edit README.md "s/None of this was measured/All of this was measured/"'
expect_reject 'README affirms placement measurement' 'README.md does not say: placement was not measured on hardware' 'edit README.md "s/placement was not measured on hardware/placement was measured on hardware/"'
expect_reject 'README loses the reference-derived limits' 'README.md does not say: reference-derived' 'edit README.md "s/reference-derived//g"'
expect_reject 'guide loses the reference-derived limits' 'docs/playtest.md does not say: reference-derived' 'edit docs/playtest.md "s/reference-derived//g"'
expect_reject 'README affirms the reference-derived measurement' \
    'README.md does not say: none was measured on GX4000 hardware' \
    'edit README.md "s/none was measured on/each was measured on/"'
expect_reject 'guide affirms the reference-derived measurement' \
    'docs/playtest.md does not say: were not measured on hardware' \
    'edit docs/playtest.md "s/were not measured/were measured/"'
expect_reject 'README claims 0.14.0 contains the changes' '0.14.0 release claim: README.md, docs/playtest.md or docs/release-notes.md claims 0.14.0 contains the changes' 'printf "%s\n" "0.14.0 contains these changes." >>README.md'
expect_reject 'notes claim 0.15.0 contains the counter' '0.15.0 release claim: README.md, docs/playtest.md or docs/release-notes.md claims 0.15.0 contains the counter' 'printf "%s\n" "0.15.0 contains the I/O counter." >>docs/release-notes.md'
expect_reject 'notes claim 0.14.0 contains save states' '0.14.0 release claim: README.md, docs/playtest.md or docs/release-notes.md claims 0.14.0 contains the changes' 'printf "%s\n" "0.14.0 contains save states." >>docs/release-notes.md'
expect_reject 'README claims 0.14.0 contains the counter' '0.14.0 release claim: README.md, docs/playtest.md or docs/release-notes.md claims 0.14.0 contains the changes' 'printf "%s\n" "0.14.0 contains the counter." >>README.md'
# The plural verb and the hyphenated and one-word noun forms are the variants
# prose actually uses; each must be refused on its own.
expect_reject 'guide claims 0.14.0 in the plural verb form' '0.14.0 release claim: README.md, docs/playtest.md or docs/release-notes.md claims 0.14.0 contains the changes' 'printf "%s\n" "The 0.14.0 files contain save-state support." >>docs/playtest.md'
expect_reject 'README claims 0.14.0 savestate support' '0.14.0 release claim: README.md, docs/playtest.md or docs/release-notes.md claims 0.14.0 contains the changes' 'printf "%s\n" "0.14.0 contains savestate support." >>README.md'
expect_reject 'notes claim 0.15.0 includes the counter' '0.15.0 release claim: README.md, docs/playtest.md or docs/release-notes.md claims 0.15.0 contains the counter' 'printf "%s\n" "The 0.15.0 files include the I/O counter." >>docs/release-notes.md'
# A true sentence that negates the object must pass. Without these, a later
# tightening could start refusing accurate prose and no case would notice.
expect_ok 'a true negated 0.14.0 sentence is accepted' 'printf "%s\n" "0.14.0 contains no save states." >>README.md'
expect_ok 'a true 0.15.0 sentence with a negated counter is accepted' 'printf "%s\n" "0.15.0 contains the CRTC/VSYNC changes and save states but not the I/O counter." >>docs/release-notes.md'
# The 2026-12-21 Deck QA run is a RetroArch run of 0.15.0 bytes, so a sentence
# that denies any such run is refused. Both orders of the version and the run
# are proven, and a true sentence naming the earlier archive must still pass.
expect_reject 'notes deny a RetroArch run of 0.15.0 bytes' \
    'docs/release-notes.md denies a RetroArch run of 0.15.0 bytes' \
    'printf "%s\n" "No RetroArch run of any 0.15.0 bytes is claimed." >>docs/release-notes.md'
expect_reject 'README denies a 0.15.0 RetroArch run in version-first order' \
    'README.md denies a RetroArch run of 0.15.0 bytes' \
    'printf "%s\n" "No 0.15.0 RetroArch run exists." >>README.md'
expect_ok 'a true Deck sentence naming the earlier archive is accepted' \
    'printf "%s\n" "Deck QA ran an earlier 0.15.0 archive in RetroArch on 2026-12-21." >>docs/playtest.md'
expect_ok 'a true negated 0.15.0 sentence is accepted' \
    'printf "%s\n" "0.15.0 contains no ASIC counter." >>docs/release-notes.md'
# The guide states the rising-edge rule with its own subject; pin that clause
# too, so flipping it is refused and not only the notes'.
expect_reject 'guide loses the VSYNC rising-edge clause' \
    'docs/playtest.md lacks the phrase: resynchronise the raster interrupt divider only on a VSYNC rising edge' \
    "awk '/^#/ { print \"\"; print; next } /^\$/ { print \"\"; print; next } { sub(/^ +/, \"\"); printf \"%s \", \$0 } END { print \"\" }' docs/playtest.md >docs/playtest.md.joined && mv docs/playtest.md.joined docs/playtest.md && edit docs/playtest.md 's/resynchronise the raster interrupt divider only on a VSYNC rising edge/resynchronise the raster interrupt divider as a pulse starts/'"
expect_reject 'guide claims a Deck run' 'docs/playtest.md claims more than was observed' 'printf "%s\n" "These files have been run on a Steam Deck." >>docs/playtest.md'
expect_reject 'notes claim a commercial game' 'docs/release-notes.md claims more than was observed' 'printf "%s\n" "A commercial game runs correctly." >>docs/release-notes.md'
expect_reject 'README claims pacing' 'README.md claims more than was observed' 'printf "%s\n" "Physical pacing was verified." >>README.md'
expect_reject 'sanitizer flags removed' 'public-history.yml line: CFLAGS' 'edit .github/workflows/public-history.yml "/CFLAGS: -fsanitize/d"'
expect_reject 'public tree step removed' 'public-history.yml line: run: tests/public_tree_gate.sh' 'edit .github/workflows/public-history.yml "/run: tests\/public_tree_gate/d"'
expect_reject 'history check removed' 'public-history.yml line: - run: tools/check-public-tree.sh' 'edit .github/workflows/public-history.yml "/run: tools\/check-public-tree/d"'

# ---- ES-DE snippet and guide ----

expect_reject 'workflow xmllint install removed' \
    'public-history.yml line: run: sudo apt-get update && sudo apt-get install -y libxml2-utils' \
    'edit .github/workflows/public-history.yml "/run: sudo apt-get update/d"'
expect_reject 'platforms xmllint install removed' \
    'platforms.yml line: xmllint install: found 0, expected 1' \
    'edit .github/workflows/platforms.yml "/run: sudo apt-get update/d"'
expect_reject 'snippet core renamed' 'snippet core: found 0, expected 1' \
    'edit docs/es-de/es_systems.xml "s/geeks4k_libretro/geeks5k_libretro/"'
expect_reject 'snippet extension changed' 'snippet extension: found 0, expected 1' \
    'edit docs/es-de/es_systems.xml "s|<extension>.cpr .CPR</extension>|<extension>.bin .BIN</extension>|"'
expect_reject 'snippet platform removed' 'snippet platform: found 0, expected 1' \
    'edit docs/es-de/es_systems.xml "/<platform>gx4000<\/platform>/d"'
expect_reject 'snippet gains a second system' 'snippet systems: found 2, expected 1' \
    'awk "/<\/systemList>/ { print \"    <system>\"; print \"    </system>\" } { print }" docs/es-de/es_systems.xml > docs/es-de/es_systems.xml.new && mv docs/es-de/es_systems.xml.new docs/es-de/es_systems.xml'
expect_reject 'snippet gains a one-line second system' 'snippet systems: found 2, expected 1' \
    'awk "/<\/systemList>/ { print \"<system></system>\" } { print }" docs/es-de/es_systems.xml > docs/es-de/es_systems.xml.new && mv docs/es-de/es_systems.xml.new docs/es-de/es_systems.xml'
expect_reject 'guide inline XML edited alone' 'guide inline XML differs from docs/es-de/es_systems.xml' \
    'edit docs/playtest.md "/<fullname>Amstrad GX4000<\/fullname>/d"'
expect_reject 'guide inline XML left unclosed' 'guide inline XML is not well-formed' \
    'edit docs/playtest.md "s|</systemList>||"'
expect_reject 'guide loses the restart instruction' 'guide does not say ES-DE must be started again' \
    'edit docs/playtest.md "s/started again/reloaded/"'
expect_reject 'guide loses the save location' 'guide does not say where to save the file' \
    'edit docs/playtest.md "s|~/ES-DE/custom_systems/es_systems.xml|the ES-DE config folder|g"'

# ---- measured wording and publish order ----

expect_reject 'workflow loses the tag-the-PR-head rule' \
    'docs/maintainer-workflow.md lacks the publish-order phrase: tag the pull request' \
    "edit docs/maintainer-workflow.md 's/[Tt]ag the pull request/[Tt]ag the release/g'"
expect_reject 'notes lose the colour explanation' \
    'docs/release-notes.md lacks the colour phrase: value 6 of 15' \
    "edit docs/release-notes.md 's/value 6 of 15/value 7 of 15/'"
join="awk '/^#/ { print \"\"; print; next } /^\$/ { print \"\"; print; next } { sub(/^ +/, \"\"); printf \"%s \", \$0 } END { print \"\" }' docs/release-notes.md >docs/release-notes.md.joined && mv docs/release-notes.md.joined docs/release-notes.md && edit docs/release-notes.md "
expect_reject 'notes lose the measured high-band sentence' \
    'docs/release-notes.md lacks the measured high-band sentence' \
    "${join}'s/power above 12 kHz fell from 87.5 percent to 3.2 percent of full-scale total power/removed/g'"
expect_reject 'guide reintroduces barely audible' \
    'docs/playtest.md carries the retired audibility wording' \
    'printf "%s\n" "A barely audible tone." >>docs/playtest.md'
expect_reject 'notes reintroduce quieter and cleaner' \
    'docs/release-notes.md carries the retired audibility wording' \
    'printf "%s\n" "The output is quieter and cleaner." >>docs/release-notes.md'
expect_reject 'README reintroduces the R12 page-bits gap' \
    'README.md presents R12 page bits as a gap' \
    'printf "%s\n" "R12 page bits in the video path are not modelled." >>README.md'

# ---- core info file ----

expect_reject 'info display name edited' 'src/geeks4k_libretro.info line: display_name = "Amstrad - GX4000 (geeks4k)": found 0, expected 1' 'edit src/geeks4k_libretro.info "/^display_name/s/(geeks4k)/(other)/"'
expect_reject 'info extension edited' 'src/geeks4k_libretro.info line: supported_extensions = "cpr": found 0, expected 1' 'edit src/geeks4k_libretro.info "/^supported_extensions/s/cpr/bin/"'
expect_reject 'core library name edited' 'src/libretro.c line: .library_name = "geeks4k",: found 0, expected 1' 'edit src/libretro.c "/\.library_name/s/geeks4k/geeks5k/"'
expect_reject 'guide table info row removed' 'guide file table differs from the archive members' 'edit docs/playtest.md "/^| \`geeks4k_libretro\.info\`/d"'
expect_reject 'package stops naming the info file' 'does not name the archive member geeks4k_libretro.info' 'edit tools/package-playtest.sh "/^[[:space:]]*#/!s/geeks4k_libretro\.info/geeks4k_libretro.nfo/g"'

# ---- runner, stage and package sections ----

# shellcheck source=tools/cartridges.list
. "$source_root/tools/cartridges.list"
cartridge_count=0
for cart in $cartridges; do cartridge_count=$((cartridge_count + 1)); done
core_name=geeks4k_libretro.so

# Stand-ins live in a temp bin placed first on PATH of child commands only.
bin=$work/bin
mkdir "$bin"
stand_ins=''
if ! { [ "$(uname -s)" = Linux ] && [ "$(uname -m)" = x86_64 ]; }; then
    cat >"$bin/readelf" <<'STUB'
#!/bin/sh
if [ "$1" = -h ]; then
    printf '  Class:                             ELF64\n'
    printf '  Type:                              DYN (Shared object file)\n'
    printf '  Machine:                           Advanced Micro Devices X86-64\n'
fi
exit 0
STUB
    chmod +x "$bin/readelf"
    stand_ins="$stand_ins readelf"
fi
probe=$work/sum-probe
printf 'x\n' >"$probe"
if command -v sha256sum >/dev/null 2>&1 &&
   (cd "$work" && sha256sum sum-probe >sum-probe.sums && sha256sum -c sum-probe.sums) >/dev/null 2>&1; then
    :
else
    cat >"$bin/sha256sum" <<'STUB'
#!/bin/sh
if [ "${1:-}" = -c ]; then
    shift
    exec shasum -a 256 -c "$@"
fi
exec shasum -a 256 "$@"
STUB
    chmod +x "$bin/sha256sum"
    stand_ins="$stand_ins sha256sum"
fi
if ! tar --version 2>/dev/null | grep -q GNU; then
    real_tar=$(command -v tar)
    cat >"$bin/tar" <<STUB
#!/bin/sh
COPYFILE_DISABLE=1
export COPYFILE_DISABLE
for arg in "\$@"; do
    shift
    case "\$arg" in
        --owner=*|--group=*|--mtime=*|--mode=*) ;;
        *) set -- "\$@" "\$arg" ;;
    esac
done
exec "$real_tar" "\$@"
STUB
    chmod +x "$bin/tar"
    stand_ins="$stand_ins tar"
fi
printf 'release tooling: stand-ins used:%s\n' "${stand_ins:- none}"

# fixture_dir DEST [OMIT]: core, diagnostics, build description and fixtures.
fixture_dir() {
    mkdir -p "$1"
    cp "$build_dir/$core_name" "$build_dir/libretro_diagnostic" \
        "$build_dir/io_counter_diagnostic" "$build_dir/playtest-build.txt" "$1/"
    for cart in $cartridges; do
        if [ "$cart" != "${2:-}" ]; then
            cp "$build_dir/$cart" "$1/$cart"
        fi
    done
}

# ---- counter wrapper -------------------------------------------------------

# ioct_tree DIR: an isolated copy of tools/ with its own .local/, so the
# wrapper's source root is the tree and the real source .local/ is untouched.
ioct_tree() {
    mkdir -p "$1"
    cp -R "$source_root/tools" "$1/tools"
    mkdir -p "$1/.local"
}

ioct_build=$work/ioct-build
fixture_dir "$ioct_build"

# A complete fixture directory prints one LABEL per listed name and RETAIL none.
ioct_complete=$work/ioct-complete
ioct_tree "$ioct_complete"
status=0
out=$("$ioct_complete/tools/run-io-counter.sh" "$ioct_build" 2>&1) || status=$?
if [ "$status" -ne 0 ]; then
    fail "counter wrapper refused a complete fixture directory (status $status)"
elif [ "$(printf '%s\n' "$out" | grep -c '^LABEL ')" -ne "$cartridge_count" ]; then
    fail 'counter wrapper did not print one LABEL per listed name'
elif ! printf '%s\n' "$out" | grep -q '^RETAIL none$'; then
    fail 'counter wrapper did not print RETAIL none'
elif ! printf '%s\n' "$out" | grep -q "^COUNTER-RUN format=1 cartridges=$cartridge_count frames=300 gating=none$"; then
    fail 'counter wrapper printed a wrong trailer'
elif [ "$(ls "$ioct_complete/.local/io-counter" | wc -l | tr -d ' ')" -ne "$cartridge_count" ]; then
    fail 'counter wrapper did not write one log per authored cartridge'
fi

# A missing authored cartridge is refused by name and exits 1.
ioct_missing_build=$work/ioct-missing-build
fixture_dir "$ioct_missing_build" libretro-split.cpr
ioct_missing=$work/ioct-missing
ioct_tree "$ioct_missing"
status=0
out=$("$ioct_missing/tools/run-io-counter.sh" "$ioct_missing_build" 2>&1) || status=$?
if [ "$status" -ne 1 ]; then
    fail "counter wrapper did not refuse a missing cartridge with status 1 (status $status)"
elif ! printf '%s\n' "$out" | grep -q 'libretro-split.cpr'; then
    fail 'counter wrapper refusal did not name the missing cartridge'
fi

# An empty authored list is refused instead of printing cartridges=0.
ioct_empty=$work/ioct-empty
ioct_tree "$ioct_empty"
edit "$ioct_empty/tools/cartridges.list" 's/^cartridges=".*"$/cartridges=""/'
status=0
out=$("$ioct_empty/tools/run-io-counter.sh" "$ioct_build" 2>&1) || status=$?
if [ "$status" -ne 1 ] || ! printf '%s\n' "$out" | grep -q 'No cartridges to check'; then
    fail "counter wrapper did not refuse an empty list with status 1 (status $status)"
fi

# Containment cases run from one isolated tree with its own .local/.
ioct_contain=$work/ioct-contain
ioct_tree "$ioct_contain"
mkdir "$ioct_contain/outside"
cp "$build_dir/libretro-av.cpr" "$ioct_contain/outside/target.cpr"

# A retail path outside .local/ is refused without echoing it or writing a log.
status=0
out=$("$ioct_contain/tools/run-io-counter.sh" "$ioct_build" \
    --retail "$ioct_contain/outside/target.cpr" 2>&1) || status=$?
if [ "$status" -ne 0 ]; then
    fail "counter wrapper treated an outside-.local refusal as an error (status $status)"
elif ! printf '%s\n' "$out" | grep -q '^RETAIL refused reason=outside-local$'; then
    fail 'counter wrapper did not refuse an outside-.local path with the neutral reason'
elif printf '%s\n' "$out" | grep -Fq "$ioct_contain"; then
    fail 'counter wrapper echoed the outside-.local path'
fi
[ ! -e "$ioct_contain/.local/io-counter/retail-1.log" ] ||
    fail 'counter wrapper wrote a log for a refused outside-.local path'

# A .local/ symlink whose target is outside .local/ is refused and writes no log.
ln -s "$ioct_contain/outside/target.cpr" "$ioct_contain/.local/escape.cpr"
status=0
out=$("$ioct_contain/tools/run-io-counter.sh" "$ioct_build" \
    --retail "$ioct_contain/.local/escape.cpr" 2>&1) || status=$?
if [ "$status" -ne 0 ] || ! printf '%s\n' "$out" | grep -q '^RETAIL refused reason=symlink-escape$'; then
    fail "counter wrapper did not refuse a .local symlink escape (status $status)"
fi
[ ! -e "$ioct_contain/.local/io-counter/retail-1.log" ] ||
    fail 'counter wrapper wrote a log for a refused symlink escape'

# A contained path that is a directory is refused with a neutral reason, and
# neither the path nor the digest tool's stderr reaches the output.
mkdir "$ioct_contain/.local/retail-dir.cpr"
status=0
out=$("$ioct_contain/tools/run-io-counter.sh" "$ioct_build" \
    --retail "$ioct_contain/.local/retail-dir.cpr" --label dir-retail 2>&1) || status=$?
if [ "$status" -ne 0 ]; then
    fail "counter wrapper treated a directory retail path as an error (status $status)"
elif ! printf '%s\n' "$out" | grep -q '^RETAIL refused reason=not-readable$'; then
    fail 'counter wrapper did not refuse a directory retail path with the neutral reason'
elif printf '%s\n' "$out" | grep -Fq 'retail-dir'; then
    fail 'counter wrapper echoed a directory retail path'
fi
[ ! -e "$ioct_contain/.local/io-counter/dir-retail.log" ] ||
    fail 'counter wrapper wrote a log for a directory retail path'

# A contained retail file produces a log and a LABEL with a 64-hex digest.
cp "$build_dir/libretro-av.cpr" "$ioct_contain/.local/retail.cpr"
status=0
out=$("$ioct_contain/tools/run-io-counter.sh" "$ioct_build" \
    --retail "$ioct_contain/.local/retail.cpr" --label retail-1 2>&1) || status=$?
if [ "$status" -ne 0 ]; then
    fail "counter wrapper refused a contained retail file (status $status)"
elif ! printf '%s\n' "$out" |
    grep -Eq '^LABEL retail-1 sha256=[0-9a-f]{64} log=\.local/io-counter/retail-1\.log$'; then
    fail 'counter wrapper did not print a contained retail LABEL with a 64-hex digest'
fi
[ -f "$ioct_contain/.local/io-counter/retail-1.log" ] ||
    fail 'counter wrapper wrote no log for a contained retail file'

# A contained retail basename with spaces and parentheses runs without echoing it.
cp "$build_dir/libretro-av.cpr" "$ioct_contain/.local/My Game (Rev 1).cpr"
status=0
out=$("$ioct_contain/tools/run-io-counter.sh" "$ioct_build" \
    --retail "$ioct_contain/.local/My Game (Rev 1).cpr" --label spaced 2>&1) || status=$?
if [ "$status" -ne 0 ]; then
    fail "counter wrapper refused a spaced contained retail filename (status $status)"
elif ! printf '%s\n' "$out" | grep -Eq '^LABEL spaced sha256=[0-9a-f]{64} '; then
    fail 'counter wrapper printed no LABEL for a spaced contained retail filename'
elif printf '%s\n' "$out" | grep -Fq 'My Game'; then
    fail 'counter wrapper echoed a spaced retail basename'
elif printf '%s\n' "$out" | grep -Fq "$ioct_contain"; then
    fail 'counter wrapper echoed a spaced retail path'
fi

# An invalid label and out-of-range frame counts are usage errors (status 2).
status=0
"$ioct_contain/tools/run-io-counter.sh" "$ioct_build" --label 'bad label' >/dev/null 2>&1 || status=$?
[ "$status" -eq 2 ] || fail "counter wrapper did not refuse an invalid label with status 2 (status $status)"

# A label equal to an authored cartridge name would overwrite that log, so it
# is refused as a usage error before any run or LABEL is printed.
status=0
out=$("$ioct_contain/tools/run-io-counter.sh" "$ioct_build" \
    --retail "$ioct_contain/.local/retail.cpr" --label libretro-av.cpr 2>&1) || status=$?
if [ "$status" -ne 2 ]; then
    fail "counter wrapper did not refuse an authored-name label with status 2 (status $status)"
elif printf '%s\n' "$out" | grep -q '^LABEL '; then
    fail 'counter wrapper wrote a LABEL for a label that collides with an authored log'
fi
for frames_case in 0 10001 abc; do
    status=0
    "$ioct_contain/tools/run-io-counter.sh" "$ioct_build" --frames "$frames_case" >/dev/null 2>&1 || status=$?
    [ "$status" -eq 2 ] ||
        fail "counter wrapper did not refuse --frames $frames_case with status 2 (status $status)"
done

# The run mode refuses an oversize file before attempting to load it. The
# largest valid 32-bank container is 12 + 32 * (8 + 16384) = 524556 bytes, so
# one byte more is refused by the size check, not by the parser.
oversize=$work/ioct-oversize.cpr
dd if=/dev/zero of="$oversize" bs=524557 count=1 2>/dev/null
if "$build_dir/io_counter_diagnostic" run "$oversize" 1 >/dev/null 2>&1; then
    fail 'io_counter_diagnostic accepted a 524557-byte cartridge'
fi

# (a) the runner on the real build directory.
if out=$("$source_root/tools/run-libretro-checks.sh" "$build_dir/libretro_diagnostic" \
        "$build_dir/$core_name" "$build_dir" 2>&1 >/dev/null) &&
   printf '%s\n' "$out" | tail -n 1 | grep -q "^libretro checks passed for $cartridge_count cartridges$"; then
    :
else
    fail 'runner did not pass on the real build directory'
fi

# (b) the runner refuses each missing fixture by name.
for name in $cartridges; do
    dir=$work/runner-missing-$name
    fixture_dir "$dir" "$name"
    if out=$("$source_root/tools/run-libretro-checks.sh" "$dir/libretro_diagnostic" \
            "$dir/$core_name" "$dir" 2>&1 >/dev/null); then
        fail "runner accepted a directory without $name"
    elif ! printf '%s\n' "$out" | grep -q "$name"; then
        fail "runner refusal did not name $name"
    elif printf '%s\n' "$out" | grep -q 'libretro checks passed'; then
        fail "runner printed success without $name"
    fi
done

# (c) a listed name with no mode arm is refused at run time.
extra_tree=$work/extra-tree
mkdir "$extra_tree"
cp -R "$source_root/tools" "$extra_tree/tools"
edit "$extra_tree/tools/cartridges.list" 's/^\(cartridges=".*\)"$/\1 libretro-extra.cpr"/'
extra_names=$(. "$extra_tree/tools/cartridges.list"; set -- $cartridges; printf '%s last=%s' "$#" "$(eval "printf '%s' \"\${$#}\"")")
[ "$extra_names" = "$((cartridge_count + 1)) last=libretro-extra.cpr" ] || fail "extra-name list shape wrong: $extra_names"
fixture_dir "$work/runner-extra"
printf 'dummy\n' >"$work/runner-extra/libretro-extra.cpr"
status=0
out=$("$extra_tree/tools/run-libretro-checks.sh" "$work/runner-extra/libretro_diagnostic" \
    "$work/runner-extra/$core_name" "$work/runner-extra" 2>&1 >/dev/null) || status=$?
if [ "$status" -ne 1 ] || ! printf '%s\n' "$out" | grep -q 'No libretro check'; then
    fail "unmapped name not refused with status 1 (status $status)"
fi

# A list with no names must not pass by checking nothing.
empty_tree=$work/empty-tree
mkdir "$empty_tree"
cp -R "$source_root/tools" "$empty_tree/tools"
edit "$empty_tree/tools/cartridges.list" 's/^cartridges=".*"$/cartridges=""/'
status=0
out=$("$empty_tree/tools/run-libretro-checks.sh" "$work/runner-extra/libretro_diagnostic" \
    "$work/runner-extra/$core_name" "$work/runner-extra" 2>&1 >/dev/null) || status=$?
if [ "$status" -ne 1 ] || ! printf '%s\n' "$out" | grep -q 'No cartridges to check'; then
    fail "empty list not refused with status 1 (status $status)"
elif printf '%s\n' "$out" | grep -q 'libretro checks passed'; then
    fail 'runner printed success for an empty list'
fi

# (d) stage: refuse every missing fixture before writing, then accept a complete build.
stage_root=$work/stage-root
mkdir "$stage_root"
cp -R "$source_root/tools" "$stage_root/tools"
for name in $cartridges; do
    dir=$work/stage-missing-$name
    fixture_dir "$dir" "$name"
    if out=$(PATH="$bin:$PATH" "$stage_root/tools/stage-libretro.sh" "$dir" 2>&1 >/dev/null); then
        fail "stage accepted a build without $name"
    elif ! printf '%s\n' "$out" | grep -q "$name"; then
        fail "stage refusal did not name $name"
    fi
    if [ -e "$stage_root/.local" ]; then
        fail "stage left .local behind when $name was missing"
        rm -rf "$stage_root/.local"
    fi
done
fixture_dir "$work/stage-complete"
if artifact=$(PATH="$bin:$PATH" "$stage_root/tools/stage-libretro.sh" "$work/stage-complete" 2>/dev/null); then
    [ -f "$artifact" ] || fail 'stage printed a path that does not exist'
else
    fail 'stage refused a complete build'
fi

# (e) Package actual builds from two clean commits with the same VERSION.
commit_fixture() {
    git -C "$pkg_root" add -A &&
        git -C "$pkg_root" -c user.name=test -c user.email=test@example.invalid \
            -c commit.gpgsign=false commit -q -m "$1"
}

expect_package_refusal() {
    status=0
    out=$(PATH="$bin:$PATH" "$pkg_root/tools/package-playtest.sh" "$1" "$revision" 2>&1 >/dev/null) || status=$?
    if [ "$status" -ne 1 ] || ! printf '%s\n' "$out" | grep -Fq "$2"; then
        fail "package refusal for $1 (status $status) did not report $2: $out"
    elif ! printf '%s\n' "$out" | grep -Fq 'Run tools/build-playtest.sh'; then
        fail "package refusal for $1 did not explain how to rebuild"
    fi
    [ ! -e "$pkg_root/.local" ] || fail "package staged files for $1"
}

if ! command -v git >/dev/null 2>&1; then
    printf 'package run skipped: git is not available\n'
else
    fresh_copy
    pkg_root=$copy
    cp "$source_root/.gitignore" "$source_root/LICENSE" "$source_root/NOTICE" \
        "$source_root/THIRD-PARTY-NOTICES.txt" "$pkg_root/"
    git -C "$pkg_root" init -q
    commit_fixture initial
    PATH="$bin:$PATH" "$pkg_root/tools/build-playtest.sh" "$work/pkg-other"
    printf '\nSame-version source change for the packaging test.\n' >>"$pkg_root/README.md"
    if out=$(PATH="$bin:$PATH" "$pkg_root/tools/build-playtest.sh" "$work/pkg-dirty" 2>&1 >/dev/null); then
        fail 'release builder accepted a dirty source tree'
    elif ! printf '%s\n' "$out" | grep -Fq 'from a clean Git checkout'; then
        fail 'release builder did not explain how to rebuild from a dirty source tree'
    fi
    [ ! -e "$work/pkg-dirty" ] || fail 'release builder left output from a dirty tree'
    commit_fixture changed
    revision=$(git -C "$pkg_root" rev-parse HEAD)
    PATH="$bin:$PATH" "$pkg_root/tools/build-playtest.sh" "$work/pkg-build"

    expect_package_refusal "$work/pkg-other" 'Build source mismatch'
    expect_package_refusal "$build_dir" 'Build source identity is unverifiable'

    cp -R "$work/pkg-build" "$work/pkg-invalid"
    printf 'Source commit %s\n' "$(git -C "$pkg_root" rev-parse HEAD^)" \
        >"$work/pkg-invalid/playtest-source.txt"
    expect_package_refusal "$work/pkg-invalid" 'Build source identity is unverifiable'

    cp -R "$work/pkg-build" "$work/pkg-mixed"
    printf '\nchanged build output\n' >>"$work/pkg-mixed/$core_name"
    expect_package_refusal "$work/pkg-mixed" 'Build source identity is unverifiable'

    cp -R "$work/pkg-build" "$work/pkg-stale"
    edit "$work/pkg-stale/playtest-build.txt" 's/^geeks4k .*/geeks4k 0.0.1/'
    (
        cd "$work/pkg-stale"
        # shellcheck disable=SC2086
        PATH="$bin:$PATH" sha256sum playtest-source.txt playtest-build.txt "$core_name" \
            libretro_diagnostic $cartridges > playtest-inputs.sha256
    )
    expect_package_refusal "$work/pkg-stale" 'different VERSION'

    if bundle=$(PATH="$bin:$PATH" "$pkg_root/tools/package-playtest.sh" "$work/pkg-build" "$revision" 2>/dev/null); then
        [ -f "$bundle" ] || fail 'package printed a bundle path that does not exist'
        [ -f "$bundle.sha256" ] || fail 'package left no .sha256 file'
        expected=$(
            {
                printf '%s\n' BUILD.txt LICENSE NOTICE README.md SHA256SUMS THIRD-PARTY-NOTICES.txt "$core_name" geeks4k_libretro.info
                for name in $cartridges; do printf '%s\n' "$name"; done
            } | sort
        )
        if ! tar -xOf "$bundle" BUILD.txt | grep -Fxq "Source commit $revision"; then
            fail "archive does not identify the verified commit"
        fi
        members=$(tar -tf "$bundle" | sort)
        [ "$members" = "$expected" ] || fail "archive members differ from the list:
$members"
        if ! tar -xOf "$bundle" SHA256SUMS | grep -q '  geeks4k_libretro\.info$'; then
            fail 'archive SHA256SUMS does not list the info file'
        fi
        if ! tar -xOf "$bundle" geeks4k_libretro.info |
            cmp -s - "$pkg_root/src/geeks4k_libretro.info"; then
            fail 'archived info file differs from the source'
        fi
        case "$members" in
            *timing*) fail 'archive carries the timing cartridge' ;;
        esac
    else
        fail 'package run failed on the temporary root'
    fi
fi

if [ -n "$failures" ]; then
    printf '%s\n' "release tooling failures:$failures" >&2
    exit 1
fi
printf 'release tooling: %s mutations rejected\n' "$rejected"
printf 'release tooling: stage, runner and package checks ok\n'
