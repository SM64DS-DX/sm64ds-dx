// Super Mario 64 DS, native: the recompiled game (game_guest.wasm -> wasm2c) in an AppKit + Metal window that shows
// both DS screens. Screens. The DS has two; the top one is the main screen (the action during play; the touch screen
// holds the map). Tab swaps them. View > "Main Screen Follows 3D" (off by default; --follow-3d) instead makes
// whichever screen the game draws 3D on the main one (POWCNT / DISPCNT, via game_present). 1 focus the main screen
// fills the window, the other is an inset 2 stacked the DS's own arrangement, top above bottom 3 side side by side,
// main screen first 4 single the main screen alone (Tab shows the other) Tab swap which screen is main P move the
// inset to the next corner Settings: Escape or the controller's Home button opens the in-game menu
// (core/ui/menu.cpp; settings.h lists every option): Display (layout, main screen, widescreen, 60 fps, MetalFX
// upscaling, LCD/CRT filters, whole-pixel scaling, HDR), Graphics (high-res 3D, filtering, texture packs, materials,
// per-pixel lighting, fog, ray-traced shadows / AO / reflections, bloom, cel shading), Audio, Controls. Saved
// between runs; --set key=value overrides. Shortcuts: G 60 fps, Y widescreen, R shadows, B bloom (and those below).
// Rendering: the 3D is drawn at the window's resolution (H: off and on; --hires 0/1) with filtered, mipmapped
// textures (F; --filter 0/1), and textures the upscaled pack has are replaced by its 4x versions (T; --pack 0/1;
// SM64DS_TEXTURES = the pack's folder; the 2D tile pack likewise, SM64DS_UI_TILES). Material effects -- highlights
// on coins and stars, metal, water, ice; lava's glow -- by each texture's class (M; --materials 0/1;
// the pack's lists, else the app's own: core/pack/materials.cpp). Buttons (melonDS-style): arrows = D-pad, X =
// A, Z = B, S = X, A = Y, Q = L, W = R, Return = Start, Right Shift / Delete = Select. The mouse is the stylus on
// the touch screen, wherever the layout puts it. Controllers (GameController: DualSense, DualShock 4, Xbox, Switch
// Pro, Joy-Con): face buttons as on a DS -- right A, bottom B, top X, left Y (by label on Nintendo pads, whose
// labels sit that way); L1/R1 = L/R, Menu = Start, View/Share = Select; D-pad and left stick = D-pad. The touch
// screen is reached with a pointer: the controller's gyro aims it, R2 touches, L2 re-centres it (menu screens); the
// left stick walks (analogue: tilt sets the pace) and the right stick turns the camera. The pointer is a faint ring
// on the touch screen that fades out when it is not in use. Sound: the game's sequences and effects through the
// default output (--audio 0 silences it); batch runs can write theirs with --wav out.wav. The game's Sound option
// (Surround / Headphones / Stereo) is rendered by the Mac instead of the DS's tricks: Surround -> wide virtual
// speakers in Apple's spatial renderer, Headphones -> its HRTF, Stereo -> stereo (K cycles: follow the game,
// spatial, stereo; --spatial 0/1; --native-effects 0 keeps the DS's own). Head-tracked on headphones that support it
// when started as build/game/SM64DS.app. Reverb by stage -- castle halls, caves, the clock tower -- through Apple's
// reverb (V; --reverb 0/1). Every run records its input -- each change of buttons or stylus, by game frame -- to
// build/last_run.inputs (SM64DS_RECORD overrides the path), and --replay <file> plays one back frame-exact: the game
// is deterministic, so a player's crash reproduces in batch and under a debugger. Batch (no window): --frames N
// [--tap X,Y@F[+D]]... [--press MASK@F[+D]]... [--stick X,Y@F[+D]]... [--camera X@F[+D]]... [--replay FILE]
// [--layout 1-4] [--swap] [--follow-3d] [--size WxH] --shot out.png runs N game frames, then renders the layout once
// and saves a PNG. This file: the start (main) -- a test run or the live window, the settings, the ROM picked, the
// texture pack offered, the VS link, the game started -- and a test run's host. The live window: mac_app.mm; the
// renderer: renderer/metal/; the session's logic (input, clock, VS / co-op flow): core/session/; the game's steps:
// core/game/; the rest of core/ and platform/ as port/docs/ARCHITECTURE.md lists them.
#include "platform/apple/mac_app.h"
#include "renderer/metal/metal_renderer.h"   // the Metal renderer behind gfx::Renderer

// VS on this Mac (split screen) and over the network: chosen on the VS choice board (renderer/metal/vs_pictures.h)
// The game again as a VS game of that kind (a joining game is one from its start: it boots as a
// Download Play child)
void vs_exec(bool lan_host, bool lan_join) {
    char exe[4096];
    uint32_t n = sizeof exe;
    if (_NSGetExecutablePath(exe, &n) != 0) return;
    std::vector<std::string> args = {exe};
    if (lan_host) { args.push_back("--vs-host"); args.push_back("0"); args.push_back("--vs-lobby"); args.push_back("1"); }
    else if (lan_join) { args.push_back("--vs-join"); args.push_back("auto"); }
    std::vector<char *> argv;
    for (std::string &a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    netlink_leave();
    std::fflush(nullptr);
    execv(exe, argv.data());
    std::perror("sm64ds: restart");
}

// A test run's host (core/app/run_batch.h): the renderer and the window's session logic, GameRenderer's
struct MacBatchHost : BatchHost {
    GameRenderer *r;
    gfx::MetalRenderer gfx;   // the drawing, through the renderer interface (renderer/renderer.h)
    explicit MacBatchHost(GameRenderer *g) : r(g), gfx(g) {}
    bool shot(const std::string &path, int w, int h) override { return gfx.shot(path, w, h); }
    void upload() override {
        gfx.upload();
        // (SM64DS_UPLOAD_DRAW, test runs' timing, with SM64DS_UPLOAD_EVERY: each upload drawn offscreen as the window
        //  draws every frame -- the 2D's staged updates sent, the parts encoded -- with no read-back; a batch run otherwise
        //  draws only its shots, its updates piling up between them)
        static const bool draw = std::getenv("SM64DS_UPLOAD_DRAW") != nullptr;
        if (draw && g_opt.width >= 64 && g_opt.height >= 64) [r shotRender:std::string() width:g_opt.width height:g_opt.height];
    }
    // (as the window: worked out only while the parts are drawn -- in play (splitShown); outside it the window leaves the line
    //  as it was, and so does a test run now: it had turned the line off before every shot, hiding the star select's stale slide)
    void line_step(int w, int h) override { if ([r splitShown]) gfx.line_step(w, h); }
    void howto_check() override { [r vsHowtoCheck]; }
    void pause_pick() override { [r vsPausePick]; }
    void colours_due() override { r->_vs_colours_due = true; [r vsColoursTest:true]; }
    void vs_apply(VsChoice c) override { [r vsApply:c batch:true]; }
    void vs_colours_test() override { [r vsColoursTest:true]; }
    bool pointer(int rx, int ry, bool touch, bool a, uint32_t dpad, int *x, int *y) override {
        return [r batchPointer:rx ry:ry touch:touch a:a dpad:dpad x:x y:y];
    }
    void vs_ask() override { [r vsAsk:true]; }
    void render_wait() override { gfx.wait(); }
    bool pad_poll(uint32_t &keys, int &sx, int &sy, int &cx, int &cy) override {
        if (!plat::test_pads_on()) return false;   // (real controllers: never in a test run)
        [r pollController:1.0 / 60.0];
        keys = r->_in.pad_keys; sx = r->_in.stick_x; sy = r->_in.stick_y; cx = r->_in.cam_x; cy = r->_in.cam_y;
        return true;
    }
};


// SM64DS_LIVE_TEST=steps (test runs, with --shot, SM64DS_RECORD, SM64DS_TEST_PADS and SM64DS_TEST_MOUSE): the live window's own path -- its
// clock's tick, the controllers polled, the boards, the recording -- for that many game steps, with no window and its time
// two ticks a DS frame, as fast as it goes. Each picture is drawn as a window's is, offscreen
struct TestClock final : plat::Clock {
    double t = 1000;
    double now() override { return t; }
};
static int run_live_test(GameRenderer *r, TestClock &clock, unsigned steps) {
    g_rec.open();
    g_opt.frames = (int)steps;   // (a scripted run: How to Play neither shown unasked nor remembered)
    unsigned drawn = 0;
    for (uint64_t n = 0; r->_clock.frames < steps && !g_trapped && n < 40ull * steps; ++n) {
        clock.t += (n % 97 == 96 ? 3.0 : 0.5) / DS_HZ;   // (now and then late: several steps to a picture, as on a busy Mac)
        if (const char *e = std::getenv("SM64DS_TEST_MOUSE"))   // ("step:dx,dy;...": pressed off the touch screen at that step, dragged so far, let go)
            for (const char *q = e; q && *q; q = std::strchr(q, ';') ? std::strchr(q, ';') + 1 : nullptr) {
                static unsigned done = 0;
                static bool look = false;
                unsigned at = 0; float dx = 0, dy = 0;
                if (std::sscanf(q, "%u:%f,%f", &at, &dx, &dy) != 3 || at != r->_clock.frames || at <= done) continue;
                if (at != done + 1) look = [r mousePress];   // (steps in a row: one drag)
                done = at;
                std::fprintf(stderr, "test mouse: step %u, look %d, keys %x\n", at, look, r->_in.click_keys);
                if (look) r->_in.mouse_look(dx, dy);
            }
        @autoreleasepool {
            [r tick];
            if (r->_clock.frames != drawn) {
                drawn = r->_clock.frames;
                static const unsigned every = std::getenv("SM64DS_LIVE_SHOT") ? (unsigned)std::atoi(std::getenv("SM64DS_LIVE_SHOT")) : 0;   // (a picture kept every so many)
                char f[32] = "";
                if (every && drawn % every == 0) std::snprintf(f, sizeof f, "live_%06u.png", drawn);
                [r shotRender:std::string(f) width:g_opt.width height:g_opt.height];
            }
        }
    }
    std::fprintf(stderr, "sm64ds: live test: %u steps\n", r->_clock.frames);
    return g_trapped || r->_clock.frames < steps ? 1 : 0;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        bool batch = false;
        for (int i = 1; i < argc; ++i) {   // a scripted run: a shot, a replay or a frame count
            const std::string a = argv[i];
            batch |= a == "--shot" || a == "--replay" || a == "--frames";
        }
        // and anything that writes into the save as it runs (test flags, warps, stars)
        for (const char *e : {"SM64DS_FLAGS", "SM64DS_WARP", "SM64DS_STARS", "SM64DS_CHAR", "SM64DS_BENCH"})
            batch |= std::getenv(e) != nullptr;
        device_caps_detect();          // what this Mac can do (the menu greys out the rest)
        g_settings_live = !batch;   // (a test run never saves settings)
        if (const char *c = std::getenv("SM64DS_COOP")) {   // co-op adventure for n players (for now a switch; menus to come)
            g_coop_n = std::clamp(std::atoi(c), 0, 4);
            if (g_coop_n > 1) { g_opt.split = g_coop_n; split_pans(g_coop_n); }
        }
        if (!batch || std::getenv("SM64DS_LOAD_SETTINGS")) settings_load();   // live: the saved settings, then the command line's (SM64DS_LOAD_SETTINGS: a test run too, read only)
        // Batch runs never touch the player's save: a fresh one each run (the
        // runs stay deterministic), unless SM64DS_SAVE names one
        if (batch && !std::getenv("SM64DS_SAVE")) {
            const std::string p = std::string(NSTemporaryDirectory().UTF8String) + "sm64ds_batch_" + std::to_string(getpid()) + ".sav";
            std::remove(p.c_str());
            setenv("SM64DS_SAVE", p.c_str(), 1);
            atexit([] { if (const char *sp = std::getenv("SM64DS_SAVE")) std::remove(sp); });
        }
        parse_args(argc, argv);
        if (!g_opt.replay.empty()) {   // (read here: the session's own settings in place before the game and its packs load)
            if (!g_replay.load(g_opt.replay)) { std::fprintf(stderr, "sm64ds: cannot read %s\n", g_opt.replay.c_str()); return 64; }
            g_replay.apply_states(1);
            if (g_opt.frames == 0) g_opt.frames = (int)g_replay.last_frame() + 600;
            if (g_opt.shot.empty()) g_opt.shot = "/tmp/sm64ds_replay.png";
        }
        for (SettingTab &t : settings_tabs())   // (a command line's too: what this Mac cannot do falls back)
            for (SettingRow &r : t.rows) *r.value = setting_usable(r, *r.value);
        language_start(batch);   // the game's language, as SM64DS_LANG (core/settings)
        if (!std::getenv("SM64DS_ROM")) {
            // started from Finder (SM64DS.app): the ROM picked last time, else ask once
            // The game's data and art come from the player's own cartridge dump (the app carries none):
            // it is checked as it is picked -- the European Super Mario 64 DS the app was made for
            NSString *rom = [[NSUserDefaults standardUserDefaults] stringForKey:@"SM64DSRom"];
            if (rom && !rom_check(rom.fileSystemRepresentation).empty()) rom = nil;
            if (!rom || ![[NSFileManager defaultManager] fileExistsAtPath:rom]) {
                rom = nil;
                if (g_opt.shot.empty()) {
                    [NSApplication sharedApplication];
                    for (;;) {
                        NSOpenPanel *panel = [NSOpenPanel openPanel];
                        panel.message = L("Choose your own Super Mario 64 DS (Europe) cartridge dump (.nds). The game's data comes from it; the app contains none.");
                        panel.allowedContentTypes = @[[UTType typeWithFilenameExtension:@"nds"] ?: UTTypeData];
                        if ([panel runModal] != NSModalResponseOK) break;
                        const std::string why = rom_check(panel.URL.path.fileSystemRepresentation);
                        if (why.empty()) { rom = panel.URL.path; break; }
                        NSAlert *al = [[NSAlert alloc] init];
                        al.messageText = L("That file can't be used");
                        al.informativeText = L(why.c_str());
                        [al addButtonWithTitle:L("Choose Another")];
                        [al addButtonWithTitle:L("Quit")];
                        if ([al runModal] != NSAlertFirstButtonReturn) break;
                    }
                }
            }
            if (!rom) {
                std::fprintf(stderr, "sm64ds: set SM64DS_ROM to your EU dump\n");
                return 64;
            }
            [[NSUserDefaults standardUserDefaults] setObject:rom forKey:@"SM64DSRom"];
            setenv("SM64DS_ROM", rom.fileSystemRepresentation, 1);
        }
        // First start without the HD packs: one prompt recommending both, with their download pages; once each,
        // Add-ons later
        const bool want_tex = addon_packs().empty() && addon_textures_label() == "None" &&
                              ![[NSUserDefaults standardUserDefaults] boolForKey:@"SM64DS.packOffered"];
        const bool want_voi = addon_packs(AddonKind::voices).empty() && addon_voices_dir().empty() &&
                              ![[NSUserDefaults standardUserDefaults] boolForKey:@"SM64DS.voicesOffered"];
        if (!batch && g_opt.shot.empty() && (want_tex || want_voi)) {
            if (want_tex) [[NSUserDefaults standardUserDefaults] setBool:YES forKey:@"SM64DS.packOffered"];
            if (want_voi) [[NSUserDefaults standardUserDefaults] setBool:YES forKey:@"SM64DS.voicesOffered"];
            [NSApplication sharedApplication];
            NSAlert *al = [[NSAlert alloc] init];
            al.messageText = want_tex && want_voi ? L("Get the HD packs (recommended)")
                           : want_tex ? L("Get the HD Texture Pack (recommended)") : L("Get the HD Voice Pack (recommended)");
            al.informativeText = want_tex && want_voi
                ? L("SM64DS DX looks and sounds its best with two free add-ons: the HD Texture Pack (redrawn textures, menus and lettering) and the HD Voice Pack (every voice clip at full quality). Download them from GameBanana, then install the .zip files here, or later from the menu: Add-ons.")
                : want_tex ? L("SM64DS DX looks its best with the free HD Texture Pack: redrawn textures, menus and lettering. Download it from GameBanana, then install the .zip here, or later from the menu: Add-ons.")
                           : L("The free HD Voice Pack plays every voice clip at full quality. Download it from GameBanana, then install the .zip here, or later from the menu: Add-ons.");
            [al addButtonWithTitle:L("Open GameBanana")];
            [al addButtonWithTitle:L("Install Downloaded Packs…")];
            [al addButtonWithTitle:L("Not Now")];
            NSModalResponse r = [al runModal];
            if (r == NSAlertFirstButtonReturn) {   // the download pages in the web browser, then a wait for the downloads
                const std::string t = addon_page(AddonKind::textures), v = addon_page(AddonKind::voices);
                if (want_tex) [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@(t.c_str())]];
                if (want_voi && (!want_tex || v != t)) [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@(v.c_str())]];
                NSAlert *wait = [[NSAlert alloc] init];
                wait.messageText = L("When the downloads have finished");
                wait.informativeText = L("Choose the downloaded .zip files to install them. You can also do it later from the menu: Add-ons -> Install pack.");
                [wait addButtonWithTitle:L("Install Downloaded Packs…")];
                [wait addButtonWithTitle:L("Later")];
                r = [wait runModal] == NSAlertFirstButtonReturn ? NSAlertSecondButtonReturn : NSAlertThirdButtonReturn;
            }
            if (r == NSAlertSecondButtonReturn) {
                NSOpenPanel *panel = [NSOpenPanel openPanel];
                panel.message = L("Choose the downloaded packs (.zip)");
                panel.allowedContentTypes = @[UTTypeZIP, UTTypeFolder];
                panel.canChooseDirectories = YES;
                panel.allowsMultipleSelection = YES;
                panel.directoryURL = [[NSFileManager defaultManager] URLsForDirectory:NSDownloadsDirectory inDomains:NSUserDomainMask].firstObject;
                if ([panel runModal] == NSModalResponseOK) {
                    int ok = 0;
                    std::string failed;
                    for (NSURL *u in panel.URLs) {
                        std::string id;
                        AddonKind kind = AddonKind::textures;
                        const std::string why = addon_install(u.path.fileSystemRepresentation, &id, &kind);
                        if (why.empty()) { addon_set_active(id, kind); ++ok; }
                        else if (failed.empty()) failed = why;
                    }
                    if (ok) addon_refresh();
                    NSAlert *done = [[NSAlert alloc] init];
                    done.messageText = failed.empty() ? (ok > 1 ? L("Packs installed") : L("Pack installed")) : L("The pack could not be installed");
                    done.informativeText = failed.empty() ? L("It is in use from now on.") : L(failed.c_str());
                    [done runModal];
                }
            }
        }
        // A build to share (no project path compiled in): the save lives in Application Support,
        // beside the add-ons -- the project build keeps its build/sm64ds.sav
        if (!std::getenv("SM64DS_SAVE") && std::string(SM64DS_REPO_ROOT).empty()) {
            const std::string dir = addon_root();
            [[NSFileManager defaultManager] createDirectoryAtPath:@(dir.c_str()) withIntermediateDirectories:YES attributes:nil error:nil];
            setenv("SM64DS_SAVE", (dir + "/sm64ds.sav").c_str(), 1);
        }
        netlink_set_batch(batch);
        if (g_opt.vs_host && !netlink_host(g_opt.vs_port, "Super Mario 64 DS")) return 1;
        if (!g_opt.vs_join.empty() && !netlink_join(g_opt.vs_join.c_str(), g_opt.vs_player)) return 1;
        if (batch && netlink_role() == NET_CHILD) {   // a test run: wait for the host's start, then run
            const NetChildState st = netlink_child_wait(std::getenv("SM64DS_LINK_JOIN_MS") ? std::atoi(std::getenv("SM64DS_LINK_JOIN_MS")) : 120000);
            if (st != NET_CHILD_BOOT) { std::fprintf(stderr, "sm64ds: VS: the host never started (state %d)\n", (int)st); return 1; }
        }
        atexit([] { netlink_leave(); });
        // the live window: the loading window (logo and bar) up at once -- it had been nothing for seconds after the icon
        // was clicked, the packs loading; mac_app_run fills it in
        if (!batch && g_opt.shot.empty() && g_opt.frames == 0) mac_loading_begin();
        static TestClock test_clock;
        const char *live_test = std::getenv("SM64DS_LIVE_TEST");
        if (live_test) plat::set_clock(&test_clock);   // (before the threads start)
        if (!game_start()) return 1;
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        gpu_guard_start();

        // (--frames alone is a test run too: without a picture asked for it opened the live window, which ignores the
        //  scripted presses and frame count -- runs sat at the VS course select until killed, on screen)
        if (g_opt.shot.empty() && g_opt.frames > 0) g_opt.shot = "/tmp/sm64ds_batch.png";
        if (!g_opt.shot.empty()) {   // batch: N frames, one picture
            // debugging: SM64DS_SHOT_HDR -- drawn as the live window draws (half float, extended
            // range); the picture clipped to white, and how much went past white reported
            GameRenderer *r = [[GameRenderer alloc] initWithDevice:device
                                                            format:std::getenv("SM64DS_SHOT_HDR") ? MTLPixelFormatRGBA16Float : MTLPixelFormatBGRA8Unorm];
            r->_draw_w = g_opt.width; r->_draw_h = g_opt.height;   // (the picture's size from the start, as a window's)
            [r startTurns];
            if (live_test) return run_live_test(r, test_clock, (unsigned)std::atoi(live_test));
            MacBatchHost host(r);
            return run_batch(host);
        }

        return mac_app_run(device);   // the live window (platform/apple/mac_app.mm)
    }
    return 0;
}
