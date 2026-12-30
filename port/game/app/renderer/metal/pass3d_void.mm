// The void past a room's edge, measured from the build's triangles: GameRenderer (Pass3DVoid).
#include "renderer/metal/pass3d.h"

@implementation GameRenderer (Pass3DVoid)

// The void past a room's edge (the camera keeps clear of it, the post's voidfill paints over it): what the frame's flat
// triangles leave uncovered. At the build's end (captureHandoff) -- the game reads it on its next step, and the hand-off
// may then still be running
// Two halves: countVoid reads this renderer's own build alone (its triangles, its picture) and may run on the build's
// core, beside the other pictures' builds (upload, uploadViews); measureVoid then hands the counts on -- the game's
// g_view_void_l/r of this picture's camera, the frames it has lasted, this picture's _void_paint -- on the game's thread.
// Each picture keeps its own history and steers its own camera, so their order no longer matters
- (void)countVoid {
    _void_counted = true;
    VoidCount &c = _void_n;
    c = VoidCount{};
    // (only where it is used -- indoors, in play: elsewhere every picture ran it over all its triangles for nothing)
    c.wanted = (_split_index ? _fs.view_indoors_here : g_view_indoors) && _hp.play && !_hp.in_painting && !_hp.cutscene;
    if (c.wanted) {   // what the frame's triangles leave uncovered, coarsely (a 32 x 18 grid of the view), each half
        // -- and in a band just past each side (MG cells, ~20% of the half): the void about to come into view
        // as the camera turns, read before it shows (the triangles past the edges are drawn too, the GPU clips them)
        constexpr int GW = 32, GH = 18, MG = 6;
        // every triangle of the frame, its three corners: the flat ones three by three (a rounded triangle's slots: its
        // flat corners -- the GPU makes the pieces); a batch drawn by index (the solid fences) by its indices, its own
        // run of vertices stepped over
        std::vector<std::array<uint32_t, 4>> runs;   // (those batches: first, nverts, ifirst, count -- in order)
        for (const Batch &b : _fs.batches) if (b.ifirst >= 0 && b.nverts) runs.push_back({b.first, b.nverts, (uint32_t)b.ifirst, b.count});
        std::sort(runs.begin(), runs.end());
        auto each_tri = [&](auto &&fn) {
            const V3 *tv3[3];
            // (the fences' vertices after verts: their own lists, FrameScene::vert_at)
            const size_t nall = _fs.vert_count(), nflat = _fs.verts.size();
            for (size_t t = 0, pi = 0, ri = 0; t + 2 < nall; t += 3) {
                while (ri < runs.size() && runs[ri][0] < t) ++ri;
                if (ri < runs.size() && t == runs[ri][0]) { t += runs[ri][1] - 3; ++ri; continue; }
                const V3 *tv = t + 2 < nflat ? &_fs.verts[t] : nullptr;
                if (!tv) {   // (a fence list's: three in one list -- each a whole number of threes)
                    for (int k = 0; k < 3; ++k) tv3[k] = &_fs.vert_at(t + k);
                    fn(tv3);
                    continue;
                }
                if (pi < _fs.patches.size() && t == _fs.patches[pi].slot) { tv = _fs.patches[pi].c; t += 24; ++pi; }
                for (int k = 0; k < 3; ++k) tv3[k] = tv + k;
                fn(tv3);
            }
            for (const auto &r : runs)
                for (uint32_t q = 0; q + 2 < r[3]; q += 3) {
                    for (int k = 0; k < 3; ++k) tv3[k] = &_fs.vert_at(r[0] + _fs.indices[r[2] + q + k]);
                    fn(tv3);
                }
        };
        uint8_t covx[GH][GW + 2 * MG];   // (its own: the pictures count beside each other)
        std::memset(covx, 0, sizeof covx);
        each_tri([&](const V3 *const *tv) {
            float sx[3], sy[3];
            bool ok = true;
            for (int k = 0; k < 3; ++k) {
                const V3 &q = *tv[k];
                if (q.clip[3] <= 1e-4f) { ok = false; break; }
                sx[k] = (q.clip[0] / q.clip[3] * 0.5f + 0.5f) * GW + MG;
                sy[k] = (0.5f - q.clip[1] / q.clip[3] * 0.5f) * GH;
            }
            if (!ok) return;
            const float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]);
            if (std::fabs(area) < 1e-6f) return;
            const int x0 = std::max(0, (int)std::floor(std::min({sx[0], sx[1], sx[2]}))), x1 = std::min(GW + 2 * MG - 1, (int)std::floor(std::max({sx[0], sx[1], sx[2]})));
            const int y0 = std::max(0, (int)std::floor(std::min({sy[0], sy[1], sy[2]}))), y1 = std::min(GH - 1, (int)std::floor(std::max({sy[0], sy[1], sy[2]})));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    if (covx[y][x] || (x >= MG && x < GW + MG)) continue;   // (the margins only: the view's own below)
                    const float px = x + 0.5f, py = y + 0.5f;
                    const float w0 = ((sx[1] - px) * (sy[2] - py) - (sy[1] - py) * (sx[2] - px)) / area;
                    const float w1 = ((sx[2] - px) * (sy[0] - py) - (sy[2] - py) * (sx[0] - px)) / area;
                    if (w0 >= 0 && w1 >= 0 && w0 + w1 <= 1) covx[y][x] = 1;
                }
        });
        int ml = 0, mr = 0;
        for (int y = 0; y < GH; ++y)
            for (int x = 0; x < MG; ++x) { ml += !covx[y][x]; mr += !covx[y][GW + MG + x]; }
        uint8_t cov[GH][GW];
        std::memset(cov, 0, sizeof cov);
        each_tri([&](const V3 *const *tv) {
            float sx[3], sy[3];
            bool ok = true;
            for (int k = 0; k < 3; ++k) {
                const V3 &q = *tv[k];
                if (q.clip[3] <= 1e-4f) { ok = false; break; }
                sx[k] = (q.clip[0] / q.clip[3] * 0.5f + 0.5f) * GW;
                sy[k] = (0.5f - q.clip[1] / q.clip[3] * 0.5f) * GH;
            }
            if (!ok) return;
            const float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]);
            if (std::fabs(area) < 1e-6f) return;
            const int x0 = std::max(0, (int)std::floor(std::min({sx[0], sx[1], sx[2]}))), x1 = std::min(GW - 1, (int)std::floor(std::max({sx[0], sx[1], sx[2]})));
            const int y0 = std::max(0, (int)std::floor(std::min({sy[0], sy[1], sy[2]}))), y1 = std::min(GH - 1, (int)std::floor(std::max({sy[0], sy[1], sy[2]})));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    if (cov[y][x]) continue;
                    const float px = x + 0.5f, py = y + 0.5f;
                    const float w0 = ((sx[1] - px) * (sy[2] - py) - (sy[1] - py) * (sx[2] - px)) / area;
                    const float w1 = ((sx[2] - px) * (sy[0] - py) - (sy[2] - py) * (sx[0] - px)) / area;
                    if (w0 >= 0 && w1 >= 0 && w0 + w1 <= 1) cov[y][x] = 1;
                }
        });
        int el = 0, er = 0;
        for (int y = 0; y < GH; ++y)
            for (int x = 0; x < GW; ++x)
                if (!cov[y][x]) (x < GW / 2 ? el : er)++;
        c.el = el; c.er = er; c.ml = ml; c.mr = mr;
    }
}

- (void)measureVoid {
    if (!_void_counted) [self countVoid];   // (counted already at its build's end, on the build's core: upload, uploadViews)
    _void_counted = false;
    VoidCount c = _void_n;
    // (debugging, SM64DS_VOID_FAKE="part:left,right@from-to": that part's picture reports that many cells uncovered on
    //  each side, and its band past the edge open, at those frames -- a void where the test needs one)
    if (static const char *fake = std::getenv("SM64DS_VOID_FAKE"); fake && c.wanted) {
        int part = -1, fl = 0, fr = 0; unsigned from = 0, to = 0;
        if (std::sscanf(fake, "%d:%d,%d@%u-%u", &part, &fl, &fr, &from, &to) == 5 && part == _split_index && _hp.frame >= from && _hp.frame <= to) {
            c.el = fl; c.er = fr; c.ml = fl ? 108 : 0; c.mr = fr ? 108 : 0;
        }
    }
    // (whose camera this picture's void steers: player 1's picture slot 0; a split part its player's, never slot 0)
    const int slot = _split_index == 0 ? 0 : _void_owner >= 1 && _void_owner < 4 ? _void_owner : -1;
    uint32_t dummy_l, dummy_r;
    uint32_t &out_l = slot >= 0 ? g_view_void_l[slot] : dummy_l, &out_r = slot >= 0 ? g_view_void_r[slot] : dummy_r;
    if (!c.wanted) {
        out_l = out_r = 0;   // (its history kept, as before: a picture out of play counts on after it)
        _void_paint = false;
    } else {
        constexpr int GW = 32, GH = 18;
        const int el = c.el, er = c.er, ml = c.ml, mr = c.mr;
        const int half = GW / 2 * GH;
        auto lvl = [&](int e) { const float f = (float)e / half; return f < 0.02f ? 0u : f < 0.08f ? 1u : f < 0.2f ? 2u : 3u; };
        // not while he goes into a painting or a cutscene plays (the painting's way in opens onto nothing for
        // a moment: the camera swung back and forth, a judder), and only once it has lasted a few frames
        int &seen = _void_seen;   // (this picture's own: _void_seen)
        const bool on = (el || er);   // (and wanted: indoors, in play, not in a painting or a cutscene)
        seen = on ? std::min(seen + 1, 1 << 20) : 0;
        // (painted over from its first picture: the post's voidfill -- only a gap on one side, the room's edge coming in.
        //  A door's closing circle is black on both sides at once, from the four corners in: painted over, the circle
        //  was gone, only black wedges left in two corners)
        const bool one_side = (el > 0) != (er > 0);
        _void_paint = on && one_side && !std::getenv("SM64DS_NO_VOID_FILL");
        // (on its first picture where the band past that edge is open too: a real edge of the room coming in, not a
        //  one-picture gap -- a picture sooner; the void by the lobby's side doors came and went in 2-3)
        const bool sure = (el > 0) != (er > 0) && ((el && ml >= 9) || (er && mr >= 9));   // (one side: not a door's circle)
        out_l = seen >= 2 || (seen >= 1 && sure) ? lvl(el) : 0;   // (after 4, the void by the lobby's entrance showed for most of a second)
        out_r = seen >= 2 || (seen >= 1 && sure) ? lvl(er) : 0;
        static const bool vtrace = std::getenv("SM64DS_VOID_TRACE") != nullptr;   // debugging
        if (vtrace && (el || er || ml || mr)) std::fprintf(stderr, "void %u: part %d (camera %d): left %d right %d cells, past the edges %d %d (indoors %d) -> %u %u\n", _hp.frame, _split_index, slot, el, er, ml, mr, (int)g_view_indoors, out_l, out_r);
    }
}

@end
