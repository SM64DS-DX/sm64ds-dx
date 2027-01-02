// Reflections: Screen space -- the colours a ray meets off the screen (reflect_env.h).
#include "core/scene/reflect_env.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "platform/platform.h"

namespace scene {

// One triangle's part: its colour as lit, its weight, and which way it faces
namespace {
struct Part { double rgb[3], w; float n[3]; };   // (w 0: none)
}

void reflect_env(const float *verts, const uint32_t *cols, uint32_t n, const float cam[3], const float *light, float out[7][4]) {
    // (across the cores -- on one, a third of a picture's drawing in the castle's hall: first each triangle's own part,
    //  in runs; then the sums, an axis a core, each adding its triangles in the list's order, so that the cores that
    //  happen to share the work never change the last digit)
    constexpr uint32_t kRun = 1024;
    thread_local std::vector<Part> kept;
    kept.resize(n);
    Part *const parts = kept.data();
    plat::tasks().parallel_for((n + kRun - 1) / kRun, [=](size_t run) {
        for (uint32_t t = (uint32_t)run * kRun, end = std::min(n, t + kRun); t < end; ++t) {
            Part &p = parts[t];
            p.w = 0;
            const float *v = verts + (size_t)t * 9;
            const float e1[3] = {v[3] - v[0], v[4] - v[1], v[5] - v[2]}, e2[3] = {v[6] - v[0], v[7] - v[1], v[8] - v[2]};
            float nx = e1[1] * e2[2] - e1[2] * e2[1], ny = e1[2] * e2[0] - e1[0] * e2[2], nz = e1[0] * e2[1] - e1[1] * e2[0];
            const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (!(len > 1e-6f)) continue;
            const float area = 0.5f * len;
            nx /= len; ny /= len; nz /= len;
            const float c[3] = {(v[0] + v[3] + v[6]) / 3 - cam[0], (v[1] + v[4] + v[7]) / 3 - cam[1], (v[2] + v[5] + v[8]) / 3 - cam[2]};
            if (nx * c[0] + ny * c[1] + nz * c[2] > 0) { nx = -nx; ny = -ny; nz = -nz; }   // (the side toward the camera)
            const float d2 = c[0] * c[0] + c[1] * c[1] + c[2] * c[2];
            p.w = area / (1.0 + d2 / (600.0 * 600.0));   // (the room about the camera counts most)
            const uint32_t k = cols[t];
            float lit = 1.0f;   // (as the traced one lights a hit triangle: the sun's side brighter)
            if (light) lit = 0.7f + 0.45f * std::max(0.0f, nx * light[0] + ny * light[1] + nz * light[2]);
            p.rgb[0] = ((k >> 16) & 255) / 255.0 * lit; p.rgb[1] = ((k >> 8) & 255) / 255.0 * lit; p.rgb[2] = (k & 255) / 255.0 * lit;
            p.n[0] = nx; p.n[1] = ny; p.n[2] = nz;
        }
    }, plat::Priority::interactive);
    double acc[7][4] = {};
    double (*const sums)[4] = acc;
    plat::tasks().parallel_for(4, [=](size_t axis) {   // x, y, z: both ways; 3: all of them
        double a[2][4] = {};
        for (uint32_t t = 0; t < n; ++t) {
            const Part &p = parts[t];
            const int way = axis < 3 && p.n[axis] < 0;
            const double wb = axis < 3 ? p.w * (way ? -p.n[axis] : std::max(p.n[axis], 0.0f)) : p.w;   // (its area as a ray along that axis meets it)
            if (!(p.w > 0) || !(wb > 0)) continue;
            for (int i = 0; i < 3; ++i) a[way][i] += p.rgb[i] * wb;
            a[way][3] += wb;
        }
        std::copy(a[0], a[0] + 4, sums[axis * 2]);
        if (axis < 3) std::copy(a[1], a[1] + 4, sums[axis * 2 + 1]);
    }, plat::Priority::interactive);
    // w: each way's share of the whole (a ray meets one way's faces in proportion to their area across it)
    const double all = acc[6][3];
    for (int b = 0; b < 7; ++b) {
        const bool have = acc[b][3] > 1e-3 && all > 1e-3;
        for (int i = 0; i < 3; ++i) out[b][i] = have ? (float)(acc[b][i] / acc[b][3]) : 0.0f;
        out[b][3] = have ? (b < 6 ? (float)(acc[b][3] / all) : 1.0f) : 0.0f;
    }
}

}  // namespace scene
