# geeks4k release notes

This is geeks4k version 0.11.0. It is a repository document and is not part of
the playtest archive.

## What this release is

An experimental libretro core for Linux x86_64, bundled with authored
cartridges only.

## What changed since the previous prerelease

- A sound list INT now interrupts the Z80 for its channel, with pending bits
  and clearing at 6C0Fh.
- The sound DMA interrupt cartridge joins the bundle.
- The bundle now includes `geeks4k_libretro.info`, so RetroArch can show the
  core's name. The file also declares the `cpr` extension.

## What the bundle contains

Nine authored cartridges, the core, its core info file, checksums and notices. The playtest guide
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

None of the following DMA interrupt behaviour was measured on hardware.

- The sound list interrupts follow the Arnold V specification 1.4.
- Bit 0 of the interrupt vector register at 6805h is 1 at reset, so software must clear a DMA interrupt itself unless it
  writes a 0 there.
- Clearing only the served source on automatic clear is an inference.
- Keeping a pending interrupt through STOP and channel disable, and changing
  nothing on an ASIC relock, are this project's choices.
- The time from the list slot to the CPU is unmeasured.
- A reported Plus hardware fault in the raster vector is not modelled.

None of the following soft scroll behaviour was measured on hardware.

- Write timing is an inference from emulator behaviour: bits 0 to 3 are latched
  once per scan line, bits 4 to 6 act from the next character, and bit 7 is
  sampled at the start of each line, so a write during a line shows from the
  next one.
- Vertical carry: with eight-line characters a sum past the last raster line
  reads the next character row. For other character heights the core carries
  above the height and keeps the low three raster bits, which is an inference.
  It carries at most one character row.
- Left-edge fill: the pixels shifted in are drawn as border ink. The
  specification says they hold random data.
- Split line: both sides of a split take the offsets. How the vertical offset
  meets a split in the middle of a character row is unresolved between
  emulators, and this core follows MAME and Caprice32.
- Relock: scroll stays active with the last value written after an ASIC relock.
  A partial reading of MAME supports this and the specification question is
  open.

## Evidence

Published 0.10.0 loaded and unloaded two of its authored cartridges in
RetroArch on a Steam Deck. These 0.11.0 files have not been run on a Steam
Deck. Before handoff they are loaded in RetroArch 1.22.2 on a virtual display,
which shows nothing about speed, sound output or controllers.

The release check uses the bundled cartridges in a headless Linux libretro
frontend. Commercial game timing and physical pacing remain open. No commercial
compatibility is claimed.
