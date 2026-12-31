// The Mac renderer's co-op messages drawn on their own over the split window: a team message (a course's opening words, a
// cutscene's, Lakitu's) once, full size, across all of it; one player's (a sign's, a Toad's) beside the moving split line
// in that player's half, made smaller if the half is narrower than its box. Every part's own picture leaves the box out
// (rt/present.cpp msg_hidden). Its picture is the game's own (game_coop_msg_view: engine A's message layer and the box's
// sprites alone), built and composed by a renderer of its own, as a part's is (the tile packs, its sharp text), and drawn
// see-through where only its backdrop is, as the corner map is; the box's darkening laid down first (core/layout
// coop_msg_shade). Which messages are whose, and who moves them on: rt/coop.cpp coop_msg_personal. GameRenderer (CoopMsg).
#include "renderer/metal/game_renderer.h"
#include "renderer/metal/samplers.h"

@implementation GameRenderer (CoopMsg)

// After the frame's pictures (upload): the team message's own picture, when one is up and the window is split -- built
// once every part's build is back (its renderer is player 1's index 4: none of the parts' scratch is in use then)
- (void)uploadCoopMsg {
    _msg_up = false;
    if (_split_index != 0 || g_coop_n < 2 || g_opt.split < 2 || g_trapped || ![self splitShown]) return;
    uint32_t addr = 0;
    if (!ok(game_call_coop_msg_view(&g_game, &addr), "game_coop_msg_view") || !addr) return;
    if (!_msg_view) {
        _msg_view = [self own2DView];
        if (!_msg_view) return;
        std::fprintf(stderr, "sm64ds: co-op: the team message's picture made\n");
    }
    [_msg_view takeOwn2D:reinterpret_cast<const HiresPresent *>(game_memory(&g_game) + addr)];
    _msg_up = true;
}

// A renderer for a picture of the game's 2D on its own (rt/present.cpp own_2d_draw): this message's, the counters' (coop_hud.mm)
- (GameRenderer *)own2DView {
    GameRenderer *v = [[GameRenderer alloc] initWithDevice:_device format:_out_format];
    if (!v) return nil;
    v->_split_index = 4;
    v->_keyed2d = true;   // (its backdrop nothing, its edges too: no backdrop colour at the text's)
    v.layout = SINGLE;
    return v;
}
- (void)takeOwn2D:(const HiresPresent *)hp {
    // (the packs as player 1's renderer last found them, as a part's: uploadViews)
    if (_pack_gen_seen != g_pack_gen) { _pack_gen_seen = g_pack_gen; [self dropPackCaches]; }
    if (_ui_gen_seen != g_ui_gen) { _ui_gen_seen = g_ui_gen; [self loadUiPack]; }
    _hp = *hp;
    _have_hp = _pic_seen = true;
    _wide = _tall = _tallw = false;
    for (int i = 0; i < 2; ++i) _wide2d[i] = _wideplay[i] = _wide_in2d[i] = false;
    _own_aspect[0] = _own_aspect[1] = (float)DS_W / DS_H;
    const MTLRegion r = MTLRegionMake2D(0, 0, DS_W, DS_H);
    [self put:_screen[0] region:r bytes:guest_pixels(hp->top) bytesPerRow:DS_W * 4];
    [self put:_screen[1] region:r bytes:guest_pixels(hp->bottom) bytesPerRow:DS_W * 4];
    ++_pre_gen;
    // (engine A's screen alone: the other one is never drawn)
    const int s = _gap_part ? std::max(_gap_scr, 0) : hp->sprite_ovr_screen ? 0 : 1;   // (a minigame's gap: the touch screen's)
    _hp2d = _hp;
    _tiles_skip[s] = false;
    _tiles_skip[1 - s] = !_gap_part || _gap_scr >= 0;
    _tiles_held = false;
    [self uploadTiles];
}

// Where its picture (the DS's screen, 4:3) goes: the window's middle at full height, or -- one player's (text_box, rt's
// coop_msg_place) -- with its box in the middle of that player's half, as high as it was. half: 0 the left, 1 the right, -1 none
- (Box)coopMsgBox:(int)W height:(int)H half:(int *)half {
    *half = -1;
    const uint32_t t = _msg_view->_hp.text_box;
    const Box b = fit(0, 0, (float)W, (float)H);
    if (!(t & 2)) return b;
    const float x1 = (float)(t >> 4 & 0xFF), cx = (float)(t >> 12 & 0xFF) / DS_W, cy = (float)(t >> 20 & 0xFF) / DS_H;
    const float bw = 2 * (cx * DS_W - x1) / DS_W * b.w;   // (the box's width in the window at full size)
    *half = ((int)(t >> 2 & 3) == (g_part_player[1] & 3)) == g_line.p0_left ? 1 : 0;
    const float s = std::min(1.0f, (W * 0.5f - 0.05f * H) / std::max(1.0f, bw));
    Box r;   // (whole pixels: its text as sharp as it is composed)
    r.h = std::round(b.h * s); r.w = std::round(r.h * DS_W / DS_H);
    r.x = std::round(W * (*half ? 0.75f : 0.25f) - cx * r.w);
    r.y = std::round(b.y + cy * (b.h - r.h));
    r.on = true;
    return r;
}

// Before the window's pass (drawSplit): its 2D composed at the size it is drawn, as one picture of the DS's screen
- (void)coopMsgPrep:(id<MTLCommandBuffer>)cb width:(int)W height:(int)H {
    if (!_msg_up || !_msg_view || !_msg_view->_have_hp) return;
    GameRenderer *v = _msg_view;
    const float keep[2] = {g_aspect[0], g_aspect[1]};   // (its own shape for its layout, player 1's back after)
    g_aspect[0] = g_aspect[1] = (float)DS_W / DS_H;
    [v flushPuts:cb];
    [v prescale:cb];
    int half;
    const Box b = [self coopMsgBox:W height:H half:&half];
    if (half < 0) [v compose2D:cb width:(float)W height:(float)H];
    else [v compose2D:cb width:b.w height:b.h];
    g_aspect[0] = keep[0]; g_aspect[1] = keep[1];
}

// Over the window's parts, lines and HUD: the box's darkening, then its text and sprites (coopMsgBox)
- (void)drawCoopMsg:(id<MTLRenderCommandEncoder>)enc width:(int)W height:(int)H {
    if (!_msg_up || !_msg_view || !_msg_view->_have_hp || ![self splitShown]) return;
    GameRenderer *v = _msg_view;
    const HiresPresent &h = v->_hp;
    const float k = [self overlayFade];   // (with the screen's fade, as the other overlays)
    if (k <= 0.004f) return;
    int half;
    const Box b = [self coopMsgBox:W height:H half:&half];
    [enc setViewport:(MTLViewport){0.0, 0.0, (double)W, (double)H, 0.0, 1.0}];
    [enc setScissorRect:half < 0 ? MTLScissorRect{0, 0, (NSUInteger)W, (NSUInteger)H} : MTLScissorRect{(NSUInteger)(half ? W / 2 : 0), 0, (NSUInteger)(half ? W - W / 2 : W / 2), (NSUInteger)H}];
    float shade[4];
    if ((h.text_box >> 31) && coop_msg_shade(h.bldcnt, h.bldy, shade)) {
        const float x1 = (float)(h.text_rect & 0xFF), y1 = (float)((h.text_rect >> 8) & 0xFF);
        const float x2 = (float)((h.text_rect >> 16) & 0xFF), y2 = (float)(h.text_rect >> 24);
        if (x2 > x1 && y2 > y1) {
            shade[3] *= k;
            [enc setRenderPipelineState:_blend];
            [self quad:enc box:Box{b.x + x1 * b.w / DS_W, b.y + y1 * b.h / DS_H, (x2 - x1) * b.w / DS_W, (y2 - y1) * b.h / DS_H, true}
                   tex:nil color:shade width:(float)W height:(float)H mode:0];
        }
    }
    const int s = h.sprite_ovr_screen ? 0 : 1;   // (engine A's screen)
    const float tint[4] = {1, 1, 1, k};
    [enc setRenderPipelineState:v->_blend];
    v->_map_key_screen = s;   // (see-through where only its backdrop shows; no soft frame)
    v->_map_key_hard = true;
    [v quad:enc box:b tex:v->_screen[s] color:tint width:(float)W height:(float)H mode:1 screen:s];
    v->_map_key_screen = -1;
    v->_map_key_hard = false;
    [enc setRenderPipelineState:_blend];
    [enc setScissorRect:MTLScissorRect{0, 0, (NSUInteger)W, (NSUInteger)H}];
}

@end
