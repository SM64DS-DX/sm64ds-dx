// Controls -> Movement (DS / N64 / Modern 3D) and Modern 3D's own moves: the hooks the player's states call (listed
// in hostfix_manual.json) and the host's game_move_mode.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "movement.h"
#include "runtime.h"

// (declared as game_rt.cpp declares them)
extern "C" uint8_t gActivePlayerSlot;
extern unsigned char gGameMode;   // (1: VS)
extern "C" uint8_t data_0209f498[];   // (ControllerInput[4], 0x18 each)
using rt::g_frames;    // the runtime's clock, read-only here
using rt::g_ds_play;   // Display -> Play as on the DS, read-only here
// Controls -> Movement (game_move_mode, each step): how the analogue stick moves the player, from the movement audit
// (the session notes' movement_audit.md). 0 the DS's touch-stick rules as they are. 1 Super Mario 64's
// (n64decomp/sm64): speed by the tilt squared and its acceleration (update_walking_speed), any tilt walking, a
// steady 0x800 turn, the skid past 100 degrees at half a run (analog_stick_held_back), the air's no-turn steering
// with its sideways step (update_air_without_turn), crawl and carrying by the tilt squared, the shell by the tilt
// (update_shell_speed). 2 a modern 3D Mario's (Super Mario Odyssey: OdysseyDecomp PlayerConst, smo.wiki): speed
// following the tilt from a floor (3 + 11 x tilt of 14), a capped turn, the turnaround past 95 degrees, full air
// steering (forward 0.5, back 1.0, sideways 0.3 a 60 fps frame) with the facing turning toward the stick and the
// quickturn past 135 degrees. Speeds keep the DS's own maxima (each character's run, crawl and carry), only the
// shape is the other game's. The stick only -- the d-pad keeps the DS's -- and never in VS (every console the same
// rules) nor with Play as on the DS. Native 60/120: each call takes its sub-step's share
static int g_move_mode;
EXPORT("game_move_mode") void game_move_mode(uint32_t m) { g_move_mode = m <= 2 ? static_cast<int>(m) : 0; }
extern "C" int sm64ds_native_part(int);
static bool g_move_dpad[4];   // (each player: last moved with the d-pad or the keyboard)
int rt::move_mode_set() {
    return g_ds_play || gGameMode == 1 ? 0 : g_move_mode;
}
int rt::move_mode() {
    if (!move_mode_set()) return 0;
    const uint8_t *c = data_0209f498 + (gActivePlayerSlot & 3) * 0x18;
    const bool dpad = !c[0x14] && *reinterpret_cast<const int16_t *>(c + 8) != 0;   // (touching clear, a direction held: the d-pad)
    if (*reinterpret_cast<const int16_t *>(c + 8)) g_move_dpad[gActivePlayerSlot & 3] = dpad;
    return dpad ? 0 : g_move_mode;
}
bool rt::move_dpad() { return g_move_dpad[gActivePlayerSlot & 3]; }
using rt::move_mode; using rt::move_tilt; using rt::move_share; using rt::move_pose_ease;
double rt::move_tilt() { return *reinterpret_cast<const int16_t *>(data_0209f498 + (gActivePlayerSlot & 3) * 0x18 + 8) / 4096.0; }
double rt::move_share() { return sm64ds_native_part(0x10000) / 65536.0; }
// Each character's own feel in N64 and Modern (nobody but Mario
// is playable in Super Mario 64 or Odyssey, so Luigi takes his from Super Mario Galaxy and 3D World -- less grip, a
// slightly faster run reached more slowly, gentler falls -- Wario is heavy (Wario World, Wario Land: slow to start and to
// stop, wide turns, little steering in the air), Yoshi nimble (quickest to a run and to stop, the tightest turns, the most
// steering in the air). Mario is the 1s. Each scales the mode's own rule, on top of the DS's own run per character (its
// ScaleByCharFactor: Mario 36 a step, Luigi and Yoshi 32, Wario 30); heights stay the DS's
struct MoveFeel { double top, accel, grip, turn, air, fall; };
static constexpr MoveFeel kMoveFeel[4] = {
    {1.00, 1.00, 1.00, 1.00, 1.00, 1.00},   // Mario
    {1.06, 0.80, 0.50, 0.85, 1.00, 0.85},   // Luigi: top x1.06, to it x0.8, braking x0.5, turns x0.85, gravity falling x0.85
    {1.00, 0.70, 0.60, 0.70, 0.80, 1.00},   // Wario
    {1.00, 1.40, 1.30, 1.30, 1.30, 1.00},   // Yoshi
};
static int move_char() {
    extern void *gPlayers[];
    const uint8_t *p = static_cast<const uint8_t *>(gPlayers[gActivePlayerSlot & 3]);
    return p ? p[0x6d9] & 3 : 0;   // (daPly_c::mCharacter)
}
static const MoveFeel &move_feel() { return kMoveFeel[move_char()]; }
extern "C" int sm64ds_move_brake(int ds) { return move_mode() ? std::max(1, static_cast<int>(ds * move_feel().grip)) : ds; }   // (the stick let go)
// the walk's target speed and acceleration (daPly_c::func_ov002_020d3b9c, the stick held); run: the character's full run
extern "C" void sm64ds_move_walk(int *spd, int *acc, int horz, int run) {
    const int m = move_mode();
    if (!m) return;
    const double t = move_tilt();
    const MoveFeel &f = move_feel();
    run = static_cast<int>(run * f.top);
    if (m == 1) {
        const double u = run / 32.0, v = horz / u;   // (in the N64's units: a run of 32)
        *spd = static_cast<int>(run * t * t);
        *acc = horz > *spd ? static_cast<int>(u * f.grip) : static_cast<int>(std::max(0.1, v <= 0 ? 1.1 : 1.1 - v / 43.0) * u * f.accel);
    } else {
        *spd = static_cast<int>(run * (3.0 + 11.0 * t) / 14.0);
        *acc = horz > *spd ? static_cast<int>(run * 0.2333 / 14.0 * f.grip) : static_cast<int>(run / 20.0 * f.accel);   // (slows 7/60 a 60 fps frame over the cap; ~0.7 s to a run)
    }
}
// the walk's turn toward the stick (ApproachAngle's divisor, largest and smallest step)
extern "C" void sm64ds_move_turn(int *div, int *band, int *least) {
    const int m = move_mode();
    const double k = move_feel().turn;
    if (m == 1) { *div = 1; *band = static_cast<int>(0x800 * k); *least = 0; }          // (11.25 degrees a frame, whatever the gap)
    else if (m == 2) { *div = 3; *band = static_cast<int>(0x93e * k); *least = static_cast<int>(0x100 * k); }  // (a third of the gap, at most 13 degrees)
}
extern "C" int sm64ds_move_skid_angle(int ds) { const int m = move_mode(); return m == 1 ? 0x471c : m == 2 ? 0x4388 : ds; }   // (100, 95 degrees)
extern "C" int sm64ds_move_skid_speed(int ds) { const int m = move_mode(); return m == 1 ? 0x14000 : m == 2 ? 0x8000 : ds; }   // (half a run; any jog)
extern "C" int sm64ds_move_skid_brake(int ds) {   // (the N64's 4 a frame, at a run's scale; each character's grip)
    const int m = move_mode();
    return m ? static_cast<int>((m == 1 ? 0x4800 : ds) * move_feel().grip) : ds;
}
extern "C" int sm64ds_move_start(int ds) { return move_mode() ? 1 : ds; }      // (standing: any tilt walks -- the DS turned him on the spot under 0x471)
extern "C" int sm64ds_move_stop(int ds) { return move_mode() ? 0x81 : ds; }    // (walking: stops only with the stick let go)
extern "C" int sm64ds_move_scale(int ds, int full) { if (move_mode() != 1) return ds; const double t = move_tilt(); return static_cast<int>(full * t * t); }
extern "C" int sm64ds_move_shell(int ds) { if (move_mode() != 1) return ds; const double t = move_tilt(); return static_cast<int>(std::clamp(64.0 * t * t, 24.0, 64.0) * 4096); }
// The air (daPly_c::func_ov002_020e28d4: jumps, falls, flips, the long jump, wall kicks, the shell's jump): 1 when it moved
// him. Each player's own state from his take-off -- the N64's forward speed along the take-off heading (its facing, which
// never turns), the modern velocity and facing -- picked up afresh whenever the game set his speed or heading itself
struct MoveAir { const void *pl; uint64_t seen; int32_t wrote_speed; int16_t wrote_yaw, base, face; double fv, vx, vz, cap; };
static MoveAir g_move_air[4];
extern "C" int sm64ds_move_air(const void *pl, int a, int b, int32_t *speed, int16_t *yaw, int16_t *face, int16_t want, int longjump, int run) {
    const int m = move_mode();
    if (!m || a == 0 || b != 0x800) return 0;   // (the water jump-out, the spin, the lava's burn, the crate: as the DS)
    MoveAir &s = g_move_air[gActivePlayerSlot & 3];
    const double k = 3.14159265358979 / 32768.0, t = move_tilt(), share = move_share();
    if (s.pl != pl || s.seen + 8 < g_frames || s.wrote_speed != *speed || s.wrote_yaw != *yaw) {
        s.pl = pl; s.base = *yaw; s.face = *face; s.fv = *speed;
        s.vx = *speed * std::sin(*yaw * k); s.vz = *speed * std::cos(*yaw * k);
        s.cap = std::max(std::fabs(static_cast<double>(*speed)), 0.82 * run);
    }
    s.seen = g_frames;
    double x, z;
    if (m == 1) {
        const double u = run / 32.0, m2 = t * t, d = static_cast<int16_t>(want - s.base) * k;
        const double drag = 0.35 * u * share, air = move_feel().air;
        s.fv = std::fabs(s.fv) <= drag ? 0.0 : s.fv - std::copysign(drag, s.fv);
        s.fv += 1.5 * u * std::cos(d) * m2 * share * air;
        const double cap = (longjump ? 48.0 : 32.0) * u;
        if (s.fv > cap) s.fv = std::max(cap, s.fv - u * share);
        if (s.fv < -16.0 * u) s.fv = std::min(-16.0 * u, s.fv + 2.0 * u * share);
        const double side = 10.0 * u * std::sin(d) * m2 * air, b0 = s.base * k;   // (a step aside while held, not kept)
        x = s.fv * std::sin(b0) + side * std::cos(b0);
        z = s.fv * std::cos(b0) - side * std::sin(b0);
    } else {
        if (t > 0) {   // (the facing turns toward the stick: up to 6 degrees a 60 fps frame by the tilt, 25 past 135 degrees)
            const double d = static_cast<int16_t>(want - s.face) * k;
            double rate = 2.0 * std::clamp(7.5 * t, 1.5, 6.0) * k * (32768.0 / 180.0);
            if (std::fabs(d) >= 0.75 * 3.14159265358979) rate = 50.0 * k * (32768.0 / 180.0);
            if (longjump) rate = 3.0 * k * (32768.0 / 180.0);
            s.face = static_cast<int16_t>(s.face + std::lround(std::clamp(d, -rate * share, rate * share) / k));
        }
        const double f = s.face * k, d = static_cast<int16_t>(want - s.face) * k;
        double fwd = s.vx * std::sin(f) + s.vz * std::cos(f), side = s.vx * std::cos(f) - s.vz * std::sin(f);
        const double g = run / 14.0 * (longjump ? 0.15 : 1.0) * move_feel().air, fin = t * std::cos(d), sin_ = t * std::sin(d);
        if (fin > 0) fwd += g * fin * share;
        else if (fin < 0) fwd += (fwd > 0 ? 2.0 : 1.0) * g * fin * share;   // (back brakes at twice the push, then backs away)
        side += 0.6 * g * sin_ * share;
        if (t == 0) side *= std::pow(0.9, share);
        fwd = std::clamp(fwd, -s.cap, s.cap);
        side = std::clamp(side, -s.cap, s.cap);
        s.vx = fwd * std::sin(f) + side * std::cos(f);
        s.vz = fwd * std::cos(f) - side * std::sin(f);
        x = s.vx; z = s.vz;
        *face = s.face;
    }
    const double sp = std::hypot(x, z);
    *speed = static_cast<int32_t>(std::lround(sp));
    if (sp > 0.5) *yaw = static_cast<int16_t>(std::lround(std::atan2(x, z) / k));
    s.wrote_speed = *speed; s.wrote_yaw = *yaw;
    return 1;
}
// The button moves (from an audit of the DS, the N64 game and Odyssey): their timing
// rules. N64 (mario_actions_*.c): the wall kick's 5 frames, then a soft bonk off the wall at 8 (and only into the wall at
// over 16); the jump chain's 4 frames after a running landing (8 standing) and no early press; the long jump's 16 frames
// of the crouch slide; 4 frames of landing that read only the jump (6 after a long jump); a stomp's fixed bounce (vy 30,
// gravity 4, holding the jump no higher). Modern (Odyssey, at 30 fps): 3 frames to jump after running off a ledge (its 6
// of 60 fps), no landing lag. Heights stay the DS's in every mode -- its courses are built on them
extern "C" int sm64ds_move_wall_speed(int ds) { return move_mode() == 1 ? 0x12000 : ds; }   // (16 at a run's scale)
extern "C" int sm64ds_move_wall_late(int timer) { return move_mode() == 1 && timer <= 1; }   // (the wall slide's timer from 7:
// the jump read on the 5 steps after the one that met the wall, as act_air_hit_wall's frame 1 and the bonk's 4)
extern "C" int sm64ds_move_chain(int ds) {
    if (move_mode() != 1) return ds;
    return *reinterpret_cast<const int16_t *>(data_0209f498 + (gActivePlayerSlot & 3) * 0x18 + 8) ? 5 : 9;   // (counted down
    // before it is read: the jump on the 4 steps after a running landing, the 8 after a standing one)
}
extern "C" int sm64ds_move_buffer() { return move_mode() != 1; }
extern "C" int sm64ds_move_land(int ds, int longjump) { const int m = move_mode(); return m == 1 ? (longjump ? 6 : 4) : m == 2 ? 0 : ds; }
extern "C" int sm64ds_move_land_b(int timer) { return move_mode() != 1 || timer == 0; }
struct MoveRoll { const void *pl; uint64_t seen, boost_at; int level; double spin, omega; int16_t real_ax; bool drawn; int phase, then; double frame, th0, dth, du, hop; int kind; };
// (phase 0 curling, 1 rolling, 2 uncurling; then: 1 stand, 2 crouch. spin: the turn put on the model; omega: its rate a
// step; th0, dth, du: the uncurl's turn from, the turn to go and its length in steps; hop: steps since the roll began;
// kind 1: Wario's Dash Attack, frame then its steps so far)
static MoveRoll g_move_roll[4];
// The roll's look: frame 4 of the DS's roll.bca (the dive rollout's, all four share it: one skeleton) held still and
// turned about the model's origin -- curling into it from frame 0 as the roll starts, uncurling out through frame 9 as it
// ends (Odyssey's mSlopeRollingUnRollFrame: 5 frames at 60 Hz), both
// at 2 frames a step -- lifted so its lowest point sits on the floor at every angle -- the somersault played
// as it was dipped his cap through the floor upside down and floated him curled up (made for an arc through the air;
// "the second set also clipped his hat"). The lift: the posed models' (body + head) lowest point
// at 64 turns for each of roll.bca's 10 frames, from the DS files (bmd_render + roll.bca, x8 as drawn), +1.5 for the outline. Drawn only (the model's
// matrix, daPly_c::func_ov002_020e444c): his own angle and offsets are left alone, and the shadow stays on the floor
static const float kRollLift[4][10][64] = {   // [character][roll.bca frame][turn]
    {   // mario
        {-0.4f, 1.6f, 3.6f, 5.6f, 7.5f, 9.3f, 11.0f, 12.7f, 14.2f, 17.2f, 25.6f, 33.9f, 41.8f, 49.5f, 57.5f, 65.0f, 71.8f, 78.0f, 83.4f, 88.0f, 91.8f, 94.9f, 98.5f, 101.2f, 102.8f, 105.1f, 108.2f, 110.2f, 111.2f, 111.1f, 109.9f, 108.1f, 105.6f, 102.0f, 97.5f, 92.0f, 85.7f, 78.5f, 71.8f, 66.1f, 59.8f, 52.9f, 45.5f, 39.7f, 37.1f, 34.2f, 30.9f, 27.3f, 23.4f, 19.4f, 15.1f, 10.7f, 6.2f, 1.6f, -1.3f, -3.4f, -5.4f, -7.5f, -9.2f, -9.3f, -7.8f, -6.3f, -4.3f, -2.4f},
        {8.7f, 9.0f, 9.2f, 9.3f, 14.5f, 21.3f, 27.9f, 34.2f, 40.9f, 47.5f, 53.6f, 59.2f, 64.2f, 68.6f, 72.3f, 75.3f, 79.0f, 82.2f, 84.6f, 86.7f, 90.9f, 94.1f, 96.5f, 97.9f, 98.4f, 98.1f, 97.4f, 95.8f, 93.3f, 89.9f, 85.6f, 80.5f, 74.9f, 71.3f, 66.9f, 61.9f, 56.3f, 50.5f, 47.4f, 43.8f, 40.3f, 38.6f, 36.5f, 34.1f, 31.3f, 28.2f, 24.8f, 21.3f, 17.5f, 13.5f, 9.4f, 6.4f, 3.9f, 2.2f, 2.7f, 3.3f, 4.0f, 4.8f, 5.6f, 6.3f, 6.9f, 7.5f, 8.0f, 8.4f},
        {21.3f, 26.0f, 31.0f, 36.2f, 41.0f, 45.4f, 49.4f, 52.8f, 55.8f, 58.3f, 61.1f, 64.0f, 66.3f, 68.0f, 72.0f, 75.7f, 78.7f, 80.9f, 82.4f, 83.1f, 83.6f, 83.4f, 82.5f, 80.7f, 78.1f, 74.8f, 70.7f, 68.4f, 66.0f, 62.9f, 59.2f, 54.9f, 53.0f, 51.2f, 48.9f, 46.2f, 43.0f, 39.6f, 38.7f, 37.3f, 35.6f, 33.5f, 31.1f, 28.4f, 25.5f, 22.2f, 18.8f, 15.9f, 15.6f, 15.6f, 15.6f, 15.7f, 15.6f, 15.3f, 14.9f, 14.4f, 13.7f, 12.9f, 11.9f, 10.9f, 9.7f, 8.4f, 11.3f, 16.4f},
        {45.1f, 46.8f, 48.1f, 48.8f, 49.5f, 51.0f, 52.0f, 52.4f, 54.3f, 57.1f, 59.4f, 61.1f, 62.3f, 62.8f, 63.2f, 63.3f, 62.7f, 61.6f, 59.9f, 57.5f, 54.7f, 52.7f, 51.8f, 50.3f, 48.3f, 45.9f, 44.8f, 45.0f, 44.8f, 44.2f, 43.1f, 41.6f, 39.8f, 38.1f, 38.1f, 38.2f, 37.9f, 37.2f, 36.1f, 34.7f, 33.0f, 31.1f, 30.8f, 31.4f, 31.7f, 32.0f, 32.0f, 31.7f, 31.1f, 30.2f, 29.0f, 27.5f, 25.8f, 23.8f, 21.6f, 20.2f, 21.7f, 25.2f, 28.4f, 31.4f, 34.2f, 37.5f, 40.5f, 43.0f},
        {48.6f, 47.6f, 46.9f, 48.4f, 49.4f, 49.9f, 49.9f, 49.5f, 48.8f, 48.2f, 47.1f, 45.5f, 43.5f, 41.1f, 38.3f, 35.7f, 35.1f, 34.2f, 32.9f, 31.4f, 30.1f, 31.4f, 32.5f, 33.2f, 33.7f, 33.8f, 33.5f, 34.9f, 36.3f, 37.7f, 38.8f, 39.5f, 39.9f, 39.8f, 39.4f, 38.7f, 38.6f, 40.3f, 41.6f, 42.8f, 43.6f, 44.0f, 44.0f, 43.5f, 42.7f, 41.4f, 39.7f, 37.7f, 35.3f, 36.4f, 37.3f, 39.5f, 42.0f, 44.0f, 45.6f, 47.7f, 49.4f, 50.6f, 51.4f, 51.6f, 51.3f, 50.6f, 49.3f, 49.1f},
        {46.4f, 44.2f, 41.6f, 39.3f, 36.7f, 33.7f, 30.4f, 26.8f, 22.9f, 18.8f, 17.1f, 15.6f, 13.9f, 13.2f, 14.4f, 15.4f, 16.4f, 17.1f, 17.7f, 18.1f, 19.8f, 22.6f, 25.2f, 27.7f, 30.3f, 32.5f, 34.4f, 36.0f, 37.2f, 38.1f, 39.0f, 42.1f, 45.1f, 47.8f, 50.2f, 52.1f, 53.5f, 54.4f, 54.8f, 54.6f, 54.0f, 52.8f, 52.8f, 54.9f, 56.5f, 58.4f, 61.1f, 63.2f, 64.7f, 66.2f, 67.4f, 67.9f, 67.8f, 67.1f, 65.7f, 63.7f, 61.0f, 58.8f, 56.7f, 54.0f, 50.8f, 50.2f, 49.4f, 48.1f},
        {30.7f, 25.5f, 20.0f, 14.3f, 10.1f, 7.2f, 4.1f, 5.1f, 6.2f, 7.3f, 8.3f, 9.3f, 10.1f, 10.9f, 11.5f, 12.0f, 12.4f, 13.6f, 16.5f, 19.3f, 21.8f, 24.2f, 26.3f, 28.1f, 29.9f, 33.4f, 37.6f, 41.5f, 45.3f, 48.6f, 51.5f, 53.9f, 55.7f, 57.1f, 57.8f, 58.1f, 59.5f, 63.2f, 66.4f, 69.1f, 73.2f, 76.6f, 79.3f, 81.4f, 83.5f, 84.8f, 85.2f, 84.9f, 83.7f, 81.7f, 78.9f, 75.9f, 73.3f, 69.9f, 65.9f, 63.4f, 61.5f, 59.1f, 56.0f, 52.5f, 48.4f, 44.4f, 40.2f, 35.6f},
        {-2.0f, -6.8f, -6.4f, -5.7f, -4.9f, -4.0f, -3.1f, -2.2f, -1.3f, -0.3f, 0.6f, 1.6f, 2.5f, 3.4f, 5.9f, 8.8f, 11.6f, 14.4f, 17.0f, 20.8f, 26.2f, 31.4f, 36.6f, 41.5f, 45.9f, 50.0f, 53.5f, 56.5f, 59.0f, 60.9f, 62.3f, 67.4f, 72.5f, 77.0f, 82.4f, 87.6f, 91.9f, 95.3f, 98.8f, 101.3f, 102.9f, 103.5f, 103.1f, 101.6f, 99.2f, 95.9f, 93.2f, 89.7f, 85.3f, 81.1f, 78.5f, 75.1f, 71.0f, 66.3f, 60.8f, 55.1f, 49.4f, 43.1f, 36.4f, 29.4f, 22.1f, 14.6f, 7.7f, 2.9f},
        {-11.8f, -11.8f, -11.7f, -11.5f, -11.2f, -10.7f, -10.2f, -9.5f, -8.8f, -8.0f, -6.0f, -3.7f, -1.4f, 1.3f, 6.9f, 12.3f, 17.8f, 23.3f, 28.6f, 33.6f, 38.3f, 42.6f, 46.5f, 50.0f, 52.9f, 55.4f, 62.7f, 69.4f, 76.4f, 83.9f, 90.6f, 96.5f, 102.0f, 106.9f, 110.8f, 113.6f, 115.3f, 115.9f, 115.4f, 113.7f, 112.1f, 109.9f, 106.7f, 102.5f, 100.6f, 97.8f, 94.0f, 89.3f, 83.8f, 77.5f, 71.2f, 64.2f, 56.6f, 48.4f, 39.7f, 30.7f, 21.4f, 14.6f, 7.8f, 1.0f, -5.3f, -7.5f, -9.6f, -11.7f},
        {-11.8f, -11.8f, -11.7f, -11.5f, -11.2f, -10.7f, -10.2f, -9.5f, -8.8f, -8.0f, -6.0f, -3.7f, -1.4f, 1.3f, 6.9f, 12.3f, 17.8f, 23.3f, 28.6f, 33.6f, 38.3f, 42.6f, 46.5f, 50.0f, 52.9f, 55.4f, 62.7f, 69.4f, 76.4f, 83.9f, 90.6f, 96.5f, 102.0f, 106.9f, 110.8f, 113.6f, 115.3f, 115.9f, 115.4f, 113.7f, 112.1f, 109.9f, 106.7f, 102.5f, 100.6f, 97.8f, 94.0f, 89.3f, 83.8f, 77.5f, 71.2f, 64.2f, 56.6f, 48.4f, 39.7f, 30.7f, 21.4f, 14.6f, 7.8f, 1.0f, -5.3f, -7.5f, -9.6f, -11.7f}
    },
    {   // luigi
        {-0.2f, 1.8f, 3.9f, 5.9f, 7.8f, 9.6f, 11.4f, 13.1f, 14.6f, 18.8f, 25.9f, 33.4f, 42.6f, 51.3f, 60.2f, 69.1f, 77.3f, 84.8f, 91.5f, 97.3f, 102.1f, 106.0f, 108.8f, 110.6f, 112.3f, 113.3f, 113.3f, 113.3f, 114.2f, 113.9f, 112.5f, 110.1f, 106.6f, 102.1f, 97.2f, 91.5f, 84.9f, 77.5f, 69.4f, 60.9f, 54.6f, 47.8f, 41.0f, 38.0f, 35.4f, 32.6f, 29.4f, 25.9f, 22.2f, 18.3f, 14.2f, 10.0f, 5.7f, 1.3f, -1.4f, -3.5f, -5.5f, -7.5f, -9.2f, -9.3f, -7.8f, -6.2f, -4.3f, -2.2f},
        {9.1f, 9.4f, 9.6f, 9.8f, 15.3f, 20.6f, 28.3f, 35.7f, 43.2f, 51.1f, 58.6f, 65.6f, 71.8f, 77.4f, 82.3f, 86.4f, 89.6f, 92.0f, 93.9f, 95.9f, 96.9f, 97.3f, 99.5f, 100.8f, 101.1f, 100.4f, 98.8f, 96.2f, 93.1f, 89.4f, 84.9f, 79.6f, 73.5f, 66.6f, 61.7f, 56.8f, 51.4f, 48.0f, 44.9f, 41.4f, 38.5f, 36.8f, 34.7f, 32.3f, 29.6f, 26.6f, 23.4f, 19.9f, 16.3f, 12.4f, 8.9f, 6.4f, 4.0f, 2.2f, 2.7f, 3.3f, 4.1f, 4.9f, 5.7f, 6.4f, 7.1f, 7.7f, 8.3f, 8.7f},
        {21.3f, 27.3f, 32.9f, 39.4f, 45.6f, 51.4f, 56.6f, 61.4f, 65.5f, 69.0f, 71.9f, 74.0f, 75.5f, 77.6f, 79.0f, 79.6f, 81.7f, 83.8f, 85.1f, 85.6f, 85.3f, 84.1f, 82.3f, 80.3f, 77.5f, 73.9f, 69.7f, 64.7f, 60.8f, 57.8f, 54.2f, 51.7f, 50.5f, 48.8f, 46.6f, 44.0f, 40.9f, 37.8f, 36.8f, 35.4f, 33.7f, 31.6f, 29.3f, 26.7f, 23.8f, 21.1f, 18.5f, 15.9f, 15.6f, 15.7f, 15.7f, 15.8f, 15.7f, 15.5f, 15.1f, 14.6f, 14.0f, 13.2f, 12.3f, 11.2f, 10.1f, 8.8f, 12.5f, 16.1f},
        {52.0f, 55.0f, 57.4f, 59.2f, 60.5f, 61.3f, 61.4f, 61.9f, 62.2f, 62.0f, 62.5f, 64.1f, 65.1f, 65.4f, 65.2f, 64.2f, 62.7f, 61.3f, 59.3f, 56.8f, 53.7f, 50.0f, 46.6f, 45.2f, 43.3f, 41.6f, 42.3f, 42.6f, 42.4f, 41.9f, 41.0f, 39.7f, 37.9f, 38.0f, 38.0f, 38.0f, 37.7f, 37.0f, 36.0f, 34.6f, 33.0f, 31.2f, 30.8f, 31.4f, 31.7f, 32.1f, 32.1f, 31.9f, 31.3f, 30.4f, 29.3f, 27.8f, 26.1f, 24.2f, 22.0f, 21.1f, 23.4f, 25.4f, 28.1f, 32.2f, 36.1f, 40.3f, 44.6f, 48.6f},
        {58.3f, 56.9f, 55.8f, 54.2f, 52.5f, 52.9f, 52.8f, 52.2f, 51.1f, 49.5f, 47.4f, 45.3f, 43.1f, 40.4f, 37.4f, 34.0f, 30.3f, 30.0f, 31.7f, 33.2f, 34.4f, 35.2f, 35.7f, 35.8f, 35.6f, 35.1f, 34.2f, 34.8f, 36.2f, 37.5f, 38.6f, 39.4f, 39.7f, 39.7f, 39.3f, 38.8f, 38.6f, 40.3f, 41.7f, 42.8f, 43.7f, 44.1f, 44.2f, 43.8f, 42.9f, 41.7f, 40.1f, 38.0f, 35.6f, 37.0f, 38.8f, 40.2f, 41.2f, 44.5f, 47.3f, 50.0f, 53.1f, 55.8f, 57.8f, 59.4f, 60.3f, 60.7f, 60.5f, 59.7f},
        {49.3f, 46.9f, 44.1f, 40.9f, 37.3f, 33.5f, 30.0f, 26.1f, 22.0f, 17.7f, 13.2f, 12.9f, 15.4f, 17.8f, 20.1f, 22.1f, 24.0f, 25.6f, 26.9f, 28.0f, 28.9f, 29.4f, 29.7f, 29.7f, 30.1f, 32.3f, 34.3f, 35.9f, 37.1f, 38.2f, 38.9f, 42.2f, 45.1f, 47.8f, 50.3f, 52.2f, 53.7f, 54.6f, 55.0f, 54.9f, 54.3f, 53.1f, 52.4f, 55.3f, 57.7f, 59.5f, 60.8f, 63.3f, 66.0f, 68.1f, 70.7f, 72.6f, 73.9f, 74.5f, 74.3f, 73.4f, 71.8f, 69.6f, 66.6f, 63.1f, 60.4f, 57.0f, 53.1f, 51.2f},
        {30.4f, 24.9f, 19.2f, 13.3f, 7.2f, 3.2f, 4.5f, 5.7f, 6.9f, 8.0f, 9.7f, 11.8f, 13.7f, 15.5f, 17.2f, 18.7f, 20.1f, 21.2f, 22.1f, 22.8f, 23.3f, 24.0f, 26.2f, 28.1f, 30.0f, 33.4f, 37.7f, 41.6f, 45.4f, 48.8f, 51.7f, 54.1f, 56.0f, 57.3f, 58.1f, 58.4f, 58.7f, 63.3f, 67.3f, 70.7f, 73.3f, 76.3f, 80.2f, 83.3f, 86.4f, 89.1f, 90.9f, 91.8f, 91.9f, 91.1f, 89.4f, 86.9f, 83.5f, 79.3f, 75.4f, 71.1f, 66.2f, 62.2f, 59.0f, 55.3f, 51.0f, 46.3f, 41.1f, 35.5f},
        {-7.1f, -6.8f, -6.0f, -5.2f, -4.4f, -3.5f, -2.6f, -1.6f, -0.6f, 0.4f, 2.0f, 4.1f, 6.1f, 8.1f, 10.0f, 11.8f, 13.5f, 15.1f, 17.1f, 20.8f, 26.2f, 31.5f, 36.7f, 41.6f, 46.1f, 50.1f, 53.7f, 56.8f, 59.3f, 61.3f, 62.6f, 67.2f, 73.2f, 78.5f, 83.0f, 86.9f, 92.5f, 97.1f, 101.2f, 105.2f, 108.1f, 110.0f, 110.9f, 110.7f, 109.4f, 107.1f, 103.7f, 99.3f, 94.6f, 89.8f, 84.1f, 78.2f, 74.0f, 69.1f, 63.5f, 57.3f, 50.6f, 43.3f, 36.2f, 28.9f, 21.4f, 13.6f, 5.8f, -2.2f},
        {-11.6f, -11.5f, -11.4f, -11.1f, -10.7f, -10.2f, -9.6f, -8.9f, -8.1f, -7.3f, -5.7f, -3.6f, -1.3f, 1.3f, 6.9f, 12.4f, 17.9f, 23.4f, 28.8f, 33.8f, 38.5f, 42.9f, 46.8f, 50.3f, 53.3f, 55.8f, 63.1f, 70.6f, 77.4f, 83.5f, 90.8f, 97.8f, 104.0f, 110.3f, 115.6f, 119.7f, 122.7f, 124.6f, 125.2f, 124.6f, 122.8f, 119.9f, 115.9f, 112.1f, 107.2f, 101.2f, 97.0f, 92.2f, 86.5f, 80.0f, 72.7f, 64.7f, 56.4f, 48.0f, 39.1f, 29.8f, 20.3f, 10.5f, 2.7f, -1.3f, -3.6f, -6.0f, -8.3f, -10.5f},
        {-11.6f, -11.5f, -11.4f, -11.1f, -10.7f, -10.2f, -9.6f, -8.9f, -8.1f, -7.3f, -5.7f, -3.6f, -1.3f, 1.3f, 6.9f, 12.4f, 17.9f, 23.4f, 28.8f, 33.8f, 38.5f, 42.9f, 46.8f, 50.3f, 53.3f, 55.8f, 63.1f, 70.6f, 77.4f, 83.5f, 90.8f, 97.8f, 104.0f, 110.3f, 115.6f, 119.7f, 122.7f, 124.6f, 125.2f, 124.6f, 122.8f, 119.9f, 115.9f, 112.1f, 107.2f, 101.2f, 97.0f, 92.2f, 86.5f, 80.0f, 72.7f, 64.7f, 56.4f, 48.0f, 39.1f, 29.8f, 20.3f, 10.5f, 2.7f, -1.3f, -3.6f, -6.0f, -8.3f, -10.5f}
    },
    {   // wario
        {-3.3f, -0.8f, 1.8f, 4.5f, 7.0f, 9.6f, 12.0f, 14.3f, 16.5f, 24.1f, 32.3f, 40.1f, 47.6f, 54.5f, 62.0f, 69.1f, 75.6f, 81.4f, 86.3f, 90.5f, 93.7f, 96.1f, 97.9f, 100.4f, 105.6f, 109.8f, 112.9f, 114.9f, 115.8f, 115.7f, 114.4f, 111.9f, 108.5f, 103.9f, 98.4f, 91.9f, 85.8f, 81.2f, 76.3f, 70.8f, 64.7f, 59.6f, 57.7f, 55.3f, 52.3f, 48.8f, 44.8f, 40.4f, 35.6f, 30.5f, 25.4f, 22.7f, 19.8f, 16.6f, 13.3f, 9.9f, 6.4f, 2.8f, -0.8f, -3.3f, -5.2f, -7.0f, -7.9f, -5.8f},
        {9.5f, 10.4f, 11.3f, 14.8f, 21.3f, 27.7f, 33.8f, 39.5f, 45.5f, 51.8f, 57.5f, 62.7f, 67.2f, 71.2f, 74.4f, 76.9f, 78.7f, 81.3f, 86.3f, 91.3f, 95.5f, 98.8f, 101.2f, 102.5f, 102.9f, 102.2f, 100.6f, 98.1f, 94.5f, 90.1f, 84.9f, 82.4f, 79.4f, 75.9f, 71.7f, 66.9f, 66.9f, 66.1f, 64.8f, 62.8f, 60.2f, 57.1f, 53.4f, 49.1f, 44.4f, 39.3f, 33.8f, 28.0f, 24.1f, 22.0f, 19.7f, 17.2f, 14.5f, 11.7f, 8.8f, 5.8f, 2.7f, 1.3f, 2.4f, 3.6f, 4.9f, 6.1f, 7.3f, 8.4f},
        {27.4f, 31.6f, 35.7f, 40.5f, 45.0f, 49.0f, 52.6f, 55.6f, 58.1f, 60.0f, 61.4f, 63.3f, 66.9f, 72.1f, 76.6f, 80.4f, 83.4f, 85.6f, 86.9f, 87.4f, 87.1f, 86.0f, 84.0f, 81.2f, 77.6f, 75.9f, 74.5f, 73.0f, 70.8f, 67.8f, 68.1f, 69.3f, 69.9f, 69.7f, 68.9f, 67.5f, 65.4f, 62.6f, 59.3f, 55.4f, 50.9f, 46.0f, 40.6f, 34.8f, 28.9f, 26.0f, 22.7f, 20.0f, 18.1f, 16.1f, 14.0f, 12.2f, 12.3f, 12.5f, 12.7f, 12.8f, 12.8f, 12.7f, 12.4f, 12.1f, 11.6f, 13.3f, 18.2f, 22.9f},
        {48.5f, 49.7f, 50.5f, 50.7f, 50.5f, 50.4f, 51.5f, 55.5f, 58.9f, 61.8f, 64.1f, 65.8f, 66.8f, 67.2f, 67.0f, 66.1f, 64.6f, 62.4f, 59.7f, 57.8f, 57.5f, 57.3f, 56.5f, 55.2f, 55.5f, 58.6f, 61.1f, 63.0f, 64.4f, 65.1f, 65.1f, 64.6f, 63.4f, 61.6f, 59.3f, 56.3f, 52.8f, 48.8f, 44.4f, 39.5f, 34.2f, 31.4f, 29.6f, 29.3f, 30.0f, 30.4f, 30.5f, 30.3f, 29.8f, 29.1f, 28.0f, 27.2f, 26.8f, 26.1f, 25.2f, 25.4f, 28.8f, 31.9f, 34.6f, 37.1f, 39.2f, 42.0f, 44.6f, 46.8f},
        {47.7f, 49.5f, 51.5f, 53.0f, 54.1f, 54.6f, 54.5f, 54.0f, 52.9f, 51.3f, 49.2f, 46.7f, 43.7f, 42.0f, 43.5f, 44.6f, 45.2f, 45.5f, 45.3f, 46.1f, 47.1f, 49.0f, 51.6f, 53.7f, 55.4f, 56.5f, 57.0f, 57.0f, 56.4f, 55.4f, 53.7f, 51.6f, 48.9f, 45.8f, 42.3f, 38.3f, 37.3f, 39.8f, 41.8f, 43.5f, 44.7f, 45.5f, 45.9f, 45.8f, 45.3f, 44.5f, 44.2f, 43.6f, 42.5f, 41.0f, 43.8f, 46.3f, 48.3f, 49.9f, 51.0f, 52.3f, 53.6f, 54.5f, 54.8f, 54.6f, 53.9f, 52.7f, 50.9f, 48.7f},
        {51.0f, 48.7f, 46.0f, 42.8f, 39.1f, 35.2f, 30.8f, 26.5f, 29.5f, 32.2f, 34.6f, 36.6f, 38.3f, 39.7f, 40.6f, 41.2f, 41.3f, 41.1f, 40.5f, 40.9f, 41.6f, 41.9f, 42.4f, 42.9f, 43.0f, 42.7f, 41.9f, 40.8f, 39.3f, 37.3f, 36.2f, 40.7f, 44.8f, 48.5f, 51.7f, 54.4f, 56.6f, 58.3f, 59.3f, 59.8f, 60.7f, 61.2f, 61.1f, 60.4f, 62.4f, 65.3f, 67.6f, 69.2f, 70.2f, 70.8f, 71.7f, 71.9f, 71.4f, 70.3f, 68.4f, 65.9f, 62.8f, 59.0f, 55.9f, 54.8f, 55.1f, 54.9f, 54.1f, 52.8f},
        {31.5f, 25.2f, 20.4f, 17.3f, 19.3f, 22.4f, 25.2f, 27.9f, 30.2f, 32.3f, 34.1f, 35.5f, 36.6f, 37.4f, 37.7f, 37.8f, 37.4f, 36.7f, 35.7f, 35.7f, 36.1f, 36.1f, 35.8f, 35.1f, 34.1f, 32.8f, 34.5f, 39.8f, 44.8f, 49.3f, 53.3f, 56.8f, 59.8f, 62.2f, 64.6f, 66.9f, 68.6f, 69.6f, 71.7f, 76.1f, 79.8f, 82.8f, 84.9f, 86.3f, 88.0f, 88.9f, 89.0f, 88.2f, 86.6f, 84.1f, 80.8f, 76.8f, 72.6f, 69.7f, 69.2f, 68.0f, 66.2f, 63.8f, 60.7f, 57.0f, 52.9f, 48.1f, 43.0f, 37.4f},
        {6.1f, 6.4f, 7.3f, 10.2f, 13.0f, 15.7f, 18.2f, 20.6f, 22.7f, 24.7f, 26.4f, 27.8f, 29.0f, 29.9f, 30.6f, 30.9f, 30.9f, 30.6f, 30.1f, 30.7f, 31.7f, 32.3f, 33.0f, 38.4f, 44.3f, 49.8f, 54.8f, 59.2f, 63.3f, 67.7f, 71.5f, 74.6f, 77.2f, 83.6f, 89.2f, 93.9f, 97.8f, 100.7f, 103.4f, 105.6f, 106.8f, 106.9f, 106.1f, 104.2f, 101.3f, 97.4f, 92.7f, 88.8f, 87.4f, 85.7f, 83.2f, 79.8f, 75.7f, 70.8f, 65.3f, 59.2f, 52.4f, 45.2f, 37.5f, 29.5f, 21.8f, 16.8f, 12.1f, 7.6f},
        {2.0f, 1.7f, 2.0f, 4.3f, 6.7f, 9.0f, 11.2f, 13.2f, 15.2f, 17.0f, 18.7f, 20.2f, 21.4f, 22.5f, 23.4f, 24.0f, 24.4f, 24.6f, 25.4f, 30.9f, 36.2f, 41.2f, 46.7f, 52.7f, 58.4f, 63.5f, 68.0f, 75.4f, 83.3f, 90.4f, 96.6f, 102.0f, 106.7f, 111.2f, 114.8f, 117.2f, 118.4f, 118.6f, 117.6f, 115.4f, 112.2f, 109.2f, 107.8f, 107.0f, 105.2f, 102.5f, 98.7f, 94.0f, 88.3f, 81.8f, 74.6f, 66.6f, 57.9f, 48.8f, 39.1f, 32.1f, 25.6f, 19.2f, 13.9f, 11.6f, 9.9f, 8.0f, 6.1f, 4.1f},
        {2.0f, 1.7f, 2.0f, 4.3f, 6.7f, 9.0f, 11.2f, 13.2f, 15.2f, 17.0f, 18.7f, 20.2f, 21.4f, 22.5f, 23.4f, 24.0f, 24.4f, 24.6f, 25.4f, 30.9f, 36.2f, 41.2f, 46.7f, 52.7f, 58.4f, 63.5f, 68.0f, 75.4f, 83.3f, 90.4f, 96.6f, 102.0f, 106.7f, 111.2f, 114.8f, 117.2f, 118.4f, 118.6f, 117.6f, 115.4f, 112.2f, 109.2f, 107.8f, 107.0f, 105.2f, 102.5f, 98.7f, 94.0f, 88.3f, 81.8f, 74.6f, 66.6f, 57.9f, 48.8f, 39.1f, 32.1f, 25.6f, 19.2f, 13.9f, 11.6f, 9.9f, 8.0f, 6.1f, 4.1f}
    },
    {   // yoshi
        {3.1f, 5.6f, 8.1f, 10.5f, 12.8f, 15.0f, 17.2f, 24.5f, 31.6f, 38.4f, 44.9f, 50.9f, 56.4f, 61.4f, 65.7f, 71.4f, 79.7f, 87.2f, 93.9f, 99.7f, 104.5f, 108.5f, 112.3f, 115.0f, 116.6f, 117.2f, 119.1f, 119.8f, 119.4f, 117.9f, 115.8f, 114.4f, 111.9f, 108.2f, 103.6f, 97.9f, 91.4f, 85.8f, 80.6f, 74.6f, 72.0f, 70.3f, 69.6f, 68.2f, 66.2f, 63.5f, 60.2f, 56.4f, 52.0f, 47.1f, 41.7f, 35.9f, 29.8f, 23.4f, 18.9f, 14.8f, 10.5f, 6.2f, 1.7f, -2.7f, -6.1f, -4.0f, -1.8f, 0.5f},
        {14.7f, 19.0f, 24.4f, 29.6f, 34.5f, 39.0f, 43.2f, 47.0f, 50.3f, 53.7f, 61.0f, 68.0f, 74.3f, 79.9f, 84.7f, 88.7f, 92.7f, 96.0f, 98.4f, 99.8f, 102.1f, 104.1f, 105.2f, 105.1f, 104.1f, 104.4f, 103.7f, 102.1f, 99.5f, 95.9f, 91.4f, 86.9f, 83.8f, 79.8f, 77.9f, 76.6f, 74.6f, 71.9f, 68.4f, 65.3f, 65.6f, 65.2f, 64.2f, 62.6f, 60.4f, 57.6f, 54.2f, 50.3f, 46.0f, 41.2f, 36.0f, 30.4f, 24.6f, 18.5f, 14.4f, 10.7f, 6.8f, 7.5f, 8.8f, 10.1f, 11.2f, 12.3f, 13.2f, 14.0f},
        {37.4f, 39.6f, 41.5f, 43.0f, 48.0f, 53.8f, 59.1f, 63.8f, 67.9f, 71.4f, 74.7f, 77.8f, 80.1f, 81.7f, 83.6f, 86.1f, 87.8f, 88.6f, 88.6f, 89.3f, 89.9f, 89.7f, 88.6f, 86.7f, 83.9f, 80.4f, 79.1f, 77.0f, 75.8f, 76.5f, 76.5f, 75.7f, 74.1f, 71.9f, 69.8f, 67.3f, 64.3f, 60.6f, 60.4f, 60.9f, 60.8f, 60.1f, 58.8f, 56.9f, 54.5f, 51.6f, 48.2f, 44.3f, 40.0f, 35.3f, 30.3f, 24.9f, 19.4f, 19.0f, 19.1f, 19.0f, 18.8f, 18.4f, 17.8f, 21.3f, 25.1f, 28.6f, 31.8f, 34.8f},
        {54.5f, 57.4f, 59.8f, 61.6f, 63.1f, 64.8f, 65.8f, 66.2f, 66.3f, 67.9f, 68.9f, 69.3f, 69.0f, 68.8f, 69.5f, 69.6f, 69.0f, 67.7f, 65.7f, 63.2f, 62.2f, 61.5f, 60.5f, 62.8f, 64.5f, 65.6f, 66.0f, 65.9f, 65.5f, 65.2f, 64.4f, 62.9f, 60.8f, 58.1f, 54.8f, 51.0f, 52.2f, 53.9f, 55.0f, 55.7f, 55.8f, 55.4f, 54.4f, 52.9f, 50.9f, 48.4f, 45.5f, 42.1f, 38.3f, 34.7f, 34.0f, 33.5f, 34.5f, 36.4f, 39.0f, 41.1f, 42.9f, 44.3f, 45.3f, 45.8f, 45.8f, 45.5f, 47.0f, 51.0f},
        {62.4f, 61.3f, 59.7f, 59.5f, 59.3f, 58.5f, 57.1f, 55.2f, 55.1f, 54.5f, 53.3f, 51.7f, 49.5f, 46.9f, 45.0f, 44.5f, 43.6f, 45.5f, 47.9f, 49.9f, 51.4f, 52.5f, 53.0f, 54.2f, 54.9f, 55.0f, 54.6f, 53.7f, 52.3f, 50.3f, 47.9f, 45.0f, 41.8f, 41.5f, 41.7f, 44.3f, 46.6f, 48.3f, 49.6f, 50.5f, 50.8f, 50.6f, 50.0f, 48.9f, 48.7f, 50.3f, 51.5f, 52.8f, 55.2f, 57.1f, 58.5f, 59.3f, 59.5f, 59.2f, 58.3f, 56.8f, 55.5f, 58.2f, 60.3f, 61.8f, 62.7f, 63.1f, 62.8f, 62.9f},
        {54.0f, 50.3f, 47.9f, 45.6f, 43.0f, 39.9f, 36.4f, 32.6f, 28.7f, 27.3f, 25.7f, 25.7f, 27.8f, 29.6f, 31.2f, 32.4f, 34.6f, 36.8f, 38.5f, 40.0f, 41.0f, 41.6f, 41.9f, 41.7f, 41.1f, 40.2f, 38.8f, 37.7f, 38.6f, 39.2f, 39.5f, 43.5f, 47.1f, 50.2f, 52.8f, 55.2f, 57.2f, 58.6f, 61.9f, 65.1f, 67.6f, 69.4f, 72.7f, 75.5f, 77.5f, 78.8f, 79.4f, 79.1f, 78.2f, 76.4f, 74.1f, 75.0f, 76.3f, 76.9f, 76.8f, 75.9f, 74.2f, 72.5f, 70.5f, 67.8f, 64.4f, 61.7f, 59.7f, 57.1f},
        {36.8f, 31.3f, 25.6f, 22.0f, 18.8f, 16.1f, 16.8f, 17.5f, 19.0f, 20.4f, 21.6f, 22.6f, 23.3f, 24.0f, 26.5f, 28.7f, 30.7f, 32.4f, 33.7f, 34.8f, 35.5f, 35.8f, 35.9f, 35.5f, 34.9f, 34.5f, 39.4f, 43.8f, 47.9f, 51.6f, 55.0f, 57.9f, 61.6f, 66.6f, 71.0f, 74.7f, 79.1f, 83.6f, 87.3f, 90.2f, 92.2f, 93.3f, 93.5f, 92.8f, 91.2f, 91.4f, 93.3f, 94.3f, 94.4f, 93.5f, 91.8f, 89.5f, 87.0f, 83.7f, 79.6f, 75.3f, 72.2f, 68.5f, 64.1f, 59.1f, 54.5f, 50.7f, 46.5f, 41.8f},
        {9.6f, 8.5f, 7.3f, 6.0f, 5.5f, 7.2f, 8.7f, 10.2f, 11.5f, 12.8f, 13.9f, 14.9f, 15.7f, 16.5f, 19.3f, 21.8f, 24.2f, 26.3f, 28.1f, 29.7f, 31.0f, 33.6f, 39.1f, 44.2f, 49.3f, 53.8f, 57.9f, 62.8f, 69.3f, 75.1f, 80.9f, 87.5f, 93.3f, 98.2f, 102.1f, 105.0f, 106.9f, 107.8f, 107.7f, 107.5f, 110.5f, 112.5f, 113.3f, 113.1f, 111.8f, 109.4f, 107.0f, 103.5f, 99.1f, 93.6f, 89.6f, 85.0f, 79.5f, 73.3f, 66.6f, 61.4f, 55.7f, 49.3f, 42.6f, 35.4f, 27.8f, 21.4f, 16.5f, 11.4f},
        {1.8f, 0.6f, -0.7f, -1.9f, -0.7f, 0.5f, 1.7f, 2.8f, 4.0f, 5.1f, 6.2f, 7.2f, 8.1f, 9.1f, 12.1f, 15.0f, 20.3f, 26.0f, 31.8f, 37.3f, 42.5f, 47.3f, 52.0f, 59.6f, 66.7f, 75.3f, 83.3f, 90.4f, 96.7f, 102.1f, 106.4f, 109.8f, 112.0f, 113.5f, 118.0f, 122.2f, 125.2f, 127.0f, 127.6f, 127.0f, 125.8f, 123.8f, 120.5f, 116.1f, 112.0f, 108.0f, 102.9f, 96.8f, 89.8f, 83.8f, 77.5f, 70.4f, 62.7f, 54.4f, 45.5f, 36.6f, 30.1f, 23.2f, 18.2f, 15.1f, 11.9f, 8.6f, 5.2f, 3.1f},
        {1.8f, 0.6f, -0.7f, -1.9f, -0.7f, 0.5f, 1.7f, 2.8f, 4.0f, 5.1f, 6.2f, 7.2f, 8.1f, 9.1f, 12.1f, 15.0f, 20.3f, 26.0f, 31.8f, 37.3f, 42.5f, 47.3f, 52.0f, 59.6f, 66.7f, 75.3f, 83.3f, 90.4f, 96.7f, 102.1f, 106.4f, 109.8f, 112.0f, 113.5f, 118.0f, 122.2f, 125.2f, 127.0f, 127.6f, 127.0f, 125.8f, 123.8f, 120.5f, 116.1f, 112.0f, 108.0f, 102.9f, 96.8f, 89.8f, 83.8f, 77.5f, 70.4f, 62.7f, 54.4f, 45.5f, 36.6f, 30.1f, 23.2f, 18.2f, 15.1f, 11.9f, 8.6f, 5.2f, 3.1f}
    }
};
static constexpr int kRollPose = 4;
static constexpr double kRollRadius = 40.0;   // (the tuck's size: how fast it turns for his speed)
// roll.bca's own turn at each frame (radians from upright; measured from the DS model, feet to face: about 32 degrees a
// frame, from upright at frame 0 to lying back at 8-9 -- the dive rollout's somersault, which its state turns him
// through as well). What is seen is this plus the turn put on the model, kept smooth from the run to the roll and back
static const double kRollOwnTurn[10] = {0.1117, 0.6074, 1.1345, 1.7104, 2.3457, 3.0159, 3.6687, 4.2673, 4.8101, 4.8101};
static double roll_rate(int speed) { return std::min(speed / 4096.0 / kRollRadius, 0.8); }   // (a ball of the tuck's size rolling at his speed)
// The start hop (add the Odyssey start hop too): Odyssey's mSlopeRollingStartJumpPower 12 with its
// gravity 1.5 (a 60 fps frame's) -- a hop of 16 frames of 60, 8 steps, he curls in the air and lands rolling. At the
// DS's scale (its run 36 a step against Odyssey's 14 a frame of 60: x9/7): 30.9 up a step, 7.7 a step off it, 62 high.
// Drawn, as the rest of the roll's look (the model lifted; he and his shadow stay on the floor), and kept out of the pose
// blend (a place, not a pose); he stands up from the roll only once he has landed
static constexpr double kRollHopUp = 12 * 2 * 9 / 7.0, kRollHopG = 1.5 * 4 * 9 / 7.0, kRollHopSteps = 2 * kRollHopUp / kRollHopG;
static double roll_hop(double t) { return t > 0 && t < kRollHopSteps ? kRollHopUp * t - kRollHopG * t * t / 2 : 0.0; }
// Wario's Dash Attack in place of the roll (Wario World's: a burst forward shoulder
// first that knocks enemies over): crouch, then attack -- the crouch slide's physics (its slow steering, slopes, walls)
// at 2 of his runs, held 10 steps then braking x0.81 a step, over at 16 steps or under 0.9 runs, when he runs on; drawn
// in the DS's run (0x3f) played fast, leant forward 30 degrees; each step the DS's slide-kick hit (func_ov002_020dbaec,
// flag 0x200 -- Wario's own longer reach; enemies take it as a slide kick, and it breaks the black rocks as his kicks
// do). Jump from it is a long jump, as from the roll
static constexpr double kDashSteps = 16, kDashHold = 10, kDashLean = 0.52;
extern "C" int sm64ds_move_roll_pose() { return kRollPose; }
extern "C" int sm64ds_move_roll_frame() {   // (roll.bca's frame now: curling, rolling (4) or uncurling)
    const MoveRoll &r = g_move_roll[gActivePlayerSlot & 3];
    return r.pl && r.phase != 1 ? static_cast<int>(std::clamp(r.frame, 0.0, 9.0)) : kRollPose;
}
static bool roll_on() { const MoveRoll &r = g_move_roll[gActivePlayerSlot & 3]; return r.pl && r.seen + 2 >= g_frames; }
extern "C" int sm64ds_move_long(int timer) {
    if (move_mode() == 1) return timer > 13;   // (the crouch's timer from 30: N64, the 16 steps after crouching)
    return timer != 0 || (move_mode() == 2 && roll_on());   // (Modern: a jump out of the roll is a long jump, Odyssey's)
}
static const void *g_move_bounce[4];
extern "C" int sm64ds_move_bounce(const void *pl, int ds) {
    g_move_bounce[gActivePlayerSlot & 3] = nullptr;
    if (move_mode() != 1) return ds;
    g_move_bounce[gActivePlayerSlot & 3] = pl;
    return 0x24000;   // (the N64's 30 at the DS's scale: 144 high, its 128 -- the DS takes gravity off before it moves)
}
extern "C" int sm64ds_move_rise(const void *pl, int vs, int accel) {
    const void *&b = g_move_bounce[gActivePlayerSlot & 3];
    if (b != pl) return accel;
    if (vs < 0 || move_mode() != 1) { b = nullptr; return accel; }
    return -0x4000;
}
// Modern's own moves (Odyssey's, with the DS's states):
// the ground pound -- B in its wind-up or its fall dives toward the stick (Odyssey's dive, only from a ground pound), and
// jump from its second step on the ground to the end of its getting up is a high flip straight up (the ground-pound jump,
// a little over a backflip); 1 dive, 2 jump
extern "C" int sm64ds_move_pound(const void *, int step, int airborne, int timer) {
    if (move_mode() != 2) return 0;
    const uint16_t pressed = *reinterpret_cast<const uint16_t *>(data_0209f498 + (gActivePlayerSlot & 3) * 0x18 + 6);
    if ((pressed & 1) && (step > 0 || (step == 0 && airborne))) return 1;
    if ((pressed & 2) && ((step == 0 && !airborne && timer != 0 && timer <= 4) || step < 0)) return 2;
    return 0;
}
// The roll: crouch + B (Odyssey's ZL + Y) -- the DS's crouch slide with no loss (0.4% a step, Odyssey's 0.2% of 60 fps),
// so slopes speed it and walls turn it as the DS's slide does. From 1.43 runs (Odyssey's 20 of 14); B boosts to 1.64,
// then 1.86 (its 23, 26), 8 steps apart at the soonest; jump is a long jump; letting go of R stands him up still
// running; under 1.21 runs (its 17) he is crouch-sliding again. Op 0, B in the crouch: 2 a roll begun, 1 a boost (or
// one too soon: nothing), 0 the DS's slide kick or sweep
extern "C" int sm64ds_move_roll_b(const void *pl, int *speed, int16_t *heading, int16_t face, int run) {
    if (move_mode() != 2 || move_char() == 3) return 0;   // (Yoshi: no roll -- Odyssey's Yoshi has none; the DS's move)
    MoveRoll &r = g_move_roll[gActivePlayerSlot & 3];
    if (move_char() == 2) {   // (Wario: the Dash Attack, once -- no boosts; 4 begun)
        if (roll_on() && r.pl == pl) return 1;
        r = {pl, g_frames, g_frames, 0, 0.0, 0.0, 0, false, 1, 0, 0.0, 0.0, 0.0, 0.0, kRollHopSteps, 1};
        if (*speed < 0x1000) *heading = face;
        *speed = std::max(*speed, run * 2);
        move_pose_ease(pl, 3);
        return 4;
    }
    if (roll_on() && r.pl == pl) {
        if (g_frames - r.boost_at < 16) return 1;
        r.level = std::min(r.level + 1, 2);
        r.boost_at = g_frames;
        *speed = std::max(*speed, static_cast<int>(run * (r.level == 1 ? 1.64 : 1.86)));
        if (r.phase == 2) {   // (a boost while uncurling: curled up again, rolling on from the turn he is at)
            const double s = std::min(1.0, (r.frame - kRollPose) / 5.0), m0 = r.omega * r.du;
            r.spin = r.th0 + r.dth * (3 * s * s - 2 * s * s * s) + m0 * (s - 2 * s * s + s * s * s) - kRollOwnTurn[kRollPose];
            r.phase = 1; move_pose_ease(pl, 3);
            return 3;
        }
        return 1;
    }
    r = {pl, g_frames, g_frames, 0, 0.0, 0.0, 0, false, 0, 0, 0.0, 0.0, 0.0, 0.0, 0.0, 0};
    if (*speed < 0x1000) *heading = face;
    *speed = std::max(*speed, static_cast<int>(run * 1.43));
    r.omega = roll_rate(*speed);
    move_pose_ease(pl, 3);
    return 2;
}
// each crouch step: 1 stand up (R let go), 2 back to a crouch (too slow, or the mode changed), 3 roll on, 0 no roll;
// 4 curling or uncurling: roll.bca set to sm64ds_move_roll_frame() (set, not played: the crouch's slide can return before
// its AdvanceAnims), the crouch sliding on as it does while he moves
extern "C" int sm64ds_move_roll_check(const void *pl, int speed, int run) {
    MoveRoll &r = g_move_roll[gActivePlayerSlot & 3];
    if (!roll_on() || r.pl != pl) { r.pl = nullptr; return 0; }
    r.seen = g_frames;
    r.hop += move_share();
    if (r.kind == 1) {   // (the Dash Attack: 5 dashing on -- its hit this step --, 1 over: he runs on)
        if (move_mode() != 2) { r.pl = nullptr; return 2; }
        r.frame += move_share();
        if (r.frame >= kDashSteps || speed < static_cast<int>(run * 0.9)) { r.pl = nullptr; move_pose_ease(pl, 4); return 1; }
        return 5;
    }
    const double step = 2.0 * move_share();   // (roll.bca at 2 frames a step)
    if (r.phase == 0) {   // curling: frame 0 to 4 in 2 steps, the turn seen gathering from still to the roll's rate
        r.frame += step;
        if (r.frame < kRollPose) return 4;
        r.frame = kRollPose; r.phase = 1;
        r.spin = r.omega - kRollOwnTurn[kRollPose];   // (seen: omega * 2 steps / 2, the even speed-up's distance)
        return 4;
    }
    if (r.phase == 2) {   // uncurling: frame 4 to 9 in du steps, the turn slowing to rest upright
        r.frame += 5.0 / r.du * move_share();
        if (r.frame < kRollPose + 5) return 4;
        const int then = r.then;
        r.pl = nullptr;
        move_pose_ease(pl, 4);
        return then;
    }
    const uint16_t held = *reinterpret_cast<const uint16_t *>(data_0209f498 + (gActivePlayerSlot & 3) * 0x18 + 4);
    const double low = move_char() == 1 ? 1.12 : 1.21;   // (Luigi rolls on longer: to 1.12 runs)
    int end = move_mode() != 2 ? 2 : !(held & 0x400) ? 1 : speed < static_cast<int>(run * low) ? 2 : 0;
    if (end && move_mode() != 2) { r.pl = nullptr; return 2; }
    if (r.hop < kRollHopSteps) end = 0;   // (not in the hop's air)
    if (end) {   // the uncurl: begun when the turn left to the next upright can be slowed to rest over 2.5-4 steps from
        // the rate he rolls at (a cubic ease: more than a third of the rate x length, no more than all of it) -- else
        // he rolls on until it can, under a turn (Odyssey's 5 frames of 60 at the shortest)
        const double turn = 2 * 3.14159265358979, w = std::max(r.omega, 0.3);
        const double th = r.spin + kRollOwnTurn[kRollPose], lo = w * 2.5 / 3;
        const double up = std::ceil((th + lo) / turn) * turn, d = up - th;
        if (d <= w * 4) {
            r.phase = 2; r.then = end; r.frame = kRollPose;
            r.th0 = th; r.dth = d; r.du = std::clamp(2 * d / w, 2.5, 4.0); r.omega = w;
            return 4;
        }
    }
    r.omega = roll_rate(speed);
    r.spin += r.omega * move_share();
    return 3;
}
static MoveRoll *roll_of(const void *pl) {
    for (MoveRoll &r : g_move_roll) if (r.pl == pl && r.seen + 2 >= g_frames) return &r;
    return nullptr;
}
// an enemy knocked over by the roll pops as in Odyssey (d_enemy_base's death start sends it to the DS's short death);
// the Dash Attack (kind 1) keeps the DS's long fling, as Wario's barge sends things flying
static const void *g_roll_popped[16];   // (enemies the roll popped: they go in a puff when their pop ends)
extern "C" int sm64ds_move_roll_pop(const void *attacker, const void *enemy) {
    const MoveRoll *r = roll_of(attacker);
    if (!r || r->kind != 0 || move_mode() != 2) return 0;
    static unsigned next;
    g_roll_popped[next++ & 15] = enemy;
    return 1;
}
extern "C" int sm64ds_move_roll_popped(const void *enemy) {
    for (const void *&e : g_roll_popped) if (e == enemy) { e = nullptr; return 1; }
    return 0;
}
extern "C" void sm64ds_move_roll_draw(const void *pl, int ch, int *off_y, int16_t *ax) {
    MoveRoll *r = roll_of(pl);
    if (!r) return;
    if (r->kind == 1) {   // (the Dash Attack: leant forward, easing in over 2 steps and out over its last 3)
        const double e = std::clamp(std::min(r->frame / 2.0, (kDashSteps - r->frame) / 3.0), 0.0, 1.0);
        r->real_ax = *ax; r->drawn = true;
        *ax = static_cast<int16_t>(*ax + std::lround(kDashLean * e * e * (3 - 2 * e) * 32768.0 / 3.14159265358979));
        return;
    }
    const double turn = 2 * 3.14159265358979;
    const int f0 = r->phase == 1 ? kRollPose : static_cast<int>(std::clamp(r->frame, 0.0, 9.0)), f1 = f0;   // (the frame set: whole frames)
    double spin = r->spin;   // (the turn put on the model: the turn seen less roll.bca's own at the frame shown)
    if (r->phase == 0) { const double s = std::clamp(r->frame / kRollPose, 0.0, 1.0); spin = r->omega * s * s - kRollOwnTurn[f0]; }
    if (r->phase == 2) {
        const double s = std::clamp((r->frame - kRollPose) / 5.0, 0.0, 1.0), m0 = r->omega * r->du;
        spin = r->th0 + r->dth * (3 * s * s - 2 * s * s * s) + m0 * (s - 2 * s * s + s * s * s) - kRollOwnTurn[f0];
    }
    const double t = spin - std::floor(spin / turn) * turn, u = t / turn * 64;
    const double fr = f0;
    const int i0 = static_cast<int>(u) & 63, i1 = (i0 + 1) & 63;
    const double fu = u - std::floor(u), ff = fr - f0;
    auto at = [&](int f) { const float *row = kRollLift[ch & 3][f]; return row[i0] + (row[i1] - row[i0]) * fu; };
    *off_y += static_cast<int>((at(f0) + (at(f1) - at(f0)) * ff + 1.5 + roll_hop(r->hop)) * 4096);
    r->real_ax = *ax; r->drawn = true;
    *ax = static_cast<int16_t>(static_cast<long>(std::lround(t * 32768.0 / 3.14159265358979)));   // (t: the turn in [0, 2pi))
}
extern "C" void sm64ds_move_roll_undraw(const void *pl, int16_t *ax) {
    for (MoveRoll &r : g_move_roll) if (r.pl == pl && r.drawn) { *ax = r.real_ax; r.drawn = false; }
}
extern "C" int sm64ds_move_roll_loss(const void *pl, int t) {
    const MoveRoll &r = g_move_roll[gActivePlayerSlot & 3];
    if (!roll_on() || r.pl != pl) return t;
    if (r.kind == 1) return r.frame < kDashHold ? 0x1000 : 0xcf5;   // (the dash: held, then x0.81 a step)
    return r.phase == 2 ? 0xe71 : move_char() == 1 ? 0xff8 : 0xff0;   // (Odyssey's: x0.998 a frame rolling, x0.95 uncurling -- per
    // 30 Hz step; Luigi x0.999, his grip)
}
// Modern's pose blends: the DS cuts from one
// animation to the next in a step; Odyssey fades. Going into a crouch, into the roll and out of it, his bones fade from
// the pose last shown to the new one over a few steps -- each bone's place and turn about him (his model's turn and lift
// in it, his position out), turns slerped, so the roll's own turn and lift fade too
struct MovePose {
    const void *pl, *model; int bones; bool have, crouched;
    uint64_t from_frame; int steps; float from[64][12], last[64][12];
};
static MovePose g_move_pose[4];
static MovePose *pose_of(const void *pl, bool make) {
    for (MovePose &p : g_move_pose) if (p.pl == pl) return &p;
    if (!make) return nullptr;
    for (MovePose &p : g_move_pose) if (!p.pl) { p = {}; p.pl = pl; return &p; }
    MovePose &p = g_move_pose[gActivePlayerSlot & 3]; p = {}; p.pl = pl; return &p;
}
void rt::move_pose_ease(const void *pl, int steps) {
    MovePose *p = pose_of(pl, true);
    if (!p->have) return;
    std::memcpy(p->from, p->last, sizeof p->from);
    p->from_frame = g_frames; p->steps = steps;
}
namespace {
struct Q { double w, x, y, z; };
Q mat_quat(const double m[3][3]) {   // (rows as given; any consistent reading slerps the same turn)
    const double tr = m[0][0] + m[1][1] + m[2][2];
    Q q;
    if (tr > 0) { const double s = std::sqrt(tr + 1) * 2; q = {s / 4, (m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s}; }
    else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) { const double s = std::sqrt(1 + m[0][0] - m[1][1] - m[2][2]) * 2; q = {(m[2][1] - m[1][2]) / s, s / 4, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s}; }
    else if (m[1][1] > m[2][2]) { const double s = std::sqrt(1 + m[1][1] - m[0][0] - m[2][2]) * 2; q = {(m[0][2] - m[2][0]) / s, (m[0][1] + m[1][0]) / s, s / 4, (m[1][2] + m[2][1]) / s}; }
    else { const double s = std::sqrt(1 + m[2][2] - m[0][0] - m[1][1]) * 2; q = {(m[1][0] - m[0][1]) / s, (m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, s / 4}; }
    const double n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    return {q.w / n, q.x / n, q.y / n, q.z / n};
}
void quat_mat(Q q, double m[3][3]) {
    const double w = q.w, x = q.x, y = q.y, z = q.z;
    m[0][0] = 1 - 2 * (y * y + z * z); m[0][1] = 2 * (x * y - z * w); m[0][2] = 2 * (x * z + y * w);
    m[1][0] = 2 * (x * y + z * w); m[1][1] = 1 - 2 * (x * x + z * z); m[1][2] = 2 * (y * z - x * w);
    m[2][0] = 2 * (x * z - y * w); m[2][1] = 2 * (y * z + x * w); m[2][2] = 1 - 2 * (x * x + y * y);
}
Q slerp(Q a, Q b, double t) {
    double d = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
    if (d < 0) { b = {-b.w, -b.x, -b.y, -b.z}; d = -d; }
    double ka = 1 - t, kb = t;
    if (d < 0.9995) { const double th = std::acos(d), sn = std::sin(th); ka = std::sin((1 - t) * th) / sn; kb = std::sin(t * th) / sn; }
    Q q = {a.w * ka + b.w * kb, a.x * ka + b.x * kb, a.y * ka + b.y * kb, a.z * ka + b.z * kb};
    const double n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    return {q.w / n, q.x / n, q.y / n, q.z / n};
}
// row-vector 4x3s (the DS's: v' = v M, rows 0-2 the turn, row 3 the place), as doubles
void mul43(const double a[12], const double b[12], double o[12]) {
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 3; ++j)
            o[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j] + (i == 3 ? b[9 + j] : 0.0);
}
bool inv43(const double m[12], double o[12]) {
    const double a = m[0], b = m[1], c = m[2], d = m[3], e = m[4], f = m[5], g = m[6], h = m[7], k = m[8];
    const double A = e * k - f * h, B = -(d * k - f * g), C = d * h - e * g, det = a * A + b * B + c * C;
    if (std::fabs(det) < 1e-12) return false;
    const double r = 1 / det;
    o[0] = A * r; o[1] = -(b * k - c * h) * r; o[2] = (b * f - c * e) * r;
    o[3] = B * r; o[4] = (a * k - c * g) * r; o[5] = -(a * f - c * d) * r;
    o[6] = C * r; o[7] = -(a * h - b * g) * r; o[8] = (a * e - b * d) * r;
    for (int j = 0; j < 3; ++j) o[9 + j] = -(m[9] * o[j] + m[10] * o[3 + j] + m[11] * o[6 + j]);
    return true;
}
}
// after the body's bones are posed for the frame (transforms: the model's 4x3s, 20.12; model_mtx: the body's own;
// pos: his position in the model's units)
extern "C" void sm64ds_move_pose_blend(const void *pl, int *transforms, int bones, const int *model_mtx, int px, int py, int pz, int crouching) {
    if (move_mode() != 2 || bones <= 0 || bones > 64) { if (MovePose *p = pose_of(pl, false)) p->pl = nullptr; return; }
    MovePose *p = pose_of(pl, true);
    if (p->model != model_mtx || p->bones != bones) { p->have = false; p->steps = 0; p->model = model_mtx; p->bones = bones; }
    if (crouching && !p->crouched && p->have) move_pose_ease(pl, 3);   // (into a crouch: the DS's crouch begins from its own first frame)
    p->crouched = crouching != 0;
    if (const MoveRoll *r = roll_of(pl)) py += static_cast<int>(roll_hop(r->hop) * 4096 / 8);   // (the hop: his place, not his pose)
    double rel[12], inv[12];
    for (int j = 0; j < 12; ++j) rel[j] = model_mtx[j] / 4096.0;
    rel[9] -= px / 4096.0; rel[10] -= py / 4096.0; rel[11] -= pz / 4096.0;
    const bool can = inv43(rel, inv);
    double w = 1;
    if (p->steps > 0 && can) {
        const double x = std::clamp((g_frames - p->from_frame + 1) / (2.0 * p->steps + 1), 0.0, 1.0);   // (g_frames: 60 Hz refreshes, 2 a step)
        w = x * x * (3 - 2 * x);
        if (x >= 1) p->steps = 0;
    }
    for (int i = 0; i < bones; ++i) {
        double bone[12], cur[12];
        for (int j = 0; j < 12; ++j) bone[j] = transforms[i * 12 + j] / 4096.0;
        mul43(bone, rel, cur);   // (the bone about him)
        if (w < 1) {
            const float *f = p->from[i];
            double ma[3][3], mb[3][3], sa[3], sb[3], m[3][3], out[12], back[12];
            for (int r = 0; r < 3; ++r) {
                sa[r] = std::sqrt(f[r * 3] * f[r * 3] + f[r * 3 + 1] * f[r * 3 + 1] + f[r * 3 + 2] * f[r * 3 + 2]);
                sb[r] = std::sqrt(cur[r * 3] * cur[r * 3] + cur[r * 3 + 1] * cur[r * 3 + 1] + cur[r * 3 + 2] * cur[r * 3 + 2]);
                for (int c = 0; c < 3; ++c) { ma[r][c] = sa[r] > 0 ? f[r * 3 + c] / sa[r] : 0; mb[r][c] = sb[r] > 0 ? cur[r * 3 + c] / sb[r] : 0; }
            }
            quat_mat(slerp(mat_quat(ma), mat_quat(mb), w), m);
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) out[r * 3 + c] = m[r][c] * (sa[r] + (sb[r] - sa[r]) * w);
            for (int c = 0; c < 3; ++c) out[9 + c] = f[9 + c] + (cur[9 + c] - f[9 + c]) * w;
            mul43(out, inv, back);
            for (int j = 0; j < 12; ++j) transforms[i * 12 + j] = static_cast<int>(std::lround(back[j] * 4096.0));
            for (int j = 0; j < 12; ++j) cur[j] = out[j];
        }
        for (int j = 0; j < 12; ++j) p->last[i][j] = static_cast<float>(cur[j]);
    }
    p->have = can;
}
// Luigi's gentler falls (3D World's Luigi falls slower): gravity x0.85 while he falls in the air (not in the ground
// pound, under water or in his own scuttle, whose gravity is already a quarter), at each update (func_ov002_020bf36c)
extern "C" int sm64ds_move_fall(const void *, int acc, int vs, int airborne, int skip) {
    if (!move_mode() || move_char() != 1 || !airborne || skip || vs >= 0 || acc > -0x3000) return acc;
    return static_cast<int>(acc * move_feel().fall);
}
// Wario's ground-pound shockwave (Wario World's Piledriver, which knocks out everything near): landing from a ground
// pound, the DS's own ground-pound hit (flag 0x20) out to 200 around him for that step -- the radius the DS already gives
// Wario's pound in VS (func_ov002_020dbc94). N64 and Modern; the radius, 0 for none
extern "C" int sm64ds_move_quake(const void *) { return move_mode() && move_char() == 2 ? 0xc8000 : 0; }
extern "C" void sm64ds_move_roll_end(const void *pl) { MoveRoll &r = g_move_roll[gActivePlayerSlot & 3]; if (r.pl == pl) r.pl = nullptr; }
struct MoveCoyote { const void *pl; uint64_t first, seen; };
static MoveCoyote g_move_coyote[4];
extern "C" int sm64ds_move_coyote(const void *pl, int from_ground) {
    MoveCoyote &s = g_move_coyote[gActivePlayerSlot & 3];
    if (s.pl != pl || s.seen + 2 < g_frames) { s.pl = pl; s.first = g_frames; }   // (a fall begun afresh: g_frames counts the
    s.seen = g_frames;                                                         // DS's 60 Hz refreshes, its steps every other)
    if (move_mode() != 2 || !from_ground || g_frames - s.first >= 4) return 0;   // (2 steps: with the step the ground
    // state itself still reads the jump as he goes over the edge, 3 -- 100 ms, Odyssey's 6 frames of 60)
    return (*reinterpret_cast<const uint16_t *>(data_0209f498 + (gActivePlayerSlot & 3) * 0x18 + 6) & 2) != 0;
}
