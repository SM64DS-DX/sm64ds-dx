// Native frame rates: the sub-steps between DS steps (60, 90 or 120 fps), DS-exact's held sub-steps, which processes
// run in sub-steps (sm64ds_native_hold), their share of a DS step (sm64ds_native_part, _rate, _factor), and the
// effects' clock. Owns g_hud_time.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "runtime.h"
#include "split_view.h"   // (game_cam's settings, read-only: rt/split_view.cpp)
#include "native.h"

using rt::g_frames;   // the runtime's clock (read-only)
using rt::g_native;   // split_view's game_cam sets it (read-only here)
using rt::g_view_pass; using rt::g_sub_refresh;   // core's game_vs_view and game_subframe set them (read-only here)

static double g_hud_time;            // seconds of game time (sm64ds_native_tick: a step's length), the effects' clock
// Native frame rates (Display -> Frame rate: 60, 90 or 120 fps native). A course updates once every
// 2 screen refreshes of the DS (data_0208ee44); natively it updates every refresh, the host running
// the refreshes at 30 x N a second (N = 2, 3, 4), so each DS step becomes N sub-steps. What is
// converted to sub-steps runs on every one, doing its share; everything else (sm64ds_native_hold)
// runs only on a DS step's last sub-step -- the pads read, the frame count and the sound with it
// (the main loop's patches) -- so it keeps the DS's 30 updates a second, unchanged.
static bool g_native_on = false;   // in effect: native set, in a 2-refresh scene
static int g_native_sub = 0;       // this update's sub-step, 0 .. N-1 (N-1 while not in effect)
static bool g_native_odd = false;  // a held sub-step: not the DS step's last (the name from N = 2)
static unsigned g_native_step = 0;  // DS steps so far (sm64ds_native_step)
// DS-exact (Display -> Frame rate: 60/120 fps DS-exact): the game's rules run whole, once a DS step,
// exactly as at 30 -- every process held (none in sub-steps), the step's work (pads, counts, every
// update) on its last sub-step, the refresh the DS updates on -- and the host draws each refresh
// part-way from the last DS step's picture to this one's. SM64DS_NATIVE_EXACT=1 forces it (testing).
static bool g_exact = false;
EXPORT("game_native_exact") void game_native_exact(uint32_t on) {
    static const bool env = std::getenv("SM64DS_NATIVE_EXACT") != nullptr;
    g_exact = on || env;
}
extern "C" int data_0208ee44;
extern "C" uint8_t data_020a0e58[];   // PadData[4]: held, pressed (the pads' key words)
extern "C" uint8_t data_0209f498[];   // ControllerInput[4], 0x18 each: pressed at +6
// Refreshes to an update: in a course (2 DS refreshes an update) every refresh. (At 120 the host's
// extra refreshes, game_subframe, reach the game in a course only: menus and minigames see the DS's.)
extern "C" int sm64ds_native_vblanks(int n) { return g_native > 1 && n == 2 ? 1 : n; }
extern "C" int sm64ds_native_subrefresh(void) { return g_sub_refresh; }
extern "C" void sm64ds_gx_discard(int on);   // (port/ntr/gx.cpp)
extern "C" int sm64ds_gx_zoom_settled(void);
extern "C" void sm64ds_native_tick(void) {
    if (g_view_pass) { sm64ds_gx_discard(0); return; }   // (another player's picture: no time passes; drawn whole)
    g_native_on = g_native > 1 && data_0208ee44 == 2;
    g_hud_time += g_native_on ? 1.0 / (30.0 * g_native) : std::max(1, data_0208ee44) / 60.0;   // (the effects' clock: this step's length -- an update of 1 or 2 refreshes, or a native sub-step)
    // (from the first sub-step when it comes into effect: the DS step's last lands where the DS's update would)
    g_native_sub = g_native_on ? (g_native_sub + 1) % g_native : g_native - 1;
    // at 120 the host's refreshes alternate extra, DS, extra, DS: the odd sub-steps on the DS's, so a
    // DS step's last (3) is on the DS refresh its update has at 30 (a step skipped to keep that)
    // SM64DS_NATIVE_FIRST (testing): the DS step's own work -- the pads read, the processes still at
    // 30, the counts and one-off decisions (sm64ds_native_whole) -- on its FIRST sub-step instead of its
    // last: as on the DS, decided at the step's start and then moved through the whole step
    // (DS-exact keeps the step on the last sub-step: on the refresh the DS updates on, so it reads the
    // pads on the same refresh as at 30)
    static const bool first_env = std::getenv("SM64DS_NATIVE_FIRST") != nullptr;
    const bool first_mode = first_env && !g_exact;
    if (g_native_on && g_native == 4 && (((g_native_sub & 1) != 0) == g_sub_refresh) != first_mode)
        g_native_sub = (g_native_sub + 1) % g_native;
    g_native_odd = g_native_on && g_native_sub != (first_mode ? 0 : g_native - 1);
    // DS-exact's frozen sub-steps: the geometry engine draws nothing new, only notes each vertex's texture (gx.cpp
    // g_gx_discard). Not the step's last frozen one: the host shows that refresh as the game drew it (the in-between
    // k = N/N), and what moves while drawing -- the dust puffs -- must be there; nor while a zoom eases (each refresh's
    // projection its own). At 120 two refreshes in four. SM64DS_EXACT_REDRAW: every one drawn, as before
    static const bool redraw = std::getenv("SM64DS_EXACT_REDRAW") != nullptr;
    sm64ds_gx_discard(g_exact && g_native_on && g_native_odd && g_native_sub != g_native - 2 && !redraw && sm64ds_gx_zoom_settled());
    if (!g_native_on || g_native_sub == 0) ++g_native_step;
    {   // SM64DS_NATIVE_TRACE=from,to (debugging): each update's refresh, cadence and sub-step
        static int tf = -1, tt = -1;
        if (tf < 0) { const char *e = std::getenv("SM64DS_NATIVE_TRACE"); if (e) std::sscanf(e, "%d,%d", &tf, &tt); else tf = 1 << 30; }
        if ((int)g_frames >= tf && (int)g_frames <= tt)
            std::fprintf(stderr, "ntick f%llu cad %d on %d sub %d odd %d step %u\n", (unsigned long long)g_frames, data_0208ee44, g_native_on, g_native_sub, g_native_odd, g_native_step);
    }
    if (g_native_odd) {
        // the pads are read on a DS step's last sub-step (the main loop's patches); its presses are
        // that step's -- on the held sub-steps after it a converted process (which runs on them too)
        // must not see them again: one jump to a press. (The whole step reads afresh.)
        for (int i = 0; i < 4; ++i) {
            std::memset(data_020a0e58 + i * 4 + 2, 0, 2);
            std::memset(data_0209f498 + i * 0x18 + 6, 0, 2);
        }
    }
}
extern "C" int sm64ds_native_odd(void) { return g_native_odd || g_view_pass; }
// DS-exact: the process lists (delete, create, update -- not draw) and the scene spawn held on the
// in-between refreshes -- they only draw (fListNode func_02044120, the main loop)
extern "C" int sm64ds_native_lists_held(void) { return (g_exact && g_native_odd) || g_view_pass; }
// A count of DS steps (one per update at 30; one per N sub-steps natively): for per-DS-step tables
extern "C" unsigned sm64ds_native_step(void) { return g_native_step; }
extern "C" int sm64ds_native_step_end(void) { return !g_native_on || g_native_sub == g_native - 1; }
int sm64ds_native_sub_dbg() { return g_native_sub; }
// The process updating now runs in sub-steps (it is converted and a native rate is in effect): the
// shared movement (dActor_c::UpdatePos*), animation (dExtFrameCtrl_c::Advance) and the rest then do
// their share of a DS step. Set per process by sm64ds_native_hold; around a call made while drawing
// by sm64ds_native_half_scope.
static bool g_half = false;
extern "C" int sm64ds_half_step(void) { return g_half; }
extern "C" void sm64ds_native_half_scope(int on) { g_half = on && g_native_on && !g_exact; }
// A draw-time advance (texture animations, particles: sm64ds_native_half_scope) runs this refresh: in
// DS-exact only on the DS step's own sub-step, a whole step, as at 30
extern "C" int sm64ds_native_draw_advance(void) { return !(g_exact && g_native_on && g_native_odd) && !g_view_pass; }
extern "C" int sm64ds_native_first(void) { return g_native_sub == 0; }
extern "C" int sm64ds_native_n(void) { return g_half ? g_native : 1; }
// This sub-step's share of v, a DS step's worth: floor(v (i+1) / N) - floor(v i / N) -- the N
// shares add up to v exactly (none lost to rounding, small values still move)
extern "C" int sm64ds_native_part(int v) {
    if (!g_half) return v;
    auto fl = [](long long a, long long n) { return a >= 0 ? a / n : -((-a + n - 1) / n); };
    const long long i = g_native_sub, n = g_native;
    return (int)(fl((long long)v * (i + 1), n) - fl((long long)v * i, n));
}
// A fraction of the gap closed each DS step (20.12, rate/4096), as each sub-step's: the N-th root,
// 4096 (1 - (1 - r)^(1/N)), so N of them close exactly what one DS step does
extern "C" int sm64ds_native_rate(int rate) {
    if (!g_half || g_native <= 1 || rate <= 0 || rate >= 4096) return rate;
    return (int)std::lround(4096.0 * (1.0 - std::pow(1.0 - rate / 4096.0, 1.0 / g_native)));
}
// A factor applied each DS step (20.12, k/4096: a drag, a decay), as each sub-step's: the N-th root,
// so N of them multiply to k
extern "C" int sm64ds_native_factor(int k) {
    if (!g_half || g_native <= 1 || k <= 0 || k == 4096) return k;
    return (int)std::lround(4096.0 * std::pow(k / 4096.0, 1.0 / g_native));
}
// A bounce's new speed (up), for a process whose gravity (accel, a DS step's, downward) is applied on the DS step's
// first sub-step: one too weak to leave the ground on the DS -- its next update adds the gravity before it moves --
// must not leave it here either. In sub-steps it rose until the next step's gravity, landed afresh and bounced again,
// for ever at 120: Bowser, beaten, never lay still to speak, and his key never came to rest.
extern "C" int sm64ds_native_bounce(int v, int accel) {
    return !g_half || v + accel > 0 ? v : accel;
}
// The DS step's last sub-step (or not in sub-steps): where a converted process does what happens once a
// DS step -- counting a hand-written counter, a one-off action on an exact count, a state change on a
// test of a value mid-step, a sound, a particle burst
extern "C" int sm64ds_native_whole(void) { return !g_half || !g_native_odd; }
// Poses between animation frames (func_0204547c): in a native rate only (at 30 the DS's whole frames).
extern "C" int sm64ds_native_pose(void) { return g_native_on && !g_exact; }
extern "C" { int sm64ds_anim_frac = 0; }
// Which processes run in sub-steps: the players and the camera once converted (by pointer), every
// other converted actor class by its actor ID (fBase_c::actorID, +0x0c) in kNativeIds.
// SM64DS_NATIVE_TRY="player,camera,0x12,0x1f" (debugging): those as well, while a conversion is under
// way; SM64DS_NATIVE_OFF="..." the same list taken out (to find what a class breaks).
static const bool kNativePlayer = true, kNativeCamera = true;
// (port/game/native/notes/actor_survey.md: the classes converted, by ID)
static const uint16_t kNativeIds[] = {
    // A: everything rate-dependent goes through the converted shared code
    0x22, 0x26, 0x2a, 0x31, 0x3b, 0x3d, 0x5a, 0x5b, 0x68, 0x6a, 0x6b, 0x7b, 0x86, 0x88, 0x97, 0x99, 0xba, 0xc4, 0xd6, 0xf7, 0x110, 0x11f, 0x127, 0x128, 0x129, 0x12a, 0x12d, 0x12e, 0x12f, 0x130, 0x131, 0x14d, 0x152, 0x153, 0x154, 0x155, 0x156, 0x15e,
    // B/C: converted in port/game/native/src/game/actors/ (survey batches; notes/ACTOR_BRIEF.md)
    0x9, 0xa, 0xb, 0xc, 0xd, 0xe, 0xf, 0x10, 0x11, 0x12, 0x13, 0x14,
    0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x20,
    0x21, 0x23, 0x24, 0x25, 0x27, 0x28, 0x29, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f,
    0x30, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3c, 0x3e,
    0x3f, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a,
    0x4b, 0x4c, 0x4d, 0x4e, 0x4f, 0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56,
    0x57, 0x58, 0x59, 0x5c, 0x5d, 0x5e, 0x5f, 0x60, 0x61, 0x62, 0x63, 0x64,
    0x65, 0x66, 0x67, 0x69, 0x6c, 0x6d, 0x6e, 0x6f, 0x70, 0x71, 0x72, 0x73,
    0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x7c, 0x7d, 0x7e, 0x7f, 0x80,
    0x81, 0x82, 0x83, 0x84, 0x85, 0x87, 0x89, 0x8a, 0x8b, 0x8c, 0x8d, 0x8e,
    0x8f, 0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x98, 0x9a, 0x9b, 0x9c,
    0x9d, 0x9e, 0x9f, 0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8,
    0xa9, 0xaa, 0xab, 0xac, 0xad, 0xae, 0xaf, 0xb0, 0xb2, 0xb3, 0xb4, 0xb5,
    0xb6, 0xb7, 0xb8, 0xb9, 0xbb, 0xbc, 0xbd, 0xbe, 0xc0, 0xc1, 0xc2, 0xc3,
    0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xcb, 0xcc, 0xcd, 0xce, 0xcf, 0xd0,
    0xd1, 0xd2, 0xd3, 0xd4, 0xd5, 0xd7, 0xd8, 0xd9, 0xda, 0xdb, 0xdc, 0xdd,
    0xde, 0xdf, 0xe0, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9,
    0xea, 0xeb, 0xec, 0xed, 0xee, 0xef, 0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5,
    0xf6, 0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff, 0x100, 0x101, 0x102,
    0x103, 0x104, 0x105, 0x106, 0x107, 0x108, 0x109, 0x10a, 0x10b, 0x10c, 0x10d, 0x10e,
    0x10f, 0x111, 0x112, 0x113, 0x114, 0x115, 0x116, 0x117, 0x118, 0x119, 0x11a, 0x11b,
    0x11c, 0x11d, 0x11e, 0x120, 0x121, 0x122, 0x123, 0x124, 0x125, 0x126, 0x12b, 0x12c,
    0x132, 0x133, 0x134, 0x135, 0x136, 0x137, 0x138, 0x139, 0x13a, 0x13b, 0x13c, 0x13d,
    0x13e, 0x13f, 0x140, 0x141, 0x142, 0x143, 0x144, 0x145, 0x146, 0x147, 0x148, 0x149,
    0x14a, 0x14b, 0x150, 0x151, 0x157, 0x158, 0x159, 0x15b, 0x15c, 0x15d, 0x15f, 0x160,
    0x161, 0x162, 0x163, 0x164, 0x165, 0x166, 0x167,
    0xffff};   // (0xffff: the end; no actor has it)
struct NativeSet {
    bool player = kNativePlayer, camera = kNativeCamera;
    uint8_t ids[0x10000 / 8] = {};
    void id(unsigned i, bool on) { if (on) ids[i >> 3] |= 1 << (i & 7); else ids[i >> 3] &= ~(1 << (i & 7)); }
    bool has(unsigned i) const { return ids[i >> 3] >> (i & 7) & 1; }
    void apply(const char *list, bool on) {
        for (const char *q = list; q && *q;) {
            const char *e = std::strchr(q, ',');
            const std::string w(q, e ? e - q : std::strlen(q));
            if (w == "player") player = on;
            else if (w == "camera") camera = on;
            else if (!w.empty()) id((unsigned)std::strtoul(w.c_str(), nullptr, 0) & 0xffff, on);
            q = e ? e + 1 : nullptr;
        }
    }
    NativeSet() {
        for (uint16_t i : kNativeIds) if (i != 0xffff) id(i, true);
        apply(std::getenv("SM64DS_NATIVE_TRY"), true);
        apply(std::getenv("SM64DS_NATIVE_OFF"), false);
    }
};
static bool native_converted(void *base) {
    if (g_exact) return false;   // (DS-exact: everything whole, once a DS step)
    static const NativeSet set;
    extern void *gPlayers[];
    extern void *gCamera;
    if (base == gCamera) return set.camera;
    for (int i = 0; i < 4; ++i) if (base == gPlayers[i]) return set.player;
    return set.has(*reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(base) + 0x0c));
}
// A platform carrying a rider (dBgW's stood-on callbacks, run in the rider's update): 1 carry as
// usual; 2 carry by this sub-step's share (a converted platform's velocity or turn, both in sub-steps);
// 0 not this sub-step (a rider in sub-steps on a platform that moves once a DS step: carried on the
// last). The platform's own transform delta is already a sub-step's when it is converted.
extern "C" int sm64ds_native_carry(void *platform) {
    if (!g_half) return 1;
    if (platform && native_converted(platform)) return 2;
    return g_native_odd ? 0 : 1;
}
extern "C" int sm64ds_native_hold(void *base) {
    const bool conv = g_native_on && native_converted(base);
    g_half = conv;
    return g_native_odd && !conv;
}

// native.h's read-only views and forwarder (camera.cpp, present.cpp and split_view.cpp read them)
namespace rt {
const bool &g_native_on = ::g_native_on;
const int &g_native_sub = ::g_native_sub;
const bool &g_native_odd = ::g_native_odd;
const unsigned &g_native_step = ::g_native_step;
const double &g_hud_time = ::g_hud_time;
bool native_converted(void *base) { return ::native_converted(base); }
}
