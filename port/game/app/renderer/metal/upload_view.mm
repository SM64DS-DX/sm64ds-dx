// A picture's shape (frame_upload.h): widescreen, split screen's parts and the wide windows, and the two-screen games and
// the corner map, which are known by what the last pictures were.
#include "renderer/metal/frame_upload.h"

// The wide halves above and below (_ultra, k the square root of how much wider than 16:9): the lens shift down
// (clip y' = k y + shift w) -- the window over the 16:9 picture, k times narrower, its middle at c: of the 2 - 2/k left out,
// a fifth from the bottom. rt/view.cpp's ultra_lens_mid works out the same c for the game's culling
static float ultra_lens_shift(float k) {
    if (k <= 1.0f) return 0.0f;
    const float h = 1.0f / k, c = -1.0f + 0.2f * (2.0f - 2.0f * h) + h;
    return -k * c;
}

@implementation GameRenderer (UploadView)

// the two-screen 3D games: engine A's screen changes every game frame (keepAltPicture)
- (void)countTurns:(const HiresPresent *)hp {
    if (hp->frame == _alt_frame) return;
    if (_turn_of || [self turnFresh]) {   // (both screens every step: always there)
        _alt_run = 8; _alt_frame = hp->frame; _alt_prev3d = hp->alt_screen;
        return;
    }
    // -- by alt_screen, not the 3D's screen: their high score has no 3D yet swaps on (the DS's capture on the other
    // screen had shown its own low-res picture one frame in two)
    // (a frame or more skipped -- the window catching up -- keeps the run when the screen it is on fits the swap:
    // changed after an odd count of frames, the same after an even one; reset, the DS's capture had shown there for
    // two frames, a flicker)
    const uint32_t gap = hp->frame - _alt_frame;
    const bool fits = hp->alt_screen < 2 && _alt_prev3d < 2 && gap >= 1 && gap <= 4 && (hp->alt_screen != _alt_prev3d) == ((gap & 1) != 0);
    _alt_run = fits ? std::min(_alt_run + (int)gap, 8) : 0;
    _alt_frame = hp->frame;
    _alt_prev3d = hp->alt_screen;
}

// the corner map's picture: where the touch screen shows more than its backdrop (TileRefs::zone bit 7
// clear) -- grown at once, given back a pixel a frame: a map turning with the camera holds still in its
// corner, and a moment of a whole picture there (a match starting) passes (placement slides the box so
// the picture, not the touch screen's clear edges, sits in the corner)
- (void)trackMapExtent:(const HiresPresent *)hp {
    if ((int)hp->sublevel != _map_ext_level || !hp->play) {
        _map_ext[0] = _map_ext[1] = 1 << 20; _map_ext[2] = _map_ext[3] = -1;
        _map_ext_level = hp->play ? (int)hp->sublevel : -1;
    }
    const uint32_t ta = [self mainIsTop] ? hp->tiles_bottom : hp->tiles_top;
    if (hp->play && ta) {
        const TileRefs *tr = reinterpret_cast<const TileRefs *>(_gsnap.at(ta));
        int e[4] = {1 << 20, 1 << 20, -1, -1};   // this frame's
        for (int y = 0; y < DS_H; ++y)
            for (int x = 0; x < DS_W; ++x)
                if (!(tr->zone[y * DS_W + x] & 0x80)) {
                    e[0] = std::min(e[0], x); e[1] = std::min(e[1], y);
                    e[2] = std::max(e[2], x + 1); e[3] = std::max(e[3], y + 1);
                }
        if (e[2] > e[0]) {
            if (_map_ext[2] <= _map_ext[0]) std::memcpy(_map_ext, e, sizeof e);
            for (int k = 0; k < 2; ++k) {
                _map_ext[k] = e[k] < _map_ext[k] ? e[k] : std::min(_map_ext[k] + 1, e[k]);               // near edges
                _map_ext[2 + k] = e[2 + k] > _map_ext[2 + k] ? e[2 + k] : std::max(_map_ext[2 + k] - 1, e[2 + k]);   // far edges
            }
        }
        static const bool trace = std::getenv("SM64DS_MAP_EXT_TRACE") != nullptr;   // debugging
        if (trace && hp->frame % 60 == 0)
            std::fprintf(stderr, "map ext %u: %d %d - %d %d (touch screen %s)\n", hp->frame, _map_ext[0], _map_ext[1], _map_ext[2], _map_ext[3], [self mainIsTop] ? "bottom" : "top");
    }
}

- (void)shapeView:(const FrameUpload &)pic {
    const HiresPresent *hp = pic.hp;
    const bool lead = pic.lead;
    // widescreen: the 3D screen becomes 16:9 when it is the top one (play);
    // 3D on the touch screen (the title's star, the file buttons) stays 4:3
    if (lead) g_aspect[0] = g_aspect[1] = (float)DS_W / DS_H;
    // ... and in the title menus both screens, their backgrounds carried on past the DS's edges by
    // the game's 2D (ntr::WideMargins), the 3D wide too on whichever screen has it
    for (int i = 0; i < 2; ++i) {
        const bool m = g_set.widescreen && (i ? hp->wide_bottom : hp->wide_top);
        _wideplay[i] = m && ((hp->wide_play >> i) & 1);
        _wide2d[i] = m && !_wideplay[i];
    }
    // (not the two-screen 3D games, 3D on each screen in turn: their play is built for 4:3 -- past it Bounce's sky
    //  ended in white wedges and Trampoline Time's tower in stray lines -- and the screen kept 4:3 one frame in two).
    //  The four (dScMgD3DBase_c: both Bounce games, both Trampoline games) known by their scene too (game_rt's mg bits
    //  3-7, the scene less 0x168), not only by _alt_run's two turns: their first frames, a skipped frame and their pause
    // menu (the turns stop while it is up) had drawn the 3D wide, a frame or the whole pause of wedges
    const uint32_t mg_game = (hp->mg & 7) >= 2 ? (hp->mg >> 3) & 31 : 0;
    const bool d3d_game = mg_game == 0x174 - 0x168 || mg_game == 0x175 - 0x168 || mg_game == 0x180 - 0x168 || mg_game == 0x181 - 0x168;
    // ... nor any game whose play field runs over both screens (game_rt's mg_kind 3: the two screens one field, kept 4:3
    //  as on a DS): the Snowball's goal moves its 3D -- the big snowball -- to the top screen, which then went 16:9 with
    // white and smears in the margins
    const bool tall_field = (hp->mg & 7) == 3;
    _wide = g_set.widescreen && (hp->three_d == 0 || (hp->three_d == 1 && _wide2d[1])) && _alt_run < 2 && !d3d_game && !tall_field;
    // a view taller than 4:3 in play, one screen (split screen's side-by-side halves, a tall window): the
    // DS's width and more above and below -- the 3D's clip y narrowed (yscale), the game's culling opened
    // up and down (g_view_tall), the 2D picture a 4:3 band at the top (q.tall)
    // split screen's lead: its own part of the window, whether or not it drew it last (the menus show
    // whole: the first frames of a match would have been drawn 16:9)
    if (g_opt.split > 0 && _draw_w > 0 && _draw_h > 0) {
        int r[4][4];
        split_draw_rects(g_opt.split, split_width(_draw_w, _draw_h), _draw_h, r);   // (the moving split line: the whole window)
        _view_aspect = (float)r[_split_index][2] / r[_split_index][3];
    }
    const bool single = touchless() || _layout == SINGLE || _layout == MAP;
    const int main_screen = [self mainIsTop] ? 0 : 1;
    if (static const bool tr = std::getenv("SM64DS_PART_TRACE") != nullptr; tr && g_opt.split > 0)   // (debugging: each part's shape)
        std::fprintf(stderr, "part %d: frame %u draw %dx%d aspect %.3f scope bits %u hp.scope %u\n", _split_index, hp->frame, _draw_w, _draw_h, _view_aspect, g_part_scope, hp->scope);
    _tall_ok = g_set.widescreen && hp->play && hp->three_d == (uint32_t)main_screen && single;
    _wide_ok = _wide;
    _tall = _tall_ok && _view_aspect > 0.2f && _view_aspect < (float)DS_W / DS_H - 0.02f;
    if (_tall) { _wide = false; _wideplay[main_screen] = false; }
    // split screen's quarters (3-4 players), between 4:3 and 16:9: the wide picture, taller -- each fills its
    // quarter (not fitted to 16:9 with bars)
    _tallw = !_tall && _wide && g_opt.split > 0 && hp->play && hp->three_d == (uint32_t)main_screen && single &&
             _view_aspect < 16.0f / 9.0f - 0.02f;
    // split screen's two parts above and below (wider than 16:9): the wide picture opened sideways and narrowed up and
    // down by the same factor, the square root of how much wider than 16:9 it is -- a 32:9 part sees 1.41 times 16:9's
    // width and 0.71 of its height: more round the player with the characters the size they are in a
    // side-by-side half (only those: 3 and 4 parts keep their pictures 16:9 at most, as before)
    _ultra = !_tall && !_tallw && _wide && g_opt.split == 2 && split2_rows() && hp->play && hp->three_d == (uint32_t)main_screen &&
             single && _view_aspect > 16.0f / 9.0f + 0.02f;
    // Widescreen's Fill: any other picture in play wider than 16:9 -- an ultra-wide window alone or co-op's shared
    // screen, 3-4 player quarters on a wide screen, side-by-side halves on a 32:9 one -- 16:9's height, the extra width
    // more to each side (ultra-wide monitors, every VS and co-op layout); the HUD and the 2D
    // stay in the middle 16:9 (band2d), the game's culling opened sideways to match (rt/view.cpp game_view, bit 26)
    _hplus = !_tall && !_tallw && !_ultra && _wide && g_set.widescreen == 2 && hp->play && hp->three_d == (uint32_t)main_screen &&
             single && _view_aspect > 16.0f / 9.0f + 0.02f;
    // Widescreen's Fill in a window between 4:3 and 16:9 (a 16:10 screen), one player: every wide picture, menus too, takes
    // the window's own shape (wide_shape), less to each side than 16:9's and no bars; the game's culling stays 16:9's. In
    // the menus the window is what the button hints' bar leaves; the two-screen minigames keep 16:9. Focus too: its other
    // screen lies over the picture's corner in such a window
    float shape = WIDE;
    if (main_whole(_layout) && _draw_w > 0 && _draw_h > 0) {
        float above = (float)_draw_h;
        [self hintBand:(float)_draw_w height:(float)_draw_h above:&above];
        if (const Layout k = [self minigameLayout:(float)_draw_w height:above]; k == 0 || k == SINGLE) shape = wide_shape(_draw_w / above);
    }
    _wshare = shape < WIDE ? (float)DS_W / DS_H / shape : 0.75f;
    if (lead)
        g_view_tall = _tall ? (uint32_t)std::lround((float)DS_W / DS_H / _view_aspect * 4096.0f)
                    : _tallw ? (uint32_t)std::lround(16.0f / 9.0f / _view_aspect * 4096.0f) | (1u << 30)
                    : _ultra ? (uint32_t)std::lround(std::sqrt(_view_aspect / (16.0f / 9.0f)) * 4096.0f) | (1u << 31)
                    : _hplus ? (uint32_t)std::lround(_view_aspect / (16.0f / 9.0f) * 4096.0f) | (1u << 31) | (1u << 26) : 0;
    if (lead) g_view_part = [self viewPartFor:_view_aspect];
    // (this renderer's own; player 1's are the layout's g_aspect -- split screen's other parts lay their pictures out by
    //  theirs (renderPart): a part shaped unlike player 1's, a cannon's scope a 16:9 picture beside a tall half, had been
    //  drawn to player 1's shape -- the scope squeezed, the other half letterboxed)
    float a[2] = {(float)DS_W / DS_H, (float)DS_W / DS_H};
    if (_wide) a[hp->three_d & 1] = shape;
    if (_tall || _tallw || _ultra || _hplus) a[hp->three_d & 1] = _view_aspect;
    for (int i = 0; i < 2; ++i) if (_wide2d[i]) a[i] = shape;
    _own_aspect[0] = a[0]; _own_aspect[1] = a[1];
    if (lead) { g_aspect[0] = a[0]; g_aspect[1] = a[1]; }
    const float ultra_k = _ultra ? std::sqrt(_view_aspect / (16.0f / 9.0f)) : 1.0f;   // (wider than 16:9: see above)
    const float xscale = _ultra ? 0.75f / ultra_k : _hplus ? (float)DS_W / DS_H / _view_aspect : _wide ? _wshare : 1.0f;
    const float yscale = _tall ? _view_aspect / ((float)DS_W / DS_H) : _tallw ? _view_aspect / (16.0f / 9.0f) : _ultra ? ultra_k : 1.0f;
    _yscale = yscale;
    _xscale = xscale;
    // (the wide halves above and below: the lens shifted down -- the DS camera keeps its player low in the picture, and
    //  narrowing it evenly top and bottom cut a close camera's player off at the half's bottom (vs-rt's Yoshi). Of
    //  what the narrowing leaves out, a fifth now goes from the bottom and the rest from the top, as the moving
    //  line's band (0.40-0.90 of its picture); the game's culling opened to match: rt/view.cpp game_view, bit 31)
    _yshift = _ultra ? ultra_lens_shift(ultra_k) : 0.0f;
    // a minigame's 3D drawn on into the space between the screens (mg_gap.mm), where the layout has it: down from the top
    // one, up from the bottom one -- its own part as it was
    _gap3d = 0;
    // (the 3D games'; and Snowball Slalom's ball, which rolls from one screen to the other at the finish, up to 55 rows round: past
    //  the space, on into the other screen -- gap3DAcross)
    const bool ball = minigame_scene(*hp) == 0x179;
    if (hp->mg_gap && (hp->alt_screen < 2 || ball) && hp->three_d < 2 && !_gap_part && g_opt.split == 0 && _draw_w > 0 && _draw_h > 0)
        _gap3d = [self placement:(float)_draw_w height:(float)_draw_h].gap;
    if (_gap3d > 0 && ball) _gap3d += 56;
    if (_gap3d > 0) {
        _yscale = DS_H / (DS_H + _gap3d);
        _yshift = hp->three_d == 0 ? 1 - _yscale : _yscale - 1;
    }
    if (static const bool tr = std::getenv("SM64DS_PART_TRACE") != nullptr; tr && g_opt.split > 0)
        std::fprintf(stderr, "part %d shape: frame %u tall %d tallw %d wide %d yscale %.3f gview %08x proj %.3f %.3f %.3f %.3f\n", _split_index, hp->frame, _tall, _tallw, _wide, yscale, g_view_tall, hp->proj[0], hp->proj[5], hp->proj[10], hp->proj[14]);
}

@end
