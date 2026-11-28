# dcrt: Dragon's Crown Vita runtime for Linux handhelds

A native runtime that loads the PS Vita version of Dragon's Crown
(PCSE00019, USA) on 32-bit ARM Linux handhelds such as the R36S, and runs its
original ARMv7 code directly. Vita system calls are replaced by our own
implementations on SDL2 and OpenGL ES.

**This repository contains no game material.** Players supply their own copy
of the game. Never commit executables, modules, archives, saves or license
files; `.gitignore` blocks the usual file types.

## Installing the pre-release

This is an early test build. It runs the PS Vita version of Dragon's Crown
on Linux handhelds through PortMaster. It contains **no game files**: you
need your own copy of the game.

### What you need

- A handheld with **PortMaster** installed and a GPU with **OpenGL ES 3.1**.
  Tested on the GameConsole O30S (RK3326) with dArkOS. Other RK3326 and
  RK3566/RK3562 devices running ArkOS, dArkOS, ROCKNIX or AmberELEC should
  work but are untested.
- Your own **decrypted** PS Vita Dragon's Crown, USA version **PCSE00019**:
  the game folder that holds `eboot.bin`, `sce_sys` and the game's data
  folders. An encrypted copy (straight from the Vita's memory card) will
  not start.
- A PC with an SD card reader, or another way to copy files to the card.
- The pre-release zip from the Releases page of this repository.

### Steps

1. **Turn the handheld off** and put its SD card in your PC. (With two
   cards, use the one that holds your games.)
2. **Find the ports folder.** It is the folder that already holds the `.sh`
   files of your other PortMaster ports. On ArkOS and dArkOS it is `ports`
   on the `EASYROMS` drive. On ROCKNIX and AmberELEC it is `roms/ports`.
3. **Unzip the pre-release into that folder.** You should now have:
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
4. **Copy the game in.** Copy everything *inside* your PCSE00019 folder into
   `ports/dragonscrown/gamedata`, so that this file exists:
   ```
   ports/dragonscrown/gamedata/eboot.bin
   ```
   Not `gamedata/PCSE00019/eboot.bin`. Delete the `README.txt` placeholder
   in `gamedata` if you like.
5. **Put the card back and start the handheld.** If the game doesn't show
   up under Ports, refresh the games list (on ArkOS/dArkOS: Start, then
   Game Settings, then Update Gamelists) or restart EmulationStation.
6. **Start "Dragons Crown" from Ports.** The first start takes longer while
   shaders are prepared; later starts are quicker.

### Playing

- Buttons keep the Vita's positions: A = Circle, B = Cross, X = Triangle,
  Y = Square, L1/R1 = L/R, Start and Select as on the Vita. There is no
  touch screen, so touch controls aren't available.
- **Quit with Select + Start.** This also saves the fps and RAM summary.
- Saves are in `ports/dragonscrown/save`. Back this folder up before
  updating.
- `ports/dragonscrown/settings.txt` (made on first start):
  `performance=1` (default) renders at a lower resolution for speed;
  `performance=0` is sharper but slower.

### Updating

Unzip the new pre-release over the old one and say yes to replacing files.
Your `gamedata`, `save` and `settings.txt` are kept.

### If something goes wrong

- **Back to the menu straight away:** open `ports/dragonscrown/log.txt`.
  "gamedata/eboot.bin not found" means step 4 put the files in the wrong
  place. An OpenGL ES error means the device's GPU driver isn't supported.
- **Anything else** (crash, wrong picture, slowdown): quit with Select +
  Start if you can, then attach `ports/dragonscrown/log.txt` to a GitHub
  issue and say which part of the game you were in. The log contains no
  game data.

## Status

Phase 1 of the roadmap (loader skeleton):

- [x] Reads Vita executables: plain ELF, or SELF with unencrypted (optionally
      zlib-compressed) segments.
- [x] Parses module info and the import tables, and names every import with
      the vitasdk NID database. On the USA game this gives 400 imports from
      37 libraries, all named.
- [x] Maps a fixed-address executable (`eboot.bin`) at its Vita addresses
      and rewrites each import stub. Imports with a native implementation are
      bound directly; the rest go to a logging stub that returns 0.
- [ ] Run the real `eboot.bin` on a device to its first graphics call.
- [ ] Load relocatable modules (`.suprx`), needed for the game's own libc,
      libfios2 and libult.

## Build

Host tools (any Linux PC):

```sh
cmake -S . -B build && cmake --build build
./build/vita-inspect path/to/eboot.bin
```

Runtime for the handheld (cross build for armhf):

```sh
sudo apt install gcc-arm-linux-gnueabihf zlib1g-dev:armhf
cmake -S . -B build-armhf -DCMAKE_TOOLCHAIN_FILE=cmake/armhf-toolchain.cmake
cmake --build build-armhf
```

Run on the device: `./dcrt eboot.bin` maps and reports; `./dcrt --run
eboot.bin` calls `module_start` and logs each system call it reaches.
`DCRT_STRICT=1` stops at the first unimplemented call.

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

## Design notes

- **ABI.** Vita code uses AAPCS with hard-float VFP, the same as armhf Linux,
  so native implementations are plain C functions with the Vita prototypes.
- **Import stubs.** Each 12-byte Vita stub is rewritten as
  `movw r12; movt r12; bx r12`, the layout Vita3K uses.
- **Address space.** The executable is fixed at `0x81000000`. The loader uses
  `MAP_FIXED_NOREPLACE` and refuses to run if the kernel places it
  elsewhere (kernels before 4.17 treat the flag as a hint).
- **Known risk: thread-local storage.** Vita code reads its TLS pointer from
  `TPIDRURO`, which Linux uses for glibc's thread pointer. Phase 2 has to
  give game threads their own TLS block, either by running them on threads
  whose TLS area matches the Vita layout or by patching those reads.

## Roadmap

1. Loader skeleton (this phase)
2. Core HLE: kernel, threads, memory, file IO, Fios2, relocatable modules
3. Graphics: GXM on GLES, GXP shaders through Vita3K's recompiler
4. Audio (NGS with ATRAC9 voices), input, video, fonts (ScePvf)
5. Device tuning and PortMaster packaging
6. Release

## License

GPL-2.0-or-later (see `LICENSE`), so code from Vita3K (GPL-2.0-or-later) can
be reused. The generated `src/nid_db.c` comes from the
[vita-headers](https://github.com/vitasdk/vita-headers) database, MIT
licensed (`licenses/vita-headers-MIT.txt`).
