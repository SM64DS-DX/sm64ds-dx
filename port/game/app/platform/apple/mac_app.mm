// The Mac app shell: the window's view (GameView: keys and the mouse as the stylus), the app delegate and the menu bar,
// the game's timer (startClock) and the Add-ons tab's panels: GameRenderer (App); and the live window itself
// (mac_app_run).
#include "platform/apple/mac_app.h"
#include "core/session/vs_flow.h"
#include "core/input/remap.h"
#include <mach-o/getsect.h>
#include <mach-o/ldsyms.h>

// ---- The loading window: up the moment the app starts, before the game and its packs load (the 2D
// packs take seconds); the bar fills by the time the last start took (SM64DS.loadSeconds), held short of the end until
// the load is done. The logo is in the binary (__TEXT,__logo: platform/apple/loading_logo.png) -- the app has no
// Resources folder
@interface LoadingView : NSView
@property double progress;
@end
@implementation LoadingView {
    NSImage *_logo;
}
- (instancetype)initWithFrame:(NSRect)f {
    if ((self = [super initWithFrame:f])) {
        unsigned long size = 0;
        const uint8_t *b = getsectiondata(&_mh_execute_header, "__TEXT", "__logo", &size);
        if (b && size) _logo = [[NSImage alloc] initWithData:[NSData dataWithBytesNoCopy:(void *)b length:size freeWhenDone:NO]];
    }
    return self;
}
- (BOOL)isOpaque { return YES; }
- (void)drawRect:(NSRect)dirty {
    (void)dirty;
    const NSRect b = self.bounds;
    [[NSColor colorWithSRGBRed:0.08 green:0.08 blue:0.09 alpha:1] setFill];   // (the game window's own clear colour)
    NSRectFill(b);
    const CGFloat W = b.size.width, H = b.size.height;
    CGFloat lw = std::min(W * 0.62, H * 0.5 * (_logo ? _logo.size.width / _logo.size.height : 2.5));
    const CGFloat lh = _logo ? lw * _logo.size.height / _logo.size.width : 0;
    const CGFloat bw = std::min(W * 0.4, lw * 0.75), bh = std::max(8.0, H * 0.014), gap = H * 0.06;
    const CGFloat top = (H + lh + gap + bh) / 2;   // (logo and bar centred together)
    if (_logo) [_logo drawInRect:NSMakeRect((W - lw) / 2, top - lh, lw, lh) fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1];
    const NSRect track = NSMakeRect((W - bw) / 2, top - lh - gap - bh, bw, bh);
    [[NSColor colorWithSRGBRed:1 green:1 blue:1 alpha:0.14] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:track xRadius:bh / 2 yRadius:bh / 2] fill];
    const double p = std::clamp(self.progress, 0.0, 1.0);
    if (p > 0) {
        NSRect fill = track;
        fill.size.width = std::max(bh, bw * p);
        [[NSColor colorWithSRGBRed:0.98 green:0.78 blue:0.16 alpha:1] setFill];   // (the HUD's star gold)
        [[NSBezierPath bezierPathWithRoundedRect:fill xRadius:bh / 2 yRadius:bh / 2] fill];
    }
}
@end

static NSWindow *g_load_win;
static LoadingView *g_load_view;
static double g_load_t0, g_load_expect;
static void loading_tick() {
    if (!g_load_view) return;
    const double t = (plat::now() - g_load_t0) / std::max(0.5, g_load_expect);
    g_load_view.progress = 0.95 * (1.0 - std::exp(-2.2 * t)) / (1.0 - std::exp(-2.2));   // (eased: near 95% at the
    g_load_view.progress = std::min(g_load_view.progress, 0.97);                        //  last start's time, then creeps)
    g_load_view.needsDisplay = YES;
}
// (SM64DS_LOADING_SHOT=file: the loading window's picture written to file once the bar is a third along -- a check
//  with no screen recording)
static void loading_shot() {
    static const char *path = std::getenv("SM64DS_LOADING_SHOT");
    static bool shot;
    if (!path || shot || !g_load_view || g_load_view.progress < 0.33) return;
    shot = true;
    NSBitmapImageRep *rep = [g_load_view bitmapImageRepForCachingDisplayInRect:g_load_view.bounds];
    [g_load_view cacheDisplayInRect:g_load_view.bounds toBitmapImageRep:rep];
    [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@(path) atomically:YES];
}
static void loading_pump(double seconds) {   // (the window shown and the bar moved: events handled meanwhile)
    const double until = plat::now() + seconds;
    do {
        loading_tick();
        loading_shot();
        if (NSEvent *e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:[NSDate dateWithTimeIntervalSinceNow:1.0 / 60]
                                               inMode:NSDefaultRunLoopMode dequeue:YES])
            [NSApp sendEvent:e];
        [g_load_win displayIfNeeded];
    } while (plat::now() < until);
}

void mac_loading_begin() {
    g_load_t0 = plat::now();
    const double last = [[NSUserDefaults standardUserDefaults] doubleForKey:@"SM64DS.loadSeconds"];
    g_load_expect = last > 0.3 ? last : 4.0;
    NSApplication *app = [NSApplication sharedApplication];
    [app setActivationPolicy:NSApplicationActivationPolicyRegular];
    [app finishLaunching];
    const NSRect frame = NSMakeRect(0, 0, 1024, 768);
    g_load_win = [[NSWindow alloc] initWithContentRect:frame
                                             styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                                       NSWindowStyleMaskResizable | NSWindowStyleMaskMiniaturizable
                                               backing:NSBackingStoreBuffered defer:NO];
    g_load_win.title = @"SM64DS DX";
    g_load_win.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
    g_load_win.releasedWhenClosed = NO;
    g_load_view = [[LoadingView alloc] initWithFrame:frame];
    g_load_win.contentView = g_load_view;
    [g_load_win center];
    [g_load_win makeKeyAndOrderFront:nil];
    [app activateIgnoringOtherApps:YES];
    if (g_set.fullscreen && !g_opt.windowed) [g_load_win toggleFullScreen:nil];   // (full screen from the loading window on)
    loading_pump(0.05);
}

@implementation GameRenderer (App)

// The Add-ons tab's actions: install a pack from its .zip, remove the chosen one (to the Trash),
// show the folder. A pack installed or chosen is used from the next start.
- (void)runAddonAction:(const std::string &)k {
    auto tell = [](NSString *title, NSString *text) {
        NSAlert *al = [[NSAlert alloc] init];
        al.messageText = title;
        al.informativeText = text;
        [al runModal];
    };
    if (k == "addon_install") {
        NSOpenPanel *panel = [NSOpenPanel openPanel];
        panel.message = L("Choose a texture pack or voice pack (.zip)");
        panel.allowedContentTypes = @[UTTypeZIP, UTTypeFolder];
        panel.canChooseDirectories = YES;
        if ([panel runModal] != NSModalResponseOK) return;
        std::string id;
        AddonKind kind = AddonKind::textures;
        const std::string why = addon_install(panel.URL.path.fileSystemRepresentation, &id, &kind);
        if (!why.empty()) { tell(L("The pack could not be installed"), L(why.c_str())); return; }
        addon_set_active(id, kind);
        settings_refresh_packs();
        if (kind == AddonKind::voices) {
            audio_load_voices(false);
            tell(L("Voice pack installed"), L("It is chosen in Add-ons, and is used from now on."));
        } else {
            tell(L("Texture pack installed"), L("It is chosen in Add-ons, and is used when the game starts again."));
        }
    } else if (k == "addon_remove") {
        const auto &ids = settings_pack_ids();
        const std::string id = g_set.pack >= 0 && g_set.pack < (int)ids.size() ? ids[(size_t)g_set.pack] : "none";
        if (id == "none") { tell(L("No texture pack chosen"), L("Choose the pack to remove in the Texture pack row first.")); return; }
        NSAlert *al = [[NSAlert alloc] init];
        al.messageText = [NSString stringWithFormat:L("Remove the texture pack %s?"), id.c_str()];
        al.informativeText = L("It is moved to the Trash (you can put it back from there). The game keeps using it until it starts again.");
        [al addButtonWithTitle:L("Move to Trash")];
        [al addButtonWithTitle:L("Cancel")];
        if ([al runModal] != NSAlertFirstButtonReturn) return;
        if (!addon_remove(id)) { tell(L("The texture pack could not be removed"), @""); return; }
        if (addon_active_id() == id) addon_set_active("");
        settings_refresh_packs();
    } else if (k == "addon_remove_voices") {
        const auto &ids = settings_voice_pack_ids();
        const std::string id = g_set.voice_pack >= 0 && g_set.voice_pack < (int)ids.size() ? ids[(size_t)g_set.voice_pack] : "none";
        if (id == "none" || id.empty()) { tell(L("No voice pack chosen"), L("Choose the pack to remove in the Voice pack row first.")); return; }
        NSAlert *al = [[NSAlert alloc] init];
        al.messageText = [NSString stringWithFormat:L("Remove the voice pack %s?"), id.c_str()];
        al.informativeText = L("It is moved to the Trash (you can put it back from there). The game's own voices play from now on.");
        [al addButtonWithTitle:L("Move to Trash")];
        [al addButtonWithTitle:L("Cancel")];
        if ([al runModal] != NSAlertFirstButtonReturn) return;
        if (!addon_remove(id)) { tell(L("The voice pack could not be removed"), @""); return; }
        if (addon_active_id(AddonKind::voices) == id) addon_set_active("", AddonKind::voices);
        settings_refresh_packs();
        audio_load_voices(false);
    } else if (k == "addon_get") {   // the packs' download pages, in the web browser
        // (when a newer one goes with this version, that one's alone)
        const std::string t = addon_page(AddonKind::textures), v = addon_page(AddonKind::voices);
        const bool tex = !addon_news(AddonKind::textures).want.empty(), voi = !addon_news(AddonKind::voices).want.empty();
        if (tex || !voi) [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@(t.c_str())]];
        if (v != t && (voi || !tex)) [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@(v.c_str())]];
    } else if (k == "addon_folder") {
        NSString *dir = [@(addon_root().c_str()) stringByAppendingPathComponent:@"packs"];
        [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
        [[NSWorkspace sharedWorkspace] openURL:[NSURL fileURLWithPath:dir]];
    }
}

- (void)startClock {
    static dispatch_source_t timer;
    timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    const uint64_t period = static_cast<uint64_t>(1e9 / (DS_HZ * 2));   // half a frame: steps land on time
    dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, period), period, period / 8);
    __weak GameRenderer *weak = self;
    dispatch_source_set_event_handler(timer, ^{ [weak tick]; });
    dispatch_resume(timer);
    // keep App Nap and timer coalescing off the game while it runs in the background
    static id activity;
    activity = [[NSProcessInfo processInfo]
        beginActivityWithOptions:NSActivityUserInitiated | NSActivityLatencyCritical
                          reason:@"running the game and its sound"];
}

@end

// ---- the window ---------------------------------------------------------------------
@interface GameView : MTKView
@property(nonatomic, weak) GameRenderer *renderer;
@end

@implementation GameView {
    bool _looking;    // (a drag that turns the camera: session::Input::mouse_look)
    bool _on_arrow;   // (a click that began on the VS course select's arrows: no stylus till it is let go)
}
- (BOOL)acceptsFirstResponder { return YES; }

static uint32_t button_for(unsigned short code, NSString *chars) {
    switch (code) {   // the arrows: the d-pad, fixed
    case 123: return BTN_LEFT;
    case 124: return BTN_RIGHT;
    case 125: return BTN_DOWN;
    case 126: return BTN_UP;
    }
    // the rest by the player's keys (Controls -> Change buttons -> Keyboard; by default X Z S A Q W, Return, Delete)
    const unichar c = chars.length ? [chars characterAtIndex:0] : 0;
    return remap::key_bits(code, c);
}

// A shortcut key: the same as changing that row in the menu.
static void set_setting(const char *key, int value) {
    for (SettingTab &t : settings_tabs())
        for (SettingRow &r : t.rows)
            if (std::string(r.key) == key) {
                *r.value = value;
                settings_changed(key);
            }
}

- (void)keyDown:(NSEvent *)e {
    GameRenderer *r = self.renderer;
    [r renderWait];   // (a key can open the menu, change the layout or a setting)
    if (e.modifierFlags & NSEventModifierFlagCommand) { [super keyDown:e]; return; }
    const unichar c = e.charactersIgnoringModifiers.length ? [e.charactersIgnoringModifiers characterAtIndex:0] : 0;
    if (vs_choice_open()) {   // the VS choice board has the keyboard: arrows, Return / Space / X choose, Escape / Z practice
        if (e.keyCode == 126) session::vs_board_step(0, -1);
        else if (e.keyCode == 125) session::vs_board_step(0, 1);
        else if (e.keyCode == 123) session::vs_board_step(-1, 0);
        else if (e.keyCode == 124) session::vs_board_step(1, 0);
        else if (!e.isARepeat && (e.keyCode == 36 || e.keyCode == 49 || c == 'x' || c == 'X')) [r vsApply:session::vs_board_confirm() batch:false];
        else if (!e.isARepeat && (e.keyCode == 53 || c == 'z' || c == 'Z')) [r vsApply:session::vs_board_cancel() batch:false];
        return;
    }
    if (menu_capturing_key()) {   // Controls -> Change buttons: the next key is the one (Escape cancels; the arrows stay the d-pad)
        if (e.isARepeat) return;
        if (e.keyCode == 53) menu_capture_cancel();
        else if (e.keyCode < 123 || e.keyCode > 126) menu_key_captured(e.keyCode, c, e.charactersIgnoringModifiers.UTF8String);
        return;
    }
    if (e.keyCode == 53 && !e.isARepeat) { menu_toggle(); return; }   // Escape: the menu
    if ((c == '*' || e.keyCode == 67) && !e.isARepeat) { [r toggleFreeze]; return; }   // * (or the keypad's): freeze for a screenshot
    if (menu_open()) {                                                // the menu has the keyboard
        switch (e.keyCode) {
        case 126: menu_action(MenuAction::Up); return;
        case 125: menu_action(MenuAction::Down); return;
        case 123: menu_action(MenuAction::Left); return;
        case 124: menu_action(MenuAction::Right); return;
        case 36: case 49: menu_action(MenuAction::Next); return;      // Return, Space
        case 48: menu_action(e.modifierFlags & NSEventModifierFlagShift ? MenuAction::TabPrev : MenuAction::TabNext); return;
        }
        if (c == 'q' || c == 'Q') menu_action(MenuAction::TabPrev);
        else if (c == 'e' || c == 'E') menu_action(MenuAction::TabNext);
        return;
    }
    if (const uint32_t b = button_for(e.keyCode, e.charactersIgnoringModifiers)) { r->_in.keys |= b; return; }
    if (e.isARepeat) return;
    if (e.keyCode == 49) { [r mousePress]; return; }   // Space: PRESS START, as a click
    if (c >= '1' && c <= '5') set_setting("layout", c - '0');
    else if (e.keyCode == 48) { if (![r splitShown]) set_setting("swap", !g_set.swap); }   // Tab (split screen: nothing to swap)
    else if (c == 'p' || c == 'P') r.corner = (r.corner + 1) & 3;
    else if ((c == 'j' || c == 'J') && std::getenv("SM64DS_CRACK_RING")) g_crack_dump = true;   // (debugging: the crack ring written)
    else if (c == 'h' || c == 'H') set_setting("resolution", g_set.resolution ? 0 : 5);
    else if (c == 'f' || c == 'F') set_setting("texfilter", !g_set.texfilter);
    else if (c == 't' || c == 'T') set_setting("texpack", !g_set.texpack);
    else if (c == 'm' || c == 'M') set_setting("materials", !g_set.materials);
    else if (c == 'k' || c == 'K') set_setting("spatial", (g_set.spatial + 1) % 3);   // follow / always / never
    else if (c == 'v' || c == 'V') set_setting("reverb", !g_set.reverb);
    else if (c == 'g' || c == 'G') set_setting("framerate", (g_set.framerate + 1) % 6);
    else if (c == 'r' || c == 'R') set_setting("shadows", g_set.shadows == 0 ? 3 : g_set.shadows == 3 ? 1 : 0);   // (the menu's order)
    else if (c == 'b' || c == 'B') set_setting("bloom", (g_set.bloom + 1) % 3);
    else if (c == 'y' || c == 'Y') set_setting("widescreen", !g_set.widescreen);
}
- (void)keyUp:(NSEvent *)e {
    if (const uint32_t b = button_for(e.keyCode, e.charactersIgnoringModifiers)) self.renderer->_in.keys &= ~b;
}
- (void)flagsChanged:(NSEvent *)e {   // Right Shift arrives here, not as a key
    if (e.keyCode == 60) {
        if (e.modifierFlags & NSEventModifierFlagShift) self.renderer->_in.keys |= BTN_SELECT;
        else self.renderer->_in.keys &= ~BTN_SELECT;
    }
}

- (void)stylus:(NSEvent *)e down:(BOOL)down {
    GameRenderer *r = self.renderer;
    const NSPoint v = [self convertPoint:e.locationInWindow fromView:nil];
    const CGFloat s = self.drawableSize.width / self.bounds.size.width;
    const NSPoint px = NSMakePoint(v.x * s, (self.bounds.size.height - v.y) * s);
    int x, y;
    if (down && [r touchAt:px width:(float)self.drawableSize.width height:(float)self.drawableSize.height x:&x y:&y]) {
        r->_in.tx = x;
        r->_in.ty = y;
        r->_in.touch = true;
    } else if (!down) {
        r->_in.touch = false;
    }
}
- (void)mouseDown:(NSEvent *)e {
    const NSPoint v = [self convertPoint:e.locationInWindow fromView:nil];
    const CGFloat s = self.drawableSize.width / self.bounds.size.width;
    [self.renderer renderWait];   // (the arrows' places are the last picture's)
    _on_arrow = false;
    if (const uint32_t b = session::vs_course_click((float)(v.x * s), (float)((self.bounds.size.height - v.y) * s))) {   // the VS course select's arrows
        self.renderer->_in.click_keys |= b;
        _on_arrow = true;
        return;
    }
    [self stylus:e down:YES];
    _looking = !self.renderer->_in.touch && [self.renderer mousePress];   // (not on the touch screen: the title's start, or a look round)
}
- (void)mouseDragged:(NSEvent *)e {
    if (_looking) self.renderer->_in.mouse_look((float)e.deltaX, (float)e.deltaY);
    else if (!_on_arrow) [self stylus:e down:YES];
}
- (void)mouseUp:(NSEvent *)e { _looking = false; [self stylus:e down:NO]; }
- (void)rightMouseDown:(NSEvent *)e { [self.renderer renderWait]; _looking = [self.renderer mousePress]; }   // (the right button: a look from anywhere)
- (void)rightMouseDragged:(NSEvent *)e { if (_looking) self.renderer->_in.mouse_look((float)e.deltaX, (float)e.deltaY); }
- (void)rightMouseUp:(NSEvent *)e { _looking = false; }
@end

@interface AppDelegate : NSObject <NSApplicationDelegate>
@property(nonatomic, weak) GameRenderer *renderer;
@end
@implementation AppDelegate
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app { return YES; }
- (void)setLayoutFrom:(NSMenuItem *)item { self.renderer.layout = (Layout)item.tag; }
- (void)swapScreens:(id)sender { if (![self.renderer splitShown]) self.renderer.swapped = !self.renderer.swapped; }
- (void)toggleFollow3D:(NSMenuItem *)item {
    self.renderer.follow3D = !self.renderer.follow3D;
    item.state = self.renderer.follow3D ? NSControlStateValueOn : NSControlStateValueOff;
}
- (void)moveInset:(id)sender { self.renderer.corner = (self.renderer.corner + 1) & 3; }
@end

static NSMenu *build_menu(AppDelegate *d) {
    NSMenu *bar = [NSMenu new];
    NSMenuItem *appItem = [NSMenuItem new];
    [bar addItem:appItem];
    NSMenu *appMenu = [NSMenu new];
    [appMenu addItemWithTitle:L("Quit SM64DS DX") action:@selector(terminate:) keyEquivalent:@"q"];
    appItem.submenu = appMenu;

    NSMenuItem *viewItem = [NSMenuItem new];
    [bar addItem:viewItem];
    NSMenu *view = [[NSMenu alloc] initWithTitle:L("View")];
    const char *names[] = {i18n::tr("Focus + Inset"), i18n::tr("Stacked"), i18n::tr("Side by Side"), i18n::tr("Single Screen")};
    for (int i = 0; i < 4; ++i) {
        NSMenuItem *it = [view addItemWithTitle:@(names[i]) action:@selector(setLayoutFrom:)
                                  keyEquivalent:[NSString stringWithFormat:@"%d", i + 1]];
        it.tag = i + 1;
        it.target = d;
    }
    [view addItem:[NSMenuItem separatorItem]];
    // Tab and P are handled by the view (a modifier-less key equivalent would
    // fire as well); the titles say so
    [view addItemWithTitle:L("Swap Screens (Tab)") action:@selector(swapScreens:) keyEquivalent:@""].target = d;
    NSMenuItem *follow = [view addItemWithTitle:L("Main Screen Follows 3D") action:@selector(toggleFollow3D:) keyEquivalent:@""];
    follow.target = d;
    follow.state = g_opt.follow_3d ? NSControlStateValueOn : NSControlStateValueOff;
    [view addItemWithTitle:L("Move Inset (P)") action:@selector(moveInset:) keyEquivalent:@""].target = d;
    [view addItem:[NSMenuItem separatorItem]];
    [view addItemWithTitle:L("Enter Full Screen") action:@selector(toggleFullScreen:) keyEquivalent:@"f"].keyEquivalentModifierMask =
        NSEventModifierFlagCommand | NSEventModifierFlagControl;
    viewItem.submenu = view;
    return bar;
}

// The live window: the sound started, the window, its view and the menu bar, full screen as the setting says, the
// game's clock, the cursor hidden in full screen, and the run loop.
int mac_app_run(id<MTLDevice> device) {
    g_rec.open();
    g_reverb_on = g_set.reverb;
    if (g_opt.audio) audio_start(g_set.spatial == 0 ? -1 : g_set.spatial == 1 ? 1 : 0);
    if (g_out) g_out->set_volume(g_set.volume / 10.0f);
    NSApplication *app = [NSApplication sharedApplication];
    [app setActivationPolicy:NSApplicationActivationPolicyRegular];
    AppDelegate *delegate = [AppDelegate new];
    app.delegate = delegate;
    if (!g_load_win) mac_loading_begin();
    NSWindow *win = g_load_win;
    const bool full_early = g_set.fullscreen && !g_opt.windowed;   // (the loading window went full screen already)
    // the renderer and its packs loaded off the main thread, the loading window's bar moving meanwhile
    __block GameRenderer *made = nil;
    static std::atomic<bool> done;
    done = false;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        made = [[GameRenderer alloc] initWithDevice:device format:MTLPixelFormatRGBA16Float];
        [made startTurns];
        done = true;
    });
    while (!done) loading_pump(1.0 / 30);
    [[NSUserDefaults standardUserDefaults] setDouble:plat::now() - g_load_t0 forKey:@"SM64DS.loadSeconds"];
    g_load_view.progress = 1.0;
    g_load_view.needsDisplay = YES;
    [win displayIfNeeded];
    const NSRect frame = win.contentView.bounds;
    GameView *view = [[GameView alloc] initWithFrame:frame device:device];
    // extended-range output: a half-float, extended-sRGB layer with EDR on,
    // so highlights past white (bloom, shine) light up an HDR display; the
    // composite clamps to white when HDR is off
    view.colorPixelFormat = MTLPixelFormatRGBA16Float;
    view.colorspace = CGColorSpaceCreateWithName(kCGColorSpaceExtendedSRGB);
    if ([view.layer isKindOfClass:[CAMetalLayer class]]) ((CAMetalLayer *)view.layer).wantsExtendedDynamicRangeContent = YES;
    view.clearColor = MTLClearColorMake(0.08, 0.08, 0.09, 1);
    view.preferredFramesPerSecond = 120;
    if (g_opt.split > 0) view.framebufferOnly = NO;   // (split screen copies the views into it)
    GameRenderer *renderer = made;   // (made for this view's format: RGBA16Float)
    if (!renderer) return 1;
    view.delegate = renderer;
    view.renderer = renderer;
    delegate.renderer = renderer;
    app.mainMenu = build_menu(delegate);
    win.contentView = view;
    g_load_view = nil;
    if (!(win.styleMask & NSWindowStyleMaskFullScreen) && !full_early) [win center];
    [win makeKeyAndOrderFront:nil];
    [win makeFirstResponder:view];
    [app activateIgnoringOtherApps:YES];
    // Full screen (Display -> Full screen): from the start, once the run loop is going; going in or
    // out by the green button or Ctrl-Cmd-F is kept as the setting, so the next start matches
    if (!g_opt.windowed) {
        for (NSNotificationName n in @[NSWindowDidEnterFullScreenNotification, NSWindowDidExitFullScreenNotification])
            [[NSNotificationCenter defaultCenter] addObserverForName:n object:win queue:nil usingBlock:^(NSNotification *) {
                const int on = (win.styleMask & NSWindowStyleMaskFullScreen) ? 1 : 0;
                if (on != g_set.fullscreen) { g_set.fullscreen = on; settings_save("fullscreen"); }
            }];
        if (g_set.fullscreen && !full_early) plat::tasks().post_main([=] { [win toggleFullScreen:nil]; });
    }
    // The controllers: heard while the window can be seen, whichever app is in front
    auto seen = [=] { plat::pads_window_seen((win.occlusionState & NSWindowOcclusionStateVisible) != 0); };
    [[NSNotificationCenter defaultCenter] addObserverForName:NSWindowDidChangeOcclusionStateNotification object:win queue:nil
                                                 usingBlock:^(NSNotification *) { seen(); }];
    seen();
    static GameRenderer *keep = renderer;   // the view holds its delegate weakly
    (void)keep;
    [renderer startClock];
    // Full screen: the cursor hidden once the mouse has been still (no move, click or drag) for
    // 3 seconds -- until it moves again. (Keys and the controller do not count: playing, it stays
    // hidden.)
    [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *) {
        if (!(win.styleMask & NSWindowStyleMaskFullScreen) || !NSApp.isActive) return;
        const CGEventSourceStateID src = kCGEventSourceStateCombinedSessionState;
        const double still = std::min({CGEventSourceSecondsSinceLastEventType(src, kCGEventMouseMoved),
                                       CGEventSourceSecondsSinceLastEventType(src, kCGEventLeftMouseDown),
                                       CGEventSourceSecondsSinceLastEventType(src, kCGEventLeftMouseDragged),
                                       CGEventSourceSecondsSinceLastEventType(src, kCGEventRightMouseDown),
                                       CGEventSourceSecondsSinceLastEventType(src, kCGEventScrollWheel)});
        if (still >= 3.0) [NSCursor setHiddenUntilMouseMoves:YES];
    }];
    g_settings_changed = [](const char *key) { [keep settingChanged:key]; };
    [app run];
    return 0;
}
