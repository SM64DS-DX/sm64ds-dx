# The Metal shaders

The shaders written in Metal rather than Slang (`../../shaders/`), and why:

- `post_rt.metal`: the ray-traced shadows, occlusion and reflections and their denoise (the post library). Ray tracing
  through Slang was 1.45-1.7x slower, so it stays Metal. It is compiled twice: `post` with
  `SM64DS_SEAM_RAYS` 1 and `post1` with 0, loaded only with `SM64DS_NO_SEAM_RAYS` (comparisons); a macro, not a
  function constant, because a function constant compiles the ray tracers differently (the pictures were not
  identical).
- `pn_patch.metal`: `pn_patch_kernel`, the rounded models' pieces (the scene library). Written in Slang it came out
  a hair off in the texture coordinates and no way of writing it put that back, so it stays
  Metal.

The build (`../../../CMakeLists.txt`, `SM64DS_METAL_SCENE` / `SM64DS_METAL_POST`) compiles each with `xcrun metal`
(`-std=metal3.2`, macOS 15 and later) and links it with that library's Slang `.air` files into
`build/game/app/gen/shaders_{scene,post,post1}.metallib`. The link puts those in the binary (`__TEXT,__sh_scene` /
`__sh_post` / `__sh_post1`) and `../shader_lib.mm` loads them: nothing is compiled when the app starts. A shader error
stops the build (`ninja`), with the compiler's message.

The structs the C++ fills (V3, PnPatch, PnParams, RTParams, ...) are in `../../shader_types.h`, once for both sides;
each file has `#include "../../shader_types.h"`.
