// Game controllers on the Mac (platform/platform.h): GameController's controllers as handles, their controls read into
// plat::PadState, and the Nintendo pads' Home and Capture from their own HID reports (IOKit).
#import <GameController/GameController.h>
#import <IOKit/hid/IOHIDManager.h>
#import <objc/message.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "platform/nintendo_reports.h"
#include "platform/platform.h"

void rumble_play(GCController *c, int kind, float s);   // (platform/apple/rumble.mm: kept apart -- CoreHaptics' header won't build beside AVFoundation's)

namespace {
// The handles: each controller seen gets the next number, held weakly (as __weak pointers were) -- a
// controller the system lets go of reads as gone, its number never given again
struct Entry { plat::Pad id; __weak GCController *c; };
std::mutex g_mu;
std::vector<Entry> g_entries;
plat::Pad g_next = 1;
plat::Pad id_of(GCController *c) {
    if (!c) return 0;
    std::lock_guard<std::mutex> lk(g_mu);
    for (const Entry &e : g_entries) if (e.c == c) return e.id;
    for (size_t i = 0; i < g_entries.size();) {   // (the let-go ones out)
        if (!g_entries[i].c) g_entries.erase(g_entries.begin() + (long)i);
        else ++i;
    }
    g_entries.push_back({g_next, c});
    return g_next++;
}
GCController *ctl(plat::Pad p) {
    if (!p) return nil;
    std::lock_guard<std::mutex> lk(g_mu);
    for (const Entry &e : g_entries) if (e.id == p) return e.c;
    return nil;
}
GCControllerButtonInput *button(GCExtendedGamepad *g, plat::PadButton b) {
    switch (b) {
    case plat::pb_a: return g.buttonA;
    case plat::pb_b: return g.buttonB;
    case plat::pb_x: return g.buttonX;
    case plat::pb_y: return g.buttonY;
    case plat::pb_l: return g.leftShoulder;
    case plat::pb_r: return g.rightShoulder;
    case plat::pb_menu: return g.buttonMenu;
    case plat::pb_options: return g.buttonOptions;
    case plat::pb_home: return g.buttonHome;
    case plat::pb_up: return g.dpad.up;
    case plat::pb_down: return g.dpad.down;
    case plat::pb_left: return g.dpad.left;
    case plat::pb_right: return g.dpad.right;
    case plat::pb_zl: return g.leftTrigger;
    case plat::pb_zr: return g.rightTrigger;
    case plat::pb_lstick: return g.leftThumbstickButton;
    case plat::pb_rstick: return g.rightThumbstickButton;
    default: return nil;
    }
}
}  // namespace

namespace plat {

std::vector<Pad> pads() {
    if (test_pads_on()) return test_pads_list();
    std::vector<Pad> out;
    for (GCController *c in GCController.controllers)
        if (c.extendedGamepad) out.push_back(id_of(c));
    return out;
}
Pad current_pad() {
    if (test_pads_on()) { const std::vector<Pad> t = test_pads_list(); return t.empty() ? 0 : t[0]; }
    return GCController.current.extendedGamepad ? id_of(GCController.current) : 0;
}
bool pad_live(Pad p) { return test_pad(p) || ctl(p) != nil; }
bool pad_gamepad(Pad p) { return test_pad(p) || ctl(p).extendedGamepad != nil; }
bool pad_listed(Pad p) {
    if (test_pads_on()) return test_pad_listed(p);
    GCController *c = ctl(p);
    return c && [GCController.controllers containsObject:c] && c.extendedGamepad;
}

bool pad_state(Pad p, PadState &s) {
    if (test_pad(p)) return test_pad_state(p, s);
    s = PadState{};
    GCController *c = ctl(p);
    GCExtendedGamepad *g = c.extendedGamepad;
    if (!g) return false;
    for (int b = 0; b < pb_count; ++b) s.pressed[b] = button(g, (PadButton)b).pressed;
    s.lx = g.leftThumbstick.xAxis.value; s.ly = g.leftThumbstick.yAxis.value;
    s.rx = g.rightThumbstick.xAxis.value; s.ry = g.rightThumbstick.yAxis.value;
    s.lt = g.leftTrigger.value; s.rt = g.rightTrigger.value;
    s.has_home = g.buttonHome != nil;
    for (NSString *name in c.physicalInputProfile.buttons) {
        if (!c.physicalInputProfile.buttons[name].pressed) continue;
        s.any = true;
        NSString *l = name.lowercaseString;
        if ([l containsString:@"home"] || [l containsString:@"guide"] || [l containsString:@"logo"]) s.named_home = true;
        if ([l containsString:@"share"] || [l containsString:@"capture"] || [l containsString:@"screenshot"] ||
            [l containsString:@"star"] || [l containsString:@"create"])
            s.named_star = true;
    }
    return true;
}

std::string pad_vendor(Pad p, const char *none) {
    if (test_pad(p)) return test_pad_vendor(p);
    NSString *v = ctl(p).vendorName;
    return v ? std::string(v.UTF8String) : std::string(none);
}
std::string pad_kind(Pad p) {
    if (test_pad(p)) return test_pad_vendor(p) + " test";
    GCController *c = ctl(p);
    return [NSString stringWithFormat:@"%@ %@", c.vendorName ?: @"", c.productCategory ?: @""].UTF8String;
}
// The system's own id for the controller, the one its Game Controllers settings go by. The public headers have none, so
// it is asked for by name: a macOS without it gives "" and the controller shares its kind's set-up
std::string pad_id(Pad p) {
    if (test_pad(p)) return test_pad_id(p);
    GCController *c = ctl(p);
    const SEL sel = NSSelectorFromString(@"persistentIdentifier");
    if (!c || ![c respondsToSelector:sel]) return "";
    id v = ((id (*)(id, SEL))objc_msgSend)(c, sel);
    return v ? [v description].UTF8String ?: "" : "";
}
void pad_set_light(Pad p, int player) {
    GCController *c = ctl(p);
    if (c && c.playerIndex != (GCControllerPlayerIndex)player) c.playerIndex = (GCControllerPlayerIndex)player;
}
std::string pad_symbol(Pad p, PadButton b) {
    GCExtendedGamepad *g = ctl(p).extendedGamepad;
    if (!g) return "";
    NSString *n = nil;
    if (@available(macOS 11.0, *)) n = button(g, b).sfSymbolsName;
    return n.UTF8String ?: "";
}
std::vector<std::string> pad_button_names(Pad p, bool held_only) {
    std::vector<std::string> out;
    GCController *c = ctl(p);
    for (NSString *name in c.physicalInputProfile.buttons)
        if (!held_only || c.physicalInputProfile.buttons[name].pressed) out.push_back(name.UTF8String);
    return out;
}
bool pad_has_gyro(Pad p) {
    GCController *c = ctl(p);
    return c.motion && c.motion.hasRotationRate;
}
bool pad_rotation(Pad p, double &wx, double &wy) {
    GCMotion *m = ctl(p).motion;
    if (!m) return false;
    if (m.sensorsRequireManualActivation && !m.sensorsActive) m.sensorsActive = YES;
    if (!m.hasRotationRate) return false;
    const GCRotationRate w = m.rotationRate;   // radians / second
    wx = w.x;
    wy = w.y;
    return true;
}
// Home opens the in-game menu; macOS would take Home for its own overlay, so the game asks for it
void pad_claim_home(Pad p) {
    GCExtendedGamepad *g = ctl(p).extendedGamepad;
    if (!g) return;
    if (@available(macOS 11.3, *)) {
        // SM64DS_HOME=always (testing): ask for Home's presses alongside the system's own use of it
        // instead of taking it from the system (which this macOS no longer seems to honour)
        static const bool always = std::getenv("SM64DS_HOME") && std::strcmp(std::getenv("SM64DS_HOME"), "always") == 0;
        const GCSystemGestureState want = always ? GCSystemGestureStateAlwaysReceive : GCSystemGestureStateDisabled;
        if (g.buttonHome && g.buttonHome.preferredSystemGestureState != want) {
            g.buttonHome.preferredSystemGestureState = want;
            std::fprintf(stderr, "sm64ds: asked for the Home button (%s)\n", always ? "always receive" : "disabled");
        }
        static NSHashTable<GCControllerButtonInput *> *hooked = [NSHashTable weakObjectsHashTable];
        if (g.buttonHome && ![hooked containsObject:g.buttonHome]) {   // every change the game is told of (logged)
            [hooked addObject:g.buttonHome];
            std::fprintf(stderr, "sm64ds: Home button: the system's gesture setting %ld\n", (long)g.buttonHome.preferredSystemGestureState);
            g.buttonHome.pressedChangedHandler = ^(GCControllerButtonInput *, float, BOOL pressed) {
                std::fprintf(stderr, "sm64ds: Home %s\n", pressed ? "pressed" : "released");
            };
        }
    }
}
void pad_rumble(Pad p, int kind, float strength) { rumble_play(ctl(p), kind, strength); }

}  // namespace plat

// A Nintendo pad's Home and Capture (Switch Pro Controller, Joy-Con): macOS keeps Home for
// itself on the GameController path whatever the app asks (buttonHome.preferredSystemGestureState =
// disabled is accepted, and still no press arrives -- traced with a Pro Controller: A came
// through, Home never did, by buttonHome or by name). The pad's reports reach a HID reader alongside
// GameController's: the standard full report (0x30, also in subcommand replies 0x21) has Home at bit 4
// of its shared-buttons byte (byte 4, the report's id first) and Capture at bit 5; the simple report
// (0x3F) at byte 2. The user's Switch ports read Home this way. Pro Controller 0x2009, Joy-Con (R)
// 0x2007 (L 0x2006: Capture), the Switch 2 Pro Controller 0x2069.
namespace {
std::atomic<bool> g_heard{true};     // the game's window can be seen (pads_window_seen)
void hid_report(void *, IOReturn, void *sender, IOHIDReportType, uint32_t, uint8_t *r, CFIndex n) {
    if (static const bool ht = std::getenv("SM64DS_HID_TRACE") != nullptr; ht && n > 0) {   // debugging: reports by device and id, a second at a time
        static std::unordered_map<std::string, int> counts;
        static double t0 = plat::now();
        char key[64];
        std::snprintf(key, sizeof key, "%p/%02x", sender, r[0]);
        ++counts[key];
        if (plat::now() - t0 > 1.0) {
            std::fprintf(stderr, "hid reports:");
            for (auto &[k, v] : counts) std::fprintf(stderr, " %s x%d", k.c_str(), v);
            std::fprintf(stderr, " | GC controllers %lu\n", (unsigned long)GCController.controllers.count);
            counts.clear();
            t0 = plat::now();
        }
    }
    plat::nintendo_report((uintptr_t)sender, r, (long)n, plat::now());
}
bool nintendo(GCController *c) {
    const std::string k = [NSString stringWithFormat:@"%@ %@", c.vendorName ?: @"", c.productCategory ?: @""].UTF8String;
    for (const char *n : {"Pro Controller", "Joy-Con", "Switch", "Nintendo"}) if (k.find(n) != std::string::npos) return true;
    return false;
}
}  // namespace

namespace plat {
void hid_start() {
    static IOHIDManagerRef mgr;
    if (mgr) return;
    mgr = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    NSMutableArray *match = [NSMutableArray array];
    for (int pid : {0x2009, 0x2006, 0x2007, 0x2069})
        [match addObject:@{@kIOHIDVendorIDKey: @0x057E, @kIOHIDProductIDKey: @(pid)}];
    IOHIDManagerSetDeviceMatchingMultiple(mgr, (__bridge CFArrayRef)match);
    IOHIDManagerRegisterInputReportCallback(mgr, hid_report, nullptr);
    IOHIDManagerScheduleWithRunLoop(mgr, CFRunLoopGetMain(), kCFRunLoopDefaultMode);
    const IOReturn rc = IOHIDManagerOpen(mgr, kIOHIDOptionsTypeNone);
    std::fprintf(stderr, "sm64ds: Nintendo pads' Home from their HID reports: %s (0x%x)\n", rc == kIOReturnSuccess ? "listening" : "cannot open", rc);
}
HidButtons hid_buttons(Pad p) {
    if (test_pads_on() || !g_heard) return {};
    std::vector<NintendoPad> all;
    bool ours = !p;
    for (GCController *c in GCController.controllers) {
        if (!c.extendedGamepad || !nintendo(c)) continue;
        NintendoPad n{id_of(c), false};
        for (int b = 0; b < pb_count && !n.pressed; ++b)
            n.pressed = b != pb_home && b != pb_zl && b != pb_zr && button(c.extendedGamepad, (PadButton)b).pressed;
        ours |= n.pad == p;
        all.push_back(n);
    }
    if (!ours) return {};   // (another make: its Home and Star are the platform's)
    nintendo_match(all, now());
    return nintendo_buttons(p, now());
}

// macOS hands a controller's input to the app in front alone unless asked: with the game on one screen and
// another app clicked on the other, the sticks and buttons went dead (Home and Capture, from the pad's own
// reports, still worked). Asked for while the game's window can be seen; hidden or minimised, the pad is left alone
void pads_window_seen(bool seen) {
    g_heard = seen;
    if (@available(macOS 11.3, *)) GCController.shouldMonitorBackgroundEvents = seen;
}
}  // namespace plat
