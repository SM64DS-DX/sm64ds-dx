// Rounded stars (round_stars.h)
#include "core/scene/round_stars.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>

namespace scene {

namespace {

constexpr int kBodyTris = 20, kEyeTris = 12, kRim = 10;
constexpr float kSwell = 1.15f;       // the body's thickness at its middle, of the DS's (round, it looks thinner than the DS's ridges)
constexpr float kPointRound = 0.34f;  // how far along each side a point's rounding starts
constexpr float kDipRound = 0.42f;    // ... and a dip's
constexpr float kPointOut = 1.07f;    // the points' corners moved out first, so that rounded they reach as far as the DS's
constexpr float kEyeLift = 0.035f;    // the eyes over the surface, of the thickness

struct V3 { float x = 0, y = 0, z = 0; };
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 unit(V3 a) { const float l = std::sqrt(dot(a, a)); return l > 1e-12f ? a * (1 / l) : a; }
V3 eye(const HiresTri &t, int k) { return {t.ex[k], t.ey[k], t.ez[k]}; }
V3 facing(const HiresTri &t, int k) { return {t.nx[k], t.ny[k], t.nz[k]}; }

// where a corner lands: eye space, and its clip place in DS pixels (x w, y w, z w, w) -- each linear in eye space
struct Place {
    V3 e;
    float c[4] = {};
};
Place operator+(Place a, const Place &b) { a.e = a.e + b.e; for (int i = 0; i < 4; ++i) a.c[i] += b.c[i]; return a; }
Place operator*(Place a, float s) { a.e = a.e * s; for (float &q : a.c) q *= s; return a; }
Place operator-(const Place &a, const Place &b) { return a + b * -1.0f; }
Place place(const HiresTri &t, int k) { return {eye(t, k), {t.x[k] * t.w[k], t.y[k] * t.w[k], t.z[k] * t.w[k], t.w[k]}}; }

// A star found in the list, and its frame: a place is c + p.x e0 + p.y e1 + p.z e2, e0 and e1 two of its points from
// the middle, e2 half its thickness, toward its front (pole[0])
struct Star {
    uint32_t at = 0;
    Place pole[2], rim[kRim], c, e0, e1, e2;
    const HiresTri *pole_tri[2] = {};     // a corner of each, for its colour and shine
    int pole_k[2] = {};
    const HiresTri *rim_tri[kRim] = {};
    int rim_k[kRim] = {};
    V3 local(V3 e) const {
        const V3 d = e - c.e, a = e0.e, b = e1.e, n = e2.e;
        const float det = dot(a, cross(b, n));
        return {dot(d, cross(b, n)) / det, dot(d, cross(n, a)) / det, dot(d, cross(a, b)) / det};
    }
};

// The rounded star in that frame, the same for every star of one DS shape: worked out once
struct Shape {
    V3 rim[kRim];
    struct Point { V3 p, n; float mid; int a; float f; };   // (mid: 1 at the pole .. 0 at the rim; rim corner a to the next, f)
    struct Mesh { std::vector<Point> pts; std::vector<std::array<int, 3>> tris; } body[2], eyes;   // body: close, far
    bool have_eyes = false;
    std::vector<V3> outline, soft;   // the rim rounded, and rounder still (the body's contours toward its middle)
};

V3 mix(V3 a, V3 b, float f) { return a + (b - a) * f; }

// the closed rim with each corner replaced by a curve between its two sides
std::vector<V3> rounded(const V3 *rim, float points, float dips, float out, int steps, std::vector<float> *along) {
    std::vector<V3> o;
    for (int i = 0; i < kRim; ++i) {
        const bool point = i % 2 == 0;
        const V3 p = rim[i] * (point ? out : 1.0f), q0 = rim[(i + kRim - 1) % kRim] * (point ? 1.0f : out), q1 = rim[(i + 1) % kRim] * (point ? 1.0f : out);
        const float r = point ? points : dips;
        const V3 a = mix(p, q0, r), b = mix(p, q1, r);
        for (int s = 0; s < steps; ++s) {
            const float f = steps == 1 ? 0.5f : (float)s / (steps - 1);
            o.push_back(mix(mix(a, p, f), mix(p, b, f), f));
            if (along) along->push_back((float)i + (2 * f - 1) * r);
        }
    }
    return o;
}

// the surface at a share rho of the way out to outline point i: its contours rounder toward the middle
V3 surface(const std::vector<V3> &outline, const std::vector<V3> &soft, size_t i, float angle) {
    const float rho = std::sin(angle);
    V3 p = mix(soft[i], outline[i], rho * rho) * rho;
    p.z = kSwell * std::cos(angle);
    return p;
}

Shape::Mesh make_body(const V3 *rim, int steps, int rings, std::vector<V3> *keep_outline, std::vector<V3> *keep_soft) {
    Shape::Mesh m;
    std::vector<float> along;
    const std::vector<V3> outline = rounded(rim, kPointRound, kDipRound, kPointOut, steps, &along);
    std::vector<V3> soft = outline;   // (each place the mean of its neighbours', over and over: no crease runs to the middle)
    for (int pass = 0; pass < steps * steps; ++pass) {
        const std::vector<V3> was = soft;
        const size_t c = was.size();
        for (size_t i = 0; i < c; ++i) soft[i] = was[i] * 0.5f + (was[(i + 1) % c] + was[(i + c - 1) % c]) * 0.25f;
    }
    const int n = (int)outline.size();
    for (int side = 0; side < 2; ++side) {
        const int base = (int)m.pts.size();
        const float up = side ? -1.0f : 1.0f;
        m.pts.push_back({{0, 0, up * kSwell}, {}, 1, 0, 0});
        for (int r = 1; r <= rings; ++r)
            for (int i = 0; i < n; ++i) {
                V3 p = surface(outline, soft, i, (float)M_PI_2 * r / rings);
                p.z *= up;
                float w = along[i] < 0 ? along[i] + kRim : along[i];
                const int a = std::min((int)w, kRim - 1);
                m.pts.push_back({p, {}, 1 - std::sin((float)M_PI_2 * r / rings), a, w - a});
            }
        auto at = [&](int r, int i) { return base + 1 + (r - 1) * n + i % n; };
        auto add = [&](int a, int b, int c) { if (side) std::swap(b, c); m.tris.push_back({a, b, c}); };
        for (int i = 0; i < n; ++i) {
            add(base, at(1, i), at(1, i + 1));
            for (int r = 1; r < rings; ++r) { add(at(r, i), at(r + 1, i), at(r + 1, i + 1)); add(at(r, i), at(r + 1, i + 1), at(r, i + 1)); }
        }
    }
    if (keep_outline) { *keep_outline = outline; *keep_soft = soft; }
    return m;
}

// each point's facing, in eye space's measure of this star (its frame is not square): summed from its triangles, the
// two sides' rims as one
void face_points(Shape::Mesh &m, const Star &s, int rim_n) {
    const V3 a = s.e0.e, b = s.e1.e, c = s.e2.e;
    std::vector<V3> e(m.pts.size()), n(m.pts.size());
    for (size_t i = 0; i < e.size(); ++i) e[i] = a * m.pts[i].p.x + b * m.pts[i].p.y + c * m.pts[i].p.z;
    for (const auto &t : m.tris) {
        const V3 f = cross(e[t[1]] - e[t[0]], e[t[2]] - e[t[0]]);
        for (int k : t) n[k] = n[k] + f;
    }
    if (rim_n) {
        const size_t half = m.pts.size() / 2;
        for (int i = 0; i < rim_n; ++i) { const size_t p = half - rim_n + i, q = p + half; n[p] = n[q] = n[p] + n[q]; }
    }
    // kept as the frame's own covector, so any turn and size of the same star takes it to its eye space
    for (size_t i = 0; i < n.size(); ++i) { const V3 u = unit(n[i]); m.pts[i].n = {dot(u, a), dot(u, b), dot(u, c)}; }
    if (m.pts[0].n.z * m.pts[0].p.z < 0) for (auto &p : m.pts) p.n = p.n * -1.0f;   // (out of the star)
}

// the rounded surface over a place on the star's face: its height, by the contour through it
float height_at(const Shape &sh, float x, float y) {
    float lo = 0, hi = (float)M_PI_2;
    auto inside = [&](float angle) {
        bool in = false;
        const size_t n = sh.outline.size();
        V3 q = surface(sh.outline, sh.soft, n - 1, angle);
        for (size_t i = 0; i < n; ++i) {
            const V3 p = surface(sh.outline, sh.soft, i, angle);
            if ((p.y > y) != (q.y > y) && x < (q.x - p.x) * (y - p.y) / (q.y - p.y) + p.x) in = !in;
            q = p;
        }
        return in;
    };
    for (int i = 0; i < 18; ++i) { const float m = (lo + hi) / 2; (inside(m) ? hi : lo) = m; }
    return kSwell * std::cos(hi);
}

bool same(const V3 &a, const V3 &b) { return std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z) < 0.06f; }

Shape *shape_of(const Star &s) {
    thread_local std::deque<Shape> all;
    V3 rim[kRim];
    for (int i = 0; i < kRim; ++i) rim[i] = s.local(s.rim[i].e);
    for (Shape &sh : all) {
        bool ok = true;
        for (int i = 0; i < kRim && ok; ++i) ok = same(rim[i], sh.rim[i]);
        if (ok) return &sh;
    }
    if (all.size() >= 16) return nullptr;
    Shape &sh = all.emplace_back();
    std::copy(rim, rim + kRim, sh.rim);
    sh.body[0] = make_body(rim, 4, 6, &sh.outline, &sh.soft);
    sh.body[1] = make_body(rim, 2, 3, nullptr, nullptr);
    face_points(sh.body[0], s, 4 * kRim);
    face_points(sh.body[1], s, 2 * kRim);
    return &sh;
}

// The corners of a run of triangles, those at one place as one
struct Corner { V3 e; int uses = 0; uint32_t tri = 0; int k = 0; };
template <int Max>
int corners_of(const HiresTri *t, int n, Corner *c, int (*idx)[3]) {
    int count = 0;
    float size = 0;
    for (int k = 1; k < 3; ++k) size = std::max(size, std::fabs(t[0].ex[k] - t[0].ex[0]) + std::fabs(t[0].ey[k] - t[0].ey[0]) + std::fabs(t[0].ez[k] - t[0].ez[0]));
    const float near = size * 0.004f;
    for (int i = 0; i < n; ++i)
        for (int k = 0; k < 3; ++k) {
            const V3 e = eye(t[i], k);
            int j = 0;
            while (j < count && std::fabs(c[j].e.x - e.x) + std::fabs(c[j].e.y - e.y) + std::fabs(c[j].e.z - e.z) > near) ++j;
            if (j == count) {
                if (count == Max) return Max + 1;
                c[count++] = {e, 0, (uint32_t)i, k};
            }
            ++c[j].uses;
            idx[i][k] = j;
        }
    return count;
}

// whether t[0..20) is a star's body, and its frame
bool find_star(const HiresTri *t, Star &s) {
    Corner c[12];
    int idx[kBodyTris][3];
    if (corners_of<12>(t, kBodyTris, c, idx) != 12) return false;
    int pole[2], poles = 0;
    for (int j = 0; j < 12; ++j) {
        if (c[j].uses == 10 && poles < 2) pole[poles++] = j;
        else if (c[j].uses != 4) return false;
    }
    if (poles != 2) return false;
    int next[12];
    std::fill(next, next + 12, -1);
    for (int i = 0; i < kBodyTris; ++i)   // the front's ten triangles: each a side of the rim, all the same way round
        for (int k = 0; k < 3; ++k)
            if (idx[i][k] == pole[0]) next[idx[i][(k + 1) % 3]] = idx[i][(k + 2) % 3];
    int ring[kRim], j = -1;
    for (int q = 0; q < 12 && j < 0; ++q) if (next[q] >= 0) j = q;
    for (int i = 0; i < kRim; ++i) {
        if (j < 0 || j == pole[0] || j == pole[1]) return false;
        ring[i] = j;
        j = next[j];
    }
    if (j != ring[0]) return false;
    auto place_of = [&](int q) { return place(t[c[q].tri], c[q].k); };
    s.pole[0] = place_of(pole[0]);
    s.pole[1] = place_of(pole[1]);
    s.c = (s.pole[0] + s.pole[1]) * 0.5f;
    auto far = [&](int q) { const V3 d = c[q].e - s.c.e; return dot(d, d); };
    const int first = far(ring[0]) > far(ring[1]) ? 0 : 1;   // (the rim from a point)
    for (int i = 0; i < kRim; ++i) {
        const int q = ring[(i + first) % kRim];
        s.rim[i] = place_of(q);
        s.rim_tri[i] = &t[c[q].tri];
        s.rim_k[i] = c[q].k;
        const float a = far(q), b = far(ring[(i + first + 1) % kRim]);
        if (i % 2 == 0 ? a < b * 1.5f : b < a * 1.5f) return false;   // points and dips in turn
    }
    for (int p = 0; p < 2; ++p) { s.pole_tri[p] = &t[c[pole[p]].tri]; s.pole_k[p] = c[pole[p]].k; }
    s.e0 = s.rim[0] - s.c;
    s.e1 = s.rim[2] - s.c;
    s.e2 = (s.pole[0] - s.pole[1]) * 0.5f;
    return std::fabs(dot(s.e0.e, cross(s.e1.e, s.e2.e))) > 1e-9f;
}

uint32_t mix_col(uint32_t a, uint32_t b, float f) {
    if (a == b) return a;
    uint32_t o = 0;
    for (int s = 0; s < 32; s += 8) o |= (uint32_t)std::clamp((int)std::lround(((a >> s) & 0xFF) * (1 - f) + ((b >> s) & 0xFF) * f), 0, 255) << s;
    return o;
}

// The body's shine: the DS lays its texture by the way each corner faces (u and v linear in it), fitted from the
// corners, so each new point has the very texel the DS would give a corner facing so
struct Shine {
    bool ok = false;
    float u[4] = {}, v[4] = {};
};
bool solve4(float m[4][6]) {
    for (int c = 0; c < 4; ++c) {
        int p = c;
        for (int r = c + 1; r < 4; ++r) if (std::fabs(m[r][c]) > std::fabs(m[p][c])) p = r;
        if (std::fabs(m[p][c]) < 1e-5f) return false;
        std::swap(m[c], m[p]);
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const float f = m[r][c] / m[c][c];
            for (int q = c; q < 6; ++q) m[r][q] -= f * m[c][q];
        }
    }
    return true;
}
Shine shine_of(const Star &s) {
    Shine o;
    float m[4][6] = {};
    auto each = [&](auto &&f) {
        for (int i = 0; i < kRim; ++i) f(*s.rim_tri[i], s.rim_k[i]);
        for (int p = 0; p < 2; ++p) f(*s.pole_tri[p], s.pole_k[p]);
    };
    each([&](const HiresTri &t, int k) {
        const float a[6] = {t.nx[k], t.ny[k], t.nz[k], 1, t.u[k], t.v[k]};
        for (int r = 0; r < 4; ++r) for (int q = 0; q < 6; ++q) m[r][q] += a[r] * a[q];
    });
    if (!solve4(m)) return o;
    for (int r = 0; r < 4; ++r) { o.u[r] = m[r][4] / m[r][r]; o.v[r] = m[r][5] / m[r][r]; }
    o.ok = true;
    each([&](const HiresTri &t, int k) {
        const float u = o.u[0] * t.nx[k] + o.u[1] * t.ny[k] + o.u[2] * t.nz[k] + o.u[3], v = o.v[0] * t.nx[k] + o.v[1] * t.ny[k] + o.v[2] * t.nz[k] + o.v[3];
        if (std::fabs(u - t.u[k]) + std::fabs(v - t.v[k]) > 1.5f) o.ok = false;
    });
    return o;
}

// one mesh of a shape as this star's triangles
void emit(const Star &s, const Shape::Mesh &m, const HiresTri &like, bool shine, std::vector<HiresTri> &out) {
    const V3 a = s.e0.e, b = s.e1.e, c = s.e2.e;
    const float det = dot(a, cross(b, c));
    const V3 ra = cross(b, c) * (1 / det), rb = cross(c, a) * (1 / det), rc = cross(a, b) * (1 / det);
    const Shine sh = shine ? shine_of(s) : Shine{};
    struct Done { Place p; V3 n; float u, v; uint32_t col; };
    thread_local std::vector<Done> done;
    done.resize(m.pts.size());
    for (size_t i = 0; i < m.pts.size(); ++i) {
        const Shape::Point &q = m.pts[i];
        Done &d = done[i];
        d.p = s.c + s.e0 * q.p.x + s.e1 * q.p.y + s.e2 * q.p.z;
        d.n = unit(ra * q.n.x + rb * q.n.y + rc * q.n.z);
        d.u = like.u[0]; d.v = like.v[0]; d.col = like.color[0];
        if (!shine) continue;
        const int pole = q.p.z >= 0 ? 0 : 1, a1 = (q.a + 1) % kRim;
        const HiresTri &pt = *s.pole_tri[pole], &t0 = *s.rim_tri[q.a], &t1 = *s.rim_tri[a1];
        const int pk = s.pole_k[pole], k0 = s.rim_k[q.a], k1 = s.rim_k[a1];
        d.col = mix_col(mix_col(t0.color[k0], t1.color[k1], q.f), pt.color[pk], q.mid);
        if (sh.ok) {
            d.u = sh.u[0] * d.n.x + sh.u[1] * d.n.y + sh.u[2] * d.n.z + sh.u[3];
            d.v = sh.v[0] * d.n.x + sh.v[1] * d.n.y + sh.v[2] * d.n.z + sh.v[3];
        } else {
            d.u = (t0.u[k0] * (1 - q.f) + t1.u[k1] * q.f) * (1 - q.mid) + pt.u[pk] * q.mid;
            d.v = (t0.v[k0] * (1 - q.f) + t1.v[k1] * q.f) * (1 - q.mid) + pt.v[pk] * q.mid;
        }
    }
    for (const auto &t : m.tris) {
        HiresTri o = like;
        for (int k = 0; k < 3; ++k) {
            const Done &d = done[t[k]];
            const float w = d.p.c[3];
            o.x[k] = d.p.c[0] / w; o.y[k] = d.p.c[1] / w; o.z[k] = d.p.c[2] / w; o.w[k] = w;
            o.ex[k] = d.p.e.x; o.ey[k] = d.p.e.y; o.ez[k] = d.p.e.z;
            o.nx[k] = d.n.x; o.ny[k] = d.n.y; o.nz[k] = d.n.z;
            o.u[k] = d.u; o.v[k] = d.v; o.color[k] = d.col;
        }
        out.push_back(o);
    }
}

// The eyes: two flat six-sided fans of six triangles a hair off the star's face. Each an oval of its own height and
// width, laid on the rounded surface
bool make_eyes(const HiresTri *t, const Star &s, Shape &sh) {
    Corner c[14];
    int idx[kEyeTris][3];
    if (corners_of<14>(t, kEyeTris, c, idx) != 14) return false;
    Shape::Mesh m;
    int found = 0;
    float side = 0;
    for (int j = 0; j < 14; ++j) {
        if (c[j].uses != 6) continue;
        int next[14];
        std::fill(next, next + 14, -1);
        int start = -1;
        for (int i = 0; i < kEyeTris; ++i)
            for (int k = 0; k < 3; ++k)
                if (idx[i][k] == j) { start = idx[i][(k + 1) % 3]; next[start] = idx[i][(k + 2) % 3]; }
        V3 ring[6];
        for (int i = 0, q = start; i < 6; ++i, q = next[q]) { if (q < 0) return false; ring[i] = s.local(c[q].e); }
        const V3 mid = s.local(c[j].e);
        if (std::fabs(mid.x) > 0.6f || std::fabs(mid.y) > 0.6f || std::fabs(mid.z) < 0.5f || std::fabs(mid.z) > 1.3f) return false;   // (not on this star's face)
        side = mid.z > 0 ? 1.0f : -1.0f;
        auto span = [&](int i) { const V3 d = s.e0.e * (ring[i].x - ring[i + 3].x) + s.e1.e * (ring[i].y - ring[i + 3].y); return dot(d, d); };
        int top = 0;
        for (int i = 1; i < 3; ++i) if (span(i) > span(top)) top = i;
        const V3 tall = (ring[top] - ring[top + 3]) * 0.5f;
        const V3 wide = (ring[(top + 1) % 6] + ring[(top + 2) % 6] - ring[(top + 4) % 6] - ring[(top + 5) % 6]) * 0.27f;   // (a quarter is the DS's; an oval as full as its flat sides)
        constexpr int kRound = 28, kRings = 3;
        const int base = (int)m.pts.size();
        auto put = [&](float x, float y) { m.pts.push_back({{x, y, side * (height_at(sh, x, y) + kEyeLift)}, {}, 0, 0, 0}); };
        put(mid.x, mid.y);
        for (int r = 1; r <= kRings; ++r)
            for (int i = 0; i < kRound; ++i) {
                const float a = 2 * (float)M_PI * i / kRound, ca = std::cos(a) * r / kRings, sa = std::sin(a) * r / kRings;
                put(mid.x + tall.x * ca + wide.x * sa, mid.y + tall.y * ca + wide.y * sa);
            }
        auto at = [&](int r, int i) { return base + 1 + (r - 1) * kRound + i % kRound; };
        for (int i = 0; i < kRound; ++i) {
            m.tris.push_back({base, at(1, i), at(1, i + 1)});
            for (int r = 1; r < kRings; ++r) { m.tris.push_back({at(r, i), at(r + 1, i), at(r + 1, i + 1)}); m.tris.push_back({at(r, i), at(r + 1, i + 1), at(r, i + 1)}); }
        }
        ++found;
    }
    if (found != 2) return false;
    // wound as the DS's own, seen from outside
    auto outward = [&](V3 a, V3 b, V3 d) { return dot(cross(b - a, d - a), s.e2.e * side); };
    const float ds = outward(eye(t[0], 0), eye(t[0], 1), eye(t[0], 2));
    auto at = [&](int i) { const V3 p = m.pts[i].p; return s.e0.e * p.x + s.e1.e * p.y + s.e2.e * p.z; };
    if (outward(at(m.tris[0][0]), at(m.tris[0][1]), at(m.tris[0][2])) * ds < 0) for (auto &q : m.tris) std::swap(q[1], q[2]);
    face_points(m, s, 0);
    sh.eyes = std::move(m);
    sh.have_eyes = true;
    return true;
}

// one of this star's own eye fans: on its face
bool eyes_on(const HiresTri *t, const Star &s) {
    for (int i = 0; i < kEyeTris; ++i) {
        const V3 p = s.local(eye(t[i], 0));
        if (std::fabs(p.x) > 1 || std::fabs(p.y) > 1 || std::fabs(p.z) < 0.4f || std::fabs(p.z) > 1.4f) return false;
    }
    return true;
}

}  // namespace

bool star_texture(uint64_t key) {
    const uint64_t k = key & 0xFFFFFFFFFFFFull;
    return k == 0x97ba38b0183cull || k == 0x841b2ae62b5full || k == 0xdbd83eccdd5dull;   // star_body04 in its two golds, silver_body03
}

bool round_stars(const HiresTri *t, uint32_t n, const std::vector<uint8_t> &body, std::vector<HiresTri> &out) {
    thread_local std::vector<Star> stars;
    stars.clear();
    auto run = [&](uint32_t i, uint32_t len) {
        if (i + len > n) return false;
        for (uint32_t j = i; j < i + len; ++j)
            if (!body[j] || t[j].part || t[j].tex != t[i].tex || t[j].polyattr != t[i].polyattr || !(t[j].polyattr & 0xF)) return false;
        for (uint32_t j = i; j < i + len; ++j) for (float w : t[j].w) if (w <= 0) return false;
        return true;
    };
    for (uint32_t i = 0; i + kBodyTris <= n; ++i) {
        Star s;
        if (!body[i] || !(t[i].polyattr & 0xF) || !run(i, kBodyTris) || !find_star(t + i, s)) continue;
        s.at = i;
        stars.push_back(s);
        i += kBodyTris - 1;
    }
    if (stars.empty()) return false;
    out.clear();
    out.reserve(n + stars.size() * 1100);
    size_t next = 0;
    for (uint32_t i = 0; i < n;) {
        if (next < stars.size() && stars[next].at == i) {
            const Star &s = stars[next++];
            float span = 0;   // (its size on the screen, in DS pixels: a far one in fewer pieces)
            for (const Place &p : s.rim) span = std::max(span, std::hypot(p.c[0] / p.c[3] - s.c.c[0] / s.c.c[3], p.c[1] / p.c[3] - s.c.c[1] / s.c.c[3]));
            if (const Shape *sh = shape_of(s)) emit(s, sh->body[span < 7 ? 1 : 0], t[i], true, out);
            else out.insert(out.end(), t + i, t + i + kBodyTris);
            i += kBodyTris;
            continue;
        }
        if (body[i] && t[i].tex == ~0u && run(i, kEyeTris)) {
            const Star *on = nullptr;
            for (const Star &s : stars) if (eyes_on(t + i, s)) { on = &s; break; }
            Shape *sh = on ? shape_of(*on) : nullptr;
            if (sh && (sh->have_eyes || make_eyes(t + i, *on, *sh))) {
                emit(*on, sh->eyes, t[i], false, out);
                i += kEyeTris;
                continue;
            }
        }
        out.push_back(t[i++]);
    }
    return true;
}

}  // namespace scene
