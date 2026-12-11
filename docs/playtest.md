# geeks4k milestone playtest

Load `geeks4k_libretro.so` as a core in RetroArch on Linux x86_64, then load
one of the bundled CPR files. Both are project-authored and boot directly.
A BIOS file is unnecessary.

- `libretro-av.cpr` draws a red pixel at the upper left and produces a
  steady tone. Reset or quit and reload to try the cold start again.
- `libretro-asic.cpr` draws a green sprite near the upper left. Hold Left
  to move it. B and A light separate green markers for each connected pad.
  Start on port one lights the console Pause marker. These marks are small,
  so viewing the video at full screen helps.

If you try other local cartridges, note the first thing you see or hear, the
last action that worked, and any visible input or pacing issues. The bundle
includes its source revision and checksums so feedback can identify the
exact build.

This milestone covers the stock digital console, a nominal PAL raster and
fixed-level AY tones. Commercial compatibility, exact hardware timing,
sound DMA, and save states remain open.
