// One picture's scene build: FrameScene::build's working state and its steps (build.cpp lists them in order).
//
// FrameScene keeps what outlives a picture (and what the renderer reads); SceneBuild is made for one build and gone after
// it: what the steps hand to one another. Each file has one subject:
//   build.cpp          the steps in order
//   build_setup.cpp    what the stage, players, shadows and ground are this frame
//   build_models.cpp   low-poly models rounded, the scenery's smooth normals, lava's swell
//   build_solids.cpp   the ray tracer's triangles, the fences' strips, the covers over the grass
//   build_tris.cpp     each triangle made into vertices and batches
//   build_ground.cpp   what each triangle means to the scene as it goes by: water, lava, lights, caves, sound
//   build_effects.cpp  grass, water, lights, lava, caves, rain and sound from what was found
//   build_debug.cpp    traces and test pictures
// (the hedges' leaves: FrameScene::grow_hedges, hedges.cpp)
#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "core/scene/fast_round.h"
#include "core/scene/flat_map.h"
#include "core/scene/frame_scene.h"

namespace scene {

// Big Boo's Haunt's moon (64x64, the size folded in as the texture keys have it)
inline constexpr uint64_t kMoonKey = 0x22fa51a9f6fd7c95ull ^ (64ull << 48) ^ (64ull << 56);

// a player's own triangle, drawn (its silhouette through walls)
inline bool sil_player(uint32_t pa) { return (pa >> 30) == 1 && ((pa >> 16) & 31) != 0 && ((pa >> 4) & 3) != 3; }

// a triangle's corner by its place, and an edge by its two corners' (the light shafts' outer edges)
inline uint64_t corner(const HiresTri &tr, int k) {
    uint64_t h = 1469598103934665603ull;
    for (float c : {tr.ex[k], tr.ey[k], tr.ez[k]}) h = (h ^ (uint64_t)iround(c * 64)) * 1099511628211ull;
    return h;
}
inline uint64_t edge_key(uint64_t a, uint64_t b) { return a < b ? a * 31 + b : b * 31 + a; }

// the rounded models' places (to 1/32 unit), their edges, and an edge's end from its corner a
inline uint64_t pn_key(float x, float y, float z) {
    return ((uint64_t)(uint32_t)(int32_t)iround(x * 32) * 0x9E3779B97F4A7C15ull) ^
           ((uint64_t)(uint32_t)(int32_t)iround(y * 32) * 0xC2B2AE3D27D4EB4Full) ^
           ((uint64_t)(uint32_t)(int32_t)iround(z * 32) * 0x165667B19E3779F9ull);
}
inline uint64_t pn_edge(uint64_t a, uint64_t b) { return std::min(a, b) * 0x9E3779B97F4A7C15ull ^ std::max(a, b); }
inline uint64_t pn_end(uint64_t a, uint64_t b) { return a * 0xC2B2AE3D27D4EB4Full ^ (b + 0x165667B19E3779F9ull) * 0x9E3779B97F4A7C15ull; }

// Normals that are not the surface's: every corner's lies in the triangle's own plane (within ~6 degrees) --
// lit only for its colour. Tick Tock Clock's mist below the clock: white curtains hanging down, every normal
// pointing up. The rounding bent each edge along them (an edge running down, the normal up: its control point
// a third of its length back up) and folded the curtains over: hard edges, the walls left bare. And per pixel,
// which side such a normal faces (tri_shade: its sign by the face's, from the pixel's derivatives) is a coin
// toss across the sheet: the rim light lit every other pixel past white, a grain over the whole mist.
// A real model's corners lean off its faces (Mario's least: 0.24 of the way to the face's normal).
// Such a triangle is drawn flat and lit as the DS lit it, per corner (its colour): no normal given (below)
inline bool normals_in_plane(const HiresTri &tr) {
    const float a[3] = {tr.ex[1] - tr.ex[0], tr.ey[1] - tr.ey[0], tr.ez[1] - tr.ez[0]};
    const float b[3] = {tr.ex[2] - tr.ex[0], tr.ey[2] - tr.ey[0], tr.ez[2] - tr.ez[0]};
    const float f[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    const float fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (fl <= 1e-9f) return false;   // (a sliver: no plane to judge by)
    for (int k = 0; k < 3; ++k) {
        const float nl = std::sqrt(tr.nx[k] * tr.nx[k] + tr.ny[k] * tr.ny[k] + tr.nz[k] * tr.nz[k]);
        if (nl < 0.1f || std::fabs(f[0] * tr.nx[k] + f[1] * tr.ny[k] + f[2] * tr.nz[k]) >= 0.1f * fl * nl) return false;
    }
    return true;
}

// scenery whose normals are smoothed: unlit, opaque, and with none of its own
inline bool sc_candidate(const HiresTri &tr) {
    const uint32_t pa = tr.polyattr;
    if ((pa & 0xF) || ((pa >> 4) & 3) == 3 || ((pa >> 16) & 31) != 31) return false;
    for (int k = 0; k < 3; ++k)
        if (tr.w[k] <= 0 || std::fabs(tr.nx[k]) + std::fabs(tr.ny[k]) + std::fabs(tr.nz[k]) > 0.1f) return false;
    return true;
}
inline bool sc_face(const HiresTri &tr, float *n) {   // by its winding, in eye space; false: no area
    const float a[3] = {tr.ex[1] - tr.ex[0], tr.ey[1] - tr.ey[0], tr.ez[1] - tr.ez[0]}, b[3] = {tr.ex[2] - tr.ex[0], tr.ey[2] - tr.ey[0], tr.ez[2] - tr.ez[0]};
    n[0] = a[1] * b[2] - a[2] * b[1]; n[1] = a[2] * b[0] - a[0] * b[2]; n[2] = a[0] * b[1] - a[1] * b[0];
    const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (!(l > 1e-9f)) return false;
    for (int j = 0; j < 3; ++j) n[j] /= l;
    return true;
}

// The triangle being taken, as the steps for it ask about it.
struct TriNow {
    const HiresTri &tr;
    uint32_t i;                 // its place in the frame's triangles
    uint32_t pa, alpha;         // its POLYGON_ATTR, and the alpha in that (31 whole)
    uint64_t key;               // its texture's drawn key (0 none)
    int mat;                    // its material class (0 none)
    int shadow;                 // the DS's shadow polygons: 1 a mask, 2 a shadow, 0 neither
    bool textured, translucent;
    bool body_dots;             // a player's the camera stands in: drawn in dots
    bool lens_mask = false;     // a wipe's black shape at the camera
    bool near_puff = false;     // dust or smoke at the camera
    uint32_t is = 0;            // what its texture is known for (SceneBuild::TexIs)
};

struct SceneBuild {
    SceneBuild(FrameScene &scene, const BuildIn &from) : _fs(scene), in(from) {}

    // ---- the steps, in the order build() takes them
    void trace_slivers();                  // (debugging)
    void settle_players();
    void lay_flat();                       // (map renders)
    void trace_view();                     // (debugging)
    void find_indoor_area();
    void start_lists();
    void read_stage();
    void fade_blockers();
    void gather_silhouette();
    void gather_windows();
    void choose_shadows();
    void find_shaft_edges();
    void choose_growth();
    void start_ground();
    void find_own_view();
    void weld_all_corners();               // the next three, side by side
    void weld_model_corners();
    void count_model_edges();
    void weld_scenery_corners();
    void shape_all_curved();
    void read_textures();
    void cut_all_curved();
    void trace_scenery_normal();           // (debugging)
    void find_shadow_ids();
    void find_winding_sign();
    void find_players_to_hide();
    void start_rt_trace();                 // (debugging)
    void take_cut_triangles();
    void find_wide_reach();
    void hand_on_sound_world();
    void take_triangles();
    void finish_silhouette();
    void finish_fences();
    void trace_build(double done);         // (debugging)
    void grow_ground();
    void find_water();
    void find_lights();
    void trace_grass();                    // (debugging)
    void place_lava();
    void find_roofs();
    void place_cave_effects();
    void grow_mushrooms();
    void place_fence_vertices();
    void set_ambient_sound();
    void trace_effects();                  // (debugging)
    void place_drift();

    // ---- what the steps do with one triangle
    // (a model's triangle drawn on a curved surface)
    bool pn_candidate(const HiresTri &tr) const {
        const uint32_t pa = tr.polyattr;
        if (!(pa & 0xF) || ((pa >> 4) & 3) == 3 || ((pa >> 16) & 31) == 0) return false;   // lit, not a shadow or wireframe
        if (tr.tex < flat_tex.size() && flat_tex[tr.tex]) return false;                       // a model kept flat
        for (int k = 0; k < 3; ++k)
            if (std::fabs(tr.nx[k]) + std::fabs(tr.ny[k]) + std::fabs(tr.nz[k]) < 0.1f || tr.w[k] <= 0) return false;
        if (normals_in_plane(tr)) return false;   // (not the surface's: below)
        return true;
    }
    struct CurvedShape;
    void shape_curved(const HiresTri &tr, const uint64_t *keys3, CurvedShape &shape) const;
    bool emit_curved(const V3 *c, const HiresTri &tr, uint32_t index, float ds_area);
    template <class F> void in_bands(F &&f) const;
    bool emit_patch(const V3 *c, const HiresTri &tr, const CurvedShape &shape, float ds_area);
    int cut_curved(const V3 *c, const HiresTri &tr, const CurvedShape &shape, float ds_area, V3 *out) const;
    void put_curved(const HiresTri &tr, const V3 *pieces, int n);
    void note_rounded(const HiresTri &tr);
    bool emit_lava(const V3 *c, const HiresTri &tr);
    // (the solid world)
    bool take_fence(const HiresTri &tr, uint64_t key, bool translucent);
    uint32_t tri_col(const HiresTri &tr, bool textured);
    float disc_of(const HiresTri &tr);
    bool take_sphere(const HiresTri &tr);
    void take_rt(const HiresTri &tr, bool textured, bool translucent, bool shadow);
    void add_cover(const HiresTri &tr, bool textured);
    void put_fences(FenceOut &fo, size_t b_at, size_t v_at, size_t rv_at, size_t rc_at);
    // (into the picture: build_tris.cpp)
    void take_triangle(const HiresTri &tr, uint32_t i, int pass);
    void draw_triangle(const TriNow &now, float area, bool back_curve);
    void open_batch(const TriNow &now);
    V3 make_corner(const TriNow &now, int k, bool sway, const TreeLook *tree);
    void sway_corner(const HiresTri &tr, int k, const TreeLook *tree, V3 &v);
    void widen_title(const HiresTri &tr, bool backdrop, V3 (&corner3)[3]);
    bool draw_dome(const HiresTri &tr, const V3 (&corner3)[3]);
    void thicken_railing(const HiresTri &tr, float thickness, const V3 (&corner3)[3]);
    void emit_flat(const HiresTri &tr, const V3 (&corner3)[3], bool smooth);
    void heap_about_soles();
    void build_fences(int pass);
    // (noted as it goes by: build_ground.cpp)
    bool note_sky(const HiresTri &tr);
    void note_acoustic(const HiresTri &tr);
    void note_sound(const HiresTri &tr, int mat);
    void note_water(const HiresTri &tr);
    bool on_seabed(const HiresTri &tr, uint64_t key);
    void note_drift(const HiresTri &tr);
    void note_motes(const HiresTri &tr);
    void note_cave(const HiresTri &tr);
    void note_soft_ground(const HiresTri &tr, uint64_t key, int mat);
    void note_glow(const HiresTri &tr, bool is_lava);
    void note_lava(const HiresTri &tr);
    void note_light(const HiresTri &tr, int mat);
    // (debugging: build_debug.cpp)
    static const bool tracing;
    bool skip_for_debug(uint32_t pa);
    void trace_where(const HiresTri &tr);
    void trace_rt_held(const HiresTri &tr);
    void trace_seabed(uint64_t key, float depth);
    // (a triangle's corners from the eye's space into the world, and the camera's place there)
    void to_world(const HiresTri &tr, float (&W)[3][3]) const {
        const float *V = _fx_view;
        for (int k = 0; k < 3; ++k) {
            const float e[3] = {tr.ex[k] - V[9], tr.ey[k] - V[10], tr.ez[k] - V[11]};
            for (int r = 0; r < 3; ++r) W[k][r] = e[0] * V[r * 3] + e[1] * V[r * 3 + 1] + e[2] * V[r * 3 + 2];
        }
    }
    void camera_world(float (&cam)[3]) const {
        const float *V = _fx_view;
        for (int r = 0; r < 3; ++r) cam[r] = -(V[9] * V[r * 3] + V[10] * V[r * 3 + 1] + V[11] * V[r * 3 + 2]);
    }
    // (a player the camera stands in)
    struct BodySeg { float a[3], b[3]; };
    static float seg_d(const float c[3], const BodySeg &g);
    float body_d(const HiresTri &q) const;

    // ---- what is built from, by the names the renderer has for it
    FrameScene &_fs;
    const BuildIn &in;
    const HiresPresent &_hp = *in.shown;
    const float (&_fx_view)[12] = *reinterpret_cast<const float (*)[12]>(in.fx_view);
    const GuestSnap &_gsnap = in.gsnap;
    const Interp &_interp = in.interp;
    const bool _wide = in.wide;
    const bool (&_wide2d)[2] = *reinterpret_cast<const bool (*)[2]>(in.wide2d);
    const float _yscale = in.yscale_view;
    const bool _materials_on = in.materials_on;
    const int _split_index = in.split_index;
    const bool _post = in.have_post;
    const bool _pn_kernel = in.gpu_patches;
    UpTimer &up_timer = in.up_timer;
    const HiresPresent *const hp = in.hp;
    const HiresTri *t = in.t;              // the triangles: the frame's, or a copy with the players settled into the ground
    uint32_t tri_count = in.tri_count;
    const HiresTex *const tx = in.tx;
    const std::vector<uint64_t> &keys = in.keys;
    const std::vector<float> &tsize = in.tsize;
    const std::vector<int> &material = in.material;
    const float xscale = in.xscale, yscale = in.yscale, yshift = in.yshift;
    const bool lead = in.lead;

    // ---- the stage (read_stage, choose_shadows)
    int lava_class = 5;                    // the material that is lava
    float subj[NS][4] = {};                // this frame's subjects: where they stand (view units), w their cylinder's radius (0 none)
    int sink_weather = 0;                  // snow 1, desert sand 2
    bool drift_on = false;                 // blown powder: snow, sand
    int cave = 0;                          // stage_cave: 1 mist, 2 drips, 4 mushrooms
    bool cave_on = false;
    bool light_on = false;                 // the scene has a light
    bool sil_players = false;              // the players' silhouettes are wanted
    bool skip_blobs = false;               // real shadows stand in for the DS's blobs
    std::unordered_map<uint64_t, int> shaft_edges;   // the light shafts' triangles' edges, how many have each

    // ---- found as the triangles go by, by world cell
    std::unordered_map<uint64_t, std::array<float, 4>> lava;     // cell -> sum x, y, z, count
    // the lava's glow: by 22-unit cell within 520 of the camera, the lava's height and the
    // highest flat solid face just over it (a platform's top covers the lava beneath it)
    std::unordered_map<uint64_t, std::array<float, 2>> glow22;   // cell -> lava y, cover y
    std::unordered_map<uint64_t, std::array<float, 3>> drift;    // cell -> where on the ground
    std::unordered_map<uint64_t, std::array<float, 3>> floor_cells, ceil_cells, motes;   // the cave's floors and ceilings; points in the light shafts
    std::unordered_set<uint64_t> wet_cells;   // the cave's floor cells with a water surface over them (no mushrooms)
    std::map<int, std::array<float, 5>> water_box;                    // by surface height (3-unit steps)
    std::unordered_map<uint64_t, std::array<float, 8>> light_cell;    // eye-space sum xyz, count, kind, sum of its faces' normals (toward the camera)

    // ---- what grows (choose_growth, start_ground)
    bool tufts_on = false, kelp_on = false, grass_here = false, grass_on = false;
    bool sway_on = false;                  // foliage in the wind
    float sway_t = 0;
    std::vector<uint32_t> grass_tris, hedge_tris;

    // ---- the rounded models and the scenery's normals (build_models.cpp)
    // each place's normals in groups that agree (within ~40 degrees): one group a smooth
    // corner; more at a crease (a coin's rim and face, a box's corner)
    // soft (bits): the groups with a normal of a smooth surface -- one off its own face's. The others' are
    // all their faces' own: a faceted model's corner, kept straight (emit_curved)
    struct PnCorner { float n[6][3]; float first[6][3]; int groups; unsigned soft; };
    // a rounded triangle's surface: corners, the control points on its edges (B[a][b]: on a->b near a) and a centre for
    // each side; what is at its corners; the edges only it has, and those that bend
    struct CurvedShape {
        float P[3][3], B[3][3][3], Cs[3][3];
        uint64_t K3[3];
        const PnCorner *pc[3];
        bool open[3][3], bent[3][3], curved;
    };
    struct RoundStore {
        FlatMap<PnCorner> pn_corner;       // the models' corners, by place
        // each edge's owners: an edge two (or more) curved triangles share is curved alike for
        // both; an edge only one has (the model's border, a corner on another triangle's edge, a
        // joint whose parts don't quite meet) stays straight, as the DS draws it -- nothing to crack
        FlatMap<int> pn_edges;
        // each edge's end, from its corner a: the normal groups (bits) its triangles' corners at a are in -- two or
        // more, the edge runs along a crease there (a shoe's sole edge, a coin's rim); one, the edge lies within
        // that group's surface, however near the crease's line it runs (emit_curved)
        FlatMap<uint8_t> pn_ends;
        FlatMap<PnCorner> sc_corner;       // the scenery's corners, by place
        std::vector<uint8_t> flat_tex;     // the textures of models kept flat (kKeepFlat), this picture's
        std::vector<uint8_t> rounded;      // a byte a triangle: pn_candidate
        std::vector<CurvedShape> shapes;   // ... and its shape (only those)
        std::vector<uint64_t> keys3;       // ... and its corners' keys (only those)
        // ... and the pieces it is drawn as, cut ahead (cut_all_curved): how many corners, where in which band's list;
        // kFlat: drawn flat, kNot: not cut ahead
        struct Cut { int32_t n; uint32_t band, at; };
        static constexpr int kFlat = -1, kNot = -2;
        static constexpr size_t kBands = 16;   // (a model's triangles lie together: small bands, so no one thread has them all)
        std::vector<Cut> cuts;
        std::vector<V3> pieces[kBands];
    };
    static RoundStore &round_store();
    RoundStore &rounds = round_store();
    FlatMap<PnCorner> &pn_corner = rounds.pn_corner;
    FlatMap<int> &pn_edges = rounds.pn_edges;
    FlatMap<uint8_t> &pn_ends = rounds.pn_ends;
    FlatMap<PnCorner> &sc_corner = rounds.sc_corner;
    std::vector<uint8_t> &flat_tex = rounds.flat_tex;
    std::vector<uint8_t> &rounded = rounds.rounded;
    bool pn_on = false;                    // Curved models is on
    float sc_cos = 0.5f;
    const float *const pn_proj = in.hp->proj;

    // ---- each texture of the picture: what it is known for, and its mean colour, looked up once (read_textures) -- not in
    // a dozen tables for every triangle that wears it
    enum TexIs : uint32_t { kFenceTex = 1, kSieve = 2, kPlayer = 4, kTree = 8, kLeaf = 16, kGrassTex = 32, kGrassPart = 64, kHedge = 128, kSoft = 256, kThick = 512, kFadeEdge = 1024, kSeabed = 2048 };
    std::vector<uint32_t> tex_is, tex_mean;
    uint32_t is_of(const HiresTri &tr) const { return tr.tex < tex_is.size() ? tex_is[tr.tex] : 0; }
    float drawn_area(const HiresTri &tr) const;

    // ---- the camera and the players (find_own_view, find_winding_sign, find_players_to_hide)
    float look_mid[3] = {0, 0, 0};         // the first-person look: player one's middle in the eye (his model not drawn)
    bool look_hide = false;
    bool hide_wrench = false;              // the title menu on one screen: its wrench not drawn
    float eye_wind_sign = 0;               // the screen winding's sign against the eye-space facing
    float body_keep = 1.0f;                // how much of a player the camera stands in is drawn
    uint64_t hide_ids = 0;                 // ... and their polygon IDs
    BodySeg segs[4];
    int nseg = 0;
    std::vector<int8_t> next_shadow_id;    // a shadow mask's shadow: the next shadow polygon's ID
    std::unordered_map<uint64_t, std::array<double, 2>> wide_reach;   // widescreen title menus: each texture's reach across the screen

    // ---- round sprites already taken (each card's second triangle is skipped)
    std::unordered_set<uint64_t> sphere_done, rt_sphere_done;

    // ---- the fences
    bool flat_fences = false;              // (debugging: the DS's flat fences)
    std::unique_ptr<plat::Join> fence_group;
    size_t fence_at[4] = {0, 0, 0, 0};     // (pass 0's fences' places: in batches, verts, rt_verts, rt_cols)

    // ---- counted for the traces
    uint64_t rt_trace_key = 0;             // SM64DS_RT_KEYTRACE
    int *rtk = nullptr;                    // ... translucent, shadow, material 6 / fence, sieve part, sieve holes, taken
    double build_t0 = 0;                   // when the triangles were begun
    double fence_ms[2] = {0, 0};           // the fences' build time, each pass's
    size_t fence_verts = 0, fence_idx = 0, curved_verts = 0;
};

}  // namespace scene
