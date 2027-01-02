// The 3D layer's triangles filled at the DS's own size (gx.cpp's gx_render_frame): what the 2D engines compose with. Apart,
// so that the host can fill them too, in bands of lines on all cores (port/game/app/core/game/gx_host.cpp): both are this
// code, and every pixel comes out the same. A file with it is built without fused multiply-adds (-ffp-contract=off): the
// guest's wasm has none.
#ifndef NTR_GX_RASTER_H
#define NTR_GX_RASTER_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "ntr/ppu.h"

namespace ntr {

struct GxDepth {
    float z[SCREEN_H][SCREEN_W];
    // The polygon ID of the translucent polygon last drawn at each pixel (0xFF
    // none): the hardware draws no translucent pixel over one of its own ID, so
    // a fading model never shows its insides (Peach's crown inside her head).
    uint8_t id[SCREEN_H][SCREEN_W];
    uint8_t solid[SCREEN_H][SCREEN_W];     // the opaque polygon there (0xFF none)
    uint16_t marked[SCREEN_H][SCREEN_W];   // the shadow mask group that marked it (0 none)
    void clear(int y0, int y1) {
        for (int y = y0; y < y1; ++y)
            for (int x = 0; x < SCREEN_W; ++x) { z[y][x] = 1e30f; id[y][x] = solid[y][x] = 0xFF; marked[y][x] = 0; }
    }
};

// A float to an int as wasm does it (out of range: the nearest; not a number: 0), on any processor
inline int gx_int(float v) {
    if (v >= 2147483648.0f) return 2147483647;
    if (v >= -2147483648.0f) return static_cast<int>(v);
    return v != v ? 0 : -2147483647 - 1;
}

// The hardware renders opaque polygons first and translucent ones after
// (polygon alpha below 31, or an A3I5 / A5I3 texture), whatever order they
// were sent in; translucent polygons leave depth alone, so drawn in send
// order the moat's water was painted over by the opaque ground sent after it.
// Alpha 0 (wireframe) is not filled. only: one polygon ID alone (debugging), -1 all
//
// Shadow volumes (polygon mode 3). One of polygon ID 0 is a mask: nothing of it is drawn, it marks the pixels where
// it is *behind* what is there (the volume's far side, under the ground). The shadow polygons after it then draw only
// where marked and in front, and never on a pixel of their own ID (a player is not in their own shadow). A mask that
// follows anything else starts afresh: a mark counts only for its own group's number, counted here over the whole
// order, so that each band of lines knows it.
template <class Tri> bool gx_shadow(const Tri &t) { return ((t.polyattr >> 4) & 3) == 3; }
template <class Tri> bool gx_mask(const Tri &t) { return gx_shadow(t) && ((t.polyattr >> 24) & 63) == 0; }

template <class Tri> struct GxOrdered { const Tri *t; uint16_t group; };

template <class Tri> void gx_order(const Tri *tris, size_t n, std::vector<GxOrdered<Tri>> &order, long only = -1) {
    order.clear();
    order.reserve(n);
    uint16_t group = 1;   // (a shadow with no mask before it draws nothing)
    bool was_mask = false;
    for (int pass = 0; pass < 2; ++pass)
        for (size_t i = 0; i < n; ++i) {
            const Tri &t = tris[i];
            const unsigned fmt = (t.teximage >> 26) & 7, alpha = (t.polyattr >> 16) & 31;
            const bool translucent = alpha < 31 || gx_shadow(t) || (t.tex && (fmt == 1 || fmt == 6));
            if (translucent != (pass == 1)) continue;
            if (only >= 0 && static_cast<long>((t.polyattr >> 24) & 63) != only) continue;
            const bool mask = gx_mask(t);
            if (mask && !was_mask) ++group;
            was_mask = mask;
            if (alpha == 0) continue;
            order.push_back({&t, group});
        }
}

// One triangle, its lines y0..y1-1; group from gx_order; tex its texture's texels (GxTriangle::tex)
template <class Tri> void gx_fill(const Tri &t, uint16_t group, const uint32_t *tex, Framebuffer &fb, GxDepth &d, int y0, int y1) {
    const auto &a = t.v[0], &b = t.v[1], &c = t.v[2];
    const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (std::fabs(area) < 1e-6f) return;
    const uint8_t id = static_cast<uint8_t>((t.polyattr >> 24) & 63);
    const bool shadow = gx_shadow(t), mask = gx_mask(t);

    // Back-face culling. Without it the far side of a closed mesh can win the
    // depth test and draw *through* the near side -- which shows up as
    // mirrored texturing, because you are looking at the inside of the far
    // face. The ? block's question mark read backwards until this existed.
    // Screen Y is flipped relative to DS space, so a front face is clockwise
    // here. POLYGON_ATTR bit 7 draws front faces, bit 6 back faces
    // (particles and flat cut-outs set both).
    if (area > 0.0f ? !(t.polyattr & 0x40) : !(t.polyattr & 0x80)) return;

    int minx = gx_int(std::floor(std::fmin(a.x, std::fmin(b.x, c.x))));
    int maxx = gx_int(std::ceil(std::fmax(a.x, std::fmax(b.x, c.x))));
    int miny = gx_int(std::floor(std::fmin(a.y, std::fmin(b.y, c.y))));
    int maxy = gx_int(std::ceil(std::fmax(a.y, std::fmax(b.y, c.y))));
    if (minx < 0) minx = 0;
    if (miny < y0) miny = y0;
    if (maxx > SCREEN_W - 1) maxx = SCREEN_W - 1;
    if (maxy > y1 - 1) maxy = y1 - 1;

    for (int y = miny; y <= maxy; ++y) {
        for (int x = minx; x <= maxx; ++x) {
            const float px = x + 0.5f, py = y + 0.5f;
            float w0 = ((b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x)) / area;
            float w1 = ((c.x - b.x) * (py - b.y) - (c.y - b.y) * (px - b.x)) / area;
            float w2 = ((a.x - c.x) * (py - c.y) - (a.y - c.y) * (px - c.x)) / area;
            // Accept either winding; back-face culling is a POLYGON_ATTR job.
            if (!((w0 >= 0 && w1 >= 0 && w2 >= 0) || (w0 <= 0 && w1 <= 0 && w2 <= 0)))
                continue;
            const float l0 = w1, l1 = w2, l2 = w0;   // barycentric for a, b, c
            const float z = l0 * a.z + l1 * b.z + l2 * c.z;
            if (mask) {
                if (z >= d.z[y][x]) d.marked[y][x] = group;
                continue;
            }
            if (z >= d.z[y][x]) continue;
            if (shadow && (d.marked[y][x] != group || d.solid[y][x] == id)) continue;
            // Depth is written only after the texel passes the alpha test
            // below -- a transparent texel must not occlude what is behind it.
            // Texture first; the vertex colour modulates it. Texture
            // coordinates and colours are interpolated perspective-
            // correctly, as the hardware does: u/w, v/w and 1/w linearly
            // across the screen, divided back per pixel. (Linear u, v
            // stretched big near polygons -- a cliff in the castle grounds.)
            // An affine projection (w == 1, the viewer) is unchanged.
            const float iwa = a.w > 1e-6f ? 1.0f / a.w : 1.0f, iwb = b.w > 1e-6f ? 1.0f / b.w : 1.0f,
                        iwc = c.w > 1e-6f ? 1.0f / c.w : 1.0f;
            const float iw = l0 * iwa + l1 * iwb + l2 * iwc;
            const float p0 = l0 * iwa / iw, p1 = l1 * iwb / iw, p2 = l2 * iwc / iw;   // perspective weights
            uint32_t texel = 0xFFFFFFFFu;
            if (tex && t.tw > 0 && t.th > 0) {
                const float uu = p0 * a.u + p1 * b.u + p2 * c.u;
                const float vv = p0 * a.v + p1 * b.v + p2 * c.v;
                // TEXIMAGE_PARAM bits 16/17 repeat S/T (else clamp to
                // the edge), bits 18/19 mirror every other repeat
                auto address = [](int i, int n, bool repeat, bool flip) {
                    if (!repeat) return i < 0 ? 0 : (i >= n ? n - 1 : i);
                    if (flip) {
                        int m = i % (2 * n);
                        if (m < 0) m += 2 * n;
                        return m < n ? m : 2 * n - 1 - m;
                    }
                    int m = i % n;
                    return m < 0 ? m + n : m;
                };
                const int ui = address(gx_int(std::floor(uu)), t.tw, t.teximage & 0x10000, t.teximage & 0x40000);
                const int vi = address(gx_int(std::floor(vv)), t.th, t.teximage & 0x20000, t.teximage & 0x80000);
                texel = tex[vi * t.tw + ui];
                if ((texel >> 24) == 0) continue;      // transparent texel
            }

            // Round, do not truncate: barycentrics sum to 0.9999 rather than
            // exactly 1, and a truncating cast bands a flat surface 255/254.
            auto ch = [&](int sh) {
                const float v = p0 * ((a.color >> sh) & 0xFF)
                                + p1 * ((b.color >> sh) & 0xFF)
                                + p2 * ((c.color >> sh) & 0xFF);
                const float m = ((texel >> sh) & 0xFF) / 255.0f;
                const int i = gx_int(v * m + 0.5f);
                return static_cast<uint32_t>(i < 0 ? 0 : (i > 255 ? 255 : i));
            };
            // Polygon alpha (POLYGON_ATTR bits 16-20) times the texel's:
            // 31 is opaque; below it the polygon blends over what is there
            // and, like the hardware's translucent pass, leaves depth alone.
            const uint32_t pa = (t.polyattr >> 16) & 31;
            const uint32_t src = (ch(16) << 16) | (ch(8) << 8) | ch(0);
            const float alpha = (pa / 31.0f) * (((texel >> 24) & 0xFF) / 255.0f);
            if (alpha >= 0.999f && !shadow) {
                d.z[y][x] = z;
                d.solid[y][x] = id;
                fb.px[y][x] = 0xFF000000u | src;
            } else {
                if (d.id[y][x] == id) continue;
                d.id[y][x] = id;
                const uint32_t dst = fb.px[y][x];
                auto mix = [&](int sh) {
                    const float v = ((src >> sh) & 0xFF) * alpha + ((dst >> sh) & 0xFF) * (1.0f - alpha);
                    return static_cast<uint32_t>(v + 0.5f) & 0xFF;
                };
                const uint32_t da = dst >> 24, sa = static_cast<uint32_t>(alpha * 255.0f);
                fb.px[y][x] = ((da > sa ? da : sa) << 24) | (mix(16) << 16) | (mix(8) << 8) | mix(0);
            }
        }
    }
}

}  // namespace ntr

#endif  // NTR_GX_RASTER_H
