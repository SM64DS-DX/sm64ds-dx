// The Mac renderer's side of the session: a setting changed, and the session's logic (core/session: the input, the
// clock, the VS / co-op flow, the spot notes) through the hosts it asks of the window (MacFlowHost, MacSessionHost):
// GameRenderer (Session).
#include "renderer/metal/game_renderer.h"

// the session's hosts (core/session: vs_flow.h, input.h, clock.h): GameRenderer's
void MacFlowHost::render_wait() { [r renderWait]; }
bool MacFlowHost::have_frame() { return [r haveFrame]; }
const HiresPresent &MacFlowHost::frame() { return *[r shownFrame]; }
void MacFlowHost::set_layout(Layout l) { r.layout = l; }
void MacFlowHost::vs_exec(bool lan_host, bool lan_join) { ::vs_exec(lan_host, lan_join); }
bool MacFlowHost::colours_due() { return r->_vs_colours_due; }
bool MacSessionHost::have_frame() { return [r haveFrame]; }
const HiresPresent &MacSessionHost::frame() { return *[r shownFrame]; }
void MacSessionHost::vs_apply(VsChoice c) { [r vsApply:c batch:false]; }
void MacSessionHost::coop_join_pads() { [r coopJoinPads]; }
void MacSessionHost::vs_pause_pads() { [r vsPausePads]; }
void MacSessionHost::toggle_freeze() { [r toggleFreeze]; }
void MacSessionHost::set_title(const char *title) {
    NSWindow *w = NSApp.mainWindow ?: NSApp.windows.firstObject;
    w.title = @(title);
}
void MacSessionHost::coop_board_watch() { [r coopBoardWatch]; }
bool MacSessionHost::frozen() { return r->_frozen; }
void MacSessionHost::upload() { [r upload]; }
void MacSessionHost::vs_ask() { [r vsAsk:false]; }

@implementation GameRenderer (Session)

// A row of the in-game menu changed (or its key shortcut): apply it now.
- (void)settingChanged:(const char *)key {
    [self renderWait];   // (a setting can remake what the hand-off is drawing with)
    const std::string k = key;
    if (k == "layout") self.layout = (Layout)std::clamp(g_set.layout, 1, 5);
    else if (k == "swap") self.swapped = g_set.swap;
    else if (k == "resolution") { if (_hires != (g_set.resolution > 0)) { _hires = g_set.resolution > 0; [self upload]; } }
    else if (k == "texfilter") _filter = g_set.texfilter;
    else if (k == "texpack") { if (_pack_on != (bool)g_set.texpack) [self togglePack]; }
    else if (k == "materials") { _materials_on = g_set.materials; [self upload]; }
    else if (k == "spatial") {
        g_spatial_pref = g_set.spatial == 0 ? -1 : g_set.spatial == 1 ? 1 : 0;
        audio_set_spatial(spatial_wanted());
    } else if (k == "reverb") { g_reverb_on = g_set.reverb; g_game_stage = -2; }
    else if (k == "native_effects") game_call_audio_native(&g_game, g_set.native_effects ? 1 : 0);
    else if (k == "audio_quality") { game_call_audio_quality(&g_game, (uint32_t)g_set.audio_quality); audio_apply_quality(); g_game_stage = -2; }
    else if (k == "volume") { if (g_out) g_out->set_volume(g_set.volume / 10.0f); }
    else if (k == "widescreen" || k == "shadows" || k == "framerate") [self upload];
    else if (k == "fullscreen" && !g_opt.windowed) plat::tasks().post_main([=] {   // (after this frame)
        NSWindow *w = NSApp.mainWindow ?: NSApp.windows.firstObject;
        if (w && (bool)(w.styleMask & NSWindowStyleMaskFullScreen) != (bool)g_set.fullscreen) [w toggleFullScreen:nil];
    });
    else if (k == "pack") {
        const auto &ids = settings_pack_ids();
        if (g_set.pack >= 0 && g_set.pack < (int)ids.size()) addon_set_active(ids[(size_t)g_set.pack]);   // (from the next start)
    } else if (k == "voice_pack") {
        const auto &ids = settings_voice_pack_ids();
        if (g_set.voice_pack >= 0 && g_set.voice_pack < (int)ids.size()) {
            addon_set_active(ids[(size_t)g_set.voice_pack], AddonKind::voices);
            audio_load_voices(false);   // (at once: the next voice heard)
        }
    } else if (k.rfind("addon_", 0) == 0) {
        g_set.addon_get = g_set.addon_install = g_set.addon_remove = g_set.addon_remove_voices = g_set.addon_folder = 0;
        // after this frame: a panel or alert is modal, not to be run inside the frame's drawing
        plat::tasks().post_main([=] { [self runAddonAction:k]; });
    }
}

- (void)mgPointer:(double)dt rx:(float)rx ry:(float)ry lx:(float)lx ly:(float)ly { MacSessionHost h{self}; _in.mg_pointer(h, dt, rx, ry, lx, ly); }

- (bool)mgBand:(double)dt r2:(bool)r2 a:(bool)a dpad:(uint32_t)dpad sx:(float)sx sy:(float)sy { MacSessionHost h{self}; return _in.mg_band(h, dt, r2, a, dpad, sx, sy); }

- (bool)batchPointer:(int)rx ry:(int)ry touch:(bool)touch a:(bool)a dpad:(uint32_t)dpad x:(int *)x y:(int *)y { MacSessionHost h{self}; return _in.batch_pointer(h, rx, ry, touch, a, dpad, x, y); }

// (the controller's poll -- buttons, sticks, the pointer, the menus' and boards' presses: core/session/input.cpp)
- (void)pollController:(double)dt { MacSessionHost h{self}; _in.poll(h, dt); }

// A point in the view (pixels, top-left origin) to touch-screen coordinates,
// if it lands on the touch screen (the physical bottom one) where it is drawn.
- (BOOL)mousePress { MacSessionHost h{self}; return _in.mouse_press(h); }

- (BOOL)touchAt:(NSPoint)pt width:(float)W height:(float)H x:(int *)x y:(int *)y {
    const Placement p = [self placement:W height:H];
    const Box b = ds_area(p.bottom, 1);
    if (!b.on) return NO;
    // an inset covering the main screen takes the click when it is on top
    if (p.has_inset && p.inset_is_top) {
        const Box &t = p.top;
        if (pt.x >= t.x && pt.x < t.x + t.w && pt.y >= t.y && pt.y < t.y + t.h) return NO;
    }
    if (pt.x < b.x || pt.x >= b.x + b.w || pt.y < b.y || pt.y >= b.y + b.h) return NO;
    *x = (int)((pt.x - b.x) / b.w * DS_W);
    *y = (int)((pt.y - b.y) / b.h * DS_H);
    return YES;
}

// Freezes the game where it is -- the game, its sound and every effect timed by it
// (grass, water, clouds, butterflies) -- and frees it again. Nothing is drawn over
// the picture; the window's title says so.
- (void)toggleFreeze {
    _frozen = !_frozen;
    std::fprintf(stderr, "sm64ds: %s at game frame %u\n", _frozen ? "frozen" : "running", _clock.frames);
    if (_frozen) [self noteSpot];
}

// Freezing for a screenshot also notes where it was taken -- the camera (as SM64DS_CAM takes it,
// game units), the players, the level, the settings that shade it -- in Application
// Support/SM64DS/spots, so a picture of a fault can be rendered again from exactly that view
- (void)noteSpot {
    if (!session::note_spot(_hp, _fx_view, _clock.frames)) return;   // (core/session/spots.cpp)
    NSWindow *w = NSApp.mainWindow ?: NSApp.windows.firstObject;
    w.title = _frozen ? @"SM64DS DX \u2014 frozen (star or * to carry on)" : @"SM64DS DX";
}

// The game at the DS's own rate, whatever the display's, from its own timer
// (startClock) as well as each draw: the game, and its sound, keep going
// while the window is hidden, minimised or the display asleep (core/session/clock.cpp)
- (void)tick { MacSessionHost h{self}; _clock.tick(h, _in); }

- (void)coopJoinPads { session::coop_join_pads(_flow); }

- (void)vsHowtoCheck { session::vs_howto_check(); }

- (void)vsPausePads { session::vs_pause_pads(_flow); }

- (void)vsPausePick { session::vs_pause_pick(); }

// The co-op start's board up three seconds without its hall (seen over a white screen a number of times,
// not reproduced in test runs): the state written once to Application Support/SM64DS/spots/coop-board-<time>.txt
// (core/session/spots.cpp)
- (void)coopBoardWatch { session::coop_board_watch(_have_hp, _hp, (int)_layout); }

- (bool)haveFrame { return _have_hp; }

- (const HiresPresent *)shownFrame { return &_hp; }

- (void)vsAsk:(bool)batch { session::vs_ask(_flow, batch); }

- (void)vsColoursTest:(bool)batch { session::vs_colours_test(_flow, batch); }

- (void)vsApply:(VsChoice)c batch:(bool)batch { session::vs_apply(_flow, c, batch); }

- (int)splitProbe:(bool)shown rate:(int)rate { return session::split_probe(shown, _have_hp ? _hp.sublevel : 0u, split_width(_draw_w, _draw_h), _draw_h, rate); }

@end
