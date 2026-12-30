// Controller rumble and the collection and impact effects: the moments the host turns into rumble (game_rumble) and
// bursts (game_fx), noted by hooks in the player, the coins, the star and the key.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "runtime.h"
#include "rumble_fx.h"

// (declared as game_rt.cpp declares it)
extern "C" uint8_t gLocalPlayerId;
using rt::g_frames;   // the runtime's clock, read-only here

// ---- Controller rumble (the pick from modern Mario games): the game's moments for the host's
// controllers -- hurt, burnt, shocked, squashed, lost, bonked, Bowser's quakes, a star, coins, landings by their fall,
// the ground pound, the cannon's shot. Each event: bit 31, the local player's bit 24, strength 0-255 << 16, the player
// << 8, the kind (the host's RumbleKind plays it). Taken from the game's step (game_rumble), up to 32 waiting
static uint32_t g_rumble_q[32];
static int g_rumble_n;
static void rumble_push(int k, int kind, int strength) {
    if (k < 0 || k > 3 || g_rumble_n >= 32) return;
    g_rumble_q[g_rumble_n++] = 0x80000000u | (k == gLocalPlayerId ? 1u << 24 : 0u) | static_cast<uint32_t>(std::clamp(strength, 0, 255)) << 16 |
                               static_cast<uint32_t>(k) << 8 | static_cast<uint32_t>(kind);
    if (static const bool tr = std::getenv("SM64DS_RUMBLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "rumble %llu: player %d kind %d strength %d\n", (unsigned long long)g_frames, k + 1, kind, strength);
}
EXPORT("game_rumble") uint32_t game_rumble() {   // (the oldest waiting, 0 none)
    if (!g_rumble_n) return 0;
    const uint32_t e = g_rumble_q[0];
    std::memmove(g_rumble_q, g_rumble_q + 1, sizeof(uint32_t) * static_cast<size_t>(--g_rumble_n));
    return e;
}
// ---- Collection and impact effects (the pick from modern Mario games): where a coin or a star was
// taken and where a ground pound or a long fall landed, for the host's bursts (world_fx.mm's drawBursts): sparkles
// flying out of a coin (bigger for a red or blue one), a star's burst and flash, a ring of dust, a ground pound's
// shockwave (7). Each event: the kind, the place (world units), the game frame; up to 32 waiting, taken after each
// step (game_fx)
static int32_t g_fx_q[32][6];
static int g_fx_n;
static int32_t g_fx_out[6];
// (dir: a way it is thrown, 0 none -- 1 + yaw (12 bits: 4096 a turn) << 11 + pitch (11 bits: -90..90 degrees); at: its
//  frame, 0 this one)
static void fx_push(int kind, const int32_t *pos, int dy = 0, int32_t dir = 0, uint64_t at = 0) {
    if (g_fx_n >= 32 || !pos) return;
    int32_t *e = g_fx_q[g_fx_n++];
    e[0] = kind; e[1] = pos[0] >> 12; e[2] = (pos[1] >> 12) + dy; e[3] = pos[2] >> 12; e[4] = static_cast<int32_t>(at ? at : g_frames);
    e[5] = dir;
    if (static const bool tr = std::getenv("SM64DS_FX_TRACE") != nullptr; tr)
        std::fprintf(stderr, "fx %llu: kind %d at %d %d %d\n", (unsigned long long)g_frames, kind, e[1], e[2], e[3]);
}
// (the oldest waiting, copied out -- its address, 0 none: kind, x, y, z, frame, way)
EXPORT("game_fx") uint32_t game_fx() {
    if (!g_fx_n) return 0;
    std::memcpy(g_fx_out, g_fx_q[0], sizeof g_fx_out);
    std::memmove(g_fx_q, g_fx_q + 1, sizeof g_fx_q[0] * static_cast<size_t>(--g_fx_n));
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_fx_out));
}
// A coin taken (daCoin_c's yellow 1, red 2, blue 5; dActor_c::GivePlayerCoins 1): sparkles where it was -- 1 yellow,
// 2 red, 3 blue
extern "C" void sm64ds_fx(int kind, const void *actor) {
    if (actor) fx_push(kind, reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(actor) + 0x5c));
}
enum { RB_HURT = 1, RB_HURT_WATER, RB_BURN, RB_SHOCK, RB_SQUISH, RB_DEAD, RB_FALL_OUT, RB_BONK, RB_QUAKE, RB_STAR, RB_COIN, RB_LAND, RB_CANNON, RB_STUCK, RB_POUND };
static bool g_rb_pound[4];
static bool g_flew[4];   // each player shot out of a cannon at their last step (the flight's end: sm64ds_rumble_step)
static uint64_t g_flew_at[4];   // ... the last step they were (a flight's landing, a wall met, up to 3 s on: still in the air from it)
static bool g_flew_done[4];   // ... its landing (or wall) shown: once a shot
static int32_t g_blast_pos[4][3];   // the shot's blast waiting for his first step out (its way): where, when (0 none)
static uint64_t g_blast_at[4];
static bool flew_lately(int k) { return !g_flew_done[k] && (g_flew[k] || (g_flew_at[k] && g_frames < g_flew_at[k] + 90)); }
extern "C" int _ZN7daPly_c22IsBeingShotOutOfCannonEv(void *);
static uint32_t g_hit_seq[4];   // each player's hits taken (the 2D effects' hit flash: HiresPresent hud_state bits 14-21)
static uint32_t g_got_seq[4];   // each player's stars and keys collected (the warm bloom: hud_state bits 22-25)
static void rumble_state(void *pl, const char *name) {
    const int k = static_cast<const uint8_t *>(pl)[0x6d8];
    if (k < 0 || k > 3) return;
    static const char *const hurt[] = {"Hurt", "HurtWater", "BurnFire", "BurnLava", "Electrocute", "Squish", "DeadHit"};
    for (const char *h : hurt)
        if (std::strcmp(name, h) == 0) { ++g_hit_seq[k]; break; }
    static const struct { const char *n; int kind, s; } m[] = {
        {"Hurt", RB_HURT, 200}, {"HurtWater", RB_HURT_WATER, 150}, {"BurnFire", RB_BURN, 220}, {"BurnLava", RB_BURN, 255},
        {"Electrocute", RB_SHOCK, 200}, {"Squish", RB_SQUISH, 230}, {"DeadHit", RB_DEAD, 220}, {"DeadPit", RB_FALL_OUT, 160},
        {"Bonk", RB_BONK, 150}, {"BowserEarthquake", RB_QUAKE, 230}, {"CannonShot", RB_CANNON, 230}, {"StuckInGround", RB_STUCK, 170},
    };
    g_rb_pound[k] = std::strcmp(name, "GroundPound") == 0 || (g_rb_pound[k] && std::strcmp(name, "Land") == 0);
    {   // the cannon's flight (Graphics -> Cannon flight; the host keeps these only with it on): the shot's blast at the
        // mouth (8), a wall met in flight -- a spark where he hits it (11)
        const int32_t *pos = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(pl) + 0x5c);
        if (std::strcmp(name, "CannonShot") == 0) {   // (the blast: sent with his first step out, the way he goes)
            std::memcpy(g_blast_pos[k], pos, sizeof g_blast_pos[k]);
            g_blast_at[k] = g_frames;
            g_flew_done[k] = false;
        }
        else if (flew_lately(k) && std::strcmp(name, "Bonk") == 0) { fx_push(11, pos, 40); g_flew_done[k] = true; }
        if (static const bool tr = std::getenv("SM64DS_FLIGHT_TRACE") != nullptr; tr && (flew_lately(k) || std::strcmp(name, "CannonShot") == 0))
            std::fprintf(stderr, "flight %llu: player %d state %s\n", (unsigned long long)g_frames, k + 1, name);
    }
    for (const auto &e : m)
        if (std::strcmp(name, e.n) == 0) { rumble_push(k, e.kind, e.s); return; }
}
// Each player's step (daPly_c::Behavior): a landing by how fast it fell (over 52 units a frame -- a long fall or a
// triple jump's; plain jumps land at 35-50), the ground pound's landing; coins taken (gNumCoins: a tick a coin, more for a red or blue one)
extern "C" void sm64ds_rumble_step(void *pl, int airborne, int vert_speed) {
    const int k = static_cast<const uint8_t *>(pl)[0x6d8];
    if (k < 0 || k > 3) return;
    static int was_air[4], was_vs[4];
    static short coins[4] = {-1, -1, -1, -1};
    const bool flying = _ZN7daPly_c22IsBeingShotOutOfCannonEv(pl);
    if (g_blast_at[k] && (flying || g_frames > g_blast_at[k] + 20)) {   // the cannon's blast (8), thrown the way he flies
        const int32_t *pos = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(pl) + 0x5c);
        const double dx = pos[0] - g_blast_pos[k][0], dy = pos[1] - g_blast_pos[k][1], dz = pos[2] - g_blast_pos[k][2];
        int32_t dir = 0;
        if (flying && dx * dx + dy * dy + dz * dz > 1.0) {
            const double yaw = std::atan2(dx, dz), pitch = std::atan2(dy, std::hypot(dx, dz));
            const int yq = static_cast<int>(std::lround((yaw / 6.283185307179586 + 1.0) * 4096.0)) & 4095;
            const int pq = std::clamp(static_cast<int>(std::lround((pitch / 3.141592653589793 + 0.5) * 2046.0)), 0, 2046);
            dir = 1 + (yq << 11) + pq;
        }
        fx_push(8, g_blast_pos[k], 0, dir, g_blast_at[k]);
        g_blast_at[k] = 0;
    }
    if (was_air[k] && !airborne) {
        const int fall = -was_vs[k] / 4096;   // (units a frame)
        const int32_t *pos = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(pl) + 0x5c);
        // (no dust of ours: the DS's own clouds and stars already -- kind 7 a shockwave across the ground, Graphics ->
        //  Ground-pound shockwave, drawn only with it on)
        if (flew_lately(k)) { fx_push(9, pos); fx_push(10, pos); g_flew_done[k] = true; }   // (a cannon flight's landing: a dust burst, a shockwave -- Cannon flight)
        if (g_rb_pound[k]) { rumble_push(k, RB_POUND, 230); fx_push(7, pos); }
        else if (fall > 52) { rumble_push(k, RB_LAND, std::min(255, 90 + (fall - 52) * 7)); fx_push(6, pos); }   // (a plain or double jump lands at 35-50: none)
        g_rb_pound[k] = false;
    }
    was_air[k] = airborne;
    was_vs[k] = vert_speed;
    if (static const bool tr = std::getenv("SM64DS_FLIGHT_TRACE") != nullptr; tr && flying != g_flew[k])
        std::fprintf(stderr, "flight %llu: player %d %s (airborne %d)\n", (unsigned long long)g_frames, k + 1, flying ? "shot out" : "flight over", airborne);
    g_flew[k] = flying;
    if (flying) g_flew_at[k] = g_frames;
    else if (!airborne) g_flew_at[k] = 0;   // (on the ground some other way: no landing to come)
    if (static const char *ft = std::getenv("SM64DS_FX_TEST"); ft && k == 0) {   // (test runs: "kind@frame[;...]" -- an effect at player 1, 40 up)
        for (const char *e = ft; e && *e; e = std::strchr(e, ';') ? std::strchr(e, ';') + 1 : nullptr) {
            int kind = 0; unsigned at = 0;
            if (std::sscanf(e, "%d@%u", &kind, &at) == 2 && g_frames == at)
                fx_push(kind, reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(pl) + 0x5c), 40);
        }
    }
    extern short gNumCoins[];
    const short c = gNumCoins[k];
    if (coins[k] >= 0 && c > coins[k] && c - coins[k] <= 10) rumble_push(k, RB_COIN, (c - coins[k]) * 50);
    coins[k] = c;
}
// A star collected (daStar_c::CheckPickup, its toucher): that player's controller, and the star's burst where it was
extern "C" void sm64ds_rumble_star(void *toucher, void *star) {
    if (star) fx_push(4, reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(star) + 0x5c));   // (its burst: the effects)
    if (toucher && *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(toucher) + 0xc) == 191) {   // (a player: actorID 191)
        const int k = static_cast<const uint8_t *>(toucher)[0x6d8];
        rumble_push(k, RB_STAR, 255);
        if (k >= 0 && k < 4) ++g_got_seq[k];
    }
}
// A Bowser key collected (daObjKey_c, its collector): the 2D effects' warm bloom, as for a star
extern "C" void sm64ds_got_key(void *pl) {
    const int k = pl ? static_cast<const uint8_t *>(pl)[0x6d8] : -1;
    if (k >= 0 && k < 4) ++g_got_seq[k];
}

// rumble_fx.h's names for the rest of the runtime, bound to the statics above (nothing else writes them)
namespace rt {
const uint32_t (&g_hit_seq)[4] = ::g_hit_seq;
const uint32_t (&g_got_seq)[4] = ::g_got_seq;
void rumble_state(void *pl, const char *name) { ::rumble_state(pl, name); }
}
