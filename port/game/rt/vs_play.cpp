// VS's play: the arena's Bob-ombs and shells, its rim, the stars (where they can appear, their order, the Super Star,
// their map markers), an adventure map's mission stars, Yoshi's tongue and stealing stars.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "runtime.h"
#include "vs_flow.h"   // (vs_flow's views and writable references: rt/vs_flow.cpp
#include "vs_play.h"
#include "battle.h"   // (bt_new_match: rt/battle.cpp

// (declared as game_rt.cpp declares them)
struct Vector3;
struct Vector3_16;
struct sm64ds_Vector3 { int32_t x, y, z; };
struct dActor_c { bool DetectRaycastClsn(Vector3 &start, Vector3 &end, bool storeHitPos);   // (uses no member)
                  static dActor_c *Spawn(unsigned int, unsigned int, const Vector3 &, const Vector3_16 *, signed char, short);
                  static dActor_c *FindWithActorID(unsigned int, dActor_c *);
                  static dActor_c *Next(const dActor_c *); };
extern "C" uint8_t gGameMode;
extern "C" int8_t gCurrentSublevel;
extern "C" int _ZN7daPly_c9IsOnShellEv(void *self);   // daPly_c::IsOnShell (2419)
static void vs_mission_stars();       // (1082)
extern "C" int sm64ds_vs_mission(void);   // (1083)
using rt::g_frames;   // core's clock (read-only)
using rt::g_battle; using rt::g_vs_time; using rt::g_vs_rules;   // vs_flow's mode, clock and rules (read-only)
using rt::g_vs_level_over;   // vs_flow's: the writable reference
using rt::bt_new_match;      // battle's
// Bowser's arena's Bob-ombs (vs_bombs_step): their three files -- ov002's model, the walk and carry animations -- loaded
// once as the stage starts and held till it goes. A Bob-omb's first load of them stopped the game when made between
// the game's steps (the file read wants the game's own thread); with them held, a Bob-omb made then only counts on them.
struct SharedFilePtr { uint16_t fileID; uint8_t numRefs; void *filePtr; void Release(); };
struct dExtFrameCtrl_c { static char *LoadFile(SharedFilePtr &ptr); };
struct dExtSimpleModel_c { static void *LoadFile(SharedFilePtr &ptr); };
extern SharedFilePtr data_ov002_0210d9e0, gBmbWalkAnimFile, gBmbCarryAnimFile;
extern SharedFilePtr *data_ov102_0214d70c[];   // (the Koopa shell's two models: 0 the green one you ride)
static bool g_vs_bomb_files;
static void vs_bomb_files(bool hold) {
    if (hold == g_vs_bomb_files) return;
    g_vs_bomb_files = hold;
    if (hold) {
        dExtSimpleModel_c::LoadFile(data_ov002_0210d9e0);
        dExtFrameCtrl_c::LoadFile(gBmbWalkAnimFile);
        dExtFrameCtrl_c::LoadFile(gBmbCarryAnimFile);
        dExtSimpleModel_c::LoadFile(*data_ov102_0214d70c[0]);
        dExtSimpleModel_c::LoadFile(*data_ov102_0214d70c[1]);   // (the red shell too: Battle's sky drops)
    } else {
        data_ov002_0210d9e0.Release();
        gBmbWalkAnimFile.Release();
        gBmbCarryAnimFile.Release();
        data_ov102_0214d70c[0]->Release();
        data_ov102_0214d70c[1]->Release();
    }
}
extern "C" uint8_t *data_0209f344;
extern "C" uint8_t data_0209f208;
static uint8_t g_vs_order[256];
static VsSpot g_vs_pool[24];
static int g_vs_pool_n, g_vs_last_turn = -1, g_vs_recent[4] = {-1, -1, -1, -1}, g_vs_slide_at = -1;
static bool g_vs_on, g_vs_pool_ready;
static uint32_t g_vs_rng;
static int g_vs_super_turn = -1;
static void *g_vs_super_star;
static uint64_t g_vs_super_at;
static bool g_vs_super_done;
static uint32_t vs_rand() { g_vs_rng = g_vs_rng * 1664525u + 1013904223u; return g_vs_rng >> 8; }
extern "C" void sm64ds_vs_stars_init(void) {
    extern unsigned char gGameMode;
    extern int8_t gCurrentSublevel;
    g_vs_on = g_vs_rules && gGameMode == 1 && gCurrentSublevel != 29;   // (the slide: as it is -- its five out at once)
    if (g_battle && gGameMode == 1) {   // VS Battle: no stars at all -- an order naming no spot (ids 0-4), so no
        // marker ever shows its star, nor a Goomba carries one
        static uint8_t none[256];
        std::memset(none, 0xff, sizeof none);
        data_0209f344 = none;
        g_vs_on = false;
        g_vs_pool_ready = false; g_vs_last_turn = -1; g_vs_super_turn = -1; g_vs_super_star = nullptr; g_vs_super_done = true;
        bt_new_match();
        if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr) std::fprintf(stderr, "battle: no stars (sublevel %d)\n", gCurrentSublevel);
        vs_mission_stars();   // (an adventure map's caps, Bob-ombs, blocks -- its stars' spots kept for the respawns, none shown)
        return;
    }
    g_vs_pool_ready = false; g_vs_last_turn = -1; g_vs_super_turn = -1; g_vs_super_star = nullptr; g_vs_super_done = false; g_vs_slide_at = -1;
    for (int &r : g_vs_recent) r = -1;
    vs_mission_stars();
    if (!g_vs_on) return;
    extern int data_0209e650;   // (the match's RNG, seeded the same on every linked console: the spots match on each)
    g_vs_rng = static_cast<uint32_t>(data_0209e650) ^ 0x5A17u;
    for (int t = 0; t < 256; ++t) g_vs_order[t] = static_cast<uint8_t>(t % 5);
    data_0209f344 = g_vs_order;
    if (static const bool tr = std::getenv("SM64DS_VS_STARS_TRACE") != nullptr; tr)
        std::fprintf(stderr, "vsstars: on (sublevel %d)\n", gCurrentSublevel);
}
static dActor_c *vs_find(unsigned id, int star) {   // a marker (180) or star (178) with that star id
    int guard = 0;
    for (dActor_c *a = dActor_c::Next(nullptr); a && guard < 4096; a = dActor_c::Next(a), ++guard) {
        const uint8_t *ab = reinterpret_cast<const uint8_t *>(a);
        if (*reinterpret_cast<const uint16_t *>(ab + 0xc) != id) continue;
        const int sid = id == 178 ? ab[0x49d] : ab[0x1d9];
        if (sid != star) continue;
        if (id == 178 && *reinterpret_cast<const int32_t *>(ab + 0x444) != 9) continue;   // (a marker's star, not one knocked loose)
        return a;
    }
    return nullptr;
}
static void vs_pool_build() {
    extern int8_t gCurrentSublevel;
    g_vs_pool_n = 0;
    if (g_battle && gCurrentSublevel == 29) {   // Battle on the slide (no star spots there): places for its items -- the top,
        // the first slope, the flat stretch half way, the turns, the long run lower down, the room at the bottom (250 over
        // the floor, as the DS's own float). Respawns stay at the top (bt_spot)
        static const VsSpot kSlide[9] = {{4000, 6250, -5000}, {5000, 6250, -6500}, {0, 5550, -5750}, {-1750, 2970, 2250}, {-6250, 3835, -500},
                                          {3000, -350, 6250}, {1750, -1200, 0}, {-6750, -4230, 4750}, {-5750, -4230, 4750}};
        for (const VsSpot &e : kSlide) g_vs_pool[g_vs_pool_n++] = {e.x << 12, e.y << 12, e.z << 12};
        g_vs_pool_ready = true;
        return;
    }
    int found = 0;
    for (int k = 0; k < 5; ++k)
        if (const dActor_c *m = vs_find(180, k)) {
            ++found;
            const int32_t *mp = reinterpret_cast<const int32_t *>(reinterpret_cast<const uint8_t *>(m) + 0x5c);
            bool dup = false;   // (two of a course's markers can share a spot -- Sunshine Isles, Battle Fort: one spot)
            for (int i = 0; i < g_vs_pool_n; ++i)
                dup |= std::abs(g_vs_pool[i].x - mp[0]) < (100 << 12) && std::abs(g_vs_pool[i].z - mp[2]) < (100 << 12) && std::abs(g_vs_pool[i].y - mp[1]) < (100 << 12);
            if (!dup) g_vs_pool[g_vs_pool_n++] = {mp[0], mp[1], mp[2]};
        }
    // (not all there yet: next step -- but in Battle, with the course forced by SM64DS_VS_LEVEL (test runs), the DS's own
    //  VS courses bring out only the one that's up, so there their extra spots below are the places, with whichever
    //  marker is out; picked on the course select all five are there)
    if (found < 5 && !(g_battle && (gCurrentSublevel == 51 || gCurrentSublevel == 42 || gCurrentSublevel == 43))) { g_vs_pool_n = 0; return; }
    if (gCurrentSublevel == 51) {   // Castle Grounds: nine (ground + 250, as the DS's own float)
        static const VsSpot kExtra[10] = {{-3705, -249, -640}, {3560, -249, -1228}, {-39, 1211, 1017}, {-975, 634, 4918}, {1959, 341, 4170},
                                         {4972, 823, -2882}, {-4095, 504, 3942}, {-5850, 621, -640}, {-2925, 683, 2090}, {-39, -249, 1250}};   // (the last: under the front bridge)
        for (const VsSpot &e : kExtra) g_vs_pool[g_vs_pool_n++] = {e.x << 12, e.y << 12, e.z << 12};
    }
    if (gCurrentSublevel == 6 && sm64ds_vs_mission()) {   // Bob-omb Battlefield as a VS course (the play side of the fence gap only)
        static const VsSpot kExtra[7] = {{-5300, 250, 4300}, {-5250, 1199, 1700}, {-2250, 1000, 1000}, {2500, 1000, 6500},
                                         {5250, 1750, 4500}, {1625, 814, 4500}, {-600, 1000, 1600}};
        for (const VsSpot &e : kExtra) g_vs_pool[g_vs_pool_n++] = {e.x << 12, e.y << 12, e.z << 12};
    }
    if (gCurrentSublevel == 3 && sm64ds_vs_mission()) {   // the castle courtyard: three high (a triple jump or a wall kick), one in the
        // bricks by the grate (Wario's to break), the gardens' corners, the left garden's near side
        static const VsSpot kExtra[8] = {{-3250, 650, -1000}, {3250, 650, -1800}, {-1000, 650, -3300}, {1000, 650, -600},
                                         {3300, 100, -2600}, {-2700, 50, -3100}, {2700, 50, -700}, {-1900, 50, -1000}};
        for (const VsSpot &e : kExtra) g_vs_pool[g_vs_pool_n++] = {e.x << 12, e.y << 12, e.z << 12};
    }
    if (gCurrentSublevel == 7 && sm64ds_vs_mission()) {   // Whomp's Fortress: over the falling bridge (it drops under you), its end,
        // up the Thwomp ramp, by the cannon, the back right, the ice floor's far side -- and against the new fence:
        // reached as in the adventure (the Thwomp ramp, the falling bridge, the wooden plank to the right wall top, along the
        // revolving plank -- held still -- to its pivot), then a big jump from the pivot at the fence; the wall bounces you
        // down into the gravel pit. (Jumps traced: at the fence 2300-2500 high by their timing; the star's touch 80 x 160)
        static const VsSpot kExtra[7] = {{1750, 2700, 1600}, {1800, 2750, 2600}, {2600, 1700, 1200}, {-1800, 1250, 3200},
                                         {3000, 350, -4400}, {1000, 1150, 2600}, {-920, 2440, 2250}};
        for (const VsSpot &e : kExtra) g_vs_pool[g_vs_pool_n++] = {e.x << 12, e.y << 12, e.z << 12};
    }
    if (gCurrentSublevel == 36 && sm64ds_vs_mission()) {   // Bowser's arena: three high over the floor (a triple jump), the middle
        // included; four out near the edge, by the spike mines (a bomb's blast, or a push, and you're off)
        static const VsSpot kExtra[8] = {{0, 950, 0}, {1700, 950, -1700}, {-1700, 950, 1700}, {-1700, 550, -1700},
                                         {1700, 550, 1700}, {2500, 550, 0}, {-2500, 550, 0}, {0, 550, 2500}};
        for (const VsSpot &e : kExtra) g_vs_pool[g_vs_pool_n++] = {e.x << 12, e.y << 12, e.z << 12};
    }
    if (gCurrentSublevel == 13 && sm64ds_vs_mission()) {   // Hazy Maze Cave: the cavern floor all round, the gas maze's far side
        static const VsSpot kExtra[6] = {{3000, 250, 3000}, {4500, 250, 6000}, {1500, 250, 5500}, {6000, 250, 5000},
                                         {5000, -750, -1500}, {3500, 250, 7000}};
        for (const VsSpot &e : kExtra) g_vs_pool[g_vs_pool_n++] = {e.x << 12, e.y << 12, e.z << 12};
    }
    if (gCurrentSublevel == 43) {   // Sunshine Isles: rocks, beaches, the shallows, the far sea, above the big palm
        static const VsSpot kExtra[9] = {{1268, 950, -3424}, {2270, 425, -3297}, {-1746, 379, -4028}, {-316, 417, 21}, {714, 573, -1169},
                                         {1587, 250, 1211}, {-5556, 250, 417}, {5556, 250, -2599}, {-827, 1914, -2169}};
        for (const VsSpot &e : kExtra) g_vs_pool[g_vs_pool_n++] = {e.x << 12, e.y << 12, e.z << 12};
    }
    if (gCurrentSublevel == 42) {   // Battle Fort: wall tops, rooms, the ramp, the block, on and under the ramp (the umbrella has the DS's own)
        static const VsSpot kExtra[9] = {{1106, 650, -2546}, {1202, 649, -1776}, {-1876, 250, 1783}, {2549, 618, -140}, {1106, 650, 2746},
                                         {-1010, 1550, -1102}, {-962, 650, 436}, {-1876, 250, 51}, {-1300, 650, -800}};
        for (const VsSpot &e : kExtra) g_vs_pool[g_vs_pool_n++] = {e.x << 12, e.y << 12, e.z << 12};
    }
    if (gCurrentSublevel == 29)   // the slide: downhill, its spots from the top down
        std::sort(g_vs_pool, g_vs_pool + g_vs_pool_n, [](const VsSpot &a, const VsSpot &b) { return a.y > b.y; });
    g_vs_pool_ready = true;
    if (static const bool tr = std::getenv("SM64DS_VS_STARS_TRACE") != nullptr; tr)
        for (int i = 0; i < g_vs_pool_n; ++i) std::fprintf(stderr, "vsstars: spot %d at %d %d %d\n", i, g_vs_pool[i].x >> 12, g_vs_pool[i].y >> 12, g_vs_pool[i].z >> 12);
}
static int vs_pick_spot() {
    extern int8_t gCurrentSublevel;
    if (gCurrentSublevel == 29) { g_vs_slide_at = (g_vs_slide_at + 1) % g_vs_pool_n; return g_vs_slide_at; }
    // (not one of the last few; the farthest-away half of the rest -- the next star well away from the last)
    const int last = g_vs_recent[0];
    int cand[24], n = 0;
    for (int i = 0; i < g_vs_pool_n; ++i) {
        bool recent = false;
        for (int r : g_vs_recent) recent |= r == i;
        if (!recent) cand[n++] = i;
    }
    if (!n) for (int i = 0; i < g_vs_pool_n; ++i) cand[n++] = i;
    if (last < 0) {   // (the match's first: not where everyone starts -- the courtyard's by the door hung in the opening cameras)
        extern void *gPlayers[];
        extern uint8_t gNumPlayers;
        auto near_player = [&](int i) {
            for (int p = 0; p < gNumPlayers && p < 4; ++p) {
                const uint8_t *pb = static_cast<const uint8_t *>(gPlayers[p]);
                if (!pb) continue;
                const int32_t *pp = reinterpret_cast<const int32_t *>(pb + 0x5c);
                const double dx = (g_vs_pool[i].x - pp[0]) / 4096.0, dz = (g_vs_pool[i].z - pp[2]) / 4096.0;
                if (dx * dx + dz * dz < 900.0 * 900.0) return true;
            }
            return false;
        };
        int m = 0;
        for (int j = 0; j < n; ++j) if (!near_player(cand[j])) std::swap(cand[m++], cand[j]);
        if (m) n = m;
    }
    if (last >= 0 && n > 2) {
        auto d2 = [&](int i) { const double dx = (g_vs_pool[i].x - g_vs_pool[last].x) / 4096.0, dz = (g_vs_pool[i].z - g_vs_pool[last].z) / 4096.0; return dx * dx + dz * dz; };
        std::sort(cand, cand + n, [&](int a, int b) { return d2(a) > d2(b); });
        n = (n + 1) / 2;
    }
    return cand[vs_rand() % static_cast<uint32_t>(n)];
}
static void vs_put(dActor_c *a, const VsSpot &s, bool star) {
    uint8_t *ab = reinterpret_cast<uint8_t *>(a);
    int32_t *pp = reinterpret_cast<int32_t *>(ab + 0x5c);
    pp[0] = s.x; pp[1] = s.y; pp[2] = s.z;
    if (star) { int32_t *h = reinterpret_cast<int32_t *>(ab + 0x454); h[0] = s.x; h[1] = s.y; h[2] = s.z; }   // (mHomePos: its way back)
    // (a marker's touch volume is placed once, at its start -- dCcAcPos_c::pos at 0xd4 + 0x34 -- not after: put it
    //  there too, 80 below as the game sets it)
    else { int32_t *cc = reinterpret_cast<int32_t *>(ab + 0xd4 + 0x34); cc[0] = s.x; cc[1] = s.y - 0x50000; cc[2] = s.z; }
}
// Bowser's arena: Bob-ombs to throw (throw bombs at each other) -- kept at four, a new one dropped in at one of
// eight spots round the middle every two seconds while fewer are about. The game's own Bob-omb (BOMBHEI, ov102 -- loaded
// for the arena, sm64ds_vs_ovl_load): it wanders, runs lit at whoever is near, and its blast hurts whoever it touches; Mario, Luigi and Wario
// pick it up and throw it, Yoshi swallows it (and spits it, or makes it an egg). Param 4: no coin left when it goes off.
static uint64_t g_vs_bomb_at;
static void vs_bombs_step() {
    extern int8_t gCurrentSublevel;
    if (g_battle || !sm64ds_vs_mission() || gCurrentSublevel != 36 || std::getenv("SM64DS_VS_NO_BOMBS")) return;   // (Battle: its own items)
    if (g_vs_time < 0) return;   // (the match's clock not going yet)
    int n = 0, guard = 0;
    for (dActor_c *a = dActor_c::Next(nullptr); a && guard < 4096; a = dActor_c::Next(a), ++guard)
        n += *reinterpret_cast<const uint16_t *>(reinterpret_cast<const uint8_t *>(a) + 0xc) == 206;
    static const int kMax = std::getenv("SM64DS_VS_BOMBS") ? std::atoi(std::getenv("SM64DS_VS_BOMBS")) : 4;
    if (n >= kMax || g_frames < g_vs_bomb_at) return;
    static const int32_t kDrop[8][2] = {{0, 1100}, {780, 780}, {1100, 0}, {780, -780}, {0, -1100}, {-780, -780}, {-1100, 0}, {-780, 780}};
    const auto &d = kDrop[vs_rand() % 8u];
    const sm64ds_Vector3 v{d[0] << 12, 900 << 12, d[1] << 12};
    if (!g_vs_bomb_files) return;   // (its files not held: vs_bomb_files)
    const bool made = dActor_c::Spawn(206, 4u, reinterpret_cast<const Vector3 &>(v), nullptr, 0, -1) != nullptr;
    g_vs_bomb_at = g_frames + 60;
    if (static const bool tr = std::getenv("SM64DS_VS_STARS_TRACE") != nullptr; tr)
        std::fprintf(stderr, "vsbombs %llu: %d about, one %s at %d %d\n", (unsigned long long)g_frames, n, made ? "dropped" : "NOT made", d[0], d[1]);
}
// ... and green Koopa shells falling out of the sky ("green shells to ride around on and knock the other players
// over"): two about, a new one every eight seconds while fewer, at one of eight spots between the Bob-ombs' ring and the
// stars'. The game's own (SHELL, ov102): jump on to ride it into people, kick it, or as Yoshi swallow it and spit it.
static uint64_t g_vs_shell_at;
static void vs_shells_step() {
    extern int8_t gCurrentSublevel;
    if (g_battle || !sm64ds_vs_mission() || gCurrentSublevel != 36 || !g_vs_bomb_files || std::getenv("SM64DS_VS_NO_SHELLS")) return;
    if (g_vs_time < 0) return;
    if (!g_vs_shell_at) g_vs_shell_at = g_frames + 240;   // (the first a few seconds in)
    int n = 0, guard = 0;
    for (dActor_c *a = dActor_c::Next(nullptr); a && guard < 4096; a = dActor_c::Next(a), ++guard)
        n += *reinterpret_cast<const uint16_t *>(reinterpret_cast<const uint8_t *>(a) + 0xc) == 285;
    if (n >= 2 || g_frames < g_vs_shell_at) return;
    static const int32_t kDrop[8][2] = {{600, 1500}, {1500, 600}, {1500, -600}, {600, -1500}, {-600, -1500}, {-1500, -600}, {-1500, 600}, {-600, 1500}};
    const auto &d = kDrop[vs_rand() % 8u];
    const sm64ds_Vector3 v{d[0] << 12, 1800 << 12, d[1] << 12};
    const bool made = dActor_c::Spawn(285, 0u, reinterpret_cast<const Vector3 &>(v), nullptr, 0, -1) != nullptr;
    g_vs_shell_at = g_frames + 480;
    if (static const bool tr = std::getenv("SM64DS_VS_STARS_TRACE") != nullptr; tr)
        std::fprintf(stderr, "vsshells %llu: %d about, one %s at %d %d\n", (unsigned long long)g_frames, n, made ? "dropped" : "NOT made", d[0], d[1]);
}
// ... and Yoshi spits a swallowed Bob-omb (the daBmb_c::OnYoshiTryEat hostfix): 1 there
extern "C" int sm64ds_battle_on(void);
extern "C" int sm64ds_vs_spit_bombs(void) {   // (VS Battle: 6, as a shell -- spat with A, swallowed into an egg if held; the arena's Star Search 1)
    extern int8_t gCurrentSublevel;
    if (sm64ds_battle_on()) return 6;
    return sm64ds_vs_mission() && gCurrentSublevel == 36 ? 1 : 0;
}
// ... and a shell's rider knocks over whoever they ride into (ride around on and knock the other players over):
// the game's shell hurts players only once sliding (kicked, or spat by Yoshi), and riding into one just ended the ride --
// now the one ridden into is hurt as a sliding shell hurts them (daPly_c::Hurt: knocked back, a star dropped)
extern "C" int _ZN7daPly_c4HurtERK7Vector3jihhh(void *self, const void *pos, unsigned damage, int knock, unsigned a, unsigned b, unsigned c);   // daPly_c::Hurt
static void vs_shell_ride_step() {
    extern int8_t gCurrentSublevel;
    extern void *gPlayers[];
    extern uint8_t gNumPlayers;
    if (!sm64ds_vs_mission() || gCurrentSublevel != 36) return;
    const int np = gNumPlayers < 4 ? gNumPlayers : 4;
    for (int i = 0; i < np; ++i) {
        uint8_t *rider = static_cast<uint8_t *>(gPlayers[i]);
        if (!rider || !_ZN7daPly_c9IsOnShellEv(rider)) continue;
        const int32_t *rp = reinterpret_cast<const int32_t *>(rider + 0x5c);
        for (int j = 0; j < np; ++j) {
            uint8_t *o = static_cast<uint8_t *>(gPlayers[j]);
            if (j == i || !o) continue;
            const int32_t *op = reinterpret_cast<const int32_t *>(o + 0x5c);
            const double dx = (op[0] - rp[0]) / 4096.0, dy = (op[1] - rp[1]) / 4096.0, dz = (op[2] - rp[2]) / 4096.0;
            if (dx * dx + dz * dz > 140.0 * 140.0 || dy < -100 || dy > 160) continue;
            if (*reinterpret_cast<const uint16_t *>(o + 0x6a0) || o[0x708]) continue;   // (mInvincibleTimer, mIsTakingDamage: already hit)
            _ZN7daPly_c4HurtERK7Vector3jihhh(o, rp, 1, 0xc000, 1, 0, 1);
            if (static const bool tr = std::getenv("SM64DS_VS_STARS_TRACE") != nullptr; tr)
                std::fprintf(stderr, "vsshells %llu: player %d on a shell knocked player %d over\n", (unsigned long long)g_frames, i + 1, j + 1);
        }
    }
}
// ... and its stars kept on it: a star out of its marker (or knocked out of a player) hops away from whoever is nearest
// (the DS's VS rule) -- on the open ring that was nearly always off the edge. Hopping outward past 2500 from the middle,
// it turns back in, as off a wall; players still fall.
static void vs_arena_rim_step() {
    extern int8_t gCurrentSublevel;
    if (!sm64ds_vs_mission() || gCurrentSublevel != 36) return;
    int guard = 0;
    for (dActor_c *a = dActor_c::Next(nullptr); a && guard < 4096; a = dActor_c::Next(a), ++guard) {
        uint8_t *ab = reinterpret_cast<uint8_t *>(a);
        if (*reinterpret_cast<const uint16_t *>(ab + 0xc) != 178 || *reinterpret_cast<const int32_t *>(ab + 0x440) != 8) continue;   // (a star bouncing)
        const int32_t *pp = reinterpret_cast<const int32_t *>(ab + 0x5c);
        const double x = pp[0] / 4096.0, z = pp[2] / 4096.0;
        if (x * x + z * z < 2500.0 * 2500.0) continue;
        int16_t *heading = reinterpret_cast<int16_t *>(ab + 0x94);   // (mPrevAngleY: 0 is +z, 0x4000 +x)
        const double h = *heading * (3.14159265358979 / 32768.0);
        if (std::sin(h) * x + std::cos(h) * z <= 0) continue;   // (already heading in)
        *heading = static_cast<int16_t>(std::lround(std::atan2(-x, -z) * (32768.0 / 3.14159265358979)));
        if (static const bool tr = std::getenv("SM64DS_VS_STARS_TRACE") != nullptr; tr)
            std::fprintf(stderr, "vsstars %llu: a star at the rim (%d %d) turned back in\n", (unsigned long long)g_frames, (int)x, (int)z);
    }
}
static int g_vs_cur_spot = -1;
static void vs_stars_step() {
    extern unsigned char gGameMode;
    if (!g_vs_on || gGameMode != 1 || data_0209f344 != g_vs_order) return;
    if (!g_vs_pool_ready) { vs_pool_build(); if (!g_vs_pool_ready) return; }
    const int t = data_0209f208;
    // the Super Star: once the clock shows 5, the star that's up (or the next to come)
    if (g_vs_super_turn < 0 && g_vs_time >= 0 && g_vs_time <= 5 && !std::getenv("SM64DS_VS_NO_SUPER")) {
        g_vs_super_turn = t;
        if (static const bool tr = std::getenv("SM64DS_VS_STARS_TRACE") != nullptr; tr) std::fprintf(stderr, "vsstars %llu: super star time, turn %d\n", (unsigned long long)g_frames, t);
    }
    if (g_vs_super_turn >= 0 && t > g_vs_super_turn) {   // (taken: the last star -- no more)
        g_vs_super_done = true;
        g_vs_super_star = nullptr;
        for (int i = t; i < 256; ++i) g_vs_order[i] = 0xF;
        return;
    }
    if (t != g_vs_last_turn) {   // a new turn: that id's marker and star to the next spot
        g_vs_last_turn = t;
        const int k = g_vs_order[t];
        const int spot = vs_pick_spot();
        for (int i = 3; i > 0; --i) g_vs_recent[i] = g_vs_recent[i - 1];
        g_vs_recent[0] = spot;
        g_vs_cur_spot = spot;
        dActor_c *m = vs_find(180, k);
        if (m) vs_put(m, g_vs_pool[spot], false);
        dActor_c *st = vs_find(178, k);
        if (st) vs_put(st, g_vs_pool[spot], true);
        else {
            const sm64ds_Vector3 v{g_vs_pool[spot].x, g_vs_pool[spot].y, g_vs_pool[spot].z};
            dActor_c::Spawn(178, 0x30u | static_cast<unsigned>(k), reinterpret_cast<const Vector3 &>(v), nullptr, 0, -1);
        }
        if (static const bool tr = std::getenv("SM64DS_VS_STARS_TRACE") != nullptr; tr)
            std::fprintf(stderr, "vsstars %llu: turn %d id %d spot %d at %d %d %d (%s)\n", (unsigned long long)g_frames, t, k, spot, g_vs_pool[spot].x >> 12,
                         g_vs_pool[spot].y >> 12, g_vs_pool[spot].z >> 12, st ? "moved" : "made");
    }
    if (g_vs_super_turn >= 0 && !g_vs_super_star) {
        g_vs_super_star = vs_find(178, g_vs_order[t]);
        if (g_vs_super_star) g_vs_super_at = g_frames;
    }
}
// the Super Star's marker on the map (dMap_c::Render, each star marker it draws): its place there (bottom screen's
// pixels), and when it was last drawn
extern "C" dActor_c *STAR_MARKERS[12];
static int g_vs_super_map[2];
static uint64_t g_vs_super_map_at;
extern "C" void sm64ds_vs_super_map(int i, int x, int y) {
    if (i < 0 || i > 11 || !g_vs_super_star || static_cast<void *>(STAR_MARKERS[i]) != g_vs_super_star) return;
    g_vs_super_map[0] = x; g_vs_super_map[1] = y; g_vs_super_map_at = g_frames;
}
// a star collected: 3 for the Super Star, else 1
// VS on an adventure map (Bob-omb Battlefield etc. as VS courses): chosen on the course select past the DS's
// four (g_vs_level_over), or the test switch SM64DS_VS_LEVEL=sublevel: the match loads that level instead
static bool g_hall_leaving;   // the hall left for a stage of the adventure (or an adventure map as a VS course): its overlay unloaded with it (func_0201a614)
static int vs_level_over() {
    if (const char *e = std::getenv("SM64DS_VS_LEVEL")) return std::atoi(e);
    return g_vs_level_over;
}
EXPORT("game_vs_level") void game_vs_level(int32_t sublevel) { g_vs_level_over = sublevel; }
extern "C" int sm64ds_vs_level(int level) {
    if (level < 0) return vs_level_over() >= 0 ? 1 : -1;   // (asked: is another level set?)
    if (vs_level_over() >= 0) {
        std::fprintf(stderr, "vslevel: %d instead of %d\n", vs_level_over(), level);
        g_hall_leaving = true;   // (the hall's overlay 75 let go as it goes, as for the co-op start: an adventure map's overlay needs its room)
        return vs_level_over();
    }
    return level;
}
// ... and VS's stars in place of its own: five markers and their stars (ids 0-4) at its first five spots
struct VsSpot;
static const int32_t kBobStars[5][3] = {{-4300, 250, 5200}, {-4000, 1000, 1600}, {-500, 250, 3200}, {800, 1000, 5600}, {4300, 1161, 3500}};
// the castle courtyard (small, "likely be chaos (in a good way)"): over the fountain, each garden, the top path, the
// path by the door -- heights from the stage's own floor (gardens -200, paths 0, the fountain's middle 200), stars 250 over it
static const int32_t kCourtyardStars[5][3] = {{0, 450, -1750}, {-2250, 50, -1750}, {2250, 50, -1750}, {0, 250, -3300}, {0, 250, -500}};
// ... and the caps the DS's VS courses have (the three caps around the map): two each of Mario's, Luigi's
// and Wario's (OBJ_MARIO_CAP 269, param 0x004 / 0x104 / 0x204 as the VS courses' own -- type 4 waits where it is put,
// for a touch), on the ground (heights found by dropping a player there), spread over the play side
static const int32_t kBobCaps[6][4] = {{-4700, 0, 4700, 0}, {-3600, 750, 1300, 0},      // Mario: near the start; the terrace
                                       {-900, 0, 3500, 1}, {3900, 835, 3100, 1},        // Luigi: the middle field; the far rise
                                       {1200, 750, 5900, 2}, {-1900, 0, 700, 2}};       // Wario: the near rise; below the hill
// (the courtyard's: Mario's on the left walkway and in the right garden, Luigi's in the left garden and on the top path,
//  Wario's on the right walkway and the top path -- none by the door, where everyone starts)
static const int32_t kCourtyardCaps[6][4] = {{-3250, 0, -2000, 0}, {2500, -200, -2800, 0},
                                             {-2500, -190, -800, 1}, {1200, 0, -3300, 1},
                                             {3250, 0, -1200, 2}, {-1200, 0, -3300, 2}};
// Whomp's Fortress: the far right path, the ice floor, the gravel pit's foot, the top of the Thwomp ramp, the back (ground
// from drops: 250, 900, 1084, 2500, 375; stars 250 over it)
static const int32_t kWhompStars[5][3] = {{4400, 500, 1200}, {1000, 1150, 3200}, {-400, 1330, 2750}, {1700, 2750, -300}, {0, 625, -4400}};
static const int32_t kWhompCaps[6][4] = {{4400, 250, 3000, 0}, {-1800, 1000, 3400, 0},      // Mario: the right path; by the cannon
                                         {2400, 900, 2000, 1}, {3000, 100, -4400, 1},       // Luigi: the ice floor; the back right
                                         {1600, 2500, 2800, 2}, {-600, 375, -4200, 2}};     // Wario: the falling bridge's end; the back
// Bowser's arena (the Dark World's; "complete chaos ... throw bombs at each other"): a flat ring, floor 300, its
// edge 3080 out (the spike mines and lights on it) -- the stars round it 2000 out, the caps 1500 out between them
static const int32_t kArenaStars[5][3] = {{0, 550, -2000}, {1900, 550, -620}, {1180, 550, 1620}, {-1180, 550, 1620}, {-1900, 550, -620}};
static const int32_t kArenaCaps[6][4] = {{0, 300, 1500, 0}, {0, 300, -1500, 0}, {1300, 300, 750, 1}, {-1300, 300, -750, 1},
                                         {1300, 300, -750, 2}, {-1300, 300, 750, 2}};
// Hazy Maze Cave (the big cavern, floor 0, about 0..6500 by 2500..7500, the gas maze south of it, floor -900..-1000): the
// cavern's corners and middle, one in the gas (a star worth the gas)
static const int32_t kCaveStars[5][3] = {{1000, 250, 3000}, {5500, 250, 3500}, {5500, 250, 7000}, {2500, 250, 5000}, {3500, -700, -3000}};
static const int32_t kCaveCaps[6][4] = {{3000, 0, 3000, 0}, {4500, 0, 6000, 0}, {1500, 0, 5500, 1}, {6000, 0, 5000, 1},
                                        {2000, 0, 3500, 2}, {4000, 0, 4500, 2}};
static void vs_mission_stars() {
    if (!sm64ds_vs_mission()) return;
    const int32_t (*stars)[3] = gCurrentSublevel == 6 ? kBobStars : gCurrentSublevel == 3 ? kCourtyardStars : gCurrentSublevel == 7 ? kWhompStars :
                                gCurrentSublevel == 36 ? kArenaStars : gCurrentSublevel == 13 ? kCaveStars : nullptr;
    const int32_t (*caps)[4] = gCurrentSublevel == 6 ? kBobCaps : gCurrentSublevel == 3 ? kCourtyardCaps : gCurrentSublevel == 7 ? kWhompCaps :
                               gCurrentSublevel == 36 ? kArenaCaps : gCurrentSublevel == 13 ? kCaveCaps : nullptr;
    if (!stars) return;
    for (int k = 0; k < 5; ++k) {
        const sm64ds_Vector3 v{stars[k][0] << 12, stars[k][1] << 12, stars[k][2] << 12};
        dActor_c::Spawn(180, 0x10u | static_cast<unsigned>(k), reinterpret_cast<const Vector3 &>(v), nullptr, 0, -1);
        dActor_c::Spawn(178, 0x30u | static_cast<unsigned>(k), reinterpret_cast<const Vector3 &>(v), nullptr, 0, -1);
    }
    if (gCurrentSublevel == 36) {
        vs_bomb_files(true);   // (vs_bombs_step, vs_shells_step)
        g_vs_shell_at = 0;
        // three of the DS's VS ? blocks round the middle: a Feather each -- the Wing Cap --
        // back ten seconds after it pops; a jump's height up (the DS's own: Sunshine Isles' at 550)
        static const int32_t kBlocks[3][2] = {{0, 700}, {606, -350}, {-606, -350}};
        for (const auto &b : kBlocks) {
            const sm64ds_Vector3 v{b[0] << 12, static_cast<int32_t>(std::getenv("SM64DS_BLOCK_Y") ? std::atoi(std::getenv("SM64DS_BLOCK_Y")) : 600) << 12, b[1] << 12};
            dActor_c::Spawn(22, 0xffffu, reinterpret_cast<const Vector3 &>(v), nullptr, 0, -1);
        }
    }
    for (int i = 0; i < 6; ++i) {
        const auto &c = caps[i];
        const sm64ds_Vector3 v{c[0] << 12, c[1] << 12, c[2] << 12};
        dActor_c::Spawn(269, 0x1004u | static_cast<unsigned>(c[3]) << 8, reinterpret_cast<const Vector3 &>(v), nullptr, 0, -1);   // (0x1000: icon kind 1, on the map)
    }
}
// VS: Yoshi's tongue on another player (daPly_c::func_ov002_020d6998, the hostfix) -- 1 when handled here
extern "C" int sm64ds_vs_tongue(void *self, void *other, int self_param, int self_chr, int other_id, int other_param, int other_chr) {
    static const bool trace = std::getenv("SM64DS_TONGUE_TRACE") != nullptr;
    if (!other) {   // (the tongue out: self_param is what its collider touches, 0 nothing)
        if (trace) std::fprintf(stderr, "tongue %u: out, self %p chr %d touching %08x\n", (unsigned)g_frames, self, self_chr, (unsigned)self_param);
        return 0;
    }
    if (trace) std::fprintf(stderr, "tongue %u: self %p param %d chr %d -> other %p id %d param %d chr %d\n", (unsigned)g_frames, self, self_param, self_chr, other, other_id, other_param, other_chr);
    // (Yoshi can use his tongue move to steal a cap from another player) -- a Yoshi (param1 3) on a
    // player wearing a cap (param1 0-2, the cap's character): the steal; Yoshi on a Yoshi stays the game's own
    if (gGameMode != 1 || std::getenv("SM64DS_NO_CAP_STEAL")) return 0;
    if (sm64ds_battle_on()) return 0;   // (Battle, the tongue hurts a capped player instead -- the hostfix at the DS's spark)
    return self_param == 3 && other_id == 191 && other_param >= 0 && other_param <= 2 ? 1 : 0;
}
// ... the steal's own tests on the player losing the cap (the hostfix): not invincible, mega, vanished, hurt, out of control or
// holding something, the cap phase finished
extern "C" int sm64ds_vs_steal_ok(void *other, int invincible, int mega, int vanish, int hurt, int no_control, int holding, int cap_flags) {
    const int ok = invincible == 0 && mega == 0 && vanish == 0 && hurt == 0 && no_control == 0 && !holding && (cap_flags & 7) >= 5;
    if (static const bool trace = std::getenv("SM64DS_TONGUE_TRACE") != nullptr; trace)
        std::fprintf(stderr, "tongue %u: steal %s (invincible %d mega %d vanish %d hurt %d no-control %d holding %d cap flags %04x)\n", (unsigned)g_frames,
                     ok ? "ok" : "refused", invincible, mega, vanish, hurt, no_control, holding, cap_flags);
    (void)other;
    return ok;
}
// a star that's out fell out of the course (daStar_c::ReturnToHome, the hostfix): with VS's star rules, it's lost -- the
// turn ends unscored and the next star comes out at the next spot (vs_stars_step); the Super Star lost passes it on to that
// next star. 0: the DS's way (back in its box, same spot)
extern "C" int sm64ds_vs_star_lost(int id, const void *star) {
    extern uint8_t data_0209f208;
    if (!g_vs_on || id != data_0209f344[data_0209f208] || data_0209f344 != g_vs_order || g_vs_super_done) return 0;
    const bool super = star == g_vs_super_star;
    if (super) { g_vs_super_turn = data_0209f208 + 1; g_vs_super_star = nullptr; }
    if (static const bool tr = std::getenv("SM64DS_VS_STARS_TRACE") != nullptr; tr)
        std::fprintf(stderr, "vsstars %llu: star %d lost off the course (turn %d%s)\n", (unsigned long long)g_frames, id, data_0209f208, super ? ", the Super Star" : "");
    return 1;
}
extern "C" int sm64ds_vs_star_worth(const void *star) { return star && star == g_vs_super_star ? 3 : 1; }
// the host: the Super Star's place (view units: game / 8) and frames since it began, for its glow and the banner
EXPORT("game_vs_super") uint32_t game_vs_super(void) {
    static float out[7];
    if (!g_vs_super_star) return 0;
    out[4] = static_cast<float>(g_vs_super_map[0]); out[5] = static_cast<float>(g_vs_super_map[1]);
    out[6] = g_frames - g_vs_super_map_at <= 4 ? 1.0f : 0.0f;   // (its marker on the map, drawn just now)
    const int32_t *pp = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(g_vs_super_star) + 0x5c);
    out[0] = pp[0] / 32768.0f; out[1] = pp[1] / 32768.0f; out[2] = pp[2] / 32768.0f;
    out[3] = static_cast<float>(g_frames - g_vs_super_at);
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(out));
}

// vs_play.h's views, forwarders and writable references
namespace rt {
const VsSpot (&g_vs_pool)[24] = ::g_vs_pool;
int &g_vs_pool_n = ::g_vs_pool_n;
bool &g_hall_leaving = ::g_hall_leaving;
uint32_t vs_rand() { return ::vs_rand(); }
void vs_pool_build() { ::vs_pool_build(); }
dActor_c *vs_find(unsigned id, int star) { return ::vs_find(id, star); }
void vs_stars_step() { ::vs_stars_step(); }
void vs_bombs_step() { ::vs_bombs_step(); }
void vs_arena_rim_step() { ::vs_arena_rim_step(); }
void vs_shells_step() { ::vs_shells_step(); }
void vs_shell_ride_step() { ::vs_shell_ride_step(); }
void vs_bomb_files(bool hold) { ::vs_bomb_files(hold); }
int vs_level_over() { return ::vs_level_over(); }
}
