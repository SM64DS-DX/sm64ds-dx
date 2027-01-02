// The scene build's set-up (scene_build.h): what this frame's stage, players, shadows and ground are, worked out before
// its triangles are gone through.
#include "core/scene/scene_build.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <memory>
#include <mutex>
#include "core/app/session.h"
#include "core/audio/acoustics.h"
#include "core/audio/audio.h"
#include "core/ds.h"
#include "core/game/guest.h"
#include "core/game/step.h"
#include "core/pack/pack.h"
#include "core/scene/level_look.h"
#include "core/settings/settings.h"
#include "game_guest.h"

using namespace sound;
using namespace pack;

namespace scene {

// players settled into snow or sand: their models lowered by that much (the floor hides the
// soles for real, and their own contact shadows go down with them) -- a player's triangles:
// a character sheet's (a per-texel material map) all within a cylinder about where they stand
void SceneBuild::settle_players() {
    bool any = false;
    for (float d : _fs.sink_depth) any |= d > 0.01f;
    std::memset(_fs.feet, 0, sizeof _fs.feet);
    std::memcpy(_fs.feet_id, _fs.subj_id, sizeof _fs.feet_id);
    std::vector<std::array<float, 2>> sole[NS];   // each subject's model's points near the ground: their soles
    if (any && g_set.ambience) {
        const float *V = _fx_view;
        _fs.sunk.assign(t, t + tri_count);
        const HiresTex *tl2 = reinterpret_cast<const HiresTex *>(_gsnap.at(hp->texs));
        (void)tl2;
        // Each character triangle goes down with the nearest settled subject whose cylinder holds
        // it whole -- and only if every triangle of its texture about that subject fits there too:
        // a model is lowered whole or not at all. (Triangle by triangle, what a player carries --
        // the baby penguin at his face, its lower half inside his cylinder -- was torn apart, its
        // lower parts lowered and the rest not.)
        const size_t nsunk = _fs.sunk.size();
        std::vector<int> sunk_best(nsunk, -1);
        std::unordered_set<uint64_t> sunk_bad;   // (subject, texture key): some of it sticks out of the cylinder
        for (size_t ti = 0; ti < nsunk; ++ti) {
            const HiresTri &tr = _fs.sunk[ti];
            if (tr.tex == ~0u || tr.tex >= keys.size() || !_fs.matid_keys.count(keys[tr.tex])) continue;   // a character's sheet
            float W3[3][3];
            for (int k = 0; k < 3; ++k) {
                const float e[3] = {tr.ex[k] - V[9], tr.ey[k] - V[10], tr.ez[k] - V[11]};
                for (int r = 0; r < 3; ++r) W3[k][r] = e[0] * V[r * 3] + e[1] * V[r * 3 + 1] + e[2] * V[r * 3 + 2];
            }
            // the nearest settled subject whose cylinder holds the whole triangle
            const float cx = (W3[0][0] + W3[1][0] + W3[2][0]) / 3, cz = (W3[0][2] + W3[1][2] + W3[2][2]) / 3;
            int best = -1;
            float bd = 1e9f;
            for (int i = 0; i < NS; ++i) {
                if (_fs.sink_depth[i] <= 0.01f) continue;
                const float *pp = _fs.subj_at[i], R = pp[3], Hh = i < 4 ? 30.0f : 60.0f;
                bool in = true;
                for (int k = 0; k < 3 && in; ++k)
                    in = std::hypot(W3[k][0] - pp[0], W3[k][2] - pp[2]) < R && W3[k][1] > pp[1] - 3.0f && W3[k][1] < pp[1] + Hh;
                const float d = std::hypot(cx - pp[0], cz - pp[2]);
                if (in && d < bd) { bd = d; best = i; }
                if (!in && d < R) sunk_bad.insert((uint64_t)i << 56 ^ keys[tr.tex]);   // about this subject, yet not inside
            }
            sunk_best[ti] = best;
        }
        for (size_t ti = 0; ti < nsunk; ++ti) {
            HiresTri &tr = _fs.sunk[ti];
            const int best = sunk_best[ti];
            if (best < 0 || sunk_bad.count((uint64_t)best << 56 ^ keys[tr.tex])) continue;
            float W3[3][3];
            for (int k = 0; k < 3; ++k) {
                const float e[3] = {tr.ex[k] - V[9], tr.ey[k] - V[10], tr.ez[k] - V[11]};
                for (int r = 0; r < 3; ++r) W3[k][r] = e[0] * V[r * 3] + e[1] * V[r * 3 + 1] + e[2] * V[r * 3 + 2];
            }
            for (int i = best; i >= 0; i = -1) {
                const float *pp = _fs.subj_at[i];
                for (int k = 0; k < 3; ++k)
                    if (W3[k][1] < pp[1] + 0.7f && sole[i].size() < 4096) sole[i].push_back({W3[k][0], W3[k][2]});
                const float d = _fs.sink_depth[i];
                for (int k = 0; k < 3; ++k) {   // down in the world, in eye space; projected again
                    tr.ex[k] -= d * V[3]; tr.ey[k] -= d * V[4]; tr.ez[k] -= d * V[5];
                    float cl[4];
                    for (int c = 0; c < 4; ++c) cl[c] = hp->proj[c] * tr.ex[k] + hp->proj[4 + c] * tr.ey[k] + hp->proj[8 + c] * tr.ez[k] + hp->proj[12 + c];
                    if (cl[3] <= 1e-4f) continue;
                    tr.x[k] = (cl[0] / cl[3] + 1.0f) * (DS_W / 2.0f);
                    tr.y[k] = (1.0f - cl[1] / cl[3]) * (DS_H / 2.0f);
                    tr.z[k] = (cl[2] / cl[3] + 1.0f) * 0.5f;
                    tr.w[k] = cl[3];
                }
                break;
            }
        }
        t = _fs.sunk.data();
        // each player's soles: their points split in two along the spread's long axis (left foot,
        // right foot), each an oriented oval from its points' spread
        for (int i = 0; i < NS; ++i) {
            auto &P = sole[i];
            if (P.size() < 8) continue;
            auto fit = [](const std::vector<std::array<float, 2>> &Q, float *o) {
                double mx = 0, mz = 0;
                for (auto &q : Q) { mx += q[0]; mz += q[1]; }
                mx /= Q.size(); mz /= Q.size();
                double sxx = 0, szz = 0, sxz = 0;
                for (auto &q : Q) { const double dx = q[0] - mx, dz = q[1] - mz; sxx += dx * dx; szz += dz * dz; sxz += dx * dz; }
                sxx /= Q.size(); szz /= Q.size(); sxz /= Q.size();
                const double ang = 0.5 * std::atan2(2 * sxz, sxx - szz);
                const double tr = sxx + szz, dt = std::sqrt(std::max(0.0, (sxx - szz) * (sxx - szz) / 4 + sxz * sxz));
                o[0] = (float)mx; o[1] = (float)mz; o[2] = (float)ang;
                o[3] = (float)std::sqrt(std::max(0.05, tr / 2 + dt)) * 1.35f;   // half length (about the points' reach: they lie on the shoe's surface)
                o[4] = (float)std::sqrt(std::max(0.03, tr / 2 - dt)) * 1.35f;   // half width
            };
            float all[5];
            fit(P, all);
            // split across the feet: perpendicular to the long axis of the pair
            const float ca = std::cos(all[2]), sa = std::sin(all[2]);
            std::vector<std::array<float, 2>> A, B;
            for (auto &q : P) ((q[0] - all[0]) * ca + (q[1] - all[1]) * sa < 0 ? A : B).push_back(q);
            // (the pair's long axis runs across the two feet when they stand apart; when they
            // are together it runs along them -- then both ovals are one: still a fit)
            if (A.size() >= 4 && B.size() >= 4) { fit(A, _fs.feet[i * 2]); fit(B, _fs.feet[i * 2 + 1]); }
            else fit(P, _fs.feet[i * 2]);
            if ([] { static const bool on = std::getenv("SM64DS_SINK_TRACE") != nullptr; return on; }())
                for (int f = 0; f < 2; ++f)
                    std::fprintf(stderr, "foot %u: subject %d #%d at %.1f %.1f angle %.2f half %.2f x %.2f (%zu points)\n", hp->frame, i, f,
                                 _fs.feet[i * 2 + f][0], _fs.feet[i * 2 + f][1], _fs.feet[i * 2 + f][2], _fs.feet[i * 2 + f][3], _fs.feet[i * 2 + f][4], P.size());
        }
    }
}

// an area indoors: one where the player stands under a roof nearly all the time (Big Boo's
// Haunt's mansion: the same stage as its yard, the sky still drawn behind the walls). There,
// no sun or moon -- its shadows were traced through whatever of the ceiling the game drew, part
// of the floor in them and part not -- but the DS's own shadows and an indoor light, as in the
// castle. Sampled every few frames from the ray tracer's solid triangles (last frame's, before they are cleared).
void SceneBuild::find_indoor_area() {
    const int ak = (int)hp->sublevel * 256 + (hp->area + 1);
    auto &cnt = _fs.area_roof[ak];
    if (hp->play && hp->frame % 2 == 0 && !_fs.rt_verts.empty() && hp->players[0][3] > 0) {
        const float *V = _fx_view;
        float cam[3];
        for (int r = 0; r < 3; ++r) cam[r] = -(V[9] * V[r * 3] + V[10] * V[r * 3 + 1] + V[11] * V[r * 3 + 2]);
        const float *pp = hp->players[0];
        // the highest solid surface over (x, z), above y + lift (-1e9 none)
        auto over = [&](float x, float z, float y, float lift) {
            float best = -1e9f;
            for (size_t q = 0; q + 8 < _fs.rt_verts.size(); q += 9) {   // (last frame's, eye space: into the world)
                float W[3][3];
                for (int k = 0; k < 3; ++k) {
                    const float d[3] = {_fs.rt_verts[q + k * 3] - V[9], _fs.rt_verts[q + k * 3 + 1] - V[10], _fs.rt_verts[q + k * 3 + 2] - V[11]};
                    for (int r = 0; r < 3; ++r) W[k][r] = d[0] * V[r * 3] + d[1] * V[r * 3 + 1] + d[2] * V[r * 3 + 2];
                }
                if (std::max({W[0][1], W[1][1], W[2][1]}) < y + lift) continue;
                const float det = (W[1][2] - W[2][2]) * (W[0][0] - W[2][0]) + (W[2][0] - W[1][0]) * (W[0][2] - W[2][2]);
                if (std::fabs(det) < 1e-3f) continue;
                const float l0 = ((W[1][2] - W[2][2]) * (x - W[2][0]) + (W[2][0] - W[1][0]) * (z - W[2][2])) / det;
                const float l1 = ((W[2][2] - W[0][2]) * (x - W[2][0]) + (W[0][0] - W[2][0]) * (z - W[2][2])) / det;
                if (l0 < 0 || l1 < 0 || l0 + l1 > 1) continue;
                const float h = l0 * W[0][1] + l1 * W[1][1] + (1 - l0 - l1) * W[2][1];
                if (h > y + lift) best = std::max(best, h);
            }
            return best;
        };
        // (30 view units over his feet: above his own head. The player only: the camera swings out
        // past a room's walls as it tilts)
        (void)cam;
        const bool under = over(pp[0], pp[2], pp[1], 30.0f) > -1e8f;
        cnt[0] += under ? 1.0f : 0.0f; cnt[1] += 1.0f;
        if (cnt[1] > 400) { cnt[0] *= 0.5f; cnt[1] *= 0.5f; }   // the recent ones count most
    }
    // (a new area decided in a fifth of a second or so; once indoors, it stays so unless the
    // player is mostly out from under a roof)
    static std::unordered_map<int, bool> was_of[4];   // (each renderer's own)
    bool &in = was_of[_split_index & 3][ak];
    in = cnt[1] >= 12 && cnt[0] >= (in ? 0.5f : 0.85f) * cnt[1];
    _fs.indoor_area = in;
    _fs.view_indoors_here = in;
    if (lead) g_view_indoors = in;
    if ([] { static const bool on = std::getenv("SM64DS_INDOOR_TRACE") != nullptr; return on; }() && hp->frame % 50 == 0)
        std::fprintf(stderr, "indoor %u: stage %u area %d, under a roof %.0f of %.0f -> %s (sky drawn here: %d)\n", hp->frame, hp->sublevel, hp->area, cnt[0], cnt[1], _fs.indoor_area ? "indoors" : "outdoors", (int)_fs.sky_areas.count(hp->sublevel));
}

// the picture's lists emptied (after find_indoor_area, which reads the last picture's solid triangles)
void SceneBuild::start_lists() {
    _fs.verts.clear();
    _fs.fence_vn[0] = _fs.fence_vn[1] = 0;
    _fs.fence_vat[0] = _fs.fence_vat[1] = 0;
    _fs.patches.clear();
    _fs.batches.clear();
    _fs.indices.clear();
    _fs.rt_verts.clear();
    _fs.rt_cols.clear();
    _fs.sky_sum[0] = _fs.sky_sum[1] = _fs.sky_sum[2] = _fs.sky_sum[3] = 0;
}

// What the stage has this frame: who stands in it, its weather, its caves, a sky.
// drawn lava, by world cell (44 units), for the embers; SM64DS_FX_LAVA_CLASS
// stands another material in for lava (testing away from the lava levels)
void SceneBuild::read_stage() {
    static const int lava_env = std::getenv("SM64DS_FX_LAVA_CLASS") ? std::atoi(std::getenv("SM64DS_FX_LAVA_CLASS")) : 5;
    lava_class = lava_env;
    _fs.lava_glow_stage = _fs.fx_have_lava;
    for (float &v : _fs.soft_under) v = -1e9f;
    // this frame's subjects: where they stand (view units), w their cylinder's radius (0 none)
    for (int i = 0; i < 4; ++i)
        if (hp->players[i][3] > 0.5f && hp->players[i][3] < 1.5f) { for (int k = 0; k < 3; ++k) subj[i][k] = hp->players[i][k]; subj[i][3] = 9.0f; }
    for (int i = 0; i < 16; ++i)
        if (hp->chars[i][3] != 0) { for (int k = 0; k < 3; ++k) subj[4 + i][k] = hp->chars[i][k]; subj[4 + i][3] = 20.0f; }
    for (auto &st : _fs.sink_tpl) st.have = false;
    sink_weather = g_set.ambience ? stage_weather(in.weather_stage) : 0;   // snow 1, desert sand 2
    for (int i = 0; i < NS; ++i) {
        for (int k = 0; k < 4; ++k) _fs.subj_now[i][k] = subj[i][k];
        _fs.subj_now[i][4] = i < 4 ? (float)(0xFF000000u | (uint32_t)i) : hp->chars[i - 4][3];
    }
    _fs.fx_have_lava = false;
    const int drift_weather = g_set.ambience ? stage_weather(in.weather_stage) : 0;
    drift_on = drift_weather == 1 || drift_weather == 2;   // blown powder: snow, sand
    cave = g_set.ambience ? stage_cave(in.weather_stage) : 0;
    cave_on = cave != 0;
    light_on = std::fabs(hp->lights[0][0]) + std::fabs(hp->lights[0][1]) + std::fabs(hp->lights[0][2]) > 0.01f;
    // ray-traced shadows replace the DS's blobs (Shadows: Ray traced), where the scene has a light
    // an area with a sky (once drawn there, kept: looking down hides it): the sun's ray-traced
    // shadows. Indoors there is no sun -- traced from one outside, the shadows came through
    // whatever of the roof the game drew this frame, and moved as the camera did -- so the
    // DS's own blobs there
    for (uint32_t i = 0; i < tri_count; ++i)
        if (t[i].tex != ~0u && material[t[i].tex] == 6) { _fs.sky_areas.insert(hp->sublevel); break; }
}

// An object standing between the camera and a player -- a tree, a post, a sign, an enemy -- fades whole to about a
// half (45%), easing in and out over a few frames (as modern third-person games do; it had been a
// cone thinned to a dither through it, with the silhouette on what was left). Big scenery (walls, cliffs, the
// ground: the stage's own, no actor) stays solid; the silhouette shows the player through it.
// Each object's triangles carry its actor's id (ntr/gx.cpp sm64ds_gx_obj, the material words' top bytes).
void SceneBuild::fade_blockers() {
    static const bool off = std::getenv("SM64DS_CONE_FADE") != nullptr;   // (the old cone and dither instead)
    struct OB { float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f}; };
    // (an actor that draws many things at once -- the castle grounds' trees, one actor for all -- is split into the
    //  clumps of its triangles, cells of 16 view units joined where they touch: each tree its own. A small actor, one
    //  piece, keeps its id as its key, so a walking enemy's fade carries on as it moves)
    std::unordered_map<uint64_t, OB> boxes;   // key: the actor's id, or (id, its clump's first cell) for a big one
    float pts[12][3];
    int np = 0;
    const float *V = _fx_view;
    static const bool test_cam = std::getenv("SM64DS_FADE_WITH_CAM") != nullptr;   // (test runs: with SM64DS_CAM too)
    if (!off && _hp.play && g_set.cam_style && !_hp.in_painting && !_hp.cam_scene && (!g_cam_override_on() || test_cam))
        for (int k = 0; k < 4; ++k) {
            const float *pp = _fs.draw_pl[k];
            if (pp[3] < 0.5f) continue;
            for (float up : {3.0f, 10.0f, 17.0f}) {   // (his feet, middle and head, view units)
                float *e = pts[np++];
                for (int c = 0; c < 3; ++c) e[c] = V[9 + c] + V[c] * pp[0] + V[3 + c] * (pp[1] + up) + V[6 + c] * pp[2];
            }
        }
    const double fade_t0 = plat::now();
    _fs.tri_fade_key.assign(np ? tri_count : 0, 0);
    if (np) {
        std::unordered_map<uint32_t, OB> whole;
        auto obj_of = [&](const HiresTri &q) -> uint32_t {
            const uint32_t obj = (q.dif >> 24) | ((q.amb >> 24) << 8);
            return !obj || (q.polyattr >> 30) == 1 || ((q.polyattr >> 4) & 3) == 3 ? 0u : obj;   // (no actor; a player's own; a shadow)
        };
        auto grow = [](OB &b, const HiresTri &q) {
            for (int k = 0; k < 3; ++k) {
                const float v3[3] = {q.ex[k], q.ey[k], q.ez[k]};
                for (int c = 0; c < 3; ++c) { b.lo[c] = std::min(b.lo[c], v3[c]); b.hi[c] = std::max(b.hi[c], v3[c]); }
            }
        };
        for (uint32_t i = 0; i < tri_count; ++i) if (const uint32_t o = obj_of(t[i])) grow(whole[o], t[i]);
        // the big ones' clumps: each triangle's cell (its middle, in the world), cells joined to their neighbours
        auto cell_of = [&](const HiresTri &q, int k) {   // (a corner's cell, in the world)
            int c3[3];
            const float d[3] = {q.ex[k] - V[9], q.ey[k] - V[10], q.ez[k] - V[11]};
            for (int r = 0; r < 3; ++r) c3[r] = (int)std::floor((d[0] * V[r * 3] + d[1] * V[r * 3 + 1] + d[2] * V[r * 3 + 2]) / 16.0f);
            return std::array<int, 3>{c3[0], c3[1], c3[2]};
        };
        auto ckey = [](uint32_t o, const std::array<int, 3> &c) {
            return (uint64_t)o << 48 ^ (uint64_t)(uint16_t)c[0] << 32 ^ (uint64_t)(uint16_t)c[1] << 16 ^ (uint64_t)(uint16_t)c[2];
        };
        std::unordered_map<uint64_t, uint64_t> parent;   // union-find over (actor, cell)
        std::function<uint64_t(uint64_t)> find = [&](uint64_t x) { uint64_t r = x; while (parent[r] != r) r = parent[r]; while (parent[x] != r) { const uint64_t n = parent[x]; parent[x] = r; x = n; } return r; };
        std::vector<uint64_t> tcell(tri_count, 0);
        for (uint32_t i = 0; i < tri_count; ++i) {
            const uint32_t o = obj_of(t[i]);
            if (!o) continue;
            const OB &wb = whole[o];
            if (std::max({wb.hi[0] - wb.lo[0], wb.hi[1] - wb.lo[1], wb.hi[2] - wb.lo[2]}) <= 80.0f) { _fs.tri_fade_key[i] = o; continue; }
            // (its three corners' cells joined -- a triangle is one piece -- and each to its touching neighbours: a tree's
            //  two halves, cards side by side, are one)
            for (int v = 0; v < 3; ++v) {
                const auto c = cell_of(t[i], v);
                const uint64_t k = ckey(o, c);
                if (v == 0) tcell[i] = k;
                if (parent.emplace(k, k).second)
                    for (int dx = -1; dx <= 1; ++dx) for (int dy = -1; dy <= 1; ++dy) for (int dz = -1; dz <= 1; ++dz) {
                        const uint64_t n = ckey(o, {c[0] + dx, c[1] + dy, c[2] + dz});
                        if (n != k && parent.count(n)) { const uint64_t a2 = find(k), b2 = find(n); if (a2 != b2) parent[std::max(a2, b2)] = std::min(a2, b2); }
                    }
                if (v) { const uint64_t a2 = find(tcell[i]), b2 = find(k); if (a2 != b2) parent[std::max(a2, b2)] = std::min(a2, b2); }
            }
        }
        for (uint32_t i = 0; i < tri_count; ++i) if (tcell[i]) _fs.tri_fade_key[i] = find(tcell[i]) | 1ull << 63;
        for (uint32_t i = 0; i < tri_count; ++i) if (_fs.tri_fade_key[i]) grow(boxes[_fs.tri_fade_key[i]], t[i]);
    }
    if (static const bool tr = std::getenv("SM64DS_FADE_TRACE") != nullptr; tr) {
        std::fprintf(stderr, "fade %u: %zu pieces, %d player points, %.3f ms\n", hp->frame, boxes.size(), np, (plat::now() - fade_t0) * 1e3);
        for (int p = 0; p < np; ++p) std::fprintf(stderr, "  player point %.0f %.0f %.0f\n", pts[p][0], pts[p][1], pts[p][2]);
        for (auto &[o, b] : boxes)
            std::fprintf(stderr, "  piece %016llx: x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f\n", (unsigned long long)o, b.lo[0], b.hi[0], b.lo[1], b.hi[1], b.lo[2], b.hi[2]);
    }
    std::unordered_set<uint64_t> hides;
    for (auto &[obj, b] : boxes) {
        if (std::max({b.hi[0] - b.lo[0], b.hi[1] - b.lo[1], b.hi[2] - b.lo[2]}) > 260.0f) continue;   // (too big to fade: a platform, a building)
        bool inside = false, hit = false;
        for (int p = 0; p < np && !inside; ++p) {
            const float *e = pts[p];
            bool in = true;
            for (int c = 0; c < 3; ++c) in = in && e[c] > b.lo[c] - 3 && e[c] < b.hi[c] + 3;
            inside = in;   // (what he stands in or on: not in front of him)
            // the line from the camera (the eye's origin) to this point through the box, grown a little
            float t0 = 0.02f, t1 = 0.98f;
            for (int c = 0; c < 3 && t0 <= t1; ++c) {
                const float lo = b.lo[c] - 1.5f, hi = b.hi[c] + 1.5f;
                if (std::fabs(e[c]) < 1e-6f) { if (0 < lo || 0 > hi) t1 = -1; continue; }
                float a0 = lo / e[c], a1 = hi / e[c];
                if (a0 > a1) std::swap(a0, a1);
                t0 = std::max(t0, a0); t1 = std::min(t1, a1);
            }
            hit = hit || t0 <= t1;
        }
        if (hit && !inside) hides.insert(obj);
    }
    // ease: toward 45% while in the way, back to whole after (a step a refresh -- a few frames; at 35% a green tree
    // over the green meadow was a faint haze)
    for (uint64_t o : hides) _fs.obj_fade.try_emplace(o, 1.0f);
    for (auto it = _fs.obj_fade.begin(); it != _fs.obj_fade.end();) {
        static const float low = std::getenv("SM64DS_FADE_TO") ? std::strtof(std::getenv("SM64DS_FADE_TO"), nullptr) : 0.45f;   // (testing)
        const float target = hides.count(it->first) ? low : 1.0f;
        it->second += std::clamp(target - it->second, -0.09f, 0.09f);
        it = it->second >= 0.999f && !hides.count(it->first) ? _fs.obj_fade.erase(it) : std::next(it);
    }
    if (static const bool tr = std::getenv("SM64DS_FADE_TRACE") != nullptr; tr && !_fs.obj_fade.empty()) {
        std::fprintf(stderr, "fade %u:", hp->frame);
        for (auto &[o, f] : _fs.obj_fade) std::fprintf(stderr, " %016llx=%.2f", (unsigned long long)o, f);
        std::fprintf(stderr, "\n");
    }
}

// The silhouette through walls, and the menus' star glow: the triangles they are drawn from.
void SceneBuild::gather_silhouette() {
    _fs.sil_tris.clear();   // the silhouette through walls: the players' own triangles (bit 30 alone), drawn filled
    _fs.sil_pieces.clear();
    _fs.sil_pn.clear();     // (a rounded one also as its pieces: emit_curved, below)
    _fs.sil_src.clear();    // (each player triangle's index in t: a rounded one's flat copy is dropped after the passes)
    _fs.sil_round.clear();
    sil_players = !in.menu_glow && (((g_set.silhouette || g_set.motion_blur || g_set.cannon_fx) && !hp->sil_off) || in.mg_glow);
    if (in.menu_glow) {   // the menus' gold stars (Display -> Menu star glow): the star select's star models (star_body04) and
                          // the star in the file boards' sheet (file_menu_*: the bottom left 24 texels square of 256)
        static const uint64_t kStar = 0x97ba38b0183cull;   // (pack keys' low 48 bits: f7dc97ba38b0183c; file_menu_U/I/G/S/F)
        static const uint64_t kBoards[] = {0x6a96c6c1538eull, 0x7dc9eefcd904ull, 0xc9f32c00a50aull, 0xec9e9b7e9fe2ull, 0x2bbaaf841b64ull};
        static const bool tr = std::getenv("SM64DS_MENU_STAR_TRACE") != nullptr;
        for (uint32_t i = 0; i < tri_count; ++i) {
            if (t[i].tex == ~0u || t[i].tex >= keys.size()) continue;
            const uint64_t k = keys[t[i].tex] & 0xFFFFFFFFFFFFull;   // (the pack's key's low 48 bits: the renderer's flags in the rest)
            const bool board = std::find(std::begin(kBoards), std::end(kBoards), k) != std::end(kBoards);
            bool star = k == kStar;
            if (board) {
                const float sw = t[i].tex * 2 + 1 < tsize.size() ? tsize[t[i].tex * 2] : 256, sh = t[i].tex * 2 + 1 < tsize.size() ? tsize[t[i].tex * 2 + 1] : 256;
                star = std::max({t[i].u[0], t[i].u[1], t[i].u[2]}) <= sw * 26 / 256 && std::min({t[i].v[0], t[i].v[1], t[i].v[2]}) >= sh * 228 / 256;
            }
            if (tr && (k == kStar || board))
                std::fprintf(stderr, "menu star %u: %016llx uv %.1f,%.1f %.1f,%.1f %.1f,%.1f size %.0f%s\n", hp->frame, (unsigned long long)k,
                             t[i].u[0], t[i].v[0], t[i].u[1], t[i].v[1], t[i].u[2], t[i].v[2], t[i].tex * 2 < tsize.size() ? tsize[t[i].tex * 2] : -1.0f, star ? " STAR" : "");
            if (!star) continue;
            // (where the main pass puts it -- the boards have their own viewports and projections: its screen
            //  place, already divided; w 2 the boards' star, 3 a star model, for sil_vs)
            auto put = [&](float x, float y, float z) {
                _fs.sil_tris.insert(_fs.sil_tris.end(), {(x / (DS_W / 2.0f) - 1.0f) * xscale, clip_y(1.0f - y / (DS_H / 2.0f), 1.0f, yscale, yshift),
                                                         std::clamp(z, 0.0f, 1.0f), board ? 2.0f : 3.0f});
            };
            if (!board) { for (int c = 0; c < 3; ++c) put(t[i].x[c], t[i].y[c], t[i].z[c]); continue; }
            // The boards' star is a picture on a clear square over the wood: its own shape is marked, not the square --
            // the carved letters' light edges, in the square above it, are as gold as the star, and drew specks of glow
            // that crawled along FILE as the board swayed. Its outline from its middle, in DS texels, a turn of 9 degrees
            // at a time from straight up round to straight down (the sheet's own, the same in the five languages; the
            // other half its mirror), a quarter texel in
            static const float kOut[21] = {8.26f, 7.48f, 6.46f, 5.62f, 5.26f, 5.50f, 6.18f, 7.16f, 8.30f, 7.98f, 6.50f,
                                           5.60f, 5.14f, 5.76f, 6.80f, 8.50f, 9.80f, 8.98f, 7.50f, 6.60f, 6.00f};
            const float du1 = t[i].u[1] - t[i].u[0], dv1 = t[i].v[1] - t[i].v[0], du2 = t[i].u[2] - t[i].u[0], dv2 = t[i].v[2] - t[i].v[0];
            const float det = du1 * dv2 - du2 * dv1;
            if (std::fabs(det) < 1e-4f) continue;
            const size_t ti = t[i].tex;
            const float su = ti * 2 + 1 < tsize.size() ? tsize[ti * 2] / 256 : 1, sv = ti * 2 + 1 < tsize.size() ? tsize[ti * 2 + 1] / 256 : 1;
            auto corner = [&](int k) {   // k -1 the middle, else the outline's k-th point of 40
                float u = 12.0f, v = 244.0f;
                if (k >= 0) {
                    const float r = kOut[k <= 20 ? k : 40 - k] - 0.25f, a = (float)k * (float)(M_PI / 20);
                    u += r * std::sin(a); v -= r * std::cos(a);
                }
                const float pu = u * su - t[i].u[0], pv = v * sv - t[i].v[0];
                const float b1 = (pu * dv2 - du2 * pv) / det, b2 = (du1 * pv - pu * dv1) / det, b0 = 1 - b1 - b2;
                // (the square's plane, its perspective kept: the places weighted by w)
                const float w0 = b0 * t[i].w[0], w1 = b1 * t[i].w[1], w2 = b2 * t[i].w[2], w = w0 + w1 + w2;
                const float q = std::fabs(w) > 1e-6f ? 1 / w : 0;
                put((w0 * t[i].x[0] + w1 * t[i].x[1] + w2 * t[i].x[2]) * q, (w0 * t[i].y[0] + w1 * t[i].y[1] + w2 * t[i].y[2]) * q,
                    (w0 * t[i].z[0] + w1 * t[i].z[1] + w2 * t[i].z[2]) * q);
            };
            for (int k = 0; k < 40; ++k) { corner(-1); corner(k); corner((k + 1) % 40); }
        }
    } else if (sil_players)   // (and the Bounce games' chosen Mario, marked the same: his glow;
                                                           //  none going into or out of a painting: the game hides him there)
        for (uint32_t i = 0; i < tri_count; ++i)
            if (sil_player(t[i].polyattr)) {
                for (int k = 0; k < 3; ++k) _fs.sil_tris.insert(_fs.sil_tris.end(), {t[i].ex[k], t[i].ey[k], t[i].ez[k], 1.0f});
                _fs.sil_src.push_back(i);
            }
}

// The stained-glass windows, for the light shafts through them.
void SceneBuild::gather_windows() {
    _fs.win_tris.clear();
    if (g_set.light_shafts) {   // Graphics -> Light shafts: the castle's stained-glass windows, daylight falling in through them
        // (pack keys' low 48 bits: peach_a_cus b37d5ec6ac211701 and peach_b_cus d8477526d24fa94d -- the 1st floor's,
        //  peach_cus64 4919aacea7c06ff3 -- the 2nd floor's, pr_peach 5148dca8d906b6b4 -- the playroom's)
        static const uint64_t kWindows[] = {0x5ec6ac211701ull, 0x7526d24fa94dull, 0xaacea7c06ff3ull, 0xdca8d906b6b4ull};
        for (uint32_t i = 0; i < tri_count; ++i) {
            if (t[i].tex == ~0u || t[i].tex >= keys.size()) continue;
            const uint64_t k = keys[t[i].tex] & 0xFFFFFFFFFFFFull;
            const auto w = std::find(std::begin(kWindows), std::end(kWindows), k);
            if (w == std::end(kWindows)) continue;
            for (int c = 0; c < 3; ++c) _fs.win_tris.insert(_fs.win_tris.end(), {t[i].ex[c], t[i].ey[c], t[i].ez[c]});
            _fs.win_tris.push_back((float)(w - std::begin(kWindows)));
        }
    }
}

// Which shadows this picture has: the DS's blobs, or real ones in their place.
void SceneBuild::choose_shadows() {
    const bool sunlit = _fs.sky_areas.count(hp->sublevel) != 0 && !_fs.indoor_area;
    _fs.lamp_lit = !sunlit;
    // (indoors, traced shadows from overhead take the blobs' place: flag 32)
    // (shadow mapped: the sun's own outdoors; indoors from maps of what stands overhead and round each lamp -- the
    // post passes's ism_kernel; "real = whatever the shadow setting says", blobs only with DS blobs)
    skip_blobs = (g_set.shadows == 1 && in.post_raytracing && (sunlit ? light_on : true)) || (g_set.shadows == 3 && (sunlit ? light_on : true));
    _fs.skip_blobs = skip_blobs;
}

// light shafts (class 7): which triangle edges are the sheet's outer edges
// (shared by no other shaft triangle), so the shader fades them out
void SceneBuild::find_shaft_edges() {
    if (_materials_on)
        for (uint32_t i = 0; i < tri_count; ++i)
            if (t[i].tex != ~0u && material[t[i].tex] == 7)
                for (int k = 0; k < 3; ++k) ++shaft_edges[edge_key(corner(t[i], k), corner(t[i], (k + 1) % 3))];
}

// What can grow here: grass, hedges, dry tufts, kelp.
// dry tufts: on the desert, the sand grows sparse clumps of dry grass (growGrass)
void SceneBuild::choose_growth() {
    tufts_on = g_set.grass && g_set.ambience && stage_weather(in.weather_stage) == 2;
    // seaweed on the seabeds (growGrass) -- natural ones only: the pack's sand and rock, in the sea and
    // lakes. Not in icy water (the snow stages), the sunken ship's dark hull (9), Wet-Dry World's
    // flooded town (21, its cobbled streets are "rock") or the Metal Cap cavern's shallow stream (33).
    // (Any unlit floor deep enough grew it: the castle moat's paving and concrete -- ship decks, dock walls, ice,
    // even the tops of a shark and a Cheep Cheep.)
    const int kst = (int)hp->sublevel;
    kelp_on = g_set.grass && g_set.ambience && stage_weather(kst) != 1 && kst != 9 && kst != 21 && kst != 33;
    // Can anything grow in this area? Checked against the frame's textures from the area's first frame until
    // one could (a grass or hedge texture, the desert's sand for tufts, a seabed for kelp), then on for the rest of
    // the area. Until then none of the grass's own work: its covers (every solid floor's, each frame) and the grass
    // and hedge lists. What else grow() keeps goes on (the trails, the prints, the petals). SM64DS_GRASS_AREA_ALL:
    // every area, as before (comparisons)
    if ((int)hp->sublevel != _fs.grow_area) { _fs.grow_area = (int)hp->sublevel; _fs.grow_here = false; }
    if (!_fs.grow_here && g_set.grass)
        for (const uint64_t k : keys)
            if (_fs.grass.grass_tex.count(k) || _fs.hedge_tex.count(k) || (tufts_on && _fs.soft_keys.count(k)) || (kelp_on && _fs.seabed_keys.count(k))) {
                _fs.grow_here = true;
                break;
            }
    static const bool grass_area_all = std::getenv("SM64DS_GRASS_AREA_ALL") != nullptr;
    grass_here = _fs.grow_here || grass_area_all;
    grass_on = g_set.grass && grass_here && (!_fs.grass.grass_tex.empty() || !_fs.hedge_tex.empty() || tufts_on || kelp_on);
}

// The ground's lists emptied: covers, fences, trees, the sun and moon; and whether the sky is over it.
void SceneBuild::start_ground() {
    sway_on = g_set.ambience && (!_fs.leaf_keys.empty() || !_fs.tree_keys.empty());
    _fs.tree_pts.clear();
    _fs.sun_eye[0] = _fs.sun_eye[1] = _fs.sun_eye[2] = _fs.sun_eye[3] = 0;
    _fs.moon_eye[0] = _fs.moon_eye[1] = _fs.moon_eye[2] = _fs.moon_eye[3] = 0;
    _fs.cover.clear();
    _fs.cover_part.clear();
    _fs.cover_key.clear();
    _fs.fence_strips.clear();
    static const bool flat_env = std::getenv("SM64DS_FLAT_FENCES") != nullptr;   // debugging: the DS's flat fences
    flat_fences = flat_env;
    sway_t = (float)std::fmod(hp->frame / DS_HZ, 3600.0);
    _fs.outdoors = false;
    for (uint32_t i = 0; i < tri_count && !_fs.outdoors; ++i) _fs.outdoors = t[i].tex != ~0u && material[t[i].tex] == 6;
    _fs.outdoors = _fs.outdoors && light_on && !_fs.indoor_area;
}

// The first-person look (player one's own model is not drawn), and the title menu's wrench.
void SceneBuild::find_own_view() {
    hide_wrench = touchless() && hp->hints == 1;   // (the title menu, one screen: below)
    if (const float *V = _fx_view, *pp = hp->players[0]; g_look_active && hp->play && pp[3] > 0.5f) {
        for (int c = 0; c < 3; ++c) look_mid[c] = V[9 + c] + V[c] * pp[0] + V[3 + c] * (pp[1] + 10.0f) + V[6 + c] * pp[2];
        look_hide = true;
    }
}

// a shadow mask's shadow: the ID of the next shadow polygon after it (DS order)
void SceneBuild::find_shadow_ids() {
    next_shadow_id.assign(tri_count, 63);
    for (int i = (int)tri_count - 1, sid = 63; i >= 0; --i) {
        const uint32_t pa = t[i].polyattr;
        if (((pa >> 4) & 3) == 3 && ((pa >> 24) & 63)) sid = (int)((pa >> 24) & 63);
        next_shadow_id[i] = (int8_t)sid;
    }
}

// the screen winding's sign against the eye-space facing (below: a near triangle's facing), from ordinary triangles
void SceneBuild::find_winding_sign() {
    int votes = 0;
    for (uint32_t q = 0; q < tri_count && std::abs(votes) < 8; ++q) {
        const HiresTri &o = t[q];
        if (std::min({o.w[0], o.w[1], o.w[2]}) < 2.0f) continue;
        const float ar = (o.x[1] - o.x[0]) * (o.y[2] - o.y[0]) - (o.y[1] - o.y[0]) * (o.x[2] - o.x[0]);
        if (std::fabs(ar) < 4.0f) continue;
        const float a0 = o.ex[1] - o.ex[0], a1 = o.ey[1] - o.ey[0], a2 = o.ez[1] - o.ez[0];
        const float b0 = o.ex[2] - o.ex[0], b1 = o.ey[2] - o.ey[0], b2 = o.ez[2] - o.ez[0];
        const float f = -((a1 * b2 - a2 * b1) * o.ex[0] + (a2 * b0 - a0 * b2) * o.ey[0] + (a0 * b1 - a1 * b0) * o.ez[0]);
        if (std::fabs(f) < 1e-4f) continue;
        votes += (ar > 0) == (f > 0) ? 1 : -1;
    }
    eye_wind_sign = votes > 0 ? 1.0f : votes < 0 ? -1.0f : 0.0f;
}

// how far a point is from a player's body line
float SceneBuild::seg_d(const float c[3], const BodySeg &g) {
    float ab[3], ac[3];
    for (int j = 0; j < 3; ++j) { ab[j] = g.b[j] - g.a[j]; ac[j] = c[j] - g.a[j]; }
    const float l2 = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
    const float tt = l2 > 1e-6f ? std::clamp((ac[0] * ab[0] + ac[1] * ab[1] + ac[2] * ab[2]) / l2, 0.0f, 1.0f) : 0.0f;
    float d2 = 0;
    for (int j = 0; j < 3; ++j) { const float e = ac[j] - ab[j] * tt; d2 += e * e; }
    return std::sqrt(d2);
}

// (that ID's triangles left out within ~100 game units of the body line -- his tail too. Not everything of that ID
//  near the camera: the castle's front doors share the players' ID, and the far one went, its fake outside showing)
float SceneBuild::body_d(const HiresTri &q) const {
    const float c[3] = { (q.ex[0] + q.ex[1] + q.ex[2]) / 3, (q.ey[0] + q.ey[1] + q.ey[2]) / 3, (q.ez[0] + q.ez[1] + q.ez[2]) / 3 };
    float best = 1e9f;
    for (int k = 0; k < nseg; ++k) best = std::min(best, seg_d(c, segs[k]));
    return best;
}

// A player the camera stands right in (the Modern camera squeezed in beside them): the game marks them with an alpha
// of its own (game_cam_hidden_alpha, game_rt.cpp's near fade) and they are not drawn at all. Drawn see-through by the
// game, the camera inside the body, a patch of the floor beyond came out black for a frame (the black
// patches and lines beside a wall); drawn whole, the camera was inside him
void SceneBuild::find_players_to_hide() {
    uint32_t hide_addr = 0;
    const bool hide_near = in.hide_alpha ? (hide_addr = *in.hide_alpha) != 0
                                         : ::ok(game_call_cam_hidden_alpha(&g_game, &hide_addr), "game_cam_hidden_alpha") && hide_addr;
    // (how much of them: 1 none, up to 255 whole -- between, drawn in a dither of whole dots, more as the camera backs
    //  off: switched on whole he appeared in one picture filling half the view)
    body_keep = hide_near ? std::clamp((float)(hide_addr - 1) / 254.0f, 0.0f, 1.0f) : 1.0f;
    // (which: the triangles hugging the body -- feet to head, within ~60 game units of that line -- of a player the camera
    //  is at; by their polygon IDs, never the scenery's 0. By nearness to the camera alone, the castle's front door by
    // the lobby's corner went too, the fake outside showing)
    if (hide_near) {
        const float *V = _fx_view;   // (the pose drawn, and the players where drawn: on an in-between part-way -- with the
                                     //  newest frame's, the body test missed him on some pictures and the dots came and went)
        const float origin[3] = {0, 0, 0};
        for (int k = 0; k < 4; ++k) {
            const float *pp = _fs.draw_pl[k];
            if (pp[3] < 0.5f) continue;
            BodySeg g;
            for (int c = 0; c < 3; ++c) {
                g.a[c] = V[9 + c] + V[c] * pp[0] + V[3 + c] * (pp[1] + 2.0f) + V[6 + c] * pp[2];
                g.b[c] = V[9 + c] + V[c] * pp[0] + V[3 + c] * (pp[1] + 19.0f) + V[6 + c] * pp[2];
            }
            if (seg_d(origin, g) < 22.0f) segs[nseg++] = g;   // (the camera at this one: ~175 game units, the dots' reach)
        }
        for (uint32_t q = 0; q < tri_count && nseg; ++q) {
            const uint32_t pa = t[q].polyattr, id = (pa >> 24) & 63;
            if (id && ((pa >> 4) & 3) != 3 && body_d(t[q]) < 7.5f) hide_ids |= 1ull << id;
        }
    }
}

// a widescreen title menu: each texture's reach across the screen this frame -- a backdrop
// picture reaching past both of the DS's edges (the file boards' castle in its clouds, its mesh
// ending in a saw-tooth just past them) is stretched across the wide screen below
void SceneBuild::find_wide_reach() {
    if (_wide && hp->three_d < 2 && _wide2d[hp->three_d])
        for (uint32_t i = 0; i < tri_count; ++i) {
            const HiresTri &tr = t[i];
            if (tr.tex == ~0u || tr.w[0] <= 0 || tr.w[1] <= 0 || tr.w[2] <= 0) continue;
            auto &r = wide_reach.try_emplace(keys[tr.tex], std::array<double, 2>{1e9, -1e9}).first->second;
            for (int k = 0; k < 3; ++k) {
                r[0] = std::min(r[0], (double)tr.x[k]);
                r[1] = std::max(r[1], (double)tr.x[k]);
            }
        }
}

// The sound's picture of the world: what sounds near the camera, and the solid surfaces for sound round corners.
void SceneBuild::hand_on_sound_world() {
    if (lead) {   // the ambient bed's world: the last frame's handed to the sound thread, this one's gathered below
        std::lock_guard<std::mutex> lock(g_ambient_mu);
        g_ambient_scene = _fs.amb_acc;
        g_ambient_scene.valid = true;
    }
    _fs.amb_acc = AmbientScene();
    // the solid surfaces near the camera for sound round corners (acoustics.h): every 6th frame
    if (_fs.acoustic_on && !_fs.acoustic_acc.empty()) acoustics::set_geometry(std::make_shared<const std::vector<float>>(std::move(_fs.acoustic_acc)));
    _fs.acoustic_acc.clear();
    _fs.acoustic_on = lead && g_set.audio_quality > 0 && (++_fs.acoustic_n % 6) == 0;   // (the sound's world: player 1's camera's)
}

}  // namespace scene
