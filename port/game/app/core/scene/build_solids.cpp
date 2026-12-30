// The scene build's solid things (scene_build.h): the ray tracer's triangles, the fences' strips and what covers the
// grass -- every solid triangle, whether the camera sees it or not.
#include "core/scene/scene_build.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_set>
#include "core/ds.h"
#include "core/game/guest.h"
#include "core/game/step.h"
#include "core/pack/pack.h"
#include "core/scene/level_look.h"
#include "core/settings/settings.h"

using namespace pack;

namespace scene {

// a fence triangle: its strip (solid 3D, drawn below in place of the flat picture) -- taken
// before the camera's culling, as the ray tracer's triangles are: a panel facing away or beside
// the camera still casts its shadow. (After it, tilting the camera turned whole panels of Big
// Boo's Haunt's cage -- and their shadows -- on and off.)
bool SceneBuild::take_fence(const HiresTri &tr, uint64_t key, bool translucent) {
    auto fz = _fs.fence_by_key.find(key);
    if (fz != _fs.fence_by_key.end() && fz->second.ok) {
        const float P0[3] = {tr.ex[0], tr.ey[0], tr.ez[0]}, P1[3] = {tr.ex[1], tr.ey[1], tr.ez[1]}, P2[3] = {tr.ex[2], tr.ey[2], tr.ez[2]};
        const float du1 = tr.u[1] - tr.u[0], dv1 = tr.v[1] - tr.v[0], du2 = tr.u[2] - tr.u[0], dv2 = tr.v[2] - tr.v[0];
        const float det = du1 * dv2 - dv1 * du2;
        if (std::fabs(det) > 1e-4f) {
            FenceStrip st{key, &tr, {}, {}, {}, std::min({tr.u[0], tr.u[1], tr.u[2]}), std::max({tr.u[0], tr.u[1], tr.u[2]}),
                          std::min({tr.v[0], tr.v[1], tr.v[2]}), std::max({tr.v[0], tr.v[1], tr.v[2]}), translucent};
            for (int j = 0; j < 3; ++j) {
                const float e1 = P1[j] - P0[j], e2 = P2[j] - P0[j];
                st.Eu[j] = (dv2 * e1 - dv1 * e2) / det;
                st.Ev[j] = (-du2 * e1 + du1 * e2) / det;
                st.A[j] = P0[j] - st.Eu[j] * tr.u[0] - st.Ev[j] * tr.v[0];
            }
            // the same strip as one already met (the quad's other half): its mapping
            // puts this triangle's corners where they are
            FenceStrip *same = nullptr;
            for (FenceStrip &o : _fs.fence_strips) {
                if (o.key != key || o.translucent != translucent) continue;
                float err = 0;
                for (int k = 0; k < 3; ++k)
                    for (int j = 0; j < 3; ++j)
                        err = std::max(err, std::fabs(o.A[j] + o.Eu[j] * tr.u[k] + o.Ev[j] * tr.v[k] - (k == 0 ? P0[j] : k == 1 ? P1[j] : P2[j])));
                if (err < 0.5f) { same = &o; break; }
            }
            if (same) {
                same->u0 = std::min(same->u0, st.u0); same->u1 = std::max(same->u1, st.u1);
                same->v0 = std::min(same->v0, st.v0); same->v1 = std::max(same->v1, st.v1);
            } else _fs.fence_strips.push_back(st);
            return true;
        }
    }
    return false;
}

// a triangle's colour as the DS draws it, roughly: its texture's mean times its vertex colour
uint32_t SceneBuild::tri_col(const HiresTri &tr, bool textured) {
    float c[3] = {0, 0, 0};
    for (int k = 0; k < 3; ++k) for (int j = 0; j < 3; ++j) c[j] += ((tr.color[k] >> (16 - 8 * j)) & 0xFF) / 765.0f;
    if (textured && tr.tex < keys.size()) {
        auto ta = _fs.tex_avg.find(keys[tr.tex]);
        const uint32_t t = ta != _fs.tex_avg.end() ? ta->second : 0x808080u;
        for (int j = 0; j < 3; ++j) c[j] *= ((t >> (16 - 8 * j)) & 0xFF) / 255.0f;
    }
    uint32_t o = 0;
    for (int j = 0; j < 3; ++j) o |= (uint32_t)std::lround(std::clamp(c[j], 0.0f, 1.0f) * 255) << (16 - 8 * j);
    return o;
}

// A round sprite's card (a Bob-omb's body, an eyeball, a ball: drawn as a dome below): is its picture
// a filled disc? Its radius across the card if so, 0 if not (once per texture and rectangle)
float SceneBuild::disc_of(const HiresTri &tr) {
    const float umin = std::min({tr.u[0], tr.u[1], tr.u[2]}), umax = std::max({tr.u[0], tr.u[1], tr.u[2]});
    const float vmin = std::min({tr.v[0], tr.v[1], tr.v[2]}), vmax = std::max({tr.v[0], tr.v[1], tr.v[2]});
    const uint64_t rk = keys[tr.tex] ^ (uint64_t)(int64_t)std::lround(umin * 4) * 0x9E3779B1ull ^
                        (uint64_t)(int64_t)std::lround(umax * 4) * 0x85EBCA77ull << 8 ^
                        (uint64_t)(int64_t)std::lround(vmin * 4) * 0xC2B2AE3Dull << 16 ^
                        (uint64_t)(int64_t)std::lround(vmax * 4) * 0x27D4EB2Full << 24 ^ (uint64_t)tr.teximage << 1;
    auto dk = _fs.disc_cards.find(rk);
    if (dk == _fs.disc_cards.end()) {   // is the card's picture a filled disc? (once per texture and rectangle)
        const uint32_t *argb = (in.host_px ? in.host_px[tr.tex] : guest_pixels(tx[tr.tex].rgba));
        const int w = (int)tx[tr.tex].w, h = (int)tx[tr.tex].h;
        const uint32_t ti = tr.teximage;
        auto wrapc = [](float t, int n, bool rep, bool flip) {
            int i = (int)std::floor(t);
            if (!rep) return std::clamp(i, 0, n - 1);
            if (flip) { const int m = ((i % (2 * n)) + 2 * n) % (2 * n); return m < n ? m : 2 * n - 1 - m; }
            return ((i % n) + n) % n;
        };
        auto opaque = [&](float fu, float fv) {   // fu, fv in -1..1 across the card
            if (std::fabs(fu) > 1 || std::fabs(fv) > 1) return false;   // off the card: nothing drawn there
            const float u = (umin + umax) * 0.5f + fu * (umax - umin) * 0.5f, v = (vmin + vmax) * 0.5f + fv * (vmax - vmin) * 0.5f;
            const int x = wrapc(u, w, ti >> 16 & 1, ti >> 18 & 1), y = wrapc(v, h, ti >> 17 & 1, ti >> 19 & 1);
            return (argb[y * w + x] >> 24) >= 0x80;
        };
        bool disc = umax - umin >= 8 && vmax - vmin >= 8 && std::fabs((umax - umin) - (vmax - vmin)) < 0.25f * (umax - umin);
        int inside = 0, in_n = 0, outside = 0, out_n = 0;
        for (int gy = 0; disc && gy < 24; ++gy)
            for (int gx = 0; gx < 24; ++gx) {
                const float fu = (gx + 0.5f) / 12 - 1, fv = (gy + 0.5f) / 12 - 1, r = std::hypot(fu, fv);
                if (r < 0.65f) { ++in_n; inside += opaque(fu, fv); }
                else if (r > 1.08f) { ++out_n; outside += opaque(fu, fv); }
            }
        disc = disc && in_n && out_n && inside >= in_n * 0.97f && outside <= out_n * 0.03f;
        float rsum = 0;
        if (disc)   // its outline: the radius where the disc ends, along 32 directions
            for (int a = 0; a < 32 && disc; ++a) {
                const float c = std::cos(a * 0.19635f), sn = std::sin(a * 0.19635f);
                float r = 0.5f;
                while (r < 1.1f && opaque(c * r, sn * r)) r += 0.005f;
                disc = r > 0.7f && r < 1.08f;
                rsum += r;
            }
        dk = _fs.disc_cards.emplace(rk, disc ? rsum / 32 - 0.015f : 0.0f).first;
        if ([] { static const bool on = std::getenv("SM64DS_SPHERE_TRACE") != nullptr; return on; }())
            std::fprintf(stderr, "sphere %u: card %016llx tex %08x uv %.1f..%.1f %.1f..%.1f -> %s r %.3f (in %d/%d, out %d/%d)\n", hp->frame,
                         (unsigned long long)keys[tr.tex], tr.teximage, umin, umax, vmin, vmax, disc ? "sphere" : "flat", dk->second, inside, in_n, outside, out_n);
    }
    return dk->second;
}

// A round sprite in the ray tracer (disc_of)
// ... and in the ray tracer a closed ball in its place, the drawn dome's centre and size: the flat
// card, its picture's corners clear, was left out whole -- King Bob-omb cast his crown's shadow
// and not his body's
bool SceneBuild::take_sphere(const HiresTri &tr) {
    static const bool no_spheres = std::getenv("SM64DS_FLAT_SPRITES") != nullptr;   // debugging: the DS's flat cards
    const uint32_t pa = tr.polyattr;
    if (no_spheres || tr.tex == ~0u || ((pa >> 16) & 31) != 31 || (pa & 0xF) ||
        !(std::fabs(tr.ez[0] - tr.ez[1]) < 1e-3f * std::fabs(tr.ez[0]) + 1e-4f && std::fabs(tr.ez[0] - tr.ez[2]) < 1e-3f * std::fabs(tr.ez[0]) + 1e-4f && tr.ez[0] < -1.0f))
        return false;
    const float umin = std::min({tr.u[0], tr.u[1], tr.u[2]}), umax = std::max({tr.u[0], tr.u[1], tr.u[2]});
    const float vmin = std::min({tr.v[0], tr.v[1], tr.v[2]}), vmax = std::max({tr.v[0], tr.v[1], tr.v[2]});
    const float disc_r = disc_of(tr);
    if (disc_r <= 0) return false;
    const float du1 = tr.u[1] - tr.u[0], dv1 = tr.v[1] - tr.v[0], du2 = tr.u[2] - tr.u[0], dv2 = tr.v[2] - tr.v[0];
    const float det = du1 * dv2 - du2 * dv1;
    if (std::fabs(det) <= 1e-6f) return false;
    float Au[3], Av[3];
    const float e1[3] = {tr.ex[1] - tr.ex[0], tr.ey[1] - tr.ey[0], tr.ez[1] - tr.ez[0]};
    const float e2[3] = {tr.ex[2] - tr.ex[0], tr.ey[2] - tr.ey[0], tr.ez[2] - tr.ez[0]};
    for (int c = 0; c < 3; ++c) { Au[c] = (e1[c] * dv2 - e2[c] * dv1) / det; Av[c] = (e2[c] * du1 - e1[c] * du2) / det; }
    const float cu = (umin + umax) * 0.5f, cv = (vmin + vmax) * 0.5f, ru = (umax - umin) * 0.5f * disc_r, rv = (vmax - vmin) * 0.5f * disc_r;
    const float C[3] = {tr.ex[0] + (cu - tr.u[0]) * Au[0] + (cv - tr.v[0]) * Av[0], tr.ey[0] + (cu - tr.u[0]) * Au[1] + (cv - tr.v[0]) * Av[1],
                        tr.ez[0] + (cu - tr.u[0]) * Au[2] + (cv - tr.v[0]) * Av[2]};
    const uint64_t ck = (uint64_t)(int64_t)std::lround(C[0] * 64) * 0x9E3779B97F4A7C15ull ^ (uint64_t)(int64_t)std::lround(C[1] * 64) * 0xC2B2AE3D27D4EB4Full ^
                        (uint64_t)(int64_t)std::lround(C[2] * 64) * 0x165667B19E3779F9ull;
    if (!rt_sphere_done.insert(ck).second) return true;   // the card's other triangle: the ball is in
    const float lu = std::sqrt(Au[0] * Au[0] + Au[1] * Au[1] + Au[2] * Au[2]), lv = std::sqrt(Av[0] * Av[0] + Av[1] * Av[1] + Av[2] * Av[2]);
    // a little inside the drawn dome (0.78 of its radius: the dome is shallower than a ball, its
    // surface no nearer the centre than 0.83 of it), so the dome does not shade itself
    const float R = 0.78f * 0.5f * (lu * ru + lv * rv);
    const uint32_t col = tri_col(tr, true);
    constexpr int LAT = 8, LON = 16;
    auto pt = [&](int i, int j, float *o) {
        const float th = i / (float)LAT * 3.1415927f, ph = j / (float)LON * 6.2831853f;
        o[0] = C[0] + R * std::sin(th) * std::cos(ph); o[1] = C[1] + R * std::cos(th); o[2] = C[2] + R * std::sin(th) * std::sin(ph);
    };
    for (int i = 0; i < LAT; ++i)
        for (int j = 0; j < LON; ++j) {
            float a[3], b[3], c[3], d[3];
            pt(i, j, a); pt(i, j + 1, b); pt(i + 1, j, c); pt(i + 1, j + 1, d);
            for (const float *q : {a, c, b, b, c, d}) _fs.rt_verts.insert(_fs.rt_verts.end(), q, q + 3);
            _fs.rt_cols.push_back(col);
            _fs.rt_cols.push_back(col);
        }
    return true;
}

// SM64DS_RT_KEYTRACE=key (debugging): that texture's triangles, why each is left out of the ray
// tracer or taken (counted each frame)
void SceneBuild::start_rt_trace() {
    static const uint64_t key_env = std::getenv("SM64DS_RT_KEYTRACE") ? std::strtoull(std::getenv("SM64DS_RT_KEYTRACE"), nullptr, 16) : 0;
    rt_trace_key = key_env;
    static int rtk_of[4][6];
    rtk = rtk_of[_split_index & 3];   // translucent, shadow, material 6 / fence, sieve part, sieve holes, taken (the last frame's, printed now)
    if (rt_trace_key && (rtk[0] | rtk[1] | rtk[2] | rtk[3] | rtk[4] | rtk[5]))
        std::fprintf(stderr, "rtkey %u: %016llx translucent %d shadow %d ball %d sieve-part %d sieve-holes %d taken %d\n", hp->frame,
                     (unsigned long long)rt_trace_key, rtk[0], rtk[1], rtk[2], rtk[3], rtk[4], rtk[5]);
    std::fill(rtk, rtk + 6, 0);
}

// The ray tracer's solid triangles: this one, if it casts
void SceneBuild::take_rt(const HiresTri &tr, bool textured, bool translucent, bool shadow) {
    const bool tk = rt_trace_key && textured && tr.tex < keys.size() &&
                    (keys[tr.tex] ^ ((uint64_t)(uint32_t)tsize[tr.tex * 2] << 48) ^ ((uint64_t)(uint32_t)tsize[tr.tex * 2 + 1] << 56)) == rt_trace_key;   // (the pack's key: the size folded in)
    if (tk) rtk[translucent ? 0 : shadow ? 1 : 5]++;
    if (translucent || shadow) return;
    if (textured && take_sphere(tr)) { if (tk) { rtk[5]--; rtk[2]++; } return; }   // (counted as "ball")
    if (textured && (material[tr.tex] == 6 ||
                     (_fs.fence_by_key.count(keys[tr.tex]) && _fs.fence_by_key[keys[tr.tex]].ok && !flat_fences))) return;
    // A mostly see-through texture (a fence, leaves, a grille -- or a character's sheet with much
    // empty space about its parts: Lakitu's) casts by its triangles: one whose part of the picture
    // is solid at its middle and toward each corner and edge is in; one over holes stays out (they
    // would cast solid shadow). (Left out whole, Lakitu cast only his rod and camera.)
    if (textured && _fs.tex_sieve[keys[tr.tex]]) {
        // a piece the near plane cut is not judged on its own: its whole (the cut list's) is, and
        // casts in its place. (A piece can be a long sliver lying along a fence's solid rail --
        // solid at every point tried -- and went in as a solid sheet: a band of shadow beside
        // Bob-omb Battlefield's thorn fence at some camera headings, gone at others.)
        if (tr.part) { if (tk) { rtk[5]--; rtk[3]++; } return; }
        auto sm = _fs.tex_solid.find(keys[tr.tex]);
        if (sm == _fs.tex_solid.end() || sm->second.w == 0 || sm->second.h == 0) return;
        const FrameScene::SolidMask &M = sm->second;
        auto wrap = [](float x, bool rep, bool flip) {
            if (!rep) return std::clamp(x, 0.0f, 0.9999f);
            const float k = std::floor(x), f = x - k;
            return flip && ((int64_t)k & 1) ? 1.0f - f : f;
        };
        const uint32_t ti = tr.teximage;
        static const float pts[7][3] = {{1 / 3.f, 1 / 3.f, 1 / 3.f}, {0.8f, 0.1f, 0.1f}, {0.1f, 0.8f, 0.1f}, {0.1f, 0.1f, 0.8f},
                                        {0.45f, 0.45f, 0.1f}, {0.1f, 0.45f, 0.45f}, {0.45f, 0.1f, 0.45f}};
        int solid = 0;
        for (const auto &b : pts) {
            const float tu = b[0] * tr.u[0] + b[1] * tr.u[1] + b[2] * tr.u[2], tv = b[0] * tr.v[0] + b[1] * tr.v[1] + b[2] * tr.v[2];
            const float fu = wrap(tu / M.w, ti & 0x10000, ti & 0x40000), fv = wrap(tv / M.h, ti & 0x20000, ti & 0x80000);
            solid += M.on[(size_t)std::min(M.h - 1, (uint32_t)(fv * M.h)) * M.w + std::min(M.w - 1, (uint32_t)(fu * M.w))];
        }
        if (solid < 6) { if (tk) { rtk[5]--; rtk[4]++; } return; }
    }
    float m = 0;   // the longest edge: the sky's size?
    for (int k = 0; k < 3; ++k) {
        const int k2 = (k + 1) % 3;
        m = std::max(m, (tr.ex[k2] - tr.ex[k]) * (tr.ex[k2] - tr.ex[k]) + (tr.ey[k2] - tr.ey[k]) * (tr.ey[k2] - tr.ey[k]) + (tr.ez[k2] - tr.ez[k]) * (tr.ez[k2] - tr.ez[k]));
    }
    if (!(m <= 3000.0f * 3000.0f)) {   // too big (the sky) -- or a corner not a number, which m's sum carries
        static const bool nt = std::getenv("SM64DS_RT_NANTRACE") != nullptr;
        if (nt && !std::isfinite(m)) std::fprintf(stderr, "rtnan %u: a triangle with a corner not finite left out\n", hp->frame);
        return;
    }
    static const bool keyed = std::getenv("SM64DS_RT_DUMP") != nullptr;   // debugging: each triangle's texture, with the dump
    if (keyed) { if (_fs.rt_verts.empty()) _fs.rt_keys.clear(); _fs.rt_keys.push_back(textured ? keys[tr.tex] : 0); }
    // (bit 24: a "?" block or a star, marked by the game -- its shadow cast straight down, the post passes;
    // bit 25 with it: a star, whose shadow is round, the size of its spin)
    static const bool no_drop = std::getenv("SM64DS_DROP") && std::atoi(std::getenv("SM64DS_DROP")) == 0;   // comparisons: along the sun as before
    // (bit 26: a player's own triangle -- in the air his shadow turns straight down)
    const bool player_tri = textured && tr.tex < keys.size() && (g_player_tex.empty() ? _fs.matid_keys : _fs.player_keys).count(keys[tr.tex]);
    _fs.rt_cols.push_back(tri_col(tr, textured) | (tr.polyattr >> 31 && !no_drop ? 0x01000000u | (tr.polyattr >> 30 & 1u) << 25 : 0u) | (player_tri ? 0x04000000u : 0u));
    for (int k = 0; k < 3; ++k) {
        _fs.rt_verts.push_back(tr.ex[k]);
        _fs.rt_verts.push_back(tr.ey[k]);
        _fs.rt_verts.push_back(tr.ez[k]);
    }
}

// A cover for the grass: a solid surface, not grass, facing up -- blades just under it are not
// drawn (growGrass). A part-grass surface (a path with a painted verge) covers the grass of steep
// faces under it where it is not grass itself (a bank buried beneath the path, its painted
// strip's blades poking up through the seam); flat grass, its own verge's blades among them, it
// never covers. Judged on whole triangles: a piece the near plane cut from a floor too big to be
// a cover ("a vast floor is the ground itself") was small enough to be one, and hid the blades
// beneath it -- a strip of grass that came and went as the camera tilted, and the ray-traced
// shade with it. The pieces' wholes come from the cut list.
void SceneBuild::add_cover(const HiresTri &tr, bool textured) {
    // not a card that faces the camera (a tree, a sprite): tilting the camera down leans it back
    // until it "faces up", and its foot, at the ground, hid a line of blades about the tree's
    // base -- grass, and the ray-traced shade with it, that came and went as the camera moved
    // (the stripes beside the castle grounds' trees)
    if (textured && _fs.tree_keys.count(keys[tr.tex])) return;
    if (std::fabs(tr.ez[0] - tr.ez[1]) < 1e-3f * std::fabs(tr.ez[0]) + 1e-4f && std::fabs(tr.ez[0] - tr.ez[2]) < 1e-3f * std::fabs(tr.ez[0]) + 1e-4f) return;
    const bool part_cover = textured && _fs.grass.grass_masks.count(keys[tr.tex]);
    if (!(!textured || part_cover || (material[tr.tex] != 6 && !_fs.grass.grass_tex.count(keys[tr.tex]) && !_fs.hedge_tex.count(keys[tr.tex]) &&
                                     !(tufts_on && _fs.soft_keys.count(keys[tr.tex])))))   // (the desert's sand grows its own tufts)
        return;
    const float *V = _fx_view;   // solid, not grass: a cover for the grass (if it faces up)
    std::array<float, 9> wt;
    for (int k = 0; k < 3; ++k) {
        const float d[3] = {tr.ex[k] - V[9], tr.ey[k] - V[10], tr.ez[k] - V[11]};
        for (int r = 0; r < 3; ++r) wt[k * 3 + r] = d[0] * V[r * 3] + d[1] * V[r * 3 + 1] + d[2] * V[r * 3 + 2];
    }
    const float ux = wt[3] - wt[0], uy = wt[4] - wt[1], uz = wt[5] - wt[2], vx = wt[6] - wt[0], vy = wt[7] - wt[1], vz = wt[8] - wt[2];
    const float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    if (std::fabs(ny) > 0.5f * std::sqrt(nx * nx + ny * ny + nz * nz) && _fs.cover.size() < 60000) {
        _fs.cover.push_back(wt);
        _fs.cover_key.push_back(textured ? keys[tr.tex] : 0);
        _fs.cover_part.push_back(part_cover ? CoverPart{keys[tr.tex], {tr.u[0], tr.u[1], tr.u[2]}, {tr.v[0], tr.v[1], tr.v[2]}, tr.teximage}
                                         : CoverPart{});
    }
}

// the triangles the near plane cut (or hid), whole: the scene behind the camera casts its
// shadows before it too. (Without them a wall or hut behind the camera lost its shadow, and
// tilting the camera -- the near plane turns with it -- moved what was lost: the shadows
// came and went on Big Boo's Haunt's yard.) In the newest frame's eye space; moved into the
// drawn pose's (_fx_view, half a frame back when interpolating) through the world.
void SceneBuild::take_cut_triangles() {
    const HiresTri *ct = reinterpret_cast<const HiresTri *>(_gsnap.at(hp->cut));
    static const bool no_cut = std::getenv("SM64DS_NO_CUT") != nullptr;   // debugging: without them
    _fs.cut_eye.assign(ct, ct + (no_cut ? 0 : hp->cut_count));
    const float *A = hp->view, *B = _fx_view;
    bool same = std::memcmp(A, B, sizeof _fx_view) == 0;
    // an in-between frame: the cut list as interpolate placed it -- each whole blended with its
    // partner the last frame, as the drawn triangles are (carried from this frame's eye space, one
    // moving with the camera or behind it cast its shadow from its newest place: the camera
    // Lakitu's darkened the ground before the camera, a character's behind it jumped ahead)
    if (!same && _interp.cut_mix_ok && !no_cut) { _fs.cut_eye = _interp.cut_mix; same = true; }
    for (HiresTri &q : _fs.cut_eye) if (q.tex != ~0u && q.tex >= hp->tex_count) q.tex = ~0u;   // (an earlier frame's: its textures past this frame's list, as the picture's above)
    if (!same && !_interp.cut_skip.empty()) {   // an in-between frame: not the wholes of pieces drawn with the camera (interpolate)
        std::vector<HiresTri> kept;
        kept.reserve(_fs.cut_eye.size());
        for (const HiresTri &tr : _fs.cut_eye) if (!tr.ident || !_interp.cut_skip.count(tr.ident)) kept.push_back(tr);
        _fs.cut_eye.swap(kept);
    }
    for (HiresTri &tr : _fs.cut_eye) {
        if (!same)
            for (int k = 0; k < 3; ++k) {
                const float d[3] = {tr.ex[k] - A[9], tr.ey[k] - A[10], tr.ez[k] - A[11]};
                float w[3];
                for (int r = 0; r < 3; ++r) w[r] = d[0] * A[r * 3] + d[1] * A[r * 3 + 1] + d[2] * A[r * 3 + 2];
                tr.ex[k] = B[9] + w[0] * B[0] + w[1] * B[3] + w[2] * B[6];
                tr.ey[k] = B[10] + w[0] * B[1] + w[1] * B[4] + w[2] * B[7];
                tr.ez[k] = B[11] + w[0] * B[2] + w[1] * B[5] + w[2] * B[8];
            }
        const uint32_t pa = tr.polyattr, alpha = (pa >> 16) & 31, mode = (pa >> 4) & 3;
        if (alpha == 0 || mode == 3) continue;
        const bool textured = tr.tex != ~0u;
        const uint32_t fmt = (tr.teximage >> 26) & 7;
        const bool translucent = alpha < 31 || (textured && (fmt == 1 || fmt == 6));
        if (textured && !flat_fences && take_fence(tr, keys[tr.tex], translucent)) continue;
        if (textured && keys[tr.tex] == kMoonKey)   // the moon behind the camera
            for (int k = 0; k < 3; ++k) { _fs.moon_eye[0] += tr.ex[k]; _fs.moon_eye[1] += tr.ey[k]; _fs.moon_eye[2] += tr.ez[k]; _fs.moon_eye[3] += 1; }
        take_rt(tr, textured, translucent, false);
        static const bool cover_pieces_env = std::getenv("SM64DS_COVER_PIECES") != nullptr;   // (read once: per triangle it was ~0.5 ms a picture)
        if (!translucent && g_set.grass && grass_here && !cover_pieces_env) add_cover(tr, textured);   // (its pieces were not covers)
    }
}

// a FenceOut into the picture's lists at those places (those after moved along)
void SceneBuild::put_fences(FenceOut &fo, size_t b_at, size_t v_at, size_t rv_at, size_t rc_at) {
    const uint32_t nv = (uint32_t)fo.verts.size();
    // (its vertices stay in fo.verts, put after the frame's at the build's end: nothing moved along, no 11 MB copy
    //  -- the lobby's ~77k fence vertices a view; SM64DS_FENCE_COPY: copied in at v_at, as before)
    static const bool fence_copy = std::getenv("SM64DS_FENCE_COPY") != nullptr;
    const uint8_t fbk = fence_copy ? 0 : (uint8_t)(&fo == &_fs.fence_out[0] ? 1 : 2);
    if (fence_copy) for (size_t q = b_at; q < _fs.batches.size(); ++q) _fs.batches[q].first += nv;
    for (Batch &b : fo.batches) { if (fbk) b.fblock = fbk; else b.first += (uint32_t)v_at; if (b.ifirst >= 0) b.ifirst += (int32_t)_fs.indices.size(); }
    _fs.indices.insert(_fs.indices.end(), fo.idx.begin(), fo.idx.end());
    fence_idx += fo.idx.size();
    _fs.batches.insert(_fs.batches.begin() + b_at, fo.batches.begin(), fo.batches.end());
    if (fence_copy) {
        _fs.verts.insert(_fs.verts.begin() + v_at, fo.verts.begin(), fo.verts.end());
        for (PnPatch &pp : _fs.patches) if (pp.slot >= v_at) pp.slot += nv;   // (the rounded triangles' slots after it moved along)
    } else _fs.fence_vn[fbk - 1] = nv;
    _fs.rt_verts.insert(_fs.rt_verts.begin() + rv_at, fo.rt_verts.begin(), fo.rt_verts.end());
    _fs.rt_cols.insert(_fs.rt_cols.begin() + rc_at, fo.rt_cols.begin(), fo.rt_cols.end());
    _fs.fence_rt_count += fo.rt_count; _fs.fence_rt_paint += fo.rt_paint;
    fence_verts += nv;
}

// The solid fences, built on another core meanwhile: waited for and put in their places.
void SceneBuild::finish_fences() {
    if (fence_group) {   // pass 0's fences into their places
        fence_group->wait();
        fence_group.reset();
        put_fences(_fs.fence_out[0], fence_at[0], fence_at[1], fence_at[2], fence_at[3]);
    }
}

}  // namespace scene
