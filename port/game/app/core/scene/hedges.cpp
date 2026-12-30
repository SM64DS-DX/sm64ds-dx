// The hedges' leaves (frame_scene.h: grow_hedges): cards over every hedge face near the camera.
#include "core/scene/frame_scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>
#include "core/ds.h"
#include "core/game/guest.h"
#include "core/game/step.h"
#include "core/pack/pack.h"
#include "core/scene/level_look.h"
#include "core/settings/settings.h"

using namespace pack;

namespace scene {

// Leaves on hedges: little leaf cards over every hedge face near the camera,
// pointing outward, coloured from the hedge, swaying and pushed aside as the
// grass is. Their places come from a fixed 3D world grid (12-unit cells, a
// seed per cell and texture) projected onto the face -- not from the face's
// corners -- so they stay put as the camera moves. Thinning out from 320 to 560.
void FrameScene::grow_hedges(const BuildIn &in, const HiresTri *t, const std::vector<uint32_t> &list, const std::vector<uint64_t> &keys) {
    FrameScene &_fs = *this;
    const HiresPresent &_hp = *in.shown;
    const float (&_fx_view)[12] = *reinterpret_cast<const float (*)[12]>(in.fx_view);
    if (list.empty()) return;
    const float *v = _fx_view;
    // all of them out to 320 (a hedge beside the player, the camera behind them, is 150..250 off:
    // thinning from 150, its leaves came and went as the camera swung round -- each leaf's
    // distance changing its own way), thinning out to 560
    const float R0 = 320, R1 = 560, C = 12, density = 0.32f;
    float cam[3];
    for (int i = 0; i < 3; ++i) cam[i] = -(v[9] * v[i * 3] + v[10] * v[i * 3 + 1] + v[11] * v[i * 3 + 2]);
    auto hash = [](uint64_t h, uint32_t i) {
        uint64_t z = h + 0x9E3779B97F4A7C15ull * (i + 1);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return (float)((z ^ (z >> 31)) >> 40) / 16777216.0f;
    };
    for (uint32_t idx : list) {
        if (_fs.grass.grass_inst.size() >= 260000) return;
        const HiresTri &tr = t[idx];
        float W[3][3];
        for (int k = 0; k < 3; ++k) {
            const float d[3] = {tr.ex[k] - v[9], tr.ey[k] - v[10], tr.ez[k] - v[11]};
            for (int r = 0; r < 3; ++r) W[k][r] = d[0] * v[r * 3] + d[1] * v[r * 3 + 1] + d[2] * v[r * 3 + 2];
        }
        float c[3];
        for (int j = 0; j < 3; ++j) c[j] = (W[0][j] + W[1][j] + W[2][j]) / 3;
        if ([] { static const bool on = std::getenv("SM64DS_GRASS_TRACE") != nullptr; return on; }() && idx == list[0])
            std::fprintf(stderr, "hedge: first at %.0f units, world %.1f %.1f %.1f\n", std::hypot(c[0] - cam[0], std::hypot(c[1] - cam[1], c[2] - cam[2])), c[0], c[1], c[2]);
        const float e1[3] = {W[1][0] - W[0][0], W[1][1] - W[0][1], W[1][2] - W[0][2]};
        const float e2[3] = {W[2][0] - W[0][0], W[2][1] - W[0][1], W[2][2] - W[0][2]};
        float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        const float nl = std::hypot(n[0], std::hypot(n[1], n[2]));
        if (nl < 1e-6f) continue;
        for (float &q : n) q /= nl;
        face_outward(n, W, c, cam, tr.x, tr.y);   // outward: the face's front
        float lo[3], hi[3];
        for (int j = 0; j < 3; ++j) {
            lo[j] = std::max(std::min({W[0][j], W[1][j], W[2][j]}), cam[j] - R1);
            hi[j] = std::min(std::max({W[0][j], W[1][j], W[2][j]}), cam[j] + R1);
            if (lo[j] > hi[j]) goto next_tri;
        }
        {
            const auto &mean = _fs.hedge_tex[keys[tr.tex]];
            // barycentric (3D): the triangle's own frame
            const float d00 = e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2], d01 = e1[0] * e2[0] + e1[1] * e2[1] + e1[2] * e2[2];
            const float d11 = e2[0] * e2[0] + e2[1] * e2[1] + e2[2] * e2[2], den = d00 * d11 - d01 * d01;
            if (std::fabs(den) < 1e-9f) continue;
            // a unit's grace past each edge, along the face (as the grass has): a face is
            // refilled when the camera's drift moves it, and leaves right at an edge came and went
            const float area2 = std::sqrt(den);
            float tol[3];
            for (int k = 0; k < 3; ++k) {
                const float *a0 = W[(k + 1) % 3], *a1 = W[(k + 2) % 3];
                tol[k] = -0.75f * std::hypot(a1[0] - a0[0], std::hypot(a1[1] - a0[1], a1[2] - a0[2])) / area2;
            }
            // For the cache, as the steep grass: the face's plane, and the lines of the edges that
            // cross the cell. (By the triangle's corners, a face cut by the view's edges came back a
            // new shape -- and a new triangle -- as the camera moved, and its cells were filled again
            // for each shape, the leaves near the cuts coming and going: the leaves on a face swapped
            // between sets as the camera moved. Now only the cells an edge crosses follow it.)
            const uint64_t plane = _fs.grass.plane_of(_hp, keys[tr.tex] ^ 0x4ed9e5u, n, W);
            float em[3][4];
            uint64_t line[3];
            for (int k = 0; k < 3; ++k) {
                const float *a0 = W[(k + 1) % 3], *a1 = W[(k + 2) % 3];
                const float ed[3] = {a1[0] - a0[0], a1[1] - a0[1], a1[2] - a0[2]};
                float m[3] = {n[1] * ed[2] - n[2] * ed[1], n[2] * ed[0] - n[0] * ed[2], n[0] * ed[1] - n[1] * ed[0]};
                const float ml = std::max(std::hypot(m[0], std::hypot(m[1], m[2])), 1e-6f);
                for (float &q : m) q /= ml;
                if (m[0] * (W[k][0] - a0[0]) + m[1] * (W[k][1] - a0[1]) + m[2] * (W[k][2] - a0[2]) < 0) for (float &q : m) q = -q;
                for (int j = 0; j < 3; ++j) em[k][j] = m[j];
                em[k][3] = m[0] * a0[0] + m[1] * a0[1] + m[2] * a0[2];
                line[k] = _fs.grass.line_of(_hp, plane, m, a0, a1);
            }
            for (int cz = (int)std::floor(lo[2] / C); cz <= (int)std::floor(hi[2] / C); ++cz)
            for (int cy = (int)std::floor(lo[1] / C); cy <= (int)std::floor(hi[1] / C); ++cy)
            for (int cx = (int)std::floor(lo[0] / C); cx <= (int)std::floor(hi[0] / C); ++cx) {
                const uint64_t cs = (keys[tr.tex] * 0x9E3779B97F4A7C15ull) ^ ((uint64_t)(uint32_t)cx * 0xC2B2AE3D27D4EB4Full) ^
                                    ((uint64_t)(uint32_t)cy * 0x27D4EB2F165667C5ull) ^ ((uint64_t)(uint32_t)cz * 0x165667B19E3779F9ull);
                uint64_t ck = cs ^ 0x5bd1e9955bd1e995ull ^ plane;
                for (int k = 0; k < 3; ++k) {
                    float dmin = 1e30f;
                    for (int q = 0; q < 8; ++q)
                        dmin = std::min(dmin, em[k][0] * (cx + (q & 1)) * C + em[k][1] * (cy + (q >> 1 & 1)) * C + em[k][2] * (cz + (q >> 2)) * C);
                    if (dmin - em[k][3] < 1.0f) ck ^= line[k];
                }
                scene::GrassTri *gp = _fs.grass.find_cell(_hp, ck);   // (its use noted)
                if (!gp) {
                    scene::GrassTri g;
                    g.c[0] = (cx + 0.5f) * C; g.c[1] = (cy + 0.5f) * C; g.c[2] = (cz + 0.5f) * C;
                    g.r = C;
                    const int count = (int)(C * C * density);   // a cube's points, about one slab's worth per face
                    for (int i = 0; i < count; ++i) {
                        const float p[3] = {(cx + hash(cs, 3 * i + 1)) * C, (cy + hash(cs, 3 * i + 2)) * C, (cz + hash(cs, 3 * i + 3)) * C};
                        const float dist = (p[0] - W[0][0]) * n[0] + (p[1] - W[0][1]) * n[1] + (p[2] - W[0][2]) * n[2];
                        if (std::fabs(dist) > C * 0.5f) continue;
                        const float q[3] = {p[0] - n[0] * dist - W[0][0], p[1] - n[1] * dist - W[0][1], p[2] - n[2] * dist - W[0][2]};
                        const float d20 = q[0] * e1[0] + q[1] * e1[1] + q[2] * e1[2], d21 = q[0] * e2[0] + q[1] * e2[1] + q[2] * e2[2];
                        const float b1 = (d11 * d20 - d01 * d21) / den, b2 = (d00 * d21 - d01 * d20) / den, b0 = 1 - b1 - b2;
                        if (b0 < tol[0] || b1 < tol[1] || b2 < tol[2]) continue;
                        Blade b{};
                        float vc[3] = {0, 0, 0};
                        const float bc[3] = {b0, b1, b2};
                        for (int k = 0; k < 3; ++k) {
                            const uint32_t col = tr.color[k];
                            vc[0] += bc[k] * ((col >> 16) & 0xFF) / 255.0f;
                            vc[1] += bc[k] * ((col >> 8) & 0xFF) / 255.0f;
                            vc[2] += bc[k] * (col & 0xFF) / 255.0f;
                        }
                        for (int j = 0; j < 3; ++j) { b.pos_seed[j] = W[0][j] + q[j] - n[j] * 0.3f; b.nrm_h[j] = n[j]; }
                        b.pos_seed[3] = hash(cs, 7 * i + 50);
                        b.nrm_h[3] = 2.0f + 1.4f * hash(cs, 7 * i + 51);
                        const float var = 0.86f + 0.3f * hash(cs, 7 * i + 52);   // leaves vary a little more than the hedge's texture
                        // A side's leaf rooted near its top edge rises above it, against the sky or the lawn
                        // beyond: lit as the hedge's top (the sun on it), not the side the DS shades dark --
                        // its vertex shade lifted toward none, and (grass_vs) its normal toward up, the more
                        // the nearer the edge. (Taking the side's shade, the edge's leaves stood out as dark
                        // shapes against the sunlit grass.)
                        float edge = 0;
                        if (std::fabs(n[1]) < 0.5f) {
                            const float top = std::max({W[0][1], W[1][1], W[2][1]});
                            edge = std::clamp(1.0f - (top - b.pos_seed[1]) / (b.nrm_h[3] * 1.2f), 0.0f, 1.0f);
                        }
                        b.pad[0] = edge;
                        uint32_t rgb = 0;
                        for (int j = 0; j < 3; ++j) {
                            const float shade = vc[j] + (std::max(vc[j], 1.0f) - vc[j]) * edge;
                            rgb |= (uint32_t)std::clamp(mean[j] * shade * var * 1.1f * 255.0f, 0.0f, 255.0f) << (16 - 8 * j);
                        }
                        b.col = [] { static const bool on = std::getenv("SM64DS_HEDGE_DEBUG") != nullptr; return on; }() ? (edge > 0 ? 0xFF0000u : std::fabs(n[1]) >= 0.5f ? 0x0000FFu : 0xFF00FFu) : rgb;   // debugging: leaves magenta, edge ones red, top ones blue
                        b.flags = 4;   // a leaf
                        g.blades.push_back(b);
                    }
                    gp = &_fs.grass.add_cell(ck, std::move(g));
                    gp->used = _hp.frame;
                }
                const scene::GrassTri &g = *gp;
                for (const Blade &b : g.blades) {
                    const float dx = b.pos_seed[0] - cam[0], dy = b.pos_seed[1] - cam[1], dz = b.pos_seed[2] - cam[2];
                    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                    const float keep = d <= R0 ? 1.0f : d >= R1 ? 0.0f : 1.0f - (d - R0) / (R1 - R0);
                    if (b.pos_seed[3] >= keep * keep) continue;
                    float e[3];
                    for (int j = 0; j < 3; ++j)
                        e[j] = b.pos_seed[0] * v[j] + b.pos_seed[1] * v[3 + j] + b.pos_seed[2] * v[6 + j] + v[9 + j];
                    if (e[2] > -1.5f || std::fabs(e[0]) > -e[2] * 1.9f + 6 || std::fabs(e[1]) > -e[2] * 1.3f + 6) continue;
                    _fs.grass.grass_inst.push_back(b);
                    if (_fs.grass.grass_inst.size() >= 260000) return;
                }
            }
        }
    next_tri:;
    }
}

}  // namespace scene
