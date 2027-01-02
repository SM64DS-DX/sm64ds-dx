// The game's sound for the host: this frame's mix, the placed sounds and the space around the camera (game_audio);
// footsteps, player one's and other characters'; sounds that carry on from actors asleep near player one (cont_fill);
// and where each sound is (sm64ds_sound_pos). Owns g_slot_owner.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

#include "../snd7.h"
#include "runtime.h"
#include "split_cam.h"   // (split_cam's views: rt/split_cam.cpp)
#include "vs_flow.h"   // (vs_flow's views and writable references: rt/vs_flow.cpp
#include "view.h"
#include "coop.h"   // (the co-op adventure's forwarders and views: rt/coop.cpp)
#include "camera.h"   // (the camera chain and the host's sticks, read-only: rt/camera.cpp)

// (declared as game_rt.cpp declares them)
extern "C" uint8_t gLocalPlayerId;
// C linkage, as game_rt.cpp's references are (gPlayers, ACTOR_DEBUG_NAMES): its first block-scope declaration of each
// is in an extern "C" function, which the later ones inherit; here the first (snd_walled's) would be C++
extern "C" void *gPlayers[];
extern "C" int ACTOR_DEBUG_NAMES[];
struct Vector3;
struct Vector3_16;
struct dActor_c { bool DetectRaycastClsn(Vector3 &start, Vector3 &end, bool storeHitPos);   // (uses no member)
                  static dActor_c *Spawn(unsigned int, unsigned int, const Vector3 &, const Vector3_16 *, signed char, short);
                  static dActor_c *FindWithActorID(unsigned int, dActor_c *);
                  static dActor_c *Next(const dActor_c *); };
using rt::g_frames;   // the runtime's clock (read-only)
using rt::g_cam_n; using rt::g_cam_depth; using rt::g_cam_have; using rt::g_cam_save;   // split_cam's (read-only)
using rt::g_vs_versus_sounds;   // vs_flow's (read-only)
using rt::g_sleeping;   // view's notes of the actors asleep: cont_fill erases the expired ones (the writable reference

// This frame's audio (game/snd7.cpp): 32768 Hz stereo int16, interleaved.
// Returns the address of {samples, frames, sound mode, stage}: the frames are
// handed over once; the sound mode is the options menu's (0 Surround,
// 1 Headphones, 2 Stereo; SetSoundMode) and the stage gCurrentSublevel, for
// the host's spatial rendering and reverb.
extern "C" unsigned char data_0209d4b4;   // the sound mode
extern "C" signed char gCurrentSublevel;
extern "C" int32_t data_0209b3ec[12];      // the view matrix (Matrix4x3, 20.12 fixed point)
// out[4]: the same frames in float, music and effects apart (snd7::take_float); out[5]: player one
// under water (daPly_c::mIsUnderwater), for the host's muffling.
extern "C" int *sm64ds_music_handle(void), *sm64ds_sub_handle(void);   // Sound.cpp (a host fix)
// out[6]: 16 mono streams of the positioned effects (4096 floats each, out[1] frames), out[7] 16 of:
struct Positioned { uint32_t active; float x, y, z; uint32_t occluded, kind; float wx, wy, wz; };   // camera units; the host's PosInfo (wx..: the world, world units)
// out[8]: the space around the camera (the host's SpaceProbe); out[9]: player one's footsteps this
// frame ({count, ids[8]}: the step sounds' ids, by the ground)
struct SpaceProbe { uint32_t valid; float dist[12]; };
extern uint32_t g_steps[8], g_nsteps;
// out[10]: the level's state for the host's per-level sound (LevelState); out[11]: the voices for
// the host's own mixer (snd7::MixFrame), 0 when mixed here
struct LevelState { int32_t stage; uint32_t ttc_mode; uint32_t water_valid; float cam_depth, surface_y, cam_y; float view[12]; };
using rt::sm64ds_water_surface;   // (camera's, in rt/camera.cpp: its rt:: forwarder)
// out[12]: the continuation's facts (the host's, Enhanced / Cinematic): each SND player's positioned
// sound's owner (an actor's unique id, 0 unknown), and the actors asleep off screen near player one
struct ContInfo {
    uint32_t owner[16];
    uint32_t n;
    struct { uint32_t uid; float wx, wy, wz, x, y, z; uint32_t occluded; } s[6];   // the world (world units), camera space (camera units)
    uint32_t nstep;   // other characters' footsteps this frame: the SND player playing it, the ground (StepLayer's kind)
    struct { uint32_t slot, kind; } step[8];
    uint32_t have_player; float player[3];   // player one's camera-space place (camera units)
    uint32_t near_range, far_range;          // the game's sound range now (func_02048d80: full volume inside near, none past far)
};
static void cont_fill(ContInfo &ci);
// A wall between the camera and a sound (the game's own collision, along the line from the camera,
// 20.12 world): aimed a little above the sound (most sit on the floor) and stopped short of it, so
// the ground under it and the thing making it are no wall
// own: the actor making it (its unique id, 0 unknown), which is no wall before its own sound -- a Thwomp is solid and wider
// than the margin: its stomp was muffled by itself, as if far away, right beside it
extern uint32_t g_slot_owner[16];   // (below)
extern "C" int sm64ds_snd_line(const int32_t *from, const int32_t *to, uint32_t own);   // (hostfix_manual.json, d_actor.cpp)
static bool snd_walled(const int32_t *from, const int32_t *to, uint32_t own) {
    extern void *gPlayers[];
    if (!gPlayers[gLocalPlayerId]) return false;
    struct V3 { int32_t x, y, z; } a{from[0], from[1], from[2]}, b{to[0], to[1], to[2]};
    b.y += 80 << 12;
    const float dx = static_cast<float>(b.x - a.x), dy = static_cast<float>(b.y - a.y), dz = static_cast<float>(b.z - a.z);
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz), back = std::min(len * 0.5f, 120.0f * 4096.0f);
    if (len > 0) { b.x -= static_cast<int32_t>(dx / len * back); b.y -= static_cast<int32_t>(dy / len * back); b.z -= static_cast<int32_t>(dz / len * back); }
    return sm64ds_snd_line(&a.x, &b.x, own) != 0;
}
EXPORT("game_audio") uint32_t game_audio() {
    static uint32_t out[13];
    uint32_t n = 0;
    const int16_t *s = snd7::take(&n);
    out[0] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(s));
    out[1] = n;
    out[2] = data_0209d4b4;
    out[3] = static_cast<uint32_t>(static_cast<int32_t>(gCurrentSublevel));
    out[4] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(snd7::take_float()));
    {   // which SND players play the music now (the music handle, the sub-music's): its frames go apart
        uint16_t mask = 0;
        for (int *h : {sm64ds_music_handle(), sm64ds_sub_handle()}) {
            const uint8_t *sp = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(static_cast<uint32_t>(h[0])));
            if (sp && sp[0x2c]) mask |= static_cast<uint16_t>(1u << (sp[0x3c] & 15));   // NNSSndSeqPlayer: status, playerNo
        }
        snd7::set_music_players(mask);
        static const bool mute_music = std::getenv("SM64DS_MUTE_MUSIC") != nullptr;   // debugging: the effects alone
        if (mute_music) snd7::set_solo_players(static_cast<uint16_t>(~mask), true);
        static const bool mute_fx = std::getenv("SM64DS_MUTE_FX") != nullptr;   // debugging: the music alone
        if (mute_fx) snd7::set_solo_players(mask, true);
        static const bool mt = std::getenv("SM64DS_MUSIC_TRACE") != nullptr;   // debugging: the music handles
        static uint32_t mt_n;
        if (mt && (mt_n++ % 60) == 0) {
            int *hs[2] = {sm64ds_music_handle(), sm64ds_sub_handle()};
            for (int k = 0; k < 2; ++k) {
                const uint8_t *sp = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(static_cast<uint32_t>(hs[k][0])));
                std::fprintf(stderr, "music %d: handle %08x player %08x", k, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(hs[k])), static_cast<uint32_t>(hs[k][0]));
                if (sp) { std::fprintf(stderr, " bytes 2c..3f:"); for (int i = 0x2c; i < 0x40; ++i) std::fprintf(stderr, " %02x", sp[i]); }
                std::fprintf(stderr, "%s", k ? "\n" : " | ");
            }
        }
    }
    { extern void *gPlayers[]; out[5] = gPlayers[gLocalPlayerId] && static_cast<const uint8_t *>(gPlayers[gLocalPlayerId])[0x706] ? 1u : 0u; }
    {   // the positioned effects: each player's mono stream, where it is, and whether a wall stands
        // between it and the camera (the game's own collision, along the line from the camera)
        static float streams[16][4096];
        static Positioned info[16];
        uint16_t active = 0;
        float pos[16][3];
        int kinds[16];
        const float *live = snd7::take_positioned(&active, pos, kinds);
        // (mixed by the host: it has the streams; here every placed player's place and wall)
        const snd7::MixFrame *mf = snd7::take_mixframe();
        out[11] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(mf));
        if (mf) active |= snd7::positioned_players();
        extern void *gPlayers[];
        for (int i = 0; i < 16; ++i) {
            Positioned &o = info[i];
            o.active = (active >> i) & 1;
            if (!o.active) continue;
            std::memcpy(streams[i], live + i * 4096, n * sizeof(float));
            o.x = pos[i][0]; o.y = pos[i][1]; o.z = pos[i][2];
            o.kind = static_cast<uint32_t>(kinds[i]);
            // camera space (world / 8, data_0209b3ec) back to the world: p = R^T (e - t), x 8
            const int32_t *m = data_0209b3ec;
            const float e[3] = {o.x * 4096.0f - m[9], o.y * 4096.0f - m[10], o.z * 4096.0f - m[11]};
            const float c[3] = {static_cast<float>(-m[9]), static_cast<float>(-m[10]), static_cast<float>(-m[11])};
            struct V3 { int32_t x, y, z; } from, to;   // (Vector3's layout: three 20.12 words)
            int32_t *f = &from.x, *t = &to.x;
            for (int k = 0; k < 3; ++k) {
                float w = 0, wc = 0;
                for (int j = 0; j < 3; ++j) { w += m[3 * k + j] / 4096.0f * e[j]; wc += m[3 * k + j] / 4096.0f * c[j]; }
                t[k] = static_cast<int32_t>(w * 8);
                f[k] = static_cast<int32_t>(wc * 8);
            }
            o.wx = to.x / 4096.0f; o.wy = to.y / 4096.0f; o.wz = to.z / 4096.0f;
            const bool far_off = std::fabs(o.x) > 1e5f || std::fabs(o.y) > 1e5f || std::fabs(o.z) > 1e5f;   // (0x7fffffff: not shown)
            // (another player's own sound, placed from their camera -- one game's split screen, VS or co-op: never walled
            //  off -- the wall test runs from player 1's camera to a place that is relative to theirs, and lost
            //  player 2's jumps and stomps once they were apart: muffled, or routed the long way round)
            const bool theirs = (o.kind & 0xFF) == 3 && (o.kind >> 8) > 0;
            o.occluded = !far_off && !theirs && snd_walled(f, t, g_slot_owner[i]) ? 1 : 0;
            static const bool trace = std::getenv("SM64DS_SND3D_POS") != nullptr;   // debugging
            if (trace) std::fprintf(stderr, "snd3d player %d: cam %.0f %.0f %.0f world %d %d %d occluded %d\n", i, o.x, o.y, o.z,
                                    t[0] >> 12, t[1] >> 12, t[2] >> 12, o.occluded);
        }
        if (std::getenv("SM64DS_SND3D_POS") && gPlayers[gLocalPlayerId]) {   // the check: Mario's own camera-space place, back to the world
            const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]);
            const int32_t *wp = reinterpret_cast<const int32_t *>(pl + 0x5c), *cp = reinterpret_cast<const int32_t *>(pl + 0x74);
            const int32_t *m = data_0209b3ec;
            float w[3];
            for (int k = 0; k < 3; ++k) {
                w[k] = 0;
                for (int j = 0; j < 3; ++j) w[k] += m[3 * k + j] / 4096.0f * static_cast<float>(cp[j] - m[9 + j]);
                w[k] = w[k] * 8 / 4096.0f;
            }
            std::fprintf(stderr, "snd3d check: mario at %d %d %d, from his camera-space place %.0f %.0f %.0f\n", wp[0] >> 12, wp[1] >> 12, wp[2] >> 12, w[0], w[1], w[2]);
        }
        snd7::clear_positioned();
        out[6] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&streams[0][0]));
        out[7] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(info));
    }
    {   // The space around the camera, for the host's reverb: every 4 frames, 12 rays from the camera
        // (camera-space directions: 8 around, up, 3 up-and-out) through the game's collision, each
        // the distance to what it hits (world units), or 0 when nothing within 4000
        static SpaceProbe probe;
        static uint32_t probe_n;
        extern void *gPlayers[];
        if (!gPlayers[gLocalPlayerId]) probe.valid = 0;
        else if ((probe_n++ & 3) == 0) {
            static const float dirs[12][3] = {{0, 0, -1}, {0.7071f, 0, -0.7071f}, {1, 0, 0}, {0.7071f, 0, 0.7071f}, {0, 0, 1},
                                              {-0.7071f, 0, 0.7071f}, {-1, 0, 0}, {-0.7071f, 0, -0.7071f}, {0, 1, 0},
                                              {0.6f, 0.8f, 0}, {-0.6f, 0.8f, 0}, {0, 0.8f, -0.6f}};
            const int32_t *m = data_0209b3ec;
            float cam[3];
            for (int k = 0; k < 3; ++k) {
                cam[k] = 0;
                for (int j = 0; j < 3; ++j) cam[k] += m[3 * k + j] / 4096.0f * static_cast<float>(-m[9 + j]);
                cam[k] *= 8;   // (20.12, world)
            }
            struct V3 { int32_t x, y, z; };
            // level: the camera's heading only (a camera looking down at Mario would send its rays
            // into the ground and call that walls), up straight up
            float fw[3], rt[3];
            for (int k = 0; k < 3; ++k) { fw[k] = -m[3 * k + 2] / 4096.0f; rt[k] = m[3 * k] / 4096.0f; }
            fw[1] = rt[1] = 0;
            const float fl = std::max(1e-4f, std::sqrt(fw[0] * fw[0] + fw[2] * fw[2])), rl = std::max(1e-4f, std::sqrt(rt[0] * rt[0] + rt[2] * rt[2]));
            for (int k = 0; k < 3; k += 2) { fw[k] /= fl; rt[k] /= rl; }
            for (int r = 0; r < 12; ++r) {
                float w[3];
                for (int k = 0; k < 3; ++k) w[k] = dirs[r][0] * rt[k] - dirs[r][2] * fw[k] + (k == 1 ? dirs[r][1] : 0.0f);
                const float wl = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
                V3 a{static_cast<int32_t>(cam[0]), static_cast<int32_t>(cam[1]), static_cast<int32_t>(cam[2])};
                V3 b{static_cast<int32_t>(cam[0] + w[0] / wl * 4000 * 4096), static_cast<int32_t>(cam[1] + w[1] / wl * 4000 * 4096),
                     static_cast<int32_t>(cam[2] + w[2] / wl * 4000 * 4096)};
                const bool hit = static_cast<dActor_c *>(gPlayers[gLocalPlayerId])->DetectRaycastClsn(*reinterpret_cast<Vector3 *>(&a), *reinterpret_cast<Vector3 *>(&b), true);
                const float dx = (b.x - a.x) / 4096.0f, dy = (b.y - a.y) / 4096.0f, dz = (b.z - a.z) / 4096.0f;
                probe.dist[r] = hit ? std::max(1.0f, std::sqrt(dx * dx + dy * dy + dz * dz)) : 0.0f;
            }
            probe.valid = 1;
            static const bool trace = std::getenv("SM64DS_SPACE_TRACE") != nullptr;   // debugging
            if (trace) {
                std::fprintf(stderr, "space %u:", static_cast<unsigned>(g_frames));
                for (int r = 0; r < 12; ++r) std::fprintf(stderr, " %.0f", probe.dist[r]);
                std::fprintf(stderr, "\n");
            }
        }
        out[8] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&probe));
    }
    {
        static uint32_t steps[9];
        steps[0] = g_nsteps;
        for (uint32_t k = 0; k < g_nsteps; ++k) steps[1 + k] = g_steps[k];
        g_nsteps = 0;
        out[9] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(steps));
    }
    {   // the level: Tick Tock Clock's setting (data_0209f2c0: 0 slow, 1 fast, 2 random, 3 stopped), the
        // camera's depth under the water surface over player one (world units; + under), THI's scale
        static LevelState ls;
        extern uint8_t data_0209f2c0;
        ls.stage = gCurrentSublevel;
        ls.ttc_mode = data_0209f2c0;
        const int32_t *m = data_0209b3ec;
        float cam_y = 0;
        for (int j = 0; j < 3; ++j) cam_y += m[3 * 1 + j] / 4096.0f * static_cast<float>(-m[9 + j]);
        cam_y = cam_y * 8 / 4096.0f;
        bool have = false;
        ls.surface_y = sm64ds_water_surface(&have);
        ls.water_valid = have ? 1 : 0;
        ls.cam_depth = have ? ls.surface_y - cam_y : 0;
        ls.cam_y = cam_y;   // (world units: the ambient bed's wind rises with it)
        for (int k = 0; k < 12; ++k) ls.view[k] = m[k] / 4096.0f;   // (the camera: world / 8 -> camera units; sound round corners)
        // the giant island (25): its things slower and deeper; the tiny one (24): quicker, lighter
        snd7::set_world_pitch(gCurrentSublevel == 25 ? 0.8f : gCurrentSublevel == 24 ? 1.22f : 1.0f);
        out[10] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&ls));
    }
    {
        static ContInfo ci;
        cont_fill(ci);
        out[12] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&ci));
    }
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(out));
}
// A positioned sound's place (Sound2.cpp's helpers, a host fix): its SND player and the place
// relative to the camera they are given (camera units, 20.12)
// VS as one game: a sound at another player (theirs, or right where they are) is heard from THEIR camera --
// the game's volume and pan worked from that camera, the host placing it in their part of the window (each player's
// sounds from their screen). sm64ds_sound_where hands the game that place instead.
static int32_t g_where_xyz[3];   // (a Vector3: three 20.12 words)
#define g_where_vec (*reinterpret_cast<Vector3 *>(g_where_xyz))
static int g_where_owner = -1;
using rt::coop_picture_of;   // (coop's, in rt/coop.cpp: its rt:: forwarder)
extern "C" const Vector3 *sm64ds_sound_where(void *handle, const Vector3 *p) {
    g_where_owner = -1;
    if (!handle || !p || g_cam_n < 2 || g_cam_depth) return p;
    extern void *gPlayers[];
    const int32_t *v = reinterpret_cast<const int32_t *>(p);
    int owner = -1;
    for (int k = 0; k < g_cam_n; ++k)
        if (gPlayers[k] && reinterpret_cast<const uint8_t *>(p) == static_cast<const uint8_t *>(gPlayers[k]) + 0x74) owner = k;
    if (owner < 0) {
        int64_t bd = static_cast<int64_t>(20 << 12) * (20 << 12);
        for (int k = 0; k < g_cam_n; ++k) {
            if (!gPlayers[k]) continue;
            const int32_t *cs = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[k]) + 0x74);
            const int64_t dx = v[0] - cs[0], dy = v[1] - cs[1], dz = v[2] - cs[2], d = dx * dx + dy * dy + dz * dz;
            if (d < bd) { bd = d; owner = k; }
        }
    }
    // (co-op: heard from the picture they are in -- the joined view's camera when they share player 1's, their group's
    // leader's in a part of its own; sounds 3D-mixed by where they are in the picture they are seen in)
    if (owner > 0) owner = coop_picture_of(owner);
    if (owner < 0) {   // anything else -- an enemy, a coin, a box -- from the picture whose camera is nearest it (some of the other sounds from each screen too; before, all from player 1's camera, near player 2 hardly heard)
        extern int32_t data_0209b3ec[12];
        double e0[3] = {v[0] / 4096.0, v[1] / 4096.0, v[2] / 4096.0}, w0[3];
        for (int r = 0; r < 3; ++r) {
            w0[r] = 0;
            for (int c = 0; c < 3; ++c) w0[r] += (e0[c] - data_0209b3ec[9 + c] / 4096.0) * (data_0209b3ec[r * 3 + c] / 4096.0);
        }
        double best = std::sqrt(e0[0] * e0[0] + e0[1] * e0[1] + e0[2] * e0[2]);   // (player 1's camera: the camera space's origin)
        owner = 0;
        for (int k = 1; k < g_cam_n && k < 4; ++k) {
            if (!g_cam_have[k] || coop_picture_of(k) != k) continue;   // (a camera not shown: a member's, in a group's part)
            const int32_t *cp = reinterpret_cast<const int32_t *>(g_cam_save[k] + 0x3c);
            const double dx = w0[0] - cp[0] / 4096.0 / 8.0, dy = w0[1] - cp[1] / 4096.0 / 8.0, dz = w0[2] - cp[2] / 4096.0 / 8.0;
            const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d < best) { best = d; owner = k; }
        }
    }
    if (owner <= 0 || owner == gLocalPlayerId || owner >= g_cam_n || !g_cam_have[owner]) return p;
    // the place in the world (camera units, world / 8): out of player 1's view -- w = R^T (e - t)
    extern int32_t data_0209b3ec[12];
    double e[3] = {v[0] / 4096.0, v[1] / 4096.0, v[2] / 4096.0}, w[3];
    for (int r = 0; r < 3; ++r) {
        w[r] = 0;
        for (int c = 0; c < 3; ++c) w[r] += (e[c] - data_0209b3ec[9 + c] / 4096.0) * (data_0209b3ec[r * 3 + c] / 4096.0);
    }
    // ... into the owner's camera (its saved lookAt and pos: world, 20.12; the camera looks down -z)
    const int32_t *look = reinterpret_cast<const int32_t *>(g_cam_save[owner] + 0x30), *pos = reinterpret_cast<const int32_t *>(g_cam_save[owner] + 0x3c);
    double f[3], pw[3];
    for (int c = 0; c < 3; ++c) { f[c] = (look[c] - pos[c]) / 4096.0; pw[c] = pos[c] / 4096.0 / 8.0; }
    const double fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (fl < 1e-6) return p;
    for (double &x : f) x /= fl;
    double rt[3] = {-f[2], 0, f[0]};   // f x up(0,1,0)
    const double rl = std::sqrt(rt[0] * rt[0] + rt[2] * rt[2]);
    if (rl < 1e-6) return p;
    rt[0] /= rl; rt[2] /= rl;
    const double up[3] = {rt[1] * f[2] - rt[2] * f[1], rt[2] * f[0] - rt[0] * f[2], rt[0] * f[1] - rt[1] * f[0]};
    const double d[3] = {w[0] - pw[0], w[1] - pw[1], w[2] - pw[2]};
    g_where_xyz[0] = static_cast<int32_t>((d[0] * rt[0] + d[1] * rt[1] + d[2] * rt[2]) * 4096.0);
    g_where_xyz[1] = static_cast<int32_t>((d[0] * up[0] + d[1] * up[1] + d[2] * up[2]) * 4096.0);
    g_where_xyz[2] = static_cast<int32_t>(-(d[0] * f[0] + d[1] * f[1] + d[2] * f[2]) * 4096.0);
    g_where_owner = owner;
    return &g_where_vec;
}
#undef g_where_vec
extern "C" void sm64ds_sound_pos(void *handle, const Vector3 *p) {
    if (!handle || !p) return;
    const uint8_t *sp = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(*static_cast<const uint32_t *>(handle)));
    if (!sp) return;
    const int32_t *v = reinterpret_cast<const int32_t *>(p);
    // who it is: player one (his own camera-space place), a ghost (a sound a Boo -- "TERESA" in its
    // actor's name -- started: sm64ds_trace_seqarc learns them), or anything else
    extern void *gPlayers[];
    extern void *sm64ds_cur_actor;
    int kind = 0;
    if (g_where_owner > 0 && reinterpret_cast<const void *>(p) == g_where_xyz) kind = 3 | g_where_owner << 8;   // (VS as one game: another player's, from their camera)
    else if (gPlayers[gLocalPlayerId] && reinterpret_cast<const uint8_t *>(p) == static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]) + 0x74) kind = 1;
    else if ([&] {   // another player's (3: on one Mac's split screen their own game sounds them, the host app)
                 for (int k = 0; k < 4; ++k)
                     if (k != gLocalPlayerId && gPlayers[k] && reinterpret_cast<const uint8_t *>(p) == static_cast<const uint8_t *>(gPlayers[k]) + 0x74) return true;
                 return false;
             }()) kind = 3;   // (which one: sm64ds_sound_where's, in one game)
    else if (g_vs_versus_sounds) {
        // in VS, a sound right at a player -- a coin they picked up, a box they broke -- is theirs too: the
        // nearest player within ~160 world units (coin collections from every player's screen)
        int best = -1;
        int64_t bd = static_cast<int64_t>(20 << 12) * (20 << 12);   // (camera units: world / 8)
        for (int k = 0; k < 4; ++k) {
            if (!gPlayers[k]) continue;
            const int32_t *cs = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[k]) + 0x74);
            const int64_t dx = v[0] - cs[0], dy = v[1] - cs[1], dz = v[2] - cs[2], d = dx * dx + dy * dy + dz * dz;
            if (d < bd) { bd = d; best = k; }
        }
        if (best >= 0) kind = best == gLocalPlayerId ? 1 : 3 | best << 8;
    }
    if (kind == 0) {   // the sound itself: one a Boo started (its archive and index, NNSSndSeqPlayer 0x38 / 0x3a)
        extern uint8_t g_ghost_sound[8][1024 / 8];
        const unsigned arc = *reinterpret_cast<const uint16_t *>(sp + 0x38), idx = *reinterpret_cast<const uint16_t *>(sp + 0x3a);
        if (arc < 8 && idx < 1024 && ((g_ghost_sound[arc][idx >> 3] >> (idx & 7)) & 1)) kind = 2;
    }
    snd7::set_player_pos(sp[0x3c] & 15, v[0] / 4096.0f, v[1] / 4096.0f, v[2] / 4096.0f, kind);
    {   // whose it is (the continuation, game_audio out[12]): the actor being updated, when the sound is
        // at its camera-space place (most pass mCamSpacePos, 0x74; some a copy of it, or a point near)
        uint32_t own = 0;
        if (kind == 0 && sm64ds_cur_actor && sm64ds_cur_actor != gPlayers[gLocalPlayerId]) {
            const uint8_t *a = static_cast<const uint8_t *>(sm64ds_cur_actor);
            const int32_t *cs = reinterpret_cast<const int32_t *>(a + 0x74);
            const int32_t near = 64 << 12;   // (camera units: 512 world units)
            if (reinterpret_cast<const uint8_t *>(p) == a + 0x74 ||
                (std::abs(v[0] - cs[0]) < near && std::abs(v[1] - cs[1]) < near && std::abs(v[2] - cs[2]) < near))
                own = *reinterpret_cast<const uint32_t *>(a + 4);
        }
        g_slot_owner[sp[0x3c] & 15] = own;
        // a footstep (the host's layer by the ground under it): another playable character's (its step
        // sound already says the ground: bank 0, 0x20 + the sound type), or an actor's own (fstep_kind)
        extern void sm64ds_note_step(int slot, int kind, const void *actor);
        const unsigned arc = *reinterpret_cast<const uint16_t *>(sp + 0x38), idx = *reinterpret_cast<const uint16_t *>(sp + 0x3a);
        for (int k = 1; k < 4; ++k)
            if (gPlayers[k] && reinterpret_cast<const uint8_t *>(p) == static_cast<const uint8_t *>(gPlayers[k]) + 0x74 && arc == 0 && idx >= 32 && idx < 48)
                sm64ds_note_step(sp[0x3c] & 15, static_cast<int>(idx - 32), nullptr);
        static const bool otr = std::getenv("SM64DS_SOUND_OWNER_TRACE") != nullptr;   // debugging: each placed sound, whose
        if (otr && sm64ds_cur_actor)
            std::fprintf(stderr, "sound %u/%u on player %d: owner %u (actor class %u)\n", arc, idx, sp[0x3c] & 15, own,
                         *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(sm64ds_cur_actor) + 0xc));
        if (otr && arc == 1)   // (a voice: which player's place it was put at, and how they are)
            for (int k = 0; k < 4; ++k)
                if (const uint8_t *q = static_cast<const uint8_t *>(gPlayers[k]))
                    std::fprintf(stderr, "voice %u at %llu: player %d%s char %u y %d prev y %d state %08x step %u airborne %u no-control %u kind %u peak %d\n", idx, (unsigned long long)g_frames, k + 1,
                                 reinterpret_cast<const uint8_t *>(p) == q + 0x74 ? " (theirs)" : "", q[0x6d9], reinterpret_cast<const int32_t *>(q + 0x5c)[1] >> 12, reinterpret_cast<const int32_t *>(q + 0x68)[1] >> 12,
                                 *reinterpret_cast<const uint32_t *>(q + 0x370), q[0x6e3], q[0x6de], q[0x709], q[0x70a], *reinterpret_cast<const int32_t *>(q + 0x684) >> 12);
        if (own) sm64ds_note_step(sp[0x3c] & 15, -1 - static_cast<int>(arc * 1024 + idx), sm64ds_cur_actor);
    }
    {   // SM64DS_SOLO_SOUND="arc/index" (debugging): only the players placing that sound are heard
        static int solo_arc = -2, solo_idx = -1;
        static uint16_t solo_mask;
        if (solo_arc == -2) { solo_arc = -1; if (const char *e = std::getenv("SM64DS_SOLO_SOUND")) std::sscanf(e, "%d/%d", &solo_arc, &solo_idx); }
        if (solo_arc >= 0) {
            const int pn = sp[0x3c] & 15;
            const bool it = *reinterpret_cast<const uint16_t *>(sp + 0x38) == solo_arc && *reinterpret_cast<const uint16_t *>(sp + 0x3a) == solo_idx;
            solo_mask = static_cast<uint16_t>(it ? solo_mask | (1u << pn) : solo_mask & ~(1u << pn));
            snd7::set_solo_players(solo_mask, true);
        }
    }
    if (static const bool tr = std::getenv("SM64DS_SNDPOS_TRACE") != nullptr; tr)   // debugging
        std::fprintf(stderr, "sndpos %llu: player %d kind %d sound %u/%u at %d %d %d\n", (unsigned long long)g_frames, sp[0x3c] & 15, kind,
                     *reinterpret_cast<const uint16_t *>(sp + 0x38), *reinterpret_cast<const uint16_t *>(sp + 0x3a), v[0] >> 12, v[1] >> 12, v[2] >> 12);
}
// 0 Original (the DS's playback), 1 Enhanced, 2 Cinematic (snd7::set_quality)
EXPORT("game_audio_quality") void game_audio_quality(uint32_t q) { snd7::set_quality(static_cast<int>(q)); }
// One frame of sound with the game held (the host's boards -- How many players, the mode page, How to Play -- hold the
// game; the music stopped under them): the ARM7's sound driver runs on as the DS's does, its sequences
// playing, the game's logic still
EXPORT("game_audio_idle") void game_audio_idle(void) { snd7::render_frame(); }
// 1: the dry mix out (the host renders the sound mode); 0: the DS's own effect
EXPORT("game_audio_native") void game_audio_native(uint32_t on) { snd7::set_native(on != 0); }
uint32_t g_slot_owner[16];   // each SND player's positioned sound: the actor that played it (unique id), 0 unknown
// Other characters' footsteps (ContInfo.step): noted as they play, the ground read after the frame
// (game_audio: a probe mid-update could disturb what the actor itself is detecting). The actors'
// own step sounds, by the name the game knows them by and the sound (bank, id).
struct FootstepSound { const char *name; uint16_t bank, id; };
// (a survey of src/game/actors: each sound played on the walk / run cycle's foot-down frames, or a
// hopper's landing; RED_BOMBHEI's stamp is the pink Bob-ombs' feet going up and down on the spot)
static const FootstepSound kFootsteps[] = {
    {"KURIBO", 3, 0xd0}, {"KURIBO_S", 3, 0xd0}, {"KURIBO_L", 3, 0xd0},
    {"NOKONOKO", 3, 0xe4}, {"NOKONOKO_S", 3, 0xe4}, {"RACE_NOKO", 3, 0xe4},
    {"DONKETU", 3, 0xca}, {"BOSS_DONKETU", 3, 0xcc}, {"ICE_DONKETU", 3, 0xcc}, {"KING_DONKETU", 3, 0x168},
    {"KURIKING", 3, 0x15e}, {"BATAN", 3, 0xc5}, {"BATANKING", 3, 0xc5}, {"KOOPA", 3, 0xb0},
    {"BOMBHEI", 3, 0x132}, {"RED_BOMBHEI", 3, 0xd7}, {"BOMBKING", 3, 0x12d},
    {"MONKEY_THIEF", 3, 0xea}, {"MONKEY_STAR", 3, 0xea},
    {"PENGUIN_BABY", 3, 0xf3}, {"PENGUIN_MOTHER", 3, 0xde}, {"PENGUIN_DEFENDER", 3, 0xf3},
    {"PENGUIN_RACER", 3, 0xde}, {"PENGUIN_RACER", 3, 0xf3},
    {"SPIDER", 3, 0xf0}, {"HANACHAN", 3, 0x10a}, {"HANACHAN", 3, 0x11d},
    {"WANWAN", 3, 0x39}, {"WANWAN2", 3, 0x39}, {"MIP", 3, 0x123}, {"SNOWMAN", 3, 0xe5}, {"GAMAGUCHI", 3, 0x71},
};
struct StepNote { int slot, type; int32_t pos[3]; };
static StepNote g_step_notes[8];
static int g_nstep_notes;
// kind >= 0: the ground's sound type already known; < 0: -1 - (bank * 1024 + id), an actor's sound
void sm64ds_note_step(int slot, int kind, const void *actor) {
    if (snd7::quality() == 0 || g_nstep_notes >= 8) return;
    StepNote &n = g_step_notes[g_nstep_notes];
    n.slot = slot;
    n.type = kind;
    if (kind < 0) {
        if (!actor) return;
        const unsigned aid = *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(actor) + 0xc);
        static int8_t walker[0x188][4];   // per actor class: the first 4 matching table rows + 1 (0: not looked up; -1 none)
        if (aid >= 0x188) return;
        if (!walker[aid][0]) {
            extern int ACTOR_DEBUG_NAMES[];
            const char *nm = reinterpret_cast<const char *>(static_cast<uintptr_t>(ACTOR_DEBUG_NAMES[aid]));
            int w = 0;
            for (int r = 0; r < static_cast<int>(sizeof kFootsteps / sizeof kFootsteps[0]) && w < 4; ++r)
                if (nm && std::strcmp(nm, kFootsteps[r].name) == 0) walker[aid][w++] = static_cast<int8_t>(r + 1);
            if (!w) walker[aid][0] = -1;
        }
        const int code = -1 - kind;
        bool step = false;
        for (int w = 0; w < 4 && walker[aid][w] > 0; ++w) {
            const FootstepSound &f = kFootsteps[walker[aid][w] - 1];
            step |= code == f.bank * 1024 + f.id;
        }
        if (!step) return;
        std::memcpy(n.pos, static_cast<const uint8_t *>(actor) + 0x5c, sizeof n.pos);
    }
    ++g_nstep_notes;
}
extern "C" int sm64ds_ground_sound(void *self, const int *at);   // (d_bg_ch_gnd.cpp, a host fix)
static void steps_fill(ContInfo &ci) {
    extern void *gPlayers[];
    ci.nstep = 0;
    for (int i = 0; i < g_nstep_notes; ++i) {
        const StepNote &n = g_step_notes[i];
        int type = n.type;
        if (type < 0) type = gPlayers[gLocalPlayerId] ? sm64ds_ground_sound(gPlayers[gLocalPlayerId], n.pos) : -1;
        static const bool tr0 = std::getenv("SM64DS_STEP_TRACE") != nullptr;   // debugging
        if (tr0) std::fprintf(stderr, "other step noted: player %d ground type %d at %d %d %d\n", n.slot, type, n.pos[0] >> 12, n.pos[1] >> 12, n.pos[2] >> 12);
        if (type < 0 || type >= 10) continue;   // (10 up: no layer -- water, and the like)
        ci.step[ci.nstep].slot = static_cast<uint32_t>(n.slot);
        ci.step[ci.nstep].kind = static_cast<uint32_t>(type / 2);   // 0 dirt, 1 grass, 2 hard floor, 3 snow, 4 sand (the host's StepLayer)
        ++ci.nstep;
    }
    g_nstep_notes = 0;
    static const bool tr = std::getenv("SM64DS_STEP_TRACE") != nullptr;   // debugging
    if (tr) for (uint32_t i = 0; i < ci.nstep; ++i) std::fprintf(stderr, "other step: player %u kind %u\n", ci.step[i].slot, ci.step[i].kind);
}
// (game_audio out[12]) the nearest six asleep within 2500 world units of player one, in the last
// few frames (an actor gone stops updating: forgotten)
extern "C" uint32_t data_02099fa8, data_02099fac;   // the sound range (Sound2.cpp SetSoundRange)
static void cont_fill(ContInfo &ci) {
    std::memcpy(ci.owner, g_slot_owner, sizeof ci.owner);
    ci.n = 0;
    steps_fill(ci);
    extern void *gPlayers[];
    ci.near_range = data_02099fa8;
    ci.far_range = data_02099fac;
    ci.have_player = 0;
    if (gPlayers[gLocalPlayerId]) {
        const int32_t *cp = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]) + 0x74);
        if (std::abs(cp[0]) < 0x40000000 && std::abs(cp[1]) < 0x40000000 && std::abs(cp[2]) < 0x40000000) {
            ci.have_player = 1;
            for (int k = 0; k < 3; ++k) ci.player[k] = cp[k] / 4096.0f;
        }
    }
    for (auto it = g_sleeping.begin(); it != g_sleeping.end();)
        if (g_frames - it->second.frame > 4) it = g_sleeping.erase(it); else ++it;
    if (snd7::quality() == 0 || !gPlayers[gLocalPlayerId] || g_sleeping.empty()) return;
    const int32_t *pp = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]) + 0x5c);
    std::pair<float, uint32_t> near[64];
    int nn = 0;
    for (const auto &[uid, sn] : g_sleeping) {
        const float dx = (sn.pos[0] - pp[0]) / 4096.0f, dy = (sn.pos[1] - pp[1]) / 4096.0f, dz = (sn.pos[2] - pp[2]) / 4096.0f;
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (d < 2500 && nn < 64) near[nn++] = {d, uid};
    }
    std::sort(near, near + nn);
    const int32_t *m = data_0209b3ec;   // the view (world / 8 -> camera space, 20.12)
    int32_t cam[3];
    for (int k = 0; k < 3; ++k) {
        float wc = 0;
        for (int j = 0; j < 3; ++j) wc += m[3 * k + j] / 4096.0f * static_cast<float>(-m[9 + j]);
        cam[k] = static_cast<int32_t>(wc * 8);
    }
    for (int i = 0; i < std::min(nn, 6); ++i) {
        const SleepNote &sn = g_sleeping[near[i].second];
        auto &o = ci.s[ci.n++];
        o.uid = near[i].second;
        o.wx = sn.pos[0] / 4096.0f; o.wy = sn.pos[1] / 4096.0f; o.wz = sn.pos[2] / 4096.0f;
        float e[3];
        for (int c = 0; c < 3; ++c) {
            float w = 0;
            for (int j = 0; j < 3; ++j) w += sn.pos[j] / 8.0f * (m[3 * j + c] / 4096.0f);
            e[c] = (w + m[9 + c]) / 4096.0f;
        }
        o.x = e[0]; o.y = e[1]; o.z = e[2];
        o.occluded = snd_walled(cam, sn.pos, o.uid) ? 1 : 0;
    }
}

// SM64DS_SE_TRACE=1 (debugging): each system sound effect (func_02012790) as it is played
extern "C" int sm64ds_trace_se(unsigned int id) {
    static const bool on = std::getenv("SM64DS_SE_TRACE") != nullptr;
    if (on) std::fprintf(stderr, "se %llu: %u\n", (unsigned long long)g_frames, id);
    return 0;
}

// SM64DS_SND3D_TRACE=1 (debugging): each positional sound effect asked for (func_02048a1c) -- kind, id, place (game units)
// (and every footstep of player one's: bank 0, ids 32-47 -- the step by the ground's kind, in pairs --
// asked for with the player's own camera-space place; game_audio hands them to the host)
uint32_t g_steps[8], g_nsteps;
extern "C" void sm64ds_trace_snd3d(int kind, int id, const int *pos) {
    extern void *gPlayers[];
    if (kind == 0 && id >= 32 && id < 48 && gPlayers[gLocalPlayerId] && g_nsteps < 8 &&
        pos == reinterpret_cast<const int *>(static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]) + 0x74))
        g_steps[g_nsteps++] = static_cast<uint32_t>(id);
    static const bool on = std::getenv("SM64DS_SND3D_TRACE") != nullptr;
    if (on) std::fprintf(stderr, "snd3d %llu: kind %d id %d at %d %d %d\n", (unsigned long long)g_frames, kind, id, pos[0] / 4096, pos[1] / 4096, pos[2] / 4096);
}

void *sm64ds_cur_actor;   // the actor dActor_c::BeforeBehavior last ran for (a hostfix: debugging)
// SM64DS_SEQARC_TRACE=1 (debugging): each sound-archive entry started (func_0204f6f8: archive, index)
// (and the ghosts' sounds learnt: a sound a Boo starts is a ghost's wherever it is updated from after)
uint8_t g_ghost_sound[8][1024 / 8];
extern "C" void sm64ds_trace_seqarc(int arc, int idx) {
    if (sm64ds_cur_actor && arc >= 0 && arc < 8 && idx >= 0 && idx < 1024) {
        const unsigned aid = *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(sm64ds_cur_actor) + 0xc);
        static int8_t ghost[0x188];
        if (aid < 0x188) {
            if (!ghost[aid]) {
                extern int ACTOR_DEBUG_NAMES[];
                const char *nm = reinterpret_cast<const char *>(static_cast<uintptr_t>(ACTOR_DEBUG_NAMES[aid]));
                ghost[aid] = nm && std::strstr(nm, "TERESA") ? 2 : 1;
            }
            if (ghost[aid] == 2) g_ghost_sound[arc][idx >> 3] |= static_cast<uint8_t>(1u << (idx & 7));
        }
    }
    static const bool on = std::getenv("SM64DS_SEQARC_TRACE") != nullptr;
    if (!on) return;
    unsigned aid = 0xFFFF;
    if (sm64ds_cur_actor) aid = *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(sm64ds_cur_actor) + 0xc);
    extern int ACTOR_DEBUG_NAMES[];
    const char *nm = aid < 0x188 ? reinterpret_cast<const char *>(static_cast<uintptr_t>(ACTOR_DEBUG_NAMES[aid])) : "?";
    int pos[3] = {0, 0, 0};
    if (sm64ds_cur_actor) for (int k = 0; k < 3; ++k) pos[k] = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(sm64ds_cur_actor) + 0x5c)[k] / 4096;
    std::fprintf(stderr, "seqarc %llu: archive %d index %d -- last actor updated %u %s at %d %d %d\n", (unsigned long long)g_frames, arc, idx, aid, nm ? nm : "?", pos[0], pos[1], pos[2]);
}
// SM64DS_WAVEARC_TRACE=1 (test runs): a sound the DS refuses -- its bank (id 0x10000 + bank) or a wave archive not loaded (func_02051a98)
extern "C" void sm64ds_trace_wavearc(unsigned id, int loaded) {
    static const bool on = std::getenv("SM64DS_WAVEARC_TRACE") != nullptr;
    if (on && !loaded) std::fprintf(stderr, "wavearc %llu: %s %u not loaded -- the sound refused\n", (unsigned long long)g_frames, id >> 16 ? "bank" : "wave archive", id & 0xffff);
}
extern "C" void sm64ds_trace_sndrange(int kind, int id, unsigned dist, unsigned lim, const int *v) {
    static const bool on = std::getenv("SM64DS_SEQARC_TRACE") != nullptr;
    if (on) std::fprintf(stderr, "sndrange %llu: kind %d id %d dist %u lim %u camspace %d %d %d\n", (unsigned long long)g_frames, kind, id, dist, lim, v[0] / 4096, v[1] / 4096, v[2] / 4096);
}
