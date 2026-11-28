## Notes

Thanks to Vanillaware and Atlus for the game. The runtime loads the PS Vita executable and runs it natively, with the Vita's system libraries reimplemented on SDL2 and OpenGL ES. Shader translation comes from [Vita3K](https://vita3k.org/), and ATRAC9 decoding from [LibAtrac9](https://github.com/Thealexbarney/LibAtrac9).

You need your own decrypted copy of the PS Vita game (PCSE00019). Copy its contents into `dragonscrown/gamedata`, so that `dragonscrown/gamedata/eboot.bin` exists.

Needs OpenGL ES 3.1. Saves go to `dragonscrown/save`.

The title menu's PlayStation Store entry is now **Exit Game**: choose it and answer YES to return to the launcher.

Saves are backed up to `dragonscrown/save-backups` before the game saves (last 10 kept), and on demand with Select + L1 + R1. To restore or import a save (a backup folder, or a decrypted PS Vita save), copy it into `dragonscrown/save-import`, then pick Import Save on the title menu or just start the game; the current save is backed up first.

## Controls

The buttons keep the Vita's positions: A is Circle, B is Cross, X is Triangle and Y is Square.

| Button | Vita button |
|--|--|
|D-pad / Left stick|D-pad / Left stick|
|Right stick|Right stick|
|A / B / X / Y|Circle / Cross / Triangle / Square|
|L1 / R1|L / R|
|Select / Start|Select / Start|
|Select + Start|Quit|
|Select + L1 + R1 (hold 1 s)|Back up the save|

There is no touch screen, so touch controls are not available.

## Settings

`settings.txt` in the port folder is made on the first launch.

- `performance=1` (default): renders at a lower resolution for more speed.
- `performance=0`: sharper picture, slower.

## Reporting problems

Each launch writes `dragonscrown/log.txt`: your device, firmware, RAM, the runtime build, any errors, and an fps and RAM summary when the game exits (also saved alone in `dragonscrown/perf.txt`). Quit with Select + Start so the summary is written, then attach `log.txt` to your GitHub issue and say which part of the game you were in. The log has no game data in it.
