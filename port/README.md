# port/: SM64DS DX

This folder turns the decompiled game in `src/` into a native application. Start with
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md), which explains how it fits together.

| Folder | What's in it |
|---|---|
| `game/` | The game as a whole: the runtime, its hooks and new modes (`rt/`), and the application (`app/`) |
| `ntr/` | The DS's hardware, reimplemented |
| `hal/` | The SDK functions and seams the game links against |
| `tests/` | The checks: golden pictures and sound, the gameplay sweep, structure checks, smoke tests |
| `tools/` | Build and packaging scripts |
| `viewer/` | A small model and level viewer, used to bring the port up |
| `unmatched/` | Working versions of functions the decompilation hasn't matched yet |
| `docs/` | Architecture, testing, and adding a platform |

## Build

The steps are in the [front page](public/README.md#building-it-yourself). In short, with your own European `.nds`:

```sh
SM64DS_ROM=/path/to/your.nds port/game/app/build.sh
```

## Rules

- **`src/` stays as the decompilation has it.** A change the host needs goes behind a seam in `port/`, or into a hook
  listed in `game/hostfix_manual.json`.
- **Shared code stays portable.** New features go in `game/app/core/`. Anything that needs the operating system goes
  through `platform/platform.h`.
- **Moving code and changing behaviour are separate commits.** A move has to leave pictures and sound byte-identical
  ([docs/TESTING.md](docs/TESTING.md)).

## The smoke tests

`slice_gate*.txt` and `tests/smoke*.cpp` are small programs that each prove one part of the DS layer with real game
data: maths, heaps, files, display lists, models, animation, sprites and collision. They came first, and still build on
their own; on Windows, `build-port.cmd` builds and runs them all. Each `slice_gate*.txt` lists the game sources
its test links. `tools/host_frontier.py` reports how much of `src/` compiles for a host.
