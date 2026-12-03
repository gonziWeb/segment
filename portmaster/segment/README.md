## Notes

SEGMENT is a gamepad groovebox: a 16-track step sequencer (12 synth tracks, 4 drum tracks) plus a generative ambient track. Its sound is the [SLOOP](https://github.com/isod89/sloop-fm1) firmware of the M-VAVE FM-1 (based on Felucca by Leo Kuroshita / Hügelton Instruments), rebuilt for Linux, with engines from the Tonitor, JIANT, GR!MM and Hortator firmwares and the AMB-1 ambient garden by Charles Vestal.

- Piano roll with a length per note, drum grid, p-locks, chance, A:B conditions, euclid, copy/paste, undo/redo
- 27 punch-in effects (FX screen), pocket-operator style
- Your own samples: put .wav files (or folders of them, as kits) in `ports/segment/samples/`, load them from the FILE screen
- Break chopping: SLICE engine (equal, onset or hand-placed slices), CHOP kits on drum tracks
- 8 project slots and an autosave; hold SELECT anywhere for the help

Source code and full manual (French): https://github.com/gonziWeb/segment

Thanks to isod89 (SLOOP), Leo Kuroshita / Hügelton Instruments (Felucca), Charles Vestal (AMB-1) and the authors of Tonitor, JIANT, GR!MM and Hortator, whose GPL-3.0 / MPL-2.0 code this is built on. GR!MM's choir uses data from VocalSet (CC BY 4.0, Wilkins et al. 2018).

## Controls

| Button | Action |
|--|--|
| START | Play / stop |
| L1 / R1 | Previous / next track |
| SELECT + Left / Right | Change screen (SEQ, LIVE, FX, SOUND, MIX, TRACKS, PATTERN, FILE) |
| SELECT + Up / Down | Tempo |
| SELECT + L2 / R2 | Undo / redo |
| SELECT (hold) | Help: every shortcut |
| D-pad | Move the cursor |
| A | Place / remove a note or hit |
| X | Step menu (chance, conditions, copy/paste, p-locks) |
| SELECT + START (twice) | Quit (saves the project) |

If A/B or X/Y are swapped on your device: FILE screen > BUTTON SETUP.

## Compile

```shell
git clone https://github.com/gonziWeb/segment
cd segment
pip install ziglang
SDLINC=/usr/include/SDL2 ./build.sh r36s   # -> build/aarch64/sloopbox (aarch64, glibc 2.17+, system SDL2)
```
