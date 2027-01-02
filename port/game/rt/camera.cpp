// The camera chain and the host's sticks. The left stick (game_stick) and the dive rule; the right stick's turn and
// tilt; under water, wall clearance, looking, free yaw, flying, the fixed camera test renders use; a context per
// player; cannon flight.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "../link.h"
#include "runtime.h"
#include "native.h"
#include "split_cam.h"
#include "split_view.h"
#include "camera.h"
#include "coop.h"   // (the co-op adventure's forwarders and views: rt/coop.cpp)
#include "present.h"   // (in_painting(k), read-only: rt/present.cpp)

extern "C" uint8_t gLocalPlayerId;   // (game_rt.cpp:49)
extern "C" uint8_t gActivePlayerSlot;   // (game_rt.cpp:429)
extern "C" int sm64ds_player_swimming(void *);   // (game_rt.cpp:439)
int g_meter_frame_seen();   // (game_rt.cpp:424)
extern "C" uint8_t gGamePaused, data_0209f20c, gVsExitScreenActive;   // (game_rt.cpp:1097)
extern "C" uint8_t data_0209f498[];   // (game_rt.cpp:1108)
extern "C" uint8_t gGameMode;   // (game_rt.cpp:1140)
extern "C" int8_t gCurrentSublevel;   // (game_rt.cpp:1141)
extern void *gCamera;   // (game_rt.cpp:1143)
struct PortInput { int32_t sx, sy, cx, cy; bool swim_invert, cannon_invert; };   // (game_rt.cpp:1442)
extern "C" int sm64ds_coop_n(void);   // (game_rt.cpp:1465)
extern "C" int sm64ds_player_looking(void *);   // (game_rt.cpp:2083)
extern int sm64ds_true_fov, sm64ds_true_aspect;   // (game_rt.cpp:2119)
extern "C" int32_t g_stick_y_dbg();   // (C language linkage, as in game_rt.cpp: its first declaration there, at 969, is
                                     //  in an extern "C" function: core's SM64DS_POS_TRACE reads it, by that name)
using rt::g_frames; using rt::g_ds_play; using rt::ds_play_aim;   // (core's and aim's, game_rt.cpp: read-only)
using rt::g_native_on; using rt::g_native_odd; using rt::native_converted; using rt::g_native;   // (native's)
using rt::g_cam_cur; using rt::g_cam_depth; using rt::cam_scene;   // (split_cam's)
using rt::g_cam_indoors; using rt::g_cam_modern; using rt::g_cam_max;   // (split_view's)
using rt::port_input; using rt::cam_player_looking; using rt::cam_player_in_cannon; using rt::look_rules_on;   // (coop's, rt/coop.cpp)
using rt::coop_up; using rt::g_group;
using rt::in_painting;   // (present's, rt/present.cpp; each player's)

// An analogue stick for player one (the host's controller): x right, y up, each
// -4096..4096, 0 0 when centred. dScStage_c::CheckInput (a host fix) asks
// sm64ds_stick_apply whether to use it instead of the d-pad's eight full-speed
// directions: strength and angle as its touch-screen stick computes them, so
// a partial tilt walks and a full one runs.
namespace cstd { short atan2(int, int); }
namespace {
int32_t g_stick_x, g_stick_y;
}
EXPORT("game_stick") void game_stick(int32_t x, int32_t y) { g_stick_x = x; g_stick_y = y; }
// B on the ground: how fast Mario must be going for a dive rather than a punch or grab (the game's
// 0x20000, ~89% of a run). The DS's d-pad walked unless Y ran, so B grabbed on the move; the analogue
// stick runs whenever it is pushed near its edge, and B dived -- to grab, Mario all but had to stand
// still. The N64's rule, which had the stick (check_ground_dive_or_punch): a dive also
// needs the stick past 75% (48 of 64) as B is pressed -- ease off it and B punches or grabs, however
// fast he is going. With the stick in use, so here; the d-pad keeps the DS's speed alone.
extern "C" int sm64ds_dive_speed(int base) {
    const double mag = std::hypot(static_cast<double>(g_stick_x), static_cast<double>(g_stick_y)) / 4096.0;
    const bool stick = g_stick_x != 0 || g_stick_y != 0;
    const int r = stick && mag <= 0.75 && !ds_play_aim() ? 0x10000000 : base;   // (Play as on the DS: the DS's speed alone)   // (no speed reaches it: a punch or a grab; not 0x7fffffff -- ScaleByCharFactor multiplies it, and a factor over 1 wrapped)
    if (static const bool dt = std::getenv("SM64DS_DIVE_TRACE") != nullptr; dt) {   // debugging: each ground B's speed against it
        extern void *gPlayers[];
        const int32_t sp = gPlayers[0] ? *reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[0]) + 0x98) : 0;   // (mHorzSpeed)
        std::fprintf(stderr, "dive %u: speed %#x, stick %.2f, a dive from %#x -> %s\n", (unsigned)g_frames, sp, mag, r, sp < r ? "punch or grab" : "dive");
    }
    return r;
}
int32_t g_stick_y_dbg() { return g_stick_y; }

// The right stick turns the camera (game_cam): -4096..4096, right positive;
// speed 0x80..0x400 per frame at full tilt. CheckInput holds the camera's turn
// button for the stick's side (sm64ds_cam_apply); the free camera, which turns
// 0x400 a frame while one is held, turns by the tilt instead (sm64ds_cam_rate).
namespace {
int32_t g_cam_x, g_cam_y;
}
// SM64DS_CAM="px,py,pz,tx,ty,tz,fov[,roll[,xscale]]": a fixed camera for renders --
// position and target in world units, the vertical field of view in degrees,
// xscale a horizontal stretch of the projection (1 = square pixels).
// dCamera_c::Render (a host fix) takes it in place of the game's camera.
// SM64DS_CAM_PATH="F:px,py,pz,tx,ty,tz,fov;F:..." (trailer capture): a moving camera -- keyframes at
// frames F (as SM64DS_CAM_FROM counts them), the position and target eased through them on a
// Catmull-Rom curve, the field of view straight between; held at the first key before it and the
// last after. In place of SM64DS_CAM.
static bool cam_path(double *v) {
    struct Key { double f, c[7]; };
    static std::vector<Key> keys;
    static int parsed = 0;
    if (!parsed) {
        parsed = 1;
        for (const char *q = std::getenv("SM64DS_CAM_PATH"); q && *q;) {
            Key k{};
            if (std::sscanf(q, "%lf:%lf,%lf,%lf,%lf,%lf,%lf,%lf", &k.f, &k.c[0], &k.c[1], &k.c[2], &k.c[3], &k.c[4], &k.c[5], &k.c[6]) == 8) keys.push_back(k);
            q = std::strchr(q, ';'); if (q) ++q;
        }
    }
    if (keys.empty()) return false;
    const double f = (double)g_frames;
    size_t i = 0;
    while (i + 1 < keys.size() && keys[i + 1].f <= f) ++i;
    if (f <= keys[0].f || i + 1 >= keys.size()) { const Key &k = f <= keys[0].f ? keys[0] : keys.back(); for (int j = 0; j < 7; ++j) v[j] = k.c[j]; return true; }
    const Key &k1 = keys[i], &k2 = keys[i + 1], &k0 = keys[i ? i - 1 : i], &k3 = keys[i + 2 < keys.size() ? i + 2 : i + 1];
    const double t = (f - k1.f) / (k2.f - k1.f), t2 = t * t, t3 = t2 * t;
    for (int j = 0; j < 6; ++j)
        v[j] = 0.5 * (2 * k1.c[j] + (-k0.c[j] + k2.c[j]) * t + (2 * k0.c[j] - 5 * k1.c[j] + 4 * k2.c[j] - k3.c[j]) * t2 + (-k0.c[j] + 3 * k1.c[j] - 3 * k2.c[j] + k3.c[j]) * t3);
    v[6] = k1.c[6] + (k2.c[6] - k1.c[6]) * t;
    return true;
}
int sm64ds_cam_override(int *look_pos, short *fov_half, short *roll, int *aspect) {   // C++: Render is a member function
    static int have = -1;
    static double v[9];
    if (std::getenv("SM64DS_CAM_PATH")) {
        double c[7];
        if (!cam_path(c)) return 0;
        look_pos[0] = (int32_t)(c[3] * 4096); look_pos[1] = (int32_t)(c[4] * 4096); look_pos[2] = (int32_t)(c[5] * 4096);
        look_pos[3] = (int32_t)(c[0] * 4096); look_pos[4] = (int32_t)(c[1] * 4096); look_pos[5] = (int32_t)(c[2] * 4096);
        *fov_half = (int16_t)(c[6] / 2 / 360.0 * 65536);
        *roll = 0;
        return 1;
    }
    if (have < 0) {
        have = 0;
        if (const char *e = std::getenv("SM64DS_CAM")) {
            v[7] = 0; v[8] = 1;
            have = std::sscanf(e, "%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8]) >= 7;
        }
    }
    {   // SM64DS_CAM_FROM=frame (renders): the fixed camera only from that frame, the game's before
        static const long from = std::getenv("SM64DS_CAM_FROM") ? std::atol(std::getenv("SM64DS_CAM_FROM")) : 0;
        if (have && (long)g_frames < from) return 0;
    }
    if (!have) return 0;
    look_pos[0] = (int32_t)(v[3] * 4096); look_pos[1] = (int32_t)(v[4] * 4096); look_pos[2] = (int32_t)(v[5] * 4096);
    look_pos[3] = (int32_t)(v[0] * 4096); look_pos[4] = (int32_t)(v[1] * 4096); look_pos[5] = (int32_t)(v[2] * 4096);
    *fov_half = (int16_t)(v[6] / 2 / 360.0 * 65536);
    *roll = (int16_t)(v[7] / 360.0 * 65536);
    if (v[8] > 0.01) *aspect = (int)(4096.0 * 256 / 192 / v[8]);   // the DS's 4:3, narrowed: the scene spreads wider
    return 1;
}
void sm64ds_cam_apply(void *record, int player) {
    PortInput in;
    if (!port_input(player, in) || !in.cx) return;
    auto *held = reinterpret_cast<uint16_t *>(static_cast<uint8_t *>(record) + 4);
    *held |= in.cx > 0 ? 0x200 : 0x100;   // right looks right (the DS's 0x100 swings the view left)
}
// The camera chain run on every refresh (a converted camera in native 60/120): each call is 1/N of a
// DS step -- a fraction f eased per call becomes 1 - (1 - f)^(1/N), a step per call 1/N of it
static double g_chain_n = 1;
static double cfrac(double f) { return g_chain_n > 1 ? 1.0 - std::pow(1.0 - f, 1.0 / g_chain_n) : f; }
static double cstep(double x) { return x / g_chain_n; }
extern "C" int sm64ds_native_part(int);
static int cam_rate_ds();
// The right stick's turns the camera has taken, in all (DS angle units, + the stick's right), and its
// tilt up and down (radians, + up) -- bookkeeping only, read by nothing in the game: the host's
// DS-exact camera turns the picture ahead by the live stick on the refreshes between DS steps and
// takes each step's turn, as these count it, off that lead (HiresPresent cam_turn / cam_pitch)
static int32_t g_cam_turned;
static float g_cam_pitched;
static int32_t g_cam_at[3];   // the camera's look-at as it last drew (20.12), the lead's pivot
static bool g_cam_at_ok;
extern "C" int sm64ds_cam_rate() {   // C: d_camera.cpp declares it inside an extern "C" block
    const int r = sm64ds_native_part(cam_rate_ds());   // (a converted camera's sub-step: its share)
    if (g_cam_x) g_cam_turned += g_cam_x > 0 ? r : -r;   // (every caller turns the camera by it)
    return r;
}
static int cam_rate_ds() {   // a DS step's turn
    if (!g_cam_x) return 0x400;
    const int a = g_cam_x < 0 ? -g_cam_x : g_cam_x;
    const long long t = (long long)a * a / 4096;   // a gentle start: tilt squared
    const int r = (int)(t * g_cam_max / 4096);
    return r < 0x20 ? 0x20 : r;
}

int sm64ds_stick_active() { return g_stick_x != 0 || g_stick_y != 0; }   // the map hides its touch circle
static bool player_stick_active(int i) { PortInput in; return port_input(i, in) && (in.sx || in.sy); }
// Swimming with an analogue stick: the DS turns Mario toward the stick's angle (nose up or down,
// left or right) at a fixed rate, whatever the tilt -- made for its touch-screen stick, and slow to
// answer on a controller (level to fully nose-up took a second). With the stick driving, the rate
// grows with the tilt: as the DS at none, three times it at full. v: the stick's value toward the
// target, full: its value at full tilt. (d_a_ply_methods.cpp's swim pitch and turn, hostfix_manual.json)
extern void *gPlayers[];
static int player_index(const void *pl) {
    for (int i = 0; i < 4; ++i) if (gPlayers[i] == pl) return i;
    return -1;
}
extern "C" int sm64ds_swim_modern(const void *); extern "C" int sm64ds_swim_stick(const void *);   // (swim.cpp)
extern "C" int sm64ds_swim_rate(const void *player, int base, int v, int full) {
    if (sm64ds_swim_modern(player)) return 0x480;   // (Modern's swimming: only the pose follows, in a few steps)
    if (ds_play_aim() || !player_stick_active(player_index(player)) || full == 0) return base;   // (Play as on the DS: the DS's rate)
    const double t = std::min(1.0, std::fabs((double)v / full));
    return (int)std::lround(base * (1.0 + 2.0 * t));
}
extern "C" int sm64ds_cam_stick_turning() { return g_cam_x != 0; }   // the right stick turns the camera: no turn click (C: d_camera.cpp names it from C linkage)

// The right stick's vertical tilts the camera -- which the DS's cannot: it
// swings the camera's position up or down about the point it looks at, by an
// angle the stick builds up (eased in from the middle of its travel, at most
// about 1.4 degrees a frame), kept between level and nearly overhead and never
// more than ~30 degrees under the game's own. Past the low end (the camera as
// low as it goes) up keeps going as a look up: the view turns up about the
// camera, to ~55 degrees over the horizon (the sky, the sun). In play only
// (cutscenes, menus, first-person views and the cannon -- its own aim -- keep
// the game's camera; the angle eases back there); a new area starts level with
// the game's again. dCamera_c::Render calls it
// with its look-at and position (hostfix_manual.json), in 20.12.
extern "C" int8_t gCurrentSublevel;
extern "C" uint8_t gGamePaused, data_0209f20c, gVsExitScreenActive;   // pause, course clear, VS exit
int g_meter_frame_seen();
extern "C" int _ZN7daPly_c16IsInsideOfCannonEv(void *);       // daPly_c::IsInsideOfCannon
extern "C" int _ZN7daPly_c22IsBeingShotOutOfCannonEv(void *); // daPly_c::IsBeingShotOutOfCannon
static float g_pitch_v;      // sm64ds_cam_pitch's tilt
static bool g_pitch_play;    // (it ran in play: its change is the stick's)
static void cam_pitch_body(int *sp);
void sm64ds_cam_pitch(int *sp) {
    const float before = g_pitch_v;
    g_pitch_play = false;
    cam_pitch_body(sp);
    if (g_cam_y && g_pitch_play) g_cam_pitched += g_pitch_v - before;
}
static int g_pitch_sub = -999;
static void cam_pitch_body(int *sp) {
    float &pitch = g_pitch_v;
    int &sub = g_pitch_sub;
    if (gCurrentSublevel != sub) { sub = gCurrentSublevel; pitch = 0; }
    extern void *gPlayers[];
    const bool cannon = gPlayers[gLocalPlayerId] && (_ZN7daPly_c16IsInsideOfCannonEv(gPlayers[gLocalPlayerId]) || _ZN7daPly_c22IsBeingShotOutOfCannonEv(gPlayers[gLocalPlayerId]));
    const bool looking = cam_player_looking();   // (the DS's look: the right stick tilts the game's own camera there)
    const bool play = g_meter_frame_seen() && !(gGamePaused | data_0209f20c | gVsExitScreenActive) && !cannon && !looking && !cam_scene(gCamera);
    g_pitch_play = play;
    if (cannon || looking) pitch = 0;   // the cannon's camera is its aim: the game's, untouched
    if (!play) { pitch *= 0.85f; if (std::fabs(pitch) < 1e-3f) pitch = 0; }
    else if (g_cam_y) {
        const float t = g_cam_y / 4096.0f;
        pitch += t * std::fabs(t) * 0.024f * (g_cam_max / (float)0x2c0) * (float)cstep(1.0);
    }
    if (pitch == 0) return;
    const double dx = sp[3] - sp[0], dy = sp[4] - sp[1], dz = sp[5] - sp[2];
    const double horiz = std::sqrt(dx * dx + dz * dz), r = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (horiz < 1 || r < 1) return;
    const double e0 = std::atan2(dy, horiz);
    // (the bounds never on the wrong side of the game's own: a game camera already under them -- under
    // water, below a swimmer heading up -- read as the stick looking up past the low end, and any
    // tilt left from earlier turned the view up to ~50 degrees, off him)
    const double lo = std::min(e0, std::max(-0.12, e0 - 0.52)), hi = std::max(e0, 1.38);
    // up on the stick looks up: the camera goes down (a smaller elevation), then the view turns up
    // the view up no further than keeps player one in the picture: the view's half height less 7
    // degrees (it went up to 55 degrees, the sky alone)
    extern int sm64ds_true_fov;
    const double look_max = std::max(0.05, sm64ds_true_fov * 6.283185307179586 / 65536.0 - 7.0 / 57.2958);
    pitch = (float)std::clamp((double)pitch, e0 - hi, e0 - lo + look_max);
    const double look = std::max(0.0, pitch - (e0 - lo));
    const double e = e0 - std::min((double)pitch, e0 - lo);
    if (static const bool pt = std::getenv("SM64DS_PITCH_TRACE") != nullptr; pt)   // debugging
        std::fprintf(stderr, "pitch %llu: arm %.0f, game elevation %.1f deg, low end %.1f, tilt %.1f -> elevation %.1f, look up %.1f deg\n",
                     (unsigned long long)g_frames, r / 4096.0, e0 * 57.3, lo * 57.3, pitch * 57.3, e * 57.3, look * 57.3);
    const double nh = r * std::cos(e), ny = r * std::sin(e);
    sp[3] = sp[0] + (int)std::lround(dx / horiz * nh);
    sp[5] = sp[2] + (int)std::lround(dz / horiz * nh);
    sp[4] = sp[1] + (int)std::lround(ny);
    if (look > 0) {   // the look-at turned up about the camera, as far away as it was
        const double vx = sp[0] - sp[3], vz = sp[2] - sp[5], vy = sp[1] - sp[4];
        const double vh = std::sqrt(vx * vx + vz * vz), vr = std::sqrt(vx * vx + vy * vy + vz * vz);
        if (vh < 1) return;
        const double a = std::min(std::atan2(vy, vh) + look, 0.96);
        sp[0] = sp[3] + (int)std::lround(vx / vh * vr * std::cos(a));
        sp[2] = sp[5] + (int)std::lround(vz / vh * vr * std::cos(a));
        sp[1] = sp[4] + (int)std::lround(vr * std::sin(a));
    }
}

// Camera clearance: the camera kept on Mario's side of the walls, as modern third-person cameras
// do (a "spring arm"). The arm runs from the look-at to the camera:
//  - a sphere at its end: the centre line and four lines a sphere's radius around it (from a little
//    way out from Mario, not from inside the wall he leans on), each run a margin past the camera.
//    The nearest hit brings the camera in to the margin short of it at once -- never a frame in a
//    wall, nor its near plane's corners;
//  - whiskers: the arm turned 22 degrees either way. A wall they meet, the camera swinging toward
//    it, eases the arm in ahead of time, so turning into a corner glides rather than jumps;
//  - a thin thing in the way (a pillar, a tree, a post: a line either side of the arm, a little
//    wider than Mario, gets past it) leaves the camera where it is: the renderer fades it instead
//    (occluder fade);
//  - something well clear of the camera (a ledge below it, a stair's side, a fence) is left as the DS
//    has it -- brought in, the camera dropped into the grass at Mario's feet. Indoors (the renderer's
//    flag) only while the camera still sees over it to above Mario's head: a tall wall fails that, so
//    the camera never ends up outside the room (the storm round Big Boo's mansion, the grounds past
//    the castle's front wall).
//    Indoors (the renderer's flag) a thin thing is not let through either: there a doorway's edge
//    would pass for one.
// Once the way clears the arm eases back out over about a second. In play only, as the stick's
// tilt; cutscenes and doors keep the game's. SM64DS_CAM_CLEAR=0 turns it off; SM64DS_CAM_CLEAR_TRACE
// logs it.
extern "C" int sm64ds_cam_line(void *cam, const int *a, const int *b, int *hit);
// The camera under water (dCamera_c::mFlags bit 0, which dScStage_c::RenderFog reads): how many game
// steps it has been under (0: not), and the surface over player one -- daPly_c::mWaterSurfaceY reads
// "no water" once he is well down, so the last one seen holds while he stays in the water, on this stage.
// Kept here, every game step (the frame's host data is filled only on drawn frames in a batch run).
static uint32_t g_uw_steps = 0;
static uint64_t g_uw_at = 0;   // g_frames when last kept (the camera's Render stops off a course)
static int32_t g_uw_surf = 0;
static bool g_uw_have = false;
static void uw_track(void *cam) {
    extern void *gPlayers[];
    static int sub = -999;
    if (sub != gCurrentSublevel) { g_uw_have = false; sub = gCurrentSublevel; }
    const uint8_t *p0 = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]);
    if (p0) {
        const int32_t ws = *reinterpret_cast<const int32_t *>(p0 + 0x64c);
        if (ws != -0x80000 * 4096 && ws > -0x7ffffff0) { g_uw_surf = ws; g_uw_have = true; }
        else if (!sm64ds_player_swimming(const_cast<uint8_t *>(p0)) && !p0[0x706]) g_uw_have = false;
    }
    const bool under = *reinterpret_cast<const uint32_t *>(static_cast<const uint8_t *>(cam) + 0x154) & 1;
    if (g_chain_n <= 1 || !g_native_odd) g_uw_steps = under ? g_uw_steps + 1 : 0;   // (DS steps)
    g_uw_at = g_frames;
    if (static const bool tr = std::getenv("SM64DS_UW_TRACE") != nullptr; tr && p0 && (g_frames / 2) % 30 == 0)
        std::fprintf(stderr, "uwsurf %llu: ws %.1f view, have %d, swim %d, under %d, cam under %u steps\n", (unsigned long long)g_frames,
                     *reinterpret_cast<const int32_t *>(p0 + 0x64c) / 32768.0, (int)g_uw_have,
                     sm64ds_player_swimming(const_cast<uint8_t *>(p0)), (int)p0[0x706], g_uw_steps);
}
static float sm64ds_water_surface(bool *have) { *have = g_uw_have; return g_uw_surf / 4096.0f; }
// The camera the port draws from under the water (the renderer's under-water look: haze, shafts,
// specks): its own height against the surface over player one, as the sound's cam_depth does -- not
// the game's flag (dCamera_c::mFlags bit 0), which follows the DS's camera: diving in Jolly Roger Bay
// the drawn camera was under the surface ~10 s before that flag came on, and the look stayed off.
// Without a known surface, the game's flag. Counted in DS steps at the end of the camera chain.
static uint32_t g_uwv_steps = 0;
static void uw_view_track(const int *sp) {
    const bool under = g_uw_have ? sp[4] < g_uw_surf : g_uw_steps > 0;
    if (g_chain_n <= 1 || !g_native_odd) g_uwv_steps = under ? g_uwv_steps + 1 : 0;
}
extern "C" int sm64ds_cam_no_swing();
bool sm64ds_coop_cam_cut();   // (co-op: the group camera moved at once, under a cross-fade -- rt/coop.cpp)
extern "C" int sm64ds_cam_held_yaw();
// The no-swing camera squeezed in beside him (a wall or a bank at his back, the camera turned into the gap): the view
// aimed out from the camera, level, the right stick's tilt turning that aim up and down -- not his look-at a hand's
// width away, which tipped it into the ceiling or did nothing ("move the camera up and down it goes
// strangely"). g_squeeze_s eases in and out of it; sm64ds_cam_keep stands aside while it holds
static bool g_squeezed_now_[4] = {};
static double g_squeeze_s_[4] = {};
// (each player's own camera's clearance -- its eased arm, its push off a wall, its squeeze: an instance per player, as
//  the split screen's pictures each run it with their player's camera in gCamera; they had shared one)
extern int16_t gPlayerHealth[];
template <int PID> static void cam_clear_t(void *cam, int *sp);
void sm64ds_cam_clear(void *cam, int *sp) {
    switch (gLocalPlayerId & 3) {
    case 0: cam_clear_t<0>(cam, sp); break;
    case 1: cam_clear_t<1>(cam, sp); break;
    case 2: cam_clear_t<2>(cam, sp); break;
    default: cam_clear_t<3>(cam, sp); break;
    }
}
template <int PID> static void cam_clear_t(void *cam, int *sp) {
    bool &g_squeezed_now = g_squeezed_now_[PID];
    double &g_squeeze_s = g_squeeze_s_[PID];
    g_squeezed_now = false;
    uw_track(cam);
    static const bool off = std::getenv("SM64DS_CAM_CLEAR") && std::atoi(std::getenv("SM64DS_CAM_CLEAR")) == 0;
    static const bool trace = std::getenv("SM64DS_CAM_CLEAR_TRACE") != nullptr;
    static double cur = -1;   // the arm's length last shown, game units (-1: the game's own)
    static int sub = -999;
    static uint64_t last = 0;
    if (static const bool aim_trace = std::getenv("SM64DS_AIM_TRACE") != nullptr; aim_trace) {   // debugging: how far off the player the camera points
        extern void *gPlayers[];
        if (const uint8_t *pb = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId])) {
            const double kk = 1.0 / 4096;
            const double c[3] = { sp[3] * kk, sp[4] * kk, sp[5] * kk };
            const double f[3] = { sp[0] * kk - c[0], sp[1] * kk - c[1], sp[2] * kk - c[2] };
            const double y[3] = { *reinterpret_cast<const int32_t *>(pb + 0x5c) * kk - c[0], *reinterpret_cast<const int32_t *>(pb + 0x60) * kk + 50 - c[1],
                                  *reinterpret_cast<const int32_t *>(pb + 0x64) * kk - c[2] };
            const double lf = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]), ly = std::sqrt(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]);
            const double cosv = (f[0] * y[0] + f[1] * y[1] + f[2] * y[2]) / std::max(1e-6, lf * ly);
            std::fprintf(stderr, "aim %llu: off %.1f deg, player %.0f away, look-at %.0f over him, camera pitch %.0f yaw %.1f deg\n", (unsigned long long)g_frames,
                         std::acos(std::clamp(cosv, -1.0, 1.0)) * 57.2958, ly, sp[1] * kk - (*reinterpret_cast<const int32_t *>(pb + 0x60) * kk + 50),
                         std::atan2(f[1], std::sqrt(f[0] * f[0] + f[2] * f[2])) * 57.2958, std::atan2(f[0], f[2]) * 57.2958);
        }
    }
    // (into a painting: the game's own camera -- the painting is between him and it on purpose, and every
    // wall rule pulled the camera into him: a judder going in and out)
    if (off || !g_cam_modern || in_painting(gLocalPlayerId)) { cur = -1; if (trace) std::fprintf(stderr, "camclear %llu: off (modern %d painting %d)\n", (unsigned long long)g_frames, (int)g_cam_modern, (int)in_painting(gLocalPlayerId)); return; }
    // (a door swinging: the game's own camera -- d_a_door.cpp sets dCamera_c::mFlags 0xc00 from the swing's start to near
    //  its end. Every rule here saw the door's walls between the look-at and him as he went through and dragged the
    // camera into the wall beside the door, ~10 pictures of wall, then into the swinging door -- going from
    //  the lobby into Bob-omb Battlefield's room "looked jerky")
    if (*reinterpret_cast<const uint32_t *>(static_cast<const uint8_t *>(cam) + 0x154) & 0xc00) {
        cur = -1;
        if (trace) std::fprintf(stderr, "camclear %llu: a door -- the game's camera\n", (unsigned long long)g_frames);
        return;
    }
    if (cam_scene(cam)) {   // (a scene's shots: the game's, as they are)
        cur = -1;
        g_squeeze_s = 0;
        if (trace) std::fprintf(stderr, "camclear %llu: a scene -- the game's camera\n", (unsigned long long)g_frames);
        return;
    }
    // (a cannon: its camera is the aim, from inside him, the game's own -- as the stick's tilt and the keep-in-view
    // leave it. Read as an arm squeezed against him, the view was aimed out level
    //  -- the game's aim went up and down, the picture never did)
    if (cam_player_in_cannon()) {
        cur = -1;
        g_squeeze_s = 0;
        if (trace) std::fprintf(stderr, "camclear %llu: a cannon -- the game's camera\n", (unsigned long long)g_frames);
        return;
    }
    if (cam_player_looking()) {   // (the DS's look: as the cannon)
        cur = -1;
        g_squeeze_s = 0;
        if (trace) std::fprintf(stderr, "camclear %llu: the look -- the game's camera\n", (unsigned long long)g_frames);
        return;
    }
    int game_sp[6];   // the game's own camera this frame: where every rule below gives up, it stands
    std::memcpy(game_sp, sp, sizeof game_sp);
    if (gCurrentSublevel != sub || last + 2 < g_frames) { sub = gCurrentSublevel; cur = -1; }
    last = g_frames;
    const bool play = g_meter_frame_seen() && !(gGamePaused | data_0209f20c | gVsExitScreenActive);
    if (!play) { cur = -1; if (trace) std::fprintf(stderr, "camclear %llu: not in play (meter %d)\n", (unsigned long long)g_frames, g_meter_frame_seen()); return; }
    const double k = 1.0 / 4096;
    double L[3] = { sp[0] * k, sp[1] * k, sp[2] * k };
    const double dx = sp[3] * k - L[0], dy = sp[4] * k - L[1], dz = sp[5] * k - L[2];
    double full = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (full < 1) { cur = -1; if (trace) std::fprintf(stderr, "camclear %llu: no arm (%.1f)\n", (unsigned long long)g_frames, full); return; }
    double u[3] = { dx / full, dy / full, dz / full };
    // (the no-swing camera with the game's own arm collapsed onto the look-at -- a nook, walls all round, 2 to 11 units
    //  long: its direction from that read as noise, the view jumping a frame at a time (the flicker on a slow
    //  pan in the lobby). The held yaw instead, a little over level)
    if (sm64ds_cam_no_swing() && full < 80) {   // (and an arm of 250 to try, brought in by the walls below: at the
        // game's few units the camera stood on the look-at, the view turning every which way)
        const double a = sm64ds_cam_held_yaw() * 3.14159265358979 / 32768.0, e = 0.3;
        u[0] = std::sin(a) * std::cos(e); u[1] = std::sin(e); u[2] = std::cos(a) * std::cos(e);
        full = 250;
    }
    // The game's own camera cut (a door: it jumps to the next room, looking back through the doorway at
    // him): left as it is for a second and a half. Every rule here saw the door's walls between it and him
    // and dragged it into him (glitching through doors between rooms)
    {
        // (or its look-at jumps: going through a door, the door's sequence takes the aim off him at once)
        static double last_cam[3] = {0, 0, 0}, last_look[3] = {0, 0, 0};
        static uint64_t cut_until = 0, last_seen = 0;
        const double gc[3] = { sp[3] * k, sp[4] * k, sp[5] * k };
        const double jump = std::sqrt((gc[0] - last_cam[0]) * (gc[0] - last_cam[0]) + (gc[1] - last_cam[1]) * (gc[1] - last_cam[1]) +
                                      (gc[2] - last_cam[2]) * (gc[2] - last_cam[2]));
        const double ljump = std::sqrt((L[0] - last_look[0]) * (L[0] - last_look[0]) + (L[1] - last_look[1]) * (L[1] - last_look[1]) +
                                       (L[2] - last_look[2]) * (L[2] - last_look[2]));
        // (the no-swing camera: by the look-at's jump alone -- the camera's own place is the port's to move, brought in
        //  to a wall at once as the stick turned it toward one; read as a cut, the clearance stood aside 1.5 s and the
        //  view leapt 670 units. A door's cut jumps the look-at too)
        if (last_seen + 3 >= g_frames && ((jump > 300 && !sm64ds_cam_no_swing()) || ljump > 80) && !sm64ds_coop_cam_cut()) cut_until = g_frames + 90;
        std::memcpy(last_cam, gc, sizeof last_cam);
        std::memcpy(last_look, L, sizeof last_look);
        last_seen = g_frames;
        if (g_frames < cut_until) {
            if (trace) std::fprintf(stderr, "camclear %llu: the game's camera cut -- left as it is\n", (unsigned long long)g_frames);
            cur = -1;
            return;
        }
    }
    // the arm's sideways (level) and upward directions
    double r[3] = { -u[2], 0, u[0] };
    { const double rl = std::sqrt(r[0] * r[0] + r[2] * r[2]); if (rl < 1e-3) { r[0] = 1; r[2] = 0; } else { r[0] /= rl; r[2] /= rl; } }
    double v[3] = { r[1] * u[2] - r[2] * u[1], r[2] * u[0] - r[0] * u[2], r[0] * u[1] - r[1] * u[0] };
    const double margin = 36, radius = 22, start_out = std::min(60.0, full * 0.3);
    bool base_moved = false;
    // The arm's base: the look-at, unless it lies through a wall from him (pressed to a wall, the look-at
    // falls on it or just inside it). Walls are solid from one side only: from just inside, the arm saw
    // nothing and the camera went out of the room; from just in front, it hit the face and came in --
    // every other frame, a stutter, the outside showing on half of them. Then
    // the base is pulled back into the room, short of the wall on the line from his middle to the look-at
    {
        extern void *gPlayers[];
        if (const uint8_t *pb = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId])) {
            const int32_t *pp = reinterpret_cast<const int32_t *>(pb + 0x5c);
            const int P[3] = { pp[0], pp[1] + 60 * 4096, pp[2] };
            int ph[6];
            if (sm64ds_cam_line(cam, P, sp, ph)) {
                const double d[3] = { L[0] - P[0] * k, L[1] - P[1] * k, L[2] - P[2] * k };
                const double dl = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                if (dl > 1e-3) {
                    for (int i = 0; i < 3; ++i) L[i] = ph[i] * k - d[i] / dl * 12.0;
                    base_moved = true;
                }
            }
        }
    }
    auto fx = [](double x) { return (int)std::lround(x * 4096); };
    // along a line from a + d*t0 to a + d*(len): the distance along the arm to the first hit (or len)
    auto probe = [&](const double off[3], const double d[3], double t0, double len, int *hitn) -> double {
        const int a[3] = { fx(L[0] + off[0] + d[0] * t0), fx(L[1] + off[1] + d[1] * t0), fx(L[2] + off[2] + d[2] * t0) };
        const int b[3] = { fx(L[0] + off[0] + d[0] * len), fx(L[1] + off[1] + d[1] * len), fx(L[2] + off[2] + d[2] * len) };
        int hit[6];
        double best = len;
        if (sm64ds_cam_line(cam, a, b, hit)) {
            if (hitn) std::memcpy(hitn, hit, sizeof hit);
            best = (hit[0] * k - L[0] - off[0]) * d[0] + (hit[1] * k - L[1] - off[1]) * d[1] + (hit[2] * k - L[2] - off[2]) * d[2];
        }
        return best;
    };
    const double zero[3] = {0, 0, 0};
    // The no-swing camera, its arm blocked over him (an archway, a stair's underside, a low ceiling: the corridor test
    // came in to 30 units on his cap): first lower, at the same yaw -- the arm tipped down toward level, as Super Mario
    // Odyssey's ducks under -- to the first that has room; only then the pull in below. Eased, both ways
    if (sm64ds_cam_no_swing()) {
        static double dip = 0;
        const double e0 = std::asin(std::clamp(u[1], -1.0, 1.0));
        const double need = std::min(full, 300.0) + margin;
        double want_dip = 0;
        if (e0 > 0.08 && probe(zero, u, 0, need, nullptr) < need) {
            want_dip = -1;
            for (double de = 0.1; de <= 0.75 && e0 - de > 0.04; de += 0.1) {
                const double e = e0 - de, hl = std::sqrt(u[0] * u[0] + u[2] * u[2]);
                const double d[3] = { u[0] / hl * std::cos(e), std::sin(e), u[2] / hl * std::cos(e) };
                if (probe(zero, d, 0, need, nullptr) >= need) { want_dip = de; break; }
            }
            if (want_dip < 0) want_dip = 0;   // (nowhere lower clear: as it was, and the pull in)
        }
        dip += (want_dip - dip) * cfrac(want_dip > dip ? 0.35 : 0.08);
        if (dip < 1e-3) dip = 0;
        if (dip > 0) {
            const double e = std::max(0.02, e0 - dip), hl = std::sqrt(u[0] * u[0] + u[2] * u[2]);
            if (hl > 1e-3) {
                u[0] = u[0] / hl * std::cos(e); u[1] = std::sin(e); u[2] = u[2] / hl * std::cos(e);
                for (int q = 0; q < 3; ++q) v[q] = (q == 0 ? r[1] * u[2] - r[2] * u[1] : q == 1 ? r[2] * u[0] - r[0] * u[2] : r[0] * u[1] - r[1] * u[0]);
                if (trace) std::fprintf(stderr, "camdip %llu: arm lowered %.0f deg (to %.0f)\n", (unsigned long long)g_frames, dip * 57.3, e * 57.3);
            }
        }
    }
    // Indoors: the renderer's flag, or a roof over Mario -- a surface facing down within 1200 units over
    // his head (the renderer's flag goes by what is round the camera, and a camera already through the
    // ceiling took it outdoors: the moon and the storm over Big Boo's library)
    bool indoors = g_cam_indoors;
    {
        // (from him, not the look-at: pressed to a wall the look-at is in it, and the roof went unseen --
        // the archway's side then passed for a thin post outdoors, and the camera stayed behind it)
        extern void *gPlayers[];
        const uint8_t *pb = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]);
        const int32_t *pp = pb ? reinterpret_cast<const int32_t *>(pb + 0x5c) : nullptr;
        const int o[3] = { pp ? pp[0] : sp[0], pp ? pp[1] + 60 * 4096 : sp[1] + 40 * 4096, pp ? pp[2] : sp[2] };
        const int a[3] = { o[0], o[1], o[2] }, b[3] = { o[0], o[1] + 1200 * 4096, o[2] };
        int up[6];
        if (sm64ds_cam_line(cam, a, b, up) && up[4] * k < -0.5) indoors = true;
    }
    int hit[6];
    const double centre = probe(zero, u, 0, full + margin, hit);
    // what the arm meets: a ceiling or a floor (facing down or up) is never a thin thing to fade nor a
    // ledge to see over -- the camera stops at it
    const double hit_ny = centre < full + margin ? hit[4] * k : 0.0;
    const bool flat_hit = std::fabs(hit_ny) > 0.5;
    double hard = full;   // how far out the camera may be now
    const char *why = "clear";
    if (centre < full + margin) {
        // the sphere: the centre line and four round it
        double near_hit = centre;
        for (int q = 0; q < 4; ++q) {
            const double s = q < 2 ? (q ? -radius : radius) : 0, w = q >= 2 ? (q == 2 ? -radius : radius) : 0;
            const double off[3] = { r[0] * s + v[0] * w, r[1] * s + v[1] * w, r[2] * s + v[2] * w };
            near_hit = std::min(near_hit, probe(off, u, start_out, full + margin, nullptr));
        }
        // a thin thing: a line either side, a little wider than Mario, gets past
        const double W = 70;
        const double offl[3] = { r[0] * W, 0, r[2] * W }, offr[3] = { -r[0] * W, 0, -r[2] * W };
        const bool thin = centre < full - margin && !flat_hit &&
                          (probe(offl, u, start_out, full + margin, nullptr) >= full + margin - 0.5 ||
                           probe(offr, u, start_out, full + margin, nullptr) >= full + margin - 0.5);
        // well clear of the camera: as the DS has it (a ledge Mario dropped below, a stair's side). Indoors
        // only while the camera still sees over it to above Mario's head: a tall wall between them -- the
        // camera outside the room -- fails that, and the camera comes in
        bool open_air = false;
        if (centre < full) {
            int back[6];
            const int to[3] = { hit[0], hit[1], hit[2] };
            double gap = full - centre;
            if (sm64ds_cam_line(cam, sp + 3, to, back) && (back[3] * u[0] + back[4] * u[1] + back[5] * u[2]) * k > 0.05)
                gap = std::fabs((back[0] * k - sp[3] * k) * u[0] + (back[1] * k - sp[4] * k) * u[1] + (back[2] * k - sp[5] * k) * u[2]);
            int over[3] = { sp[0], sp[1] + 70 * 4096, sp[2] }, hit2[6];
            // (indoors only: out on the grounds a bank's lip or a fence hides Mario's head from a camera
            // that is in the open -- brought in, it dropped onto the path at his feet)
            // (and from above his head out to the camera too: walls are solid from one side only, and a
            // camera already outside the room looked back in through the wall's back -- clear -- and was
            // left there: the lobby's grounds beside the front door, Yoshi pressed to the wall)
            open_air = gap > 400 && hit_ny > -0.5 &&
                       (!indoors || (!sm64ds_cam_line(cam, sp + 3, over, hit2) && !sm64ds_cam_line(cam, over, sp + 3, hit2)));
        }
        if (thin && !indoors) why = "thin: faded";
        else if (open_air) why = "open air";
        else {
            why = "in";
            hard = std::max(20.0, std::min(full, near_hit - margin));
        }
    }
    // whiskers: the arm turned either way, at its length -- a wall coming round eases it in early. Only
    // the side the camera is swinging toward (its turn since the last frame), so standing by a wall
    // leaves the arm as it is
    static double pu[3] = {0, 0, 0};
    const double turn = pu[0] * u[2] - pu[2] * u[0];   // + : swinging toward the + whisker (its rotation)
    std::memcpy(pu, u, sizeof pu);
    double soft = full;
    for (int sgn = -1; sgn <= 1; sgn += 2) {
        if (turn * sgn < cstep(0.004)) continue;   // (not turning that way, or barely)
        const double a = 0.38 * sgn, ca = std::cos(a), sa = std::sin(a);
        const double d[3] = { u[0] * ca - u[2] * sa, u[1], u[0] * sa + u[2] * ca };
        const double w = probe(zero, d, start_out, full + margin, nullptr);
        // (only a wall near where the camera is about to be: one far out along it -- a stair's side, a
        // ledge Mario stands over -- is the see-over case, left as it is)
        if (w < full + margin && w > full - 220) soft = std::min(soft, std::max(hard * 0.6, w - margin));
    }
    soft = std::min(soft, full);
    if (cur < 0) cur = full;
    // in at once (eased, tried for the no-swing camera, the camera stood the far side of the corridor's wall for a few
    // steps, the level's black outside showing: a wall must be met at once)
    const bool easing_in = false;
    // ... but at once only for what is on the arm's own line: a wall only the sphere's side lines meet (beside the
    // camera, not before it) eases it in over a few pictures. Each side line's hit jumps as the turning arm passes
    // an edge -- a door's recess -- and the camera jumped in with it, in and out as it turned in a corner, the player
    // put out of the picture and back
    const double hard_line = why[0] == 'i' ? std::max(20.0, std::min(full, centre - margin)) : hard;
    if (hard < cur && hard_line > hard + 1) {
        cur = std::min(cur, hard_line);   // (the line's own wall: at once)
        if (hard < cur) cur = std::max(hard, cur - std::max((cur - hard) * cfrac(0.45), cstep(6.0)));
        hard = cur;   // (where it has come to: the rules below keep it there)
    }
    if (hard < cur) cur = hard;
    else if (soft < cur) cur = std::max(hard < full ? hard : 0.0, cur - std::max((cur - soft) * cfrac(0.2), cstep(4.0)));   // eased in ahead of a wall
    else cur = std::min(std::min(hard, soft), cur + std::max((std::min(hard, soft) - cur) * cfrac(0.12), cstep(6.0)));   // out eased
    if (!easing_in) cur = std::min(cur, hard);
    // Water: Mario swimming well below the surface with the camera above it, the DS looks down through
    // the water -- with the port's rippled, reflecting surface he all but disappears -- and with him
    // swimming on top it hovers at the surface, which cuts across the view. The camera keeps to his
    // side of the surface: under it, at least 40 units down, while he is under (from 120 down until he
    // is back up at the surface, so it does not flicker at the line); over it, at least 40 up, while he
    // swims on top. Eased; the arm swung about the look-at at the same distance.
    {
        static double shift = 0, surface = 0;   // shift: how far the camera is moved down (up if < 0)
        static double nearer = 0;                // how much the arm is shortened under water
        static bool have_surface = false, under = false;
        double want = 0, want_nearer = 0;
        extern void *gPlayers[];
        if (void *pl = gPlayers[gLocalPlayerId]; pl && sm64ds_player_swimming(pl)) {
            const uint8_t *pb = static_cast<const uint8_t *>(pl);
            const double my = *reinterpret_cast<const int32_t *>(pb + 0x60) * k;
            // Under water the DS's arm grows to about 800 units, half as long again as on land, and he
            // shrinks to a speck as he swims off from it (the sunken ship): kept to 520.
            if (pb[0x706]) want_nearer = std::max(0.0, cur - 520);   // daPly_c::mIsUnderwater
            // daPly_c::mWaterSurfaceY: the surface over him -- but it reads "no water" (-0x80000) once he
            // is well down, so the last one seen holds while he stays in the water
            const int32_t ws = *reinterpret_cast<const int32_t *>(pb + 0x64c);
            if (ws != -0x80000 * 4096 && ws > -0x7ffffff0) { surface = ws * k; have_surface = true; }
            if (have_surface) {
                if (my < surface - 120) under = true;
                else if (my > surface - 90) under = false;   // at the surface he swims 80 under it
                const double cy = L[1] + cur * u[1];
                if (under && cy > surface - 40) want = cy - (surface - 40);
                else if (!under && cy < surface + 40) want = cy - (surface + 40);
                if (trace && (g_frames / 2) % 10 == 0)
                    std::fprintf(stderr, "camwater %llu: mario %.0f surface %.0f camera %.0f %s\n", (unsigned long long)g_frames, my, surface, cy,
                                 under ? "under" : "on top");
            }
        } else { have_surface = under = false; nearer = 0; }   // (out of the water: the arm whole at once -- eased, the
        //  shortening ran on for seconds on dry land, this branch skipping every wall rule below: the camera went
        //  through the lobby's wall, having swum in the moat)
        // eased; but letting go, or swapping sides as he comes up or goes under, is quick -- a slow
        // release drags the camera along the waterline, where the water reflects and he vanishes
        shift += (want - shift) * cfrac(want * shift <= 0 ? 0.5 : 0.2);
        if (want == 0 && std::fabs(shift) < 0.5) shift = 0;
        nearer += (want_nearer - nearer) * cfrac(0.1);
        if (want_nearer == 0 && nearer < 0.5) nearer = 0;
        nearer = std::min(nearer, cur * 0.5);
        if (shift != 0 || nearer > 0) {
            const double r = std::max(cur - nearer, 1.0), cx = r * u[0], cz = r * u[2];
            const double cyy = std::clamp(r * u[1] - shift, -r * 0.97, r * 0.97);
            const double h = std::sqrt(cx * cx + cz * cz);
            const double nh = std::sqrt(std::max(0.0, r * r - cyy * cyy)) / std::max(h, 1e-3);
            double d[3] = { cx * nh, cyy, cz * nh };
            // and no further out than the way is clear (the sea bed, a wall, a ceiling)
            const double dl = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (dl > 1) {
                const double du[3] = { d[0] / dl, d[1] / dl, d[2] / dl };
                const double clear = probe(zero, du, std::min(start_out, dl), dl, nullptr);
                const double keep = std::max(20.0, std::min(dl, clear - margin));
                for (double &c : d) c *= keep / dl;
            }
            sp[3] = sp[0] + fx(d[0]);
            sp[5] = sp[2] + fx(d[2]);
            sp[4] = sp[1] + fx(d[1]);
            // the game's under-water look goes by where the camera now is (dCamera_c::mFlags bit 0, which
            // dScStage_c::RenderFog reads -- the game set it from where its own camera was)
            uint32_t &flags = *reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(cam) + 0x154);
            if (have_surface) { if (sp[1] * k + d[1] < surface) flags |= 1; else flags &= ~1u; }
            if (trace) std::fprintf(stderr, "camshift %llu: %.0f, nearer %.0f\n", (unsigned long long)g_frames, shift, nearer);
            return;
        }
    }
    if (trace) std::fprintf(stderr, "camclear %llu sub %d: %s, centre %.0f hard %.0f soft %.0f -> %.0f of %.0f%s look %.0f %.0f %.0f cam %.0f %.0f %.0f\n", (unsigned long long)g_frames,
                            (int)gCurrentSublevel, why, centre, hard, soft, cur, full, indoors ? " (indoors)" : "", L[0], L[1], L[2], L[0] + full * u[0], L[1] + full * u[1], L[2] + full * u[2]);
    // (the arm clear and its base where the game has it: the game's own camera -- but still through the
    // guard below, which then leaves it as it is)
    double cp[3] = { cur * u[0], cur * u[1], cur * u[2] };
    // A wall right at him (the arm meets it within its first stretch: he is pressed to it, the look-at on
    // its plane or in it): the camera is brought in, but along the arm it would stay in the wall's plane,
    // the room's outside showing past it as a black void. Off the wall, into the room, by the margin --
    // along its face's normal, which faces back toward him
    static double push = 0;   // eased, so leaving the wall does not jump
    double want_push = 0, pn[3] = {0, 0, 0};
    if (std::strcmp(why, "in") == 0 && centre < start_out && !flat_hit) {
        pn[0] = hit[3] * k; pn[1] = 0; pn[2] = hit[5] * k;
        const double nl = std::sqrt(pn[0] * pn[0] + pn[2] * pn[2]);
        if (nl > 0.5) {
            pn[0] /= nl; pn[2] /= nl;
            if (pn[0] * u[0] + pn[2] * u[2] > 0) { pn[0] = -pn[0]; pn[2] = -pn[2]; }   // (toward him: against the arm)
            want_push = margin + 10;
        }
    }
    static double ppn[3] = {0, 0, 0};
    if (want_push > 0) std::memcpy(ppn, pn, sizeof ppn);
    push = want_push > push ? want_push : push + (want_push - push) * cfrac(0.15);   // (off the wall at once, back eased)
    if (push < 0.5 && want_push == 0) push = 0;
    if (push > 0) {
        // (and no further into the room than it is clear)
        const double dl = push;
        const double clear = probe(cp, ppn, 0, dl + 10, nullptr);
        const double use = std::max(0.0, std::min(dl, clear - 10));
        for (int i = 0; i < 3; ++i) cp[i] += ppn[i] * use;
    }
    double C[3] = { L[0] + cp[0], L[1] + cp[1], L[2] + cp[2] };
    // The last word: he must see the camera -- the line from his middle to it clear (the arm's own tests
    // run from the look-at, which at a corner's edge can slip past it: the camera went out of the room on
    // alternate frames, a stutter). And no closer to him than kMin: where that cannot be had, the camera holds the
    // last place it could, about him, until the stick turns it back to where there is room
    {
        extern void *gPlayers[];
        static double held[3] = {0, 0, 0};
        static bool have_held = false;
        const double kMin = 150;
        if (const uint8_t *pb = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId])) {
            const int32_t *pp = reinterpret_cast<const int32_t *>(pb + 0x5c);
            const double P[3] = { pp[0] * k, pp[1] * k + 60, pp[2] * k };
            auto seen = [&](const double c[3], double *room) -> bool {   // clear from him to c; room: how far it is
                const double d[3] = { c[0] - P[0], c[1] - P[1], c[2] - P[2] };
                const double dl = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                if (dl < 1e-3) { *room = 0; return true; }
                const double e[3] = { P[0] + d[0] / dl * (dl + margin), P[1] + d[1] / dl * (dl + margin), P[2] + d[2] / dl * (dl + margin) };
                // (a slope the camera is well above is looked past, him seen through it as
                //  through anything between: dropping off the far side of a mound into the sea, the mound's slope came
                //  between, and the camera was pulled in right behind him, inside him for a picture and then looking up
                //  at the sky. Walls, ceilings, and a camera under a floor stop it as before)
                int a[3] = { fx(P[0]), fx(P[1]), fx(P[2]) };
                const int b[3] = { fx(e[0]), fx(e[1]), fx(e[2]) };
                int h[6];
                for (int pass = 0;; ++pass) {
                    if (!sm64ds_cam_line(cam, a, b, h)) { *room = dl; return true; }
                    const double hy = h[1] * k, ny = h[4] / 4096.0;
                    if (pass >= 3 || ny < 0.3 || ny > 0.95 || c[1] < hy + 40) break;   // (a slope: flat tops -- a balcony he walks under -- as before)
                    const double hd0 = ((h[0] * k - P[0]) * d[0] + (h[1] * k - P[1]) * d[1] + (h[2] * k - P[2]) * d[2]) / dl;
                    for (int i = 0; i < 3; ++i) a[i] = fx(P[i] + d[i] / dl * (hd0 + 2));   // (on past it)
                }
                const double hd = ((h[0] * k - P[0]) * d[0] + (h[1] * k - P[1]) * d[1] + (h[2] * k - P[2]) * d[2]) / dl;
                *room = std::max(0.0, hd - margin);
                return hd - margin >= dl;
            };
            double room = 0;
            if (!seen(C, &room)) {   // pulled in along his line of sight
                const double d[3] = { C[0] - P[0], C[1] - P[1], C[2] - P[2] };
                const double dl = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                for (int i = 0; i < 3; ++i) C[i] = P[i] + d[i] / dl * room;
            }
            const double dd = std::sqrt((C[0] - P[0]) * (C[0] - P[0]) + (C[1] - P[1]) * (C[1] - P[1]) + (C[2] - P[2]) * (C[2] - P[2]));
            const bool tight = dd < kMin && full > kMin;
            // (or the arm itself short and the camera within 120 of him -- up against the grass bank outside the castle,
            //  the game's own arm only ~120 long: the tilt swung it round a hand's width and did nothing)
            g_squeezed_now = sm64ds_cam_no_swing() && (tight || dd < (g_squeeze_s > 0.5 ? 160 : 120));   // (in at 120, out past 160: tilting down lifts the camera along its arc)
            if (!tight) {
                for (int i = 0; i < 3; ++i) held[i] = C[i] - P[i];
                have_held = dd >= kMin;
            } else if (sm64ds_cam_no_swing()) {
                have_held = false;   // (the no-swing camera: never held in a place about him -- that turned the view as he moved)
            } else if (have_held) {
                const double c2[3] = { P[0] + held[0], P[1] + held[1], P[2] + held[2] };
                double r2 = 0;
                if (seen(c2, &r2)) { for (int i = 0; i < 3; ++i) C[i] = c2[i]; why = "held"; }
            }
            // (the no-swing camera zoomed in: never high over him. Brought in closer than 320, it comes down toward his
            //  head's height, at most ~25 degrees over his middle when right in, so the view goes on past him, ahead;
            //  he fades when it is right at him -- sm64ds_coop_near_cam)
            if (sm64ds_cam_no_swing() && cur < full - 20) {   // (only brought in by a wall: the game's own close camera -- after a door -- as it is)
                // (behind him on the held yaw -- the game's camera, pushed in by a wall, sat over his cap looking down --
                //  out as far as there is room, to 320, low: ~25 degrees over his middle)
                const double hx = C[0] - P[0], hz = C[2] - P[2], hd = std::sqrt(hx * hx + hz * hz);
                const double t = std::clamp((320.0 - dd) / 170.0, 0.0, 1.0);
                if (t > 0) {
                    // (the way the camera faces -- its arm, the held yaw -- never the way from him to where the wall rules put
                    //  it: pressed to a wall, the push off it points into the room, and the camera went out there, 320
                    //  units, the view flipping round to face the wall)
                    double dir[2];
                    if (const double ul = std::hypot(u[0], u[2]); ul > 1e-3) { dir[0] = u[0] / ul; dir[1] = u[2] / ul; }
                    else { const double a = sm64ds_cam_held_yaw() * 3.14159265358979 / 32768.0; dir[0] = std::sin(a); dir[1] = std::cos(a); }
                    const double base[3] = { P[0], P[1] + 40, P[2] };
                    const int a0[3] = { fx(base[0]), fx(base[1]), fx(base[2]) }, b0[3] = { fx(base[0] + dir[0] * 360), fx(base[1] + 150), fx(base[2] + dir[1] * 360) };
                    int h0[6];
                    double avail = 320;
                    if (sm64ds_cam_line(cam, a0, b0, h0)) {
                        const double ex = h0[0] * k - base[0], ez = h0[2] * k - base[2];
                        avail = std::max(0.0, std::min(320.0, std::sqrt(ex * ex + ez * ez) - margin));
                    }
                    // (an arm with some length: only lowered, where it is; right over him: out behind him as there is
                    //  room. Either way only to a place he sees -- unchecked, it went into the stairs, or past a wall)
                    // (the two blended between 40 and 80 out: switched at 60, a camera turning in a corner at about that
                    //  distance jumped between them picture by picture, the player put out of the picture and back)
                    const double Tl[3] = { C[0], std::min(C[1], P[1] + 40 + hd * 0.47), C[2] };
                    const double To[3] = { P[0] + dir[0] * avail, P[1] + 40 + avail * 0.47, P[2] + dir[1] * avail };
                    const double wl = std::clamp((hd - 40.0) / 40.0, 0.0, 1.0);
                    double T[3];
                    for (int q = 0; q < 3; ++q) T[q] = To[q] + (Tl[q] - To[q]) * wl;
                    const double N[3] = { C[0] + (T[0] - C[0]) * t, C[1] + (T[1] - C[1]) * t, C[2] + (T[2] - C[2]) * t };
                    double r3 = 0;
                    if ((N[1] < C[1] - 0.5 || hd < 80) && seen(N, &r3)) { for (int q = 0; q < 3; ++q) C[q] = N[q]; why = "low"; }
                }
            }
            if (trace) std::fprintf(stderr, "camguard %llu: %s dist %.0f room %.0f tight %d have_held %d final %.0f %.0f %.0f\n", (unsigned long long)g_frames, why, dd, room, (int)tight, (int)have_held, C[0], C[1], C[2]);
            // still in him (nothing held to fall back on: a doorway, the game's own door camera taking over):
            // the game's camera as it is. In his body it showed his insides (glitching through doors)
            const double fd = std::sqrt((C[0] - P[0]) * (C[0] - P[0]) + (C[1] - P[1]) * (C[1] - P[1]) + (C[2] - P[2]) * (C[2] - P[2]));
            double groom = 0;
            const double gC[3] = { game_sp[3] * k, game_sp[4] * k, game_sp[5] * k };
            // (both ways: walls are solid from one side, and a camera behind one looked clear from him)
            bool g_ok = seen(gC, &groom);
            if (g_ok) {
                const int a2[3] = { game_sp[3], game_sp[4], game_sp[5] }, b2[3] = { fx(P[0]), fx(P[1]), fx(P[2]) };
                int h2[6];
                g_ok = !sm64ds_cam_line(cam, a2, b2, h2);
            }
            // (the no-swing camera: never -- the game's camera then stood the far side of the wall he was pressed to, the
            //  view flipping round to face the wall just as it turned to face the room. Close
            //  in, he fades instead: sm64ds_coop_near_cam)
            if (fd < 95 && full > 95 && g_ok && !sm64ds_cam_no_swing()) {   // (and only where the game's own camera sees him)
                std::memcpy(sp, game_sp, sizeof game_sp);
                cur = -1;
                have_held = false;
                if (trace) std::fprintf(stderr, "camguard %llu: in him (%.0f) -- the game's camera\n", (unsigned long long)g_frames, fd);
                return;
            }
        } else have_held = false;
    }
    // Knocked out beside a wall: he lies there until he is brought back, and the squeezed view, aimed out past him, showed
    // the bare ground alone for ~5 s. The camera goes round him instead, the least it has to, to where there is room
    {
        static bool on = false;
        static double yaw = 0, dist = 0, el = 0;   // where it is about him
        static uint64_t at = 0;
        extern void *gPlayers[];
        const uint8_t *pb = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]);
        const bool down = pb && sm64ds_cam_no_swing() && (gPlayerHealth[PID] >> 8) <= 0;
        if (!down || at + 90 < g_frames) on = false;
        at = g_frames;
        if (down) {
            const int32_t *pp = reinterpret_cast<const int32_t *>(pb + 0x5c);
            const double B[3] = { pp[0] * k, pp[1] * k + 50, pp[2] * k };
            const double cx = C[0] - B[0], cy = C[1] - B[1], cz = C[2] - B[2], cd = std::sqrt(cx * cx + cy * cy + cz * cz);
            // how far out it can be that way: him and the camera seeing each other, a little to either side too
            auto room_at = [&](double a, double e, double want) {
                const double d[3] = { std::sin(a) * std::cos(e), std::sin(e), std::cos(a) * std::cos(e) };
                double room = want;
                for (int side = -1; side <= 1; ++side) {
                    const double ox = std::cos(a) * 30 * side, oz = -std::sin(a) * 30 * side, far_ = want + margin;
                    const int from[3] = { fx(B[0]), fx(B[1]), fx(B[2]) };
                    const int to[3] = { fx(B[0] + d[0] * far_ + ox), fx(B[1] + d[1] * far_), fx(B[2] + d[2] * far_ + oz) };
                    int h[6];
                    for (int back = 0; back < 2; ++back)
                        if (sm64ds_cam_line(cam, back ? to : from, back ? from : to, h))
                            room = std::min(room, (h[0] * k - B[0]) * d[0] + (h[1] * k - B[1]) * d[1] + (h[2] * k - B[2]) * d[2] - margin);
                }
                return std::max(room, 0.0);
            };
            if (!on && (g_squeezed_now || cd < 260)) {
                on = true;
                yaw = std::hypot(cx, cz) > 20 ? std::atan2(cx, cz) : std::atan2(u[0], u[2]);
                dist = cd;
                el = std::asin(std::clamp(cy / std::max(cd, 1.0), -1.0, 1.0));
            }
            if (on) {
                const double kOut = 560, kEnough = 420;
                double to_yaw = yaw, to_el = 0.42, best = -1;
                for (const double e : {0.42, 0.85}) {   // (a nook: from higher up)
                    for (int i = 0; i <= 12 && best < kEnough; ++i)
                        for (int sgn = 1; sgn >= -1 && best < kEnough; sgn -= 2) {
                            const double a = yaw + sgn * i * 0.2618, r = std::min(kOut, room_at(a, e, kOut));
                            if (r > best + 1) { best = r; to_yaw = a; to_el = e; }
                        }
                    if (best >= kEnough) break;
                }
                const double f = cfrac(0.14);
                yaw += (to_yaw - yaw) * f;
                el += (to_el - el) * f;
                const double r = std::max(40.0, room_at(yaw, el, kOut));   // (on the way round: no further out than there is room)
                dist = std::min(r, dist + (std::max(best, 40.0) - dist) * f);
                sp[0] = fx(B[0]); sp[1] = fx(B[1]); sp[2] = fx(B[2]);
                sp[3] = fx(B[0] + std::sin(yaw) * std::cos(el) * dist);
                sp[4] = fx(B[1] + std::sin(el) * dist);
                sp[5] = fx(B[2] + std::cos(yaw) * std::cos(el) * dist);
                g_squeezed_now = false;
                g_squeeze_s = 0;
                if (trace) std::fprintf(stderr, "camdown %llu: player %d: round to %.0f deg, %.0f out of %.0f\n", (unsigned long long)g_frames, PID + 1, yaw * 57.3, dist, best);
                return;
            }
        }
    }
    // Indoors, the view past the room's edge: where the lobby's model ends (beside its entrance) the
    // camera, inside the room and clear of every wall, still saw beyond it -- the grounds outside, or
    // nothing (black). Rays from the camera across its view: inside a room each meets a wall or a ceiling
    // within 4000; one that meets nothing looks into the void. The camera swings round him, away from
    // that side, until they all meet something, and
    // eases back as the way clears
    bool void_now = false;   // (the void in view: the camera comes in at once -- below, No jumps)
    {
        static double yaw = 0;   // the arm's swing about him, radians (+: toward the view's right)
        // (the renderer's measure, last frame's: collision rays cannot tell -- the stage's collision runs on
        // past where its model stops, and every ray met something)
        // (this camera's own picture's: player 1's, or -- swapped in for another player's step -- that player's part's)
        int vl = 0, vr = 0;
        rt::void_of(g_cam_depth ? (g_cam_cur & 3) : 0, &vl, &vr);
        const int voidl = indoors ? vl : 0, voidr = indoors ? vr : 0;
        void_now = voidl || voidr;
        const double step = cstep(0.035);
        bool blocked = false;
        if (sm64ds_cam_no_swing()) yaw = 0;      // (the no-swing camera: never round him -- in and down instead, below)
        else if (voidr > voidl) yaw += step;      // void on the right: the camera round to the right, the view turns left
        else if (voidl > voidr) yaw -= step;
        else if (voidr == 0) yaw -= yaw * cfrac(0.02);
        yaw = std::clamp(yaw, -1.2, 1.2);
        if (std::fabs(yaw) < 1e-3 && voidr == 0 && voidl == 0) yaw = 0;
        if (yaw != 0) {   // swung about the look-at, level -- where he still sees it
            const double dx2 = C[0] - L[0], dz2 = C[2] - L[2];
            const double cy = std::cos(yaw), sy = std::sin(yaw);
            const double nC[3] = { L[0] + dx2 * cy + dz2 * sy, C[1], L[2] - dx2 * sy + dz2 * cy };
            extern void *gPlayers[];
            bool ok = true;
            if (const uint8_t *pb = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId])) {
                const int32_t *pp = reinterpret_cast<const int32_t *>(pb + 0x5c);
                const int a[3] = { pp[0], pp[1] + 60 * 4096, pp[2] }, b[3] = { fx(nC[0]), fx(nC[1]), fx(nC[2]) };
                int h[6];
                ok = !sm64ds_cam_line(cam, a, b, h);
            }
            if (ok) for (int i = 0; i < 3; ++i) C[i] = nC[i];
            else { yaw -= (voidr > voidl ? step : voidl > voidr ? -step : 0); blocked = true; }   // (no further that way)
        }
        // where it cannot swing (a wall that side): in toward him instead, which shows less past the walls;
        // out again, eased, as the void goes
        static double pull = 0;
        // (quicker the more of the void shows: at 0.04 a step the no-swing camera, turning past the lobby's edge by its
        //  entrance, showed the black for most of a second before it had come in)
        // (and held where the void just stays out of view while he and the view stay put: eased out all the way, the void
        //  came back and the camera was pulled in again, over and over, most of a second a time -- Mario asleep in the
        //  snow painting's room in a 32:9 window, whose corners see past the floor's end)
        static double hold = 0, hold_at[3] = {0, 0, 0}, hold_u[2] = {0, 0};
        const double ul = std::max(1e-3, std::hypot(u[0], u[2])), un[2] = { u[0] / ul, u[2] / ul };
        extern void *gPlayers[];
        const uint8_t *hpb = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]);
        double hP[3] = {0, 0, 0};
        if (hpb) for (int i = 0; i < 3; ++i) hP[i] = reinterpret_cast<const int32_t *>(hpb + 0x5c)[i] * k;
        if ((voidl || voidr) && (blocked || std::fabs(yaw) >= 1.2 || sm64ds_cam_no_swing())) {
            const double shown = pull;   // (the pull of the picture the void was seen in, or a little more)
            pull = std::min(0.7, pull + cstep(0.08 * (1 + 2 * std::max(voidl, voidr))));
            hold = hold > 0 && shown < hold + 0.01 ? pull : std::min(0.7, std::max(hold, shown + 0.03));   // (seen again at the hold: further in)
            std::memcpy(hold_at, hP, sizeof hold_at);
            std::memcpy(hold_u, un, sizeof hold_u);
        } else if (!voidl && !voidr) {
            const double mv = std::hypot(std::hypot(hP[0] - hold_at[0], hP[1] - hold_at[1]), hP[2] - hold_at[2]);
            if (!indoors || !hpb || mv > 120 || un[0] * hold_u[0] + un[1] * hold_u[1] < 0.99) hold = 0;   // (moved on, or turned ~8 degrees)
            if (pull > hold) pull -= (pull - hold) * cfrac(0.03);
        }
        if (pull < 1e-3) pull = 0;
        if (trace && (pull > 0 || hold > 0)) std::fprintf(stderr, "campull %llu: void %d/%d pull %.3f hold %.3f\n", (unsigned long long)g_frames, voidl, voidr, pull, hold);
        if (pull > 0) {   // (down more than in: from above, the view goes on past a partition's top)
            C[0] = L[0] + (C[0] - L[0]) * (1.0 - pull);
            C[2] = L[2] + (C[2] - L[2]) * (1.0 - pull);
            C[1] = L[1] + (C[1] - L[1]) * std::max(0.08, 1.0 - pull * 1.35);
        }
        if (trace && (voidr || voidl || yaw != 0))
            std::fprintf(stderr, "camvoid %llu: player %d's camera: left %d right %d -> swing %.2f%s\n", (unsigned long long)g_frames, PID + 1, voidl, voidr, yaw, blocked ? " (blocked)" : "");
    }
    // No jumps (the no-swing camera): where it sits about him moves no more in a step than the stick's quickest turn
    // would move it, the rest eased over a few steps -- the rules above each have an edge where they hand over (the
    // game's arm cut short at a bank, the low rule, the sphere's side lines), and at each the camera jumped a hand's
    // width in one picture. Only to a place he sees with nothing between it and where the rules
    // put it (else at once, as they have it: never through a wall)
    if (sm64ds_cam_no_swing()) {
        extern void *gPlayers[];
        static double poff[3] = {0, 0, 0};
        static uint64_t pat = 0;
        if (const uint8_t *pb = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId])) {
            const int32_t *pp = reinterpret_cast<const int32_t *>(pb + 0x5c);
            const double P[3] = { pp[0] * k, pp[1] * k + 60, pp[2] * k };
            double off[3] = { C[0] - P[0], C[1] - P[1], C[2] - P[2] };
            // (not while the void past the room's edge is in view: eased, its pull-in took 2-5 pictures to hide it -- the
            //  user's black patches by the lobby's side doors)
            if (pat && pat + 4 >= g_frames && !void_now) {   // (going on from the last step: not after a cut or a pause in the rules)
                const double dv = std::sqrt((off[0] - poff[0]) * (off[0] - poff[0]) + (off[1] - poff[1]) * (off[1] - poff[1]) + (off[2] - poff[2]) * (off[2] - poff[2]));
                const double ol = std::sqrt(off[0] * off[0] + off[1] * off[1] + off[2] * off[2]);
                const double legit = cstep(ol * 0.08 + 8.0);   // (~4.6 degrees of turn a step, and a little)
                if (dv > legit) {
                    const double f = std::max(cfrac(0.4), legit / dv);
                    const double N[3] = { P[0] + poff[0] + (off[0] - poff[0]) * f, P[1] + poff[1] + (off[1] - poff[1]) * f, P[2] + poff[2] + (off[2] - poff[2]) * f };
                    auto clear = [&](const double *a0, const double *b0, double ext) {   // a line, run on past b by ext
                        const double d[3] = { b0[0] - a0[0], b0[1] - a0[1], b0[2] - a0[2] };
                        const double dl = std::max(1e-3, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
                        const int a[3] = { fx(a0[0]), fx(a0[1]), fx(a0[2]) };
                        const int b[3] = { fx(b0[0] + d[0] / dl * ext), fx(b0[1] + d[1] / dl * ext), fx(b0[2] + d[2] / dl * ext) };
                        int h[6];
                        return !sm64ds_cam_line(cam, a, b, h) && !sm64ds_cam_line(cam, b, a, h);
                    };
                    if (clear(P, N, margin) && clear(C, N, 0.0)) {
                        for (int i = 0; i < 3; ++i) { C[i] = N[i]; off[i] = N[i] - P[i]; }
                        if (trace) std::fprintf(stderr, "camease %llu: a %.0f-unit jump eased to %.0f\n", (unsigned long long)g_frames, dv, dv * f);
                    }
                }
            }
            std::memcpy(poff, off, sizeof poff);
            pat = g_frames;
        }
    }
    sp[3] = fx(C[0]);
    sp[4] = fx(C[1]);
    sp[5] = fx(C[2]);
    // and the look-at with it: left in the wall, the view centred on the bricks and he slipped out of the
    // frame in a corner (still losing Yoshi in the corner). Eased back when it frees
    {
        static double lofs[3] = {0, 0, 0};
        double want[3] = {0, 0, 0};
        if (base_moved) for (int i = 0; i < 3; ++i) want[i] = L[i] - sp[i] * k;
        for (int i = 0; i < 3; ++i) lofs[i] = base_moved ? want[i] : lofs[i] * (1.0 - cfrac(0.15));
        for (int i = 0; i < 3; ++i) sp[i] += fx(lofs[i]);
    }
    // squeezed: the view aimed out, level less 7 degrees, the tilt on top (up +), between ~70 down and ~55 up
    g_squeeze_s += ((g_squeezed_now ? 1.0 : 0.0) - g_squeeze_s) * cfrac(0.12);
    if (g_squeeze_s < 1e-3) g_squeeze_s = 0;
    if (g_squeeze_s > 0) {
        const double hl = std::hypot(u[0], u[2]);
        if (hl > 1e-3) {
            const double vp = std::clamp(-0.12 + (double)g_pitch_v, -1.2, 0.95), D = 300;
            const double T[3] = { -u[0] / hl * std::cos(vp), std::sin(vp), -u[2] / hl * std::cos(vp) };   // (the aim out)
            // (the view's direction eased between his look-at's and the aim -- not the points: they lie at very different
            //  distances, and a fifth of the way between turned the view 67 degrees in a step)
            double V[3] = { sp[0] * k - C[0], sp[1] * k - C[1], sp[2] * k - C[2] };
            const double vl = std::max(1e-6, std::sqrt(V[0] * V[0] + V[1] * V[1] + V[2] * V[2]));
            double W[3];
            for (int i = 0; i < 3; ++i) W[i] = V[i] / vl * (1 - g_squeeze_s) + T[i] * g_squeeze_s;
            const double wl = std::max(1e-6, std::sqrt(W[0] * W[0] + W[1] * W[1] + W[2] * W[2]));
            for (int i = 0; i < 3; ++i) sp[i] = fx(C[i] + W[i] / wl * D);
            if (trace) std::fprintf(stderr, "camsqueeze %llu: %.2f, aim %.0f deg\n", (unsigned long long)g_frames, g_squeeze_s, vp * 57.3);
        }
    }
}

// In play the camera never comes off player one: whatever moved the view (the game's own camera,
// the stick's tilt, the clearance above), if he would sit more than 18 degrees off its centre the
// view turns back toward him until he is at 18 -- the camera stays where it is. Not in cutscenes,
// menus or the cannon (sm64ds_cam_pitch's "play"), not in a first-person view (the camera at him).
// While the right stick tilts the view he may sit further out, to just inside the picture's edge. dCamera_c::
// Render calls it last (hostfix_manual.json), with its look-at and position, in 20.12.
// First-person look (the port's; hold L2 on a controller): the picture from player one's head, the right
// stick turning it -- all the way round, and up and down to 80 degrees. Only the picture: the game's own
// camera (and so which way the stick will move him after) stays as it was, and he stands still while
// the host holds it (the host sends no movement). From the camera's heading as the look begins, level.
// The DS has no free look of its own (its one first-person state is the cannon's aim).
static bool g_look_on;
static bool look_on_now() { return g_look_on; }
static int32_t g_look_x, g_look_y;   // the right stick while looking, -4096..4096 (right +, up +)
EXPORT("game_look") void game_look(uint32_t on, int32_t x, int32_t y) { g_look_on = on != 0; g_look_x = x; g_look_y = y; }
static bool cam_look(int *sp) {
    static bool was = false;
    static double yaw = 0, pitch = 0;   // radians: yaw about the world's up (0: +z), pitch up +
    extern void *gPlayers[];
    const uint8_t *pb = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]);
    const bool cannon = pb && (_ZN7daPly_c16IsInsideOfCannonEv(gPlayers[gLocalPlayerId]) || _ZN7daPly_c22IsBeingShotOutOfCannonEv(gPlayers[gLocalPlayerId]));
    const bool play = pb && g_meter_frame_seen() && !(gGamePaused | data_0209f20c | gVsExitScreenActive) && !cannon && !in_painting(gLocalPlayerId) && !cam_scene(gCamera);
    if (!g_look_on || !play) { was = false; return false; }
    if (!was) {   // the camera's own heading as it begins (look-at less position), level
        yaw = std::atan2((double)(sp[0] - sp[3]), (double)(sp[2] - sp[5]));
        pitch = 0;
        was = true;
    }
    // full tilt: ~2.6 degrees a DS step (the stick's square, a gentle start), as the camera's own turn speed
    auto rate = [](int32_t v) { const double t = v / 4096.0; return t * std::fabs(t) * 0.045 * (g_cam_max / (double)0x2c0) * cstep(1.0); };
    yaw -= rate(g_look_x);
    pitch = std::clamp(pitch + rate(g_look_y), -1.40, 1.40);
    const int32_t *pp = reinterpret_cast<const int32_t *>(pb + 0x5c);
    const double head = 120.0 * 4096;   // a character's eyes, above his feet (world units, 20.12)
    const double dx = std::sin(yaw) * std::cos(pitch), dy = std::sin(pitch), dz = std::cos(yaw) * std::cos(pitch);
    const double far = 1000.0 * 4096;
    sp[3] = pp[0]; sp[4] = pp[1] + (int)head; sp[5] = pp[2];
    sp[0] = sp[3] + (int)std::lround(dx * far); sp[1] = sp[4] + (int)std::lround(dy * far); sp[2] = sp[5] + (int)std::lround(dz * far);
    return true;
}
void sm64ds_cam_keep(int *sp) {
    if (static const bool pt = std::getenv("SM64DS_PAINT_TRACE") != nullptr; pt)   // debugging: the camera the game asks for, each step
        std::fprintf(stderr, "paintcam %u: in %d at %d %d %d looking at %d %d %d\n", (unsigned)g_frames, (int)in_painting(gLocalPlayerId), sp[0] >> 12, sp[1] >> 12, sp[2] >> 12, sp[3] >> 12, sp[4] >> 12, sp[5] >> 12);
    if (cam_look(sp)) return;
    if (g_ds_play && !g_cam_modern) return;   // (Play as on the DS: the game's camera as it is)
    if (g_squeeze_s_[gLocalPlayerId & 3] > 0.05 && !in_painting(gLocalPlayerId)) return;   // (squeezed in beside him: the view aimed out -- he is faded beside the camera)
    // Going into a painting the camera holds still, where it was as he went through the canvas: the game's
    // own camera follows him down behind it, and the view panned down; first of
    // all, as the meter hides and the checks below would skip it
    {
        static int held[6];
        static bool holding = false;
        if (in_painting(gLocalPlayerId)) {
            if (!holding) { std::memcpy(held, sp, sizeof held); holding = true; }
            std::memcpy(sp, held, sizeof held);
            return;
        }
        holding = false;
    }
    if (cam_scene(gCamera)) return;   // (a scene's shots: the game's -- Lakitu's, looking away from him on purpose)
    static uint64_t stick_at = 0;
    if (g_cam_y) stick_at = g_frames;
    extern void *gPlayers[];
    const uint8_t *pb = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]);
    if (!pb) return;   // (SM64DS_CAM: Render does not call it)
    // while the right stick tilts the view (and a second after), he may go toward the picture's edge
    // but not off it: the view's half height less 6 degrees (his feet in the picture)
    const bool tilting = stick_at && stick_at + 60 > g_frames;
    const bool cannon = _ZN7daPly_c16IsInsideOfCannonEv(gPlayers[gLocalPlayerId]) || _ZN7daPly_c22IsBeingShotOutOfCannonEv(gPlayers[gLocalPlayerId]);
    if (!g_meter_frame_seen() || (gGamePaused | data_0209f20c | gVsExitScreenActive) || cannon || cam_player_looking()) return;   // (the look: he is meant to leave the middle)
    if (const int c = sm64ds_coop_n(); c > 1 && gLocalPlayerId < 4) {   // (co-op: a camera framing a group aims at its middle --
        int n = 0;                                                       // it stayed on player 1; this pulled it back)
        for (int m = 0; m < c && m < 4; ++m) n += gPlayers[m] && g_group[m] == gLocalPlayerId && (m == gLocalPlayerId || coop_up(m, false));
        if (n >= 2) return;
    }
    const double k = 1.0 / 4096;
    const double C[3] = { sp[3] * k, sp[4] * k, sp[5] * k };
    double f[3] = { sp[0] * k - C[0], sp[1] * k - C[1], sp[2] * k - C[2] };
    const double y[3] = { *reinterpret_cast<const int32_t *>(pb + 0x5c) * k - C[0], *reinterpret_cast<const int32_t *>(pb + 0x60) * k + 50 - C[1],
                          *reinterpret_cast<const int32_t *>(pb + 0x64) * k - C[2] };
    const double lf = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]), ly = std::sqrt(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]);
    if (lf < 1 || ly < 120) return;   // first person (or nearly): the camera at him
    const double fu[3] = { f[0] / lf, f[1] / lf, f[2] / lf }, yu[3] = { y[0] / ly, y[1] / ly, y[2] / ly };
    const double cosv = std::clamp(fu[0] * yu[0] + fu[1] * yu[1] + fu[2] * yu[2], -1.0, 1.0), ang = std::acos(cosv);
    extern int sm64ds_true_fov;
    const double lim = tilting ? std::max(18.0 / 57.2958, sm64ds_true_fov * 6.283185307179586 / 65536.0 - 6.0 / 57.2958) : 18.0 / 57.2958;
    if (ang <= lim) return;
    // the view direction turned toward him, in the plane of the two, to lim off him
    double w[3] = { fu[0] - cosv * yu[0], fu[1] - cosv * yu[1], fu[2] - cosv * yu[2] };
    const double lw = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
    double d[3];
    for (int i = 0; i < 3; ++i) d[i] = lw > 1e-6 ? yu[i] * std::cos(lim) + w[i] / lw * std::sin(lim) : yu[i];
    sp[0] = sp[3] + (int)std::lround(d[0] * lf * 4096);
    sp[1] = sp[4] + (int)std::lround(d[1] * lf * 4096);
    sp[2] = sp[5] + (int)std::lround(d[2] * lf * 4096);
    static const bool trace = std::getenv("SM64DS_AIM_TRACE") != nullptr;
    if (trace) std::fprintf(stderr, "camkeep %llu: view %.1f deg off him, turned back to 18\n", (unsigned long long)g_frames, ang * 57.2958);
}

// The right stick's free camera. Once the stick turns the follow camera, its yaw stays
// where the stick left it -- the camera keeps its direction and follows the player's
// position, where the DS's swings back behind the player or drags round as he runs.
// The game's own limits still win: a fixed or radial camera, a view object that sets the
// area's direction, a wall the camera turns away from, and the recentre button all hand
// the yaw back to the game until the stick turns it again (dCamera_c::func_02009e70,
// hostfix_manual.json). A new area, or a frame the follow camera did not run (a cutscene,
// a door), starts afresh.
static int16_t g_free_yaw;
static uint64_t g_slide_at_[4] = {}, g_drift_quiet_[4] = {};   // (the no-swing camera, each player's: its last slide off a wall; no drift until)
static bool g_free_on;
static uint64_t g_free_frame;
static int g_free_sub = -999;
extern "C" int sm64ds_cam_no_swing();
extern "C" int sm64ds_cam_free_active(int mode_ok) {
    if (g_ds_play && !g_cam_modern) return 0;   // (Play as on the DS: the DS's drag and swing back)
    if (mode_ok && sm64ds_cam_no_swing() && g_meter_frame_seen() && !(gGamePaused | data_0209f20c | gVsExitScreenActive)) return 1;   // (from the first frame)
    return g_free_on && g_free_frame + 4 >= g_frames;
}
// The no-swing camera (indoors and close to corners above all): one player with the Modern camera, the follow
// camera's yaw moves only when the right stick turns it or L recentres it -- held from the first frame, not only
// once the stick has turned it. The DS's swings are gone: the drag round as he runs, the ease back behind him, and
// the swing off a wall between him and the camera (d_camera.cpp's wall turn, hostfix_manual.json), which also
// stopped the stick turning toward the wall. The spring arm (sm64ds_cam_clear) brings the camera in at walls
// instead, and rises over him in a tight corner. Fixed, radial, view-object and eight-direction cameras are as they
// were. VS and co-op keep the DS's camera. SM64DS_CAM_SWING=1: the swings back (test runs)
extern "C" int sm64ds_coop_n(void);
extern "C" int sm64ds_cam_no_swing() {
    extern unsigned char gGameMode;
    static const bool swing = std::getenv("SM64DS_CAM_SWING") && std::atoi(std::getenv("SM64DS_CAM_SWING")) == 1;
    (void)gGameMode;
    return !swing && g_cam_modern;   // (VS and co-op too, each player's camera its own)
}
// whose camera runs now (another player's swapped into gCamera, else player 1's -- or the one this game is)
static int cam_pid() { return g_cam_depth ? (g_cam_cur & 3) : (gLocalPlayerId & 3); }
// a camera put somewhere new (func_0200cf40, the game's reset: a respawn, a door, co-op putting a camera behind its
// player; or VS's bt_cam_behind): its held yaw taken afresh from it, not put back where it was
void sm64ds_cam_free_forget() { g_free_on = false; }   // (C++: d_camera.cpp's func_0200cf40 calls it from outside its extern "C" block)
// The stick's way held through a view that changes by itself (the no-swing camera; modern third-person games do
// it): while the left stick is held one way, the input yaw it moves the player by stays as it was when the stick
// was pushed -- a recentre (L), a door's cut, an area's set view no longer bend his run, or the line of a jump --
// until the stick is let go, turned more than 40 degrees, or the right stick turns the camera (then he turns with
// it, as he always has). func_0203dafc's v: the camera's input yaw (dCamera_c::Behavior, hostfix_manual.json)
extern "C" int sm64ds_input_yaw_hold(int v) {
    const int k = cam_pid();   // (each player's own: their stick, their camera)
    static bool on_[4] = {};
    static int16_t held_[4] = {};
    static double way_[4] = {};
    static int sub_[4] = {-999, -999, -999, -999};
    static uint64_t last_[4] = {};
    bool &on = on_[k]; int16_t &held = held_[k]; double &way = way_[k]; int &sub = sub_[k]; uint64_t &last = last_[k];
    if (gCurrentSublevel != sub || last + 4 < g_frames) on = false;   // (a new place, or a gap: afresh)
    sub = gCurrentSublevel; last = g_frames;
    PortInput pin{};
    const bool have_in = port_input(k, pin);
    const double sx = have_in ? pin.sx : 0, sy = have_in ? pin.sy : 0;
    const double mag = std::sqrt(sx * sx + sy * sy);
    // (the held camera's own yaw: the DS's mInputYawLag -- its catch-up for a camera that swings -- drifted it by up to
    //  60 degrees as the follow pulled the camera in, him running back toward it)
    if (sm64ds_cam_no_swing() && g_free_on && g_free_frame + 2 >= g_frames) v = g_free_yaw;
    if (!sm64ds_cam_no_swing() || g_cam_x || mag < 900) { on = false; return v; }
    const double a = std::atan2(sx, sy);
    double d = std::fabs(a - way);
    if (d > 3.14159265358979) d = 2 * 3.14159265358979 - d;
    if (!on || d > 0.70) { on = true; held = static_cast<int16_t>(v); way = a; return v; }
    if (static const bool tr = std::getenv("SM64DS_CAM_HOLD_TRACE") != nullptr; tr && static_cast<int16_t>(v - held) != 0)
        std::fprintf(stderr, "camhold %llu: player %d view yaw %d, the stick's way held at %d\n", (unsigned long long)g_frames, k + 1, static_cast<int16_t>(v), held);
    return held;
}
// (pos, look: dCamera_c's, 20.12 x y z) the follow's last word, while the no-swing camera holds the yaw: the camera
// turned back onto it about the look-at, level, at the distance it has
// Too tight behind him (the corridor test: running back toward the camera, then along the wall, it came in onto
// his cap): the camera slides round to the nearest yaw with room -- the smallest turn, eased, and held there (as
// modern third-person cameras slide toward an open side before anything else). Never while the right stick turns it
extern "C" int sm64ds_cam_line(void *cam, const int *a, const int *b, int *hit);
// Flying (the wing cap -- the DS's camera mode 6): its camera eases its height by at most 20 units a step and is never
// under his look-at, so on a climb (~40 a step, 93 at the take-off) it trailed below him and the view stayed level,
// the sky he flew into above the picture ("stop us from flying higher properly with the wing
// cap?"). The Modern camera: the height eases by up to 64 a step, and nose up it goes under him along his climb --
// up to half the arm below the look-at (~27 degrees up, as the DS's most over him), more the steeper -- looking up
// past him into where he is going; never under the ground's clearance or over the ceiling's (the DS's own bounds).
// Nose level or down: the DS's. Called by the follow (dCamera_c::func_02009e70, hostfix_manual.json) as it eases
// the height: want, the height it eases to; dist, the arm; all 20.12
static uint64_t g_fly_at_[4];
extern "C" void sm64ds_cam_fly(int mode6, int pitch, int *want, int dist, int look_y, int floor_y, int ceil_y, int *lim) {
    static const bool off = std::getenv("SM64DS_CAM_FLY") && std::atoi(std::getenv("SM64DS_CAM_FLY")) == 0;   // (test runs: the DS's)
    if (off || !mode6 || !g_cam_modern || cam_player_in_cannon() || cam_scene(gCamera)) return;
    if (!g_meter_frame_seen() || (gGamePaused | data_0209f20c | gVsExitScreenActive)) return;
    g_fly_at_[cam_pid()] = g_frames;
    *lim = 0x40000;
    const int16_t p = static_cast<int16_t>(pitch);   // (his flight's pitch: + nose up, at most 60 degrees)
    if (p <= 0) return;
    const double s = std::min(0.5, std::sin(p * (3.14159265358979 / 32768.0)) * 0.8);
    int64_t w = std::min<int64_t>(*want, static_cast<int64_t>(look_y) - std::llround(dist * s));
    w = std::max<int64_t>(w, floor_y);
    w = std::min<int64_t>(w, ceil_y);
    if (static const bool tr = std::getenv("SM64DS_CAM_FLY_TRACE") != nullptr; tr)
        std::fprintf(stderr, "camfly %llu: pitch %.0f deg, arm %.0f, height %.0f -> %.0f over the look-at\n", (unsigned long long)g_frames,
                     p * 360.0 / 65536.0, dist / 4096.0, (static_cast<double>(*want) - look_y) / 4096.0, (static_cast<double>(w) - look_y) / 4096.0);
    *want = static_cast<int>(w);
}
static bool cam_flying() { return g_fly_at_[cam_pid()] && g_fly_at_[cam_pid()] + 4 >= g_frames; }
extern "C" void sm64ds_cam_hold_pos(int *pos, const int *look) {
    if (!sm64ds_cam_no_swing() || !g_free_on || g_free_frame != g_frames) return;
    const double dx = pos[0] - look[0], dz = pos[2] - look[2];
    const double h = std::sqrt(dx * dx + dz * dz);
    if (h < 4096) return;
    extern void *gPlayers[];
    if (const uint8_t *pb = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]); pb && gCamera) {
        const int32_t *pp = reinterpret_cast<const int32_t *>(pb + 0x5c);
        const int P[3] = { pp[0], pp[1] + (60 << 12), pp[2] };
        const double hh = h / 4096.0, dy = (pos[1] - P[1]) / 4096.0;
        const double want = 320;                    // (room the camera wants behind him, level: the follow pushes it back out)
        // how far out along an arm at yaw a is clear (level units; tested out to the room wanted, however short the
        // arm is now -- the follow brings it back out where it can: tested to its length, a camera already pushed in
        // by a wall found no yaw better than another, and slid only once on his cap)
        const double tl = std::max(hh, want), ty = dy * tl / hh, tlen = std::sqrt(tl * tl + ty * ty);
        // (from him and from the look-at, as the drawn camera's arm runs: the look-at leads off to his side, and a
        //  doorway's post by it cut the arm to 30 units while the line from him passed it)
        auto room1 = [&](const int *O, double a) -> double {
            const double e = (tlen + 40) / tlen;
            const int b[3] = { O[0] + static_cast<int>(std::sin(a) * tl * e * 4096), O[1] + static_cast<int>(ty * e * 4096), O[2] + static_cast<int>(std::cos(a) * tl * e * 4096) };
            int hit[6];
            if (!sm64ds_cam_line(gCamera, O, b, hit)) return tl;
            const double hx = (hit[0] - O[0]) / 4096.0, hz = (hit[2] - O[2]) / 4096.0;
            return std::max(0.0, std::sqrt(hx * hx + hz * hz) - 40);
        };
        int lh[6];
        const bool look_ok = !sm64ds_cam_line(gCamera, P, look, lh);   // (a look-at in a door or a wall: from him alone)
        auto room = [&](double a) -> double { return look_ok ? std::min(room1(P, a), room1(look, a)) : room1(P, a); };
        const double a0 = g_free_yaw * 3.14159265358979 / 32768.0;
        // (only while he moves, and not just after the stick turned it: standing still the camera stays where it was
        // put -- the slide undid every turn into a small room's walls)
        static int32_t prev_[4][3];
        static uint64_t prev_f_[4] = {};
        int32_t (&prev)[3] = prev_[cam_pid()];
        uint64_t &prev_f = prev_f_[cam_pid()];
        const bool fresh = prev_f + 4 >= g_frames;
        const double mv = fresh ? std::hypot((pp[0] - prev[0]) / 4096.0, (pp[2] - prev[2]) / 4096.0) : 0;
        std::memcpy(prev, pp, sizeof prev); prev_f = g_frames;
        const bool moving = mv / (std::max(1, sm64ds_native_part(4096)) / 4096.0) > 4;
        // (the slide is off -- the camera turns only with the stick, L and the
        //  drift; in a tight spot it comes in low and he fades. SM64DS_CAM_SLIDE=1 brings it back for test runs)
        static const bool slide_on = std::getenv("SM64DS_CAM_SLIDE") && std::atoi(std::getenv("SM64DS_CAM_SLIDE")) == 1;
        const double r0 = (!slide_on || g_cam_x || !moving || g_frames < g_drift_quiet_[cam_pid()]) ? want : room(a0);
        if (r0 < want) {
            double best = a0, best_room = room(a0);
            // (no further than 60 degrees: in a tight spot the camera now comes in low and he fades, the way ahead
            //  showing -- the swing round to his front, kept for a dead end, flipped the view to face the wall or the
            //  bank he was walking into)
            const int kmax = 7;
            for (int k = 1; k <= kmax && best_room < want; ++k)
                for (int sg = -1; sg <= 1; sg += 2) {
                    const double a = a0 + sg * k * 0.14, r = room(a);
                    if (r >= want || r > best_room + 80) { best = a; best_room = r; if (r >= want) break; }
                }
            int step = static_cast<int16_t>(static_cast<int>(std::lround(best * 32768.0 / 3.14159265358979)) - g_free_yaw);
            const int lim = r0 < 120 ? 0x400 : r0 < 220 ? 0x280 : 0x180;   // (the tighter, the quicker: 5.6 to 2.1 degrees a step)
            step = std::clamp(step, -lim, lim);
            g_free_yaw = static_cast<int16_t>(g_free_yaw + step);
            if (step) g_slide_at_[cam_pid()] = g_frames;
            if (static const bool tr = std::getenv("SM64DS_CAM_HOLD_TRACE") != nullptr; tr)
                std::fprintf(stderr, "camslide %llu: room %.0f of %.0f -> toward %.0f deg (room %.0f), step %d\n", (unsigned long long)g_frames, room(a0), want,
                             best * 57.2958, best_room, step);
        }
    }
    const double a = g_free_yaw * 3.14159265358979 / 32768.0;   // (Vec3_RotateYAndTranslate's: +z at 0, +x at 0x4000)
    // The arm at its own length -- the length the game's follow keeps in the open, remembered per player -- on the held
    // yaw, then no further out than the way is clear, 30 short of the wall, its height scaled with it. Kept at the length
    // a wall had pushed it to, or put back past the wall: the game drew from up over his head looking down, or from
    // behind the wall, where it left pieces of the room out (black patches on the lobby floor)
    static double full_[4] = {};
    double &full = full_[cam_pid()];
    // (growing back out once clear by at most ~40 units a step, as the game's follow eases: put back at once, the
    //  camera leapt 350 units in a step -- read as a cut, the clearance stood aside 1.5 s)
    double want = std::max(h, std::min(full, h + sm64ds_native_part(40 << 12)));
    // (and no steeper than ~29 degrees over the look-at: the game sets its height for a camera ~800 out, and close in
    //  -- walls about -- it stood near straight over him, looking down, then dropped into him: jerks on a
    //  slow pan in the lobby)
    const int dy = static_cast<int>(std::min<double>(pos[1] - look[1], want * 0.55));
    pos[1] = look[1] + dy;
    pos[0] = look[0] + static_cast<int>(std::lround(std::sin(a) * want));
    pos[2] = look[2] + static_cast<int>(std::lround(std::cos(a) * want));
    bool blocked = false;
    if (gCamera) {
        int hit[6];
        if (sm64ds_cam_line(gCamera, look, pos, hit)) {
            const double hx = (hit[0] - look[0]) / 4096.0, hz = (hit[2] - look[2]) / 4096.0;
            const double keep = std::max(8.0, std::sqrt(hx * hx + hz * hz) - 30.0) * 4096.0;
            if (keep < want) {
                blocked = true;
                pos[0] = look[0] + static_cast<int>(std::lround(std::sin(a) * keep));
                pos[2] = look[2] + static_cast<int>(std::lround(std::cos(a) * keep));
                pos[1] = look[1] + static_cast<int>(std::lround(dy * keep / want));
            }
        }
    }
    if (!blocked) full = h;   // (the open: the game's own length, as it eases)
}
extern "C" int sm64ds_cam_held_yaw() { return g_free_yaw; }
// A door, its swing's camera (dCamera_c::mFlags 0xc00, d_a_door.cpp) within 115 units of it: not drawn -- the DS's camera
// follows the player through the doorway as the door shuts, and it filled the picture. The Modern camera only
extern "C" int sm64ds_door_hide(const void *door) {
    if (!g_cam_modern || !gCamera || !door) return 0;
    const uint8_t *c = static_cast<const uint8_t *>(gCamera);
    if (!(*reinterpret_cast<const uint32_t *>(c + 0x154) & 0xc00)) return 0;
    const int32_t *cp = reinterpret_cast<const int32_t *>(c + 0x8c), *dp = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(door) + 0x5c);
    const double dx = (cp[0] - dp[0]) / 4096.0, dy = (cp[1] - dp[1] - (100 << 12)) / 4096.0, dz = (cp[2] - dp[2]) / 4096.0;
    return dx * dx + dy * dy + dz * dz < 115.0 * 115.0;
}
extern "C" int sm64ds_player_sliding(void *);   // on his seat or his front down a slope (hostfix_manual.json)
extern "C" int sm64ds_cam_free_yaw(int yaw, int mode_ok, int auto_turn) {
    const bool play = g_meter_frame_seen() && !(gGamePaused | data_0209f20c | gVsExitScreenActive);
    if (gCurrentSublevel != g_free_sub || g_free_frame + 4 < g_frames) { g_free_sub = gCurrentSublevel; g_free_on = false; }
    g_free_frame = g_frames;
    if (static const bool tr = std::getenv("SM64DS_CAM_HOLD_TRACE") != nullptr; tr)
        std::fprintf(stderr, "camfree %llu: player %d game yaw %d mode_ok %d auto %d stick %d on %d held %d\n", (unsigned long long)g_frames, cam_pid() + 1, (int)static_cast<int16_t>(yaw), mode_ok, auto_turn, g_cam_x, (int)g_free_on, (int)g_free_yaw);
    if (!mode_ok || !play || (g_ds_play && !g_cam_modern)) { g_free_on = false; return yaw; }   // (Play as on the DS: the game's yaw)
    if (sm64ds_cam_no_swing()) {   // (auto_turn: bit 0 recentring -- the game's until it is behind him; bit 1 a turn to a target -- not taken)
        if (auto_turn & 1) { g_free_on = false; g_drift_quiet_[cam_pid()] = g_frames + 60; return yaw; }
        if (g_cam_x && g_free_on) {   // (turned by hand: the held yaw turned by the stick's own rate -- not the game's
            // yaw, which a small room's walls put back every frame (KeepPosOutOfWalls), the turn undone; then left there
            // a moment, ~1.5 s, before it drifts)
            const int r = sm64ds_native_part(cam_rate_ds());
            g_free_yaw = static_cast<int16_t>(g_free_yaw + (g_cam_x > 0 ? -r : r));
            g_drift_quiet_[cam_pid()] = g_frames + 90;
            return g_free_yaw;
        }
        if (!g_free_on) { g_free_on = true; g_free_yaw = static_cast<int16_t>(yaw); return yaw; }
        // Super Mario Odyssey's drift (running with some sideways in it, the camera eases round
        // behind the way he is going -- gently, quicker the faster he goes and the more sideways, gone as it lines up.
        // Never toward his front (running back at the camera turns nothing), not standing still, not for a moment after
        // the stick or L turned it, nor just after a wall slid it (the two would pull against each other)
        {
            extern void *gPlayers[];
            static int32_t prev_[4][3];
            static uint64_t prev_f_[4] = {};
            static bool have_[4] = {};
            int32_t (&prev)[3] = prev_[cam_pid()];
            uint64_t &prev_f = prev_f_[cam_pid()];
            bool &have = have_[cam_pid()];
            const uint8_t *pb = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]);
            if (pb) {
                const int32_t *pp = reinterpret_cast<const int32_t *>(pb + 0x5c);
                const bool fresh = have && prev_f + 4 >= g_frames;
                const double dx = fresh ? (pp[0] - prev[0]) / 4096.0 : 0, dz = fresh ? (pp[2] - prev[2]) / 4096.0 : 0;
                std::memcpy(prev, pp, sizeof prev); prev_f = g_frames; have = true;
                const double part = std::max(1, sm64ds_native_part(4096)) / 4096.0;   // (this call's share of a DS step)
                const double v = std::sqrt(dx * dx + dz * dz) / part;                 // (units a DS step)
                static const bool no_drift = std::getenv("SM64DS_CAM_DRIFT") && std::atoi(std::getenv("SM64DS_CAM_DRIFT")) == 0;
                // (flying -- the wing cap: the DS's own swing behind him, a twentieth of the way a step and up to ~8 degrees,
                //  whichever way he heads -- at the drift's pace he banked off the side of the picture)
                const bool fly = cam_flying();
                if (!no_drift && fresh && v > 4 && v < (fly ? 400 : 200) && g_frames >= g_drift_quiet_[cam_pid()] && g_frames >= g_slide_at_[cam_pid()] + 60) {
                    const double pi = 3.14159265358979;
                    const double want = std::atan2(dx, dz) + pi, cur = g_free_yaw * pi / 32768.0;
                    double d = std::remainder(want - cur, 2 * pi);
                    // (down a slide, faster than he runs: round its bends the drift fell up to 90 degrees behind, the view on
                    //  his side and front, the way ahead out of it -- up to flying's pace, by his speed)
                    const double sl = !fly && sm64ds_player_sliding(const_cast<uint8_t *>(pb)) ? std::clamp((v - 30) / 25.0, 0.0, 1.0) : 0.0;
                    if (fly || sl > 0 || std::fabs(d) < 2.36) {   // (within 135 degrees of behind him: not running back at it)
                        const double sp = fly ? 1.0 : std::clamp(v / 28.0, 0.0, 1.0);
                        const double turn = fly ? std::clamp(d * 0.05, -0x600 * pi / 32768.0, 0x600 * pi / 32768.0) : std::clamp(d * (0.012 * sp + 0.038 * sl), -0x600 * pi / 32768.0, 0x600 * pi / 32768.0);
                        const int step = sm64ds_native_part(static_cast<int>(std::lround(turn * 32768.0 / pi)));
                        g_free_yaw = static_cast<int16_t>(g_free_yaw + step);
                        if (static const bool tr = std::getenv("SM64DS_CAM_HOLD_TRACE") != nullptr; tr && step)
                            std::fprintf(stderr, "camdrift %llu: speed %.0f, %.0f deg off behind -> %d\n", (unsigned long long)g_frames, v, d * 57.3, step);
                    }
                }
            }
        }
        return g_free_yaw;
    }
    if (auto_turn) { g_free_on = false; return yaw; }
    if (g_cam_x) { g_free_on = true; g_free_yaw = static_cast<int16_t>(yaw); return yaw; }
    return g_free_on ? g_free_yaw : yaw;
}
extern "C" void sm64ds_cam_mode_trace(int mode, unsigned flags, int view_type, int mode_flags) {   // SM64DS_CAM_MODE_TRACE (debugging)
    static const bool on = std::getenv("SM64DS_CAM_MODE_TRACE") != nullptr;
    if (on && g_frames % 20 < 2) std::fprintf(stderr, "cammode %llu: mode %d flags %08x view %d modeflags %x stick %d\n", (unsigned long long)g_frames, mode, flags, view_type, mode_flags, g_cam_x);
}
void sm64ds_cam_state_trace(int st, unsigned flags, int has_target, int mode_flags) { sm64ds_cam_mode_trace(st, flags, has_target, mode_flags); }   // (C++ callers)
// The fixed camera (UpdateFixedCamera: the castle lobby's) places itself from a view object and
// takes no turn buttons, so the right stick did nothing there (the lobby's camera would
// not turn). The stick's turn builds up a yaw the camera's place is swung by, about the point it
// looks at; it stays until the area changes. v, at: 20.12 world positions (Vector3).
static int32_t g_fixed_yaw;
static int g_fixed_sub = -999;
static bool g_fixed_back;
// (cam_ctx: each camera's own -- player 1's kept while another's steps, the other's kept for its next step)
struct CamCtx {
    bool have;
    int32_t cam_x, cam_y, turned;
    float pitched, pitch_v;
    int pitch_sub, free_sub, fixed_sub;
    int16_t free_yaw;
    bool free_on;
    uint64_t free_frame;
    int32_t fixed_yaw;
    bool fixed_back;
};
static CamCtx g_cam_ctx[4];
static void cam_ctx_save(CamCtx &c) {
    c = {true, g_cam_x, g_cam_y, g_cam_turned, g_cam_pitched, g_pitch_v, g_pitch_sub, g_free_sub, g_fixed_sub, g_free_yaw, g_free_on, g_free_frame, g_fixed_yaw, g_fixed_back};
}
static void cam_ctx_load(const CamCtx &c) {
    g_cam_x = c.cam_x; g_cam_y = c.cam_y; g_cam_turned = c.turned; g_cam_pitched = c.pitched; g_pitch_v = c.pitch_v; g_pitch_sub = c.pitch_sub;
    g_free_sub = c.free_sub; g_fixed_sub = c.fixed_sub; g_free_yaw = c.free_yaw; g_free_on = c.free_on; g_free_frame = c.free_frame; g_fixed_yaw = c.fixed_yaw; g_fixed_back = c.fixed_back;
}
static void cam_ctx_in(int pid) {   // (player 1's put aside; player pid's own, its right stick its own -- or its group's)
    cam_ctx_save(g_cam_ctx[0]);
    if (pid <= 0 || pid > 3) return;
    CamCtx &c = g_cam_ctx[pid];
    if (!c.have) c = {true, 0, 0, 0, 0.0f, 0.0f, -999, -999, -999, 0, false, 0, 0, false};
    PortInput in{};
    const bool have = port_input(pid, in);
    c.cam_x = have ? in.cx : 0;
    c.cam_y = have ? in.cy : 0;
    c.turned = g_cam_ctx[0].turned; c.pitched = g_cam_ctx[0].pitched;   // (the host's turn bookkeeping is player 1's picture's)
    cam_ctx_load(c);
}
static void cam_ctx_out(int pid) {
    if (pid > 0 && pid <= 3) cam_ctx_save(g_cam_ctx[pid]);
    cam_ctx_load(g_cam_ctx[0]);
}
static void cam_ctx_reset() { for (CamCtx &c : g_cam_ctx) c.have = false; }
static void cam_ctx_move(int from, int to) { if (to != from) g_cam_ctx[to] = g_cam_ctx[from]; g_cam_ctx[from].have = false; }   // (co-op's leave)
// co-op, a part splitting off: player k's right-stick state as the camera's they leave (rt::cam_from)
static void cam_ctx_from(int k, int from) {
    if (k < 1 || k > 3 || from < 0 || from > 3 || g_cam_depth) return;
    if (from == 0) cam_ctx_save(g_cam_ctx[k]);
    else if (g_cam_ctx[from].have) g_cam_ctx[k] = g_cam_ctx[from];
}
static void cam_free_forget_k(int k) {
    if (k < 0 || k > 3) return;
    if ((g_cam_depth && k == g_cam_cur) || (!g_cam_depth && k == 0)) g_free_on = false;   // (its state is the live one)
    else g_cam_ctx[k].free_on = false;
}
extern "C" int sm64ds_cam_turn_step();
extern "C" void sm64ds_cam_fixed_rotate(int *v, const int *at) {
    if (gCurrentSublevel != g_fixed_sub) { g_fixed_sub = gCurrentSublevel; g_fixed_yaw = 0; g_fixed_back = false; }
    const bool play = g_meter_frame_seen() && !(gGamePaused | data_0209f20c | gVsExitScreenActive);
    if (play) {   // (L, the recentre: the stick's turn eases back to the game's own view -- it did nothing here, but click)
        extern uint8_t data_0209f498[], gActivePlayerSlot;   // (this camera's player's input)
        uint16_t pressed;
        std::memcpy(&pressed, data_0209f498 + (gActivePlayerSlot & 3) * 0x18 + 6, 2);
        const int turn = sm64ds_cam_turn_step();   // (once a step: it counts the turn taken)
        if (pressed & 0x4000) g_fixed_back = true;
        if (turn) g_fixed_back = false;
        if (g_fixed_back) {
            const int16_t y = static_cast<int16_t>(g_fixed_yaw);
            const int step = std::max(1, static_cast<int>(cstep(0x800)));
            g_fixed_yaw = std::abs(y) <= step ? 0 : static_cast<int32_t>(static_cast<uint16_t>(y > 0 ? y - step : y + step));
            if (!g_fixed_yaw) g_fixed_back = false;
        } else g_fixed_yaw = (g_fixed_yaw + turn) & 0xFFFF;
    }
    if (!g_fixed_yaw) return;
    const double a = g_fixed_yaw * (3.14159265358979 / 32768.0), c = std::cos(a), s = std::sin(a);
    const double x = v[0] - (double)at[0], z = v[2] - (double)at[2];
    v[0] = at[0] + (int)std::lround(x * c + z * s);   // (DS angles: 0 faces +z, 0x4000 +x)
    v[2] = at[2] + (int)std::lround(-x * s + z * c);
}
// The eight-direction camera (Mode8DirectionsCamera) steps 45 degrees a press; the stick
// turns it smoothly instead, by the tilt: the step to add to its yaw offset this frame
extern "C" int sm64ds_cam_turn_step() {
    if (!g_cam_x) return 0;
    return g_cam_x > 0 ? -sm64ds_cam_rate() : sm64ds_cam_rate();   // right looks right, as the DS's 0x200 does
}

extern void *gCamera;   // dCamera_c; mAngleY at +0x17c
extern "C" int sm64ds_player_swimming(void *);   // in daPly_c::St_Swim_Main's state (hostfix_manual.json)
int sm64ds_stick_apply(void *record, int player) {   // ControllerInput *; 1 when the stick drives it
    PortInput in;
    if (!port_input(player, in)) return 0;
    int x = in.sx, y = -in.sy;   // screen axes: y grows downward, as the touch stick's
    // the settings: up and down swapped while swimming (the DS dives on up; swapped, up swims upward)
    // and while aiming a cannon
    if (void *pl = gPlayers[player]) {
        const int swim = sm64ds_player_swimming(pl), cannon = _ZN7daPly_c16IsInsideOfCannonEv(pl);
        if ((in.swim_invert && swim && !sm64ds_swim_stick(pl)) || (in.cannon_invert && cannon)) y = -y;
        // The DS's look (X): its tilt goes up on the stick's down, as the touch stick's screen axes have it -- the Modern
        // camera turns it round (up looks up), and the right stick turns and tilts it too, as it does the camera in play
        // (not over a network link). Original: the DS's
        if (g_cam_modern && look_rules_on() && sm64ds_player_looking(pl)) {
            y = -y;
            if (!sm64ds_link_live()) {
                x = std::clamp(x + in.cx, -4096, 4096);
                y = std::clamp(y + in.cy, -4096, 4096);
            }
        }
    }
    // SM64DS_STICK_WORLD (scripted runs): the stick in world terms -- up is -z,
    // right +x -- whichever way the camera looks
    static const bool world = std::getenv("SM64DS_STICK_WORLD") != nullptr;
    if (world && gCamera && (x || y)) {
        const int16_t yaw = *reinterpret_cast<const int16_t *>(static_cast<const uint8_t *>(gCamera) + 0x17c);
        const double a = yaw * (3.14159265358979 / 32768.0), c = std::cos(a), s = std::sin(a);
        const double rx = x * c - y * s, ry = x * s + y * c;
        x = (int)rx; y = (int)ry;
    }
    const long long r2 = (long long)x * x + (long long)y * y;
    if (r2 < 1) return 0;
    int r = 0;
    while ((long long)(r + 1) * (r + 1) <= r2) r += (r < 64 ? 1 : r / 64);   // integer sqrt, plenty precise
    while ((long long)r * r > r2) --r;
    const int mag = r > 4096 ? 4096 : r;
    auto *c = static_cast<int16_t *>(record);
    c[4] = static_cast<int16_t>(mag);                                   // mag (0x08)
    c[5] = static_cast<int16_t>((long long)x * mag / (r ? r : 1));      // nx  (0x0a)
    c[6] = static_cast<int16_t>((long long)y * mag / (r ? r : 1));      // ny  (0x0c)
    c[7] = cstd::atan2(x, y);                                           // ang (0x0e)
    // as the touch stick: the player then paces by strength (walk under ~86%,
    // speed with the tilt) instead of by the Y button
    static_cast<uint8_t *>(record)[0x14] = 1;                           // touching
    return 1;
}

// The camera's port-side chain, run as the camera draws (dCamera_c::Render): the fixed camera for
// renders, the right stick's pitch, the Modern camera's wall clearance and water, keeping the player
// in view. Each eases by the call; in native 60 the camera draws every refresh, and while the camera
// is not converted to half steps its game state only changes on the whole steps -- so on a held half
// step the last whole step's result is used again, not eased a second time.
int sm64ds_cam_override(int *, short *, short *, int *);
void sm64ds_cam_pitch(int *);
void sm64ds_cam_clear(void *, int *);
void sm64ds_cam_keep(int *);
void sm64ds_coop_group_cam(void *cam, int *sp);
void sm64ds_coop_view_done(int *sp);
void sm64ds_coop_keep_part(const int *before, int *sp);
// Graphics -> Cannon flight (game_flight, each step): the camera's view a little wider while its player flies from a
// cannon -- tan of the half angle up to 1.1 times -- eased in over ~0.4 s and back over ~0.5 s (by whole steps: a held
// in-between refresh keeps the step's). The 3D only: the HUD is the 2D, as it was
static bool g_flight_on;
EXPORT("game_flight") void game_flight(uint32_t on) { g_flight_on = on != 0; }
static float g_flight_wide = 1.0f;
static void flight_view(short *fov, bool step) {
    if (step) {
        extern void *gPlayers[];
        void *p = gPlayers[gLocalPlayerId];
        static const bool no_wide = std::getenv("SM64DS_FLIGHT_WIDE") && std::atoi(std::getenv("SM64DS_FLIGHT_WIDE")) == 0;   // (test runs: the rest alone)
        const float target = g_flight_on && !no_wide && p && _ZN7daPly_c22IsBeingShotOutOfCannonEv(p) ? 1.1f : 1.0f;
        g_flight_wide += (target - g_flight_wide) * static_cast<float>(cfrac(target > g_flight_wide ? 0.08 : 0.065));
        if (std::fabs(g_flight_wide - target) < 1e-4f) g_flight_wide = target;
    }
    if (g_flight_wide <= 1.00005f || !fov) return;
    const double a = std::atan(std::tan(*fov * 6.283185307179586 / 65536.0) * g_flight_wide);
    *fov = static_cast<short>(std::min(a * 65536.0 / 6.283185307179586, 0x2AAA * 1.0));
}
void sm64ds_cam_chain(void *cam, int *sp, short *fov, short *roll, int *aspect) {
    static int last[6];
    static bool have = false;
    static bool last_ovr = false;   // the last whole step's camera was SM64DS_CAM / SM64DS_CAM_PATH's
    static short last_fov, last_roll;
    static int last_aspect;
    // a converted camera (its game state moving every sub-step): the chain on every refresh, in shares
    g_chain_n = g_native_on && native_converted(cam) ? g_native : 1;
    if (g_native_odd && have && g_chain_n <= 1) {   // (a camera not converted: held on the sub-steps between)
        std::memcpy(sp, last, sizeof last);
        // ... and a fixed camera's view angle and aspect with it (DS-exact drew the refreshes between
        // with the game's own field of view: the picture zoomed in and out every refresh)
        if (last_ovr) { *fov = last_fov; *roll = last_roll; *aspect = last_aspect; }
        else flight_view(fov, false);
        return;
    }
    last_ovr = sm64ds_cam_override(sp, fov, roll, aspect) != 0;
    if (!last_ovr) flight_view(fov, true);
    if (last_ovr) { last_fov = *fov; last_roll = *roll; last_aspect = *aspect; }
    if (!last_ovr) {
        sm64ds_cam_pitch(sp);
        sm64ds_coop_group_cam(cam, sp);   // (co-op: a part shared by a group frames them all)
        sm64ds_cam_clear(cam, sp);
        int kept[6];
        std::memcpy(kept, sp, sizeof kept);
        sm64ds_cam_keep(sp);
        sm64ds_coop_keep_part(kept, sp);
        sm64ds_coop_view_done(sp);
    }
    std::memcpy(last, sp, sizeof last);
    have = true;
    std::memcpy(g_cam_at, sp, sizeof g_cam_at);
    g_cam_at_ok = true;
    uw_view_track(sp);
}


// camera.h's views and forwarders
namespace rt {
const int32_t &g_stick_x = ::g_stick_x; const int32_t &g_stick_y = ::g_stick_y;
const int32_t &g_cam_x = ::g_cam_x;
int32_t &g_cam_y = ::g_cam_y;
namespace rw {
int32_t &g_cam_x = ::g_cam_x;
}
const int32_t &g_cam_turned = ::g_cam_turned;
const float &g_cam_pitched = ::g_cam_pitched;
const int32_t (&g_cam_at)[3] = ::g_cam_at;
const bool &g_cam_at_ok = ::g_cam_at_ok;
const uint64_t &g_uw_at = ::g_uw_at;
const bool &g_uw_have = ::g_uw_have;
const int32_t &g_uw_surf = ::g_uw_surf;
const uint32_t &g_uwv_steps = ::g_uwv_steps;
float sm64ds_water_surface(bool *have) { return ::sm64ds_water_surface(have); }
void cam_ctx_reset() { ::cam_ctx_reset(); }
void cam_ctx_move(int from, int to) { ::cam_ctx_move(from, to); }
void cam_ctx_in(int pid) { ::cam_ctx_in(pid); }
void cam_ctx_out(int pid) { ::cam_ctx_out(pid); }
void cam_free_forget_k(int k) { ::cam_free_forget_k(k); }
double cfrac(double f) { return ::cfrac(f); }
double cstep(double x) { return ::cstep(x); }
void cam_ctx_from(int k, int from) { ::cam_ctx_from(k, from); }
bool look_on_now() { return ::look_on_now(); }
}
