# The shaders in Slang

Every shader is written in [Slang](https://shader-slang.org), so it can be compiled for Metal and for Vulkan. Two are
in Metal instead (`../metal/shaders/`): the ray tracers (`post_rt.metal`), which are slower through Slang, and the
rounded models' kernel (`pn_patch.metal`), which doesn't come out bit-identical through it.

## Layout

- One `.slang` file per entry point, named after the entry point (e.g. `sun_kernel.slang`).
- Its resources are globals with Metal's slots: `register(tN)` for a texture, `uN` for a texture it writes, `bN` for
  a buffer, `sN` for a sampler.
- Helpers live in `lib/` modules with no resources (`import post_common;`). A module does not re-export what it
  imports: a file that uses a sampler imports `samplers` itself.
- A helper that needs a struct from `shader_types.h` cannot be a module (the struct would be a second, different type
  there): it is a plain file the entry files `#include` after `shader_types.h` (`lib/shadow_common.slang`,
  `lib/grass_common.slang`).
- `lib/scene_common.slang`: the 3D layer's vertex output (`V3Out`), its G-buffer output (`F3`: colour, position,
  normal at targets 0-2) and the clouds' shadows (`cloud_shade`). `lib/weather_common.slang`: the particles' `FxOut`
  and their hashes. `lib/tri_shade.slang` (#included): the 3D layer's whole shading, `tri_shade()`, its resources and
  helpers, for `tri_fs`, `tri_water_fs` and `tri_eq_fs`.
- The varyings between a vertex and a fragment file are matched by their semantics (`EYE`, `QUAD`... become
  `[[user(EYE)]]`), so both files take the struct from the same lib file. An integer varying is `nointerpolation`.
- Reason: Slang writes every global of a file into every entry point's signature, so the slots would clash if one
  file held several entry points.

## Slots: one trap

Slang keeps `register(tN)` and `bN` as Metal's `texture(N)` / `buffer(N)`, and `tN`/`uN` on a structured buffer as
`buffer(N)`. A write texture (`WTexture2D`) does **not** keep its `uN`: it gets the first texture slot no read texture
takes. Every write texture so far sits at that slot anyway (a comment says so where it is declared);
`slang_slots.py` catches one that does not, and then the host's slot or the order of the reads has to change.

## Depth textures

A depth texture is declared as `Texture2D<float>` / `Texture2DArray<float>` (Metal: `texture2d<float>`, read as its
r). `SampleCmp` on a `Texture2DArray<float>` with `s_cmp` is Metal's `depth2d_array::sample_compare` (Slang casts
the texture), and `Gather` is `gather(..., component(0))`: the same values as the Metal `depth2d` versions. Use
`SampleCmp` (Metal's implicit level, as the Metal had), not `SampleCmpLevelZero` (which adds `level(0)`).

## Samplers

Metal's inline `constexpr sampler` does not exist in Slang. Use the six in `lib/samplers.slang`, at slots 10-15.
The renderer binds them with `sm64ds_bind_samplers` (`../metal/samplers.h`) on every encoder that runs a Slang shader.

## The build (CMakeLists.txt)

- `SM64DS_SLANG_SCENE` / `SM64DS_SLANG_POST` list the entry points.
- `slang.cmake` runs `slangc` (pinned 2026.22.1, from `build/tools/slang-2026.22.1`).
  - It uses `-target metal -matrix-layout-row-major`.
  - It wraps each file's helpers in a namespace of its own, since the helper names repeat from file to file.
- `xcrun metal` turns the result into `.air`, which is linked into `shaders_{scene,post,post1}.metallib` with the
  joined Metal.
- The generated Metal is kept in `build/game/app/gen/slang/<entry>.metal`, with `#line` back to the `.slang` file.

## Translating from Metal

The one rule that is easy to get wrong: Metal's `M * v` is `mul(v, M)` here.

| Metal | Slang | Note |
|---|---|---|
| `constant T &p [[buffer(n)]]` | `ConstantBuffer<T> p : register(bn)` (global) | |
| `device T *b [[buffer(n)]]` | `RWStructuredBuffer<T> : register(un)`; read-only: `StructuredBuffer<T> : register(tn)` | |
| `texture2d<float, access::read> t [[texture(n)]]` + `t.read(p)` | `Texture2D t : register(tn)` + `t.Load(int3(p, 0))` | |
| `access::write` + `t.write(v, p)` | `WTexture2D : register(un)` + `t.Store(p, v)` | not RWTexture: that adds memory fences |
| `t.sample(s, uv)` / `level(n)` | `t.Sample(s, uv)` / `t.SampleLevel(s, uv, n)` | |
| `depth2d_array` `sample_compare` / `gather` | `Texture2DArray<float>.SampleCmp(SamplerComparisonState, ...)` / `.Gather` | checked; not `SampleCmpLevelZero` |
| `texture2d<ushort>` | `Texture2D<uint16_t4>`, read as `uint4(t.Load(...))` | 32-bit reads were slower |
| a helper called from many places | `[ForceInline]` on it | left a call, the composite was 5-9% slower; but a small helper whose parts then came in another order (`hash3`) stays a plain function |
| a `c ? a : b` inside arithmetic | `select(c, a, b)`, or the plain `?:` | Slang makes `?:` an if/else; the sum round it may then be regrouped differently. either may be the one that matches: try both |
| a small loop with constant bounds | `[ForceUnroll]` | Slang unrolls it; left to the Metal compiler, a hair off. Not a loop adding up a sum: unrolled, it was summed in another order |
| `const device T &p` (a struct in a buffer) | `StructuredBuffer<T>` | read through `packed_float4` (4-byte aligned): loads in pieces, the arithmetic after them can be regrouped |
| `get_width()` | `GetDimensions` | |
| `fract`, `mix`, `as_type<uint>`, `dfdx` | `frac`, `lerp`, `asuint`/`asfloat`, `ddx` | |
| `thread T &x` | `inout T x` | |
| `[[flat]]` | `nointerpolation` | |
| `discard_fragment()` | `discard` | |
| `float4 there [[color(1)]]` (fragment input) | `[[vk::input_attachment_index(1)]] SubpassInput<float4>` + `SubpassLoad()` | checked: Metal `[[color(1)]]` input |
| `[[depth(any)]]`, `[[render_target_array_index]]` | `SV_Depth`, `SV_RenderTargetArrayIndex` | checked |
| **matrices** `M * v` | **`mul(v, M)`**, compiled with `-matrix-layout-row-major` | checked: that produces `v * M` in Metal with the same memory, so `M[i]` stays the same column. The one rule to apply by hand, at the ~15 matrix products. |
| `atomic_fetch_min_explicit` | `InterlockedMin` | |

Fast-math lets the Metal compiler regroup sums, and how it regroups them follows the order the values were worked
out in. Slang's Metal can change that order in these ways; any of them leaves a few pixels a hair apart. Match the
Metal's shape:

- A `c ? a : b` becomes an if/else. In smap_kernel's grass offset `select(c, a, b)` (Metal's `select`) matched the
  Metal; in fx_vs's last line the plain `?:` matched and `select` did not; in tri_shade's grass fuzz `select` again.
  Try both.
- A `[ForceInline]` helper is inlined by Slang, which then computes its parts where they are used, in another order
  (`hash3`'s three hashes; `cloud_shade` under Rainbow Ride's tint, inlined as a one-pass loop). Left a plain
  function, the Metal compiler inlines it as it did the Metal's (`lib/weather_common.slang`, `lib/scene_common.slang`).
- A small loop with constant bounds (fx_fs's 3x3 crack search): `[ForceUnroll]`, so Slang unrolls it itself. Left to
  the Metal compiler, Slang's loop came out a hair off; `[unroll]` alone did not help. (Not always: a loop that adds
  up a sum, unrolled by Slang, was summed in another order -- pn_patch_kernel.)
- A struct read from a buffer (`StructuredBuffer`) comes through `packed_float4` (4-byte aligned) where the Metal read
  `float4`: the loads come in pieces and what is computed from them can be regrouped. And Slang's own control flow
  (if/else for every `&&`, loops as `for(;;)`, values hoisted into both arms of a branch) can make the compiler pair
  a sum's terms another way: the rounded models' kernel, whose texture coordinates stayed a bit off whichever way it
  was written, so it stays Metal (`../metal/shaders/pn_patch.metal`).

Find which with `port/tests/fx_ab.mm` / `kernel_ab.mm` and hybrid libraries: the old Metal with one entry point
renamed, linked with the new one's `.air` (give the old varyings the new `[[user(...)]]` names first); or the other
way round, the original function pasted into Slang's generated Metal, then half of it at a time. `xcrun metal -S
-emit-llvm` on both shows the grouping itself (which terms each `fadd`/`fsub` pairs).

## Speed: two things that cost

- A helper called from many places (quad_fs's `ui_tile`, ~20 calls) was left a call by the Metal compiler when
  Slang wrote it: the composite was 5-9% slower. `[ForceInline]` on it (Slang inlines it itself): as fast as the
  Metal, or faster. Mark such helpers when a step's speed check shows a pass slower. Also a helper called once
  that reads resources (tri_shade's `footprint`, `wet_print`, `key_light`: Slang hands them a pointer to the
  resources, and the compiler then kept them calls): BoB's scenery pass 4% slower until they were marked.
  `xcrun metal -S -emit-llvm` on the generated file and on the old Metal lists the calls each leaves.
- A 16-bit integer texture (Metal's `texture2d<ushort>`) is `Texture2D<uint16_t4>`, read through a `uint4(...)`
  (`ld()` in quad_fs): as `Texture2D<uint4>` the reads were 32-bit and slower.

## Checks for each change

- `port/tests/golden.sh check`: byte-identical.
- `port/tests/slang_slots.py <the original .metal> -- <entries>`: the slots match.
- `port/tests/perf_repeat.py OLD NEW name=300`: the speed in game.
- `port/tests/kernel_ab.mm`, for passes the golden routes never reach (under water, lava, minigames): one kernel, old
  library vs new, same inputs, every branch on; the outputs bit for bit, and the GPU time.
- `port/tests/fx_ab.mm`, the same for draws: every weather kind, the ammo card, the silhouette, the grass, flowers,
  flutters and butterflies, old library vs new, every target bit for bit.
- `port/tests/tri_ab.mm`, the same for the 3D layer: tri_fs / tri_water_fs / tri_eq_fs with every material and
  branch (snow, sand and wet prints, glints, lava glow, wakes, caustics, lamps, storms, clouds and Rainbow Ride's tint,
  fuzz, rustle, per-texel materials, fog, cel, rim, W-buffer, the debug views) and pn_patch_kernel; it names the
  target that differs, `TRI_AB_DUMP` writes the kernel's output and `TRI_AB_DROP` leaves one setting off.
- Look at a picture.
