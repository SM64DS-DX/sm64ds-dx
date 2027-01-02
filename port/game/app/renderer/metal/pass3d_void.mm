// The void past a room's edge, measured from the build's triangles: GameRenderer (Pass3DVoid).
#include "renderer/metal/pass3d.h"
#include "core/scene/void_count.h"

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
    if (!c.wanted) return;
    const scene::VoidCells n = scene::void_cells(_fs);
    c.el = n.left; c.er = n.right; c.ml = n.past_left; c.mr = n.past_right;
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
