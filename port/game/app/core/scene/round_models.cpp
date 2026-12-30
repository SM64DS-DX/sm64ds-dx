// Round models: an N-sided wheel's sector pieces drawn round (round_models.h)
#include "core/scene/round_models.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <mutex>

#include "core/pack/addons.h"
#include "core/util/json.h"

namespace scene {

const std::vector<RoundModel> &round_model_list() {
    static std::vector<RoundModel> all;
    static std::once_flag once;
    std::call_once(once, [] {
        json::Value root;
        if (!json::parse_file(addon_textures_dir() + "/round_models.json", root) || !root.is_array()) return;
        for (size_t i = 0; i < root.size(); ++i) {
            const json::Value &e = root[i];
            RoundModel m;
            m.scene = (uint32_t)std::strtoul(e["scene"].str.c_str(), nullptr, 16);
            if (!e["sides"].is_null()) m.sides = e["sides"].as_int();
            for (size_t k = 0; k < e["axis"].size(); ++k) m.axis.push_back(std::strtoull(e["axis"][k].str.c_str(), nullptr, 16));
            for (size_t k = 0; k < e["keys"].size(); ++k) m.keys.push_back(std::strtoull(e["keys"][k].str.c_str(), nullptr, 16));
            if (m.sides >= 3 && !m.axis.empty() && !m.keys.empty()) all.push_back(m);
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

uint32_t mix_col(uint32_t a, uint32_t b, uint32_t c, double wa, double wb, double wc) {
    uint32_t o = 0;
    for (int s = 0; s < 32; s += 8) {
        const double v = ((a >> s) & 0xFF) * wa + ((b >> s) & 0xFF) * wb + ((c >> s) & 0xFF) * wc;
        o |= (uint32_t)std::clamp((int)std::lround(v), 0, 255) << s;
    }
    return o;
}

}  // namespace

bool round_models_apply(const RoundModel &m, const HiresTri *t, uint32_t n, const std::vector<uint64_t> &tri_key,
                        const float *proj, std::vector<HiresTri> &out) {
    auto in = [](const std::vector<uint64_t> &v, uint64_t k) { return k && std::find(v.begin(), v.end(), k) != v.end(); };
    // the wheel's middle and axis: the axis rings' corners' mean, their triangles' facing
    V3 c{0, 0, 0}, nn{0, 0, 0};
    int nc = 0;
    for (uint32_t i = 0; i < n; ++i) {
        if (!in(m.axis, tri_key[i])) continue;
        for (int k = 0; k < 3; ++k) { c = c + eye(t[i], k); ++nc; }
        V3 f = cross(eye(t[i], 1) - eye(t[i], 0), eye(t[i], 2) - eye(t[i], 0));
        if (dot(f, nn) < 0) f = f * -1;
        nn = nn + f;
    }
    if (nc < 9 || dot(nn, nn) <= 0) return false;
    c = c * (1.0 / nc);
    const V3 ax = unit(nn);
    V3 e1 = unit(cross(ax, std::fabs(ax.x) < 0.9 ? V3{1, 0, 0} : V3{0, 1, 0}));
    const V3 e2 = cross(ax, e1);
    const double sector = 2 * M_PI / m.sides;
    double rmax = 0;   // (the wheel's size: corners within a hundredth of it count as at the middle)
    for (uint32_t i = 0; i < n; ++i)
        if (in(m.axis, tri_key[i]))
            for (int k = 0; k < 3; ++k) { const V3 d = eye(t[i], k) - c; rmax = std::max(rmax, std::sqrt(dot(d, d) - dot(d, ax) * dot(d, ax))); }
    auto polar = [&](V3 p, double &r, double &a, double &h) {
        const V3 d = p - c;
        h = dot(d, ax);
        const double x = dot(d, e1), y = dot(d, e2);
        r = std::hypot(x, y);
        a = std::atan2(y, x);
    };
    auto project = [&](HiresTri &o, int k) {
        const double e[4] = {o.ex[k], o.ey[k], o.ez[k], 1};
        double cl[4];
        for (int i = 0; i < 4; ++i) cl[i] = proj[i] * e[0] + proj[4 + i] * e[1] + proj[8 + i] * e[2] + proj[12 + i] * e[3];
        if (cl[3] <= 1e-6) return;
        o.x[k] = (float)((cl[0] / cl[3] + 1) * (DS_W / 2.0));
        o.y[k] = (float)((1 - cl[1] / cl[3]) * (DS_H / 2.0));
        o.z[k] = (float)(cl[2] / cl[3] * 0.5 + 0.5);
        o.w[k] = (float)cl[3];
    };
    constexpr int K = 6;   // (each piece 6 x 6: a 30-degree edge in 5-degree chords, a tenth of a DS pixel off the circle)
    out.clear();
    out.reserve(n + 64 * K * K);
    bool any = false;
    for (uint32_t i = 0; i < n; ++i) {
        const HiresTri &q = t[i];
        if (!in(m.keys, tri_key[i])) { out.push_back(q); continue; }
        // a sector piece? every corner (but one at the middle) on one of two lines a sector apart
        double r[3], a[3], h[3];
        for (int k = 0; k < 3; ++k) polar(eye(q, k), r[k], a[k], h[k]);
        double a0 = 0, a1 = 0;
        bool have0 = false, ok = true;
        for (int k = 0; k < 3 && ok; ++k) {
            if (r[k] < rmax * 0.01) continue;
            if (!have0) { a0 = a[k]; have0 = true; continue; }
            double d = std::remainder(a[k] - a0, 2 * M_PI);
            if (std::fabs(d) < 0.01) continue;
            if (std::fabs(std::fabs(d) - sector) > 0.01) { ok = false; break; }
            if (a1 == 0) a1 = d;
            else if (std::fabs(d - a1) > 0.01) ok = false;
        }
        if (!ok || !have0 || a1 == 0) { out.push_back(q); continue; }
        const double mid = a0 + a1 / 2;   // (the sector's middle line)
        const V3 rm{e1.x * std::cos(mid) + e2.x * std::sin(mid), e1.y * std::cos(mid) + e2.y * std::sin(mid), e1.z * std::cos(mid) + e2.z * std::sin(mid)};
        const V3 tm = cross(ax, rm);
        any = true;
        // the piece cut K x K (barycentric), each point moved in onto its circle
        auto point = [&](int bi, int bj, HiresTri &o, int k) {
            const double wb = (double)bi / K, wc = (double)bj / K, wa = 1 - wb - wc;
            V3 p = eye(q, 0) * wa + eye(q, 1) * wb + eye(q, 2) * wc;
            double pr, pa, ph;
            polar(p, pr, pa, ph);
            const double al = std::remainder(pa - mid, 2 * M_PI);
            const double s = std::cos(al);   // (an N-gon about the middle onto the circle its edges touch)
            const V3 d = p - c - ax * ph;
            p = c + ax * ph + d * s;
            o.ex[k] = (float)p.x; o.ey[k] = (float)p.y; o.ez[k] = (float)p.z;
            o.u[k] = (float)(q.u[0] * wa + q.u[1] * wb + q.u[2] * wc);
            o.v[k] = (float)(q.v[0] * wa + q.v[1] * wb + q.v[2] * wc);
            o.color[k] = mix_col(q.color[0], q.color[1], q.color[2], wa, wb, wc);
            // its facing: as the piece's (in the sector's middle's frame), turned to this point's angle
            V3 nv{q.nx[0] * wa + q.nx[1] * wb + q.nx[2] * wc, q.ny[0] * wa + q.ny[1] * wb + q.ny[2] * wc, q.nz[0] * wa + q.nz[1] * wb + q.nz[2] * wc};
            const double na = dot(nv, ax), nr = dot(nv, rm), nt = dot(nv, tm);
            const double ca = std::cos(al), sa = std::sin(al);
            const V3 rp = rm * ca + tm * sa, tp = tm * ca - rm * sa;
            nv = unit(ax * na + rp * nr + tp * nt);
            o.nx[k] = (float)nv.x; o.ny[k] = (float)nv.y; o.nz[k] = (float)nv.z;
            project(o, k);
        };
        for (int bi = 0; bi < K; ++bi)
            for (int bj = 0; bi + bj < K; ++bj) {
                HiresTri o = q;
                point(bi, bj, o, 0); point(bi + 1, bj, o, 1); point(bi, bj + 1, o, 2);
                out.push_back(o);
                if (bi + bj + 1 < K) {
                    HiresTri o2 = q;
                    point(bi + 1, bj, o2, 0); point(bi + 1, bj + 1, o2, 1); point(bi, bj + 1, o2, 2);
                    out.push_back(o2);
                }
            }
    }
    return any;
}

}  // namespace scene
