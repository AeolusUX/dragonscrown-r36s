## Notes

Thanks to Vanillaware and Atlus for the game. The runtime loads the PS Vita executable and runs it natively, with the Vita's system libraries reimplemented on SDL2 and OpenGL ES. Shader translation comes from [Vita3K](https://vita3k.org/), and ATRAC9 decoding from [LibAtrac9](https://github.com/Thealexbarney/LibAtrac9).

You need your own decrypted copy of the PS Vita game: the USA version (PCSE00019) or the Asian version (PCSH00050). Copy its contents into `dragonscrown/gamedata`, so that `dragonscrown/gamedata/eboot.bin` exists.

Needs OpenGL ES 3.1. Saves go to `dragonscrown/save`.

The title menu's PlayStation Store entry is now **Exit Game** (結束遊戲 on the Asian version): choose it and answer YES to return to the launcher.

Saves are backed up to `dragonscrown/save-backups` before the game saves (last 10 kept), and on demand with Select + L1 + R1. To restore or import a save (a backup folder, or a decrypted PS Vita save), copy it into `dragonscrown/save-import`, then pick Import Save on the title menu; the current save is backed up first.

## Controls

The buttons keep the Vita's positions.

| Button | Action |
|--|--|
| D-pad | Vita D-pad |
| Left stick | Vita left stick |
| Right stick | Vita right stick |
| Hold L2 + D-pad | Steer the Vita left stick |
| Hold R2 + face buttons | Steer the Vita right stick (top/up, bottom/down, left/left, right/right) |
| A | Circle |
| B | Cross |
| X | Triangle |
| Y | Square |
| L1 | L |
| R1 | R |
| Select | Select |
| Start | Start |
| Select + Start | Quit |
| Select + L1 + R1 (hold 1 s) | Back up the save |

You can set movement to the D-pad in the game's own options if you want to move without holding L2.

There is no touch screen, so touch controls are not available.

## Settings

Before the first launch, the port builds a texture cache from your game files, which takes about a minute. After your first session it may also take a little longer to return to Ports while it prepares textures it saw during play.

`settings.txt` in the port folder is made on the first launch. It starts with a comment that lists every setting.

- `performance=1` (default): renders at a lower resolution for more speed.
- `performance=0`: sharper picture, slower.
- `language=korean`: Korean text on the Asian release (PCSH00050), which otherwise shows Traditional Chinese. The US release has English text only.
- `audio_buffer=2048` (or 4096): a bigger sound buffer, if the sound crackles.
- `background_textures=1`: every texture in the texture cache loads in the background, not only the big ones. Fewer short stutters when a new scene starts, but a sprite can show up a moment late. The default is 0.

For bug reports: `egl_check=1` tests the GPU libraries before the window opens, `trace_input=1` logs every button press, and `audio_dump=1` records the first 5 minutes of sound to `audio.wav`.

The message keyboard's bottom row has a language key (ABC, 한글, 拼音, 注音) when a font with those characters is found, as on the Asian release. Hangul joins letters into syllables as you type; in Pinyin or Zhuyin, type a syllable (a tone is optional: 1-5 in Pinyin, the tone keys in Zhuyin), then move up to the candidate row and press A, or press X for the first one. L and R turn candidate pages.

## Reporting problems

Each launch writes `dragonscrown/log.txt`: your device, firmware, RAM, the runtime build, any errors, and an fps and RAM summary when the game exits (also saved alone in `dragonscrown/perf.txt`). Quit with Select + Start so the summary is written, then attach `log.txt` to a new issue at https://github.com/AeolusUX/dragonscrown-r36s/issues and say which game version (PCSE00019 or PCSH00050) and which part of the game you were in. The log has no game data in it.

## Compile

dcrt is built for armhf with a cross compiler on Ubuntu 24.04 (the same steps as the release workflow). Replace the tag with the release you want to rebuild.

```bash
sudo dpkg --add-architecture armhf
sudo apt-get update
sudo apt-get install -y cmake gcc-arm-linux-gnueabihf g++-arm-linux-gnueabihf zlib1g-dev:armhf libsdl2-dev:armhf libgles-dev:armhf libfreetype-dev:armhf
git clone --recurse-submodules --branch v0.4.0-pre https://github.com/AeolusUX/dragonscrown-r36s.git
cd dragonscrown-r36s
cmake -S . -B build-armhf -DCMAKE_TOOLCHAIN_FILE=cmake/armhf-toolchain.cmake
cmake --build build-armhf -j
```

The result is `build-armhf/dcrt`.

The package also carries `dcrt-glibc2.28`, the same runtime linked against
glibc 2.28, which the launcher runs when the normal `dcrt` cannot start because the system glibc is older than 2.38 (ArkOS has 2.30). It is built with zig's
clang (GCC 8, the last GCC for glibc 2.28, can't build the C++23 shader code):

```bash
python3 -m venv zigenv && zigenv/bin/pip install ziglang==0.14.1
ZIG="$PWD/zigenv/bin/python -m ziglang" sh tools/build_glibc228.sh build-glibc228
```

The result is `build-glibc228/dcrt-glibc2.28`; the script stops if it needs
anything newer than `GLIBC_2.28`.
