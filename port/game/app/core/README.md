# core/: the host's portable code

C++17 and the standard library only: no Apple headers, no Objective-C, no Metal types. It reaches the operating system
through `platform/platform.h`. The one thing it uses from `renderer/` is `shader_types.h`, the plain structs shared with
the shaders.

| Folder | What it does |
|---|---|
| `app/` | The command line, who is playing, frame pacing, scripted test runs |
| `audio/` | Mixing, room acoustics, ambience |
| `game/` | The guest: the game's instance, stepping it, its files and environment |
| `input/` | Controllers to DS buttons, remapping, recording and replay |
| `layout/` | Where the DS's screens go in the window |
| `pack/` | Texture and voice packs, add-ons |
| `scene/` | The game's frame turned into what gets drawn |
| `session/` | The game's clock, the pointer, the VS and co-op flow, the network link |
| `settings/` | The settings table |
| `ui/` | The menu, the VS and co-op boards, translations |
| `util/` | JSON and SHA-256 |

The sources are listed in `SM64DS_CORE_SOURCES` in `../CMakeLists.txt`. How the parts fit together:
[ARCHITECTURE.md](../../../docs/ARCHITECTURE.md).
