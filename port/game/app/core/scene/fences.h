// The solid fences: a fence picture on a flat strip built as posts and rails with depth. Each strip's shape is built
// once, in the strip's own frame, and kept (FenceRecipe); a frame only places it. Portable C++.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>
#include "core/scene/batch.h"
#include "core/scene/hires.h"
#include "renderer/shader_types.h"

namespace scene {

struct FencePost { float a, b, tip, shoulder, wood_end, clean0, clean1, bolt_u, bolt_v; };   // columns a..b; rows: its tip, where it is full width, where the wood gives way to the grass painted at its foot; clean0..clean1 the longest run of its rows clear of the rails (no nails or rail shadow); bolt_u, bolt_v the texel of a bolt's colour (the brightest of the post where a rail crosses it)
// turned: a balustrade -- each post a baluster turned to the picture's own outline (half its
// width each row: row_w), the rail a round handrail
struct FenceShape { std::vector<FencePost> posts; std::vector<std::pair<float, float>> rails; bool ok = false;
                    bool turned = false; std::vector<float> row_w, row_cu; };   // row_cu: each row's brightest texel (its colour)   // rails: row ranges
// ... read from the fence's picture (w x h, 0xAARRGGBB; key: its content's)
FenceShape read_fence(uint64_t key, const uint32_t *argb, uint32_t w, uint32_t h);
// this frame's fence strips: a texture's flat strip (one or more triangles on one
// plane, one mapping), in eye space: P(u, v) = A + Eu u + Ev v, over its u, v range
struct FenceStrip { uint64_t key; const HiresTri *tri; float A[3], Eu[3], Ev[3], u0, u1, v0, v1; bool translucent; };
// emit's output, put into the picture's lists after (_verts, _batches, _rt_verts, _rt_cols): the solid fences
// are built on another core while the see-through triangles are (~0.9 ms of Whomp's Fortress's build), and put back
// where they were drawn before, so the lists are as they were. A batch with ifirst >= 0 is drawn by its indices (idx,
// from ifirst: each a vertex after the batch's first)
struct FenceOut {
    std::vector<V3, NoZeroAlloc<V3>> verts; std::vector<Batch> batches; std::vector<float, NoZeroAlloc<float>> rt_verts;
    std::vector<uint32_t, NoZeroAlloc<uint32_t>> rt_cols, idx;
    size_t rt_count = 0, rt_paint = 0;
    void clear() { verts.clear(); batches.clear(); rt_verts.clear(); rt_cols.clear(); idx.clear(); rt_count = rt_paint = 0; }
};
// what the build reads of the frame (by reference: the solid pass is built on another core meanwhile)
// A view's clip y: narrowed (yscale) and, for split screen's wide halves above and below, slid (yshift, the lens shift:
// y' = y * yscale + yshift * w -- the picture's middle below the camera's, so a player the DS camera keeps low isn't cut
// off at the half's bottom). With no shift exactly y * yscale, as before (every other picture byte for byte)
inline float clip_y(float y, float w, float yscale, float yshift) { return yshift != 0.0f ? y * yscale + yshift * w : y * yscale; }
// ... and a projection's (column-major) clip y row so
inline void clip_rows(float *P, float yscale, float yshift) {
    for (int c = 0; c < 4; ++c) P[c * 4 + 1] = clip_y(P[c * 4 + 1], P[c * 4 + 3], yscale, yshift);
}

struct FenceCtx {
    const HiresPresent &hp;
    const float *fx_view;     // the view the effects place the world by
    float yscale;             // a tall view: clip y narrowed
    const std::unordered_map<uint64_t, FenceShape> &shapes;   // the fences' posts and rails, by drawn key
    float yshift = 0;         // ... and slid (clip_y)
};

// A strip's solid fence, built once in the strip's own frame: a corner at texel (u, v) of the strip, z out of its
// plane (eye units), its texel (tu, tv) and its normal as amounts of the strip's along (du), down (dv) and out (the
// plane's normal) directions -- placed each frame by the strip's eye-space mapping. Its corners each kept once (idx:
// its triangles). The parts a frame picks from: each post's body at three levels of detail (12, 8, 6 sides: by its
// distance) and its bolts (near only), the rails; a balustrade one part.
struct FenceCorner { float u, v, z, tu, tv, n[3]; uint32_t paint; };
struct FencePart { uint32_t v0 = 0, nv = 0, i0 = 0, ni = 0; };   // its corners (v0..) and triangles (idx i0.., from v0)
struct FenceRecipe {
    // what it was built for: the strip's texture, its texel range, the texture's size and mirroring, and its mapping's
    // lengths (eye units a texel) and skew (a frame's own are the same, to float noise: the view only turns and moves)
    uint64_t key = 0;
    float u0 = 0, u1 = 0, v0 = 0, v1 = 0, tw = 0, th = 0, lu = 0, lv = 0, skew = 0;
    bool flip_u = false, turned = false;
    std::vector<FenceCorner> corners;
    std::vector<uint32_t> idx;
    struct Post { float uc; FencePart body[3]; FencePart bolts; };
    std::vector<Post> posts;
    FencePart rails, whole;   // whole: a balustrade's
    uint32_t last_used = 0;
};

struct Fences {
    // The fences, solid: each strip's posts as square boxes (as deep as they are wide) and
    // its rails as slimmer bars right along it, passing through the posts. Front and back
    // show the strip's own picture just as the flat strip did; a post's sides carry the
    // post's own columns across their depth, a rail's top and underside its rows; sides and
    // undersides darker, as the light falls. Each strip a batch of its texture, in the pass
    // (opaque, translucent) its triangles were in.
    void emit(const FenceCtx &c, const HiresTri *t, int pass, const float *tsize, const int *material, float xscale, const float *proj,
              const std::vector<FenceStrip> *strips, FenceOut *out);
    // emit across the cores: the strips it would build taken in the same order, each built on its own into its own
    // FenceOut, joined in order -- the lists come out as one call makes them
    void emit_spread(const FenceCtx &c, const HiresTri *t, int pass, const float *tsize, const int *material, float xscale, const float *proj,
                     const std::vector<FenceStrip> *strips, FenceOut *out);
    // the kept shapes (debugging: their count, and how many were built this frame)
    size_t kept() { std::lock_guard<std::mutex> l(mu); size_t n = 0; for (auto &e : cache) n += e.second.size(); return n; }
    size_t built = 0;

private:
    // a strip this frame: its kept shape, its directions, the parts drawn (each post at its level of detail) and where
    // its output goes in the lists (counted first, so each strip writes its own place in them -- on any core)
    struct Plan;
    void take(const FenceCtx &c, int pass, const float *tsize, const std::vector<FenceStrip> &strips,
              std::vector<const FenceStrip *> &todo, std::vector<FenceRecipe *> &recipes);
    void run(const FenceCtx &c, int pass, const float *tsize, const int *material, float xscale, const float *proj,
             const std::vector<FenceStrip> *strips, FenceOut *out, bool spread);
    std::mutex mu;   // (the solid pass's fences are built on another core while the see-through pass's are)
    std::unordered_map<uint64_t, std::vector<std::unique_ptr<FenceRecipe>>> cache;   // by the strip's texture
    uint32_t last_sweep = 0, last_sublevel = ~0u;
    std::vector<std::unique_ptr<FenceRecipe>> graveyard[2];   // (SM64DS_FENCE_NOCACHE: this frame's shapes, a pass each)
};

}  // namespace scene
