// (model_picture.h) A depth-buffered renderer of models::project's triangles, 3 x 3 samples a pixel
#include "core/scene/model_picture.h"

#include <algorithm>
#include <cmath>

namespace models {
namespace {
constexpr int kSamples = 3;   // (each way)

// a texture coordinate (a fraction of the texture) wrapped as its material says, in texels
int wrap(int i, int n, bool repeat, bool mirror) {
    if (!repeat) return std::clamp(i, 0, n - 1);
    if (!mirror) return ((i % n) + n) % n;
    i = ((i % (2 * n)) + 2 * n) % (2 * n);
    return i < n ? i : 2 * n - 1 - i;
}
// the texture there, its four nearest texels mixed (the see-through ones adding no colour): r, g, b, a in 0-1
void sample(const Material &m, float u, float v, float out[4]) {
    if (m.rgba.empty() || m.w <= 0 || m.h <= 0) { out[0] = out[1] = out[2] = out[3] = 1; return; }
    const float x = u * m.w - 0.5f, y = v * m.h - 0.5f;
    const int x0 = (int)std::floor(x), y0 = (int)std::floor(y);
    const float fx = x - x0, fy = y - y0;
    float c[3] = {0, 0, 0}, a = 0;
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) {
            const uint8_t *t = &m.rgba[((size_t)wrap(y0 + j, m.h, m.rt, m.ft) * m.w + wrap(x0 + i, m.w, m.rs, m.fs)) * 4];
            const float w = (i ? fx : 1 - fx) * (j ? fy : 1 - fy) * t[3] / 255.0f;
            for (int k = 0; k < 3; ++k) c[k] += w * t[k] / 255.0f;
            a += w;
        }
    for (int k = 0; k < 3; ++k) out[k] = a > 0 ? c[k] / a * m.gain[k] : 0;
    out[3] = a;
}
}  // namespace

std::vector<uint8_t> grown(const std::vector<uint8_t> &alpha, int w, int h, float radius) {
    // (only the shape's edge pixels can be the nearest: the rest of it stays as it is)
    std::vector<uint8_t> out = alpha;
    const int r = (int)std::ceil(radius) + 1;
    auto at = [&](int x, int y) { return x < 0 || y < 0 || x >= w || y >= h ? 0 : (int)alpha[(size_t)y * w + x]; };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            if (at(x, y) < 128 || (at(x - 1, y) >= 128 && at(x + 1, y) >= 128 && at(x, y - 1) >= 128 && at(x, y + 1) >= 128)) continue;
            for (int j = std::max(0, y - r); j <= std::min(h - 1, y + r); ++j)
                for (int i = std::max(0, x - r); i <= std::min(w - 1, x + r); ++i) {
                    const float d = std::sqrt((float)((i - x) * (i - x) + (j - y) * (j - y)));
                    const uint8_t v = (uint8_t)std::lround(std::clamp(radius + 0.5f - d, 0.0f, 1.0f) * 255);
                    uint8_t &o = out[(size_t)j * w + i];
                    o = std::max(o, v);
                }
        }
    return out;
}

Picture outlined(const Picture &p, int border) {
    if (p.empty() || border <= 0) return p;
    Picture o;
    o.w = p.w + 2 * (border + 1);
    o.h = p.h + 2 * (border + 1);
    std::vector<uint8_t> a((size_t)o.w * o.h, 0);
    for (int y = 0; y < p.h; ++y)
        for (int x = 0; x < p.w; ++x) a[(size_t)(y + border + 1) * o.w + x + border + 1] = p.rgba[((size_t)y * p.w + x) * 4 + 3];
    const std::vector<uint8_t> ring = grown(a, o.w, o.h, (float)border);
    o.rgba.assign((size_t)o.w * o.h * 4, 0);
    for (int y = 0; y < o.h; ++y)
        for (int x = 0; x < o.w; ++x) {
            const size_t i = (size_t)y * o.w + x;
            const int px = x - border - 1, py = y - border - 1;
            const uint8_t *s = px >= 0 && py >= 0 && px < p.w && py < p.h ? &p.rgba[((size_t)py * p.w + px) * 4] : nullptr;
            const float sa = s ? s[3] / 255.0f : 0, ra = ring[i] / 255.0f, oa = sa + ra * (1 - sa);
            for (int k = 0; k < 3 && s && oa > 0; ++k) o.rgba[i * 4 + k] = (uint8_t)std::lround(s[k] * sa / oa);   // (over black)
            o.rgba[i * 4 + 3] = (uint8_t)std::lround(oa * 255);
        }
    return o;
}

Picture picture(const std::vector<const Model *> &ms, double yaw, double pitch, double roll, int height, int border) {
    std::vector<const Material *> mats;
    for (const Model *m : ms) for (const Material &t : m->mats) mats.push_back(&t);
    View v;
    v.yaw = yaw; v.pitch = pitch; v.roll = roll;
    std::vector<MeshVert> t;
    project(ms, v, t);
    Picture out;
    if (t.size() < 3 || height <= 0) return out;
    float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
    for (const MeshVert &p : t) { x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); y0 = std::min(y0, p.y); y1 = std::max(y1, p.y); }
    if (y1 - y0 < 1e-6f) return out;
    const float k = height * kSamples / (y1 - y0);
    out.h = height;
    out.w = std::max(1, (int)std::ceil((x1 - x0) * k / kSamples));
    const int W = out.w * kSamples, H = out.h * kSamples;
    std::vector<float> depth((size_t)W * H, -1e30f);
    std::vector<float> col((size_t)W * H * 3, 0);
    // the light: from the upper left and the front, as the offline renders' (texture_tools/bmd_render.py lit)
    const float L[3] = {-0.45f / 0.945f, -0.55f / 0.945f, 0.70f / 0.945f};
    float hv[3] = {L[0], L[1], L[2] + 1};
    const float hl = std::sqrt(hv[0] * hv[0] + hv[1] * hv[1] + hv[2] * hv[2]);
    for (float &c : hv) c /= hl;
    for (size_t q = 0; q + 2 < t.size(); q += 3) {
        const MeshVert *p = &t[q];
        float X[3], Y[3];
        for (int i = 0; i < 3; ++i) { X[i] = (p[i].x - x0) * k; Y[i] = (p[i].y - y0) * k; }
        const float den = (Y[1] - Y[2]) * (X[0] - X[2]) + (X[2] - X[1]) * (Y[0] - Y[2]);
        if (std::fabs(den) < 1e-9f) continue;
        const Material &m = *mats[(size_t)p[0].mat];
        const int ix0 = std::max(0, (int)std::min({X[0], X[1], X[2]})), ix1 = std::min(W - 1, (int)std::max({X[0], X[1], X[2]}));
        const int iy0 = std::max(0, (int)std::min({Y[0], Y[1], Y[2]})), iy1 = std::min(H - 1, (int)std::max({Y[0], Y[1], Y[2]}));
        for (int y = iy0; y <= iy1; ++y)
            for (int x = ix0; x <= ix1; ++x) {
                const float px = x + 0.5f, py = y + 0.5f;
                const float a = ((Y[1] - Y[2]) * (px - X[2]) + (X[2] - X[1]) * (py - Y[2])) / den;
                const float b = ((Y[2] - Y[0]) * (px - X[2]) + (X[0] - X[2]) * (py - Y[2])) / den, c = 1 - a - b;
                if (a < -1e-5f || b < -1e-5f || c < -1e-5f) continue;
                const float z = a * p[0].z + b * p[1].z + c * p[2].z;
                const size_t at = (size_t)y * W + x;
                if (z <= depth[at]) continue;
                float s[4];
                sample(m, a * p[0].u + b * p[1].u + c * p[2].u, a * p[0].v + b * p[1].v + c * p[2].v, s);
                if (s[3] < 0.5f) continue;
                float n[3] = {a * p[0].nx + b * p[1].nx + c * p[2].nx, a * p[0].ny + b * p[1].ny + c * p[2].ny, a * p[0].nz + b * p[1].nz + c * p[2].nz};
                const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) + 1e-9f;
                const float lam = std::clamp((n[0] * L[0] + n[1] * L[1] + n[2] * L[2]) / nl, 0.0f, 1.0f);
                const float sp = 0.3f * std::pow(std::clamp((n[0] * hv[0] + n[1] * hv[1] + n[2] * hv[2]) / nl, 0.0f, 1.0f), 20.0f);
                const float vc[3] = {a * p[0].r + b * p[1].r + c * p[2].r, a * p[0].g + b * p[1].g + c * p[2].g, a * p[0].b + b * p[1].b + c * p[2].b};
                depth[at] = z;
                for (int i = 0; i < 3; ++i) col[at * 3 + i] = std::clamp(s[i] * vc[i] * (0.55f + 0.5f * lam) + sp, 0.0f, 1.0f);
            }
    }
    out.rgba.assign((size_t)out.w * out.h * 4, 0);
    for (int y = 0; y < out.h; ++y)
        for (int x = 0; x < out.w; ++x) {
            float c[3] = {0, 0, 0};
            int n = 0;
            for (int j = 0; j < kSamples; ++j)
                for (int i = 0; i < kSamples; ++i) {
                    const size_t at = (size_t)(y * kSamples + j) * W + x * kSamples + i;
                    if (depth[at] < -1e29f) continue;
                    ++n;
                    for (int q = 0; q < 3; ++q) c[q] += col[at * 3 + q];
                }
            uint8_t *o = &out.rgba[((size_t)y * out.w + x) * 4];
            for (int q = 0; q < 3 && n; ++q) o[q] = (uint8_t)std::lround(c[q] / n * 255);
            o[3] = (uint8_t)std::lround(255.0f * n / (kSamples * kSamples));
        }
    return outlined(out, border);
}
}  // namespace models
