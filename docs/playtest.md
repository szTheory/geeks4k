# geeks4k experimental playtest

## Install on Steam Deck

1. In Desktop Mode, download the Linux x86_64 playtest archive and its
   `.sha256` file into the same folder. In a terminal in that folder, run
   `sha256sum -c geeks4k-playtest-*.tar.sha256` before extracting the archive.
2. Extract the archive into its own folder. To check the core and both
   cartridges, run `sha256sum -c SHA256SUMS` from the extracted folder.
3. Open RetroArch and find its cores folder in **Settings → Directory →
   Cores**. Copy `geeks4k_libretro.so` into that writable folder. Restart
   RetroArch and select the core under **Main Menu → Load Core**. The
   core may be listed by filename.
4. In **Main Menu → Load Content**, browse to an extracted `.cpr` file
   and select the current core if prompted. Use a folder RetroArch can read,
   such as Downloads. The bundled cartridges boot without a BIOS file.

See [RetroArch's manual core installation guide](https://docs.libretro.com/guides/download-cores/)
for help locating the cores directory.

## Try the authored cartridges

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

The experimental build covers the stock digital console, a nominal PAL
raster and fixed-level AY tones. The release check uses the bundled
cartridges in a headless Linux libretro frontend. Steam Deck RetroArch,
commercial compatibility, exact hardware timing, sound DMA, and save
states remain open.
