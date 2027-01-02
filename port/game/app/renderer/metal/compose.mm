// The Mac renderer's composite: the window's picture (encode: the two screens' 2D, the 3D layer, the boxes they are
// placed in), the layout's placement and the quads it draws with: GameRenderer (Compose).
#include "renderer/metal/game_renderer.h"
#include "renderer/metal/samplers.h"
#include "renderer/metal/post/post.h"   // (pass_repeat)
#import <MetalPerformanceShaders/MetalPerformanceShaders.h>   // (the 2D effects' bloom: its blur)

@implementation GameRenderer (Compose)

// The 3D screen's box in the current layout (for the 3D pass's size).
- (Box)threeDBox:(float)W height:(float)H {
    const Placement p = [self placement:W height:H];
    if (!_have_hp || _hp.three_d > 1) return Box{};
    return [self gap3DBox:_hp.three_d == 0 ? p.top : p.bottom];
}
// ... with the space between the screens it is drawn on into (_gap3d)
- (Box)gap3DBox:(Box)b {
    _gap3d_h = b.h;
    if (_gap3d <= 0) return b;
    const float more = b.h * _gap3d / DS_H;
    if (_hp.three_d == 1) b.y -= more;
    b.h += more;
    return b;
}

// Where the screens go: the layout, or Touchless mode's one screen -- the corner map in
// play, in the title menu the one screen it has (game_rt.cpp's menu_screen) whole, and in
// a cutscene the main screen alone (the other only decorates: clouds, the castle map).
// The button hints' bar (vs_hint_bar_texture): the page up -- a VS screen of the host's, or (one screen) the game's
// menu (HiresPresent::hints) -- 0 none, or with the hints off
- (int)hintKind {
    if (!g_set.hints) return 0;
    if (vs_choice_open()) return vs_choice_page() == 1 ? (vs_choice_adventure() ? 13 : 11)
                               : vs_choice_page() == 2 ? 15 : 10;
    if (g_vs_rematch_up && touchless()) return 14;   // the end of a VS match, Practice's too: Play Again / Quit VS
    if (g_vs_course_state != 0xFFFFFFFFu && (g_vs_course_state & 0x100) && _have_hp && !_hp.play) return 12;
    if (touchless() && _have_hp && _hp.hints) return (int)_hp.hints;
    return 0;
}

// ... its height in the window (the board's 80 rows of 1080 at the picture's scale), and the height left above it
// for the picture: the whole window if the bars under a 16:9 picture have room for it, else less (it covers none of
// the game's buttons along the foot)
- (float)hintBand:(float)W height:(float)H above:(float *)above {
    const int k = [self hintKind];
    const float ph = std::min(H, W * 9.0f / 16.0f), band = k ? std::round(ph * 80.0f / 1080.0f) : 0.0f;
    const float bars = wide_shape(W / H) < WIDE ? 0.0f : (H - ph) / 2;   // (none where the picture fills the window)
    if (above) *above = !k || bars >= band ? H : H - band;
    return band;
}

- (Placement)placement:(float)W height:(float)H0 {
    if (GameRenderer *of = _turn_of) return [of placement:W height:H0];
    if (_gap_part) {   // (a minigame's gap, mg_gap.mm: a renderer of its own, the two screens one over the other)
        Placement p;
        p.top = Box{0, 0, W, H0 / 2, _gap_scr != 1};
        p.bottom = Box{0, H0 / 2, W, H0 / 2, _gap_scr != 0};
        return p;
    }
    float H = H0;
    [self hintBand:W height:H0 above:&H];   // (the picture above the hints' bar)
    if (vs_choice_open() && (vs_choice_adventure() ? g_coop_hall : vs_choice_page() == 1 || vs_choice_page() == 2)) return place(SINGLE, W, H, true, _corner);   // (in every
    //  layout: the touch screen's lobby panel -- WAITING FOR OPPONENTS, TOUCH TO START -- means nothing under the
    //  host's board -- hidden. The co-op start's boards over the hall too -- in Focus a blank touch screen sat in
    //  the corner)
    if (touchless() && (vs_choice_page() == 1 || vs_choice_page() == 2 || vs_choice_adventure()) && (!vs_choice_adventure() || g_coop_hall)) return place(SINGLE, W, H, true, _corner);   // the VS colour page and the mode page (the lobby behind it): the hall, its Yoshis (and the co-op start's board over the hall)
    if (Layout k = [self minigameLayout:W height:H]) return place(k, W, H, k == STACKED, _corner, k == STACKED ? (int)_hp.mg_gap : 0);
    // (before the game's first picture there is nothing to read the screen from: the main screen alone -- the corner's
    //  framed menu screen, empty, showed its outline at start-up)
    if (touchless() && !_pic_seen) return place(SINGLE, W, H, [self mainIsTop], _corner);
    if (touchless() && _have_hp && _hp.menu_screen >= 0) return place(SINGLE, W, H, _hp.menu_screen == 0, _corner);
    // out of play the other screen shows (framed) only while a menu or prompt on it takes
    // input -- not for the star select's TOUCH ME! face, or scene changes and fades
    // (and the corner map back only once that has held for 4 frames: in a level's closing fade to black the flags said
    //  "in play" for one frame, and the map showed alone on the black for a picture)
    if (touchless() && _have_hp && (_hp.cutscene || (!g_in_play && !_hp.tl_pause && !_hp.menu_input))) {
        _map_hidden_at = _hp.frame;
        return place(SINGLE, W, H, [self mainIsTop], _corner);
    }
    if (touchless() && _have_hp && _map_hidden_at && _hp.frame >= _map_hidden_at && _hp.frame < _map_hidden_at + 4)
        return place(SINGLE, W, H, [self mainIsTop], _corner);
    Placement p = place(touchless() ? MAP : _layout, W, H, [self mainIsTop], _corner, _have_hp ? (int)_hp.mg_gap : 0);
    if (p.has_inset && p.overlay && g_opt.split > 0) {   // split screen: one map, in the middle of the window (drawSplitMap)
        (p.inset_is_top ? p.top : p.bottom).on = false;
        p.has_inset = false;
        return p;
    }
    if (p.has_inset && p.overlay && _map_ext[2] > _map_ext[0] && _map_ext[3] > _map_ext[1]) {
        // the corner map: its picture into the corner, not the touch screen's clear edges around it
        Box &in = p.inset_is_top ? p.top : p.bottom;
        const float sx = in.w / DS_W, sy = in.h / DS_H;
        const float pad = std::min(W, H) * 0.025f;   // (a little room from the corner)
        in.x += (_corner & 1) ? (DS_W - _map_ext[2]) * sx - pad : -_map_ext[0] * sx + pad;
        in.y += (_corner & 2) ? (DS_H - _map_ext[3]) * sy - pad : -_map_ext[1] * sy + pad;
        // (Widescreen HUD off: the counters stay in the middle 4:3 -- on a window wider than 16:9 the map in the middle
        //  16:9's corner by them, not out at the window's edge on its own)
        if (_hplus && !g_set.hud_wide && _have_hp && _hp.play) {
            const float side = std::max(0.0f, (W - H * 16.0f / 9.0f) / 2.0f);
            in.x += (_corner & 1) ? -side : side;
        }
    }
    return p;
}

// The minigames on one screen (Single, Single + map or Touchless mode; game_rt.cpp's mg_pad): the select on the touch
// screen alone; a game played on the touch screen with it large and the top screen (what to find, the time, the lives)
// beside it -- or, in a window too narrow for that, the two stacked; a game whose play field runs over both screens,
// the two stacked as on a DS. 0: none of those (another layout keeps both screens in view as it is)
- (Layout)minigameLayout:(float)W height:(float)H {
    if (!_have_hp || !(_hp.mg & 7) || !(touchless() || _layout == SINGLE || _layout == MAP)) return (Layout)0;
    switch (_hp.mg & 7) {
    case 1: return SINGLE;
    case 2: return W / H >= g_aspect[1] * 1.2f && !(_hp.mg & 0x800) ? FOCUS : STACKED;   // (paused: the rules readable, the controls beside)
    default: return STACKED;
    }
}

// (split screen: the game in every part and the map small, whatever Main screen says -- swapped, each player's part was
//  the map and the small map the game)
- (bool)mainIsTop { return (_follow3D ? _main_is_top : true) != (_swapped && _split_index == 0 && ![self splitShown]); }

// The 3D screen's 2D picture in its box b when it is not the usual (the middle 3/4 of a 16:9 box, or all of it): ow its
// share of the box's width, tx of its height, ty its top (a share of the height), the DS's 4:3 kept. Split screen's two
// parts above and below: a part wider than 16:9 (_ultra) has its 2D the part's height, in its middle (the play margins
// either side, then the 3D alone); while co-op's moving line splits the window across, each picture is the whole window
// and its 2D sits in its own half (part 0 the top, 1 the bottom) -- the line cuts each picture at the middle
- (bool)band2d:(const Box &)b ow:(float *)ow tx:(float *)tx ty:(float *)ty {
    if (b.w <= 0 || b.h <= 0) return false;
    if (_gap3d_quad) {   // (a minigame's 3D carried on into the space between the screens, over or under its own)
        *ow = 1; *tx = _gap3d_h / b.h;   // (in whole pixels where the picture is: a line of it past its band is bare)
        *ty = _hp.three_d == 1 ? 1 - *tx : 0.0f;
        return true;
    }
    if (_ultra || _hplus) { *ow = std::min(1.0f, b.h * DS_W / DS_H / b.w); *tx = 1; *ty = 0; return true; }
    if (g_opt.split == 2 && split2_rows() && line_wanted() && g_line.on && _have_hp && _hp.play && _split_index < 2) {
        const float y = std::floor(b.h * g_line.fy) / b.h;   // (the line: its half's share -- splitCompose's row)
        *tx = _split_index == 1 ? 1.0f - y : y; *ty = _split_index == 1 ? y : 0.0f;
        *ow = std::min(1.0f, b.h * *tx * DS_W / DS_H / b.w);
        return true;
    }
    return false;
}

- (void)quad:(id<MTLRenderCommandEncoder>)enc box:(Box)b tex:(id<MTLTexture>)t color:(const float *)c
       width:(float)W height:(float)H {
    [self quad:enc box:b tex:t color:c width:W height:H mode:t ? 1 : 0];
}

- (void)quad:(id<MTLRenderCommandEncoder>)enc box:(Box)b tex:(id<MTLTexture>)t color:(const float *)c
       width:(float)W height:(float)H mode:(int)mode {
    [self quad:enc box:b tex:t color:c width:W height:H mode:mode screen:-1];
}

// screen: 0 top, 1 bottom -- its upscaled 2D tiles, when there are any
- (void)quad:(id<MTLRenderCommandEncoder>)enc box:(Box)b tex:(id<MTLTexture>)t color:(const float *)c
       width:(float)W height:(float)H mode:(int)mode screen:(int)screen {
    QuadParams q{{b.x, b.y, b.w, b.h}, {c[0], c[1], c[2], c[3]}, {W, H}, mode, 0, {0, 0, 0, 0}, {0, 0, 0, 1}, {1, 0, 0, 0}};
    if (mode == 3 && _tall && b.h > 0) q.tall[0] = std::min(1.0f, b.w * DS_H / DS_W / b.h);   // a tall view: the 2D a band at its top
    // (co-op's moving split line: the 3D slid, the 2D kept -- in play only, as lineStep's own test: the line is worked out
    //  only while the parts are drawn (splitShown), so leaving play it stays as it was -- the star select's 3D stars had
    // been drawn slid a slot and a half left of their numbers, the picture's edge smeared at the right)
    if (mode == 3 && line_wanted() && g_line.on && _have_hp && _hp.play) { q.tall[2] = _line_off[0]; q.tall[3] = _line_off[1]; }
    else if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr && mode == 3 && line_wanted() && g_line.on && (_line_off[0] != 0 || _line_off[1] != 0) && _have_hp && (_hp.frame % 30) == 0)
        std::fprintf(stderr, "coop line: frame %u out of play, the 3D's slide %.3f %.3f held off\n", _hp.frame, _line_off[0], _line_off[1]);   // (debugging: the star select's stale slide -- sideways, or up and down above and below)
    q.opt[0] = g_set.hdr && _hdr_target ? 1.0f : 0.0f;
    q.opt[1] = (float)(screen < 0 && g_set.filter2d == 3 ? 0 : g_set.filter2d);   // Smooth: the screens only
    const bool wide = (mode == 3 && _wide) || (screen >= 0 && _have_hp && _wide2d[screen] && (mode == 1 || mode == 3));
    q.opt[3] = wide ? _wshare : 1.0f;
    if (float ow, tx, ty; mode == 3 && [self band2d:b ow:&ow tx:&tx ty:&ty]) { q.opt[3] = ow; q.tall[0] = tx; q.tall[1] = ty; }
    if (wide && screen >= 0 && (_wide2d[screen] || (_wideplay[screen] && mode == 3))) {   // the margins' own 2D: a title menu's, or play's
        q.tiles |= 32;
        q.m2d[1] = (float)_wm_m[screen];
        [enc setFragmentTexture:_wm_px[screen] atIndex:13];
        [enc setFragmentTexture:_wm_pix[screen] atIndex:14];
    }
    q.opt[2] = b.w * q.opt[3] / DS_W;
    if (screen >= 0 && _have_hp && screen == (int)(_hp.three_d & 1) && (mode == 1 || mode == 3) && W > 0 && H > 0) {
        // (the play 2D's place, as the shader reads it: DS x to ((x / 256 - 0.5) * opt.w + 0.5) of the box, y to y / 192 *
        //  tall.x -- drawCoopPies puts the small meters by it, beside the lives rows this draws)
        const float h2d[6] = {b.x / W, b.y / H, b.w / W, b.h / H, q.opt[3], q.tall[0]};
        for (int k = 0; k < 6; ++k) _hud2d[k] = h2d[k];
        _hud2d_ok = true;
    }
    [enc setFragmentTexture:_no_map atIndex:2];
    {   // quad_fs reads cp (buffer 2) only with q.tiles 1, but Metal wants every buffer it names bound: a quad drawn in an
        // encoder before any composed screen had none -- the split screen's lines (drawSplit's window, after the parts),
        // a screen not composed that frame (VS's parts' top screens, the 2D not built yet) and the inset's frame after it,
        // the menus' pictures -- Metal validation's "missing Buffer binding at index 2 for cp_1[0]". A zeroed one, unread
        static const C2DParams none{};
        [enc setFragmentBytes:&none length:sizeof none atIndex:2];
    }
    if (screen >= 0 && _have_hp && _t2d.ready[screen] && _c2d_ok[screen] && (q.opt[1] < 0.5f || q.opt[1] > 2.5f) && (mode == 1 || mode == 3)) {
        // the screen's 2D composed layer by layer (compose2D): its two pictures, the 3D between them here
        q.tiles |= 1 | ((q.tiles & 32) && (_c2d[screen].flags & 1) ? 64 : 0);
        if (_fx_halo_ok[screen]) {   // the 2D effects' bloom (bloom2D): its halo, and where it stays off
            q.tiles |= 128;
            [enc setFragmentTexture:_fx_halo[screen] atIndex:19];
            [enc setFragmentTexture:_fx_keep[screen] atIndex:20];
        }
        if (_fx_shade_ok[screen]) {   // ... their drop shadow (shadow2D), and its casters
            q.tiles |= 256;
            [enc setFragmentTexture:_fx_shade[screen] atIndex:21];
            [enc setFragmentTexture:_fx_keep[screen] atIndex:20];
        }
        if (mode == 3 && screen == (int)_hp.three_d) {   // the 2D drawn with the 3D in its look (Graphics -> 2D matches the 3D)
            if (_m2d_grade) {   // the level grade
                q.tiles |= 4096;
                for (int k = 0; k < 3; ++k)
                    for (int c = 0; c < 4; ++c) q.g2d[k][c] = _m2d_g[k * 4 + c];
            }
            if (_m2d_glow_ok[screen]) {   // the bloom (match2D)
                q.tiles |= 8192;
                q.m2d[0] = _m2d_k;
                [enc setFragmentTexture:_m2d_glow[screen] atIndex:23];
            }
        }
        if (g_set.smooth_wipe && (_hp.wipe >> 31)) {   // the minigames' window wipe, drawn smooth (quad_fs wipe_cov)
            const int eng = screen == (int)_hp.sprite_ovr_screen ? 1 : 0;
            if ((_hp.wipe >> (2 + eng)) & 1) {
                q.tiles |= 1024;
                q.wipe[0] = (float)(_hp.wipe & 3);
                q.wipe[1] = _hp.wipe_size;
                q.wipe[2] = (float)((_hp.wipe_back >> (eng * 16)) & 0x7FFF);
                q.wipe[3] = 1.25f;
            }
        }
        if (const scene::Fx2DFrame &bf = _t2d.fx[screen]; bf.box && (bf.box_shadow > 0.001f || bf.box_mix > 0.001f)) {
            // the message box's frost and shadow (Display -> Text box shadow; quad_fs hi3d2, composed): its window
            q.tiles |= 2048;
            for (int k = 0; k < 4; ++k) q.box[k] = bf.box_rect[k];
            for (int k = 0; k < 4; ++k) q.boxsh[k] = bf.box_rect[k] + bf.box_off[k & 1];
            q.boxfx[0] = bf.box_frost > 0 ? std::min(bf.box_mix, 1.0f) : 0.0f;   // (the blurred 3D: worldSoft's, when mode 3)
            q.boxfx[1] = bf.box_shadow;
            q.boxfx[2] = bf.box_radius;
        }
        const uint32_t m = screen == 0 ? _hp.master_top : _hp.master_bottom;
        q.fx[2] = (float)((m >> 14) & 3);
        q.fx[3] = std::min(m & 31u, 16u) / 16.0f;
        [enc setFragmentTexture:_ui_map[screen] atIndex:2];
        [enc setFragmentTexture:_ui_under[screen] atIndex:3];
        [enc setFragmentTexture:_c2d_lo[screen] atIndex:16];
        [enc setFragmentTexture:_c2d_hi[screen] atIndex:17];
        [enc setFragmentTexture:_ui_lpix[screen] atIndex:18];
        [enc setFragmentBytes:&_c2d[screen] length:sizeof _c2d[screen] atIndex:2];
    }
    if (screen >= 0 && screen == _map_key_screen && _have_hp) {   // the corner map: where only the backdrop shows
        const uint32_t ta = screen == 0 ? _hp.tiles_top : _hp.tiles_bottom;
        if (ta) {
            if (!_map_zone) {
                MTLTextureDescriptor *zd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Uint
                                                                                              width:DS_W height:DS_H mipmapped:NO];
                _map_zone = [_device newTextureWithDescriptor:zd];
            }
            const TileRefs *tr = reinterpret_cast<const TileRefs *>(game_memory(&g_game) + ta);
            [_map_zone replaceRegion:MTLRegionMake2D(0, 0, DS_W, DS_H) mipmapLevel:0 withBytes:tr->zone bytesPerRow:DS_W];
            q.tiles |= (_map_key_hard ? 4 | 16 : 4) | (_gap_part == 1 && _keyed2d ? 131072 : 0);   // (131072: premultiplied, mg_gap.mm)
            if (_key_smooth && !(q.tiles & 1) && q.opt[1] > 2.5f) q.tiles |= 32768;   // (no hi-res art: its pixels smooth, edges too)
            [enc setFragmentTexture:_map_zone atIndex:10];
        }
    }
    if (wide && screen == 0 && _hud_zone && !(q.tiles & 4)) {   // which pixels are sprites (the wide margins)
        q.tiles |= 8;
        [enc setFragmentTexture:_hud_zone atIndex:10];
        if (!(q.tiles & 1)) [enc setFragmentTexture:_hud_under atIndex:3];
    }
    if (mode == 3) {   // the 3D layer's fade (BLDCNT with BG0 as target) and master brightness
        const uint32_t eff = (_hp.bldcnt >> 6) & 3;
        // (above and below, a co-op message up: the box's dim is its owner's half's alone -- the other half's picture has no
        //  window, so the whole of it would dim -- and, past the DS's edges, the window's outside: no dim; tiles 16384)
        const bool msg_rows = g_line.msg_part >= 0 && line_wanted() && g_line.on && _have_hp && _hp.play;
        if ((_hp.bldcnt & 1) && (eff == 2 || eff == 3) && !(msg_rows && _split_index != g_line.msg_part)) {
            q.fx[0] = (float)eff;
            q.fx[1] = std::min(_hp.bldy & 31u, 16u) / 16.0f;
            if (_fade_ok && !(q.tiles & 1) && screen == (int)(_hp.three_d & 1)) {   // (not composed: where the windows let it -- uploadHud, quad_fs fade_at)
                q.tiles |= 65536;
                [enc setFragmentTexture:_fade_pix atIndex:18];
            }
        }
        if (msg_rows) q.tiles |= 16384;
        q.fx[2] = (float)((_hp.master >> 14) & 3);
        q.fx[3] = std::min(_hp.master & 31u, 16u) / 16.0f;
    }
    if (mode == 4 && _halo_wipe.on) {   // the minigame cursor's halo under a window wipe: only inside its shape (quad_fs)
        q.tiles |= 1024;
        q.wipe[0] = _halo_wipe.type; q.wipe[1] = _halo_wipe.size; q.wipe[2] = 0; q.wipe[3] = 1.25f;
        q.box[0] = _halo_wipe.x; q.box[1] = _halo_wipe.y; q.box[2] = _halo_wipe.s; q.box[3] = 0;
        q.opt[2] = _halo_wipe.s;   // (wipe_cov's samples: a DS pixel's window pixels)
    }
    [enc setVertexBytes:&q length:sizeof q atIndex:0];
    [enc setFragmentBytes:&q length:sizeof q atIndex:0];
    [enc setFragmentBytes:_t2d.affine[screen == 1 ? 1 : 0] length:sizeof _t2d.affine[0] atIndex:1];
    [enc setFragmentTexture:_screen4x[screen == 1 ? 1 : 0] atIndex:7];
    if (t) [enc setFragmentTexture:t atIndex:0];
    if (mode == 3) {
        [enc setFragmentTexture:_t3_out atIndex:1];
        [enc setFragmentTexture:_t3_pos atIndex:5];
        if (_world_ok) {   // the 2D effects' look on the 3D (worldSoft): its blurred picture and grade
            q.tiles |= 512;
            for (int k = 0; k < 4; ++k) { q.world[k] = _world_q[k]; q.edge[k] = _world_edge[k]; q.glow[k] = _world_glow[k]; q.frost[k] = _world_frost[k]; }
            [enc setFragmentTexture:_world_soft ? _world_soft : _t3_out atIndex:22];
            [enc setVertexBytes:&q length:sizeof q atIndex:0];
            [enc setFragmentBytes:&q length:sizeof q atIndex:0];
        }
    }
    sm64ds_bind_samplers(_device, enc);   // (quad_fs is Slang: its samplers)
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
}

// The 2D composed layer by layer, each screen with the 2D tile packs (core/scene/tiles2d's layer maps; c2d_*.slang), into
// two pictures the size of its box in this frame's layout -- lo, what lies beneath the 3D, and hi over it -- that the
// screen's quad then lays the 3D between (quad_fs's composed). Every layer drawn over what is beneath it, the lowest first
// in the DS's order (priority; sprites over BGs; lower BG and sprite slot over higher), by the GPU's blending: its
// upscaled art with its own transparency (its DS colours where it has none), with what the game does to it, at full
// precision. Drawn small, n x n picture pixels a window pixel (quad_fs averages them). Before encode, in the same
// command buffer.
- (void)compose2D:(id<MTLCommandBuffer>)cb width:(float)W height:(float)H {
    _c2d_ok[0] = _c2d_ok[1] = false;
    _pick_ok = false;
    _fx_halo_ok[0] = _fx_halo_ok[1] = false;
    _fx_shade_ok[0] = _fx_shade_ok[1] = false;
    if (!_have_hp || !_c2d_base_pipe || g_set.filter2d == 1 || g_set.filter2d == 2) return;   // (LCD, CRT: the DS's own pixels)
    const Placement p = [self placement:W height:H];
    _win_w = W; _win_h = H;
    [self gapPrep:cb placement:p];
    const int turn = [self turnScreen];   // (Mario's 3D minigames, both screens each step: this turn's alone)
    for (int i = 0; i < 2; ++i) {
        if (turn >= 0 && i != turn) continue;
        if (_tiles_skip[i] && !_t2d.ready[i]) {   // (a screen left unbuilt as hidden (hiddenScreens): never one this layout shows -- a bug if so)
            const Box &sb = i == 0 ? p.top : p.bottom;
            if (p.has_inset || (sb.on && sb.w >= 1 && sb.h >= 1)) {
                static int told = 0;
                if (told++ < 20)
                    std::fprintf(stderr, "sm64ds: hidden screen %d shown: picture %d frame %u (built as hidden)\n", i, _split_index, _hp.frame);
            }
        }
        if (!_t2d.ready[i] || !_ui_lmap[i]) continue;
        Box b = i == 0 ? p.top : p.bottom;
        // (the 3D's screen: its target is made by this picture's 3D pass, after this one -- a renderer's first picture
        //  went by "no target yet", so play's 16:9 margins were left out of it: one picture of the DS's edge columns
        //  stretched, then the painted ones. render3D makes it for any box at least a pixel each way)
        const bool has3d = _t3 || ((int)b.w > 0 && (int)b.h > 0);
        const int mode = _hires && has3d && (int)_hp.three_d == i ? 3 : 1;
        // (a screen not in the layout -- drawn elsewhere, a part's map or a button of the other screen: at 4x)
        const bool elsewhere = !b.on || b.w < 1 || b.h < 1;
        if (elsewhere) b = Box{0, 0, DS_W * 4.0f, DS_H * 4.0f, true};
        // the quad's (quad:...screen:): the 2D's share of the box, its margins
        const bool wide = (mode == 3 && _wide) || _wide2d[i];
        float optw = wide ? _wshare : 1.0f;
        float tallx = mode == 3 && _tall ? std::min(1.0f, b.w * DS_H / DS_W / b.h) : 1.0f, tally = 0;
        if (float ow, tx, ty; mode == 3 && [self band2d:b ow:&ow tx:&tx ty:&ty]) { optw = ow; tallx = tx; tally = ty; }   // (quad's own)
        const bool margins = wide && (_wide2d[i] || (_wideplay[i] && mode == 3)) && _t2d.wm_ready[i];
        const int lx = _t2d.wm_ready[i] ? _wm_m[i] : WIDE_M, lw = DS_W + 2 * lx;   // (ScreenTiles::LX, LW: as the maps were built)
        const float u0 = margins ? -(float)lx / DS_W : 0.0f, u1 = margins ? 1.0f + (float)lx / DS_W : 1.0f;
        const float x0 = b.x + std::max(0.0f, (u0 - 0.5f) * optw + 0.5f) * b.w, x1 = b.x + std::min(1.0f, (u1 - 0.5f) * optw + 0.5f) * b.w;
        const float y0 = b.y + tally * b.h, y1 = y0 + tallx * b.h;
        const float fp = DS_W / std::max(1.0f, b.w * optw);   // (DS pixels a window pixel)
        const int n = fp > 0.6f ? 3 : fp >= 0.3f ? 2 : 1;
        const float ox = std::floor(x0), oy = std::floor(y0);
        const int tw = std::clamp((int)(std::ceil(x1) - ox) * n, 1, 8192), th = std::clamp((int)(std::ceil(y1) - oy) * n, 1, 8192);
        if (!_c2d_lo[i] || (int)_c2d_lo[i].width != tw || (int)_c2d_lo[i].height != th) {
            MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:tw height:th mipmapped:NO];
            d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
            d.storageMode = MTLStorageModePrivate;
            _c2d_lo[i] = [_device newTextureWithDescriptor:d];
            _c2d_hi[i] = [_device newTextureWithDescriptor:d];
        }
        C2DParams &c = _c2d[i];
        // (a band lower in the box -- co-op's moving line above and below: the box's top moved down to it, so the shaders'
        //  own sums place it; a term in c2d_uv2 changed how the effects pipelines compiled, every 2D read an ulp off)
        c = C2DParams{{b.x, b.y + tally * b.h, b.w, b.h}, {ox, oy, 1.0f / n, (float)n}, {optw, tallx, (float)g_set.filter2d, (float)lx},
                      {(float)lw, (float)DS_H, (float)tw, (float)th}, 0, 0, 0, 0};
        // drawn as a see-through map (the layout's corner inset; a screen not in the layout is only ever drawn so -- a part's
        // map, split play's map, a touchless pause button): its backdrop shows nothing, so what lies straight over it is
        // drawn as it is, no blend or fade with the backdrop
        const bool see_through = (p.has_inset && p.overlay && i == (p.inset_is_top ? 0 : 1)) || elsewhere || _keyed2d;   // (_keyed2d: co-op's team message)
        c.flags = (margins ? 1u : 0u) | (i == 0 && _wide && _hud_zone ? 4u : 0u) | (_t2d.any_pic[i] ? 8u : 0u) | (see_through ? 16u : 0u) | (_gap_part == 1 && _keyed2d ? 32u : 0u);
        for (int k = 0; k < 4; ++k) c.clip[k] = k == 3 ? 0.0f : _hp.iris[k];   // (Wanted!'s curtains: x, x, y, radius)
        if (_have_hp && _hp.iris[3] > 0 && i == (_hp.sprite_ovr_screen == 1 ? 0 : 1)) c.clip[3] = _hp.iris[3];   // (engine A's screen)
        for (int k = 0; k < 4; ++k) c.sling[k] = _have_hp && i == (int)_hp.sprite_ovr_screen ? _hp.sling[k] : 0.0f;   // (the slingshots' band: engine B's screen)
        // a minigame figure in real-time 3D on this screen (figure.mm): its picture, at this picture's density
        id<MTLTexture> figt = nil;
        c.fig[0] = c.fig[1] = -1e6f;   // (none: the figure's texels, if any, come out clear)
        c.fig[2] = c.fig[3] = 1;
        const scene::FigureFrame *figs = nullptr;   // (the sprite engine's whose figures are on this screen)
        for (const scene::FigureFrame &f : _t2d.figures)
            if (f.on && f.screen == i) figs = &f;
        // (the game's 3D pass, a renderer of the screen's own: mg3d.mm; SM64DS_MG_FLAT: the simple picture, figure.mm)
        static const bool flat_figs = std::getenv("SM64DS_MG_FLAT") != nullptr;
        if (figs && !flat_figs && (figt = [self figure3D:cb figures:*figs screen:i width:(int)std::lround(b.w) height:(int)std::lround(b.h)])) {
            c.fig[0] = lx; c.fig[1] = 0; c.fig[2] = DS_W; c.fig[3] = DS_H;
        } else if (figs && (figt = [self drawFigure:cb figures:*figs screen:i scale:n / fp])) {
            const float *fb = figs->box;
            c.fig[0] = fb[0] + lx; c.fig[1] = fb[1]; c.fig[2] = fb[2]; c.fig[3] = fb[3];
        }
        // the 2D effects on this screen (core/scene/fx2d.h): the compose's builds with them, two pictures more -- the
        // emissive buffer (mipmapped, for the bloom's blur) and the keep mask -- the size of lo and hi
        const scene::Fx2DFrame &fx = _t2d.fx[i];
        const bool fx_on = fx.on && _c2d_layer_fx_pipe;
        if (fx_on) {
            if (!_fx_em[i] || (int)_fx_em[i].width != tw || (int)_fx_em[i].height != th) {
                MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:tw height:th mipmapped:YES];
                d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead | MTLTextureUsagePixelFormatView;
                d.storageMode = MTLStorageModePrivate;
                _fx_em[i] = [_device newTextureWithDescriptor:d];
                d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:tw height:th mipmapped:YES];
                d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead | MTLTextureUsagePixelFormatView;
                d.storageMode = MTLStorageModePrivate;
                _fx_keep[i] = [_device newTextureWithDescriptor:d];
            }
            if (!_fx_mask_blank) {   // (no local mask this frame: the shader reads none, a texture is bound)
                MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Uint width:1 height:1 mipmapped:NO];
                d.textureType = MTLTextureType2DArray;
                d.arrayLength = scene::kFxSlices;
                _fx_mask_blank = [_device newTextureWithDescriptor:d];
            }
        }
        auto bind = [&](id<MTLRenderCommandEncoder> e) {
            id<MTLTexture> ts[16] = {_screen[i], _screen4x[i], _ui_map[i], _ui_zone[i], _ui_atlas, _ui_patlas ? _ui_patlas : _ui_atlas,
                                     _ui_paltex, _ui_lmap[i], _ui_llay[i], _ui_lpix[i], _wm_px[i], _c2d_sky[i] ? _c2d_sky[i] : _screen[i],
                                     _c2d_skyart[i] ? _c2d_skyart[i] : _screen[i], _c2d_skyres[i] ? _c2d_skyres[i] : _screen[i],
                                     _ui_aobj[i], figt ? figt : _screen[i]};
            [e setFragmentTextures:ts withRange:NSMakeRange(0, 16)];
            [e setFragmentTexture:_ui_atlas8 ? _ui_atlas8 : _ui_atlas atIndex:17];   // (the 8x art: ui_scoped.json's png8)
            [e setFragmentBytes:_t2d.affine[i] length:sizeof _t2d.affine[i] atIndex:1];
            sm64ds_bind_samplers(_device, e);
            if (fx_on) {
                [e setFragmentBytes:&fx.params length:sizeof fx.params atIndex:3];
                [e setFragmentTexture:fx.local && _fx_mask[i] ? _fx_mask[i] : _fx_mask_blank atIndex:16];
            }
        };
        for (int rep = pass_repeat("c2d"); rep-- > 0;) {   // (SM64DS_REPEAT c2d=N: measuring)
        if (c.flags & 8) {   // the picture layer's smooth sky, a DS pixel each
            if (!_c2d_sky[i] || (int)_c2d_sky[i].width != lw) {
                MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:lw
                                                                                            height:DS_H mipmapped:NO];
                d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
                d.storageMode = MTLStorageModePrivate;
                _c2d_sky[i] = [_device newTextureWithDescriptor:d];
            }
            MTLRenderPassDescriptor *sd = [MTLRenderPassDescriptor renderPassDescriptor];
            sd.colorAttachments[0].texture = _c2d_sky[i];
            sd.colorAttachments[0].loadAction = MTLLoadActionDontCare;
            sd.colorAttachments[0].storeAction = MTLStoreActionStore;
            id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:sd];
            e.label = @"2D sky";
            [e setRenderPipelineState:_c2d_sky_pipe];
            bind(e);
            [e setFragmentTexture:_screen[i] atIndex:11];   // (not the sky itself: its target)
            [e setFragmentTexture:_screen[i] atIndex:12];
            [e setFragmentTexture:_screen[i] atIndex:13];
            [e setFragmentBytes:&c length:sizeof c atIndex:0];
            [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [e endEncoding];
            // the picture layer's art round the sky, then the change smoothing its dither, both at the art's own size
            // (4 x the layer maps')
            auto tex4 = [&](id<MTLTexture> __strong &t, MTLPixelFormat f) {
                if (t && (int)t.width == lw * 4) return;
                MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f
                                                                                            width:lw * 4 height:DS_H * 4 mipmapped:NO];
                d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
                d.storageMode = MTLStorageModePrivate;
                t = [_device newTextureWithDescriptor:d];
            };
            tex4(_c2d_skyres[i], MTLPixelFormatRGBA8Unorm);   // (the art's own depth)
            tex4(_c2d_skyart[i], MTLPixelFormatRGBA16Float);  // (a change either way)
            for (int k = 0; k < 2; ++k) {
                MTLRenderPassDescriptor *ad = [MTLRenderPassDescriptor renderPassDescriptor];
                ad.colorAttachments[0].texture = k == 0 ? _c2d_skyres[i] : _c2d_skyart[i];
                ad.colorAttachments[0].loadAction = MTLLoadActionDontCare;
                ad.colorAttachments[0].storeAction = MTLStoreActionStore;
                e = [cb renderCommandEncoderWithDescriptor:ad];
                e.label = k == 0 ? @"2D sky art resolved" : @"2D sky art";
                [e setRenderPipelineState:k == 0 ? _c2d_skyres_pipe : _c2d_skyart_pipe];
                bind(e);
                [e setFragmentTexture:_screen[i] atIndex:12];   // (neither reads its own target)
                if (k == 0) [e setFragmentTexture:_screen[i] atIndex:13];
                [e setFragmentBytes:&c length:sizeof c atIndex:0];
                [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                [e endEncoding];
            }
        }
        MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
        pd.colorAttachments[0].texture = _c2d_lo[i];
        pd.colorAttachments[1].texture = _c2d_hi[i];
        if (fx_on) {   // (the effects: the emissive buffer and the keep mask, kept only for the bloom / the shadow)
            pd.colorAttachments[2].texture = _fx_em[i];
            pd.colorAttachments[3].texture = _fx_keep[i];
        }
        for (int k = 0; k < (fx_on ? 4 : 2); ++k) {
            pd.colorAttachments[k].loadAction = MTLLoadActionDontCare;   // (the base pass writes every pixel)
            pd.colorAttachments[k].storeAction = k < 2 || fx.bloom || (k == 3 && fx.shadow) ? MTLStoreActionStore : MTLStoreActionDontCare;
        }
        id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:pd];
        e.label = fx_on ? @"2D compose (effects)" : @"2D compose";
        bind(e);
        [e setRenderPipelineState:fx_on ? _c2d_base_fx_pipe : _c2d_base_pipe];
        [e setFragmentBytes:&c length:sizeof c atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [e setRenderPipelineState:fx_on ? _c2d_layer_fx_pipe : _c2d_layer_pipe];
        const int sides = _t2d.any3d[i] ? 2 : 1;
        auto layer = [&](uint32_t slot, uint32_t prio) {
            for (int side = 0; side < sides; ++side) {
                C2DParams cl = c;
                cl.slot = slot;
                cl.prio = prio;
                cl.side = (uint32_t)side;
                [e setFragmentBytes:&cl length:sizeof cl atIndex:0];
                [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            }
        };
        for (int bit = 0; bit < 32; ++bit) {   // (tiles2d's passes: the lowest first)
            if (!((_t2d.passes[i] >> bit) & 1)) continue;
            const int o = bit & 7;
            layer((uint32_t)(o < 4 ? 3 - o : 7 - (o - 4)), (uint32_t)(3 - bit / 8));
        }
        layer(8, 0);   // the whole-sprite replacements, over everything
        [e endEncoding];
        }
        _c2d_ok[i] = true;
        // the minigame cursor's thing (the touch screen's): its coverage from its hi-res art as just drawn, over the
        // halo's box at the halo's density (ui.mm drawPointer's), for haloPick
        const Box pb = ds_area(p.bottom, 1);
        if (i == 1 && pb.on && _c2d_pick_pipe && _halo_seed && (_hp.mg & 0x100) && _hp.mg_shape_w && _hp.mg_shape_h && _hp.mg_pick_n) {
            const float sc = std::min(pb.w / DS_W, 6.0f);
            const int ow = std::max(1, (int)std::lround(_hp.mg_shape_w * sc)), oh = std::max(1, (int)std::lround(_hp.mg_shape_h * sc));
            if (!_pick_mask || (int)_pick_mask.width != ow || (int)_pick_mask.height != oh) {
                MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR16Float width:ow height:oh mipmapped:NO];
                d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
                d.storageMode = MTLStorageModePrivate;
                _pick_mask = [_device newTextureWithDescriptor:d];
                d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRG32Float width:ow height:oh mipmapped:NO];
                d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
                d.storageMode = MTLStorageModePrivate;
                _pick_near[0] = [_device newTextureWithDescriptor:d];
                _pick_near[1] = [_device newTextureWithDescriptor:d];
                d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:ow height:oh mipmapped:NO];
                d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
                d.storageMode = MTLStorageModePrivate;
                _pick_halo = [_device newTextureWithDescriptor:d];
                _pick_glow = [_device newTextureWithDescriptor:d];
            }
            MTLRenderPassDescriptor *kd = [MTLRenderPassDescriptor renderPassDescriptor];
            kd.colorAttachments[0].texture = _pick_mask;
            kd.colorAttachments[0].loadAction = MTLLoadActionDontCare;
            kd.colorAttachments[0].storeAction = MTLStoreActionStore;
            id<MTLRenderCommandEncoder> ke = [cb renderCommandEncoderWithDescriptor:kd];
            ke.label = @"2D cursor's thing";
            bind(ke);
            [ke setRenderPipelineState:_c2d_pick_pipe];
            [ke setFragmentBytes:&c length:sizeof c atIndex:0];
            const bool flower = ((_hp.mg >> 3) & 31) + 0x168 == 0x186;   // (only there do things in front cut the thing's outline)
            const PickParams pk{{(float)_hp.mg_shape_x + lx, (float)_hp.mg_shape_y, 1.0f / sc, flower ? 1.0f : 0.0f}};
            [ke setFragmentBytes:&pk length:sizeof pk atIndex:2];
            [ke setFragmentTexture:_ui_lpick[i] atIndex:16];
            [ke drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [ke endEncoding];
            [self haloPick:cb screen:i scale:sc];
        }
        if (fx_on && fx.bloom) [self bloom2D:cb screen:i texelsPerDS:n / fp];
        if (fx_on && fx.shadow) [self shadow2D:cb screen:i texelsPerDS:n / fp];
    }
}

// The minigame cursor's halo from the thing's hi-res art: from its coverage (_pick_mask, c2d_pick_fs above), each
// texel's nearest covered one by jump flooding (halo_seed, then halo_jfa at halving steps), then the halo's look by
// the distance (halo_shade: ui.mm's band, edge and glow, as vs_pictures.mm mg_outline_texture draws them from the
// DS's pixels) -- drawPointer draws _pick_halo
- (void)haloPick:(id<MTLCommandBuffer>)cb screen:(int)i scale:(float)sc {
    const int ow = (int)_pick_mask.width, oh = (int)_pick_mask.height;
    const MTLSize tg = MTLSizeMake(16, 16, 1), grid = MTLSizeMake((ow + 15) / 16, (oh + 15) / 16, 1);
    id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
    e.label = @"cursor halo";
    [e setComputePipelineState:_halo_seed];
    [e setTexture:_pick_mask atIndex:0];
    [e setTexture:_pick_near[0] atIndex:1];
    [e dispatchThreadgroups:grid threadsPerThreadgroup:tg];
    HaloParams h{2.5f * sc, std::max(1.0f, 0.9f * sc), 3.0f * sc, 0.0f, 0, 0, 0, 0};
    int cur = 0, top = 1;
    while (top * 2 < std::max(ow, oh)) top *= 2;
    [e setComputePipelineState:_halo_jfa];
    auto jump = [&](int step) {
        h.step = step;
        [e setTexture:_pick_near[cur] atIndex:0];
        [e setTexture:_pick_near[cur ^ 1] atIndex:1];
        [e setBytes:&h length:sizeof h atIndex:0];
        [e dispatchThreadgroups:grid threadsPerThreadgroup:tg];
        cur ^= 1;
    };
    for (int step = top; step >= 1; step /= 2) jump(step);
    jump(1);   // (1 once more: JFA+1, the few it misses)
    [e setComputePipelineState:_halo_shade];
    [e setTexture:_pick_near[cur] atIndex:0];
    [e setTexture:_pick_halo atIndex:1];
    [e setTexture:_pick_glow atIndex:2];
    [e setBytes:&h length:sizeof h atIndex:0];
    [e dispatchThreadgroups:grid threadsPerThreadgroup:tg];
    [e endEncoding];
    _pick_ok = true;
}

static void blur2D(id<MTLDevice> dev, id<MTLCommandBuffer> cb, id<MTLTexture> src, int L, float sigma, int dx, int dy,
                   id<MTLTexture> dst, NSString *label);

// The 2D drawn with the 3D bloomed as the 3D is (Graphics -> 2D matches the 3D; after render3D's post, which set the
// bloom's strength and radius): the 3D screen's composed 2D as it shows (hi, and lo where the 3D leaves it bare) through
// the 3D bloom's bright pass at half the compose's size (m2d_bright_kernel, in the level's grade when there is one),
// blurred by the 3D bloom's radius (the same in DS pixels: the same halo at any window size) for quad_fs to add (c2glow)
- (void)match2D:(id<MTLCommandBuffer>)cb {
    const int s = (int)_hp.three_d;
    if (s > 1 || _split_index >= 8 || _m2d_k <= 0 || !_m2d_bright || !_c2d_ok[s] || !_t3_out || !_c2d_lo[s] || !_c2d_hi[s]) return;
    const C2DParams &c = _c2d[s];
    const int hw = std::max(1, (int)_c2d_lo[s].width / 2), hh = std::max(1, (int)_c2d_lo[s].height / 2);
    if (!_m2d_src[s] || (int)_m2d_src[s].width != hw || (int)_m2d_src[s].height != hh) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:hw height:hh mipmapped:NO];
        d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
        d.storageMode = MTLStorageModePrivate;
        _m2d_src[s] = [_device newTextureWithDescriptor:d];
        _m2d_glow[s] = [_device newTextureWithDescriptor:d];
    }
    struct { float a[4], b[4], c[4], g[12]; } m{};
    for (int k = 0; k < 4; ++k) m.a[k] = c.box[k];
    m.b[0] = c.org[0];
    m.b[1] = c.org[1];
    m.b[2] = c.org[2];
    const bool line = line_wanted() && g_line.on && _have_hp && _hp.play;   // (co-op's moving split line: the 3D slid, as quad: draws it -- in play only)
    m.b[3] = line ? _line_off[0] : 0.0f;
    m.c[0] = line ? _line_off[1] : 0.0f;
    m.c[1] = 0.92f;   // (chain.mm's threshold)
    m.c[2] = _m2d_grade ? 1.0f : 0.0f;
    std::memcpy(m.g, _m2d_g, sizeof m.g);
    id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
    e.label = @"2D matches the 3D: bright";
    sm64ds_bind_samplers(_device, e);
    [e setComputePipelineState:_m2d_bright];
    [e setTexture:_c2d_lo[s] atIndex:0];
    [e setTexture:_c2d_hi[s] atIndex:1];
    [e setTexture:_t3_out atIndex:2];
    [e setTexture:_m2d_src[s] atIndex:3];
    [e setBytes:&m length:sizeof m atIndex:0];
    [e dispatchThreads:MTLSizeMake(hw, hh, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
    [e endEncoding];
    const float ppd = c.box[3] * c.opt[1] * c.org[3] / (float)DS_H;   // (the compose's texels a DS pixel)
    blur2D(_device, cb, _m2d_src[s], 0, std::max(0.5f, _m2d_sigma * ppd * 0.5f), 0, 0, _m2d_glow[s], @"2D matches the 3D: bloom");
    _m2d_glow_ok[s] = true;
}

// One blur of the 2D effects: src's level L (its mipmaps made first when L > 0) blurred by sigma (level texels) into dst,
// shifted by (dx, dy) level texels (the result's pixel reads the source that far up-left: a shadow cast down-right)
static void blur2D(id<MTLDevice> dev, id<MTLCommandBuffer> cb, id<MTLTexture> src, int L, float sigma, int dx, int dy,
                   id<MTLTexture> dst, NSString *label) {
    if (L > 0) {
        id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
        b.label = label;
        [b generateMipmapsForTexture:src];
        [b endEncoding];
    }
    id<MTLTexture> lv = L == 0 ? src : [src newTextureViewWithPixelFormat:src.pixelFormat textureType:MTLTextureType2D
                                                                  levels:NSMakeRange((NSUInteger)L, 1) slices:NSMakeRange(0, 1)];
    // (one blur a sigma, made once: quarter-texel steps; its offset set for each use)
    static std::map<int, MPSImageGaussianBlur *> blurs;
    const int key = (int)std::lround(sigma * 4);
    MPSImageGaussianBlur *__strong &blur = blurs[key];
    if (!blur) {
        blur = [[MPSImageGaussianBlur alloc] initWithDevice:dev sigma:key / 4.0f];
        blur.edgeMode = MPSImageEdgeModeZero;
    }
    blur.offset = MPSOffset{-dx, -dy, 0};
    [blur encodeToCommandBuffer:cb sourceTexture:lv destinationTexture:dst];
}

// The 2D effects' bloom (core/scene/fx2d.h): the screen's emissive buffer blurred once, at a reduced size -- its mip
// level where the blur's sigma comes to 2.5-5 texels (the radius in DS pixels, so the same halo at any window size,
// Retina scale or split view) -- into the halo quad_fs adds in linear light. ppd: the buffer's texels a DS pixel
- (void)bloom2D:(id<MTLCommandBuffer>)cb screen:(int)i texelsPerDS:(float)ppd {
    const scene::Fx2DFrame &fx = _t2d.fx[i];
    id<MTLTexture> em = _fx_em[i];
    if (!em || !_fx_keep[i]) return;
    const float sigma0 = std::max(0.2f, fx.radius / 2.5f) * ppd;   // (the halo ~2.5 sigma out: where it fades)
    const int levels = (int)em.mipmapLevelCount;
    const int L = std::clamp((int)std::floor(std::log2(std::max(1.0f, sigma0 / 2.5f))), 0, levels - 1);
    const float sigma = std::max(0.5f, sigma0 / (float)(1 << L));
    const int hw = std::max(1, (int)em.width >> L), hh = std::max(1, (int)em.height >> L);
    if (!_fx_halo[i] || (int)_fx_halo[i].width != hw || (int)_fx_halo[i].height != hh) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:hw height:hh mipmapped:NO];
        d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
        d.storageMode = MTLStorageModePrivate;
        _fx_halo[i] = [_device newTextureWithDescriptor:d];
    }
    blur2D(_device, cb, em, L, sigma, 0, 0, _fx_halo[i], @"2D bloom: smaller");
    _fx_halo_ok[i] = true;
}

// The 2D effects' drop shadow (core/scene/fx2d.h): the keep mask (its g, the casters' shadow) blurred at a reduced size
// like the bloom -- softness in DS pixels, the same at any window size -- and offset in the same step (the blur reads
// its source shifted), into the shadow quad_fs darkens by
- (void)shadow2D:(id<MTLCommandBuffer>)cb screen:(int)i texelsPerDS:(float)ppd {
    const scene::Fx2DFrame &fx = _t2d.fx[i];
    id<MTLTexture> km = _fx_keep[i];
    if (!km) return;
    const float sigma0 = std::max(0.1f, fx.shadow_radius / 2.5f) * ppd;
    const int levels = (int)km.mipmapLevelCount;
    const int L = std::clamp((int)std::floor(std::log2(std::max(1.0f, sigma0 / 2.5f))), 0, levels - 1);
    const float sigma = std::max(0.5f, sigma0 / (float)(1 << L));
    const int hw = std::max(1, (int)km.width >> L), hh = std::max(1, (int)km.height >> L);
    if (!_fx_shade[i] || (int)_fx_shade[i].width != hw || (int)_fx_shade[i].height != hh) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:hw height:hh mipmapped:NO];
        d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
        d.storageMode = MTLStorageModePrivate;
        _fx_shade[i] = [_device newTextureWithDescriptor:d];
    }
    const float tl = ppd / (float)(1 << L);   // (the level's texels a DS pixel)
    blur2D(_device, cb, km, L, sigma, (int)std::lround(fx.shadow_off[0] * tl), (int)std::lround(fx.shadow_off[1] * tl), _fx_shade[i],
           @"2D shadow: smaller");
    _fx_shade_ok[i] = true;
}

// One screen in its box. The two-screen 3D games: the screen showing the DS's capture of its last frame shows that frame's
// high-res picture instead (keepAltPicture), in the box it was drawn in (a wide one stays wide); the 3D screen's box noted
- (void)drawScreen:(id<MTLRenderCommandEncoder>)enc index:(int)i box:(const Box &)box width:(float)W height:(float)H {
    static const float white[4] = {1, 1, 1, 1};
    const int mode = _hires && _have_hp && _t3 && (int)_hp.three_d == i ? 3 : 1;
    const bool alt = _hires && _have_hp && _alt_run >= 2 && _hp.alt_screen < 2;
    if (alt && (int)_hp.alt_screen == i) {
        _alt_box[i] = box;
        _alt_wh[i][0] = W; _alt_wh[i][1] = H;
    } else if (alt && _alt_ok[i] && _alt_pic[i] && _hp.frame - _alt_at[i] <= 5 && _alt_wh[i][0] == W && _alt_wh[i][1] == H &&
               (int)_alt_pic[i].width == (int)_alt_box[i].w && (int)_alt_pic[i].height == (int)_alt_box[i].h) {
        [self quad:enc box:_alt_box[i] tex:_alt_pic[i] color:white width:W height:H mode:4];
        _alt_used[i] = true;
        return;
    }
    if (_gap3d > 0 && mode == 3) {   // (its own part of the 3D's picture)
        const Box &b = box;
        const int y0 = std::clamp((int)std::lround(b.y), 0, (int)H), y1 = std::clamp((int)std::lround(b.y + b.h), y0, (int)H);
        [enc setScissorRect:MTLScissorRect{0, (NSUInteger)y0, (NSUInteger)W, (NSUInteger)(y1 - y0)}];
        _gap3d_quad = true;
        [self quad:enc box:[self gap3DBox:b] tex:_screen[i] color:white width:W height:H mode:3 screen:i];
        _gap3d_quad = false;
        [enc setScissorRect:MTLScissorRect{0, 0, (NSUInteger)W, (NSUInteger)H}];
    } else
    [self quad:enc box:box tex:_screen[i] color:white width:W height:H mode:mode screen:i];
    if (i == 1) [self drawCourseTouch:enc box:box width:W height:H];
}

- (void)encode:(id<MTLRenderCommandEncoder>)enc width:(float)W height:(float)H {
    if (H > 0) _view_aspect = W / H;   // (the next upload decides a tall view by it)
    [enc setRenderPipelineState:_pipe];
    Placement p = [self placement:W height:H];
    const bool pair = [self drawPair:enc placement:p width:W height:H];
    if (!pair) [self drawMgGap:enc placement:p width:W height:H];
    // Touchless mode's pause: the main screen alone, and the other's two buttons along its foot
    int tl_buttons = -1;
    if (touchless() && _have_hp && _hp.tl_pause && p.has_inset) {
        tl_buttons = p.inset_is_top ? 0 : 1;
        (p.inset_is_top ? p.top : p.bottom).on = false;
        p.has_inset = false;
    }
    static const float white[4] = {1, 1, 1, 1}, frame[4] = {0.85f, 0.85f, 0.88f, 1};
    // the main screen (or both, side by side / stacked), then any inset over it
    const Box *boxes[2] = {&p.top, &p.bottom};
    auto screen_mode = [&](int i) { return _hires && _have_hp && _t3 && (int)_hp.three_d == i ? 3 : 1; };
    if (!pair) _alt_used[0] = _alt_used[1] = false;
    auto draw_screen = [&](int i) { if (!pair) [self drawScreen:enc index:i box:*boxes[i] width:W height:H]; };
    for (int i = 0; i < 2; ++i) {
        if (!boxes[i]->on || (p.has_inset && (i == 0) == p.inset_is_top)) continue;
        draw_screen(i);
    }
    [self gap3DAcross:enc placement:p width:W height:H];
    if (p.has_inset && p.overlay) {   // the corner map: see-through, no frame
        const int i = p.inset_is_top ? 0 : 1;
        static const float alphas[4] = {0.25f, 0.5f, 0.75f, 1.0f};
        const float tint[4] = {1, 1, 1, alphas[std::clamp(g_set.map_opacity, 0, 3)]};
        [enc setRenderPipelineState:_blend];
        _map_key_screen = i;
        [self quad:enc box:*boxes[i] tex:_screen[i] color:tint width:W height:H mode:screen_mode(i) screen:i];
        _map_key_screen = -1;
        [enc setRenderPipelineState:_pipe];
        [self drawSuperMapGlow:enc box:ds_area(*boxes[i], i) width:W height:H];
        if (g_coop_n > 1 && _have_hp && _hp.play && g_in_play && touchless()) {   // (co-op, one picture for everyone: them all on its map)
            const Box mb = ds_area(*boxes[i], i);
            [self drawMapPlayers:enc format:_out_format box:mb size:std::max(10.0f, MAP_HEAD * mb.h / DS_H) alpha:[self overlayFade] heads:true];
            [enc setViewport:(MTLViewport){0.0, 0.0, (double)W, (double)H, 0.0, 1.0}];
            [enc setRenderPipelineState:_blend];
        }
    } else if (p.has_inset) {
        const int i = p.inset_is_top ? 0 : 1;
        Box border = *boxes[i];
        const float bw = std::max(2.0f, border.w * 0.012f);
        border.x -= bw; border.y -= bw; border.w += 2 * bw; border.h += 2 * bw;
        [self quad:enc box:border tex:nil color:frame width:W height:H];
        draw_screen(i);
    }
    if (tl_buttons >= 0) [self drawPauseButtons:enc placement:p screen:tl_buttons width:W height:H];
    if (touchless() && _have_hp && (_hp.tl_lr >> 24 & 1)) [self drawShoulderGlyphs:enc placement:p width:W height:H];
    if (touchless() && _have_hp && (_hp.mg & 0x8000)) [self drawRulesPrompt:enc placement:p width:W height:H];
    if (touchless() && _have_hp && (_hp.mg_press >> 31)) [self drawPressPrompt:enc placement:p width:W height:H];
    [self drawPointer:enc placement:p width:W height:H];
    if (g_coop_n > 1 && g_coop_shared && _split_index == 0 && _have_hp && _hp.play) {   // co-op, one picture: the labels, the small meters
        if (id<MTLRenderPipelineState> ps = [self splitPipe:_out_format blend:true]) {
            [enc setRenderPipelineState:ps];
            const float whole[4] = {0, 0, (float)W, (float)H};
            [self drawCoopPies:enc format:_out_format part:whole];
            [self coopLabels:enc part:0 x:0 y:0 w:W h:H small:false];
            [enc setViewport:(MTLViewport){0, 0, (double)W, (double)H, 0.0, 1.0}];
            [enc setRenderPipelineState:_pipe];
        }
    }
    if (vs_choice_page() == 1 && !vs_choice_adventure() && _have_hp) [self drawYoshiTags:enc width:W height:H];
    if (vs_choice_page() == 1 && vs_choice_adventure() && g_coop_hall && _have_hp) [self drawFigureTags:enc width:W height:H];
    if (g_opt.split < 2) [self drawBattleAlone:enc picture:_hp.three_d == 0 ? p.top : p.bottom width:W height:H];
    if (g_opt.split < 2) [self drawSuperBanner:enc picture:p.top.on ? p.top : Box{0, 0, (float)W, (float)H, true} width:W height:H];
    if (g_vs_course_state != 0xFFFFFFFFu && _have_hp && !_hp.play) [self drawCourseSelect:enc width:W height:H];
    if (g_vs_scores_up && touchless() && _have_hp) {   // the results on one screen: each player's stars and coins over their Yoshi
        float at[4][2];
        bool okk[4];
        [self yoshiHeads:at ok:okk width:W height:H];
        static const float white[4] = {1, 1, 1, 1};
        uint32_t sc[4];
        std::memcpy(sc, g_vs_scores, sizeof sc);
        if (const char *e = std::getenv("SM64DS_VS_FAKE_SCORES"))   // (test runs: "stars,coins;..." a player each)
            for (int p = 0; p < 4 && e && *e; ++p) {
                int s0 = 0, c0 = 0;
                int w0 = 0;
                if (std::sscanf(e, "%d,%d,%d", &s0, &c0, &w0) >= 2 && sc[p] != 0xFFFFFFFFu) sc[p] = (uint32_t)s0 | (uint32_t)c0 << 8 | (uint32_t)w0 << 18;
                e = std::strchr(e, ';'); if (e) ++e;
            }
        // the placings, as the game decides the winner: most stars, then most coins; level players share a place,
        // the bottom one is "Last" (with three or more); all at nothing, none (the game declares no winner then)
        int n = 0, rank[4] = {0, 0, 0, 0};
        bool any = false;
        for (int p = 0; p < 4; ++p) if (sc[p] != 0xFFFFFFFFu) { ++n; any |= (sc[p] & 0x3FFFF) != 0; }
        auto coins_of = [&](int p) { return (int)((sc[p] >> 8) & 0x3FF); };
        auto better = [&](int a, int b) { const int sa = sc[a] & 0xFF, sb = sc[b] & 0xFF; return sa != sb ? sa > sb : coins_of(a) > coins_of(b); };
        int worst = 0;
        bool level = true;   // a complete draw: one "Draw"
        // the places and the Draw wait for the game's RESULTS title to go (it fills the top of the screen for its
        // first seconds; "the screen name and the outcome are drawn over one another"): they come with the
        // PLAY AGAIN / QUIT VS question, as the title leaves
        const bool title_gone = g_vs_rematch_up;
        float draw_y = H;
        for (int p = 0; p < 4; ++p)
            for (int q = 0; q < 4; ++q)
                if (sc[p] != 0xFFFFFFFFu && sc[q] != 0xFFFFFFFFu && ((sc[p] ^ sc[q]) & 0x3FFFF)) level = false;
        for (int p = 0; p < 4; ++p) {
            if (sc[p] == 0xFFFFFFFFu) continue;
            for (int q = 0; q < 4; ++q) if (q != p && sc[q] != 0xFFFFFFFFu && better(q, p)) ++rank[p];
            worst = std::max(worst, rank[p]);
        }
        [enc setRenderPipelineState:_blend];
        for (int p = 0; p < 4; ++p) {
            if (sc[p] == 0xFFFFFFFFu) continue;
            const int k = p;   // (figure p is player p)
            if (!okk[k]) continue;
            id<MTLTexture> t = nil;
            if (const uint32_t br = g_vs_bt_result[p]; br >> 31) {   // VS Battle: lives and power left, in the player's colour (as in the match)
                const int col = (g_vs_colours >> 31) ? (int)((g_vs_colours >> (8 * p)) & 0x7F) : p;
                t = vs_battle_texture((int)(br & 0xF), (int)((br >> 4) & 0xFF), (br >> 12) & 1, col, _device);
            } else t = vs_score_texture((int)(sc[p] & 0xFF), coins_of(p), _device);
            if (!t) continue;
            float base_y = at[k][1] - H * 0.015f;
            if (id<MTLTexture> wt = vs_wins_texture((int)((sc[p] >> 18) & 0x7F), _device)) {   // the matches won so far, nearest the head
                const float wh = H * 0.05f, ww = wh * wt.width / wt.height;
                [self quad:enc box:Box{at[k][0] - ww / 2, base_y - wh, ww, wh, true} tex:wt color:white width:W height:H mode:4];
                base_y -= wh + H * 0.006f;
            }
            const float th = H * 0.075f, tw = th * t.width / t.height, ty = base_y - th;
            [self quad:enc box:Box{at[k][0] - tw / 2, ty, tw, th, true} tex:t color:white width:W height:H mode:4];
            (void)any;
            draw_y = std::min(draw_y, ty);
            if (level || !title_gone) continue;   // (a complete draw: one "Draw" over them all, below)
            const int place = rank[p] > 0 && rank[p] == worst && n >= 3 ? 3 : std::min(rank[p], 3);   // (3: "Last")
            if (id<MTLTexture> pt = vs_place_texture(place, rank[p] > 0 && rank[p] == worst && n >= 3, false, _device)) {
                const float ph = H * 0.09f, pw = ph * pt.width / pt.height;
                [self quad:enc box:Box{at[k][0] - pw / 2, ty - ph - H * 0.005f, pw, ph, true} tex:pt color:white width:W height:H mode:4];
            }
        }
        if (level && title_gone && draw_y < H)   // a complete draw (nobody scoring included): one "Draw", big, over the middle
            if (id<MTLTexture> dt = vs_place_texture(0, false, true, _device)) {
                const float dh = H * 0.13f, dw = dh * dt.width / dt.height;
                [self quad:enc box:Box{(W - dw) / 2, draw_y - dh - H * 0.01f, dw, dh, true} tex:dt color:white width:W height:H mode:4];
            }
        [enc setRenderPipelineState:_pipe];
    }
    if (g_vs_rematch_up && touchless())   // after a match, on one screen: the question over the hall
        if (id<MTLTexture> m = vs_rematch_texture(g_vs_rematch_quit ? 1 : 0, _device)) {
            float Ha = H;
            [self hintBand:W height:H above:&Ha];   // (above the hints' bar, as the board)
            const float s = std::min(W / vs_choice_width(), Ha / vs_choice_height());
            static const float white[4] = {1, 1, 1, 1};
            [enc setRenderPipelineState:_blend];
            [self quad:enc box:Box{(W - vs_choice_width() * s) / 2, (Ha - vs_choice_height() * s) / 2, vs_choice_width() * s, vs_choice_height() * s, true}
                   tex:m color:white width:W height:H mode:4];
            [enc setRenderPipelineState:_pipe];
        }
    if (id<MTLTexture> m = vs_choice_texture(_device)) {     // the VS choice board, centred over the lobby
        float Ha = H;
        [self hintBand:W height:H above:&Ha];   // (above the hints' bar, as the hall)
        const float s = std::min(W / vs_choice_width(), Ha / vs_choice_height());   // (16:9, the whole window)
        Box mb;
        mb.w = vs_choice_width() * s;
        mb.h = vs_choice_height() * s;
        mb.x = (W - mb.w) / 2;
        mb.y = (Ha - mb.h) / 2;
        mb.on = true;
        static const float dim[4] = {0, 0, 0, 0.5f}, white[4] = {1, 1, 1, 1};
        [enc setRenderPipelineState:_blend];
        if (vs_choice_page() != 1) [self quad:enc box:Box{0, 0, W, H, true} tex:nil color:dim width:W height:H mode:0];   // (the colour page: the hall clear)
        [self quad:enc box:mb tex:m color:white width:W height:H mode:4];
        [enc setRenderPipelineState:_pipe];
    }
    if (static const bool ht = std::getenv("SM64DS_HINT_TRACE") != nullptr; ht)   // (debugging)
        std::fprintf(stderr, "hints %u: kind %d (game %u, touchless %d, have %d)\n", _hp.frame, [self hintKind], _have_hp ? _hp.hints : 0u, (int)touchless(), (int)_have_hp);
    if (static const bool pg = std::getenv("SM64DS_PAD_GLYPHS") != nullptr; pg)   // (test runs: the hints' buttons as named)
        vs_hint_buttons(0);
    [self drawMgControls:enc placement:p width:W height:H];
    if (const int hk = [self hintKind]) {   // the button hints' bar along the window's foot (the picture above it)
        const float band = [self hintBand:W height:H above:nullptr];
        if (id<MTLTexture> ht = vs_hint_bar_texture(hk, _device); ht && band > 0) {
            static const float black[4] = {0, 0, 0, 0.86f}, white[4] = {1, 1, 1, 1};
            [enc setRenderPipelineState:_blend];
            [self quad:enc box:Box{0, H - band, W, band, true} tex:nil color:black width:W height:H mode:0];
            const float hs = band / ht.height, hw = ht.width * hs;   // (the strip's right end at the window's)
            [self quad:enc box:Box{W - hw, H - band, hw, band, true} tex:ht color:white width:W height:H mode:4];
            if (hw < W && hk == 11) {}   // (its left text sits in the strip: wide windows keep it near the hints)
            [enc setRenderPipelineState:_pipe];
        }
    }
    if (!_split_index && ![self splitShown]) [self drawSettingsMenu:enc width:W height:H];   // (split screen: over the whole window, drawSplitParts)
}

// The in-game settings menu, centred over what is there
- (void)drawSettingsMenu:(id<MTLRenderCommandEncoder>)enc width:(float)W height:(float)H {
    if (id<MTLTexture> m = menu_texture(_device)) {
        const float s = std::min(W * 0.9f / menu_width(), H * 0.9f / menu_height());
        Box mb;
        mb.w = menu_width() * s;
        mb.h = menu_height() * s;
        mb.x = (W - mb.w) / 2;
        mb.y = (H - mb.h) / 2;
        mb.on = true;
        static const float dim[4] = {0, 0, 0, 0.45f}, white[4] = {1, 1, 1, 1};
        [enc setRenderPipelineState:_blend];
        [self quad:enc box:Box{0, 0, W, H, true} tex:nil color:dim width:W height:H mode:0];
        [self quad:enc box:mb tex:m color:white width:W height:H mode:4];
        [enc setRenderPipelineState:_pipe];
    }
}

@end
