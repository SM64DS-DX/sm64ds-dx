// T-junctions repaired, and shared corners given one place (weld.h).
#include "core/scene/weld.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "core/scene/flat_map.h"
#include "core/scene/fast_round.h"
#include "platform/platform.h"

namespace scene {

void Weld::repair(const HiresPresent *hp, const float *view, const HiresTri **tp, uint32_t *countp) {
    static const bool off = std::getenv("SM64DS_NO_TJ") != nullptr, trace = std::getenv("SM64DS_TJ_TRACE") != nullptr;
    if (off || !hp->play) return;
    const double tj_t0 = trace ? plat::now() : 0;
    thread_local double tj_sum, tj_max; thread_local uint32_t tj_frames;
    struct TjTime { const bool on; const double t0; double &sum, &mx; uint32_t &n; uint32_t fr;
        ~TjTime() { if (!on) return; const double ms = (plat::now() - t0) * 1e3; sum += ms; mx = std::max(mx, ms);
                    if (++n % 60 == 0) { std::fprintf(stderr, "tj time %u: mean %.3f ms, worst %.3f ms over 60 frames\n", fr, sum / 60, mx); sum = mx = 0; } } }
        tj_timer{trace, tj_t0, tj_sum, tj_max, tj_frames, hp->frame};
    const HiresTri *t = *tp;
    const uint32_t n = *countp;
    if ((int)hp->sublevel + 1 != _tj_sub) {
        _tj_sub = (int)hp->sublevel + 1;
        _tj_hits.clear(); _tj_seen.clear(); _tj_vgrid.clear(); _tj_egrid.clear(); _tj_verts.clear(); _tj_edges.clear();
    }
    const float *V = view;       // eye -> world (as interpolate's world(): the exact inverse)
    float M[9];
    view_inverse(V, M);
    auto world = [&](float ex, float ey, float ez, float *w) {
        const float d[3] = {ex - V[9], ey - V[10], ez - V[11]};
        for (int r = 0; r < 3; ++r) w[r] = d[0] * M[r * 3] + d[1] * M[r * 3 + 1] + d[2] * M[r * 3 + 2];
    };
    constexpr float C = 16.0f, EPS = 0.02f;   // cells, and how near the line a corner must lie (view units)
    auto cell = [](float x, float y, float z) {
        const int64_t gx = ifloor(x / C), gy = ifloor(y / C), gz = ifloor(z / C);
        return (uint64_t)(gx & 0x1FFFFF) | (uint64_t)(gy & 0x1FFFFF) << 21 | (uint64_t)(gz & 0x1FFFFF) << 42;
    };
    auto scenery = [](const HiresTri &tr) {
        const uint32_t pa = tr.polyattr;
        return tr.ident != 0 && tr.part == 0 && ((pa >> 16) & 31) == 31 && ((pa >> 4) & 3) != 3;   // (lit too: the ground is)
    };
    // the point p on the edge a-b, strictly between its ends: its place along it (0..1), else -1
    auto along = [](const float *a, const float *b, const float *p, float eps) {
        const float ab[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, ap[3] = {p[0] - a[0], p[1] - a[1], p[2] - a[2]};
        const float L2 = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
        if (L2 < 1e-6f) return -1.0f;
        const float s = (ab[0] * ap[0] + ab[1] * ap[1] + ab[2] * ap[2]) / L2;
        const float L = std::sqrt(L2);
        if (s * L < 0.05f || (1 - s) * L < 0.05f) return -1.0f;   // (at an end: a shared corner)
        const float q[3] = {ap[0] - ab[0] * s, ap[1] - ab[1] * s, ap[2] - ab[2] * s};
        return q[0] * q[0] + q[1] * q[1] + q[2] * q[2] <= eps * eps ? s : -1.0f;
    };
    // the search: each scenery triangle not met before, its corners against the edges known and its
    // edges against the corners known (both ways: whichever came into view first)
    size_t found = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const HiresTri &tr = t[i];
        if (!scenery(tr) || !_tj_seen.insert(tr.ident).second) continue;
        float W[3][3];
        for (int k = 0; k < 3; ++k) world(tr.ex[k], tr.ey[k], tr.ez[k], W[k]);
        for (int k = 0; k < 3; ++k) {   // its corners on the edges known
            for (uint32_t ei : _tj_egrid[cell(W[k][0], W[k][1], W[k][2])]) {
                const TjEdge &e = _tj_edges[ei];
                if (e.ident == tr.ident || along(e.a, e.b, W[k], EPS) < 0) continue;
                _tj_hits[e.ident].push_back({tr.ident, (uint8_t)k, e.edge});
                ++found;
            }
        }
        for (int k = 0; k < 3; ++k) {   // its edges against the corners known, then kept (the cells along each)
            const float *a = W[k], *b = W[(k + 1) % 3];
            const float L = std::sqrt((b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2]));
            if (L > 4000.0f) continue;
            const uint32_t ei = (uint32_t)_tj_edges.size();
            TjEdge e{};
            std::memcpy(e.a, a, sizeof e.a); std::memcpy(e.b, b, sizeof e.b); e.ident = tr.ident; e.edge = (uint8_t)k;
            _tj_edges.push_back(e);
            std::unordered_set<uint64_t> cells;
            const int steps = std::max(1, (int)(L / (C * 0.25f)));
            for (int q = 0; q <= steps; ++q) {
                const float f = (float)q / steps, x = a[0] + (b[0] - a[0]) * f, y = a[1] + (b[1] - a[1]) * f, z = a[2] + (b[2] - a[2]) * f;
                for (int m = 0; m < 8; ++m) cells.insert(cell(x + (m & 1 ? EPS : -EPS), y + (m & 2 ? EPS : -EPS), z + (m & 4 ? EPS : -EPS)));
            }
            for (uint64_t c : cells) {
                for (uint32_t vi : _tj_vgrid[c]) {
                    const TjVert &v = _tj_verts[vi];
                    if (v.ident == tr.ident || along(a, b, v.p, EPS) < 0) continue;
                    _tj_hits[tr.ident].push_back({v.ident, v.corner, (uint8_t)k});
                    ++found;
                }
                _tj_egrid[c].push_back(ei);
            }
        }
        for (int k = 0; k < 3; ++k) {
            _tj_vgrid[cell(W[k][0], W[k][1], W[k][2])].push_back((uint32_t)_tj_verts.size());
            TjVert v{};
            std::memcpy(v.p, W[k], sizeof v.p); v.ident = tr.ident; v.corner = (uint8_t)k;
            _tj_verts.push_back(v);
        }
    }
    if (_tj_hits.empty()) return;
    // this frame: the triangles with corners on their edges, split where those corners are drawn now
    thread_local FlatMap<uint32_t> at_kept;   // ident -> its triangle this frame (whole)
    FlatMap<uint32_t> &at = at_kept;
    at.reset(n);
    for (uint32_t i = 0; i < n; ++i) if (t[i].ident && t[i].part == 0) at.put_new(t[i].ident, i);
    struct Pt { float x, y, z, w, u, v, ex, ey, ez, nx, ny, nz; uint32_t c; };
    auto corner = [](const HiresTri &tr, int k) {
        return Pt{tr.x[k], tr.y[k], tr.z[k], tr.w[k], tr.u[k], tr.v[k], tr.ex[k], tr.ey[k], tr.ez[k], tr.nx[k], tr.ny[k], tr.nz[k], tr.color[k]};
    };
    auto put = [](HiresTri &o, int k, const Pt &p) {
        o.x[k] = p.x; o.y[k] = p.y; o.z[k] = p.z; o.w[k] = p.w; o.u[k] = p.u; o.v[k] = p.v;
        o.ex[k] = p.ex; o.ey[k] = p.ey; o.ez[k] = p.ez; o.nx[k] = p.nx; o.ny[k] = p.ny; o.nz[k] = p.nz; o.color[k] = p.c;
    };
    bool any = false;
    size_t split = 0, pieces = 0;
    std::vector<std::pair<float, Pt>> on[3];
    for (uint32_t i = 0; i < n && !any; ++i) if (scenery(t[i])) { auto h = _tj_hits.find(t[i].ident); any = h != _tj_hits.end(); }
    if (!any) return;
    _tj_out.clear();
    _tj_out.reserve(n + n / 8);
    for (uint32_t i = 0; i < n; ++i) {
        const HiresTri &tr = t[i];
        auto h = scenery(tr) ? _tj_hits.find(tr.ident) : _tj_hits.end();
        if (h == _tj_hits.end()) { _tj_out.push_back(tr); continue; }
        for (auto &e : on) e.clear();
        for (const TjHit &th : h->second) {
            const uint32_t *o = at.find(th.owner);
            if (!o) continue;   // (its neighbour not drawn: nothing to part from)
            const HiresTri &ow = t[*o];
            const float a[3] = {tr.ex[th.edge], tr.ey[th.edge], tr.ez[th.edge]};
            const int e2 = (th.edge + 1) % 3;
            const float b[3] = {tr.ex[e2], tr.ey[e2], tr.ez[e2]};
            const float p[3] = {ow.ex[th.corner], ow.ey[th.corner], ow.ez[th.corner]};
            const float s = along(a, b, p, 0.05f);   // (still on it now)
            if (s < 0) continue;
            Pt q = corner(ow, th.corner);   // where it is drawn: its own triangle's, exactly
            // what this triangle carries there: its own texture place, colour and normal along the edge
            const Pt A = corner(tr, th.edge), B = corner(tr, e2);
            q.u = A.u + (B.u - A.u) * s; q.v = A.v + (B.v - A.v) * s;
            q.nx = A.nx + (B.nx - A.nx) * s; q.ny = A.ny + (B.ny - A.ny) * s; q.nz = A.nz + (B.nz - A.nz) * s;
            uint32_t c = 0;
            for (int sh = 0; sh < 32; sh += 8) c |= (uint32_t)(((A.c >> sh) & 0xFF) + (((float)((B.c >> sh) & 0xFF)) - (float)((A.c >> sh) & 0xFF)) * s + 0.5f) << sh;
            q.c = c;
            bool dup = false;
            for (const auto &[s2, q2] : on[th.edge]) dup |= std::fabs(s2 - s) < 1e-4f;
            if (!dup) on[th.edge].push_back({s, q});
        }
        if (on[0].empty() && on[1].empty() && on[2].empty()) { _tj_out.push_back(tr); continue; }
        // the outline round the triangle -- its corners and the points on each edge, in order -- fanned:
        // from the corner opposite the one edge cut, else from the triangle's middle (a new point,
        // inside it: shared with no one)
        std::vector<Pt> ring;
        int cut_edges = 0, the_edge = 0;
        for (int k = 0; k < 3; ++k) {
            ring.push_back(corner(tr, k));
            std::sort(on[k].begin(), on[k].end(), [](const auto &x, const auto &y) { return x.first < y.first; });
            for (const auto &[s, q] : on[k]) ring.push_back(q);
            if (!on[k].empty()) { ++cut_edges; the_edge = k; }
        }
        if (cut_edges == 1) {   // apex: the corner opposite; the edge's points between its two corners
            const Pt apex = corner(tr, (the_edge + 2) % 3);
            std::vector<Pt> run{corner(tr, the_edge)};
            for (const auto &[s, q] : on[the_edge]) run.push_back(q);
            run.push_back(corner(tr, (the_edge + 1) % 3));
            for (size_t r = 0; r + 1 < run.size(); ++r) {
                HiresTri o = tr;
                put(o, 0, run[r]); put(o, 1, run[r + 1]); put(o, 2, apex);   // (the winding: edge a->b, then the corner after)
                _tj_out.push_back(o);
                ++pieces;
            }
        } else {
            Pt m{};
            float sw = 0;
            for (int k = 0; k < 3; ++k) {
                const Pt c = corner(tr, k);
                m.x += c.x * c.w; m.y += c.y * c.w; m.z += c.z * c.w; sw += c.w;
                m.u += c.u / 3; m.v += c.v / 3; m.ex += c.ex / 3; m.ey += c.ey / 3; m.ez += c.ez / 3;
                m.nx += c.nx / 3; m.ny += c.ny / 3; m.nz += c.nz / 3;
            }
            m.x /= sw; m.y /= sw; m.z /= sw; m.w = sw / 3;
            uint32_t mc = 0;
            for (int sh = 0; sh < 32; sh += 8) {
                float a = 0;
                for (int k = 0; k < 3; ++k) a += (float)((tr.color[k] >> sh) & 0xFF) / 3;
                mc |= (uint32_t)(a + 0.5f) << sh;
            }
            m.c = mc;
            for (size_t r = 0; r < ring.size(); ++r) {
                HiresTri o = tr;
                put(o, 0, ring[r]); put(o, 1, ring[(r + 1) % ring.size()]); put(o, 2, m);
                _tj_out.push_back(o);
                ++pieces;
            }
        }
        // (the last stretch: from the last point back to corner 0 closes along edge 2 -- no area)
        ++split;
    }
    if (trace && hp->frame % 30 == 0) {
        int tot = 0, no_id = 0, lit = 0, trans = 0, cutp = 0;
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t pa = t[i].polyattr; ++tot;
            if (!t[i].ident) ++no_id; else if (t[i].part) ++cutp; else if (pa & 0xF) ++lit; else if (((pa >> 16) & 31) != 31 || ((pa >> 4) & 3) == 3) ++trans;
        }
        std::fprintf(stderr, "tj %u: %d triangles: %d no identity, %d near-plane pieces, %d lit, %d see-through\n", hp->frame, tot, no_id, cutp, lit, trans);
    }
    if (trace && hp->frame % 30 == 0)
        std::fprintf(stderr, "tj %u: stage %u, %zu scenery triangles searched, %zu corners on edges known (%zu new), %zu triangles split into %zu\n", hp->frame,
                     hp->sublevel, _tj_seen.size(), [&] { size_t m = 0; for (auto &kv : _tj_hits) m += kv.second.size(); return m; }(), found, split, pieces);
    if (!split) return;
    *tp = _tj_out.data();
    *countp = (uint32_t)_tj_out.size();
}

// One place for every shared corner, as drawn: corners of different triangles at the same point
// (in the eye, within 1/100 unit) all take one screen place -- a whole triangle's where there is
// one. In the DS's own frames they agree already; DS-exact's in-between pictures and camera lead
// rebuild some triangles another way (a neighbour's near-plane pieces re-cut from a carried copy of
// its whole), and the same corner came out a fraction of a DS pixel apart (SM64DS_NEARMISS_TRACE:
// 0.13, ~1.6 pixels at full screen) -- a crack of sky along the path, the sun through walls'
// shadows, at DS-exact 60 and 120 only. Opaque, drawn triangles; SM64DS_NO_CORNER_WELD off.
bool weld_corners(const HiresTri *t, uint32_t tri_count, uint32_t frame, std::vector<HiresTri> &out) {
    static const bool off = std::getenv("SM64DS_NO_CORNER_WELD") != nullptr;
    if (off || !tri_count) return false;
    auto solid = [](const HiresTri &q) { return ((q.polyattr >> 16) & 31) == 31 && ((q.polyattr >> 4) & 3) != 3 && q.w[0] > 0 && q.w[1] > 0 && q.w[2] > 0; };
    constexpr float TOL = 0.08f, CS = 0.125f;   // (eye units: a corner's own drift in DS-exact's rebuilds is ~0.05)
    auto cell_of = [](float v) { return ifloor(v / CS); };
    auto key = [](int64_t x, int64_t y, int64_t z) { return (uint64_t)(x & 0x1FFFFF) | (uint64_t)(y & 0x1FFFFF) << 21 | (uint64_t)(z & 0x1FFFFF) << 42; };
    // (flat: the corners sorted by cell, and an open table from a cell to its run -- the map of small vectors and
    //  the per-corner map it was cost 3.5 ms a picture in Whomp's Fortress. Each corner's answer depends only on
    //  the corners about it, so the result is the same)
    // (grouped by cell with a count and a fill, not sorted: nothing reads the order within a cell -- the choice below
    //  has its own tie-break -- and the sort was ~0.5 ms of it)
    struct Slot { uint64_t key; uint32_t begin, end; };
    struct Scratch { std::vector<uint32_t> own, ent, ent_slot; std::vector<Slot> table; };
    thread_local Scratch scratch;   // (kept between pictures; by reference: its name is a call each time in MinGW's way)
    Scratch &kept = scratch;
    auto &own = kept.own, &ent = kept.ent, &ent_slot = kept.ent_slot;   // (the corners in triangle order; grouped by cell; each one's cell)
    own.clear(); ent_slot.clear();
    own.reserve(tri_count * 3); ent_slot.reserve(tri_count * 3);
    for (uint32_t i = 0; i < tri_count; ++i)
        if (solid(t[i])) for (int k = 0; k < 3; ++k) own.push_back(i << 2 | (uint32_t)k);
    size_t cap = 16;
    while (cap < own.size() * 2) cap <<= 1;
    std::vector<Slot> &table = kept.table;
    table.assign(cap, Slot{~0ull, 0, 0});
    for (const uint32_t ci : own) {
        const HiresTri &Q = t[ci >> 2];
        const int qk = (int)(ci & 3);
        const uint64_t k = key(cell_of(Q.ex[qk]), cell_of(Q.ey[qk]), cell_of(Q.ez[qk]));
        size_t h = (size_t)((k * 0x9E3779B97F4A7C15ull) >> 20) & (cap - 1);
        while (table[h].key != ~0ull && table[h].key != k) h = (h + 1) & (cap - 1);
        table[h].key = k;
        ++table[h].end;   // (a count for now)
        ent_slot.push_back((uint32_t)h);
    }
    uint32_t at = 0;
    for (Slot &sl : table)
        if (sl.key != ~0ull) { sl.begin = at; at += sl.end; sl.end = sl.begin; }
    ent.resize(own.size());
    for (size_t j = 0; j < own.size(); ++j) ent[table[ent_slot[j]].end++] = own[j];
    // each corner takes the first corner within TOL of it that a whole triangle has (else the first
    // met), searching its cell and the 26 about it; one that is itself a target stays
    // (the corners shared out among the cores: each one's answer is its own, and each moves a different corner --
    //  the pieces' lists joined in order, the same as one pass)
    // (plain pointers into the blocks: the scratch arrays are this thread's own, and a block copies C++ objects)
    constexpr size_t kChunks = 8;
    std::array<std::vector<std::array<uint32_t, 3>>, kChunks> snaps;
    auto *const snaps_p = snaps.data();
    const uint32_t *const ent_p = ent.data(), *const own_p = own.data();
    const size_t ent_n = own.size();
    const Slot *const table_p = table.data();
    const size_t cap_mask = cap - 1;
    const size_t per = (ent_n + kChunks - 1) / kChunks;
    auto slot_at = [table_p, cap_mask](uint64_t k) -> const Slot & {
        size_t h = (size_t)((k * 0x9E3779B97F4A7C15ull) >> 20) & cap_mask;
        while (table_p[h].key != ~0ull && table_p[h].key != k) h = (h + 1) & cap_mask;
        return table_p[h];
    };
    plat::tasks().parallel_for(kChunks, [&](size_t chunk) {
    auto &snap = snaps_p[chunk];
    for (size_t ei = chunk * per; ei < std::min(ent_n, (chunk + 1) * per); ++ei) {
        const uint32_t ci = own_p[ei];
        const HiresTri &Q = t[ci >> 2];
        const int qk = (int)(ci & 3);
        const int64_t gx = cell_of(Q.ex[qk]), gy = cell_of(Q.ey[qk]), gz = cell_of(Q.ez[qk]);
        uint32_t best = UINT32_MAX;
        bool best_whole = false;
        // (a neighbour cell only if it reaches within TOL of the corner: twelve of the 27, as a rule)
        constexpr float NEAR = TOL + 0.001f;
        const float off[3] = {Q.ex[qk] - (float)gx * CS, Q.ey[qk] - (float)gy * CS, Q.ez[qk] - (float)gz * CS};
        int lo[3], hi[3];
        for (int a = 0; a < 3; ++a) { lo[a] = off[a] > NEAR ? 0 : -1; hi[a] = CS - off[a] > NEAR ? 0 : 1; }
        for (int dx = lo[0]; dx <= hi[0]; ++dx) for (int dy = lo[1]; dy <= hi[1]; ++dy) for (int dz = lo[2]; dz <= hi[2]; ++dz) {
            const Slot &sl = slot_at(key(gx + dx, gy + dy, gz + dz));
            if (sl.key == ~0ull) continue;
            for (uint32_t q = sl.begin; q < sl.end; ++q) {
                const uint32_t cj = ent_p[q];
                if (cj == ci) continue;
                const HiresTri &P = t[cj >> 2];
                const int pk = (int)(cj & 3);
                if (fhyp(Q.ex[qk] - P.ex[pk], fhyp(Q.ey[qk] - P.ey[pk], Q.ez[qk] - P.ez[pk])) > TOL) continue;
                if (fhyp(Q.x[qk] - P.x[pk], Q.y[qk] - P.y[pk]) > 1.0f) continue;   // (a crack is under a pixel)
                const bool whole = !P.part;
                if (best == UINT32_MAX || (whole && !best_whole) || (whole == best_whole && cj < best)) { best = cj; best_whole = whole; }
            }
        }
        // the group's one place: the lowest whole corner (else the lowest), itself included
        const bool self_whole = !Q.part;
        if (best == UINT32_MAX || (self_whole && !best_whole) || (self_whole == best_whole && ci < best)) continue;   // (it is the place)
        const HiresTri &P = t[best >> 2];
        const int pk = (int)(best & 3);
        if (Q.x[qk] == P.x[pk] && Q.y[qk] == P.y[pk] && Q.z[qk] == P.z[pk] && Q.w[qk] == P.w[pk]) continue;
        snap.push_back({ci >> 2, (uint32_t)qk, best});
    }
    }, plat::Priority::interactive);
    std::vector<std::array<uint32_t, 3>> snap;
    for (auto &sv : snaps) snap.insert(snap.end(), sv.begin(), sv.end());
    static const bool wtr = std::getenv("SM64DS_NEARMISS_TRACE") != nullptr;
    if (wtr) std::fprintf(stderr, "corner weld %u: %zu corners moved to their shared place\n", frame, snap.size());
    if (snap.empty()) return false;
    out.assign(t, t + tri_count);
    for (const auto &sn : snap) {
        HiresTri &Q = out[sn[0]];
        const HiresTri &P = t[sn[2] >> 2];
        const int qk = (int)sn[1], pk = (int)(sn[2] & 3);
        Q.x[qk] = P.x[pk]; Q.y[qk] = P.y[pk]; Q.z[qk] = P.z[pk]; Q.w[qk] = P.w[pk];
        Q.ex[qk] = P.ex[pk]; Q.ey[qk] = P.ey[pk]; Q.ez[qk] = P.ez[pk];
    }
    return true;
}

}  // namespace scene
