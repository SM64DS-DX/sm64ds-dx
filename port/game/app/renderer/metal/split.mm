// The Mac renderer's split screen and co-op: the other players' pictures built (uploadViews, renderPart), each part's
// own picture and the composite of the parts, the lines between them, the maps, HUDs, labels and pies, the VS pause,
// co-op's fade: GameRenderer (Split).
#include "core/session/team.h"
#include "core/ui/i18n.h"
#include "core/ui/rom_pictures.h"
#include "renderer/metal/game_renderer.h"
#include "renderer/metal/samplers.h"
#include "renderer/metal/shader_lib.h"

// Split screen: each player's part of the window -- side by side for two, quarters for three and four
// ... the line's pieces: up to 3 (cols - 1 down, rows - 1 across), x y w h -- where the parts used to stop short
static int split_lines(int n, int W, int H, float out[3][4]) {
    const int g = std::max(2, (int)std::lround(std::min(W, H) * 0.003)), g0 = g / 2;
    int cols = 2, rows = 1, k = 0;
    split_layout(std::clamp(n, 2, 4), W, H, &cols, &rows);
    for (int c = 1; c < cols && k < 3; ++c) { const float x = (float)(W * c / cols - g0); out[k][0] = x; out[k][1] = 0; out[k][2] = (float)g; out[k][3] = (float)H; ++k; }
    for (int rw = 1; rw < rows && k < 3; ++rw) { const float y = (float)(H * rw / rows - g0); out[k][0] = 0; out[k][1] = y; out[k][2] = (float)W; out[k][3] = (float)g; ++k; }
    return k;
}
// the parts' rects to draw the pictures in: with the moving split line, both the whole window
// the moving line's on: two co-op parts, Display -> Co-op screen: Shared when close (decided before a picture is made:
// its shape the whole window's)
void split_draw_rects(int n, int W, int H, int r[4][4]) {
    split_rects(n, W, H, r);
    if (line_wanted() && n == 2) for (int k = 0; k < 2; ++k) { r[k][0] = 0; r[k][1] = 0; r[k][2] = W; r[k][3] = H; }
    // a part whose player looks through a cannon's scope: one 16:9 picture across its middle, as a single player's -- the
    // scope round and whole in it, the crosshair (the game's 2D) on its middle; black round it (the
    // scope shrunk to fit; a tall half had laid the 2D from its top, the crosshair well above the circle)
    for (int k = 0; k < n && k < 4; ++k) {
        if (!(g_part_scope >> k & 1) || r[k][2] <= 0 || r[k][3] <= 0) continue;
        const int w = std::min(r[k][2], (int)std::lround(r[k][3] * 16.0 / 9.0)), h = std::min(r[k][3], (int)std::lround(w * 9.0 / 16.0));
        r[k][0] += (r[k][2] - w) / 2; r[k][1] += (r[k][3] - h) / 2; r[k][2] = w; r[k][3] = h;
    }
}
// above and below, co-op's moving line: its height at x -- through (W / 2, its row), its normal (cos, -sin) of its angle
// (splitCompose), level at -90 degrees
static float rows_line_y(int W, int H, float x) {
    const float nx = std::cos(g_line.ang), ny = std::max(0.2f, -std::sin(g_line.ang));
    return std::floor(H * g_line.fy) + 0.5f - nx / ny * (x - W * 0.5f);
}
// split screen's pieces, at the HUD's scale u (the window's 16:9 width over 1920): VS's, and what co-op's rows need
static constexpr float kRowTh = 90, kRowPad = 22, kRowGap = 8, kTeamTh = 104;
// ... the height co-op's stack of n lives rows needs at its corner (coop_hud.mm), the team counters' half on the line
// beside it, and a gap of 2 DS pixels
static float rows_stack_need(int n, float u) {
    return (kCoopHudPad + 2 * kCoopHudIcon + kCoopHudRow * std::max(0, n - 1) + kCoopHudIcon + 2) * u * 1080.0f / DS_H;
}
// ... and the rects the HUD, maps and labels go by: with the line, each part's half on its own side
static void split_hud_rects(int n, int W, int H, int r[4][4]) {
    split_rects(n, W, H, r);
    if (g_line.on && n == 2 && split2_rows()) {   // (above and below: the line's left fifth -- where the lives rows go --
        //  the top half to its highest point there, the bottom one from its lowest: tilted, no row reaches over it)
        const float a = rows_line_y(W, H, 0), b = rows_line_y(W, H, W * 0.2f);
        const int y0 = std::clamp((int)std::floor(std::min(a, b)), 0, H), y1 = std::clamp((int)std::ceil(std::max(a, b)), 0, H);
        r[0][0] = 0; r[0][1] = 0; r[0][2] = W; r[0][3] = y0;
        r[1][0] = 0; r[1][1] = y1; r[1][2] = W; r[1][3] = H - y1;
        return;
    }
    if (g_line.on && n == 2 && !g_line.p0_left) for (int i = 0; i < 4; ++i) std::swap(r[0][i], r[1][i]);
}
// a part's picture in it: the whole part, or (wider than 16:9) a 16:9 picture across its middle
void split_picture(const int *part, float out[4]) {
    const float pw = part[2], ph = part[3], w = std::min(pw, ph * 16.0f / 9.0f);
    out[0] = part[0] + (pw - w) / 2; out[1] = part[1]; out[2] = w; out[3] = ph;
}

// The clock the VS Battle panel's host-drawn moments run by (the item pop-up, the first-time tips): the wall
// clock in the live game; in a test run the game's frame count (30 a second), so its pictures repeat run to
// run (as ui.mm's course-arrow bob). The wall clock made the pop-up's size, and whether it was still up, depend
// on how fast the machine ran the frames.
static double hud_clock() { return g_settings_live ? plat::now() : g_step_frame / 30.0; }

@implementation GameRenderer (Split)

// Split screen: one map for everyone -- player 1's game's touch-screen map, which shows every player,
// see-through as the corner map, its picture centred where the parts meet (two: at the foot of the line between
// them; three or four: where the lines cross)
// Co-op too: the one map, every player's head on it (drawMapPlayers:
// player 1's touch screen shows only player 1's own marker); with three parts in a 2x2 grid the empty quarter's big
// map is it How much of an overlay the app draws on the game's picture shows through the game's screen fade (its
// master brightness and the scene fade's brightness blend): 1 none, 0 faded out -- the co-op team counter and the
// corner maps stood at full strength over a picture still fading in from white
- (float)overlayFade {
    if (!_have_hp) return 1;
    float v = 1;
    const uint32_t mb = [self mainIsTop] ? _hp.master_top : _hp.master_bottom, mode = (mb >> 14) & 3;
    if (mode == 1 || mode == 2) v *= 1 - std::min(mb & 31u, 16u) / 16.0f;
    const uint32_t eff = (_hp.bldcnt >> 6) & 3;
    if ((_hp.bldcnt & 0x10) && (eff == 2 || eff == 3)) v *= 1 - std::min(_hp.bldy & 31u, 16u) / 16.0f;
    return v;
}

// Every player on a map drawn from player 1's touch screen (box: the whole touch screen's place in the window): their
// direction arrow, close by their marker on the side they face, and in co-op their head, player 1's last, on top (VS's
// markers are the game's own, in the map's picture); size: a marker's height
- (void)drawMapPlayers:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt box:(const Box &)b size:(float)hh alpha:(float)a heads:(bool)heads {
    id<MTLRenderPipelineState> hp = a < 0.996f ? [self splitPipe:fmt blend:true faded:true] : [self splitPipe:fmt blend:true];
    if (!hp || a <= 0.004f) return;
    [enc setRenderPipelineState:hp];   sm64ds_bind_samplers(_device, enc);   // (the Slang shaders' samplers)
    if (a < 0.996f) [enc setFragmentBytes:&a length:sizeof a atIndex:0];   // (the faded pipeline's strength)
    const float sx = b.w / DS_W, sy = b.h / DS_H;
    const int n = heads ? std::min(g_coop_n, 4) : 4;
    auto put = [&](id<MTLTexture> t, float cx, float cy, float w, float h) {
        if (!t) return;
        [enc setViewport:(MTLViewport){cx - w / 2, cy - h / 2, w, h, 0.0, 1.0}];
        [enc setFragmentTexture:t atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    };
    for (int pass = 0; pass < (heads ? 2 : 1); ++pass)   // (the arrows first: none over a head)
        for (int p = n - 1; p >= 0; --p) {
            uint32_t m = 0;
            if (!ok(game_call_coop_mark(&g_game, (uint32_t)p, &m), "game_coop_mark") || !(m >> 31)) continue;
            const float x = (float)((int)(m & 0x1FF) - 128), y = (float)((int)(m >> 9 & 0x1FF) - 128);
            if (x < _map_ext[0] - 4 || x > _map_ext[2] + 4 || y < _map_ext[1] - 4 || y > _map_ext[3] + 4) continue;   // (off the map's picture)
            const float cx = b.x + x * sx, cy = b.y + y * sy;
            if (pass == 0) {
                const int face = (int)((m >> 18 & 63) << 5 | (m >> 26 & 31));
                const float t = face * 6.2831853f / 2048, r = hh * 0.98f, s = hh * 0.82f;   // (as big beside its head as the one-player map's)
                put(map_arrow_texture(face, _device), cx + std::sin(t) * r, cy - std::cos(t) * r, s, s);
            } else if (id<MTLTexture> t = vs_head_texture((int)(m >> 24 & 3), g_coop_cols[p] & 7, _device))
                put(t, cx, cy, hh * t.width / t.height, hh);
        }
}

// Co-op with three parts in a 2x2 grid: the quarter left over shows player 1's course map, large, with every player's
// head at their place on it (fill the empty quarter) -- the game's own map picture (player 1's touch screen,
// its extent _map_ext) and the players' places on it as player 1's part draws it (game_coop_mark)
- (void)drawCoopQuarter:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt width:(int)W height:(int)H {
    if (g_coop_n < 3 || g_opt.split != 3 || !_have_hp) return;
    int cols = 2, rows = 1;
    split_layout(3, W, H, &cols, &rows);
    if (cols * rows != 4) return;   // (three in a row or a column: no quarter left)
    int r[4][4];
    split_rects(3, W, H, r);
    const float qx = (float)r[3][0], qy = (float)r[3][1], qw = (float)r[3][2], qh = (float)r[3][3];
    const int i = [self mainIsTop] ? 1 : 0;   // (the touch screen: the map)
    if (qw < 8 || qh < 8) return;
    // (drawn whole, then veiled in the screen fade's colour -- white fading in at a course's start, black out -- as the
    //  parts' pictures fade: it stood black among them, then a dim map)
    const float k = [self overlayFade];
    bool white = false;
    {
        const uint32_t mb = [self mainIsTop] ? _hp.master_top : _hp.master_bottom;
        white = ((mb >> 14) & 3) == 1 || ((_hp.bldcnt & 0x10) && ((_hp.bldcnt >> 6) & 3) == 2);
    }
    auto veil = [&] {
        if (k >= 0.996f) return;
        const float c[4] = {white ? 1.0f : 0.0f, white ? 1.0f : 0.0f, white ? 1.0f : 0.0f, 1 - k};
        [enc setViewport:(MTLViewport){0.0, 0.0, (double)W, (double)H, 0.0, 1.0}];
        [enc setRenderPipelineState:_blend];
        [self quad:enc box:Box{qx, qy, qw, qh, true} tex:nil color:c width:W height:H mode:0];
    };
    if (!_hp.play || !g_in_play || !_screen[i] || !(_map_ext[2] > _map_ext[0] && _map_ext[3] > _map_ext[1])) { veil(); return; }   // (out of play: the veil alone)
    const float ew = (float)(_map_ext[2] - _map_ext[0]), eh = (float)(_map_ext[3] - _map_ext[1]);
    const float s = std::min(qw * 0.86f / ew, qh * 0.86f / eh);   // (the map's picture as large as fits, a margin round it)
    const float mx = qx + (qw - ew * s) / 2, my = qy + (qh - eh * s) / 2;   // (its top-left in the window)
    const Box b{mx - _map_ext[0] * s, my - _map_ext[1] * s, DS_W * s, DS_H * s, true};
    [enc setViewport:(MTLViewport){0.0, 0.0, (double)W, (double)H, 0.0, 1.0}];
    [enc setScissorRect:MTLScissorRect{(NSUInteger)qx, (NSUInteger)qy, (NSUInteger)qw, (NSUInteger)qh}];
    [enc setRenderPipelineState:_blend];
    static const float tint[4] = {1, 1, 1, 1};
    _map_key_screen = i;
    [self quad:enc box:b tex:_screen[i] color:tint width:W height:H mode:1 screen:i];
    _map_key_screen = -1;
    [self drawMapPlayers:enc format:fmt box:b size:std::max(12.0f, std::min(qw, qh) * 0.085f) alpha:1 heads:true];
    veil();
    [enc setScissorRect:MTLScissorRect{0, 0, (NSUInteger)W, (NSUInteger)H}];
    [enc setViewport:(MTLViewport){0.0, 0.0, (double)W, (double)H, 0.0, 1.0}];
}

// The maps in split screen: one shared map, or -- three or four parts in a row (an ultra-wide window) -- each player's
// own, at the foot of their part ("Each player's own map"; the shared one sat over the middle
// player's picture). Each is player 1's touch-screen map, every player's head on it in co-op
static int split_map_row_parts(int W, int H) {
    if (g_opt.split < 3) return 0;
    int c = 2, r = 1;
    split_layout(std::clamp(g_opt.split, 2, 4), W, H, &c, &r);
    return r == 1 && c >= 3 ? std::min(c, 4) : 0;
}
- (int)splitMapCount:(int)W height:(int)H {
    const int n = split_map_row_parts(W, H);
    return n ? n : 1;
}
- (bool)splitMapBox:(int)W height:(int)H box:(Box *)out picture:(float *)pic {
    return [self splitMapBox:W height:H index:0 box:out picture:pic];
}
// The split-screen map k's place (the whole touch screen's box, and the map's own picture in it), or false when none
// is drawn (not in play, not touchless, co-op's empty quarter showing the map instead)
- (bool)splitMapBox:(int)W height:(int)H index:(int)k box:(Box *)out picture:(float *)pic {
    if (!_have_hp || !_hp.play || !touchless() || !g_in_play) return false;
    if (g_coop_n >= 3 && g_opt.split == 3) {   // (drawCoopQuarter's map: the one map)
        int c = 2, r = 1;
        split_layout(3, W, H, &c, &r);
        if (c * r == 4) return false;
    }
    const int i = [self mainIsTop] ? 1 : 0;   // (the touch screen)
    if (!_screen[i] || !(_map_ext[2] > _map_ext[0] && _map_ext[3] > _map_ext[1])) return false;
    static const float sizes[3] = {0.25f, 0.32f, 0.4f};
    // (bigger in a game shared on one screen: as Mario Kart does, a map across the middle)
    const float ih = std::min(W, H) * sizes[std::clamp(g_set.map_size, 0, 2)] * (local_players() > 1 ? (g_opt.split == 2 ? 1.25f : 1.2f) : (g_opt.split == 2 ? 0.8f : 0.6f)), iw = ih * DS_W / DS_H;
    const float sx = iw / DS_W, sy = ih / DS_H;
    const float ex = (_map_ext[0] + _map_ext[2]) * 0.5f, ey = (_map_ext[1] + _map_ext[3]) * 0.5f, eh = (_map_ext[3] - _map_ext[1]) * sy;
    // where: one row of parts -- at the foot of the middle line; one column -- at the right end of the middle line;
    // a grid -- where the lines cross
    int cols = 2, rows = 1;
    split_layout(std::clamp(g_opt.split, 2, 4), W, H, &cols, &rows);
    const float ew = (_map_ext[2] - _map_ext[0]) * sx, edge = std::min(W, H) * 0.025f;
    float cx = cols == 1 ? W - edge - ew * 0.5f : W * 0.5f;
    float cy = rows == 1 ? H - edge - eh * 0.5f : H * 0.5f;
    if (const int np = split_map_row_parts(W, H); np) {   // (in a row: map k in part k's bottom-right corner, sized to it)
        if (k < 0 || k >= np) return false;
        int r[4][4];
        split_rects(g_opt.split, W, H, r);
        const float pw = (float)r[k][2], ph = (float)r[k][3];
        if (pw <= 0 || ph <= 0) return false;
        const float jh = std::min(pw, ph) * sizes[std::clamp(g_set.map_size, 0, 2)] * 0.85f, jw = jh * DS_W / DS_H;
        const float jx = jw / DS_W, jy = jh / DS_H, jew = (_map_ext[2] - _map_ext[0]) * jx, jeh = (_map_ext[3] - _map_ext[1]) * jy;
        const float e2 = std::min(pw, ph) * 0.03f;
        const float qx = r[k][0] + pw - e2 - jew * 0.5f, qy = r[k][1] + ph - e2 - jeh * 0.5f;
        *out = Box{qx - ex * jx, qy - ey * jy, jw, jh, true};
        if (pic) { pic[0] = out->x + _map_ext[0] * jx; pic[1] = out->y + _map_ext[1] * jy; pic[2] = jew; pic[3] = jeh; }
        return true;
    }
    if (k != 0) return false;
    if (g_line.on && g_opt.split == 2 && split2_rows()) {
        // (above and below: the map at the line's right end, on it where it tilts)
        cy = std::clamp(rows_line_y(W, H, cx), edge + eh * 0.5f, H - edge - eh * 0.5f);
    } else if (g_line.on && g_opt.split == 2) {   // co-op's moving line: on the line itself, at the map's height -- not the
        // window's middle, which the leaning or slid line can leave deep in one half, over its players (the map hid
        // the bottom-left Yoshi). The line: through (W * fx, H / 2), its normal (cos, -sin) of its angle
        // (splitCompose), so x = W * fx + tan(ang) * (cy - H / 2)
        cx = W * 0.5f + std::tan(g_line.ang) * (cy - H * 0.5f);
        cx = std::clamp(cx, edge + ew * 0.5f, W - edge - ew * 0.5f);
    }
    *out = Box{cx - ex * sx, cy - ey * sy, iw, ih, true};
    if (pic) { pic[0] = out->x + _map_ext[0] * sx; pic[1] = out->y + _map_ext[1] * sy; pic[2] = ew; pic[3] = eh; }
    return true;
}

// The black line between the parts, over their pictures -- broken where the shared map's picture is
- (void)drawSplitLines:(id<MTLRenderCommandEncoder>)enc width:(int)W height:(int)H {
    float L[3][4];
    const int n = split_lines(g_opt.split, W, H, L);
    if (!n) return;
    Box mb;
    float pic[4];
    const bool gap = !split_map_row_parts(W, H) && [self splitMapBox:W height:H box:&mb picture:pic];   // (maps in the parts: no gap)
    static const float black[4] = {0, 0, 0, 1};
    [enc setViewport:(MTLViewport){0.0, 0.0, (double)W, (double)H, 0.0, 1.0}];
    [enc setRenderPipelineState:_blend];
    auto fill = [&](float x, float y, float w, float h) { if (w > 0 && h > 0) [self quad:enc box:Box{x, y, w, h, true} tex:nil color:black width:W height:H mode:0]; };
    for (int k = 0; k < n; ++k) {
        const float x = L[k][0], y = L[k][1], w = L[k][2], h = L[k][3];
        const bool down = h > w;
        const bool hit = gap && x < pic[0] + pic[2] && x + w > pic[0] && y < pic[1] + pic[3] && y + h > pic[1];
        if (!hit) { fill(x, y, w, h); continue; }
        if (down) { fill(x, y, w, pic[1] - y); fill(x, pic[1] + pic[3], w, y + h - (pic[1] + pic[3])); }
        else { fill(x, y, pic[0] - x, h); fill(pic[0] + pic[2], y, x + w - (pic[0] + pic[2]), h); }
    }
}

- (void)drawSplitMap:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt width:(int)W height:(int)H {
    if (!_have_hp || !_hp.play || !touchless() || !g_in_play) return;
    const int i = [self mainIsTop] ? 1 : 0;   // (the touch screen)
    static const float alphas[4] = {0.25f, 0.5f, 0.75f, 1.0f};
    const float fade = g_coop_n > 1 ? [self overlayFade] : 1;   // (co-op: with the screen's fade, as its other overlays)
    const float tint[4] = {1, 1, 1, alphas[std::clamp(g_set.map_opacity, 0, 3)] * fade};
    if (tint[3] <= 0.004f) return;
    const int mode = _hires && _t3 && (int)_hp.three_d == i ? 3 : 1;
    [enc setViewport:(MTLViewport){0.0, 0.0, (double)W, (double)H, 0.0, 1.0}];
    [enc setRenderPipelineState:_blend];
    for (int k = 0, n = [self splitMapCount:W height:H]; k < n; ++k) {
        Box b;
        if (![self splitMapBox:W height:H index:k box:&b picture:nullptr]) continue;
        [enc setViewport:(MTLViewport){0.0, 0.0, (double)W, (double)H, 0.0, 1.0}];
        [enc setRenderPipelineState:_blend];
        _map_key_screen = i;
        [self quad:enc box:b tex:_screen[i] color:tint width:W height:H mode:mode screen:i];
        _map_key_screen = -1;
        [self drawSuperMapGlow:enc box:b width:W height:H];
        if (g_coop_n <= 1 && local_players() > 1)   // (VS: the way each player faces, by the game's small markers -- 14 DS dots high)
            [self drawMapPlayers:enc format:fmt box:b size:14 * b.h / DS_H alpha:tint[3] heads:false];
        // (each marker has its own viewport: the whole window's back, for the next map and Battle's clock)
        [enc setViewport:(MTLViewport){0.0, 0.0, (double)W, (double)H, 0.0, 1.0}];
    }
}

// VS as one game: each player's HUD in their part (the Mario Kart example) -- the time at the top
// middle, their stars and coins at the OUTER top corner (left parts on the left, right parts on the right),
// their place under them: stars, then coins, as the game picks its winner
// Co-op: the labels on a part of the window (lead: the group whose part it is) -- for each of its players out of
// the course, holding Select to leave, or in a bubble (choosing / waiting for a pop), stacked up from the part's foot
- (void)coopLabels:(id<MTLRenderCommandEncoder>)enc part:(int)lead x:(float)x y:(float)y w:(float)w h:(float)h small:(bool)small {
    const double now = plat::now();
    int members = 0;
    for (int m = 0; m < g_coop_n && m < 4; ++m) members += g_coop_lead[m] == lead;
    float yy = y + h * 0.975f;   // (near the part's foot)
    for (int m = g_coop_n - 1; m >= 0; --m) {
        if (m >= 4 || g_coop_lead[m] != lead) continue;
        const char *s = (g_coop_out_mask >> m & 1) ? "Out until the next course"
                      : g_coop_sel_at[m] > 0 && now - g_coop_sel_at[m] >= 0.6 ? "Keep holding to leave"
                      : (g_coop_bub_mask >> (4 + m) & 1) ? (g_coop_bub_mask >> (8 + m) & 1 ? "L or R: colour    A: start" : "L or R: character    A: start")
                      : (g_coop_bub_mask >> m & 1) ? (g_coop_bub_mask >> (8 + m) & 1 ? "L or R: colour    A teammate pops you" : "L or R: character    A teammate pops you") : nullptr;
        if (!s) continue;
        s = i18n::tr(s);   // (the game's language)
        char buf[160];
        if (members > 1) { std::snprintf(buf, sizeof buf, "P%d  %s", m + 1, s); s = buf; }
        id<MTLTexture> t = vs_label_texture(s, _device);
        if (!t) continue;
        const float u = std::min(w, h * 16.0f / 9.0f) / 1920.0f;
        float th = 92 * u * (small ? 1.4f : 1.1f), tw = th * t.width / t.height;
        if (tw > w * 0.92f) { th *= w * 0.92f / tw; tw = w * 0.92f; }   // (a narrow part: smaller, to fit)
        yy -= th * 1.1f;
        [enc setViewport:(MTLViewport){x + (w - tw) / 2, yy, tw, th, 0.0, 1.0}];
        [enc setFragmentTexture:t atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    }
}

// A player's small POWER meter (health 0-7: the wedges left), its middle at (cx, cy), ph high; ds: a DS pixel in the
// window (its shadow's); k: the fade. Leaves its own pipeline set
- (void)drawPie:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt health:(int)hp x:(float)cx y:(float)cy height:(float)ph ds:(float)ds fade:(float)k {
    static id<MTLTexture> pies[9];
    static bool tried;
    if (!tried) {
        tried = true;
        for (int h = 0; h < 9; ++h) {
            std::vector<uint32_t> px;
            uint32_t w = 0, hh = 0;
            const std::string name = "pie_" + std::to_string(h);
            if (!load_png_premultiplied(addon_textures_dir() + "/vs_board/" + name + ".png", px, w, hh) && !rom_pictures::picture_premultiplied(name, px, w, hh)) continue;
            MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:hh mipmapped:NO];
            pies[h] = [_device newTextureWithDescriptor:d];
            [pies[h] replaceRegion:MTLRegionMake2D(0, 0, w, hh) mipmapLevel:0 withBytes:px.data() bytesPerRow:w * 4];
        }
    }
    id<MTLTexture> t = hp >= 0 && hp <= 8 ? pies[hp] : nil;
    id<MTLRenderPipelineState> ps = [self splitPipe:fmt blend:true faded:k < 1];
    if (!t || !ps || k <= 0.004f) return;
    const float pw = ph * t.width / t.height;
    [self hudShadow:enc format:fmt tex:t x:cx - pw / 2 y:cy - ph / 2 w:pw h:ph ds:ds fade:k];
    [enc setRenderPipelineState:ps];   sm64ds_bind_samplers(_device, enc);
    if (k < 1) [enc setFragmentBytes:&k length:sizeof k atIndex:0];
    [enc setViewport:(MTLViewport){cx - pw / 2, cy - ph / 2, pw, ph, 0.0, 1.0}];
    [enc setFragmentTexture:t atIndex:0];
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
}

// Co-op: the small POWER meters the game asked for by its lives rows (HiresPresent::coop_pie), drawn here from the
// approved hi-res pie (textures/vs_board/pie_<health>.png; without the pack, core/ui/rom_pictures') -- the game's own sprite scaled down came out blocky. part:
// where this renderer's whole picture is in the window (x, y, w, h). Each goes where its row's sprites went: through
// the play 2D's place in that picture as the screen was drawn (_hud2d), and, with the counters drawn out at the wide
// edges (the PPU's hud zones: the play margins drawn, Widescreen HUD at the edges), the margins' columns toward its side as
// the row went. (It had gone by the picture's edges, right only for a 16:9 picture with the counters drawn out: in a
// 16:10 window -- the moving line's whole-window pictures, the quarters, no margins -- it sat over the head and the x
// of the lives row; in the fixed halves, the 2D a band at their top, it was drawn too big)
- (void)drawCoopPies:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt part:(const float *)part {
    if (!_have_hp || !_hp.play || !_hud2d_ok) return;
    const float *m = _hud2d;
    const float bx = part[0] + m[0] * part[2], bw = m[2] * part[2], by = part[1] + m[1] * part[3], bh = m[3] * part[3] * m[5];
    const float s = bh / DS_H;   // (window pixels a DS row)
    const int i = (int)(_hp.three_d & 1);
    const int out = (_hp.wide_play >> i & 1) && g_set.widescreen && g_set.hud_wide ? _wm_m[i] : 0;   // (as ppu_hud_shift)
    for (uint32_t v : _hp.coop_pie) {
        if (!(v >> 31)) continue;
        const int hp = (int)(v >> 24 & 15), x = (int)(v & 0x3FF) - 256, y = (int)(v >> 10 & 0xFF) - 64;
        const float xs = (float)(x + (x >= 128 ? out : -out));   // (its row's side: the zone the PPU moved the row by)
        [self drawPie:enc format:fmt health:hp x:bx + ((xs / DS_W - 0.5f) * m[4] + 0.5f) * bw y:by + y * s height:15.0f * s ds:s fade:1];
    }
}

// VS Battle: one player's own pieces -- the lives and POWER panel, the row of what they carry under it, the pop-up as X
// changes it and the first-time tips -- in split screen's parts (drawSplitHud) and in the one picture of a match alone or
// over a network (drawBattleAlone). part: where their corner is (left, top: which one); pic: the 16:9 picture in it, for
// what shows in its middle; u: the pieces' scale; ds: a DS pixel in the window; k: the screen's fade
- (void)drawBattlePart:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt player:(int)p battle:(uint32_t)bt weapon:(uint32_t)wp
                  part:(const float *)part picture:(const float *)pic left:(bool)left top:(bool)at_top scale:(float)u ds:(float)ds fade:(float)k {
    if (!(bt >> 31) || k <= 0.004f) return;
    const bool faded = k < 0.996f;
    id<MTLRenderPipelineState> ps = [self splitPipe:fmt blend:true faded:faded];
    if (!ps) return;
    const float px = pic[0], py = pic[1], pw = pic[2], ph = pic[3], pad = kRowPad * u;
    float stack = at_top ? part[1] + pad : part[1] + part[3] - pad;   // (the next piece's top edge, or its bottom edge)
    auto put = [&](id<MTLTexture> t, float x, float y, float w, float h) {
        if (!t) return;
        [self hudShadow:enc format:fmt tex:t x:x y:y w:w h:h ds:ds fade:k];
        [enc setRenderPipelineState:ps];
        if (faded) [enc setFragmentBytes:&k length:sizeof k atIndex:0];
        [enc setViewport:(MTLViewport){x, y, w, h, 0.0, 1.0}];
        [enc setFragmentTexture:t atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    };
    auto corner = [&](id<MTLTexture> t) {
        if (!t) return;
        const float th = kRowTh * u, tw = th * t.width / t.height, x = left ? part[0] + pad : part[0] + part[2] - pad - tw;
        put(t, x, at_top ? stack : stack - th, tw, th);
        stack += (at_top ? 1.0f : -1.0f) * (th + kRowGap * u);
    };
    const int col = (g_vs_colours >> 31) ? (int)((g_vs_colours >> (8 * p)) & 0x7F) : p;   // (the colour page's picks)
    corner(vs_battle_texture((int)(bt & 0xF), (int)((bt >> 4) & 0xFF), (bt >> 12) & 1, col, _device));
    if (!(wp >> 31)) return;
    // (X changes what you use, A uses it -- the row of what this player has under the lives marker, the
    //  selected one framed; as X changes it, the item large in the middle of the part a moment)
    const int sel = (int)(wp & 7);
    corner(vs_items_texture(sel, (int)((wp >> 4) & 15), (int)((wp >> 8) & 15), (int)((wp >> 12) & 15), col, _device, (int)((wp >> 19) & 1), (int)((wp >> 20) & 3)));
    {   // first-time tips, once each a player a session: a weapon (change and fire), an egg (pick and throw),
        //  weapons left where they fell -- a line low on their part for four seconds
        static bool shown[4][4];
        static double tip_at[4] = {-1, -1, -1, -1};
        static int tip_kind[4];
        const int q = p & 3, wpn = (int)(((wp >> 4) & 15) + ((wp >> 8) & 15) + ((wp >> 19) & 1)), eggs = (int)((wp >> 12) & 15);
        const bool dropped = (wp >> 18) & 1;
        const double now = hud_clock();
        int want = 0;
        if (wpn > 0 && !shown[q][1]) want = 1;
        else if (eggs > 0 && !shown[q][2]) want = 2;
        if (dropped && !shown[q][3]) want = 3;
        if (want == 3 && tip_kind[q] != 3) { shown[q][3] = true; tip_at[q] = now; tip_kind[q] = 3; }   // (news: at once)
        else if (want && (tip_at[q] < 0 || now - tip_at[q] > 4.0)) { shown[q][want] = true; tip_at[q] = now; tip_kind[q] = want; }
        if (tip_at[q] >= 0 && now - tip_at[q] < 4.0)
            if (id<MTLTexture> t = vs_tip_texture(tip_kind[q], _device)) {
                float th = std::min(ph * 0.06f, pw * 0.09f), tw = th * t.width / t.height;
                if (tw > pw * 0.9f) { tw = pw * 0.9f; th = tw * t.height / t.width; }
                put(t, px + (pw - tw) / 2, py + ph * 0.74f, tw, th);
            }
    }
    static double pop_at[4] = {-1, -1, -1, -1};
    static int pop_sel[4] = {-1, -1, -1, -1};
    const double now = hud_clock();
    if ((wp >> 16) & 1) { if (pop_sel[p & 3] != sel || pop_at[p & 3] < 0) { pop_sel[p & 3] = sel; pop_at[p & 3] = now; } }
    else { pop_at[p & 3] = -1; pop_sel[p & 3] = -1; }
    if (pop_at[p & 3] >= 0 && now - pop_at[p & 3] < 0.9)
        if (id<MTLTexture> t = vs_item_pop_texture(sel, col, _device)) {   // (the icon large; under it the name in the
            const float since = (float)(now - pop_at[p & 3]);                //  headings' gold lettering, as the pick-up banner)
            const float pop = since < 0.12f ? 0.6f + 0.55f * since / 0.12f : since < 0.24f ? 1.15f - 0.15f * (since - 0.12f) / 0.12f : 1.0f;
            const float ih = std::min(pw * 0.3f, ph * 0.2f) * pop, iw = ih * t.width / t.height;
            put(t, px + (pw - iw) / 2, py + ph * 0.36f - ih / 2, iw, ih);
            static const char *kName[5] = {"BASIC MOVES!", "EGGS!", "BOB-OMB CANNON!", "BULLET BILL!", "BLUE SHELL!"};
            if (id<MTLTexture> g = vs_gold_texture(kName[std::clamp(sel, 0, 4)], false, _device)) {
                float gh = ih * 0.3f, gw = gh * g.width / g.height;   // (the same letter height for every name)
                if (gw > pw * 0.9f) { gw = pw * 0.9f; gh = gw * g.height / g.width; }
                put(g, px + (pw - gw) / 2, py + ph * 0.36f + ih / 2 + gh * 0.1f, gw, gh);
            }
        }
}

// VS Battle in one picture (Practice, a network game): this machine's player's pieces, where split screen puts a
// full-width part's -- the top left -- or at the right with the map in that corner. Shown while the game would show its
// own counters (game_battle_view): not on the pause, the exit screen or the results. view: the game's picture
- (void)drawBattleAlone:(id<MTLRenderCommandEncoder>)enc picture:(const Box &)view width:(float)W height:(float)H {
    if (!_have_hp || !_hg.battle_view || !view.on) return;
    const int p = (int)(_hg.battle_view_v & 3);
    float part[4] = {view.x, view.y, view.w, view.h};
    if (!g_set.hud_wide) {   // (Widescreen HUD off: the counters' place, the middle 4:3)
        const float w = std::min(view.w, view.h * DS_W / DS_H);
        part[0] += (view.w - w) / 2; part[2] = w;
    }
    const float pw = std::min(view.w, view.h * 16.0f / 9.0f), pic[4] = {view.x + (view.w - pw) / 2, view.y, pw, view.h};
    sm64ds_bind_samplers(_device, enc);
    [self drawBattlePart:enc format:_out_format player:p battle:_hg.battle_me weapon:_hg.battle_me_weapon part:part picture:pic
                    left:_corner != 0 top:true scale:pw / 1920.0f ds:view.h / 192.0f fade:[self overlayFade]];
    [enc setViewport:(MTLViewport){0, 0, (double)W, (double)H, 0.0, 1.0}];
    [enc setRenderPipelineState:_pipe];
}

- (void)drawSplitHud:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt width:(int)W height:(int)H {
    const int n = local_players();
    g_hud_win_w = W; g_hud_win_h = H;
    [self drawCoopQuarter:enc format:fmt width:W height:H];   // (co-op, three parts: the empty quarter -- its map, or the fade)
    if (g_coop_n > 1) {   // (co-op: the shared map's heads, drawSplitMap's map under them)
        for (int k = 0, nm = [self splitMapCount:W height:H]; k < nm; ++k) {
            Box mb;
            float pic[4];
            if ([self splitMapBox:W height:H index:k box:&mb picture:pic])
                [self drawMapPlayers:enc format:fmt box:mb size:std::max(10.0f, MAP_HEAD * mb.h / DS_H) alpha:[self overlayFade] heads:true];
        }
        [enc setViewport:(MTLViewport){0.0, 0.0, (double)W, (double)H, 0.0, 1.0}];
    }
    if (g_coop_n > 1 && g_opt.split >= 2 && _have_hp && _hp.play) {   // co-op: labels on a part, for each of its players
        id<MTLRenderPipelineState> ps = [self splitPipe:fmt blend:true];
        if (!ps) return;
        [enc setRenderPipelineState:ps];   sm64ds_bind_samplers(_device, enc);   // (the Slang shaders' samplers)
        int r[4][4];
        split_hud_rects(g_opt.split, W, H, r);
        {   // each part's sounds from where it is (a part a group: the pans follow the parts)
            static int pw_ = 0, ph_ = 0, pn_ = 0;   // (pn_: the parts, and two above and below another shape)
            const int pn = g_opt.split * 2 + (split2_rows() ? 1 : 0);
            if (W != pw_ || H != ph_ || pn != pn_) { pw_ = W; ph_ = H; pn_ = pn; split_pans(g_opt.split, W, H); }
        }
        uint32_t team = 0;   // (the team's counters: once, across the top middle -- the parts keep each player's lives)
        if (ok(game_call_coop_team(&g_game, &team), "game_coop_team") && (team >> 31)) {
            if ([self coopHudReady]) {
                // (above and below: on the line, at its left end -- the team's things on the line between the halves, the map
                //  at its right, each player's own at their half's outer left corner; else across the top middle)
                const float ds = (float)_hud_h / DS_H, k = [self overlayFade];   // (with the screen's fade)
                const bool rows = g_opt.split == 2 && split2_rows();
                const float tx = rows ? kCoopHudPad * ds : W * 0.5f;
                // (side by side: level with the game's own lives rows, y 10)
                const float ty = !rows ? (coop_rows_host() ? kCoopHudPad + kCoopHudIcon : 10.0f) * ds : g_line.on ? rows_line_y(W, H, tx + 50 * ds) : H * 0.5f;
                [self drawCoopTeam:enc team:team x:tx y:ty centre:!rows fade:k width:W height:H];
                [enc setRenderPipelineState:ps];   sm64ds_bind_samplers(_device, enc);
            }
        }
        if ((g_opt.split == 2 && split2_rows()) || coop_rows_host()) {   // above and below, or fixed quarters: each player's lives
            // row, full size, at their part's outer corner (the game leaves its own rows out -- game_coop_hud_left bit 5 or 6
            // -- while its team counters are the host's: team)
            [self drawRowsLives:enc format:fmt width:W height:H rects:r fade:[self overlayFade] on:(team >> 31) != 0];
            [enc setRenderPipelineState:ps];
        } else {   // (each part's small meters, by its own picture: with the moving line the whole window, its HUD on its side)
            int dr[4][4];
            split_draw_rects(g_opt.split, W, H, dr);
            for (int p = 0; p < g_opt.split && p < 4; ++p) {
                GameRenderer *v = p == 0 ? self : _views[p];
                const float part[4] = {(float)dr[p][0], (float)dr[p][1], (float)dr[p][2], (float)dr[p][3]};
                if (v) [v drawCoopPies:enc format:fmt part:part];
                [enc setRenderPipelineState:ps];
            }
        }
        for (int p = 0; p < g_opt.split && p < 4; ++p) {
            float pic[4];
            split_picture(r[p], pic);
            [self coopLabels:enc part:g_part_player[p] x:pic[0] y:pic[1] w:pic[2] h:pic[3] small:g_opt.split > 2];
        }
        return;
    }
    if (n >= 2 && g_opt.split >= 2) [self drawSuperBanner:enc picture:Box{0, 0, (float)W, (float)H, true} width:W height:H];
    if (n < 2 || g_opt.split < 2 || !_have_hp || !_hp.play || g_vs_time == ~0u) return;
    id<MTLRenderPipelineState> ps = [self splitPipe:fmt blend:true];
    if (!ps) return;
    [enc setRenderPipelineState:ps];   sm64ds_bind_samplers(_device, enc);   // (the Slang shaders' samplers)
    float ds_px = 1;   // (the part's DS pixel: its picture's height / 192 -- the HUD shadow's offset and softness)
    auto put = [&](id<MTLTexture> t, float x, float y, float w, float h) {
        if (!t) return;
        if (g_set.hud_shadow) { [self hudShadow:enc format:fmt tex:t x:x y:y w:w h:h ds:ds_px fade:1]; [enc setRenderPipelineState:ps]; }
        [enc setViewport:(MTLViewport){x, y, w, h, 0.0, 1.0}];
        [enc setFragmentTexture:t atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    };
    int r[4][4];
    split_rects(g_opt.split, W, H, r);
    const uint32_t *sc = g_vs_hud_scores;
    auto coins = [&](int p) { return (int)((sc[p] >> 8) & 0x3FF); };
    auto better = [&](int a, int b) { const int sa = sc[a] & 0xFF, sb = sc[b] & 0xFF; return sa != sb ? sa > sb : coins(a) > coins(b); };
    bool any = false, level = true;
    int worst = 0, rank[4] = {};
    for (int p = 0; p < n; ++p) if (sc[p] != ~0u) any |= (sc[p] & 0x3FFFF) != 0;
    for (int p = 0; p < n; ++p) {
        if (sc[p] == ~0u) continue;
        for (int q = 0; q < n; ++q) if (q != p && sc[q] != ~0u) { if (better(q, p)) ++rank[p]; if ((sc[p] ^ sc[q]) & 0x3FFFF) level = false; }
        worst = std::max(worst, rank[p]);
    }
    {   // each player's sounds from where their part is (the layout follows the window's shape)
        static int pw_ = 0, ph_ = 0, pn_ = 0;   // (pn_: the players, and two above and below another shape)
        const int pn = n * 2 + (split2_rows() ? 1 : 0);
        if (W != pw_ || H != ph_ || pn != pn_) { pw_ = W; ph_ = H; pn_ = pn; split_pans(n, W, H); }
    }
    bool time_shown = false;   // (VS Star mode's TIME: the same for everyone, drawn once after the parts)
    for (int p = 0; p < n && p < 4; ++p) {
        float pic[4];
        split_picture(r[p], pic);   // (the moment's pop-ups at the picture's own middle: a part wider than 16:9 has bars)
        const float px = pic[0], py = pic[1], pw = pic[2], ph = pic[3];
        ds_px = ph / 192.0f;
        const bool left = r[p][0] + r[p][2] * 0.5f <= W * 0.5f + 1;   // (the window's left half: the HUD on the outer, left edge)
        // One rule for each player's own pieces, as co-op's: at their part's outer corner of the window --
        // right-hand parts' on the right, left-hand and full-width ones' on the left; the top row's
        // at the top, the others' at the bottom, stacked inward; at the window's scale, the size co-op's are (its lives
        // rows: Battle's panel; its team counter: the stars and coins). They had been at each part's 16:9 picture's scale
        // -- half size in a half -- and above and below in the picture's middle, not the half's edge
        const float uw = std::min((float)W, H * 16.0f / 9.0f) / 1920.0f * hud_parts_scale(n), padw = kRowPad * uw;
        const bool at_top = r[p][1] <= 1;
        float stack = at_top ? r[p][1] + padw : r[p][1] + r[p][3] - padw;   // (the next piece's top edge, or its bottom edge)
        ds_px = H / 192.0f;   // (the shadow as co-op's counters')
        auto corner = [&](id<MTLTexture> t, float th) {
            if (!t) return;
            const float tw = th * t.width / t.height, x = left ? r[p][0] + padw : r[p][0] + r[p][2] - padw - tw;
            put(t, x, at_top ? stack : stack - th, tw, th);
            stack += (at_top ? 1.0f : -1.0f) * (th + kRowGap * uw);
        };
        uint32_t bt = 0;
        if (ok(game_call_battle(&g_game, (uint32_t)p, &bt), "game_battle") && (bt >> 31)) {   // VS Battle: the player's lives and power
            uint32_t wp = 0;
            if (!ok(game_call_battle_weapon(&g_game, (uint32_t)p, &wp), "game_battle_weapon")) wp = 0;
            const float part[4] = {(float)r[p][0], (float)r[p][1], (float)r[p][2], (float)r[p][3]};
            [self drawBattlePart:enc format:fmt player:p battle:bt weapon:wp part:part picture:pic left:left top:at_top scale:uw ds:ds_px fade:1];
            [enc setRenderPipelineState:ps];
        } else time_shown = true;
        if (sc[p] == ~0u || (bt >> 31)) continue;   // (VS Battle: no stars or coins to show -- the panel says it all)
        corner(vs_score_texture((int)(sc[p] & 0xFF), coins(p), _device), kTeamTh * uw);   // (co-op's team counter's size)
        if (any && !level) {
            const bool last = rank[p] > 0 && rank[p] == worst && n >= 3;
            corner(vs_place_texture(last ? 3 : std::min(rank[p], 3), last, false, _device), kTeamTh * uw * 110.0f / 86.0f);
        }
    }
    // TIME, everyone's, once at the window's scale (its size to the stars and coins as before): above and below on the
    // line's left end, where co-op's team counter is; else at the top of the middle line -- the map at its foot (one row
    // of parts) or where the lines cross (quarters). It had been in every part, each at its part's scale
    if (time_shown)
        if (id<MTLTexture> t = vs_time_texture((int)(g_vs_time & 0xFFFF), (g_vs_time >> 16) & 1, _device)) {
            const float uw = std::min((float)W, H * 16.0f / 9.0f) / 1920.0f * hud_parts_scale(n), th = kTeamTh * uw * 120.0f / 86.0f, tw = th * t.width / t.height;
            float x = (W - tw) * 0.5f, y = kRowPad * uw;
            if (g_opt.split == 2 && split2_rows()) { x = kRowPad * uw; y = H * 0.5f - th * 0.5f; }
            ds_px = H / 192.0f;
            put(t, x, y, tw, th);
        }
}

- (void)drawVsPause:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt width:(int)W height:(int)H {
    if (!g_vs_pause && !g_vs_howto) return;
    id<MTLTexture> t = g_vs_howto ? vs_howto_texture(_device) : vs_pause_texture(g_vs_pause_sel, g_vs_pause_by, _device);
    id<MTLRenderPipelineState> ps = [self splitPipe:fmt blend:true];
    if (!t || !ps) return;
    const float s = std::min((float)W / vs_choice_width(), (float)H / vs_choice_height());
    const float w = vs_choice_width() * s, h = vs_choice_height() * s;
    [enc setRenderPipelineState:ps];   sm64ds_bind_samplers(_device, enc);   // (the Slang shaders' samplers)
    auto put = [&](id<MTLTexture> tex, double x, double y, double vw, double vh) {
        if (!tex) return;
        [enc setViewport:(MTLViewport){x, y, vw, vh, 0.0, 1.0}];
        [enc setFragmentTexture:tex atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    };
    put(vs_dim_texture(_device), 0, 0, W, H);                       // the whole window dimmed (every part, the map)
    put(t, (W - w) / 2.0, (H - h) / 2.0, w, h);                     // Paused, by, the two buttons: centred
    if (g_set.hints && !g_vs_howto) put(vs_hints_texture(1, _device), (W - w) / 2.0, H - h, w, h);   // the hints along the window's foot
}

// Display -> HUD shadows on the app's own overlay pictures (VS's boards, co-op's meters and team counter): the soft drop
// shadow the DS's 2D gets (core/scene/fx2d.cpp's "HUD shadow": 45%, 0.75 DS pixels down-right, soft 1 DS pixel), drawn
// under the picture at (x, y, w, h). ds: a DS pixel in the window (the player's picture's height / 192); k: the overlay's
// fade. Leaves its own pipeline set: the caller sets its own back
- (void)hudShadow:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt tex:(id<MTLTexture>)t x:(float)x y:(float)y w:(float)w h:(float)h ds:(float)ds fade:(float)k {
    if (!g_set.hud_shadow || !t || w < 1 || h < 1 || k <= 0.004f) return;
    static NSMutableDictionary<NSNumber *, id<MTLRenderPipelineState>> *pipes;
    if (!pipes) pipes = [NSMutableDictionary dictionary];
    id<MTLRenderPipelineState> sp = pipes[@((int)fmt)];
    if (!sp) {
        static id<MTLLibrary> lib = sm64ds_shader_library(_device, "scene");
        if (!lib) return;
        MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
        d.vertexFunction = [lib newFunctionWithName:@"split_vs"];
        d.fragmentFunction = [lib newFunctionWithName:@"split_fs_shadow"];
        d.colorAttachments[0].pixelFormat = fmt;
        d.colorAttachments[0].blendingEnabled = YES;
        d.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
        d.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
        d.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        d.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        NSError *e = nil;
        sp = [_device newRenderPipelineStateWithDescriptor:d error:&e];
        if (!sp) { NSLog(@"split_fs_shadow pipeline: %@", e); return; }
        pipes[@((int)fmt)] = sp;
    }
    const float off = 0.75f * ds, sigma = 1.0f / 2.5f * ds, m = 3.0f * sigma;   // (the blur's reach: two steps and a half)
    const float gw = w + 2 * m, gh = h + 2 * m;
    const float p[8] = {m / gw, m / gh, gw / w, gh / h, sigma / w, sigma / h, 0.45f * k, 0};
    [enc setRenderPipelineState:sp];
    sm64ds_bind_samplers(_device, enc);
    [enc setViewport:(MTLViewport){x + off - m, y + off - m, gw, gh, 0.0, 1.0}];
    [enc setFragmentBytes:p length:sizeof p atIndex:0];
    [enc setFragmentTexture:t atIndex:0];
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
}

- (id<MTLRenderPipelineState>)splitPipe:(MTLPixelFormat)fmt { return [self splitPipe:fmt blend:false]; }

- (id<MTLRenderPipelineState>)splitPipe:(MTLPixelFormat)fmt blend:(bool)blend { return [self splitPipe:fmt blend:blend faded:false]; }

// faded: a premultiplied picture scaled by k (fragment buffer 0) -- an overlay following the screen's fade
- (id<MTLRenderPipelineState>)splitPipe:(MTLPixelFormat)fmt blend:(bool)blend faded:(bool)faded {
    static NSMutableDictionary<NSNumber *, id<MTLRenderPipelineState>> *pipes;
    if (!pipes) pipes = [NSMutableDictionary dictionary];
    NSNumber *key = @((int)fmt * 4 + (blend ? 1 : 0) + (faded ? 2 : 0));
    if (id<MTLRenderPipelineState> ps = pipes[key]) return ps;
    // (renderer/shaders/split_vs.slang, split_fs.slang, split_fs_k.slang: in the scene library)
    static id<MTLLibrary> lib = sm64ds_shader_library(_device, "scene");
    if (!lib) return nil;
    MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
    d.vertexFunction = [lib newFunctionWithName:@"split_vs"];
    d.fragmentFunction = [lib newFunctionWithName:faded ? @"split_fs_k" : @"split_fs"];
    d.colorAttachments[0].pixelFormat = fmt;
    if (blend) {   // (a premultiplied picture over what is there: the pause's)
        d.colorAttachments[0].blendingEnabled = YES;
        d.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
        d.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
        d.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        d.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    }
    NSError *e = nil;
    id<MTLRenderPipelineState> ps = [_device newRenderPipelineStateWithDescriptor:d error:&e];
    if (ps) pipes[key] = ps;
    return ps;
}

// (the last 3D frame the other parts' pictures were built for: uploadViews, viewsDue)
static uint32_t g_views_last_swaps = ~0u;
static int g_void_layout = -1;   // (the parts' players when the void histories last started: uploadViews)

// Whether uploadViews will draw the other parts' pictures for player 1's picture h (its game passes): split shown, a new
// 3D frame -- as it decides, without changing anything (upload's overlap: uploadBeside)
- (bool)viewsDue:(const HiresPresent *)h {
    if (_split_index != 0 || local_players() < 2 || g_opt.split < 2 || g_trapped) return false;
    if (!(h->play || std::getenv("SM64DS_SPLIT_ALWAYS"))) return false;   // (splitShown, with this picture)
    return h->swaps != g_views_last_swaps;
}

// The lead's own view drawn as the others' are, at its part's size
// VS as one game: after player 1's picture, each other player's -- the game draws it from their camera
// (game_vs_view) and their renderer takes it in
- (void)uploadViews {
    // The other players' pictures only for the screen split: picking the player count put the app in split
    // mode at once, in the lobby -- player 2's renderer made then (a stall at the character page) and its picture built
    // every frame though only player 1's showed, and kept after VS ended. Now: built only while split shows (a match);
    // made ahead while the screen is faded out on the way in (no one sees or hears the pause); let go once nobody
    // else plays (out of VS, no co-op team -- a team's screen merges and splits often, its pictures kept)
    if (_split_index == 0 && local_players() < 2 && g_coop_n <= 1 && g_opt.split < 2) {
        bool freed = false;
        for (int k = 1; k < 4; ++k) if (_views[k]) { _views[k] = nil; freed = true; }
        if (freed) std::fprintf(stderr, "sm64ds: split screen: the other pictures let go\n");
    }
    const int n = local_players();
    if (_split_index != 0) return;
    // (each camera turns from its own picture's void -- measureVoid, g_view_void_l/r[k]: none for the others while their
    //  parts are not drawn, and each part's history afresh when the parts come back or regroup)
    auto voids_off = [&] {
        for (int k = 1; k < 4; ++k) {
            g_view_void_l[k] = g_view_void_r[k] = 0;
            if (_views[k]) { _views[k]->_void_seen = 0; _views[k]->_void_owner = -1; }
        }
        if (g_void_layout != -1) _void_seen = 0;   // (player 1's too, once, as its picture goes back to the whole view)
        g_void_layout = -1;
    };
    if (n < 2 || g_opt.split < 2 || g_trapped) { voids_off(); return; }
    if (![self splitShown]) {   // (the lobby, the course select, results: player 1's picture whole -- the others not built)
        voids_off();
        if (_have_hp && [self overlayFade] < 0.05f) {   // (faded out -- the way into the match: made now, unseen)
            const int want = g_coop_n > 1 ? g_opt.split : n;
            for (int k = 1; k < want && k < 4; ++k)
                if (!_views[k]) {
                    _views[k] = [[GameRenderer alloc] initWithDevice:_device format:_out_format];
                    _views[k]->_split_index = k;
                    _views[k].layout = SINGLE;
                    std::fprintf(stderr, "sm64ds: split screen: player %d's picture made, the screen faded out\n", k + 1);
                }
        }
        return;
    }
    // (at native 60/120 -- a refresh every 8-17 ms -- they take turns, one a refresh, so the game keeps its pace)
    // only when the game made a new 3D frame (it steps at the DS's rate: every other refresh) -- the others'
    // pictures were rebuilt and redrawn every refresh, twice the work (4 players: 17 fps)
    if (_have_hp && _hp.swaps == g_views_last_swaps) return;
    g_views_last_swaps = _hp.swaps;
    // (SM64DS_VIEW_TURNS: at native rates the others' pictures take turns, one a refresh, as before the builds
    //  ran at once -- every picture every refresh now)
    static const bool turns_env = std::getenv("SM64DS_VIEW_TURNS") != nullptr;
    const bool native = _have_hp && ((_hp.disp3dcnt >> 20) & 1);
    static int turn = 0;
    const int only = native && turns_env ? 1 + (turn++ % (n - 1)) : 0;
    // Three or four players: each picture's game pass here, one after another (one game), its arrays kept
    // (GuestSnap), then the pictures built at once on other cores -- each build ~4 ms, the main thread's
    // whole budget at 4 players (17-19 fps: the GPU idle most of a frame). A pass that composes the 2D again
    // (disp3dcnt bit 22 clear) or turns the decoded textures over (tex_generation) overwrites what the kept
    // ones read: those keep their last picture this once, and the rest build as they come. Co-op's parts, each its own
    // HUD, compose their 2D into their own buffers (disp3dcnt bit 23): built at once too.
    // SM64DS_VIEW_SERIAL: one after another, as before (comparisons)
    static const bool serial_env = std::getenv("SM64DS_VIEW_SERIAL") != nullptr;
    bool serial = serial_env || only || n < 3;
    std::vector<int> kept;
    const double t_all = plat::now();
    const int parts = g_coop_n > 1 ? g_opt.split : n;   // (co-op: a part a group of players)
    {   // (the parts as they are now: a regroup starts every picture's void history afresh, player 1's too -- its part's
        //  shape changed; a camera with no part of its own this frame turns from no void)
        int layout = parts + (parts == 2 && split2_rows() ? 8 : 0);   // (two parts above and below: another shape)
        unsigned live = 0;
        for (int k = 1; k < parts && k < 4; ++k) {
            const int who = (g_coop_n > 1 ? g_part_player[k] : k) & 3;
            layout = layout * 4 + who;
            live |= 1u << who;
        }
        if (layout != g_void_layout) {
            g_void_layout = layout;
            _void_seen = 0;
            for (int k = 1; k < 4; ++k) if (_views[k]) { _views[k]->_void_seen = 0; _views[k]->_void_owner = -1; }
        }
        for (int k = 1; k < 4; ++k) if (!(live >> k & 1)) g_view_void_l[k] = g_view_void_r[k] = 0;
    }
    bool tall_set = false;
    for (int k = 1; k < parts && k < 4; ++k) {
        if (only && k != only) continue;
        if (!_views[k]) {
            _views[k] = [[GameRenderer alloc] initWithDevice:_device format:_out_format];
            _views[k]->_split_index = k;
            _views[k].layout = SINGLE;
        }
        GameRenderer *v = _views[k];
        v->_draw_w = _draw_w;
        v->_draw_h = _draw_h;
        // the packs as player 1's renderer last found them (it alone checks: they are shared)
        // (dropping its grass clears the shared store: after player 1's grass, built beside, is done with it)
        if (v->_pack_gen_seen != g_pack_gen) { v->_pack_gen_seen = g_pack_gen; scene::grass_lead_wait(); [v dropPackCaches]; }
        if (v->_ui_gen_seen != g_ui_gen) { v->_ui_gen_seen = g_ui_gen; [v loadUiPack]; }
        uint32_t addr = 0;
        const double t0 = plat::now();
        const int who = g_coop_n > 1 ? g_part_player[k] : k;   // (co-op: the part's group's leader)
        if (v->_void_owner != who) { v->_void_owner = who; v->_void_seen = 0; }   // (its void steers this player's camera)
        {   // this part's own view shape for its pass (player 1's put back after the passes)
            int rr[4][4];
            split_draw_rects(g_opt.split, split_width(_draw_w, _draw_h), _draw_h, rr);
            const float va = rr[k][3] > 0 ? (float)rr[k][2] / rr[k][3] : 0.0f;
            uint32_t shape = [v viewTallFor:va] | [self viewPartFor:va];
            if (!session::team_pass(who, &shape)) continue;   // (a replay: live play drew none then -- the last picture stays)
            ok(game_call_view(&g_game, shape), "game_view");
            tall_set = true;
        }
        if (!ok(game_call_vs_view(&g_game, (uint32_t)who, &addr), "game_vs_view") || !addr) continue;
        const double t1 = plat::now();
        const HiresPresent *h = reinterpret_cast<const HiresPresent *>(game_memory(&g_game) + addr);
        if (_hw2d && !((h->disp3dcnt >> 22) & 3)) {   // (a pass that composed its 2D into slot 0: player 1's buffers --
            // uploadBeside's 2D beside the passes reads them. Never in play: g_meter_frame_seen holds through the passes
            // (g_live_frames counts game steps), so VS's passes keep player 1's 2D and co-op's compose their own)
            static bool told;
            if (!told) { told = true; std::fprintf(stderr, "sm64ds: split screen: player %d's pass composed into player 1's 2D buffers while it was built\n", who + 1); }
        }
        if (!serial && ((h->disp3dcnt >> 22) & 3) && h->tex_generation == _hp.tex_generation) {   // (bit 22 player 1's 2D, 23 its own)
            GuestSnap &g = v->_gsnap;
            g.take(0, addr, sizeof(HiresPresent));
            g.take(1, h->tris, (size_t)h->tri_count * sizeof(HiresTri));
            g.take(2, h->cut, (size_t)h->cut_count * sizeof(HiresTri));
            g.take(3, h->texs, (size_t)h->tex_count * sizeof(HiresTex));
            g.take(4, h->text, h->text ? (size_t)h->text_count * sizeof(TextStrip) : 0);
            g.on = true;
            v->_hp_addr = addr;
            // (what its build reads of the game, taken here: the game's code runs on this thread alone -- the builds
            //  beside each other called its exports at once (this near fade, captureHandoff's getters, their ground
            //  and water probes) and the DS's interrupt switch went with them: two OS_DisableInterrupts/
            //  OS_RestoreInterrupts pairs crossed, the second put back the first's "off", REG_IME stayed 0, the
            //  VBlank was never taken and three- and four-player matches froze -- clock still, no more link rounds)
            if (!ok(game_call_cam_hidden_alpha(&g_game, &v->_hide_alpha_v), "game_cam_hidden_alpha")) v->_hide_alpha_v = 0;
            v->_hide_ahead = true;
            v->_handoff_after = true;
            kept.push_back(k);
            continue;
        }
        for (int j : kept) { _views[j]->_gsnap.on = false; _views[j]->_hp_addr = 0; _views[j]->_hide_ahead = _views[j]->_handoff_after = false; }   // (overwritten: their last pictures stay)
        kept.clear();
        serial = true;
        v->_hp_addr = addr;
        [v upload];
        v->_part_dirty = true;
        ++g_views_built;
        if (static const bool tt = std::getenv("SM64DS_VIEW_TIME") != nullptr; tt) {   // (debugging: each picture's cost)
            static double g[4], u[4]; static int c[4];
            g[k] += (t1 - t0) * 1e3; u[k] += (plat::now() - t1) * 1e3;
            if (++c[k] == 60) { std::fprintf(stderr, "view %d: game %.2f ms, upload %.2f ms a picture\n", k, g[k] / 60, u[k] / 60); g[k] = u[k] = 0; c[k] = 0; }
        }
        v->_hp_addr = 0;
        if (static const bool tr = std::getenv("SM64DS_VIEW_TRACE") != nullptr; tr)   // (debugging)
            std::fprintf(stderr, "view %d host: frame %u tris %u view t %.1f %.1f %.1f (player 1's %.1f %.1f %.1f, tris %u)\n", k, v->_hp.frame, v->_hp.tri_count,
                         v->_hp.view[9], v->_hp.view[10], v->_hp.view[11], _hp.view[9], _hp.view[10], _hp.view[11], _hp.tri_count);
    }
    if (tall_set) ok(game_call_view(&g_game, g_view_tall | g_view_part), "game_view");   // (player 1's view shape again)
    if (kept.empty()) return;
    const double t_passes = plat::now();
    std::vector<GameRenderer *> vs;
    for (int k : kept) vs.push_back(_views[k]);
    GameRenderer *const *vp = vs.data();
    // (the grass store is shared: built at once, each only reads it, and what it adds goes in after -- core/scene/grass.h)
    for (GameRenderer *v : vs) v->_fs.grass.deferred = true;
    plat::tasks().parallel_for(vs.size(), [&](size_t i) {
        @autoreleasepool { [vp[i] upload]; [vp[i] countVoid]; }   // (no game code in here: _hide_ahead, _handoff_after;
                                                                   //  its void counted here, handed on by captureHandoff)
    }, plat::Priority::interactive);
    for (GameRenderer *v : vs) v->_fs.grass.flush(v->_hp);   // (in picture order: the same store every run)
    for (GameRenderer *v : vs) {
        v->_gsnap.on = false; v->_hp_addr = 0; v->_part_dirty = true;
        v->_hide_ahead = v->_handoff_after = false;
        [v captureHandoff];   // (back on the game's thread, one after another, the game still between its steps)
    }
    g_views_built += vs.size();
    if (static const bool tt = std::getenv("SM64DS_VIEW_TIME") != nullptr; tt) {   // (debugging: the pictures' cost, built at once)
        static double gp, ub; static int c;
        gp += (t_passes - t_all) * 1e3; ub += (plat::now() - t_passes) * 1e3;
        if (++c == 60) { std::fprintf(stderr, "views x%zu at once: game passes %.2f ms, builds %.2f ms a frame\n", vs.size(), gp / 60, ub / 60); gp = ub = 0; c = 0; }
    }
    if (static const bool tr = std::getenv("SM64DS_VIEW_TRACE") != nullptr; tr)   // (debugging)
        for (int k : kept)
            std::fprintf(stderr, "view %d host (at once): frame %u tris %u view t %.1f %.1f %.1f\n", k, _views[k]->_hp.frame, _views[k]->_hp.tri_count,
                         _views[k]->_hp.view[9], _views[k]->_hp.view[10], _views[k]->_hp.view[11]);
}

// a renderer's picture at its part's size, into its own texture (_split_own)
- (void)renderPart:(id<MTLCommandBuffer>)cb width:(int)w height:(int)h {
    if (!_split_own || (int)_split_own.width != w || (int)_split_own.height != h) {
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:_out_format
                                                                                      width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModePrivate;
        _split_own = [_device newTextureWithDescriptor:td];
    }
    const float keep[2] = {g_aspect[0], g_aspect[1]};   // (this part's own picture shape for its layout, player 1's back after)
    if (_own_aspect[0] > 0.1f && _own_aspect[1] > 0.1f) { g_aspect[0] = _own_aspect[0]; g_aspect[1] = _own_aspect[1]; }
    [self renderView:_split_own width:w height:h commandBuffer:cb];
    g_aspect[0] = keep[0]; g_aspect[1] = keep[1];
}

- (void)splitOwn:(id<MTLCommandBuffer>)cb width:(int)W height:(int)H {
    {   // which parts' players look through a cannon's scope (part 0 this renderer's, the others their views')
        uint8_t sc = _have_hp && _hp.play && _hp.scope ? 1 : 0;
        for (int k = 1; k < g_opt.split && k < 4; ++k)
            if (_views[k] && _views[k]->_have_hp && _views[k]->_hp.play && _views[k]->_hp.scope) sc |= (uint8_t)(1u << k);
        g_part_scope = sc;
    }
    [self lineStep:W height:H];
    int r[4][4];
    split_draw_rects(g_opt.split, W, H, r);
    // VS as one game: each part drawn at a share of its size and scaled up into the window -- the GPU drew four
    // full-size pictures a frame, 47 ms at a big window (SM64DS_SPLIT_SCALE: the share, 0.5..1)
    float sc = 1.0f;
    if (local_players() > 1) {
        static const float env = std::getenv("SM64DS_SPLIT_SCALE") ? std::strtof(std::getenv("SM64DS_SPLIT_SCALE"), nullptr) : 0.0f;
        const float px = (float)r[0][2] * r[0][3];   // (a part's pixels: aim for about a 1440x810 picture's)
        sc = env > 0 ? std::clamp(env, 0.4f, 1.0f) : std::clamp(std::sqrt(1440.0f * 810.0f / std::max(1.0f, px)), 0.5f, 1.0f);
        sc = std::max(0.3f, sc * g_split_scale_k);   // (this computer's share, found and watched: session::split_probe)
    }
    const int ow = std::max(64, (int)std::lround(r[0][2] * sc)), oh = std::max(64, (int)std::lround(r[0][3] * sc));
    if (!_split_own || (int)_split_own.width != ow || (int)_split_own.height != oh) {
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:_out_format
                                                                                      width:(NSUInteger)ow height:(NSUInteger)oh mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModePrivate;
        _split_own = [_device newTextureWithDescriptor:td];
    }
    [self renderView:_split_own width:ow height:oh commandBuffer:cb];
    for (int k = 1; k < g_opt.split && k < 4; ++k)   // VS as one game: the other players' pictures, drawn here
        if (_views[k] && _views[k]->_have_hp) {
            const int pw = std::max(64, (int)std::lround(r[k][2] * sc)), ph = std::max(64, (int)std::lround(r[k][3] * sc));
            // (drawn again only with a new picture, or a new size: the part keeps its last otherwise)
            if (!_views[k]->_part_dirty && _views[k]->_split_own && (int)_views[k]->_split_own.width == pw && (int)_views[k]->_split_own.height == ph) continue;
            _views[k]->_part_dirty = false;
            [_views[k] renderPart:cb width:pw height:ph];
        }
}

// Co-op's moving split line: on with two parts (Display -> Co-op screen: Shared when close); its angle from where part
// 1's leader stands as player 1's camera sees them (eye space: right, and forward as up), eased; each picture's 3D slid
// a quarter of the window along the normal, its player in the middle of its half
- (void)lineStep:(int)W height:(int)H {
    const bool on = line_wanted() && _have_hp && _hp.play;
    if (!on) {
        g_line.on = false;
        g_line.fy = 0.5f;
        g_line.msg_part = -1;
        _line_off[0] = _line_off[1] = 0;
        if (_views[1]) _views[1]->_line_off[0] = _views[1]->_line_off[1] = 0;
        return;
    }
    const int lead = g_part_player[1] & 3;
    const float *a = _hp.players[0], *b = _hp.players[lead], *v = _hp.view;
    auto eye = [&](const float *w, float *e) { for (int i = 0; i < 3; ++i) e[i] = w[0] * v[i] + w[1] * v[3 + i] + w[2] * v[6 + i] + v[9 + i]; };
    float ea[3], eb[3];
    eye(a, ea); eye(b, eb);
    const float rx = eb[0] - ea[0], up = -(eb[2] - ea[2]);   // (right; forward, drawn as up)
    float ang = std::atan2(up, rx);                            // (the way to part 1's leader: 0 right, + up)
    const float c = std::cos(ang);
    // (part 0 -- player 1's group -- always on the left, the other on the right
    //   -- the sides had followed which way the other
    //  player was. The line still leans toward them while they're to the right; to the left it stands upright)
    const bool left = true;
    const float lim = 30.0f * 3.14159265f / 180.0f;
    ang = c > 0 ? std::clamp(ang, -lim, lim) : 0.0f;
    // (two parts above and below: the line across, part 0 -- player 1 -- always on top (no swapping, as above), tilted
    //  toward where part 1's leader is across the screen, left or right, whether in front or behind; level for a
    //  message, so its box keeps its half, and with Debug -> Co-op line above and below: Level).
    //  At most 30 degrees, and less in a wide window: the line's ends within 20-80% of its height (30
    //  degrees ran nearly corner to corner at 16:9, over the lives rows). Its normal from part 0's side: down, +t)
    const bool rows = split2_rows();
    if (rows) {
        const float lim_r = std::min(lim, std::atan(0.3f * H / std::max(1.0f, 0.5f * W)));
        // (three or four players in two groups: a part's lives rows stack up at its left corner -- the line's left end kept
        //  clear of both stacks and of the team counter on it; it had run under the bottom group's three rows, the counter
        //  hidden behind them. One row a part, the 20-80% above is the tighter)
        int nn[2] = {0, 0};
        for (int q = 0; q < g_coop_n && q < 4; ++q) {
            uint32_t row = 0;
            if (!ok(game_call_coop_row(&g_game, (uint32_t)q, &row), "game_coop_row") || !(row >> 31)) continue;
            for (int p = 0; p < 2; ++p) if ((int)(row >> 16 & 3) == (g_part_player[p] & 3)) ++nn[p];
        }
        const float u = std::min((float)W, H * 16.0f / 9.0f) / 1920.0f, hw = std::max(1.0f, 0.5f * W);
        const float down = std::min(lim_r, std::atan(std::max(0.0f, 0.5f * H - rows_stack_need(nn[1], u)) / hw));   // (left end low)
        const float up_ = std::min(lim_r, std::atan(std::max(0.0f, 0.5f * H - rows_stack_need(nn[0], u)) / hw));    // (left end high)
        const float t = g_coop_msg || g_set.coop_line_level ? 0.0f : std::clamp(std::atan2(rx, std::fabs(up)), -up_, down);
        ang = t - 0.5f * 3.14159265f;
    }
    if (g_coop_msg && !rows) ang = 0;   // (a message up: upright, clear of its box in one half -- drawCoopMsg)
    static bool was_rows = false;   // (the layout changed: the line at once where it goes now, not turning there)
    if (!g_line.on || left != g_line.p0_left || rows != was_rows) g_line.ang = ang;
    was_rows = rows;
    g_line.ang += (ang - g_line.ang) * (g_coop_msg ? 0.35f : 0.12f);
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr && (_hp.frame % 20) == 0)
        std::fprintf(stderr, "coop line: frame %u to part 1 right %.0f up %.0f, angle %.1f -> %.1f\n", _hp.frame, rx, up,
                     g_line.ang * 57.2958f, ang * 57.2958f);
    g_line.on = true;
    g_line.p0_left = left;
    // the normal in the window (y down), from part 0's side to part 1's
    const float sgn = left ? 1.0f : -1.0f;
    const float nx = sgn * std::cos(g_line.ang), ny = -sgn * std::sin(g_line.ang);
    // (across only: a quarter of the window, the half's middle -- sliding up or down too bared the top or bottom rows)
    (void)ny;
    const float fuse = std::clamp(g_coop_fuse[lead], 0.0f, 1.0f);   // (merging: the halves become one picture)
    if (rows) {   // (above and below: up and down only -- each half shows a band of its picture's height round 0.65, not its
        //  middle: the DS camera keeps its player low, and the middle half cut them off at the bottom of the top half; a close
        //  camera, as at the castle, puts them lower still. Half the height: 0.40-0.90)
        // (a co-op message up: the halves stay as they are, the box small in its owner's half -- a
        //  line moving to give it two thirds left the other half far too small. msg_part: whose half, for the dim's scope)
        const float want = 0.5f;
        g_line.msg_part = -1;
        if (uint32_t ml = 0; g_coop_msg && ok(game_call_coop_msg_line(&g_game, &ml), "game_coop_msg_line") && (ml >> 16 & 3) == 3)
            g_line.msg_part = (int)(ml >> 8 & 3) == (g_part_player[1] & 3) ? 1 : 0;
        g_line.fy += (want - g_line.fy) * 0.35f;
        if (std::fabs(want - g_line.fy) < 0.002f) g_line.fy = want;
        const float f1 = 1.0f - fuse, h0 = g_line.fy, h1 = 1.0f - h0;
        _line_off[0] = 0; _line_off[1] = -std::clamp(0.65f - h0 * 0.5f, 0.0f, 1.0f - h0) * f1;
        if (_views[1]) { _views[1]->_line_off[0] = 0; _views[1]->_line_off[1] = (h0 - std::clamp(0.65f - h1 * 0.5f, 0.0f, h0)) * f1; }
        return;
    }
    g_line.fy = 0.5f;
    g_line.msg_part = -1;
    const float k = 0.25f * W * (nx < 0 ? -1.0f : 1.0f) * (1.0f - fuse);
    _line_off[0] = -k / W; _line_off[1] = 0;
    if (_views[1]) { _views[1]->_line_off[0] = k / W; _views[1]->_line_off[1] = 0; }
}

// ... then every player's latest picture into its part (a game with nothing yet: dark)
- (void)splitCompose:(id<MTLRenderCommandEncoder>)enc format:(MTLPixelFormat)fmt width:(int)W height:(int)H {
    id<MTLRenderPipelineState> ps = [self splitPipe:fmt];
    if (!ps) return;
    int r[4][4];
    split_draw_rects(g_opt.split, W, H, r);
    [enc setRenderPipelineState:ps];   sm64ds_bind_samplers(_device, enc);   // (the Slang shaders' samplers)
    auto put = [&](id<MTLTexture> t, const int *rc) {
        [enc setViewport:(MTLViewport){(double)rc[0], (double)rc[1], (double)rc[2], (double)rc[3], 0.0, 1.0}];
        [enc setFragmentTexture:t atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    };
    if (g_line.on && g_opt.split == 2) {   // (the moving line: each picture on its own side of it, a dark line between)
        id<MTLRenderPipelineState> lp = [self linePipe:fmt];
        if (lp) {
            [enc setRenderPipelineState:lp];   sm64ds_bind_samplers(_device, enc);   // (the Slang shaders' samplers)
            const float sgn = g_line.p0_left ? 1.0f : -1.0f;
            const float nx = sgn * std::cos(g_line.ang), ny = -sgn * std::sin(g_line.ang);
            const float fuse = std::clamp(g_coop_fuse[g_part_player[1] & 3], 0.0f, 1.0f);
            const float band = std::max(2.0f, std::min(W, H) * 0.004f) * (1.0f - fuse);   // (the line thinning away as they fuse)
            for (int k = 0; k < 2; ++k) {
                id<MTLTexture> t = k == 0 ? _split_own : (_views[1] ? _views[1]->_split_own : nil);
                if (!t) continue;
                const float L[8] = {nx, ny, k == 0 ? -1.0f : 1.0f, band * 0.5f, W * 0.5f, split2_rows() ? std::floor(H * g_line.fy) + 0.5f : H * 0.5f, 0, 0};
                // (level: centred on a row of pixels, so the line stays one row thin while it fades -- between two rows,
                //  narrower than a pixel, it vanished while the halves were still apart)
                [enc setViewport:(MTLViewport){0, 0, (double)W, (double)H, 0.0, 1.0}];
                [enc setFragmentBytes:L length:sizeof L atIndex:0];
                [enc setFragmentTexture:t atIndex:0];
                [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            }
            return;
        }
    }
    if (static const bool tr = std::getenv("SM64DS_PART_TRACE") != nullptr; tr && _have_hp && _hp.frame % 30 == 0)
        std::fprintf(stderr, "compose %u: line %d r0 %d,%d %dx%d r1 %d,%d %dx%d tex0 %dx%d tex1 %dx%d\n", _hp.frame, (int)g_line.on, r[0][0], r[0][1], r[0][2], r[0][3], r[1][0], r[1][1], r[1][2], r[1][3],
                     _split_own ? (int)_split_own.width : 0, _split_own ? (int)_split_own.height : 0,
                     _views[1] && _views[1]->_split_own ? (int)_views[1]->_split_own.width : 0, _views[1] && _views[1]->_split_own ? (int)_views[1]->_split_own.height : 0);
    if (_split_own) put(_split_own, r[0]);
    for (int k = 1; k < g_opt.split && k < 4; ++k)   // the other players' renderers' pictures
        if (_views[k] && _views[k]->_split_own) put(_views[k]->_split_own, r[k]);
    [self drawSplitLines:enc width:W height:H];
}

// the moving line's composite: a picture where its side of the line is (L: the normal, the side, half the line's
// width, the window's middle), dark on the line
- (id<MTLRenderPipelineState>)linePipe:(MTLPixelFormat)fmt {
    static NSMutableDictionary<NSNumber *, id<MTLRenderPipelineState>> *pipes;
    if (!pipes) pipes = [NSMutableDictionary dictionary];
    if (id<MTLRenderPipelineState> ps = pipes[@((int)fmt)]) return ps;
    // (renderer/shaders/line_vs.slang, line_fs.slang: in the scene library)
    static id<MTLLibrary> lib = sm64ds_shader_library(_device, "scene");
    if (!lib) return nil;
    MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
    d.vertexFunction = [lib newFunctionWithName:@"line_vs"];
    d.fragmentFunction = [lib newFunctionWithName:@"line_fs"];
    d.colorAttachments[0].pixelFormat = fmt;
    NSError *e = nil;
    id<MTLRenderPipelineState> ps = [_device newRenderPipelineStateWithDescriptor:d error:&e];
    if (ps) pipes[@((int)fmt)] = ps;
    return ps;
}

// Co-op: the screen changing shape -- the parts merging into one picture or splitting, the HUD going from two to one
// (no cut) -- fades from the frame before over a third of a second. While co-op is in play each frame is
// kept (a copy of what was presented) to fade from.
- (void)coopFade:(id<MTLCommandBuffer>)cb target:(id<MTLTexture>)t width:(float)W height:(float)H {
    static int last_split = -1;
    static uint64_t fade_at = 0, kept_at = 0;
    const bool on = g_coop_n > 1 && _have_hp && _hp.play && !std::getenv("SM64DS_NO_COOP_FADE");
    if (!on || !t) { last_split = -1; _coop_kept = nil; return; }
    const int shape = g_opt.split * 2 + (g_opt.split == 2 && split2_rows() ? 1 : 0);   // (two parts side by side or above and below)
    if (last_split >= 0 && shape != last_split && kept_at + 3 >= g_step_frame) fade_at = g_step_frame;
    last_split = shape;
    static const int frames = 10;   // (game steps: a third of a second at 30)
    const float a = fade_at ? 1.0f - (float)(g_step_frame - fade_at) / frames : 0.0f;
    if (static const bool tr = std::getenv("SM64DS_FADE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "fade step %llu: split %d (last %d) kept %llu at %llu a %.2f fading %d %dx%d vs %dx%d\n", (unsigned long long)g_step_frame, g_opt.split, last_split,
                     (unsigned long long)kept_at, (unsigned long long)fade_at, a, _coop_fading != nil, (int)_coop_fading.width, (int)_coop_fading.height, (int)t.width, (int)t.height);
    if (a > 0.0f && _coop_fading && _coop_fading.width == t.width && _coop_fading.height == t.height && _coop_fading.pixelFormat == t.pixelFormat) {
        MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
        pd.colorAttachments[0].texture = t;
        pd.colorAttachments[0].loadAction = MTLLoadActionLoad;
        pd.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pd];
        [enc setRenderPipelineState:_blend];
        const float c[4] = {1, 1, 1, a * a * (3 - 2 * a)};
        [self quad:enc box:Box{0, 0, W, H, true} tex:_coop_fading color:c width:W height:H mode:4];
        [enc endEncoding];
    } else if (a <= 0.0f) {
        fade_at = 0;
    }
    // (the frame to fade from next time: kept apart from the one being faded from)
    if (!fade_at) {
        if (!_coop_kept || _coop_kept.width != t.width || _coop_kept.height != t.height || _coop_kept.pixelFormat != t.pixelFormat) {
            MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:t.pixelFormat width:t.width height:t.height mipmapped:NO];
            d.usage = MTLTextureUsageShaderRead;
            d.storageMode = MTLStorageModePrivate;
            _coop_kept = [_device newTextureWithDescriptor:d];
        }
        id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
        [b copyFromTexture:t toTexture:_coop_kept];
        [b endEncoding];
        _coop_fading = _coop_kept;
        kept_at = g_step_frame;
    }
}

// The parts composed and everything over them, into the window's pass: straight, or -- Widescreen 16:9 in a wider window
// -- as a 16:9 picture of its own, then put in the window's middle. The settings menu last, over the whole window
- (void)drawSplitParts:(id<MTLCommandBuffer>)cb pass:(MTLRenderPassDescriptor *)pd format:(MTLPixelFormat)fmt width:(int)W height:(int)H {
    const int w = split_width(W, H);
    MTLRenderPassDescriptor *own = pd;
    if (w < W) {
        if (!_split_pic || (int)_split_pic.width != w || (int)_split_pic.height != H || _split_pic.pixelFormat != fmt) {
            MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:fmt width:(NSUInteger)w height:(NSUInteger)H mipmapped:NO];
            td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
            td.storageMode = MTLStorageModePrivate;
            _split_pic = [_device newTextureWithDescriptor:td];
        }
        own = [MTLRenderPassDescriptor renderPassDescriptor];
        own.colorAttachments[0].texture = _split_pic;
        own.colorAttachments[0].loadAction = MTLLoadActionClear;
        own.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
        own.colorAttachments[0].storeAction = MTLStoreActionStore;
    } else _split_pic = nil;
    id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:own];
    [self splitCompose:enc format:fmt width:w height:H];
    [self drawSplitMap:enc format:fmt width:w height:H];
    [self drawSplitHud:enc format:fmt width:w height:H];
    [self drawCoopMsg:enc width:w height:H];   // (over everything but the VS pause)
    [self drawVsPause:enc format:fmt width:w height:H];
    if (w < W) {
        [enc endEncoding];
        enc = [cb renderCommandEncoderWithDescriptor:pd];
        if (id<MTLRenderPipelineState> ps = [self splitPipe:fmt]) {
            [enc setRenderPipelineState:ps];   sm64ds_bind_samplers(_device, enc);
            [enc setViewport:(MTLViewport){(W - w) / 2.0, 0.0, (double)w, (double)H, 0.0, 1.0}];
            [enc setFragmentTexture:_split_pic atIndex:0];
            [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
        }
    }
    [enc setViewport:(MTLViewport){0.0, 0.0, (double)W, (double)H, 0.0, 1.0}];
    [enc setScissorRect:MTLScissorRect{0, 0, (NSUInteger)W, (NSUInteger)H}];
    [self drawSettingsMenu:enc width:(float)W height:(float)H];
    [enc endEncoding];
}

- (void)drawSplit:(MTKView *)view {
    const int W = (int)view.drawableSize.width, H = (int)view.drawableSize.height;
    if (W < 8 || H < 8) return;
    id<MTLCommandBuffer> cb = [_queue commandBuffer];
    const int w = split_width(W, H);
    [self splitOwn:cb width:w height:H];
    [self coopMsgPrep:cb width:w height:H];   // (co-op's message on its own: coop_msg.mm)
    [self coopHudPrep:cb width:w height:H];   // (its counters: coop_hud.mm)
    [self splitPaceCpu];   // (split screen's pacing: the CPU's time, before waiting for a drawable)
    MTLRenderPassDescriptor *pd = view.currentRenderPassDescriptor;
    if (!pd) { gpu_track(cb); [cb commit]; return; }
    pd.colorAttachments[0].loadAction = MTLLoadActionClear;
    pd.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    [self drawSplitParts:cb pass:pd format:view.colorPixelFormat width:W height:H];
    [self coopFade:cb target:view.currentDrawable.texture width:W height:H];
    if (std::getenv("SM64DS_PERF"))
        [cb addCompletedHandler:^(id<MTLCommandBuffer> b) {
            const double g = (b.GPUEndTime - b.GPUStartTime) * 1e3;
            plat::tasks().post_main([=] { g_perf_gpu += g; g_perf_gpu_max = std::max(g_perf_gpu_max, g); ++g_perf_gpu_n; });
        }];
    [self gpuNote:"split"];
    [self splitPaceHook:cb];   // (its GPU time: split screen's pacing)
    [cb presentDrawable:view.currentDrawable];
    gpu_track(cb);
    [cb commit];
}

// Split screen is for the match: in the menus (lobby, course select, results) the window shows
// player 1's screen whole
- (bool)splitShown {
    return g_opt.split > 0 && ((_have_hp && _hp.play) || std::getenv("SM64DS_SPLIT_ALWAYS"));   // (tests: split in the menus too)
}

@end
