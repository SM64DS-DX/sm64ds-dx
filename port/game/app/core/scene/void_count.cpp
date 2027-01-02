// What the frame's flat triangles leave uncovered, coarsely (a 32 x 18 grid of the view), each half -- and in a band just
// past each side (MG cells, ~20% of the half): the void about to come into view as the camera turns, read before it shows
// (the triangles past the edges are drawn too, the GPU clips them). The renderers' count_void, on every picture indoors.
//
// Only which cells are covered counts, not by what: each triangle is laid on both grids in the one pass, and the pass ends
// with the last open cell -- in a room with no edge in view, soon after it has begun.
#include "core/scene/void_count.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "core/scene/frame_scene.h"

namespace scene {
namespace {
constexpr int GW = 32, GH = 18, MG = 6;

// one grid: its cells covered so far, and how many are open still
template <int W> struct Grid {
    uint8_t on[GH][W] = {};
    int open = 0;
    // (x, y): the corners on it. skip0..skip1: the columns left out (the margins' grid: the view's own)
    void lay(const float *sx, const float *sy, int skip0, int skip1) {
        const float left = std::min({sx[0], sx[1], sx[2]}), right = std::max({sx[0], sx[1], sx[2]});
        const float top = std::min({sy[0], sy[1], sy[2]}), foot = std::max({sy[0], sy[1], sy[2]});
        if (!(right >= 0 && left < W && foot >= 0 && top < GH)) return;
        const float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]);
        if (std::fabs(area) < 1e-6f) return;
        const int x0 = left <= 0 ? 0 : (int)left, x1 = right >= W ? W - 1 : (int)right;
        const int y0 = top <= 0 ? 0 : (int)top, y1 = foot >= GH ? GH - 1 : (int)foot;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                if (x >= skip0 && x < skip1) { x = skip1 - 1; continue; }
                if (on[y][x]) continue;
                const float px = x + 0.5f, py = y + 0.5f;
                const float w0 = ((sx[1] - px) * (sy[2] - py) - (sy[1] - py) * (sx[2] - px)) / area;
                const float w1 = ((sx[2] - px) * (sy[0] - py) - (sy[2] - py) * (sx[0] - px)) / area;
                if (w0 >= 0 && w1 >= 0 && w0 + w1 <= 1) { on[y][x] = 1; --open; }
            }
    }
};
}  // namespace

VoidCells void_cells(const FrameScene &fs) {
    Grid<GW> view;
    Grid<GW + 2 * MG> band;
    view.open = GW * GH;
    band.open = 2 * MG * GH;
    auto lay = [&](const V3 *const *tv) {   // -> whether any cell is open still
        float vx[3], bx[3], sy[3];
        for (int k = 0; k < 3; ++k) {
            const V3 &q = *tv[k];
            if (q.clip[3] <= 1e-4f) return true;
            vx[k] = (q.clip[0] / q.clip[3] * 0.5f + 0.5f) * GW;
            bx[k] = (q.clip[0] / q.clip[3] * 0.5f + 0.5f) * GW + MG;
            sy[k] = (0.5f - q.clip[1] / q.clip[3] * 0.5f) * GH;
        }
        if (view.open) view.lay(vx, sy, -1, -1);
        if (band.open) band.lay(bx, sy, MG, GW + MG);
        return view.open || band.open;
    };
    auto all = [&] {
        // every triangle of the frame, its three corners: the flat ones three by three (a rounded triangle's slots: its
        // flat corners -- the GPU makes the pieces); a batch drawn by index (the solid fences) by its indices, its own
        // run of vertices stepped over
        std::vector<std::array<uint32_t, 4>> runs;   // (those batches: first, nverts, ifirst, count -- in order)
        for (const Batch &b : fs.batches) if (b.ifirst >= 0 && b.nverts) runs.push_back({b.first, b.nverts, (uint32_t)b.ifirst, b.count});
        std::sort(runs.begin(), runs.end());
        const V3 *tv3[3];
        // (the fences' vertices after verts: their own lists, FrameScene::vert_at)
        const size_t nall = fs.vert_count(), nflat = fs.verts.size();
        for (size_t t = 0, pi = 0, ri = 0; t + 2 < nall; t += 3) {
            while (ri < runs.size() && runs[ri][0] < t) ++ri;
            if (ri < runs.size() && t == runs[ri][0]) { t += runs[ri][1] - 3; ++ri; continue; }
            const V3 *tv = t + 2 < nflat ? &fs.verts[t] : nullptr;
            if (!tv) {   // (a fence list's: three in one list -- each a whole number of threes)
                for (int k = 0; k < 3; ++k) tv3[k] = &fs.vert_at(t + k);
                if (!lay(tv3)) return;
                continue;
            }
            if (pi < fs.patches.size() && t == fs.patches[pi].slot) { tv = fs.patches[pi].c; t += 24; ++pi; }
            for (int k = 0; k < 3; ++k) tv3[k] = tv + k;
            if (!lay(tv3)) return;
        }
        for (const auto &r : runs)
            for (uint32_t q = 0; q + 2 < r[3]; q += 3) {
                for (int k = 0; k < 3; ++k) tv3[k] = &fs.vert_at(r[0] + fs.indices[r[2] + q + k]);
                if (!lay(tv3)) return;
            }
    };
    all();
    VoidCells c;
    for (int y = 0; y < GH; ++y) {
        for (int x = 0; x < GW; ++x) if (!view.on[y][x]) ++(x < GW / 2 ? c.left : c.right);
        for (int x = 0; x < MG; ++x) { c.past_left += !band.on[y][x]; c.past_right += !band.on[y][GW + MG + x]; }
    }
    return c;
}
}  // namespace scene
