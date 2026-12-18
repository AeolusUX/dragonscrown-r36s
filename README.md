<p align="center">
  <img src="docs/logo.png" alt="DCRT: Dragon's Crown Vita Runtime" width="600">
</p>

# dcrt: Dragon's Crown Vita runtime for Linux handhelds

A native runtime that loads the PS Vita version of Dragon's Crown
(PCSE00019, USA, or the Asian version PCSH00050) on 32-bit ARM
Linux handhelds, and runs its original ARMv7 code directly. Vita system calls are replaced by our own
implementations on SDL2 and OpenGL ES.

**This repository contains no game material.** Players supply their own copy
of the game. Never commit executables, modules, archives, saves or license
files; `.gitignore` blocks the usual file types.

> **Not an official PortMaster port.** dcrt is an independent project and is
> not affiliated with, endorsed by or distributed through PortMaster. For now
> it only borrows PortMaster's launcher conventions and control mapping
> (`control.txt`, `gptokeyb`) so it can be started from the Ports menu.
> Please don't report dcrt issues to the PortMaster team; open them here.

## Installing the latest release

This port runs the PS Vita version of Dragon's Crown
on Linux handhelds, launched from the Ports menu with PortMaster's
launcher scripts. It contains **no game files**: you
need your own copy of the game.

### What you need

- A handheld with **PortMaster** installed and a GPU with **OpenGL ES 3.1**.
  Tested on dArkOS, dArkOS4Clone, Knulli and muOS.
  Other firmwares (ROCKNIX, AmberELEC, ArkOS) should work but are untested.
  Older firmwares (glibc below 2.38, such as ArkOS) get a second runtime
  built for glibc 2.28, which the launcher picks on its own.
- Your own **decrypted** PS Vita Dragon's Crown: the USA version
  **PCSE00019**, or the Asian version **PCSH00050**
  (Traditional Chinese and Korean text). See *Preparing your game files*
  below. An encrypted copy, straight from the Vita's memory card, will not
  start.
- A PC with an SD card reader, or another way to copy files to the card.
- The zip from the latest release on the Releases page of this repository.

### Preparing your game files

You need your own copy of Dragon's Crown (USA PCSE00019, or Asian
PCSH00050) and a PS Vita
or PS TV that can run homebrew. This project doesn't provide game files.

The dumping methods are described in the
[Vita3K Quickstart](https://vita3k.org/quickstart.html#dumping). For this
port, use **FAGDec + VitaShell**: VitaShell copies the game folder, and
FAGDec decrypts the game's SELF files (`eboot.bin` and any modules in
`sce_module`). Merge FAGDec's output into the copied folder as the
Quickstart describes, so the decrypted files replace the encrypted ones.

Other dumps on that page aren't the same thing:

- A **NoNpDrm** dump (a zip with a fake license in `sce_sys/package/work.bin`)
  is for installing the game in Vita3K. Its `eboot.bin` is still
  encrypted, so it won't start here.
- **Vita3K** can install and run the game, but don't assume the files it
  installs (under `ux0/app/PCSE00019` in its `vita_fs` folder) are a
  complete decrypted copy. Use the FAGDec folder.

The finished folder is named `PCSE00019` (or `PCSH00050`) and has `eboot.bin` and `sce_sys`
at its top, next to the game's data folders. Keep everything in it, with
the same folder names and layout.

### Steps

1. **Turn the handheld off** and put its SD card in your PC. (With two
   cards, use the one that holds your games.)
2. **Find the ports folder.** It is the folder that already holds the `.sh`
   files of your other PortMaster ports. On dArkOS it is `ports`
   on the `EASYROMS` drive. On ROCKNIX, AmberELEC and Knulli it is
   `roms/ports`. On muOS the `.sh` file goes in `ROMS/Ports` and the
   `dragonscrown` folder in `ports`, both at the top of the SD card
   (create `ROMS/Ports` if it's missing).
3. **Unzip the release zip into that folder.** You should now have:
   ```
   ports/
     Dragons Crown.sh
     dragonscrown/
       dcrt
       gamedata/
       licenses/
       README.md
       ...
   ```
   Don't unzip it into a subfolder of its own (no `ports/dragonscrown-.../`).
4. **Copy the game in.** Open `ports/dragonscrown/gamedata` (on dArkOS:
   `EASYROMS/ports/dragonscrown/gamedata`). Copy everything
   *inside* your decrypted PCSE00019 or PCSH00050 folder into it, so that you have:
   ```
   ports/dragonscrown/gamedata/
     eboot.bin
     sce_sys/
     ...the game's other files and folders
   ```
   Not `gamedata/PCSE00019/eboot.bin`: the port doesn't use that
   folder level. Delete the `README.txt` placeholder in `gamedata` if you
   like.
   **US 1.09 update (optional):** after the base game, copy your decrypted
   1.09 patch files (`eboot.bin`, `sce_module/`, `DRACRO_PATCH.CPK`,
   `DRACRO_PATCH_US.CPK`, `sce_sys/`) over them into the same `gamedata`
   folder, replacing the base files. For co-op, every handheld needs the
   same version.
5. **Eject the card safely** in your PC, then put it back in the handheld
   and start it. If the game doesn't show
   up under Ports, refresh the games list (on dArkOS: Start, then
   Game Settings, then Update Gamelists) or restart EmulationStation.
6. **Start "Dragons Crown" from Ports.** The first start takes longer while
   shaders are prepared; later starts are quicker.

### Playing

- Buttons keep the Vita's positions: A = Circle, B = Cross, X = Triangle,
  Y = Square, L1/R1 = L/R, Start and Select as on the Vita. There is no
  touch screen, so touch controls aren't available.
- **Quit with Select + Start**, or pick **Exit Game** on the title menu and
  answer YES (it replaces the PlayStation Store entry). Both save the fps and RAM
  summary.
- The title menu is Start Game, Import Save, Options, Gallery and Exit
  Game. The PlayStation Network rows (Upload Save Data, the Store) are gone,
  since there is no network service here. The Asian version's menu is
  changed the same way (結束遊戲 Exit Game, 匯入保存資料 Import Save).
- The message keyboard's bottom row has a language key that cycles
  ABC, 한글 (Hangul), 拼音 (Pinyin) and 注音 (Zhuyin), when a font with
  those characters is found. Hangul joins letters into syllables as you
  type. In Pinyin or Zhuyin, type a syllable (the tone is optional), press
  Up and pick a character with A, or press X for the first one; L and R
  turn the pages.
- Saves are in `ports/dragonscrown/save`. See *Save backups* below.
- `ports/dragonscrown/settings.txt` (made on first start):
  `performance=1` (default) renders at a lower resolution for speed;
  `performance=0` is sharper but slower.
  `language=korean` switches the Asian release (PCSH00050) from Traditional
  Chinese to Korean text; the US release has English only.
  `audio_buffer=2048` (or 4096) sets a bigger sound buffer if the sound
  crackles.
  `adhoc_unlock=1` opens local co-op from the start of the story (see
  *Local co-op* below).

### Local co-op (ad hoc)

Two or more handhelds running this port can play together over Wi-Fi, like
the Vita's ad hoc play. They must be on the same Wi-Fi network (a home
router or a phone hotspot); nothing goes over the internet.

- The game opens network play after the first nine stages. To have it from
  the start of the story, put `adhoc_unlock=1` in `settings.txt` on every
  handheld. This only shows the network options early; the save and the
  story are not changed.
- When you leave town, the Network Menu offers **Begin ad hoc**. One player
  hosts and waits; the others then search and join that room.
- All players need the same game release and version.

### Save backups

The port protects your save on its own:

- Each save is written to a temporary file and then swapped in, so a crash
  or a flat battery mid-save keeps the previous save.
- Before the game saves, the save folder is copied to
  `ports/dragonscrown/save-backups/auto-<date>-<time>` (at most every
  2 minutes; the last 10 are kept). Overwriting a save slot always makes a
  `before-overwrite-...` copy first.
- **Manual backup:** hold **Select + L1 + R1** for a second in the game. A
  message confirms it (`manual-<date>-<time>`); manual backups are never
  deleted automatically.
- At start the save is checked against the last one the game wrote. If it
  was changed or damaged outside the game, the log says so and a copy is
  kept as `check-failed-...`.

**Restore or import a save:** copy a backup folder (or its contents, a
save folder from another device running this port, or a decrypted PS Vita
save for PCSE00019, such as a save manager's .zip export as it is) into
`ports/dragonscrown/save-import/`. Then pick **Import Save** on the title
menu (it replaces Download Save Data) and press Cross through its info box
and slot list. The current save is first copied to `before-import-...`,
then replaced, and `save-import` is emptied; the game closes, and the next
start loads the imported save. A PS Vita save has to be the decrypted copy:
an encrypted one is refused and your save is left as it was.

**Export:** every folder in `save-backups` is a complete save; copy it off
the SD card.

### Updating

Unzip the new release over the old one and say yes to replacing files.
Your `gamedata`, `save` and `settings.txt` are kept.

### If something goes wrong

- **A "Game files missing" message:** `gamedata/eboot.bin` wasn't found, so
  step 4 put the files in the wrong place.
- **Back to the menu straight away:** open `ports/dragonscrown/log.txt`.
  "segment ... is encrypted; decrypt the game first" means
  `eboot.bin` is still encrypted (for example from a NoNpDrm dump): copy
  in the FAGDec-decrypted files. An OpenGL ES error means the device's GPU
  driver isn't supported.
- **Anything else** (crash, wrong picture, slowdown): quit with Select +
  Start if you can, then attach `ports/dragonscrown/log.txt` to a GitHub
  issue and say which part of the game you were in. The log contains no
  game data.

## Status

Version 1.0. The USA and Asian versions are **playable**: town, menus and
stages, with saves. Tested on dArkOS, dArkOS4Clone, Knulli and muOS.

- [x] Loader: maps `eboot.bin` and the game's modules, binds all 400 system
      imports to native code.
- [x] Core system: threads, memory, file IO (Fios2), saves and save slots.
- [x] Graphics: GXM on OpenGL ES 3.1, GXP shaders through Vita3K's
      recompiler, a shader cache, batched draws, background texture decoding.
- [x] Sound: NGS mixer with ATRAC9 voices (LibAtrac9) and a limiter on the
      final mix.
- [x] Input with the Vita's button layout, fonts (ScePvf on FreeType), an
      on-screen keyboard for naming save slots and messages, with Korean
      (Hangul) and Chinese (Zhuyin, Pinyin) layouts when a font has them.
- [x] Asian version (PCSH00050): Chinese and Korean text,
      the game's own Asian font as a fallback, title menu renames.
- [x] Firmwares with an older glibc (ArkOS, muOS) through a second runtime
      built for glibc 2.28.
- [x] Ports-menu launcher (using PortMaster's scripts), settings file, and a log with an fps/RAM summary.
- [ ] Speed: busy fights run below the Vita's own frame rate. Cutting the
      renderer's own per-draw cost is in progress.
- [ ] Wider testing on more chips and firmwares.
- [x] Local co-op (ad hoc) over Wi-Fi between handhelds, with an option to
      open it from the start of the story.
- [ ] Touch controls are not available (no touch screen).

### About the frame rate

The game plays better than its frame rate suggests. The game itself keeps
its normal speed when the frame rate drops (it shows fewer frames, it
doesn't slow down), so a stage plays at the
Vita's pace. Dragon's Crown is a 2D side-scroller: the camera pans slowly
along a flat scene, so the whole screen never jumps at once the way it does
when a 3D camera turns. Vanillaware's characters are hand-drawn puppets
animated in bold, clearly readable poses, much like traditional animation
that runs at 12 or 24 drawings a second, so a lower frame rate still reads
as fluid motion. Soft, layered glow and particle effects in the fights also
help hide the step from one frame to the next.

The Vita version aims for 60 fps, so the speed work continues, to make
busy fights smoother.

## Build

Host tools (any Linux PC):

```sh
cmake -S . -B build && cmake --build build
./build/vita-inspect path/to/eboot.bin
```

Runtime for the handheld (cross build for armhf):

```sh
sudo dpkg --add-architecture armhf && sudo apt update
sudo apt install gcc-arm-linux-gnueabihf g++-arm-linux-gnueabihf \
  zlib1g-dev:armhf libsdl2-dev:armhf libgles-dev:armhf libfreetype-dev:armhf
cmake -S . -B build-armhf -DCMAKE_TOOLCHAIN_FILE=cmake/armhf-toolchain.cmake
cmake --build build-armhf
```

Run on the device: `./dcrt --run eboot.bin` starts the game (the launcher
script in `packaging/`, built on PortMaster's scripts, sets the paths); `./dcrt eboot.bin` only maps it
and reports. `tools/make_release.sh <dcrt> <zip> [dcrt-glibc2.28]` builds
the release zip. `tools/build_glibc228.sh` builds the glibc 2.28
runtime (see `packaging/dragonscrown/README.md`).

### Automatic texture cache

The packaged port prepares an ETC2 texture cache on the handheld. Before the first launch, the launcher builds it from the game's archive with `dcrt-etc2-build --from-game` (using [etcpak](https://github.com/wolfpld/etcpak)), which takes about a minute on an RK3326. On the first session, dcrt also stages a limited sample of textures the game makes while running. After you quit normally, the launcher finishes encoding those before returning to Ports. The next launch can use those entries immediately. Textures outside that sample keep using the regular decoder. Set `DCRT_ETC2_AUTO=0` in the launcher environment to disable automatic preparation and use.

The cache uses [the Odin Sphere runtime's file format and workflow](https://github.com/AeolusUX/odinsphere-r36s/blob/2b33e72/README.md#about-the-frame-rate). A missing file, invalid file, or rejected upload takes the usual texture path, including the existing background portrait decoder.

#### Manual capture for development

1. For a capture session, set `DCRT_ETC2_CAPTURE` to a writable directory before starting `dcrt`. With PortMaster, export it in the launcher before the runtime call. Play the scenes you want to cover, then copy the captured `.rgba` files to your computer.
2. On Linux or WSL, build and run the standalone encoder. Its CMake project fetches a pinned Etc2Comp revision on first configure.

   ```sh
   cmake -S tools/etc2 -B build-etc2 -DCMAKE_BUILD_TYPE=Release
   cmake --build build-etc2 -j
   ./build-etc2/dcrt-etc2-build /path/to/capture /path/to/cache
   ```

3. Copy the cache directory to the handheld. Set `DCRT_ETC2_CACHE` to that directory and remove the capture export for normal play. `DCRT_TRACE_GXM=1` logs hits, misses, rejected uploads, and compressed upload sizes and formats.

The cache covers single-level swizzled BC1–BC3 textures without gamma flags on drivers that lack S3TC. The key uses the texture contents, BC format, original size, and upload size. Capture with the same render size and `DCRT_TEX_HALF` setting you intend to play with so half-size textures can match. Captures can use several megabytes per texture. Keep captures and generated caches local to your own game installation.

## Tests

`tests/make_synthetic.py` builds a tiny Vita executable made from a few
hand-written instructions (no game code). `tests/run_synthetic.sh` checks the
reader on it, and on non-ARM hosts runs the armhf runtime under `qemu-arm`:
one import bound to native code, one routed to the logging stub, and the
return value checked.

```sh
mkdir -p build-mix && cp build/vita-inspect build-armhf/dcrt build-mix/
BUILD_DIR=build-mix sh tests/run_synthetic.sh
```

The host build also has unit tests for the save manager and menu text
(`tests/savemgr_menutext_test.c`) and the keyboard's Hangul, Pinyin and
Zhuyin input (`tests/ime_test.c`): `ctest --test-dir build -R 'savemgr|ime'`.

## Design notes

- **ABI.** Vita code uses AAPCS with hard-float VFP, the same as armhf Linux,
  so native implementations are plain C functions with the Vita prototypes.
- **Import stubs.** Each 12-byte Vita stub is rewritten as
  `movw r12; movt r12; bx r12`, the layout Vita3K uses.
- **Address space.** The executable is fixed at `0x81000000`. The loader uses
  `MAP_FIXED_NOREPLACE` and refuses to run if the kernel places it
  elsewhere (kernels before 4.17 treat the flag as a hint).
- **Thread-local storage.** Vita code can read a TLS pointer from
  `TPIDRURO`, which Linux uses for glibc's thread pointer. Dragon's Crown
  runs without special handling for it so far; another game might need its
  own TLS block per thread.

## Roadmap

1. Loader skeleton (done)
2. Core HLE: kernel, threads, memory, file IO, Fios2, relocatable modules (done)
3. Graphics: GXM on GLES, GXP shaders through Vita3K's recompiler (done)
4. Audio (NGS with ATRAC9 voices), input, video, fonts (ScePvf) (done)
5. Ports-menu package that uses PortMaster's launcher (done; releases
   on the Releases page)
6. Device tuning: gameplay speed, more firmwares (in progress)
7. Local co-op over ad hoc Wi-Fi (done)

## Related tools

- [Apollo Save Tool (PS Vita)](https://github.com/bucanero/apollo-vita) by
  bucanero: optional Vita homebrew that can export a decrypted save, which
  you can then bring in with **Import Save**. It is a separate project; no
  Apollo code is used here.

## AI assistance

This port was developed with the help of Claude, Anthropic's AI assistant. I review the changes and test them on my own hardware. Bug reports are welcome, as for any other project.

## Credits

Development and on-device testing assisted by
[sbc-handheld-development-skill](https://github.com/Producdevity/sbc-handheld-development-skill)
by Producdevity.

## License

GPL-3.0-or-later (see `LICENSE`). Until 2026-11-30 dcrt was
GPL-2.0-or-later; it moved to GPLv3 so that Apache-2.0 code (SPIRV-Cross
already, and other ports' code in future) can be combined with it.

Third-party parts, each with its licence in `licenses/` here or in the
port's `licenses/` folder:

- The [Vita3K](https://github.com/Vita3K/Vita3K) subset in
  `third_party/vita3k` (shader recompiler and GXM helpers) and the parts of
  dcrt written after Vita3K: GPL-2.0-or-later per file, used here under
  GPLv3. The PVRTC decoder in that subset is Imagination Technologies' MIT
  code.
- [LibAtrac9](https://github.com/Thealexbarney/LibAtrac9): MIT.
- [glslang](https://github.com/KhronosGroup/glslang): BSD-3-Clause and
  other permissive licences.
- [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross): Apache-2.0.
- [{fmt}](https://github.com/fmtlib/fmt): MIT.
- The generated `src/nid_db.c` comes from the
  [vita-headers](https://github.com/vitasdk/vita-headers) database: MIT
  (`licenses/vita-headers-MIT.txt`).
- The keyboard's Zhuyin/Pinyin character table (`src/ime_table.h`, made by
  `tools/gen_ime_table.py`) comes from
  [libchewing-data](https://github.com/chewing/libchewing-data):
  LGPL-2.1-or-later (`LICENSE.libchewing-data.txt` in the port's licenses).
