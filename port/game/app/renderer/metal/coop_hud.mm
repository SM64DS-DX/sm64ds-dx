// The Mac renderer's co-op counters in split screen: the team's stars and coins once, each player's lives at their part's
// corner -- the game's own icons and digits, so they are what one player and the shared picture show, with the texture pack
// or without. The game draws them all on a sheet (game_coop_hud_view, cells as core/layout kCoopHud*); a renderer of its
// own composes it, as a team message's is (coop_msg.mm), at the size it is drawn, only when what it says or its size
// changes; each cell is then put where split.mm wants it. GameRenderer (CoopHud).
#include "renderer/metal/game_renderer.h"
#include "renderer/metal/samplers.h"

@implementation GameRenderer (CoopHud)

// After the frame's pictures (upload): the sheet, when what it shows has changed
- (void)uploadCoopHud {
    if (_split_index != 0 || g_coop_n < 2 || g_opt.split < 2 || g_trapped || ![self splitShown]) return;
    uint32_t team = 0;
    if (!ok(game_call_coop_team(&g_game, &team), "game_coop_team") || !(team >> 31)) return;
    std::array<uint32_t, 13> key{team, 0, 0, 0, 0, (uint32_t)g_coop_cols[0] | (uint32_t)g_coop_cols[1] << 8 | (uint32_t)g_coop_cols[2] << 16 | (uint32_t)g_coop_cols[3] << 24,
                                 _hp.sublevel, (uint32_t)g_pack_gen, (uint32_t)g_ui_gen, (uint32_t)_pack_on, (uint32_t)g_set.hud_shadow, (uint32_t)g_set.filter2d,
                                 (uint32_t)g_set.fx2d << 1 | (uint32_t)(g_set.hud_fx != 0)};
    for (int k = 0; k < 4 && k < g_coop_n; ++k) {
        uint32_t row = 0;
        if (ok(game_call_coop_row(&g_game, (uint32_t)k, &row), "game_coop_row")) key[1 + k] = row & 0x800030FFu;   // (lives, character: health is the pie's)
    }
    if (_hud_view && _hud_view->_have_hp && key == _hud_key) return;
    uint32_t addr = 0;
    if (!ok(game_call_coop_hud_view(&g_game, &addr), "game_coop_hud_view") || !addr) return;
    if (!_hud_view) _hud_view = [self own2DView];
    if (_hud_view) {
        _hud_view->_key_smooth = true;
        [_hud_view takeOwn2D:reinterpret_cast<const HiresPresent *>(game_memory(&g_game) + addr)];
    }
    // (its colours were in the game's palettes till now. Put back before, a Yoshi's head was painted in whatever the game had
    //  there -- a level just loaded: not their colour, and the sheet was kept)
    if (!ok(game_call_coop_hud_taken(&g_game), "game_coop_hud_taken") || !_hud_view) return;
    _hud_key = key;
    _hud_h = 0;   // (composed anew: coopHudPrep)
}

// The counters' scale: a DS pixel in the window (one player's at 16:9), smaller in three or four parts
static float hud_scale(int W, int H) { return std::min((float)W, H * 16.0f / 9.0f) / 1920.0f * hud_parts_scale(g_opt.split) * 1080.0f / DS_H; }

// Before the window's pass: the sheet composed at the size it is drawn
- (void)coopHudPrep:(id<MTLCommandBuffer>)cb width:(int)W height:(int)H {
    if (!_hud_view || !_hud_view->_have_hp || g_coop_n < 2) return;
    const int h = std::max(DS_H, (int)std::lround(DS_H * hud_scale(W, H)));
    if (h == _hud_h) return;
    _hud_h = h;
    GameRenderer *v = _hud_view;
    const float keep[2] = {g_aspect[0], g_aspect[1]};   // (its own shape for its layout, player 1's back after)
    g_aspect[0] = g_aspect[1] = (float)DS_W / DS_H;
    [v flushPuts:cb];
    [v prescale:cb];
    [v compose2D:cb width:std::round((float)h * DS_W / DS_H) height:(float)h];
    g_aspect[0] = keep[0]; g_aspect[1] = keep[1];
}

- (bool)coopHudReady { return _hud_view && _hud_view->_have_hp && _hud_h > 0; }

// A cell drawn (0-3 the players' lives, 4 stars, 5 coins, 6 red coins, 7 silver stars): its icon's left edge at x, its
// middle at y. value: the number it shows (its width). k: the fade. Leaves its own pipeline set
- (void)drawCoopHudCell:(id<MTLRenderCommandEncoder>)enc cell:(int)i value:(int)value x:(float)x y:(float)y fade:(float)k width:(int)W height:(int)H {
    if (![self coopHudReady] || k <= 0.004f) return;
    GameRenderer *v = _hud_view;
    const float s = (float)_hud_h / DS_H, cx = kCoopHudX[i / 4], cy = kCoopHudY + kCoopHudPitch * (i % 4);
    const float bw = std::round((float)_hud_h * DS_W / DS_H);
    const Box b{std::round(x - (cx - kCoopHudIcon) * s), std::round(y - cy * s), bw, (float)_hud_h, true};
    // (the cell alone, room round it for the shadow and the DS's own heads, wider than the pack's)
    const float x0 = b.x + (cx - kCoopHudIcon - 5) * s, x1 = b.x + (cx - kCoopHudIcon + coop_hud_width(i, value) + 4) * s;
    const float y0 = b.y + (cy - kCoopHudPitch / 2) * s, y1 = b.y + (cy + kCoopHudPitch / 2) * s;
    const int sx0 = std::clamp((int)x0, 0, W), sy0 = std::clamp((int)y0, 0, H), sx1 = std::clamp((int)std::ceil(x1), 0, W), sy1 = std::clamp((int)std::ceil(y1), 0, H);
    if (sx1 <= sx0 || sy1 <= sy0) return;
    [enc setViewport:(MTLViewport){0.0, 0.0, (double)W, (double)H, 0.0, 1.0}];
    [enc setScissorRect:MTLScissorRect{(NSUInteger)sx0, (NSUInteger)sy0, (NSUInteger)(sx1 - sx0), (NSUInteger)(sy1 - sy0)}];
    const int scr = v->_hp.sprite_ovr_screen ? 0 : 1;   // (engine A's screen)
    const float tint[4] = {1, 1, 1, k};
    [enc setRenderPipelineState:v->_blend];
    v->_map_key_screen = scr;   // (see-through where only its backdrop shows; no soft frame)
    v->_map_key_hard = true;
    [v quad:enc box:b tex:v->_screen[scr] color:tint width:(float)W height:(float)H mode:1 screen:scr];
    v->_map_key_screen = -1;
    v->_map_key_hard = false;
    [enc setScissorRect:MTLScissorRect{0, 0, (NSUInteger)W, (NSUInteger)H}];
}

// The team's counters in one row, the middle of its height at y: its left edge at x, or (centre) its middle
- (void)drawCoopTeam:(id<MTLRenderCommandEncoder>)enc team:(uint32_t)team x:(float)x y:(float)y centre:(bool)centre fade:(float)k width:(int)W height:(int)H {
    const int v[4] = {(int)(team & 0x3FF), team >> 30 & 1 ? -1 : (int)(team >> 10 & 0x3FF), (int)(team >> 20 & 0xF), (int)(team >> 24 & 0xF)};
    // (as the game: no coins in the castle; a red coin and a silver star drawn for each one got)
    auto shown = [&](int i) { return i < 2 ? v[i] >= 0 : v[i] > 0; };
    auto wide = [&](int i) { return coop_hud_width(4 + i, v[i]) + (i >= 2 ? (v[i] - 1) * kCoopHudStep[i - 2] : 0); };
    const float s = (float)_hud_h / DS_H, gap = 7;
    float w = -gap;
    for (int i = 0; i < 4; ++i) if (shown(i)) w += wide(i) + gap;
    if (centre) x -= w * s / 2;
    for (int i = 0; i < 4; ++i) {
        if (!shown(i)) continue;
        for (int j = 0; j < (i < 2 ? 1 : v[i]); ++j)
            [self drawCoopHudCell:enc cell:4 + i value:v[i] x:x + (i < 2 ? 0 : j * kCoopHudStep[i - 2] * s) y:y fade:k width:W height:H];
        x += (wide(i) + gap) * s;
    }
}

// Each part's players' lives, stacked at the part's outer corner of the window: the top row's parts at their top, the
// others' at their bottom; the left-hand and full-width parts' at the left, the right-hand ones' at the right. A hurt
// player's small POWER meter is beside their row, as in the shared picture: past the digits, or left of the head at the right
- (void)drawRowsLives:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt width:(int)W height:(int)H
                rects:(const int (*)[4])r fade:(float)k on:(bool)on {
    if (!on || k <= 0.004f || ![self coopHudReady]) return;
    const float s = (float)_hud_h / DS_H, pad = kCoopHudPad * s, pitch = kCoopHudRow * s;
    const int np = g_opt.split == 2 && split2_rows() ? 2 : std::clamp(g_opt.split, 0, 4);
    for (int p = 0; p < np; ++p) {
        int who[4], n = 0;
        uint32_t rows[4];
        for (int q = 0; q < g_coop_n && q < 4; ++q) {
            uint32_t row = 0;
            if (!ok(game_call_coop_row(&g_game, (uint32_t)q, &row), "game_coop_row") || !(row >> 31)) continue;
            if ((int)(row >> 16 & 3) != (g_part_player[p] & 3)) continue;   // (this part's group)
            who[n] = q; rows[n++] = row;
        }
        const bool at_top = r[p][1] <= 1, left = r[p][0] + r[p][2] * 0.5f <= W * 0.5f + 1;
        float y = at_top ? r[p][1] + pad + kCoopHudIcon * s : r[p][1] + r[p][3] - pad - kCoopHudIcon * s - pitch * (n - 1);
        for (int i = 0; i < n; ++i, y += pitch) {
            const int lives = (int)(rows[i] & 0xFF), hp = (int)(rows[i] >> 8 & 15);
            const float w = coop_hud_width(who[i], lives) * s, x = left ? r[p][0] + pad : r[p][0] + r[p][2] - pad - w;
            const bool out = rows[i] >> 14 & 1;   // (out until the next course: dimmed)
            [self drawCoopHudCell:enc cell:who[i] value:lives x:x y:y fade:out ? k * 0.45f : k width:W height:H];
            if (hp < 8 && !out) [self drawPie:enc format:fmt health:hp x:left ? x + w + 9 * s : x - 10 * s y:y height:15 * s ds:s fade:k];
        }
    }
}

@end
