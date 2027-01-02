// The grass and meadow flowers. The blades of every grass triangle near the camera: made once per triangle and 32-unit
// world cell (by where they lie in the world, so they never move), a stable share kept by distance, only what is in
// front; the triangles' lasting identities that keep the cells from being made again as the camera moves. Portable C++.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <unordered_map>
#include <vector>
#include "core/scene/batch.h"
#include "core/scene/flat_map.h"
#include "core/scene/hires.h"
#include "core/scene/prints.h"
#include "core/scene/world.h"
#include "renderer/shader_types.h"

namespace scene {

// A face's outside, for what grows on it: its front, by its winding -- the side the DS draws as the
// front. Not "the side the camera is on": a face seen nearly edge-on would flip as the camera moved,
// and everything on it jump through to the other side. Taken from the corners' own order in the
// world (W: the triangle's corners as drawn, world space; e1 x e2 points out of the front, as the DS
// projects it -- a front face has a negative screen area), not from their places on the screen:
// those are the DS's rounded pixels, and a thin face seen nearly edge-on (a sliver of bank along a
// crease) had an area of a pixel or two whose sign wobbled as the camera moved -- taken for an
// overhang, its blades went and came back, a dark line of grass. n: the face's normal
// (either way up) is turned to that side. (SM64DS_OUTWARD_CHECK: the old screen test, compared on
// faces big on the screen.)
void face_outward(float *n, const float (*W)[3], const float *c, const float *cam, const float *sx, const float *sy);

// the world the grass reads this frame, and the trails it keeps (cleared on a new stage)
struct GrassFrame {
    const HiresPresent &hp;
    const float *fx_view;                                     // the view the effects place the world by
    int split_index;                                          // which picture's renderer (each has its own scratch)
    int weather_stage;                                        // the stage whose weather this is (SM64DS_FORCE_STAGE)
    const std::vector<std::array<float, 9>> &cover;           // this frame's solid ground that is not grass (world)
    const std::vector<CoverPart> &cover_part;                 // ... each one's part-grass map, if any
    const std::vector<uint64_t> &cover_key;                   // ... each one's texture (SM64DS_COVER_TRACE)
    std::map<uint64_t, int> &cover_hits;                      // ... blades each texture covered (SM64DS_COVER_TRACE)
    std::vector<std::array<float, 5>> (&trail)[4];            // where the players have been (world xyz, when)
    std::unordered_map<uint32_t, std::vector<std::array<float, 5>>> &mover_trail;   // moving actors' recent paths
    std::vector<Petal> &petals;
    Prints &footprints;                                       // (stamped as the trails are updated)
    const std::map<int, std::array<float, 5>> &kelp_water;    // the stage's water surfaces (where the seabed is)
};

// The world-fixed part of the grass: each cell's blades, the triangles', planes' and lines' lasting identities.
// One for all of split screen's pictures (shared_store): a cell filled for one is there for the others, kept once
// (four caches of 20-100 MB each before). Who writes it when (grass.cpp, Grass::flush): a picture built alone (one
// player; player 1's; two players' second, one after the other) reads and writes it as before; pictures built at
// once (three and four players) only read it, their new entries and uses kept aside and put in afterwards, on the
// game's thread, in picture order -- the same every run, and no two threads writing it.
struct GrassTri {
    std::vector<Blade> blades;
    float c[3], r;
    uint32_t used, born;
    // for the cull (measure): each blade's share (pos_seed.w: thinned by distance), together, and a ball their feet lie in
    std::vector<float> share;
    float mid[3], reach;
    void measure();
};
struct GrassId { float w[3][3]; uint64_t tex, tk; uint32_t used, born; };      // id_of
struct GrassPlane { float n[3], d; uint64_t id; uint32_t used, born; };       // plane_of, by texture
struct GrassLine { float m[3], o; uint64_t id; uint32_t used, born; };        // line_of, by plane
struct GrassStore {
    std::unordered_map<uint64_t, GrassTri> cache;   // (added to by add, looked up by find; reindex() after taking any out)
    std::unordered_multimap<uint64_t, GrassId> ids;
    std::unordered_multimap<uint64_t, GrassPlane> planes;
    std::unordered_multimap<uint64_t, GrassLine> lines;
    uint64_t serial = 0;   // the planes' and lines' ids (grass_plane_serial)
    size_t cached = 0;     // blades in cache
    int sublevel = 0;      // the area it is for (player 1's)
    uint32_t users = 1, users_now = 0, users_frame = ~0u;   // the pictures that grew from it last frame (the cap is per picture)
    uint32_t gen = 0;      // counts clear()s (a deferred picture's uses of a cleared store are dropped)
    GrassTri *find(uint64_t ck) { GrassTri **g = at_.find(ck); return g ? *g : nullptr; }
    GrassTri &add(uint64_t ck, GrassTri &&g);   // (one already there is kept)
    void reindex();
    void clear() { cache.clear(); reindex(); ids.clear(); planes.clear(); lines.clear(); cached = 0; ++gen; }
    size_t bytes() const;  // its memory, about (SM64DS_GRASS_TRACE, SM64DS_CPU_TRACE)

  private:
    FlatMap<GrassTri *> at_;   // the cache's cells by key: thousands are looked up each time the grass grows
};
GrassStore &shared_store();   // split screen's (player 1's renderer's and the others')
// Split screen with player 1's picture built beside the others (upload's uploadBeside): player 1's grass writes the
// shared store as it grows, so the others' grass waits for it -- begun on the game's thread before player 1's build
// starts, done once its grass and hedges are grown (or its build ends, however it ends); the others wait before
// their grass. Everything else in their builds goes on beside it. No waiting outside that (one picture, or player 1
// built first)
void grass_lead_begin();
void grass_lead_done();
void grass_lead_wait();

struct Grass {
    // this frame's blades and flowers (grass_inst, flower_inst) from the grass triangles (list: indices into t; keys:
    // the frame's texture keys)
    void grow(GrassFrame &f, const HiresTri *t, const std::vector<uint32_t> &list, const std::vector<uint64_t> &keys);
    uint64_t id_of(const HiresPresent &hp, uint64_t tex, const float (*W)[3]);                        // a triangle's lasting identity
    uint64_t plane_of(const HiresPresent &hp, uint64_t tex, const float *n, const float (*W)[3]);     // a ground plane's
    uint64_t line_of(const HiresPresent &hp, uint64_t plane, const float *m, const float *p0, const float *p1);   // an edge's line on it
    void trim(const HiresPresent &hp);   // the cache in bounds, once a frame
    // a cell's blades by its key (this frame's use noted), or null; a new cell's
    GrassTri *find_cell(const HiresPresent &hp, uint64_t ck);
    GrassTri &add_cell(uint64_t ck, GrassTri &&g);   // (empty: filled after, then counted)
    void count_cell(const GrassTri &g);
    // which store this picture grows from this frame (its area's: split screen's shared one, or its own), at the
    // start of its grass; deferred: built at once with others (split.mm) -- what it adds and uses is put in by
    // flush(), called in picture order once they are all built
    void begin(const HiresPresent &hp, int split_index);
    void flush(const HiresPresent &hp);
    // the blades kept from an earlier refresh are still good: the same area's, grown less than a DS step ago (2 frames,
    // at 60 and at 120: hp.frame counts 60ths). (By the sub-step alone they were kept for good when the refreshes that
    // grow them were the ones not drawn -- the Mac fallen behind, every other one skipped; split screen's second
    // picture, not drawn since the players last parted: another level's grass stood over the isles' sea)
    bool current(const HiresPresent &hp) const { return !grass_inst.empty() && grass_sublevel == (int)hp.sublevel && hp.frame - frame_ < 2; }
    void drop_store();   // the pack changed: the blades' colours with it
    bool deferred = false;

    // each grass texture's mean colour (by key); this frame's blades and flowers to draw
    std::unordered_map<uint64_t, std::array<float, 3>> grass_tex;
    struct GrassMask { uint32_t tw, th, mw, mh; std::vector<uint8_t> a; };   // where a part-grass texture is grass
    std::unordered_map<uint64_t, GrassMask> grass_masks;
    GrassStore *store = nullptr;   // this frame's (begin)
    GrassStore own;                // a picture in another area than player 1's
    size_t grass_new_planes = 0, grass_new_lines = 0;   // this frame's (SM64DS_GRASS_TRACE)
    size_t grass_misses = 0, grass_edge_misses = 0;     // this frame's new cells, those along an edge (SM64DS_GRASS_TRACE)
    int grass_sublevel = 0;   // this picture's area (its trails, petals and prints start again in a new one)
    std::vector<Blade, NoZeroAlloc<Blade>> grass_inst;
    std::vector<Blade> flower_inst;
    int grass_rej[4] = {};

  private:
    int split_ = 0;
    // a deferred picture's this frame: its new entries (provisional ids, from its own count) and the shared ones it used
    std::unordered_map<uint64_t, GrassTri> new_cells;
    std::unordered_multimap<uint64_t, GrassId> new_ids;
    std::unordered_multimap<uint64_t, GrassPlane> new_planes;
    std::unordered_multimap<uint64_t, GrassLine> new_lines;
    std::vector<uint32_t *> touched;
    uint64_t local_n = 0;
    uint32_t gen_ = 0;
    bool shares() const;   // deferred, on the shared store: the kept-aside path
    uint32_t frame_ = 0;
    void use(uint32_t &used);                        // an entry's use this frame (shares(): noted, flush stamps it)
    uint64_t next_serial(const HiresPresent &hp);    // a new plane's or line's id's number
    bool drop_pending = false;
};
}  // namespace scene
