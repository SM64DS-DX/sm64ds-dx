// The Mac renderer's uploads: the game's frame taken (upload, uploadHires: the 2D, the textures, the in-between, lead,
// weld, then the scene build), the 2D tile packs, the HUD, texture writes and their flush, Smooth 2D's prescale,
// samplers: GameRenderer (Upload).
#include <cassert>
#include <condition_variable>
#include <sys/mman.h>
#include <mach/mach.h>
#include "renderer/metal/game_renderer.h"
#include "renderer/metal/frame_upload.h"

// the 2D tile build's texture writes, to the renderer's put: (in order, with the next frame)
struct MacTilePut : scene::TilePut {
    __unsafe_unretained GameRenderer *r = nil;
    void put(scene::TileTex t, int k, int s, scene::Rect rc, const void *bytes, size_t bpr) override {
        [r putTile:t layer:k screen:s rect:rc bytes:bytes bytesPerRow:bpr];
    }
};

// The 2D tile pack's atlases, stacked into one texture.
// The 2D tile pack as the first picture loaded it (its two atlases decoded -- 11 pictures 2048 square -- and its cells
// placed), for the others: a second picture's renderer (split screen: the VS character page) had decoded it all again,
// most of a second, the music stalling (the hitch, mode page to character page). Shared while the packs are
// unchanged (g_ui_gen): the atlases copied on the GPU, the cell tables as they are
static id<MTLTexture> g_uis_patlas, g_uis_atlas, g_uis_atlas8;   // (atlas8 never written after: shared as it is)
static uint32_t g_uis_text_x0, g_uis_text_y0, g_uis_sprite[3][16];
static bool g_uis_text_ok;
static std::unordered_map<uint64_t, uint32_t> g_uis_scoped, g_uis_places;
static uint64_t g_uis_place_scenes;
static int g_uis_gen = -1;
static id<MTLTexture> ui_copy_texture(id<MTLDevice> dev, id<MTLCommandQueue> q, id<MTLTexture> src) {
    if (!src || !q) return nil;
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:src.pixelFormat width:src.width height:src.height mipmapped:NO];
    id<MTLTexture> t = [dev newTextureWithDescriptor:d];
    id<MTLCommandBuffer> cb = [q commandBuffer];
    id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
    [bl copyFromTexture:src toTexture:t];
    [bl endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    return t;
}

// Split screen, player 1's build beside the other parts' game passes (upload, uploadBeside): its head -- the globals
// the passes and the other parts' setup read, its 2D, which reads the DS's hardware memory the passes write (OAM, the
// palettes) -- done before the passes start; the rest of its build (its 3D, from its own copies of the game's arrays)
// goes on beside them. uploadHires tells the game's thread here (reached) and its 2D's job when it is done (tiles_end).
// hold: the head found the rest unsafe beside the passes -- the game's thread waits for the whole build, as before
struct HeadGate {
    std::mutex m;
    std::condition_variable cv;
    bool head = false, hold = false;
    int tiles = 0;
    void tiles_start() { std::lock_guard<std::mutex> l(m); ++tiles; }
    void tiles_end() { { std::lock_guard<std::mutex> l(m); --tiles; } cv.notify_all(); }
    void reached(bool h) { { std::lock_guard<std::mutex> l(m); if (!head) { head = true; hold = h; } } cv.notify_all(); }
    bool wait() { std::unique_lock<std::mutex> l(m); cv.wait(l, [&] { return head && (hold || tiles == 0); }); return hold; }
};
// ... its 2D beside the passes too (~4 ms of the 4P frame had waited for it): what it reads of the DS's 2D
// hardware -- I/O registers, palettes, VRAM, OAM, which the passes write (a co-op part's HUD, its Yoshi palette) --
// copied here first, at the same addresses in a region of their own (scene::TilesIn::hw); what it reads of the game's
// own arrays is player 1's 2D buffers, which no pass writes in play (VS's passes keep player 1's 2D, disp3dcnt bit 22;
// co-op's parts compose their own, bit 23: rt/present.cpp). Not in a minigame (its figures read the game live) or
// out of play (a pass may compose into player 1's buffers): there the passes wait for its 2D, as before.
// SM64DS_LEAD_2D_GATE: always as before (comparisons)
struct Hw2DCopy {
    // (every window a VRAM bank's bytes may live in -- ntr/vram.cpp: the engines' BG and OBJ windows, LCDC -- so the
    //  extended palettes too; registers of both engines; standard palettes; OAM)
    static constexpr uint32_t kSpans[][2] = {{0x04000000, 0x04002000}, {0x05000000, 0x05000800}, {0x06000000, 0x06080000},
                                             {0x06200000, 0x06220000}, {0x06400000, 0x06440000}, {0x06600000, 0x06620000},
                                             {0x06800000, 0x068A4000}, {0x07000000, 0x07001000}};
    static constexpr size_t kEnd = 0x07001000;   // (OAM with the port's sprites past 128: ntr::OAM_SIZE)
    uint8_t *base = nullptr;   // (kEnd bytes reserved, only the spans' pages ever written: ~1.7 MB resident)
    const uint8_t *take(const uint8_t *mem, uint64_t mem_size) {
        if (mem_size < kEnd) return nullptr;
        if (!base) {
            void *p = mmap(nullptr, kEnd, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
            if (p == MAP_FAILED) return nullptr;
            base = static_cast<uint8_t *>(p);
        }
        for (const auto &sp : kSpans) std::memcpy(base + sp[0], mem + sp[0], sp[1] - sp[0]);
        return base;
    }
};
static Hw2DCopy g_hw2d;   // (player 1's alone: one upload at a time, its job joined before the next)

// ... and the void measures of that upload's pictures (captureHandoff's measureVoid), held until player 1's build is
// back, then handed on in the order they were asked for -- player 1's, then the other parts' (each to its own camera's
// g_view_void_l/r[k]: the order no longer matters)
static bool g_void_defer;
static std::vector<GameRenderer *> g_void_queue;

@implementation GameRenderer (Upload)

// The hand-off's draws' game data, taken now -- the build's end, the game between its steps -- with the game's own exports
// (getters; each block copied). (render3D and encode then never run the game's code: they may run beside its next step)
- (void)captureHandoff {
    const uint8_t *mem = game_memory(&g_game);
    uint32_t a = 0;
    _hg.ammo = ::ok(game_call_battle_ammo(&g_game, &a), "game_battle_ammo") && a;
    if (_hg.ammo) std::memcpy(_hg.ammo_d, mem + a, sizeof _hg.ammo_d);
    a = 0; _hg.portal = ::ok(game_call_battle_portal(&g_game, &a), "game_battle_portal") && a;
    if (_hg.portal) std::memcpy(_hg.portal_d, mem + a, sizeof _hg.portal_d);
    a = 0; _hg.super_ = ::ok(game_call_vs_super(&g_game, &a), "game_vs_super") && a;
    if (_hg.super_) std::memcpy(_hg.super_d, mem + a, sizeof _hg.super_d);
    a = 0; _hg.water = ::ok(game_call_water_shadows(&g_game, &a), "game_water_shadows") && a;
    if (_hg.water) std::memcpy(_hg.water_d, mem + a, sizeof _hg.water_d);
    a = 0; _hg.figs = ::ok(game_call_coop_figs(&g_game, &a), "game_coop_figs") && a;
    if (_hg.figs) std::memcpy(_hg.figs_d, mem + a, sizeof _hg.figs_d);
    _hg.battle0_v = 0; _hg.battle0 = ::ok(game_call_battle(&g_game, 0, &_hg.battle0_v), "game_battle");
    _hg.battle_view_v = _hg.battle_me = _hg.battle_me_weapon = 0;
    _hg.battle_view = ::ok(game_call_battle_view(&g_game, &_hg.battle_view_v), "game_battle_view") && (_hg.battle_view_v >> 31) &&
                      ::ok(game_call_battle(&g_game, _hg.battle_view_v & 3, &_hg.battle_me), "game_battle") &&
                      ::ok(game_call_battle_weapon(&g_game, _hg.battle_view_v & 3, &_hg.battle_me_weapon), "game_battle_weapon");
    _hg.figpal_v = 0; _hg.figpal = ::ok(game_call_vs_fig_pal(&g_game, &_hg.figpal_v), "game_vs_fig_pal");
    {   // the effects still playing (two seconds at most), for drawBursts
        _hg.bursts.clear();
        const uint32_t now = _hp.frame;
        g_fx_bursts.erase(std::remove_if(g_fx_bursts.begin(), g_fx_bursts.end(), [&](const FxBurst &b) { return now > b.frame + 60 || b.frame > now + 600; }), g_fx_bursts.end());
        _hg.waves.clear();
        for (const FxBurst &b : g_fx_bursts) {
            if (b.kind == 7 || b.kind == 10) { _hg.waves.insert(_hg.waves.end(), {b.x / 8, b.y / 8, b.z / 8, (float)b.frame}); continue; }   // (wave_kernel's: a ground pound's, a cannon landing's)
            const float size = b.kind == 2 ? 1.25f : b.kind == 3 ? 1.6f : b.kind == 5 ? 1.25f : b.kind == 9 ? 1.5f : 1.0f;
            _hg.bursts.insert(_hg.bursts.end(), {b.x / 8, b.y / 8, b.z / 8, (float)std::fmod(b.frame / DS_HZ, 3600.0),
                                                 (float)b.kind, size, (float)((b.frame * 2654435761u ^ (uint32_t)(b.x * 7 + b.z * 13)) & 0xFFFF), (float)b.dir});
        }
    }
    if (g_void_defer) { g_void_queue.push_back(self); return; }   // (handed on once player 1's build is back: uploadBeside)
    [self measureVoid];
    _void_done = true;
}

// The game's view shape (game_view) for a picture of this aspect, as upload decides it for player 1's (g_view_tall):
// split screen's other parts send theirs before their own pass (uploadViews) -- one value for all had drawn a part
// whose shape differed from player 1's (a cannon's scope a 16:9 picture in a tall half) squeezed, or cut short
- (uint32_t)viewTallFor:(float)a {
    if (!_tall_ok || a <= 0.2f) return 0;
    if (a < (float)DS_W / DS_H - 0.02f) return (uint32_t)std::lround((float)DS_W / DS_H / a * 4096.0f);
    if (_wide_ok && g_opt.split > 0 && a < 16.0f / 9.0f - 0.02f) return (uint32_t)std::lround(16.0f / 9.0f / a * 4096.0f) | (1u << 30);
    if (_wide_ok && g_opt.split == 2 && split2_rows() && a > 16.0f / 9.0f + 0.02f) return (uint32_t)std::lround(std::sqrt(a / (16.0f / 9.0f)) * 4096.0f) | (1u << 31);   // (_ultra)
    if (_wide_ok && g_set.widescreen == 2 && a > 16.0f / 9.0f + 0.02f) return (uint32_t)std::lround(a / (16.0f / 9.0f) * 4096.0f) | (1u << 31) | (1u << 26);   // (_hplus)
    return 0;
}
// ... and the part's shape in play for the game's 16:9 HUD margins (game_view's bits 27-29: sent, the 16:9 setting, a
// part narrower than 16:9 -- as viewTallFor's view in play, but by the shape alone: the first picture in play after a
// load, or the first after the parts changed, had been drawn by the last picture's shape, the lives rows out past a
// tall half's edges -- a test run's 150 frames)
- (uint32_t)viewPartFor:(float)a {
    const bool single = touchless() || _layout == SINGLE || _layout == MAP;
    const bool narrow = single && a > 0.2f && (a < (float)DS_W / DS_H - 0.02f || (g_opt.split > 0 && a < 16.0f / 9.0f - 0.02f));
    return 1u << 29 | (g_set.widescreen ? 1u << 28 : 0u) | (narrow ? 1u << 27 : 0u);
}

// Co-op's parts just changed (coop_parts_step, on the game's thread before its next frame): player 1's view shape for
// its new part, as the next upload would find it (g_view_tall: the next frame's game_view, and game_cam's 16:9 flag) --
// waiting for that upload, the game's next frame (a test run's next 150) had been drawn for the old shape
- (void)coopPartsChanged {
    if (_split_index != 0 || _draw_w <= 0 || _draw_h <= 0) return;
    float a = (float)_draw_w / _draw_h;
    if (g_opt.split > 0) {
        int r[4][4];
        split_draw_rects(g_opt.split, split_width(_draw_w, _draw_h), _draw_h, r);   // (the moving line's: the whole window)
        a = r[0][3] > 0 ? (float)r[0][2] / r[0][3] : 0.0f;
    }
    g_view_tall = [self viewTallFor:a];
    g_view_part = [self viewPartFor:a];
    if (g_hud_win_w <= 0) { g_hud_win_w = split_width(_draw_w, _draw_h); g_hud_win_h = _draw_h; }   // (the HUD's sides, before a split HUD was ever drawn)
}

- (void)upload {
    [self renderWait];   // (the last picture's hand-off done before this one's build writes what it reads)
    // (co-op's team message: its own picture after every part's build is back -- coop_msg.mm)
    if (_hires && [self uploadBeside]) { [self uploadMgGap]; [self uploadCoopMsg]; [self uploadCoopHud]; return; }
    if (_hires) { [self uploadHires]; if (!_handoff_after) [self captureHandoff]; [self uploadViews]; [self uploadMgGap]; [self uploadCoopMsg]; [self uploadCoopHud]; return; }
    _have_hp = false;
    g_aspect[0] = g_aspect[1] = (float)DS_W / DS_H;
    _t2d.ready[0] = _t2d.ready[1] = false;
    _tiles_skip[0] = _tiles_skip[1] = false;
    const Present *p = game_present();
    if (!p) return;
    _pic_seen = true;
    if (p->three_d < 2) _main_is_top = p->three_d == 0;
    const MTLRegion r = MTLRegionMake2D(0, 0, DS_W, DS_H);
    [_screen[0] replaceRegion:r mipmapLevel:0 withBytes:guest_pixels(p->top) bytesPerRow:DS_W * 4];
    [_screen[1] replaceRegion:r mipmapLevel:0 withBytes:guest_pixels(p->bottom) bytesPerRow:DS_W * 4];
    ++_pre_gen;   // (Smooth's 4x images: made again)
}

// Split screen: player 1's picture's 3D built beside the other parts' game passes (uploadViews). Its whole build had
// come first, alone on the game's thread, before the passes and the other parts' builds. Now what its build needs of the
// game is taken first, on this thread, as the other parts' kept pictures have it (its arrays copied, the near fade); its
// build starts on another core, and this thread waits for its head (HeadGate: the globals, its screens and 2D); its 3D
// goes on beside the passes. Its hand-off's game data is taken before the passes, as before, and every picture's void
// measure is handed on after, in the order it always was. The same game calls, in the same order.
// SM64DS_LEAD_SERIAL: as before (comparisons)
- (bool)uploadBeside {
    static const bool off = std::getenv("SM64DS_LEAD_SERIAL") != nullptr;
    if (off || _split_index != 0 || _hp_addr || _present_taken || g_void_defer || g_trapped) return false;
    if (local_players() < 2 || g_opt.split < 2) return false;   // (uploadViews' own: no other parts' pictures to build)
    // (its build reads decoded textures (ntr's) through its copies while the passes may let them go: kept 8 swaps, and
    //  every one it points at was bound in player 1's latest draw -- at most 3 passes' swaps come before the join. A
    //  DS-exact frozen refresh points at its step's, older: never in split screen (native_exact_set), held here anyway)
    if (native_exact_set()) return false;
    const double t0 = plat::now();
    uint32_t addr = 0;
    if (!ok(game_call_present_hires(&g_game, &addr), "game_present_hires")) {   // (uploadHires' own way out, then as ever)
        if (!_handoff_after) [self captureHandoff];
        [self uploadViews];
        return true;
    }
    _present_taken = true;   // (its answer in _hp_addr: uploadHires calls it no more)
    _hp_addr = addr;
    if (!addr || ![self viewsDue:reinterpret_cast<const HiresPresent *>(game_memory(&g_game) + addr)]) {   // (no passes: as ever)
        [self uploadHires];
        _hp_addr = 0;
        _present_taken = false;
        if (!_handoff_after) [self captureHandoff];
        [self uploadViews];
        return true;
    }
    std::unique_ptr<plat::Join> job;
    HeadGate gate;
    {
        const HiresPresent *h = reinterpret_cast<const HiresPresent *>(game_memory(&g_game) + addr);
        GuestSnap &g = _gsnap;   // (its arrays: the passes draw into the same ones)
        g.take(0, addr, sizeof(HiresPresent));
        g.take(1, h->tris, (size_t)h->tri_count * sizeof(HiresTri));
        g.take(2, h->cut, (size_t)h->cut_count * sizeof(HiresTri));
        g.take(3, h->texs, (size_t)h->tex_count * sizeof(HiresTex));
        g.take(4, h->text, h->text ? (size_t)h->text_count * sizeof(TextStrip) : 0);
        g.on = true;
        // (the near fade its build reads, taken here, as its build would have first called it -- before the passes)
        if (!ok(game_call_cam_hidden_alpha(&g_game, &_hide_alpha_v), "game_cam_hidden_alpha")) _hide_alpha_v = 0;
        _hide_ahead = true;
        _head_gate = &gate;
        static const bool gate2d = std::getenv("SM64DS_LEAD_2D_GATE") != nullptr;
        if (!gate2d && h->play && (h->mg & 7) < 2)   // (its 2D beside the passes: their hardware, copied first)
            _hw2d = g_hw2d.take(game_memory(&g_game), game_memory_size(&g_game));
        scene::grass_lead_begin();   // (the others' grass waits for player 1's: it writes the shared store)
        job = plat::tasks().start([self, gp = &gate] {
            @autoreleasepool { [self uploadHires]; scene::grass_lead_done(); gp->reached(false); [self countVoid]; }
        }, plat::Priority::interactive);
    }
    const double t1 = plat::now();
    if (gate.wait()) { job->wait(); job.reset(); }   // (held: the whole build first, as before)
    const double t2 = plat::now();
    g_void_defer = true;
    [self captureHandoff];   // (its game data, taken before the passes as ever; its void measure handed on below)
    [self uploadViews];
    const double t3 = plat::now();
    if (job) job->wait();
    const double t4 = plat::now();
    _head_gate = nullptr;
    _hw2d = nullptr;
    _gsnap.on = false;
    _hp_addr = 0;
    _present_taken = false;
    _hide_ahead = false;
    g_void_defer = false;
    for (GameRenderer *r : g_void_queue) { [r measureVoid]; r->_void_done = true; }
    g_void_queue.clear();
    if (static const bool tt = std::getenv("SM64DS_VIEW_TIME") != nullptr; tt) {   // (debugging: the step's parts, wall time)
        static double a, b, c, d, e; static int n;
        a += (t1 - t0) * 1e3; b += (t2 - t1) * 1e3; c += (t3 - t2) * 1e3; d += (t4 - t3) * 1e3; e += (plat::now() - t4) * 1e3;
        if (++n == 60) {
            std::fprintf(stderr, "lead beside: present+copies %.2f, head+2D %.2f, passes+builds %.2f, lead's wait %.2f, voids %.2f ms a frame\n", a / n, b / n, c / n, d / n, e / n);
            a = b = c = d = e = 0; n = 0;
        }
    }
    return true;
}

// The 2D's build on another core, waited for however uploadHires returns
// (SM64DS_CPU_TRACE: the 2D tiles' own build time and how long this join then waited for it, a line each)
struct TilesWait {
    std::unique_ptr<plat::Join> g;
    uint32_t f = 0;
    int part = 0;
    double build_ms = -1;
    ~TilesWait() {
        if (!g) return;
        const double t0 = plat::now();
        g->wait();
        if (scene::build_times()) { scene::keep_build_time(f, "2d-job", build_ms); scene::keep_build_time(f, "2d-wait", (plat::now() - t0) * 1e3); }
        if (static const bool ct = std::getenv("SM64DS_CPU_TRACE") != nullptr; ct)
            std::fprintf(stderr, "tiles %u: picture %d: build %.2f ms, join waited %.2f ms\n", f, part, build_ms, (plat::now() - t0) * 1e3);
    }
};

// The 2D screens, their tiles and the HUD, when this refresh has new ones
- (void)take2D:(const FrameUpload &)pic wait:(TilesWait &)tiles_wait timer:(scene::UpTimer &)up_timer {
    const HiresPresent *hp = pic.hp;
    if (!((hp->disp3dcnt >> 17) & 1)) _pending2d = true;
    const bool due = _pending2d && (pic.native_n < 4 || pic.native_sub >= 1);
    // (a screen left unbuilt as hidden that this picture's layout now shows, on a refresh whose 2D is held -- no new
    //  tiles due: built again now, from the picture they were last built from (_hp2d), as the 2D held since)
    bool reveal = false;
    if (_tiles_skip[0] || _tiles_skip[1]) {
        bool now_skip[2];
        [self hiddenScreens:now_skip];
        reveal = (_tiles_skip[0] && !now_skip[0]) || (_tiles_skip[1] && !now_skip[1]);
    }
    static const bool tiles_inline = std::getenv("SM64DS_TILES_INLINE") != nullptr;
    auto start_tiles = [&](bool hud, bool held) {   // the tiles (and the HUD) on another core, waited for before the picture is done
        [self hiddenScreens:_tiles_skip];   // (before the build goes to another core: the layout reads this renderer's state)
        _tiles_held = held;
        tiles_wait.f = hp->frame; tiles_wait.part = _split_index;
        if (tiles_inline) { const double t0 = plat::now(); [self uploadTiles]; tiles_wait.build_ms = (plat::now() - t0) * 1e3; if (hud) [self uploadHud]; return; }
        __weak GameRenderer *weak = self;
        // (uploadBeside: the game's thread waits for this job before the passes -- unless its hardware is a copy)
        HeadGate *gate = _hw2d ? nullptr : _head_gate;
        if (gate) gate->tiles_start();
        tiles_wait.g = plat::tasks().start([weak, hud, bm = &tiles_wait.build_ms, gate] {
            @autoreleasepool { GameRenderer *me = weak; if (me) { const double t0 = plat::now(); [me uploadTiles]; *bm = (plat::now() - t0) * 1e3; if (hud) [me uploadHud]; } }
            if (gate) gate->tiles_end();
        }, plat::Priority::interactive);
    };
    if (!due && reveal && _head_gate) {
        // (uploadBeside: these tiles are an earlier picture's, their text read where it lay, not this one's copies --
        //  built as before: the game's thread waits for the whole build, reading the game's memory as it stands)
        _gsnap.on = false;
        _head_gate->reached(true);
    }
    if (!due && reveal) {
        if (static const bool tr = std::getenv("SM64DS_LAYER_TRACE") != nullptr; tr)
            std::fprintf(stderr, "sm64ds: picture %d frame %u: hidden screen shown on a held 2D refresh: tiles of frame %u built\n", _split_index,
                         hp->frame, _hp2d.frame);
        start_tiles(false, true);
    }
    if (!due) return;
    _pending2d = false;
    const MTLRegion r = MTLRegionMake2D(0, 0, DS_W, DS_H);
    [self put:_screen[0] region:r bytes:guest_pixels(hp->top) bytesPerRow:DS_W * 4];
    [self put:_screen[1] region:r bytes:guest_pixels(hp->bottom) bytesPerRow:DS_W * 4];
    [self dumpBottom:pic];
    for (int i = 0; i < 2; ++i)
        if (_wide2d[i] || _wideplay[i]) {
            const WideMargins *wm = reinterpret_cast<const WideMargins *>(_gsnap.at((i ? hp->wide_bottom : hp->wide_top)));
            const int w = 2 * (_wm_m[i] = wm->side());
            [self put:_wm_px[i] region:MTLRegionMake2D(0, 0, w, DS_H) bytes:wm->px bytesPerRow:w * 4];
            [self put:_wm_pix[i] region:MTLRegionMake2D(0, 0, w, DS_H) bytes:wm->pix bytesPerRow:w * 4];
        }
    up_timer.mark("screens");
    // The 2D screens' tiles and the HUD on another core while this one goes on to the 3D (both only read the game's
    // memory, the game stepping only between pictures): the 2D was 2.4-4.6 ms of every other picture in Whomp's
    // Fortress, on top of the 3D's ~8. Waited for before the picture is done (tiles_wait). SM64DS_TILES_INLINE: here
    _hp2d = _hp;
    for (int i = 0; i < 2; ++i) _wide_in2d[i] = _wide2d[i] || _wideplay[i];
    start_tiles(true, false);
    up_timer.mark("tiles");
}

// High-res: the game's frame taken -- the 2D images with the 3D marked, and the 3D as batched triangles.
- (void)uploadHires {
    // SM64DS_CPU_TRACE: the whole build's CPU time (the triangles' own part is printed as "3D build")
    scene::UpTimer up_timer;
    TilesWait tiles_wait;   // (declared after up_timer, so it is done before up_timer's own report)
    uint32_t addr = _hp_addr;
    if (!addr && !_present_taken && (g_trapped || !ok(game_call_present_hires(&g_game, &addr), "game_present_hires"))) return;
    up_timer.mark("present");
    if (static const bool bt = std::getenv("SM64DS_BLD_TRACE") != nullptr; bt)   // debugging: the 2D blend registers as drawn
        std::fprintf(stderr, "bld %u: cnt %04x alpha %04x y %u master %08x clear %08x disp3d %08x\n", _hp.frame, _hp.bldcnt, _hp.bldalpha, _hp.bldy, _hp.master, _hp.clear_color, _hp.disp3dcnt);
    _fx_sub = 0;   // (the bursts' clock: on the DS frame, unless this refresh is drawn part-way, below)
    const HiresPresent *hp = reinterpret_cast<const HiresPresent *>(_gsnap.at(addr));
    _hp = *hp;
    _have_hp = _pic_seen = true;
    up_timer.f = hp->frame;
    FrameUpload pic{hp, _split_index == 0, minigame_scene(*hp)};
    const bool lead = pic.lead;
    if (lead) g_in_play = hp->play != 0;
    if (lead && !g_coop_parts_changed) {   // (co-op's parts changed: player 1's view shape now, coopPartsChanged)
        __weak GameRenderer *me = self;
        g_coop_parts_changed = [me] { [me coopPartsChanged]; };
    }
    if (hp->three_d < 2) _main_is_top = hp->three_d == 0;
    if (static const char *sw = std::getenv("SM64DS_SWAP_AT"); sw) {   // (test runs: "frame,frame,...": every picture's screens swap there)
        bool flip = false;
        for (const char *q = sw; q && *q; q = std::strchr(q, ',') ? std::strchr(q, ',') + 1 : nullptr)
            flip ^= (uint32_t)std::atoi(q) <= hp->frame;
        _swapped = (g_set.swap != 0) != flip;
    }
    // Native 60/120: the game composes a DS step's 2D on its first sub-step (disp3dcnt bit 17 clear) and
    // keeps it on the others; we upload it then -- at 120 on the next refresh, the heavy jobs one to a
    // refresh (sub-step 0 the game's 2D, 1 the upload, 2 the grass, 3 the DS step itself)
    pic.native_steps = (hp->disp3dcnt >> 20) & 1;
    pic.native_sub = (int)((hp->disp3dcnt >> 18) & 3);
    pic.native_n = pic.native_steps ? native_n_set() : 1;

    [self countTurns:hp];
    [self trackMapExtent:hp];
    [self shapeView:pic];
    [self take2D:pic wait:tiles_wait timer:up_timer];
    [self refreshPacks:pic];
    // (uploadBeside: the head is done -- the rest reads this renderer's own state and its copies of the game's arrays, and
    //  the decoded textures, which the passes leave be: the game's thread may go on to them once the 2D's job is done too)
    if (_head_gate) _head_gate->reached(false);
    [self takeTextures:pic];
    [self dumpPicture:pic];
    up_timer.mark("textures");
    [self takeTriangles:pic];
    up_timer.mark("in-between");   // (the in-between picture's matching and blend, the camera lead)
    [self checkTextureNumbers:pic];
    // (in play only, and only corners already under a DS pixel apart on the screen: in the menus the
    // models are small in the eye -- the file-select planks -- and corners of separate pieces within
    // the tolerance were pulled together, the planks torn into wedges)
    // (not in split screen as one game: it steps at the DS's rate, whose own frames' corners agree -- and the
    //  weld cost 2.3 ms a picture, four a step)
    if (hp->play && !hp->menu_input && local_players() <= 1 && scene::weld_corners(pic.t, pic.tri_count, hp->frame, _weld_out))
        pic.t = _weld_out.data();
    _weld.repair(hp, _fx_view, &pic.t, &pic.tri_count);   // (last: the triangles as they will be drawn)
    up_timer.mark("weld");   // (the corner weld and the T-junction repair)
    [self traceNearMisses:pic];
    [self keepCrackRing:pic];
    [self layPictures:pic];
    scene::BuildIn bin{hp, &_hp, _fx_view, _gsnap, _interp, up_timer, pic.t, pic.tri_count, pic.tx_b, pic.keys, pic.tsize, pic.material, _xscale, _yscale,
                       pic.native_steps, pic.native_sub, pic.native_n, pic.step_share, pic.exact_mixed, lead, _wide, _wide2d, _yscale, _materials_on,
                       _split_index, _post != nil, _post && [_post raytracing], _pn_kernel != nil, [self weatherStage], [self mgGlow]};
    bin.menu_glow = [self menuGlow];
    bin.yshift = _yshift;
    if (_hide_ahead) bin.hide_alpha = &_hide_alpha_v;   // (built beside the others: taken on the game's thread, uploadViews)
    _fs.build(bin);
    up_timer.mark("let-go");   // (what the build kept for itself, given back)
}

- (void)loadUiPack {
    if (g_uis_gen == g_ui_gen && (g_uis_atlas || g_uis_patlas)) {   // (another picture's: copied)
        _ui_patlas = ui_copy_texture(_device, _queue, g_uis_patlas);
        _ui_atlas = ui_copy_texture(_device, _queue, g_uis_atlas);
        _ui_atlas8 = g_uis_atlas8;
        _t2d.text_x0 = g_uis_text_x0;
        _t2d.text_y0 = g_uis_text_y0;
        _t2d.text_ok = g_uis_text_ok && _ui_patlas;
        _t2d.text_cells.clear();
        _t2d.text_next = 0;
        if (!_ui_paltex) {
            MTLTextureDescriptor *pd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR16Uint width:256 height:2048 mipmapped:NO];
            _ui_paltex = [_device newTextureWithDescriptor:pd];
        }
        if (_ui_atlas) [self makeUiMaps];
        std::memcpy(_t2d.sprite_ovr_cells, g_uis_sprite, sizeof _t2d.sprite_ovr_cells);
        _t2d.scoped = g_uis_scoped;
        _t2d.places = g_uis_places;
        _t2d.place_scenes = g_uis_place_scenes;
        return;
    }
    [self loadUiPackFresh];
    g_uis_patlas = _ui_patlas; g_uis_atlas = _ui_atlas; g_uis_atlas8 = _ui_atlas8;
    g_uis_text_x0 = _t2d.text_x0; g_uis_text_y0 = _t2d.text_y0; g_uis_text_ok = _t2d.text_ok;
    std::memcpy(g_uis_sprite, _t2d.sprite_ovr_cells, sizeof g_uis_sprite);
    g_uis_scoped = _t2d.scoped;
    g_uis_places = _t2d.places;
    g_uis_place_scenes = _t2d.place_scenes;
    g_uis_gen = g_ui_gen;
}

// (a picture's own: the screens' tile maps, filled each frame -- tiles2d's TileTex)
- (void)makeUiMaps {
    MTLTextureDescriptor *md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Uint
                                                                                  width:DS_W height:DS_H mipmapped:NO];
    MTLTextureDescriptor *ud = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                  width:DS_W height:DS_H mipmapped:NO];
    MTLTextureDescriptor *lm = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Uint
                                                                                  width:scene::LW_MAX height:DS_H mipmapped:NO];
    lm.textureType = MTLTextureType2DArray;
    lm.arrayLength = scene::LSLICES;
    MTLTextureDescriptor *ll = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Uint
                                                                                  width:scene::LW_MAX height:DS_H mipmapped:NO];
    ll.textureType = MTLTextureType2DArray;
    ll.arrayLength = LAYER_SLOTS;
    MTLTextureDescriptor *lp = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Uint
                                                                                  width:scene::LW_MAX height:DS_H mipmapped:NO];
    for (int i = 0; i < 2; ++i) {
        _ui_map[i] = [_device newTextureWithDescriptor:md];
        _ui_under[i] = [_device newTextureWithDescriptor:ud];
        _ui_lmap[i] = [_device newTextureWithDescriptor:lm];
        _ui_llay[i] = [_device newTextureWithDescriptor:ll];
        _ui_lpix[i] = [_device newTextureWithDescriptor:lp];
        _ui_lpick[i] = [_device newTextureWithDescriptor:[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Uint
                                                                                                    width:scene::LW_MAX height:DS_H mipmapped:NO]];
        _ui_zone[i] = [_device newTextureWithDescriptor:[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Uint
                                                                                                   width:DS_W height:DS_H mipmapped:NO]];
        _ui_aobj[i] = [_device newTextureWithDescriptor:[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Uint
                                                                                                   width:scene::kObjCols height:128 mipmapped:NO]];
    }
    _t2d.map_px.assign(DS_PX * 4, 0);
    _t2d.lmap_px.assign((size_t)scene::LSLICES * DS_H * scene::LW_MAX * 4, 0);
    _t2d.llay_px.assign((size_t)LAYER_SLOTS * DS_H * scene::LW_MAX, 0);
    _t2d.lpix_px.assign((size_t)DS_H * scene::LW_MAX, 0);
}

// SM64DS_UI_ATLAS_DUMP=dir (test runs): the 2D atlases as loaded, byte for byte, and every key -> cell table the load
// fills, sorted (atlas_colour.raw, atlas_palette.raw, tables.txt) -- a loader change must leave them the same
static void ui_dump_texture(id<MTLTexture> t, const std::string &path) {
    if (!t) return;
    const size_t bpr = t.width * 4;   // (both atlases: 4 bytes a texel)
    std::vector<uint8_t> b(bpr * t.height);
    [t getBytes:b.data() bytesPerRow:bpr fromRegion:MTLRegionMake2D(0, 0, t.width, t.height) mipmapLevel:0];
    if (FILE *f = std::fopen(path.c_str(), "wb")) { std::fwrite(b.data(), 1, b.size(), f); std::fclose(f); }
}
template <class M> static void ui_dump_map(FILE *f, const char *name, const M &m) {
    std::vector<std::pair<uint64_t, uint64_t>> v;
    for (const auto &[k, c] : m) v.emplace_back((uint64_t)k, (uint64_t)c);
    std::sort(v.begin(), v.end());
    std::fprintf(f, "%s %zu\n", name, v.size());
    for (const auto &[k, c] : v) std::fprintf(f, "%s %016llx %llx\n", name, (unsigned long long)k, (unsigned long long)c);
}
static void ui_dump(const char *dir, id<MTLTexture> colour, id<MTLTexture> palette, const scene::Tiles2D &t) {
    ui_dump_texture(colour, std::string(dir) + "/atlas_colour.raw");
    ui_dump_texture(palette, std::string(dir) + "/atlas_palette.raw");
    FILE *f = std::fopen((std::string(dir) + "/tables.txt").c_str(), "w");
    if (!f) return;
    std::fprintf(f, "colour %lux%lu palette %lux%lu text %u %u place_scenes %llx wide_scenes %zu\n",
                 (unsigned long)colour.width, (unsigned long)colour.height, (unsigned long)palette.width, (unsigned long)palette.height,
                 t.text_x0, t.text_y0, (unsigned long long)t.place_scenes, t.wide_scenes.size());
    ui_dump_map(f, "scoped", t.scoped);
    ui_dump_map(f, "places", t.places);
    ui_dump_map(f, "wide", t.wide);
    ui_dump_map(f, "emit_key", t.art_emit.by_key);
    for (const auto &[tad, v] : std::map<uint32_t, std::vector<uint32_t>>(t.with_at.begin(), t.with_at.end()))
        for (uint32_t wa : v) std::fprintf(f, "with %x %x\n", tad, wa);
    for (const scene::ArtEmit &a : t.art_emit.list)
        std::fprintf(f, "emit %a %a %a %a %016llx\n", a.emit[0], a.emit[1], a.emit[2], a.radius, (unsigned long long)a.mask);
    std::fprintf(f, "emit_scenes %llx any %d\n", (unsigned long long)t.art_emit.scenes, (int)t.art_emit.any_scene);
    for (int w = 0; w < 3; ++w)
        for (int i = 0; i < 16; ++i) std::fprintf(f, "sprite_ovr %d %d %x\n", w, i, t.sprite_ovr_cells[w][i]);
    std::fclose(f);
}

- (void)loadUiPackFresh {
    [self loadUiPackFresh_];
    if (const char *dd = std::getenv("SM64DS_UI_ATLAS_DUMP"); dd && *dd) ui_dump(dd, _ui_atlas, _ui_patlas, _t2d);
}

// (SM64DS_START_TRACE: each step's time since the load began)
- (void)loadUiPackFresh_ {
    static const bool st_trace = std::getenv("SM64DS_START_TRACE") != nullptr;
    const double st0 = plat::now();
    auto st_mark = [&](const char *what) { if (st_trace) std::fprintf(stderr, "ui load: %s at %.0f ms\n", what, (plat::now() - st0) * 1e3); };
    _ui_atlas = nil;
    _ui_patlas = nil;
    _ui_atlas8 = nil;
    const bool pal = g_uip.load(), font = g_font.load();
    if (pal && g_uip.atlases.size() > kAtlasPagesMax - 2) {   // (two pages for what follows)
        g_uip.atlases.resize(kAtlasPagesMax - 2);
        for (auto *m : {&g_uip.cell, &g_uip.icell})
            for (auto i = m->begin(); i != m->end();)
                i = ((i->second & 0xFFFF) / 2048) * 8 + ((i->second >> 16) & 0x3FFF) / 2048 >= kAtlasPagesMax - 2 ? m->erase(i) : std::next(i);
    }
    const size_t npal = pal ? g_uip.atlases.size() : 0;
    // pages more for ui_scoped.json's pictures past the colour atlas's room, as plain RGBA tiles of the palette
    // atlas (scene::Tiles2D::kScopedInPal), and one more with any textures/ui_wide picture (its margin tiles); then a
    // page for running text. The pages as pack::atlas_page_x/y lay them
    const bool has_scoped = TexturePack::mtime_of(addon_textures_dir() + "/ui_scoped.json") != 0;
    bool has_wide = false;
    for (const std::string &f : plat::list_dir(addon_textures_dir() + "/ui_wide")) {
        uint32_t sc, base;
        has_wide = has_wide || scene::ui_wide_name(f.c_str(), sc, base);
    }
    // (as many scoped pages as its distinct pictures could need -- an upper bound, as the colour atlas takes some
    // first: one page of 4096 ran out with the card games' baize, 768 places of a smooth painting, and the wide
    // pictures behind them were left out with it)
    size_t scoped_pages = 0;
    NSData *scoped_jd = nil;     // (read and parsed once: the tiles' loop below takes the same list)
    NSArray *scoped_list = nil;
    if (has_scoped)
        if (NSData *jd = [NSData dataWithContentsOfFile:@((addon_textures_dir() + "/ui_scoped.json").c_str())]) {
            id root = [NSJSONSerialization JSONObjectWithData:jd options:0 error:nil];
            NSArray *list = [root isKindOfClass:[NSArray class]] ? root : [root isKindOfClass:[NSDictionary class]] ? root[@"tiles"] : nil;
            scoped_jd = jd;
            scoped_list = list;
            NSMutableSet *pngs = [NSMutableSet set];
            for (NSDictionary *e in list)
                if ([e isKindOfClass:[NSDictionary class]] && [e[@"png"] isKindOfClass:[NSString class]]) [pngs addObject:e[@"png"]];
            scoped_pages = std::max<size_t>(1, (pngs.count + 4095) / 4096);
        }
    const size_t room = kAtlasPagesMax - std::min(kAtlasPagesMax, npal + (has_wide ? 1 : 0) + (font ? 1 : 0));
    scoped_pages = std::min(scoped_pages, room);
    const size_t novf = scoped_pages + (has_wide ? 1 : 0);
    const size_t ppages = npal + novf + (font ? 1 : 0);
    _t2d.text_x0 = atlas_page_x(npal + novf);
    _t2d.text_y0 = atlas_page_y(npal + novf);
    _t2d.text_cells.clear();
    _t2d.text_next = 0;
    if (pal || font || novf) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                     width:atlas_width(ppages)
                                                                                    height:atlas_height(ppages)
                                                                                 mipmapped:NO];
        _ui_patlas = [_device newTextureWithDescriptor:d];
        for (size_t i = 0; i < npal && _ui_patlas; ++i) {
            std::vector<uint8_t> px;
            uint32_t w = 0, h = 0;
            if (!load_png_raw(g_uip.atlases[i], px, w, h) || w != 2048 || h != 2048) {
                std::fprintf(stderr, "sm64ds: palette tile pack: cannot use %s\n", g_uip.atlases[i].c_str());
                _ui_patlas = nil;
                break;
            }
            [_ui_patlas replaceRegion:MTLRegionMake2D(atlas_page_x(i), atlas_page_y(i), w, h) mipmapLevel:0 withBytes:px.data() bytesPerRow:w * 4];
        }
        if (!_ui_patlas) { g_uip.cell.clear(); g_uip.icell.clear(); }
    }
    st_mark("palette pages");
    _t2d.text_ok = font && _ui_patlas;
    if (!_ui_paltex) {
        MTLTextureDescriptor *pd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR16Uint
                                                                                      width:256 height:2048 mipmapped:NO];
        _ui_paltex = [_device newTextureWithDescriptor:pd];
    }
    if (!g_ui.load() && !_ui_patlas) return;
    // (an empty colour atlas when only the palette pack is there: bound, never read). One page more than the
    // pack's for the cells taken below (ui_scoped.json, the whole-sprite replacements): the pack's own pages had
    // room for about 2160 and the Pinball tables' pictures alone are 3060. Pages as pack::atlas_page_x/y lay them.
    const size_t pages = std::min<size_t>(kAtlasPagesMax, std::max<size_t>(1, g_ui.atlases.size()) + 1);
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                 width:atlas_width(pages)
                                                                                height:atlas_height(pages)
                                                                             mipmapped:NO];
    _ui_atlas = [_device newTextureWithDescriptor:d];
    for (size_t i = 0; i < g_ui.atlases.size(); ++i) {
        std::vector<uint32_t> px;
        uint32_t w = 0, h = 0;
        if (!load_png_premultiplied(g_ui.atlases[i], px, w, h) || w != 2048 || h != 2048) {
            std::fprintf(stderr, "sm64ds: 2D tile pack: cannot use %s\n", g_ui.atlases[i].c_str());
            _ui_atlas = nil;
            return;
        }
        [_ui_atlas replaceRegion:MTLRegionMake2D(atlas_page_x(i), atlas_page_y(i), w, h) mipmapLevel:0 withBytes:px.data() bytesPerRow:w * 4];
    }
    st_mark("colour pages");
    [self makeUiMaps];
    st_mark("maps");
    // The whole-sprite replacements' images (32x32 sprites at 4x: 128x128), cut into 8x8-tile cells
    // in free places at the colour atlas's end
    std::memset(_t2d.sprite_ovr_cells, 0, sizeof _t2d.sprite_ovr_cells);
    {
        std::unordered_set<uint32_t> used;
        for (const auto &[k, c] : g_ui.cell) used.insert(c);
        const uint32_t ncells = 4096 * (uint32_t)pages;
        uint32_t next = 0;   // free cells counted back from the atlas's last
        auto take = [&]() -> uint32_t {
            for (; next < ncells; ++next) {
                const uint32_t idx = ncells - 1 - next, c = atlas_cell(idx / 4096, idx % 4096);
                if (!used.count(c)) { ++next; return c; }
            }
            return 0;
        };
        const char *so = std::getenv("SM64DS_SPRITE_OVERRIDES");
        const std::string dir = so ? so : addon_textures_dir() + "/sprite_overrides";
        const char *files[3] = {nullptr, "map_marker_luigi.png", "map_marker_wario.png"};
        for (int which = 1; which <= 2; ++which) {
            std::vector<uint32_t> px;
            uint32_t w = 0, h = 0;
            if (!load_png_premultiplied(dir + "/" + files[which], px, w, h) || w != 128 || h != 128) continue;
            for (int t = 0; t < 16; ++t) {
                const uint32_t c = take();
                if (!c) break;
                std::vector<uint32_t> cell(32 * 32);
                for (int y = 0; y < 32; ++y)
                    for (int x = 0; x < 32; ++x) cell[y * 32 + x] = px[(size_t)((t / 4) * 32 + y) * 128 + (t % 4) * 32 + x];
                [_ui_atlas replaceRegion:MTLRegionMake2D(c & 0xFFFF, c >> 16, 32, 32) mipmapLevel:0 withBytes:cell.data() bytesPerRow:32 * 4];
                _t2d.sprite_ovr_cells[which][t] = c;
            }
        }
        // One tile's art in one place only (textures/ui_scoped.json): [{key, tile_addr, pal_addr, png, scene?, lang?}] or
        // [{key, card_cell: [r, c], card_pal, card_left?, png}] (a minigame menu card's tile by its place in the card and the card's
        // palette hash, hex: scene::menu_card_cell, menu_card_pal) --
        // the tile's content key, its VRAM address and palette address (as the UI dump prints them), and a 32x32
        // picture (relative to textures/). A tile other pictures share keeps its own art there (the power
        // meter's frame pieces, whose tiles GAME OVER and the VS sheets also draw). scene (hex, optional): only in
        // that minigame, ahead of an entry without one (Pinball's HIGH SCORE O on the tiles YOU WIN's N draws).
        // lang (optional, "en" "fr" "de" "it" "es"): only when the game runs in that language -- the language is
        // fixed for the run (SM64DS_LANG, set at start-up by core/settings language_start) -- so two languages'
        // words may draw different letters on one tile at one place (Picture Poker: the Italian G, the German C).
        const char *run_lang = std::getenv("SM64DS_LANG");
        const std::string lang_now = run_lang && *run_lang ? run_lang : "en";
        _t2d.scoped.clear();
        _t2d.with_at.clear();
        _t2d.art_emit.clear();
        _t2d.places.clear();
        _t2d.place_scenes = 0;
        const std::string tdir = addon_textures_dir();
        // pictures with the same pixels share one cell (a word's tiles drawn at two places or in two words: the
        // atlas's free cells ran out at about 6250 with one each)
        std::unordered_map<uint64_t, uint32_t> same;
        size_t dropped = 0;
        uint32_t ovf_next = 0;   // cells used in the palette atlas's overflow page
        if (NSData *jd = scoped_jd ?: [NSData dataWithContentsOfFile:@((tdir + "/ui_scoped.json").c_str())]) {
            NSArray *list = scoped_list;
            if (!scoped_jd) {
                id root = [NSJSONSerialization JSONObjectWithData:jd options:0 error:nil];
                list = [root isKindOfClass:[NSArray class]] ? root : [root isKindOfClass:[NSDictionary class]] ? root[@"tiles"] : nil;
            }
            // The pictures, decoded before the loop over every core, each path once (one at a time it took ~7 s at
            // every start: 38.9k entries, 29.7k pictures). The loop below is unchanged and keeps the json's order, so
            // every picture lands in the same cell as before. Raw bytes (the overflow pages' plain RGBA) only from the
            // first picture that overflows, then all the later ones at once
            struct Pic { std::vector<uint32_t> px; uint32_t w = 0, h = 0; bool ok = false; };
            struct Raw { std::vector<uint8_t> px; uint32_t w = 0, h = 0; bool ok = false, done = false; };
            std::vector<std::string> pic_path;   // each picture once
            std::vector<uint32_t> pic_of;        // entry -> its picture (~0u: none)
            {
                std::unordered_map<std::string, uint32_t> at;
                for (NSDictionary *e in list) {
                    uint32_t ix = ~0u;
                    if ([e isKindOfClass:[NSDictionary class]])
                        if (NSString *png = e[@"png"]; [png isKindOfClass:[NSString class]]) {
                            auto [it, fresh] = at.emplace(tdir + "/" + png.UTF8String, (uint32_t)pic_path.size());
                            if (fresh) pic_path.push_back(it->first);
                            ix = it->second;
                        }
                    pic_of.push_back(ix);
                }
            }
            std::vector<Pic> pics(pic_path.size());
            std::vector<Raw> raws(pic_path.size());
            std::vector<size_t> last_use(pic_path.size(), 0);   // freed after it, so ~190 MB of pixels aren't held at once
            for (size_t k = 0; k < pic_of.size(); ++k)
                if (pic_of[k] != ~0u) last_use[pic_of[k]] = k;
            plat::tasks().parallel_for(pic_path.size(), [&](size_t i) {
                @autoreleasepool { Pic &p = pics[i]; p.ok = load_png_premultiplied(pic_path[i], p.px, p.w, p.h); }
            }, plat::Priority::interactive);
            // An entry's art at 8x ("png8": a 64x64 picture -- the minigame cards' frames soft in a big
            // window, the 4x art magnified twice): its own atlas, 64 cells across (Tiles2D::kScoped8; twod_common's art8),
            // pictures with the same pixels in one cell, as above
            std::vector<uint32_t> cell8;      // png8 picture -> its cell (~0u: none)
            std::vector<uint32_t> p8_of;      // entry -> its png8 picture (~0u: none)
            {
                std::vector<std::string> p8_path;
                std::unordered_map<std::string, uint32_t> at;
                for (NSDictionary *e in list) {
                    uint32_t ix = ~0u;
                    if ([e isKindOfClass:[NSDictionary class]])
                        if (NSString *p8 = e[@"png8"]; [p8 isKindOfClass:[NSString class]]) {
                            auto [it, fresh] = at.emplace(tdir + "/" + p8.UTF8String, (uint32_t)p8_path.size());
                            if (fresh) p8_path.push_back(it->first);
                            ix = it->second;
                        }
                    p8_of.push_back(ix);
                }
                std::vector<Pic> p8(p8_path.size());
                plat::tasks().parallel_for(p8_path.size(), [&](size_t i) {
                    @autoreleasepool { Pic &p = p8[i]; p.ok = load_png_premultiplied(p8_path[i], p.px, p.w, p.h); }
                }, plat::Priority::interactive);
                cell8.assign(p8.size(), ~0u);
                std::unordered_map<uint64_t, uint32_t> same8;
                std::vector<uint32_t> first;   // each cell's picture
                for (size_t i = 0; i < p8.size(); ++i) {
                    if (!p8[i].ok || p8[i].w != 64 || p8[i].h != 64) {
                        std::fprintf(stderr, "sm64ds: ui_scoped: %s is not a 64x64 picture\n", p8_path[i].c_str());
                        continue;
                    }
                    uint64_t h8 = 0xcbf29ce484222325ull;
                    for (uint32_t v : p8[i].px) h8 = (h8 ^ v) * 0x100000001b3ull;
                    if (auto it = same8.find(h8); it != same8.end()) { cell8[i] = it->second; continue; }
                    if (first.size() >= 64 * 64) continue;   // (4096 x 4096 full: the 4x art)
                    cell8[i] = same8[h8] = (uint32_t)first.size();
                    first.push_back((uint32_t)i);
                }
                if (!first.empty()) {
                    MTLTextureDescriptor *d8 = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                                    width:64 * 64
                                                                                                   height:(first.size() + 63) / 64 * 64
                                                                                                mipmapped:NO];
                    _ui_atlas8 = [_device newTextureWithDescriptor:d8];
                    for (size_t k = 0; k < first.size(); ++k)
                        [_ui_atlas8 replaceRegion:MTLRegionMake2D((k & 63) * 64, (k >> 6) * 64, 64, 64) mipmapLevel:0
                                        withBytes:p8[first[k]].px.data() bytesPerRow:64 * 4];
                }
            }
            bool raws_ahead = false;
            auto raw_of = [&](size_t ent) -> const Raw & {
                if (!raws_ahead) {
                    raws_ahead = true;
                    std::vector<uint32_t> todo;
                    std::vector<uint8_t> want(pic_path.size(), 0);
                    for (size_t k = ent; k < pic_of.size(); ++k)
                        if (pic_of[k] != ~0u && !want[pic_of[k]]) { want[pic_of[k]] = 1; todo.push_back(pic_of[k]); }
                    plat::tasks().parallel_for(todo.size(), [&](size_t j) {
                        @autoreleasepool { Raw &r = raws[todo[j]]; r.ok = load_png_raw(pic_path[todo[j]], r.px, r.w, r.h); r.done = true; }
                    }, plat::Priority::interactive);
                }
                Raw &r = raws[pic_of[ent]];
                if (!r.done) { r.ok = load_png_raw(pic_path[pic_of[ent]], r.px, r.w, r.h); r.done = true; }
                return r;
            };
            size_t next_ent = 0;
            for (NSDictionary *e in list) {
                const size_t ent = next_ent++;
                if (ent > 0 && pic_of[ent - 1] != ~0u && last_use[pic_of[ent - 1]] == ent - 1) {
                    std::vector<uint32_t>().swap(pics[pic_of[ent - 1]].px);
                    std::vector<uint8_t>().swap(raws[pic_of[ent - 1]].px);
                }
                if (![e isKindOfClass:[NSDictionary class]]) continue;
                NSString *k = e[@"key"], *ta = e[@"tile_addr"], *pa = e[@"pal_addr"], *png = e[@"png"];
                NSArray *cell = e[@"card_cell"];   // [r, c]: a minigame menu card's tile, wherever the card is loaded
                NSString *place = e[@"place"];     // a backdrop's map entry (VRAM address): art for that place (ui_place_key)
                const bool by_cell = [cell isKindOfClass:[NSArray class]] && cell.count == 2 &&
                                     [cell[0] isKindOfClass:[NSNumber class]] && [cell[1] isKindOfClass:[NSNumber class]];
                if (![k isKindOfClass:[NSString class]] || ![png isKindOfClass:[NSString class]] ||
                    (!by_cell && ![place isKindOfClass:[NSString class]] &&
                     (![ta isKindOfClass:[NSString class]] || ![pa isKindOfClass:[NSString class]])))
                    continue;
                if (NSString *lg = e[@"lang"]; [lg isKindOfClass:[NSString class]] && lang_now != lg.UTF8String) continue;
                const Pic &pic = pics[pic_of[ent]];
                const std::vector<uint32_t> &px = pic.px;
                const uint32_t w = pic.w, h = pic.h;
                if (!pic.ok || w != 32 || h != 32) {
                    std::fprintf(stderr, "sm64ds: ui_scoped: %s is not a 32x32 picture\n", png.UTF8String);
                    continue;
                }
                uint64_t hash = 0xcbf29ce484222325ull;   // FNV-1a over the pixels
                for (uint32_t v : px) hash = (hash ^ v) * 0x100000001b3ull;
                uint32_t c;
                if (const uint32_t i8 = p8_of[ent] != ~0u ? cell8[p8_of[ent]] : ~0u; i8 != ~0u) {
                    c = (i8 & 63) | (i8 >> 6) << 16 | scene::Tiles2D::kScoped8;   // (its art at 8x)
                } else if (auto it = same.find(hash); it != same.end()) {
                    c = it->second;
                } else {
                    c = take();
                    if (c) {
                        [_ui_atlas replaceRegion:MTLRegionMake2D(c & 0xFFFF, c >> 16, 32, 32) mipmapLevel:0 withBytes:px.data() bytesPerRow:32 * 4];
                    } else if (_ui_patlas && ovf_next < novf * 4096) {   // the colour atlas is full: the overflow pages
                        const Raw &rr = raw_of(ent);
                        const std::vector<uint8_t> &raw = rr.px;
                        if (!rr.ok || rr.w != 32 || rr.h != 32) continue;
                        const uint32_t oc = atlas_cell(npal + ovf_next / 4096, ovf_next % 4096), x = oc & 0xFFFF, y = oc >> 16;
                        ++ovf_next;
                        [_ui_patlas replaceRegion:MTLRegionMake2D(x, y, 32, 32) mipmapLevel:0 withBytes:raw.data() bytesPerRow:32 * 4];
                        c = (x | y << 16) | scene::Tiles2D::kScopedInPal;
                    } else {
                        ++dropped;
                        continue;
                    }
                    same[hash] = c;
                }
                NSString *sn = e[@"scene"];
                const uint32_t in_scene = [sn isKindOfClass:[NSString class]] ? (uint32_t)std::strtoul(sn.UTF8String, nullptr, 16) : 0u;
                const uint64_t key = std::strtoull(k.UTF8String, nullptr, 16);
                if ([place isKindOfClass:[NSString class]]) {
                    if (in_scene < 0x168u || in_scene >= 0x168u + 64) continue;   // (a minigame's only)
                    _t2d.places[scene::ui_place_key(key, (uint32_t)std::strtoul(place.UTF8String, nullptr, 16), in_scene)] = c;
                    _t2d.place_scenes |= 1ull << (in_scene - 0x168u);
                    if (const uint32_t up = scene::ui_place_above((uint32_t)std::strtoul(place.UTF8String, nullptr, 16), in_scene))
                        _t2d.places[scene::ui_place_key(0, up, in_scene)] = c;
                } else if (by_cell)
                    _t2d.scoped[scene::ui_card_key(key, [cell[0] unsignedIntValue], [cell[1] unsignedIntValue],
                                                   [e[@"card_pal"] isKindOfClass:[NSString class]]
                                                       ? std::strtoull([e[@"card_pal"] UTF8String], nullptr, 16) : 0,
                                                   [e[@"card_left"] isKindOfClass:[NSString class]]
                                                       ? std::strtoull([e[@"card_left"] UTF8String], nullptr, 16) : 0)] = c;
                else {
                    const uint32_t tad = (uint32_t)std::strtoul(ta.UTF8String, nullptr, 16), pad = (uint32_t)std::strtoul(pa.UTF8String, nullptr, 16);
                    NSArray *with = e[@"with"];   // [probe addr, pattern]: only while that sheet is loaded (scene::ui_with_key)
                    uint64_t sk = scene::ui_scoped_key(key, tad, pad, in_scene);
                    if ([with isKindOfClass:[NSArray class]] && with.count == 2 && [with[0] isKindOfClass:[NSString class]] &&
                        [with[1] isKindOfClass:[NSString class]]) {
                        const uint32_t wa = (uint32_t)std::strtoul([with[0] UTF8String], nullptr, 16);
                        sk = scene::ui_with_key(key, tad, pad, wa, std::strtoull([with[1] UTF8String], nullptr, 16));
                        auto &v = _t2d.with_at[tad];
                        if (std::find(v.begin(), v.end(), wa) == v.end()) v.push_back(wa);
                    }
                    _t2d.scoped[sk] = c;
                    // its own light ("emit", "emit_tint", "emit_radius", "emit_png": fx2d.h's ArtEmitTable)
                    if (NSNumber *em = e[@"emit"]; [em isKindOfClass:[NSNumber class]] && em.doubleValue > 0) {
                        scene::ArtEmit a;
                        const float k = std::clamp((float)em.doubleValue, 0.0f, 8.0f);
                        NSArray *tn = e[@"emit_tint"];
                        for (int ch = 0; ch < 3; ++ch)
                            a.emit[ch] = k * ([tn isKindOfClass:[NSArray class]] && tn.count == 3 && [tn[ch] isKindOfClass:[NSNumber class]]
                                                  ? std::clamp([tn[ch] floatValue], 0.0f, 4.0f) : 1.0f);
                        if (NSNumber *rr = e[@"emit_radius"]; [rr isKindOfClass:[NSNumber class]]) a.radius = std::clamp(rr.floatValue, 1.0f, 32.0f);
                        if (NSString *mp = e[@"emit_png"]; [mp isKindOfClass:[NSString class]]) {
                            std::vector<uint8_t> raw;
                            uint32_t mw = 0, mh = 0;
                            if (load_png_raw(tdir + "/" + mp.UTF8String, raw, mw, mh) && mw == 32 && mh == 32) {
                                a.mask = 0;
                                for (int t = 0; t < 64; ++t) {   // (each DS texel: its 4 x 4 block, lit if half or more)
                                    float sum = 0;
                                    for (int j = 0; j < 16; ++j) {
                                        const uint8_t *q = &raw[(((t >> 3) * 4 + (j >> 2)) * 32 + (t & 7) * 4 + (j & 3)) * 4];
                                        sum += std::max(q[0], std::max(q[1], q[2])) / 255.0f * (q[3] / 255.0f);
                                    }
                                    if (sum >= 8.0f) a.mask |= 1ull << t;
                                }
                            } else std::fprintf(stderr, "sm64ds: ui_scoped: %s is not a 32x32 picture\n", mp.UTF8String);
                        }
                        _t2d.art_emit.list.push_back(a);
                        _t2d.art_emit.by_key[sk] = (uint16_t)_t2d.art_emit.list.size();
                        if (in_scene >= 0x168u && in_scene < 0x168u + 64) _t2d.art_emit.scenes |= 1ull << (in_scene - 0x168u);
                        else _t2d.art_emit.any_scene = true;
                    }
                }
            }
            std::fprintf(stderr, "sm64ds: ui_scoped: %zu tiles + %zu places in %zu cells (%u in the palette atlas's overflow pages)\n",
                         _t2d.scoped.size(), _t2d.places.size(), same.size(), ovf_next);
            if (!_t2d.art_emit.empty()) std::fprintf(stderr, "sm64ds: ui_scoped: %zu tiles give light (emit)\n", _t2d.art_emit.list.size());
            if (dropped) std::fprintf(stderr, "sm64ds: ui_scoped: the atlas is full, %zu tiles left out\n", dropped);
        }
        st_mark("ui_scoped");
        // A minigame backdrop painted 16:9 wide (textures/ui_wide/<scene>_<A|B>_<map base>.png, scene::ui_wide_name):
        // its margin tiles, drawn in a play screen's margins where that layer shows (scene::ui_wide_key)
        _t2d.wide.clear();
        _t2d.wide_scenes.clear();
        size_t wide_files = 0, wide_dropped = 0;
        for (const std::string &f : plat::list_dir(tdir + "/ui_wide")) {
            uint32_t sc = 0, base = 0;
            if (!scene::ui_wide_name(f.c_str(), sc, base)) continue;
            const std::string path = tdir + "/ui_wide/" + f;
            std::vector<uint32_t> px;
            std::vector<uint8_t> raw;
            std::map<std::pair<int, int>, std::vector<uint32_t>> raw_cells;   // (its cells as stored: the overflow page's)
            uint32_t w = 0, h = 0, rw = 0, rh = 0;
            if (!load_png_premultiplied(path, px, w, h)) continue;
            auto put = [&](int tx, int ty, const uint32_t *cell) {
                uint64_t hash = 0xcbf29ce484222325ull;
                for (int i = 0; i < 32 * 32; ++i) hash = (hash ^ cell[i]) * 0x100000001b3ull;
                uint32_t c;
                if (auto it = same.find(hash); it != same.end()) {
                    c = it->second;
                } else if ((c = take())) {
                    [_ui_atlas replaceRegion:MTLRegionMake2D(c & 0xFFFF, c >> 16, 32, 32) mipmapLevel:0 withBytes:cell bytesPerRow:32 * 4];
                    same[hash] = c;
                } else if (_ui_patlas && ovf_next < novf * 4096 &&
                           (!raw.empty() || (load_png_raw(path, raw, rw, rh) && rw == w && rh == h))) {
                    // (the overflow page holds plain RGBA: the same cell from the picture as stored)
                    if (raw_cells.empty())
                        scene::ui_wide_cells(reinterpret_cast<const uint32_t *>(raw.data()), (int)w, (int)h,
                                             [&](int x, int y, const uint32_t *c) { raw_cells[{x, y}].assign(c, c + 32 * 32); });
                    const std::vector<uint32_t> &rc = raw_cells[{tx, ty}];
                    const uint32_t oc = atlas_cell(npal + ovf_next / 4096, ovf_next % 4096);
                    ++ovf_next;
                    [_ui_patlas replaceRegion:MTLRegionMake2D(oc & 0xFFFF, oc >> 16, 32, 32) mipmapLevel:0 withBytes:rc.data() bytesPerRow:32 * 4];
                    c = oc | scene::Tiles2D::kScopedInPal;
                    same[hash] = c;
                } else {
                    ++wide_dropped;
                    return;
                }
                _t2d.wide[scene::ui_wide_key(sc, base, tx, ty)] = c;
            };
            if (!scene::ui_wide_cells(px.data(), (int)w, (int)h, put)) {
                std::fprintf(stderr, "sm64ds: ui_wide: %s is not 768 high and wider than 1024\n", f.c_str());
                continue;
            }
            _t2d.wide_scenes.insert(sc);
            ++wide_files;
        }
        if (wide_files)
            std::fprintf(stderr, "sm64ds: ui_wide: %zu pictures, %zu margin tiles%s\n", wide_files, _t2d.wide.size(),
                         wide_dropped ? " (the atlas is full: some left out)" : "");
        st_mark("ui_wide");
    }
}

// 2D updates' staging (put, flushPuts): 2 the two shared buffers a renderer (default), 1 the vector kept at its
// high-water size, 0 as before (a vector emptied and copied into a new buffer every frame). SM64DS_STAGE_MODE
static int stage_mode() {
    static const int m = [] { const char *v = std::getenv("SM64DS_STAGE_MODE"); return v && v[0] >= '0' && v[0] <= '2' && !v[1] ? v[0] - '0' : 2; }();
    return m;
}

static bool put_verify() { static const bool on = std::getenv("SM64DS_PUT_VERIFY") != nullptr; return on; }

// A 2D texture update, applied with the next frame on the GPU (flushPuts:), in order.
- (void)put:(id<MTLTexture>)tex region:(MTLRegion)r bytes:(const void *)bytes bytesPerRow:(NSUInteger)bpr {
    [self put:tex region:r slice:0 bytes:bytes bytesPerRow:bpr];
}
- (void)put:(id<MTLTexture>)tex region:(MTLRegion)r slice:(NSUInteger)slice bytes:(const void *)bytes bytesPerRow:(NSUInteger)bpr {
    [self put:tex region:r slice:slice bytes:bytes bytesPerRow:bpr rowBytes:bpr];
}
// ... rb: the bytes of each row the region takes (its width's texels), rows bpr apart in bytes: only those kept, the rows
// packed (a layer map's 256 middle columns of its LW: the margins' bytes, and those past the source's last row, left out)
- (void)put:(id<MTLTexture>)tex region:(MTLRegion)r slice:(NSUInteger)slice bytes:(const void *)bytes bytesPerRow:(NSUInteger)bpr
   rowBytes:(NSUInteger)rb {
    if (!tex || !bytes || !r.size.width || !r.size.height) return;
    assert(rb <= bpr);   // (a row longer than the rows' spacing: the caller's texel size is wrong)
    if (rb == 0 || rb > bpr) rb = bpr;
    std::lock_guard<std::mutex> lock(_put_lock);   // (the 2D's build puts from another core while the 3D's do here)
    // (staging: the rows written straight into one of two shared Metal buffers of this renderer's, when one is free --
    //  the GPU done with the frame that read it -- not into a vector then copied whole into a new buffer each frame;
    //  the first frames, a busy pair, a frame outside 1-16 MiB: the vector, as before. stage_mode)
    if (!_put_used && stage_mode() == 2 && _put_hint >= (1u << 20) && _put_hint <= (16u << 20)) {
        for (auto &slot : _put_slots) {
            if (!slot) slot = std::make_shared<PutLease>();
            if (slot->busy.exchange(true)) continue;
            if (slot->buffer.length < _put_hint) {
                const NSUInteger cap = (_put_hint + 65535) & ~size_t(65535);
                slot->buffer = [_device newBufferWithLength:cap options:MTLResourceStorageModeShared];
            }
            if (slot->buffer && slot->buffer.contents) { _put_active = slot; break; }
            slot->busy.store(false);
            break;
        }
    }
    const size_t off = (_put_used + 255) & ~size_t(255);
    const size_t n = rb * r.size.height;
    if (_put_active && off + n > _put_active->buffer.length) {
        // This batch has not been encoded yet. Preserve its prefix and continue on CPU.
        if (_put_data.size() < off + n) _put_data.resize(off + n);
        if (_put_used) std::memcpy(_put_data.data(), _put_active->buffer.contents, _put_used);
        _put_active->busy.store(false);
        _put_active.reset();
    }
    if (!_put_active && _put_data.size() < off + n) _put_data.resize(off + n);
    auto *dst = _put_active ? static_cast<uint8_t *>(_put_active->buffer.contents) : _put_data.data();
    if (off > _put_used) std::memset(dst + _put_used, 0, off - _put_used);
    _put_used = off + n;
    if (rb == bpr) std::memcpy(dst + off, bytes, n);
    else
        for (size_t y = 0; y < r.size.height; ++y)
            std::memcpy(dst + off + y * rb, static_cast<const uint8_t *>(bytes) + y * bpr, rb);
    if (!_put_texs) _put_texs = [NSMutableArray array];
    [_put_texs addObject:tex];
    _put_ops.push_back(PutOp{tex, r, off, rb, slice});
    if (put_verify()) {   // (the caller's rows, byte by byte from its own spacing: what the texture must hold after)
        std::vector<uint8_t> ref(rb * r.size.height);
        for (size_t y = 0; y < r.size.height; ++y)
            for (size_t x = 0; x < rb; ++x) ref[y * rb + x] = static_cast<const uint8_t *>(bytes)[y * bpr + x];
        _put_ref.resize(_put_ops.size());
        _put_ref.back() = std::move(ref);
    }
    if (_put_used > (32u << 20)) {   // no frame drawn for a while (the window hidden): sent on their own
        id<MTLCommandBuffer> cb = [_queue commandBuffer];
        [self flushPuts:cb];
        [cb commit];
    }
}

// The queued 2D updates, first in this frame's command buffer: frames before it have read the
// textures by then (one queue, in order), and this one reads them all updated
- (void)flushPuts:(id<MTLCommandBuffer>)cb0 {
    if (_put_ops.empty()) return;
    auto lease = _put_active;
    id<MTLBuffer> buf = lease ? lease->buffer : [_device newBufferWithBytes:_put_data.data() length:_put_used options:MTLResourceStorageModeShared];
    // (SM64DS_PUT_VERIFY, test runs: the updates in a command buffer of their own, waited for, and every texture region
    //  read back against the rows its caller gave -- run before cb0, which is committed later on the same queue)
    const bool verify = put_verify();
    id<MTLCommandBuffer> cb = verify ? [_queue commandBuffer] : cb0;
    if (lease) {
        [cb addCompletedHandler:^(id<MTLCommandBuffer>) { lease->busy.store(false); }];
        _put_active.reset();
    }
    id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
    for (const PutOp &o : _put_ops) {
        if (o.tex == _screen[0] || o.tex == _screen[1] || o.tex == _ui_map[0] || o.tex == _ui_map[1] || o.tex == _hud_zone) ++_pre_gen;
        [b copyFromBuffer:buf sourceOffset:o.off sourceBytesPerRow:o.bpr sourceBytesPerImage:o.bpr * o.r.size.height
               sourceSize:o.r.size toTexture:o.tex destinationSlice:o.slice destinationLevel:0 destinationOrigin:o.r.origin];
    }
    if (verify) {
        for (const PutOp &o : _put_ops)
            if (o.tex.storageMode == MTLStorageModeManaged) [b synchronizeResource:o.tex];
    }
    [b endEncoding];
    if (verify) {
        [cb commit];
        [cb waitUntilCompleted];
        static uint64_t ops = 0, packed = 0, bytes = 0, bad = 0, skipped = 0, flushes = 0, overwritten = 0, explained = 0;
        std::vector<uint8_t> got;
        for (size_t i = 0; i < _put_ops.size(); ++i) {
            const PutOp &o = _put_ops[i];
            if (i >= _put_ref.size() || _put_ref[i].empty() || o.tex.storageMode == MTLStorageModePrivate) { ++skipped; continue; }
            // (what the region must hold: its own rows, then every later op of this flush on the same texture and slice
            //  written over them in submission order, texel for texel where they overlap)
            std::vector<uint8_t> ref = _put_ref[i];
            const size_t tb = o.bpr / o.r.size.width;
            bool over = false;
            for (size_t j = i + 1; j < _put_ops.size(); ++j) {
                const PutOp &q = _put_ops[j];
                if (q.tex != o.tex || q.slice != o.slice || j >= _put_ref.size() || _put_ref[j].empty()) continue;
                const size_t x0 = std::max(o.r.origin.x, q.r.origin.x), x1 = std::min(o.r.origin.x + o.r.size.width, q.r.origin.x + q.r.size.width);
                const size_t y0 = std::max(o.r.origin.y, q.r.origin.y), y1 = std::min(o.r.origin.y + o.r.size.height, q.r.origin.y + q.r.size.height);
                if (x0 >= x1 || y0 >= y1) continue;
                over = true;
                for (size_t y = y0; y < y1; ++y)
                    std::memcpy(ref.data() + (y - o.r.origin.y) * o.bpr + (x0 - o.r.origin.x) * tb,
                                _put_ref[j].data() + (y - q.r.origin.y) * q.bpr + (x0 - q.r.origin.x) * tb, (x1 - x0) * tb);
            }
            got.assign(ref.size(), 0xCD);
            [o.tex getBytes:got.data() bytesPerRow:o.bpr bytesPerImage:o.bpr * o.r.size.height fromRegion:o.r mipmapLevel:0 slice:o.slice];
            ++ops;
            bytes += ref.size();
            packed += o.r.size.width < o.tex.width;
            if (over) {
                ++overwritten;
                explained += got != _put_ref[i] && got == ref;   // (its own rows alone would have counted it a mismatch)
            }
            if (got != ref) {
                size_t at = 0;
                while (at < ref.size() && got[at] == ref[at]) ++at;
                if (++bad <= 20)
                    std::fprintf(stderr, "sm64ds: put verify: MISMATCH op %zu of %zu: tex %dx%d fmt %d slice %lu region %lu,%lu %lux%lu row %zu: first at row %zu byte %zu\n",
                                 i, _put_ops.size(), (int)o.tex.width, (int)o.tex.height, (int)o.tex.pixelFormat, (unsigned long)o.slice,
                                 (unsigned long)o.r.origin.x, (unsigned long)o.r.origin.y, (unsigned long)o.r.size.width,
                                 (unsigned long)o.r.size.height, o.bpr, at / o.bpr, at % o.bpr);
            }
        }
        if (++flushes % 300 == 0)
            std::fprintf(stderr, "sm64ds: put verify: %llu regions read back (%llu narrower than their texture), %llu bytes, %llu mismatches, %llu not readable, %llu written over in part later in their flush (%llu of them differing from their own rows, matching with the later writes)\n",
                         (unsigned long long)ops, (unsigned long long)packed, (unsigned long long)bytes, (unsigned long long)bad, (unsigned long long)skipped,
                         (unsigned long long)overwritten, (unsigned long long)explained);
    }
    _put_ops.clear();
    _put_ref.clear();
    _put_hint = _put_used;
    _put_used = 0;
    if (!stage_mode()) _put_data.clear();
    else if (lease && _put_data.capacity()) std::vector<uint8_t>().swap(_put_data);   // (a shared buffer took it: the
                                                                                      //  vector's ~6-15 MiB given back)
    [_put_texs removeAllObjects];
    if (static const bool mt = std::getenv("SM64DS_MEM_TRACE") != nullptr; mt && _split_index == 0) {   // (debugging: memory)
        static int n;
        if (++n % 600 == 0) {
            size_t st = 0;
            int pics = 0;
            for (int k = 0; k < 4; ++k) {
                GameRenderer *r = k ? _views[k] : self;
                if (!r) continue;
                ++pics;
                st += r->_put_data.capacity();
                for (const auto &sl : r->_put_slots) if (sl && sl->buffer) st += sl->buffer.length;
            }
            task_vm_info_data_t vi;
            mach_msg_type_number_t cnt = TASK_VM_INFO_COUNT;
            const bool vok = task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vi, &cnt) == KERN_SUCCESS;
            std::fprintf(stderr, "mem %u: pictures %d, staging %.1f MiB, Metal allocated %.1f MiB, footprint %.1f MiB\n", _hp.frame, pics,
                         st / 1048576.0, _device.currentAllocatedSize / 1048576.0, vok ? vi.phys_footprint / 1048576.0 : -1.0);
        }
    }
}

// Widescreen: the top screen's HUD zones (TileRefs::zone) and what lies beneath its
// pixels, for the side counters to move out to the wide screen's edges. And, while the 3D has a fade, where the
// windows keep it off (TileRefs::pix), for a picture with no art to compose (compose, quad_fs fade_at).
- (void)uploadHud {
    _fade_ok = false;
    const uint32_t at = (_hp.three_d & 1) ? _hp.tiles_bottom : _hp.tiles_top, eff = (_hp.bldcnt >> 6) & 3;
    if (at && (_hp.bldcnt & 1) && (eff == 2 || eff == 3) && (_hp.bldy & 31u)) {   // the 3D's fade: where the windows let it
        if (!_fade_pix)
            _fade_pix = [_device newTextureWithDescriptor:[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Uint
                                                                                                            width:DS_W height:DS_H mipmapped:NO]];
        [self put:_fade_pix region:MTLRegionMake2D(0, 0, DS_W, DS_H) bytes:reinterpret_cast<const TileRefs *>(_gsnap.at(at))->pix bytesPerRow:DS_W * 4];
        _fade_ok = true;
    }
    if (!_wide || !_hp.tiles_top) return;
    if (!_hud_zone) {
        MTLTextureDescriptor *zd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Uint
                                                                                      width:DS_W height:DS_H mipmapped:NO];
        MTLTextureDescriptor *ud = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                      width:DS_W height:DS_H mipmapped:NO];
        _hud_zone = [_device newTextureWithDescriptor:zd];
        _hud_under = [_device newTextureWithDescriptor:ud];
    }
    const TileRefs *tr = reinterpret_cast<const TileRefs *>(_gsnap.at(_hp.tiles_top));
    const MTLRegion r = MTLRegionMake2D(0, 0, DS_W, DS_H);
    [self put:_hud_zone region:r bytes:tr->zone bytesPerRow:DS_W];
    [self put:_hud_under region:r bytes:tr->under bytesPerRow:DS_W * 4];
}

// Each screen's tile references, resolved to atlas cells (core/scene/tiles2d; its texture writes: putTile)
- (void)uploadTiles {
    scene::StepTimes times(_hp2d.frame);
    _t2d.ready[0] = _t2d.ready[1] = false;
    if (!_ui_atlas || !_pack_on) return;
    const uint8_t *mem = game_memory(&g_game);
    // (_hp2d: this picture's, set before -- or, a hidden screen shown on a held 2D refresh, the one the 2D was last built from)
    const TextStrip *strips = _t2d.text_ok && g_set.sharp_text && _hp2d.text ? reinterpret_cast<const TextStrip *>(_gsnap.at(_hp2d.text)) : nullptr;
    const scene::TilesIn in{mem, _hw2d, &_hp2d, strips, {_wide_in2d[0], _wide_in2d[1]}, _split_index, {_tiles_skip[0], _tiles_skip[1]}, _tiles_held};
    MacTilePut sink;
    sink.r = self;
    const scene::Fx2DSet &fx = scene::fx2d_set_for(g_set.fx2d, (g_set.hud_shadow ? 1 : 0) | (g_set.hud_fx ? 2 : 0) | (g_set.pause_blur ? 4 : 0) | (g_set.hit_flash ? 8 : 0) | (g_set.text_box ? 16 : 0) | (g_set.power_tint ? 32 : 0) | (g_set.count_flash ? 64 : 0) | (g_set.got_glow ? 128 : 0) | (g_set.frost_corners ? 256 : 0) | (g_set.mg_fx ? 512 : 0) | (g_set.art_glow ? 1024 : 0), addon_textures_dir());   // (the 2D effects: none while off)
    times.mark("2d-set");
    _t2d.fx_set = fx.empty() ? nullptr : &fx;
    _t2d.build(in, sink);
    times.mark("2d-build");
    [self uploadFx2D:mem];
    times.mark("2d-fx");
}

// The 2D effects this frame (core/scene/fx2d.h; Tiles2D::build made each screen's groups and mask): each screen's local
// mask, when it has one. Nothing (and no texture) while Debug -> 2D effects is off or no entry is for the screen: the
// compose draws as it always did
- (void)uploadFx2D:(const uint8_t *)mem {
    (void)mem;
    for (int s = 0; s < 2; ++s) {
        const scene::Fx2DFrame &f = _t2d.fx[s];
        if (!f.on || !f.local || !_t2d.ready[s]) continue;
        if (!_fx_mask[s]) {
            MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Uint width:scene::LW_MAX
                                                                                        height:DS_H mipmapped:NO];
            d.textureType = MTLTextureType2DArray;
            d.arrayLength = scene::kFxSlices;
            _fx_mask[s] = [_device newTextureWithDescriptor:d];
        }
        const size_t slice = (size_t)f.lw * DS_H;
        for (int k = 0; k < scene::kFxSlices; ++k)
            [self put:_fx_mask[s] region:MTLRegionMake2D(0, 0, f.lw, DS_H) slice:(NSUInteger)k bytes:f.mask.data() + k * slice
                bytesPerRow:f.lw];
    }
}

- (void)putTile:(scene::TileTex)t layer:(int)k screen:(int)s rect:(scene::Rect)rc bytes:(const void *)bytes bytesPerRow:(size_t)bpr {
    using T = scene::TileTex;
    id<MTLTexture> tex = nil;
    switch (t) {
    case T::patlas: tex = _ui_patlas; break;
    case T::paltex: tex = _ui_paltex; break;
    case T::map: tex = _ui_map[s]; break;
    case T::under: tex = _ui_under[s]; break;
    case T::lmap: tex = _ui_lmap[s]; break;
    case T::llay: tex = _ui_llay[s]; break;
    case T::lpix: tex = _ui_lpix[s]; break;
    case T::zone: tex = _ui_zone[s]; break;
    case T::aobj: tex = _ui_aobj[s]; break;
    case T::lpick: tex = _ui_lpick[s]; break;
    }
    [self put:tex region:MTLRegionMake2D(rc.x, rc.y, rc.w, rc.h) slice:(NSUInteger)k bytes:bytes bytesPerRow:bpr
         rowBytes:(NSUInteger)rc.w * scene::tile_texel_bytes(t)];
}

// The screens this picture draws nowhere (skip: true), whose 2D tiles are then not built: a split view's other screen
// (players 2-4's -- the touch screen, the one map drawn from player 1's: drawSplitMap). Asked of this picture's layout
// as its compose will (placement: a screen whose box is off is composed only for a draw elsewhere -- player 1's map, a
// pause button over an inset -- which an other player's picture never makes); built again the picture it shows
- (void)hiddenScreens:(bool *)skip {
    skip[0] = skip[1] = false;
    static const bool off = std::getenv("SM64DS_BUILD_HIDDEN") != nullptr;   // (comparisons: built as before)
    if (_turn_of && !off && _hp.alt_screen < 2) { skip[1 - _hp.alt_screen] = true; return; }   // (Mario's 3D minigames' other turn: its own screen alone)
    if (off || _split_index < 1 || _split_index > 3 || g_opt.split < 2 || !_have_hp) return;   // (players 2-4's alone)
    const float W = _split_own ? (float)_split_own.width : (float)std::max(64, _draw_w);
    const float H = _split_own ? (float)_split_own.height : (float)std::max(64, _draw_h);
    const uint32_t hidden_at = _map_hidden_at;   // (placement notes when it hid the map: the compose's to note)
    const Placement p = [self placement:W height:std::max(64.0f, H)];
    _map_hidden_at = hidden_at;
    if (p.has_inset) return;   // (an inset: drawn, or its screen's buttons drawn from it)
    const Box *b[2] = {&p.top, &p.bottom};
    for (int i = 0; i < 2; ++i)
        skip[i] = !(b[i]->on && b[i]->w >= 1 && b[i]->h >= 1) && i != (int)_hp.three_d;
}

// T: the texture pack off and on (re-reading its manifest).
// the texture pack reloaded (it grew): what was taken from it, dropped
- (void)dropPackCaches {
    _fs.grass.grass_masks.clear(); _fs.grass.grass_tex.clear(); _fs.grass.drop_store();
    _tex_by_key.clear(); _mat_by_key.clear(); _rough_by_key.clear(); _water_by_key.clear(); _key_by_addr.clear();
}

- (void)togglePack {
    _pack_on = !_pack_on;
    if (_pack_on) { g_pack.mtime = 0; g_pack.load(); }
    // the textures are rebuilt with the next frame's upload, not here: the screen is redrawn
    // between game frames, and a draw from an emptied cache left every texture blank for good
    _pack_rebuild = true;
    std::fprintf(stderr, "sm64ds: texture pack %s\n", _pack_on ? "on" : "off");
}

- (id<MTLSamplerState>)samplerFor:(uint32_t)wrap {
    const uint32_t k = wrap | (_filter ? 0x10 : 0);
    auto it = _samplers.find(k);
    if (it != _samplers.end()) return it->second;
    MTLSamplerDescriptor *sd = [MTLSamplerDescriptor new];
    auto mode = [](bool repeat, bool flip) {
        return !repeat ? MTLSamplerAddressModeClampToEdge : flip ? MTLSamplerAddressModeMirrorRepeat : MTLSamplerAddressModeRepeat;
    };
    sd.sAddressMode = mode(wrap & 1, wrap & 4);
    sd.tAddressMode = mode(wrap & 2, wrap & 8);
    if (std::getenv("SM64DS_CLAMP_ALL")) sd.sAddressMode = sd.tAddressMode = MTLSamplerAddressModeClampToEdge;   // debugging
    sd.minFilter = sd.magFilter = _filter ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest;
    if (_filter) {
        sd.mipFilter = MTLSamplerMipFilterLinear;
        sd.maxAnisotropy = 8;
    }
    id<MTLSamplerState> st = [_device newSamplerStateWithDescriptor:sd];
    _samplers[k] = st;
    return st;
}

// Smooth 2D: both screens at 4x, once a frame (the screens' quads read them).
- (void)prescale:(id<MTLCommandBuffer>)cb {
    if (g_set.filter2d != 3 || !_scale4x) return;
    static const bool always = std::getenv("SM64DS_PRESCALE_ALWAYS") != nullptr;   // (as before: every picture)
    id<MTLComputeCommandEncoder> e = nil;
    for (int i = 0; i < 2; ++i) {
        const int tiles = _t2d.ready[i] && _ui_map[i] ? 1 : 0;
        const int hud = i == 0 && _wide && _hud_zone ? 1 : 0;   // (zone bit 0: a HUD counter drawn out at the wide edge)
        const PreKey key{_pre_gen, tiles, hud, (__bridge const void *)_screen[i], (__bridge const void *)(_ui_map[i] ? _ui_map[i] : _no_map),
                         (__bridge const void *)(hud ? _hud_zone : _map_zone_blank), (__bridge const void *)_screen4x[i]};
        const PreKey &was = _pre_made[i];
        if (!always && was.gen == key.gen && was.tiles == key.tiles && was.hud == key.hud && was.src == key.src && was.map == key.map &&
            was.zone == key.zone && was.dst == key.dst) continue;   // (made from the same: as it is)
        _pre_made[i] = key;
        if (!e) { e = [cb computeCommandEncoder]; [e setComputePipelineState:_scale4x]; }
        [e setTexture:_screen[i] atIndex:0];
        [e setTexture:_screen4x[i] atIndex:1];
        [e setTexture:_ui_map[i] ? _ui_map[i] : _no_map atIndex:2];
        [e setBytes:&tiles length:sizeof tiles atIndex:0];
        // the top screen's HUD counters, moved out to the wide edges: their old places
        [e setTexture:hud ? _hud_zone : _map_zone_blank atIndex:3];
        [e setBytes:&hud length:sizeof hud atIndex:1];
        [e dispatchThreads:MTLSizeMake(DS_W * 4, DS_H * 4, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
    }
    [e endEncoding];
}

@end
