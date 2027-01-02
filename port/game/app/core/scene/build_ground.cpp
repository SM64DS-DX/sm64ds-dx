// What the scene build notes as each triangle goes by (scene_build.h): the sun and moon, what sounds and what sound meets,
// water, soft ground, caves, lava and lights -- kept by world cell for the effects made after the loop.
#include "core/scene/scene_build.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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
// Every cell of a G-unit grid (x, z) whose middle lies under the triangle W (world corners), within R of the camera:
// take(cell, x, y, z), y the triangle's height there. more() is asked before each row (the lists have their limits).
template <class More, class Take>
void each_cell(const float (&W)[3][3], const float (&cam)[3], float R, float G, More &&more, Take &&take) {
    const float det = (W[1][2] - W[2][2]) * (W[0][0] - W[2][0]) + (W[2][0] - W[1][0]) * (W[0][2] - W[2][2]);
    if (!(std::fabs(det) > 1e-6f)) return;   // (a wall: edge on from above)
    const int gx0 = (int)std::floor(std::max(std::min({W[0][0], W[1][0], W[2][0]}), cam[0] - R) / G);
    const int gx1 = (int)std::floor(std::min(std::max({W[0][0], W[1][0], W[2][0]}), cam[0] + R) / G);
    const int gz0 = (int)std::floor(std::max(std::min({W[0][2], W[1][2], W[2][2]}), cam[2] - R) / G);
    const int gz1 = (int)std::floor(std::min(std::max({W[0][2], W[1][2], W[2][2]}), cam[2] + R) / G);
    for (int gz = gz0; gz <= gz1 && more(); ++gz)
        for (int gx = gx0; gx <= gx1; ++gx) {
            const float px = (gx + 0.5f) * G, pz = (gz + 0.5f) * G;
            const float l0 = ((W[1][2] - W[2][2]) * (px - W[2][0]) + (W[2][0] - W[1][0]) * (pz - W[2][2])) / det;
            const float l1 = ((W[2][2] - W[0][2]) * (px - W[2][0]) + (W[0][0] - W[2][0]) * (pz - W[2][2])) / det;
            if (l0 < 0 || l1 < 0 || 1 - l0 - l1 < 0) continue;
            take((uint64_t)(uint32_t)gx << 32 | (uint32_t)gz, px, l0 * W[0][1] + l1 * W[1][1] + (1 - l0 - l1) * W[2][1], pz);
        }
}
constexpr auto always = [] { return true; };

// a triangle's normal in the world, by its corners' winding (its length twice the area)
void world_normal(const float (&W)[3][3], float (&n)[3]) {
    const float u1[3] = {W[1][0] - W[0][0], W[1][1] - W[0][1], W[1][2] - W[0][2]}, u2[3] = {W[2][0] - W[0][0], W[2][1] - W[0][1], W[2][2] - W[0][2]};
    n[0] = u1[1] * u2[2] - u1[2] * u2[1]; n[1] = u1[2] * u2[0] - u1[0] * u2[2]; n[2] = u1[0] * u2[1] - u1[1] * u2[0];
}
}  // namespace

// The sky's sun and moon: where they are, for the light and its shafts. True: not drawn here, the post pass draws it (sun_kernel).
bool SceneBuild::note_sky(const HiresTri &tr) {
    if (keys[tr.tex] == kMoonKey)   // the sky's moon: where it is, the night's light
        for (int k = 0; k < 3; ++k) { _fs.moon_eye[0] += tr.ex[k]; _fs.moon_eye[1] += tr.ey[k]; _fs.moon_eye[2] += tr.ez[k]; _fs.moon_eye[3] += 1; }
    // the sky's sun (vr01/02/06/08's 32x32 'sun'): where it is, for its light shafts
    if (keys[tr.tex] == (0x4d1bbebbe02fb015ull ^ (32ull << 48) ^ (32ull << 56))) {
        for (int k = 0; k < 3; ++k) { _fs.sun_eye[0] += tr.ex[k]; _fs.sun_eye[1] += tr.ey[k]; _fs.sun_eye[2] += tr.ez[k]; }
        _fs.sun_eye[3] += 3;
        if (g_set.sun_rays && _post) return true;
    }
    return g_set.sun_rays && _post && keys[tr.tex] == (0xe89c6a63c4267f65ull ^ (8ull << 48) ^ (32ull << 56));   // its spikes (sun_line) too
}

// The solid surfaces near the camera, for sound round corners (acoustics.h)
void SceneBuild::note_acoustic(const HiresTri &tr) {
    const float r2 = 900.0f * 900.0f;
    if (tr.ex[0] * tr.ex[0] + tr.ey[0] * tr.ey[0] + tr.ez[0] * tr.ez[0] < r2 || tr.ex[1] * tr.ex[1] + tr.ey[1] * tr.ey[1] + tr.ez[1] * tr.ez[1] < r2 ||
        tr.ex[2] * tr.ex[2] + tr.ey[2] * tr.ey[2] + tr.ez[2] * tr.ez[2] < r2) {
        const float *V = _fx_view;
        for (int k = 0; k < 3; ++k) {   // camera space -> the world (view units)
            const float d[3] = {tr.ex[k] - V[9], tr.ey[k] - V[10], tr.ez[k] - V[11]};
            for (int r = 0; r < 3; ++r) _fs.acoustic_acc.push_back(d[0] * V[r * 3] + d[1] * V[r * 3 + 1] + d[2] * V[r * 3 + 2]);
        }
    }
}

// What sounds: water (flat or falling), lava, flames -- how much of it lies near, and where the nearest is
void SceneBuild::note_sound(const HiresTri &tr, int mat) {
    const float a[3] = {tr.ex[0], tr.ey[0], tr.ez[0]}, b[3] = {tr.ex[1], tr.ey[1], tr.ez[1]}, c[3] = {tr.ex[2], tr.ey[2], tr.ez[2]};
    float np[3];
    tri_nearest_origin(a, b, c, np);
    const float d = std::sqrt(np[0] * np[0] + np[1] * np[1] + np[2] * np[2]);
    const float u1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, u2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    const float n[3] = {u1[1] * u2[2] - u1[2] * u2[1], u1[2] * u2[0] - u1[0] * u2[2], u1[0] * u2[1] - u1[1] * u2[0]};
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (nl > 1e-6f) {
        const float *V = _fx_view;   // the world's up, in camera space
        const float upness = std::fabs(n[0] * V[3] + n[1] * V[4] + n[2] * V[5]) / nl;
        AmbientScene::Src &src = mat == 5 ? _fs.amb_acc.lava : mat == 8 ? _fs.amb_acc.fire : upness < 0.5f ? _fs.amb_acc.fall : _fs.amb_acc.water;
        const float area = nl * 0.5f;
        src.amount += area / (1.0f + (d / 60.0f) * (d / 60.0f));   // (how much lies near: 60 camera units ~ 5 m)
        if (d < src.d) { src.d = d; src.has = true; for (int k = 0; k < 3; ++k) src.p[k] = np[k]; }
    }
}

// A level water surface: the box at its height grown -- before the camera's culling: from under the water its surface
// faces away or lies behind the camera, and the seabed below it lost its kelp (the caustics their box).
// Not a water bomb (Bob-omb Battlefield's first star): squashed flat as it lands it has a level top, so the ones
// that had chased the player along the upper path left a "surface" up there, and the valley below it grew kelp
void SceneBuild::note_water(const HiresTri &tr) {
    if (keys[tr.tex] == (0x5247bd66093ae7a2ull ^ (64ull << 48) ^ (64ull << 56))) return;   // water_bomb
    float W[3][3];
    to_world(tr, W);
    const float y = (W[0][1] + W[1][1] + W[2][1]) / 3;
    if (!(std::fabs(W[0][1] - y) + std::fabs(W[1][1] - y) + std::fabs(W[2][1] - y) < 1.5f)) return;
    auto it = water_box.find((int)std::lround(y / 3));
    if (it == water_box.end()) it = water_box.emplace((int)std::lround(y / 3), std::array<float, 5>{1e9f, 1e9f, -1e9f, -1e9f, y}).first;
    auto &bx = it->second;
    for (int k = 0; k < 3; ++k) {
        bx[0] = std::min(bx[0], W[k][0]); bx[1] = std::min(bx[1], W[k][2]);
        bx[2] = std::max(bx[2], W[k][0]); bx[3] = std::max(bx[3], W[k][2]);
    }
    bx[4] = y;
    if (!cave_on) return;
    // the cave's floor cells it covers (the floors' grid, cells near the camera): wet
    float cam[3];
    camera_world(cam);
    each_cell(W, cam, 260, 48, [&] { return wet_cells.size() < 2000; }, [&](uint64_t cell, float, float, float) { wet_cells.insert(cell); });
}

// Seaweed's ground: an opaque floor deep enough under a water surface (last frame's)
// (the level's own ground, unlit: a rock or crate standing in the water is a lit model, and
// its top grew a stand of kelp)
bool SceneBuild::on_seabed(const HiresTri &tr, uint64_t key) {
    if ((tr.polyattr & 0xF) || _fs.grass.grass_tex.count(key) || !_fs.seabed_keys.count(key) || _fs.kelp_water.empty()) return false;
    float c[3] = {0, 0, 0};
    for (int k = 0; k < 3; ++k) {
        const float e[3] = {tr.ex[k] - _fx_view[9], tr.ey[k] - _fx_view[10], tr.ez[k] - _fx_view[11]};
        for (int r = 0; r < 3; ++r) c[r] += (e[0] * _fx_view[r * 3] + e[1] * _fx_view[r * 3 + 1] + e[2] * _fx_view[r * 3 + 2]) / 3;
    }
    const float sy = water_over(_fs.kelp_water, c[0], c[1], c[2]);
    if (!(sy > c[1] + 16)) return false;
    if (tracing) trace_seabed(key, sy - c[1]);
    return true;
}

// Soft ground (snow, sand) on a windy stage: a cell for every 56-unit point of it
// within 300 of the camera, where gusts lift the powder
void SceneBuild::note_drift(const HiresTri &tr) {
    float W[3][3], cam[3];
    to_world(tr, W);
    camera_world(cam);
    each_cell(W, cam, 300, 56, always, [&](uint64_t cell, float x, float y, float z) { drift.emplace(cell, std::array<float, 3>{x, y, z}); });
}

// A light shaft's sheet: a few points on it, where dust shows in the light
void SceneBuild::note_motes(const HiresTri &tr) {
    if (motes.size() >= 160) return;
    float W[3][3];
    to_world(tr, W);
    for (int q = 0; q < 3; ++q) {
        const float a = 0.2f + 0.3f * q, bq = 0.6f - 0.25f * q;
        std::array<float, 3> pt;
        for (int r = 0; r < 3; ++r) pt[r] = W[0][r] * (1 - a - bq) + W[1][r] * a + W[2][r] * bq;
        motes.emplace(((uint64_t)(uint32_t)(int)std::floor(pt[0] / 10) << 40) ^ ((uint64_t)(uint32_t)(int)std::floor(pt[1] / 10) << 20) ^
                          (uint64_t)(uint32_t)(int)std::floor(pt[2] / 10), pt);
    }
}

// A cave's floor or ceiling, by cell: a floor the highest below the camera, a ceiling the lowest above
void SceneBuild::note_cave(const HiresTri &tr) {
    float W[3][3], n[3], cam[3];
    to_world(tr, W);
    world_normal(W, n);
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (!(nl > 1e-6f && std::fabs(n[1]) > 0.75f * nl)) return;
    camera_world(cam);
    // drawn, it faces the camera: turned that way, facing down it is a ceiling, up a floor
    float cc[3];
    for (int r = 0; r < 3; ++r) cc[r] = (W[0][r] + W[1][r] + W[2][r]) / 3;
    const float toward = n[0] * (cam[0] - cc[0]) + n[1] * (cam[1] - cc[1]) + n[2] * (cam[2] - cc[2]);
    const bool ceiling = (toward >= 0 ? n[1] : -n[1]) < 0;
    auto &dst = ceiling ? ceil_cells : floor_cells;
    each_cell(W, cam, 260, ceiling ? 64.0f : 48.0f, [&] { return dst.size() < 900; }, [&](uint64_t cell, float x, float y, float z) {
        auto it = dst.find(cell);
        if (it == dst.end()) dst.emplace(cell, std::array<float, 3>{x, y, z});
        else if (ceiling ? y < it->second[1] : y > it->second[1]) it->second[1] = y;
    });
}

// Snow or deep sand under someone standing in it: the face (it takes footprints), its height and its colour there
void SceneBuild::note_soft_ground(const HiresTri &tr, uint64_t key, int mat) {
    float Ws[3][3];
    to_world(tr, Ws);
    const float det = (Ws[1][2] - Ws[2][2]) * (Ws[0][0] - Ws[2][0]) + (Ws[2][0] - Ws[1][0]) * (Ws[0][2] - Ws[2][2]);
    if (!(std::fabs(det) > 1e-6f)) return;
    for (int i = 0; i < NS; ++i) {
        const float *pp = subj[i];
        if (pp[3] <= 0) continue;
        const float l0 = ((Ws[1][2] - Ws[2][2]) * (pp[0] - Ws[2][0]) + (Ws[2][0] - Ws[1][0]) * (pp[2] - Ws[2][2])) / det;
        const float l1 = ((Ws[2][2] - Ws[0][2]) * (pp[0] - Ws[2][0]) + (Ws[0][0] - Ws[2][0]) * (pp[2] - Ws[2][2])) / det;
        if (l0 < 0 || l1 < 0 || 1 - l0 - l1 < 0) continue;
        const float gy = l0 * Ws[0][1] + l1 * Ws[1][1] + (1 - l0 - l1) * Ws[2][1];
        if (std::fabs(gy - pp[1]) < 1.0f && gy > _fs.soft_under[i]) {
            _fs.soft_under[i] = gy;
            _fs.sink_tpl[i].have = true; _fs.sink_tpl[i].tr = tr; _fs.sink_tpl[i].key = key; _fs.sink_tpl[i].mat = mat;
            _fs.sink_tpl[i].tw = tsize[tr.tex * 2]; _fs.sink_tpl[i].th = tsize[tr.tex * 2 + 1];
            std::memcpy(_fs.sink_tpl[i].W, Ws, sizeof Ws);
            auto mi = _fs.soft_mean.find(key);
            if (mi == _fs.soft_mean.end()) {   // the texture's mean colour (its opaque texels), once
                const uint32_t *argb = (in.host_px ? in.host_px[tr.tex] : guest_pixels(tx[tr.tex].rgba));
                double sm[3] = {0, 0, 0}, n = 0;
                for (uint32_t q = 0; q < tx[tr.tex].w * tx[tr.tex].h; ++q) {
                    if ((argb[q] >> 24) < 0x80) continue;
                    sm[0] += (argb[q] >> 16) & 0xFF; sm[1] += (argb[q] >> 8) & 0xFF; sm[2] += argb[q] & 0xFF; ++n;
                }
                std::array<float, 3> m{0.8f, 0.8f, 0.8f};
                if (n > 0) for (int j = 0; j < 3; ++j) m[j] = (float)(sm[j] / n / 255.0);
                mi = _fs.soft_mean.emplace(key, m).first;
            }
            const float lb[3] = {l0, l1, 1 - l0 - l1};
            for (int j = 0; j < 3; ++j) {
                float vcol = 0;
                for (int k = 0; k < 3; ++k) vcol += lb[k] * ((tr.color[k] >> (16 - 8 * j)) & 0xFF) / 255.0f;
                _fs.soft_col[i][j] = mi->second[j] * vcol;
            }
        }
    }
}

// Lava, or a flat face that may lie over it (a platform's top): each cell's heights, for the lava's glow
void SceneBuild::note_glow(const HiresTri &tr, bool is_lava) {
    float W[3][3], n[3], cam[3];
    to_world(tr, W);
    world_normal(W, n);
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (!(nl > 1e-6f && std::fabs(n[1]) > 0.7f * nl)) return;
    camera_world(cam);
    each_cell(W, cam, 520, 22, always, [&](uint64_t cell, float, float y, float) {
        float &v = glow22.try_emplace(cell, std::array<float, 2>{-1e9f, -1e9f}).first->second[is_lava ? 0 : 1];
        v = std::max(v, y);
    });
}

// Drawn lava, for its embers: a pool has a cell for every 44-unit point of it within 420 of the camera
// (one at its centre left a big pool a single spot of embers), a fall one by its centre
void SceneBuild::note_lava(const HiresTri &tr) {
    _fs.fx_have_lava = true;
    float W[3][3], n[3];   // the corners in the world
    to_world(tr, W);
    const float det = (W[1][2] - W[2][2]) * (W[0][0] - W[2][0]) + (W[2][0] - W[1][0]) * (W[0][2] - W[2][2]);
    world_normal(W, n);
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (nl > 1e-6f && std::fabs(n[1]) > 0.7f * nl && std::fabs(det) > 1e-6f) {
        float cam[3];
        camera_world(cam);
        each_cell(W, cam, 420, 44, always, [&](uint64_t cell, float x, float y, float z) {
            auto &c = lava[cell & ~(1ull << 63)];   // top bit clear: a pool's
            if (c[3] > 0) return;   // one surface a cell
            c[0] = x; c[1] = y; c[2] = z; c[3] = 1;
        });
        return;
    }
    float wp[3] = {0, 0, 0};
    for (int k = 0; k < 3; ++k) for (int r = 0; r < 3; ++r) wp[r] += W[k][r] / 3;
    const int32_t cx = (int32_t)std::floor(wp[0] / 44), cz = (int32_t)std::floor(wp[2] / 44);
    auto &c = lava[(uint64_t)(uint32_t)cx << 32 | (uint32_t)cz | (1ull << 63)];   // top bit set: a fall's
    c[0] += wp[0]; c[1] += wp[1]; c[2] += wp[2]; c[3] += 1;
}

// A light: a lamp, a flame or lava, by cell (lamps and flames small, lava broad)
void SceneBuild::note_light(const HiresTri &tr, int mat) {
    float W[3][3];
    to_world(tr, W);
    const float C = mat == 8 ? 12.0f : 70.0f;
    float cxyz[3];
    for (int j = 0; j < 3; ++j) cxyz[j] = (W[0][j] + W[1][j] + W[2][j]) / 3;
    auto &l = light_cell[((uint64_t)(uint32_t)(int)std::floor(cxyz[0] / C) << 33) ^ ((uint64_t)(uint32_t)(int)std::floor(cxyz[2] / C) << 1) ^ (mat == 8 ? 1u : 0u)];
    for (int j = 0; j < 3; ++j) l[j] += (tr.ex[0] + tr.ex[1] + tr.ex[2]) / 3 * (j == 0) + (tr.ey[0] + tr.ey[1] + tr.ey[2]) / 3 * (j == 1) + (tr.ez[0] + tr.ez[1] + tr.ez[2]) / 3 * (j == 2);
    l[3] += 1;
    l[4] = mat == 8 ? 1.0f : 0.0f;
    // its face's normal, turned to the camera (it is drawn: that side faces the room)
    const float a[3] = {tr.ex[1] - tr.ex[0], tr.ey[1] - tr.ey[0], tr.ez[1] - tr.ez[0]}, b2[3] = {tr.ex[2] - tr.ex[0], tr.ey[2] - tr.ey[0], tr.ez[2] - tr.ez[0]};
    float n[3] = {a[1] * b2[2] - a[2] * b2[1], a[2] * b2[0] - a[0] * b2[2], a[0] * b2[1] - a[1] * b2[0]};
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (nl > 1e-6f) {
        const float cx = (tr.ex[0] + tr.ex[1] + tr.ex[2]) / 3, cy = (tr.ey[0] + tr.ey[1] + tr.ey[2]) / 3, cz = (tr.ez[0] + tr.ez[1] + tr.ez[2]) / 3;
        const float sgn = n[0] * cx + n[1] * cy + n[2] * cz > 0 ? -1.0f : 1.0f;   // (the camera at the eye origin)
        for (int j = 0; j < 3; ++j) l[5 + j] += sgn * n[j] / nl;
    }
}

}  // namespace scene
