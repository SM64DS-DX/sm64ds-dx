// The nearest point of a frame's 3D (nearest_w.h).
#include "core/scene/nearest_w.h"

#include <algorithm>

#include "core/scene/frame_scene.h"
#include "platform/platform.h"

namespace scene {

float nearest_w(const FrameScene &fs, float enough) {
    float wmin = 1e30f;
    // (the rounded models' nearest from their patches; the flat vertices' across the cores, each part of the list
    //  around the patches' slots -- one core walking every vertex was ~0.7 ms of every picture)
    for (const PnPatch &pp : fs.patches) if (pp.wlo > 0) wmin = std::min(wmin, pp.wlo);
    if (wmin > enough) {
        constexpr size_t kChunks = 8;
        const size_t nv = fs.verts.size(), np = fs.patches.size(), per = (nv + kChunks - 1) / kChunks;
        const PnPatch *pt = fs.patches.data();
        const V3 *vs = fs.verts.data();
        size_t edge[kChunks + 1];
        for (size_t c = 0; c <= kChunks; ++c) {   // (each part's start, moved past a patch it would split)
            size_t b = std::min(nv, c * per);
            const size_t i = std::upper_bound(pt, pt + np, b, [](size_t v, const PnPatch &p) { return v < p.slot; }) - pt;
            if (i > 0 && b < pt[i - 1].slot + 27) b = pt[i - 1].slot + 27;
            edge[c] = std::min(std::max(b, c ? edge[c - 1] : 0), nv);
        }
        edge[kChunks] = nv;
        float mins[kChunks];
        float *mp = mins;
        const size_t *ep = edge;
        plat::tasks().parallel_for(kChunks, [&](size_t c) {
            float m = 1e30f;
            size_t pi = std::lower_bound(pt, pt + np, ep[c], [](const PnPatch &p, size_t v) { return p.slot < v; }) - pt;
            for (size_t q = ep[c]; q < ep[c + 1]; ++q) {
                if (pi < np && q == pt[pi].slot) { q += 26; ++pi; continue; }
                if (vs[q].clip[3] > 0) { m = std::min(m, vs[q].clip[3]); if (m <= enough) break; }
            }
            mp[c] = m;
        }, plat::Priority::interactive);
        for (size_t c = 0; c < kChunks; ++c) wmin = std::min(wmin, mins[c]);
        for (int k = 0; k < 2; ++k)   // (the fences' own lists)
            for (uint32_t q = 0; q < fs.fence_vn[k]; ++q)
                if (const float w = fs.fence_out[k].verts[q].clip[3]; w > 0) wmin = std::min(wmin, w);
    }
    return wmin;
}

}  // namespace scene
