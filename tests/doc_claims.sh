#!/bin/sh
# REL-01: README, guide and release notes each state every picture fact.
# tools/check-consistency.sh gates the unmeasured sentence and the change names;
# this covers the other facts. Lines are joined first, since sentences wrap.
# An optional argument names another source root to check.
set -eu

root=${1:-$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)}
status=0
for file in README.md docs/playtest.md docs/release-notes.md; do
    text=$(tr '\n' ' ' <"$root/$file" | tr -s ' ')
    while IFS='|' read -r fact phrase; do
        case $text in
            *"$phrase"*) ;;
            *)
                printf '%s does not state the %s: %s\n' "$file" "$fact" "$phrase" >&2
                status=1
                ;;
        esac
    done <<'EOF'
picture size|fixed 768x272 canvas
aspect|aspect 177:136
smaller play area|screen area is smaller on screen
Deck integer scaling effect|integer scaling falls from 4x to 2x
native size change|stride of 2304
border on a blanked screen|blanked with R1 or R6 zero shows border colour
basis of placement|Picture placement follows documents and emulator source
unmeasured placement|placement was not measured on hardware
known gaps|R8 display skew, blanking
R12 video path limit|32K managed-size
EOF
done
exit "$status"
