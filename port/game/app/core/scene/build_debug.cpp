// The scene build's traces and test pictures (scene_build.h), each off unless its environment variable is set
// (docs/TESTING.md). Nothing here changes the picture otherwise.
#include "core/scene/scene_build.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>
#include "core/ds.h"
#include "core/game/guest.h"
#include "core/game/step.h"
#include "core/pack/pack.h"
#include "core/scene/level_look.h"
#include "core/settings/settings.h"

using namespace pack;

namespace scene {

// any of the traces that look at each triangle (asked once: the triangles' own path stays clear of them)
const bool SceneBuild::tracing = [] {
    for (const char *v : {"SM64DS_SKIP_ATTR", "SM64DS_NO_DEPTH_EQUAL", "SM64DS_TEX_WHERE", "SM64DS_RT_TRACE", "SM64DS_KELP_TRACE"})
        if (std::getenv(v)) return true;
    return false;
}();

// SM64DS_SLIVER_TRACE: long thin triangles on the screen, as they flicker
void SceneBuild::trace_slivers() {
    const int sliver_k = in.sliver_k, native_n = in.native_n;
    const bool exact_mixed_any = in.exact_mixed_any;
    if (static const bool sl = std::getenv("SM64DS_SLIVER_TRACE") != nullptr; sl) {
        int shown = 0;
        for (uint32_t i = 0; i < tri_count && shown < 6; ++i) {
            const HiresTri &q = t[i];
            if (q.w[0] <= 0 || q.w[1] <= 0 || q.w[2] <= 0) continue;
            float L = 0;
            for (int k = 0; k < 3; ++k) L = std::max(L, fhyp(q.x[(k + 1) % 3] - q.x[k], q.y[(k + 1) % 3] - q.y[k]));
            const float A = std::fabs((q.x[1] - q.x[0]) * (q.y[2] - q.y[0]) - (q.y[1] - q.y[0]) * (q.x[2] - q.x[0])) * 0.5f;
            if (L < 60 || A <= 1e-4f || 2 * A / L > 0.5f) continue;
            const bool onscreen = std::max({q.x[0], q.x[1], q.x[2]}) > 0 && std::min({q.x[0], q.x[1], q.x[2]}) < DS_W &&
                                  std::max({q.y[0], q.y[1], q.y[2]}) > 0 && std::min({q.y[0], q.y[1], q.y[2]}) < DS_H;
            if (!onscreen) continue;
            ++shown;
            std::fprintf(stderr, "sliver %u (k %d/%d%s): tex %016llx pa %08x part %u ident %08x, %.0f px long %.3f wide; corners %.1f,%.1f w%.2f | %.1f,%.1f w%.2f | %.1f,%.1f w%.2f\n",
                         hp->frame, sliver_k, native_n, exact_mixed_any ? " mixed" : "", q.tex < hp->tex_count ? (unsigned long long)keys[q.tex] : 0ull, q.polyattr, q.part, q.ident, L, 2 * A / L,
                         q.x[0], q.y[0], q.w[0], q.x[1], q.y[1], q.w[1], q.x[2], q.y[2], q.w[2]);
        }
    }
}

// SM64DS_ORTHO="x0,z0,x1,z1,frac" (map renders): every triangle laid straight down onto the
// world rectangle x0..x1, z0..z1 (game units; +z down the picture), a square in the middle of
// the screen frac of its height -- an orthographic view from above. The sky and the players are
// left out. (Pair it with a camera high above, looking down wide, so nothing is culled.)
void SceneBuild::lay_flat() {
    if (const char *oe = std::getenv("SM64DS_ORTHO")) {
        float o[5] = {-8192, -8192, 8192, 8192, 0.7f};
        std::sscanf(oe, "%f,%f,%f,%f,%f", &o[0], &o[1], &o[2], &o[3], &o[4]);
        thread_local std::vector<HiresTri> ortho;
        ortho.clear();
        const float *V = _fx_view;
        for (uint32_t i = 0; i < tri_count; ++i) {
            HiresTri tr = t[i];
            if (tr.tex != ~0u && tr.tex < material.size() && material[tr.tex] == 6) continue;   // the sky
            if (tr.tex != ~0u && tr.tex < keys.size() && (g_player_tex.empty() ? _fs.matid_keys : _fs.player_keys).count(keys[tr.tex])) continue;   // the players
            if ((tr.polyattr >> 4 & 3) == 3) continue;   // shadow volumes
            bool ok = true;
            for (int k = 0; k < 3; ++k) {
                const float e[3] = {tr.ex[k] - V[9], tr.ey[k] - V[10], tr.ez[k] - V[11]};
                float W[3];
                for (int r = 0; r < 3; ++r) W[r] = (e[0] * V[r * 3] + e[1] * V[r * 3 + 1] + e[2] * V[r * 3 + 2]) * 8.0f;   // view units -> game units
                const float u = (W[0] - o[0]) / (o[2] - o[0]), v = (W[2] - o[1]) / (o[3] - o[1]);
                const float S = o[4] * DS_H;
                tr.x[k] = DS_W / 2.0f + (u - 0.5f) * S;
                tr.y[k] = DS_H / 2.0f + (v - 0.5f) * S;
                tr.z[k] = std::clamp(0.5f - W[1] / 40000.0f, 0.001f, 0.999f);   // higher: nearer
                tr.w[k] = 1.0f;
                ok &= std::isfinite(tr.x[k]) && std::isfinite(tr.y[k]);
            }
            if (ok) ortho.push_back(tr);
        }
        t = ortho.data();
        tri_count = (uint32_t)ortho.size();
    }
}

// SM64DS_RT_TRACE: the fences in the last ray tracer; SM64DS_VIEW_CHECK: which way is up
void SceneBuild::trace_view() {
    if (std::getenv("SM64DS_RT_TRACE")) {
        std::fprintf(stderr, "rtfence %u: %zu fence verts in the ray tracer (%zu bolts), %zu verts in all\n", hp->frame, _fs.fence_rt_count, _fs.fence_rt_paint, _fs.rt_verts.size() / 3);
        _fs.fence_rt_count = _fs.fence_rt_paint = 0;
    }
    if (std::getenv("SM64DS_VIEW_CHECK")) {   // debugging: the biggest face's normal in the world (a flat floor: straight up)
        const float *V = _fx_view;
        float best = 0, bn[3] = {0, 0, 0};
        for (uint32_t i = 0; i < tri_count; ++i) {
            const HiresTri &tr = t[i];
            const float a[3] = {tr.ex[1] - tr.ex[0], tr.ey[1] - tr.ey[0], tr.ez[1] - tr.ez[0]}, b[3] = {tr.ex[2] - tr.ex[0], tr.ey[2] - tr.ey[0], tr.ez[2] - tr.ez[0]};
            float n[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
            float w[3];
            for (int r = 0; r < 3; ++r) w[r] = n[0] * V[r * 3] + n[1] * V[r * 3 + 1] + n[2] * V[r * 3 + 2];
            const float l = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
            if (l > best && std::fabs(w[1]) > 0.8f * l) { best = l; for (int k = 0; k < 3; ++k) bn[k] = w[k] / l * (w[1] < 0 ? -1 : 1); }
        }
        std::fprintf(stderr, "viewcheck %u: biggest flat face's world normal %.4f %.4f %.4f (tilt %.2f deg)\n", hp->frame, bn[0], bn[1], bn[2], std::acos(std::min(1.0f, bn[1])) * 57.29578f);
    }
}

// SM64DS_SC_TRACE="x,y,z" (debugging, game units): the smooth normals (in the world) at the scenery
// corner there, each frame -- they should hold still as the camera moves
void SceneBuild::trace_scenery_normal() {
    static float scp[3];
    static const bool sct = [] { const char *e = std::getenv("SM64DS_SC_TRACE"); return e && std::sscanf(e, "%f,%f,%f", &scp[0], &scp[1], &scp[2]) == 3; }();
    if (sct) {
        const float *V = _fx_view;
        float pe[3];
        for (int c = 0; c < 3; ++c) pe[c] = V[9 + c] + V[c] * scp[0] / 8 + V[3 + c] * scp[1] / 8 + V[6 + c] * scp[2] / 8;
        float best = 1e9f; uint64_t bk = 0;
        for (uint32_t i = 0; i < tri_count; ++i)
            for (int k = 0; k < 3; ++k) {
                const float d = fhyp(t[i].ex[k] - pe[0], fhyp(t[i].ey[k] - pe[1], t[i].ez[k] - pe[2]));
                if (d < best) { best = d; bk = pn_key(t[i].ex[k], t[i].ey[k], t[i].ez[k]); }
            }
        const PnCorner *it = sc_corner.find(bk);
        std::fprintf(stderr, "sc %u: nearest corner %.2f units off;", hp->frame, best * 8);
        if (it)
            for (int g = 0; g < it->groups; ++g) {
                const float *n = it->n[g];
                float w[3];
                for (int r = 0; r < 3; ++r) w[r] = n[0] * V[r * 3] + n[1] * V[r * 3 + 1] + n[2] * V[r * 3 + 2];
                std::fprintf(stderr, " group %d: %.3f %.3f %.3f", g, w[0], w[1], w[2]);
            }
        std::fprintf(stderr, "\n");
    }
}

// SM64DS_SKIP_ATTR, SM64DS_NO_DEPTH_EQUAL: polygons left out
bool SceneBuild::skip_for_debug(uint32_t pa) {
    // SM64DS_SKIP_ATTR="polyattr[,polyattr...]" drops polygons with that POLYGON_ATTR (as SM64DS_TRI_DUMP prints it)
    static const std::vector<uint32_t> skip_tex = [] {
        std::vector<uint32_t> v;
        for (const char *q = std::getenv("SM64DS_SKIP_ATTR"); q && *q;) {
            char *e = nullptr;
            v.push_back((uint32_t)std::strtoul(q, &e, 16));
            q = (e && *e == ',') ? e + 1 : nullptr;
        }
        return v;
    }();
    if (!skip_tex.empty() &&
        std::find(skip_tex.begin(), skip_tex.end(), pa) != skip_tex.end()) return true;
    static const bool no_eq = std::getenv("SM64DS_NO_DEPTH_EQUAL") != nullptr;   // drop depth-equal polygons
    return no_eq && (pa & 0x4000);
}

// SM64DS_TEX_WHERE=key[,key..] (debugging): where those textures are drawn -- each
// triangle's centre and normal in the world (game units) and the camera, every 30 frames
void SceneBuild::trace_where(const HiresTri &tr) {
    static const std::vector<uint64_t> where = [] {
        std::vector<uint64_t> v;
        for (const char *q = std::getenv("SM64DS_TEX_WHERE"); q && *q;) {
            char *e = nullptr;
            v.push_back(std::strtoull(q, &e, 16));
            q = (e && *e == ',') ? e + 1 : nullptr;
        }
        return v;
    }();
    if (!where.empty() && tr.tex != ~0u && hp->frame % 30 == 0) {
        const uint64_t ck = keys[tr.tex];
        for (uint64_t wk : where)
            if ((ck ^ ((uint64_t)(uint32_t)tsize[tr.tex * 2] << 48) ^ ((uint64_t)(uint32_t)tsize[tr.tex * 2 + 1] << 56)) == wk ||   // the pack's key: the size folded back out
                (wk >> 32 == 0 && reinterpret_cast<const HiresTex *>(_gsnap.at(hp->texs))[tr.tex].teximage == wk)) {   // or a TEXIMAGE (as SM64DS_TRI_DUMP prints it)
                const float *V = _fx_view;
                float c[3] = {0, 0, 0}, w[3], cam[3];
                for (int k = 0; k < 3; ++k) { c[0] += tr.ex[k] / 3; c[1] += tr.ey[k] / 3; c[2] += tr.ez[k] / 3; }
                const float d[3] = {c[0] - V[9], c[1] - V[10], c[2] - V[11]};
                for (int r = 0; r < 3; ++r) { w[r] = 8 * (d[0] * V[r * 3] + d[1] * V[r * 3 + 1] + d[2] * V[r * 3 + 2]); cam[r] = -8 * (V[9] * V[r * 3] + V[10] * V[r * 3 + 1] + V[11] * V[r * 3 + 2]); }
                std::fprintf(stderr, "texwhere %u %016llx: at %.0f %.0f %.0f (game units); camera %.0f %.0f %.0f\n", hp->frame,
                             (unsigned long long)wk, w[0], w[1], w[2], cam[0], cam[1], cam[2]);
            }
    }
}

// SM64DS_RT_TRACE: what the ray tracer holds, by texture
void SceneBuild::trace_rt_held(const HiresTri &tr) {
    static const bool on = std::getenv("SM64DS_RT_TRACE") != nullptr;
    if (!on) return;
    static std::unordered_map<uint64_t, std::array<double, 3>> st;   // count, longest edge sum, thinness sum
    static uint32_t at = 0;
    if (at != hp->frame) {
        if (at) {
            std::vector<std::pair<uint64_t, std::array<double, 3>>> v(st.begin(), st.end());
            std::sort(v.begin(), v.end(), [](auto &a, auto &b) { return a.second[0] * a.second[1] > b.second[0] * b.second[1]; });
            for (size_t q = 0; q < std::min<size_t>(v.size(), 8); ++q)
                std::fprintf(stderr, "rt %u: tex %016llx tris %.0f mean longest edge %.1f mean thinness %.2f\n", at, (unsigned long long)v[q].first,
                             v[q].second[0], v[q].second[1] / v[q].second[0], v[q].second[2] / v[q].second[0]);
        }
        st.clear(); at = hp->frame;
    }
    float L = 0, A2;
    float e[3][3];
    for (int k = 0; k < 3; ++k) { e[k][0] = tr.ex[(k + 1) % 3] - tr.ex[k]; e[k][1] = tr.ey[(k + 1) % 3] - tr.ey[k]; e[k][2] = tr.ez[(k + 1) % 3] - tr.ez[k]; L = std::max(L, std::sqrt(e[k][0] * e[k][0] + e[k][1] * e[k][1] + e[k][2] * e[k][2])); }
    const float cx = e[0][1] * e[1][2] - e[0][2] * e[1][1], cy = e[0][2] * e[1][0] - e[0][0] * e[1][2], cz = e[0][0] * e[1][1] - e[0][1] * e[1][0];
    A2 = std::sqrt(cx * cx + cy * cy + cz * cz);
    auto &q = st[tr.tex != ~0u ? keys[tr.tex] : 0];
    q[0] += 1; q[1] += L; q[2] += L > 0 ? A2 / (L * L) : 0;   // thinness: area / longest^2 (small: a sliver)
}

// SM64DS_KELP_TRACE: which floors grow kelp
void SceneBuild::trace_seabed(uint64_t key, float depth) {
    static const bool on = std::getenv("SM64DS_KELP_TRACE") != nullptr;
    if (!on) return;
    static std::map<uint64_t, std::array<float, 4>> seen;   // key: tris, min depth, max depth, area
    static uint32_t at = 0;
    if (at != hp->frame && hp->frame % 100 == 0 && !seen.empty()) {
        for (auto &[kk, v] : seen) std::fprintf(stderr, "kelp %u: stage %u key %016llx tris %.0f depth %.0f..%.0f\n", hp->frame, hp->sublevel, (unsigned long long)kk, v[0], v[1], v[2]);
        seen.clear();
    }
    at = hp->frame;
    auto &v = seen.try_emplace(key, std::array<float, 4>{0, 1e9f, -1e9f, 0}).first->second;
    v[0] += 1; v[1] = std::min(v[1], depth); v[2] = std::max(v[2], depth);
}

// SM64DS_BUILD_TIMES: each part's median, of the pictures with an in-between's blend and of the others
bool build_times() {
    static const bool on = std::getenv("SM64DS_BUILD_TIMES") != nullptr;
    return on;
}
void keep_build_time(unsigned f, const char *part, double ms) {
    struct Kept { std::mutex m; std::vector<std::pair<std::string, std::vector<double>>> part[2]; };
    static Kept &a = *new Kept;
    static const unsigned from = [] {
        std::atexit([] {
            for (int o = 0; o < 2; ++o) {
                std::string s;
                size_t count = 0;
                for (auto &[name, v] : a.part[o]) {
                    std::sort(v.begin(), v.end());
                    count = std::max(count, v.size());
                    char b[80];
                    const double mid = v[v.size() / 2], high = v[v.size() * 9 / 10];   // (and its 90th percentile, where that is well over)
                    if (high >= 0.01) { std::snprintf(b, sizeof b, high > mid * 1.5 + 0.05 ? " %s %.2f/%.2f" : " %s %.2f", name.c_str(), mid, high); s += b; }
                }
                std::fprintf(stderr, "build times, %s (%zu):%s\n", o ? "odd pictures" : "even pictures", count, s.c_str());
            }
        });
        return (unsigned)std::atoi(std::getenv("SM64DS_BUILD_TIMES"));
    }();
    if (f < from) return;
    std::lock_guard<std::mutex> l(a.m);
    for (auto &[q, v] : a.part[f & 1]) if (q == part) { v.push_back(ms); return; }
    a.part[f & 1].push_back({part, {ms}});
}

// SM64DS_CPU_TRACE: how long the triangles took, and the fences
void SceneBuild::trace_build(double done) {
    if (std::getenv("SM64DS_CPU_TRACE"))
        std::fprintf(stderr, "cpu %u: 3D build %.2f ms, %u triangles in, %zu vertices out (fences %zu, rounded %zu), %zu fence strips\n", hp->frame,
                     (done - build_t0) * 1e3, tri_count, _fs.verts.size(), fence_verts, curved_verts, _fs.fence_strips.size());
    if (std::getenv("SM64DS_CPU_TRACE") && !_fs.fence_strips.empty()) {
        const size_t built = _fs.fences.built;
        _fs.fences.built = 0;
        std::fprintf(stderr, "fences %u: built in %.3f ms (solid) + %.3f ms (see-through), %zu vertices, %zu indices, %zu shapes kept, %zu built now\n", hp->frame,
                     fence_ms[0] * 1e3, fence_ms[1] * 1e3, fence_verts, fence_idx, _fs.fences.kept(), built);
    }
}

// SM64DS_COVER_TRACE, SM64DS_GRASS_TRACE
void SceneBuild::trace_grass() {
    if (std::getenv("SM64DS_COVER_TRACE")) {   // debugging: which textures' covers hid blades this frame
        std::fprintf(stderr, "covers %u:", _hp.frame);
        for (const auto &[k, n] : _fs.cover_hits) std::fprintf(stderr, " %016llx x%d", (unsigned long long)k, n);
        std::fprintf(stderr, "\n");
        _fs.cover_hits.clear();
    }
    if (std::getenv("SM64DS_GRASS_TRACE"))   // debugging: the grass this frame
        std::fprintf(stderr, "grass %u: %zu triangles, %zu cells cached (%zu blades, %zu new, %zu on edges; %zu new planes, %zu new lines), %zu drawn, %zu flowers; left out %d far, %d behind, %d aside, %d covered; %zu movers\n", _hp.frame,
                     grass_tris.size(), _fs.grass.store ? _fs.grass.store->cache.size() : 0, _fs.grass.store ? _fs.grass.store->cached : 0, _fs.grass.grass_misses, _fs.grass.grass_edge_misses, _fs.grass.grass_new_planes, _fs.grass.grass_new_lines, _fs.grass.grass_inst.size(), _fs.grass.flower_inst.size(),
                     _fs.grass.grass_rej[0], _fs.grass.grass_rej[1], _fs.grass.grass_rej[2], _fs.grass.grass_rej[3], _fs.mover_trail.size());
}

// SM64DS_CPU_TRACE: the effects' cells
void SceneBuild::trace_effects() {
    if (std::getenv("SM64DS_CPU_TRACE"))
    {
        std::fprintf(stderr, "ambience %u: %zu lava cells (%zu pools), %zu drift, %zu mist, %zu drips, %zu motes\n", hp->frame, _fs.lava_cells.size() / 4, _fs.lava_pools,
                     drift.size(), _fs.mist_cells.size() / 4, _fs.drip_cells.size() / 8, _fs.mote_cells.size() / 4);
        for (const auto &bx : _fs.water_boxes)   // (game units)
            std::fprintf(stderr, "water %u: x %.0f..%.0f z %.0f..%.0f surface %.0f\n", hp->frame, bx[0] * 8, bx[2] * 8, bx[1] * 8, bx[3] * 8, bx[4] * 8);
    }
}

}  // namespace scene
