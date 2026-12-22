# geeks4k release notes

This is geeks4k version 0.16.0. It is a repository document and is not part of
the playtest archive.

## What this release is

An experimental libretro core for Linux x86_64, bundled with authored
cartridges only.

## What changed since 0.15.0

- The ASIC unlock now re-synchronises on a zero write, so programs that write
  the standard unlock key after a CRTC register select can unlock the ASIC and
  show a picture.
- PPI port B register 1 is now read as the CRTC VSYNC input even with the
  control direction bit set, so programs that poll port B can read the VSYNC
  level.
- Save states now validate the three PSG counters relationally, and a one-tick
  sweep saves, checks and reloads a state across a full PSG interval.

## The picture

- The picture is a fixed 768x272 canvas, mode 2 dots by scan lines, at aspect
  177:136. Earlier builds showed a cropped 640x200 picture at 4:3.
- The picture is placed by the guest's HSYNC and VSYNC, which follow its R2 and
  R7 registers. The border is visible, a 232-line screen is fully visible with
  standard sync, and overscan screens are clipped to the 768x272 canvas.
- The 640x200 screen area is smaller on screen. On the Deck's 1280x800 display,
  by calculation at fit, it is about 868x588 instead of about 1067x800. By the
  same calculation, assuming RetroArch fits by height at the core aspect, which
  has not been measured, integer scaling falls from 4x to 2x, since 3x needs
  816 lines.
- Native consumers of `gx4000_frame` now read width 768, height 272 and stride
  of 2304. The functions are unchanged.
- After the first picture, a screen blanked with R1 or R6 zero shows border
  colour instead of holding the last picture.
- A picture can take a few frames to settle after a sync change.

A started VSYNC pulse is now counted to its width, and the CRTC frame end no
longer cuts it short. PPI port B reads differently during a VSYNC pulse and
after R7, R9 or R3 writes during a pulse; the pulse under way at reset lasts
past register setup, and the raster interrupt counter resynchronises only on
a VSYNC rising edge.

Legacy gate-array half-intensity colours use the Plus/GX4000 level, so
half-bright colours are darker; full-bright and black are unchanged. The legacy
palette has three levels per channel: off, half and full. The half level is the
Plus/GX4000 value 6 of 15, from CPCEC's ASIC palette table; no GX4000 hardware
was measured.

Picture placement follows documents and emulator source, and placement was not
measured on hardware. Not modelled: R8 display skew, blanking, interlace,
monitor roll and sync loss, and half-character HSYNC shifts.

R12 reads back all eight bits, and the video path takes its low six bits into
a 14-bit display start, `((crtc->reg[12] & 63) << 8) | crtc->reg[13]`, so page
bits 7-6 are masked rather than missing. The unmodelled case is the 32K managed-size
carry, where an R12 screen-size setting of 32K would cross into the second 16K
block; the display start stays 14-bit and is pinned at `0x3fff`.

VSYNC length follows documented CRTC 3/4 behaviour and was not measured on
hardware.

## Sound

Each 48 kHz sample is the average of the AY output over its interval, taken at
the 4 MHz machine tick rate. High tones are quieter: in the measured highest
tone, power above 12 kHz fell from 87.5 percent to 3.2 percent of full-scale
total power, and low tones and constant levels keep their amplitude.

The reference is an ideal box average, not a GX4000 recording. Music and
effects were heard in the 2026-12-21 Deck QA run, while the
quieter high tones remain unlistened, so how they sound is not known. The level
table is unchanged.

## Save states

Save states are manual save and load only. The state is a fixed 1,323,676
bytes with format version 1, and any other format version is refused. There is
no cross-version migration and no core-side compression. Rewind, runahead and
netplay are not claimed, and the core info file applies the `basic` save-state
level.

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

The reset upper-ROM window is modelled from documentation and not measured on
hardware. Title-3's boot depends on RAM being readable at the reset stack: its
initialisation calls a routine that pushes a return address into RAM at `FFFD`
and `FFFE`, and the `RET` reads those addresses through the upper-ROM window,
which returns cartridge page 1 bytes at `3FFD` and `3FFE`, so the return is
`0000` and the guest restarts. That title remains at a documented support
boundary rather than a fix: the change that would make it boot is a
compatibility-wide change to the reset memory map, which alters what every
cartridge reads at `C000` to `FFFF` after reset, and the evidence cannot
distinguish a core defect from a correct documented model. The other three
retail titles and the control are unaffected and are covered by the ASIC unlock
fix and the control baseline.

## Evidence

Published 0.10.0 loaded and unloaded two of its authored cartridges in
RetroArch on a Steam Deck. Published 0.11.0 loaded and exited its authored DMA
interrupt cartridge in RetroArch Flatpak on a Steam Deck.
Deck QA ran an earlier 0.15.0 archive on a Steam Deck on 2026-12-21:
four titles showed a single uniform picture, two others played, and live
pacing on this build is not yet measured.
That core differs from these 0.16.0 files because it does not carry the
ASIC unlock fix, and its bundled documentation differs too, so no Deck run of
these 0.16.0 bytes has been made. The release check runs the bundled
cartridges in the project's headless libretro frontend, which shows nothing
about speed, sound output or controllers.

The release check uses the bundled cartridges in a headless Linux libretro
frontend. Commercial game timing and physical pacing remain open. No commercial
compatibility is claimed.
