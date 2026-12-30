// VS Battle Mode: power and lives, the shells, the weapons and their colours, ammo cards, items, eggs, the clock, the
// portal, the starts, and battle_step, which runs it all each frame.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ntr/mmio.h"
#include "ntr/gx.h"
#include "runtime.h"
#include "split_cam.h"   // (split_cam's views: rt/split_cam.cpp)
#include "vs_flow.h"
#include "vs_play.h"
#include "vs_colours.h"
#include "rumble_fx.h"
#include "battle.h"
#include "coop.h"   // (the co-op adventure's forwarders and views: rt/coop.cpp)

// (declared as game_rt.cpp declares them: lines 436-444 at HEAD)
struct Vector3;
struct Vector3_16;
struct sm64ds_Vector3 { int32_t x, y, z; };
struct dActor_c { bool DetectRaycastClsn(Vector3 &start, Vector3 &end, bool storeHitPos);   // (uses no member)
                  static dActor_c *Spawn(unsigned int, unsigned int, const Vector3 &, const Vector3_16 *, signed char, short);
                  static dActor_c *FindWithActorID(unsigned int, dActor_c *);
                  static dActor_c *Next(const dActor_c *); };
extern "C" uint8_t gLocalPlayerId;   // (game_rt.cpp line 49 at HEAD)
extern "C" int data_0208ee44;   // (455)
extern "C" void *gPlayers[];           // (C language linkage, as game_rt.cpp's first declarations give it: block-scope,
extern "C" int8_t gCurrentSublevel;    // in the extern "C" game_frame -- the body's own block-scope ones redeclare them)
using rt::vs_icon_ramp;   // (rt/vs_colours.cpp, with the Yoshi colours)
using rt::vs_col_of;
// (forwarders for the body's own forward declarations, which redeclare them)
static void bt_cam_behind(int k, const uint8_t *p) { rt::bt_cam_behind(k, p); }   // (split_cam's)
static void camyaw_trace() { rt::camyaw_trace(); }   // (coop's)
using rt::g_frames;   // core's clock (read-only)
using rt::g_battle; using rt::g_battle_lives; using rt::g_battle_n; using rt::g_battle_time; using rt::bt_course;   // vs_flow's (read-only)
using rt::rw::g_vs_time;   // vs_flow's: the writable reference
using rt::g_vs_pool; using rt::vs_rand; using rt::vs_pool_build;   // vs_play's
using rt::g_vs_pool_n;   // vs_play's: the writable reference
using rt::rumble_state;   // rumble's
using rt::g_ds_play; using rt::ds_aim; using rt::ds_play_aim;   // aim's (core)
// ---- VS Battle Mode ---------------------------------------------------------------------
// Picked on the mode page (game_vs_rules bit 1). Every Yoshi has 8 segments of power: a hit takes them (the game's own
// hurt, which VS otherwise leaves at a knock and a star dropped); at none, or off the course, a life is lost -- the
// Yoshi lies on the floor a while, then drops back in at a spot away from the others (the VS respawn, its spawn moved).
// Lives as the menu's Battle lives. With none left a player is out (hidden, parked high above); each time one goes out,
// everyone still in gets a star -- so the results' stars rank by who lasted longest. No stars to find, no clock running
// down: once one player is left the match ends as TIME UP ends it.
extern "C" void GiveVsStars(int idx, int delta);
extern "C" uint8_t gGameMode;
extern "C" int sm64ds_coop_n(void);   // (coop.cpp)
extern "C" uint8_t gNumPlayers;
static int g_bt_hp[4], g_bt_lives[4], g_bt_out_n;
static bool g_bt_out[4], g_bt_ko[4], g_bt_started, g_bt_over;
static uint64_t g_bt_start_at;
static uint64_t g_bt_ko_at[4];
static bool g_bt_entry[4];
extern "C" int sm64ds_battle_on(void);
static uint64_t g_bt_shield_until[4];   // (a Yoshi back in after losing a life: protected till then)
static void bt_cam_behind(int k, const uint8_t *p);
static void bt_final();
static bool g_bt_camsnap[4];             // (a Yoshi put somewhere else: its camera brought behind it at once -- the game's glides
                                         //  at a set speed, ten seconds across the map; it snaps player 1's alone)
static bool g_bt_bubble[4];              // (... floating down in a soap bubble meanwhile -- it pops just before the floor)
static uint64_t g_bt_bubble_at[4];
extern "C" int sm64ds_battle_shield(int k) { return k >= 0 && k < 4 && sm64ds_battle_on() && g_bt_bubble[k] && !g_bt_out[k] ? 1 : 0; }   // (the start: each dropping in at their own spot -- a free respawn)
// A Battle match, from its first picture (sm64ds_battle_on: once its clock has started)
extern "C" int sm64ds_battle_mode(void) { return g_battle && gGameMode == 1 ? 1 : 0; }
// ... whose counters are Battle's own, drawn by the host: the DS's star and coin counts, always 0 here, are left out
// (dMeter_c::RenderStarCount and RenderCoinCount, hostfix), and when they would last have shown is noted for the host --
// so its pieces come and go with them: none on the pause, the exit screen or the results
static uint64_t g_bt_hud_at;
extern "C" int sm64ds_battle_counters(void) {
    if (!sm64ds_battle_mode()) return 0;
    g_bt_hud_at = rt::g_live_frames + 1;   // (0: never)
    return 1;
}
EXPORT("game_battle_view") uint32_t game_battle_view(void) {   // (this machine's player, bits 0-1; bit 31 while the counters would show)
    return g_bt_hud_at && rt::g_live_frames < g_bt_hud_at + 3 ? 0x80000000u | (gLocalPlayerId & 3u) : 0u;
}
extern "C" int sm64ds_battle_on(void) { return g_battle && gGameMode == 1 && g_vs_time >= 0 && g_bt_started ? 1 : 0; }
static int bt_n() { return g_battle_n >= 1 && g_battle_n <= 4 ? std::min<int>(g_battle_n, gNumPlayers) : gNumPlayers; }
static void *bt_player(int k) { extern void *gPlayers[]; return k >= 0 && k < 4 && k < bt_n() ? gPlayers[k] : nullptr; }
static int bt_alive() { int n = 0; for (int k = 0; k < bt_n() && k < 4; ++k) n += !g_bt_out[k]; return n; }
// the spot for a Yoshi coming back: of the course's star spots, the one farthest from the nearest other player still in
static bool bt_spawn_ok(int i) {   // (Hazy Maze Cave: nobody dropped into the gas)
    extern int8_t gCurrentSublevel;
    return gCurrentSublevel != 13 || g_vs_pool[i].y > -(500 << 12);
}
static bool bt_spot(int k, int32_t *out) {
    extern int8_t gCurrentSublevel;
    if (g_vs_pool_n <= 0 || gCurrentSublevel == 29) return false;   // (the slide: back in at the top)
    int best = -1; double bd = -1;
    for (int i = 0; i < g_vs_pool_n; ++i) {
        if (!bt_spawn_ok(i)) continue;
        double near = 1e30;
        for (int j = 0; j < bt_n() && j < 4; ++j) {
            if (j == k || g_bt_out[j] || !bt_player(j)) continue;
            const int32_t *pj = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(bt_player(j)) + 0x5c);
            const double dx = double(g_vs_pool[i].x - pj[0]) / 4096, dz = double(g_vs_pool[i].z - pj[2]) / 4096;
            near = std::min(near, dx * dx + dz * dz);
        }
        if (near > bd) { bd = near; best = i; }
    }
    if (best < 0) return false;
    out[0] = g_vs_pool[best].x; out[1] = g_vs_pool[best].y; out[2] = g_vs_pool[best].z;
    return true;
}
static void bt_trace(const char *what, int k) {
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: %s player %d (power %d, lives %d%s)\n", (unsigned long long)g_frames, what, k + 1, k >= 0 ? g_bt_hp[k] : 0,
                     k >= 0 ? g_bt_lives[k] : 0, k >= 0 && g_bt_out[k] ? ", out" : "");
}
// daPly_c::func_ov002_020d91e0 (hostfix): a hit's damage (segments << 8). 1: down for good this time (the game plays its
// own fall); 0: hurt, still standing
static uint64_t g_bt_hit_at[4];
static bool g_bt_eaten[4];
// a hit's segments off player k (why: for the trace) -- one hit counted once: nothing more for a second after it
static void bt_drop_weapons(int k);   // (below, with the weapons)
static bool bt_damage(int k, int seg, const char *why) {
    if (k < 0 || k > 3 || g_bt_out[k] || g_bt_ko[k]) return false;
    if (g_bt_shield_until[k] > g_frames) return false;   // (just back in: protected)
    if (g_bt_hit_at[k] && g_frames < g_bt_hit_at[k] + 60) return false;
    g_bt_hit_at[k] = g_frames;
    g_bt_hp[k] -= seg;
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: player %d hit for %d (%s), power %d\n", (unsigned long long)g_frames, k + 1, seg, why, std::max(0, g_bt_hp[k]));
    if (g_bt_hp[k] > 0) return false;
    g_bt_hp[k] = 0;
    g_bt_ko[k] = true;
    g_bt_ko_at[k] = g_frames;
    bt_trace("knocked out", k);
    bt_drop_weapons(k);   // (what they carried, left where they fell -- anyone's)
    return true;
}
// the victim's states VS gives a hit (hostfixes on their Init): what each costs: the basic moves
// one segment, a ground pound two (its dizzy stars), thrown things more (they come through Hurt with their own damage)
static uint64_t g_bt_punch_at[4];    // (each player's punch or kick last begun: counters)
static uint64_t g_bt_tongue_at[4];   // (each player's tongue last shot out: two at once block each other)
extern "C" void sm64ds_battle_state_trace(void *pl, const char *name) {
    rumble_state(pl, name);
    if (const int k = static_cast<const uint8_t *>(pl)[0x6d8]; k >= 0 && k < 4 && std::strcmp(name, "YoshiPower") == 0) g_bt_tongue_at[k] = g_frames;
    if (const int k = static_cast<const uint8_t *>(pl)[0x6d8]; k >= 0 && k < 4 && std::strncmp(name, "PunchKick", 9) == 0) g_bt_punch_at[k] = g_frames;
    static const bool st = std::getenv("SM64DS_STATE_TRACE") != nullptr;   // (test runs: anywhere -- co-op too)
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; !st && (!tr || !g_battle || gGameMode != 1)) return;
    std::fprintf(stderr, "battle %llu: player %d state %s (character %u)\n", (unsigned long long)g_frames, static_cast<const uint8_t *>(pl)[0x6d8] + 1, name,
                 static_cast<unsigned>(static_cast<const uint8_t *>(pl)[8]));
}
// daPly_c::func_ov002_020d6998 (hostfix): a tongue reaching another player whose own tongue went out at the same moment
// (a similar move at the same time blocks it) -- both recoil, as off a wall; the DS's own clash does this for
// punches and kicks (mAttackClashed)
extern "C" int sm64ds_battle_tongue_clash(void *self, void *other) {
    if (!sm64ds_battle_on() || !other || *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(other) + 0xc) != 191) return 0;
    const int a = static_cast<const uint8_t *>(self)[0x6d8], b = static_cast<const uint8_t *>(other)[0x6d8];
    if (a < 0 || a > 3 || b < 0 || b > 3 || !g_bt_tongue_at[a] || !g_bt_tongue_at[b]) return 0;
    const uint64_t ta = g_bt_tongue_at[a], tb = g_bt_tongue_at[b];
    if (g_frames > ta + 20 || g_frames > tb + 20 || (ta > tb ? ta - tb : tb - ta) > 8) return 0;
    bt_trace("tongues clashed, player", a);
    return 1;
}
extern "C" void sm64ds_battle_state_hit(void *pl, int kind) {
    static const char *kName[4] = {"DizzyStars", "Squish", "InYoshiMouth", "Thrown"};
    if (kind >= 0 && kind < 4) sm64ds_battle_state_trace(pl, kName[kind]);
    if (!sm64ds_battle_on()) return;
    const int k = static_cast<const uint8_t *>(pl)[0x6d8];
    if (k < 0 || k > 3) return;
    switch (kind) {
    case 0: bt_damage(k, 2, "ground pound"); break;                                 // St_DizzyStars
    case 1: bt_damage(k, 1, "stomped"); break;                                      // St_Squish
    case 2: if (bt_damage(k, 1, "tongue") || true) g_bt_eaten[k] = true; break;     // St_InYoshiMouth (spat out next: not again)
    case 3: if (g_bt_eaten[k]) g_bt_eaten[k] = false; else bt_damage(k, 1, "thrown"); break;   // St_Thrown
    default: break;
    }
}
// Green shells (they "end up hurting the player that gets them more than being used as a projectile"): riding,
// what the rider runs into -- a Bob-omb's blast, a shell -- only knocks them off it, no power lost (other players' moves
// and a red shell still count); and the attack button launches the shell ahead (the St_Shell_Main hostfix), never
// hurting whoever launched it
extern "C" int _ZN7daPly_c9IsOnShellEv(void *self);   // daPly_c::IsOnShell
static const void *g_bt_shell[8], *g_bt_shell_by[8];
static const void *g_bt_bounce[8];   // (sliding shells' wall bounces so far, sm64ds_battle_shell_bounce)
static int g_bt_bounces[8], g_bt_bounce_next;
static uint64_t g_bt_bounce_at[8];   // (a count older than ten seconds is another shell in the same place)
static uint64_t g_bt_ride_at[4];   // (each player last seen riding, battle_step: the hurt ends the ride before it's counted)
static int g_bt_shell_next;
extern "C" void sm64ds_battle_shell_launch(void *shell, void *player) {
    for (int i = 0; i < 8; ++i) if (g_bt_shell[i] == shell) g_bt_shell[i] = nullptr;
    for (int i = 0; i < 8; ++i) if (g_bt_bounce[i] == shell) g_bt_bounces[i] = 0;
    g_bt_shell[g_bt_shell_next] = shell; g_bt_shell_by[g_bt_shell_next] = player;
    g_bt_shell_next = (g_bt_shell_next + 1) % 8;
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: player %d launched their shell\n", (unsigned long long)g_frames, static_cast<const uint8_t *>(player)[0x6d8] + 1);
}
// ... and a sliding green shell bounces off walls -- the heading mirrored in the wall (its normal, as the enemy
// collision keeps it), a step out from it; three bounces, the fourth wall breaks it as the game's would
extern "C" int sm64ds_battle_shell_bounce(void *shell, int nx, int nz) {
    if (!sm64ds_battle_on()) return 0;
    int i = 0;
    while (i < 8 && g_bt_bounce[i] != shell) ++i;
    if (i == 8) { i = g_bt_bounce_next; g_bt_bounce_next = (g_bt_bounce_next + 1) % 8; g_bt_bounce[i] = shell; g_bt_bounces[i] = 0; }
    if (g_frames > g_bt_bounce_at[i] + 600) g_bt_bounces[i] = 0;
    g_bt_bounce_at[i] = g_frames;
    if (g_bt_bounces[i] >= 3) return 0;
    const double n = std::sqrt(double(nx) * nx + double(nz) * nz);
    if (n < 64) return 0;   // (a floor or ceiling, not a wall)
    const double ux = nx / n, uz = nz / n;
    uint8_t *s = static_cast<uint8_t *>(shell);
    int16_t *heading = reinterpret_cast<int16_t *>(s + 0x94);   // (mPrevAngleY: 0 is +z, 0x4000 +x -- the slide's way)
    const double h = *heading * (3.14159265358979 / 32768.0);
    double dx = std::sin(h), dz = std::cos(h);
    const double dot = dx * ux + dz * uz;
    if (dot < 0) { dx -= 2 * dot * ux; dz -= 2 * dot * uz; }   // (heading into the wall: mirrored)
    *heading = static_cast<int16_t>(std::lround(std::atan2(dx, dz) * (32768.0 / 3.14159265358979)));
    int32_t *pos = reinterpret_cast<int32_t *>(s + 0x5c);
    pos[0] += static_cast<int32_t>(ux * (24 << 12)); pos[2] += static_cast<int32_t>(uz * (24 << 12));
    ++g_bt_bounces[i];
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: a shell bounced off a wall (%d)\n", (unsigned long long)g_frames, g_bt_bounces[i]);
    return 1;
}
extern "C" int sm64ds_battle_shell_own(void *shell, void *player) {   // (the shell's touch on a player: 1 their own -- no hurt)
    if (!sm64ds_battle_on()) return 0;
    for (int i = 0; i < 8; ++i) if (g_bt_shell[i] == shell) return g_bt_shell_by[i] == player ? 1 : 0;
    return 0;
}
// ---- Battle's weapons (two levels of repeatable weapons) ---------------------------------------------------
// From a block: a Bob-omb Cannon (kind 1) or the rarer Bullet Bill Launcher (kind 2), five shots each, standing over it
// as a hovering, turning Bob-omb or Bullet Bill -- the game's own actor held still (sm64ds_battle_token_step, from its
// Behavior); touched, it is that player's. X fires (the Behavior hostfix, before the eggs): a Bob-omb lobbed ahead, going
// off where it lands, or a Bullet Bill turning toward the nearest other player; neither hurts the one who fired it. Kept
// small and flat (many may be about): fixed tables, a pointer compare per lookup, nothing walks the actors.
static int g_bt_wpn[4][4];   // (each player's shots: [1] the Bob-omb Cannon's, [2] the Bullet Bill Launcher's, [3] blue shells -- all carried at once)
static bool g_bt_held[4][3];   // (... and the cannon [1] and launcher [2] carried, empty or not: shot dry, kept for an ammo card to fill
                              //  -- someone picked up a cannon, used the shots, and an ammo card wouldn't go to
                              //  them; a life lost drops them)
static int g_bt_sel[4], g_bt_eggn[4];   // (the selected item -- 0 basic moves, 1 eggs, 2 the cannon, 3 the launcher, 4 a blue shell -- and eggs following)
static uint64_t g_bt_sel_at[4];          // (when it last changed: the host's pop-up)
static uint64_t g_bt_dropped_at[4];      // (when a knock-out last left their weapons: the host's tip)
static bool g_bt_yoshi[4];
static uint64_t g_bt_wpn_at[4], g_bt_fire_at[4], g_bt_blast_safe[4];
struct BtShot { const void *a; int8_t owner; uint8_t kind; uint64_t at, last; };
static BtShot g_bt_shots[12];
static void *g_bt_keep[4];   // (the keepers -- bt_keepers_step, below)
static bool g_bt_kept;
struct BtToken { void *a; uint8_t kind; int32_t y0; uint64_t at; uint8_t ammo; };
static BtToken g_bt_tokens[4];
static int g_bt_ntok;
static bool g_bt_bill;   // (a Bullet Bill's hit under way: three segments)
static bool g_bt_blue;   // (a blue shell's: all the power left, as the red shell's)
static BtShot *bt_shot(const void *a) {
    for (BtShot &s : g_bt_shots) if (s.a == a) return &s;
    return nullptr;
}
extern "C" void sm64ds_battle_bill(int on) { g_bt_bill = on != 0; }
extern "C" void sm64ds_battle_shot_gone(const void *a) {   // (an actor's cleanup: out of the tables)
    for (BtShot &s : g_bt_shots) if (s.a == a) s = BtShot{};
    for (BtToken &k : g_bt_tokens) if (k.a == a) { k = BtToken{}; --g_bt_ntok; }
    for (void *&k : g_bt_keep) if (k == a) k = nullptr;
}
extern "C" int sm64ds_battle_shot_mine(const void *a, const void *pl) {   // (its own launcher's player: not hit)
    const BtShot *s = bt_shot(a);
    return s && pl && s->owner == static_cast<const uint8_t *>(pl)[0x6d8] ? 1 : 0;
}
// a block's prize: the weapon standing over it (0: none made -- the caller gives a Bob-omb instead)
static void *bt_weapon_token(int kind, const void *pos, int area, int ammo);
extern "C" void *sm64ds_battle_weapon_token(int kind, const void *pos, int area) { return bt_weapon_token(kind, pos, area, 5); }
static void *bt_weapon_token(int kind, const void *pos, int area, int ammo) {
    if (!sm64ds_battle_on() || g_bt_ntok >= 4) return nullptr;
    const int32_t *v = static_cast<const int32_t *>(pos);
    const sm64ds_Vector3 at{v[0], v[1] + (40 << 12), v[2]};
    void *a = dActor_c::Spawn(kind == 1 ? 206 : kind == 2 ? 222 : 285, kind == 1 ? 4u : kind == 2 ? 0u : 1u, reinterpret_cast<const Vector3 &>(at), nullptr, static_cast<int8_t>(area), -1);
    if (!a) return nullptr;
    if (kind == 3) ammo = 1;   // (a blue shell: one)
    for (BtToken &k : g_bt_tokens) if (!k.a) { k = BtToken{a, static_cast<uint8_t>(kind), at.y, g_frames, static_cast<uint8_t>(std::clamp(ammo, 1, 15))}; ++g_bt_ntok; break; }
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: a block gives the %s\n", (unsigned long long)g_frames, kind == 1 ? "Bob-omb Cannon" : kind == 2 ? "Bullet Bill Launcher" : "blue shell");
    return a;
}
// the actor's Behavior, first: 0 not a token; 1 a token (held still: the caller updates its model and returns); 2 taken
// (the caller lets it go)
// Keepers (the black blobs seen: Bob-ombs, shells, now Bullet Bills): the game uploads a model's textures and
// palettes once per file address (AddToCommonModelDataArr); with the last of a kind gone its file is freed, and the next
// one loads it again at the same address -- found in that list, never uploaded: drawn with whatever lies in the palette
// slot, black. One hidden of each kind -- frozen far below the course -- keeps every file in use for the whole match
static const int32_t kKeepY = -(60000 << 12);
static int bt_is_keeper(const void *a) { for (void *k : g_bt_keep) if (k && k == a) return 1; return 0; }
static void bt_keepers_step() {
    if (g_bt_kept || !bt_player(0)) return;
    g_bt_kept = true;
    struct K { unsigned id, param; };
    static const K kinds[4] = {{206, 4}, {285, 0}, {285, 1}, {222, 0}};
    for (int i = 0; i < 4; ++i) {
        const sm64ds_Vector3 v{i * (400 << 12), kKeepY, 0};
        g_bt_keep[i] = dActor_c::Spawn(kinds[i].id, kinds[i].param, reinterpret_cast<const Vector3 &>(v), nullptr, 0, -1);
    }
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: keepers %p %p %p %p\n", (unsigned long long)g_frames, g_bt_keep[0], g_bt_keep[1], g_bt_keep[2], g_bt_keep[3]);
}
// The blue shell (it seeks out whoever is in first place): the leader -- most lives, then most power -- other than
// the one who fired it; the shell rises, flies over everything toward them, dives, and hits for four segments with a blast
extern "C" int _ZN7daPly_c4HurtERK7Vector3jihhh(void *self, const void *pos, unsigned damage, int knock, unsigned a, unsigned b, unsigned c);
extern "C" void _ZN7daBmb_c19func_ov102_0214b384Ej(void *bmb, unsigned fuse);
static int bt_leader(int not_k) {
    int best = -1;
    for (int k = 0; k < bt_n() && k < 4; ++k) {
        if (k == not_k || g_bt_out[k] || !bt_player(k)) continue;
        if (best < 0 || g_bt_lives[k] > g_bt_lives[best] || (g_bt_lives[k] == g_bt_lives[best] && g_bt_hp[k] > g_bt_hp[best])) best = k;
    }
    return best;
}
static int bt_blue_step(void *a, BtShot &s) {
    uint8_t *p = static_cast<uint8_t *>(a);
    int32_t *pos = reinterpret_cast<int32_t *>(p + 0x5c);
    for (int i = 0x98; i <= 0xa8; i += 4) *reinterpret_cast<int32_t *>(p + i) = 0;   // (the game's own motion off: ours)
    const int dt = static_cast<int>(std::clamp<uint64_t>(g_frames - s.last, 1, 4));
    s.last = g_frames;
    *reinterpret_cast<int16_t *>(p + 0x8e) += static_cast<int16_t>(0x900 * dt);   // (spinning)
    const int k = bt_leader(s.owner);
    if (k < 0 || g_frames > s.at + 600) { if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr) std::fprintf(stderr, "battle %llu: the blue shell gives up\n", (unsigned long long)g_frames); return 2; }
    uint8_t *pl = static_cast<uint8_t *>(bt_player(k));
    const int32_t *tp = reinterpret_cast<const int32_t *>(pl + 0x5c);
    const double dx = double(tp[0] - pos[0]) / 4096, dz = double(tp[2] - pos[2]) / 4096, d = std::sqrt(dx * dx + dz * dz);
    const double step = 32.0 * dt;   // (game units a 60th: about 1900 a second)
    if (d > 70) {   // (cruising, 500 over them)
        const double m = std::min(step, d);
        pos[0] += static_cast<int32_t>(dx / d * m * 4096); pos[2] += static_cast<int32_t>(dz / d * m * 4096);
        const double cy = double(tp[1]) / 4096 + 500, y = double(pos[1]) / 4096;
        pos[1] += static_cast<int32_t>(std::clamp(cy - y, -30.0 * dt, 30.0 * dt) * 4096);
        return 1;
    }
    pos[0] = tp[0]; pos[2] = tp[2];   // (over them: down)
    pos[1] -= static_cast<int32_t>(45.0 * dt * 4096);
    if (pos[1] > tp[1] + (90 << 12)) return 1;
    g_bt_blue = true;   // (the hit: four segments)
    _ZN7daPly_c4HurtERK7Vector3jihhh(pl, pos, 1, 0xc000, 1, 0, 1);
    g_bt_blue = false;
    {   // (and a blast there -- its firer spared, as the cannon's)
        const sm64ds_Vector3 v{tp[0], tp[1] + (20 << 12), tp[2]};
        if (void *b = dActor_c::Spawn(206, 4u, reinterpret_cast<const Vector3 &>(v), nullptr, static_cast<int8_t>(pl[0xcc]), -1)) {
            for (BtShot &q : g_bt_shots) if (!q.a) { q = BtShot{b, s.owner, 1, g_frames, g_frames}; break; }
            _ZN7daBmb_c19func_ov102_0214b384Ej(b, 4);
        }
    }
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: player %d's blue shell lands on player %d\n", (unsigned long long)g_frames, s.owner + 1, k + 1);
    return 2;
}
extern "C" int sm64ds_battle_token_step(void *a) {
    if (bt_is_keeper(a)) {   // (a keeper: where it was put, still)
        uint8_t *p = static_cast<uint8_t *>(a);
        int32_t *pos = reinterpret_cast<int32_t *>(p + 0x5c);
        pos[1] = kKeepY;
        for (int i = 0x98; i <= 0xa8; i += 4) *reinterpret_cast<int32_t *>(p + i) = 0;   // (no speed)
        return 1;
    }
    if (BtShot *s = bt_shot(a); s && s->kind == 3) return bt_blue_step(a, *s);   // (a blue shell in flight: ours to steer)
    if (!g_bt_ntok) return 0;
    BtToken *tk = nullptr;
    for (BtToken &k : g_bt_tokens) if (k.a == a) tk = &k;
    if (!tk) return 0;
    uint8_t *p = static_cast<uint8_t *>(a);
    int32_t *pos = reinterpret_cast<int32_t *>(p + 0x5c);
    const double t = double(g_frames - tk->at) / 60.0;
    pos[1] = tk->y0 + static_cast<int32_t>(std::sin(t * 3.0) * (12 << 12));
    *reinterpret_cast<int16_t *>(p + 0x8e) += 0x300;
    for (int k = 0; k < bt_n() && k < 4; ++k) {
        const uint8_t *pl = static_cast<const uint8_t *>(bt_player(k));
        if (!pl || g_bt_out[k] || g_bt_ko[k] || g_bt_wpn[k][tk->kind] >= (tk->kind == 3 ? 1 : 15)) continue;
        const int32_t *pp = reinterpret_cast<const int32_t *>(pl + 0x5c);
        const double dx = double(pp[0] - pos[0]) / 4096, dz = double(pp[2] - pos[2]) / 4096, dy = double(pp[1] - pos[1]) / 4096;
        if (dx * dx + dz * dz > 120.0 * 120.0 || dy < -220 || dy > 120) continue;
        g_bt_wpn[k][tk->kind] = std::min(15, g_bt_wpn[k][tk->kind] + (tk->ammo ? tk->ammo : 5)); g_bt_wpn_at[k] = g_frames;
        if (tk->kind < 3) g_bt_held[k][tk->kind] = true;
        if (g_bt_sel[k] < 2) { g_bt_sel[k] = tk->kind + 1; g_bt_sel_at[k] = g_frames; }   // (holding nothing: the new one at once)
        if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
            std::fprintf(stderr, "battle %llu: player %d picks up the %s\n", (unsigned long long)g_frames, k + 1, tk->kind == 1 ? "Bob-omb Cannon" : tk->kind == 2 ? "Bullet Bill Launcher" : "blue shell");
        *tk = BtToken{}; --g_bt_ntok;
        return 2;
    }
    return 1;
}
extern "C" void sm64ds_bmb_launch(void *b, int yaw, int hs, int vs);   // (d_a_bmb.cpp hostfix: thrown, that way)
extern "C" void sm64ds_klr_launch(void *k, int yaw);                   // (d_a_klr.cpp hostfix: flying at once, that way)
// X: 1 when the weapon took it (fired, or between shots), 0 none -- the eggs then
// Aiming by the stick (eggs and Bob-ombs went all over the place, "as if digital"): a throw or a shot went
// where Yoshi faced, and he turns toward the stick over several frames -- so it left along the way he was turning from.
// In Battle, with the stick pushed, he faces the stick's way at once as he throws or fires (daPly_c::mDesiredAngleY: the
// stick's angle and the camera's, set each frame) -- the egg, the Bob-omb, the Bill leave where it points
extern "C" uint8_t data_0209f498[];   // (ControllerInput[4], 0x18 each)
static int bt_aim_target(int thrower, const int32_t *from, int16_t yaw);   // (below, with the eggs' targets)
extern "C" void sm64ds_battle_aim(void *pl) {
    if (!sm64ds_battle_on() || !pl) return;
    uint8_t *p = static_cast<uint8_t *>(pl);
    const int k = p[0x6d8] & 3;   // (mPlayerNo: its controller record, as the Battle input hook reads it)
    const int16_t mag = *reinterpret_cast<const int16_t *>(data_0209f498 + k * 0x18 + 8);   // (ControllerInput::mag)
    if (mag < 0x600) return;   // (the stick near the middle: as he faces)
    const int16_t want = *reinterpret_cast<const int16_t *>(p + 0x6d2);   // (mDesiredAngleY)
    *reinterpret_cast<int16_t *>(p + 0x8e) = want;   // (mAngleY)
    *reinterpret_cast<int16_t *>(p + 0x94) = want;   // (mPrevAngleY: his heading)
}
extern "C" int sm64ds_battle_weapon_fire(void *pl) {
    sm64ds_battle_aim(pl);
    uint8_t *p = static_cast<uint8_t *>(pl);
    const int k = p[0x6d8];
    if (!sm64ds_battle_on() || k < 0 || k > 3 || g_bt_sel[k] < 2 || g_bt_out[k] || g_bt_ko[k]) return 0;
    // (between shots -- the cannon quicker, a third of a second; the launcher, whose Bills home in and take three
    //  segments, a second)
    if (g_bt_fire_at[k] && g_frames < g_bt_fire_at[k] + (g_bt_sel[k] == 3 ? 60u : 20u)) return 1;
    BtShot *slot = nullptr;
    for (BtShot &s : g_bt_shots) {
        if (s.a && g_frames > s.at + 900) s = BtShot{};   // (long gone: its cleanup missed)
        if (!s.a && !slot) slot = &s;
    }
    if (!slot) return 1;   // (as many in flight as allowed: not this time)
    const int32_t *pp = reinterpret_cast<const int32_t *>(p + 0x5c);
    int16_t yaw = *reinterpret_cast<const int16_t *>(p + 0x8e);
    if (const int at = bt_aim_target(k, pp, yaw); at >= 0) {   // (the player aimed at: straight at them -- bt_aim_target, as an egg's)
        const int32_t *tp = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(bt_player(at)) + 0x5c);
        yaw = static_cast<int16_t>(std::lround(std::atan2(double(tp[0] - pp[0]), double(tp[2] - pp[2])) * (32768.0 / 3.14159265358979)));
        *reinterpret_cast<int16_t *>(p + 0x8e) = yaw;   // (facing them)
    }
    const double a = yaw * (3.14159265358979 / 32768.0);
    const int kind = g_bt_sel[k] - 1;
    if (g_bt_wpn[k][kind] <= 0) return 0;
    const double fwd = kind == 1 ? 70 : kind == 2 ? 150 : 0, up = kind == 1 ? 110 : kind == 3 ? 200 : std::getenv("SM64DS_BILL_FULL") ? 120 : 55;   // (a 60% Bill: its middle at a Yoshi's chest)
    const sm64ds_Vector3 v{pp[0] + static_cast<int32_t>(std::sin(a) * fwd * 4096), pp[1] + static_cast<int32_t>(up * 4096), pp[2] + static_cast<int32_t>(std::cos(a) * fwd * 4096)};
    const int16_t rot[3] = {0, yaw, 0};
    if (kind == 3 && bt_leader(k) < 0) return 1;   // (a blue shell with nobody to seek: kept)
    void *s = dActor_c::Spawn(kind == 1 ? 206 : kind == 2 ? 222 : 285, kind == 1 ? 4u : kind == 2 ? 0u : 1u, reinterpret_cast<const Vector3 &>(v), reinterpret_cast<const Vector3_16 *>(rot), static_cast<int8_t>(p[0xcc]), -1);
    if (!s) return 1;
    *slot = BtShot{s, static_cast<int8_t>(k), static_cast<uint8_t>(kind), g_frames, g_frames};   // (ours before it is launched: its size goes by it)
    // (the lob was too hard to land on anyone -- it rose ~530 over the firer and sailed over heads: now a flat,
    //  quicker shot, no higher than a Yoshi's head, landing ~1500 out on the level; and it goes off on whoever it touches)
    if (kind == 1) sm64ds_bmb_launch(s, yaw, 0x40000, 0x10000);
    else if (kind == 2) sm64ds_klr_launch(s, yaw);
    g_bt_fire_at[k] = g_frames;
    if (--g_bt_wpn[k][kind] <= 0) { g_bt_wpn[k][kind] = 0; g_bt_sel[k] = 0; g_bt_sel_at[k] = g_frames; }   // (out: back to the basic moves)
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: player %d fires a %s (%d left)\n", (unsigned long long)g_frames, k + 1, kind == 1 ? "Bob-omb" : kind == 2 ? "Bullet Bill" : "blue shell", g_bt_wpn[k][kind]);
    return 1;
}
// a launched Bullet Bill's way: toward the nearest other player still in (0x7fffffff: not one of ours -- the game's own)
extern "C" int sm64ds_battle_bill_turn(const void *bill, int cur) {
    const BtShot *s = bt_shot(bill);
    if (!s) return 0x7fffffff;
    const int32_t *bp = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(bill) + 0x5c);
    double best = 1e30; int16_t want = static_cast<int16_t>(cur);
    for (int k = 0; k < bt_n() && k < 4; ++k) {
        const uint8_t *pl = static_cast<const uint8_t *>(bt_player(k));
        if (!pl || k == s->owner || g_bt_out[k]) continue;
        const int32_t *pp = reinterpret_cast<const int32_t *>(pl + 0x5c);
        const double dx = double(pp[0] - bp[0]) / 4096, dz = double(pp[2] - bp[2]) / 4096, d2 = dx * dx + dz * dz;
        if (d2 < best) { best = d2; want = static_cast<int16_t>(std::lround(std::atan2(dx, dz) * (32768.0 / 3.14159265358979))); }
    }
    if (best > 4000.0 * 4000.0) return cur;   // (none near enough: straight on -- near, it keeps turning in, a 60% Bill narrower)
    const int d = static_cast<int16_t>(want - static_cast<int16_t>(cur));
    return static_cast<int16_t>(cur + std::clamp(d, -0x200, 0x200));
}
// A cannon's Bob-omb touching another player goes off there, and hurts them as its blast would: the game's own only shoves
// them aside and flies on, and its blast hurts only whoever its body touches as it bursts -- reaching them a moment late, it
// hurt nobody (too hard to hit anyone). The firer spared the blast
extern "C" int _ZN7daPly_c4HurtERK7Vector3jihhh(void *self, const void *pos, unsigned damage, int knock, unsigned a, unsigned b, unsigned c);
static void bt_bomb_contact() {
    for (BtShot &sh : g_bt_shots) {
        if (!sh.a || sh.kind != 1 || g_frames < sh.at + 4) continue;
        uint8_t *b = static_cast<uint8_t *>(const_cast<void *>(sh.a));
        if (b[0x3f6]) continue;   // (daBmb_c::mDetonate: going off already)
        const int32_t *bp = reinterpret_cast<const int32_t *>(b + 0x5c);
        for (int k = 0; k < bt_n() && k < 4; ++k) {
            const uint8_t *pl = static_cast<const uint8_t *>(bt_player(k));
            if (!pl || k == sh.owner || g_bt_out[k] || g_bt_ko[k]) continue;
            const int32_t *pp = reinterpret_cast<const int32_t *>(pl + 0x5c);
            const double dx = double(bp[0] - pp[0]) / 4096, dz = double(bp[2] - pp[2]) / 4096, dy = double(bp[1] - pp[1]) / 4096;
            if (dx * dx + dz * dz > 130.0 * 130.0 || dy < -60 || dy > 210) continue;
            if (sh.owner >= 0 && sh.owner < 4) g_bt_blast_safe[sh.owner] = g_frames + 40;
            _ZN7daPly_c4HurtERK7Vector3jihhh(const_cast<uint8_t *>(pl), bp, static_cast<unsigned>(*reinterpret_cast<const int32_t *>(b + 0x3e0)), 0xc000, 1, 0, 1);   // (daBmb_c::mHurtDamage, as its blast)
            b[0x3f6] = 1;
            if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
                std::fprintf(stderr, "battle %llu: player %d's Bob-omb goes off on player %d\n", (unsigned long long)g_frames, sh.owner + 1, k + 1);
            break;
        }
    }
}
// one of ours lit for its last ticks: whoever fired it is spared its blast
extern "C" void sm64ds_battle_bomb_fuse(const void *b) {
    if (const BtShot *s = bt_shot(b); s && s->owner >= 0 && s->owner < 4) g_bt_blast_safe[s->owner] = g_frames + 40;
}
// ... each one in its firer's Yoshi colour (one texture, tinted per colour): while a shot draws, its materials'
// palettes point at recoloured copies -- the dark and grey entries moved onto that colour's eight-shade ramp (the map
// markers', kVsIconRamp) by their brightness; white and the coloured parts (feet, key, eyes) kept. A copy per palette and
// colour, made once (palette memory taken from the top, as the game's own loader takes it) and checked each draw
extern "C" uint32_t data_020a4bcc, data_020a4bd8;   // the texture palettes' free span: its bottom and top (Model4.cpp)
// (dPa_c::Initialise, hostfix: the level's particle palettes placed -- the span they took off the free one, in VS)
extern "C" void sm64ds_ptcl_pal(uint32_t low, uint32_t high) {
    if (static const bool tt = std::getenv("SM64DS_TINT_TRACE") != nullptr; tt)
        std::fprintf(stderr, "ptclpal %llu: free %05x-%05x, the particles leave %05x-%05x\n", (unsigned long long)g_frames, data_020a4bcc, data_020a4bd8, low, high);
    if (gGameMode != 1 || low > high || low < data_020a4bcc || high > data_020a4bd8) return;
    data_020a4bcc = low; data_020a4bd8 = high;
}
struct BtTint { uint32_t src; uint8_t col; uint32_t off, size; uint8_t from[512], pal[512]; };
static BtTint g_bt_tint[24];
static int g_bt_ntint;
static void bt_tint_recolour(const uint8_t *src, uint8_t *dst, uint32_t n, int col, bool reds = false) {   // (reds: the red parts too -- a red shell made blue)
    for (uint32_t e = 0; e < n; ++e) {
        const uint16_t v = static_cast<uint16_t>(src[e * 2] | src[e * 2 + 1] << 8);
        const float r = (v & 31) / 31.0f, g = ((v >> 5) & 31) / 31.0f, b = ((v >> 10) & 31) / 31.0f;
        const float mx = std::max({r, g, b}), mn = std::min({r, g, b}), l = 0.3f * r + 0.59f * g + 0.11f * b;
        uint16_t w = v;
        if ((mx - mn < 0.18f && l < 0.82f) || (reds && r > g + 0.15f && r > b + 0.15f)) {   // (dark or grey: the body; or red)
            const float f = std::clamp(l / 0.82f, 0.0f, 1.0f) * 7.0f;
            const int i0 = std::min(6, static_cast<int>(f));
            const float u = f - i0;
            const uint16_t a = vs_icon_ramp(col, i0), c = vs_icon_ramp(col, i0 + 1);
            auto ch = [&](int sh) { return static_cast<int>(std::lround(((a >> sh) & 31) * (1 - u) + ((c >> sh) & 31) * u)); };
            w = static_cast<uint16_t>(ch(0) | ch(5) << 5 | ch(10) << 10 | (v & 0x8000));
        }
        dst[e * 2] = static_cast<uint8_t>(w); dst[e * 2 + 1] = static_cast<uint8_t>(w >> 8);
    }
}
extern "C" void sm64ds_battle_tint_draw(void *actor, void *data, int on) {
    static int32_t saved[16];
    static int nsaved;
    static uint8_t *saved_rec;
    const int32_t *pd = static_cast<const int32_t *>(data);
    uint8_t *hdr = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(static_cast<uint32_t>(pd[0])));
    uint8_t *rec = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(static_cast<uint32_t>(pd[1])));
    if (!on) {
        if (saved_rec && saved_rec == rec) for (int i = 0; i < nsaved; ++i) std::memcpy(rec + i * 0x30 + 0x20, &saved[i], 4);
        saved_rec = nullptr; nsaved = 0;
        return;
    }
    saved_rec = nullptr; nsaved = 0;
    if (static const bool tt = std::getenv("SM64DS_TINT_TRACE") != nullptr; tt && g_frames % 10 == 0 && hdr && rec) {
        const uint8_t *pals_ = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(*reinterpret_cast<const uint32_t *>(hdr + 0x20)));
        std::fprintf(stderr, "tintall %llu: actor %p shot %d base %08x file pal0 off %08x\n", (unsigned long long)g_frames, actor, bt_shot(actor) ? 1 : 0,
                     *reinterpret_cast<const uint32_t *>(rec + 0x20), pals_ ? *reinterpret_cast<const uint32_t *>(pals_ + 0xc) : 0);
    }
    const BtShot *s = bt_shot(actor);
    bool blue = s && s->kind == 3;
    if (!s) for (const BtToken &k : g_bt_tokens) if (k.a == actor && k.kind == 3) blue = true;   // (a blue shell waiting over its block)
    if ((!s && !blue) || (s && (s->owner < 0 || s->owner > 3)) || !hdr || !rec || std::getenv("SM64DS_NO_SHOT_TINT")) return;
    const int col = blue ? 2 | 8 : vs_col_of(s->owner);   // (8: the reds too)
    const uint32_t nm = std::min<uint32_t>(*reinterpret_cast<const uint32_t *>(hdr + 0x24), 16);
    const uint32_t npal = *reinterpret_cast<const uint32_t *>(hdr + 0x1c), ntex = *reinterpret_cast<const uint32_t *>(hdr + 0x14);
    const uint8_t *mats = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(*reinterpret_cast<const uint32_t *>(hdr + 0x28)));
    const uint8_t *pals = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(*reinterpret_cast<const uint32_t *>(hdr + 0x20)));
    const uint8_t *texs = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(*reinterpret_cast<const uint32_t *>(hdr + 0x18)));
    if (!nm || !mats || !pals || !texs) return;
    bool made = false;
    for (uint32_t i = 0; i < nm; ++i) std::memcpy(&saved[i], rec + i * 0x30 + 0x20, 4);
    saved_rec = rec; nsaved = static_cast<int>(nm);
    for (uint32_t i = 0; i < nm; ++i) {
        const uint32_t pid = *reinterpret_cast<const uint32_t *>(mats + i * 0x30 + 8), tid = *reinterpret_cast<const uint32_t *>(mats + i * 0x30 + 4);
        if (pid >= npal || tid >= ntex) continue;
        const uint32_t fmt = (*reinterpret_cast<const uint32_t *>(texs + tid * 0x14 + 0x10) >> 26) & 7;
        if (static const bool tt = std::getenv("SM64DS_TINT_TRACE") != nullptr; tt && g_frames % 10 == 0)
            std::fprintf(stderr, "tint %llu: shot %p col %d mat %u/%u tex %u fmt %u pal %u size %u base %d\n", (unsigned long long)g_frames, actor, col, i, nm, tid, fmt, pid,
                         *reinterpret_cast<const uint32_t *>(pals + pid * 0x10 + 8), saved[i]);
        if (fmt == 2 || fmt == 0 || fmt == 7) continue;   // (4-colour palettes count in 8 bytes; none, or direct colour: left alone)
        const uint32_t size = std::min<uint32_t>(*reinterpret_cast<const uint32_t *>(pals + pid * 0x10 + 8), 512);
        if (size < 4) continue;
        const uint32_t src = static_cast<uint32_t>(saved[i]) * 16;
        int32_t slen = 0;
        const uint8_t *sp = ntr::vram_pltt(src, &slen);
        if (!sp || slen < static_cast<int32_t>(size)) continue;
        BtTint *tc = nullptr;
        for (int j = 0; j < g_bt_ntint; ++j) {
            BtTint &c = g_bt_tint[j];
            if (c.src != src || c.col != col || c.size != size) continue;
            int32_t l = 0;
            const uint8_t *q = ntr::vram_pltt(c.off, &l);
            if (q && l >= static_cast<int32_t>(size) && !std::memcmp(q, c.pal, size) && !std::memcmp(sp, c.from, size)) tc = &c;
            else c.size = 0;   // (gone: the level's palettes laid out again, or another model's there now)
            break;
        }
        if (!tc) {
            const uint32_t need = (size + 15) & ~15u;
            if (data_020a4bd8 < data_020a4bcc + need) continue;   // (no room: as it is)
            BtTint *slot = nullptr;
            for (int j = 0; j < g_bt_ntint; ++j) if (!g_bt_tint[j].size || (g_bt_tint[j].src == src && g_bt_tint[j].col == col)) { slot = &g_bt_tint[j]; break; }
            if (!slot && g_bt_ntint < 24) slot = &g_bt_tint[g_bt_ntint++];
            if (!slot) continue;
            data_020a4bd8 -= need;
            int32_t l = 0;
            uint8_t *q = const_cast<uint8_t *>(ntr::vram_pltt(data_020a4bd8, &l));
            if (!q || l < static_cast<int32_t>(size)) { data_020a4bd8 += need; continue; }
            *slot = BtTint{src, static_cast<uint8_t>(col), data_020a4bd8, size, {}, {}};
            std::memcpy(slot->from, sp, size);
            bt_tint_recolour(sp, slot->pal, size / 2, col & 7, (col & 8) != 0);
            std::memcpy(q, slot->pal, size);
            made = true;
            tc = slot;
        }
        const int32_t nb = static_cast<int32_t>(tc->off / 16);
        std::memcpy(rec + i * 0x30 + 0x20, &nb, 4);
    }
    if (made) ntr::gx_invalidate_textures();   // (decoded textures by address and palette: new colours here)
}
// Bullet Bills at 40% (60% first, then "even smaller") -- ours (fired, or waiting over a block) drawn at this scale;
// null for the game's own
extern "C" const void *sm64ds_battle_bill_scale(const void *a) {
    static const int32_t s[3] = {0x666, 0x666, 0x666};   // (40%)
    if (static const bool full = std::getenv("SM64DS_BILL_FULL") != nullptr; full) return nullptr;   // (test runs: the full size)
    if (bt_shot(a)) return s;
    for (const BtToken &k : g_bt_tokens) if (k.a == a) return s;
    return nullptr;
}
// Ammo (pick up ammo, 5 x Bill, 5 x Bob-omb): from a block, a card hovering over it -- drawn by the host
// (game_battle_ammo: a camera-facing card, the weapon's icon and +5); touched by a player holding that weapon, five more
// shots (fifteen at most); anyone else passes through it. Plain records here, no actors.
struct BtAmmo { int32_t x, y, z; uint8_t kind; uint64_t at; };
static BtAmmo g_bt_ammo_drop[6];
extern "C" void sm64ds_battle_ammo_drop(int kind, const void *pos) {
    if (!sm64ds_battle_on() || kind < 1 || kind > 2) return;
    const int32_t *v = static_cast<const int32_t *>(pos);
    BtAmmo *slot = &g_bt_ammo_drop[0];
    for (BtAmmo &a : g_bt_ammo_drop) { if (!a.kind) { slot = &a; break; } if (a.at < slot->at) slot = &a; }   // (full: the oldest goes)
    *slot = BtAmmo{v[0], v[1] + (100 << 12), v[2], static_cast<uint8_t>(kind), g_frames};   // (the card's middle: its foot clear of grass)
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: a block gives %s ammo\n", (unsigned long long)g_frames, kind == 1 ? "Bob-omb" : "Bullet Bill");
}
static void bt_ammo_step() {
    for (BtAmmo &a : g_bt_ammo_drop) {
        if (!a.kind) continue;
        for (int k = 0; k < bt_n() && k < 4; ++k) {
            const uint8_t *pl = static_cast<const uint8_t *>(bt_player(k));
            if (!pl || g_bt_out[k] || g_bt_ko[k] || (g_bt_wpn[k][a.kind] <= 0 && !g_bt_held[k][a.kind])) continue;   // (carrying that weapon, empty or not)
            const int32_t *pp = reinterpret_cast<const int32_t *>(pl + 0x5c);
            const double dx = double(pp[0] - a.x) / 4096, dz = double(pp[2] - a.z) / 4096, dy = double(pp[1] - a.y) / 4096;
            if (dx * dx + dz * dz > 110.0 * 110.0 || dy < -260 || dy > 90) continue;
            g_bt_wpn[k][a.kind] = std::min(15, g_bt_wpn[k][a.kind] + 5);
            if (g_bt_sel[k] < 2) { g_bt_sel[k] = a.kind + 1; g_bt_sel_at[k] = g_frames; }   // (holding nothing: the filled one at once)
            if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
                std::fprintf(stderr, "battle %llu: player %d picks up %s ammo (%d shots)\n", (unsigned long long)g_frames, k + 1, a.kind == 1 ? "Bob-omb" : "Bullet Bill", g_bt_wpn[k][a.kind]);
            a = BtAmmo{};
            break;
        }
    }
}
EXPORT("game_battle_ammo") uint32_t game_battle_ammo(void) {   // (the host: int32 count, then x, y, z (world units), kind for each)
    static int32_t out[1 + 6 * 4];
    int n = 0;
    if (sm64ds_battle_on())
        for (const BtAmmo &a : g_bt_ammo_drop)
            if (a.kind) { out[1 + n * 4] = a.x >> 12; out[2 + n * 4] = a.y >> 12; out[3 + n * 4] = a.z >> 12; out[4 + n * 4] = a.kind; ++n; }
    out[0] = n;
    return n ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(out)) : 0u;
}
// A knock-out leaves what the player carried where they fell (neither kept nor simply lost -- the one who knocked
// them out, or anyone near, can take it): each weapon a pickup with its shots, five at most; off the course it is gone
static void bt_drop_weapons(int k) {
    const uint8_t *pl = static_cast<const uint8_t *>(bt_player(k));
    if (!pl) return;
    const int32_t *pp = reinterpret_cast<const int32_t *>(pl + 0x5c);
    const double a = *reinterpret_cast<const int16_t *>(pl + 0x8e) * (3.14159265358979 / 32768.0);
    int side = -1;
    g_bt_held[k][1] = g_bt_held[k][2] = false;
    for (int w = 1; w <= 3; ++w) {
        if (g_bt_wpn[k][w] <= 0) continue;
        const int32_t v[3] = {pp[0] + static_cast<int32_t>(std::cos(a) * side * (90 << 12)), pp[1] + (70 << 12), pp[2] - static_cast<int32_t>(std::sin(a) * side * (90 << 12))};
        if (bt_weapon_token(w, v, static_cast<int8_t>(pl[0xcc]), std::min(5, g_bt_wpn[k][w])) && std::getenv("SM64DS_BATTLE_TRACE"))
            std::fprintf(stderr, "battle %llu: player %d drops the %s (%d shots)\n", (unsigned long long)g_frames, k + 1, w == 1 ? "Bob-omb Cannon" : w == 2 ? "Bullet Bill Launcher" : "blue shell", std::min(5, g_bt_wpn[k][w]));
        g_bt_wpn[k][w] = 0;
        g_bt_dropped_at[k] = g_frames;
        side = -side;
    }
    g_bt_sel[k] = 0;
}
// What's needed (no ammo if people have loads, more if they're low): for a weapon, how low the lowest player
// still in who carries it is -- 0 none carries it or all have more than five, else 6 - their shots (1..5); and whether anyone
// carries a weapon at all
static int bt_need(int w, int *who = nullptr) {
    int best = 0;
    for (int k = 0; k < bt_n() && k < 4; ++k) {
        if (g_bt_out[k] || !bt_player(k) || (g_bt_wpn[k][w] <= 0 && !(w < 3 && g_bt_held[k][w])) || g_bt_wpn[k][w] > 5) continue;
        if (6 - g_bt_wpn[k][w] > best) { best = 6 - g_bt_wpn[k][w]; if (who) *who = k; }
    }
    return best;
}
static bool bt_armed() {
    for (int k = 0; k < bt_n() && k < 4; ++k) if (!g_bt_out[k] && (g_bt_wpn[k][1] > 0 || g_bt_wpn[k][2] > 0 || g_bt_wpn[k][3] > 0)) return true;
    return false;
}
// The final rush (drop more as time runs out): the last minute (or the last quarter of a short match) -- sky drops
// twice as often and with weapons and ammo among them; at fifteen seconds a burst, a drop by each player still in
static int64_t g_bt_total = -1;
static uint64_t g_bt_rush_at;
static bool g_bt_burst;
static bool bt_rush();   // (below, with the clock)
// The controls (X changes what you use, A uses it): each Battle frame, from the player's Behavior (the hostfix), with
// the eggs following and the presses. X steps through what this player has -- basic moves, eggs (a Yoshi with some), the
// cannon, the launcher; A then uses it: the basic moves as ever (A left alone, eggs not thrown), an egg (marked as the throw:
// St_YoshiPower_Init), or the weapon (A taken: 1 back, the caller clears it). The DS's own: X does nothing in play
extern "C" void func_02012790(int);
extern "C" void sm64ds_battle_egg_x(int k);
extern "C" int sm64ds_battle_input(void *pl, int eggs, int yoshi, int a_pressed, int x_pressed) {
    const int k = static_cast<const uint8_t *>(pl)[0x6d8];
    if (!sm64ds_battle_on() || k < 0 || k > 3) return 0;
    g_bt_eggn[k] = yoshi ? eggs : 0;
    g_bt_yoshi[k] = yoshi != 0;
    // (A pressed with the stick pushed: facing the stick's way at once -- whatever leaves along his facing goes where
    //  it points: a tongue, an egg, a spat item, a kicked or punched shell, a shot; they all went astray)
    if (*reinterpret_cast<const uint16_t *>(data_0209f498 + k * 0x18 + 6) & 0x1) sm64ds_battle_aim(pl);   // (A: the attack -- the tongue, a punch; B is the jump)
    auto have = [&](int s) { return s == 0 || (s == 1 && g_bt_eggn[k] > 0) || (s >= 2 && s <= 4 && g_bt_wpn[k][s - 1] > 0); };
    if (!have(g_bt_sel[k])) { g_bt_sel[k] = 0; g_bt_sel_at[k] = g_frames; }   // (run out: back to the basic moves)
    if (x_pressed && !g_bt_out[k] && !g_bt_ko[k]) {
        int s = g_bt_sel[k];
        for (int i = 0; i < 5; ++i) { s = (s + 1) % 5; if (have(s)) break; }
        if (s != g_bt_sel[k]) {
            g_bt_sel[k] = s; g_bt_sel_at[k] = g_frames;
            func_02012790(0x12e);   // (the star select's cursor click)
            if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
                std::fprintf(stderr, "battle %llu: player %d selects %s\n", (unsigned long long)g_frames, k + 1, s == 0 ? "basic moves" : s == 1 ? "eggs" : s == 2 ? "the Bob-omb Cannon" : s == 3 ? "the Bullet Bill Launcher" : "the blue shell");
        }
    }
    if (!a_pressed) return 0;
    if (g_bt_sel[k] == 1) { sm64ds_battle_egg_x(k); return 0; }   // (eggs: the game's own throw)
    if (g_bt_sel[k] >= 2) { sm64ds_battle_weapon_fire(pl); return 1; }
    return 0;
}
EXPORT("game_battle_weapon") uint32_t game_battle_weapon(uint32_t k) {   // (the host: player k's weapon, bits 0-3; its shots, 4-7; just picked up, 8)
    // (bits 0-2 the selected item -- 0 basic, 1 eggs, 2 cannon, 3 launcher, 4 blue shell; 4-7 the cannon's shots, 8-11 the launcher's, 12-15
    //  eggs following; 16 just changed (the pop-up); 17 a Yoshi; 31 set whenever Battle is on)
    if (!sm64ds_battle_on() || k > 3) return 0;
    const bool flash = g_bt_sel_at[k] && g_frames < g_bt_sel_at[k] + 54;
    // (19: a blue shell)
    return 0x80000000u | static_cast<uint32_t>(g_bt_sel[k] & 7) | (g_bt_wpn[k][3] > 0 ? 0x80000u : 0u) |
           static_cast<uint32_t>(g_bt_wpn[k][1] & 15) << 4 | static_cast<uint32_t>(g_bt_wpn[k][2] & 15) << 8 |
           static_cast<uint32_t>(std::clamp(g_bt_eggn[k], 0, 15)) << 12 | (flash ? 0x10000u : 0u) | (g_bt_yoshi[k] ? 0x20000u : 0u) |
           (g_bt_dropped_at[k] && g_frames < g_bt_dropped_at[k] + 240 ? 0x40000u : 0u) |   // (18: their weapons just left where they fell)
           (g_bt_held[k][1] ? 0x100000u : 0u) | (g_bt_held[k][2] ? 0x200000u : 0u);   // (20, 21: the cannon, the launcher carried, if empty)
}
static int g_bt_by_player;    // (the hurt under way is another player's own move: a punch, kick, dive, spit -- its segments: 2 landing
                              // on them in a ground pound, a ground pound two)
static bool g_bt_red;         // (... a red shell's: all the power left)
extern "C" void sm64ds_battle_red(int on) { g_bt_red = on != 0; }
extern "C" void sm64ds_battle_by_player(int on) { g_bt_by_player = on; }
extern "C" int sm64ds_battle_hurt(void *pl, int damage) {
    const int k = static_cast<const uint8_t *>(pl)[0x6d8];   // (mPlayerNo)
    if (k < 0 || k > 3 || g_bt_out[k] || g_bt_ko[k]) return 0;
    // (the basic moves one segment, a ground pound two, thrown things more -- what hits as the game's own
    //  hurt that isn't a player's move (a Bob-omb's blast, a shell) keeps the game's damage, two at the least)
    if (g_bt_by_player && g_bt_eaten[k]) { g_bt_eaten[k] = false; return 0; }   // (spat out: counted at the grab)
    // (in gas -- Hazy Maze Cave's maze: daPly_c::mToxicSurfaceY over them, as the game's own drain tests it -- one segment a
    //  tick, the game's own)
    const int32_t toxic = *reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(pl) + 0x650);
    const bool gas = !g_bt_by_player && !g_bt_red && toxic != static_cast<int32_t>(0x80000000) &&
                     reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(pl) + 0x5c)[1] < toxic - 0x64000;
    if (!g_bt_by_player && !g_bt_red && !gas && !g_bt_blue && (_ZN7daPly_c9IsOnShellEv(pl) || (g_bt_ride_at[k] && g_frames <= g_bt_ride_at[k] + 4))) {   // (riding: knocked off the shell, no power lost)
        if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
            std::fprintf(stderr, "battle %llu: player %d knocked off their shell (no power lost)\n", (unsigned long long)g_frames, k + 1);
        return 0;
    }
    if (!g_bt_by_player && !g_bt_red && !gas && !g_bt_bill && !g_bt_blue && g_bt_blast_safe[k] > g_frames) return 0;   // (their own cannon's Bob-omb going off)
    const int seg = g_bt_blue ? std::max(1, g_bt_hp[k]) : g_bt_bill ? 3 :   // (the blue shell: the life)
                     g_bt_red ? std::max(1, g_bt_hp[k]) : g_bt_by_player ? g_bt_by_player : gas ? 1 : std::max(2, damage >> 8);
    if (!bt_damage(k, seg, g_bt_blue ? "blue shell" : g_bt_bill ? "Bullet Bill" : g_bt_red ? "red shell" : g_bt_by_player >= 2 ? "ground pound on them" : g_bt_by_player ? "move" : gas ? "gas" : "item")) return 0;
    if (g_bt_hp[k] > 0) return 0;
    return 1;   // (the game's own fall: St_DeadHit -- lying there till battle_step brings them back)
}
// daPly_c::St_Respawn_Init (hostfix): every way back -- a fall off the course or a knock-out -- costs a life; the spawn
// moved away from the others first; with none left, out. 1: a life lost (the hostfix: back without another's cap)
extern "C" int sm64ds_battle_respawn(void *pl) {
    if (!sm64ds_battle_on()) return 0;
    uint8_t *p = static_cast<uint8_t *>(pl);
    const int k = p[0x6d8];
    if (k < 0 || k > 3 || g_bt_out[k]) return 0;
    g_bt_camsnap[k] = true;
    if (g_bt_entry[k]) {   // (the start's drop: free, at the spot battle_step picked)
        g_bt_entry[k] = false;
        p[0x711] = 1;   // (daPly_c::mLevelEntryDone: on an adventure map the drop cut the entry short, so the 3-2-1 -- which waits
                        //  for everyone's -- never ran, nor the clock after it, nor TIME UP and the results)
        bt_trace("in", k);
        return 0;
    }
    --g_bt_lives[k];
    g_bt_wpn[k][1] = g_bt_wpn[k][2] = 0; g_bt_held[k][1] = g_bt_held[k][2] = false; g_bt_sel[k] = 0;   // (a life lost: the weapons with it)
    g_bt_ko[k] = false;
    g_bt_hp[k] = 8;
    if (g_bt_lives[k] <= 0) {
        g_bt_lives[k] = 0;
        g_bt_out[k] = true;
        ++g_bt_out_n;
        for (int j = 0; j < bt_n() && j < 4; ++j) if (!g_bt_out[j]) GiveVsStars(j, 1);   // (lasted longer: a star each)
        bt_trace("out", k);
        if (bt_alive() <= 1) { g_bt_over = true; bt_final(); }
        return 1;
    }
    int32_t sp[3];
    if (bt_spot(k, sp)) std::memcpy(p + 0x53c, sp, sizeof sp);   // (mSpawnPos: St_Respawn_Init drops them 1000 above it)
    g_bt_shield_until[k] = g_frames + 600;   // (protected through the bubble's float; from its pop, about two and a half seconds more)
    g_bt_bubble[k] = true;
    g_bt_bubble_at[k] = g_frames;
    bt_trace("back", k);
    return 1;
}
extern "C" int sm64ds_battle_banner(void) { return g_battle && gGameMode == 1 ? 1 : 0; }
static int64_t g_bt_left = -1;   // (the time limit: refreshes left, 60 a second; -1 none -- bt_clock_step)
static bool bt_rush() { return g_bt_total > 0 && g_bt_left >= 0 && g_bt_left <= std::min<int64_t>(3600, g_bt_total / 4); }
static bool g_bt_timeup;
static int g_bt_last_shown = -1;
// the host's panels: player k's power (bits 0-3), lives (4-11), out (12), down (13), the countdown up (14), the seconds
// left + 1 (16-27; 0 no limit, or over), the time ran out (28); bit 31 Battle on (0 otherwise)
EXPORT("game_battle") uint32_t game_battle(uint32_t k) {
    if (!sm64ds_battle_on() || k > 3 || static_cast<int>(k) >= bt_n()) return 0;
    extern uint8_t data_0209f2bc;   // (the 3-2-1 countdown under way)
    return 0x80000000u | static_cast<uint32_t>(std::clamp(g_bt_hp[k], 0, 8)) | static_cast<uint32_t>(std::clamp(g_bt_lives[k], 0, 255)) << 4 |
           (g_bt_out[k] ? 0x1000u : 0u) | (g_bt_ko[k] ? 0x2000u : 0u) | (data_0209f2bc && g_frames < g_bt_start_at + 240 ? 0x4000u : 0u) |   // (an adventure map's VS keeps the countdown's flag up: the first seconds only)
           (g_bt_left >= 0 && !g_bt_over ? static_cast<uint32_t>(std::min<int64_t>((g_bt_left + 59) / 60 + 1, 0xFFF)) << 16 : 0u) | (g_bt_timeup ? 0x10000000u : 0u) |
           (g_bt_rush_at && g_frames < g_bt_rush_at + 150 && !g_bt_over ? 0x20000000u : 0u);   // (bit 29: the rush just began -- HURRY UP!)
}
// The results (lives and power, not the stars -- in Battle those are only the places' tally): each player as
// the match ended -- power (bits 0-3), lives (4-11), out (12); bit 31 a Battle's (0: none, or a Star Search's)
static uint32_t g_bt_final_k[4];
static bool g_bt_final_ok;
static void bt_final() {
    for (int k = 0; k < 4; ++k) {
        const bool down = g_bt_ko[k] && !g_bt_out[k];   // (down at the end: that life gone, as the places count it)
        const int lives = g_bt_out[k] ? 0 : std::max(0, g_bt_lives[k] - (down ? 1 : 0)), power = g_bt_out[k] || down ? 0 : std::clamp(g_bt_hp[k], 0, 8);
        g_bt_final_k[k] = 0x80000000u | static_cast<uint32_t>(power) | static_cast<uint32_t>(lives) << 4 | (g_bt_out[k] || lives == 0 ? 0x1000u : 0u);
    }
    g_bt_final_ok = true;
}
EXPORT("game_battle_result") uint32_t game_battle_result(uint32_t k) { return g_bt_final_ok && g_battle && k < 4 ? g_bt_final_k[k] : 0; }
// ---- Battle's items: in the game's own step (spawning loads the actors' files: from between steps it trapped)
// ? blocks (VS's own, their prizes Battle's: sm64ds_battle_prize) spread over the course's star spots, one more than the
// players; and from the sky near a player now and then, while fewer than two each lie about: green shells and Bob-ombs,
// now and then a red shell
static bool g_bt_blocks;
static uint64_t g_bt_drop_at;
extern "C" int sm64ds_ground_y(int x, int y, int z, void *actor, int *out);   // (d_a_shl.cpp hostfix: the floor under a point)
extern "C" int sm64ds_water_y(int x, int y, int z, int *out);   // (d_a_shl.cpp hostfix: the water's surface under a point)
// Shadows on the sea (the ? boxes over the sea had no shadow on it -- nor had anyone): the DS's drop shadows
// fall on the ground (its shadow volumes; the water isn't in the depth the volumes mark, and a box looks for ground only
// 1000 down -- over deep sea none). For each ? block and each player with water under them above any ground, the
// water's surface, for the host to draw a soft shadow on (game_water_shadows: x, y, z in game units, size, shape 1 box)
EXPORT("game_water_shadows") uint32_t game_water_shadows(void) {
    static int32_t out[1 + 16 * 5];
    int n = 0;
    auto add = [&](const int32_t *p, int base, int min_size, int shape, bool land = false) {   // (land: on the ground too -- what has no shadow of its own)
        if (n >= 16) return;
        int wy = 0, gy = 0;
        const bool water = sm64ds_water_y(p[0], p[1] + (20 << 12), p[2], &wy);
        const bool ground = sm64ds_ground_y(p[0], p[1] + (20 << 12), p[2], nullptr, &gy);
        if (water && ground && gy >= wy) { if (!land) return; wy = gy; }   // (ground over the water's level: the DS's own, or ours on it)
        else if (!water) { if (!land || !ground) return; wy = gy; }
        const int h = (p[1] - wy) >> 12;
        if (h < 4) return;   // (in it: swimming, floating)
        out[1 + n * 5] = p[0] >> 12; out[2 + n * 5] = wy >> 12; out[3 + n * 5] = p[2] >> 12;
        out[4 + n * 5] = std::max(min_size, base - h * 0x180 / 0x1000);   // (as the block's own: smaller the higher)
        out[5 + n * 5] = shape;
        ++n;
    };
    for (const dActor_c *b = dActor_c::FindWithActorID(22, nullptr); b; b = dActor_c::FindWithActorID(22, const_cast<dActor_c *>(b)))
        if (*reinterpret_cast<const int32_t *>(reinterpret_cast<const uint8_t *>(b) + 0x3e8) != 2)   // (daObjHatenaBlock_c::mState: STATE_POPPED -- used, not drawn: no shadow)
            add(reinterpret_cast<const int32_t *>(reinterpret_cast<const uint8_t *>(b) + 0x5c), 180, 10, 1);
    extern void *gPlayers[];
    for (int k = 0; k < 4 && k < std::max<int>(1, gNumPlayers); ++k)
        if (const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[k])) add(reinterpret_cast<const int32_t *>(pl + 0x5c), 100, 40, 0);
    if (sm64ds_battle_on()) {   // (VS Battle's pickups -- the Bullet Bill's had none on the sea: a weapon's hovering actor
        //  has the DS's own on the ground; an ammo card, the host's drawing, none anywhere)
        for (const BtToken &t : g_bt_tokens)
            if (t.a) add(reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(t.a) + 0x5c), 110, 40, 0);
        for (const BtAmmo &a : g_bt_ammo_drop)
            if (a.kind) { const int32_t p[3] = {a.x, a.y, a.z}; add(p, 110, 40, 0, true); }
    }
    out[0] = n;
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(out));
}
static int8_t g_bt_spot_ok[24];   // (each star spot: -1 unknown, 0 no ground near under it -- a star over a drop -- 1 ground, its height below)
static int32_t g_bt_spot_floor[24];
static bool bt_spot_ground(int i) {
    if (i < 0 || i >= 24) return false;
    if (g_bt_spot_ok[i] < 0) {
        int fy = 0;
        const bool hit = sm64ds_ground_y(g_vs_pool[i].x, g_vs_pool[i].y, g_vs_pool[i].z, bt_player(0), &fy);
        g_bt_spot_ok[i] = hit && g_vs_pool[i].y - fy < (500 << 12) ? 1 : 0;
        g_bt_spot_floor[i] = fy;
        if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
            std::fprintf(stderr, "battle: spot %d at %d %d %d floor %s %d\n", i, g_vs_pool[i].x >> 12, g_vs_pool[i].y >> 12, g_vs_pool[i].z >> 12,
                         hit ? "at" : "none", fy >> 12);
    }
    return g_bt_spot_ok[i] == 1;
}
extern "C" int sm64ds_battle_prize(void) {
    if (!sm64ds_battle_on()) return 0;
    static const bool only = std::getenv("SM64DS_BATTLE_PRIZE") != nullptr;   // (test runs: always that one)
    if (only) return std::atoi(std::getenv("SM64DS_BATTLE_PRIZE"));
    // (by weight: shell, Bob-omb, the Bob-omb Cannon, the Bullet Bill Launcher (rarer; both twice as likely while nobody carries
    //  a weapon), Bob-omb ammo and Bullet Bill ammo (only as needed, more the lower someone is), Feather, red shell, 1-up)
    const int armed = bt_armed() ? 1 : 2;
    // (10: the blue shell -- rare; likelier in the final rush, and only with three or more players still in, or two)
    // (ammo: a carrier on five shots a block in eight or so, an empty one a block in four)
    const int n1 = bt_need(1), n2 = bt_need(2);
    const int w[11] = {0, 30, 24, 5, 3, 7, 11 * armed, 6 * armed, n1 ? (n1 + 3) * 3 : 0, n2 ? (n2 + 3) * 3 : 0, bt_rush() ? 5 : 2};
    int sum = 0;
    for (int i = 1; i < 11; ++i) sum += w[i];
    int r = static_cast<int>(vs_rand() % static_cast<unsigned>(sum)), p = 1;
    for (int i = 1; i < 11; ++i) { if (r < w[i]) { p = i; break; } r -= w[i]; }
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: a block gives %s\n", (unsigned long long)g_frames, p == 1 ? "a shell" : p == 2 ? "a Bob-omb" : p == 3 ? "a red shell" : p == 4 ? "a 1-up" : p == 6 ? "a Bob-omb Cannon" : p == 7 ? "a Bullet Bill Launcher" : p == 8 ? "Bob-omb ammo" : p == 9 ? "Bullet Bill ammo" : p == 10 ? "a blue shell" : "a Feather");
    return p;
}
// Eggs (five, X to throw): X with eggs behind him is the game's A, marked here; St_YoshiPower_Init throws the first
// egg only when so marked -- A alone is the tongue
static uint64_t g_bt_egg_x_at[4];
extern "C" void sm64ds_battle_egg_x(int k) {
    if (k < 0 || k > 3) return;
    g_bt_egg_x_at[k] = g_frames + 1;
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: player %d throws an egg\n", (unsigned long long)g_frames, k + 1);
}
extern "C" void sm64ds_battle_egg_dbg(int k, int pressed, int held, int q0, int chr, int active) {   // (SM64DS_EGG_TRACE: what the X check sees)
    if (static const bool tr = std::getenv("SM64DS_EGG_TRACE") != nullptr; tr && ((pressed | held) & 0x400))
        std::fprintf(stderr, "egg %llu: player %d pressed %04x held %04x queue %08x chr %d active %d battle %d\n", (unsigned long long)g_frames, k + 1, pressed, held, (unsigned)q0, chr, active, sm64ds_battle_banner());
}
extern "C" int sm64ds_battle_egg_x_now(int k) { return k >= 0 && k < 4 && g_bt_egg_x_at[k] && g_frames + 1 - g_bt_egg_x_at[k] <= 2 ? 1 : 0; }
extern "C" void sm64ds_battle_1up(const void *pl) {
    if (!sm64ds_battle_on() || !pl) return;
    const int k = static_cast<const uint8_t *>(pl)[0x6d8];
    if (k < 0 || k > 3 || g_bt_out[k]) return;
    g_bt_lives[k] = std::min(g_bt_lives[k] + 1, 9);
    bt_trace("a 1-up for", k);
}
// ---- Battle's eggs: a shell or Bob-omb held in a Yoshi's mouth till the hold runs out is swallowed into an
// egg, which remembers it (1 green shell, 2 red shell, 3 Bob-omb); when the egg cracks the item comes back out -- a shell
// sliding on the way the egg flew, a Bob-omb going off at once
static int g_bt_egg_pending[4];
struct BtEgg { const void *egg; int kind; };
static BtEgg g_bt_eggs[32];
static int bt_item_kind(const void *o) {
    if (!o) return 0;
    const uint16_t id = *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(o) + 0xc);
    if (id == 285) return (*reinterpret_cast<const uint32_t *>(static_cast<const uint8_t *>(o) + 8) & 1) ? 2 : 1;   // (param1 bit 0: the red)
    if (id == 206) return 3;
    return 0;
}
// Aim (straight, but "towards the player nearest to where the player throwing is pointing" -- eggs and
// Bob-ombs): of the other players still in, within 3000 units, the one closest in angle to the way it was thrown, no more
// than 35 degrees off it; -1 none (then straight where it was aimed)
static int bt_aim_target(int thrower, const int32_t *from, int16_t yaw) {
    int best = -1;
    double bd = 35.0 * 3.14159265358979 / 180.0;
    const double way = yaw * (3.14159265358979 / 32768.0);
    for (int j = 0; j < bt_n() && j < 4; ++j) {
        const uint8_t *pl = static_cast<const uint8_t *>(bt_player(j));
        if (!pl || j == thrower || g_bt_out[j] || g_bt_ko[j]) continue;
        const int32_t *pp = reinterpret_cast<const int32_t *>(pl + 0x5c);
        const double dx = double(pp[0] - from[0]) / 4096, dz = double(pp[2] - from[2]) / 4096;
        if (dx * dx + dz * dz > 3000.0 * 3000.0) continue;
        const double d = std::fabs(std::fmod(std::atan2(dx, dz) - way + 3 * 3.14159265358979, 2 * 3.14159265358979) - 3.14159265358979);
        if (d <= bd) { bd = d; best = j; }
    }
    return best;
}
// A thrown egg's target (daYegg_c::FindTarget): the DS took the nearest targetable actor in any direction -- in Battle a
// ? block, a shell, a Bob-omb, a keeper below the course, behind the thrower as soon as ahead, so the eggs went all over
// the place. In Battle none: an egg flies straight where it was thrown
// Outside Battle the DS's homing stays, for what lies ahead: the nearest targetable actor within 20 degrees of the way the
// thrower faces (the bug: eggs went off at an angle -- one in any direction was taken, behind or beside)
static bool egg_ahead(const void *egg, const void *actor) {
    const uint8_t *e = static_cast<const uint8_t *>(egg);
    const uint8_t *by = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(*reinterpret_cast<const uint32_t *>(e + 0x38c)));   // (mPlayer)
    const int32_t *from = reinterpret_cast<const int32_t *>((by ? by : e) + 0x5c);
    const int32_t *to = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(actor) + 0x5c);
    const double dx = double(to[0] - from[0]), dz = double(to[2] - from[2]);
    if (dx * dx + dz * dz < 1.0) return true;
    const double way = *reinterpret_cast<const int16_t *>(e + 0x8e) * (3.14159265358979 / 32768.0);
    const double d = std::fabs(std::fmod(std::atan2(dx, dz) - way + 3 * 3.14159265358979, 2 * 3.14159265358979) - 3.14159265358979);
    return d <= 20.0 * 3.14159265358979 / 180.0;
}
extern "C" int sm64ds_battle_egg_target_ok(const void *egg, const void *actor) {
    if (!sm64ds_battle_on()) return ds_aim() || g_ds_play || egg_ahead(egg, actor) ? 1 : 0;
    const uint8_t *e = static_cast<const uint8_t *>(egg);
    const uint8_t *by = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(*reinterpret_cast<const uint32_t *>(e + 0x38c)));   // (daYegg_c::mPlayer)
    const int best = bt_aim_target(by ? by[0x6d8] : -1, reinterpret_cast<const int32_t *>(e + 0x5c), *reinterpret_cast<const int16_t *>(e + 0x8e));
    return best >= 0 && actor == bt_player(best) ? 1 : 0;   // (the one aimed at: the egg turns to them once and flies straight)
}
// ... and turned to face them as it leaves (daYegg_c::EnterSeek, after the DS's own search -- which never takes a player:
// they lack the targetable bit, so the DS's VS eggs never homed): straight at them
extern "C" void sm64ds_battle_egg_aim(void *egg) {
    if (!sm64ds_battle_on() || !egg) return;
    uint8_t *e = static_cast<uint8_t *>(egg);
    const uint8_t *by = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(*reinterpret_cast<const uint32_t *>(e + 0x38c)));   // (mPlayer)
    const int32_t *ep = reinterpret_cast<const int32_t *>(e + 0x5c);
    const int best = bt_aim_target(by ? by[0x6d8] : -1, ep, *reinterpret_cast<const int16_t *>(e + 0x8e));
    if (best < 0) return;
    const int32_t *tp = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(bt_player(best)) + 0x5c);
    *reinterpret_cast<int16_t *>(e + 0x8e) = static_cast<int16_t>(std::lround(std::atan2(double(tp[0] - ep[0]), double(tp[2] - ep[2])) * (32768.0 / 3.14159265358979)));
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: an egg aimed at player %d\n", (unsigned long long)g_frames, best + 1);
}
// An egg thrown (daPly_c::St_YoshiPower_Init, as the egg is taken from the queue, before its target search): with the stick
// pushed Yoshi faces its way at once (as Battle's sm64ds_battle_aim), and the egg leaves the way he faces. The DS threw it
// along the egg's own heading -- the way he last walked, eased an eighth a frame -- and turned him toward that during the
// throw, so with the analogue stick it went off at an angle. SM64DS_EGG_DS_AIM: the DS's
extern "C" void sm64ds_egg_throw_aim(void *pl, void *egg) {
    if (!pl || !egg || ds_aim() || ds_play_aim()) return;
    uint8_t *p = static_cast<uint8_t *>(pl);
    const int k = p[0x6d8] & 3;   // (mPlayerNo)
    if (*reinterpret_cast<const int16_t *>(data_0209f498 + k * 0x18 + 8) >= 0x600) {   // (ControllerInput::mag: pushed)
        const int16_t want = *reinterpret_cast<const int16_t *>(p + 0x6d2);   // (mDesiredAngleY: the stick's way with the camera's)
        *reinterpret_cast<int16_t *>(p + 0x8e) = want;   // (mAngleY)
        *reinterpret_cast<int16_t *>(p + 0x94) = want;   // (mPrevAngleY)
    }
    *reinterpret_cast<int16_t *>(static_cast<uint8_t *>(egg) + 0x8e) = *reinterpret_cast<const int16_t *>(p + 0x8e);
    if (static const bool tr = std::getenv("SM64DS_EGG_TRACE") != nullptr; tr)
        std::fprintf(stderr, "egg %llu: thrown at %d\n", (unsigned long long)g_frames, *reinterpret_cast<const int16_t *>(p + 0x8e));
}
extern "C" int sm64ds_battle_swallow(const void *o) { return sm64ds_battle_on() && bt_item_kind(o) ? 1 : 0; }
extern "C" void sm64ds_battle_egg_item(const void *pl, const void *o) {
    if (!sm64ds_battle_on() || !pl) return;
    const int k = static_cast<const uint8_t *>(pl)[0x6d8];
    if (k >= 0 && k < 4) g_bt_egg_pending[k] = bt_item_kind(o);
}
extern "C" void sm64ds_battle_egg_made(const void *egg, const void *pl) {
    if (!egg || !pl) return;
    const int k = static_cast<const uint8_t *>(pl)[0x6d8];
    if (k < 0 || k > 3 || !g_bt_egg_pending[k]) return;
    for (BtEgg &e : g_bt_eggs)
        if (!e.egg) { e = {egg, g_bt_egg_pending[k]}; break; }
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: player %d lays an egg with %s in it\n", (unsigned long long)g_frames, k + 1,
                     g_bt_egg_pending[k] == 1 ? "a shell" : g_bt_egg_pending[k] == 2 ? "a red shell" : "a Bob-omb");
    g_bt_egg_pending[k] = 0;
}
extern "C" int sm64ds_battle_egg_kind(const void *egg) {   // (0 none: a plain egg)
    for (const BtEgg &e : g_bt_eggs) if (e.egg && e.egg == egg) return e.kind;
    return 0;
}
// An egg's spots in the colour of what's inside: the egg is white with
// green spots (49,165,49); each palette colour c is placed between white W and that green by m = how far toward the
// green it is, and becomes W(1-m) + N m plus what c had beyond that blend -- N red (222,33,24) for a red shell, black
// (41,41,41) for a Bob-omb (a green shell's stays). The recoloured copies sit at the foot of the texture-palette space
// (the game hands palettes out from the top), and while such an egg draws its materials point there.
// Co-op (checklist item 5) and VS: a plain egg of a coloured Yoshi's has its spots in the thrower's colour -- N that
// colour's body shade (kVsYoshiPal entry 2, whose green is the egg's own 49,165,49): slot 4 + colour. The DS's
// eggs are all green (it has only one Yoshi there); a green Yoshi's eggs stay as they are
enum { kBtEggSlots = 12 };
static int g_bt_egg_pal_off[kBtEggSlots] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};   // (by slot: where its copy is, -1 not made)
static uint8_t g_bt_egg_pal[kBtEggSlots][0x400];        // (... and what it holds: checked each draw, made again elsewhere if overwritten)
static uint32_t g_bt_egg_pal_size[kBtEggSlots];
static const uint16_t kBtEggBody[8] = {0x1a86, 0x1cdf, 0x5949, 0x033f, 0x623f, 0x6f11, 0x5951, 0x01df};   // (kVsYoshiPal[c][2])
static void bt_egg_recolour(const uint8_t *src, uint8_t *dst, int n, int kind) {
    static const float W[3] = {255, 255, 255}, G[3] = {49, 165, 49};
    float N[3] = {kind == 2 ? 222.0f : 41.0f, kind == 2 ? 33.0f : 41.0f, kind == 2 ? 24.0f : 41.0f};
    if (kind >= 4) { const uint16_t b = kBtEggBody[(kind - 4) & 7]; N[0] = (b & 31) * 255.0f / 31; N[1] = ((b >> 5) & 31) * 255.0f / 31; N[2] = ((b >> 10) & 31) * 255.0f / 31; }
    float wg[3], wg2 = 0;
    for (int i = 0; i < 3; ++i) { wg[i] = W[i] - G[i]; wg2 += wg[i] * wg[i]; }
    for (int e = 0; e < n; ++e) {
        const uint16_t v = static_cast<uint16_t>(src[e * 2] | src[e * 2 + 1] << 8);
        const float c[3] = {(v & 31) * 255.0f / 31, ((v >> 5) & 31) * 255.0f / 31, ((v >> 10) & 31) * 255.0f / 31};
        float dotv = 0;
        for (int i = 0; i < 3; ++i) dotv += (W[i] - c[i]) * wg[i];
        const float m = std::clamp(dotv / wg2, 0.0f, 1.0f);
        float o[3], res = 0;
        for (int i = 0; i < 3; ++i) res += (c[i] - (W[i] * (1 - m) + G[i] * m)) / 3;   // (the mean of what c had beyond the blend)
        for (int i = 0; i < 3; ++i) o[i] = std::clamp(W[i] * (1 - m) + N[i] * m + res, 0.0f, 255.0f);
        const uint16_t w = static_cast<uint16_t>(std::lround(o[0] * 31 / 255) | std::lround(o[1] * 31 / 255) << 5 | std::lround(o[2] * 31 / 255) << 10 | (v & 0x8000));
        dst[e * 2] = static_cast<uint8_t>(w); dst[e * 2 + 1] = static_cast<uint8_t>(w >> 8);
    }
}
// VS eggs round (in the one player game they are usually more egg shaped): a VS swallow makes the
// straight-flying egg variant, drawn with the DS's box model; the one-player egg's round model instead, if its file
// (data_ov002_021000a0[0], a SharedFilePtr: the file at +4) is loaded
extern "C" int sm64ds_egg_round(const void *round_file) {
    return gGameMode == 1 && round_file && *reinterpret_cast<void *const *>(static_cast<const uint8_t *>(round_file) + 4) ? 1 : 0;
}
extern "C" void sm64ds_battle_egg_draw(void *egg, void *data, int on) {
    static int32_t saved[16];
    static int nsaved;
    static uint8_t *saved_rec;
    const int32_t *pd = static_cast<const int32_t *>(data);
    uint8_t *hdr = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(static_cast<uint32_t>(pd[0])));
    uint8_t *rec = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(static_cast<uint32_t>(pd[1])));
    if (!on) {   // (put back as it was)
        if (saved_rec == rec && rec) for (int i = 0; i < nsaved; ++i) std::memcpy(rec + i * 0x30 + 0x20, &saved[i], 4);
        saved_rec = nullptr; nsaved = 0;
        return;
    }
    int kind = sm64ds_battle_egg_kind(egg);
    if (kind < 2 && (sm64ds_coop_n() > 1 || gGameMode == 1)) {   // (co-op, VS: an egg in its Yoshi's colour, a green shell's too -- the DS's green says nothing; a red shell's and a Bob-omb's keep theirs)
        const uint8_t *by = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(*reinterpret_cast<const uint32_t *>(static_cast<const uint8_t *>(egg) + 0x38c)));   // (daYegg_c::mPlayer)
        const int col = by && by[0x6d9] == 3 ? vs_col_of(by[0x6d8]) : 0;
        static const bool ds = [] { const char *e = std::getenv("SM64DS_COOP_DS_EGGS"); return e && *e == '1'; }();
        if (col && !ds) kind = 4 + col;
        static const void *seen;   // (the trace: each egg once)
        if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr && seen != egg && by)
            std::fprintf(stderr, "egg: player %d's, spots in colour %d%s\n", by[0x6d8] + 1, kind >= 4 ? col : 0, ds ? " (the DS's green)" : "");
        seen = egg;
    }
    if (kind < 2 || !hdr || !rec) return;
    const uint32_t nm = std::min<uint32_t>(*reinterpret_cast<const uint32_t *>(hdr + 0x24), 16);
    if (!nm) return;
    int32_t base0;
    std::memcpy(&base0, rec + 0x20, 4);
    if (g_bt_egg_pal_off[kind] >= 0) {   // (still there? the game may have loaded a palette over it since)
        int32_t l = 0;
        const uint8_t *q = ntr::vram_pltt(static_cast<uint32_t>(g_bt_egg_pal_off[kind]), &l);
        if (!q || l < static_cast<int32_t>(g_bt_egg_pal_size[kind]) || std::memcmp(q, g_bt_egg_pal[kind], g_bt_egg_pal_size[kind]) != 0) g_bt_egg_pal_off[kind] = -1;
    }
    if (g_bt_egg_pal_off[kind] < 0) {   // (the copy made: the egg's palette's size from the file)
        const uint8_t *mats = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(*reinterpret_cast<const uint32_t *>(hdr + 0x28)));
        const uint8_t *pals = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(*reinterpret_cast<const uint32_t *>(hdr + 0x20)));
        if (!mats || !pals) return;
        const uint32_t pid = *reinterpret_cast<const uint32_t *>(mats + 0x08);
        const uint32_t size = std::min<uint32_t>(*reinterpret_cast<const uint32_t *>(pals + pid * 0x10 + 0x08), 0x400);
        int32_t slen = 0, dlen = 0;
        const uint8_t *src = ntr::vram_pltt(static_cast<uint32_t>(base0) * 16, &slen);
        // (somewhere free: a run of zeros, 16-aligned, a little margin either side, searched down from the egg's own
        //  palette -- below the game's allocations, which come from the top -- and not the other kind's copy)
        const uint32_t need = ((size + 15) & ~15u) + 64;
        uint32_t off = 0xFFFFFFFFu;
        for (int32_t at = (base0 * 16 - static_cast<int32_t>(need)) & ~15; at >= 0 && off == 0xFFFFFFFFu; at -= 16) {
            int32_t l = 0;
            const uint8_t *q = ntr::vram_pltt(static_cast<uint32_t>(at), &l);
            if (!q || l < static_cast<int32_t>(need)) continue;
            bool z = true;
            for (uint32_t i = 0; i < need && z; ++i) z = q[i] == 0;
            for (int o = 2; o < kBtEggSlots && z; ++o)   // (not another slot's copy)
                z = o == kind || g_bt_egg_pal_off[o] < 0 || std::abs(at + 32 - g_bt_egg_pal_off[o]) >= static_cast<int32_t>(need);
            if (z) off = static_cast<uint32_t>(at + 32);
        }
        if (off == 0xFFFFFFFFu) return;
        uint8_t *dst = const_cast<uint8_t *>(ntr::vram_pltt(off, &dlen));
        if (!src || !dst || slen < static_cast<int32_t>(size) || dlen < static_cast<int32_t>(size) || size < 2) return;
        bt_egg_recolour(src, g_bt_egg_pal[kind], static_cast<int>(size / 2), kind);
        std::memcpy(dst, g_bt_egg_pal[kind], size);
        g_bt_egg_pal_off[kind] = static_cast<int>(off);
        g_bt_egg_pal_size[kind] = size;
        ntr::gx_invalidate_textures();
    }
    saved_rec = rec; nsaved = static_cast<int>(nm);
    for (uint32_t i = 0; i < nm; ++i) {
        std::memcpy(&saved[i], rec + i * 0x30 + 0x20, 4);
        if (saved[i] == base0) { const int32_t nb = g_bt_egg_pal_off[kind] / 16; std::memcpy(rec + i * 0x30 + 0x20, &nb, 4); }
    }
}
extern "C" int _ZN7daShl_c19func_ov102_0214cf4cEP8dActor_c(void *shell, void *kicker);   // daShl_c::func_ov102_0214cf4c: kicked -> sliding
extern "C" void _ZN7daBmb_c19func_ov102_0214b384Ej(void *bmb, unsigned fuse);            // daBmb_c::func_ov102_0214b384: the fuse
extern "C" void sm64ds_battle_egg_burst(void *egg) {
    int kind = 0;
    for (BtEgg &e : g_bt_eggs) if (e.egg == egg) { kind = e.kind; e = {nullptr, 0}; }
    if (!kind || !sm64ds_battle_on()) return;
    const uint8_t *eb = static_cast<const uint8_t *>(egg);
    const int32_t *ep = reinterpret_cast<const int32_t *>(eb + 0x5c);
    const sm64ds_Vector3 v{ep[0], ep[1] + (20 << 12), ep[2]};
    const int8_t area = static_cast<const int8_t *>(egg)[0xcc];
    void *a = dActor_c::Spawn(kind == 3 ? 206 : 285, kind == 3 ? 4u : kind == 2 ? 1u : 0u, reinterpret_cast<const Vector3 &>(v), nullptr, area, -1);
    if (a && kind == 3) _ZN7daBmb_c19func_ov102_0214b384Ej(a, 4);   // (going off at once)
    else if (a) _ZN7daShl_c19func_ov102_0214cf4cEP8dActor_c(a, egg);   // (sliding on, the egg's way)
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: an egg cracks -- %s %s\n", (unsigned long long)g_frames, kind == 1 ? "a shell" : kind == 2 ? "a red shell" : "a Bob-omb", a ? "out" : "NOT made");
}
// An egg with something inside meeting a player (daYegg_c::HandleCylinderHit; a swallowed red shell's egg hit
// as a plain egg, and none turned back into what it held -- it cracked later, wherever it stopped): it hits as what it
// holds and cracks on them -- a red shell takes all their power and is spent; a green shell or a Bob-omb hits as the egg
// does and comes out there (sliding on, going off). 1: done here (the egg then cracks); 0: the DS's own hit
extern "C" int _ZN7daPly_c4HurtERK7Vector3jihhh(void *self, const void *pos, unsigned damage, int knock, unsigned a, unsigned b, unsigned c);
extern "C" int sm64ds_battle_egg_hit(void *egg, void *pl) {
    if (!sm64ds_battle_on() || !egg || !pl) return 0;
    const int kind = sm64ds_battle_egg_kind(egg);
    if (!kind) return 0;
    const void *pos = static_cast<uint8_t *>(egg) + 0x5c;
    if (kind == 2) {
        g_bt_red = true;
        _ZN7daPly_c4HurtERK7Vector3jihhh(pl, pos, 1, 0xc000, 1, 0, 1);
        g_bt_red = false;
        for (BtEgg &e : g_bt_eggs) if (e.egg == egg) e = {nullptr, 0};   // (spent on them: nothing comes out)
    } else _ZN7daPly_c4HurtERK7Vector3jihhh(pl, pos, 1, 0xc000, 1, 0, 1);
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: an egg with %s in it hits player %d\n", (unsigned long long)g_frames, kind == 1 ? "a shell" : kind == 2 ? "a red shell" : "a Bob-omb",
                     static_cast<const uint8_t *>(pl)[0x6d8] + 1);
    return 1;
}
static bool g_stage_gone;   // (the stage torn down -- its level's number lingers in gCurrentSublevel: the host told none, till
                            //  the next stage begins. The user: the cave's mushrooms stood in the VS results' hall, and in
                            //  co-op's after it -- the match's last HUD, drawn just before, had put the level back)
extern "C" void sm64ds_stage_begun(void) { g_stage_gone = false; }
extern "C" void sm64ds_battle_cleanup(void) {
    g_stage_gone = true;
    g_bt_ntint = 0;   // (the tinted palettes' room goes with the level's palettes)
    g_bt_started = false; g_bt_timeup = false; g_vs_time = -1;   // (the match gone with its stage: its TIME UP! had shown again over the title after QUIT VS)
    for (int k = 0; k < kBtEggSlots; ++k) {   // (the egg palette copies wiped, where still ours, and forgotten)
        int32_t l = 0;
        uint8_t *q = g_bt_egg_pal_off[k] >= 0 ? const_cast<uint8_t *>(ntr::vram_pltt(static_cast<uint32_t>(g_bt_egg_pal_off[k]), &l)) : nullptr;
        if (q && l >= static_cast<int32_t>(g_bt_egg_pal_size[k]) && std::memcmp(q, g_bt_egg_pal[k], g_bt_egg_pal_size[k]) == 0) std::memset(q, 0, g_bt_egg_pal_size[k]);
        g_bt_egg_pal_off[k] = -1;
    } for (BtEgg &e : g_bt_eggs) e = {nullptr, 0}; for (int &k : g_bt_egg_pending) k = 0; g_bt_blocks = false; g_bt_drop_at = 0; std::memset(g_bt_spot_ok, -1, sizeof g_bt_spot_ok); }
// Counters (the basic moves against a projectile, facing it): a punch or kick at the right moment -- its first
// dozen frames -- meeting an egg or a Bob-omb within reach in front (60 degrees either side) sends it straight back at
// whoever threw it, now the counterer's; a Bullet Bill bursts. The tongue out (frames 4-20) catches an egg or a Bob-omb in
// the air: it goes, and the catcher lays an egg of it (a Bob-omb inside, or what the egg held). Blue shells: no counter.
extern "C" void _ZN7daPly_c19func_ov002_020d6368Ev(void *);
extern "C" void _ZN7fBase_c18MarkForDestructionEv(void *);   // fBase_c::MarkForDestruction
extern "C" void _ZN8dActor_c8PoofDustEv(void *);           // dActor_c::PoofDust
static bool bt_in_front(const uint8_t *pl, const int32_t *at, double reach, double *dist) {
    const int32_t *pp = reinterpret_cast<const int32_t *>(pl + 0x5c);
    const double dx = double(at[0] - pp[0]) / 4096, dz = double(at[2] - pp[2]) / 4096, dy = double(at[1] - pp[1]) / 4096;
    const double d = std::hypot(dx, dz);
    if (d > reach || dy < -60 || dy > 220) return false;
    const double way = *reinterpret_cast<const int16_t *>(pl + 0x8e) * (3.14159265358979 / 32768.0);
    const double off = std::fabs(std::fmod(std::atan2(dx, dz) - way + 3 * 3.14159265358979, 2 * 3.14159265358979) - 3.14159265358979);
    if (d > 40 && off > 60.0 * 3.14159265358979 / 180.0) return false;   // (close in: any way)
    if (dist) *dist = d;
    return true;
}
static int16_t bt_yaw_to(const int32_t *from, const int32_t *to) {
    return static_cast<int16_t>(std::lround(std::atan2(double(to[0] - from[0]), double(to[2] - from[2])) * (32768.0 / 3.14159265358979)));
}
static void bt_counter_step() {
    for (int k = 0; k < bt_n() && k < 4; ++k) {
        uint8_t *pl = static_cast<uint8_t *>(bt_player(k));
        if (!pl || g_bt_out[k] || g_bt_ko[k]) continue;
        const bool punch = g_bt_punch_at[k] && g_frames >= g_bt_punch_at[k] + 1 && g_frames <= g_bt_punch_at[k] + 12;
        const bool tongue = g_bt_tongue_at[k] && g_frames >= g_bt_tongue_at[k] + 4 && g_frames <= g_bt_tongue_at[k] + 20 && g_bt_eggn[k] < 5;
        if (!punch && !tongue) continue;
        const int32_t *pp = reinterpret_cast<const int32_t *>(pl + 0x5c);
        for (BtShot &sh : g_bt_shots) {   // (the cannon's Bob-ombs, the launcher's Bills)
            if (!sh.a || sh.owner == k || (sh.kind != 1 && sh.kind != 2)) continue;
            uint8_t *b = static_cast<uint8_t *>(const_cast<void *>(sh.a));
            if (b[0x3f6] && sh.kind == 1) continue;   // (going off already)
            const int32_t *bp = reinterpret_cast<const int32_t *>(b + 0x5c);
            if (!bt_in_front(pl, bp, tongue && !punch ? 230 : 170, nullptr)) continue;
            if (sh.kind == 2) {   // (a Bullet Bill: burst)
                _ZN8dActor_c8PoofDustEv(b);
                _ZN7fBase_c18MarkForDestructionEv(b);
                if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
                    std::fprintf(stderr, "battle %llu: player %d bursts player %d's Bullet Bill\n", (unsigned long long)g_frames, k + 1, sh.owner + 1);
                sh = BtShot{};
            } else if (punch) {   // (a Bob-omb: back at its firer)
                const uint8_t *by = static_cast<const uint8_t *>(bt_player(sh.owner));
                const int16_t yaw = by ? bt_yaw_to(bp, reinterpret_cast<const int32_t *>(by + 0x5c)) : static_cast<int16_t>(*reinterpret_cast<const int16_t *>(pl + 0x8e));
                sm64ds_bmb_launch(b, yaw, 0x40000, 0x10000);
                if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
                    std::fprintf(stderr, "battle %llu: player %d sends player %d's Bob-omb back\n", (unsigned long long)g_frames, k + 1, sh.owner + 1);
                sh.owner = static_cast<int8_t>(k); sh.at = g_frames;
            } else {   // (caught on the tongue: an egg with a Bob-omb in it)
                _ZN7fBase_c18MarkForDestructionEv(b);
                sh = BtShot{};
                g_bt_egg_pending[k] = 3;
                _ZN7daPly_c19func_ov002_020d6368Ev(pl);
                if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
                    std::fprintf(stderr, "battle %llu: player %d catches a Bob-omb on the tongue\n", (unsigned long long)g_frames, k + 1);
            }
        }
        for (dActor_c *e = dActor_c::FindWithActorID(9, nullptr); e; e = dActor_c::FindWithActorID(9, e)) {   // (eggs in flight)
            uint8_t *eg = reinterpret_cast<uint8_t *>(e);
            const uint32_t fl = *reinterpret_cast<const uint32_t *>(eg + 0xb0);
            if (*reinterpret_cast<const int32_t *>(eg + 0x3f0) != 1 || !(fl & 0x400) || (fl & 0x100)) continue;
            uint8_t *by = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(*reinterpret_cast<const uint32_t *>(eg + 0x38c)));
            if (by == pl) continue;   // (its own)
            const int32_t *ep = reinterpret_cast<const int32_t *>(eg + 0x5c);
            if (!bt_in_front(pl, ep, tongue && !punch ? 230 : 170, nullptr)) continue;
            if (punch) {   // (back at its thrower, now the counterer's)
                const int16_t yaw = by ? bt_yaw_to(ep, reinterpret_cast<const int32_t *>(by + 0x5c)) : static_cast<int16_t>(*reinterpret_cast<const int16_t *>(pl + 0x8e));
                *reinterpret_cast<int16_t *>(eg + 0x8e) = yaw;
                *reinterpret_cast<int16_t *>(eg + 0x94) = yaw;
                *reinterpret_cast<uint32_t *>(eg + 0x38c) = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pl));
                if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
                    std::fprintf(stderr, "battle %llu: player %d sends an egg back\n", (unsigned long long)g_frames, k + 1);
            } else {   // (caught: the catcher lays one of it)
                const int kind = sm64ds_battle_egg_kind(e);
                _ZN7fBase_c18MarkForDestructionEv(e);
                g_bt_egg_pending[k] = kind;
                _ZN7daPly_c19func_ov002_020d6368Ev(pl);
                if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
                    std::fprintf(stderr, "battle %llu: player %d catches an egg on the tongue\n", (unsigned long long)g_frames, k + 1);
                break;
            }
        }
    }
}
static void battle_items_in_step() {
    if (sm64ds_battle_on()) { bt_keepers_step(); bt_ammo_step(); bt_bomb_contact(); bt_counter_step(); }
    // SM64DS_EGGS="n@frame" (scripted test runs): at that frame (in Battle: run from the game's step -- an egg loads its model) player one lays n eggs (Yoshi's own, daPly_c::func_ov002_020d6368:
    // spawned behind them and queued) -- the chain of eggs without swallowing anything
    if (const char *eg = std::getenv("SM64DS_EGGS")) {
        unsigned n = 0, at = 0;
        extern void *gPlayers[];
        static bool laid;
        int kind = 0;   // ("n@frame:kind": each egg with that inside -- 1 green shell, 2 red, 3 Bob-omb)
        int by = 0;     // ("n@frame:kind:player": co-op's player 2-4's, 1-3 -- 0 player one)
        if (!laid && std::sscanf(eg, "%u@%u:%d:%d", &n, &at, &kind, &by) >= 2 && g_frames + 1 >= at) {
            const int who = by > 0 && by < 4 ? by : gLocalPlayerId & 3;
            if (gPlayers[who] && (laid = true))
                for (unsigned i = 0; i < n && i < 5; ++i) { g_bt_egg_pending[who] = kind; _ZN7daPly_c19func_ov002_020d6368Ev(gPlayers[who]); }
        }
    }
    // (test runs: SM64DS_BATTLE_AMMO="kind,dx,dz@frame[;...]" -- ammo beside player 1, 1 Bob-omb, 2 Bullet Bill)
    if (sm64ds_battle_on())
        for (const char *e = std::getenv("SM64DS_BATTLE_AMMO"); e && *e; e = std::strchr(e, ';') ? std::strchr(e, ';') + 1 : "") {
            int kind = 0, dx = 0, dz = 0; unsigned at = 0;
            if (std::sscanf(e, "%d,%d,%d@%u", &kind, &dx, &dz, &at) != 4 || g_frames != at || !bt_player(0)) continue;
            const int32_t *pos = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(bt_player(0)) + 0x5c);
            const int32_t v[3] = {pos[0] + dx * 4096, pos[1], pos[2] + dz * 4096};
            sm64ds_battle_ammo_drop(kind, v);
        }
    // (test runs: SM64DS_BATTLE_SPAWN="actor,param,dx,dy,dz@frame[;...]" -- spawned beside player 1 inside the game's step,
    //  where actors' files can load; facing player 1's way)
    if (sm64ds_battle_on())
        for (const char *e = std::getenv("SM64DS_BATTLE_SPAWN"); e && *e; e = std::strchr(e, ';') ? std::strchr(e, ';') + 1 : "") {
            unsigned actor = 0, param = 0, at = 0; int dx = 0, dy = 0, dz = 0;
            if (std::sscanf(e, "%u,%x,%d,%d,%d@%u", &actor, &param, &dx, &dy, &dz, &at) != 6 || g_frames != at || !bt_player(0)) continue;
            const uint8_t *pl = static_cast<const uint8_t *>(bt_player(0));
            const int32_t *pos = reinterpret_cast<const int32_t *>(pl + 0x5c);
            const sm64ds_Vector3 v{pos[0] + dx * 4096, pos[1] + dy * 4096, pos[2] + dz * 4096};
            const int16_t rot[3] = {0, *reinterpret_cast<const int16_t *>(pl + 0x8e), 0};
            void *a = dActor_c::Spawn(actor, param, reinterpret_cast<const Vector3 &>(v), reinterpret_cast<const Vector3_16 *>(rot), static_cast<int8_t>(pl[0xcc]), -1);
            std::fprintf(stderr, "battle-spawn %u: actor %u param %x -> %p\n", at, actor, param, a);
        }
    // (test runs: SM64DS_BATTLE_TOKEN="kind,dx,dz@frame[;...]" -- a weapon waiting beside player 1, 1 the cannon, 2 the launcher)
    if (sm64ds_battle_on())
        for (const char *e = std::getenv("SM64DS_BATTLE_TOKEN"); e && *e; e = std::strchr(e, ';') ? std::strchr(e, ';') + 1 : "") {
            int kind = 0, dx = 0, dz = 0, dy = 60; unsigned at = 0;   // ("kind,dx,dz,dy@f": that high over player 1's feet)
            if ((std::sscanf(e, "%d,%d,%d,%d@%u", &kind, &dx, &dz, &dy, &at) != 5 && (dy = 60, std::sscanf(e, "%d,%d,%d@%u", &kind, &dx, &dz, &at) != 4)) || g_frames != at || !bt_player(0)) continue;
            const uint8_t *pl = static_cast<const uint8_t *>(bt_player(0));
            const int32_t *pos = reinterpret_cast<const int32_t *>(pl + 0x5c);
            const int32_t v[3] = {pos[0] + dx * 4096, pos[1] + dy * 4096, pos[2] + dz * 4096};
            sm64ds_battle_weapon_token(kind, v, static_cast<int8_t>(pl[0xcc]));
        }
    if (!sm64ds_battle_on() || g_bt_over || std::getenv("SM64DS_BATTLE_NO_ITEMS")) return;
    if (g_vs_pool_n <= 0) return;
    void *p0 = bt_player(0);
    const int8_t area = p0 ? static_cast<const int8_t *>(p0)[0xcc] : 0;
    if (!g_bt_blocks) {   // (the blocks: spread -- each the spot farthest from those before it, over ground; 300 above it, a jump up)
        g_bt_blocks = true;
        std::memset(g_bt_spot_ok, -1, sizeof g_bt_spot_ok);
        // (two more than the players on the small courses, three on the middle-sized, four on the big -- not loads of
        //  ammo in Hazy Maze Cave, and worse on the bigger courses)
        const int nb = std::min({bt_n() + 2 + bt_course(1), g_vs_pool_n, 24});
        int used[24], nu = 0;
        for (int b = 0; b < nb; ++b) {
            int best = -1; double bd = -1;
            for (int i = 0; i < g_vs_pool_n; ++i) {
                if (!bt_spot_ground(i)) continue;
                bool taken = false;
                for (int j = 0; j < nu; ++j) taken |= used[j] == i;
                if (taken) continue;
                double near = nu ? 1e30 : double(vs_rand() % 1000);
                for (int j = 0; j < nu; ++j) {
                    const double dx = double(g_vs_pool[i].x - g_vs_pool[used[j]].x) / 4096, dz = double(g_vs_pool[i].z - g_vs_pool[used[j]].z) / 4096;
                    near = std::min(near, dx * dx + dz * dz);
                }
                if (near > bd) { bd = near; best = i; }
            }
            if (best < 0) break;
            used[nu++] = best;
            // (beside the spot, not over it: players drop in on the spots -- they landed on top of the block; the first of
            //  eight ways round, 260 out, with ground at the spot's own height under it -- else over the spot as before)
            int32_t bx = g_vs_pool[best].x, bz = g_vs_pool[best].z;
            for (int dir = 0; dir < 8; ++dir) {
                const double a = dir * 3.14159265358979 / 4;
                const int32_t tx = g_vs_pool[best].x + static_cast<int32_t>(std::sin(a) * (260 << 12)), tz = g_vs_pool[best].z + static_cast<int32_t>(std::cos(a) * (260 << 12));
                int fy = 0;
                if (sm64ds_ground_y(tx, g_vs_pool[best].y, tz, bt_player(0), &fy) && std::abs(fy - g_bt_spot_floor[best]) < (40 << 12)) { bx = tx; bz = tz; break; }
            }
            const sm64ds_Vector3 v{bx, g_bt_spot_floor[best] + (300 << 12), bz};
            const bool made = dActor_c::Spawn(22, 0xffffu, reinterpret_cast<const Vector3 &>(v), nullptr, area, -1) != nullptr;
            if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
                std::fprintf(stderr, "battle %llu: block %s at %d %d %d\n", (unsigned long long)g_frames, made ? "made" : "NOT made", v.x >> 12, v.y >> 12, v.z >> 12);
        }
        g_bt_drop_at = g_frames + 300;
        return;
    }
    const bool rush = bt_rush();
    if (rush && !g_bt_rush_at) {
        g_bt_rush_at = g_frames;
        if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr) std::fprintf(stderr, "battle %llu: the final rush\n", (unsigned long long)g_frames);
    }
    // (fifteen seconds left: a drop by each player still in -- what they need, else a weapon)
    if (rush && !g_bt_burst && g_bt_left >= 0 && g_bt_left <= 900) {
        g_bt_burst = true;
        for (int k = 0; k < bt_n() && k < 4; ++k) {
            const uint8_t *pl = static_cast<const uint8_t *>(bt_player(k));
            if (!pl || g_bt_out[k]) continue;
            const int32_t *pp = reinterpret_cast<const int32_t *>(pl + 0x5c);
            const int32_t v[3] = {pp[0] + (220 << 12), pp[1] + (40 << 12), pp[2]};   // (a few steps away: to run for)
            if ((g_bt_wpn[k][1] > 0 || g_bt_held[k][1]) && g_bt_wpn[k][1] <= 5) sm64ds_battle_ammo_drop(1, v);
            else if ((g_bt_wpn[k][2] > 0 || g_bt_held[k][2]) && g_bt_wpn[k][2] <= 5) sm64ds_battle_ammo_drop(2, v);
            else bt_weapon_token(vs_rand() % 3 == 0 ? 2 : 1, v, static_cast<int8_t>(pl[0xcc]), 5);
        }
        if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr) std::fprintf(stderr, "battle %llu: the last burst\n", (unsigned long long)g_frames);
    }
    if (g_frames < g_bt_drop_at) return;
    g_bt_drop_at = g_frames + (bt_course(1) >= 2 ? 150 : bt_course(1) == 1 ? 200 : 240) / (rush ? 2 : 1);   // (every four seconds or so --
    //  three and a third on the middle-sized courses, two and a half on the big; twice as often in the rush)
    int loose = 0, guard = 0;
    for (dActor_c *a = dActor_c::Next(nullptr); a && guard < 4096; a = dActor_c::Next(a), ++guard) {
        const uint16_t id = *reinterpret_cast<const uint16_t *>(reinterpret_cast<const uint8_t *>(a) + 0xc);
        loose += (id == 285 || id == 206) && !bt_is_keeper(a);
    }
    if (loose >= 3 * bt_n()) return;   // (up to three each lying about)
    // (near someone still in: the star spot nearest them that isn't right on top of them)
    int alive[4], na = 0;
    for (int k = 0; k < bt_n() && k < 4; ++k) if (!g_bt_out[k] && bt_player(k)) alive[na++] = k;
    if (!na) return;
    const int k = alive[vs_rand() % static_cast<unsigned>(na)];
    const int32_t *pk = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(bt_player(k)) + 0x5c);
    int best = -1; double bd = 1e30;
    for (int i = 0; i < g_vs_pool_n; ++i) {
        if (!bt_spot_ground(i)) continue;
        const double dx = double(g_vs_pool[i].x - pk[0]) / 4096, dz = double(g_vs_pool[i].z - pk[2]) / 4096, d2 = dx * dx + dz * dz;
        if (d2 < 300.0 * 300.0) continue;
        if (d2 < bd) { bd = d2; best = i; }
    }
    if (best < 0) return;
    {   // (ammo for whoever is lowest, near them -- a third of the time someone is low; in the rush a weapon a quarter of the time)
        int who = -1;
        const int n1 = bt_need(1, &who), w1 = who; who = -1;
        const int n2 = bt_need(2, &who), w2 = who;
        const int want = n1 > n2 || (n1 == n2 && vs_rand() % 2 == 0) ? 1 : 2, need = std::max(n1, n2), at = want == 1 ? w1 : w2;   // (a tie: either)
        if (need > 0 && at >= 0 && vs_rand() % 3 == 0) {
            const int32_t *pa = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(bt_player(at)) + 0x5c);
            int bi = -1; double bdd = 1e30;
            for (int i = 0; i < g_vs_pool_n; ++i) {
                if (!bt_spot_ground(i)) continue;
                const double dx = double(g_vs_pool[i].x - pa[0]) / 4096, dz = double(g_vs_pool[i].z - pa[2]) / 4096, d2 = dx * dx + dz * dz;
                if (d2 < 250.0 * 250.0) continue;
                if (d2 < bdd) { bdd = d2; bi = i; }
            }
            if (bi >= 0) {
                const int32_t v[3] = {g_vs_pool[bi].x, g_bt_spot_floor[bi], g_vs_pool[bi].z};
                sm64ds_battle_ammo_drop(want, v);
                return;
            }
        }
        if (rush && vs_rand() % 4 == 0) {
            const int32_t v[3] = {g_vs_pool[best].x, g_bt_spot_floor[best] + (60 << 12), g_vs_pool[best].z};
            if (bt_weapon_token(vs_rand() % 3 == 0 ? 2 : 1, v, static_cast<const int8_t *>(bt_player(k))[0xcc], 5)) return;
        }
    }
    const unsigned r = vs_rand() % 100u;
    int what = r < 55 ? 0 : r < 95 ? 1 : 2;   // green shell, Bob-omb, red shell
    if (const char *e = std::getenv("SM64DS_BATTLE_SKY")) what = std::clamp(std::atoi(e), 0, 2);   // (test runs: always that one)
    const sm64ds_Vector3 v{g_vs_pool[best].x, g_vs_pool[best].y + (1200 << 12), g_vs_pool[best].z};
    const bool made = dActor_c::Spawn(what == 1 ? 206 : 285, what == 1 ? 4u : what == 2 ? 1u : 0u, reinterpret_cast<const Vector3 &>(v), nullptr,
                                      static_cast<const int8_t *>(bt_player(k))[0xcc], -1) != nullptr;
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: from the sky near player %d, %s %s (%d about)\n", (unsigned long long)g_frames, k + 1,
                     what == 0 ? "a shell" : what == 1 ? "a Bob-omb" : "a red shell", made ? "dropped" : "NOT made", loose);
}
// dMeter_c::UpdateVsTimer (hostfix): the DS's clock held where it starts (its steps are 3 seconds); Battle keeps its own
// (a time limit, by course -- the small ones are over sooner), counted in the DS's refreshes, stopped while
// paused; the last ten seconds tick (the DS's own last-seconds beep), and at 0 the places are settled (bt_time_up) and
// the game's TIME UP follows, as when one player is left
static void bt_time_up() {   // (those still in rank above everyone out, by lives then power -- a player down counts that life
    //  gone; level ones share the place): the results order by stars, so each gets one more per player still in below them
    int score[4], in[4], n = 0;
    for (int k = 0; k < bt_n() && k < 4; ++k) {
        if (g_bt_out[k] || !bt_player(k)) continue;
        in[n] = k;
        score[n++] = g_bt_ko[k] ? (g_bt_lives[k] - 1) * 16 : g_bt_lives[k] * 16 + std::clamp(g_bt_hp[k], 0, 8);
    }
    for (int i = 0; i < n; ++i) {
        int below = 0;
        for (int j = 0; j < n; ++j) below += score[j] < score[i];
        if (below) GiveVsStars(in[i], below);
        if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
            std::fprintf(stderr, "battle %llu: time up -- player %d lives %d power %d, above %d\n", (unsigned long long)g_frames, in[i] + 1,
                         g_bt_lives[in[i]], g_bt_ko[in[i]] ? 0 : g_bt_hp[in[i]], below);
    }
}
static void bt_clock_step() {
    extern uint8_t gGamePaused, data_0209f20c, gVsExitScreenActive, data_0209f2bc;
    if (g_bt_left < 0 || g_bt_over || ((gGamePaused | data_0209f20c | gVsExitScreenActive) & 0xff)) return;
    if (data_0209f2bc && g_frames < g_bt_start_at + 240) return;   // (the 3-2-1 -- an adventure map's VS keeps its flag up: the first seconds only)
    g_bt_left = std::max<int64_t>(0, g_bt_left - std::max(1, data_0208ee44));
    const int shown = static_cast<int>((g_bt_left + 59) / 60);
    if (shown != g_bt_last_shown) {
        g_bt_last_shown = shown;
        if (shown >= 1 && shown <= 10) func_02012790(0x28);   // (the DS's last-seconds beep)
    }
    if (g_bt_left == 0) {
        bt_time_up();
        g_bt_timeup = true;
        g_bt_over = true;
        bt_final();
    }
}
// (test runs: SM64DS_EGGS outside VS -- from the player's step, daPly_c::Behavior, where an egg's model can load)
extern "C" void sm64ds_test_eggs_step() { if (static const bool on = std::getenv("SM64DS_EGGS") != nullptr; on && !sm64ds_battle_on()) battle_items_in_step(); }
extern "C" int sm64ds_battle_clock(int t) {
    battle_items_in_step();
    if (sm64ds_battle_on()) bt_clock_step();
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr && g_frames % 120 == 0)
        std::fprintf(stderr, "battle %llu: clock %d on %d over %d players %d alive %d\n", (unsigned long long)g_frames, t, sm64ds_battle_on(), (int)g_bt_over, bt_n(), bt_alive());
    if (!sm64ds_battle_on()) return -1;
    extern unsigned short data_ov002_02111188;
    if (g_bt_over) {   // (one second's tick left on the last second: the game's next step reaches TIME UP -- the tick goes down by
        //  the frame's step, 2 at 30)
        if (t > 1 || data_ov002_02111188 > static_cast<unsigned>(std::max(1, data_0208ee44))) data_ov002_02111188 = static_cast<unsigned short>(std::max(1, data_0208ee44));
        return t > 1 ? 1 : -1;
    }
    data_ov002_02111188 = 0xb4;   // (the tick never runs out)
    return -1;
}
// a Star Search hit knocks a star loose; in Battle the stars are the placing: none lost (daPly_c::func_ov002_020d94cc)
extern "C" int _ZN7daPly_c7IsStateERNS_5StateE(void *self, void *state);
extern "C" int _ZN7daPly_c11ChangeStateERNS_5StateE(void *self, void *state);
extern "C" uint8_t data_ov002_0211010c[];   // (daPly_c::State St_DeadHit)
// The slide's portal (a portal at the bottom of the slide that takes players back to the top): on the raised
// step at the back of the room the slide ends in (its floor 100 above the room's, -4380), a swirling disc (drawn by the
// host: game_battle_portal); a player who walks or slides into it drops back in at their start at the top, as the
// match's first drop (free: no life, no bubble)
static const int32_t kSlidePortal[3] = {-6250, -4380, 5600};   // (its foot, world units)
static int32_t g_bt_home[4][3];
static void bt_slide_portal(int k, uint8_t *p) {
    extern int8_t gCurrentSublevel;
    if (gCurrentSublevel != 29 || g_bt_ko[k] || (*reinterpret_cast<const uint16_t *>(p + 0x6ce) & 0x80)) return;
    const int32_t *pos = reinterpret_cast<const int32_t *>(p + 0x5c);
    const double dx = double(pos[0]) / 4096 - kSlidePortal[0], dz = double(pos[2]) / 4096 - kSlidePortal[2], y = double(pos[1]) / 4096 - kSlidePortal[1];
    if (dx * dx + dz * dz > 260.0 * 260.0 || y < -150 || y > 450) return;
    std::memcpy(p + 0x53c, g_bt_home[k], sizeof g_bt_home[k]);   // (mSpawnPos: dropped in 1000 over it)
    g_bt_entry[k] = true;
    *reinterpret_cast<uint16_t *>(p + 0x6ce) |= 0x80;
    if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
        std::fprintf(stderr, "battle %llu: player %d through the slide's portal\n", (unsigned long long)g_frames, k + 1);
}
EXPORT("game_battle_portal") uint32_t game_battle_portal(void) {   // (where the host draws it, world units x, y, z after the
    extern int8_t gCurrentSublevel;                                   //  word: 0 none)
    static int32_t out[4];
    if (!sm64ds_battle_on() || gCurrentSublevel != 29) return 0;
    out[0] = kSlidePortal[0]; out[1] = kSlidePortal[1]; out[2] = kSlidePortal[2]; out[3] = 1;
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(out));
}
// each player's start (people spawning at different places in the map): of the course's star spots, the one
// farthest from those picked before it (the first anywhere)
static void bt_pick_starts(int32_t out[4][3], bool have[4]) {
    int32_t placed[4][3]; int np = 0;
    for (int k = 0; k < 4; ++k) have[k] = false;
    for (int k = 0; k < bt_n() && k < 4; ++k) {
        if (!bt_player(k)) continue;
        int best = -1; double bd = -1;
        for (int i = 0; i < g_vs_pool_n; ++i) {
            if (!bt_spawn_ok(i)) continue;
            double near = np ? 1e30 : 0;
            for (int j = 0; j < np; ++j) {
                const double dx = double(g_vs_pool[i].x - placed[j][0]) / 4096, dz = double(g_vs_pool[i].z - placed[j][2]) / 4096;
                near = std::min(near, dx * dx + dz * dz);
            }
            if (np == 0) near = double(vs_rand() % 1000);   // (the first: anywhere)
            if (near > bd) { bd = near; best = i; }
        }
        if (best < 0) continue;
        placed[np][0] = g_vs_pool[best].x; placed[np][1] = g_vs_pool[best].y; placed[np][2] = g_vs_pool[best].z;
        std::memcpy(out[k], placed[np], sizeof placed[np]); have[k] = true; ++np;
    }
}
// ... and straight there as the level comes in (they appeared at the course's usual start, then a few seconds
// later dropped in at their own): stood on the floor under the spot,
// facing the middle, the camera behind -- a few frames after the players first appear, once their entrance has placed them
static bool g_bt_placed = true;   // (false from a Battle level's load -- bt_new_match -- till its players are placed)
static uint64_t g_bt_seen_at;
static void bt_place_start() {
    extern int8_t gCurrentSublevel;
    if (g_bt_placed || gCurrentSublevel == 29 || std::getenv("SM64DS_BATTLE_NO_SPREAD")) return;
    if (!bt_player(0)) { g_bt_seen_at = 0; return; }
    if (!g_bt_seen_at) { g_bt_seen_at = g_frames; return; }
    if (g_frames < g_bt_seen_at + 4) return;
    if (g_vs_pool_n <= 0) vs_pool_build();
    if (g_vs_pool_n <= 0) return;
    g_bt_placed = true;
    int32_t spot[4][3]; bool have[4];
    bt_pick_starts(spot, have);
    for (int k = 0; k < bt_n() && k < 4; ++k) {
        uint8_t *p = static_cast<uint8_t *>(bt_player(k));
        if (!p || !have[k]) continue;
        int fy = spot[k][1];
        if (!sm64ds_ground_y(spot[k][0], spot[k][1], spot[k][2], p, &fy) || spot[k][1] - fy > (600 << 12)) fy = spot[k][1];
        int32_t *pos = reinterpret_cast<int32_t *>(p + 0x5c);
        pos[0] = spot[k][0]; pos[1] = fy; pos[2] = spot[k][2];
        std::memcpy(p + 0x53c, pos, 12);   // (mSpawnPos)
        *reinterpret_cast<int32_t *>(p + 0x98) = 0; *reinterpret_cast<int32_t *>(p + 0xa8) = 0;   // (mHorzSpeed, mVertSpeed)
        const int16_t yaw = static_cast<int16_t>(std::lround(std::atan2(-double(spot[k][0]), -double(spot[k][2])) * (32768.0 / 3.14159265358979)));
        *reinterpret_cast<int16_t *>(p + 0x8e) = yaw;   // (facing the middle)
        *reinterpret_cast<int16_t *>(p + 0x94) = yaw;
        bt_cam_behind(k, p);
        if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
            std::fprintf(stderr, "battle %llu: player %d starts at %d %d %d\n", (unsigned long long)g_frames, k + 1, pos[0] >> 12, pos[1] >> 12, pos[2] >> 12);
    }
}
// a new Battle level (Play Again, another course): the last match's spots (respawns, items -- that course's places) and its
// "started" cleared, so battle_step sets the new one up as the first (a second game went to a white or black screen)
static void bt_new_match() {
    g_vs_pool_n = 0;
    for (int k = 0; k < 4; ++k) { g_bt_wpn[k][1] = g_bt_wpn[k][2] = 0; g_bt_held[k][1] = g_bt_held[k][2] = false; g_bt_sel[k] = g_bt_eggn[k] = 0; g_bt_sel_at[k] = g_bt_dropped_at[k] = 0; g_bt_fire_at[k] = g_bt_blast_safe[k] = 0; }
    for (BtShot &s : g_bt_shots) s = BtShot{};
    for (BtToken &k : g_bt_tokens) k = BtToken{};
    for (BtAmmo &a : g_bt_ammo_drop) a = BtAmmo{};
    g_bt_ntok = 0;
    for (void *&k : g_bt_keep) k = nullptr;
    g_bt_kept = false;
    g_vs_time = -1;   // (the last match's clock: kept, the new match began at once -- before its countdown, its players placed after)
    g_bt_placed = false; g_bt_seen_at = 0;
    g_bt_started = false;
    g_bt_over = false;
    g_bt_timeup = false;
    g_bt_left = -1;
    for (int i = 0; i < 8; ++i) { g_bt_shell[i] = nullptr; g_bt_bounce[i] = nullptr; }
}
static void camyaw_trace();
static void battle_step() {
    camyaw_trace();
    if (!g_battle || gGameMode != 1) { g_bt_started = false; return; }
    bt_place_start();
    if (g_vs_time < 0) { g_bt_started = false; g_bt_over = false; return; }
    if (g_vs_pool_n <= 0) vs_pool_build();   // (the course's star spots -- the respawns' places; Star Search builds them as it goes)
    if (!g_bt_started) {   // (the match's clock started: everyone full, their lives)
        g_bt_started = true;
        g_bt_start_at = g_frames;
        g_bt_over = false;
        g_bt_out_n = 0;
        for (int k = 0; k < 4; ++k) { g_bt_ride_at[k] = 0; g_bt_hp[k] = 8; g_bt_lives[k] = g_battle_lives; g_bt_out[k] = false; g_bt_ko[k] = false; g_bt_hit_at[k] = 0; g_bt_eaten[k] = false; g_bt_entry[k] = false; g_bt_shield_until[k] = 0; g_bt_bubble[k] = false; }
        bt_trace("start, lives", -1);
        g_bt_final_ok = false;
        {   // (the time limit: by course, half as long again with five lives; or the menu's own)
            const int secs = g_battle_time == 0 ? bt_course(0) * (g_battle_lives >= 5 ? 3 : 2) / 2 : g_battle_time == 1 ? 120 : g_battle_time == 2 ? 180 : g_battle_time == 3 ? 300 : -1;
            g_bt_left = secs > 0 ? int64_t(secs) * 60 : -1;

            g_bt_timeup = false;
            g_bt_last_shown = -1;
            if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr) std::fprintf(stderr, "battle: time limit %d s\n", secs);
            if (const char *e = std::getenv("SM64DS_BATTLE_SECS")) g_bt_left = int64_t(std::atoi(e)) * 60;   // (test runs)
            g_bt_total = g_bt_left; g_bt_rush_at = 0; g_bt_burst = false;   // (the match's length, for the final rush)
        }
        for (int k = 0; k < bt_n() && k < 4; ++k)   // (where each starts: the slide's portal sends them back there)
            if (const uint8_t *p = static_cast<const uint8_t *>(bt_player(k))) std::memcpy(g_bt_home[k], p + 0x5c, sizeof g_bt_home[k]);
        // ("people spawning at different places in the map" -- each drops in at its own spot, the one farthest
        //  from those placed before it: the VS respawn's drop, with its camera, free of charge)
        extern int8_t gCurrentSublevel;
        if (!g_bt_placed && g_vs_pool_n > 0 && gCurrentSublevel != 29 && !std::getenv("SM64DS_BATTLE_NO_SPREAD")) {   // (the slide: all from the top)
            int32_t spot[4][3]; bool have[4];   // (not placed as the level came in: the VS respawn's drop there instead)
            bt_pick_starts(spot, have);
            for (int k = 0; k < bt_n() && k < 4; ++k) {
                uint8_t *p = static_cast<uint8_t *>(bt_player(k));
                if (!p || !have[k]) continue;
                std::memcpy(p + 0x53c, spot[k], sizeof spot[k]);
                g_bt_entry[k] = true;
                *reinterpret_cast<uint16_t *>(p + 0x6ce) |= 0x80;
            }
        }
    }
    // (test runs: SM64DS_BATTLE_HIT="k:segments@frame;..." -- player k+1 hit for that much)
    for (const char *e = std::getenv("SM64DS_BATTLE_HIT"); e && *e; e = std::strchr(e, ';') ? std::strchr(e, ';') + 1 : "") {
        int k = 0, seg = 0; unsigned at = 0;
        if (std::sscanf(e, "%d:%d@%u", &k, &seg, &at) == 3 && g_frames == at) bt_damage(k, seg, "test");
    }
    for (int k = 0; k < bt_n() && k < 4; ++k) {
        uint8_t *p = static_cast<uint8_t *>(bt_player(k));
        if (!p) continue;
        if (_ZN7daPly_c9IsOnShellEv(p)) g_bt_ride_at[k] = g_frames;
        if (g_bt_camsnap[k]) {   // (its camera's saved state, behind it and above: where it looks, where it is, and last frame's)
            g_bt_camsnap[k] = false;
            bt_cam_behind(k, p);
        }
        if (g_bt_out[k]) {   // (out: hidden, parked high over its spawn, still)
            p[0x6f5] = 0;
            int32_t *pos = reinterpret_cast<int32_t *>(p + 0x5c);
            const int32_t *sp = reinterpret_cast<const int32_t *>(p + 0x53c);
            pos[0] = sp[0]; pos[1] = sp[1] + (6000 << 12); pos[2] = sp[2];
            reinterpret_cast<int32_t *>(p + 0x98)[0] = 0; reinterpret_cast<int32_t *>(p + 0xa8)[0] = 0;
            continue;
        }
        bt_slide_portal(k, p);
        // (down: the game's own fall and lying on the floor (St_DeadHit: in VS it never ends the course -- the meter's health
        //  stays full), a hit's own state first; then the VS respawn -- St_Respawn_Init via mStateFlags 0x80)
        if (g_bt_ko[k] && g_frames >= g_bt_ko_at[k] + 20 && !_ZN7daPly_c7IsStateERNS_5StateE(p, data_ov002_0211010c) && g_frames < g_bt_ko_at[k] + 40) {
            p[0x6e3] = 0;   // (mStateStep: the fall forward)
            _ZN7daPly_c11ChangeStateERNS_5StateE(p, data_ov002_0211010c);
        }
        if (g_bt_ko[k] && g_frames >= g_bt_ko_at[k] + 390) *reinterpret_cast<uint16_t *>(p + 0x6ce) |= 0x80;   // (6.5 s down -- the fall finished, then lying still a while)
        // (back in: protected a few seconds -- the game's own after-hit timer (no hurt, the model flickering) kept up, and
        //  the host's gold glow round them (HiresPresent::coop_bubble bits 8-11))
        if (g_bt_bubble[k]) {   // (floating down in its bubble: slowly; just above the floor -- or on it, or after a while -- it pops)
            int32_t &vs = reinterpret_cast<int32_t *>(p + 0xa8)[0];   // (mVertSpeed)
            if (vs < -(11 << 12)) vs = -(11 << 12);   // (about three seconds down)
            const int32_t y = reinterpret_cast<const int32_t *>(p + 0x5c)[1], gy = *reinterpret_cast<const int32_t *>(p + 0x648);   // (mProbedGroundY)
            const bool near = gy != static_cast<int32_t>(0x80000000) && y - gy < (70 << 12);
            if ((g_frames > g_bt_bubble_at[k] + 40 && (near || !p[0x6de])) || g_frames > g_bt_bubble_at[k] + 420) {
                g_bt_bubble[k] = false;
                g_bt_shield_until[k] = g_frames + 150;
                func_02012790(0x96);   // (a pop, as co-op's bubbles)
                bt_trace("bubble popped,", k);
            }
        }
        // (by twos: held at one number its flicker stuck, shown or hidden by where in the step a picture was drawn)
        if (uint16_t &t = *reinterpret_cast<uint16_t *>(p + 0x6a0); g_bt_shield_until[k] > g_frames && t < 4) t += t < 2 ? 4 : 2;
    }
}

// battle.h's forwarders and writable reference
namespace rt {
void battle_step() { ::battle_step(); }
void bt_new_match() { ::bt_new_match(); }
const bool &g_stage_gone = ::g_stage_gone;
}
