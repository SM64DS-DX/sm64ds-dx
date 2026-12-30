// The stained-glass windows' beams (shafts.h).
#include "core/scene/shafts.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace scene {

namespace {
struct Win { int key; float c0[3], n[3], e; std::vector<std::array<float, 3>> v; };   // a window: its texture, a point of it, its way, its size, its corners

// the triangles joined into windows
std::vector<Win> join_windows(const std::vector<float> &T) {
    std::vector<Win> ws;
    for (size_t i = 0; i + 10 <= T.size(); i += 10) {
        const float *a = &T[i], *b = &T[i + 3], *c = &T[i + 6];
        const float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        float nn[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        const float nl = std::sqrt(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
        if (nl < 1e-6f) continue;
        for (float &x : nn) x /= nl;
        const float cen[3] = {(a[0] + b[0] + c[0]) / 3, (a[1] + b[1] + c[1]) / 3, (a[2] + b[2] + c[2]) / 3};
        const float edge = std::sqrt(std::max(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2], e2[0] * e2[0] + e2[1] * e2[1] + e2[2] * e2[2]));
        Win *w = nullptr;   // (the same window: its texture, its plane, near its first piece)
        for (auto &x : ws)
            if (x.key == (int)T[i + 9] && std::fabs(x.n[0] * nn[0] + x.n[1] * nn[1] + x.n[2] * nn[2]) > 0.95f &&
                std::hypot(cen[0] - x.c0[0], std::hypot(cen[1] - x.c0[1], cen[2] - x.c0[2])) < 1.5f * std::max(edge, x.e)) { w = &x; break; }
        if (!w) { ws.push_back({(int)T[i + 9], {cen[0], cen[1], cen[2]}, {nn[0], nn[1], nn[2]}, edge, {}}); w = &ws.back(); }
        for (const float *p : {a, b, c}) w->v.push_back({p[0], p[1], p[2]});
    }
    return ws;
}
}  // namespace

// daylight slanting down into the room from each
int window_beams(const std::vector<float> &tris, const float up[3], uint32_t frame, float (*out)[5][4]) {
    int win_n = 0;
    for (const Win &w : join_windows(tris)) {
        if (win_n >= 6) break;
        float n[3] = {w.n[0], w.n[1], w.n[2]};
        if (n[0] * -w.c0[0] + n[1] * -w.c0[1] + n[2] * -w.c0[2] < 0) for (float &x : n) x = -x;   // (into the room: the camera's side)
        const float un = up[0] * n[0] + up[1] * n[1] + up[2] * n[2];
        float ax[3] = {up[0] - n[0] * un, up[1] - n[1] * un, up[2] - n[2] * un};
        const float al = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
        if (al < 0.2f) continue;   // (a window in a floor or ceiling: none)
        for (float &x : ax) x /= al;
        const float bx[3] = {n[1] * ax[2] - n[2] * ax[1], n[2] * ax[0] - n[0] * ax[2], n[0] * ax[1] - n[1] * ax[0]};
        float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f}, mid = 0;
        for (const auto &p : w.v) {
            const float r[3] = {p[0] - w.c0[0], p[1] - w.c0[1], p[2] - w.c0[2]};
            const float pa = r[0] * ax[0] + r[1] * ax[1] + r[2] * ax[2], pb = r[0] * bx[0] + r[1] * bx[1] + r[2] * bx[2];
            lo[0] = std::min(lo[0], pa); hi[0] = std::max(hi[0], pa); lo[1] = std::min(lo[1], pb); hi[1] = std::max(hi[1], pb);
            mid += r[0] * n[0] + r[1] * n[1] + r[2] * n[2];
        }
        mid /= (float)w.v.size();
        const float ha = (hi[0] - lo[0]) / 2, hb = (hi[1] - lo[1]) / 2;
        if (ha < 1e-3f || hb < 1e-3f) continue;
        float C[3], U[3], W[3], D[3];
        for (int k = 0; k < 3; ++k) {
            C[k] = w.c0[k] + ax[k] * (lo[0] + hi[0]) / 2 + bx[k] * (lo[1] + hi[1]) / 2 + n[k] * (mid + 0.5f);   // (just inside)
            U[k] = ax[k] * ha * 0.9f;   // (a little inside its edge: the frame)
            W[k] = bx[k] * hb * 0.9f;
            D[k] = n[k] * 0.8f - up[k];   // (down into the room, some 50 degrees)
        }
        const float dl = std::sqrt(D[0] * D[0] + D[1] * D[1] + D[2] * D[2]);
        for (float &x : D) x /= dl;
        // the inverse of [U W D] (columns): (a, b, s) = M (X - C)
        const float m[3][3] = {{U[0], W[0], D[0]}, {U[1], W[1], D[1]}, {U[2], W[2], D[2]}};
        const float det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                          m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
        if (std::fabs(det) < 1e-9f) continue;
        float inv[3][3];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) {
                const int r1 = (c + 1) % 3, r2 = (c + 2) % 3, c1 = (r + 1) % 3, c2 = (r + 2) % 3;
                inv[r][c] = (m[r1][c1] * m[r2][c2] - m[r1][c2] * m[r2][c1]) / det;
            }
        const float L = 5.0f * std::max(ha, hb);   // (the beam's reach, and how it fades down it)
        float (*o)[4] = out[win_n++];
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) o[r][c] = inv[r][c];
            o[r][3] = -(inv[r][0] * C[0] + inv[r][1] * C[1] + inv[r][2] * C[2]);
        }
        o[3][0] = D[0]; o[3][1] = D[1]; o[3][2] = D[2]; o[3][3] = L;
        o[4][0] = std::min(ha, hb) * 0.9f; o[4][1] = 0.7f * L; o[4][2] = o[4][3] = 0;
        if (static const bool tr = std::getenv("SM64DS_SHAFT_TRACE") != nullptr; tr)
            std::fprintf(stderr, "shaft %u: window %d at %.0f %.0f %.0f, half %.0f x %.0f, %zu corners\n", frame, w.key, C[0], C[1], C[2], ha, hb, w.v.size());
    }
    return win_n;
}

}  // namespace scene
