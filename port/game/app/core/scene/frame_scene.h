// The scene build's state and this frame's scene: what uploadHires builds (the 3D pass's vertices and batches, the ray
// tracer's triangles, the grass, fences, footprints, lights and the effects' cells) and what it keeps between pictures
// (the textures' looks by key, the stage's caves, water and trails). The renderer reads it to upload and draw. Portable
// C++.
#pragma once

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include "core/audio/audio.h"
#include "core/scene/batch.h"
#include "core/scene/fences.h"
#include "core/scene/grass.h"
#include "core/scene/guest_snap.h"
#include "core/scene/interp.h"
#include "platform/platform.h"
#include "core/scene/hires.h"
#include "core/scene/prints.h"
#include "core/scene/world.h"
#include "renderer/shader_types.h"

namespace scene {

constexpr int NS = 20;   // settling into snow and sand: the subjects (0..3 the players, 4..19 the nearest other actors)

// The trees: one flat picture each, foliage over a trunk. They bend from the base; where
// rustle is set their foliage (the picture above canopy_end, a fraction of its height)
// rustles; the round ones drop the odd leaf, of colour leaf (leaf[0] < 0: none).
struct TreeLook { float canopy_end; bool rustle; float leaf[3]; };

// the occluder fade off: a fixed camera for renders (SM64DS_CAM), or SM64DS_NO_FADE (comparisons)
inline bool g_cam_override_on() {
    static const bool on = std::getenv("SM64DS_CAM") != nullptr || std::getenv("SM64DS_NO_FADE") != nullptr;
    return on;
}
// SM64DS_BUILD_TIMES=frame: from that frame on kept in memory, their medians printed as the program ends -- the traces' own
// printing, slow on Windows, is not in them
bool build_times();   // (build_debug.cpp)
void keep_build_time(unsigned f, const char *part, double ms);
struct StepTimes {   // the steps of one part, each since the last
    const unsigned f;
    double t = build_times() ? plat::now() : 0;
    explicit StepTimes(unsigned frame) : f(frame) {}
    void mark(const char *name) {
        if (!build_times()) return;
        const double was = t;
        t = plat::now();
        keep_build_time(f, name, (t - was) * 1e3);
    }
};
// the whole build's CPU time, by part (SM64DS_CPU_TRACE: printed as it goes out of scope)
struct UpTimer { double t0 = plat::now(); unsigned f = 0; double m[40]; const char *n[40]; int k = 0;
        void mark(const char *w) { if (k < 40) { m[k] = plat::now(); n[k++] = w; } }
        ~UpTimer() {
        static const bool on = std::getenv("SM64DS_CPU_TRACE") != nullptr;
        if (build_times()) {
            const double end = plat::now();
            keep_build_time(f, "all", (end - t0) * 1e3);
            for (int i = 0; i < k; ++i) keep_build_time(f, n[i], (m[i] - (i ? m[i - 1] : t0)) * 1e3);
            keep_build_time(f, "rest", (end - (k ? m[k - 1] : t0)) * 1e3);
        }
        if (!on) return;
        std::fprintf(stderr, "upload %u: %.2f ms in all:", f, (plat::now() - t0) * 1e3);
        double p = t0;
        for (int i = 0; i < k; ++i) { std::fprintf(stderr, " %s %.2f", n[i], (m[i] - p) * 1e3); p = m[i]; }
        std::fprintf(stderr, " rest %.2f\n", (plat::now() - p) * 1e3); } };

struct FrameScene;
// what the build reads of the renderer and of the frame's earlier steps (textures, in-betweens, weld)
struct BuildIn {
    const HiresPresent *hp;             // the frame as the game presented it
    const HiresPresent *shown;          // ... as drawn (an in-between's pose: the renderer's _hp)
    const float *fx_view;               // [12] the view the effects place the world by
    const GuestSnap &gsnap;             // the frame's arrays (a part's renderer: kept for its build)
    const Interp &interp;               // the in-betweens' state (the near-cut triangles' blend)
    UpTimer &up_timer;
    const HiresTri *t;                  // the triangles as they will be drawn (welded, blended)
    uint32_t tri_count;
    const HiresTex *tx;                 // the frame's textures
    const std::vector<uint64_t> &keys;  // each texture's drawn key
    const std::vector<float> &tsize;    // ... its size (w, h)
    const std::vector<int> &material;   // ... its material class
    float xscale, yscale;               // the view's narrowing (widescreen, a tall view)
    bool native_steps;                  // native 60/120: this refresh one of the DS step's sub-steps
    int native_sub, native_n;
    int sliver_k;                       // (SM64DS_SLIVER_TRACE)
    bool exact_mixed_any;
    bool lead;                          // player 1's renderer (the globals are its)
    bool wide;                          // the 3D screen is 16:9
    const bool *wide2d;                 // [2] a screen is 16:9 with its backgrounds carried on
    float yscale_view;                  // the renderer's _yscale
    bool materials_on;
    int split_index;                    // which picture's renderer
    bool have_post;                     // post-processing is set up
    bool post_raytracing;               // ... and ray traces
    bool gpu_patches;                   // the rounded models' pieces are made on the GPU (pn_patch_kernel)
    int weather_stage;                  // the stage whose weather this is (SM64DS_FORCE_STAGE)
    bool mg_glow;                       // the Bounce games' chosen Mario glows
    const uint32_t *const *host_px = nullptr;   // the textures' ARGB texels when not the game's (mg3d's figures), else read from tx[i].rgba
    bool menu_glow = false;             // the file select or the star select, Display -> Menu star glow on: its gold stars' haze
    const uint32_t *hide_alpha = nullptr;   // game_cam_hidden_alpha taken on the game's thread (a build beside others), else asked here
    float yshift = 0;                   // the view's clip y slid (clip_y: the wide halves above and below), else 0
};

struct FrameScene {
    void build(const BuildIn &in);
    void grow_hedges(const BuildIn &in, const HiresTri *t, const std::vector<uint32_t> &list, const std::vector<uint64_t> &keys);

    std::vector<float> lava_cells;   // embers: (x, y, z, seed) per world cell of drawn lava
    size_t lava_pools{};               // the first of them, lava pools' (bubbles and spurts)
    std::vector<float> drift_cells;  // blown powder: (x, y, z, seed) per 56-unit cell of soft ground (snow, sand) near the camera
    std::vector<float> mist_cells;   // low mist: (x, y, z, seed) per 48-unit cell of floor near the camera (the cave stages)
    std::vector<float> drip_cells;   // drips: (x, ceiling y, z, seed) and (floor y, -, -, -) per 64-unit cell (the cave stages)
    std::vector<float> mote_cells;   // dust in the light shafts: (x, y, z, seed) about their sheets
    // a cave's ceilings and floors as seen (the game draws a ceiling only while it is in view):
    // remembered for the stage, by cell -> x, y, z
    std::unordered_map<uint64_t, std::array<float, 3>> cave_ceil, cave_floor;
    int cave_stage{};
    std::vector<float> roof;   // the storm's roofs: a header (x0, z0, cell, n) then n x n heights -- the highest solid surface over each cell round the camera (world)
    bool roof_over{};            // a roof over the camera (the rain heard muffled)
    bool storm_indoors{};   // Big Boo's Haunt: a ceiling over the camera (inside the mansion) -- no rain drawn
    bool fx_have_lava{};
    bool lava_glow_stage{};
    size_t fence_rt_count{}, fence_rt_paint{};   // debugging (SM64DS_RT_TRACE): fence vertices given to the ray tracer
    // settling into snow and sand: "subjects" -- 0..3 the players, 4..19 the nearest other actors (HiresPresent::chars)
    float soft_under[20]{};            // the snow or sand under each subject this frame: its height (-1e9 none)
    float soft_col[20][3]{};            // ... and its colour there (the texture's mean x the face's own lighting)
    struct SinkTpl { bool have; HiresTri tr; uint64_t key; float tw, th; int mat; float W[3][3]; } sink_tpl[20]{};   // ... and that face (the heaped snow's template)
    std::unordered_map<uint64_t, std::array<float, 3>> soft_mean;   // soft textures' mean colours, by key
    float sink_depth[20]{};            // how deep each subject's model is set into it (world units), last frame
    float subj_at[20][4]{};            // ... and where it stood then (view units), w its radius (0 none)
    uint32_t subj_id[20]{};            // ... and who it was
    uint32_t feet_id[20]{};            // whose soles feet's pairs are (the subjects' order changes frame to frame)
    std::vector<HiresTri> sunk;      // this frame's triangles with the settled players' models lowered
    float feet[40][5]{};                // each settled player's two soles (from the model's lowest points): x, z, angle, half length, half width            // lava was drawn last frame: this frame's open-lava grid is built
    float subj_now[20][5]{};           // this frame's subjects (upload): x, y, z, radius, their id
    std::vector<float> lava_glow;    // open lava (not under a platform) by 22-unit cell: x, z, lava y (its glow)
    std::vector<float> rt_verts;                // solid triangles for the ray tracer, eye space
    float draw_pl[4][4]{};      // the players' places where this picture draws them: part-way on an in-between, as their triangles are
    std::unordered_map<uint64_t, bool> tex_sieve;    // textures with more than a tenth of their texels see-through (left out of the ray tracer)
    struct SolidMask { uint32_t w, h; std::vector<uint8_t> on; };   // a sieve texture's solid texels (alpha >= half), native size
    std::unordered_map<uint64_t, SolidMask> tex_solid;   // ... for the ray tracer: its triangles over solid parts cast shadows
    std::vector<V3, NoZeroAlloc<V3>> verts;
    // the rounded models' triangles (emit_curved): their pieces made on the GPU into verts' slots (render3D);
    // SM64DS_PN_CPU: made here, as before
    std::vector<PnPatch> patches;
    std::unordered_map<uint64_t, float> obj_fade;   // (objects fading between the camera and the player: piece -> opacity now)
    std::vector<uint64_t> tri_fade_key;             // (this picture's triangles: each one's piece, 0 none)
    std::vector<float> win_tris;   // (Graphics -> Light shafts: the stained-glass windows' triangles, eye xyz x 3 + which window texture)
    std::vector<float> sil_tris;   // (the silhouette: this picture's player triangles, eye xyz + 1 a corner)
    std::vector<uint32_t> sil_pn;  // (and its rounded ones: each one's first slot of 27 in verts, made by pn_patch_kernel -- sil_pn_vs)
    std::vector<uint32_t> sil_src; // (sil_tris' triangles' indices in the frame's triangles)
    std::vector<uint8_t> sil_round;// (by triangle: 1 drawn rounded -- its flat copy leaves sil_tris after the passes)
    std::vector<float> sil_pieces; // (or, their pieces made here: added to sil_tris after the passes)
    float pn_xscale{}, pn_yscale{}, pn_proj[16]{};   // (the build's, for the kernel)
    std::vector<Batch> batches;
    std::vector<uint32_t> indices;   // the indexed batches' (Batch::ifirst)
    scene::Grass grass;   // the grass and meadow flowers (core/scene/grass)
    std::unordered_map<uint64_t, std::array<float, 3>> hedge_tex;   // hedges' mean colours, by drawn key
    std::unordered_set<uint64_t> soft_keys;                  // textures that take footprints, by drawn key
    std::unordered_set<uint64_t> seabed_keys;                // natural sand and rock (kelp's ground), by drawn key
    int grow_area = -1;                                      // the area grow_here is for
    bool grow_here = false;                                  // something can grow in it (a frame's texture could: build.cpp)
    std::unordered_set<uint64_t> matid_keys;
    std::unordered_set<uint64_t> player_keys;   // the players' own textures, by drawn key (materials_override "player")
    std::unordered_map<uint64_t, float> disc_cards;          // a camera-facing card (texture, rectangle): its picture's disc radius (0: not a disc)                 // material maps read as a material per texel, by drawn key
    std::unordered_set<uint64_t> leaf_keys;                  // foliage, by drawn key
    std::unordered_map<uint64_t, uint32_t> fade_edges;       // a picture fading from clear to solid across itself (a glow), by
                                                             // drawn key: which ways (1 across, 2 down) -- open_batch
    std::unordered_map<uint64_t, TreeLook> tree_keys;        // the trees, by drawn key
    struct TreePt { float x, y, z, up; float leaf[3]; };
    sound::AmbientScene amb_acc;   // the ambient bed's world, being gathered this frame (AmbientScene)
    std::vector<float> acoustic_acc;   // the solid surfaces near the camera, this frame (acoustics.h; every 6th)
    bool acoustic_on{};      // (ivars start at zero)
    uint32_t acoustic_n{};
    std::vector<TreePt> tree_pts;
    float moon_eye[4]{};                                       // the sky's moon this frame (Big Boo's Haunt's): its centre (eye space), w the corners summed
    float sun_eye[4]{};                                        // the sky's sun this frame: its centre (eye space), w the triangles summed
    // this frame's solid ground that is not grass (paving, cobbles, a plinth's top), in the
    // world: grass is not grown where one of these lies over it (growGrass)
    std::vector<std::array<float, 9>> cover;
    // each cover: a part-grass surface's (a path with a painted verge) texture key, UVs and
    // TEXIMAGE_PARAM, its map read where it lies over the grass (key 0: not part-grass)
    std::vector<CoverPart> cover_part;
    std::vector<uint64_t> cover_key;                          // each cover's texture (debugging: SM64DS_COVER_TRACE)
    std::map<uint64_t, int> cover_hits;                       // ... blades each texture covered this frame
    std::unordered_map<uint64_t, FenceShape> fence_by_key;
    std::unordered_map<uint64_t, float> thick_keys;          // wrought railings: their thickness, by drawn key   // the fences' posts and rails, by drawn key
    FenceOut fence_out[2];
    // the fences' vertices stay in fence_out[k].verts (no copy into verts): drawn, measured and uploaded as if they
    // followed verts -- fence_out[0]'s from fence_vat[0], fence_out[1]'s from fence_vat[1] (vert_count: all of them)
    uint32_t fence_vat[2] = {0, 0}, fence_vn[2] = {0, 0};
    size_t vert_count() const { return verts.size() + fence_vn[0] + fence_vn[1]; }
    // the frame's vertex q, in that order (the fences' after verts)
    V3 &vert_at(size_t q) { return q < verts.size() ? verts[q] : q < (size_t)fence_vat[1] ? fence_out[0].verts[q - fence_vat[0]] : fence_out[1].verts[q - fence_vat[1]]; }
    const V3 &vert_at(size_t q) const { return const_cast<FrameScene *>(this)->vert_at(q); }
    std::vector<FenceStrip> fence_job_strips;
    scene::Fences fences;   // the solid fences' builder (core/scene/fences)
    std::vector<uint64_t> rt_keys;                                 // debugging (SM64DS_RT_DUMP): the ray tracer's triangles' textures
    std::vector<uint32_t> rt_cols;                                 // each ray-traced triangle's colour (0xRRGGBB): its texture's mean times its vertex colour -- reflections show it where the picture cannot
    std::unordered_map<uint64_t, uint32_t> tex_avg;                // each texture's mean colour (0xRRGGBB, its opaque texels)
    float sky_sum[4]{};                                              // this frame's sky triangles' colours summed, w the count
    std::vector<HiresTri> cut_eye;                                 // this frame's near-cut triangles, whole, in the drawn pose's eye space
    std::vector<FenceStrip> fence_strips;                            // this frame's leaf-dropping trees' corners (world; up 0 foot .. 1 top)
    std::vector<std::array<float, 5>> water_boxes;           // this frame's water surfaces: min x, min z, max x, max z, y
    std::map<int, std::array<float, 5>> kelp_water;          // the stage's water surfaces as seen so far (by height): where the seabed is
    int kelp_stage{};                                          // (ivars start at 0: the stage the kelp water is for)
    std::vector<std::array<float, 8>> lights;                // this frame's lamps, flames, lava: eye xyz, radius, colour
    scene::Prints footprints;                                // the footprints left (core/scene/prints)
    bool outdoors{};                                           // sky drawn and the sun up: clouds' shadows
    std::unordered_map<int, std::array<float, 2>> area_roof;   // per stage and area: frames the player stood under a roof, frames counted
    bool indoor_area{};
    bool skip_blobs{};                                         // this frame: the traced shadows stand in for the DS's blobs (Shadows: Ray traced) -- the players' airborne patch
    bool lamp_lit{};                                           // this frame indoors (no sky here, or an area indoors): lit by its lamps, not a sun                                        // this frame's stage area is indoors (a roof over the player nearly always)
    std::unordered_set<int> sky_areas;                       // the areas a sky has been drawn in (sun shadows there only)
    std::vector<std::array<float, 5>> trail[4];
    std::unordered_map<uint32_t, std::vector<std::array<float, 5>>> mover_trail;   // moving actors' recent paths (by unique id)
    std::vector<Petal> petals;
    bool view_indoors_here{};     // this renderer's g_view_indoors (a part's own; player 1's is the global)
};

}  // namespace scene
