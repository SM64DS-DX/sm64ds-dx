// The scene build's effects (scene_build.h): what grows, glows, drips, blows and sounds where the frame's ground, water
// and lava were found.
#include "core/scene/scene_build.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "core/app/session.h"
#include "core/audio/audio.h"
#include "core/ds.h"
#include "core/game/guest.h"
#include "core/game/step.h"
#include "core/pack/pack.h"
#include "core/scene/level_look.h"
#include "core/settings/settings.h"

using namespace sound;
using namespace pack;

namespace scene {

namespace {
// a cell's own random number, from its place
float seed_of(uint64_t cell, uint64_t mul) {
    uint32_t seed = (uint32_t)(cell * mul >> 32);
    float fs;
    std::memcpy(&fs, &seed, 4);
    return fs;
}
}  // namespace

// The grass, flowers and hedges grown on the ground gathered.
// (native 60/120's held sub-steps: the blades the DS step's last sub-step grew -- they stand in the
// world, the camera's cull of them a sub-step old -- 3 ms a refresh saved)
// ... regrown on one sub-step (0 at 60, 2 at 120: the refreshes the 2D and its upload leave light), or on the next
// drawn when that one was not (Grass::current)
// (split screen, player 1's picture built beside: the others' grass after player 1's -- it writes the shared store)
void SceneBuild::grow_ground() {
    if (_split_index != 0) scene::grass_lead_wait();
    const double g0 = plat::now();
    const bool native_steps = in.native_steps;
    const int native_sub = in.native_sub, native_n = in.native_n;
    scene::GrassFrame gframe{_hp, _fx_view, _split_index, in.weather_stage, _fs.cover, _fs.cover_part, _fs.cover_key, _fs.cover_hits, _fs.trail, _fs.mover_trail,
                             _fs.petals, _fs.footprints, _fs.kelp_water};
    const bool keep_grass = native_steps && native_sub != (native_n == 4 ? 2 : 0) && _fs.grass.current(_hp);
    if (!keep_grass) _fs.grass.grow(gframe, t, grass_tris, keys);
    const size_t before_hedges = _fs.grass.grass_inst.size();
    if (!keep_grass) _fs.grow_hedges(in, t, hedge_tris, keys);
    up_timer.mark("grass");
    // SM64DS_GRASS_MEM=n (debugging): every n frames, the grass store's size -- split screen's shared one once, from
    // player 1's picture, a picture's own (another area) from it
    if (static const int gm = std::getenv("SM64DS_GRASS_MEM") ? std::atoi(std::getenv("SM64DS_GRASS_MEM")) : 0; gm > 0 && hp->frame % gm == 0 && _fs.grass.store &&
        (_split_index == 0 || _fs.grass.store != &scene::shared_store()) && !_fs.grass.deferred)
        std::fprintf(stderr, "grass store %u v%d: %s, %zu cells, %zu blades, %zu ids, %zu planes, %zu lines, %.2f MB\n", hp->frame, _split_index,
                     _fs.grass.store == &scene::shared_store() ? "shared" : "own", _fs.grass.store->cache.size(), _fs.grass.store->cached, _fs.grass.store->ids.size(),
                     _fs.grass.store->planes.size(), _fs.grass.store->lines.size(), _fs.grass.store->bytes() / 1048576.0);
    if (std::getenv("SM64DS_GRASS_TRACE"))
        std::fprintf(stderr, "hedges %u: %zu triangles (%zu hedge textures known, %zu seen), %zu leaves\n", hp->frame, hedge_tris.size(),
                     g_hedge.size(), _fs.hedge_tex.size(), _fs.grass.grass_inst.size() - before_hedges);
    if (std::getenv("SM64DS_GRASS_TRACE")) {   // debugging: the CPU time, cold and again warm (the cache filled)
        const double g1 = plat::now();
        const size_t first_misses = _fs.grass.grass_misses, first_edge = _fs.grass.grass_edge_misses, fp = _fs.grass.grass_new_planes, fl = _fs.grass.grass_new_lines;
        _fs.grass.grow(gframe, t, grass_tris, keys);
        _fs.grass.grass_misses = first_misses; _fs.grass.grass_edge_misses = first_edge; _fs.grass.grass_new_planes = fp; _fs.grass.grass_new_lines = fl;
        std::fprintf(stderr, "grass time %u: %.2f ms first, %.2f ms again\n", hp->frame, (g1 - g0) * 1e3, (plat::now() - g1) * 1e3);
    }
    if (_split_index == 0) scene::grass_lead_done();   // (player 1's store writes done: the others' grass may go on)
}

// The water's surfaces: this frame's, and the stage's as seen so far.
// (an in-between frame keeps the last 3D frame's: its triangles are blended in the eye, and a big
// surface far off no longer comes out level -- none was found, and the caustics, lit on every 3D
// frame, went off on every in-between one: the ship's walls flickered at 60 fps. Water stays put.)
void SceneBuild::find_water() {
    if (std::memcmp(hp->view, _fx_view, sizeof _fx_view) == 0 || _fs.water_boxes.empty()) {
        _fs.water_boxes.clear();
        for (auto &[k, bx] : water_box)
            if (_fs.water_boxes.size() < 8 && bx[2] > bx[0]) _fs.water_boxes.push_back(bx);
    }
    {   // ... and remembered for the stage, for the kelp: under water looking down at the seabed, the
        // surface above is out of view and was not this frame's -- the seabed then lost its kelp
        if ((int)hp->sublevel != _fs.kelp_stage) { _fs.kelp_water.clear(); _fs.kelp_stage = (int)hp->sublevel; }
        for (const auto &bx : _fs.water_boxes) {
            if (bx[2] - bx[0] < 6 || bx[3] - bx[1] < 6) continue;   // (a sliver: a waterfall's lip, a fountain -- not a body of water)
            auto [it, fresh] = _fs.kelp_water.try_emplace((int)std::lround(bx[4] / 3), bx);
            if (!fresh) {
                auto &kb = it->second;
                kb[0] = std::min(kb[0], bx[0]); kb[1] = std::min(kb[1], bx[1]); kb[2] = std::max(kb[2], bx[2]); kb[3] = std::max(kb[3], bx[3]);
            }
        }
        if (hp->water[0] > 0.5f) {   // the camera in the water, under a known surface: the surface reaches 350 view units
            // round it -- the part of the bay's surface over the seabed it looks at may never be drawn. (In the water by the
            // game's own word: only below its height, on dry land beside Whomp's Fortress's pool, the surface grew step by
            // step over the whole course, and kelp with it)
            const float *V = _fx_view;
            float cam[3];
            for (int r = 0; r < 3; ++r) cam[r] = -(V[9] * V[r * 3] + V[10] * V[r * 3 + 1] + V[11] * V[r * 3 + 2]);
            for (auto &[wk, kb] : _fs.kelp_water)
                if (cam[1] < kb[4] - 2 && cam[0] > kb[0] && cam[0] < kb[2] && cam[2] > kb[1] && cam[2] < kb[3]) {
                    kb[0] = std::min(kb[0], cam[0] - 350); kb[1] = std::min(kb[1], cam[2] - 350);
                    kb[2] = std::max(kb[2], cam[0] + 350); kb[3] = std::max(kb[3], cam[2] + 350);
                    break;
                }
        }
        // a player swimming under a surface already known: the surface reaches over him (looking down
        // at the seabed, its far parts never drawn, the seabed out there was not "under water")
        for (int i = 0; i < 4; ++i) {
            const float *pp = hp->players[i];
            if (pp[3] < 1.5f || pp[3] > 2.5f) continue;   // (w 2: in the water)
            for (auto &[wk, kb] : _fs.kelp_water)
                if (pp[1] < kb[4]) {
                    kb[0] = std::min(kb[0], pp[0] - 60); kb[1] = std::min(kb[1], pp[2] - 60);
                    kb[2] = std::max(kb[2], pp[0] + 60); kb[3] = std::max(kb[3], pp[2] + 60);
                    break;
                }
        }
        while (_fs.kelp_water.size() > 16) _fs.kelp_water.erase(_fs.kelp_water.begin());
        if ([] { static const bool on = std::getenv("SM64DS_KELP_TRACE") != nullptr; return on; }() && hp->frame % 100 == 0)
            for (const auto &[wk, kb] : _fs.kelp_water) std::fprintf(stderr, "kelpwater %u: y %.0f x %.0f..%.0f z %.0f..%.0f (game units)\n", hp->frame, kb[4] * 8, kb[0] * 8, kb[2] * 8, kb[1] * 8, kb[3] * 8);
    }
}

// The lamps, flames and lava that light the scene.
void SceneBuild::find_lights() {
    _fs.lights.clear();
    for (const auto &[k, l] : light_cell) {   // the nearest 24
        const bool lamp = l[4] > 0.5f;
        // w of the colour: a lamp's flicker -- 1 + its own phase (0 none: lava's broad glow)
        const float phase = (float)((k * 0x9E3779B97F4A7C15ull) >> 40) / 16777216.0f;
        // (indoors a lamp lights more of the room about it: it is the room's light)
        // a lamp's centre a little out from the wall it hangs on, along its faces' normal: rays to it
        // from below (the door under it) slid along the wall and met it
        float out[3] = {0, 0, 0};
        if (lamp) {
            const float nl = std::sqrt(l[5] * l[5] + l[6] * l[6] + l[7] * l[7]);
            if (nl > 1e-3f) for (int j = 0; j < 3; ++j) out[j] = l[5 + j] / nl * 4.0f;
        }
        std::array<float, 8> L{l[0] / l[3] + out[0], l[1] / l[3] + out[1], l[2] / l[3] + out[2], lamp ? (_fs.lamp_lit ? 80.0f : 42.0f) : 110.0f,
                               lamp ? 0.95f : 0.85f, lamp ? 0.62f : 0.32f, lamp ? 0.3f : 0.08f, lamp && g_set.ambience ? 1.0f + phase : 0.0f};
        _fs.lights.push_back(L);
    }
    std::sort(_fs.lights.begin(), _fs.lights.end(), [](const auto &a, const auto &b) {
        return a[0] * a[0] + a[1] * a[1] + a[2] * a[2] < b[0] * b[0] + b[1] * b[1] + b[2] * b[2];
    });
    if (_fs.lights.size() > 24) _fs.lights.resize(24);
    if ([] { static const bool on = std::getenv("SM64DS_LIGHT_TRACE") != nullptr; return on; }() && hp->frame % (std::getenv("SM64DS_LIGHT_EVERY") ? std::atoi(std::getenv("SM64DS_LIGHT_EVERY")) : 50) == 0) {   // debugging
        int lamps = 0;
        for (const auto &L : _fs.lights) lamps += L[3] < 60;
        std::fprintf(stderr, "lights %u: stage %u area %d: %zu (%d lamps or flames)", hp->frame, hp->sublevel, hp->area, _fs.lights.size(), lamps);
        for (size_t i = 0; i < std::min<size_t>(_fs.lights.size(), 24); ++i) {   // (the world, game units)
            const float *V = _fx_view;
            const float d[3] = {_fs.lights[i][0] - V[9], _fs.lights[i][1] - V[10], _fs.lights[i][2] - V[11]};
            float w[3];
            for (int r = 0; r < 3; ++r) w[r] = 8 * (d[0] * V[r * 3] + d[1] * V[r * 3 + 1] + d[2] * V[r * 3 + 2]);
            std::fprintf(stderr, " [%.0f %.0f %.0f r%.0f]", w[0], w[1], w[2], _fs.lights[i][3]);
        }
        std::fprintf(stderr, "\n");
    }
}

// The lava's embers, bubbles and glow.
void SceneBuild::place_lava() {
    _fs.lava_cells.clear();
    _fs.lava_glow.clear();
    for (const auto &[cell, v] : glow22) {   // lava with nothing flat just over it: open, it glows
        if (v[0] < -1e8f || (v[1] > v[0] + 1.0f && v[1] < v[0] + 90.0f)) continue;
        const int gx = (int)(int32_t)(uint32_t)(cell >> 32), gz = (int)(int32_t)(uint32_t)cell;
        _fs.lava_glow.insert(_fs.lava_glow.end(), {(gx + 0.5f) * 22.0f, (gz + 0.5f) * 22.0f, v[0]});
    }
    for (int falls = 0; falls < 2; ++falls) {   // the pools' cells first (_fs.lava_pools of them: bubbles and spurts), then the falls'
        for (const auto &[cell, c] : lava) {   // where in each cell the lava is; a seed from the cell itself
            if (_fs.lava_cells.size() >= 4 * 1024) break;
            if ((cell >> 63) != (uint64_t)falls) continue;
            uint32_t seed = (uint32_t)(cell * 0x9E3779B97F4A7C15ull >> 32);
            float fs;
            std::memcpy(&fs, &seed, 4);
            _fs.lava_cells.insert(_fs.lava_cells.end(), {c[0] / c[3], c[1] / c[3], c[2] / c[3], fs});
        }
        if (!falls) _fs.lava_pools = _fs.lava_cells.size() / 4;
    }
}

// Big Boo's Haunt's storm: indoors (no rain) when ceilings lie over the camera
void SceneBuild::find_roofs() {
    const float *V = _fx_view;
    float cam[3];
    for (int r = 0; r < 3; ++r) cam[r] = -(V[9] * V[r * 3] + V[10] * V[r * 3 + 1] + V[11] * V[r * 3 + 2]);
    int over = 0;
    for (const auto &[cell, c] : ceil_cells)
        if (c[1] > cam[1] && c[1] < cam[1] + 90 && std::hypot(c[0] - cam[0], c[2] - cam[2]) < 130) ++over;
    _fs.storm_indoors = over >= 4 || _fs.indoor_area;   // (the mansion: an area indoors)
    if (_fs.storm_indoors) { _fs.view_indoors_here = true; if (lead) g_view_indoors = true; }
    // the roofs round the camera, for the rain: each cell's highest solid surface (the ray tracer's
    // triangles, walls aside), and a drop under one is not drawn -- the rain fell through the
    // shed's roof onto its floor (the ceiling test above takes only the mansion's big rooms)
    _fs.roof.clear(); _fs.roof_over = false;
    static const bool no_roof = std::getenv("SM64DS_NO_ROOF") != nullptr;   // debugging: the rain everywhere, as before
    if (g_set.ambience && in.weather_stage == 12 && !no_roof) {
        const int n = 72;
        const float C = 6.0f, x0 = std::floor((cam[0] - n * C / 2) / C) * C, z0 = std::floor((cam[2] - n * C / 2) / C) * C;
        _fs.roof.assign(4 + n * n, -1e9f);
        _fs.roof[0] = x0; _fs.roof[1] = z0; _fs.roof[2] = C; _fs.roof[3] = (float)n;
        float *H = _fs.roof.data() + 4;
        for (size_t q = 0; q + 8 < _fs.rt_verts.size(); q += 9) {
            float W[3][3];
            for (int k = 0; k < 3; ++k) {
                const float d[3] = {_fs.rt_verts[q + k * 3] - V[9], _fs.rt_verts[q + k * 3 + 1] - V[10], _fs.rt_verts[q + k * 3 + 2] - V[11]};
                for (int r = 0; r < 3; ++r) W[k][r] = d[0] * V[r * 3] + d[1] * V[r * 3 + 1] + d[2] * V[r * 3 + 2];
            }
            const float det = (W[1][2] - W[2][2]) * (W[0][0] - W[2][0]) + (W[2][0] - W[1][0]) * (W[0][2] - W[2][2]);
            if (std::fabs(det) < 1e-3f) continue;   // a wall, edge on from above
            const int i0 = std::max(0, (int)std::ceil((std::min({W[0][0], W[1][0], W[2][0]}) - x0) / C - 0.5f));
            const int i1 = std::min(n - 1, (int)std::floor((std::max({W[0][0], W[1][0], W[2][0]}) - x0) / C - 0.5f));
            const int j0 = std::max(0, (int)std::ceil((std::min({W[0][2], W[1][2], W[2][2]}) - z0) / C - 0.5f));
            const int j1 = std::min(n - 1, (int)std::floor((std::max({W[0][2], W[1][2], W[2][2]}) - z0) / C - 0.5f));
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i) {
                    const float px = x0 + (i + 0.5f) * C, pz = z0 + (j + 0.5f) * C;
                    const float l0 = ((W[1][2] - W[2][2]) * (px - W[2][0]) + (W[2][0] - W[1][0]) * (pz - W[2][2])) / det;
                    const float l1 = ((W[2][2] - W[0][2]) * (px - W[2][0]) + (W[0][0] - W[2][0]) * (pz - W[2][2])) / det;
                    if (l0 < 0 || l1 < 0 || l0 + l1 > 1) continue;
                    const float y = l0 * W[0][1] + l1 * W[1][1] + (1 - l0 - l1) * W[2][1];
                    H[j * n + i] = std::max(H[j * n + i], y);
                }
        }
        const int ci = (int)((cam[0] - x0) / C), cj = (int)((cam[2] - z0) / C);
        if (ci >= 0 && ci < n && cj >= 0 && cj < n) _fs.roof_over = H[cj * n + ci] > cam[1] + 1.0f;
        if ([] { static const bool on = std::getenv("SM64DS_ROOF_TRACE") != nullptr; return on; }() && hp->frame % 25 == 0) {   // debugging
            const float *pp = hp->players[0];
            const int pi = (int)((pp[0] - x0) / C), pj = (int)((pp[2] - z0) / C);
            const float over = pi >= 0 && pi < n && pj >= 0 && pj < n ? H[pj * n + pi] - pp[1] : -1e9f;
            std::fprintf(stderr, "roof %u: over the camera %d, highest over the player %.1f above him\n", hp->frame, (int)_fs.roof_over, over);
        }
    }
    if ([] { static const bool on = std::getenv("SM64DS_CPU_TRACE") != nullptr; return on; }() && cave) std::fprintf(stderr, "storm %u: %d ceiling cells over the camera, %zu ceilings, %zu floors\n", hp->frame, over, ceil_cells.size(), floor_cells.size());
}

// The caves' mist and drips, and the dust in the light shafts.
void SceneBuild::place_cave_effects() {
    _fs.mist_cells.clear();
    _fs.drip_cells.clear();
    _fs.mote_cells.clear();
    if (cave & 1)
        for (const auto &[cell, c] : floor_cells) _fs.mist_cells.insert(_fs.mist_cells.end(), {c[0], c[1], c[2], seed_of(cell, 0x9E3779B97F4A7C15ull)});
    if (cave & 2) {   // a drip: a ceiling cell with a floor under it (the floor cells are finer: the one at its middle)
        if (_fs.cave_stage != (int)hp->sublevel) { _fs.cave_ceil.clear(); _fs.cave_floor.clear(); _fs.cave_stage = (int)hp->sublevel; }
        for (const auto &[cell, c] : ceil_cells)
            if (_fs.cave_ceil.size() < 4000) _fs.cave_ceil[cell] = c;
        for (const auto &[cell, c] : floor_cells)
            if (_fs.cave_floor.size() < 8000) _fs.cave_floor[cell] = c;
        const float *V = _fx_view;
        float cam[3];
        for (int r = 0; r < 3; ++r) cam[r] = -(V[9] * V[r * 3] + V[10] * V[r * 3 + 1] + V[11] * V[r * 3 + 2]);
        for (const auto &[cell, c] : _fs.cave_ceil) {
            if (std::hypot(c[0] - cam[0], c[2] - cam[2]) > 260 || _fs.drip_cells.size() >= 8 * 400) continue;
            const int gx = (int)std::floor(c[0] / 48), gz = (int)std::floor(c[2] / 48);
            auto f = _fs.cave_floor.find((uint64_t)(uint32_t)gx << 32 | (uint32_t)gz);
            if (f == _fs.cave_floor.end() || c[1] - f->second[1] < 20) continue;
            _fs.drip_cells.insert(_fs.drip_cells.end(), {c[0], c[1], c[2], seed_of(cell, 0xC2B2AE3D27D4EB4Full), f->second[1], 0, 0, 0});
        }
    }
    for (const auto &[cell, c] : motes) _fs.mote_cells.insert(_fs.mote_cells.end(), {c[0], c[1], c[2], seed_of(cell, 0x165667B19E3779F9ull)});
}

// Mushrooms: here and there on a cave's floor, a clump of three to seven -- a stem, a domed
// cap, gills beneath -- their light baked into their colours; in Hazy Maze Cave one clump in
// four glows a faint teal. Placed by the floor's cells (the same every time it is seen).
void SceneBuild::grow_mushrooms() {
    if (!(cave & 4)) return;
    const float *V = _fx_view;
    const float Lw[3] = {-0.35f, 0.85f, 0.4f};
    Batch mb{0, 0, 0, false, true, (uint32_t)_fs.verts.size(), 0, 1, 1, 0, 0, 0, false, 0};
    auto put = [&](const float *w, const float *n, const float *col, bool glow) {
        V3 o{};
        float e[3];
        for (int c = 0; c < 3; ++c) e[c] = w[0] * V[c] + w[1] * V[3 + c] + w[2] * V[6 + c] + V[9 + c];
        float cl[4];
        for (int c = 0; c < 4; ++c) cl[c] = hp->proj[c] * e[0] + hp->proj[4 + c] * e[1] + hp->proj[8 + c] * e[2] + hp->proj[12 + c];
        o.clip[0] = cl[0] * xscale; o.clip[1] = clip_y(cl[1], cl[3], yscale, yshift); o.clip[2] = (cl[2] + cl[3]) * 0.5f; o.clip[3] = cl[3];
        const float diff = std::max(0.0f, n[0] * Lw[0] + n[1] * Lw[1] + n[2] * Lw[2]);
        const float k = glow ? 1.0f : 0.45f + 0.65f * diff;
        for (int c = 0; c < 3; ++c) o.color[c] = col[c] * k;
        o.color[3] = 1;
        o.eye[0] = e[0]; o.eye[1] = e[1]; o.eye[2] = e[2]; o.eye[3] = 1;
        for (int c = 0; c < 3; ++c) o.normal[c] = n[0] * V[c] + n[1] * V[3 + c] + n[2] * V[6 + c];
        o.dif[0] = o.dif[1] = o.dif[2] = 1; o.amb[0] = o.amb[1] = o.amb[2] = 1;
        _fs.verts.push_back(o);
        _fs.rt_verts.insert(_fs.rt_verts.end(), e, e + 3);
        if (_fs.rt_verts.size() % 9 == 0) {
            uint32_t mc = 0;
            for (int c = 0; c < 3; ++c) mc |= (uint32_t)std::lround(std::clamp(o.color[c], 0.0f, 1.0f) * 255) << (16 - 8 * c);
            while (_fs.rt_cols.size() < _fs.rt_verts.size() / 9) _fs.rt_cols.push_back(mc);
        }
        ++mb.count;
    };
    auto hashf = [](uint64_t h, uint32_t i) {
        uint64_t z = h + 0x9E3779B97F4A7C15ull * (i + 1);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return (float)((z ^ (z >> 31)) >> 40) / 16777216.0f;
    };
    const bool glowing_stage = in.weather_stage == 13;
    int clumps = 0;
    // not in the water: a cell under a surface drawn this frame, or under one of the stage's
    // water surfaces seen so far (from below, or with the surface out of view, the pool's bed)
    auto under_water = [&](uint64_t cell, const std::array<float, 3> &c) {
        static const bool anywhere = std::getenv("SM64DS_SHROOM_ANYWHERE") != nullptr;   // debugging: the old placing
        if (anywhere) return false;
        if (wet_cells.count(cell)) return true;
        for (const auto &bx : _fs.water_boxes)
            if (c[1] < bx[4] + 1 && c[0] > bx[0] - 4 && c[0] < bx[2] + 4 && c[2] > bx[1] - 4 && c[2] < bx[3] + 4) return true;
        for (const auto &[wk, bx] : _fs.kelp_water)
            if (c[1] < bx[4] + 1 && c[0] > bx[0] - 4 && c[0] < bx[2] + 4 && c[2] > bx[1] - 4 && c[2] < bx[3] + 4) return true;
        return false;
    };
    static const bool shroom_trace = std::getenv("SM64DS_SHROOM_TRACE") != nullptr;   // debugging
    int wet_skipped = 0;
    for (const auto &[cell, c] : floor_cells) {
        if (hashf(cell, 0) > 0.22f || clumps >= 60) continue;
        if (under_water(cell, c)) { ++wet_skipped; continue; }
        ++clumps;
        const bool glow = glowing_stage && hashf(cell, 1) < 0.25f;
        const int n = 3 + (int)(hashf(cell, 2) * 5);
        const float ang0 = hashf(cell, 3) * 6.2832f;
        for (int m = 0; m < n; ++m) {
            const float a = ang0 + m * 2.4f, rr = 1.2f + 3.2f * hashf(cell, 10 + m);
            const float bx = c[0] + std::cos(a) * rr, bz = c[2] + std::sin(a) * rr, by = c[1] - 0.6f;
            const float sz = (0.6f + 0.8f * hashf(cell, 20 + m) * (m == 0 ? 1.5f : 1.0f)) * 1.8f;   // the first the biggest
            const float sh = 2.4f * sz, sr = 0.32f * sz, cr = 1.25f * sz, ch = 0.75f * sz;
            const float lean_x = (hashf(cell, 30 + m) - 0.5f) * 0.5f * sh, lean_z = (hashf(cell, 40 + m) - 0.5f) * 0.5f * sh;
            const uint32_t pick = (uint32_t)(hashf(cell, 4) * 3);
            static const float caps[3][3] = {{0.62f, 0.42f, 0.28f}, {0.72f, 0.3f, 0.2f}, {0.78f, 0.66f, 0.46f}};
            const float teal[3] = {0.45f, 1.45f, 1.25f}, stem[3] = {0.86f, 0.82f, 0.72f}, gills[3] = {0.62f, 0.55f, 0.47f};
            const float *capc = glow ? teal : caps[pick];
            const int S = 8;
            const float tx = bx + lean_x, tz = bz + lean_z, ty = by + sh;   // the stem's top, the cap's middle
            for (int q = 0; q < S; ++q) {   // the stem: a tapering six... eight-sided tube
                const float a0 = 6.2832f * q / S, a1 = 6.2832f * (q + 1) / S;
                const float p00[3] = {bx + std::cos(a0) * sr * 1.2f, by, bz + std::sin(a0) * sr * 1.2f}, p01[3] = {bx + std::cos(a1) * sr * 1.2f, by, bz + std::sin(a1) * sr * 1.2f};
                const float p10[3] = {tx + std::cos(a0) * sr, ty, tz + std::sin(a0) * sr}, p11[3] = {tx + std::cos(a1) * sr, ty, tz + std::sin(a1) * sr};
                const float n0[3] = {std::cos(a0), 0, std::sin(a0)}, n1[3] = {std::cos(a1), 0, std::sin(a1)};
                put(p00, n0, stem, false); put(p10, n0, stem, false); put(p01, n1, stem, false);
                put(p01, n1, stem, false); put(p10, n0, stem, false); put(p11, n1, stem, false);
            }
            const int RINGS = 3;   // the cap: a dome over the stem's top, its rim a little below
            auto cap_pt = [&](int ring, float a, float *o, float *nn) {
                const float phi = 1.5708f * ring / RINGS;   // 0 the top .. pi/2 the rim
                const float r = std::sin(phi) * cr, y = std::cos(phi) * ch;
                o[0] = tx + std::cos(a) * r; o[1] = ty - 0.25f * ch + y; o[2] = tz + std::sin(a) * r;
                nn[0] = std::cos(a) * std::sin(phi); nn[1] = std::cos(phi); nn[2] = std::sin(a) * std::sin(phi);
            };
            for (int ring = 0; ring < RINGS; ++ring)
                for (int q = 0; q < S; ++q) {
                    const float a0 = 6.2832f * q / S, a1 = 6.2832f * (q + 1) / S;
                    float p00[3], p01[3], p10[3], p11[3], n00[3], n01[3], n10[3], n11[3];
                    cap_pt(ring, a0, p00, n00); cap_pt(ring, a1, p01, n01); cap_pt(ring + 1, a0, p10, n10); cap_pt(ring + 1, a1, p11, n11);
                    put(p00, n00, capc, glow); put(p01, n01, capc, glow); put(p10, n10, capc, glow);
                    put(p10, n10, capc, glow); put(p01, n01, capc, glow); put(p11, n11, capc, glow);
                }
            const float down[3] = {0, -1, 0}, mid[3] = {tx, ty - 0.25f * ch, tz};
            for (int q = 0; q < S; ++q) {   // the gills: the cap's underside
                const float a0 = 6.2832f * q / S, a1 = 6.2832f * (q + 1) / S;
                const float r0[3] = {tx + std::cos(a0) * cr, ty - 0.25f * ch, tz + std::sin(a0) * cr}, r1[3] = {tx + std::cos(a1) * cr, ty - 0.25f * ch, tz + std::sin(a1) * cr};
                put(mid, down, gills, false); put(r1, down, gills, false); put(r0, down, gills, false);
            }
        }
    }
    if (shroom_trace && hp->frame % 50 == 0) std::fprintf(stderr, "shroom %u: %d clumps, %d in water skipped, %zu wet cells, %zu boxes\n", hp->frame, clumps, wet_skipped, wet_cells.size(), _fs.water_boxes.size() + _fs.kelp_water.size());
    if (mb.count) _fs.batches.push_back(mb);
}

// the fences' own vertex lists after the frame's (nothing is added to verts from here): their batches counted from there
void SceneBuild::place_fence_vertices() {
    _fs.fence_vat[0] = (uint32_t)_fs.verts.size();
    _fs.fence_vat[1] = _fs.fence_vat[0] + _fs.fence_vn[0];
    for (Batch &b : _fs.batches) if (b.fblock) { b.first += _fs.fence_vat[b.fblock - 1]; b.fblock = 0; }
}

// The ambient sound's levels (g_amb): what is about the camera this frame (player 1's)
void SceneBuild::set_ambient_sound() {
    if (!lead) return;
    const float *V = _fx_view;
    float cam[3];
    for (int r = 0; r < 3; ++r) cam[r] = -(V[9] * V[r * 3] + V[10] * V[r * 3 + 1] + V[11] * V[r * 3 + 2]);
    const bool on = g_set.ambience && hp->play;
    const int st = in.weather_stage, wx = stage_weather(st);
    // the rain's sound: a recording (sounds/rain); a synthesised one sounded rough
    static const bool rain_loaded = (load_rain_recording(), load_thunder_recordings(), true);
    (void)rain_loaded;
    g_amb.rain = on && st == 12 && !g_amb.rec[0].empty() ? 1.0f : 0.0f;   // (the synthesised one stays off)
    if (on && st == 12) {   // the lightning's thunder: queued once per strike -- a near one (strong) loud and soon, a far one later and rolling
        static double last_strike = -1;
        const double tt = hp->frame / DS_HZ, start = storm_last_strike(tt);
        if (start > 0 && start != last_strike && tt - start < 0.5) {
            last_strike = start;
            const uint32_t hs = (uint32_t)(start * 1000.0) * 2246822519u;
            const float amp = 0.45f + 0.55f * ((hs >> 9) & 0xFFFF) / 65535.0f;
            const float delay = 0.03f;   // the clap with the strike (heard as it hits)
            g_amb.queue_clap((int64_t)(delay * 32768.0f), amp);   // (indoors muffled as it plays: thunder_muffle)
        }
    }
    g_amb.rain_muffle = _fs.storm_indoors ? 1.0f : _fs.roof_over ? 0.6f : 0.0f;
    static const bool force_in = std::getenv("SM64DS_STORM_INDOORS") != nullptr;   // testing: the storm heard from inside
    g_amb.thunder_muffle = _fs.storm_indoors || force_in ? 1.0f : 0.0f;   // (under the shed's roof: drumming on it, half muffled)
    g_amb.wind = on && (wx == 1 || wx == 2) ? 1.0f : on && st == 12 ? (_fs.storm_indoors ? 0.45f : 0.9f) : 0.0f;   // (the storm's: gusts round the mansion)
    g_amb.wind_dry = wx == 2 ? 1.0f : 0.0f;
    float lava_d = 1e9f;
    for (size_t i = 0; i + 3 < _fs.lava_cells.size(); i += 4)
        lava_d = std::min(lava_d, std::hypot(_fs.lava_cells[i] - cam[0], std::hypot(_fs.lava_cells[i + 1] - cam[1], _fs.lava_cells[i + 2] - cam[2])));
    g_amb.lava = on ? 1.0f - std::clamp((lava_d - 60.0f) / 340.0f, 0.0f, 1.0f) : 0.0f;
    float drip_d = 1e9f;
    for (size_t i = 0; i + 7 < _fs.drip_cells.size(); i += 8)
        drip_d = std::min(drip_d, std::hypot(_fs.drip_cells[i] - cam[0], _fs.drip_cells[i + 2] - cam[2]));
    g_amb.drips = on ? 1.0f - std::clamp((drip_d - 60.0f) / 200.0f, 0.0f, 1.0f) : 0.0f;
    g_amb.duck = hp->talking || hp->tl_pause || hp->menu_input ? 0.4f : 1.0f;   // with the game's music (Ambience::duck)
}

// The powder blown off soft ground.
void SceneBuild::place_drift() {
    _fs.drift_cells.clear();
    for (const auto &[cell, c] : drift) {
        uint32_t seed = (uint32_t)(cell * 0xC2B2AE3D27D4EB4Full >> 32);
        float fs;
        std::memcpy(&fs, &seed, 4);
        _fs.drift_cells.insert(_fs.drift_cells.end(), {c[0], c[1], c[2], fs});
    }
}

}  // namespace scene
