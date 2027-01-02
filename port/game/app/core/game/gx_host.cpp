// The 3D layer at the DS's own size filled by the host (ntr::gx_render_host): the guest's own code (ntr/gx_raster.h) built
// natively, in bands of lines on all cores. In the guest, one thread, it was a third of every picture's making in play.
// The 2D engines compose with it; the 3D on show is the renderer's.

#include <cstddef>
#include <vector>

#include "ntr/gx_raster.h"
#include "platform/platform.h"   // plat::tasks

namespace {
// ntr::GxTriangle (ntr/gx.h) as it lies in the guest's memory, its pointer 32-bit
struct Tri {
    struct { float x, y, z, w, u, v; uint32_t color; float ex, ey, ez, nx, ny, nz; uint32_t src; } v[3];
    uint32_t tex;
    int32_t tw, th;
    alignas(8) uint64_t tex_key;
    uint32_t teximage, polyattr, dif, amb, emi, ident, part, vp;
};
static_assert(sizeof(Tri) == 224 && offsetof(Tri, tex) == 168 && offsetof(Tri, teximage) == 192);
}  // namespace

void gx_host_fill(uint8_t *base, uint32_t tris, uint32_t n, uint32_t to) {
    using namespace ntr;
    static std::vector<GxOrdered<Tri>> order;
    static GxDepth depth;
    gx_order(reinterpret_cast<const Tri *>(base + tris), n, order);
    Framebuffer &fb = *reinterpret_cast<Framebuffer *>(base + to);
    constexpr int kBands = 16;   // (more than the cores: a band of sky is soon done)
    plat::tasks().parallel_for(kBands, [&](size_t i) {
        const int y0 = SCREEN_H * (int)i / kBands, y1 = SCREEN_H * ((int)i + 1) / kBands;
        depth.clear(y0, y1);
        for (const auto &[t, group] : order) gx_fill(*t, group, t->tex ? reinterpret_cast<const uint32_t *>(base + t->tex) : nullptr, fb, depth, y0, y1);
    }, plat::Priority::inherit);
}
