# geeks4k experimental playtest

This bundle is geeks4k version 0.16.0, an experimental libretro core. With the
core and a cartridge loaded, the bottom left of RetroArch's menu should show
`geeks4k (0.16.0)` after RetroArch's own version. The bundle includes a core
info file, and with it installed RetroArch names the core
`Amstrad - GX4000 (geeks4k)`. It needs Linux x86_64 with GLIBC 2.14 or newer.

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
about speed, sound output or controllers. The Steam Deck steps below have not
been tried with these files.

## Install on Steam Deck

1. In Desktop Mode, download the Linux x86_64 playtest archive and its
   `.sha256` file into the same folder. In a terminal in that folder, run
   `sha256sum -c geeks4k-playtest-*.tar.sha256` before extracting the archive.
2. Extract the archive into its own folder. To check the core, the core info
   file and all nine cartridges, run `sha256sum -c SHA256SUMS` from the extracted folder.
3. Open RetroArch and note its cores folder in **Settings → Directory →
   Cores** and its core info folder in **Settings → Directory → Core Info**.
   Close RetroArch. Copy `geeks4k_libretro.so` into the cores folder and
   `geeks4k_libretro.info` into the core info folder. If the core info folder
   holds a `core_info.cache` file, delete it, or RetroArch may keep showing the
   core by filename. The core info file is what applies the `basic` save-state
   level, so install it; if the core info folder is not writable, point
   **Settings → Directory → Core Info** at a writable directory first. Start
   RetroArch and select the core under **Main Menu → Load Core**.
4. In **Main Menu → Load Content**, browse to an extracted `.cpr` file
   and select the current core if prompted. Use a folder RetroArch can read,
   such as Downloads. The bundled cartridges boot without a BIOS file.

See [RetroArch's manual core installation guide](https://docs.libretro.com/guides/download-cores/)
for help locating the cores directory.

## ES-DE setup

ES-DE's bundled `gx4000` system defaults to Caprice32, so a fresh ES-DE setup
launches a `.cpr` file with the wrong core. The entry below overrides that
system by name and launches `geeks4k_libretro.so` instead. ES-DE does not read
the core info file: ES-DE does not read it, but RetroArch does, so install
`geeks4k_libretro.info` in RetroArch's Core Info directory, because that file
is what applies the `basic` save-state level. On the RetroArch Flatpak the core
info directory is `/app/share/libretro/info`, which is read-only, so set a
writable Core Info directory instead.

1. Save the following as `~/ES-DE/custom_systems/es_systems.xml`, creating the
   `custom_systems` folder if it is missing. On a Steam Deck that is
   `/home/deck/ES-DE/custom_systems/es_systems.xml`.

```xml
<?xml version="1.0"?>
<systemList>
    <system>
        <name>gx4000</name>
        <fullname>Amstrad GX4000</fullname>
        <path>%ROMPATH%/gx4000</path>
        <extension>.cpr .CPR</extension>
        <command label="geeks4k">%EMULATOR_RETROARCH% -L %CORE_RETROARCH%/geeks4k_libretro.so %ROM%</command>
        <platform>gx4000</platform>
        <theme>gx4000</theme>
    </system>
</systemList>
```

2. Put the `.cpr` files in the `gx4000` ROM folder that ES-DE uses, and put
   `geeks4k_libretro.so` in the RetroArch cores folder. On the RetroArch
   Flatpak that folder is
   `~/.var/app/org.libretro.RetroArch/config/retroarch/cores`. ES-DE resolves
   RetroArch and the core through its own find rules, so a system Flatpak or a
   distro install works too.
3. Quit ES-DE completely and start it again. A config reload or a ROM rescan
   does not reload `custom_systems`, so ES-DE must be started again for the new
   entry to appear.

The command above works for the Flatpak, AppImage and distro RetroArch. If
ES-DE cannot find the core, use the literal Flatpak command instead:
`flatpak run org.libretro.RetroArch -L ~/.var/app/org.libretro.RetroArch/config/retroarch/cores/geeks4k_libretro.so %ROM%`.

## What is in the archive

The archive holds these files and no others. The checksum file covers the core,
the core info file and the cartridges.

| File | What it is |
| --- | --- |
| `geeks4k_libretro.so` | The libretro core. |
| `geeks4k_libretro.info` | Core name and file type for RetroArch. |
| `libretro-av.cpr` | Authored cartridge, described below. |
| `libretro-asic.cpr` | Authored cartridge, described below. |
| `libretro-ay.cpr` | Authored cartridge, described below. |
| `libretro-dma.cpr` | Authored cartridge, described below. |
| `libretro-dma-list.cpr` | Authored cartridge, described below. |
| `libretro-dma-channels.cpr` | Authored cartridge, described below. |
| `libretro-dma-irq.cpr` | Authored cartridge, described below. |
| `libretro-scroll.cpr` | Authored cartridge, described below. |
| `libretro-split.cpr` | Authored cartridge, described below. |
| `BUILD.txt` | Source commit, target, build tool versions and the geeks4k version. |
| `LICENSE` | The project license. |
| `NOTICE` | The project notice. |
| `README.md` | This guide. |
| `SHA256SUMS` | Checksums of the core, the core info file and the cartridges. |
| `THIRD-PARTY-NOTICES.txt` | Notices for third-party material. |

## Try the authored cartridges

Each picture now has a border around the 640x200 screen area, and the positions
below are within that area.

- `libretro-av.cpr` draws a red pixel at the upper left of the screen area and
  produces a steady tone. Reset or quit and reload to try the cold start again.
- `libretro-asic.cpr` fills the screen area bright red with a tiny green sprite
  near its upper left and a few blue pixels. While Left is held the green
  sprite jumps a short way to the right, which is what this test expects. B and
  A light separate green pixels for each connected pad. Start on port one
  lights the console Pause marker. View at full screen to see these.
- `libretro-ay.cpr` shows a black screen. At start it plays a brief burst of
  noise and volume changes lasting about a tenth of a second, then a very
  quiet steady 500 Hz tone at AY volume 5 of 15 (about 2 percent of full
  amplitude).
- `libretro-dma.cpr` shows a black screen. At start it plays a very brief tick
  lasting under a tenth of a second, then stays silent. The frontend's own
  startup may hide the tick.
- `libretro-dma-list.cpr` shows a black screen. It holds one AY tone and
  plays one sound command list in three runs, one after another, the list
  continuing after each stop, with prescalers 0, 255 and 3. The commands step
  the tone's volume up and down in small steps. The first run holds one long
  pause, the second uses prescaler 255 with short pauses, and the third puts a
  short pause inside a repeated section. The volume ends at zero, so it
  finishes silent. Some steps are too close together to hear apart. It is for
  checking list timing in the headless test.
- `libretro-dma-channels.cpr` shows a black screen. All three DMA channels
  run lists at once, each setting the volume of its own AY channel while tone
  and noise stay held high, so the output is the sum of three levels and
  sounds like clicks and level steps, not a musical tone. The stages are three
  lists with prescalers 0, 1 and 2 together, a restart of channel 1 alone, a
  restart of the other two, and a stage where the CPU stops channel 1 while
  the others play and restarts it. After the last list stops the output stays
  at a constant level. It is for checking independent control of three
  channels in the headless test.
- `libretro-dma-irq.cpr` is silent. It takes sound list interrupts on all three
  channels and draws 23 character rows of red dot patterns in two narrow
  columns at the upper left of the screen area. Some rows are written by
  interrupt handlers and others by the main program at checkpoints, and each
  row records which of them wrote it and what the control register read. Rows
  are 8 lines tall and touch each other, so identical neighbouring rows look
  like one block, and the right column has gaps where the register read zero.
  It passes if the left column reaches from the top of the screen area to a
  little above its bottom edge and stays, with no input needed. A black screen,
  or columns that stop well short, is a failure. This shows that the run
  finished. The headless test checks the individual records.
- `libretro-scroll.cpr` is silent. In about a second it steps the soft scroll
  register through horizontal, vertical and border settings, two screen splits
  and a briefly narrower screen with taller characters, with red dots jumping
  around a black screen area with a blue strip at its left and a small green
  sprite that stays put. The blue border surrounds the whole screen area. While
  the screen is narrower, blue also shows as a wide band on the right of the
  screen area and a thin one at its bottom. It ends with the offsets and the
  left border strip held. This description comes from the cartridge source and
  headless tests, and with these files nobody has checked it by eye on a
  physical display.
- `libretro-split.cpr` is silent. It draws a red bar with two short legs near
  the upper left of the screen area, plus single red dots. After about 0.2
  seconds the same shape sits toward the right and stays there.

Restart starts a cartridge again, so the AY and DMA start sounds should play
again. These sound descriptions come from the cartridge sources and the
headless tests. With these files nobody has checked them by eye or ear on a
physical display or speakers.

## Measure an authored timing run

Source checkout only: these commands need the repository's tools and a local
build, and the playtest archive includes neither.

Build the local diagnostic and run its verifier with the exact module, runner,
and generated timing cartridge:

```sh
build=/path/to/completed-build
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$build" --parallel
tools/run-timing-diagnostic.sh verify \
  "$build/geeks4k_libretro.so" \
  "$build/libretro_diagnostic" \
  "$build/libretro-timing.cpr"
```

The verifier starts three cold processes (two unpaced and one paced), compares
their deterministic traces, and rejects a missing-fixture control. Replace
`verify` with `unpaced` or `paced` to see a full trace for one run. The report
identifies the core, runner, and CPR by SHA-256 and records the core version,
nominal FPS, input schedule, and monotonic timestamps.

`INTERVAL` covers the time between the ends of runs 8 and 48. The adapter
advances 312 lines per call and the fixture uses a 320-line raster. Expect
40 run calls, 40 video submissions, 39 completed guest frames, and one
submission that repeats a completed frame. The on-screen progress count rises
from 0 to 38 in that interval because the video reflects one fewer sample at
run 48. The final frame shows 39 with Fire 1 released. Display presentation
is unavailable in the headless runner.

## Compare a Burnin’ Rubber race

No commercial compatibility is claimed, so this game may not load or play
correctly. The steps below describe how to compare it if it does.

For this optional owner check, use the same private Burnin’ Rubber (EU) CPR
in both hosts. Record its SHA-256 locally and keep the cartridge, captures,
and raw notes under `.local/` or outside the checkout. The MAME software list
also has a `brubber` entry with its own payload identity. Use the explicit
cartridge path below to control which image both hosts load.

Use the [direct RetroArch CLI route](https://docs.libretro.com/guides/cli-intro/)
or load the core and content explicitly from the menu. Confirm that the active
core is geeks4k in the menu footer or the verbose log, and record the core
version, installed core SHA-256, and RetroArch version. Disable fast-forward,
rewind, and run-ahead, and record the video driver, refresh rate, VSync, and
audio sync settings. Use the same machine and display for both emulators where
possible. Record any differences in the setup.

The independent reference is MAME GX4000 0.276, verified headlessly with the
[Debian Trixie package](https://packages.debian.org/trixie/mame)
`0.276+dfsg.1-1+deb13u1` and the authored CPR. That run verified cartridge
loading and the visible test pattern. Confirm your controller and GUI locally.
The [GX4000 driver](https://github.com/mamedev/mame/blob/mame0276/src/mame/amstrad/amstrad.cpp)
documents video and audio fidelity limits. Record the actual MAME version,
renderer, display sync and command line. Enable joystick input for a pad and
use normal throttled play with zero frameskip.

```sh
mame -version
mame gx4000 -listmedia
mame gx4000 -cart "$BURNIN_RUBBER_EU_CPR" -noreadconfig -skip_gameinfo \
  -joystick -throttle -speed 1.0 -frameskip 0 -noautoframeskip
```

1. Select Auto transmission in the game, complete qualifying, and begin at
   the first race's starting lights. Confirm that the pad maps Up to
   acceleration. Hold Up from the lights turning green through the sample.
   Use the same steering inputs or cues for each run and note collisions or
   departures from that sequence. If qualifying is the only shared segment,
   record it as a separate comparison.
2. Do one fresh practice launch in each emulator to pick a shared starting
   `TIME` value during the first uninterrupted countdown on the same `LAP`.
   Choose an end value five guest seconds lower, before any checkpoint reset.
   The game's `TIME` field shows time remaining to the next checkpoint.
   Its change measures the guest clock. If both runs reach the same
   identifiable checkpoint with matched controls, also record wall time
   from the green lights to that checkpoint as a separate route measure.
   [Game manual](https://www.cpcwiki.eu/imgs/6/6d/Burnin_Rubber_User_Manual.pdf#page=7) · [Contemporary review](https://manuals.plus/m/0303b8a678e54c215e47a0a6db09f5211537dcd3d95921e5f05d4747c7504744.pdf#page=45)
3. Fully quit and relaunch for at least two measured runs in each emulator.
   Start without a save state. Using a monotonic stopwatch or a capture with
   wall-time timestamps, record when each chosen `TIME` value first appears.
   Divide the five guest seconds by the elapsed wall-clock seconds and
   compare the individual runs. For a matched checkpoint, report one route
   segment divided by its elapsed wall-clock seconds. Keep incomplete runs,
   timer resets, unreadable markers, and input divergence in the notes.
4. Record frontend run calls, video submissions, and presentation timestamps
   in separate fields. Write `unavailable` for any signal the host does not
   expose. If you have a display presentation trace, record its source and
   timestamps within the same window. A screen recording can time the HUD
   readings at its capture cadence. MAME's F11 overlay reports speed and
   frameskip. Record it as a separate observation and keep all raw captures
   local. [MAME controls](https://docs.mamedev.org/usingmame/defaultkeys.html)

If you try other local cartridges, note the first thing you see or hear, the
last action that worked, and any visible input or pacing issues. The bundle
includes its source revision and checksums so feedback can identify the
exact build.

## Changes since the previous playtest bundle

The previous bundle is 0.15.0, so this list covers only the 0.15.0 to 0.16.0
changes.

- The ASIC unlock now re-synchronises on a zero write, so programs that write
  the standard unlock key after a CRTC register select can unlock the ASIC and
  show a picture.
- PPI port B register 1 is now read as the CRTC VSYNC input even with the
  control direction bit set, so programs that poll port B can read the VSYNC
  level.
- Save states now validate the three PSG counters relationally, and a one-tick
  sweep saves, checks and reloads a state across a full PSG interval.

## Limits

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
- Sound: each 48 kHz sample is the average of the AY output over its interval,
  taken at the 4 MHz machine tick rate, so high tones are quieter: in the
  measured highest tone, power above 12 kHz fell from 87.5 percent to 3.2
  percent of full-scale total power, and low tones and constant levels keep
  their amplitude. The reference is an ideal box average, not a GX4000
  recording. Music and effects were heard in the 2026-12-21 Deck QA run, while
  the quieter high tones remain unlistened, so how they sound is not known. The
  level table is unchanged.

Legacy gate-array half-intensity colours use the Plus/GX4000 level, so
half-bright colours are darker; full-bright and black are unchanged. The legacy
palette has three levels per channel: off, half and full. The half level is the
Plus/GX4000 value 6 of 15, from CPCEC's ASIC palette table; no GX4000 hardware
was measured.

Picture placement follows documents and emulator source, and placement was not
measured on hardware. Not modelled: R8 display skew, blanking, interlace,
monitor roll and sync loss, and half-character HSYNC shifts.
A started VSYNC pulse is now counted to its width, so programs that read VSYNC
or use the raster interrupt can behave differently.
VSYNC length follows documented CRTC 3/4 behaviour and was not measured on
hardware.

The 0.15.0 files in this bundle also read the type-3 CRTC mux on BExx/BFxx and
resynchronise the raster interrupt divider only on a VSYNC rising edge. Both
are reference-derived from ACCC 1.11 and emulator sources and were not measured
on hardware. 0.15.0 contains the CRTC/VSYNC changes and save states.
Dynamic CRTC Status 1/2 bits, the Plus floating-bus default and an IN side
effect on BCxx/BDxx are not modelled. R12 reads back all eight bits, and the
video path takes its low six bits into a 14-bit display start,
`((crtc->reg[12] & 63) << 8) | crtc->reg[13]`, so page bits 7-6 are masked
rather than missing. The unmodelled case is the 32K managed-size carry, where
an R12 screen-size setting of 32K would cross into the second 16K block; the
display start stays 14-bit and is pinned at `0x3fff`. The
I/O/ASIC counter is compiled into the core but stays disabled unless a
diagnostic enables it; this bundle does not enable it.

Save states are manual save and load only. The state is a fixed 1,323,676
bytes with format version 1, and any other format version is refused. There is
no cross-version migration and no core-side compression. Rewind, runahead and
netplay are not claimed, and the core info file applies the `basic` save-state
level.

The experimental build covers part of the stock console: a nominal PAL
raster, a 768x272 picture with border, AY tones with noise and volume
envelopes and gate array CPU wait states. Sound DMA runs all three channels in
the order 0, 1, 2, without contention, each with load, pause with its
prescaler, repeat, loop, no-op and stop. The dma, dma-list and dma-channels cartridges in this bundle, plus a direct
device test in the source tree, cover pause, repeat, start, stop, restart,
status, the slot order and the per-channel state. Sound DMA timing
follows the Arnold V specification 1.4 and line counts reported from a real
Amstrad 6128 Plus for one and three channels with one-cycle instructions. The
two-channel spacing, a paused channel taking no slot and the eight-character
spacing after a LOAD follow the specification and are unmeasured. The offset
from the real HSYNC edge is unverified, and applying any of it to the GX4000 is
an inference. A pause count of 1 with a nonzero prescaler follows the
specification formula and is unmeasured. Keeping pause and loop state while a
channel is disabled is this project's choice, with no hardware evidence.
Rewriting a channel address keeps that channel's pause and loop state. What
happens when the CPU disables a channel in the middle of a line is unobserved.
A line too short for every active channel's slot is not modelled: the channels that
miss it lose that line's step.
A sound list INT raises a Z80 interrupt for its channel. Bits 6 to 4 of the
control register at 6C0Fh show the pending channels 0, 1 and 2, and writing 1
to a bit clears that interrupt. The interrupt vector is bits 7 to 3 of the
interrupt vector register at 6805h followed by 0, 2, 4 or 6 for channel 2, channel 1,
channel 0 and the raster interrupt. The raster interrupt is served first, then
channel 2, 1 and 0. With bit 0 of that register at 0, the acknowledge clears a
DMA interrupt. Bit 0 is 1 at reset,
so software must clear a DMA interrupt itself unless it writes a 0 there.
Addresses 6C00h to 6C0Eh read FFh and do not mirror the control
register. None of this DMA interrupt behaviour was measured on hardware. It
follows the Arnold V specification 1.4. Clearing only the served source on
automatic clear is an inference. Keeping a pending interrupt through STOP and
channel disable, and changing nothing on an ASIC relock, are both this
project's choice. The time from the list slot to the CPU is unmeasured. A
reported Plus hardware fault in the raster vector is not modelled. There is no
arbitration with the CPU and no cycle stealing. Upper ROM select 7 reads
cartridge page 1, as an unmodified GX4000 does according to the corrected
revision of the specification. The original specification and a 6128 Plus use
page 3 for select 7. Two documentation pages and one other model-specific
source agree on that split, no raw hardware dump was seen, and the GX4000 case
rests on documentation and not on a measurement. The wait timings are Amstrad
CPC values and applying them to the GX4000 is an inference. Where memory and
I/O accesses land within a stretched cycle is unverified. The release check
uses the bundled cartridges in a headless Linux libretro frontend and supports
no claim of commercial compatibility. Commercial game timing, physical display
and audio pacing on a Steam Deck, and exact hardware timing remain open.

None of the following soft scroll behaviour was measured on hardware. Write
timing is an inference from emulator behaviour: bits 0 to 3 are latched once per
scan line, bits 4 to 6 act from the next character, and bit 7 is sampled at the
start of each line, so a write during a line shows from the next one. In the
vertical carry, with eight-line characters a sum past the last raster line reads
the next character row. For other character heights the core carries above the
height and keeps the low three raster bits, which is an inference. It carries at
most one character row. At the left edge the pixels shifted in are drawn as
border ink, where the specification says they hold random data. Both sides of a
screen split take the offsets. How the vertical offset meets a split in the
middle of a character row is unresolved between emulators, and this core follows
MAME and Caprice32. Scroll stays active with the last value written after an
ASIC relock. A partial reading of MAME supports this and the specification
question is open.
