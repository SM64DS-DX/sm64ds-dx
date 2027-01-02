// The scene build's rounded shapes (scene_build.h): low-poly models drawn on a curved surface through their corners, the
// scenery's smooth normals, and lava's swell.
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
#include "platform/platform.h"   // plat::tasks

using namespace pack;

namespace scene {

namespace {
// Rounded models leaves these flat: boxy models whose DS normals are smoothed across their corners
// for the shading, so the point-normal surface swells them (the chest into a barrel, its lock plate
// sunk; the cannon into a vase; the ice block into a pillow). Known by their textures (the pack's
// keys, each used by that model alone); the minigame figures' copies have the same keys.
// (Crates, ! boxes, blocks and faceted models need nothing: their normals are the faces', and such
// corners stay straight -- PnCorner's soft.)
struct KeepFlat { uint64_t key; uint32_t w, h; const char *model; };
constexpr KeepFlat kKeepFlat[] = {
    {0xc617b3aecd535580ull, 64, 32, "normal_obj/t_box (treasure chest)"},
    {0xc0552513b24b1061ull, 64, 64, "normal_obj/obj_block/ice_block_ll (ice block)"},
    {0x9488b85a3d08392cull, 32, 64, "special_obj/casket (Big Boo's Haunt coffin)"},
    {0x0a7bb15f54e5afffull, 32, 32, "enemy/chair (Big Boo's Haunt chair)"},
    {0x1c01fd3c21017b99ull, 32, 64, "enemy/dosune (Thwomp, face 1)"},
    {0xfdda07813e04aa7bull, 32, 64, "enemy/dosune (Thwomp, face 2)"},
    {0x2986c39b591d8800ull, 32, 64, "enemy/dosune (Thwomp, face 3)"},
    {0x528626cb0173c2daull, 32, 64, "normal_obj/obj_cannon/houdai (cannon)"},
    {0x81188f51d9ffac1eull, 32, 32, "normal_obj/obj_hatena_switch (! switch, both)"},
    {0xbd9032424ed5e1c7ull, 32, 32, "normal_obj/obj_tatefuda (signpost wood)"},
    {0x5a0db3f30e3e725eull, 32, 32, "normal_obj/obj_tatefuda (signpost paper)"},
    {0x3ee02cf067e09fa5ull, 32, 64, "normal_obj/obj_pathlift (carpet lift: its slats went under the swell)"},
    {0xbc37b08532a01d36ull, 32, 32, "enemy/book (Big Boo's Haunt book)"},
    {0x50660a2e77e210a5ull, 16, 16, "enemy/book (its teeth)"},
    {0x084144bbe28eaac6ull, 32, 32, "enemy/book/nom_book (Big Boo's Haunt book, shut)"},
    {0xae8547a373b41296ull, 64, 64, "enemy/piano (Big Boo's Haunt piano)"},
    {0xe197a03c619e43b7ull, 64, 64, "enemy/popoi (Heave-Ho)"},
    {0xd112fe5d4d7050e5ull, 8, 8, "special_obj/cv_lift_btn (Hazy Maze Cave lift button, side)"},
    {0x7a4f3348f9a10a37ull, 16, 32, "special_obj/cv_lift_btn (Hazy Maze Cave lift button, top)"},
};
bool keep_flat(uint64_t drawn_key) {   // (drawn key: the size folded in)
    static const std::unordered_set<uint64_t> set = [] {
        std::unordered_set<uint64_t> s;
        for (const KeepFlat &k : kKeepFlat) s.insert(k.key ^ ((uint64_t)k.w << 48) ^ ((uint64_t)k.h << 56));
        return s;
    }();
    return set.count(drawn_key) != 0;
}
}  // namespace

// The triangles in bands on all cores: f(first, end, band). For work where nothing one triangle writes is another's
template <class F> void SceneBuild::in_bands(F &&f) const {
    static const bool serial = std::getenv("SM64DS_CORNERS_SERIAL") != nullptr;
    if (serial || tri_count < 200) { f(0, tri_count, 0); return; }   // (a menu's few: not worth the hand-over)
    constexpr size_t n = RoundStore::kBands;
    plat::tasks().parallel_for(n, [&](size_t b) { f(tri_count * b / n, tri_count * (b + 1) / n, b); }, plat::Priority::inherit);
}

SceneBuild::RoundStore &SceneBuild::round_store() {
    thread_local RoundStore s;   // (kept: emptied, not rebuilt, each picture)
    return s;
}

// The corners' passes side by side: each reads the triangles (and rounded, filled first) and fills a table of its own, in
// the triangles' order, so each comes out as it did one after another. ~15% of a picture's build between them, on one
// thread. SM64DS_CORNERS_SERIAL: as before (comparisons)
void SceneBuild::weld_all_corners() {
    pn_on = g_set.curved != 0;
    // the textures of models kept flat (kKeepFlat), this picture's (SM64DS_PN_ROUND_ALL: none, for comparing)
    static const bool round_all = std::getenv("SM64DS_PN_ROUND_ALL") != nullptr;
    flat_tex.assign(pn_on && !round_all ? hp->tex_count : 0, 0);
    for (size_t i = 0; i < flat_tex.size() && i < keys.size(); ++i) flat_tex[i] = keep_flat(keys[i]);
    rounded.assign(tri_count, 0);
    if (rounds.keys3.size() < (size_t)tri_count * 3) rounds.keys3.resize((size_t)tri_count * 3);
    if (pn_on)
        in_bands([&](size_t a, size_t b, size_t) {
            for (size_t i = a; i < b; ++i) {
                const HiresTri &tr = t[i];
                if (!(rounded[i] = pn_candidate(tr))) continue;
                for (int k = 0; k < 3; ++k) rounds.keys3[i * 3 + k] = pn_key(tr.ex[k], tr.ey[k], tr.ez[k]);
            }
        });
    static const bool serial = std::getenv("SM64DS_CORNERS_SERIAL") != nullptr;
    void (SceneBuild::*const steps[3])() = {&SceneBuild::weld_model_corners, &SceneBuild::weld_scenery_corners, &SceneBuild::count_model_edges};
    if (serial || tri_count < 200) { for (auto f : steps) (this->*f)(); return; }   // (a menu's few: not worth the hand-over)
    plat::tasks().parallel_for(3, [&](size_t i) { (this->*steps[i])(); }, plat::Priority::inherit);
}

// Each edge's owners (pn_edges)
void SceneBuild::count_model_edges() {
    pn_edges.reset(pn_on ? (size_t)tri_count * 3 : 0);
    for (uint32_t i = 0; pn_on && i < tri_count; ++i) {
        if (!rounded[i]) continue;
        const uint64_t *k3 = &rounds.keys3[(size_t)i * 3];
        for (int k = 0; k < 3; ++k)
            if (k3[k] != k3[(k + 1) % 3]) ++pn_edges.get(pn_edge(k3[k], k3[(k + 1) % 3]));
    }
}

// Rounder models (Curved models): the triangles of a model with its own normals (characters,
// enemies) are drawn on a curved surface through their corners (point-normal triangles),
// so its low-poly outline rounds out. Corners at one place (eye space) are
// welded (to 1/32 unit: a joint's two sides come from different bones, a hair apart): their normals averaged for the shape where they agree (within ~40 degrees), a
// hard corner where they do not (a shoe's sole, a box) -- an edge is curved only between
// two smooth corners, from the same data on both sides, so neighbours meet exactly.
// each place's normals in groups that agree (within ~40 degrees): one group a smooth
// corner; more at a crease (a coin's rim and face, a box's corner)
void SceneBuild::weld_model_corners() {
    pn_corner.reset(pn_on ? (size_t)tri_count * 3 : 0);
    pn_ends.reset(pn_on ? (size_t)tri_count * 6 : 0);
    if (pn_on)
        for (uint32_t i = 0; i < tri_count; ++i) {
            const HiresTri &tr = t[i];
            if (!rounded[i]) continue;
            const uint64_t *k3 = &rounds.keys3[(size_t)i * 3];
            float face[3];
            {
                const float u[3] = {tr.ex[1] - tr.ex[0], tr.ey[1] - tr.ey[0], tr.ez[1] - tr.ez[0]}, v[3] = {tr.ex[2] - tr.ex[0], tr.ey[2] - tr.ey[0], tr.ez[2] - tr.ez[0]};
                face[0] = u[1] * v[2] - u[2] * v[1]; face[1] = u[2] * v[0] - u[0] * v[2]; face[2] = u[0] * v[1] - u[1] * v[0];
            }
            const float face_l = std::sqrt(face[0] * face[0] + face[1] * face[1] + face[2] * face[2]);
            for (int k = 0; k < 3; ++k) {
                float n[3] = {tr.nx[k], tr.ny[k], tr.nz[k]};
                const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                for (float &q : n) q /= l;
                PnCorner &c = pn_corner.get(k3[k]);
                int g = 0;
                while (g < c.groups && n[0] * c.first[g][0] + n[1] * c.first[g][1] + n[2] * c.first[g][2] < 0.766f) ++g;   // 40 degrees
                if (g == c.groups) {
                    if (c.groups == 6) continue;
                    for (int j = 0; j < 3; ++j) { c.first[g][j] = n[j]; c.n[g][j] = 0; }
                    ++c.groups;
                }
                for (int j = 0; j < 3; ++j) c.n[g][j] += n[j];
                // more than ~2.5 degrees off its face: a smooth surface's (a sliver has no face to judge by)
                if (face_l > 1e-9f && std::fabs(n[0] * face[0] + n[1] * face[1] + n[2] * face[2]) < 0.999f * face_l) c.soft |= 1u << g;
                // (a corner joins the first group it agrees with, here as in emit_curved: g is its final group)
                for (int e = 1; e <= 2; ++e)
                    if (k3[k] != k3[(k + e) % 3]) pn_ends.get(pn_end(k3[k], k3[(k + e) % 3])) |= (uint8_t)(1u << g);
            }
        }
    pn_corner.each([](PnCorner &c) {
        for (int g = 0; g < c.groups; ++g) {
            const float l = std::sqrt(c.n[g][0] * c.n[g][0] + c.n[g][1] * c.n[g][1] + c.n[g][2] * c.n[g][2]);
            for (int j = 0; j < 3; ++j) c.n[g][j] = l > 1e-4f ? c.n[g][j] / l : c.first[g][j];
        }
    });
}

// Scenery's smooth normals: plain scenery (unlit, opaque) has only its faces, and the sun's
// turn across it (the post passes: a slope turned from the sun in its own shadow) went face by face --
// a bank's triangles each a shade of their own. Each place's face normals, weighted by the
// corner's angle, in groups that agree within ~40 degrees (a real edge, a wall on a floor,
// stays sharp); tri_shade hands the turn on (o.pos.w's fraction).
void SceneBuild::weld_scenery_corners() {
    sc_corner.reset((size_t)tri_count * 3);
    static const float cos_env = std::getenv("SM64DS_SC_COS") ? (float)std::atof(std::getenv("SM64DS_SC_COS")) : 0.5f;
    sc_cos = cos_env;
    static const bool sc_off = std::getenv("SM64DS_FLAT_SCENERY_N") != nullptr;   // debugging: the faces' own
    if (!sc_off)
        for (uint32_t i = 0; i < tri_count; ++i) {
            const HiresTri &tr = t[i];
            float n[3];
            if (!sc_candidate(tr) || !sc_face(tr, n)) continue;
            for (int k = 0; k < 3; ++k) {
                const int k1 = (k + 1) % 3, k2 = (k + 2) % 3;
                const float u[3] = {tr.ex[k1] - tr.ex[k], tr.ey[k1] - tr.ey[k], tr.ez[k1] - tr.ez[k]}, v[3] = {tr.ex[k2] - tr.ex[k], tr.ey[k2] - tr.ey[k], tr.ez[k2] - tr.ez[k]};
                const float lu = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]), lv = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                if (!(lu > 1e-9f && lv > 1e-9f)) continue;
                const float ang = std::acos(std::clamp((u[0] * v[0] + u[1] * v[1] + u[2] * v[2]) / (lu * lv), -1.0f, 1.0f));
                PnCorner &c = sc_corner.get(pn_key(tr.ex[k], tr.ey[k], tr.ez[k]));
                int g = 0;
                while (g < c.groups && n[0] * c.first[g][0] + n[1] * c.first[g][1] + n[2] * c.first[g][2] < sc_cos) ++g;
                if (g == c.groups) {
                    if (c.groups == 6) continue;
                    for (int j = 0; j < 3; ++j) { c.first[g][j] = n[j]; c.n[g][j] = 0; }
                    ++c.groups;
                }
                for (int j = 0; j < 3; ++j) c.n[g][j] += n[j] * ang;
            }
        }
    sc_corner.each([](PnCorner &c) {
        for (int g = 0; g < c.groups; ++g) {
            const float l = std::sqrt(c.n[g][0] * c.n[g][0] + c.n[g][1] * c.n[g][1] + c.n[g][2] * c.n[g][2]);
            for (int j = 0; j < 3; ++j) c.n[g][j] = l > 1e-6f ? c.n[g][j] / l : c.first[g][j];
        }
    });
}

// Lava's swell: a lava pool's triangle drawn again as a lattice (about 9 units a step)
// lifted by lava_swell -- slow rolling waves, never below the flat lava drawn under it (so
// no cracks between triangles cut differently); the crests a darker crust, the troughs
// brighter. The bubbles and spurts sit on the same swell (fx_vs).
bool SceneBuild::emit_lava(const V3 *c, const HiresTri &tr) {
    const float *V = _fx_view;
    float Wl[3][3];
    for (int k = 0; k < 3; ++k) {
        const float e[3] = {tr.ex[k] - V[9], tr.ey[k] - V[10], tr.ez[k] - V[11]};
        for (int r = 0; r < 3; ++r) Wl[k][r] = e[0] * V[r * 3] + e[1] * V[r * 3 + 1] + e[2] * V[r * 3 + 2];
    }
    const float u1[3] = {Wl[1][0] - Wl[0][0], Wl[1][1] - Wl[0][1], Wl[1][2] - Wl[0][2]}, u2[3] = {Wl[2][0] - Wl[0][0], Wl[2][1] - Wl[0][1], Wl[2][2] - Wl[0][2]};
    const float n[3] = {u1[1] * u2[2] - u1[2] * u2[1], u1[2] * u2[0] - u1[0] * u2[2], u1[0] * u2[1] - u1[1] * u2[0]};
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (nl < 1e-6f || std::fabs(n[1]) < 0.85f * nl) return false;   // a pool, not a fall
    float edge = 0;
    for (int k = 0; k < 3; ++k) {
        const float *a = Wl[k], *b = Wl[(k + 1) % 3];
        edge = std::max(edge, std::hypot(b[0] - a[0], std::hypot(b[1] - a[1], b[2] - a[2])));
    }
    const int L = std::clamp((int)std::ceil(edge / 9.0f), 1, 20);
    const float up[3] = {V[3], V[4], V[5]};   // the world's up, in eye space
    auto vert = [&](int i, int j) {   // lattice point: i steps toward corner 1, j toward corner 2
        const float b1 = (float)i / L, b2 = (float)j / L, b0 = 1 - b1 - b2;
        V3 o = c[0];
        for (int q = 0; q < 4; ++q) {
            o.color[q] = c[0].color[q] * b0 + c[1].color[q] * b1 + c[2].color[q] * b2;
            o.eye[q] = c[0].eye[q] * b0 + c[1].eye[q] * b1 + c[2].eye[q] * b2;
            o.normal[q] = c[0].normal[q] * b0 + c[1].normal[q] * b1 + c[2].normal[q] * b2;
        }
        for (int q = 0; q < 2; ++q) o.uv[q] = c[0].uv[q] * b0 + c[1].uv[q] * b1 + c[2].uv[q] * b2;
        const float wx = Wl[0][0] * b0 + Wl[1][0] * b1 + Wl[2][0] * b2, wz = Wl[0][2] * b0 + Wl[1][2] * b1 + Wl[2][2] * b2;
        const float h = lava_swell(wx, wz, sway_t);
        for (int q = 0; q < 3; ++q) o.eye[q] += up[q] * h;
        const float crust = 1.08f - 0.1f * (h - 0.25f);   // 1.08 in a trough .. 0.92 on a crest
        for (int q = 0; q < 3; ++q) o.color[q] *= crust;
        float cl[4];
        for (int q = 0; q < 4; ++q) cl[q] = pn_proj[q] * o.eye[0] + pn_proj[4 + q] * o.eye[1] + pn_proj[8 + q] * o.eye[2] + pn_proj[12 + q];
        o.clip[0] = cl[0] * xscale; o.clip[1] = clip_y(cl[1], cl[3], yscale, yshift); o.clip[2] = (cl[2] + cl[3]) * 0.5f; o.clip[3] = cl[3];
        return o;
    };
    for (int i = 0; i < L; ++i)
        for (int j = 0; j < L - i; ++j) {
            const V3 a = vert(i, j), b = vert(i + 1, j), d = vert(i, j + 1);
            _fs.verts.push_back(a); _fs.verts.push_back(b); _fs.verts.push_back(d);
            if (j < L - i - 1) {
                const V3 e = vert(i + 1, j + 1);
                _fs.verts.push_back(b); _fs.verts.push_back(e); _fs.verts.push_back(d);
            }
        }
    const size_t added = (size_t)L * L * 3;
    _fs.batches.back().count += added;
    return true;
}

// Every rounded triangle's shape (shape_curved), worked out ahead of the triangles being gone through: each from its own
// corners and the corners' tables alone, so on all cores
void SceneBuild::shape_all_curved() {
    if (!pn_on) return;
    std::vector<CurvedShape> &shapes = rounds.shapes;
    if (shapes.size() < tri_count) shapes.resize(tri_count);
    in_bands([&](size_t a, size_t b, size_t) {
        for (size_t i = a; i < b; ++i) if (rounded[i]) shape_curved(t[i], &rounds.keys3[i * 3], shapes[i]);
    });
}

// ... and the pieces each is drawn as (cut_curved), ahead too: most of what drawing a rounded model cost, on one core.
// Not one that sways, a light shaft or lava (drawn their own ways); one that is not drawn after all is left
void SceneBuild::cut_all_curved() {
    static const bool off = std::getenv("SM64DS_CORNERS_SERIAL") != nullptr;   // (comparisons: each as it is drawn)
    rounds.cuts.assign(pn_on && !_pn_kernel && !off ? tri_count : 0, {RoundStore::kNot, 0, 0});
    if (rounds.cuts.empty()) return;
    in_bands([&](size_t a, size_t b, size_t band) {
        std::vector<V3> &out = rounds.pieces[band];
        out.clear();
        for (size_t i = a; i < b; ++i) {
            if (!rounded[i] || !rounds.shapes[i].curved) continue;
            const HiresTri &tr = t[i];
            const bool textured = tr.tex != ~0u;
            const int mat = textured ? material[tr.tex] : 0;
            if (mat == 7 || mat == lava_class || (sway_on && textured && (is_of(tr) & (kLeaf | kTree)))) continue;
            const float area = drawn_area(tr);
            if (std::fabs(area) < 1e-6f) continue;
            const uint32_t pa = tr.polyattr;
            const bool body_dots = hide_ids && (hide_ids >> ((pa >> 24) & 63) & 1) && body_d(tr) < 12.0f;   // (as take_triangle's)
            const TriNow now{tr, (uint32_t)i, pa, (pa >> 16) & 31, textured ? keys[tr.tex] : 0, mat, 0, textured, false, body_dots};
            V3 c[3], pieces[27];
            for (int k = 0; k < 3; ++k) c[k] = make_corner(now, k, false, nullptr);
            const int n = cut_curved(c, tr, rounds.shapes[i], area, pieces);
            rounds.cuts[i] = {n < 0 ? RoundStore::kFlat : n, (uint32_t)band, (uint32_t)out.size()};
            if (n > 0) out.insert(out.end(), pieces, pieces + n);
        }
    });
}

// A curved triangle: the cubic point-normal surface through its corners. curved false: no edge of it is (drawn as it is)
void SceneBuild::shape_curved(const HiresTri &tr, const uint64_t *keys3, CurvedShape &shape) const {
    shape.curved = false;
    float (&P)[3][3] = shape.P;
    const PnCorner *(&pc)[3] = shape.pc;
    uint64_t (&K3)[3] = shape.K3;
    for (int k = 0; k < 3; ++k) {
        P[k][0] = tr.ex[k]; P[k][1] = tr.ey[k]; P[k][2] = tr.ez[k];
        K3[k] = keys3[k];
        PnCorner *it = pn_corner.find(K3[k]);
        pc[k] = it && it->groups > 0 ? it : nullptr;
    }
    if (K3[0] == K3[1] || K3[1] == K3[2] || K3[0] == K3[2]) return;
    bool (&open)[3][3] = shape.open;
    bool (&bent)[3][3] = shape.bent;
    std::memset(open, 0, sizeof open); std::memset(bent, 0, sizeof bent);
    // open[a][b]: the edge only this triangle has -- straight
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 3; ++b)
            if (a != b) { const int *it = pn_edges.find(pn_edge(K3[a], K3[b])); open[a][b] = !it || *it < 2; }
    // b[a][b]: the control point on edge a->b near a, from a's normal groups alone (so both
    // triangles on an edge make it the same): one group, the point-normal bend; at a crease,
    // an edge along it (a coin's rim) curves along the crease's tangent, and an edge across
    // it is bent by the group it lies in (a flat face's own: straight). A box's corner: its
    // edges run along the creases' tangents, straight.
    float (&B)[3][3][3] = shape.B;
    bool curved = false;
    const float *Nend[3][3] = {};   // the normal edge a->b bends by at a, where it lies within one surface there
    for (int a = 0; a < 3; ++a)
        for (int b = 0; b < 3; ++b) {
            if (a == b) continue;
            float d[3];
            for (int j = 0; j < 3; ++j) d[j] = P[b][j] - P[a][j];
            const float dl = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            const float *Ne = nullptr;
            float tang[3] = {0, 0, 0};
            bool along = false;
            // the groups this edge's triangles are in at a: two or more, it runs along the crease between
            // them; one, it lies in that group's surface. (By direction alone -- any edge within ~45 degrees
            // of the crease's line -- a shoe's sides, long triangles running from the sole's corners nearly
            // along its edge, were laid along the sole edge, flat into the sole's plane at that end: the
            // shoes stayed boxes, their sides flat patches with hard edges (on Mario
            // diving in Jolly Roger Bay: "super rough"))
            const uint8_t *ends = pn_ends.find(pn_end(K3[a], K3[b]));
            const unsigned gm = ends ? *ends : 0u;
            const bool one = gm && !(gm & (gm - 1));
            static const bool facets_bend = std::getenv("SM64DS_PN_FACETS") != nullptr;   // comparisons: as before
            const unsigned soft = !pc[a] ? 0u : facets_bend ? ~0u : pc[a]->soft;
            if (pc[a] && dl > 1e-6f) {
                if (pc[a]->groups == 1) Ne = pc[a]->n[0];
                else if (one) Ne = pc[a]->n[__builtin_ctz(gm)];
                else {
                    float best = 0.7f;   // the edge within ~45 degrees of a crease
                    for (int g = 0; g < pc[a]->groups; ++g)
                        for (int h = g + 1; h < pc[a]->groups; ++h) {
                            if (gm && !((gm >> g) & (gm >> h) & 1u)) continue;   // (not the groups on either side of it)
                            if (!((soft >> g) & 1u) && !((soft >> h) & 1u)) continue;   // (two flat faces' edge: straight)
                            const float *n1 = pc[a]->n[g], *n2 = pc[a]->n[h];
                            float t[3] = {n1[1] * n2[2] - n1[2] * n2[1], n1[2] * n2[0] - n1[0] * n2[2], n1[0] * n2[1] - n1[1] * n2[0]};
                            const float tl = std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
                            if (tl < 1e-4f) continue;
                            const float dt = (d[0] * t[0] + d[1] * t[1] + d[2] * t[2]) / (tl * dl);
                            if (std::fabs(dt) > best) { best = std::fabs(dt); along = true; for (int j = 0; j < 3; ++j) tang[j] = t[j] / tl; }
                        }
                    if (!along) {   // across the crease: the group the edge lies flattest in
                        float lo = 2;
                        for (int g = 0; g < pc[a]->groups; ++g) {
                            const float *n = pc[a]->n[g];
                            const float dn = std::fabs(d[0] * n[0] + d[1] * n[1] + d[2] * n[2]) / dl;
                            if (dn < lo) { lo = dn; Ne = n; }
                        }
                    }
                }
            }
            // a faceted corner (every normal its own face's) bends nothing: the DS shades each face flat, and bent
            // through the faces' average a square stone platform came out a disc, a spike a thorn, a post a bow.
            // A coin's rim still curves: its own side of the crease is smooth
            if (Ne)
                for (int g = 0; g < pc[a]->groups; ++g)
                    if (Ne == pc[a]->n[g] && !((soft >> g) & 1u)) { Ne = nullptr; break; }
            if (pc[a] && dl > 1e-6f && (pc[a]->groups == 1 || one)) Nend[a][b] = Ne;
            if (open[a][b]) {
                for (int j = 0; j < 3; ++j) B[a][b][j] = (2 * P[a][j] + P[b][j]) / 3;
            } else if (along) {
                const float dt = d[0] * tang[0] + d[1] * tang[1] + d[2] * tang[2];
                for (int j = 0; j < 3; ++j) B[a][b][j] = P[a][j] + tang[j] * dt / 3;
            } else {
                // bent outward only: where the edge rises toward the normal (a hollow -- an armpit, a
                // sleeve tucking into the dress, a glove into the arm) it stays straight, as the DS
                // has it. Dipping in there opened the joints' gaps the flat mesh covered, and folds
                static const bool pn_concave = std::getenv("SM64DS_PN_CONCAVE") != nullptr;   // debugging
                float w = Ne ? d[0] * Ne[0] + d[1] * Ne[1] + d[2] * Ne[2] : 0;
                if (w > 0 && !pn_concave) w = 0;
                for (int j = 0; j < 3; ++j) B[a][b][j] = (2 * P[a][j] + P[b][j] - (Ne ? w * Ne[j] : 0)) / 3;
            }
            const float dl2 = dl * dl;
            // curved: the control point off the straight edge (not just moved along it)
            if (dl2 > 1e-12f) {
                float off[3], par = 0;
                for (int j = 0; j < 3; ++j) off[j] = B[a][b][j] - P[a][j];
                for (int j = 0; j < 3; ++j) par += off[j] * d[j];
                par /= dl2;
                float perp = 0;
                for (int j = 0; j < 3; ++j) perp += (off[j] - par * d[j]) * (off[j] - par * d[j]);
                bent[a][b] = perp > 1e-6f * dl2;
                curved |= bent[a][b];
            }
        }
    if (!curved) return;
    shape.curved = true;
    float E[3], Vc[3], C[3];
    for (int j = 0; j < 3; ++j) {
        E[j] = (B[0][1][j] + B[1][0][j] + B[1][2][j] + B[2][1][j] + B[2][0][j] + B[0][2][j]) / 6;
        Vc[j] = (P[0][j] + P[1][j] + P[2][j]) / 3;
        C[j] = E[j] + (E[j] - Vc[j]) * 0.5f;
    }
    // Each side's own centre (Cs[k]: the side across from corner k). With one centre the patches on a smooth
    // side met with one tangent plane only at its two corners: between them each bent its own way, a fold along
    // the side -- up to 26 degrees across Mario's instep, 20 across his toe's front edge, where the outline
    // turned a corner (on Mario diving in Jolly Roger Bay: the shoes still had flat
    // corners). Each side's centre is moved along the side's middle normal (the corners' normals reflected
    // across the side, as both its triangles have it) until the patch's slope across the side lies in that
    // plane there: both sides' patches then meet flat at the middle as at the corners. Blended by the corners'
    // weights (v w, w u, u v), on a side only its own centre counts; the sides themselves (their cubics) are
    // untouched, so nothing opens. Creases and the model's border keep the one centre.
    // A triangle whose own corner normals lean far off its face (past ~66 degrees; Yoshi's, Wario's hips squeezed by
    // the joints, some past 90) keeps the one centre: its patch is near folding already, and moved there it folded
    // further (offline over every animation of the players: with this, fewer patches fold than with one centre for
    // all but Wario: 17 patches newly folded against 13 unfolded, in his hips at a few animations' first frames). Each triangle may
    // choose alone: the centres never move the shared sides.
    float (&Cs)[3][3] = shape.Cs;
    static const bool pn_one_centre = std::getenv("SM64DS_PN_ONE_CENTRE") != nullptr;   // comparisons: as before
    bool lean_ok = true;
    {
        float e1[3], e2[3];
        for (int j = 0; j < 3; ++j) { e1[j] = P[1][j] - P[0][j]; e2[j] = P[2][j] - P[0][j]; }
        const float f[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        const float fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        for (int k = 0; k < 3 && lean_ok; ++k) {
            const float nl = std::sqrt(tr.nx[k] * tr.nx[k] + tr.ny[k] * tr.ny[k] + tr.nz[k] * tr.nz[k]);
            lean_ok = fl > 1e-12f && f[0] * tr.nx[k] + f[1] * tr.ny[k] + f[2] * tr.nz[k] >= 0.4f * fl * nl;
        }
    }
    for (int k = 0; k < 3; ++k) {
        for (int j = 0; j < 3; ++j) Cs[k][j] = C[j];
        const int a = (k + 1) % 3, b = (k + 2) % 3;
        const float *na = Nend[a][b], *nb = Nend[b][a];
        if (pn_one_centre || !lean_ok || open[a][b] || !na || !nb) continue;
        float d[3], sn[3], nm[3];
        for (int j = 0; j < 3; ++j) { d[j] = P[b][j] - P[a][j]; sn[j] = na[j] + nb[j]; }
        const float dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2], ds = d[0] * sn[0] + d[1] * sn[1] + d[2] * sn[2];
        if (dd < 1e-12f) continue;
        for (int j = 0; j < 3; ++j) nm[j] = sn[j] - 2 * ds / dd * d[j];
        const float nl = std::sqrt(nm[0] * nm[0] + nm[1] * nm[1] + nm[2] * nm[2]);
        if (nl < 1e-6f) continue;
        // the slope across the side at its middle, toward corner k (a third of it): the next row's points
        // (B[a][k], the centre, B[b][k]) less the side's own
        float dn = 0;
        for (int j = 0; j < 3; ++j) {
            const float Dk = (B[a][k][j] + 2 * C[j] + B[b][k][j]) / 4 -
                             ((P[a][j] + 2 * B[a][b][j] + B[b][a][j]) + (B[a][b][j] + 2 * B[b][a][j] + P[b][j])) / 8;
            dn += Dk * nm[j] / nl;
        }
        // (the centre counts a half in it. At most 0.15 of the side's length moved: the correction is made for the
        // middle alone, and moved further it overshot between (offline over all of Mario's animations: 0.15 left his
        // shoe's folds smallest, and fewer patches folded over in the extreme poses than before)
        const float lim = 0.15f * std::sqrt(dd), mv = std::clamp(dn / 0.5f, -lim, lim);
        for (int j = 0; j < 3; ++j) Cs[k][j] = C[j] - mv * nm[j] / nl;
    }
}

namespace {
constexpr int L = 3;   // a side of a rounded triangle is drawn as so many pieces

// The points of a rounded triangle's surface (S: SceneBuild::CurvedShape)
template <class S> struct CurvePoints {
    const S &shape;
    const float (&P)[3][3] = shape.P;
    const float (&B)[3][3][3] = shape.B;
    const float (&Cs)[3][3] = shape.Cs;
    void at(float u, float v, float w, float *o) const {   // u at corner 0, v at 1, w at 2
        const float q0 = v * w, q1 = w * u, q2 = u * v, qs = q0 + q1 + q2;
        for (int j = 0; j < 3; ++j) {
            const float cc = qs > 1e-12f ? (Cs[0][j] * q0 + Cs[1][j] * q1 + Cs[2][j] * q2) / qs : Cs[0][j];
            o[j] = P[0][j] * u * u * u + P[1][j] * v * v * v + P[2][j] * w * w * w +
                   3 * (B[0][1][j] * u * u * v + B[1][0][j] * u * v * v + B[0][2][j] * u * u * w +
                        B[1][2][j] * v * v * w + B[2][0][j] * u * w * w + B[2][1][j] * v * w * w) + 6 * cc * u * v * w;
        }
    }
    // a smooth edge: shared, and one normal group at both its ends (no crease) -- one smooth surface on both
    // sides. Its points take their texture from the edge's own two corners (where the point lies along the
    // edge), the same on both sides: from each triangle's own plane (as elsewhere, below) the two sides gave the
    // same point two places in the picture, the texture jumped along every curved edge, and its colour and
    // relief showed each face's edge as a line (on Wario's button at the corner of his
    // chest, where the faces meet at 67 degrees). Across a crease (a coin's face and rim) the plane's way stays:
    // the face's picture carries on to the rounded outline.
    bool smooth_edge(int a, int b) const {
        const auto &pc = shape.pc;
        return !shape.open[a][b] && pc[a] && pc[b] && pc[a]->groups == 1 && pc[b]->groups == 1;
    }
    // a point on an edge: the edge's cubic, from its lower-keyed end -- the same sums in the same
    // order as the triangle on its other side, so the two meet exactly (no pinholes)
    bool on_edge(int i, int j, int &a, int &b, int &m) const {
        if (j == 0) { a = 0; b = 1; m = i; }
        else if (i == 0) { a = 0; b = 2; m = j; }
        else if (i + j == L) { a = 1; b = 2; m = j; }
        else return false;
        if (shape.K3[b] < shape.K3[a]) { std::swap(a, b); m = L - m; }
        return true;
    }
};
}  // namespace

// The shape drawn as L x L small triangles, their colours, texture coordinates and normals blended across it: cut ahead
// (cut_all_curved), here, or by the GPU. false: no edge of it is curved (drawn as it is)
bool SceneBuild::emit_curved(const V3 *c, const HiresTri &tr, uint32_t index, float ds_area) {
    const CurvedShape &shape = rounds.shapes[index];
    if (!shape.curved) return false;
    curved_verts += 3 + 3 * 3 * 3;
    static const bool pn_cpu_env = std::getenv("SM64DS_PN_CPU") != nullptr;
    if (!pn_cpu_env && _pn_kernel) return emit_patch(c, tr, shape, ds_area);
    V3 pieces[27];
    const int n = cut_curved(c, tr, shape, ds_area, pieces);
    if (n < 0) return false;
    put_curved(tr, pieces, n);
    return true;
}

// A player's rounded triangle is his surface alone in the silhouette: its flat one left out (emit_patch)
void SceneBuild::note_rounded(const HiresTri &tr) {
    if (&tr < t || &tr >= t + tri_count) return;
    if (_fs.sil_round.size() != tri_count) _fs.sil_round.assign(tri_count, 0);
    _fs.sil_round[&tr - t] = 1;
}

// The pieces (n corners) into the picture, and a player's into the silhouette's depth as drawn
void SceneBuild::put_curved(const HiresTri &tr, const V3 *pieces, int n) {
    if (sil_players && sil_player(tr.polyattr)) {
        note_rounded(tr);
        for (int k = 0; k < n; ++k) _fs.sil_pieces.insert(_fs.sil_pieces.end(), {pieces[k].eye[0], pieces[k].eye[1], pieces[k].eye[2], 1.0f});
    }
    _fs.verts.insert(_fs.verts.end(), pieces, pieces + n);
    _fs.batches.back().count += n;
}

// On the GPU (pn_patch_kernel): the triangle's record, and 27 slots kept in the vertex list for its 9 pieces
// (one it would not keep: a point). A point of it behind the camera: drawn flat, as below -- the patch lies
// within its control points (a cubic Bezier triangle), so all in front means every point is; else each point
// checked as below
bool SceneBuild::emit_patch(const V3 *c, const HiresTri &tr, const CurvedShape &shape, float ds_area) {
    const CurvePoints<CurvedShape> pts{shape};
    const auto &P = shape.P;
    const auto &B = shape.B;
    const auto &Cs = shape.Cs;
    const auto &K3 = shape.K3;
    const auto &bent = shape.bent;
    auto w_of = [&](const float *e) { return pn_proj[3] * e[0] + pn_proj[7] * e[1] + pn_proj[11] * e[2] + pn_proj[15]; };
    float wlo = std::min({w_of(P[0]), w_of(P[1]), w_of(P[2]), w_of(Cs[0]), w_of(Cs[1]), w_of(Cs[2])});
    for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b) if (a != b) wlo = std::min(wlo, w_of(B[a][b]));
    if (wlo <= 1e-4f) {
        wlo = 1e30f;
        for (int i = 0; i <= L; ++i)
            for (int j = 0; i + j <= L; ++j) {
                const float v = (float)i / L, w = (float)j / L, u = 1 - v - w;
                float e[3];
                int ea, eb, em;
                if (pts.on_edge(i, j, ea, eb, em)) {
                    const float t1 = (float)em / L, t0 = (float)(L - em) / L;
                    for (int q = 0; q < 3; ++q)
                        e[q] = P[ea][q] * t0 * t0 * t0 + 3 * B[ea][eb][q] * t0 * t0 * t1 + 3 * B[eb][ea][q] * t0 * t1 * t1 + P[eb][q] * t1 * t1 * t1;
                } else pts.at(u, v, w, e);
                const float cw = pn_proj[3] * e[0] + pn_proj[7] * e[1] + pn_proj[11] * e[2] + pn_proj[15];
                if (cw <= 1e-4f) return false;   // a point behind the camera: drawn flat, as the DS clips it
                wlo = std::min(wlo, cw);
            }
    }
    PnPatch pp;
    for (int k = 0; k < 3; ++k) pp.c[k] = c[k];
    for (int k = 0; k < 3; ++k) { for (int j = 0; j < 3; ++j) pp.P[k][j] = P[k][j]; pp.P[k][3] = 1; }
    static const int bab[6][2] = {{0, 1}, {1, 0}, {1, 2}, {2, 1}, {2, 0}, {0, 2}};
    for (int q = 0; q < 6; ++q) { for (int j = 0; j < 3; ++j) pp.B[q][j] = B[bab[q][0]][bab[q][1]][j]; pp.B[q][3] = 1; }
    for (int k = 0; k < 3; ++k) { for (int j = 0; j < 3; ++j) pp.C[k][j] = Cs[k][j]; pp.C[k][3] = 1; }
    static const int eab[3][2] = {{0, 1}, {0, 2}, {1, 2}};   // (on_edge's edges)
    pp.swap = pp.straight = pp.smooth = 0;
    for (int q = 0; q < 3; ++q) {
        const int a = eab[q][0], b = eab[q][1];
        if (K3[b] < K3[a]) pp.swap |= 1u << q;
        if (!bent[a][b] && !bent[b][a]) pp.straight |= 1u << q;
        if (pts.smooth_edge(a, b)) pp.smooth |= 1u << q;
    }
    pp.pa = tr.polyattr;
    {   // the screen's winding against the DS's, from the flat triangle (as keep, below)
        auto ca = [](const V3 &p0, const V3 &p1, const V3 &p2) {
            const float x0 = p0.clip[0] / p0.clip[3], y0 = p0.clip[1] / p0.clip[3], x1 = p1.clip[0] / p1.clip[3], y1 = p1.clip[1] / p1.clip[3];
            const float x2 = p2.clip[0] / p2.clip[3], y2 = p2.clip[1] / p2.clip[3];
            return (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
        };
        const float flat_area = ca(c[0], c[1], c[2]);
        pp.flip = std::fabs(flat_area) > 1e-7f && std::fabs(ds_area) > 1e-3f ? ((flat_area > 0) == (ds_area > 0) ? 1.0f : -1.0f) : -1.0f;
    }
    pp.wlo = wlo; pp.pad1 = 0;
    pp.slot = (uint32_t)_fs.verts.size();
    _fs.patches.push_back(pp);
    // (a player's: its pieces into the silhouette's player depth too -- the flat triangles alone left the rounded
    //  surface's bulges "in front of" the player, painted as hidden: sil_pn_vs)
    if (sil_players && sil_player(tr.polyattr)) {
        _fs.sil_pn.push_back(pp.slot);
        // (and its flat triangle out of the silhouette: drawn, the player is the rounded surface alone -- the flat
        // one left the hidden player's shape the DS's blocky body, below, after the passes)
        note_rounded(tr);
    }
    _fs.verts.resize(_fs.verts.size() + 27);   // (not zeroed: the GPU writes them)
    _fs.batches.back().count += 27;
    _fs.pn_xscale = xscale; _fs.pn_yscale = yscale;
    std::memcpy(_fs.pn_proj, pn_proj, sizeof _fs.pn_proj);
    if (yshift != 0 && yscale != 0) clip_rows(_fs.pn_proj, 1.0f, yshift / yscale);   // (the kernel's y times yscale: slid as clip_y)
    return true;
}

// The pieces facing the camera into out (three corners each, 27 at most), how many corners; -1: one of its points is
// behind the camera, drawn flat, as the DS clips it. Reads only this triangle's: cut_all_curved's, many at once
int SceneBuild::cut_curved(const V3 *c, const HiresTri &tr, const CurvedShape &shape, float ds_area, V3 *out) const {
    const CurvePoints<CurvedShape> pts{shape};
    const auto &P = shape.P;
    const auto &B = shape.B;
    const auto &bent = shape.bent;
    auto vert = [&](int i, int j) {   // lattice point: i steps toward corner 1, j toward corner 2
        const float v = (float)i / L, w = (float)j / L, u = 1 - v - w;
        V3 o = c[0];
        float e[3];
        int ea, eb, em;
        const bool edge_pt = pts.on_edge(i, j, ea, eb, em);
        if (edge_pt) {
            const float t1 = (float)em / L, t0 = (float)(L - em) / L;
            for (int q = 0; q < 3; ++q)
                e[q] = P[ea][q] * t0 * t0 * t0 + 3 * B[ea][eb][q] * t0 * t0 * t1 + 3 * B[eb][ea][q] * t0 * t1 * t1 + P[eb][q] * t1 * t1 * t1;
        } else pts.at(u, v, w, e);
        for (int q = 0; q < 4; ++q) o.color[q] = c[0].color[q] * u + c[1].color[q] * v + c[2].color[q] * w;
        if (edge_pt && pts.smooth_edge(ea, eb)) {   // texture: along the smooth edge (above), from its lower-keyed end
            float d[3], dd = 0, dq = 0;
            for (int j = 0; j < 3; ++j) { d[j] = P[eb][j] - P[ea][j]; dd += d[j] * d[j]; dq += (e[j] - P[ea][j]) * d[j]; }
            const float t = dd > 1e-12f ? std::clamp(dq / dd, 0.0f, 1.0f) : (float)em / L;
            for (int k2 = 0; k2 < 2; ++k2) o.uv[k2] = c[ea].uv[k2] * (1 - t) + c[eb].uv[k2] * t;
        } else {   // texture: where the point lies over the triangle's own plane (its corners'
            // barycentrics there, past 0..1 beyond the old edge) -- a flat face's picture
            // carries on out to the rounded outline, not stretched into scallops
            float e1[3], e2[3], q[3];
            for (int j = 0; j < 3; ++j) { e1[j] = P[1][j] - P[0][j]; e2[j] = P[2][j] - P[0][j]; }
            float tmp[3];
            pts.at(u, v, w, tmp);
            for (int j = 0; j < 3; ++j) q[j] = tmp[j] - P[0][j];
            const float d00 = e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2], d01 = e1[0] * e2[0] + e1[1] * e2[1] + e1[2] * e2[2];
            const float d11 = e2[0] * e2[0] + e2[1] * e2[1] + e2[2] * e2[2];
            const float d20 = q[0] * e1[0] + q[1] * e1[1] + q[2] * e1[2], d21 = q[0] * e2[0] + q[1] * e2[1] + q[2] * e2[2];
            const float den = d00 * d11 - d01 * d01;
            float pv = v, pw = w;
            if (std::fabs(den) > 1e-12f) { pv = (d11 * d20 - d01 * d21) / den; pw = (d00 * d21 - d01 * d20) / den; }
            const float pu = 1 - pv - pw;
            for (int k2 = 0; k2 < 2; ++k2) o.uv[k2] = c[0].uv[k2] * pu + c[1].uv[k2] * pv + c[2].uv[k2] * pw;
        }
        for (int q = 0; q < 3; ++q) o.normal[q] = c[0].normal[q] * u + c[1].normal[q] * v + c[2].normal[q] * w;
        o.eye[0] = e[0]; o.eye[1] = e[1]; o.eye[2] = e[2]; o.eye[3] = 1;
        float cl[4];
        for (int q = 0; q < 4; ++q) cl[q] = pn_proj[q] * e[0] + pn_proj[4 + q] * e[1] + pn_proj[8 + q] * e[2] + pn_proj[12 + q];
        if (cl[3] <= 1e-4f) { o.clip[3] = -1; return o; }
        // as the triangles' own: x narrowed for the wide view; but the depth the flat triangle
        // has there -- the outline rounds, while what lies on the surface (a star's eyes, a
        // decal a hair in front) stays in front of it, and parts meet as they always did
        o.clip[0] = cl[0] * xscale; o.clip[1] = clip_y(cl[1], cl[3], yscale, yshift); o.clip[3] = cl[3];
        float fz = 0, fw = 0;
        for (int q = 0; q < 3; ++q) { const float bq = q == 0 ? u : q == 1 ? v : w; fz += c[q].clip[2] * bq; fw += c[q].clip[3] * bq; }
        o.clip[2] = fw > 1e-6f ? fz / fw * cl[3] : (cl[2] + cl[3]) * 0.5f;
        if (fw > 1e-6f) o.eye[3] = -fw;   // the flat triangle's w there, for a far frame's depths (eye.w is not drawn)
        if (edge_pt && !bent[ea][eb] && !bent[eb][ea]) {   // a straight edge: where the triangle's own edge is, exactly
            const float t1 = (float)em / L, t0 = (float)(L - em) / L;
            for (int q = 0; q < 4; ++q) o.clip[q] = c[ea].clip[q] * t0 + c[eb].clip[q] * t1;
            if (em == 0) for (int q = 0; q < 4; ++q) o.clip[q] = c[ea].clip[q];
            if (em == L) for (int q = 0; q < 4; ++q) o.clip[q] = c[eb].clip[q];
        }
        return o;
    };
    V3 grid[L + 1][L + 1];
    for (int i = 0; i <= L; ++i)
        for (int j = 0; i + j <= L; ++j) {
            grid[i][j] = vert(i, j);
            if (grid[i][j].clip[3] < 0) return -1;   // a point behind the camera: drawn flat, as the DS clips it
        }
    // each piece kept or not as the DS keeps a triangle: by which way it faces the camera.
    // The screen's y runs down on the DS and up here, so a piece's area here has the opposite
    // sign to the DS's -- found from the triangle itself while it is not edge-on
    auto clip_area = [](const V3 &p0, const V3 &p1, const V3 &p2) {
        const float x0 = p0.clip[0] / p0.clip[3], y0 = p0.clip[1] / p0.clip[3], x1 = p1.clip[0] / p1.clip[3], y1 = p1.clip[1] / p1.clip[3];
        const float x2 = p2.clip[0] / p2.clip[3], y2 = p2.clip[1] / p2.clip[3];
        return (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    };
    const uint32_t pa = tr.polyattr;
    const float flat_area = clip_area(c[0], c[1], c[2]);
    const float flip = std::fabs(flat_area) > 1e-7f && std::fabs(ds_area) > 1e-3f ? ((flat_area > 0) == (ds_area > 0) ? 1.0f : -1.0f) : -1.0f;
    auto keep = [&](const V3 &p0, const V3 &p1, const V3 &p2) {
        if ((pa & 0xC0) == 0xC0) return true;
        const float ds = clip_area(p0, p1, p2) * flip;
        return ds > 0 ? (pa & 0x40) != 0 : (pa & 0x80) != 0;
    };
    int n = 0;
    auto piece = [&](const V3 &p0, const V3 &p1, const V3 &p2) {
        if (!keep(p0, p1, p2)) return;
        out[n++] = p0; out[n++] = p1; out[n++] = p2;
    };
    for (int i = 0; i < L; ++i)
        for (int j = 0; i + j < L; ++j) {
            piece(grid[i][j], grid[i + 1][j], grid[i][j + 1]);
            if (i + j + 1 < L) piece(grid[i + 1][j], grid[i + 1][j + 1], grid[i][j + 1]);
        }
    return n;
}

}  // namespace scene
