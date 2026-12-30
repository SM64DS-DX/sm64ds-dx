// Reflections: Screen space -- the colours a ray meets off the screen (reflect_env.h).
#include "core/scene/reflect_env.h"

#include <algorithm>
#include <cmath>

namespace scene {

void reflect_env(const float *verts, const uint32_t *cols, uint32_t n, const float cam[3], const float *light, float out[7][4]) {
    double acc[7][4] = {};
    for (uint32_t t = 0; t < n; ++t) {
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
        const double w = area / (1.0 + d2 / (600.0 * 600.0));   // (the room about the camera counts most)
        const uint32_t k = cols[t];
        float lit = 1.0f;   // (as the traced one lights a hit triangle: the sun's side brighter)
        if (light) lit = 0.7f + 0.45f * std::max(0.0f, nx * light[0] + ny * light[1] + nz * light[2]);
        const double rgb[3] = {((k >> 16) & 255) / 255.0 * lit, ((k >> 8) & 255) / 255.0 * lit, (k & 255) / 255.0 * lit};
        const float f[6] = {std::max(nx, 0.0f), std::max(-nx, 0.0f), std::max(ny, 0.0f), std::max(-ny, 0.0f), std::max(nz, 0.0f), std::max(-nz, 0.0f)};
        for (int b = 0; b < 7; ++b) {
            const double wb = b < 6 ? w * f[b] : w;   // (its area as a ray along that axis meets it)
            if (wb <= 0) continue;
            for (int i = 0; i < 3; ++i) acc[b][i] += rgb[i] * wb;
            acc[b][3] += wb;
        }
    }
    // w: each way's share of the whole (a ray meets one way's faces in proportion to their area across it)
    const double all = acc[6][3];
    for (int b = 0; b < 7; ++b) {
        const bool have = acc[b][3] > 1e-3 && all > 1e-3;
        for (int i = 0; i < 3; ++i) out[b][i] = have ? (float)(acc[b][i] / acc[b][3]) : 0.0f;
        out[b][3] = have ? (b < 6 ? (float)(acc[b][3] / all) : 1.0f) : 0.0f;
    }
}

}  // namespace scene
