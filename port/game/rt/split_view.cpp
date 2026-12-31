// What split screen draws per player beside the camera: the fall wipe (the circle a fall closes and the respawn
// opens). And game_cam, the host's camera, view and control flags each frame; it is the only writer of the settings
// defined here.
#include <algorithm>
#include <cstdint>
#include <cstdlib>

#include "mg_gap.h"
#include "runtime.h"
#include "native.h"
#include "split_cam.h"
#include "split_view.h"
#include "camera.h"   // (the camera chain and the host's sticks, read-only: rt/camera.cpp)

using rt::g_cam_n;          // (split_cam's: read-only)
using rt::g_native_step;    // (native's: read-only)
using rt::rw::g_cam_x;      // (camera's, rt/camera.cpp: game_cam sets it -- the writable reference rt::rw
using rt::g_cam_y;          // (camera's, rt/camera.cpp: game_cam sets it -- the writable reference
static bool g_cam_indoors, g_cam_modern = true;
static int g_void_l, g_void_r;
static int g_void_kl[4], g_void_kr[4];   // (the other players' cameras' own: game_view_voids -- [0] unused, player 1's is g_void_l/r)
static int g_swim_invert = 1, g_cannon_invert = 1;   // the Invert swimming / Invert cannon aim settings (game_cam)
namespace { int32_t g_cam_max = 0x300; }
// sm64ds_cam_arrows_on: 0 hides the camera's turn arrows (the top screen's
// indicator and the touch screen's camera buttons, which then take no taps).
// A variable, not a function: C and C++ callers name it alike.
extern "C" int sm64ds_cam_arrows_on;
int sm64ds_cam_arrows_on = 1;
// sm64ds_clip_wide: the host shows a 16:9 view, so the game's culling (dClipper,
// set up by dCamera_c with its 4:3 mAspect) must take the wider view in, or
// objects past the 4:3 edges are not drawn (hostfix_manual.json)
extern "C" int sm64ds_clip_wide;
int sm64ds_clip_wide = 0;
// sm64ds_clip_margin: ray-traced shadows are on, so the clipper's frustum is a quarter wider each
// way: an actor just past the view's edges (a tree, the chain chomp) is still drawn -- off the
// picture, but in the ray tracer's scene, so its shadow falls into view instead of popping in
extern "C" int sm64ds_clip_margin;
int sm64ds_clip_margin = 0;
// sm64ds_draw_far: enemies and items drawn this many times as far as the DS draws them (the Draw
// distance setting) -- no pop-in. The clipper's far plane goes out with it; each actor still wakes,
// acts and sleeps at its own distance (mClipDistance), as on the DS: past it, it is only drawn.
int sm64ds_draw_far = 1;
// sm64ds_counters_main: lives and the star count on the main screen, under the coins
// (dMeter_c::RenderLifeCount / RenderStarCount, hostfix_manual.json)
extern "C" int sm64ds_counters_main;
int sm64ds_counters_main = 0;
// sm64ds_map_fit: the touch screen map's zoom (20.12 texels a pixel) when the host
// shows it whole (the corner map), else 0 -- the level's own (dMap_c, hostfix_manual.json).
// The 256x256 map turns with the camera: at 128 x sqrt 2 / 96 it fits 192 rows at any angle.
extern "C" int sm64ds_map_fit;
int sm64ds_map_fit = 0;
// sm64ds_map_still: the map holds still, north up, and the player's marker moves and turns on it (the Map
// setting); 0, as on the DS, it turns with the camera (dMap_c, hostfix_manual.json)
extern "C" int sm64ds_map_still;
int sm64ds_map_still = 0;
// sm64ds_touchless: the host's Touchless mode -- the in-course pause offers only Continue
// and Exit Course over the whole map (dScStage_c::UpdateMenuButtons, sm64ds_pause_nav)
extern "C" int sm64ds_touchless;
int sm64ds_touchless = 0;
static int g_native = 1;           // N: sub-steps to a DS step (1 off; game_cam flags bits 28-29)
// Split VS: the circle a fall out of the course closes and the respawn opens -- the game runs it for the local player
// only (player 1); for the others, each one's own, in their own picture (game_vs_view): 1 closing (the fall), 2 opening
// (dropping back in), over 30 DS steps as the game's (SetForwardTime / SetBackwardTime 0x1e); since when
static int g_fw_phase[4];
static unsigned g_fw_at[4];
extern "C" void sm64ds_vs_fall_wipe(int p, int open) {
    extern unsigned char gGameMode;
    if (p <= 0 || p > 3 || g_cam_n < 2 || gGameMode != 1) return;
    g_fw_phase[p] = open ? 2 : 1;
    g_fw_at[p] = g_native_step;
}
static int vs_fall_wipe_level(int p) {   // the circle's fade level for player p's picture now (0 open .. 0x1000 shut), -1 none
    if (p <= 0 || p > 3 || !g_fw_phase[p]) return -1;
    const int e = static_cast<int>(g_native_step - g_fw_at[p]);
    if (g_fw_phase[p] == 1) return std::min(0x1000, e * 0x1000 / 30);
    const int v = 0x1000 - e * 0x1000 / 30;
    if (v <= 0) { g_fw_phase[p] = 0; return -1; }
    return v;
}
static int32_t g_cam_x_host, g_cam_y_host;   // (player 1's right stick as the host gave it -- co-op: the group's turn and tilt are worked from it)
EXPORT("game_cam") void game_cam(int32_t x, int32_t max_rate, uint32_t flags) {
    g_cam_x = x; g_cam_x_host = x; g_cam_max = max_rate; sm64ds_cam_arrows_on = flags & 1;
    g_cam_y = g_cam_y_host = (int32_t)((flags >> 8) & 0x3FFF) - 8192;   // (a mouse goes past the stick's 4096)
    sm64ds_clip_wide = (flags >> 1) & 1;
    sm64ds_counters_main = (flags >> 2) & 1;
    static const int fit = std::getenv("SM64DS_MAP_FIT") ? (int)std::strtol(std::getenv("SM64DS_MAP_FIT"), nullptr, 16) : 0x1000;
    sm64ds_map_fit = (flags >> 3) & 1 ? fit : 0;
    sm64ds_touchless = (flags >> 4) & 1;
    sm64ds_clip_margin = (flags >> 5) & 1;
    static const int dd_env = std::getenv("SM64DS_DRAW_FAR") ? std::atoi(std::getenv("SM64DS_DRAW_FAR")) : -1;   // debugging: 1, 2, 4 or 8
    sm64ds_draw_far = dd_env > 0 ? dd_env : 1 << ((flags >> 22) & 3);
    g_swim_invert = (flags >> 24) & 1;
    g_cannon_invert = (flags >> 25) & 1;
    g_cam_indoors = (flags >> 26) & 1;   // the renderer: a roof over the area (sm64ds_cam_clear)
    g_cam_modern = (flags >> 27) & 1;    // Controls -> Camera: Modern (sm64ds_cam_clear) or Original (DS)
    g_void_l = (flags >> 6) & 3;         // the renderer: the view's left / right half uncovered, 0-3 (sm64ds_cam_clear)
    g_void_r = (flags >> 30) & 3;
    g_native = 1 + ((flags >> 28) & 3);  // Display -> Frame rate: native 60/90/120 = 2/3/4 sub-steps (sm64ds_native_tick)
}
// Split screen: the void past the room's edge in each other player's own picture (bits 4k-4k+1 left, 4k+2-4k+3 right, for
// the part drawn as player k, k 1-3; game_cam's bits 6-7 / 30-31 are player 1's picture's). Each camera turns from its own
// picture's void: one pair for all had the last-measured picture's steer every camera -- a clear part 2 cancelled player
// 1's swing, opposite gaps pulled it the wrong way. A part a co-op player out of the course
// watches a teammate through is that teammate's camera's (game_vs_view's watch); player 1's never from here
extern "C" int sm64ds_coop_watch(int pid);   // (co-op: rt/coop.cpp)
EXPORT("game_view_voids") void game_view_voids(uint32_t packed) {
    sm64ds_map_still = packed & 1;   // (player 1's bits here are free, and game_cam's are all taken)
    rt::mg_gap_want(packed & 2);
    for (int k = 0; k < 4; ++k) g_void_kl[k] = g_void_kr[k] = 0;
    for (int k = 1; k < 4; ++k) {
        const int l = (packed >> (4 * k)) & 3, r = (packed >> (4 * k + 2)) & 3;
        if (!l && !r) continue;
        const int w = sm64ds_coop_watch(k);
        const int o = w >= 0 ? w : k;
        if (o < 1 || o > 3) continue;
        g_void_kl[o] = std::max(g_void_kl[o], l);
        g_void_kr[o] = std::max(g_void_kr[o], r);
    }
}

// split_view.h's views and forwarder
namespace rt {
const int &g_swim_invert = ::g_swim_invert;
const int &g_cannon_invert = ::g_cannon_invert;
const int &g_native = ::g_native;
const int &sm64ds_clip_margin = ::sm64ds_clip_margin;
const int &sm64ds_clip_wide = ::sm64ds_clip_wide;
const int &sm64ds_draw_far = ::sm64ds_draw_far;
const int &sm64ds_map_fit = ::sm64ds_map_fit;
const bool &g_cam_indoors = ::g_cam_indoors;
const bool &g_cam_modern = ::g_cam_modern;
const int &g_void_l = ::g_void_l;
const int &g_void_r = ::g_void_r;
void void_of(int slot, int *l, int *r) {
    if (slot <= 0 || slot > 3) { *l = ::g_void_l; *r = ::g_void_r; return; }
    *l = g_void_kl[slot]; *r = g_void_kr[slot];
}
const int32_t &g_cam_max = ::g_cam_max;
const int32_t &g_cam_x_host = ::g_cam_x_host;
const int32_t &g_cam_y_host = ::g_cam_y_host;
int vs_fall_wipe_level(int p) { return ::vs_fall_wipe_level(p); }
}
