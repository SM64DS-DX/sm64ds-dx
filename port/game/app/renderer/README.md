# renderer/: drawing

- `renderer.h`: the interface test runs draw through (`gfx::Renderer`).
- `shader_types.h`: the structs the C++ and the shaders share, defined once.
- `shaders/`: the shaders, in Slang.
- `metal/`: the Metal renderer.

`GameRenderer` (`metal/game_renderer.h`) is one class in several files, one per stage of a picture:

| File | Stage |
|---|---|
| `pipelines.mm` | Set-up: pipelines, buffers, packs |
| `upload.mm`, `upload_*.mm` | The game's frame taken in: textures, the view, the triangles, the scene build |
| `pass3d.mm`, `pass3d_*.mm`, `world_fx.mm` | The 3D scene; grass, weather and effects |
| `post/` | Shadows, reflections, bloom and upscaling (`PostFX`) |
| `compose.mm`, `ui.mm`, `split.mm`, `coop_msg.mm` | The 2D layers, the HUD, split screen and co-op's messages |
| `figure.mm`, `mg3d.mm` | The minigames' 3D characters |
| `vs_pictures.mm`, `menu_texture.mm` | The VS boards and the menu as textures |
| `frame.mm`, `readback.mm`, `session_host.mm` | The window's picture and its pacing, test shots, and what the session asks of the window |

The two long stages are each a list of named steps: `uploadHires` in `upload.mm`, `render3D` in `pass3d.mm`. What the
steps hand to each other, and which file each is in, is at the top of `frame_upload.h` and `pass3d.h`.

The sources are listed in `SM64DS_RENDERER_SOURCES` in `../CMakeLists.txt`. How the parts fit together:
[ARCHITECTURE.md](../../../docs/ARCHITECTURE.md).
