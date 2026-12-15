# geeks4k release notes

This is geeks4k version 0.9.0. It is a repository document and is not part of
the playtest archive.

## What this release is

An experimental libretro core for Linux x86_64, bundled with authored
cartridges only.

## What changed since the previous prerelease

- Sound lists gain pause with its prescaler, repeat and loop.
- Three sound DMA channels run in slot order 0, 1, 2, each with its own list
  and control.
- The dma-list and dma-channels cartridges are now in the bundle.

## What the bundle contains

Seven authored cartridges, the core, checksums and notices. The playtest guide
lists each file and says what each cartridge shows, so that list is kept in
one place.

## Unmeasured claims

- The two-channel spacing, a paused channel taking no slot and the
  eight-character spacing after a LOAD follow the specification and are
  unmeasured.
- A pause count of 1 with a nonzero prescaler follows the specification
  formula and is unmeasured.
- Upper ROM select 7 reads cartridge page 1, as an unmodified GX4000 does
  according to the corrected revision of the specification. The original
  specification and a 6128 Plus use page 3 for select 7. The GX4000 case rests
  on documentation and not on a measurement.

## Evidence

These files have had no Steam Deck run and no RetroArch run on any machine.
The release check uses the bundled cartridges in a headless Linux libretro
frontend. No commercial compatibility is claimed.
