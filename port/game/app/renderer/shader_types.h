// The structs the shaders and the C++ both read: one definition. The Slang files (renderer/shaders/) and the two Metal
// files (renderer/metal/shaders/) #include it, and so does the C++ that fills them.
//
// The shaders see float4 as 16 bytes on a 16-byte boundary (float2: 8 on 8); the C++ sees float4 as float[4] and
// float2 as float[2], with no padding (plain arrays: portable C++, no simd headers). So keep every float4 on a
// 16-byte boundary and every float2 on an 8-byte one, and each struct's size a multiple of 16, padding with scalars
// (pad0...). The sizes at the end are checked by both compilers: if a field needs padding the shaders add it, the
// C++ does not, the sizes differ and one of the two stops -- the build, either way (the shaders are compiled
// at build time; the Metal side's checks are in post_rt.metal, which includes this).
#ifndef SM64DS_SHADER_TYPES_H
#define SM64DS_SHADER_TYPES_H

#if defined(__SLANG__)
// Slang (renderer/shaders/*.slang): its own float4, float4x4 ... -- a struct here becomes a plain Metal
// struct in the generated shader, so the layout is Metal's, as below. (Matrices: compile with -matrix-layout-row-major.)
#elif defined(__METAL_VERSION__)
#include <metal_stdlib>
using namespace metal;
#else
#include <cstdint>
namespace shader_types {
typedef float float2[2];
typedef float float4[4];
typedef float float4x4[16];   // (row or column: as each side's code reads it)
typedef int int4[4];
typedef uint32_t uint;
#endif

// ---- the 2D: compose.metal's quad_vs / quad_fs ------------------------------------------------------------------
// tall.zw: the 3D's offset in the quad (the moving split line); world (q.tiles 512, the 2D effects' world_* look on the
// 3D, e.g. the pause blur): x how much of its blurred picture, y saturation, z exposure (stops); wipe (q.tiles 1024, the
// minigames' window wipe drawn smooth): x its type (0 star, 2 circle), y its size (wipeInterp / 4096), z the backdrop
// outside it (BGR555), w how far inside the DS's edge its smooth edge lies (DS pixels); edge (q.tiles 512 too): rgb a
// colour toward the 3D's edges, w how much of it at the corners (the hit flash); g2d (q.tiles 4096, 2D matches the 3D): the level grade
// (lib/grade_common.slang's g0-g2); m2d (q.tiles 8192, its bloom: c2glow): x the 3D bloom's strength; y
// (q.tiles 32) the margins' columns a side (WideMargins::m)
// q.tiles 131072: a picture that comes premultiplied, what only adds light too (a minigame's gap: mg_gap.mm)
struct QuadParams { float4 rect; float4 color; float2 viewport; int textured; int tiles; float4 fx; float4 opt; float4 tall; float4 world; float4 wipe; float4 edge; float4 box; float4 boxsh; float4 boxfx; float4 glow; float4 frost; float4 g2d[3]; float4 m2d; };
// ---- the 2D composed layer by layer: c2d_vs / c2d_base_fs / c2d_layer_fs / c2d_sky_fs, read by quad_fs ---------------
// box: the screen's quad (x, y, w, h, the window's pixels); org: xy the window pixel of the picture's corner, z its pixels
// per window pixel's 1/n (n x n a window pixel, drawn small), w n; opt: x the 2D's share of the quad's width (0.75 a 16:9
// 3D screen), y of its height (a tall view), z the 2D filter (3 Smooth), w the layer
// maps' column of the screen's x 0 (its margins' columns a side); flags: 1 the margins' layers drawn, 2 the corner
// map (no backdrop), 4 the HUD's counters drawn out (zone bit 0), 8 a picture layer's smooth sky (c2d_sky_fs),
// 32 over another picture, that a blend is with (a minigame's gap); slot, prio:
// the layer a pass draws (slot 8: the whole-sprite replacements); side: the picture it draws in (0 beneath the 3D, 1 over)
// fig: a minigame figure's picture (renderer/metal/figure.mm) in the layer maps' points -- x, y its corner, z, w its size
// (the layer art of source 3, x 0x7FF: tiles2d's kFigureCell)
// clip: Wanted!'s round window (HiresPresent::iris: its two curtains) on the screen of engine A -- x, y each one's middle's
// x (DS px), z their y, w the radius (0 none): the BG layers cut smooth round them (c2d_layer_fs), inside the DS's steps
// sling: the slingshots' stretched band (HiresPresent::sling) on the screen of engine B, its BG2 -- x, y the left and right
// strands' lower ends' x, z their y (DS px), w 1 (0 none): drawn as two smooth strands (c2d_layer_fs), not the DS's steps
struct C2DParams { float4 box; float4 org; float4 opt; float4 size; uint slot, prio, side, flags; float4 fig; float4 clip; float4 sling; };
// The minigame cursor's halo from the thing's hi-res art (compose.mm haloPick): c2d_pick_fs draws its coverage over the
// halo's box -- r.xy the box's corner in the layer maps (DS pixels, x from the maps' column 0), r.z DS pixels a texel;
// the halo kernels (halo_seed / halo_jfa / halo_shade_kernel): step the jump's length, band / edge / glow the halo's
// white band, dark edge and glow in texels out from the thing's outline (ui.mm's look, vs_pictures.mm mg_outline_texture)
struct PickParams { float4 r; };
struct HaloParams { float band, edge, glow, grow; int step, pad0, pad1, pad2; };
// ---- the 2D effects (core/scene/fx2d.h; c2d_base_fx_fs / c2d_layer_fx_fs, quad_fs's halo) -----------------------------
// A group: one effect entry's look. grade: rgb a tint (multiplied, linear), w exposure (stops); emit: rgb what it adds to
// the shared emissive buffer, as a multiple of its own linear colour (0: none -- the bloom's intensity, tinted); sat the
// saturation (1 as it is); flags: 1 grades, 2 override (broader groups' looks left out here), 4 keep (sharp: the scene's
// look left out, the bloom's halo kept off it); shade: the drop shadow it casts (its opacity, 0 none)
struct Fx2DGroup { float4 grade; float4 emit; float sat; uint flags; float shade; uint pad1; };
// A screen's effects this frame: g[0] none; layer[0..8] the group of each layer slot as a whole (0-3 BG0-3, 4-8 the
// sprites), layer[9] the DS's own picture (the base pass: where no layer has art), layer[10] the scene's; flags: 1 a
// local mask (lfx: each pixel's group in each slot), 2 the emissive buffer and the keep mask are drawn
struct Fx2DParams { Fx2DGroup g[16]; uint layer[12]; uint flags, pad0, pad1, pad2; };
// ---- a minigame figure in real-time 3D: figure_vs / figure_fs (renderer/metal/figure.mm; core/scene/mg_figures) -----
// a vertex: pos x, y the screen's DS pixels, z its depth (0-1, nearer smaller); nrm the view's normal; uv the texture's
// (fractions); col the vertex colour. FigParams: box the picture's DS pixels (x0, y0, w, h); light x ambient, y
// specular; wrap the material's (1 repeat s, 2 repeat t, 4 mirror s, 8 mirror t); tex 1 textured
struct FigV { float4 pos; float4 nrm; float4 uv; float4 col; };
struct FigParams { float4 box; float4 light; uint wrap, tex, pad0, pad1; };

// ---- the 3D layer: tri_vs / tri_fs (renderer/shaders), pn_patch.metal -------------------------------------------
// one vertex (tri_vs): uv the texture's; pad the barycentrics (tri_vs's bary: a rounded triangle's piece) or a
// tree's rustle phase; dif, amb, emi the material (w: light mask, fog flag, -)
struct V3 { float4 clip; float2 uv; float2 pad; float4 color; float4 eye; float4 normal; float4 dif; float4 amb; float4 emi; };
// A rounded model's triangle (emit_curved, made into its 9 pieces by pn_patch_kernel): its corners, the
// cubic's control points (B: 01 10 12 21 20 02), the edges' order (swap bit e: edge e's points from its far end --
// edges 01 02 12 -- so the triangle beside it, which has the same edge, works out the same points) and straight
// edges, its culling (polyattr's 0xC0, flip: the screen's winding against the DS's)
struct PnPatch { V3 c[3]; float4 P[3]; float4 B[6]; float4 C[3]; uint slot, swap, straight, pa; float flip, wlo; uint smooth, pad1; };
// (C: the centre point, one for each side -- C[k] the side across from corner k -- blended by the corners' weights
// (v w, w u, u v: on a side only its own counts), so each side's patches meet with one tangent plane: build.cpp)
// (smooth: per edge (bits as swap's), a smooth edge -- shared, one normal group at both ends: its points' texture from
//  the edge's own two corners, the same on both sides)
struct PnParams { float proj[16]; float xscale, yscale, n1, f1; uint count, far_on, pad0, pad1; };
// each batch's (tri_fs)
struct B3 { float2 texsize; int textured; int mode; int translucent; int material; float time; int pad; int cutout; int matmap; float rough; int water;
            float4 wpar; float4 wshallow; float4 wdeep;   // water: scale, speed, direction (rad), strength; colours, clarity in shallow.w
            int prints; int fuzz; float fuzz_range; int rustle;    // takes footprints (sand, snow); fuzz: 1 grass, 2 hedge, 3 part-grass; rustle: a tree's foliage, to this % of the picture down
            int matid; int wrap; int pad3, pad4; };                    // matid: the material map's alpha is a material per texel (MatId)
// Per frame: the DS's four lights (eye space), its fog, and the options.
struct Frame3 {
    float4 light_dir[4];
    float4 light_col[4];
    float4 fog_color;          // rgb, alpha
    float fog_offset, fog_step;
    int fog_on, fog_alpha_only;
    float fog_table[32];
    int per_pixel, cel, wbuffer, mat_debug;   // mat_debug: SM64DS_MAT_DEBUG (material maps)
    float4 sun;                               // toward the sun, eye space (from the world's: the port's own surface shading)
    float4 player;                            // player one, eye space (w 1: fade what stands between it and the camera)
    float4 up;                                // the world's up, eye space
    float4 rim;                               // rim lighting on lit models (characters): its colour, w its strength (0 off)
};
// Footprints (sand, snow): where the players have walked, world xyz and the
// heading in w (radians); q: x seconds old, y side (-1 left, 1 right), z life
// left 0..1. world = (eye - t) . r0, r1, r2.
struct Prints { float4 r0, r1, r2, t; float4 p[96]; float4 q[96]; int n; float clouds, time, wet; float4 wake[16]; int4 wake_n;   // wake: where things move through water, w seconds ago
                float4 wbox[8]; float4 wlev[8];      // water volumes: world min x, min z, max x, max z; surface y (x); counts in wake_n.y
                float4 lpos[24]; float4 lcol[24];     // lights (lamps, flames, lava): eye xyz, radius; colour, -; count in wake_n.z
                float4 storm;                         // x: a lightning flash's light now (0..1)
                float4 lava_o; float4 lava_g[576];    // open lava's height on a 48x48 grid of 22-unit cells about the camera
                float4 sink[20]; float4 sink_col;     // subjects settled into snow or sand: feet (x, y, z), w how far;
                                                      // the snow's or sand's colour, w 1 when any
                float4 foot[40]; float4 foot_e[40]; };  // their soles (2 a subject): centre x, z, angle, depth; half length, half width
                                                      // (origin cell x, z; w 1 when any): 4 cells a float4, -1e9 none

// ---- weather, embers, motes: weather_fx.metal's fx_vs ----------------------------------------------------------
struct FxP {
    float4x4 proj;            // eye -> clip (the DS's, as rows)
    float4 r0, r1, r2, t;
    float4 cam;               // the camera in the world; w the time (s)
    float4 color;             // rgb (embers pass 1), alpha
    float box, size, xscale, speed;
    int kind, pad0, pad1, pad2;   // 1 snow, 2 sand, 3 embers, 4 dust motes, 5 pollen, 6 sparkles
};

// ---- grass, flowers, butterflies, leaves: grass_flutter.metal ----------------------------------------------------
struct GrassP {
    float4x4 proj;
    float4 r0, r1, r2, t;     // world -> eye: x r0 + y r1 + z r2 + t
    float4 cam;               // w: time (s)
    float4 trail[64];
    float xscale; int trail_n; float wind; float clouds;
    float range; float near; float frost; float moving;   // near: blades closer than this to the camera shrink (cutscenes); frost: 1 on the snowy stages;
                                                          // moving: added to pos.w (0.25 under MetalFX temporal: it sways by itself, keep less history)
    float edge_fade, gpad0, gpad1, gpad2;                 // edge_fade 1: grass on ground edge-on to the camera shrinks away (grass_vs)
};
struct Blade { float4 pos_seed; float4 nrm_h; uint col; uint flags; float2 pad; };
struct Flutter { float4 home_seed; float4 col; };   // home world xyz, seed; colour, kind (0 butterfly, 1 petal: w = birth time); a leaf: seed < 0, w its size (0..1)

// ---- the ray tracer: post_rt.metal --------------------------------------------------------------------------------
struct RTParams {
    float4x4 proj;        // eye -> clip (the DS's matrix, as rows)
    float4 light;         // toward the light (eye space), w: on
    float4 sky;           // where a reflection leaves the screen
    float2 size;
    float ao_radius, bias;
    uint flags;           // 1 shadows, 2 AO, 4 reflections, 16 lamps' shadows, 32 overhead (indoors), 128 AO in screen space
    uint frame;
    float shadow_strength, ao_strength;
    float xscale; uint ntri; uint nlamp; float pad2;   // ntri: the triangles (cols, verts); nlamp: lamps (indoors)
    float4 w0, w1, w2, wt;
    float4 air[4];        // the players' feet in the world (w 1: there): off the ground, a round patch straight under each
    float4 lamp[4];       // eye xyz, reach: each lamp's shadows (flags 16)   // eye -> world: world = (dot(w0, e - wt), dot(w1, ...), dot(w2, ...)); the scene is held in the world
    float4 drop[64];      // the "?" blocks, stars, coins, 1-ups, keys: each one's box in the world, min xyz (w 1) then max xyz (w 1: all but a block's, its shadow round) -- shadows straight down
    float4 player;        // player one, eye space (w 1: there)
    float4 qrefl;         // x 1: the rough surfaces' reflections traced a quarter as often (refl_kernel), y: from this roughness
                          // z: grass's sun shadow tested from this far toward the sun
    float4 jump;          // a player's shadow in a jump: x..y his height over the ground (view units) over which it turns
};
// The occlusion kept across frames (shade_kernel)
struct AOHist {
    float4x4 proj;
    float4 w0, w1, w2, wt;       // this frame: eye -> world
    float4 p0, p1, p2, pt;       // the last frame's: world -> eye (p0 W.x + p1 W.y + p2 W.z + pt)
    float2 size; float xscale; float valid;   // valid 0: no history (a cut, a new size, switched off)
    float clampw, maxframes, pad0, pad1;      // the clamp's margin; frames kept at most
    float shade_on, q1, q2, q3;               // shade_on 0: no traced shade term this frame (rt_kernel's always 1) -- no gather
                                              // q3 (ssao_resolve_kernel): no history -- the frames' worth this one's samples are
};

// ---- screen-space occlusion: post_ssao.metal ------------------------------------------------------------------------
struct SSAOParams {
    float4x4 proj;
    float2 size; float xscale; float radius;
    float strength; uint frame; uint n; float pad;      // pad: scenery's decal height left out (hmin)
    float cap, hmin_model, ramp; uint model_n;          // the radius's most on the screen (of its height); a model's hmin; the ramp above hmin;
                                                        // a model's samples (it keeps few frames: more each frame)
};

// ---- screen-space reflections: ssr_prep_kernel / ssr_q_kernel / ssr_kernel (Reflections: Screen space) ------------
struct SSRParams {
    float4x4 proj;
    float4 sky;      // rgb the sky's colour; w 1: a ray that leaves the screen rising shows it (outdoors)
    float4 w0, up, w2;   // eye -> world (directions: world = (dot(w0, v), dot(up, v), dot(w2, v))); up: a ray's rise
    float4 player;   // player one, eye space (w 1: there) -- the water's reflection kept off him, as the traced one
    float2 size; float xscale; float bias;   // size: the full picture (the march runs on ssr_prep_kernel's half-size depth)
    uint frame; uint steps; float qcut; float thick;   // steps: the march's most; qcut: glossy surfaces this rough and up a
                                                       // quarter as often (ssr_q_kernel; over 1: none); thick: testing
    uint show; int levels; float blur, first;   // show, debugging (SM64DS_SSR_SHOW): 1 what the reflections see, 2 how sure
                                               // (green: found); levels: the min-depth pyramid's (ssr_hiz_kernel);
                                               // blur: the roughness's blur, its width in the traced one's radii;
                                               // first 1: Ray traced's first look -- what it does not find left out (0),
                                               // its pixels listed for rtrefl_kernel to trace (at most cap)
    uint cap, pad3, pad4, pad5;
};

// ---- shadow maps: post_shadow_map.metal, post_lamps.metal ---------------------------------------------------------
struct SMParams {
    float4x4 lvp[3];          // world -> the sun's clip, each cascade (x, y -1..1, z 0..1); [2] straight down (things in the air)
    float4 w0, w1, w2, wt;    // eye -> world (as RTParams)
    float4 light;             // toward the sun, eye space; w on
    float4 reach;             // x: the near cascade's half width (world), y: the wide one's; z: the map's size (texels); w: the straight-down one's
    float strength, bias, down_on, pad1;   // down_on: the straight-down map has something in it
};
struct ISMParams {
    float4x4 ov;          // world -> the overhead maps (straight up: x, y -1..1, z = (Y - bottom) / range)
    float4 ovr;           // x: their half width (world), y: their size (texels), z: the depth range, w: bottom
    float4 lamp[4];       // world xyz, reach (0: none)
    float4 lp;            // x: the lamp maps' near (from the lamp), y: their size, z: lamps, w: the overhead on (1; 3: SM64DS_ISM_DEBUG's view)
};

// ---- under water: post_after.metal --------------------------------------------------------------------------------
// a: time, seconds since going under, pixels per DS pixel, shafts' strength; tint: water rgb, how far until half
// hazed (view units); absorb: per view unit rgb, w the shallows' brightening; surf: the surface's world y (view
// units), 1 if known, -, -; r0..t: eye -> world.
struct WaterP { float4 a, tint, absorb, surf, r0, r1, r2, t; };

// ---- MetalFX's motion and reactive masks: post_sun_tone.metal -----------------------------------------------------
struct TMParams {
    float4x4 proj;
    float4 w0, w1, w2, wt;       // this frame: eye -> world
    float4 p0, p1, p2, pt;       // the last frame's: eye -> world (its inverse: world -> eye)
    float2 size; float xscale; float reactive;
};

#if !defined(__METAL_VERSION__) && !defined(__SLANG__)
}  // namespace shader_types
using shader_types::QuadParams; using shader_types::C2DParams; using shader_types::PickParams; using shader_types::HaloParams; using shader_types::Fx2DGroup; using shader_types::Fx2DParams; using shader_types::FigV; using shader_types::FigParams; using shader_types::V3; using shader_types::PnPatch; using shader_types::PnParams;
using shader_types::B3; using shader_types::Frame3; using shader_types::Prints; using shader_types::FxP;
using shader_types::GrassP; using shader_types::Blade; using shader_types::Flutter; using shader_types::RTParams;
using shader_types::AOHist; using shader_types::SSAOParams; using shader_types::SSRParams; using shader_types::SMParams; using shader_types::ISMParams;
using shader_types::WaterP; using shader_types::TMParams;
#endif

#ifndef __SLANG__   // (Slang has no sizeof here: its structs are checked through the Metal it makes, by post_rt.metal)
// the sizes, checked by both compilers (see the top)
static_assert(sizeof(QuadParams) == 288, "QuadParams");
static_assert(sizeof(C2DParams) == 128, "C2DParams");
static_assert(sizeof(Fx2DGroup) == 48, "Fx2DGroup");
static_assert(sizeof(Fx2DParams) == 832, "Fx2DParams");
static_assert(sizeof(FigV) == 64, "FigV");
static_assert(sizeof(FigParams) == 48, "FigParams");
static_assert(sizeof(V3) == 128, "V3");
static_assert(sizeof(PnPatch) == 608, "PnPatch");
static_assert(sizeof(PnParams) == 96, "PnParams");
static_assert(sizeof(B3) == 128, "B3");
static_assert(sizeof(Frame3) == 368, "Frame3");
static_assert(sizeof(Prints) == 15312, "Prints");
static_assert(sizeof(FxP) == 192, "FxP");
static_assert(sizeof(GrassP) == 1216, "GrassP");
static_assert(sizeof(Blade) == 48, "Blade");
static_assert(sizeof(Flutter) == 32, "Flutter");
static_assert(sizeof(RTParams) == 1408, "RTParams");
static_assert(sizeof(AOHist) == 240, "AOHist");
static_assert(sizeof(SSAOParams) == 112, "SSAOParams");
static_assert(sizeof(SSRParams) == 208, "SSRParams");
static_assert(sizeof(SMParams) == 304, "SMParams");
static_assert(sizeof(ISMParams) == 160, "ISMParams");
static_assert(sizeof(WaterP) == 128, "WaterP");
static_assert(sizeof(TMParams) == 208, "TMParams");

#endif

#endif  // SM64DS_SHADER_TYPES_H
