// Wide walls: a backdrop wall lengthened sideways in widescreen (wide_walls.h)
#include "core/scene/wide_walls.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>

#include "core/pack/addons.h"
#include "core/util/json.h"

namespace scene {

const std::vector<WideWall> &wide_wall_list() {
    static std::vector<WideWall> all;
    static std::once_flag once;
    std::call_once(once, [] {
        json::Value root;
        if (!json::parse_file(addon_textures_dir() + "/wide_walls.json", root) || !root.is_array()) return;
        for (size_t i = 0; i < root.size(); ++i) {
            const json::Value &e = root[i];
            WideWall w;
            for (size_t k = 0; k < e["keys"].size(); ++k) w.keys.push_back(std::strtoull(e["keys"][k].str.c_str(), nullptr, 16));
            if (!e["reach"].is_null()) w.reach = std::clamp(e["reach"].as_double(), 0.0, 8.0);
            w.stretch = e["stretch"].type == json::Value::boolean && e["stretch"].b;
            if (!e["spread"].is_null()) w.spread = std::clamp(e["spread"].as_double(), 1.0, 4.0);
            if (!w.keys.empty() && w.reach > 0) all.push_back(w);
        }
    });
    return all;
}

namespace {

struct V3 { double x, y, z; };
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 unit(V3 a) { const double l = std::sqrt(dot(a, a)); return l > 0 ? a * (1 / l) : a; }
V3 eye(const HiresTri &t, int k) { return {t.ex[k], t.ey[k], t.ez[k]}; }

void project(HiresTri &o, int k, const float *proj) {
    const double e[4] = {o.ex[k], o.ey[k], o.ez[k], 1};
    double cl[4];
    for (int i = 0; i < 4; ++i) cl[i] = proj[i] * e[0] + proj[4 + i] * e[1] + proj[8 + i] * e[2] + proj[12 + i] * e[3];
    if (cl[3] <= 1e-6) return;
    o.x[k] = (float)((cl[0] / cl[3] + 1) * (DS_W / 2.0));
    o.y[k] = (float)((1 - cl[1] / cl[3]) * (DS_H / 2.0));
    o.z[k] = (float)(cl[2] / cl[3] * 0.5 + 0.5);
    o.w[k] = (float)cl[3];
}

// one flat panel: its triangles (indices into out), its facing and offset
struct Panel { V3 n; double d; std::vector<size_t> tris; };

}  // namespace

bool wide_walls_apply(const HiresTri *t, uint32_t n, const std::vector<uint64_t> &tri_key, const float *proj,
                      std::vector<HiresTri> &out) {
    bool any = false;
    for (const WideWall &w : wide_wall_list())
        for (uint32_t i = 0; i < n && !any; ++i)
            any = tri_key[i] && std::find(w.keys.begin(), w.keys.end(), tri_key[i]) != w.keys.end();
    if (!any) return false;
    out.assign(t, t + n);
    for (const WideWall &w : wide_wall_list()) {
        if (w.spread > 1) {   // spread: the outer quarters' corners pushed out, each in its own depth
            const double in0 = DS_W * 0.25, in1 = DS_W * 0.75;
            for (uint32_t i = 0; i < n; ++i) {
                if (!tri_key[i] || std::find(w.keys.begin(), w.keys.end(), tri_key[i]) == w.keys.end()) continue;
                HiresTri &o = out[i];
                for (int k = 0; k < 3; ++k) {
                    const double x = o.x[k];
                    const double to = x > in1 ? in1 + (x - in1) * w.spread : x < in0 ? in0 - (in0 - x) * w.spread : x;
                    if (to == x || std::fabs(proj[0]) < 1e-9) continue;
                    // (the eye x giving that screen x: clip x is linear in it, clip w is not changed by it)
                    const double cw = proj[3] * o.ex[k] + proj[7] * o.ey[k] + proj[11] * o.ez[k] + proj[15];
                    if (cw <= 1e-6 || std::fabs(proj[3]) > 1e-9) continue;
                    const double ndc = to / (DS_W / 2.0) - 1;
                    o.ex[k] = (float)((ndc * cw - (proj[4] * o.ey[k] + proj[8] * o.ez[k] + proj[12])) / proj[0]);
                    project(o, k, proj);
                }
            }
            continue;
        }
        // its triangles, by the panel they lie in
        std::vector<Panel> panels;
        double size = 0;
        for (uint32_t i = 0; i < n; ++i) {
            if (!tri_key[i] || std::find(w.keys.begin(), w.keys.end(), tri_key[i]) == w.keys.end()) continue;
            const V3 a = eye(t[i], 0), b = eye(t[i], 1), c = eye(t[i], 2);
            const V3 cr = cross(b - a, c - a);
            if (dot(cr, cr) < 1e-12) continue;
            const V3 nn = unit(cr);
            size = std::max({size, std::sqrt(dot(b - a, b - a)), std::sqrt(dot(c - a, c - a))});
            Panel *p = nullptr;
            for (Panel &q : panels)
                if (std::fabs(std::fabs(dot(q.n, nn)) - 1) < 2e-3 && std::fabs(dot(q.n, a) - q.d) < 1e-3 * (1 + std::fabs(q.d) + size)) { p = &q; break; }
            if (!p) { panels.push_back(Panel{nn, dot(nn, a), {}}); p = &panels.back(); }
            p->tris.push_back(i);
        }
        if (static const bool tr = std::getenv("SM64DS_WALL_TRACE") != nullptr; tr) {
            std::fprintf(stderr, "wide walls: %zu panels:", panels.size());
            for (const Panel &q : panels) std::fprintf(stderr, " %zu", q.tris.size());
            std::fprintf(stderr, "\n");
        }
        for (Panel &p : panels) {
            // the panel's upright: its edges that run most up the screen, their mean direction; along: across it
            V3 up{0, 0, 0};
            for (size_t i : p.tris)
                for (int k = 0; k < 3; ++k) {
                    const int l = (k + 1) % 3;
                    const double sx = std::fabs(t[i].x[l] - t[i].x[k]), sy = std::fabs(t[i].y[l] - t[i].y[k]);
                    if (sy < 1 || sx > 0.25 * sy) continue;
                    V3 e = eye(t[i], l) - eye(t[i], k);
                    if (t[i].y[l] > t[i].y[k]) e = e * -1;   // (pointing up the screen)
                    up = up + unit(e);
                }
            V3 along;
            if (dot(up, up) > 1e-12) {
                up = unit(up);
                along = unit(cross(up, p.n));
            } else {   // (no edge runs up the screen -- a floor: across it, the view's sideways laid in it)
                const V3 X{1, 0, 0};
                along = unit(X - p.n * dot(X, p.n));
                up = unit(cross(p.n, along));
            }
            if (dot(along, {1, 0, 0}) < 0) along = along * -1;
            // its two ends: the corners least and most along it
            double s0 = 1e30, s1 = -1e30;
            for (size_t i : p.tris)
                for (int k = 0; k < 3; ++k) { const double s = dot(eye(t[i], k), along); s0 = std::min(s0, s); s1 = std::max(s1, s); }
            const double span = s1 - s0;
            if (span <= 0) continue;
            // the end nearer a side of the screen (the other is the corner it shares, or the room's middle)
            double x0 = 0, x1 = 0;
            int c0 = 0, c1 = 0;
            for (size_t i : p.tris)
                for (int k = 0; k < 3; ++k) {
                    const double s = dot(eye(t[i], k), along);
                    if (s - s0 < 0.01 * span) { x0 += t[i].x[k]; ++c0; }
                    if (s1 - s < 0.01 * span) { x1 += t[i].x[k]; ++c1; }
                }
            if (!c0 || !c1) continue;
            x0 /= c0; x1 /= c1;
            // each end near a side of the screen (within a quarter of it); else the nearer one (the other is the corner
            // it shares, or the room's middle)
            auto edge_gap = [](double x) { return std::min(x, DS_W - x); };
            bool out0 = edge_gap(x0) < DS_W / 4.0, out1 = edge_gap(x1) < DS_W / 4.0;
            if (!out0 && !out1) (edge_gap(x1) < edge_gap(x0) ? out1 : out0) = true;
            const double move = w.reach * span;
            if (static const bool tr = std::getenv("SM64DS_WALL_TRACE") != nullptr; tr)
                std::fprintf(stderr, "  panel %zu tris: along %.0f..%.0f, ends at x %.0f %.0f, out %d %d\n", p.tris.size(), s0, s1, x0, x1, out0, out1);
            // how the panel maps the texture along it: u and v per unit along (each triangle's own map, averaged)
            double du = 0, dv = 0;
            int nm = 0;
            for (size_t i : p.tris) {
                double S[3], T[3];
                for (int k = 0; k < 3; ++k) { S[k] = dot(eye(t[i], k), along); T[k] = dot(eye(t[i], k), up); }
                const double det = (S[1] - S[0]) * (T[2] - T[0]) - (S[2] - S[0]) * (T[1] - T[0]);
                if (std::fabs(det) < 1e-9) continue;
                du += ((t[i].u[1] - t[i].u[0]) * (T[2] - T[0]) - (t[i].u[2] - t[i].u[0]) * (T[1] - T[0])) / det;
                dv += ((t[i].v[1] - t[i].v[0]) * (T[2] - T[0]) - (t[i].v[2] - t[i].v[0]) * (T[1] - T[0])) / det;
                ++nm;
            }
            if (!nm) continue;
            du /= nm; dv /= nm;
            for (int side = 0; side < 2; ++side) {
                if (!(side ? out1 : out0)) continue;
                const double sign = side ? 1 : -1, end = side ? s1 : s0;
                const V3 off = along * (sign * move);
                const double mid = (s0 + s1) / 2;
                for (size_t i : p.tris)
                    for (int k = 0; k < 3; ++k) {
                        const double s = dot(eye(t[i], k), along);
                        // (the end's corners all the way; stretched, each corner on that side by how far out it lies)
                        const double f = w.stretch ? std::max(0.0, (s - mid) / (end - mid))
                                                   : (std::fabs(s - end) < 0.01 * span ? 1.0 : 0.0);
                        if (f <= 0) continue;
                        HiresTri &o = out[i];
                        o.ex[k] = (float)(o.ex[k] + off.x * f); o.ey[k] = (float)(o.ey[k] + off.y * f); o.ez[k] = (float)(o.ez[k] + off.z * f);
                        o.u[k] = (float)(o.u[k] + du * sign * move * f);
                        o.v[k] = (float)(o.v[k] + dv * sign * move * f);
                        project(o, k, proj);
                    }
            }
        }
    }
    return true;
}

}  // namespace scene
