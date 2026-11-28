# dcrt: Dragon's Crown Vita runtime for Linux handhelds

A native runtime that loads the PS Vita version of Dragon's Crown
(PCSE00019, USA) on 32-bit ARM Linux handhelds such as the R36S, and runs its
original ARMv7 code directly. Vita system calls are replaced by our own
implementations on SDL2 and OpenGL ES.

**This repository contains no game material.** Players supply their own copy
of the game. Never commit executables, modules, archives, saves or license
files; `.gitignore` blocks the usual file types.

## Installing the pre-release

The pre-release zip (from the Releases page) holds the runtime, a PortMaster
launcher, licences and these notes. It has no game files.

1. Your device needs PortMaster and OpenGL ES 3.1 (tested on the GameConsole
   O30S with dArkOS; RK3326 and RK3562 devices with Mali GPUs should work).
2. Unzip it into your ports folder (on dArkOS/ArkOS: `EASYROMS/ports`, or
   `/roms/ports`), so you get `ports/Dragons Crown.sh` and
   `ports/dragonscrown/`.
3. Copy your own decrypted PS Vita Dragon's Crown (PCSE00019, USA) game
   folder into `ports/dragonscrown/gamedata`, so that
   `ports/dragonscrown/gamedata/eboot.bin` exists (with `sce_sys` and the
   data folders next to it). About 3 GB of free space is needed.
4. Restart EmulationStation (or refresh the games list) and start
   **Dragons Crown** from Ports. The first launch builds a shader cache, so
   it is slower.

Saves go to `ports/dragonscrown/save`. `settings.txt` there switches
`performance=1` (default, faster) and `performance=0` (sharper). Quit with
Select + Start. If something goes wrong, attach `ports/dragonscrown/log.txt`
to a GitHub issue.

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
