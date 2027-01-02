# Testing

The game is deterministic: the same build, save and input give the same pictures and sound, byte for byte. Most of
the checks rest on that.

The tests that play the game need your own European `.nds`, and some use recorded routes and saves that can't be
published, because they hold the game's data. The structure checks and small standalone tests need neither.

## Which check to run

| Change | Run |
|---|---|
| Moving or renaming code | `golden.py` and `golden_extra.py`: everything identical |
| One area of the runtime (`game/rt/`) | The matching suite in `golden_areas.py`, plus `rt_writers.py` and `rt_iface.py` |
| A new feature | Golden with the feature off (identical), then look at real pictures with it on |
| A shader | Golden, plus `kernel_ab.mm`, `fx_ab.mm` or `tri_ab.mm` for passes the routes don't reach |
| Speed | `perf_repeat.py`, old and new builds in turn |
| A release | `full_test.py`: golden, the extra cases and the gameplay sweep together |

## Golden pictures and sound

```sh
port/tests/golden.sh record            # before: the current build becomes the reference
port/tests/golden.sh check             # after: run again and compare
port/tests/golden.sh compare OLD NEW   # or two builds directly
port/tests/golden.sh list              # the cases
```

Eight cases play four routes (Bob-omb Battlefield, the castle, a VS match, co-op) under three groups of settings: the
DS look, ray traced, and shadow mapped with cel shading. `golden_extra.py` adds the movement styles, *Play as on the
DS*, VS in touchless mode and three minigames. `golden_areas.py --suite NAME` goes deeper into one area at a time; its
header describes each suite.

A difference is reported as how many pixels changed, by how much and where, with a picture of it, or as the first
sound sample that differs. The tests refuse blank pictures, silent sound and runs where the texture pack didn't load, so
two broken runs can't pass by matching.

Not covered: the live window, real controllers, rumble, the audio device, file dialogs, network play and dynamic
resolution. Check those by hand.

## The gameplay sweep

`sweep.py run` loads and plays every course, mission, VS course and minigame with one to four players, and leaves
each through its menu. A case fails if the game stops, the player can't move or the picture is blank. The matrix is in
`sweep_cases.json`; `--only REGEX` picks from it.

## Structure checks

- `rt_writers.py`: who may write each piece of shared state in the runtime (see [ARCHITECTURE.md](ARCHITECTURE.md)).
- `rt_iface.py`: what the game module exports, imports and links against. `snap` a build, then `diff` two of them.
- `tools/check_no_rom_data.py`: that a shareable build carries none of the cartridge's data.

## Running the game from a script

```sh
sm64ds --replay route.inputs --frames 3600 --shot-every 150 --wav out.wav
```

`--press KEYS@FRAME+LENGTH` and `--stick X,Y@FRAME+LENGTH` add input, `--set key=value` changes a setting for that run,
and `--windowed` keeps a live run in a window. `KEYS` are the DS's button bits in hex: `1` A, `2` B, `8` Start.

Every session is recorded with all its players: their controllers, joins and leaves, and the VS and co-op boards'
choices (`core/session/team.h`). A replay needs only the `.inputs` file and the `.sav` beside it. While a board waited, the
game was held, and those frames count in the replay's picture numbers; the log says how many. `team_replay.py` plays a
co-op and a VS session with scripted controllers, replays the recordings and compares every player's position.

## Debug switches

These are environment variables, for development only. The ones used most:

| Switch | What it does |
|---|---|
| `SM64DS_WARP=SUB,ENTRANCE@FRAME` | Go to a level |
| `SM64DS_AREA`, `SM64DS_PLACE`, `SM64DS_GOTO` | Go to a room or a position in it |
| `SM64DS_SPAWN` | Create an object by the player |
| `SM64DS_CAM` | Fix the camera |
| `SM64DS_FLAGS=f1\|f2\|cannons` | Set progress in the save |
| `SM64DS_COOP=N`, `SM64DS_PADS=N` | Players in co-op, and pretend controllers |
| `SM64DS_VS_CHOICE`, `SM64DS_VS_LEVEL` | Start VS, and on which course |
| `SM64DS_SCENE=5@300` with `SM64DS_MG=ROW@FRAME` | Start a minigame (`SM64DS_MG_ROWS=1` lists them) |
| `SM64DS_LANG=en\|fr\|de\|it\|es` | The game's language |
| `SM64DS_CAPS` | Pretend to be a different Mac |
| `SM64DS_POS_TRACE`, `SM64DS_STATE_TRACE` | Print where the players are, or their state, each frame |
| `SM64DS_POS_TRACE_ALL=N` | Print every player's exact position every N frames |
| `SM64DS_TEST_PADS=N`, `SM64DS_TEST_PAD_INPUT` | Scripted controllers (`platform/test_pads.cpp`) |
| `SM64DS_LIVE_TEST=STEPS` | Run the live window's own path with no window, for that many steps |
| `SM64DS_TEX_WHERE` | Print where a texture is used |
| `SM64DS_CPU_TRACE`, `SM64DS_GPU_TRACE` | Print what each picture costs, or anything wrong in it |
| `SM64DS_BUILD_TIMES=frame` | At the end, the median time of each part of a picture's build from that frame on, even and odd pictures apart (a line printed for every picture costs milliseconds under Wine) |

`grep -rn getenv port/game` finds the rest; each has a comment where it's read.
