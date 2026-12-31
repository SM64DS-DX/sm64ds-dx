// The solid fences (fences.h).
#include "core/scene/fences.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "core/pack/pack.h"
#include "core/settings/settings.h"
#include "platform/platform.h"

using namespace pack;

namespace scene {

namespace {

// a strip's directions this frame (eye space): along it (du, a texel lu long), down it (dv, lv), out of it (nrm); skew
// du . dv. False: a strip with no area (nothing built, as before)
struct Basis { float lu, lv, nrm[3], du[3], dv[3], skew; };
bool basis(const FenceStrip &st, Basis &g) {
    g.lu = std::sqrt(st.Eu[0] * st.Eu[0] + st.Eu[1] * st.Eu[1] + st.Eu[2] * st.Eu[2]);
    g.lv = std::sqrt(st.Ev[0] * st.Ev[0] + st.Ev[1] * st.Ev[1] + st.Ev[2] * st.Ev[2]);
    if (g.lu < 1e-6f || g.lv < 1e-6f) return false;
    float *nrm = g.nrm;
    nrm[0] = st.Eu[1] * st.Ev[2] - st.Eu[2] * st.Ev[1]; nrm[1] = st.Eu[2] * st.Ev[0] - st.Eu[0] * st.Ev[2]; nrm[2] = st.Eu[0] * st.Ev[1] - st.Eu[1] * st.Ev[0];
    const float nl = std::sqrt(nrm[0] * nrm[0] + nrm[1] * nrm[1] + nrm[2] * nrm[2]);
    if (nl < 1e-9f) return false;
    for (int j = 0; j < 3; ++j) nrm[j] /= nl;
    for (int j = 0; j < 3; ++j) { g.du[j] = st.Eu[j] / g.lu; g.dv[j] = st.Ev[j] / g.lv; }
    g.skew = g.du[0] * g.dv[0] + g.du[1] * g.dv[1] + g.du[2] * g.dv[2];
    return true;
}

bool fence_trace() { static const bool on = std::getenv("SM64DS_FENCE_TRACE") != nullptr; return on; }
bool rt_trace() { static const bool on = std::getenv("SM64DS_RT_TRACE") != nullptr; return on; }
// debugging: SM64DS_FENCE_NOCACHE builds each strip's shape afresh every frame (as before the cache); SM64DS_FENCE_UNINDEXED
// hands the triangles' corners over one by one (each corner as often as its triangles use it), as before
bool no_cache() { static const bool on = std::getenv("SM64DS_FENCE_NOCACHE") != nullptr; return on; }
bool indexed() { static const bool on = std::getenv("SM64DS_FENCE_UNINDEXED") == nullptr; return on; }

// The shape of a strip's fence, in the strip's frame: what emitFences built each frame, the same corners in the same
// order, each kept once. (The strip's frame this frame -- g -- only to turn its normals into the strip's directions:
// the build's lengths are the strip's own, the same any frame)
struct Recorder {
    FenceRecipe &R;
    const Basis &g;
    struct Hash { size_t operator()(const FenceCorner &c) const {
        uint32_t w[sizeof c / 4];
        std::memcpy(w, &c, sizeof w);
        uint64_t h = 1469598103934665603ull;
        for (uint32_t x : w) { h ^= x; h *= 1099511628211ull; }
        return (size_t)h;
    } };
    struct Eq { bool operator()(const FenceCorner &a, const FenceCorner &b) const { return std::memcmp(&a, &b, sizeof a) == 0; } };
    std::unordered_map<FenceCorner, uint32_t, Hash, Eq> seen;
    FencePart *part = nullptr;
    uint32_t paint = 0;
    void begin(FencePart &p) { part = &p; p.v0 = (uint32_t)R.corners.size(); p.i0 = (uint32_t)R.idx.size(); seen.clear(); }
    void end() { part->nv = (uint32_t)R.corners.size() - part->v0; part->ni = (uint32_t)R.idx.size() - part->i0; part = nullptr; }
    // a corner at texel (u, v), z out from the strip's plane (eye units), its texel (tu, tv), normal n (eye)
    void put(float u, float v, float z, float tu, float tv, const float *n) {
        FenceCorner c{u, v, z, tu, tv, {0, 0, 0}, paint};
        // n as amounts of du, dv, nrm (nrm square to both; du, dv at the strip's skew)
        const float pu = n[0] * g.du[0] + n[1] * g.du[1] + n[2] * g.du[2], pv = n[0] * g.dv[0] + n[1] * g.dv[1] + n[2] * g.dv[2];
        const float s = g.skew, den = 1 - s * s;
        c.n[0] = den > 1e-4f ? (pu - s * pv) / den : pu;
        c.n[1] = den > 1e-4f ? (pv - s * pu) / den : pv;
        c.n[2] = n[0] * g.nrm[0] + n[1] * g.nrm[1] + n[2] * g.nrm[2];
        auto [it, fresh] = seen.emplace(c, (uint32_t)R.corners.size() - part->v0);
        if (fresh) R.corners.push_back(c);
        R.idx.push_back(it->second);
    }
};

void build_recipe(const FenceShape &fs, const FenceStrip &st, const Basis &g, FenceRecipe &R) {
    Recorder rc{R, g};
    const float lu = g.lu, lv = g.lv, tw = R.tw, th = R.th;
    const bool flip_u = R.flip_u;
    const float *du = g.du, *dv = g.dv, *nrm = g.nrm;
    auto put = [&](float u, float v, float z, float tu, float tv, const float *n) { rc.put(u, v, z, tu, tv, n); };
    // a direction across the strip (cos along it, sin out of it)
    auto dir = [&](float c, float sn, float *o) { for (int j = 0; j < 3; ++j) o[j] = du[j] * c + nrm[j] * sn; };
    if (fs.turned) {
        // the balustrade: balusters turned to the picture's outline, row by row, from the
        // handrail's underside to the foot; and the handrail a round tube along the strip
        rc.begin(R.whole);
        const int NB = 12;
        const float rail_end = fs.rails.empty() ? 0 : fs.rails[0].second;
        const int rows = (int)fs.row_w.size();
        for (int64_t k = (int64_t)std::floor(st.u0 / tw) - 1; k <= (int64_t)std::floor(st.u1 / tw) + 1; ++k)
            for (const FencePost &fp : fs.posts) {
                float a = fp.a, bb = fp.b;
                if (flip_u && (k & 1)) { a = tw - fp.b; bb = tw - fp.a; }
                const float uc = k * tw + (a + bb) / 2;
                if (uc < st.u0 || uc > st.u1) continue;
                for (int y = (int)rail_end; y + 1 < rows; ++y) {
                    const float ra = 0.5f * fs.row_w[y] * lu, rb = 0.5f * fs.row_w[y + 1] * lu;
                    if (ra <= 0 && rb <= 0) continue;
                    const float va = st.v0 + y + 0.5f, vb2 = st.v0 + y + 1.5f;
                    const float slope = (ra - rb) / std::max(lv, 1e-6f);   // the outline's lean, for the normals
                    for (int q = 0; q < NB; ++q) {
                        const float t0 = 6.2831853f * q / NB, t1 = 6.2831853f * (q + 1) / NB;
                        float n0[3], n1[3];
                        for (int j = 0; j < 3; ++j) {
                            n0[j] = du[j] * std::cos(t0) + nrm[j] * std::sin(t0) + dv[j] * slope;
                            n1[j] = du[j] * std::cos(t1) + nrm[j] * std::sin(t1) + dv[j] * slope;
                        }
                        auto nz = [](float *x) { const float l = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]); for (int j = 0; j < 3; ++j) x[j] /= std::max(l, 1e-6f); };
                        nz(n0); nz(n1);
                        const float tcol = k * tw + (flip_u && (k & 1) ? tw - fs.row_cu[y] : fs.row_cu[y]), tsp = 0.0f;
                        auto pt = [&](float r, float v, float t, const float *n) {
                            put(uc + r * std::cos(t) / lu, v, r * std::sin(t), tcol + tsp * std::cos(t), v, n);
                        };
                        pt(ra, va, t0, n0); pt(ra, va, t1, n1); pt(rb, vb2, t1, n1);
                        pt(ra, va, t0, n0); pt(rb, vb2, t1, n1); pt(rb, vb2, t0, n0);
                    }
                }
            }
        for (const auto &rl : fs.rails) {   // the handrail
            const float vc = st.v0 + (rl.first + rl.second) / 2, rr = 0.5f * (rl.second - rl.first) * lv;
            const int NR = 10;
            for (int q = 0; q < NR; ++q) {
                const float t0 = 6.2831853f * q / NR, t1 = 6.2831853f * (q + 1) / NR;
                // round the tube: up the picture's v is -dv; a point at angle t is dv*-cos(t) + nrm*sin(t)
                auto at = [&](float u, float t, float *n) {
                    for (int j = 0; j < 3; ++j) n[j] = -dv[j] * std::cos(t) + nrm[j] * std::sin(t);
                    const float tv = st.v0 + rl.first + (rl.second - rl.first) * 0.5f * (1 - std::cos(t));
                    put(u, vc - rr * std::cos(t) / lv, rr * std::sin(t), u, tv, n);
                };
                float n[3];
                at(st.u0, t0, n); at(st.u1, t0, n); at(st.u1, t1, n);
                at(st.u0, t0, n); at(st.u1, t1, n); at(st.u0, t1, n);
            }
        }
        rc.end();
        return;
    }
    // the posts: round, one per repeat of the picture (mirrored every other one, if it is),
    // their wood from the middle of the post's columns (the picture's own shading left out:
    // the round shape shades it), down past the grass painted at its foot; a pointed cap
    // the picture's tip, rounded over its shoulder. Each at three levels of detail (the frame
    // picks one by its distance) and its bolts apart (near only)
    std::vector<std::pair<float, float>> centres;   // each post's centre (u) and radius (texels), along the strip
    std::vector<std::pair<float, float>> spans;     // and its columns
    for (int64_t k = (int64_t)std::floor(st.u0 / tw) - 1; k <= (int64_t)std::floor(st.u1 / tw) + 1; ++k)
        for (const FencePost &fp : fs.posts) {
            float a = fp.a, bb = fp.b;
            if (flip_u && (k & 1)) { a = tw - fp.b; bb = tw - fp.a; }
            const float ua = k * tw + a, ub = k * tw + bb, uc = (ua + ub) / 2, R0 = (bb - a) / 2;
            if (uc < st.u0 || uc > st.u1) continue;   // its middle past the strip's end: not this strip's post
            centres.push_back({uc, R0});
            spans.push_back({ua, ub});
            FenceRecipe::Post P{};
            P.uc = uc;
            const float r = R0 * lu * 0.72f;   // eye units: slimmer than the picture's flat post, which only looked as wide as it is round
            const float tc = (a + bb) / 2 + k * tw, tspan = R0 * 0.3f;   // the texels it takes its wood from
            const float vb = st.v1, vs = st.v0 + fp.shoulder, vt = st.v0 + fp.tip;
            // the body's wood: the post's plain rows (between the rails), stretched down it;
            // into the ground a little below the strip (the picture's grass hid its foot)
            const float c0 = st.v0 + fp.clean0, c1 = st.v0 + fp.clean1;
            const float vg = vb + (vb - vs) * 0.08f;   // (a fence on a bank's edge hangs over it: not much)
            // rings: (v, radius fraction, texel v)
            const float rings[4][3] = {{vg, 1.0f, c1}, {vs, 1.0f, c0}, {vs - (vs - vt) * 0.45f, 0.72f, vs - (vs - vt) * 0.45f}, {vt, 0.0f, vt}};
            static const int kSides[3] = {12, 8, 6};
            for (int lod = 0; lod < 3; ++lod) {
                const int N = kSides[lod];
                rc.begin(P.body[lod]);
                {   // its foot closed, where it shows (over a bank's edge)
                    float down[3];
                    for (int j = 0; j < 3; ++j) down[j] = dv[j];
                    for (int q = 0; q < N; ++q) {
                        const float t0 = 6.2831853f * q / N, t1 = 6.2831853f * (q + 1) / N;
                        put(uc, vg, 0, tc, c1, down);
                        put(uc + r * std::cos(t1) / lu, vg, r * std::sin(t1), tc + tspan * std::cos(t1), c1, down);
                        put(uc + r * std::cos(t0) / lu, vg, r * std::sin(t0), tc + tspan * std::cos(t0), c1, down);
                    }
                }
                for (int ring = 0; ring < 3; ++ring) {
                    const float *ra = rings[ring], *rb = rings[ring + 1];
                    // the normal: out round the post, tipped up where it narrows
                    const float slope = ring == 0 ? 0.0f : (ra[1] - rb[1]) * r / std::max((ra[0] - rb[0]) * lv, 1e-4f);
                    for (int q = 0; q < N; ++q) {
                        const float t0 = 6.2831853f * q / N, t1 = 6.2831853f * (q + 1) / N;
                        float d0[3], d1[3], n0[3], n1[3];
                        dir(std::cos(t0), std::sin(t0), d0); dir(std::cos(t1), std::sin(t1), d1);
                        for (int j = 0; j < 3; ++j) { n0[j] = d0[j] - dv[j] * slope; n1[j] = d1[j] - dv[j] * slope; }
                        auto norm = [](float *x) { const float l = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]); for (int j = 0; j < 3; ++j) x[j] /= std::max(l, 1e-6f); };
                        norm(n0); norm(n1);
                        // a corner on ring R at angle t: along the strip by cos, out of it by sin
                        auto corner = [&](const float *rg, float t, const float *n) {
                            const float rr = r * rg[1], cu = std::cos(t), sn = std::sin(t);
                            put(uc + rr * cu / lu, rg[0], rr * sn, tc + tspan * cu, rg[2], n);
                        };
                        corner(ra, t0, n0); corner(ra, t1, n1); corner(rb, t1, n1);
                        corner(ra, t0, n0); corner(rb, t1, n1); corner(rb, t0, n0);
                    }
                }
                rc.end();
            }
            // its bolts: where each rail crosses it, front and back, a small domed head
            // standing proud of the round post, dark grey metal (the picture's bolt's
            // light texel, darkened: the texture's white times this grey)
            rc.begin(P.bolts);
            if (fp.bolt_u >= 0) {   // (drawn near only: the frame's choice)
                rc.paint = 1;
                const float tbu = (flip_u && (k & 1) ? tw - fp.bolt_u : fp.bolt_u) + k * tw;
                const float rb = r * 0.34f;   // the head's radius
                for (int64_t kv = (int64_t)std::floor(st.v0 / th) - 1; kv <= (int64_t)std::floor(st.v1 / th) + 1; ++kv)
                    for (const auto &rl : fs.rails) {
                        const float vc = kv * th + (rl.first + rl.second) / 2;
                        if (vc < st.v0 || vc > st.v1) continue;
                        const float tbv = kv * th + fp.bolt_v;
                        for (int side = -1; side <= 1; side += 2) {
                            const float sn[3] = {nrm[0] * side, nrm[1] * side, nrm[2] * side};
                            // a rounded dome: rings rising from the post's face to the top,
                            // each its own radius and height, normals as a sphere's
                            const int M = 10;
                            static const float el[4] = {0.0f, 0.6f, 1.1f, 1.5707963f};
                            const float base = r * 0.97f, rise = rb * 0.8f;   // a little flatter than half a ball
                            for (int e = 0; e + 1 < 4; ++e)
                                for (int q = 0; q < M; ++q) {
                                    const float an[2] = {6.2831853f * q / M, 6.2831853f * (q + 1) / M};
                                    auto pt = [&](int ei, int ai) {
                                        const float ce = std::cos(el[ei]), se = std::sin(el[ei]);
                                        const float ca = std::cos(an[ai]), sa = std::sin(an[ai]);
                                        float nn[3];
                                        for (int j = 0; j < 3; ++j) nn[j] = sn[j] * se + (du[j] * ca + dv[j] * sa) * ce;
                                        put(uc + rb * ce * ca / lu, vc + rb * ce * sa / lv, side * (base + rise * se), tbu, tbv, nn);
                                    };
                                    pt(e, 0); pt(e, 1); pt(e + 1, 1);
                                    if (e + 2 < 4) { pt(e, 0); pt(e + 1, 1); pt(e + 1, 0); }   // (the top band: a fan)
                                }
                        }
                    }
                rc.paint = 0;
            }
            rc.end();
            R.posts.push_back(P);
        }
    // the rails: boards through the posts' middles, from post to post, their wood the
    // picture's rail between the posts (stretched over the post's width to meet them)
    rc.begin(R.rails);
    if (!fs.rails.empty()) {
        std::vector<float> stops{st.u0};
        for (const auto &c : centres) stops.push_back(c.first);
        stops.push_back(st.u1);
        std::sort(stops.begin(), stops.end());
        float post_w = 0;
        for (const FencePost &fp : fs.posts) post_w = std::max(post_w, fp.b - fp.a);
        const float hd = 0.5f * post_w * lu * 0.42f;   // half the board's thickness
        const float neg_n[3] = {-nrm[0], -nrm[1], -nrm[2]}, neg_v[3] = {-dv[0], -dv[1], -dv[2]};
        for (int64_t kv = (int64_t)std::floor(st.v0 / th) - 1; kv <= (int64_t)std::floor(st.v1 / th) + 1; ++kv)
            for (const auto &rl : fs.rails) {
                const float v0 = std::max(st.v0, kv * th + rl.first), v1 = std::min(st.v1, kv * th + rl.second);
                if (v1 - v0 < 0.5f * (rl.second - rl.first)) continue;
                for (size_t gi = 0; gi + 1 < stops.size(); ++gi) {
                    const float ua = stops[gi], ub = stops[gi + 1];
                    if (ub - ua < 0.5f) continue;
                    // its texels: the rail between the posts at either end (or the strip's end)
                    float ta = ua, tb = ub;
                    for (const auto &sp : spans) { if (std::fabs((sp.first + sp.second) / 2 - ua) < 0.01f) ta = sp.second; if (std::fabs((sp.first + sp.second) / 2 - ub) < 0.01f) tb = sp.first; }
                    if (tb <= ta) { ta = ua; tb = ub; }
                    const float f[4][5] = {{ua, v0, hd, ta, v0}, {ub, v0, hd, tb, v0}, {ub, v1, hd, tb, v1}, {ua, v1, hd, ta, v1}};
                    const float bk[4][5] = {{ub, v0, -hd, tb, v0}, {ua, v0, -hd, ta, v0}, {ua, v1, -hd, ta, v1}, {ub, v1, -hd, tb, v1}};
                    const float tp[4][5] = {{ua, v0, -hd, ta, v0}, {ub, v0, -hd, tb, v0}, {ub, v0, hd, tb, v0 + 1}, {ua, v0, hd, ta, v0 + 1}};
                    const float un[4][5] = {{ua, v1, hd, ta, v1 - 1}, {ub, v1, hd, tb, v1 - 1}, {ub, v1, -hd, tb, v1}, {ua, v1, -hd, ta, v1}};
                    auto face = [&](const float (&c)[4][5], const float *n) {
                        static const int ord[6] = {0, 1, 2, 0, 2, 3};
                        for (int q : ord) put(c[q][0], c[q][1], c[q][2], c[q][3], c[q][4], n);
                    };
                    face(f, nrm); face(bk, neg_n); face(tp, neg_v); face(un, dv);
                }
            }
    }
    rc.end();
}

}  // namespace

// The strips a call builds, in order, each with its kept shape (built now if it is new): the other pass's left, a shape
// not known, the same stretch of fence drawn twice (a side each, its picture mirrored: built once) and a strip with no area
void Fences::take(const FenceCtx &c, int pass, const float *tsize, const std::vector<FenceStrip> &strips,
                  std::vector<const FenceStrip *> &todo, std::vector<FenceRecipe *> &recipes) {
    todo.clear(); recipes.clear();
    struct Want { const FenceStrip *st; Basis g; FenceRecipe probe; const FenceShape *fs; bool ok; };
    std::vector<Want> want;
    for (const FenceStrip &st : strips) {
        if (st.translucent != (pass == 1)) continue;
        auto fz = c.shapes.find(st.key);
        if (fz == c.shapes.end()) continue;
        const float um = (st.u0 + st.u1) / 2, vm = (st.v0 + st.v1) / 2;
        float m[3];
        for (int j = 0; j < 3; ++j) m[j] = st.A[j] + st.Eu[j] * um + st.Ev[j] * vm;
        bool dup = false;
        for (const FenceStrip *o : todo) {
            const float om = (o->u0 + o->u1) / 2, ov = (o->v0 + o->v1) / 2;
            float d = 0;
            for (int j = 0; j < 3; ++j) d = std::max(d, std::fabs(o->A[j] + o->Eu[j] * om + o->Ev[j] * ov - m[j]));
            if (d < 1.5f) { dup = true; break; }
        }
        if (dup) continue;
        todo.push_back(&st);
        Want w{&st, {}, {}, &fz->second, false};
        if ((w.ok = basis(st, w.g))) {
            const HiresTri &tr = *st.tri;
            const uint32_t wrap = (tr.teximage >> 16) & 0xF;
            FenceRecipe &p = w.probe;
            p.key = st.key; p.u0 = st.u0; p.u1 = st.u1; p.v0 = st.v0; p.v1 = st.v1;
            p.tw = tsize[tr.tex * 2]; p.th = tsize[tr.tex * 2 + 1];
            p.flip_u = (wrap & 1) && (wrap & 4);
            p.lu = w.g.lu; p.lv = w.g.lv; p.skew = w.g.skew;
            p.turned = w.fs->turned;
        }
        want.push_back(std::move(w));
    }
    // the same shape: the same texture over the same texels, the same size, its lengths and skew within 2% (the game's
    // camera matrix is not quite orthonormal: as it turns, a strip's texel in eye space grows and shrinks by a few tenths
    // of a percent -- a post's depth off by 2% of its few units is nothing to see; a strip of another size is another shape)
    auto same = [](const FenceRecipe &a, const FenceRecipe &b) {
        return a.key == b.key && a.u0 == b.u0 && a.u1 == b.u1 && a.v0 == b.v0 && a.v1 == b.v1 && a.tw == b.tw && a.th == b.th &&
               a.flip_u == b.flip_u && a.turned == b.turned && std::fabs(a.lu - b.lu) <= 0.02f * b.lu &&
               std::fabs(a.lv - b.lv) <= 0.02f * b.lv && std::fabs(a.skew - b.skew) <= 0.01f;
    };
    const uint32_t frame = c.hp.frame;
    std::vector<std::unique_ptr<FenceRecipe>> fresh;
    recipes.assign(todo.size(), nullptr);
    {
        std::lock_guard<std::mutex> l(mu);
        // the kept shapes cleared out: on going to another area, those not drawn this frame or the last (a split
        // screen's other camera's); and now and then those not drawn for ten seconds. (Never one drawn this frame:
        // the other pass's call may be placing it)
        auto sweep = [&](auto drop) {
            for (auto it = cache.begin(); it != cache.end();) {
                auto &v = it->second;
                v.erase(std::remove_if(v.begin(), v.end(), [&](const std::unique_ptr<FenceRecipe> &r) { return r->last_used != frame && drop(*r); }), v.end());
                it = v.empty() ? cache.erase(it) : std::next(it);
            }
        };
        if (c.hp.sublevel != last_sublevel) {
            if (last_sublevel != ~0u) sweep([&](const FenceRecipe &r) { return r.last_used + 1 != frame; });
            last_sublevel = c.hp.sublevel;
        }
        if (frame < last_sweep || frame >= last_sweep + 60) {
            sweep([&](const FenceRecipe &r) { return r.last_used > frame || r.last_used + 600 < frame; });
            last_sweep = frame;
        }
        for (size_t i = 0; i < want.size(); ++i) {
            const Want &w = want[i];
            if (!w.ok) continue;   // (no area: nothing built, as before)
            if (!no_cache()) {
                auto it = cache.find(w.st->key);
                if (it != cache.end())
                    for (auto &r : it->second)
                        if (same(*r, w.probe)) { r->last_used = frame; recipes[i] = r.get(); break; }
                if (recipes[i]) continue;
                for (size_t f = 0; f < fresh.size(); ++f)   // (two strips of one shape first seen together)
                    if (same(*fresh[f], w.probe)) { recipes[i] = fresh[f].get(); break; }
                if (recipes[i]) continue;
            }
            fresh.push_back(std::make_unique<FenceRecipe>(w.probe));
            fresh.back()->last_used = frame;
            recipes[i] = fresh.back().get();
        }
    }
    if (!fresh.empty()) {   // the new shapes built (across the cores), then kept
        std::vector<const Want *> by(fresh.size(), nullptr);
        for (size_t i = 0; i < want.size(); ++i)
            for (size_t f = 0; f < fresh.size(); ++f)
                if (recipes[i] == fresh[f].get() && !by[f]) by[f] = &want[i];
        std::unique_ptr<FenceRecipe> *const fp = fresh.data();
        const Want *const *const bp = by.data();
        if (fence_trace())
            for (const Want *w : by)
                std::fprintf(stderr, "fence shape %u: built for %016llx u %.2f-%.2f v %.2f-%.2f, texel %.5f x %.5f, skew %.5f\n", frame,
                             (unsigned long long)w->probe.key, w->probe.u0, w->probe.u1, w->probe.v0, w->probe.v1, w->probe.lu, w->probe.lv, w->probe.skew);
        plat::tasks().parallel_for(fresh.size(), [&](size_t f) {
            build_recipe(*bp[f]->fs, *bp[f]->st, bp[f]->g, *fp[f]);
        }, plat::Priority::interactive);
        std::lock_guard<std::mutex> l(mu);
        built += fresh.size();
        if (no_cache()) graveyard[pass & 1].clear();
        for (auto &r : fresh) {
            if (no_cache()) { graveyard[pass & 1].push_back(std::move(r)); continue; }   // (debugging: used this frame, then dropped)
            cache[r->key].push_back(std::move(r));
        }
    }
    // (the strips with no area: out of the list, as before)
    size_t o = 0;
    for (size_t i = 0; i < todo.size(); ++i)
        if (recipes[i]) { todo[o] = todo[i]; recipes[o] = recipes[i]; ++o; }
    todo.resize(o); recipes.resize(o);
}

// A strip this frame: what take() found (its kept shape), its directions, the parts drawn, and its place in the lists
struct Fences::Plan {
    const FenceStrip *st;
    const FenceRecipe *R;
    Basis g;
    uint32_t p0, np;                  // its parts (in parts)
    size_t vat, nv, iat, ni, rat;     // its vertices, indices and ray-traced triangles: where in the lists, how many
    size_t rt_count, rt_paint;
};

// The strips' fences this frame: each strip's kept shape placed by the strip's mapping, lit, and handed over as a batch of
// its texture -- its corners once each and its triangles by index (or, SM64DS_FENCE_UNINDEXED, each triangle's corners in
// turn), and its solid triangles to the ray tracer. Counted first, then each strip written into its own place in the lists
// (spread: across the cores) -- the lists come out as one strip after another made them
void Fences::run(const FenceCtx &c, int pass, const float *tsize, const int *material, float xscale, const float *proj,
                 const std::vector<FenceStrip> *strips, FenceOut *out, bool spread) {
    std::vector<const FenceStrip *> todo;
    std::vector<FenceRecipe *> recipes;
    take(c, pass, tsize, *strips, todo, recipes);
    const bool ix = indexed();
    std::vector<Plan> plans(todo.size());
    std::vector<const FencePart *> parts;
    size_t nv = out->verts.size(), ni = out->idx.size(), nr = out->rt_cols.size();
    for (size_t i = 0; i < todo.size(); ++i) {
        const FenceStrip &st = *todo[i];
        const FenceRecipe &R = *recipes[i];
        Plan &P = plans[i];
        P.st = &st; P.R = &R;
        basis(st, P.g);   // (true: take() kept only strips with area)
        if (fence_trace() && c.hp.frame % 50 == 0) {   // debugging: where each strip is (world, the view's units) and the camera
            const float *V = c.fx_view;
            const float um = (st.u0 + st.u1) / 2, vm = (st.v0 + st.v1) / 2;
            float d[3], w[3], cam[3];
            for (int j = 0; j < 3; ++j) d[j] = st.A[j] + st.Eu[j] * um + st.Ev[j] * vm - V[9 + j];
            for (int r = 0; r < 3; ++r) { w[r] = d[0] * V[r * 3] + d[1] * V[r * 3 + 1] + d[2] * V[r * 3 + 2]; cam[r] = -(V[9] * V[r * 3] + V[10] * V[r * 3 + 1] + V[11] * V[r * 3 + 2]); }
            std::fprintf(stderr, "fence strip %u: world %.0f %.0f %.0f, u %.0f-%.0f v %.0f-%.0f; camera %.0f %.0f %.0f\n", c.hp.frame, w[0], w[1], w[2], st.u0, st.u1, st.v0, st.v1, cam[0], cam[1], cam[2]);
        }
        P.p0 = (uint32_t)parts.size();
        if (R.turned) parts.push_back(&R.whole);
        else {
            // each post at its level of detail: off screen the plainest post, still there for its shadow (left out, a post
            // beside or behind the camera lost its shadow, and tilting the camera moved which ones did); far off fewer
            // sides; bolts only near
            const float vm = (st.v0 + st.v1) / 2, Rb = (st.v1 - st.v0) * P.g.lv;
            for (const FenceRecipe::Post &pp : R.posts) {
                float e[3];
                for (int j = 0; j < 3; ++j) e[j] = st.A[j] + st.Eu[j] * pp.uc + st.Ev[j] * vm;
                float post_dist = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
                int lod = post_dist < 120 ? 0 : post_dist < 300 ? 1 : 2;
                if (e[2] > Rb || std::fabs(e[0]) > -e[2] * 1.9f + Rb || std::fabs(e[1]) > -e[2] * 1.3f + Rb) {
                    static const bool skip_off = std::getenv("SM64DS_FENCE_ONSCREEN") != nullptr;   // debugging: as before
                    if (skip_off) continue;
                    lod = 2; post_dist = 1e9f;
                }
                parts.push_back(&pp.body[lod]);
                if (post_dist < 90) parts.push_back(&pp.bolts);   // (further, a bolt is a few pixels: none)
            }
            parts.push_back(&R.rails);
        }
        P.np = (uint32_t)parts.size() - P.p0;
        size_t pv = 0, pi = 0;
        P.rt_count = P.rt_paint = 0;
        for (uint32_t q = 0; q < P.np; ++q) {
            const FencePart &fp = *parts[P.p0 + q];
            pv += fp.nv; pi += fp.ni;
            if (rt_trace()) {
                P.rt_count += fp.ni;
                for (uint32_t k = 0; k < fp.ni; ++k) P.rt_paint += R.corners[fp.v0 + R.idx[fp.i0 + k]].paint;
            }
        }
        P.vat = nv; P.iat = ni; P.rat = nr;
        P.nv = ix ? (pv + 2) / 3 * 3 : pi;   // (indexed: its corners a whole number of threes -- the lists read as triangles step over it)
        P.ni = ix ? pi : 0;
        nv += P.nv; ni += P.ni; nr += st.translucent ? 0 : pi / 3;
    }
    const size_t b0 = out->batches.size();
    out->verts.resize(nv); out->idx.resize(ni); out->rt_verts.resize(nr * 9); out->rt_cols.resize(nr);
    out->batches.resize(b0 + plans.size());
    const FencePart *const *const pp = parts.data();
    auto write = [&](size_t i) {
        const Plan &P = plans[i];
        const FenceStrip &st = *P.st;
        const FenceRecipe &R = *P.R;
        const Basis &g = P.g;
        const float *nrm = g.nrm, *du = g.du, *dv = g.dv;
        const float yscale = c.yscale;   // (a tall view: clip y narrowed)
        const HiresTri &tr = *st.tri;
        const uint32_t pa = tr.polyattr, alpha = (pa >> 16) & 31, mode = (pa >> 4) & 3;
        const float tw = tsize[tr.tex * 2], th = tsize[tr.tex * 2 + 1];
        const uint32_t wrap = (tr.teximage >> 16) & 0xF;
        float col[3] = {0, 0, 0};
        for (int k = 0; k < 3; ++k) {
            col[0] += ((tr.color[k] >> 16) & 0xFF) / 765.0f; col[1] += ((tr.color[k] >> 8) & 0xFF) / 765.0f; col[2] += (tr.color[k] & 0xFF) / 765.0f;
        }
        const bool lit = (pa & 0xF) != 0;
        const bool dw = !st.translucent || (pa & 0x800);
        Batch b{st.key, wrap, (int)mode, st.translucent, dw, (uint32_t)P.vat, (uint32_t)(ix ? P.ni : P.nv), tw, th, material[tr.tex], 0,
                (int)((pa >> 24) & 63), false};
        if (ix) { b.ifirst = (int32_t)P.iat; b.nverts = (uint32_t)P.nv; }
        out->batches[b0 + i] = b;
        // the light, in eye space: from above, a little to one side and in front (the world's)
        float light[3];
        {
            const float *V = c.fx_view;
            const float lw[3] = {-0.35f, 0.85f, 0.4f};
            for (int k = 0; k < 3; ++k) light[k] = lw[0] * V[k] + lw[1] * V[3 + k] + lw[2] * V[6 + k];
            const float ll = std::sqrt(light[0] * light[0] + light[1] * light[1] + light[2] * light[2]);
            for (float &q : light) q /= std::max(ll, 1e-6f);
        }
        // the light's fall on each of the strip's directions: a corner's is its normal's amounts of them
        const float ldu = du[0] * light[0] + du[1] * light[1] + du[2] * light[2];
        const float ldv = dv[0] * light[0] + dv[1] * light[1] + dv[2] * light[2];
        const float lnr = nrm[0] * light[0] + nrm[1] * light[1] + nrm[2] * light[2];
        // what every corner shares: its alpha and the triangle's material colours
        V3 tpl{};
        {
            auto unpack = [](uint32_t cc, float *q) { q[0] = ((cc >> 16) & 0xFF) / 255.0f; q[1] = ((cc >> 8) & 0xFF) / 255.0f; q[2] = (cc & 0xFF) / 255.0f; };
            tpl.color[3] = alpha / 31.0f;
            unpack(tr.dif, tpl.dif); unpack(tr.amb, tpl.amb); unpack(tr.emi, tpl.emi);
            tpl.dif[3] = (float)(pa & 0xF);
            tpl.amb[3] = (pa >> 15) & 1 ? 1.0f : 0.0f;
            tpl.eye[3] = 1;
        }
        static const float metal[3] = {0.17f, 0.17f, 0.185f};   // the bolts' (the picture's bolt's light texel, darkened)
        // the strip's mapping into clip space at once (as the triangles' own: x narrowed for the wide view, depth (z + w)
        // / 2: gx.cpp's 0..1): clip = C0 + Cu u + Cv v + Cn z
        float C0[4], Cu[4], Cv[4], Cn[4];
        {
            for (int q = 0; q < 4; ++q) {
                float a0 = proj[12 + q], au = 0, av = 0, an = 0;
                for (int j = 0; j < 3; ++j) { a0 += proj[4 * j + q] * st.A[j]; au += proj[4 * j + q] * st.Eu[j]; av += proj[4 * j + q] * st.Ev[j]; an += proj[4 * j + q] * nrm[j]; }
                C0[q] = a0; Cu[q] = au; Cv[q] = av; Cn[q] = an;
            }
            for (float *M : {C0, Cu, Cv, Cn}) { M[0] *= xscale; M[1] = clip_y(M[1], M[3], yscale, c.yshift); M[2] = (M[2] + M[3]) * 0.5f; }
        }
        // a corner placed: in eye space by the strip's mapping, lit (unlit fences take the light's fall on each face by hand)
        auto place = [&](const FenceCorner &k, V3 &o) {
            o = tpl;
            for (int j = 0; j < 3; ++j) o.eye[j] = st.A[j] + st.Eu[j] * k.u + st.Ev[j] * k.v + nrm[j] * k.z;
            for (int q = 0; q < 4; ++q) o.clip[q] = C0[q] + Cu[q] * k.u + Cv[q] * k.v + Cn[q] * k.z;
            o.uv[0] = k.tu; o.uv[1] = k.tv;
            for (int j = 0; j < 3; ++j) o.normal[j] = du[j] * k.n[0] + dv[j] * k.n[1] + nrm[j] * k.n[2];
            const float diff = std::max(0.0f, ldu * k.n[0] + ldv * k.n[1] + lnr * k.n[2]);
            // metal (the bolts): darker in shade, and a glint where it faces the light
            const float kk = k.paint ? 0.35f + 0.9f * diff + 2.2f * std::pow(diff, 10.0f) : lit ? 1.0f
                           : R.turned ? 0.8f + 0.35f * diff   // white stone: its shade light, as the picture paints it
                                      : 0.6f + 0.5f * diff;
            const float *cc = k.paint ? metal : col;
            o.color[0] = std::min(1.0f, cc[0] * kk); o.color[1] = std::min(1.0f, cc[1] * kk); o.color[2] = std::min(1.0f, cc[2] * kk);
        };
        V3 *const vd = out->verts.data() + P.vat;
        uint32_t *const id = out->idx.data() + P.iat;
        float *rv = out->rt_verts.data() + P.rat * 9;
        uint32_t *rc = out->rt_cols.data() + P.rat;
        const bool rt = !st.translucent;   // (solid: it casts a shadow -- the flat strip, mostly clear, never did)
        // a triangle for the ray tracer: its corners, its colour its last corner's
        auto tri_rt = [&](const V3 &p0, const V3 &p1, const V3 &p2) {
            for (const V3 *p : {&p0, &p1, &p2}) { rv[0] = p->eye[0]; rv[1] = p->eye[1]; rv[2] = p->eye[2]; rv += 3; }
            uint32_t fc = 0;
            for (int q = 0; q < 3; ++q) fc |= (uint32_t)std::lround(std::clamp(p2.color[q], 0.0f, 1.0f) * 255) << (16 - 8 * q);
            *rc++ = fc;
        };
        size_t at = 0, it = 0;
        std::vector<V3> scratch;
        for (uint32_t q = 0; q < P.np; ++q) {
            const FencePart &p = *pp[P.p0 + q];
            if (!p.ni) continue;
            const uint32_t *ix_p = R.idx.data() + p.i0;
            const FenceCorner *kc = R.corners.data() + p.v0;
            if (ix) {   // the corners once each, the triangles by index (from the batch's first)
                for (uint32_t k = 0; k < p.nv; ++k) place(kc[k], vd[at + k]);
                for (uint32_t k = 0; k < p.ni; ++k) id[it + k] = (uint32_t)at + ix_p[k];
                if (rt)
                    for (uint32_t k = 0; k + 2 < p.ni; k += 3) tri_rt(vd[at + ix_p[k]], vd[at + ix_p[k + 1]], vd[at + ix_p[k + 2]]);
                at += p.nv; it += p.ni;
            } else {   // each triangle's corners in turn
                scratch.resize(p.nv);
                for (uint32_t k = 0; k < p.nv; ++k) place(kc[k], scratch[k]);
                for (uint32_t k = 0; k < p.ni; ++k) vd[at + k] = scratch[ix_p[k]];
                if (rt)
                    for (uint32_t k = 0; k + 2 < p.ni; k += 3) tri_rt(vd[at + k], vd[at + k + 1], vd[at + k + 2]);
                at += p.ni;
            }
        }
        for (; at < P.nv; ++at) vd[at] = at ? vd[at - 1] : tpl;   // (indexed: up to a whole number of threes)
    };
    if (spread) plat::tasks().parallel_for(plans.size(), write, plat::Priority::interactive);
    else for (size_t i = 0; i < plans.size(); ++i) write(i);
    for (const Plan &P : plans) { out->rt_count += P.rt_count; out->rt_paint += P.rt_paint; }
}

void Fences::emit(const FenceCtx &c, const HiresTri *t, int pass, const float *tsize, const int *material, float xscale, const float *proj,
                  const std::vector<FenceStrip> *strips, FenceOut *out) {
    (void)t;
    run(c, pass, tsize, material, xscale, proj, strips, out, false);
}

// emit across the cores: the strips it would build (its own skips taken in the same order), each written on its own into
// its place in the lists: they come out as one call makes them
void Fences::emit_spread(const FenceCtx &c, const HiresTri *t, int pass, const float *tsize, const int *material, float xscale, const float *proj,
                         const std::vector<FenceStrip> *strips, FenceOut *out) {
    (void)t;
    run(c, pass, tsize, material, xscale, proj, strips, out, true);
}

// A fence's picture read: where its posts and rails are
FenceShape read_fence(uint64_t key, const uint32_t *argb, uint32_t w, uint32_t h) {
    FenceShape fs;
    auto op = [&](uint32_t x, uint32_t y) { return (argb[y * w + x] >> 24) >= 0x80; };
    std::vector<float> colf(w, 0), rowf(h, 0);
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x)
            if (op(x, y)) { colf[x] += 1.0f / h; rowf[y] += 1.0f / w; }
    auto runs = [](const std::vector<float> &f, float t) {
        std::vector<std::pair<float, float>> r;
        for (size_t a = 0; a < f.size();) {
            if (f[a] < t) { ++a; continue; }
            size_t b = a;
            while (b < f.size() && f[b] >= t) ++b;
            r.push_back({(float)a, (float)b});
            a = b;
        }
        return r;
    };
    for (const auto &pr : runs(colf, 0.7f)) {
        FencePost fp{pr.first, pr.second, 0, 0, (float)h, 0, 0, -1, -1};
        const uint32_t xa = (uint32_t)pr.first, xb = (uint32_t)pr.second, xc = (xa + xb) / 2;
        uint32_t y = 0;
        while (y < h && [&] { for (uint32_t x = xa; x < xb; ++x) if (op(x, y)) return false; return true; }()) ++y;
        fp.tip = (float)y;
        while (y < h && [&] { for (uint32_t x = xa; x < xb; ++x) if (!op(x, y)) return false; return true; }() == false) ++y;
        fp.shoulder = (float)std::min(y, h);
        for (uint32_t yy = h; yy-- > fp.shoulder;) {   // up from the foot, past the grass painted there
            const uint32_t c = argb[yy * w + xc];
            const int r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, bl = c & 0xFF;
            if (!(g > r * 1.15f && g > bl * 1.15f)) { fp.wood_end = (float)(yy + 1); break; }
        }
        fs.posts.push_back(fp);
    }
    fs.rails = runs(rowf, 0.95f);
    for (FencePost &fp : fs.posts) {   // the post's plain wood: the longest run of rows clear of the rails (a row's grace either side)
        float best = -1;
        for (float y = fp.shoulder; y < fp.wood_end;) {
            auto in_rail = [&](float yy) { for (auto &r : fs.rails) if (yy >= r.first - 1 && yy < r.second + 1) return true; return false; };
            if (in_rail(y)) { y += 1; continue; }
            float e = y;
            while (e < fp.wood_end && !in_rail(e)) e += 1;
            if (e - y > best) { best = e - y; fp.clean0 = y; fp.clean1 = e; }
            y = e;
        }
        if (best <= 0) { fp.clean0 = fp.shoulder; fp.clean1 = fp.wood_end; }
        int bright = -1;   // the bolts: the brightest of the post's texels where a rail crosses it
        for (auto &r : fs.rails)
            for (uint32_t y = (uint32_t)r.first; y < (uint32_t)r.second && y < h; ++y)
                for (uint32_t x = (uint32_t)fp.a; x < (uint32_t)fp.b; ++x) {
                    if (!op(x, y)) continue;
                    const uint32_t c = argb[y * w + x];
                    const int l = 3 * ((c >> 16) & 0xFF) + 6 * ((c >> 8) & 0xFF) + (c & 0xFF);
                    if (l > bright) { bright = l; fp.bolt_u = x + 0.5f; fp.bolt_v = y + 0.5f; }
                }
    }
    float pw = 0;
    for (auto &p : fs.posts) pw += p.b - p.a;
    fs.ok = !fs.posts.empty() && pw < 0.75f * w;   // a solid picture is no fence of posts
    if (key == 0x2a64666d470097ebull && !fs.posts.empty()) {   // the balustrade: each row's baluster width
        fs.turned = true;
        const float xc = (fs.posts[0].a + fs.posts[0].b) / 2;
        fs.row_w.assign(h, 0);
        fs.row_cu.assign(h, xc);
        for (uint32_t y = 0; y < h; ++y) {
            int x0 = (int)xc, x1 = (int)xc;   // the opaque run through the middle
            if (!op((uint32_t)xc, y)) continue;
            while (x0 > 0 && op(x0 - 1, y)) --x0;
            while (x1 + 1 < (int)w && op(x1 + 1, y)) ++x1;
            fs.row_w[y] = (float)(x1 - x0 + 1);
            // its colour: the lit side (the picture paints its own light and shade, which the
            // turned shape now gives it), the brightest texel of the run
            int best = -1;
            for (int x = x0; x <= x1; ++x) {
                const uint32_t c = argb[y * w + x];
                const int l = 3 * ((c >> 16) & 0xFF) + 6 * ((c >> 8) & 0xFF) + (c & 0xFF);
                if (l > best) { best = l; fs.row_cu[y] = x + 0.5f; }
            }
        }
        {   // the outline smoothed (a pixel staircase otherwise), the rows that have one only
            std::vector<float> sw = fs.row_w;
            for (uint32_t y = 1; y + 1 < h; ++y)
                if (fs.row_w[y - 1] > 0 && fs.row_w[y] > 0 && fs.row_w[y + 1] > 0)
                    sw[y] = (fs.row_w[y - 1] + 2 * fs.row_w[y] + fs.row_w[y + 1]) / 4;
            fs.row_w = sw;
        }
    }
    if ([] { static const bool on = std::getenv("SM64DS_FENCE_TRACE") != nullptr; return on; }()) {
        std::fprintf(stderr, "fence %016llx %ux%u: %s; posts", (unsigned long long)key, w, h, fs.ok ? "3D" : "flat");
        for (auto &p : fs.posts) std::fprintf(stderr, " %.0f-%.0f (tip %.0f, full %.0f, wood to %.0f, plain %.0f-%.0f, bolt at %.1f %.1f)", p.a, p.b, p.tip, p.shoulder, p.wood_end, p.clean0, p.clean1, p.bolt_u, p.bolt_v);
        std::fprintf(stderr, "; rails");
        for (auto &r : fs.rails) std::fprintf(stderr, " %.0f-%.0f", r.first, r.second);
        std::fprintf(stderr, "\n");
    }
    return fs;
}

}  // namespace scene
