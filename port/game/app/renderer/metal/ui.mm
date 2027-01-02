// The Mac renderer's overlays: pause buttons and shoulder glyphs, the pointer, the minigames' controls and glow, VS's
// super star map glow and banner, the course select's paintings, Yoshi and figure tags: GameRenderer (Ui).
#include "core/ui/rom_pictures.h"
#include "renderer/metal/game_renderer.h"

@implementation GameRenderer (Ui)

// ... and its marker on a map drawn in box b (the touch screen's 256 x 192 there): a gold ring pulsing round it
- (void)drawSuperMapGlow:(id<MTLRenderCommandEncoder>)enc box:(Box)b width:(float)W height:(float)H {
    if (!_have_hp || !_hg.super_) return;   // (captureHandoff)
    const float *sp = _hg.super_d;
    if (sp[6] < 0.5f) return;
    const float sx = b.w / DS_W, sy = b.h / DS_H, cx = b.x + (sp[4] + 1) * sx, cy = b.y + (sp[5] + 1) * sy;   // (the icon's middle)
    static id<MTLTexture> ring;   // (a gold star outline with a soft glow either side: premultiplied, 128 x 128)
    if (!ring) {
        const int N = 128;
        std::vector<uint32_t> px((size_t)N * N);
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x) {
                // (a five-pointed star's outline, point up as the map's star: its radius running from the points' to the
                //  notches' and back, every fifth of a turn)
                const float px_ = (x + 0.5f - N / 2.0f) / (N / 2.0f), py_ = (y + 0.5f - N / 2.0f) / (N / 2.0f), d = std::hypot(px_, py_);
                float dist = 9;   // (to the nearest of its ten straight edges: points at 0.88, notches at 0.38)
                for (int e = 0; e < 10; ++e) {
                    auto vtx = [](int i, float &vx, float &vy) {
                        const float a = (float)i * 0.6283185f, rr = (i & 1) ? 0.38f : 0.88f;
                        vx = rr * std::sin(a); vy = -rr * std::cos(a);
                    };
                    float ax, ay, bx, by;
                    vtx(e, ax, ay); vtx(e + 1, bx, by);
                    const float ex = bx - ax, ey = by - ay, tt = std::clamp(((px_ - ax) * ex + (py_ - ay) * ey) / (ex * ex + ey * ey), 0.0f, 1.0f);
                    dist = std::min(dist, std::hypot(px_ - ax - ex * tt, py_ - ay - ey * tt));
                }
                const float band = std::exp(-std::pow(dist / 0.055f, 2.0f)), glow = 0.45f * std::exp(-std::pow(dist / 0.17f, 2.0f));
                const float a = std::clamp(band + glow, 0.0f, 1.0f) * (d < 1 ? 1.0f : 0.0f);
                const float w = band;   // (the ring's middle whiter)
                const uint32_t r = (uint32_t)std::lround(255 * a * 1.0f), g = (uint32_t)std::lround(255 * a * (0.8f + 0.2f * w)), b = (uint32_t)std::lround(255 * a * (0.22f + 0.6f * w));
                px[(size_t)y * N + x] = (uint32_t)std::lround(255 * a) << 24 | r << 16 | g << 8 | b;   // (BGRA in memory)
            }
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:N height:N mipmapped:NO];
        ring = [_device newTextureWithDescriptor:d];
        [ring replaceRegion:MTLRegionMake2D(0, 0, N, N) mipmapLevel:0 withBytes:px.data() bytesPerRow:N * 4];
    }
    const float t = std::fmod(sp[3] / 60.0f, 100.0f);   // (the game's time since it began: steady whatever the frame rate)
    [enc setRenderPipelineState:_blend];
    {   // (a steady ring hugging the marker, breathing a little)
        const float r = (16 + 1.4f * std::sin(t * 6.0f)) * sx, c[4] = {1, 1, 1, 1};
        [self quad:enc box:Box{cx - r, cy - r, 2 * r, 2 * r, true} tex:ring color:c width:W height:H mode:4];
    }
    for (int k = 0; k < 2; ++k) {   // (and two growing out of it, fading as they go)
        const float ph = std::fmod(t * 1.1f + k * 0.5f, 1.0f), r = (16 + 28 * ph) * sx;
        const float c[4] = {1, 1, 1, (1 - ph) * (1.2f - ph)};
        [self quad:enc box:Box{cx - r, cy - r, 2 * r, 2 * r, true} tex:ring color:c width:W height:H mode:4];
    }
    [enc setRenderPipelineState:_pipe];
}

// ... and as it appears, "SUPER STAR TIME!" across the window: popping in, held, fading (3 s)
// (view: the game's own picture in one view -- Battle's clock sits at its top, not on the bar above it; the whole window in split screen)
- (void)drawSuperBanner:(id<MTLRenderCommandEncoder>)enc picture:(const Box &)view width:(float)W height:(float)H {
    if (uint32_t bt = _hg.battle0_v; _have_hp && _hg.battle0 && (bt >> 31)) {   // (captureHandoff)
        // VS Battle's time limit: the match clock at the top, where the parts meet; the last ten seconds big in the
        // middle of every part, each popping in as it comes; TIME UP! when it runs out
        const double now = _hp.frame / DS_HZ;
        static const float c1[4] = {1, 1, 1, 1};
        const int secs1 = (int)((bt >> 16) & 0xFFF);
        [enc setRenderPipelineState:_blend];
        if (secs1 > 0) {
            const int secs = secs1 - 1;
            if (id<MTLTexture> t = vs_clock_texture(secs, _device)) {
                const float h = std::min(view.h * 0.06f, view.w * 0.034f) * hud_parts_scale(g_opt.split), w = h * t.width / t.height;
                // (where Star mode's TIME is, one rule (split.mm drawVsBoards): above and below on the line's left end, else
                //  at the top of the middle line)
                const float uw = std::min(W, H * 16.0f / 9.0f) / 1920.0f;
                const bool rows = g_opt.split == 2 && split2_rows();
                [self quad:enc box:Box{rows ? 22 * uw : view.x + (view.w - w) / 2, rows ? (H - h) * 0.5f : view.y + view.h * 0.012f, w, h, true} tex:t color:c1 width:W height:H mode:4];
            }
            static int last = -1;
            static double at = 0;
            if (secs != last) { last = secs; at = now; }
            if (secs >= 1 && secs <= 10) {
                if (id<MTLTexture> t = vs_gold_texture(std::to_string(secs).c_str(), secs <= 3, _device)) {
                    const float since = (float)(now - at);
                    const float pop = since < 0.12f ? 0.55f + 0.7f * since / 0.12f : since < 0.25f ? 1.25f - 0.25f * (since - 0.12f) / 0.13f : 1.0f;
                    const float a = since > 0.7f ? std::max(0.0f, 1 - (since - 0.7f) / 0.3f) : 1.0f;
                    const float c[4] = {1, 1, 1, a};
                    int r[4][4];
                    const int parts = std::max(1, std::min(g_opt.split, 4));
                    if (parts > 1) split_rects(parts, (int)W, (int)H, r);
                    else { r[0][0] = 0; r[0][1] = 0; r[0][2] = (int)W; r[0][3] = (int)H; }
                    for (int p = 0; p < parts; ++p) {
                        float pic[4];
                        if (parts > 1) split_picture(r[p], pic);
                        else { pic[0] = 0; pic[1] = 0; pic[2] = W; pic[3] = H; }
                        const float h = std::min(pic[3] * 0.34f, pic[2] * 0.3f) * pop, w = h * t.width / t.height;
                        [self quad:enc box:Box{pic[0] + (pic[2] - w) / 2, pic[1] + pic[3] * 0.42f - h / 2, w, h, true} tex:t color:c width:W height:H mode:4];
                    }
                }
            }
        }
        static double hurry_at = -1;   // (VS Battle's final rush beginning -- drop more as time runs out -- HURRY UP!)
        if ((bt & 0x20000000) && !(bt & 0x10000000)) {
            if (hurry_at < 0) hurry_at = now;
            const float since = (float)(now - hurry_at);
            if (since < 2.5f)
                if (id<MTLTexture> t = vs_gold_texture("HURRY UP!", true, _device)) {
                    const float pop = since < 0.15f ? 0.5f + 0.6f * since / 0.15f : since < 0.3f ? 1.1f - 0.1f * (since - 0.15f) / 0.15f : 1.0f;
                    const float a = since > 2.0f ? 1 - (since - 2.0f) / 0.5f : 1.0f;
                    const float c[4] = {1, 1, 1, a};
                    const float w = std::min(W * 0.55f, H * 1.1f) * pop, h = w * t.height / t.width;
                    [self quad:enc box:Box{(W - w) / 2, H * 0.3f - h / 2, w, h, true} tex:t color:c width:W height:H mode:4];
                }
        } else hurry_at = -1;
        static double up_at = -1;
        if (bt & 0x10000000) {
            if (up_at < 0) up_at = now;
            const float since = (float)(now - up_at);
            if (since < 3.0f)
                if (id<MTLTexture> t = vs_gold_texture("TIME UP!", false, _device)) {
                    const float pop = since < 0.15f ? 0.5f + 0.6f * since / 0.15f : since < 0.3f ? 1.1f - 0.1f * (since - 0.15f) / 0.15f : 1.0f;
                    const float a = since > 2.5f ? 1 - (since - 2.5f) / 0.5f : 1.0f;
                    const float c[4] = {1, 1, 1, a};
                    const float w = std::min(W * 0.6f, H * 1.2f) * pop, h = w * t.height / t.width;
                    [self quad:enc box:Box{(W - w) / 2, H * 0.42f - h / 2, w, h, true} tex:t color:c width:W height:H mode:4];
                }
        } else up_at = -1;
        [enc setRenderPipelineState:_pipe];
    }
    if (uint32_t bt = _hg.battle0_v; _have_hp && _hg.battle0 && (bt >> 31) && (bt & 0x4000)) {   // (captureHandoff)   // (VS Battle's countdown: BATTLE!)
        if (id<MTLTexture> t = vs_battle_banner_texture(_device)) {
            const float w = std::min(W * 0.34f, H * 0.7f), h = w * t.height / t.width;   // (over the parts' own 3-2-1, clear of it)
            static const float c[4] = {1, 1, 1, 1};
            [enc setRenderPipelineState:_blend];
            [self quad:enc box:Box{(W - w) / 2, H * 0.115f - h / 2, w, h, true} tex:t color:c width:W height:H mode:4];
            [enc setRenderPipelineState:_pipe];
        }
    }
    uint32_t addr = 0;
    if (!_have_hp || !_hg.super_) return;   // (captureHandoff)
    const float since = _hg.super_d[3] / 2.0f;   // (the game's frames, 60 a second: in 30ths)
    if (since > 90) return;
    id<MTLTexture> t = vs_super_texture(_device);
    if (!t) return;
    const float pop = since < 8 ? 0.4f + 0.75f * since / 8 : since < 12 ? 1.15f - 0.15f * (since - 8) / 4 : 1.0f;
    const float a = since > 70 ? 1 - (since - 70) / 20 : 1;
    const float w = std::min(W * 0.8f, H * 1.6f) * pop, h = w * t.height / t.width;
    const float c[4] = {1, 1, 1, std::clamp(a, 0.0f, 1.0f)};
    [enc setRenderPipelineState:_blend];
    [self quad:enc box:Box{(W - w) / 2, H * 0.42f - h / 2, w, h, true} tex:t color:c width:W height:H mode:4];   // (under the game's own A NEW STAR HAS APPEARED, which may show with it)
    [enc setRenderPipelineState:_pipe];
}

// Touchless mode's pause and course-clear prompt: the other screen's buttons (game_rt.cpp
// leaves them alone on it, over a clear backdrop) side by side along the foot of the main
// screen -- where TOUCH TO SELECT and its arrows were -- at half size, or smaller to fit
// three. Each is the other screen drawn where it puts that button in place, clipped to it.
- (void)drawPauseButtons:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p screen:(int)i
                   width:(float)W height:(float)H {
    const int m = i == 0 ? 1 : 0;
    const Box a = ds_area(m == 0 ? p.top : p.bottom, m);
    // each button's top row on the other screen, 40 rows with its shadow: a course's pause
    // (Continue, Exit Course: BG1 rows 3 and 18), the castle's (Continue, Quit: a row lower),
    // a three-button prompt (course clear: Save & Continue, Save & Quit, Continue; QUIT's:
    // Continue, Save, Don't Save)
    // (4: the game-over prompt -- Continue, Quit: 32 rows each, at 56 and 104; 5: VS's pause -- Continue, Exit Course,
    //  Quit VS: as the three-button prompt's)
    static const float rows[6][3] = {{}, {24, 144}, {32, 152}, {40, 80, 120}, {56, 104}, {40, 80, 120}};
    const int kind = std::clamp((int)_hp.tl_pause, 1, 5), n = kind == 3 || kind == 5 ? 3 : 2;
    static const float src_x = 8, src_w = 240;
    const float src_h = kind == 4 ? 32 : 40;
    const float bw = (DS_W - 8.0f - 8.0f * (n - 1)) / n;   // each button's width (DS pixels), 8 apart and from the sides
    const float u = a.w / DS_W, s = bw / src_w * u;        // DS pixels to the window's; half size for two
    // faded as the screen they sit on darkens (a scene fading out: the game over's, after the choice -- the buttons
    // stayed lit over a black screen)
    float v = 1;
    {
        const uint32_t mb = m == 0 ? _hp.master_top : _hp.master_bottom, mode = (mb >> 14) & 3;
        if (mode == 2) v *= 1 - std::min(mb & 31u, 16u) / 16.0f;
        const uint32_t eff = (_hp.bldcnt >> 6) & 3;
        if ((_hp.bldcnt & 0x10) && eff == 3) v *= 1 - std::min(_hp.bldy & 31u, 16u) / 16.0f;
    }
    static const float white[4] = {1, 1, 1, 1};
    const float veil[4] = {0, 0, 0, 1 - v};   // (the screen copy takes no tint: a black veil over each button instead)
    [enc setRenderPipelineState:_blend];
    _map_key_screen = i;
    _map_key_hard = true;
    for (int k = 0; k < n; ++k) {
        const float dx = a.x + (4 + k * (bw + 8)) * u, dy = a.y + (DS_H - 4) * u - src_h * s;
        const float sy = rows[kind][k];
        const Box b{dx - src_x * s, dy - sy * s, DS_W * s, DS_H * s, true};
        const float x0 = std::clamp(std::floor(dx), 0.0f, W), y0 = std::clamp(std::floor(dy), 0.0f, H);
        const float x1 = std::clamp(std::ceil(dx + src_w * s), 0.0f, W), y1 = std::clamp(std::ceil(dy + src_h * s), 0.0f, H);
        if (x1 <= x0 || y1 <= y0) continue;
        [enc setScissorRect:MTLScissorRect{(NSUInteger)x0, (NSUInteger)y0, (NSUInteger)(x1 - x0), (NSUInteger)(y1 - y0)}];
        [self quad:enc box:b tex:_screen[i] color:white width:W height:H mode:1 screen:i];
        if (v < 1) [self quad:enc box:Box{x0, y0, x1 - x0, y1 - y0, true} tex:nil color:veil width:W height:H];
    }
    [enc setScissorRect:MTLScissorRect{0, 0, (NSUInteger)W, (NSUInteger)H}];
    _map_key_screen = -1;
    _map_key_hard = false;
    [enc setRenderPipelineState:_pipe];
}

// Touchless star select: L and R either side of the row of heads game_rt.cpp has the
// game draw along the top screen's foot -- the message font's own button glyphs (codes
// 252-253 and 254-255, two cells each), from the hi-res font (without the pack, the ROM's own
// smoothed), dark as the screen's text, and faded with the screen.
- (void)drawShoulderGlyphs:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p
                     width:(float)W height:(float)H {
    if (!p.top.on || (_lr_tried && !_lr_tex)) return;
    if (!_lr_tex) {
        _lr_tried = true;
        const int cw = 32, ch = 64, tw = 4 * cw;
        std::vector<uint8_t> px((size_t)tw * ch * 4, 0);
        rom_pictures::Font rom;
        const bool pack = !g_font.px.empty();
        if (!pack && !rom_pictures::font(rom)) return;
        for (int k = 0; k < 4; ++k) {   // (font 0)
            int gx = 0, gy = 0, gw = 0, gh = 0;
            if (pack) {
                auto g = g_font.glyph.find(252u + k);
                if (g != g_font.glyph.end()) { gx = g->second.x; gy = g->second.y; gw = g->second.w; gh = g->second.h; }
            } else {
                for (const rom_pictures::Glyph &g : rom.glyph) if (!g.font && g.code == 252 + k) { gx = g.x; gy = g.y; gw = g.w; gh = g.h; }
            }
            if (!gw) return;
            const uint8_t *from = pack ? g_font.px.data() : rom.px.data();
            const size_t row = pack ? (size_t)g_font.w : (size_t)rom.w;
            for (int y = 0; y < ch && y < gh; ++y)
                for (int x = 0; x < cw && x < gw; ++x) {
                    const uint8_t a = from[((size_t)(gy + y) * row + gx + x) * 4 + 3];
                    uint8_t *d = &px[((size_t)y * tw + k * cw + x) * 4];
                    d[0] = d[1] = d[2] = d[3] = a;   // white, premultiplied
                }
        }
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                      width:tw height:ch mipmapped:NO];
        _lr_tex = [_device newTextureWithDescriptor:td];
        [_lr_tex replaceRegion:MTLRegionMake2D(0, 0, tw, ch) mipmapLevel:0 withBytes:px.data() bytesPerRow:tw * 4];
    }
    const Box a = ds_area(p.top, 0);
    const float u = a.w / DS_W;
    const uint32_t m = _hp.master_top, mode = (m >> 14) & 3;
    const float f = std::min(m & 31u, 16u) / 16.0f, ink = 0.08f;
    float v = mode == 1 ? ink + (1 - ink) * f : mode == 2 ? ink * (1 - f) : ink;
    const uint32_t eff = (_hp.bldcnt >> 6) & 3;   // the scene fade: the sprites' brightness blend
    if ((_hp.bldcnt & 0x10) && (eff == 2 || eff == 3)) {
        const float y = std::min(_hp.bldy & 31u, 16u) / 16.0f;
        v = eff == 2 ? v + (1 - v) * y : v * (1 - y);
    }
    const float c[4] = {v, v, v, 1};
    const float cx[2] = {(float)(_hp.tl_lr & 0xFF), (float)(_hp.tl_lr >> 8 & 0xFF)}, cy = (float)(_hp.tl_lr >> 16 & 0xFF);
    [enc setRenderPipelineState:_blend];
    for (int k = 0; k < 2; ++k) {
        const Box b{a.x + (cx[k] - 8) * u, a.y + (cy - 8) * u, 16 * u, 16 * u, true};
        // the glyph pair's half of the texture: a box twice as wide, scissored to its half
        const Box t{b.x - k * b.w, b.y, b.w * 2, b.h, true};
        const float x0 = std::clamp(std::floor(b.x), 0.0f, W), y0 = std::clamp(std::floor(b.y), 0.0f, H);
        const float x1 = std::clamp(std::ceil(b.x + b.w), 0.0f, W), y1 = std::clamp(std::ceil(b.y + b.h), 0.0f, H);
        if (x1 <= x0 || y1 <= y0) continue;
        [enc setScissorRect:MTLScissorRect{(NSUInteger)x0, (NSUInteger)y0, (NSUInteger)(x1 - x0), (NSUInteger)(y1 - y0)}];
        [self quad:enc box:t tex:_lr_tex color:c width:W height:H mode:4];
    }
    [enc setScissorRect:MTLScissorRect{0, 0, (NSUInteger)W, (NSUInteger)H}];
    [enc setRenderPipelineState:_pipe];
}

// A minigame's rules prompt in Touchless mode (game_rt.cpp sm64ds_mg_prompt, HiresPresent::mg bit 15): Start (Return)
// RULES where the DS's A RULES was -- its sprite at 0xc0, 0xb0 on the main engine's screen (mg_box bit 16 the top), 18
// dots high, ending at x 226 -- faded with that screen as the DS's sprite would be
- (void)drawRulesPrompt:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p width:(float)W height:(float)H {
    const bool top = _hp.alt_screen < 2 || ((_hp.mg_box >> 16) & 1);   // (Mario's 3D games, that engine on each screen in turn: one place)
    const Box a = ds_area(top ? p.top : p.bottom, top ? 0 : 1);
    if (!a.on) return;
    id<MTLTexture> t = mg_rules_texture(_device);
    if (!t) return;
    const float u = a.w / DS_W, h = 18 * u, w = h * t.width / t.height;
    const uint32_t m = top ? _hp.master_top : _hp.master_bottom, mode = (m >> 14) & 3;
    float v = mode == 1 || mode == 2 ? 1 - std::min(m & 31u, 16u) / 16.0f : 1;
    const uint32_t eff = (_hp.bldcnt >> 6) & 3;   // (the scene fade: the sprites' brightness blend)
    if ((_hp.bldcnt & 0x10) && (eff == 2 || eff == 3)) v *= 1 - std::min(_hp.bldy & 31u, 16u) / 16.0f;
    if (v <= 0.01f) return;
    const float c[4] = {v, v, v, v};
    [enc setRenderPipelineState:_blend];
    float x = a.x + 227 * u - w, y = a.y + 176 * u - h / 2;
    if (p.gap > 0) {   // (the two screens one picture, a minigame's: the top one's corner is the middle of it -- beside it at its foot, or in its corner)
        const Box low = ds_area(p.bottom, 1);
        const float edge = p.bottom.x + p.bottom.w, beside = edge + 6 * u;
        x = beside + w + 6 * u <= W ? beside : low.x + 250 * u - w;
        y = low.y + 180 * u - h / 2;
    }
    [self quad:enc box:Box{x, y, w, h, true} tex:t color:c width:W height:H mode:4];
    [enc setRenderPipelineState:_pipe];
}

// Touchless: the confirm button where the DS showed its touch-the-screen picture (game_rt.cpp sm64ds_mg_press,
// HiresPresent::mg_press) -- 26 dots high round the picture's middle, pressed while the DS's flashed, faded with that
// screen as the DS's sprite would be
- (void)drawPressPrompt:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p width:(float)W height:(float)H {
    const uint32_t m0 = _hp.mg_press;
    const bool top = (m0 >> 17) & 1;
    const Box a = ds_area(top ? p.top : p.bottom, top ? 0 : 1);
    if (!a.on) return;
    id<MTLTexture> t = mg_press_texture((m0 >> 16) & 1, _device);
    if (!t) return;
    const float u = a.w / DS_W, h = 26 * u, w = h * t.width / t.height;
    const uint32_t m = top ? _hp.master_top : _hp.master_bottom, mode = (m >> 14) & 3;
    float v = mode == 1 || mode == 2 ? 1 - std::min(m & 31u, 16u) / 16.0f : 1;
    const uint32_t eff = (_hp.bldcnt >> 6) & 3;
    if ((_hp.bldcnt & 0x10) && (eff == 2 || eff == 3)) v *= 1 - std::min(_hp.bldy & 31u, 16u) / 16.0f;
    if (v <= 0.01f) return;
    const float c[4] = {v, v, v, v};
    [enc setRenderPipelineState:_blend];
    [self quad:enc box:Box{a.x + (m0 & 0xFF) * u - w / 2, a.y + ((m0 >> 8) & 0xFF) * u - h / 2, w, h, true} tex:t color:c width:W height:H mode:4];
    [enc setRenderPipelineState:_pipe];
}

// The Bounce games' chosen Mario (game_rt.cpp mg_pad, the cursor bit on him): with high-res he glows round his outline
// (his triangles marked as a player's -- sm64ds_mg_glow -- after_kernel), the halo's place
// Display -> Menu star glow: on the file select and the star select (game_rt's hud_state bits 26, 27) the gold stars'
// triangles (build.cpp) are marked as the Bounce games' Mario is, and after_kernel draws a faint gold haze round them
- (bool)menuGlow {
    return g_set.menu_star && _hires && _have_hp && _post && (_hp.hud_state & (3u << 26));
}

- (bool)mgGlow {
    return _hires && _have_hp && (_hp.mg & 7) >= 2 && (_hp.mg & 0x100) && !(_hp.mg & 0x800) &&
           ((int)((_hp.mg >> 9) & 3) | (int)((_hp.mg >> 10) & 4)) == 7;
}

// Display -> Menu halo glow: how much of the halo's glow to add again (0-0.85) -- brightened the moment the pick moves
// to another thing (or the halo comes up), out over a quarter second. id: the pick (its place and size); now: game time
// (HiresPresent::hud_time); the first picture already lit
static float halo_brighten(uint64_t id, float now) {
    static uint64_t last_id;
    static float t0 = -1, seen = -1;
    if (id != last_id || seen < 0 || now < seen || now - seen > 0.2f) { last_id = id; t0 = now; }
    seen = now;
    const float t = now - t0 + 1 / 30.0f;
    return t < 0.05f ? 0.85f * t / 0.05f : 0.85f * std::exp(-(t - 0.05f) / 0.12f);
}

// The controller's stylus: a faint ring on the touch screen, brighter and
// filled while R2 touches, fading out a couple of seconds after last use.
- (void)drawPointer:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p width:(float)W height:(float)H {
    const Box b = ds_area(p.bottom, 1);
    if (!b.on) return;
    const bool cursor = _have_hp && (_hp.mg & 0x100);   // (a minigame menu's D-pad cursor: the button it is on haloed)
    // a window wipe over the touch screen (the star or circle between rounds, after PLAY AGAIN): the halo goes behind it
    // with the button it is round, not left on the wipe's plain colour
    // (screen 0 top, 1 bottom, at g: false where the wipe has it shut -- nothing of that screen shows)
    auto wipe_for = [&](int scr, const Box &g) {
        _halo_wipe.on = false;
        if (!_have_hp || !(_hp.wipe >> 31) || !((_hp.wipe >> (2 + (scr == (int)_hp.sprite_ovr_screen ? 1 : 0))) & 1)) return true;
        if (_hp.wipe_size <= 0.0f) return false;
        _halo_wipe = {true, g.x, g.y, g.w / DS_W, (float)(_hp.wipe & 3), _hp.wipe_size};
        return true;
    };
    struct HaloWipeOff { bool &on; ~HaloWipeOff() { on = false; } } halo_wipe_off{_halo_wipe.on};   // (only this draw's quads)
    if (cursor && [self mgGlow]) {   // (the Bounce games: the chosen Mario glows instead -- the halo only drawn without high-res)
        // the screens alternate their 3D a frame each (the two-screen 3D games): the one not drawn this frame shows the
        // DS's capture of the last -- its glow, drawn then, laid over it
        static const float white[4] = {1, 1, 1, 1};
        [enc setRenderPipelineState:_blend];
        for (int s = 0; s < 2; ++s)
            if (_mg_glow_ok[s] && _mg_glow_tex[s] && (int)_hp.three_d != s && !_alt_used[s]) {   // (a kept picture has its glow)
                const Box g = ds_area(s == 0 ? p.top : p.bottom, 1);
                if (g.on && wipe_for(s, g)) [self quad:enc box:g tex:_mg_glow_tex[s] color:white width:W height:H mode:4];
            }
        [enc setRenderPipelineState:_pipe];
        return;
    }
    const float s = b.w / DS_W;
    if (cursor && !wipe_for(1, b)) return;   // (the touch screen shut by the wipe: no halo)
    if (cursor && _hp.mg_line) {   // Mario's Slides: the rung A would draw, see-through, in the halo below
        const float x0 = (_hp.mg_line & 0xFF) * s, y0 = ((_hp.mg_line >> 8) & 0xFF) * s, x1 = ((_hp.mg_line >> 16) & 0xFF) * s, y1 = (_hp.mg_line >> 24) * s;
        const int thick = std::max(2, (int)std::lround(2.6f * s)), edge = std::max(1, (int)std::lround(0.9f * s)), pad = thick + 2 * edge + 2;
        const float lx = std::min(x0, x1) - pad, ly = std::min(y0, y1) - pad;
        const int tw = (int)std::ceil(std::abs(x1 - x0)) + 2 * pad, th = (int)std::ceil(std::abs(y1 - y0)) + 2 * pad;
        id<MTLTexture> t = mg_rung_texture(tw, th, (int)std::lround(x0 - lx), (int)std::lround(y0 - ly), (int)std::lround(x1 - lx), (int)std::lround(y1 - ly),
                                           thick, edge, (_hp.mg & 0x2000) != 0, _device);
        static const float white[4] = {1, 1, 1, 1};
        [enc setRenderPipelineState:_blend];
        [self quad:enc box:Box{std::round(b.x + lx), std::round(b.y + ly), (float)tw, (float)th, true} tex:t color:white width:W height:H mode:4];
        [enc setRenderPipelineState:_pipe];
    }
    if (cursor && _hp.mg_shape_w && _hp.mg_shape_h) {   // a minigame's thing drawn as sprites: the halo round its own outline (game_rt.cpp mg_trace)
        const float sc = std::min(s, 6.0f);   // (past 6 a screen pixel a dot, scaled up smooth: the outline costs the CPU each change)
        // a thing drawn as a 3D figure (Minigame characters in 3D: Sound's chests): round the model, not the DS's sprite
        int sx = _hp.mg_shape_x, sy = _hp.mg_shape_y, sw = _hp.mg_shape_w, sh = _hp.mg_shape_h, sub = 1;
        const uint8_t *bits = _hp.mg_shape;
        constexpr int kSub = 2;   // (the model traced at twice the DS's dots: its curves, not the DS's steps)
        static uint8_t fig_bits[(DS_W + 16) * (DS_H + 16) * kSub * kSub / 8];   // (a whole Wiggler: the screen and its margin)
        for (const scene::FigureFrame &f : _t2d.figures)
            if (f.on && f.screen == 1 && scene::figure_shape(f, sx, sy, sw, sh, bits, sx, sy, sw, sh, fig_bits, 8, DS_W + 16, DS_H + 16, kSub)) {
                bits = fig_bits; sub = kSub; break;
            }
        id<MTLTexture> gt = nil, t = nil;
        if (sub == 1 && _pick_ok) {   // traced from the thing's hi-res art as drawn (compose.mm haloPick)
            t = _pick_halo;
            gt = _pick_glow;
        } else {   // (traced from the DS's pixels: their steps smoothed -- the Loves Me petal's curve; a figure's model)
            t = mg_outline_texture(bits, sw, sh, sc / sub, 2.5f * sc, std::max(1.0f, 0.9f * sc), 3.0f * sc, _device,
                                   g_set.menu_halo ? &gt : nullptr, sub == 1 ? 0.8f : 1.3f, sub == 1 ? 0.4f : 0.0f);
        }
        sw /= sub; sh /= sub;
        static const float white[4] = {1, 1, 1, 1};
        [enc setRenderPipelineState:_blend];
        const Box ob{std::round(b.x + sx * s), std::round(b.y + sy * s), std::round(sw * s), std::round(sh * s), true};
        // (on the touch screen only: a head half off its top edge haloed there, not into the gap above)
        const float cx0 = std::clamp(std::floor(b.x), 0.0f, W), cy0 = std::clamp(std::floor(b.y), 0.0f, H);
        const float cx1 = std::clamp(std::ceil(b.x + b.w), 0.0f, W), cy1 = std::clamp(std::ceil(b.y + b.h), 0.0f, H);
        if (cx1 > cx0 && cy1 > cy0) [enc setScissorRect:MTLScissorRect{(NSUInteger)cx0, (NSUInteger)cy0, (NSUInteger)(cx1 - cx0), (NSUInteger)(cy1 - cy0)}];
        [self quad:enc box:ob tex:t color:white width:W height:H mode:4];
        if (g_set.menu_halo && gt) {   // (Display -> Menu halo glow: its glow again, a moment, as the pick moves)
            const float k = halo_brighten((uint64_t)_hp.mg_shape_x | (uint64_t)_hp.mg_shape_y << 16 | (uint64_t)_hp.mg_shape_w << 32 |
                                          (uint64_t)_hp.mg_shape_h << 48 | 1ull << 63, _hp.hud_time);   // (the pick: the DS's trace, steady while the lid moves)
            const float kc[4] = {1, 0.9f, 0.66f, k};   // (a touch warm: warm white on the pale menus barely shows)
            if (k > 0.01f) [self quad:enc box:ob tex:gt color:kc width:W height:H mode:4];
        }
        [enc setScissorRect:MTLScissorRect{0, 0, (NSUInteger)W, (NSUInteger)H}];
        [enc setRenderPipelineState:_pipe];
        return;
    }
    if (cursor && (_hp.mg_box & 0xFFFF)) {   // the VS boards' pick: a white halo round the button, edged dark, softly glowing (mg_cursor_texture)
        const int bw = (int)std::lround((_hp.mg_box & 0xFF) * s), bh = (int)std::lround(((_hp.mg_box >> 8) & 0xFF) * s);
        const int band = std::max(2, (int)std::lround(2.5f * s)), edge = std::max(1, (int)std::lround(0.9f * s));   // (2.5 DS dots: the VS boards' halo)
        const int rd = (int)((_hp.mg_box >> 17) & 31), round = rd ? (int)std::lround((rd - 1) * s) : -1;   // (the thing's own corners: mg_pick.cpp)
        const int glow = std::max(2, (int)std::lround(3.0f * s));
        id<MTLTexture> t = mg_cursor_texture(bw, bh, band, edge, round, (int)((_hp.mg_box >> 22) & 0xFF), glow, _device);
        const float cx = b.x + ((_hp.mg >> 16) & 0xFF) * s, cy = b.y + (_hp.mg >> 24) * s;
        static const float white[4] = {1, 1, 1, 1};
        [enc setRenderPipelineState:_blend];
        // (whole pixels: the texture's own, unfiltered -- placed between two, its thin lines blurred into a rough edge)
        const Box hb{std::round(cx - bw / 2.0f) - ((int)t.width - bw) / 2, std::round(cy - bh / 2.0f) - ((int)t.height - bh) / 2,
                     (float)t.width, (float)t.height, true};
        [self quad:enc box:hb tex:t color:white width:W height:H mode:4];
        if (g_set.menu_halo) {   // (Display -> Menu halo glow: its glow again, a moment, as the pick moves -- the same place)
            const float k = halo_brighten((uint64_t)(_hp.mg >> 16) | (uint64_t)(_hp.mg_box & 0x7FFFFFFF) << 16, _hp.hud_time);
            const float kc[4] = {1, 0.9f, 0.66f, k};   // (a touch warm: warm white on the pale menus barely shows)
            if (k > 0.01f)
                [self quad:enc box:hb tex:mg_cursor_texture(bw, bh, band, edge, round, (int)((_hp.mg_box >> 22) & 0xFF), glow, _device, true)
                     color:kc width:W height:H mode:4];
        }
        [enc setRenderPipelineState:_pipe];
        return;
    }
    // curling's pull, while A is held ("a circle with a dotted tether to the shell ... the circle moves
    // depending on where the analogue stick is pointed"): a ring where the stick points, back from the stone (the game
    // brings each out at 128, 128), dots between -- the game's own hand barely moves (held to a strip under the stone).
    // The throw goes back the other way through the stone
    const int band_mode = _have_hp && (_hp.mg & 7) >= 2 && !(_hp.mg & 0x900) ? (int)((_hp.mg >> 9) & 3) | (int)((_hp.mg >> 10) & 4) : 0;
    if (band_mode == 7) return;   // (the Bounce games: only the halo, on the Mario A bounces)
    if (_have_hp && (_hp.mg & 7) >= 2 && ((_hp.mg >> 3) & 31) + 0x168 == 0x173 && touchless()) return;   // (Mario's Slides: the halo's rung)
    if (_have_hp && (_hp.mg & 7) >= 2 && ((_hp.mg >> 3) & 31) + 0x168 == 0x178 && touchless()) return;   // (Pinball: A and the stick work its spring, nothing is pointed at)
    if (_have_hp && (_hp.mg & 7) >= 2 && ((_hp.mg >> 3) & 31) + 0x168 == 0x183 && touchless()) {   // Hide and Boo Seek: the torch ring
        if (!cursor) return;                                                                         // (game_rt.cpp mg_pad: A rubs its circle)
        const int edge = std::max(1, (int)std::lround(0.9f * s));
        id<MTLTexture> t = mg_dot_texture((int)std::lround(12 * s), std::max(2, (int)std::lround(1.8f * s)), edge, _device);   // (round the rub's 8-dot stroke)
        const float cx = b.x + ((_hp.mg >> 16) & 0xFF) * s, cy = b.y + (_hp.mg >> 24) * s;
        static const float white[4] = {1, 1, 1, 1};
        [enc setRenderPipelineState:_blend];
        [self quad:enc box:Box{std::round(cx - t.width / 2.0f), std::round(cy - t.height / 2.0f), (float)t.width, (float)t.height, true} tex:t color:white width:W height:H mode:4];
        [enc setRenderPipelineState:_pipe];
        return;
    }
    if (band_mode == 2 && (_in.band_state == 1 || _in.band_state == 2)) {
        if (_in.band_state == 2) return;   // (thrown: the stone is on its way)
        const float R = 46, sx0 = 128, sy0 = 128;   // (full pull: the ring clear of the screen's foot)
        const float ex = std::clamp(sx0 + _in.band_vx * R, 8.0f, (float)DS_W - 8), ey = std::clamp(sy0 - _in.band_vy * R, 8.0f, (float)DS_H - 8);
        const int edge = std::max(1, (int)std::lround(0.9f * s));
        static const float white[4] = {1, 1, 1, 1};
        [enc setRenderPipelineState:_blend];
        auto put = [&](id<MTLTexture> t, float x, float y) {
            [self quad:enc box:Box{b.x + x * s - t.width / 2.0f, b.y + y * s - t.height / 2.0f, (float)t.width, (float)t.height, true} tex:t color:white width:W height:H mode:4];
        };
        const float len = std::hypot(ex - sx0, ey - sy0), ringd = 16;
        if (len > ringd / 2 + 4) {   // the tether: a dot every 6 dots, from the stone's edge to the ring's
            id<MTLTexture> dot = mg_dot_texture(std::max(3, (int)std::lround(2.6f * s)), 0, edge, _device);
            for (float d = 12; d < len - ringd / 2 - 1; d += 6) put(dot, sx0 + (ex - sx0) * d / len, sy0 + (ey - sy0) * d / len);
        }
        put(mg_dot_texture((int)std::lround(ringd * s), std::max(2, (int)std::lround(2.5f * s)), edge, _device), ex, ey);
        [enc setRenderPipelineState:_pipe];
        return;
    }
    const double idle = plat::now() - _in.pointer_active;
    float a = idle < 1.5 ? 1.0f : idle < 2.5 ? (float)(2.5 - idle) : 0.0f;
    if (_in.pad_touch) a = 1;
    if (a <= 0) return;
    const float d = 11 * s;
    Box r;
    r.x = b.x + _in.px * s - d / 2;
    r.y = b.y + _in.py * s - d / 2;
    r.w = r.h = d;
    r.on = true;
    const float idle_c[4] = {1, 1, 1, 0.55f * a}, touch_c[4] = {1.0f, 0.92f, 0.45f, 0.85f};
    [enc setRenderPipelineState:_blend];
    [self quad:enc box:r tex:nil color:_in.pad_touch ? touch_c : idle_c width:W height:H mode:2];
    [enc setRenderPipelineState:_pipe];
}

// The minigames' pointer: the right stick moves it, faster the further it leans (a lean of a fifth creeps for aiming,
// all the way flings it -- curling's and the slingshot's flicks need the pace of a stylus), and in play the left stick
// too (the D-pad has nothing to do there); R2 touches. On the select and a game's pause the D-pad's cursor (the game's,
// HiresPresent::mg bit 8) takes it to each button it moves to
// A minigame paused in Touchless mode or on one screen: the pad's controls (mg_controls_texture) by the DS's rules --
// in the window's free side beside the screens when it is wide enough to read there, else over the top screen (the
// rules: they tell the touch, the panel what does it here)
- (void)drawMgControls:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p width:(float)W height:(float)H {
    if (!_have_hp || (_hp.mg & 7) < 2 || !(_hp.mg & 0x800) || ![self minigameLayout:W height:H]) return;
    int band = (int)((_hp.mg >> 9) & 3) | (int)((_hp.mg >> 10) & 4);
    if (band == 7 && ((_hp.mg >> 3) & 31) + 0x168 >= 0x180 && ((_hp.mg >> 3) & 31) + 0x168 <= 0x181) band = 11;   // (the Trampoline games: the Bounce games' way)
    if (!band) {   // (the games of picking things: mg_pick.cpp's list)
        const int scene = (int)((_hp.mg >> 3) & 31) + 0x168;
        static const int picks[] = {0x16e, 0x169, 0x16c, 0x16d, 0x16f, 0x17f, 0x185, 0x182, 0x186, 0x16a, 0x16b, 0x17b, 0x184, 0x17d, 0x17e, 0x17c, 0x17a};
        if (scene == 0x172) band = 6;
        else if (scene == 0x173) band = (_hp.mg & 0x4000) ? 9 : 8;   // (Mario's Slides: the rung; 9 the GO! entry)
        else if (scene == 0x183) band = 10;                           // (Hide and Boo Seek: the torch)
        else for (int p : picks) if (p == scene) band = 5;
    }
    id<MTLTexture> t = mg_controls_texture(band, _device);
    if (!t) return;
    const float tw = mg_controls_width(), th = vs_choice_height();
    float x0 = W, x1 = 0;
    for (const Box *b : {&p.top, &p.bottom}) if (b->on) { x0 = std::min(x0, b->x); x1 = std::max(x1, b->x + b->w); }
    const float m = H * 0.03f, side = std::max(x0, W - x1) - 2 * m;
    float s = std::min(side / tw, (H - 2 * m) / th);
    Box r;
    if (s * th >= H * 0.6f) {   // beside: the wider free side, the panel's middle at its middle
        const bool right = W - x1 >= x0;
        const float cx = right ? (x1 + W) / 2 : x0 / 2;
        r = Box{cx - tw * s / 2, (H - th * s) / 2, tw * s, th * s, true};
    } else {   // over the top screen, fitted in it
        const Box &b = p.top.on ? p.top : p.bottom;
        s = std::min(b.w / tw, b.h / th);
        r = Box{b.x + (b.w - tw * s) / 2, b.y + (b.h - th * s) / 2, tw * s, th * s, true};
    }
    static const float white[4] = {1, 1, 1, 1};
    [enc setRenderPipelineState:_blend];
    [self quad:enc box:r tex:t color:white width:W height:H mode:4];
    [enc setRenderPipelineState:_pipe];
}

// The VS course select on the hall: the course's picture on the hall's painting (the pack's
// vs_board/course_<k>.png -- or SM64DS_VS_PAINTINGS, a folder to try; without it, the ROM's), ...
static bool g_course_pack[9];   // (the texture pack's own painting, not the ROM's picture)
- (id<MTLTexture>)coursePainting:(int)k {
    static id<MTLTexture> t[9];
    static bool tried[9];
    if (k < 0 || k > 8) return nil;
    if (!tried[k]) {
        tried[k] = true;
        const char *e = std::getenv("SM64DS_VS_PAINTINGS");
        char nm[32];
        std::snprintf(nm, sizeof nm, "/course_%d.png", k);
        const std::string f = (e ? std::string(e) : addon_textures_dir() + "/vs_board") + nm;
        std::vector<uint32_t> px;
        uint32_t w = 0, h = 0;
        if ((g_course_pack[k] = load_png_premultiplied(f, px, w, h)) || rom_pictures::picture_premultiplied("course_" + std::to_string(k), px, w, h)) {   // (no pack: the ROM's)
            MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:YES];
            t[k] = [_device newTextureWithDescriptor:d];
            [t[k] replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:px.data() bytesPerRow:w * 4];
            id<MTLCommandBuffer> cb = [_queue commandBuffer];
            id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
            [bl generateMipmapsForTexture:t[k]];
            [bl endEncoding];
            [cb commit];
        }
    }
    return t[k];
}

// ... and over the hall, the arrows beside the painting (where there is a course that way, while it
// is being chosen) and the course's name low in the picture, in the game's font
- (void)drawCourseSelect:(id<MTLRenderCommandEncoder>)enc width:(float)W height:(float)H {
    const int k = (int)(g_vs_course_state & 0xFF);
    const bool choosing = (g_vs_course_state & 0x100) != 0, last = (g_vs_course_state & 0x200) != 0;
    const uint8_t *mem = game_memory(&g_game);
    const HiresTri *tr = reinterpret_cast<const HiresTri *>(mem + _hp.tris);
    const HiresTex *tx = reinterpret_cast<const HiresTex *>(mem + _hp.texs);
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;   // the painting, in the DS screen's pixels
    for (uint32_t i = 0; i < _hp.tri_count; ++i) {
        const HiresTri &t = tr[i];
        if (t.tex == ~0u || t.tex >= _hp.tex_count) continue;
        auto it = _key_by_addr.find(tx[t.tex].rgba);
        if (it == _key_by_addr.end() || (it->second ^ ((uint64_t)tx[t.tex].w << 48) ^ ((uint64_t)tx[t.tex].h << 56)) != kHallPaintingKey) continue;
        for (int q = 0; q < 3; ++q) { x0 = std::min(x0, t.x[q]); x1 = std::max(x1, t.x[q]); y0 = std::min(y0, t.y[q]); y1 = std::max(y1, t.y[q]); }
    }
    const Box b3 = [self threeDBox:W height:H];
    if (b3.w <= 0 || b3.h <= 0) return;
    const float xs = (_ultra || _hplus ? _xscale : _wide ? _wshare : 1.0f);
    auto sx = [&](float x) { return b3.x + b3.w * 0.5f + (x - DS_W * 0.5f) / (DS_W * 0.5f) * b3.w * 0.5f * xs; };
    auto sy = [&](float y) { return b3.y + y / DS_H * b3.h; };
    static const float white[4] = {1, 1, 1, 1};
    [enc setRenderPipelineState:_blend];
    Box at[2];   // (the arrows, for a click on them; none drawn: off)
    if (choosing && x1 > x0) {
        const float ah = b3.h * 0.16f, aw = ah * 0.75f, cy = (sy(y0) + sy(y1)) / 2, gap = b3.h * 0.03f;
        const double t = g_settings_live ? plat::now() : g_step_frame / 30.0;   // (a test run: by the frame, so its pictures repeat)
        const float bob = (float)std::sin(t * 6.0) * ah * 0.06f;   // (a little to and fro)
        if (k > 0) if (id<MTLTexture> a = vs_course_arrow_texture(false, _device))
            [self quad:enc box:at[0] = Box{sx(x0) - gap - aw - bob, cy - ah / 2, aw, ah, true} tex:a color:white width:W height:H mode:4];
        if (!last) if (id<MTLTexture> a = vs_course_arrow_texture(true, _device))
            [self quad:enc box:at[1] = Box{sx(x1) + gap + bob, cy - ah / 2, aw, ah, true} tex:a color:white width:W height:H mode:4];
    }
    session::vs_course_arrows(at[0], at[1]);
    if (id<MTLTexture> nt = vs_course_name_texture(k, _device)) {
        const float nh = b3.h * 0.085f, nw = nh * nt.width / nt.height;
        [self quad:enc box:Box{b3.x + (b3.w - nw) / 2, b3.y + b3.h * 0.86f - nh / 2, nw, nh, true} tex:nt color:white width:W height:H mode:4];
    }
    // (its hints: the bar under the picture, hintKind 12)
    [enc setRenderPipelineState:_pipe];
}

// ... and on the touch screen's course page, an added course chosen (4 on): its name where the DS's four have theirs,
// and the added courses' paintings in the four frames (vs_flow.cpp vs_course_first: from Bob-omb Battlefield, or the
// one after with the last chosen), the others dimmed once one is picked, as the DS's are. The DS's own four courses:
// the pack's paintings over their small pictures, as in the hall (no pack: the DS's pictures), its name left as it is
- (void)drawCourseTouch:(id<MTLRenderCommandEncoder>)enc box:(const Box &)screen width:(float)W height:(float)H {
    const int k = (int)(g_vs_course_state & 0xFF);
    if (g_vs_course_state == 0xFFFFFFFFu || k > 8 || !_have_hp || _hp.play) return;
    const Box a = ds_area(screen, 1);
    if (a.w <= 0 || a.h <= 0) return;
    // (the touch screen's own fade, to black or white: its master brightness, and its sprites' brightness blend)
    float dark = 1, al = 1;
    auto fade = [&](uint32_t how, uint32_t k16) { if (how == 1) al *= 1 - std::min(k16 & 31u, 16u) / 16.0f; else if (how == 2) dark *= 1 - std::min(k16 & 31u, 16u) / 16.0f; };
    fade((_hp.master_bottom >> 14) & 3, _hp.master_bottom);
    const uint32_t eff = (_hp.sub_bld >> 6) & 3;
    if (_hp.sub_bld & 0x10) fade(eff == 2 ? 1 : eff == 3 ? 2 : 0, _hp.sub_bld >> 16);
    const float px = a.w / DS_W, py = a.h / DS_H;
    [enc setRenderPipelineState:_blend];
    const int first = k > 7 ? 5 : k > 3 ? 4 : 0;
    const bool choosing = (g_vs_course_state & 0x100) != 0;
    for (int i = 0; i < 4; ++i)
        if (id<MTLTexture> t = [self coursePainting:first + i]; t && (first || g_course_pack[i])) {
            const float d = dark * (choosing || first + i == k ? 1.0f : 0.42f);
            const float c[4] = {d, d, d, al};
            [self quad:enc box:Box{a.x + (9 + 64 * i) * px, a.y + 49 * py, 46 * px, 46 * py, true} tex:t color:c width:W height:H mode:4];
        }
    if (id<MTLTexture> t = k > 3 ? vs_course_title_texture(k, _device) : nil) {
        const float c[4] = {dark, dark, dark, al};
        float h = 28 * py, w = h * t.width / t.height;
        if (w > 244 * px) { h *= 244 * px / w; w = 244 * px; }   // (the long names, to the screen's width)
        [self quad:enc box:Box{a.x + 128 * px - w / 2, a.y + 21 * py - h / 2, w, h, true} tex:t color:c width:W height:H mode:4];
    }
    if (choosing) {   // the page's arrows, beside the text box: a tap turns to the four before or after (rt/vs_colours.cpp)
        const float c[4] = {dark, dark, dark, al}, w = 19.5f * px, h = 26 * py;
        const double now = g_settings_live ? plat::now() : g_step_frame / 30.0;
        const float bob = (float)std::sin(now * 6.0) * 1.2f * px;
        if (k > 3) if (id<MTLTexture> t = vs_course_arrow_texture(false, _device))
            [self quad:enc box:Box{a.x + 16 * px - w / 2 - bob, a.y + 126 * py - h / 2, w, h, true} tex:t color:c width:W height:H mode:4];
        if (g_vs_course_state & 0x400) if (id<MTLTexture> t = vs_course_arrow_texture(true, _device))
            [self quad:enc box:Box{a.x + 240 * px - w / 2 + bob, a.y + 126 * py - h / 2, w, h, true} tex:t color:c width:W height:H mode:4];
    }
    [enc setRenderPipelineState:_pipe];
}

// The VS colour page: each controller's tag over the Yoshi it is on. The lobby draws its Yoshis
// itself (they are not actors, nor the players): one model's textures, each Yoshi with its own
// palette -- so a texture image drawn with two or more palettes is the Yoshis' skin, and each
// palette's average colour says whose (its pixels BGRA). Where its triangles are (the DS screen's
// pixels) gives the Yoshi's middle and the top of its head.
// The hall's Yoshis' heads on the screen, by player: figure n wears palette slot n (game_rt.cpp's VS colours:
// the figures' palette base + 2n), so a triangle textured with that palette is player n's
- (void)yoshiHeads:(float (*)[2])at ok:(bool *)ok width:(float)W height:(float)H {
    for (int k = 0; k < 4; ++k) ok[k] = false;
    const uint8_t *mem = game_memory(&g_game);
    if (!_hp.tri_count || !_hp.tex_count) return;
    const uint32_t base = _hg.figpal_v;   // (captureHandoff)
    if (!_hg.figpal || !base) return;
    const HiresTri *tr = reinterpret_cast<const HiresTri *>(mem + _hp.tris);
    const HiresTex *tx = reinterpret_cast<const HiresTex *>(mem + _hp.texs);
    struct Acc { double x = 0; int n = 0; float top = 1e9f; } acc[4];
    for (uint32_t i = 0; i < _hp.tri_count; ++i) {
        const HiresTri &t = tr[i];
        if (t.tex == ~0u || t.tex >= _hp.tex_count) continue;
        const int32_t d = (int32_t)(tx[t.tex].pltt_base & 0x1FFF) - (int32_t)base;
        if (d < 0 || d > 6 || (d & 1)) continue;
        bool on = true;   // (only what is drawn on the screen: a triangle clipped away carries no place)
        for (int k = 0; k < 3; ++k) on &= t.w[k] > 0 && t.x[k] > -DS_W && t.x[k] < 2 * DS_W && t.y[k] > -DS_H / 2 && t.y[k] < DS_H * 1.5f;
        if (!on) continue;
        Acc &a = acc[d >> 1];
        for (int k = 0; k < 3; ++k) { a.x += t.x[k]; a.top = std::min(a.top, t.y[k]); }
        a.n += 3;
    }
    const Box b3 = [self threeDBox:W height:H];
    const float xs = (_ultra || _hplus ? _xscale : _wide ? _wshare : 1.0f);
    for (int k = 0; k < 4; ++k) {
        if (acc[k].n == 0) continue;
        const float x = (float)(acc[k].x / acc[k].n);
        at[k][0] = b3.x + b3.w * 0.5f + (x - DS_W * 0.5f) / (DS_W * 0.5f) * b3.w * 0.5f * xs;
        at[k][1] = b3.y + acc[k].top / DS_H * b3.h;
        ok[k] = true;
    }
}

// The co-op start's character page over the hall: each player's tag over their figure (the game's figures, as the
// player's character: game_coop_figs gives their feet), projected through the hall's own view
- (void)drawFigureTags:(id<MTLRenderCommandEncoder>)enc width:(float)W height:(float)H {
    if (!_hg.figs) return;   // (captureHandoff)
    const float (*fig)[4] = _hg.figs_d;
    const float *v = _hp.view;
    const Box b3 = [self threeDBox:W height:H];
    const float xs = (_ultra || _hplus ? _xscale : _wide ? _wshare : 1.0f), th = std::round(H * 0.07f);
    static const float head = std::getenv("SM64DS_FIG_TAG_UP") ? (float)std::atof(std::getenv("SM64DS_FIG_TAG_UP")) : 26.0f;   // (view units over the feet)
    [enc setRenderPipelineState:_blend];
    for (int k = 0; k < vs_choice_players() && k < 4; ++k) {
        if (fig[k][3] < 0.5f) continue;
        const float w[3] = {fig[k][0], fig[k][1] + head, fig[k][2]};
        float e[3], cl[4];
        for (int i = 0; i < 3; ++i) e[i] = w[0] * v[i] + w[1] * v[3 + i] + w[2] * v[6 + i] + v[9 + i];
        for (int c = 0; c < 4; ++c) cl[c] = _hp.proj[c] * e[0] + _hp.proj[4 + c] * e[1] + _hp.proj[8 + c] * e[2] + _hp.proj[12 + c];
        if (cl[3] < 1e-4f) continue;
        const float sx = b3.x + b3.w * (0.5f + cl[0] / cl[3] * 0.5f * xs), sy = b3.y + b3.h * (0.5f - scene::clip_y(cl[1] / cl[3], 1.0f, _yscale, _yshift) * 0.5f);
        id<MTLTexture> t = vs_choice_tag_texture(k, _device);
        if (!t) continue;
        static const float white[4] = {1, 1, 1, 1};
        const float tw = th * t.width / 110.0f, hh = th * t.height / 110.0f;
        if (sx < b3.x || sx > b3.x + b3.w) continue;   // (its figure still off the picture -- walking in: no tag beside the picture)
        const float tx = std::clamp(sx - tw / 2, b3.x, b3.x + b3.w - tw);   // (near the edge: the tag kept inside it)
        [self quad:enc box:Box{tx, std::max(sy - hh, b3.y), tw, hh, true} tex:t color:white width:W height:H mode:4];
    }
    [enc setRenderPipelineState:_pipe];
}

- (void)drawYoshiTags:(id<MTLRenderCommandEncoder>)enc width:(float)W height:(float)H {
    static const bool trace = std::getenv("SM64DS_VS_SPOTS_TRACE") != nullptr;
    float at[4][2];
    bool ok[4];
    [self yoshiHeads:at ok:ok width:W height:H];
    if (trace)
        std::fprintf(stderr, "vs spots %u: %s%.0f,%.0f %s%.0f,%.0f %s%.0f,%.0f %s%.0f,%.0f (%.0fx%.0f)\n", _hp.frame,
                     ok[0] ? "" : "-", at[0][0], at[0][1], ok[1] ? "" : "-", at[1][0], at[1][1],
                     ok[2] ? "" : "-", at[2][0], at[2][1], ok[3] ? "" : "-", at[3][0], at[3][1], W, H);
    const int n = vs_choice_players();
    const float th = std::round(H * 0.055f);
    [enc setRenderPipelineState:_blend];
    for (int k = 0; k < 4; ++k) {   // player k's Yoshi: their tag over its head
        if (!ok[k]) continue;
        std::vector<int> on;
        if (k < n) on.push_back(k);
        if (on.empty()) continue;
        float tw[4], total = 0;
        for (size_t j = 0; j < on.size(); ++j) {
            id<MTLTexture> t = vs_choice_tag_texture(on[j], _device);
            tw[j] = t ? th * t.width / 110.0f : 0;   // (th: the pill's height -- 110 of the tag's texels; the swatches under it)
            total += tw[j] + (j ? th * 0.15f : 0);
        }
        float x = at[k][0] - total / 2;
        for (size_t j = 0; j < on.size(); ++j) {
            id<MTLTexture> t = vs_choice_tag_texture(on[j], _device);
            if (!t) continue;
            static const float white[4] = {1, 1, 1, 1};
            const float hh = th * t.height / 110.0f;
            [self quad:enc box:Box{x, at[k][1] - hh, tw[j], hh, true} tex:t color:white width:W height:H mode:4];
            x += tw[j] + th * 0.15f;
        }
    }
    [enc setRenderPipelineState:_pipe];
}

@end
