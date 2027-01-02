// The in-between frames (interp.h).
#include "core/scene/interp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "platform/platform.h"   // plat::tasks

namespace scene {

// [0, n) in bands on all cores: f(first, end, band). For work where nothing one item writes is another's
constexpr size_t kBands = 8;
template <class F> static void in_bands(size_t n, const F &f) {
    if (n < 400) { f(0, n, 0); return; }   // (a menu's few: not worth the hand-over)
    plat::tasks().parallel_for(kBands, [&](size_t b) { f(n * b / kBands, n * (b + 1) / kBands, b); }, plat::Priority::inherit);
}

bool Interp::blend(float a, const float *prev_view, const float *view, const HiresPresent &hp) {
    const size_t np = prev_tris.size(), nc = cur_tris.size();
    mix = cur_tris;
    size_t pairs = 0, jumps = 0;
    // The last frame's triangles a partner may be: those drawn, then the whole ones the near plane
    // cut (a triangle whole now, cut then, is blended from its whole -- and cut again where the
    // blend crosses the near plane)
    const size_t npa = np + prev_cut.size();
    auto prev_all = [&](size_t i) -> const HiresTri & { return i < np ? prev_tris[i] : prev_cut[i - np]; };
    // Each triangle's partner: of the last frame's triangles of the same kind (texture,
    // attributes) about the same place in the list (a window that follows the matches, so
    // objects appearing or going re-sync it), the one most like it -- each taken once. Alike by
    // its shape first (its edges' lengths, and its corners about its own middle), then by where
    // it is, then by its place in the list. (In list order alone, a shift by one paired a hedge's
    // face with its neighbour; by where the corners are alone, a model moving faster than its
    // triangles are wide -- Lakitu in the opening fly-by, a running character -- took its
    // neighbours' places, and every in-between frame drew it torn into spikes.) A partner
    // still unlike it (its edges more than a third different) is no partner: drawn as it is now.
    // A cut, not motion: the camera itself jumped (moved more than 60 units or turned more than 25
    // degrees in one 3D frame) -- nothing in between
    const float *V0 = prev_view, *V1 = view;   // the last frame's view, this one's (world <- eye: d.(row))
    auto cam_of = [](const float *V, float *c) { for (int r = 0; r < 3; ++r) c[r] = -(V[9] * V[r * 3] + V[10] * V[r * 3 + 1] + V[11] * V[r * 3 + 2]); };
    {
        float c0[3], c1[3];
        cam_of(V0, c0); cam_of(V1, c1);
        const float fwd = V0[2] * V1[2] + V0[5] * V1[5] + V0[8] * V1[8];   // the view directions' cosine
        if (len3(c1[0] - c0[0], c1[1] - c0[1], c1[2] - c0[2]) > 60.0f || fwd < 0.906f) return false;
    }
    float M0[9], M1[9];   // (the views' exact inverses: view_inverse)
    view_inverse(V0, M0); view_inverse(V1, M1);
    auto world = [&](const float *V, float ex, float ey, float ez, float *w) {
        float Mo[9];
        const float *M = V == V0 ? M0 : V == V1 ? M1 : (view_inverse(V, Mo), Mo);
        const float d[3] = {ex - V[9], ey - V[10], ez - V[11]};
        for (int r = 0; r < 3; ++r) w[r] = d[0] * M[r * 3] + d[1] * M[r * 3 + 1] + d[2] * M[r * 3 + 2];
    };
    // An in-between triangle: its partner's and its own corners blended in the eye, then projected as
    // the DS does (gx project: the projection, the triangle's viewport) -- and where the blend crosses
    // the near plane, cut there as the DS's clipper does: the first piece into its place, any other
    // after (extra). (A straight blend on the screen was not the in-between's perspective.)
    const float *Pj = hp.proj;
    std::vector<uint8_t> noweld(nc, 0), blended(nc, 0);
    std::vector<long> partner_of(nc, -1);   // its partner the last frame (blended with it)
    std::vector<HiresTri> extra;
    struct HV { float e[3], n[3], u, v; uint32_t c; };
    // The pieces the near plane cut, and the triangles wholly behind this frame's camera, are built
    // from their whole, blended (or carried) on its own: once the shared corners are welded (below)
    // they are built again with those corners where the weld put them
    struct Recut { std::vector<size_t> js; const HiresTri *whole; HiresTri tmpl; HV hv[3]; size_t extra_at, extra_n; bool behind; };
    std::vector<Recut> recuts;
    auto lerp_c = [](uint32_t c0, uint32_t c1, float f) {
        uint32_t o = 0;
        for (int sh = 0; sh < 32; sh += 8) o |= (uint32_t)(((c0 >> sh) & 0xFF) + ((float)((c1 >> sh) & 0xFF) - (float)((c0 >> sh) & 0xFF)) * f + 0.5f) << sh;
        return o;
    };
    auto project_v = [Pj](uint32_t vp, float ex, float ey, float ez, float &x, float &y, float &w, float *z = nullptr) {
        float c[4];
        for (int r = 0; r < 4; ++r) c[r] = Pj[r] * ex + Pj[4 + r] * ey + Pj[8 + r] * ez + Pj[12 + r];
        const float vx = (float)(vp & 0xFF), vy = (float)((vp >> 8) & 0xFF), vw = (float)(((vp >> 16) & 0xFF) + 1), vh = (float)(((vp >> 24) & 0xFF) + 1);
        const float iw = std::fabs(c[3]) > 1e-6f ? 1.0f / c[3] : 0.0f;
        x = (c[0] * iw + 1.0f) * 0.5f * vw + vx;
        y = (1.0f - (c[1] * iw + 1.0f) * 0.5f) * vh + vy;
        if (z) *z = (c[2] * iw + 1.0f) * 0.5f;
        w = c[3];
    };
    auto put_v = [&](HiresTri &t, int k, const HV &h) {
        project_v(t.vp, h.e[0], h.e[1], h.e[2], t.x[k], t.y[k], t.w[k], &t.z[k]);
        t.ex[k] = h.e[0]; t.ey[k] = h.e[1]; t.ez[k] = h.e[2];
        t.nx[k] = h.n[0]; t.ny[k] = h.n[1]; t.nz[k] = h.n[2];
        t.u[k] = h.u; t.v[k] = h.v; t.color[k] = h.c;
    };
    // the triangle hv (template: its texture, attributes) cut at the near plane, into out
    // SM64DS_PROV (debugging): each in-between triangle's making in its emi's top byte -- 1 blended
    // whole, 2 blended on the screen, 3/4 a piece from its whole blended/carried, 5/6 one behind the
    // camera blended/carried, 7 carried through the world; +16 a corner welded, +32 a piece's corner
    static const bool prov_on = std::getenv("SM64DS_PROV") != nullptr;
    auto prov = [&](HiresTri &t, uint32_t code) { if (prov_on) t.emi = (t.emi & 0xFFFFFFu) | (code << 24); };
    auto prov_or = [&](HiresTri &t, uint32_t bit) { if (prov_on) t.emi |= bit << 24; };
    auto clip_into = [&](const HiresTri &tmpl, const HV hv[3], std::vector<HiresTri> &out, uint32_t cur_prov) {
        float d[3], cw[3][4];
        int inside = 0;
        for (int k = 0; k < 3; ++k) {
            for (int r = 0; r < 4; ++r) cw[k][r] = Pj[r] * hv[k].e[0] + Pj[4 + r] * hv[k].e[1] + Pj[8 + r] * hv[k].e[2] + Pj[12 + r];
            d[k] = cw[k][2] + cw[k][3];
            inside += d[k] >= 0;
        }
        if (inside == 0) return;
        HV poly[4];
        int n = 0;
        for (int i = 0; i < 3; ++i) {
            const int jj = (i + 1) % 3;
            if (d[i] >= 0) poly[n++] = hv[i];
            if ((d[i] >= 0) != (d[jj] >= 0)) {   // (reckoned from the edge's inside corner: ntr gx.cpp's emit_tri)
                const int a = d[i] >= 0 ? i : jj, b = d[i] >= 0 ? jj : i;
                const float f = d[a] / (d[a] - d[b]);
                if (cw[a][3] + (cw[b][3] - cw[a][3]) * f <= 1e-6f) continue;
                HV o;
                for (int r = 0; r < 3; ++r) { o.e[r] = hv[a].e[r] + (hv[b].e[r] - hv[a].e[r]) * f; o.n[r] = hv[a].n[r] + (hv[b].n[r] - hv[a].n[r]) * f; }
                o.u = hv[a].u + (hv[b].u - hv[a].u) * f; o.v = hv[a].v + (hv[b].v - hv[a].v) * f;
                o.c = lerp_c(hv[a].c, hv[b].c, f);
                poly[n++] = o;
            }
        }
        for (int k = 1; k + 1 < n; ++k) {
            HiresTri t = tmpl;
            put_v(t, 0, poly[0]); put_v(t, 1, poly[k]); put_v(t, 2, poly[k + 1]);
            t.part = inside == 3 ? 0 : (uint32_t)k;
            prov(t, cur_prov);
            out.push_back(t);
        }
    };
    // p and m blended (a: p's share), as HV
    // a triangle drawn as nothing this moment: a point -- on the screen and in the eye (the ray
    // tracer reads the eye: left there, a spare piece hung half a camera move off the ground and
    // cast a dark sheet of shadow across it)
    auto collapse = [](HiresTri &t) {
        for (int k = 1; k < 3; ++k) {
            t.x[k] = t.x[0]; t.y[k] = t.y[0]; t.z[k] = t.z[0]; t.w[k] = t.w[0];
            t.ex[k] = t.ex[0]; t.ey[k] = t.ey[0]; t.ez[k] = t.ez[0];
        }
    };
    auto blend_hv = [&](const HiresTri &p, const HiresTri &m, HV hv[3]) {
        for (int k = 0; k < 3; ++k) {
            const float pe[3] = {p.ex[k], p.ey[k], p.ez[k]}, me[3] = {m.ex[k], m.ey[k], m.ez[k]};
            const float pn[3] = {p.nx[k], p.ny[k], p.nz[k]}, mn[3] = {m.nx[k], m.ny[k], m.nz[k]};
            for (int r = 0; r < 3; ++r) { hv[k].e[r] = me[r] + (pe[r] - me[r]) * a; hv[k].n[r] = mn[r] + (pn[r] - mn[r]) * a; }
            hv[k].u = m.u[k]; hv[k].v = m.v[k];
            hv[k].c = lerp_c(m.color[k], p.color[k], a);
        }
    };
    // a whole triangle drawn whole now: blended into its own place (cut if the blend crosses the plane)
    // Drawn through the scene's projection (the camera's, this frame)? -- its corners projected again
    // land where the game drew them. Not so (the letter scene's Peach and its card, the menus'
    // models: projections of their own): blended on the screen as drawn, never re-projected (it
    // drew the whole letter scene, every other frame, from the wrong projection: Peach jumping)
    auto own_proj = [&](const HiresTri &t) {
        for (int k = 0; k < 3; ++k) {
            if (t.w[k] < 0.5f) continue;   // (a near-plane corner: too sensitive to judge by)
            float qx, qy, qw;   // (as put_v places it, without a copy of the triangle: this ran for every triangle)
            project_v(t.vp, t.ex[k], t.ey[k], t.ez[k], qx, qy, qw);
            if (std::fabs(qx - t.x[k]) > 1.0f || std::fabs(qy - t.y[k]) > 1.0f || std::fabs(qw - t.w[k]) > 0.01f * std::max(1.0f, t.w[k])) return false;
        }
        return true;
    };
    auto blend_screen = [&](const HiresTri &p, HiresTri &m) {   // the old way: everything blended as drawn
        auto L = [a](float from, float to) { return to + (from - to) * a; };
        for (int k = 0; k < 3; ++k) {
            m.x[k] = L(p.x[k], m.x[k]); m.y[k] = L(p.y[k], m.y[k]);
            m.z[k] = L(p.z[k], m.z[k]); m.w[k] = L(p.w[k], m.w[k]);
            m.ex[k] = L(p.ex[k], m.ex[k]); m.ey[k] = L(p.ey[k], m.ey[k]); m.ez[k] = L(p.ez[k], m.ez[k]);
            m.nx[k] = L(p.nx[k], m.nx[k]); m.ny[k] = L(p.ny[k], m.ny[k]); m.nz[k] = L(p.nz[k], m.nz[k]);
            m.color[k] = lerp_c(m.color[k], p.color[k], a);
        }
    };
    // (the pieces a cut makes beyond the triangle's own place: into more)
    auto blend_whole = [&](const HiresTri &p, HiresTri &m, size_t j, std::vector<HiresTri> &more) {
        if (!own_proj(m) || !own_proj(p)) { blend_screen(p, m); prov(m, 2); return; }
        HV hv[3];
        blend_hv(p, m, hv);
        {   // (wholly before the near plane, as nearly all are: straight into its place -- what clip_into gives then)
            bool all_in = true;
            for (int k = 0; k < 3; ++k) {
                float cw[4];
                for (int r = 2; r < 4; ++r) cw[r] = Pj[r] * hv[k].e[0] + Pj[4 + r] * hv[k].e[1] + Pj[8 + r] * hv[k].e[2] + Pj[12 + r];
                all_in &= cw[2] + cw[3] >= 0;
            }
            if (all_in) {
                for (int k = 0; k < 3; ++k) put_v(m, k, hv[k]);
                m.part = 0;
                prov(m, 1);
                return;
            }
        }
        std::vector<HiresTri> got;   // (few come this far: those the blend puts across the near plane)
        clip_into(m, hv, got, 1);
        if (got.size() == 1 && got[0].part == 0) { m = got[0]; return; }
        noweld[j] = 1;
        if (got.empty()) { collapse(m); return; }   // (all behind: none)
        m = got[0];
        more.insert(more.end(), got.begin() + 1, got.end());
    };
    // every corner in the world (a still thing's the same in both frames, however the camera moved)
    was_at.resize(npa * 9); is_at.resize(nc * 9);
    float *const wp = was_at.data(), *const wc = is_at.data();
    in_bands(npa + nc, [&](size_t a, size_t b, size_t) {
        for (size_t i = a; i < b; ++i) {
            const HiresTri &t = i < npa ? prev_all(i) : mix[i - npa];
            float *o = i < npa ? &wp[i * 9] : &wc[(i - npa) * 9];
            for (int k = 0; k < 3; ++k) world(i < npa ? V0 : V1, t.ex[k], t.ey[k], t.ez[k], o + k * 3);
        }
    });
    std::vector<uint8_t> taken(npa, 0);
    // First the triangles known for certain: the same triangle of the same model data (its
    // corners' display-list words -- ntr::GxTriangle::ident), of the same kind; of several (one
    // model drawn more than once: coins, Goombas) the one nearest. Then the rest, by likeness.
    std::vector<long> exact(nc, -1);
    // (the matching kept from this step's first in-between: pair_*; SM64DS_NO_PAIR_CACHE: worked out each time)
    static const bool no_pair_cache = std::getenv("SM64DS_NO_PAIR_CACHE") != nullptr;
    const bool reuse = !no_pair_cache && pair_gen == tris_gen && pair_best.size() == nc && pair_taken.size() == npa;
    // the last frame's wholes by identity -- one table, built once here and read by each stage below (it was built
    // four times over, ~1.5 ms of an in-between's CPU in Whomp's Fortress)
    IdIndex &prev_ids = pair_ids;
    auto build_prev_ids = [&] { prev_ids.build(npa, [&](size_t i) { const HiresTri &t = prev_all(i); return !t.part ? t.ident : 0u; }); };   // (wholes)
    if (!reuse) {
        auto &by_id = prev_ids;
        auto mid = [](const float *c, int r) { return (c[r] + c[3 + r] + c[6 + r]) / 3; };
        // One model drawn several times (the castle grounds' trees, coins): its instances paired
        // closest first across all of them -- in list order, one instance took another's, and was
        // drawn halfway to a tree 80 units off on every in-between frame. An instance with no
        // other near (30 units: farther than anything moves in one frame) has none: drawn as it is,
        // never matched by likeness to something else.
        thread_local IdIndex cur_by_id_kept;
        IdIndex &cur_by_id = cur_by_id_kept;
        for (size_t j = 0; j < nc; ++j)
            if (mix[j].part) exact[j] = -3;   // a piece: as drawn (below)
        auto build_cur_ids = [&] { cur_by_id.build(nc, [&](size_t j) { return !mix[j].part ? mix[j].ident : 0u; }); };
        // (each triangle's middle worked out once, not for every pair it is in)
        thread_local std::vector<float> pmid_kept, cmid_kept;
        std::vector<float> &pmid = pmid_kept, &cmid = cmid_kept;
        pmid.resize(npa * 3); cmid.resize(nc * 3);
        auto middles = [&] {
            for (size_t i = 0; i < npa; ++i) for (int r = 0; r < 3; ++r) pmid[i * 3 + r] = mid(&wp[i * 9], r);
            for (size_t j = 0; j < nc; ++j) for (int r = 0; r < 3; ++r) cmid[j * 3 + r] = mid(&wc[j * 9], r);
        };
        // (the two tables and the middles side by side: none reads another's)
        auto one_of = [&](size_t k) { if (k == 0) build_prev_ids(); else if (k == 1) build_cur_ids(); else middles(); };
        if (nc < 400) for (size_t k = 0; k < 3; ++k) one_of(k);
        else plat::tasks().parallel_for(3, one_of, plat::Priority::inherit);
        const float *pm = pmid.data(), *cm = cmid.data();
        auto dist = [pm, cm](size_t i, size_t j) {
            return fhyp(pm[i * 3] - cm[j * 3], fhyp(pm[i * 3 + 1] - cm[j * 3 + 1], pm[i * 3 + 2] - cm[j * 3 + 2]));
        };
        std::vector<std::tuple<float, size_t, size_t>> cand;
        cur_by_id.each([&](uint32_t id, IdSpan js) {
            const IdSpan prev = by_id.range(id);
            const size_t nprev = prev.size();
            if (js.size() == 1 && nprev == 1) {   // the one model drawn once: itself
                const size_t i = prev[0], j = js[0];
                exact[j] = (long)i; taken[i] = 1;   // (the same triangle of the same model data: its texture may have changed -- an eye blinking -- or its alpha)
                return;
            }
            cand.clear();
            // (only pairs within 30 kept: the rest are never taken -- the loop below stops at the first past 30 -- and
            //  a model drawn many times, a fence's posts, sorted every copy against every copy: ~3 ms of Whomp's
            //  Fortress's in-betweens. The pairs and their order are the same)
            for (size_t j : js)
                for (const uint32_t i : prev)   // (farther than 30 along x alone: never within 30)
                    if (std::fabs(pm[i * 3] - cm[j * 3]) <= 30.0f)
                        if (const float d = dist(i, j); d <= 30.0f) cand.emplace_back(d, i, j);
            std::sort(cand.begin(), cand.end());
            for (const auto &[d, i, j] : cand) {
                if (taken[i] || exact[j] != -1) continue;
                if (d > 30.0f) break;
                exact[j] = (long)i;
                taken[i] = 1;
            }
            for (size_t j : js) if (exact[j] == -1 && nprev) exact[j] = -2;   // none near: as it is
        });
    }
    static const bool no_ident = std::getenv("SM64DS_INTERP_NOIDENT") != nullptr;   // debugging: by likeness alone
    if (no_ident) { std::fill(exact.begin(), exact.end(), -1L); std::fill(taken.begin(), taken.end(), 0); }
    size_t exacts = 0;
    long off = 0;   // the last match's place in the last frame's list, less this one's
    if (reuse) {   // (this step's matching, as worked out on its first in-between)
        taken = pair_taken;
        pairs = pair_pairs; jumps = pair_jumps; exacts = pair_exacts;
    }
    if (!reuse) {
        pair_best.assign(nc, -1);
        pair_kind.assign(nc, 1);
    }
    for (size_t j = 0; j < nc && !reuse; ++j) {
        const long lo = std::max(0L, (long)j + off - 48), hi = std::min((long)np - 1, (long)j + off + 48);
        const HiresTri &m = mix[j];
        if (exact[j] == -2 || exact[j] == -3) continue;   // (none near, or a piece the near plane cut: as it is)
        const bool sure = exact[j] >= 0;
        long best = sure ? exact[j] : -1;
        float best_err = 0, best_edge = 0, per = 0;
        const float *c1 = &wc[j * 9];
        float e1[3], m1[3];
        for (int k = 0; k < 3; ++k) {
            const float *u = c1 + k * 3, *v = c1 + ((k + 1) % 3) * 3;
            e1[k] = len3(v[0] - u[0], v[1] - u[1], v[2] - u[2]);
            per += e1[k];
            m1[k] = (c1[k] + c1[3 + k] + c1[6 + k]) / 3;
        }
        for (long i = lo; i <= hi && !sure; ++i) {
            if (taken[i] || prev_sig[i] != cur_sig[j] || prev_tris[i].part) continue;
            const float *c0 = &wp[i * 9];   // (in the world: in the eye, the camera's own turn moved still things)
            float edge = 0, rel = 0, m0[3];
            for (int k = 0; k < 3; ++k) {
                const float *u = c0 + k * 3, *v = c0 + ((k + 1) % 3) * 3;
                edge += std::fabs(len3(v[0] - u[0], v[1] - u[1], v[2] - u[2]) - e1[k]);
                m0[k] = (c0[k] + c0[3 + k] + c0[6 + k]) / 3;
            }
            for (int k = 0; k < 3; ++k)
                for (int r = 0; r < 3; ++r) rel += std::fabs((c0[k * 3 + r] - m0[r]) - (c1[k * 3 + r] - m1[r]));
            const float dist = len3(m0[0] - m1[0], m0[1] - m1[1], m0[2] - m1[2]);
            const float err = 2.0f * edge + 0.5f * rel + 0.15f * dist + 0.3f * std::fabs((float)(i - ((long)j + off)));
            if (best < 0 || err < best_err) { best = i; best_err = err; best_edge = edge; }
        }
        if (best < 0) continue;
        taken[best] = 1;
        off = best - (long)j;
        exacts += sure;
        const HiresTri &p = prev_all(best);
        bool cut = false;   // (one the near plane cuts changes its shape with the camera: no test of it)
        for (int k = 0; k < 3; ++k) cut |= (m.w[k] > 0 && m.w[k] < 0.5f) || (p.w[k] > 0 && p.w[k] < 0.5f);
        if (!sure && !cut && best_edge > 0.34f * per + 0.3f) { ++pairs; ++jumps; continue; }   // not alike: as it is now
        // A jump: a corner that moved more than 25 units in the world (a thing put somewhere else), or
        // crossed the camera's plane. (By the screen -- 40 DS pixels -- a camera turning briskly moved
        // the scenery near it further than that: those triangles kept their new place while their
        // neighbours were drawn halfway, and the picture tore along them as the camera moved.)
        // (A corner the near plane cut, on it both frames -- the ground's, by the camera -- slides
        // along the ground as the camera moves: in between, halfway along it, as the others.)
        bool jump = false;
        for (int k = 0; k < 3; ++k) {
            if (p.w[k] > 0 && m.w[k] > 0 && p.w[k] < 0.5f && m.w[k] < 0.5f) continue;
            const float *w0 = &wp[best * 9 + k * 3], *w1 = &wc[j * 9 + k * 3];
            // (the same triangle for certain: only a real jump -- put somewhere else -- is one)
            jump |= len3(w1[0] - w0[0], w1[1] - w0[1], w1[2] - w0[2]) > (sure ? 150.0f : 25.0f) || (p.w[k] > 0) != (m.w[k] > 0);
        }
        ++pairs;
        if (jump) { ++jumps; continue; }
        pair_best[j] = best; pair_kind[j] = 0;
    }
    if (!reuse) {
        pair_taken = taken;
        pair_pairs = pairs; pair_jumps = jumps; pair_exacts = exacts;
        pair_gen = tris_gen;
    }
    {   // each with its partner: blended
        std::vector<HiresTri> more[kBands];
        in_bands(nc, [&](size_t a, size_t b, size_t band) {
            for (size_t j = a; j < b; ++j) {
                if (pair_kind[j] != 0) continue;
                const long best = pair_best[j];
                blend_whole(prev_all(best), mix[j], j, more[band]);
                blended[j] = 1;
                partner_of[j] = best;
            }
        });
        for (const auto &v : more) extra.insert(extra.end(), v.begin(), v.end());   // (in the triangles' order)
    }
    {   // The in-between camera through a surface: on the straight line between two cameras skimming
        // the ground (or a wall) it can pass under a bump the real ones were both above -- the ground
        // there seen from below (through it: water, the sky) and its shadow across the view. Then no
        // in-between: this frame as it is. (A still surface near the in-between camera, both real
        // cameras on one side of it, the in-between one on the other, within the triangle.)
        float Vq[12];
        for (int k = 0; k < 12; ++k) Vq[k] = V1[k] + (V0[k] - V1[k]) * a;
        float c0[3], c1[3], ch[3];
        cam_of(V0, c0); cam_of(V1, c1); cam_of(Vq, ch);
        // a still, solid triangle (world corners w) the in-between camera is through
        auto through = [&](const float *w) {
            for (int r = 0; r < 3; ++r)   // (most are nowhere near the camera: out by their box first)
                if (ch[r] < std::min({w[r], w[3 + r], w[6 + r]}) - 2.0f || ch[r] > std::max({w[r], w[3 + r], w[6 + r]}) + 2.0f) return false;
            const float mid[3] = {(w[0] + w[3] + w[6]) / 3, (w[1] + w[4] + w[7]) / 3, (w[2] + w[5] + w[8]) / 3};
            float r = 0;
            for (int k = 0; k < 3; ++k) r = std::max(r, len3(w[k * 3] - mid[0], w[k * 3 + 1] - mid[1], w[k * 3 + 2] - mid[2]));
            if (len3(mid[0] - ch[0], mid[1] - ch[1], mid[2] - ch[2]) > r + 2.0f) return false;
            const float u[3] = {w[3] - w[0], w[4] - w[1], w[5] - w[2]}, v[3] = {w[6] - w[0], w[7] - w[1], w[8] - w[2]};
            float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
            const float nl = len3(n[0], n[1], n[2]);
            if (nl < 1e-3f) return false;
            for (float &q : n) q /= nl;
            auto side = [&](const float *c) { return n[0] * (c[0] - w[0]) + n[1] * (c[1] - w[1]) + n[2] * (c[2] - w[2]); };
            const float s0 = side(c0), s1 = side(c1), sh = side(ch);
            if ((s0 > 0) != (s1 > 0) || (sh > 0) == (s0 > 0) || std::fabs(sh) < 0.02f) return false;
            const float p[3] = {ch[0] - n[0] * sh, ch[1] - n[1] * sh, ch[2] - n[2] * sh};
            for (int k = 0; k < 3; ++k) {
                const float *A = w + k * 3, *B = w + ((k + 1) % 3) * 3;
                const float e[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, q[3] = {p[0] - A[0], p[1] - A[1], p[2] - A[2]};
                const float cr[3] = {e[1] * q[2] - e[2] * q[1], e[2] * q[0] - e[0] * q[2], e[0] * q[1] - e[1] * q[0]};
                if (cr[0] * n[0] + cr[1] * n[1] + cr[2] * n[2] < -0.5f) return false;
            }
            return true;
        };
        auto none = [&]() {
            if (std::getenv("SM64DS_INTERP_TRACE")) std::fprintf(stderr, "interp %u: the in-between camera passes through a surface -- none\n", hp.frame);
            return false;
        };
        for (size_t j = 0; j < nc; ++j) {   // the drawn ones, paired and still
            if (partner_of[j] < 0 || ((mix[j].polyattr >> 16) & 31) < 31) continue;
            const float *w0 = &wp[partner_of[j] * 9], *w1 = &wc[j * 9];
            float mv = 0;
            for (int q = 0; q < 9; ++q) mv = std::max(mv, std::fabs(w0[q] - w1[q]));
            if (mv <= 0.5f && through(w1)) return none();
        }
        // (the last frame's wholes by identity: a scan of them all for each, thousands by thousands, took a millisecond)
        auto &prev_by_id = prev_ids;
        for (size_t q = 0; q < cur_cut.size(); ++q) {   // and the ones the near plane cut (the ground the camera skims), still
            const HiresTri &t = cur_cut[q];
            if (((t.polyattr >> 16) & 31) < 31 || ((t.polyattr >> 4) & 3) == 3 || !t.ident) continue;
            float w[9];
            for (int k = 0; k < 3; ++k) world(V1, t.ex[k], t.ey[k], t.ez[k], &w[k * 3]);
            bool still = false;
            for (const uint32_t i : prev_by_id.range(t.ident)) {
                if (still) break;
                float mv = 0;
                for (int r = 0; r < 9; ++r) mv = std::max(mv, std::fabs(wp[i * 9 + r] - w[r]));
                still = mv <= 0.5f;
            }
            if (still && through(w)) return none();
        }
    }
    {   // the cut list (the shadows' wholes) for the in-between moment: each blended with its partner
        // the last frame (a whole, drawn or cut: the same triangle, the nearest), else carried
        float Vh2[12];
        for (int k = 0; k < 12; ++k) Vh2[k] = V1[k] + (V0[k] - V1[k]) * a;
        cut_mix.resize(cur_cut.size());
        auto &pw = prev_ids;
        in_bands(cur_cut.size(), [&](size_t first, size_t end, size_t) { for (size_t q = first; q < end; ++q) {
            HiresTri &t = cut_mix[q];
            t = cur_cut[q];
            float cw[3][3], mid[3] = {0, 0, 0};
            for (int k = 0; k < 3; ++k) { world(V1, t.ex[k], t.ey[k], t.ez[k], cw[k]); for (int r = 0; r < 3; ++r) mid[r] += cw[k][r] / 3; }
            long pb = -1; float pd = 0; int same = 0;
            if (t.ident) {
                for (const uint32_t i : pw.range(t.ident)) {
                    ++same;
                    const float *c0 = &wp[i * 9];
                    const float d = fhyp((c0[0] + c0[3] + c0[6]) / 3 - mid[0], fhyp((c0[1] + c0[4] + c0[7]) / 3 - mid[1], (c0[2] + c0[5] + c0[8]) / 3 - mid[2]));
                    if (pb < 0 || d < pd) { pb = (long)i; pd = d; }
                }
            }
            const bool partner = pb >= 0 && pd <= (same > 1 ? 30.0f : 150.0f);
            for (int k = 0; k < 3; ++k) {
                float w[3];
                if (partner) {   // the world, halfway: the partner's corner and this one's
                    const float *c0 = &wp[pb * 9 + k * 3];
                    for (int r = 0; r < 3; ++r) w[r] = cw[k][r] + (c0[r] - cw[k][r]) * a;
                } else for (int r = 0; r < 3; ++r) w[r] = cw[k][r];
                const float e[3] = {Vh2[9] + w[0] * Vh2[0] + w[1] * Vh2[3] + w[2] * Vh2[6], Vh2[10] + w[0] * Vh2[1] + w[1] * Vh2[4] + w[2] * Vh2[7],
                                    Vh2[11] + w[0] * Vh2[2] + w[1] * Vh2[5] + w[2] * Vh2[8]};
                t.ex[k] = e[0]; t.ey[k] = e[1]; t.ez[k] = e[2];
            }
        } });
        cut_mix_ok = true;
    }
    // Everything drawn as it is (a piece the near plane cut, one with no partner, one that jumped):
    // its place in the world this frame, seen from the in-between camera -- carried through the world
    // and projected again. (Left in this frame's eye space, it was drawn as if the camera had not
    // moved: the near-cut ground before the camera stood half a camera move off its own whole
    // triangle, which the shadows have, and that cast a band of shadow across it.) Except one the
    // in-between camera has passed through -- on the straight line between two cameras hugging the
    // ground it can dip under a bump, and the ground there showed through: that one stays with the
    // camera, and its whole stays out of that frame's shadows (cut_skip): half a camera move from its
    // pieces, it cast a band of shadow across them.
    cut_skip.clear();
    {
        float Vh[12];
        for (int k = 0; k < 12; ++k) Vh[k] = V1[k] + (V0[k] - V1[k]) * a;
        auto facing = [](const float e[3][3]) {   // the camera (the eye's origin) in front of the triangle's plane, by its winding
            const float u[3] = {e[1][0] - e[0][0], e[1][1] - e[0][1], e[1][2] - e[0][2]}, v[3] = {e[2][0] - e[0][0], e[2][1] - e[0][1], e[2][2] - e[0][2]};
            const float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
            return -(n[0] * e[0][0] + n[1] * e[0][1] + n[2] * e[0][2]);
        };
        auto carry_hv = [&](const HiresTri &m, HV hv[3]) {   // this frame's eye -> the world -> the in-between's eye
            for (int k = 0; k < 3; ++k) {
                float w[3];
                world(V1, m.ex[k], m.ey[k], m.ez[k], w);
                for (int c = 0; c < 3; ++c) hv[k].e[c] = Vh[9 + c] + w[0] * Vh[c] + w[1] * Vh[3 + c] + w[2] * Vh[6 + c];
                const float n[3] = {m.nx[k], m.ny[k], m.nz[k]};
                float nw[3];
                for (int r = 0; r < 3; ++r) nw[r] = n[0] * V1[r * 3] + n[1] * V1[r * 3 + 1] + n[2] * V1[r * 3 + 2];
                for (int c = 0; c < 3; ++c) hv[k].n[c] = nw[0] * Vh[c] + nw[1] * Vh[3 + c] + nw[2] * Vh[6 + c];
                hv[k].u = m.u[k]; hv[k].v = m.v[k]; hv[k].c = m.color[k];
            }
        };
        std::vector<uint8_t> used_cut;
        // The pieces the near plane cut: their whole triangle (the cut list) carried and cut again at
        // the in-between camera's near plane -- the pieces alone covered only what was before this
        // frame's camera, and from the in-between one, behind it, the rest showed as a hole
        {
            std::unordered_map<uint32_t, std::vector<size_t>> groups;
            for (size_t j = 0; j < nc; ++j) {
                if (blended[j] || !mix[j].part) continue;
                // (see-through ones -- a drop shadow's decal, the camera Lakitu's under the camera -- stay
                // as drawn, with the camera: carried, the decal under the newest camera lay in front of
                // the in-between one, a dark sheet across the foot of the view; they cast no shadows)
                // (but not big see-through scenery -- the sea's surface, its triangles running under the camera: left
                //  with the camera while the sand beneath was drawn part-way, the water had gaps, a band of bare sand
                //  flickering round an island on every other picture at 120. Carried as
                //  the solid ground is; a shadow, or anything smaller than 200 units across, as before)
                if (((mix[j].polyattr >> 16) & 31) < 31 || ((mix[j].polyattr >> 4) & 3) == 3) {
                    float span = 0;
                    const float *c = &wc[j * 9];
                    for (int k = 0; k < 3; ++k) span = std::max(span, len3(c[((k + 1) % 3) * 3] - c[k * 3], c[((k + 1) % 3) * 3 + 1] - c[k * 3 + 1], c[((k + 1) % 3) * 3 + 2] - c[k * 3 + 2]));
                    static const bool see_carry = !std::getenv("SM64DS_NO_SEE_CARRY");   // debugging: as before
                    if (!see_carry || ((mix[j].polyattr >> 4) & 3) == 3 || span < 200.0f) { blended[j] = 1; noweld[j] = 1; continue; }
                }
                if (mix[j].ident) groups[mix[j].ident].push_back(j);
            }
            used_cut.assign(cur_cut.size(), 0);
            auto &used = used_cut;
            thread_local IdIndex cut_ids_kept;   // (the cut list by identity: read from end to end for each group before)
            IdIndex &cut_ids = cut_ids_kept;
            if (!groups.empty()) cut_ids.build(cur_cut.size(), [&](size_t q) { return cur_cut[q].ident; });
            for (auto &[id, js] : groups) {
                float pc[3] = {0, 0, 0};
                for (size_t j : js) for (int k = 0; k < 3; ++k) { pc[0] += mix[j].ex[k]; pc[1] += mix[j].ey[k]; pc[2] += mix[j].ez[k]; }
                for (float &q : pc) q /= 3.0f * js.size();
                long w = -1; float wd = 0;
                for (const uint32_t q : cut_ids.range(id)) {
                    if (used[q] || cur_cut_sig[q] != cur_sig[js[0]]) continue;
                    const HiresTri &c = cur_cut[q];
                    const float d = fhyp((c.ex[0] + c.ex[1] + c.ex[2]) / 3 - pc[0], fhyp((c.ey[0] + c.ey[1] + c.ey[2]) / 3 - pc[1], (c.ez[0] + c.ez[1] + c.ez[2]) / 3 - pc[2]));
                    if (w < 0 || d < wd) { w = (long)q; wd = d; }
                }
                if (w < 0) continue;   // (no whole: the pieces carried one by one, below)
                used[w] = 1;
                const HiresTri &whole = cur_cut[w];
                HV hv[3];
                uint32_t made;
                // its partner the last frame -- the same triangle, whole (drawn, or cut then too), the
                // nearest: blended with it, as everything else (one moving with the camera -- the camera
                // Lakitu -- carried at its newest place stood before the in-between camera and cast a
                // dark shadow across the ground); none, carried (still things: their place is the same)
                long pb = -1; float pd = 0; int same = 0;
                {
                    float cw[3];
                    for (int r = 0; r < 3; ++r) cw[r] = 0;
                    for (int k = 0; k < 3; ++k) { float w0[3]; world(V1, whole.ex[k], whole.ey[k], whole.ez[k], w0); for (int r = 0; r < 3; ++r) cw[r] += w0[r] / 3; }
                    // (the last frame's wholes of this model triangle from the identity table -- every one of them
                    //  was read for each group, ~1 ms -- the nearest, the lowest of equals as before)
                    for (const uint32_t i : prev_ids.range(id)) {
                        if (taken[i]) continue;
                        ++same;
                        const float *c0 = &wp[i * 9];
                        const float d = fhyp((c0[0] + c0[3] + c0[6]) / 3 - cw[0], fhyp((c0[1] + c0[4] + c0[7]) / 3 - cw[1], (c0[2] + c0[5] + c0[8]) / 3 - cw[2]));
                        if (pb < 0 || d < pd || (d == pd && (long)i < pb)) { pb = (long)i; pd = d; }
                    }
                }
                if (pb >= 0 && pd <= (same > 1 ? 30.0f : 150.0f)) { taken[pb] = 1; blend_hv(prev_all(pb), whole, hv); made = 3; }
                else { carry_hv(whole, hv); made = 4; }
                const float now[3][3] = {{whole.ex[0], whole.ey[0], whole.ez[0]}, {whole.ex[1], whole.ey[1], whole.ez[1]}, {whole.ex[2], whole.ey[2], whole.ez[2]}};
                const float then[3][3] = {{hv[0].e[0], hv[0].e[1], hv[0].e[2]}, {hv[1].e[0], hv[1].e[1], hv[1].e[2]}, {hv[2].e[0], hv[2].e[1], hv[2].e[2]}};
                for (size_t j : js) { blended[j] = 1; noweld[j] = 1; }
                if ((facing(now) > 0) != (facing(then) > 0)) { cut_skip.insert(id); continue; }   // passed through: with the camera
                thread_local std::vector<HiresTri> got_keep;   // (kept: one list a triangle was allocated each time)
                std::vector<HiresTri> &got = got_keep;
                got.clear();
                const HiresTri tmpl = js.empty() ? whole : mix[js[0]];
                clip_into(tmpl, hv, got, made);
                for (size_t q = 0; q < js.size(); ++q) {
                    if (q < got.size()) mix[js[q]] = got[q];
                    else collapse(mix[js[q]]);   // (fewer pieces now: none here)
                }
                Recut rc{js, &whole, tmpl, {hv[0], hv[1], hv[2]}, extra.size(), 0};
                for (size_t q = js.size(); q < got.size(); ++q) { extra.push_back(got[q]); ++rc.extra_n; }
                recuts.push_back(rc);
            }
        }
        // ... and the ones wholly behind this frame's camera (drawn not at all): from the in-between
        // camera, behind it, some of them are before it -- left out, the ground the camera skims had
        // a hole, the water and the lower ground showing through. Solid ones (they hide what is behind)
        {
            auto &pw = prev_ids;
            struct Part { std::vector<HiresTri> extra; std::vector<Recut> recuts; } parts[kBands];   // (each band's, joined in order)
            in_bands(cur_cut.size(), [&](size_t first, size_t end, size_t band) { for (size_t q = first; q < end; ++q) {
                auto &extra = parts[band].extra;
                auto &recuts = parts[band].recuts;
                if (q < used_cut.size() && used_cut[q]) continue;
                const HiresTri &t = cur_cut[q];
                if (((t.polyattr >> 16) & 31) < 31 || ((t.polyattr >> 4) & 3) == 3) continue;
                HV hv[3];
                uint32_t made;
                long pb = -1; float pd = 0; int same = 0;
                if (t.ident) {
                    float mid[3] = {0, 0, 0};
                    for (int k = 0; k < 3; ++k) { float w0[3]; world(V1, t.ex[k], t.ey[k], t.ez[k], w0); for (int r = 0; r < 3; ++r) mid[r] += w0[r] / 3; }
                    for (const uint32_t i : pw.range(t.ident)) {
                            ++same;
                        const float *c0 = &wp[i * 9];
                        const float d = fhyp((c0[0] + c0[3] + c0[6]) / 3 - mid[0], fhyp((c0[1] + c0[4] + c0[7]) / 3 - mid[1], (c0[2] + c0[5] + c0[8]) / 3 - mid[2]));
                        if (pb < 0 || d < pd) { pb = (long)i; pd = d; }
                    }
                }
                if (pb >= 0 && pd <= (same > 1 ? 30.0f : 150.0f)) { blend_hv(prev_all(pb), t, hv); made = 5; }
                else { carry_hv(t, hv); made = 6; }
                bool before = false;   // (quick: a corner before the in-between camera at all)
                for (int k = 0; k < 3; ++k) before |= hv[k].e[2] < 0;
                if (!before) continue;
                thread_local std::vector<HiresTri> got_keep;   // (kept: one list a triangle was allocated each time)
                std::vector<HiresTri> &got = got_keep;
                got.clear();
                clip_into(t, hv, got, made);
                Recut rc{{}, &t, t, {hv[0], hv[1], hv[2]}, extra.size(), 0, true};
                for (HiresTri &g : got) { g.part = 0; extra.push_back(g); ++rc.extra_n; }
                recuts.push_back(rc);
            } });
            for (Part &pt : parts) {
                for (Recut &rc : pt.recuts) { rc.extra_at += extra.size(); recuts.push_back(std::move(rc)); }
                extra.insert(extra.end(), pt.extra.begin(), pt.extra.end());
            }
        }
        std::vector<HiresTri> more[kBands];
        std::vector<uint32_t> skips[kBands];
        in_bands(nc, [&](size_t first, size_t end, size_t band) { for (size_t j = first; j < end; ++j) {
            if (blended[j] || !own_proj(mix[j])) continue;   // (its own projection: as drawn)
            HiresTri &m = mix[j];
            HV hv[3];
            for (int k = 0; k < 3; ++k) {
                float w[3];
                world(V1, m.ex[k], m.ey[k], m.ez[k], w);
                for (int c = 0; c < 3; ++c) hv[k].e[c] = Vh[9 + c] + w[0] * Vh[c] + w[1] * Vh[3 + c] + w[2] * Vh[6 + c];
                const float n[3] = {m.nx[k], m.ny[k], m.nz[k]};   // (a direction: the rotation only)
                float nw[3];
                for (int r = 0; r < 3; ++r) nw[r] = n[0] * V1[r * 3] + n[1] * V1[r * 3 + 1] + n[2] * V1[r * 3 + 2];
                for (int c = 0; c < 3; ++c) hv[k].n[c] = nw[0] * Vh[c] + nw[1] * Vh[3 + c] + nw[2] * Vh[6 + c];
                hv[k].u = m.u[k]; hv[k].v = m.v[k]; hv[k].c = m.color[k];
            }
            {   // passed through by the in-between camera: left with the camera
                const float now[3][3] = {{m.ex[0], m.ey[0], m.ez[0]}, {m.ex[1], m.ey[1], m.ez[1]}, {m.ex[2], m.ey[2], m.ez[2]}};
                const float then[3][3] = {{hv[0].e[0], hv[0].e[1], hv[0].e[2]}, {hv[1].e[0], hv[1].e[1], hv[1].e[2]}, {hv[2].e[0], hv[2].e[1], hv[2].e[2]}};
                const float f0 = facing(now), f1 = facing(then);
                if ((f0 > 0) != (f1 > 0)) {
                    if (m.part && m.ident) skips[band].push_back(m.ident);
                    continue;
                }
            }
            thread_local std::vector<HiresTri> got_keep;   // (kept: one list a triangle was allocated each time)
            std::vector<HiresTri> &got = got_keep;   // (cut again where it now crosses the near plane)
            got.clear();
            clip_into(m, hv, got, 7);
            noweld[j] = 1;
            if (got.empty()) { collapse(m); continue; }   // (all behind: none)
            const uint32_t part = m.part;
            m = got[0];
            if (got.size() == 1 && got[0].part == 0) m.part = part;
            for (size_t q = 1; q < got.size(); ++q) more[band].push_back(got[q]);
        } });
        for (const auto &v : more) extra.insert(extra.end(), v.begin(), v.end());   // (in the triangles' order)
        for (const auto &v : skips) cut_skip.insert(v.begin(), v.end());
    }
    // The pieces the near plane cut from a triangle stay as this frame drew them, joined to the
    // blended triangles about them at their shared corners (below). (Paired piece by piece with the
    // last frame's, cut differently, they drew a sheet of ground across the view by the camera;
    // re-cut from their blended whole -- a corner behind the camera one frame, before it the
    // other -- the ground right by the camera came out dark.)
    // One place for every shared corner: triangles meeting at a corner (the same
    // vertex this frame, bit for bit) take the same in-between position, whichever
    // of them was matched -- an unmatched or jumped neighbour kept its current
    // place while the matched one moved, and the shared edge split (a hairline of
    // sky or water along the joins, at 60 fps only)
    static const bool no_weld = std::getenv("SM64DS_INTERP_NOWELD") != nullptr;   // debugging: without it
    struct Delta { float d[10]; };
    auto weld_key = [](const HiresTri &t, int k) {
        uint32_t b[4];
        std::memcpy(&b[0], &t.x[k], 4); std::memcpy(&b[1], &t.y[k], 4);
        std::memcpy(&b[2], &t.z[k], 4); std::memcpy(&b[3], &t.w[k], 4);
        uint64_t h = 1469598103934665603ull;
        for (uint32_t v : b) h = (h ^ v) * 1099511628211ull;
        return h;
    };
    thread_local FlatMap<Delta> weld_moved_of;   // (the weld's places, for the pieces built again after; flat, kept between pictures)
    FlatMap<Delta> &weld_moved = weld_moved_of;   // (by its name in a lambda each thread would see its own)
    weld_moved.reset(no_weld ? 0 : nc * 3);
    if (!no_weld) {
        corner_ids.resize(nc * 3);
        uint64_t *const ids = corner_ids.data();
        in_bands(nc, [&](size_t a, size_t b, size_t) { for (size_t q = a; q < b; ++q) for (int k = 0; k < 3; ++k) ids[q * 3 + k] = weld_key(cur_tris[q], k); });
        // ... and the unmatched ones too (carried through the world): a corner only they share takes the
        // first one's place, and one they share with a matched triangle takes the matched one's. (Left
        // out, a carried triangle and its blended neighbour put their shared corner in two places --
        // up to a dozen DS pixels apart in half the DS-exact in-between frames (SM64DS_SPLIT_TRACE):
        // thin cracks of sky across the ground, and the sun leaking through the walls' shadows as
        // lines, at DS-exact 60 and 120 only.) Not a see-through one, a near-plane piece
        // (its corners are not the shared ones) or one collapsed out of the picture.
        auto weldable = [&](size_t q) {
            if (!noweld[q]) return true;
            const HiresTri &m = mix[q];
            // (nor one that was a piece this frame and is re-cut whole now: its corners are not the piece's,
            // corner for corner -- moved by the piece's, a wall's corner by the camera landed on another and
            // the wall went for a frame, the outside showing: the lobby's corner by the doors.
            // The pieces built again below take their weld from their whole)
            if (m.part || cur_tris[q].part || ((m.polyattr >> 16) & 31) < 31 || ((m.polyattr >> 4) & 3) == 3) return false;
            return !(m.x[0] == m.x[1] && m.x[0] == m.x[2] && m.y[0] == m.y[1] && m.y[0] == m.y[2]);
        };
        FlatMap<Delta> &moved = weld_moved;
        for (int pass = 0; pass < 2; ++pass)   // the matched first: theirs win
            for (size_t q = 0; q < nc; ++q) {
                if (pass == 0 ? noweld[q] : (!noweld[q] || !weldable(q))) continue;
                const HiresTri &c = cur_tris[q], &m = mix[q];
                for (int k = 0; k < 3; ++k) {
                    const Delta dl{{m.x[k] - c.x[k], m.y[k] - c.y[k], m.z[k] - c.z[k], m.w[k] - c.w[k],
                                    m.ex[k] - c.ex[k], m.ey[k] - c.ey[k], m.ez[k] - c.ez[k], 0, 0, 0}};
                    if (pass == 0 && dl.d[0] == 0 && dl.d[1] == 0 && dl.d[3] == 0) continue;   // not moved: the others' say
                    moved.put_new(ids[q * 3 + k], dl);
                }
            }
        in_bands(nc, [&](size_t first, size_t end, size_t) { for (size_t q = first; q < end; ++q) {
            if (!weldable(q)) continue;
            const HiresTri &c = cur_tris[q];
            HiresTri &m = mix[q];
            for (int k = 0; k < 3; ++k) {
                const Delta *it = moved.find(ids[q * 3 + k]);
                if (!it) continue;
                const float *d = it->d;
                m.x[k] = c.x[k] + d[0]; m.y[k] = c.y[k] + d[1]; m.z[k] = c.z[k] + d[2]; m.w[k] = c.w[k] + d[3];
                m.ex[k] = c.ex[k] + d[4]; m.ey[k] = c.ey[k] + d[5]; m.ez[k] = c.ez[k] + d[6];
                prov_or(m, 16);
            }
        } });
    }
    // the pieces and behind-camera triangles built again, the corners they share with drawn triangles
    // where the weld put those (a piece's far edge had stood apart from its blended neighbour's --
    // a line of sky across the path, the camera low behind the player: DS-exact only)
    if (!no_weld && !recuts.empty()) {
        static const bool rt = std::getenv("SM64DS_SPLIT_TRACE") != nullptr;
        size_t fixed = 0;
        float most = 0;
        for (Recut &rc : recuts) {
            const HiresTri &wh = *rc.whole;
            bool any = false;
            for (int k = 0; k < 3; ++k) {
                if (wh.w[k] <= 0) continue;   // (behind this frame's camera: no drawn triangle has it)
                const Delta *it = weld_moved.find(weld_key(wh, k));
                if (!it) continue;
                const float *d = it->d;
                const float e[3] = {wh.ex[k] + d[4], wh.ey[k] + d[5], wh.ez[k] + d[6]};
                const float dd = fhyp(e[0] - rc.hv[k].e[0], fhyp(e[1] - rc.hv[k].e[1], e[2] - rc.hv[k].e[2]));
                if (dd == 0) continue;
                for (int c = 0; c < 3; ++c) rc.hv[k].e[c] = e[c];
                any = true; ++fixed; most = std::max(most, dd);
            }
            if (!any) continue;
            thread_local std::vector<HiresTri> got_keep;   // (kept: one list a triangle was allocated each time)
            std::vector<HiresTri> &got = got_keep;
            got.clear();
            clip_into(rc.tmpl, rc.hv, got, 32u | (rc.behind ? 5u : 3u));
            size_t q = 0;
            for (size_t j : rc.js) { if (q < got.size()) mix[j] = got[q++]; else collapse(mix[j]); }
            for (size_t x = 0; x < rc.extra_n; ++x) {
                if (q < got.size()) { extra[rc.extra_at + x] = got[q++]; if (rc.behind) extra[rc.extra_at + x].part = 0; }
                else collapse(extra[rc.extra_at + x]);
            }
            for (; q < got.size(); ++q) { if (rc.behind) got[q].part = 0; extra.push_back(got[q]); }
        }
        if (rt) std::fprintf(stderr, "piece weld %u: %zu of %zu rebuilt pieces' corners moved to the weld's place, at most %.3f view units\n", hp.frame, fixed, recuts.size(), most);
    }
    // SM64DS_SPLIT_TRACE (debugging): shared corners (the same vertex this frame, bit for bit) that came
    // out of the in-between in more than one place -- a crack between the triangles there
    if (static const bool st = std::getenv("SM64DS_SPLIT_TRACE") != nullptr; st) {
        auto vkey2 = [](const HiresTri &t, int k) {
            uint32_t b[4];
            std::memcpy(&b[0], &t.x[k], 4); std::memcpy(&b[1], &t.y[k], 4); std::memcpy(&b[2], &t.z[k], 4); std::memcpy(&b[3], &t.w[k], 4);
            uint64_t h = 1469598103934665603ull;
            for (uint32_t v : b) h = (h ^ v) * 1099511628211ull;
            return h;
        };
        struct Seen { float x, y, w; uint8_t nw; size_t q; };
        std::unordered_map<uint64_t, Seen> first;
        size_t split = 0, split_nw = 0;
        float worst = 0;
        for (size_t q = 0; q < nc; ++q) {
            const HiresTri &c = cur_tris[q], &m = mix[q];
            if (m.part || ((m.polyattr >> 16) & 31) < 31 || ((m.polyattr >> 4) & 3) == 3) continue;
            if (m.x[0] == m.x[1] && m.x[0] == m.x[2] && m.y[0] == m.y[1] && m.y[0] == m.y[2]) continue;   // (collapsed)
            for (int k = 0; k < 3; ++k) {
                if (m.w[k] <= 0) continue;
                auto [it, fresh] = first.try_emplace(vkey2(c, k), Seen{m.x[k], m.y[k], m.w[k], noweld[q], q});
                if (fresh) continue;
                const float d = fhyp(m.x[k] - it->second.x, m.y[k] - it->second.y);
                if (d > 0.01f) {
                    ++split; if (noweld[q] || it->second.nw) ++split_nw; worst = std::max(worst, d);
                    if (split <= 3) std::fprintf(stderr, "  split corner: %.1f px apart; w %.3f (tri %zu, noweld %d, blended %d, cur w %.3f) vs w %.3f (tri %zu, noweld %d, blended %d)\n", d,
                                                 m.w[k], q, (int)noweld[q], (int)blended[q], c.w[k], it->second.w, it->second.q, (int)it->second.nw, (int)blended[it->second.q]);
                }
            }
        }
        size_t nwc = 0; for (size_t q = 0; q < nc; ++q) nwc += noweld[q];
        std::fprintf(stderr, "split %u: %zu shared corners apart (%zu with an unwelded triangle), worst %.2f DS px; %zu of %zu triangles unwelded\n",
                     hp.frame, split, split_nw, worst, nwc, nc);
    }
    mix.insert(mix.end(), extra.begin(), extra.end());   // (the pieces a blend cut beyond the triangles' own places)
    if (const char *md = std::getenv("SM64DS_MIX_DUMP")) {   // debugging: an in-between picture's triangles, as SM64DS_TRI_DUMP (a %u in the path: the frame)
        char mp[1024];
        std::snprintf(mp, sizeof mp, md, hp.frame);
        if (FILE *f = std::fopen(mp, "w")) {
            for (size_t i = 0; i < mix.size(); ++i) {
                const HiresTri &t = mix[i];
                std::fprintf(f, "%zu tex %08x attr %08x a %.3f", i, t.teximage, t.polyattr, a);
                for (int k = 0; k < 3; ++k)
                    std::fprintf(f, " | %.1f %.1f z %.5f w %.4f uv %.1f %.1f eye %.3f %.3f %.3f", t.x[k], t.y[k], t.z[k], t.w[k], t.u[k], t.v[k], t.ex[k], t.ey[k], t.ez[k]);
                std::fprintf(f, "\n");
            }
            std::fclose(f);
        }
    }
    if (std::getenv("SM64DS_INTERP_TRACE"))
        std::fprintf(stderr, "interp: %zu -> %zu tris, %zu matched, %zu jumped, %zu by identity\n", np, nc, pairs, jumps, exacts);
    return pairs > 0 && jumps * 3 < pairs;   // a third jumping: a cut, not motion
}

}  // namespace scene
