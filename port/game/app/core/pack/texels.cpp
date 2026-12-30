// Texels (core/pack/pack.h): cut-out smoothing, edge bleeding, premultiplying, and the textures' content key.
#include "core/pack/pack.h"

#include <algorithm>
#include <cmath>

namespace pack {

// Filtering samples transparent texels' colour at cut-out edges (a green rim
// round the castle's windows), so each clear texel takes an opaque
// neighbour's colour, spreading a few texels out; alpha is untouched.
// An upscaled cut-out texture whose alpha is still all-or-nothing (its
// outline the original's texel steps, enlarged): the colour spread into the
// clear texels, then the alpha blurred by about half an original texel, so
// the half-coverage cut follows a smooth line -- stairs become slopes,
// corners round. Premultiplied BGRA in and out; untouched if the alpha
// already has soft edges.
void smooth_cutout(std::vector<uint32_t> &px, uint32_t w, uint32_t h, uint32_t scale) {
    if (scale < 2) return;
    const size_t n = (size_t)w * h;
    for (size_t i = 0; i < n; ++i) {
        const uint32_t a = px[i] >> 24;
        if (a != 0 && a != 255) return;
    }
    std::vector<uint32_t> col(px);          // opaque texels are exact (alpha 255)
    std::vector<uint8_t> known(n);
    for (size_t i = 0; i < n; ++i) known[i] = (px[i] >> 24) != 0;
    for (uint32_t pass = 0; pass < scale * 2; ++pass) {   // grow the colour outward
        std::vector<uint8_t> next(known);
        for (uint32_t y = 0; y < h; ++y)
            for (uint32_t x = 0; x < w; ++x) {
                const size_t i = (size_t)y * w + x;
                if (known[i]) continue;
                uint32_t r = 0, g = 0, b = 0, k = 0;
                const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                for (int d = 0; d < 4; ++d) {
                    const int xx = (int)x + dx[d], yy = (int)y + dy[d];
                    if (xx < 0 || yy < 0 || xx >= (int)w || yy >= (int)h) continue;
                    const size_t j = (size_t)yy * w + xx;
                    if (!known[j]) continue;
                    r += (col[j] >> 16) & 255; g += (col[j] >> 8) & 255; b += col[j] & 255; ++k;
                }
                if (!k) continue;
                col[i] = (r / k) << 16 | (g / k) << 8 | (b / k);
                next[i] = 1;
            }
        known.swap(next);
    }
    const float sigma = 0.5f * scale;
    const int rad = (int)std::ceil(sigma * 2);
    std::vector<float> wt(rad * 2 + 1);
    float sum = 0;
    for (int k = -rad; k <= rad; ++k) sum += wt[k + rad] = std::exp(-0.5f * k * k / (sigma * sigma));
    for (float &v : wt) v /= sum;
    std::vector<float> a(n), t(n);
    for (size_t i = 0; i < n; ++i) a[i] = (px[i] >> 24) / 255.0f;
    for (uint32_t y = 0; y < h; ++y)   // separable, clamped at the borders
        for (uint32_t x = 0; x < w; ++x) {
            float v = 0;
            for (int k = -rad; k <= rad; ++k) v += wt[k + rad] * a[(size_t)y * w + std::clamp((int)x + k, 0, (int)w - 1)];
            t[(size_t)y * w + x] = v;
        }
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            float v = 0;
            for (int k = -rad; k <= rad; ++k) v += wt[k + rad] * t[(size_t)std::clamp((int)y + k, 0, (int)h - 1) * w + x];
            a[(size_t)y * w + x] = v;
        }
    for (size_t i = 0; i < n; ++i) {
        const uint32_t al = (uint32_t)std::lround(std::clamp(a[i], 0.0f, 1.0f) * 255);
        const uint32_t c = col[i];
        const uint32_t r = ((c >> 16) & 255) * al / 255, g = ((c >> 8) & 255) * al / 255, b = (c & 255) * al / 255;
        px[i] = al << 24 | r << 16 | g << 8 | b;
    }
}

std::vector<uint32_t> bleed_edges(const uint32_t *argb, uint32_t w, uint32_t h) {
    std::vector<uint32_t> px(argb, argb + w * h);
    std::vector<uint8_t> filled(w * h);
    for (uint32_t i = 0; i < w * h; ++i) filled[i] = (px[i] >> 24) != 0;   // opaque texels are the sources
    std::vector<uint32_t> add;
    for (int pass = 0; pass < 4; ++pass) {
        add.clear();
        for (uint32_t y = 0; y < h; ++y)
            for (uint32_t x = 0; x < w; ++x) {
                const uint32_t i = y * w + x;
                if (filled[i]) continue;
                uint32_t r = 0, g = 0, b = 0, n = 0;
                const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                for (int k = 0; k < 4; ++k) {
                    const int nx = (int)x + dx[k], ny = (int)y + dy[k];
                    if (nx < 0 || ny < 0 || nx >= (int)w || ny >= (int)h || !filled[ny * w + nx]) continue;
                    const uint32_t c = px[ny * w + nx];
                    r += (c >> 16) & 0xFF; g += (c >> 8) & 0xFF; b += c & 0xFF; ++n;
                }
                if (n) {
                    px[i] = (px[i] & 0xFF000000u) | ((r / n) << 16) | ((g / n) << 8) | (b / n);
                    add.push_back(i);
                }
            }
        if (add.empty()) break;
        for (uint32_t i : add) filled[i] = 1;
    }
    return px;
}

// Colour times alpha, so filtering weighs each texel by its opacity: a nearly
// clear green rim texel (the castle windows' A3I5 edges) no longer tints the
// edge; tri_fs divides it back out.
void premultiply(std::vector<uint32_t> &px) {
    for (uint32_t &c : px) {
        const uint32_t a = c >> 24;
        const uint32_t r = ((c >> 16) & 0xFF) * a / 255, g = ((c >> 8) & 0xFF) * a / 255, b = (c & 0xFF) * a / 255;
        c = (a << 24) | (r << 16) | (g << 8) | b;
    }
}

uint64_t texture_key(const uint32_t *argb, uint32_t w, uint32_t h) {
    uint64_t k = 0xcbf29ce484222325ull;
    for (uint32_t i = 0; i < w * h; ++i) {
        const uint32_t c = argb[i];
        const uint8_t a = c >> 24;
        const uint8_t b4[4] = {a ? (uint8_t)(c >> 16) : (uint8_t)0, a ? (uint8_t)(c >> 8) : (uint8_t)0,
                               a ? (uint8_t)c : (uint8_t)0, a};
        for (uint8_t v : b4) { k ^= v; k *= 0x100000001b3ull; }
    }
    return k;
}

}  // namespace pack
