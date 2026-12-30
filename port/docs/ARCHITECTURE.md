# How SM64DS DX is put together

SM64DS DX is the decompiled game, compiled for a sandbox, with a modern host application around it. The game
decides everything that happens; the host decides how it looks, sounds and is controlled.

```
 src/, include/        the decompiled game, unchanged
      │   + port/hal, port/ntr       the DS's hardware and SDK, reimplemented
      │   + port/game                the runtime: frame loop, hooks, new gameplay modes
      ▼
 WebAssembly  ──wasm2c──▶  C      "the guest": 32-bit, sandboxed, the same code on every platform
      │
      │   a C interface: step the game, read this frame's triangles, 2D layers and sound
      ▼
 port/game/app         "the host": the application
      core/        portable C++17 — sessions, input, settings, menus, sound, the scene build
      renderer/    drawing — Metal today
      platform/    the operating system — macOS today
```

## Why the game runs as WebAssembly

The decompiled code assumes the DS: 4-byte pointers, fixed addresses, hardware registers. Building it for wasm32
keeps those assumptions true on a 64-bit machine, and `wasm2c` turns the result back into C so it runs at native
speed with no interpreter or emulator. The game can only touch its own memory. If it does something invalid, the
host catches it and stops with a message, instead of corrupting itself.

## The parts

### The guest: `src/`, `port/hal`, `port/ntr`, `port/game`

| Where | What it does |
|---|---|
| `src/`, `include/` | The decompilation. The port never edits these for its own convenience |
| `port/ntr/` | The DS's hardware: the 3D geometry engine, the 2D engines, video memory, interrupts, files |
| `port/hal/` | SDK functions and seams the game links against, in place of the DS's |
| `port/game/game_rt.cpp` | The runtime's core: the game's threads as fibers, interrupts, one frame at a time |
| `port/game/rt/` | What the port adds inside the game, one file per area: camera, movement, co-op, VS, battle, minigames, HUD, touchless mode, native 60/120, and the hand-over of each frame (`present.cpp`) |
| `port/game/native/` | The game's actors adapted to move in smaller steps, for true 60 and 120 fps. At 30 fps they do exactly what the originals do |
| `port/game/hostfix*.json` | Where the runtime's hooks are spliced into the build's copy of the game. `src/` itself stays as it is |
| `port/game/rom_fill.cpp` | Fills the game's data in from the player's own cartridge file at start. The shared build contains none of it |

### The host: `port/game/app`

| Where | What it does |
|---|---|
| `core/app` | Command line, who is playing (`session`), frame pacing, scripted test runs |
| `core/game` | The guest instance and stepping it |
| `core/input` | Controllers to DS buttons, remapping, recording and replay |
| `core/session` | The game's clock, the pointer, the VS and co-op flow, the network link |
| `core/scene` | Turns the game's frame into what gets drawn: rounded models, grass, fences, 2D tiles, in-between frames |
| `core/audio` | Mixing, room acoustics, ambience |
| `core/pack` | Texture and voice packs, add-ons |
| `core/settings`, `core/ui`, `core/layout` | The settings table, the menus and their translations, where the screens go |
| `renderer/renderer.h` | The interface test runs draw through |
| `renderer/metal` | The Metal renderer. `GameRenderer` is one class in several files, one per stage of a picture |
| `renderer/shaders` | The shaders, in [Slang](https://shader-slang.org), so other graphics APIs can use them |
| `platform/platform.h` | Everything the core asks of the operating system |
| `platform/apple` | The Mac's answers, and the application itself |

### The rules between them

- `core/` is standard C++17. It names no operating system, no graphics API and no Objective-C. What it needs from
  the machine, it asks for through `platform/platform.h`.
- `renderer/` may use `core/`. `core/` uses only `renderer/shader_types.h`: the plain structs the C++ and the shaders share.
- `platform/` implements `platform.h` and owns the window.
- The host never reaches into the game's internals. It calls exported functions (`core/game/game_calls.h`) and
  reads the frame hand-over struct (`HiresPresent` in `core/scene/hires.h`).

## One frame

1. The display refreshes. `session::Clock` polls the controllers and works out how many DS steps are due.
2. `game_step` runs the game for each one, inside the sandbox.
3. `game_present_hires` (`port/game/rt/present.cpp`) hands over the frame: the triangles in high precision, the 2D
   layers' tiles, the lights, the camera and where the players stand.
4. The upload (`renderer/metal/upload.mm`) resolves textures against the pack, works out the widescreen view and
   blends an in-between frame when the display is faster than the game. The 2D layers are built beside it on
   another core (`scene::Tiles2D`).
5. `scene::FrameScene` builds the scene from those triangles, as plain data: vertices, draw batches, rounded models,
   grass, fences, effects and the ray tracer's lists.
6. The 3D pass draws it (`pass3d.mm`, `world_fx.mm`), then post-processing runs (`post/`): shadows, reflections,
   bloom, upscaling.
7. `compose.mm`, `ui.mm` and `split.mm` put the 3D, the 2D layers, the HUD and any split screen into the window.

Each long stage is one function that lists its steps, with the steps in files beside it and a header that says which
is where:

| Stage | The list | What the steps share |
|---|---|---|
| The upload | `uploadHires` in `renderer/metal/upload.mm` | `FrameUpload` in `frame_upload.h` |
| The 2D layers | `Tiles2D::build` in `core/scene/tiles2d.cpp` | `TileFrame` and `ScreenTiles` in `tiles2d_build.h` |
| The scene | `FrameScene::build` in `core/scene/build.cpp` | `scene_build.h` |
| The 3D pass | `render3D` in `renderer/metal/pass3d.mm` | `Pass3` in `pass3d.h` |

Sound runs beside this on its own thread: the game's voices are mixed in `core/audio`, placed in the room, and
handed to the platform's output.

Split screen steps the game once and draws it once per player, each with their own camera.

## State in the runtime

The files in `port/game/rt/` share a lot of game state, so each piece has one owner:

- A variable lives in the file that writes it.
- Other files see it through a read-only reference in the owner's header (`rt/<area>.h`, or `rt/runtime.h` for the
  core), so a stray write doesn't compile.
- The few variables with more than one writer have a named writable reference. `port/tests/rt_writers.py` lists who
  may use each one, and fails if anyone else does.

## Known rough edges

- `GameRenderer` is one large class. Its methods are split by stage, but they share its state; giving each stage its
  own object is the next step.
- `vs_pictures.mm` draws the VS and minigame pictures with CoreGraphics, so a second renderer would need its own.
- Debug switches (`SM64DS_*` environment variables) are read where they're used, not in one place.

## Where to read more

- [TESTING.md](TESTING.md): how changes are checked, and the debug switches
- [ADDING_A_PLATFORM.md](ADDING_A_PLATFORM.md): what a new system has to provide
- [FX2D.md](FX2D.md): the effects on the DS's 2D layers
- [TEXTURE_PACKS.md](TEXTURE_PACKS.md): the texture pack format, for making a pack
- [The shaders' README](../game/app/renderer/shaders/README.md)
- [mmio-inventory.md](mmio-inventory.md): the hardware registers the game uses, by area
