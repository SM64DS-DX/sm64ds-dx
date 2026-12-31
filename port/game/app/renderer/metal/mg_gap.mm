// The Mac renderer's space between the two screens, in the minigames whose play field runs over both (Interface -> Minigame
// screen gap; rt/mg_gap.cpp). What moves through it is a picture of its own (game_mg_gap_view), built and composed by a
// renderer of its own as co-op's message is (coop_msg.mm), at the screens' own scale, drawn in the room place() leaves
// between them (Placement::gap). Under it the field: the game's own rows there (the Snowball's course), else -- the other
// games have nothing drawn there -- the two screens' own scenery carried on into it (mg_gap_fs). GameRenderer (MgGap).
#include "renderer/metal/game_renderer.h"
#include "renderer/metal/samplers.h"

namespace {
// how a game's scenery is carried on: how many DS rows past each screen's edge (then back again: fewer where something that
// must not show twice is near the edge), and where the top one gives way to the bottom one, as shares of the way down
struct Carry { uint32_t scene; float top, bottom, from, to; };
constexpr Carry kCarry[] = {
    {0x176, 96, 0.5f, 0.75f, 1.0f},   // curling: the arrows start 2 rows down the touch screen, and its banks slant
    {0, 96, 96, 0.0f, 1.0f},
};
const Carry &carry_of(uint32_t scene) {
    for (const Carry &c : kCarry) if (c.scene == scene) return c;
    return kCarry[std::size(kCarry) - 1];
}
}  // namespace

@implementation GameRenderer (MgGap)

- (GameRenderer *)gapRenderer:(int)part {
    GameRenderer *v = [self own2DView];
    if (v) v->_gap_part = part, v->_gap_scr = -1, v->_split_index = (_turn_of ? 0 : 4) + part;   // (its figures its own, by it: find_figures; no split screen here)
    return v;
}
- (const HiresPresent *)gapPicture:(uint32_t)field {
    uint32_t addr = 0;
    if (!ok(game_call_mg_gap_view(&g_game, field, &addr), "game_mg_gap_view") || !addr) return nullptr;
    return reinterpret_cast<const HiresPresent *>(game_memory(&g_game) + addr);
}

// After the frame's picture (upload): the gap's, when the game has one and the 2D is new (a held refresh keeps it too)
- (void)uploadMgGap {
    if ((_split_index != 0 && !_turn_of) || g_trapped) return;
    if (_turn && !minigame_scene(_hp)) _turn = nil;   // (out of the minigames: its pictures let go)
    if (!_have_hp || !_hp.mg_gap) { _gap_up = false; return; }
    if (_gap_up && _gap_frame == _hp2d.frame) return;
    // (both turns a step: what moves there is drawn with the touch screen's -- the top one's not made)
    const bool top_turn = _gap_view && !_gap_own && _gap_scene == _hp.scene && _hp.alt_screen == 0 && (_turn_of || [self turnFresh]);
    _gap_up = false;
    if (!_gap_view && !(_gap_view = [self gapRenderer:1])) return;
    const HiresPresent *hp = nullptr;
    if (!top_turn) {
        if (!(hp = [self gapPicture:0])) return;
        _gap_own = hp->mg_gap != 2;
        _gap_view->_gap_scr = hp->mg_gap == 3 ? 0 : 1;   // (the screen its picture is)
        _gap_view->_keyed2d = !_gap_own;   // (its own backdrop shows only under its own field)
        [_gap_view takeOwn2D:hp];
        [self gapPicture:2];   // (its sprites were still the DS's: its 3D figures are looked up in them)
    }
    _gap_frame = _hp2d.frame;
    _gap_up = true;
    if (_gap_own) return;
    if (!_gap_field && !(_gap_field = [self gapRenderer:2])) return;
    if (!(hp = [self gapPicture:1])) return;
    if ((hp->mg_gap & 0xFF) == 5) _gap_board = 2, _gap_city = (int)(hp->mg_gap >> 8);
    else if (_gap_board != 2 || hp->alt_screen != 1 || _gap_scene != _hp.scene) _gap_board = hp->mg_gap == 4;   // (the city's: from its top screen's turns)
    // (the scenery seldom changes: built again only then)
    const int only = hp->alt_screen < 2 ? (int)hp->alt_screen : -1;   // (the 3D games: this turn's screen, the other's kept)
    constexpr size_t kBytes = DS_PX * 4;
    const uint8_t *px[2] = {reinterpret_cast<const uint8_t *>(guest_pixels(hp->top)), reinterpret_cast<const uint8_t *>(guest_pixels(hp->bottom))};
    if (_gap_was.size() != 2 * kBytes || _gap_scene != _hp.scene || _gap_field->_ui_gen_seen != g_ui_gen || _gap_field->_pack_gen_seen != g_pack_gen) {
        _gap_was.assign(2 * kBytes, 1);
        _gap_scene = _hp.scene;
        _gap_have = 0;
    }
    bool same = true;
    for (int i = 0; i < 2; ++i) {
        if (only == 1 - i || ((_gap_have >> i & 1) && !std::memcmp(_gap_was.data() + i * kBytes, px[i], kBytes))) continue;
        same = false;
        std::memcpy(_gap_was.data() + i * kBytes, px[i], kBytes);
    }
    if (same) return;
    _gap_have = only < 0 ? 3 : _gap_have | 1 << only;
    _gap_field->_gap_scr = only;
    _gap_field->_keyed2d = false;
    [_gap_field takeOwn2D:hp];
    _gap_new = true;
}

// Before the window's pass (compose2D): its 2D composed at the size it is drawn
- (void)gapPrep:(id<MTLCommandBuffer>)cb placement:(const Placement &)p {
    if (!_gap_up || p.gap <= 0) return;
    const float w = std::round(p.bottom.w), h = 2 * std::round(p.bottom.h);
    auto compose = [&](GameRenderer *v) {
        [v flushPuts:cb];
        [v prescale:cb];
        [v compose2D:cb width:w height:h];
    };
    compose(_gap_view);
    if (_gap_own || !_gap_field || !_gap_pipe) return;
    if (GameRenderer *of = _turn_of; of && of->_gap_tex && of->_gap_tex != _gap_tex) _gap_tex = of->_gap_tex, _gap_new = true;   // (one picture, a half each)
    if (!_gap_tex || _gap_tex.width != (NSUInteger)w || _gap_tex.height != (NSUInteger)h) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:_out_format width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
        d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        d.storageMode = MTLStorageModePrivate;
        _gap_tex = [_device newTextureWithDescriptor:d];
        _gap_was.clear();   // (all of it again, the next time)
        _gap_new = true;
    }
    if (!_gap_new) return;
    _gap_new = false;
    compose(_gap_field);
    MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
    pd.colorAttachments[0].texture = _gap_tex;
    pd.colorAttachments[0].loadAction = _gap_field->_gap_scr < 0 ? MTLLoadActionClear : MTLLoadActionLoad;
    pd.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:pd];
    e.label = @"minigame gap: the scenery";
    [e setRenderPipelineState:_pipe];
    static const float white[4] = {1, 1, 1, 1};
    const Placement q = [_gap_field placement:w height:h];
    for (int i = 0; i < 2; ++i)
        if (_gap_field->_gap_scr < 0 || _gap_field->_gap_scr == i)
        [_gap_field quad:e box:i ? q.bottom : q.top tex:_gap_field->_screen[i] color:white width:w height:h mode:1 screen:i];
    [e endEncoding];
}

// The 3D games' 3D there: this turn's, drawn on past its screen's edge -- in the window's rows y0 to y1
- (void)gap3D:(id<MTLRenderCommandEncoder>)enc y0:(float)y0 y1:(float)y1 placement:(const Placement &)p width:(float)W height:(float)H {
    if (!_t3_out || _hp.three_d > 1) return;
    const int top = std::clamp((int)std::lround(y0), 0, (int)H), bottom = std::clamp((int)std::lround(y1), top, (int)H);
    if (bottom <= top) return;
    [enc setRenderPipelineState:_blend];
    [enc setScissorRect:MTLScissorRect{0, (NSUInteger)top, (NSUInteger)W, (NSUInteger)(bottom - top)}];
    const Box b = [self gap3DBox:_hp.three_d == 0 ? p.top : p.bottom];
    const QuadParams q{.rect = {b.x, b.y, b.w, b.h}, .color = {1, 1, 1, 1}, .viewport = {W, H}, .textured = 4, .tiles = 65536};   // (blended as the screen's)
    [enc setVertexBytes:&q length:sizeof q atIndex:0];
    [enc setFragmentBytes:&q length:sizeof q atIndex:0];
    [enc setFragmentTexture:_t3_out atIndex:0];
    sm64ds_bind_samplers(_device, enc);
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    [enc setScissorRect:MTLScissorRect{0, 0, (NSUInteger)W, (NSUInteger)H}];
}

// ... and on the other screen, over it: Snowball Slalom's ball, big enough to be on both and the space at once
- (void)gap3DAcross:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p width:(float)W height:(float)H {
    if (_gap3d <= p.gap || p.gap <= 0 || !_gap_up || _hp.three_d > 1 || (_hp.mg >> 11 & 1)) return;
    if (const uint32_t *o = _hp.mg_gap_open; o[0] != 256u << 16 || o[1] != 256u << 16) return;   // (the window wipe)
    const Box &b = _hp.three_d == 0 ? p.bottom : p.top;
    [self gap3D:enc y0:b.y y1:b.y + b.h placement:p width:W height:H];
    [enc setRenderPipelineState:_pipe];
}

// The 3D games' two turns together. Each shows its own screen and keeps the other's from the turn before; where one thing runs
// over both (the sky as it scrolls) that is a tick behind, out of line at the space's edges. So both are shown as a pair, the
// top one's turn then the touch screen's (the game draws the second at the first's scroll: sm64ds_pair_of): made on the touch
// screen's, and shown again on the turn after it
- (void)keepPair:(id<MTLCommandBuffer>)cb {
    if (_gap3d <= 0 || !_gap_up || !_alt_ok[0] || _hp.frame - _alt_at[0] > 5 || _win_w < 1 || _win_h < 1) return;
    [self pairPass:cb top:self bottom:self];
}
- (void)pairPass:(id<MTLCommandBuffer>)cb top:(GameRenderer *)top bottom:(GameRenderer *)bottom {
    const float W = _win_w, H = _win_h;
    const Placement p = [self placement:W height:H];
    if (p.gap <= 0 || p.has_inset || !p.top.on || !p.bottom.on) return;
    if (!_pair_tex || _pair_tex.width != (NSUInteger)W || _pair_tex.height != (NSUInteger)H) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:_out_format width:(NSUInteger)W height:(NSUInteger)H mipmapped:NO];
        d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        d.storageMode = MTLStorageModePrivate;
        _pair_tex = [_device newTextureWithDescriptor:d];
    }
    MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
    pd.colorAttachments[0].texture = _pair_tex;
    pd.colorAttachments[0].loadAction = MTLLoadActionClear;
    pd.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
    pd.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pd];
    enc.label = @"minigame gap: the two turns";
    [enc setRenderPipelineState:_pipe];
    [bottom drawMgGap:enc placement:p width:W height:H];
    top->_alt_used[0] = false;
    [top drawScreen:enc index:0 box:p.top width:W height:H];
    const bool whole = top != bottom || _alt_used[0];   // (the top one's own turn, not the DS's capture of it)
    [bottom drawScreen:enc index:1 box:p.bottom width:W height:H];
    [enc endEncoding];
    _pair_at = whole ? _hp.frame : _hp.frame - 100;
}

// Both of one moment, every step (takeTurn): the other screen's turn, drawn by its own renderer, and this one's together. (The
// pair above is for the frames without: the first, and as a menu shuts)
- (bool)turnFresh {
    return _turn && _turn->_have_hp && _turn->_hp.frame + 1 == _hp.frame && _turn->_hp.scene == _hp.scene && _turn->_hp.alt_screen + _hp.alt_screen == 1;
}
- (int)turnScreen {
    if (_hp.alt_screen > 1 || _gap3d <= 0 || !_gap_up) return -1;
    if (_turn_of) return (int)_hp.alt_screen;
    return [self turnFresh] && _turn->_gap_up && _turn->_gap3d == _gap3d ? (int)_hp.alt_screen : -1;
}
- (void)startTurns {
    __weak GameRenderer *me = self;
    g_before_step = [me] { [me takeTurn]; };
}
- (void)takeTurn {
    if (!g_set.mg_gap || !_hires || g_trapped || g_opt.split > 0 || g_coop_n > 1 || local_players() > 1) return;
    if (_draw_w <= 0) _draw_w = g_opt.width, _draw_h = g_opt.height;   // (before the first picture)
    if (minigame_scene(_hp)) [self renderWait];   // (as before an upload: this writes what the last picture's hand-off reads)
    uint32_t addr = 0;
    if (!ok(game_call_mg_turn(&g_game, &addr), "game_mg_turn") || !addr) return;
    if (!_turn) {
        _turn = [[GameRenderer alloc] initWithDevice:_device format:_out_format];
        if (!_turn) return;
        _turn->_split_index = 7;
        _turn->_turn_of = self;
        _turn.layout = _layout;
    }
    GameRenderer *v = _turn;
    v->_draw_w = _draw_w; v->_draw_h = _draw_h;
    if (v->_pack_gen_seen != g_pack_gen) { v->_pack_gen_seen = g_pack_gen; [v dropPackCaches]; }   // (as uploadViews)
    if (v->_ui_gen_seen != g_ui_gen) { v->_ui_gen_seen = g_ui_gen; [v loadUiPack]; }
    v->_hp_addr = addr;
    [v upload];
    v->_hp_addr = 0;
}
- (void)keepTurns:(id<MTLCommandBuffer>)cb {
    GameRenderer *v = _turn;
    if (_win_w < 1 || _win_h < 1) return;
    const float W = _win_w, H = _win_h;
    [v flushPuts:cb];
    [v prescale:cb];
    [v compose2D:cb width:W height:H];
    const Box b = [v threeDBox:W height:H];
    [v render3D:cb width:(int)b.w height:(int)b.h];
    const int o = (int)v->_hp.alt_screen;
    _alt_pic[o] = v->_alt_pic[o]; _alt_ok[o] = v->_alt_ok[o]; _alt_at[o] = _hp.frame;   // (kept for this one's own turns)
    GameRenderer *top = o == 0 ? v : self, *bottom = o == 0 ? self : v;
    if (_gap3d <= 0 || v->_gap3d != _gap3d || !_gap_up || !v->_gap_up) return;
    bottom->_gap_have |= top->_gap_have;
    if (top->_gap_board == 2) bottom->_gap_board = 2, bottom->_gap_city = top->_gap_city;
    [self pairPass:cb top:top bottom:bottom];
    _alt_box[o] = v->_alt_box[o]; _alt_wh[o][0] = W; _alt_wh[o][1] = H;
}
- (bool)drawPair:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p width:(float)W height:(float)H {
    if (!_have_hp || (_hp.alt_screen != 0 && !([self turnFresh] && _pair_at == _hp.frame)) || _alt_run < 2 || _gap3d <= 0 || p.gap <= 0 || !_gap_up || !_pair_tex || !_hires) return false;
    if (_hp.frame - _pair_at > 5 || _pair_tex.width != (NSUInteger)W || _pair_tex.height != (NSUInteger)H) return false;
    static const float white[4] = {1, 1, 1, 1};
    _alt_box[0] = p.top;   // (where this turn's own is, for the next: drawScreen)
    _alt_wh[0][0] = W; _alt_wh[0][1] = H;
    [self drawPairPart:enc y0:p.top.y y1:p.bottom.y + p.bottom.h x0:p.bottom.x x1:p.bottom.x + p.bottom.w color:white width:W height:H];
    _alt_used[0] = _alt_used[1] = true;
    return true;
}
- (void)drawPairPart:(id<MTLRenderCommandEncoder>)enc y0:(float)y0 y1:(float)y1 x0:(float)x0 x1:(float)x1 color:(const float *)c width:(float)W height:(float)H {
    const int l = std::clamp((int)std::floor(x0), 0, (int)W), r = std::clamp((int)std::ceil(x1), l, (int)W);
    const int t = std::clamp((int)std::floor(y0), 0, (int)H), b = std::clamp((int)std::ceil(y1), t, (int)H);
    if (r <= l || b <= t) return;
    [enc setScissorRect:MTLScissorRect{(NSUInteger)l, (NSUInteger)t, (NSUInteger)(r - l), (NSUInteger)(b - t)}];
    [self quad:enc box:Box{0, 0, W, H, true} tex:_pair_tex color:c width:W height:H mode:4];
    [enc setScissorRect:MTLScissorRect{0, 0, (NSUInteger)W, (NSUInteger)H}];
}

// One colour over it, but for what is open: from DS column to DS column at its top and at its bottom
- (void)gapCover:(id<MTLRenderCommandEncoder>)enc box:(Box)b color:(const float *)c open:(const float *)o width:(float)W height:(float)H {
    if (!_gap_pipe) return;
    const QuadParams q{.rect = {b.x, b.y, b.w, b.h}, .color = {c[0], c[1], c[2], c[3]}, .viewport = {W, H}, .edge = {0, 0, 3, 0},
                       .wipe = {o[0], o[1], o[2], o[3]}};
    [enc setRenderPipelineState:_gap_pipe];
    [enc setVertexBytes:&q length:sizeof q atIndex:0];
    [enc setFragmentBytes:&q length:sizeof q atIndex:0];
    [enc setFragmentTexture:_gap_tex ? _gap_tex : _no_map atIndex:0];
    sm64ds_bind_samplers(_device, enc);
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
}

// Between the two screens (drawn before them: they cover its edges)
- (void)drawMgGap:(id<MTLRenderCommandEncoder>)enc placement:(const Placement &)p width:(float)W height:(float)H {
    if (!_gap_up || p.gap <= 0) return;
    static const float white[4] = {1, 1, 1, 1};
    const float s = p.bottom.h / DS_H, y0 = p.bottom.y - p.gap * s;   // (straight under the top screen, at its scale)
    if (_hp.mg >> 11 & 1) {   // (the pause's page: black, as it is on both screens)
        static const float black[4] = {0, 0, 0, 1}, shut[4] = {};
        [self gapCover:enc box:Box{p.bottom.x, y0, p.bottom.w, p.gap * s, true} color:black open:shut width:W height:H];
        [enc setRenderPipelineState:_pipe];
        return;
    }
    if (!_gap_own && _gap_tex && _gap_pipe) {
        const Carry &c = carry_of(minigame_scene(_hp));
        const uint32_t seen = _gap_have & 3;   // (a 3D game's first pictures: one screen's scenery so far, and that alone)
        const float from = seen == 1 ? 2 : seen == 2 ? -2 : c.from, to = seen == 1 ? 3 : seen == 2 ? -1 : c.to;
        const QuadParams q{.rect = {p.bottom.x, y0, p.bottom.w, p.gap * s}, .viewport = {W, H},
                           .world = {p.gap, std::min(c.top, p.gap), std::min(c.bottom, p.gap), 192.0f / (float)_gap_tex.height},
                           .edge = {from, to, seen == 3 ? (float)_gap_board : 0.0f, (float)_gap_city}};
        [enc setRenderPipelineState:_gap_pipe];
        [enc setVertexBytes:&q length:sizeof q atIndex:0];
        [enc setFragmentBytes:&q length:sizeof q atIndex:0];
        [enc setFragmentTexture:_gap_tex atIndex:0];
        sm64ds_bind_samplers(_device, enc);
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    }
    if (_gap3d > 0 && !_gap_own) [self gap3D:enc y0:y0 y1:p.bottom.y placement:p width:W height:H];
    const int top = std::clamp((int)std::floor(y0) - 1, 0, (int)H), bottom = std::clamp((int)std::ceil(p.bottom.y) + 1, top, (int)H);
    if (bottom > top) {
        [enc setRenderPipelineState:_gap_own ? _blend : _blend_pm];   // (over the scenery: what only adds light too, the shells' reflections)
        [enc setScissorRect:MTLScissorRect{0, (NSUInteger)top, (NSUInteger)W, (NSUInteger)(bottom - top)}];
        const int scr = _gap_view->_gap_scr;
        _gap_view->_map_key_screen = _gap_own ? -1 : scr;   // (see-through where only its backdrop shows; no soft frame)
        _gap_view->_map_key_hard = !_gap_own;
        [_gap_view quad:enc box:Box{p.bottom.x, y0, p.bottom.w, p.bottom.h, true} tex:_gap_view->_screen[scr] color:white width:W height:H mode:1 screen:scr];
        if (scr == 0) {   // (the playroom: its painting ends in a dark edge, a line across the room -- its last rows drawn a little longer, past it)
            const float from = 12, k = from / (from - 1.6f), a = p.bottom.y - from * s;   // (DS rows)
            const int last = std::clamp((int)std::floor(a), top, bottom);
            [enc setScissorRect:MTLScissorRect{0, (NSUInteger)last, (NSUInteger)W, (NSUInteger)(bottom - last)}];
            [_gap_view quad:enc box:Box{p.bottom.x, a - (a - y0) * k, p.bottom.w, p.bottom.h * k, true} tex:_gap_view->_screen[scr] color:white width:W height:H mode:1 screen:scr];
        }
        _gap_view->_map_key_screen = -1;
        _gap_view->_map_key_hard = false;
        [enc setScissorRect:MTLScissorRect{0, 0, (NSUInteger)W, (NSUInteger)H}];
    }
    if (_gap3d > 0 && _gap_own) [self gap3D:enc y0:y0 y1:p.bottom.y placement:p width:W height:H];   // (Trampoline Terror's: over its sky, in that picture)
    if (const uint32_t *o = _hp.mg_gap_open; o[0] != 256u << 16 || o[1] != 256u << 16) {   // (the window wipe opening or shutting)
        const auto part = [&](int bit) { return (float)((_hp.wipe_back >> bit) & 31) / 31; };
        const float back[4] = {part(0), part(5), part(10), 1};
        const float open[4] = {(float)(o[0] & 0xFFFF), (float)(o[0] >> 16), (float)(o[1] & 0xFFFF), (float)(o[1] >> 16)};
        [self gapCover:enc box:Box{p.bottom.x, y0, p.bottom.w, p.gap * s, true} color:back open:open width:W height:H];
    }
    [enc setRenderPipelineState:_pipe];
}

@end
