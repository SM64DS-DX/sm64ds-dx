// The co-op adventure: seats and lives, the start hall, the extra players' characters, bubbles, who shares which part
// of the screen, the group camera, messages, health meters, and each player's input (port_input).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <vector>

#include "../link.h"
#include "ntr/mmio.h"
#include "ntr/gx.h"
#include "runtime.h"
#include "native.h"
#include "touchless.h"
#include "vs_colours.h"
#include "vs_play.h"
#include "split_cam.h"
#include "split_view.h"
#include "camera.h"
#include "coop.h"

extern "C" uint8_t gLocalPlayerId;
int g_meter_frame_seen();
extern "C" void func_02012790(int sound);
struct Vector3;
struct Vector3_16;
struct sm64ds_Vector3 { int32_t x, y, z; };
struct dActor_c { bool DetectRaycastClsn(Vector3 &start, Vector3 &end, bool storeHitPos);   // (uses no member)
                  static dActor_c *Spawn(unsigned int, unsigned int, const Vector3 &, const Vector3_16 *, signed char, short);
                  static dActor_c *FindWithActorID(unsigned int, dActor_c *);
                  static dActor_c *Next(const dActor_c *); };
extern "C" uint8_t gGamePaused, data_0209f20c, gVsExitScreenActive;
extern "C" uint8_t data_0209f498[];   // (ControllerInput[4], 0x18 each)
extern "C" int8_t gCurrentSublevel;
extern void *gCamera;   // dCamera_c (d_camera.cpp)
extern "C" int32_t data_0209b3ec[12];      // the view matrix (Matrix4x3, 20.12 fixed point)
extern "C" short gNumCoins[];   // (C language linkage, as in game_rt.cpp: its first declaration there, at 753, is at
                                //  block scope in game_frame, an extern "C" function)
using rt::g_frames; using rt::g_view_pass; using rt::dScene_c_StartSceneFade;   // (core's, game_rt.cpp)
using rt::g_cam_n; using rt::g_cam_depth; using rt::g_cam_cur; using rt::g_cam_have; using rt::g_cam_save; using rt::cam_scene;   // (split_cam's)
using rt::g_cam_x_host; using rt::g_cam_y_host; using rt::g_swim_invert; using rt::g_cannon_invert; using rt::g_cam_indoors;   // (split_view's)
using rt::g_stick_x; using rt::g_stick_y; using rt::rw::g_cam_x; using rt::g_cam_y; using rt::cfrac; using rt::look_on_now;   // (camera's:and 8711 were coop's forward declarations of the last two)
using rt::g_vs_col; using rt::kVsIconRamp;   // (vs_colours')
using rt::g_hall_leaving;   // (vs_play's: the hall steps set it -- the writable reference
using rt::g_starsel_at; using rt::g_tl_clear_frame; using rt::g_tl_clear_quit;   // (touchless')
static uint32_t g_pies[4][4];
// Player i's port inputs: linked (VS, link modes 1 and 2), the ones in i's packet of this frame's
// set (port/game/link.cpp) -- every console steps every player alike; alone, this console's own for
// player one, nobody else's.
struct PortInput { int32_t sx, sy, cx, cy; bool swim_invert, cannon_invert; };
// ---- Co-op adventure (the VS split screen reused for the main game) ----------------
// Two to four players in one adventure on this Mac: the stage seats that many (sm64ds_coop_seat, at the stage's
// start: gNumPlayers), each from the entrance player 1 takes, side by side; player n's input comes from the host
// (game_coop_pad: the n-th controller), into the n-th input slot after the local copy fills them all with
// player 1's (sm64ds_coop_inputs) -- its buttons, its stick, its own camera's turn. 0/1: off (as the DS).
static int g_coop_n;
static uint16_t g_coop_keys[4];
static int32_t g_coop_sx[4], g_coop_sy[4], g_coop_cx[4], g_coop_cy[4];
extern "C" uint8_t gGameMode;
extern uint8_t gNumPlayers;
// the team (0/1 off); back: bit 0 the game is in the adventure (the team plays there only), bits 8.. players seated,
// bits 16-19 the players out of the course (coop_out_mask)
static uint32_t coop_out_mask();
static bool g_coop_ask;
extern "C" int _ZN8SaveData19IsCharacterUnlockedEj(unsigned);
extern "C" int sm64ds_coop_bubble(int k);
extern "C" int sm64ds_battle_shield(int k);
static bool coop_bubble_joining(int k);
static void coop_close_step();
// n: bits 0-7 the team, bit 8 one picture for everyone (the host's: the others steer by player 1's camera then);
// back bit 1: everyone close together (coop_close_step) -- the host may show one picture
static bool g_coop_shared, g_coop_close;
extern "C" int sm64ds_coop_n(void);
// Each player's own lives (lives shown per person with their correct player marker): player 1's are the
// game's (gNumLives), the others' here -- four on first joining, kept from course to course. A life someone earns
// (a 1-up touched, a Yoshi's cap, Mega kills: sm64ds_coop_life_by just before) is theirs.
static int8_t g_coop_lives[4];
static bool g_coop_lives_set[4];
static int g_life_by = -1;
static uint64_t g_life_by_at;
extern "C" void sm64ds_coop_life_by(const void *player) {
    if (!player || !sm64ds_coop_n()) return;
    g_life_by = static_cast<const uint8_t *>(player)[0x6d8];   // daPly_c::mPlayerNo
    g_life_by_at = g_frames;
}
void sm64ds_coop_life_by_cpp(const void *player) { sm64ds_coop_life_by(player); }
static int &coop_lives_of(int k) { static int scratch; extern int8_t gNumLives; scratch = k == 0 ? gNumLives : g_coop_lives[k & 3]; return scratch; }
static void coop_lives_set(int k, int v) {
    extern int8_t gNumLives;
    v = std::clamp(v, 0, 100);
    if (k == 0) gNumLives = static_cast<int8_t>(v); else g_coop_lives[k & 3] = static_cast<int8_t>(v);
}
static void coop_lives_seat(int k) { if (k >= 1 && k < 4 && !g_coop_lives_set[k]) { g_coop_lives[k] = 4; g_coop_lives_set[k] = true; } }
extern "C" int sm64ds_coop_give_lives(int delta) {
    const int k = g_life_by;
    const bool fresh = g_life_by_at + 1 >= g_frames;
    g_life_by = -1;
    if (!sm64ds_coop_n() || !fresh || k < 1 || k >= gNumPlayers) return 0;
    coop_lives_set(k, coop_lives_of(k) + delta);
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
        std::fprintf(stderr, "coop %llu: player %d's lives %+d -> %d\n", (unsigned long long)g_frames, k + 1, delta, coop_lives_of(k));
    return 1;
}
// Co-op menus : the star select is run by the player who took the team into the
// painting; the pause menu by whoever pressed Start (the host knows that one). The host drives player 1's input slot
// from that player's controller while the menu is up (game_coop's bits 4-7)
static int g_coop_entered_by;
extern "C" int sm64ds_coop_nearest(const void *actor);
static int g_coop_star_by;   // (who got the last star: the course-clear prompt is theirs)
extern "C" void sm64ds_coop_star_by(const void *p) {
    extern void *gPlayers[];
    g_coop_star_by = 0;
    for (int k = 0; k < 4; ++k) if (gPlayers[k] == p) g_coop_star_by = k;
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr && sm64ds_coop_n())
        std::fprintf(stderr, "coop %llu: the star got by player %d\n", (unsigned long long)g_frames, g_coop_star_by + 1);
}
extern "C" void sm64ds_coop_set_entered_by(int k) { g_coop_entered_by = k >= 0 && k < 4 ? k : 0; }   // (test runs: SM64DS_STARSEL_BY)
// A painting's player: the nearest, and once someone is through it (going) them alone. They fall behind the wall
// meanwhile, and once far enough down a teammate standing by was the nearer -- pulled through the wall too, and fell crying
// out (reported: player 2 into Bob-omb Battlefield, player 1's Mario "cried out as if he had been killed")
static const void *g_scene_of;
static int g_scene_who;
extern "C" int sm64ds_coop_scene_who(const void *a, int going) {
    extern void *gPlayers[];
    if (!going) {
        if (g_scene_of == a) g_scene_of = nullptr;
        return sm64ds_coop_nearest(a);
    }
    if (g_scene_of != a || !gPlayers[g_scene_who]) { g_scene_of = a; g_scene_who = sm64ds_coop_nearest(a); }
    return g_scene_who;
}
extern "C" void sm64ds_coop_scene_by(const void *a) {
    g_coop_entered_by = !sm64ds_coop_n() ? 0 : g_scene_of == a ? g_scene_who : sm64ds_coop_nearest(a);
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
        std::fprintf(stderr, "coop %llu: the team taken in by player %d\n", (unsigned long long)g_frames, g_coop_entered_by + 1);
}
static int coop_msg_owner();
static bool coop_msg_shares(int k);
static bool coop_msg_overlay();
static bool coop_msg_lifted();
extern "C" int sm64ds_coop_team_hud(void);
static bool g_hall_on, g_hall_pending, g_hall_bypass, g_hall_answered, g_host_pads2;
static uint64_t g_hall_pending_at;
// the hall asked for and still coming (its scene loading, the fade): the host keeps the game stepping under its board
EXPORT("game_coop_hall_state") uint32_t game_coop_hall_state(void) {
    return (g_hall_pending ? 1u : 0u) | (g_hall_on ? 2u : 0u) | (g_coop_ask ? 4u : 0u) | (g_host_pads2 ? 8u : 0u) | static_cast<uint32_t>(std::min<uint64_t>(g_frames - g_hall_pending_at, 0xFFFF)) << 16;
}
static uint32_t g_fig_chars;
static int g_hall_n = 1, g_hall_level, g_hall_entrance;
EXPORT("game_coop") uint32_t game_coop(uint32_t n) {
    g_coop_n = (n & 0xFF) > 4 ? 4 : static_cast<int>(n & 0xFF);
    g_coop_shared = (n >> 8) & 1;
    g_host_pads2 = (n >> 9) & 1;   // (two or more controllers: a file starts in the hall)
    if ((n >> 12) & 7) g_hall_n = static_cast<int>((n >> 12) & 7);   // (the hall's figures: the board's count)
    g_fig_chars = (n >> 16) & 0x1FFF;   // (bits 16-23 each one's character, 24-27 locked in, 28 the character page)
    uint32_t bub = 0;   // (bits 20-23 in a bubble, 24-27 just joined -- the host's hints on their parts)
    for (int k = 0; k < 4; ++k) if (sm64ds_coop_bubble(k)) bub |= (1u << (20 + k)) | (coop_bubble_joining(k) ? 1u << (24 + k) : 0u);
    uint32_t unl = 0;   // (bits 28-30: Mario, Luigi, Wario unlocked on the save -- the start board's characters)
    for (int ch = 0; ch < 3; ++ch) if (_ZN8SaveData19IsCharacterUnlockedEj(static_cast<unsigned>(ch))) unl |= 1u << (28 + ch);
    if (static const bool all = std::getenv("SM64DS_COOP_UNLOCK") != nullptr; all) unl = 7u << 28;   // (test runs: the start board with every character)
    // (bit 4: the game paused; 5: a menu that is one player's up -- the star select (its painting's player) or the
    //  course-clear prompt (the star's) -- 6-7 that player)
    const bool starsel = g_starsel_at && g_starsel_at + 2 >= g_frames;
    const bool clear = g_tl_clear_frame && g_tl_clear_frame + 2 >= g_frames && !g_tl_clear_quit;
    const int menu_by = starsel ? g_coop_entered_by : clear ? g_coop_star_by : 0;
    const uint32_t menus = (gGamePaused ? 0x10u : 0u) | (starsel || clear ? 0x20u : 0u) | static_cast<uint32_t>(menu_by & 3) << 6;
    // (bit 31: a message in one part or its half -- the moving line stands upright for it; a team message drawn over the
    //  whole window (coop_msg_overlay) leaves the line be)
    return (coop_msg_owner() >= 0 && (!coop_msg_overlay() || coop_msg_lifted()) ? 0x80000000u : 0u) | menus | (gGameMode == 0 ? 1u : 0u) | (g_coop_close ? 2u : 0u) | (g_coop_ask ? 4u : 0u) | (g_hall_on ? 8u : 0u) | static_cast<uint32_t>(gNumPlayers) << 8 |
           coop_out_mask() << 16 | bub | unl;
}
// The adventure's start (StartFile, from the file select): the host asks how everyone is playing; the answer
// (game_coop_answer) -- bits 0-2 the players (1 solo), 8+4k each one's character (0 Mario .. 3 Yoshi), bit 31 the
// team kept as it is -- seats them at the stage that is loading: player 1's character the save's, the others' picks
static int g_coop_pick[4] = {-1, -1, -1, -1};
// The adventure's start in the VS hall (reuse the whole scene): with two or more controllers a file
// starting (StartFile) goes to the hall first -- scene 6 with param 3, the course select's steps standing in for the
// board (sm64ds_coop_hall_*: no session, no course select, figures as many as the board's count) -- the host's board
// over it; answered, the figures run up the carpet into the cloud painting as a VS match's do, and the file starts
// (the original StartFile, the team seated at the stage)
extern "C" uint8_t data_0209fc5c[];
extern "C" uint8_t data_0209fc50;
extern "C" int8_t data_0209fc64[];
static uint8_t g_hall_saved[9];   // (the VS lobby's players, as the file select left them: put back for the file)
extern "C" int sm64ds_coop_hall_start(int level, int entrance) {
    if (g_hall_bypass) return 0;
    // (the file select calls StartFile on a few frames running: one start. A start left half-done -- the hall never
    //  entered two seconds on -- is let go, so a later start isn't refused for good: the board showed over a
    //  white screen a number of times)
    if (g_hall_pending && (g_hall_on || g_frames < g_hall_pending_at + 120)) return 1;
    if (g_hall_pending && std::getenv("SM64DS_COOP_TRACE")) std::fprintf(stderr, "coop %llu: a hall start left half-done let go\n", (unsigned long long)g_frames);
    static const bool off = std::getenv("SM64DS_COOP_NO_HALL") != nullptr;
    if (!g_host_pads2 || off) return 0;
    g_hall_pending = true;
    g_hall_pending_at = g_frames;
    g_hall_answered = false;
    g_hall_level = level;
    g_hall_entrance = entrance;
    g_hall_n = 1;
    std::memcpy(g_hall_saved, data_0209fc5c, 4); std::memcpy(g_hall_saved + 4, data_0209fc64, 4); g_hall_saved[8] = data_0209fc50;
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr) std::fprintf(stderr, "coop %llu: the file starts in the hall\n", (unsigned long long)g_frames);
    dScene_c_StartSceneFade(6, 3, 0x7fff);
    return 1;
}
// the hall up (its course select step entered): the board asked for
extern "C" void sm64ds_coop_hall_enter(void) {
    g_hall_on = true;
    g_coop_ask = true;
    for (int &p : g_coop_pick) p = -1;
}
// each hall update: the figures there as many as the board's count; 1 once it was answered (the run to the painting)
extern "C" int sm64ds_coop_hall_update(void) {
    const int n = std::clamp(g_hall_n, 1, 4);
    for (int i = 0; i < 4; ++i) { data_0209fc5c[i] = i < n ? 1 : 0; data_0209fc64[i] = static_cast<int8_t>(i < n ? i : -1); }
    data_0209fc50 = static_cast<uint8_t>(n);
    if (!g_hall_answered) return 0;
    g_hall_answered = false;
    return 1;
}
// ... and the run done: the file starts (StartFile's own body; the answer kept, not asked again)
extern "C" void StartFile(signed char levelID, unsigned char entranceID);
static bool coop_hall_on() { return g_hall_on; }
// The hall's figures as the players' characters (d_ent_obj.cpp's cf_*): on the character page each one's pick (the
// host's), before it player 1 as the save's character and the others Yoshis
extern "C" uint8_t data_0209caa0[];
extern "C" void sm64ds_textures_changed(void) { ntr::gx_invalidate_textures(); }   // (new models' textures where others' were)
// the hand up on locking in, for a Mario, Luigi or Wario figure (the hall's own is Yoshi's): their file ids --
// SM64DS_FIG_HAND="id,end" tries others (test runs)
extern "C" void sm64ds_fig_trace(int k, int mv, int an, int lk, int cl) {   // (debugging, SM64DS_FIG_TRACE)
    static const bool on = std::getenv("SM64DS_FIG_TRACE") != nullptr;
    if (on && g_frames % 30 < 2) std::fprintf(stderr, "fig %llu: %d move %d anim %d locked %d played %d\n", (unsigned long long)g_frames, k, mv, an, lk, cl);
}
extern "C" unsigned sm64ds_fig_hand(int end) {
    unsigned a = 0x8066, b = 0x8067;   // (data/player/entry_reply.bca, entry_reply_end.bca)
    if (const char *e = std::getenv("SM64DS_FIG_HAND")) std::sscanf(e, "%x,%x", &a, &b);
    return end ? b : a;
}
extern "C" int sm64ds_coop_hall_figs(void) { return g_hall_pending ? 1 : 0; }
extern "C" int sm64ds_coop_fig_char(int k) {
    if (!g_hall_pending || k < 0 || k > 3) return 3;
    if (g_fig_chars >> 12 & 1) return static_cast<int>(g_fig_chars >> (2 * k) & 3);
    if (g_coop_pick[k] >= 0) return g_coop_pick[k] & 3;   // (answered: the team's picks, up the carpet)
    return k == 0 ? (data_0209caa0[0x41] & 3) : 3;
}
extern "C" int sm64ds_coop_fig_locked(int k) { return k >= 0 && k < 4 && (g_fig_chars >> 12 & 1) && (g_fig_chars >> (8 + k) & 1) ? 1 : 0; }
static float g_figs[4][4];   // the figures' feet (view units: game / 8), w 1 -- the host's tags over them
extern "C" int sm64ds_fig_fast(void) { return 1; }   // (the hall's figures come on quicker -- VS's character page and the co-op start's: WalkToSlot)
extern "C" void sm64ds_coop_fig_at(int k, int x, int y, int z) {
    if (k < 0 || k > 3) return;
    g_figs[k][0] = x / 32768.0f; g_figs[k][1] = y / 32768.0f; g_figs[k][2] = z / 32768.0f; g_figs[k][3] = 1;
}
EXPORT("game_coop_figs") uint32_t game_coop_figs(void) {
    return g_hall_on ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&g_figs[0][0])) : 0u;
}
static void *(*g_fig_map)(void *, void *);
extern "C" void sm64ds_fig_anim_map(void *(*f)(void *, void *)) { g_fig_map = f; }
extern "C" void *sm64ds_fig_anim(void *model, void *file) { return g_fig_map ? g_fig_map(model, file) : file; }
static bool g_hall_leaving_decl_moved;   // (declared earlier)
// the hall left for the file's stage: its overlay unloaded with it (func_0201a614)
extern "C" int sm64ds_coop_hall_leaving(void) { const bool r = g_hall_leaving; g_hall_leaving = false; return r ? 1 : 0; }
extern "C" void sm64ds_coop_hall_go(void) {
    g_hall_on = false;
    g_hall_pending = false;
    std::memcpy(data_0209fc5c, g_hall_saved, 4); std::memcpy(data_0209fc64, g_hall_saved + 4, 4); data_0209fc50 = g_hall_saved[8];
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr) std::fprintf(stderr, "coop %llu: from the hall, the file starts (level %d entrance %d)\n", (unsigned long long)g_frames, g_hall_level, g_hall_entrance);
    g_hall_leaving = true;
    g_hall_bypass = true;
    StartFile(static_cast<signed char>(g_hall_level), static_cast<unsigned char>(g_hall_entrance));
    g_hall_bypass = false;
}
extern "C" void sm64ds_coop_file_started(void) {
    if (g_hall_bypass) return;   // (from the hall: answered there)
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr) std::fprintf(stderr, "coop %llu: a file started\n", (unsigned long long)g_frames);
    // (the file select calls it on a few frames running: one start -- asked once, its answer kept)
    static uint64_t last;
    const bool same = last && g_frames - last < 60;
    last = g_frames;
    if (same) return;
    g_coop_ask = true;
    for (int &p : g_coop_pick) p = -1;
}
extern "C" uint8_t data_0209caa0[];
extern "C" uint8_t data_02092128[];
EXPORT("game_coop_answer") void game_coop_answer(uint32_t packed) {
    g_coop_ask = false;
    if (g_hall_on) {   // (in the hall: the figures as many as the team, then the run to the painting)
        g_hall_answered = true;
        if (!(packed >> 31)) g_hall_n = std::max(1, static_cast<int>(packed & 7));
    }
    if (packed >> 31) return;
    const int n = static_cast<int>(packed & 7);
    for (int k = 0; k < 4; ++k) g_coop_pick[k] = k < n && n > 1 ? static_cast<int>((packed >> (8 + 4 * k)) & 3) : -1;
    if (n > 1 && g_coop_pick[0] >= 0) {   // (player 1's pick: the save's character, as the castle's doors set it)
        data_0209caa0[0x41] = static_cast<uint8_t>(g_coop_pick[0]);
        data_02092128[0] = static_cast<uint8_t>(g_coop_pick[0]);
    }
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
        std::fprintf(stderr, "coop %llu: start answered: %d players, picks %d %d %d %d\n", (unsigned long long)g_frames, n, g_coop_pick[0], g_coop_pick[1], g_coop_pick[2],
                     g_coop_pick[3]);
}
// the host's Select on an extra player's controller, a short press: the next character (coop_switch_step)
static bool g_coop_switch_ask[4];
EXPORT("game_coop_switch") void game_coop_switch(uint32_t k) { if (k >= 1 && k < 4) g_coop_switch_ask[k] = true; }
EXPORT("game_coop_pad") void game_coop_pad(uint32_t k, uint32_t keys, int32_t sx, int32_t sy, int32_t cx, int32_t cy) {
    if (k > 3) return;
    g_coop_keys[k] = static_cast<uint16_t>(keys & 0x2fff);
    g_coop_sx[k] = sx; g_coop_sy[k] = sy; g_coop_cx[k] = cx; g_coop_cy[k] = cy;
}
extern "C" int sm64ds_coop_n(void) { return gGameMode == 0 && g_coop_n > 1 ? g_coop_n : 0; }
extern "C" void func_020308d0(int n);   // (seat n players: present, ranked)
extern "C" uint8_t data_02092128[];     // each player's character (0 Mario, 1 Luigi, 2 Wario, 3 Yoshi)
// the stage's player count (dScStage_c::InitResources): the co-op team in the adventure, else the game's own
static void coop_reset();
// An extra player's character (the rule): Mario, Luigi or Wario once unlocked on this save and not already
// playing, else a Yoshi in their own VS colour (the caps still turn a Yoshi into them, as on the DS).
// SM64DS_COOP_YOSHI=1: always Yoshis (tests)
extern "C" int _ZN8SaveData19IsCharacterUnlockedEj(unsigned);   // SaveData::IsCharacterUnlocked
static bool g_coop_char_known[4];   // (a player's character this session: kept from stage to stage -- Select / L R / doors change it)
static int coop_char(int k) {
    if (k >= 0 && k < 4 && g_coop_pick[k] >= 0) { const int c = g_coop_pick[k]; g_coop_pick[k] = -1; g_coop_char_known[k] = true; return c; }   // (picked on the start board)
    if (k >= 1 && k < 4 && g_coop_char_known[k] && data_02092128[k] <= 3) return data_02092128[k];
    if (std::getenv("SM64DS_COOP_YOSHI")) return 3;
    if (const char *e = std::getenv("SM64DS_COOP_CHARS"); e && k >= 1 && k < 4)   // (test runs: "c1,c2,c3" -- players 2-4's characters, 0 Mario .. 3 Yoshi)
        for (int i = 1, ch = 0; *e; ++i) { if (std::sscanf(e, "%d", &ch) == 1 && i == k && ch >= 0 && ch <= 3) return ch; e = std::strchr(e, ',') ? std::strchr(e, ',') + 1 : ""; }
    for (int ch = 0; ch < 3; ++ch) {
        if (!_ZN8SaveData19IsCharacterUnlockedEj(static_cast<unsigned>(ch))) continue;
        bool taken = false;
        for (int j = 0; j < k; ++j) taken |= data_02092128[j] == ch;
        if (!taken) return ch;
    }
    return 3;
}
extern "C" int sm64ds_coop_seat(int n) {
    const int c = sm64ds_coop_n();
    if (!c) return n;
    func_020308d0(c);
    coop_reset();
    if (g_coop_pick[0] >= 0) {   // (player 1's pick on the start board: the save's character -- the file's load set it back)
        data_0209caa0[0x41] = static_cast<uint8_t>(g_coop_pick[0]);
        data_02092128[0] = static_cast<uint8_t>(g_coop_pick[0]);
        g_coop_pick[0] = -1;   // (once: the castle's doors change it from here on)
    }
    for (int k = 1; k < c; ++k) { data_02092128[k] = static_cast<uint8_t>(coop_char(k)); g_coop_char_known[k] = true; coop_lives_seat(k); }   // (the others: coop_char)
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
        std::fprintf(stderr, "coop %llu: seated %d: %d %d %d %d (save %d)\n", (unsigned long long)g_frames, c, data_02092128[0], data_02092128[1], data_02092128[2], data_02092128[3], data_0209caa0[0x41]);
    return c;
}
// the entrance: every co-op player at player 1's, side by side (x, 20.12)
extern "C" int sm64ds_coop_entrance_step(void) { return sm64ds_coop_n() ? 0 : 1; }
extern "C" int sm64ds_coop_entrance_dx(int player) { return sm64ds_coop_n() && player > 0 ? (player & 1 ? 1 : -1) * ((player + 1) / 2) * (120 << 12) : 0; }
// ... or at the level's own start spots: about 44 of the 52 levels keep a
// 4-player list at their main entrance -- entry 0 player 1's, entries 1-3 standing spots beside it -- which only VS
// reads on the DS (LoadEntranceObjects walks entry+1 per player). the team enters in one picture,
// never split, everyone seen. So the team's places are planned once per entrance (coop_plan), player by player: the
// first of the level's spots (their own, then a spare) that is in player 1's area, of player 1's kind or kind 0, from
// 300 above to 2600 below player 1, within 450 across of where player 1 lands (spot 0's x and z: a painting's drop
// falls straight down -- 450, the distance the screens join at), and that is seen: the entry camera looks along
// player 1's facing from behind them, so a place counts as seen when it is at least 80 across that line from every
// player placed before (no one covering another, and the ground gap over 60), no nearer the camera than player 1 by
// more than 60 (not big in front, nor down in the HUD) and within 300 across of player 1 (clear of the picture's edge
// and the corner map). Failing every spot -- or at any other entrance, or a level with no spots -- the first free place
// across player 1's line (130, 260, 390 to either side) that passes the same test. Everyone arrives as player 1 does
// ("B" -- all dropping in through the painting together, not the DS's VS way of standing on the
// spots): a standing spot under a drop keeps player 1's height, so the team falls together and lands on its places.
// SM64DS_COOP_SPOTS=0: the old spread along x, for recordings made before. The arrival check (coop_arrive_check) traces where everyone ended up and how they are seen.
// entries: the level's LVL_Overlay::StandardEntry list (raw id, x, y, z, rotation x y z, param: 8 halfwords); pos 20.12
static bool g_arrive;   // (the team just placed by an entrance: coop_close_step starts it in one picture, or always split in its own parts)
static void coop_music_reset();   // (item 7: each player's music asked for -- below)
static struct { int32_t x, z; int spot; } g_plan[4];   // (this entrance's: each player's place, the spot used or -1 beside)
static int16_t g_plan_e[4 * 8];   // (... the entrance's entries it was made from: player 1's and the 3 after)
static int g_plan_n;              // (how many of them; 0: no plan this arrival)
// the plan along a view direction (fx, fz: where the camera looks, level): at spawn player 1's facing (the camera
// behind them); again once the arrival's camera has settled (coop_close_step: some levels' cameras turn away from it)
static void coop_plan_dir(const int16_t *e, int count, bool spots_ok, double fx, double fz) {
    const double rx = fz, rz = -fx;   // (across)
    const int32_t x0 = e[1], z0 = e[3];
    g_plan[0] = {x0, z0, 0};
    bool taken[4] = {true, false, false, false};
    static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr;
    auto seen = [&](int k, double x, double z, const char **why) {
        const double lat = (x - x0) * rx + (z - z0) * rz, fwd = (x - x0) * fx + (z - z0) * fz;
        if (fwd < -60) { *why = "nearer the camera than player 1"; return false; }
        if (std::fabs(lat) > 300) { *why = "over 300 across"; return false; }
        for (int j = 0; j < k; ++j) {
            const double lj = (g_plan[j].x - x0) * rx + (g_plan[j].z - z0) * rz;
            if (std::fabs(lat - lj) < 80) { *why = j ? "in line with another player" : "in line with player 1"; return false; }
        }
        return true;
    };
    for (int k = 1; k < gNumPlayers && k < 4; ++k) {
        g_plan[k] = {x0, z0, -1};
        bool placed = false;
        for (int t = 0; t < 3 && spots_ok && !placed && gNumPlayers <= count; ++t) {
            const int sp = 1 + (k - 1 + t) % 3;   // (their own spot first, then the spares)
            if (taken[sp] || sp >= count) continue;
            const int16_t *s = e + 8 * sp;
            const char *why = nullptr;
            const int kp = (e[7] >> 7) & 0xf, ks = (s[7] >> 7) & 0xf, dy = s[2] - e[2];
            const double dx = s[1] - x0, dz = s[3] - z0;
            if ((e[7] & 7) != (s[7] & 7) || (ks != 0 && ks != kp)) why = "another area or way in";
            else if (dy > 300 || dy < -2600) why = "another height";
            else if (dx * dx + dz * dz > 450.0 * 450.0) why = "over 450 from player 1";
            else seen(k, s[1], s[3], &why);
            if (!why) { taken[sp] = true; g_plan[k] = {s[1], s[3], sp}; placed = true; }
            else if (tr) std::fprintf(stderr, "coop %llu: player %d not at spot %d (%s)\n", (unsigned long long)g_frames, k + 1, sp, why);
        }
        for (int t = 0; t < 6 && !placed; ++t) {
            const double off = (t & 1 ? -1 : 1) * 130.0 * (t / 2 + 1);
            const char *why = nullptr;
            if (seen(k, x0 + off * rx, z0 + off * rz, &why)) { g_plan[k] = {int32_t(std::lround(x0 + off * rx)), int32_t(std::lround(z0 + off * rz)), -1}; placed = true; }
        }
    }
}
static void coop_plan(const int16_t *entries, int count, unsigned index) {
    const int16_t *e = entries + 8 * index;   // (player 1's entrance; its spots follow it -- used at entrance 0 only)
    const bool spots_ok = !(std::getenv("SM64DS_COOP_SPOTS") && *std::getenv("SM64DS_COOP_SPOTS") == '0') && index == 0;
    g_plan_n = std::min(4, count - static_cast<int>(index));
    std::memcpy(g_plan_e, e, sizeof(int16_t) * 8 * g_plan_n);
    if (!spots_ok) g_plan_n = 1;
    const double a = e[5] * 3.14159265358979 / 32768.0;   // (player 1's facing: rotation y; 0 faces +z, 0x4000 +x)
    coop_plan_dir(g_plan_e, g_plan_n, spots_ok, std::sin(a), std::cos(a));
}
// (the arrival check: where each player was put, for the trace when they have landed)
extern "C" void sm64ds_coop_entrance_spot(const void *entries, int count, unsigned index, int player, int *pos) {
    if (!sm64ds_coop_n()) return;
    const int16_t *e = static_cast<const int16_t *>(entries) + 8 * index;
    g_arrive = true;
    if (player <= 0) { coop_plan(static_cast<const int16_t *>(entries), count, index); coop_music_reset(); return; }   // (player 1: the plan)
    if (std::getenv("SM64DS_COOP_SPOTS") && *std::getenv("SM64DS_COOP_SPOTS") == '0') { pos[0] += sm64ds_coop_entrance_dx(player); return; }
    if (player >= 4) return;
    const int sp = g_plan[player].spot;
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
        std::fprintf(stderr, "coop %llu: entrance %u: player %d %s (%d, %d)\n", (unsigned long long)g_frames, index, player + 1,
                     sp < 0 ? "beside player 1" : "at the level's spot", g_plan[player].x, g_plan[player].z);
    pos[0] = g_plan[player].x << 12;
    pos[2] = g_plan[player].z << 12;
    if (sp > 0) {
        const int16_t *s = e + 8 * sp;
        if (((s[7] >> 7) & 0xf) == ((e[7] >> 7) & 0xf)) pos[1] = s[2] << 12;   // (arriving as the spot does: its height)
    }
}
// Dropped in (the host's coopJoinPads: Start on another controller) while a stage is running: seated at once, beside
// player 1 -- the player actor the entrance makes (LevelObjects' LoadEntranceObjects), standing, a Yoshi in its colour
extern "C" uint8_t gGamePaused;
extern "C" uint8_t *gRunningKuppaScript;
extern int16_t gPlayerHealth[];
static int32_t g_coop_safe[4][3];   // where each last stood on firm ground, up (20.12)
static bool g_coop_safe_have[4], g_coop_out[4];
// Dropped out (the host: their controller gone): taken off at the next step (sm64ds_coop_leave_step) -- the last
// player moves into their place (the slots stay whole: the game walks players 0..gNumPlayers-1)
static int g_coop_leave = -1;
static uint32_t coop_out_mask() { uint32_t m = 0; for (int k = 0; k < 4; ++k) if (g_coop_out[k] && sm64ds_coop_n()) m |= 1u << k; return m; }
EXPORT("game_coop_leave") void game_coop_leave(uint32_t k) { if (k >= 1 && k < 4) g_coop_leave = static_cast<int>(k); }
extern "C" void _ZN7fBase_c18MarkForDestructionEv(void *);   // fBase_c::MarkForDestruction
extern "C" void sm64ds_cam_player_moved(int from, int to);   // (split_cam.cpp)
static void sm64ds_coop_leave_step() {
    extern void *gPlayers[];
    const int k = g_coop_leave;
    if (k < 1 || k >= gNumPlayers || gGameMode != 0) { g_coop_leave = -1; return; }
    if (gGamePaused || gRunningKuppaScript) return;   // (after the pause / the cutscene)
    g_coop_leave = -1;
    const int last = gNumPlayers - 1;
    if (gPlayers[k]) _ZN7fBase_c18MarkForDestructionEv(gPlayers[k]);
    if (k != last) {
        uint8_t *p = static_cast<uint8_t *>(gPlayers[last]);
        gPlayers[k] = p;
        if (p) {
            p[0x6d8] = static_cast<uint8_t>(k);   // daPly_c::mPlayerNo
            *reinterpret_cast<int32_t *>(p + 0x61c) += (k - last) * 2;   // (mVsYoshiMaterialParam: the colour slot read is their number's -- the host moves the colour with them)
        }
        gPlayerHealth[k] = gPlayerHealth[last];
        data_02092128[k] = data_02092128[last];
        g_coop_char_known[k] = g_coop_char_known[last];
        g_coop_out[k] = g_coop_out[last];
        g_coop_lives[k] = g_coop_lives[last];
        g_coop_lives_set[k] = g_coop_lives_set[last];
        g_coop_safe_have[k] = g_coop_safe_have[last];
        std::memcpy(g_coop_safe[k], g_coop_safe[last], sizeof g_coop_safe[k]);
    }
    sm64ds_cam_player_moved(last, k);
    gPlayers[last] = nullptr;
    g_coop_out[last] = g_coop_safe_have[last] = false;
    g_coop_lives_set[last] = false;
    g_coop_char_known[last] = false;
    gNumPlayers = static_cast<uint8_t>(last);
    func_020308d0(last);
    std::fprintf(stderr, "sm64ds: co-op: player %d left; %d playing\n", k + 1, last);
}
// An extra player's Select: the next character they may be (the rule: Mario, Luigi or Wario once unlocked
// and nobody else is them, or their Yoshi) -- the game's own switch (the castle's character doors: SetRealCharacter),
// standing on the ground, not mid-cap; the save's character (player 1's) and their health kept
extern "C" void _ZN7daPly_c16SetRealCharacterEj(void *self, unsigned chr);   // daPly_c::SetRealCharacter
extern "C" uint8_t data_0209caa0[];
static bool coop_up(int k, bool respawning_too);
// the next character player k may be from cur, stepping dir (the rule: unlocked and nobody else is them, or a Yoshi)
static int coop_next_char(int k, int cur, int dir) {
    for (int step = 1; step < 4; ++step) {
        const int ch = (cur + dir * step + 8) & 3;
        bool ok = ch == 3 || (!std::getenv("SM64DS_COOP_YOSHI") && _ZN8SaveData19IsCharacterUnlockedEj(static_cast<unsigned>(ch)));
        for (int j = 0; ok && j < gNumPlayers; ++j) ok = j == k || data_02092128[j] != ch || ch == 3;
        if (ok) return ch;
    }
    return cur;
}
static void coop_switch_step() {
    extern void *gPlayers[];
    static bool was[4];
    const int c = sm64ds_coop_n();
    for (int k = 1; k < 4; ++k) {
        const bool sel = k < c && (g_coop_keys[k] & 4);
        const bool edge = (sel && !was[k]) || g_coop_switch_ask[k];   // (test runs' Select; the host's short press)
        was[k] = sel;
        g_coop_switch_ask[k] = false;
        uint8_t *p = k < gNumPlayers ? static_cast<uint8_t *>(gPlayers[k]) : nullptr;
        if (!edge || !p || gGamePaused || gRunningKuppaScript || !coop_up(k, false) || p[0x6de] || *reinterpret_cast<uint16_t *>(p + 0x73c)) continue;
        const int cur = p[0x6d9];   // daPly_c::mCharacter
        const int next = coop_next_char(k, cur, 1);
        if (next == cur) continue;
        const int16_t health = gPlayerHealth[k];
        const uint8_t file_char = data_0209caa0[0x41];   // FileSaveData::mCharacter (player 1's)
        _ZN7daPly_c16SetRealCharacterEj(p, static_cast<unsigned>(next));
        data_0209caa0[0x41] = file_char;
        gPlayerHealth[k] = health;
        std::fprintf(stderr, "sm64ds: co-op: player %d is now character %d\n", k + 1, next);
    }
}
static void coop_bubble_start(int k, const int32_t *near, bool join);
static void sm64ds_coop_join() {
    extern void *gPlayers[];
    const int c = sm64ds_coop_n();
    if (c <= gNumPlayers || gNumPlayers < 1 || !gPlayers[0] || gGamePaused || gRunningKuppaScript) return;
    const uint8_t *p0 = static_cast<const uint8_t *>(gPlayers[0]);
    const unsigned actor = *reinterpret_cast<const uint16_t *>(p0 + 0xc);   // dActor_c::actorID: the player's
    const int8_t area = static_cast<int8_t>(p0[0xcc]);                       // dActor_c::mAreaId
    for (int k = gNumPlayers; k < c; ++k) {
        g_coop_char_known[k] = false;
        const unsigned ch = static_cast<unsigned>(coop_char(k));
        g_coop_char_known[k] = true;
        data_02092128[k] = static_cast<uint8_t>(ch);
        const int32_t *pos = reinterpret_cast<const int32_t *>(p0 + 0x5c);
        sm64ds_Vector3 v{pos[0] + sm64ds_coop_entrance_dx(k), pos[1] + (40 << 12), pos[2]};
        void *a = dActor_c::Spawn(actor, ch | ch << 3 | static_cast<unsigned>(k) << 6, reinterpret_cast<const Vector3 &>(v), nullptr, area, -1);
        gPlayers[k] = a;
        gPlayerHealth[k] = 0x800;
        coop_lives_seat(k);
        if (a) {   // (in a bubble by player 1, choosing their character, till A)
            uint8_t *np = static_cast<uint8_t *>(a);
            std::memcpy(np + 0x53c, p0 + 0x5c, 12);
            *reinterpret_cast<uint16_t *>(np + 0x6ce) |= 0x80;   // mStateFlags: the respawn state at its first update
            coop_bubble_start(k, reinterpret_cast<const int32_t *>(p0 + 0x5c), true);
        }
        std::fprintf(stderr, "sm64ds: co-op: player %d seated (actor %u) -> %p\n", k + 1, actor, a);
    }
    func_020308d0(c);
    gNumPlayers = static_cast<uint8_t>(c);
}
// Knocked out (KillPlayer, HitDeathPlane: the game would end the course for everyone): while a teammate is still up,
// the one knocked out drops back in beside them -- the respawn VS uses, from where the teammate last stood on firm
// ground -- for a life from the shared pool; with none left they sit the course out (back at the next stage). The
// last one standing falls as the game always did (the course ends: a life, or game over).
extern "C" uint8_t data_ov002_0211010c[], data_ov002_02110124[], data_ov002_021104fc[];   // the states DeadHit, DeadPit, Respawn
extern "C" void GiveLives(int delta);
extern int16_t gPlayerHealth[];
extern int8_t gNumLives;
// up: playing (not knocked out, out, or dropping back in); respawning counts as alive for a teammate's knock-out
static bool coop_up(int k, bool respawning_too = false) {
    extern void *gPlayers[];
    const uint8_t *p = static_cast<const uint8_t *>(gPlayers[k]);
    if (!p || g_coop_out[k]) return false;
    const void *st = *reinterpret_cast<void *const *>(p + 0x370);   // daPly_c::mState
    if (st == data_ov002_0211010c || st == data_ov002_02110124 || (st == data_ov002_021104fc && !respawning_too)) return false;
    return (gPlayerHealth[k] >> 8) > 0;
}
static int g_coop_area = -2;   // the area player 1 was in (-2: not seen yet this stage)
// out of the course (no lives left when knocked out): hidden, their picture follows the first teammate still up
extern "C" int sm64ds_coop_watch(int pid) {
    extern void *gPlayers[];
    if (pid < 1 || pid >= 4 || !g_coop_out[pid] || !sm64ds_coop_n()) return -1;
    for (int k = 0; k < gNumPlayers; ++k) if (k != pid && !g_coop_out[k] && gPlayers[k]) return k;
    return -1;
}
// the slot a pickup counts in (coins, red coins, silver stars): co-op shares player 1's -- the team's count
extern "C" int sm64ds_coop_team_idx(int i) { return sm64ds_coop_n() ? 0 : i; }
// the player a level exit (daChScene_c) watches: the nearest one still playing (player 1 alone, as the DS, outside co-op)
extern "C" int sm64ds_coop_nearest(const void *actor) {
    extern void *gPlayers[];
    if (!sm64ds_coop_n() || !actor) return gLocalPlayerId;
    const int32_t *a = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(actor) + 0x5c);
    int best = gLocalPlayerId;
    int64_t best_d = INT64_MAX;
    for (int k = 0; k < gNumPlayers && k < 4; ++k) {
        if (!gPlayers[k] || g_coop_out[k]) continue;
        const int32_t *p = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[k]) + 0x5c);
        const int64_t dx = (p[0] - a[0]) >> 4, dy = (p[1] - a[1]) >> 4, dz = (p[2] - a[2]) >> 4;
        const int64_t d = dx * dx + dy * dy + dz * dz;
        if (d < best_d) { best_d = d; best = k; }
    }
    return best;
}
// Who a door (daDoor_c, daStarGate_c) answers: the nearest player while it waits shut; once it has begun with one -- its
// key or star, its message, its swing (busy) -- that player till it is done, and still theirs when the key has turned and
// it is about to let them through. (The nearest each step: a teammate stepping up took the door over halfway, and at the
// castle's front door, two leaves side by side, each leaf had a player of its own, both turning the key)
struct DoorBy { const void *door; int who; uint64_t at; int32_t pos[3]; };
static DoorBy g_door_by[8];
static bool door_fresh(const DoorBy &d) { return d.door && d.at <= g_frames && d.at + 2 >= g_frames; }
extern "C" int sm64ds_coop_door_by(const void *door, int busy) {
    extern void *gPlayers[];
    const int near = sm64ds_coop_nearest(door);
    if (!sm64ds_coop_n() || !door) return near;
    DoorBy *own = nullptr, *spare = &g_door_by[0];
    for (DoorBy &d : g_door_by) {
        if (d.door == door && door_fresh(d)) own = &d;
        if (!door_fresh(d)) spare = &d;
    }
    int who = near;
    if (own && own->who < gNumPlayers && gPlayers[own->who] && !g_coop_out[own->who]) {
        const bool opening = static_cast<const uint8_t *>(gPlayers[own->who])[0x70b] != 0;   // daPly_c::mIsOpeningBigDoor
        if (busy || opening) { who = own->who; busy = 1; }
    }
    if (!busy) return who;
    if (!own) {
        own = spare;
        if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
            std::fprintf(stderr, "coop %llu: a door is player %d's\n", (unsigned long long)g_frames, who + 1);
    }
    own->door = door; own->who = who; own->at = g_frames;
    std::memcpy(own->pos, static_cast<const uint8_t *>(door) + 0x5c, sizeof own->pos);
    return who;
}
// ... and the leaf beside one a teammate has begun with stays shut to anyone else meanwhile
extern "C" int sm64ds_coop_talk_busy(const void *player);
extern "C" int sm64ds_coop_door_shut(const void *door, const void *player) {
    extern void *gPlayers[];
    if (!sm64ds_coop_n() || !door) return 0;
    if (sm64ds_coop_talk_busy(player)) return 1;   // (a teammate is talking: a door's own message would take the box from them, the next room take them from the talk)
    const int32_t *a = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(door) + 0x5c);
    for (const DoorBy &d : g_door_by) {
        if (d.door == door || !door_fresh(d) || gPlayers[d.who & 3] == player) continue;
        const float dx = (d.pos[0] - a[0]) / 4096.0f, dy = (d.pos[1] - a[1]) / 4096.0f, dz = (d.pos[2] - a[2]) / 4096.0f;
        if (dx * dx + dz * dz < 300.0f * 300.0f && std::fabs(dy) < 100.0f) return 1;
    }
    return 0;
}
// floating back in (the design: a bubble to a teammate): a co-op player in the respawn's first step, in the
// air -- their fall slowed to a float (sm64ds_coop_track), the host draws the bubble round them
// The bubble (NSMB's): a knocked-out player -- or one just joined -- floats in a bubble near a teammate,
// steered with the stick (wobbly), the bubble drifting after the team; L / R pick another character meanwhile; a
// teammate touching the bubble pops it (one just joined may pop it with A). Held in the respawn state's first step
// (no control, no gravity: mStateTimer kept up), the position ours each step. Everyone in bubbles or out: the course
// fails as the game's own (the last one standing falls).
static bool g_bubbled[4], g_bubble_join[4];
static float g_bub[4][3];          // the bubble's centre (game units)
static float g_bub_v[4][3];        // its drift
static int g_bub_age[4];
extern "C" int sm64ds_coop_bubble(int k) {
    extern void *gPlayers[];
    if (!sm64ds_coop_n() || k < 0 || k >= gNumPlayers || !gPlayers[k]) return 0;
    return g_bubbled[k];
}
static bool coop_bubble_joining(int k) { return k >= 0 && k < 4 && g_bubbled[k] && g_bubble_join[k]; }
static void coop_bubble_start(int k, const int32_t *near, bool join) {
    g_bubbled[k] = true;
    g_bubble_join[k] = join;
    g_bub_age[k] = 0;
    g_bub[k][0] = near[0] / 4096.0f + (k & 1 ? 90.0f : -90.0f);
    g_bub[k][1] = near[1] / 4096.0f + 420.0f;
    g_bub[k][2] = near[2] / 4096.0f;
    for (float &v : g_bub_v[k]) v = 0;
}
static void coop_view_afresh(int k);
static void coop_bubble_at(int k, int32_t at[3]) {   // (the player's place in it, bobbing a little)
    at[0] = static_cast<int32_t>(g_bub[k][0] * 4096.0f);
    at[1] = static_cast<int32_t>((g_bub[k][1] - 60.0f + 6.0f * std::sin(g_bub_age[k] * 0.07f)) * 4096.0f);
    at[2] = static_cast<int32_t>(g_bub[k][2] * 4096.0f);
}
// The respawn state just begun (daPly_c::St_Respawn_Init, hostfix_manual.json) for a player going into a bubble: there at
// once, and their camera with them, behind them, the way round their teammate's looks (a clear way: the teammate is seen
// that way). The game's reset gave player 1's camera the level's opening view -- the respawn is at the start there -- and
// here it came back from 8000 units off over 7 s; another player's flew from where they were knocked out
extern "C" void func_02035860(void *mesh, const void *pos);
extern "C" void sm64ds_coop_respawned(void *self) {
    extern void *gPlayers[];
    if (!sm64ds_coop_n()) return;
    for (int k = 0; k < 4 && k < gNumPlayers; ++k) {
        if (gPlayers[k] != self || !g_bubbled[k]) continue;
        uint8_t *p = static_cast<uint8_t *>(self);
        int mate = -1; float best = 1e30f;
        for (int j = 0; j < gNumPlayers && j < 4; ++j) {
            if (j == k || !gPlayers[j] || g_bubbled[j] || !coop_up(j, false)) continue;
            const int32_t *q = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[j]) + 0x5c);
            const float d = std::hypot(q[0] / 4096.0f - g_bub[k][0], q[2] / 4096.0f - g_bub[k][2]);
            if (d < best) { best = d; mate = j; }
        }
        int32_t at[3];
        coop_bubble_at(k, at);
        std::memcpy(p + 0x5c, at, sizeof at);                                         // dActor_c::mPos
        std::memcpy(p + 0x68, at, sizeof at);                                         // ... mPrevPos
        func_02035860(p + 0x380, at);                                                 // daPly_c::mMeshClsn: position and last position
        if (mate >= 0) *reinterpret_cast<int16_t *>(p + 0x8e) = *reinterpret_cast<int16_t *>(p + 0x94) = rt::cam_facing(mate);   // mAngleY, mPrevAngleY
        rt::cam_behind(k);
        coop_view_afresh(k);   // (the fall had lowered their picture after them)
        if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
            std::fprintf(stderr, "coop %llu: player %d in a bubble at %d %d %d, their camera behind them\n", (unsigned long long)g_frames, k + 1, at[0] >> 12, at[1] >> 12, at[2] >> 12);
        return;
    }
}
// Everyone close together (the design: one picture while close, split when apart): every player still in the
// course within 450 units of player 1, in the same area, for a second -- and apart again once any is 750 away
// Screens shared by players close together (players 2 and 3 close, player 1 away -- two parts, one with
// player 1, one with 2 and 3): groups of players within 450 units of each other (chains), the same area, apart again
// past 750; a group's leader is its lowest player (player 1's group: player 1), whose camera its part shows. A player
// knocked out, in a bubble or out joins the group of the nearest teammate up. A new grouping takes hold after half a
// second unchanged. g_coop_split_all (Display -> Co-op screen: Always split): everyone their own.
static int8_t g_group[4] = {0, 1, 2, 3}, g_group_want[4] = {0, 1, 2, 3};
static int coop_picture_of(int k) { return sm64ds_coop_n() && k >= 0 && k < 4 ? g_group[k] : k; }
static int g_viewk[4][6];   // each camera's view as last drawn (the on-screen grouping)
static uint64_t g_viewk_at[4];
extern int sm64ds_true_fov, sm64ds_true_aspect;
// Going from two parts to one picture and back (coop_close_step decides, sm64ds_coop_group_cam draws): a part's fuse into
// player 1's, 0 apart .. 1 one picture. It runs on time alone, over kFuseSteps, and always to one end or the other. (It
// had followed the players' distance: a pair standing near each other, but not where player 1's camera could see them
// both, stayed for seconds with player 2's half showing player 1's view and player 2 nowhere -- justWoody, 2026-12-27:
// "many times one of the players would be completely off screen ... made me feel sick")
static float g_fuse[4];
static float g_fuse_q[4];     // its clock, 0..1 (g_fuse: the same, eased at both ends)
static int8_t g_fuse_dir[4];  // +1 joining, -1 parting, 0 at rest
static constexpr double kFuseSteps = 20;   // (DS steps: two thirds of a second)
// How far a group's camera is moved from its leader's own to take the whole group in: aside to its middle, and back
struct CoopFrame { float shift[3], pull; uint64_t at; bool snap; };
static CoopFrame g_frame[4];   // each group's
static float g_lift[4];        // each half's picture raised or lowered to keep its player in it (coop_half_follow)
static uint64_t g_lift_at[4];
static void coop_view_afresh(int k) { g_frame[k & 3].snap = true; g_lift[k & 3] = 0; }   // (a camera cut elsewhere: nothing eased over from the last place)
static CoopFrame g_frame_all;  // everyone's from player 1's camera: the one picture two parts would join in, or are leaving
static int g_view_all[6];      // ... as worked out with player 1's picture last
static uint64_t g_view_all_at;
static uint64_t g_cam_cut_at;  // (the group camera moved at once, under a cross-fade: not a door's cut -- rt/camera.cpp)
static int g_since_split = 1000;   // DS steps since the picture last split
static int g_since_join = 1000;    // ... and since it last joined
static int coop_talker();
static int g_msg_hold;              // DS steps a message still holds off a join
static bool g_cam_tight;           // player 1's camera is held in close by a wall: no room there for two
// A player's picture changed for another camera's at once, their stick held: it goes on meaning the way it did until let
// go or turned (sm64ds_coop_inputs) -- they had run off another way, and the screen split again
static bool g_yaw_keep[4];
static int16_t g_yaw_kept[4];
static double g_yaw_stick[4];
// Caps (the co-op checklist's item 3): the save keeps a lost cap (flags1 bit 24 + character) and a cap Toad holds (bit
// 27 + character) per character, read by the save's character -- in co-op player 1's (coop_seat keeps it so): player 2
// losing their cap to Ukiki, Klepto or the wind set player 1's character's bit (or nothing when player 1 is a Yoshi),
// and every non-Yoshi player then looked capless. Each read and write (SaveData.cpp hostfixes; kind 0 a read, 1 lost,
// 2 regained, 3 Toad has it, 4 Toad gave it) takes the character of the player concerned: the player asking
// (daPly_c::HasNoCap sets sm64ds_cap_subject), else the actor being updated when it is a player, else the player
// nearest it (the enemy or cap acting on them). Player 1 keeps the save's character. SM64DS_COOP_DS_CAPS=1: the
// DS's rule (the save's character for everyone), for tests; SM64DS_CAP_TRACE: each write.
void *sm64ds_cap_subject;
extern "C" int sm64ds_cap_char(int file_char, int kind) {
    extern void *gPlayers[];
    extern void *sm64ds_cur_actor;   // (audio.cpp: dActor_c::BeforeBehavior's actor)
    int c = file_char, k = 0;
    static const bool ds = std::getenv("SM64DS_COOP_DS_CAPS") != nullptr;
    if (sm64ds_coop_n() && !ds) {
        const void *a = sm64ds_cap_subject ? sm64ds_cap_subject : sm64ds_cur_actor;
        k = -1;
        for (int j = 0; j < gNumPlayers && j < 4; ++j) if (a && gPlayers[j] == a) k = j;
        if (k < 0 && a) k = sm64ds_coop_nearest(a);
        const uint8_t *p = k > 0 && k < 4 && k < gNumPlayers ? static_cast<const uint8_t *>(gPlayers[k]) : nullptr;
        if (p) c = p[0x6d9] & 3;   // (daPly_c::mCharacter)
        else k = 0;
    }
    if (kind) if (static const bool tr = std::getenv("SM64DS_CAP_TRACE") != nullptr; tr)
        std::fprintf(stderr, "cap %llu: %s for player %d (character %d; save's %d)\n", (unsigned long long)g_frames,
                     kind == 1 ? "lost" : kind == 2 ? "regained" : kind == 3 ? "held by Toad" : "back from Toad", k + 1, c, file_char);
    return c;
}
// Cannons (the co-op checklist's item 6): the DS hides a cannon while its rider looks out of it (daCnn_c::Render) --
// on the DS only the rider's picture existed. Co-op: hidden in the picture showing the rider only (the view pass sets
// gLocalPlayerId to its picture's player; player 1's own pass leaves it 0), so the others see the cannon. And the
// shot's pitch is the rider's own camera's (sm64ds_coop_cam_pitch), as its yaw already was.
int sm64ds_coop_rider_view(const void *rider) {
    if (!sm64ds_coop_n() || !rider) return 1;
    const int k = static_cast<const uint8_t *>(rider)[0x6d8];   // (daPly_c::mPlayerNo)
    const int r = k < 0 || k >= 4 || coop_picture_of(k) == gLocalPlayerId;
    static int last[4] = {-1, -1, -1, -1};   // (the trace: each picture's answer as it changes)
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr && last[gLocalPlayerId & 3] != r)
        std::fprintf(stderr, "coop %llu: player %d's cannon %s in player %d's picture\n", (unsigned long long)g_frames, k + 1, r ? "hidden" : "drawn", (gLocalPlayerId & 3) + 1);
    last[gLocalPlayerId & 3] = r;
    return r;
}
extern "C" int sm64ds_coop_cam_pitch(int pid, int fallback) {
    if (!sm64ds_coop_n() || g_cam_depth || pid <= 0 || pid >= 4 || pid >= g_cam_n || !g_cam_have[pid]) return fallback;
    int16_t pitch;
    std::memcpy(&pitch, g_cam_save[pid] + (0x17e - 0x50), sizeof pitch);   // (dCamera_c::mAngleX)
    return pitch;
}
// Voices (the co-op checklist's item 2): the i-th character voice group (NCS_GRP_CHAR_MARIO + character) another
// playing character needs beside the one the game just loaded (have), 0 when no more; i -1: group g did not fit the
// sound heap (logged). Players not yet made (the stage's seating) by their seat's character.
extern "C" int sm64ds_coop_voice_group(int i, int have) {
    extern void *gPlayers[];
    if (i < 0) { std::fprintf(stderr, "sm64ds: co-op: voice group 0x%x did not fit the sound heap\n", have); return 0; }
    static const bool ds = std::getenv("SM64DS_COOP_DS_VOICES") != nullptr;   // (tests: the DS's one voice group)
    if (!sm64ds_coop_n() || ds) return 0;
    bool want[4] = {};
    for (int k = 0; k < gNumPlayers && k < 4; ++k) {
        const uint8_t *p = static_cast<const uint8_t *>(gPlayers[k]);
        want[(p ? p[0x6d9] : data_02092128[k]) & 3] = true;   // (daPly_c::mCharacter)
    }
    for (int ch = 0, n = 0; ch < 4; ++ch) {
        if (!want[ch] || 0x30 + ch == have) continue;
        if (n++ == i) {
            if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
                std::fprintf(stderr, "coop %llu: voice group 0x%x beside 0x%x\n", (unsigned long long)g_frames, 0x30 + ch, have);
            return 0x30 + ch;
        }
    }
    return 0;
}
// A block's prize thrown "towards the camera" (daObjHatenaBlock_c: the cap at the camera's yaw + 0x8000; the power
// flower turned to face it -- the co-op checklist's item 4): on the DS the one camera is the hitter's. In co-op the
// camera of the picture the hitter is in -- the player nearest the block (the block keeps only the hitter's character,
// not who): their group's leader's camera, player 1's when that is player 1's picture (fallback). C++ linkage: the
// hostfixes declare it at block scope.
int sm64ds_coop_cam_yaw(const void *actor, int fallback) {
    if (!sm64ds_coop_n() || g_cam_depth) return fallback;
    const int lead = coop_picture_of(sm64ds_coop_nearest(actor));
    int16_t yaw = static_cast<int16_t>(fallback);
    if (lead > 0 && lead < g_cam_n && lead < 4 && g_cam_have[lead]) std::memcpy(&yaw, g_cam_save[lead] + (0x17c - 0x50), sizeof yaw);   // (dCamera_c::mAngleY)
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
        std::fprintf(stderr, "coop %llu: prize towards player %d's camera (yaw %d; player 1's %d)\n", (unsigned long long)g_frames, (lead > 0 && yaw != static_cast<int16_t>(fallback)) ? lead + 1 : 1, yaw, static_cast<int16_t>(fallback));
    return yaw;
}
static int g_group_steady;
static bool g_coop_split_all;
// indoors for the group camera and grouping: the renderer's roof check, or the castle's rooms (1F, B1, 2F), Big Boo's
// mansion and Hazy Maze Cave (the lobby read as outdoors: its painted sky)
static bool coop_indoors() {
    extern int8_t gCurrentAreaId;
    const int s = gCurrentSublevel;
    return g_cam_indoors || s == 2 || s == 4 || s == 5 || s == 13 || (s == 12 && gCurrentAreaId == 1);
}
static bool coop_in_view(const int *v, const int32_t *p, float *sx, float *sy);
static bool coop_wall_before(const int *v, const int32_t *p, bool look = false);
static void coop_arrive_check();
// The plan again for the camera as it settles (the arrival hold, before anyone has landed): the entry camera turns
// in some levels (Shifting Sand Land's swings a quarter turn from behind player 1 as they fall), so the places
// planned along player 1's facing can stand in a line down the real view. Once its direction holds for 6 steps, the
// plan is made along it and anyone whose place changes is moved there (x and z; in the air they keep falling, on the
// ground they keep their height). Once per arrival.
extern "C" void func_02035860(void *mesh, const void *pos);
static bool coop_view0_dir(double *fx, double *fz);   // (player 1's picture as last drawn: where it looks, level)
static void coop_replan_step(bool start) {
    extern void *gPlayers[];
    static int steady, done;
    static double lx, lz;
    if (start) { steady = 0; done = 0; lx = lz = 0; }
    if (done || g_plan_n < 1 || (std::getenv("SM64DS_COOP_SPOTS") && *std::getenv("SM64DS_COOP_SPOTS") == '0')) return;
    double fx, fz;
    if (!coop_view0_dir(&fx, &fz)) return;
    steady = fx * lx + fz * lz > 0.9995 ? steady + 1 : 0;   // (within about 2 degrees of last step's)
    lx = fx; lz = fz;
    if (steady < 6) return;
    done = 1;
    decltype(g_plan) was;
    std::memcpy(&was, &g_plan, sizeof was);
    coop_plan_dir(g_plan_e, g_plan_n, g_plan_n > 1, fx, fz);
    static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr;
    if (tr) std::fprintf(stderr, "coop %llu: arrival camera settled (looking %.2f %.2f)\n", (unsigned long long)g_frames, fx, fz);
    for (int k = 1; k < gNumPlayers && k < 4; ++k) {
        uint8_t *pl = static_cast<uint8_t *>(gPlayers[k]);
        if (!pl || (g_plan[k].x == was[k].x && g_plan[k].z == was[k].z)) continue;
        int32_t *pp = reinterpret_cast<int32_t *>(pl + 0x5c);
        pp[0] = g_plan[k].x << 12;
        pp[2] = g_plan[k].z << 12;
        if (!pl[0x6de] && g_plan[k].spot > 0) pp[1] = g_plan_e[8 * g_plan[k].spot + 2] << 12;   // (standing, onto a spot: its height)
        func_02035860(pl + 0x380, pp);
        if (tr) std::fprintf(stderr, "coop %llu: player %d moved for the camera to %s (%d, %d)\n", (unsigned long long)g_frames, k + 1,
                             g_plan[k].spot > 0 ? "the level's spot" : "beside player 1", g_plan[k].x, g_plan[k].z);
    }
}
static bool g_part_now;   // (coop_close_step: a player of a shared picture already out of it -- part at once)
static void coop_regroup(const int8_t *want, bool cut);
static bool coop_can_glide(int k);
static int16_t coop_input_yaw(int k);
// (test runs: SM64DS_COOP_VIEW_TRACE -- each step, every player's place, group, fuse and picture as last drawn: a script
//  works out from it who was in their picture and how fast each picture moved -- port/tests/coop_view.py)
static void coop_view_trace() {
    static const bool on = std::getenv("SM64DS_COOP_VIEW_TRACE") != nullptr;
    extern void *gPlayers[];
    const int c = sm64ds_coop_n();
    if (!on || c < 2) return;
    for (int k = 0; k < c && k < gNumPlayers && k < 4; ++k) {
        if (!gPlayers[k]) continue;
        const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[k]);
        const int32_t *p = reinterpret_cast<const int32_t *>(pl + 0x5c);
        const int *v = g_viewk[k];
        std::fprintf(stderr, "cv %llu %d %d %.3f %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n", (unsigned long long)g_frames, k, g_group[k], g_fuse[k],
                     p[0] >> 12, p[1] >> 12, p[2] >> 12, static_cast<int>(g_frames - g_viewk_at[k]), v[0] >> 12, v[1] >> 12, v[2] >> 12, v[3] >> 12, v[4] >> 12, v[5] >> 12,
                     sm64ds_true_fov, sm64ds_true_aspect, coop_up(k, false), rt::g_native,
                     g_meter_frame_seen() && !(gGamePaused | data_0209f20c), gCurrentSublevel);
    }
}
extern "C" int _ZN7daPly_c16IsInsideOfCannonEv(void *);
extern "C" int _ZN7daPly_c22IsBeingShotOutOfCannonEv(void *);
static bool coop_talk_scene();
static void coop_close_step() {
    coop_view_trace();
    g_part_now = false;
    extern void *gPlayers[];
    const int c = sm64ds_coop_n();
    if (c < 2) { for (int k = 0; k < 4; ++k) g_group[k] = static_cast<int8_t>(k); g_coop_close = false; return; }
    if (!gPlayers[0]) return;   // (a stage loading: as it was -- the team arrives side by side)
    auto pos = [&](int k, int i) { return reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[k]) + 0x5c)[i] >> 12; };
    // Arriving (an entrance placed the team -- sm64ds_coop_entrance_spot): one picture from the first frame, held while
    // player 1 is still coming in (in the air: a painting's drop) and a quarter of a second more, 4 s at most; the
    // groups before (the castle's) don't carry over. Always split: everyone their own from the first frame too (a level
    // opened on one picture and split when player 1 had landed)
    static int hold = 0, landed = 0, settle = -1;
    if (settle > 0 && --settle == 0) coop_arrive_check();
    if (g_arrive) {
        g_arrive = false;
        hold = 240; landed = 0; settle = -1;
        for (int k = 0; k < 4; ++k) { g_group[k] = g_group_want[k] = static_cast<int8_t>(k < c && !g_coop_split_all ? 0 : k); g_fuse[k] = g_fuse_q[k] = 0; g_fuse_dir[k] = 0; g_frame[k].snap = true; g_yaw_keep[k] = false; }
        g_group_steady = 0;
        if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
            std::fprintf(stderr, "coop %llu: arrived: %s\n", (unsigned long long)g_frames, g_coop_split_all ? "split" : "one picture");
    }
    if (hold > 0) {
        --hold;
        coop_replan_step(hold == 239);
        landed = static_cast<const uint8_t *>(gPlayers[0])[0x6de] ? 0 : landed + 1;   // (daPly_c: in the air)
        if (landed < 15 && hold > 0) { g_coop_close = !g_coop_split_all; return; }
        hold = 0;
        settle = 45;   // (the check: once everyone has landed and stood up)
        if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
            std::fprintf(stderr, "coop %llu: arrival held till now\n", (unsigned long long)g_frames);
    }
    int8_t lead[4];
    for (int k = 0; k < 4; ++k) lead[k] = static_cast<int8_t>(k);
    std::function<int(int)> root = [&](int k) { while (lead[k] != k) k = lead[k]; return k; };
    auto join = [&](int a, int b) { a = root(a); b = root(b); if (a != b) lead[std::max(a, b)] = static_cast<int8_t>(std::min(a, b)); };
    bool up[4] = {};
    for (int k = 0; k < c && k < gNumPlayers; ++k) up[k] = gPlayers[k] && coop_up(k, false);
    auto aims = [&](int k) { return _ZN7daPly_c16IsInsideOfCannonEv(gPlayers[k]) || _ZN7daPly_c22IsBeingShotOutOfCannonEv(gPlayers[k]); };
    if (!g_coop_split_all)
        for (int a = 0; a < c && a < gNumPlayers; ++a)
            for (int b = a + 1; b < c && b < gNumPlayers; ++b) {
                if (!up[a] || !up[b]) continue;
                if (aims(a) || aims(b)) { g_part_now |= g_group[a] == g_group[b]; continue; }   // (looking out of a cannon: their own picture, to aim by)
                if (static_cast<const uint8_t *>(gPlayers[a])[0xcc] != static_cast<const uint8_t *>(gPlayers[b])[0xcc]) continue;
                const int64_t dx = pos(a, 0) - pos(b, 0), dy = pos(a, 1) - pos(b, 1), dz = pos(a, 2) - pos(b, 2);
                // (together while the group camera can frame them: outdoors it pulls back to ~920 apart, indoors not
                //  at all -- the camera's reach, with room between joining and parting so it does not flicker)
                const bool inside = coop_indoors(), same = g_group[a] == g_group[b],
                           joining = !same && g_fuse_dir[std::max(g_group[a], g_group[b])] > 0 && std::min(g_group[a], g_group[b]) == 0;
                const int64_t lim = inside ? (same || joining ? 900 : 650) : (same || joining ? 1600 : 1100);
                const int64_t d2 = dx * dx + dy * dy + dz * dz;
                static double gap[4][4];   // (how far apart a step ago: running apart, they are not about to share)
                const double d = std::sqrt(static_cast<double>(d2)), going = d - gap[a][b];
                gap[a][b] = d;
                if (d2 >= lim * lim) continue;
                if (!same && !joining && going > 6 && d > 350) continue;
                if (!same && !joining && (g_since_split < 60 || g_msg_hold)) continue;   // (two seconds apart at least: no flicking to and fro)
                // ... and both in sight in the one picture: to join, in the picture they would share (g_view_all; for groups
                // without player 1, the leader's as it is), well inside its edges and no wall before them; once together, to
                // its edge. (Whether they would be was asked of player 1's picture as it was, before it moved to take them in)
                const int L = g_group[a];
                const bool all = L == 0 && !same, have_all = g_view_all_at + 8 >= g_frames;
                const int *v = all ? (have_all ? g_view_all : nullptr) : (g_viewk_at[L] + 8 >= g_frames ? g_viewk[L] : nullptr);
                if (same && g_cam_cut_at && g_cam_cut_at + 6 >= g_frames) { join(a, b); continue; }   // (just joined: its picture not drawn yet)
                if (!v && !same) continue;
                if (all && !joining && (g_cam_tight || coop_wall_before(v, reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[0]) + 0x5c), true))) continue;
                bool off = false;
                for (int w : {a, b}) {
                    if (!v) break;
                    float sx = 0, sy = 0;
                    const int32_t *pw = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[w]) + 0x5c);
                    if (!coop_in_view(v, pw, &sx, &sy)) continue;
                    // (right beside each other, or only just joined: a little past the edge rather than to and fro)
                    const bool lax = same && (d < 250 || g_since_join < 45);
                    const float edge = lax ? 1.15f : same || joining ? 0.88f : 0.72f, far_ = std::max(std::fabs(sx), std::fabs(sy));
                    if (far_ > edge) {
                        off = true;
                        if (same && !lax && far_ > 0.96f) g_part_now = true;   // (at the picture's edge: no waiting)
                    }
                    static int hidden[4];   // (steps player w has been behind a wall in the picture they share)
                    const bool wall = coop_wall_before(v, pw);
                    hidden[w] = same && wall ? hidden[w] + 1 : 0;
                    if (same ? hidden[w] > 40 && w != L : wall) off = true;
                }
                if (off) continue;
                join(a, b);
            }
    for (int k = 0; k < c && k < gNumPlayers; ++k) {   // (down, bubbled or out: with the nearest teammate up -- player 1 always leads their own)
        if (up[k] || !gPlayers[k] || k == 0) continue;
        int best = -1; int64_t bd = INT64_MAX;
        for (int j = 0; j < c && j < gNumPlayers; ++j) {
            if (!up[j] || j == k) continue;
            const int64_t dx = pos(j, 0) - pos(k, 0), dz = pos(j, 2) - pos(k, 2), d = dx * dx + dz * dz;
            if (d < bd) { bd = d; best = j; }
        }
        if (best >= 0 && !g_coop_split_all) join(k, best);
    }
    int8_t want[4];
    for (int k = 0; k < 4; ++k) want[k] = static_cast<int8_t>(k < c ? root(k) : k);
    if (static const bool tr = std::getenv("SM64DS_GROUP_TRACE") != nullptr; tr && g_frames % 20 < 2)
        std::fprintf(stderr, "group %llu: indoors %d fuse %.2f want %d %d %d (up %d %d %d) p1 %d %d p2 %d %d p3 %d %d\n", (unsigned long long)g_frames, (int)coop_indoors(), g_fuse[1], want[0], want[1], want[2], up[0], up[1], up[2],
                     pos(0, 0), pos(0, 2), c > 1 ? pos(1, 0) : 0, c > 1 ? pos(1, 2) : 0, c > 2 ? pos(2, 0) : 0, c > 2 ? pos(2, 2) : 0);
    if (coop_talk_scene()) std::memcpy(want, g_group, 4);   // (a talk's scene -- the cannon shown: the parts as they were till it is over)
    if (g_since_split < 1000) ++g_since_split;
    if (g_since_join < 1000) ++g_since_join;
    // (someone reading, and a moment after as the camera leaves the sign: the parts stay as they are)
    if (coop_msg_owner() >= 0 || coop_talker() >= 0) g_msg_hold = 20; else if (g_msg_hold) --g_msg_hold;
    int parts = 0, other = 0;   // (the parts now; with two, the one that is not player 1's)
    for (int k = 0; k < c; ++k) if (g_group[k] == k) { ++parts; if (k) other = k; }
    bool one = true;
    for (int k = 0; k < c; ++k) one &= want[k] == 0;
    const bool steady = std::memcmp(want, g_group_want, 4) == 0;
    if (!steady) { std::memcpy(g_group_want, want, 4); g_group_steady = 0; }
    if (parts == 2 && g_fuse_dir[other] > 0 && !one) g_fuse_dir[other] = -1;   // (apart again while joining: back, from where it is)
    if (std::memcmp(want, g_group, 4) != 0) {
        int more = 0;   // (parting, sooner than joining: someone is near the picture's edge)
        for (int k = 0; k < c; ++k) more += want[k] == k;
        if (steady) ++g_group_steady;
        if (parts == 2 && one && g_fuse_dir[other] > 0) {
            if (g_fuse_q[other] >= 1.0f) coop_regroup(want, false);   // (one picture already)
        } else if (g_group_steady >= (more > parts ? 5 : 15) || g_part_now) {
            if (parts == 2 && one && coop_can_glide(other)) g_fuse_dir[other] = 1;
            else coop_regroup(want, true);
        }
    }
    bool all = true;
    for (int k = 0; k < c; ++k) all &= g_group[k] == 0;
    g_coop_close = all;
}
// The camera of player k's part taken from the picture it is leaving: that camera, moved to stand to k as it stood to its
// own player (rt/split_cam.cpp cam_from). It had gone its own way meanwhile, unseen, and the picture swung to it -- up to
// 140 degrees in one step
static void coop_regroup(const int8_t *want, bool cut) {
    extern void *gPlayers[];
    const int c = sm64ds_coop_n();
    int was = 0, now = 0, lone = 0;
    for (int k = 0; k < c; ++k) { was += g_group[k] == k; now += want[k] == k; if (k && want[k] == k) lone = k; }
    int8_t old[4];
    std::memcpy(old, g_group, 4);
    int16_t yaw_was[4] = {};
    for (int k = 0; k < c; ++k) yaw_was[k] = coop_input_yaw(k);
    bool glide = false;
    if (now > was) {
        for (int k = 1; k < c; ++k) if (want[k] == k && old[k] != k && gPlayers[k]) rt::cam_from(k, old[k]);
        // (one picture to two, both in it: the halves slide apart from it. Otherwise a cross-fade)
        float sx = 9, sy = 9;
        if (was == 1 && now == 2 && !g_coop_split_all && coop_up(0) && coop_up(lone) && g_viewk_at[0] + 8 >= g_frames &&
            static_cast<const uint8_t *>(gPlayers[lone])[0xcc] == static_cast<const uint8_t *>(gPlayers[0])[0xcc])
            coop_in_view(g_viewk[0], reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[lone]) + 0x5c), &sx, &sy);
        glide = std::fabs(sx) < 1.4f && std::fabs(sy) < 1.4f;
        g_since_split = 0;
    }
    std::memcpy(g_group, want, 4);
    for (int k = 0; k < 4; ++k) { g_fuse_dir[k] = 0; g_fuse_q[k] = g_fuse[k] = 0; }
    if (now > was) {
        g_frame_all = g_frame[0];
        for (CoopFrame &f : g_frame) f.snap = true;
        if (glide) { g_fuse_q[lone] = g_fuse[lone] = 1; g_fuse_dir[lone] = -1; }
    } else if (g_since_join = 0; now == 1 && g_view_all_at + 8 >= g_frames) g_frame[0] = g_frame_all;
    else for (CoopFrame &f : g_frame) f.snap = true;
    g_cam_cut_at = g_frames;
    if (cut && now < was)   // (another camera's picture at once: the stick's way kept)
        for (int k = 1; k < c; ++k) if (want[k] != old[k]) { g_yaw_keep[k] = true; g_yaw_kept[k] = yaw_was[k]; g_yaw_stick[k] = std::atan2(g_coop_sy[k], g_coop_sx[k]); }
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
        std::fprintf(stderr, "coop %llu: groups %d %d %d %d (%s)\n", (unsigned long long)g_frames, g_group[0], g_group[1], g_group[2], g_group[3], glide ? "the halves slide apart" : cut ? "a cross-fade" : "joined");
}
// two parts about to be one: may part k's picture glide into the shared one -- both looking much the same way, and not far
// off? Otherwise it cross-fades: a camera swinging round to another's is what made people feel ill
static bool coop_can_glide(int k) {
    if (g_view_all_at + 8 < g_frames || g_viewk_at[k] + 8 < g_frames || !coop_up(0) || !coop_up(k)) return false;
    const int *a = g_viewk[k], *b = g_view_all, *o = g_viewk[0];
    auto turn = [](const int *p, const int *q) {
        double d = 0, m = 0, n = 0;
        for (int i = 0; i < 3; ++i) { const double x = double(p[i] - p[i + 3]), y = double(q[i] - q[i + 3]); d += x * y; m += x * x; n += y * y; }
        return m > 0 && n > 0 ? std::acos(std::clamp(d / std::sqrt(m * n), -1.0, 1.0)) * 57.2958 : 180.0;
    };
    double far_ = 0;
    for (int i = 0; i < 3; ++i) { const double d = (a[3 + i] - b[3 + i]) / 4096.0; far_ += d * d; }
    return turn(a, b) < 25 && turn(o, b) < 25 && far_ < 1500.0 * 1500.0;
}
// The moving split line (the host's, two parts): the part on the window's left draws its HUD in the left corner --
// the counters column (right of x 0xa0) moved to the left edge, the POWER meter (the middle) left of centre. The host
// says which leaders' parts are on the left (game_coop_hud_left); only in play, in the co-op adventure
static uint32_t g_hud_left;
static bool g_line_mode;   // (the moving split line is up -- bit 4 of the host's mask; fixed parts are whole pictures)
// (bit 5: two parts above and below -- the host draws each part's lives rows and pies itself, full size at the half's
//  top-left, so the game's own rows (the counters' column) are left out; game_coop_row gives the host what they show)
static bool g_rows_mode;
static bool g_rows_host;   // (bit 6: fixed quarters, 3-4 players -- the host draws each part's lives rows, as above and below)
EXPORT("game_coop_hud_left") void game_coop_hud_left(uint32_t mask) {
    g_hud_left = mask & 0xF; g_line_mode = (mask >> 4) & 1; g_rows_mode = (mask >> 5) & 1; g_rows_host = (mask >> 6) & 1;
}
extern "C" uint8_t gMsgBoxLeft, gMsgBoxTop, gMsgBoxCenterX, gMsgBoxCenterY;   // (Message.cpp: the box's left / top edges, its middle)
// two parts above and below, a message up in one's own picture: bit 16 that, bit 17 this layout, bits 8-9 its owner's
// part (whose half the darkening keeps to); 0 otherwise -- side by side the message is drawn on its own (coop_msg_lifted)
EXPORT("game_coop_msg_line") uint32_t game_coop_msg_line(void) {
    const int o = coop_msg_owner();
    if (!g_rows_mode || o < 0 || !sm64ds_coop_team_hud() || coop_msg_overlay()) return 0;
    return 0x30000u | static_cast<uint32_t>(g_group[o] & 3) << 8;
}
extern "C" int sm64ds_coop_team_hud(void);
static bool coop_msg_in_box(int x, int y) {   // (a sprite on the message box: its next-page arrow, a choice's cursor)
    const int x1 = gMsgBoxLeft, x2 = 2 * gMsgBoxCenterX - gMsgBoxLeft, y1 = gMsgBoxTop, y2 = 2 * gMsgBoxCenterY - gMsgBoxTop;
    return x >= x1 - 8 && x <= x2 + 8 && y >= y1 - 8 && y <= y2 + 8;
}
extern "C" void sm64ds_hud_shift(int *x, int *y) {
    // (a message drawn on its own: its sprites left where they are -- each part's picture hides them, game_coop_msg_view
    //  draws them: present.cpp)
    if (sm64ds_coop_n() && coop_msg_overlay() && coop_msg_in_box(*x, *y)) return;
    if ((g_rows_mode || g_rows_host) && sm64ds_coop_n() && gLocalPlayerId <= 3 && *x >= 0xa0 && *y < 0x60 && !(gGamePaused || data_0209f20c) &&
        sm64ds_coop_team_hud() && g_meter_frame_seen()) {
        // (above and below: the counters' column -- the part's lives rows -- the host's, full size at the half's corner)
        // (the cannon's scope up: its circle reaches into the column's lower rows -- only the top rows go then)
        if (extern uint8_t data_0209f274; *y < 0x30 || !data_0209f274) { *x = 400; return; }
    }
    if (static const bool tr = std::getenv("SM64DS_HUD_SHIFT_TRACE") != nullptr; tr && g_frames % 50 == 0)
        std::fprintf(stderr, "hudshift %llu: mask %u local %d x %d y %d coop %d seen %d\n", (unsigned long long)g_frames, g_hud_left, gLocalPlayerId, *x, *y, sm64ds_coop_n(), g_meter_frame_seen());
    if (!g_hud_left || !sm64ds_coop_n() || gLocalPlayerId > 3 || !(g_hud_left >> gLocalPlayerId & 1) || !g_meter_frame_seen()) return;
    // (the HUD only: paused or at a course clear the meter still draws, but the sprites are the pause's or the prompt's --
    // the castle's page had its right arrow pulled to the left edge and its stars and coins off centre)
    if (gGamePaused || data_0209f20c) return;
    if (!sm64ds_coop_team_hud()) return;   // (the groups merged this frame, before the host knew: one picture, the HUD at its right)
    // (the cannon's scope up for this picture's player: its crosshair, in the screen's middle band, stays on the
    // scope's middle -- it went 32 dots left with the counters, off the circle)
    if (extern uint8_t data_0209f274; data_0209f274 && *y >= 0x30 && *y < 0xa0) return;
    if (*x >= 0xa0) *x -= 0xc6;   // (the counters' column to the left edge, as far in from it as on the right)
    else if (*x >= 0x40) *x -= 0x20;
}
// The group camera (one camera for the players sharing a part): the leader's camera as the game moves it,
// its view then aimed at the middle of the group and pulled back as the group spreads -- outdoors up to 1000 units
// (past that the group splits: coop_close_step's distances follow it), indoors only leaning half way toward the
// middle with no pulling back (the walls: tight rooms split sooner instead); never through a wall (the camera's own
// line check, a step short of what it meets). Eased, per part. The game's special cameras (cutscenes, cannons, a
// paused game) are left alone, the eased amounts going back to nothing.
extern "C" int sm64ds_cam_line(void *cam, const int *a, const int *b, int *hit);
// the camera's player (gLocalPlayerId: another player's while their camera is swapped in) in a cannon -- aiming it or
// shot out of it: its camera the game's own, which the right stick doesn't turn
static bool cam_player_in_cannon() {
    extern void *gPlayers[];
    void *p = gPlayers[gLocalPlayerId];
    return p && (_ZN7daPly_c16IsInsideOfCannonEv(p) || _ZN7daPly_c22IsBeingShotOutOfCannonEv(p));
}
// ... in the DS's look (X: daPly_c::St_CameraZoom -- standing, the camera close behind him, the stick tilting it up to
// ~39 degrees and round; the castle lobby's sun takes him to the sky from it): its camera the game's own, which the
// Modern camera's rules leave as it is (they read the look up as an arm squeezed against him, or turned the view back
// down to keep him in the picture -- the bright ceiling over the lobby's sun couldn't be seen)
extern "C" int sm64ds_player_looking(void *);   // (hostfix_manual.json)
static bool look_rules_on() {   // (test runs: SM64DS_CAM_LOOK=0, the Modern camera as it was in the look)
    static const bool off = std::getenv("SM64DS_CAM_LOOK") && std::atoi(std::getenv("SM64DS_CAM_LOOK")) == 0;
    return !off;
}
static bool cam_player_looking() {
    extern void *gPlayers[];
    void *p = gPlayers[gLocalPlayerId];
    return p && look_rules_on() && sm64ds_player_looking(p);
}
static int g_view_in[6];     // player 1's view as it went into the rest of the chain (the wall clearance, the keep-in-view)
static bool g_fusing_now;    // player 1's picture is gliding into the shared one, or out of it
static void coop_frame_view(void *cam, int *sp, CoopFrame &f, bool all);
static void coop_half_follow(int k, int *sp);
// Player 1's pass (always first) works out the one picture too while there are two parts: whether both would be in sight
// in it (coop_close_step), and what the two glide into or out of. The other part's glide is the chain's last step
// (sm64ds_coop_view_done), so that at the full fuse both halves are the very same picture
void sm64ds_coop_group_cam(void *cam, int *sp) {
    const int k = gLocalPlayerId;
    if (!sm64ds_coop_n() || k < 0 || k > 3) return;
    if (k) { coop_frame_view(cam, sp, g_frame[k], false); coop_half_follow(k, sp); return; }
    int parts = 0, other = 0;
    for (int j = 0; j < sm64ds_coop_n() && j < 4; ++j) if (g_group[j] == j) { ++parts; if (j) other = j; }
    int own[6];
    std::memcpy(own, sp, sizeof own);
    coop_frame_view(cam, sp, g_frame[0], false);
    coop_half_follow(0, sp);
    g_fusing_now = false;
    if (parts == 2 && !g_coop_split_all) {
        extern void *gPlayers[];
        const bool scope = gPlayers[0] && (_ZN7daPly_c16IsInsideOfCannonEv(gPlayers[0]) || _ZN7daPly_c22IsBeingShotOutOfCannonEv(gPlayers[0]));
        const bool held = gGamePaused | data_0209f20c;
        if (g_view_all_at + 8 < g_frames && !g_fuse_dir[other]) g_frame_all.snap = true;
        coop_frame_view(cam, own, g_frame_all, true);
        std::memcpy(g_view_all, own, sizeof own);
        if (!scope) g_view_all_at = g_frames;   // (a cannon's view: not one to join in)
        if (g_fuse_dir[other] && !held) {
            float &q = g_fuse_q[other];
            q = static_cast<float>(std::clamp(q + g_fuse_dir[other] * rt::cstep(1.0) / kFuseSteps, 0.0, 1.0));
            if (scope) q = 0;
            g_fuse[other] = q * q * (3 - 2 * q);
            if (g_fuse_dir[other] < 0 && q <= 0) g_fuse_dir[other] = 0;
        }
        if (g_fuse[other] > 0) {
            g_fusing_now = true;
            for (int i = 0; i < 6; ++i) sp[i] += static_cast<int>((static_cast<double>(g_view_all[i]) - sp[i]) * g_fuse[other]);
        }
    }
    std::memcpy(g_view_in, sp, sizeof g_view_in);
}
// the keep-in-view after the clearance, for player 1's own picture only: less of it the nearer the shared one
void sm64ds_coop_keep_part(const int *before, int *sp) {
    if (!g_fusing_now || gLocalPlayerId || !sm64ds_coop_n()) return;
    float f = 0;
    for (float v : g_fuse) f = std::max(f, v);
    for (int i = 0; i < 6; ++i) sp[i] += static_cast<int>((static_cast<double>(before[i]) - sp[i]) * f);
}
bool sm64ds_coop_cam_cut() { return g_cam_cut_at && g_cam_cut_at + 4 >= g_frames; }
// ... the view as the chain leaves it (the wall clearance and the keep-in-view after the group camera move it on: the
// user ran clean off the shared picture before it split -- the check measured the view from before those)
void sm64ds_coop_view_done(int *sp) {
    const int k = gLocalPlayerId;
    if (!sm64ds_coop_n() || k < 0 || k > 3) return;
    if (k == 0) {   // (what the clearance did to player 1's picture is done to the shared one)
        auto arm = [](const int *v) { return std::sqrt(std::pow(double(v[3] - v[0]), 2) + std::pow(double(v[4] - v[1]), 2) + std::pow(double(v[5] - v[2]), 2)); };
        g_cam_tight = arm(sp) < 0.8 * arm(g_view_in);
        if (g_fusing_now) for (int i = 0; i < 6; ++i) g_view_all[i] += sp[i] - g_view_in[i];
    } else if (g_group[k] == k && g_fuse[k] > 0 && g_view_all_at + 4 >= g_frames)
        for (int i = 0; i < 6; ++i) sp[i] += static_cast<int>((static_cast<double>(g_view_all[i]) - sp[i]) * g_fuse[k]);
    std::memcpy(g_viewk[k], sp, sizeof g_viewk[k]);
    g_viewk_at[k] = g_frames;
}
static bool coop_view0_dir(double *fx, double *fz) {
    if (g_viewk_at[0] + 2 < g_frames) return false;
    const double x = double(g_viewk[0][0] - g_viewk[0][3]), z = double(g_viewk[0][2] - g_viewk[0][5]), l = std::hypot(x, z);
    if (l < 4096) return false;
    *fx = x / l; *fz = z / l;
    return true;
}
// where a player (game units, 20.12) sits in a view's picture: -1..1 across and down (|v| > 1 off the picture; 9 behind it)
static bool coop_in_view(const int *v, const int32_t *p, float *sx, float *sy) {   // (v: look-at 0..2, position 3..5)
    double f[3] = {double(v[0] - v[3]), double(v[1] - v[4]), double(v[2] - v[5])};
    const double fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (fl < 1) return false;
    for (double &x : f) x /= fl;
    double r[3] = {f[2], 0, -f[0]};   // (right: forward x up, up +y)
    const double rl = std::sqrt(r[0] * r[0] + r[2] * r[2]);
    if (rl < 1e-6) return false;
    r[0] /= rl; r[2] /= rl;
    const double u[3] = {r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
    const double d[3] = {double(p[0] - v[3]), double(p[1] + (50 << 12) - v[4]), double(p[2] - v[5])};   // (their middle)
    const double z = d[0] * f[0] + d[1] * f[1] + d[2] * f[2];
    if (z <= 0) { *sx = *sy = 9; return true; }
    const double tv = std::tan(sm64ds_true_fov * 6.283185307179586 / 65536.0), th = tv * sm64ds_true_aspect / 4096.0;
    *sx = static_cast<float>(-(d[0] * r[0] + d[2] * r[2]) / (z * th));
    *sy = static_cast<float>((d[0] * u[0] + d[1] * u[1] + d[2] * u[2]) / (z * tv));
    return true;
}
// The arrival check (SM64DS_COOP_TRACE, the sweep's arrive cases): when the arrival has settled, where each player
// is, the nearest other on the ground, and how they are seen in their picture -- a body box (80 wide, 120 high) on
// screen, the share of it inside the picture, covered by a nearer player's box, and under the HUD's corners (the map
// bottom right, the coins top right, as -1..1 rectangles from the 2-4P shots)
static void coop_arrive_check() {
    extern void *gPlayers[];
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; !tr) return;
    const int c = sm64ds_coop_n();
    struct B { bool ok; double x0, x1, y0, y1, z; } b[4] = {};
    auto box = [&](int k) {
        B r{};
        const int L = g_group[k] & 3;
        if (!gPlayers[k] || g_viewk_at[L] + 8 < g_frames) return r;
        const int32_t *p = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[k]) + 0x5c);
        const int *v = g_viewk[L];
        double f[3] = {double(v[0] - v[3]), double(v[1] - v[4]), double(v[2] - v[5])};
        const double fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        if (fl < 1) return r;
        for (double &x : f) x /= fl;
        double rr[3] = {f[2], 0, -f[0]};
        const double rl = std::sqrt(rr[0] * rr[0] + rr[2] * rr[2]);
        if (rl < 1e-6) return r;
        rr[0] /= rl; rr[2] /= rl;
        const double u[3] = {rr[1] * f[2] - rr[2] * f[1], rr[2] * f[0] - rr[0] * f[2], rr[0] * f[1] - rr[1] * f[0]};
        const double d[3] = {double(p[0] - v[3]) / 4096, double(p[1] - v[4]) / 4096 + 50, double(p[2] - v[5]) / 4096};
        const double z = d[0] * f[0] + d[1] * f[1] + d[2] * f[2];
        if (z <= 1) return r;
        const double tv = std::tan(sm64ds_true_fov * 6.283185307179586 / 65536.0), th = tv * sm64ds_true_aspect / 4096.0;
        const double sx = -(d[0] * rr[0] + d[2] * rr[2]) / (z * th), sy = (d[0] * u[0] + d[1] * u[1] + d[2] * u[2]) / (z * tv);
        const double w = 40 / (z * th), h = 60 / (z * tv);
        return B{true, sx - w, sx + w, sy - h, sy + h, z};
    };
    auto over = [](const B &a, double x0, double x1, double y0, double y1) {
        const double w = std::min(a.x1, x1) - std::max(a.x0, x0), h = std::min(a.y1, y1) - std::max(a.y0, y0);
        return w > 0 && h > 0 ? w * h / ((a.x1 - a.x0) * (a.y1 - a.y0)) : 0.0;
    };
    for (int k = 0; k < c && k < 4; ++k) b[k] = box(k);
    for (int k = 0; k < c && k < 4 && k < gNumPlayers; ++k) {
        if (!gPlayers[k]) continue;
        const int32_t *p = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[k]) + 0x5c);
        int nj = -1; double nd = 1e9;
        for (int j = 0; j < c && j < 4 && j < gNumPlayers; ++j) {
            if (j == k || !gPlayers[j]) continue;
            const int32_t *q = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[j]) + 0x5c);
            const double dd = std::hypot((p[0] - q[0]) / 4096.0, (p[2] - q[2]) / 4096.0);
            if (dd < nd) { nd = dd; nj = j; }
        }
        double cov = 0, hud = 0, in = 0; int cj = -1;
        if (b[k].ok) {
            in = over(b[k], -1, 1, -1, 1);
            for (int j = 0; j < c && j < 4; ++j)
                if (j != k && b[j].ok && b[j].z < b[k].z && (g_group[j] & 3) == (g_group[k] & 3)) {
                    const double o = over(b[k], b[j].x0, b[j].x1, b[j].y0, b[j].y1);
                    if (o > cov) { cov = o; cj = j; }
                }
            hud = std::max(over(b[k], 0.52, 0.98, -0.98, -0.32), over(b[k], 0.70, 0.98, 0.82, 0.98));
        }
        std::fprintf(stderr, "coop %llu: arrival check: player %d at %d %d, nearest player %d %.0f apart, screen %.2f %.2f, seen %.0f%%, covered %.0f%% (by player %d), under the HUD %.0f%%\n",
                     (unsigned long long)g_frames, k + 1, p[0] >> 12, p[2] >> 12, nj + 1, nd, b[k].ok ? (b[k].x0 + b[k].x1) / 2 : 9.0,
                     b[k].ok ? (b[k].y0 + b[k].y1) / 2 : 9.0, in * 100, cov * 100, cj + 1, hud * 100);
    }
}
// Two halves one above the other: each shows only half its picture's height (0.40-0.90 of the way down, lineStep), so a high
// jump went off the top of it. The camera rises and sinks with its player as far as it takes to keep them in the half --
// moved, never turned
static void coop_half_follow(int k, int *sp) {
    extern void *gPlayers[];
    if (g_lift_at[k] + 8 < g_frames) g_lift[k] = 0;
    g_lift_at[k] = g_frames;
    int parts = 0;
    for (int j = 0; j < sm64ds_coop_n() && j < 4; ++j) parts += g_group[j] == j;
    double want = 0;
    if ((gGamePaused | data_0209f20c) == 0) {
        if (parts == 2 && g_rows_mode && !g_coop_split_all && gPlayers[k] && g_meter_frame_seen() && !gRunningKuppaScript && !rt::cam_scene(gCamera) &&
            !_ZN7daPly_c16IsInsideOfCannonEv(gPlayers[k]) && !_ZN7daPly_c22IsBeingShotOutOfCannonEv(gPlayers[k])) {
            const int32_t *p = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[k]) + 0x5c);
            const double tv = std::tan(sm64ds_true_fov * 6.283185307179586 / 65536.0);
            const double z = std::sqrt(std::pow((p[0] - sp[3]) / 4096.0, 2) + std::pow((p[1] - sp[4]) / 4096.0, 2) + std::pow((p[2] - sp[5]) / 4096.0, 2));
            float sx = 0, sy = 0;
            if (z > 200 && coop_in_view(sp, p, &sx, &sy) && sy < 8) want = (sy - std::clamp(sy, 0.10f, 0.66f)) * -z * tv;   // (up: the view goes up)
            want = std::clamp(want, -500.0, 700.0);
        }
        g_lift[k] += (static_cast<float>(want) - g_lift[k]) * static_cast<float>(rt::cfrac(std::fabs(want) > std::fabs(g_lift[k]) ? 0.85 : 0.15));
    }
    const int v = static_cast<int>(g_lift[k] * 4096.0f);
    sp[1] += v; sp[4] += v;
}
// a wall between a view's place and a player's head
static bool coop_wall_before(const int *v, const int32_t *p, bool look) {   // (look: from the player to where the view looks instead)
    if (!gCamera) return false;
    const int head[3] = {p[0], p[1] + (90 << 12), p[2]};
    int hit[6];
    return sm64ds_cam_line(gCamera, look ? head : v + 3, look ? v : head, hit) != 0;
}
// A group's camera: its leader's, aimed at the group's middle and drawn back as far as it takes to have everyone inside the
// picture (all: everyone in play, from player 1's -- the one picture two parts would share). Each move eases
static void coop_frame_view(void *cam, int *sp, CoopFrame &f, bool all) {
    extern void *gPlayers[];
    const int k = gLocalPlayerId;
    if (!gPlayers[k]) return;
    const bool held = (gGamePaused | data_0209f20c) != 0;   // (paused: as it stood -- it had slid back to the leader alone behind the menu)
    bool special = !held && (!g_meter_frame_seen() || gVsExitScreenActive || gRunningKuppaScript ||
                         _ZN7daPly_c16IsInsideOfCannonEv(gPlayers[k]) || _ZN7daPly_c22IsBeingShotOutOfCannonEv(gPlayers[k]));
    const double q = 1.0 / 4096;
    double d[3] = {(sp[3] - sp[0]) * q, (sp[4] - sp[1]) * q, (sp[5] - sp[2]) * q};   // (from the look-at back to the camera)
    const double D = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (D > 1) for (double &x : d) x /= D;
    double c[3] = {0, 0, 0}, pts[4][3], L[3];
    const int32_t *lp = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[k]) + 0x5c);
    for (int i = 0; i < 3; ++i) L[i] = lp[i] * q;
    if (!held && rt::cam_scene(cam) && std::hypot(sp[0] * q - L[0], sp[2] * q - L[2]) > 500) special = true;   // (a scene's shot of somewhere else -- the cannon shown: as it is)
    int n = 0;
    for (int m = 0; m < gNumPlayers && m < 4 && !special; ++m) {
        if (!gPlayers[m] || (!all && g_group[m] != k) || (m != k && !coop_up(m, false))) continue;
        const int32_t *p = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[m]) + 0x5c);
        for (int i = 0; i < 3; ++i) { pts[n][i] = p[i] * q; c[i] += pts[n][i]; }
        ++n;
    }
    double want[3] = {0, 0, 0}, want_pull = 0;
    if (n >= 2 && D > 1) {
        const bool inside = coop_indoors();
        for (double &v : c) v /= n;
        const double lean = inside ? 0.8 : 1.0;
        want[0] = (c[0] - L[0]) * lean; want[1] = (c[1] - L[1]) * 0.5 * lean; want[2] = (c[2] - L[2]) * lean;
        const double hl = std::max(1e-6, std::hypot(d[0], d[2]));
        const double r[3] = {d[2] / hl, 0, -d[0] / hl}, u[3] = {d[1] * r[2], d[2] * r[0] - d[0] * r[2], -d[1] * r[0]};   // (across; up or down: both sides are asked the same)
        const double tv = std::tan(sm64ds_true_fov * 6.283185307179586 / 65536.0), th = tv * sm64ds_true_aspect / 4096.0;
        double need = 0, R = 0;
        for (int j = 0; j < n; ++j) {
            const double e[3] = {pts[j][0] - sp[0] * q - want[0], pts[j][1] + 50 - sp[1] * q - want[1], pts[j][2] - sp[2] * q - want[2]};
            const double back = e[0] * d[0] + e[1] * d[1] + e[2] * d[2];   // (how much nearer the camera than the look-at)
            const double x = std::fabs(e[0] * r[0] + e[2] * r[2]), y = std::fabs(e[0] * u[0] + e[1] * u[1] + e[2] * u[2]);
            need = std::max({need, back + x / (th * 0.62), back + y / (tv * 0.62), back + 380.0});
            R = std::max(R, std::sqrt((pts[j][0] - c[0]) * (pts[j][0] - c[0]) + (pts[j][1] - c[1]) * (pts[j][1] - c[1]) * 0.5 + (pts[j][2] - c[2]) * (pts[j][2] - c[2])));
        }
        want_pull = std::clamp(inside ? need - D : std::max(need - D, (R - 150.0) * 1.3), 0.0, inside ? 700.0 : 1100.0);
    }
    const bool snap = f.snap || f.at + 8 < g_frames;
    const float e = snap ? 1.0f : held ? 0.0f : static_cast<float>(cfrac(0.12));
    f.snap = false;
    f.at = g_frames;
    for (int i = 0; i < 3; ++i) f.shift[i] += (static_cast<float>(want[i]) - f.shift[i]) * e;
    for (int i = 0; i < 3; ++i) { const int v = static_cast<int>(f.shift[i] * 4096.0f); sp[i] += v; sp[3 + i] += v; }
    if (D <= 1) return;
    // (how far back a wall lets it go, looked for along the whole way it wants and a step past: it settles short of the
    //  wall. Looked for only as far as it had got, it backed out till it touched, jumped a step in, and out again -- the
    //  castle's entrance, a wall behind the camera: the picture juddered to and fro as long as they stood there)
    constexpr double kStep = 40.0;
    double most = want_pull;
    const double reach = std::max<double>(want_pull, f.pull);
    if (cam && reach > 0.5) {
        int to[3], hit[6];
        for (int i = 0; i < 3; ++i) to[i] = sp[i] + static_cast<int>(d[i] * (D + reach + kStep) * 4096.0);
        if (sm64ds_cam_line(cam, sp, to, hit)) {
            double h = 0;
            for (int i = 0; i < 3; ++i) h += (hit[i] - sp[i]) * q * d[i];
            most = std::clamp(h - kStep - D, 0.0, want_pull);   // (never nearer than the game's own place)
        }
    }
    if (snap) f.pull = static_cast<float>(most);
    else if (!held) f.pull += static_cast<float>((most - f.pull) * (most < want_pull && most < f.pull ? cfrac(0.5) : cfrac(0.12)));   // (in from a wall quickly, else gently)
    if (f.pull < 0.5f) return;
    for (int i = 0; i < 3; ++i) sp[3 + i] = sp[i] + static_cast<int>(d[i] * (D + f.pull) * 4096.0);
}
// The team's counters in split screen (once, top middle): with two or more parts the game draws none of
// them (coins, stars, red coins, silver stars) in the parts; the host draws them across the top middle from these
extern "C" int sm64ds_coop_team_hud(void) {
    if (!sm64ds_coop_n() || gGameMode != 0) return 0;
    int parts = 0;
    for (int k = 0; k < gNumPlayers && k < 4; ++k) parts += g_group[k] == k;
    return parts >= 2;
}
extern "C" int NumStars(void);
extern unsigned char gMeterShownHealth[];   // (dMeter_c: the POWER meter's wedges shown)
// the minigames' window wipe (dWipe_c, d_wipe.cpp hostfix): each of its two scanline tables' shape as built
static int g_wipe_type[2] = {-1, -1}, g_wipe_interp[2];
extern "C" void sm64ds_wipe_built(int idx, int type, int interp) {
    if (idx < 0 || idx > 1) return;
    g_wipe_type[idx] = type;
    g_wipe_interp[idx] = interp;
}
extern "C" int sm64ds_wipe_armed(void);
extern volatile uint32_t data_0209f60c;   // (the table built last: the one shown -- the port has no HBlank to latch one)
extern uint8_t data_0209f648[];           // (its two 0x300-byte tables, a line's WIN0H / WIN1H each)
// the window wipe's lines for the PPU (ntr::ppu_win_lines), while it is armed
static const uint32_t *wipe_lines() {
    return sm64ds_wipe_armed() ? reinterpret_cast<const uint32_t *>(data_0209f648 + (data_0209f60c & 1) * 0x300) : nullptr;
}
extern short gNumCoins[];
extern int8_t gNumRedCoins[], gNumStageStars[];
extern "C" int SublevelToLevel(int sublevel);
// back: bit 31 shown, bits 0-9 stars, 10-19 coins, 20-23 red coins, 24-27 silver stars, 30 no coins shown (the castle, as the game's own counter) (-1 in 28: the course has none
// yet, the counters still drawn as the game would -- red coins and silver stars only once one is got)
EXPORT("game_coop_team") uint32_t game_coop_team(void) {
    if (!sm64ds_coop_team_hud() || !g_meter_frame_seen() || (gGamePaused | data_0209f20c)) return 0;
    const uint32_t st = static_cast<uint32_t>(std::clamp(NumStars(), 0, 999)), co = static_cast<uint32_t>(std::clamp<int>(gNumCoins[0], 0, 999));
    const uint32_t rc = static_cast<uint32_t>(std::clamp<int>(gNumRedCoins[0], 0, 15)), ss = static_cast<uint32_t>(std::clamp<int>(gNumStageStars[0], 0, 15));
    return 0x80000000u | st | co << 10 | rc << 20 | ss << 24 | (SublevelToLevel(gCurrentSublevel) == 0x1d ? 1u << 30 : 0u);
}
// A teammate's small POWER meter beside their lives row: their health (0-8; -1 none), where it goes
// -- left of their head, or right of their digits in a part whose HUD is on the left edge -- and its colours: the
// game's meter palette for that health copied into a spare OBJ palette (7, 8; a third player's into 3 when it would
// match player 1's own meter's, else 7 again)
// the pies a picture's HUD asked for (by the player whose picture it is: the view passes compose their own HUDs)
// The map's marker for this picture's player (engine B's OBJ palette 13, the adventure's Yoshi head: its fixed greys
// round the eight-shade ramp) in their Yoshi colour -- each part composes its own 2D, its own player's
static void coop_map_icon_pal() {
    static const uint16_t kFixed[6] = {0x7fe0, 0x0000, 0x318c, 0x4a52, 0x6739, 0x739c};
    if (!sm64ds_coop_n() || gLocalPlayerId > 3) return;
    uint16_t *q = reinterpret_cast<uint16_t *>(static_cast<uintptr_t>(0x050007a0u));
    if (std::memcmp(q, kFixed, sizeof kFixed) != 0 || q[14] != 0x053f || q[15] != 0x323f) return;
    bool ramp = false;
    for (int c = 0; c < 8 && !ramp; ++c) ramp = std::memcmp(q + 6, kVsIconRamp[c], 16) == 0;
    if (ramp) std::memcpy(q + 6, kVsIconRamp[g_vs_col[gLocalPlayerId] & 7], 16);
}
extern "C" void sm64ds_coop_pies_clear(void) {
    coop_map_icon_pal(); if (gLocalPlayerId < 4) for (uint32_t &v : g_pies[gLocalPlayerId]) v = 0; }
extern "C" void sm64ds_coop_pie(int x, int y, int hp) {
    if (gLocalPlayerId > 3) return;
    sm64ds_hud_shift(&x, &y);
    for (uint32_t &v : g_pies[gLocalPlayerId])
        if (!(v >> 31)) { v = 0x80000000u | static_cast<uint32_t>(hp & 15) << 24 | static_cast<uint32_t>((y + 64) & 0xFF) << 10 | static_cast<uint32_t>((x + 256) & 0x3FF); return; }
}
// Split screen's one map (player 1's touch screen), everyone on it -- where each player is on it as player 1's part draws
// it (dMap_c::Render; dMap_c::Behavior worked out every player's place) and which way they face, for the host's heads and
// direction arrows (co-op) and arrows (VS: its markers are the game's): bit 31 on the map shown (the same floor's), bits
// 0-8 x + 128 and 9-17 y + 128 (touch-screen pixels), 24-25 the character, 18-23 and 26-30 the high and low bits of the
// 11-bit heading, clockwise from the map's top
static uint32_t g_coop_marks[4];
static bool map_shared() { return sm64ds_coop_n() > 0 || (gGameMode == 1 && g_cam_n > 1); }
extern "C" int8_t data_ov002_02111148;   // (the map shown: dMap_c's current map id)
// co-op: the host draws every head and arrow alike -- player 1's own marker, bigger, showed round their head
extern "C" int sm64ds_touchless;
extern "C" int sm64ds_coop_host_marks(void) { return sm64ds_coop_n() > 0 && sm64ds_touchless; }
extern "C" void sm64ds_coop_map_marks(const void *map) {
    if (!map_shared() || gLocalPlayerId != 0) return;
    extern void *gPlayers[];
    const uint8_t *m = static_cast<const uint8_t *>(map);
    const int32_t *ix = reinterpret_cast<const int32_t *>(m + 0x70), *iy = reinterpret_cast<const int32_t *>(m + 0x80);   // mPlayerIconX, Y
    const int8_t *ids = reinterpret_cast<const int8_t *>(m + 0x21e);   // mPlayerMapIDs
    const uint16_t turned = gGameMode == 1 || m[0x251] != 1 ? *reinterpret_cast<const uint16_t *>(m + 0x21c) : 0;   // mAngle: not a course's picture (mArrowType 1), which holds still
    for (int i = 0; i < 4; ++i) {
        const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[i]);
        const bool on = pl && i < gNumPlayers && ids[i] >= 0 && ids[i] == data_ov002_02111148 && ix[i] > -128 && ix[i] < 384 && iy[i] > -128 && iy[i] < 384;
        const uint32_t face = on ? static_cast<uint16_t>(turned + 0x8000 - *reinterpret_cast<const uint16_t *>(pl + 0x8e)) >> 5 : 0;   // (as the game's own arrow)
        g_coop_marks[i] = on ? 0x80000000u | static_cast<uint32_t>((ix[i] + 128) & 0x1FF) | static_cast<uint32_t>((iy[i] + 128) & 0x1FF) << 9 |
                                   static_cast<uint32_t>(pl[0x6d9] & 3) << 24 | (face >> 5) << 18 | (face & 31) << 26 : 0;   // (daPly_c::mCharacter)
    }
}
EXPORT("game_coop_mark") uint32_t game_coop_mark(uint32_t i) { return i < 4 && map_shared() ? g_coop_marks[i] : 0; }
// A Yoshi's head on a lives row 2 pixels right: the same icon box as Mario's, but his snout reaches further left, so
// the rows' heads didn't line up as a column (measured on the 4x art). Co-op only
// Eggs in a line (several merged into one): the DS has one egg out at a time, each aimed 104 units behind the
// player along its own eased angle; with Battle's five, each after the first follows the egg ahead of it in the player's
// queue (daPly_c::mHeldObjQueue, slot 0 nearest), facing it -- a chain that winds along the path
extern "C" void *sm64ds_yegg_lead(void *egg, void *player, int16_t *goal_y) {
    uint8_t *pl = static_cast<uint8_t *>(player);
    const int32_t *me = reinterpret_cast<const int32_t *>(static_cast<uint8_t *>(egg) + 0x5c);
    if (const uint32_t q = *reinterpret_cast<const uint32_t *>(pl + 0x588)) {
        void *const *arr = reinterpret_cast<void *const *>(static_cast<uintptr_t>(q));
        for (int i = 1; i < 5; ++i)
            if (arr[i] == egg && arr[i - 1]) {
                uint8_t *lead = static_cast<uint8_t *>(arr[i - 1]);
                const int32_t *lp = reinterpret_cast<const int32_t *>(lead + 0x5c);
                const double dx = double(lp[0] - me[0]), dz = double(lp[2] - me[2]);
                if (dx * dx + dz * dz > 25.0 * 4096 * 4096)   // (more than 5 units apart: face it)
                    *goal_y = static_cast<int16_t>(std::lround(std::atan2(dx, dz) * (32768.0 / 3.14159265358979)));
                return lead + 0x5c;
            }
    }
    return pl + 0x5c;
}
extern "C" int sm64ds_coop_head_dx(int chr) { return sm64ds_coop_n() && chr == 3 ? 2 : 0; }
// The new-game intro (d_a_c_jugem.cpp): Lakitu's four calls on the player he wakes -- asleep, waking, up, free --
// made on every co-op player, so the team wakes together; solo just the one, as ever
extern "C" void func_ov002_020c3e8c(void *);
extern "C" void func_ov002_020c3f2c(void *);
extern "C" void func_ov002_020c3f18(void *);
extern "C" int _ZN7daPly_c19func_ov002_020c3ea0Ev(void *);
extern "C" void sm64ds_coop_intro(int step, void *player) {
    extern void *gPlayers[];
    auto one = [&](void *p) {
        switch (step) {
        case 0: func_ov002_020c3e8c(p); break;
        case 1: _ZN7daPly_c19func_ov002_020c3ea0Ev(p); break;
        case 2: func_ov002_020c3f2c(p); break;
        default: func_ov002_020c3f18(p); break;
        }
    };
    one(player);
    const int c = sm64ds_coop_n();
    for (int k = 0; k < c && k < 4; ++k)
        if (gPlayers[k] && gPlayers[k] != player && !g_coop_out[k]) one(gPlayers[k]);
}
extern "C" int sm64ds_coop_row_health(int k) {
    extern void *gPlayers[];
    if (!sm64ds_coop_n() || k < 0 || k > 3 || !gPlayers[k] || g_coop_out[k]) return -1;
    return std::clamp(gPlayerHealth[k] >> 8, 0, 8);
}
// A player's lives row for the host (two parts above and below: it draws them): bit 31 a player, bits 0-7 lives,
// 8-11 health (0-8), 12-13 the character now (a cap changes it), 14 out until the next course, 16-17 their group's leader
EXPORT("game_coop_row") uint32_t game_coop_row(uint32_t k) {
    extern void *gPlayers[];
    if (!sm64ds_coop_n() || k > 3 || static_cast<int>(k) >= sm64ds_coop_n() || !gPlayers[k]) return 0;
    const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[k]);
    const int hp = sm64ds_coop_row_health(static_cast<int>(k));
    return 0x80000000u | static_cast<uint32_t>(std::clamp(coop_lives_of(static_cast<int>(k)), 0, 255)) |
           static_cast<uint32_t>(hp < 0 ? 0 : hp) << 8 | static_cast<uint32_t>(pl[0x6d9] & 3) << 12 |   // (daPly_c::mCharacter)
           (g_coop_out[k] ? 1u << 14 : 0u) | static_cast<uint32_t>(g_group[k] & 3) << 16;
}
extern "C" int sm64ds_coop_meter_x(int left_of_head, int after_digits) {
    return (g_hud_left && gLocalPlayerId < 4 && (g_hud_left >> gLocalPlayerId & 1)) ? after_digits : left_of_head;   // (the HUD shift moves it with the row)
}
extern "C" int data_ov002_0210c29c[];
extern "C" short data_ov002_0210c310[];
extern "C" int sm64ds_coop_meter_pal(int k, int hp) {
    static const int kSlot[4] = {3, 7, 8, 7};
    const int slot = kSlot[k & 3];
    std::memcpy(reinterpret_cast<void *>(static_cast<uintptr_t>(0x05000200u + slot * 0x20u)), &data_ov002_0210c310[data_ov002_0210c29c[hp]], 0x20);
    return slot;
}
// each player's group's leader (2 bits each) -- the host's parts, a part a group
EXPORT("game_coop_groups") uint32_t game_coop_groups(uint32_t split_all) {
    g_coop_split_all = split_all != 0;
    uint32_t r = 0;
    for (int k = 0; k < 4; ++k) r |= static_cast<uint32_t>(g_group[k] & 3) << (2 * k);
    // (bits 8-9 whose part is fusing into player 1's, 10-25 how far: only ever one, finely -- in 255ths the halves slid in
    //  jumps of two rows)
    for (int k = 1; k < 4; ++k) if (g_fuse[k] > 0) { r |= static_cast<uint32_t>(k) << 8 | static_cast<uint32_t>(std::lround(std::clamp(g_fuse[k], 0.0f, 1.0f) * 65535.0f)) << 10; break; }
    return r;
}
// one picture for the team: the other players' life rows (dMeter_c::RenderLifeCount) -- their character's head, a
// Yoshi's in their colour (its palette copied into a spare OBJ slot: 13, 9, 12, 15 by player)
static const uint16_t kYoshiLifePal[16] = {0x7fe0, 0x0000, 0x318c, 0x4a52, 0x6739, 0x739c, 0, 0, 0, 0, 0, 0, 0, 0, 0x053f, 0x323f};
static void coop_yoshi_life_pal(uint32_t addr, int colour) {
    uint16_t *q = reinterpret_cast<uint16_t *>(static_cast<uintptr_t>(addr));
    std::memcpy(q, kYoshiLifePal, sizeof kYoshiLifePal);
    std::memcpy(q + 6, kVsIconRamp[colour & 7], 16);
}
extern "C" int sm64ds_coop_life_row(int k, int *lives, int *chr, int *pal) {
    extern void *gPlayers[];
    // (the players sharing this picture's part, but its own: their rows under its own)
    const int me = g_view_pass ? gLocalPlayerId : 0;
    if (!sm64ds_coop_n() || k == me || k < 0 || k >= gNumPlayers || !gPlayers[k] || me > 3 || g_group[k] != g_group[me]) return 0;
    *lives = coop_lives_of(k);
    *chr = static_cast<const uint8_t *>(gPlayers[k])[0x6d9] & 3;   // daPly_c::mCharacter
    *pal = -1;
    if (*chr == 3) {
        static const int kSpare[4] = {13, 9, 12, 15};   // (not 14: the cannon's crosshair -- pink in a 3-4 player scope)
        coop_yoshi_life_pal(0x05000200u + kSpare[k] * 0x20u, g_vs_col[k]);
        *pal = kSpare[k];
    }
    return 1;
}
static void coop_reset_bubbles() { for (int k = 0; k < 4; ++k) g_bubbled[k] = g_bubble_join[k] = false; }
static void coop_warp_reset();   // (each player's warp ask: below)
static void coop_reset() {
    coop_warp_reset(); coop_reset_bubbles(); for (int k = 0; k < 4; ++k) g_coop_safe_have[k] = g_coop_out[k] = false; g_coop_area = -2; }
// Through a door into another area of the stage (the castle's rooms): the others come along -- set down beside the one
// who went through (the area loaded is theirs: left behind, the others would stand in a room not there)
extern "C" void func_02035860(void *mesh, const void *pos);   // dBgCh_Actr: the actor's position and last position
extern "C" void _ZN9dCamera_c13func_0200cf40Ev(void *cam);    // dCamera_c::func_0200cf40: behind the player at once
extern "C" void sm64ds_cam_swap_in(int pid, void *cam);
extern "C" void sm64ds_cam_swap_out(void *cam);
static void coop_follow() {
    extern void *gPlayers[];
    extern int8_t gCurrentAreaId;
    const int c = sm64ds_coop_n();
    if (!c || !gPlayers[0]) return;
    const int was = g_coop_area;
    g_coop_area = gCurrentAreaId;
    if (was == -2 || was == gCurrentAreaId) return;
    // the one who went through: whose area is the new one (a door sets the opener's; player 1 if none says so)
    int lead = 0;
    for (int k = 0; k < c; ++k)
        if (gPlayers[k] && !g_coop_out[k] && static_cast<int8_t>(static_cast<const uint8_t *>(gPlayers[k])[0xcc]) == gCurrentAreaId) { lead = k; break; }
    const uint8_t *p0 = static_cast<const uint8_t *>(gPlayers[lead]);
    for (int k = 0; k < c; ++k) {
        uint8_t *p = static_cast<uint8_t *>(gPlayers[k]);
        if (k == lead || !p || g_coop_out[k]) continue;
        int32_t at[3];
        std::memcpy(at, p0 + 0x5c, sizeof at);
        at[0] += (k > lead ? 1 : -1) * (60 << 12);
        func_02035860(p + 0x380, at);                                      // daPly_c::mMeshClsn
        p[0xcc] = static_cast<uint8_t>(gCurrentAreaId);                     // dActor_c::mAreaId
        reinterpret_cast<int16_t *>(p + 0x8e)[0] = reinterpret_cast<const int16_t *>(p0 + 0x8e)[0];
        reinterpret_cast<int32_t *>(p + 0x98)[0] = 0;                        // mHorzSpeed
        reinterpret_cast<int32_t *>(p + 0xa8)[0] = 0;                        // mVertSpeed
        std::memcpy(g_coop_safe[k], at, sizeof at);
        // their camera, left in the other room, put behind them at once (as the respawn does: func_0200cf40)
        if (gCamera && !g_cam_depth && g_cam_cur == 0) {
            if (k == 0) _ZN9dCamera_c13func_0200cf40Ev(gCamera);
            else if (k < g_cam_n && g_cam_have[k]) { sm64ds_cam_swap_in(k, gCamera); _ZN9dCamera_c13func_0200cf40Ev(gCamera); sm64ds_cam_swap_out(gCamera); }
        }
        if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
            std::fprintf(stderr, "coop %llu: area %d -> %d (player %d led), player %d brought along\n", (unsigned long long)g_frames, was, gCurrentAreaId,
                         lead + 1, k + 1);
    }
}
// Warp pads for every player (let players 2-4 use warp pads too). A pad (daWarpkun_c) asks
// WarpPlayer to warp the player on it; the game keeps that ask in the console's own link byte (bits 4-6 of byte 0),
// so only this console's player could warp -- and in one game the local step copies player 1's byte into every slot,
// so the others' IsPlayerWarping read player 1's ask. As one game each other player keeps their own here (WarpPlayer,
// IsPlayerWarping and func_02020388, the clear, through these); player 1 keeps the game's byte. Solo, VS and a link:
// the game's own, as before. Read a step late, as the game reads its byte (its own record copied into the slots at the
// next input step: sm64ds_coop_inputs) -- the pad's latch needs that: read at once, the clear on arrival came before
// the destination pad saw the ask, which it latches on, and player 2 was sent straight back once they stood still
static uint8_t g_coop_warp[4], g_coop_warp_seen[4];
static bool coop_one_game() { return sm64ds_coop_n() && !sm64ds_link_live(); }   // (the co-op adventure, not over a link)
extern "C" int sm64ds_coop_pads(void) { return coop_one_game(); }
static bool coop_warp_own(int i) { return i > 0 && i < 4 && coop_one_game(); }
static uint64_t g_tele_at[4] = {~0ull, ~0ull, ~0ull, ~0ull};   // (each player's last teleport: sm64ds_coop_tele_snap)
static const void *g_tele_pad[4];   // (the pad each player landed in, while they stand in it: sm64ds_coop_pad_tidy)
static void coop_warp_reset() { for (int k = 0; k < 4; ++k) { g_coop_warp[k] = g_coop_warp_seen[k] = 0; g_tele_at[k] = ~0ull; g_tele_pad[k] = nullptr; } }   // (each stage's seating: none left over)
extern "C" int sm64ds_coop_warp_set(int i, int val) {
    if (!coop_warp_own(i)) return 0;
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr && (val & 7) != g_coop_warp[i])
        std::fprintf(stderr, "coop %llu: player %d's warp %d -> %d\n", (unsigned long long)g_frames, i + 1, g_coop_warp[i], val & 7);
    g_coop_warp[i] = static_cast<uint8_t>(val & 7);
    return 1;
}
extern "C" int sm64ds_coop_warp_get(int i, int *val) {
    if (!coop_warp_own(i)) return 0;
    *val = g_coop_warp_seen[i];
    return 1;
}
static void coop_warp_step() { for (int k = 0; k < 4; ++k) g_coop_warp_seen[k] = g_coop_warp[k]; }   // (the input step)
// The pad's latch (daWarpkun_c::mAngleY: set once the player on it is warping, cleared when no one is on it) as one
// game is a bit a player: one player's warp latched every pad for the others, so a second player on the same pad
// never went (and as the one to arrive back, sent them on again). A player's bit clears once they are off the pad
// (its cylinder: the pad reports only one player on it a step, so by where each player is), so stepping back on warps
// them again while another still stands there. For the same reason a player who has just teleported gets their bit
// on the pad they land in (the first they are in within kTeleLand steps), held there until they step off it (the pad
// clears its latch on any step it sees no one, as through their fade-in) -- arriving on a pad another player stood on, the pad never saw their ask
// and, once the other left, sent them straight back; another pad they walk onto is theirs to use. No pad starts a new
// warp for them in the first kTeleLand steps (the pad they left still had them on it the step they went). Solo, VS
// and a link: the game's own (one latch, cleared when empty)
static constexpr uint64_t kTeleLand = 8;
static uint64_t tele_since(int k) { return k >= 0 && k < 4 && g_tele_at[k] != ~0ull ? g_frames - g_tele_at[k] : ~0ull; }
extern "C" int sm64ds_coop_pad_open(int latch, int pid) {
    if (!coop_one_game()) return latch == 0;
    return pid < 0 || pid > 3 || (!(latch & (1 << pid)) && tele_since(pid) > kTeleLand);
}
extern "C" int sm64ds_coop_pad_latch(int latch, int pid) {
    if (!coop_one_game() || pid < 0 || pid > 3) return 1;
    return latch | (1 << pid);
}
extern "C" void sm64ds_coop_pad_tidy(void *pad) {
    if (!pad || !coop_one_game()) return;
    extern void *gPlayers[];
    const uint8_t *a = static_cast<const uint8_t *>(pad);
    int16_t &latch = *reinterpret_cast<int16_t *>(static_cast<uint8_t *>(pad) + 0x8e);   // dActor_c::mAngleY (the latch)
    const uint32_t param = *reinterpret_cast<const uint32_t *>(a + 8);                     // dActor_c::param1
    const int64_t r = (((param & 0xf) + 1) * 64 + 16) * 4096LL, h = (((param >> 4) & 0xf) + 1) * 64 * 4096LL;
    const int32_t *ap = reinterpret_cast<const int32_t *>(a + 0x5c);
    for (int k = 0; k < 4; ++k) {
        const uint8_t *p = static_cast<const uint8_t *>(gPlayers[k]);
        bool off = !p;
        if (p) {
            const int32_t *pp = reinterpret_cast<const int32_t *>(p + 0x5c);
            const int64_t dx = pp[0] - ap[0], dz = pp[2] - ap[2], dy = pp[1] - ap[1];
            off = dx * dx + dz * dz > r * r || dy < -64 * 4096LL || dy > h + 64 * 4096LL;
        }
        if (!off && !g_tele_pad[k] && tele_since(k) <= kTeleLand) g_tele_pad[k] = pad;   // (landed in it)
        if (off && g_tele_pad[k] == pad) g_tele_pad[k] = nullptr;                          // (stepped off it)
        if (!off && g_tele_pad[k] == pad && !(latch & (1 << k))) {   // (landed: theirs latched)
            latch = static_cast<int16_t>(latch | (1 << k));
            if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
                std::fprintf(stderr, "coop %llu: player %d arrived on a warp pad, latched for them\n", (unsigned long long)g_frames, k + 1);
        }
        if (off && (latch & (1 << k))) {
            latch = static_cast<int16_t>(latch & ~(1 << k));
            if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
                std::fprintf(stderr, "coop %llu: player %d off the warp pad, its latch for them cleared\n", (unsigned long long)g_frames, k + 1);
        }
    }
}
// The teleport (daPly_c::St_Teleport_Main) puts the camera behind the player who went at once (dCamera_c::
// func_0200d1e4) -- on gCamera, player 1's: as one game player 1's camera swung behind player 1 when another warped, and
// theirs stayed back where they left. Their own camera now (player 1's stays put); solo and VS the game's own
extern "C" void _ZN9dCamera_c13func_0200d1e4Ev(void *cam);    // dCamera_c::func_0200d1e4
extern "C" int sm64ds_cam_other(int pid);   // (split_cam.cpp: another player's camera, not the one in gCamera)
extern "C" void sm64ds_coop_tele_snap(void *cam, int pid) {
    if (!cam) return;
    if (pid >= 0 && pid < 4 && coop_one_game()) { g_tele_at[pid] = g_frames; g_tele_pad[pid] = nullptr; }   // (the pad they land in: above)
    const bool other = pid > 0 && coop_one_game() && sm64ds_cam_other(pid);
    static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr;
    auto at = [&](const char *what) {   // (test runs: the camera's position, look and target)
        if (!tr || !sm64ds_coop_n()) return;
        const int32_t *la = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(cam) + 0x80), *ps = la + 3;
        std::fprintf(stderr, "coop %llu: player %d teleported, %s camera %s: pos %d %d %d look %d %d %d\n", (unsigned long long)g_frames, pid + 1,
                     other ? "their own" : "player 1's", what, ps[0] >> 12, ps[1] >> 12, ps[2] >> 12, la[0] >> 12, la[1] >> 12, la[2] >> 12);
    };
    if (other) sm64ds_cam_swap_in(pid, cam);
    at("before");
    _ZN9dCamera_c13func_0200d1e4Ev(cam);
    at("put behind them");
    if (other) sm64ds_cam_swap_out(cam);
}
// ... and fades the screen to white and back (G2x_SetBlendBrightness_ on engine A's BLDCNT / BLDY): as one game, every
// player's own picture -- that player's fade kept here and put in their picture's registers (present.cpp), the screen's
// own left alone (player 1 warping faded player 2's part too, and another's warp would fade everyone's)
static int8_t g_tele_fade[4];
static uint64_t g_tele_fade_at[4] = {~0ull, ~0ull, ~0ull, ~0ull};
extern "C" int sm64ds_coop_tele_fade(int pid, int amt) {
    if (pid < 0 || pid > 3 || !coop_one_game()) return 0;
    g_tele_fade[pid] = static_cast<int8_t>(std::clamp(amt, -16, 16));
    g_tele_fade_at[pid] = g_frames;
    return 1;
}
static bool coop_tele_fade(int pid, uint32_t *bldcnt, uint32_t *bldy) {   // (present: this picture's player's, written this step or the last)
    if (pid < 0 || pid > 3 || g_tele_fade_at[pid] == ~0ull || g_frames - g_tele_fade_at[pid] > 1 || !coop_one_game()) return false;
    const int a = g_tele_fade[pid];
    *bldcnt = 0x3f | (a < 0 ? 0xc0 : 0x80);
    *bldy = static_cast<uint32_t>(a < 0 ? -a : a);
    return true;
}
// each step: the bubbles held, steered, drifting after the team; L / R another character; touched by a teammate, popped
extern "C" uint8_t data_020a1154[];
extern "C" void func_02035860(void *mesh, const void *pos);
extern "C" void _ZN7daPly_c16SetRealCharacterEj(void *self, unsigned chr);
extern "C" int _ZN8SaveData19IsCharacterUnlockedEj(unsigned);
extern "C" uint8_t data_0209caa0[];
static int coop_next_char(int k, int cur, int dir);
static void coop_bubble_pop(int k) {
    extern void *gPlayers[];
    g_bubbled[k] = g_bubble_join[k] = false;
    uint8_t *p = static_cast<uint8_t *>(gPlayers[k]);
    if (!p) return;
    *reinterpret_cast<uint16_t *>(p + 0x6a4) = 2;                     // mStateTimer: the respawn goes on (gravity at 1)
    reinterpret_cast<int32_t *>(p + 0xa8)[0] = 0x10000;              // mVertSpeed: a little hop out of it
    func_02012790(0x96);                                              // (a pop)
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
        std::fprintf(stderr, "coop %llu: player %d's bubble popped\n", (unsigned long long)g_frames, k + 1);
}
// ... with no other character theirs to take (only Yoshi unlocked, or the rest played), L / R go through the Yoshi colours
// nobody wears instead -- the colours are the host's: back, since it last asked, bits 0-3 who pressed R, 4-7 L; and 8-11
// who in a bubble has colours to pick, not characters (the hint)
static uint32_t g_bub_colour;
EXPORT("game_coop_bubble_colour") uint32_t game_coop_bubble_colour() {
    extern void *gPlayers[];
    uint32_t r = g_bub_colour;
    g_bub_colour = 0;
    for (int k = 0; k < sm64ds_coop_n() && k < gNumPlayers && k < 4; ++k)
        if (const uint8_t *p = static_cast<const uint8_t *>(gPlayers[k]); p && g_bubbled[k] && coop_next_char(k, p[0x6d9], 1) == p[0x6d9]) r |= 0x100u << k;
    return r;
}
static void coop_bubbles_step() {
    extern void *gPlayers[];
    static uint16_t keys_was[4];
    const int c = sm64ds_coop_n();
    for (int k = 0; k < 4; ++k) {
        if (k >= c || k >= gNumPlayers || !gPlayers[k]) { g_bubbled[k] = false; continue; }
        if (!g_bubbled[k]) continue;
        uint8_t *p = static_cast<uint8_t *>(gPlayers[k]);
        // in the respawn state (its flag taken at the player's next update): held there
        if (*reinterpret_cast<void *const *>(p + 0x370) == data_ov002_021104fc) {
            *reinterpret_cast<uint16_t *>(p + 0x6a4) = 10;                 // mStateTimer: no gravity yet
            p[0x6e3] = 0;                                                    // mStateStep
        }
        ++g_bub_age[k];
        // the input: its slot's buttons, the stick (player 1's the game's), the camera's turn
        uint16_t keys = 0;
        std::memcpy(&keys, data_020a1154 + k * 0x24 + 0xe, 2);
        if (k > 0) keys = g_coop_keys[k];
        const uint16_t down = keys & ~keys_was[k];
        keys_was[k] = keys;
        int16_t yaw = 0;
        std::memcpy(&yaw, data_020a1154 + k * 0x24 + 0x10, 2);
        const float sx = (k ? g_coop_sx[k] : g_stick_x) / 4096.0f, sy = (k ? g_coop_sy[k] : g_stick_y) / 4096.0f;
        const float a = yaw * 3.14159265f / 32768.0f + std::atan2(sx, -sy);   // (the stick's way, from the camera: up away from it)
        const float mag = std::min(1.0f, std::hypot(sx, sy));
        // the team to drift after: the nearest player still up
        int mate = -1; float best = 1e30f;
        for (int j = 0; j < gNumPlayers; ++j) {
            if (j == k || !gPlayers[j] || g_bubbled[j] || !coop_up(j, false)) continue;
            const int32_t *q = reinterpret_cast<const int32_t *>(static_cast<uint8_t *>(gPlayers[j]) + 0x5c);
            const float dx = q[0] / 4096.0f - g_bub[k][0], dz = q[2] / 4096.0f - g_bub[k][2], d = dx * dx + dz * dz;
            if (d < best) { best = d; mate = j; }
        }
        float *v = g_bub_v[k];
        v[0] += std::sin(a) * mag * 0.9f; v[2] += std::cos(a) * mag * 0.9f;   // (steered: a push, wobbling as it goes)
        if (mate >= 0) {
            const int32_t *q = reinterpret_cast<const int32_t *>(static_cast<uint8_t *>(gPlayers[mate]) + 0x5c);
            // (after the team, hovering out of reach -- a jump reaches it -- unless steered nearby)
            const float tx = q[0] / 4096.0f - g_bub[k][0], ty = q[1] / 4096.0f + 270.0f - g_bub[k][1], tz = q[2] / 4096.0f - g_bub[k][2];
            const float d = std::hypot(tx, tz);
            if (d > 300.0f) { v[0] += tx / d * 0.35f; v[2] += tz / d * 0.35f; }
            v[1] += std::clamp(ty * 0.004f, -0.4f, 0.4f);
            // a teammate touching it: popped
            const float px = q[0] / 4096.0f - g_bub[k][0], py = q[1] / 4096.0f + 80.0f - g_bub[k][1], pz = q[2] / 4096.0f - g_bub[k][2];
            if (g_bub_age[k] > 45 && px * px + pz * pz < 110.0f * 110.0f && std::fabs(py) < 130.0f) { coop_bubble_pop(k); continue; }
        }
        for (int i = 0; i < 3; ++i) { v[i] *= 0.9f; g_bub[k][i] += v[i]; }
        if (static const bool bt = std::getenv("SM64DS_BUBBLE_TRACE") != nullptr; bt && g_bub_age[k] % 10 == 0 && k < g_cam_n && g_cam_have[k]) {
            const int32_t *la = reinterpret_cast<const int32_t *>(g_cam_save[k] + (0x80 - 0x50)), *ps = reinterpret_cast<const int32_t *>(g_cam_save[k] + (0x8c - 0x50));
            const int32_t *pp = reinterpret_cast<const int32_t *>(p + 0x5c);
            std::fprintf(stderr, "bubble %d f%llu: at %.0f %.0f %.0f (player %d %d %d, state step %d timer %d) stick %.2f %.2f yaw %d cam fwd %.0f %.0f\n", k, (unsigned long long)g_frames,
                         g_bub[k][0], g_bub[k][1], g_bub[k][2], pp[0] >> 12, pp[1] >> 12, pp[2] >> 12, p[0x6e3], *reinterpret_cast<uint16_t *>(p + 0x6a4),
                         sx, sy, yaw, (la[0] - ps[0]) / 4096.0, (la[2] - ps[2]) / 4096.0);
        }
        // L / R: another character (their next allowed, as Select steps)
        if ((down & 0x300) && !(*reinterpret_cast<uint16_t *>(p + 0x73c))) {
            const int cur = p[0x6d9];
            const int next = coop_next_char(k, cur, (down & 0x100) ? 1 : -1);
            if (next != cur) {
                const int16_t health = gPlayerHealth[k];
                const uint8_t file_char = data_0209caa0[0x41];
                _ZN7daPly_c16SetRealCharacterEj(p, static_cast<unsigned>(next));
                if (k != 0) data_0209caa0[0x41] = file_char;
                gPlayerHealth[k] = health;
            } else g_bub_colour |= (down & 0x100 ? 1u : 0x10u) << k;
        }
        // just joined: A (or Start) starts them
        if (g_bubble_join[k] && g_bub_age[k] > 20 && (down & 0x09)) { coop_bubble_pop(k); continue; }
        // held there: bobbing a little
        int32_t at[3];
        coop_bubble_at(k, at);
        func_02035860(p + 0x380, at);                                  // daPly_c::mMeshClsn: position and last position
        reinterpret_cast<int32_t *>(p + 0x98)[0] = 0;                   // mHorzSpeed
        reinterpret_cast<int32_t *>(p + 0xa8)[0] = 0;                   // mVertSpeed
        reinterpret_cast<int32_t *>(p + 0x9c)[0] = 0;                   // mVertAccel
        if (mag > 0.2f) reinterpret_cast<int16_t *>(p + 0x8e)[0] = static_cast<int16_t>(a * 32768.0f / 3.14159265f);   // facing the way pushed
    }
}
// A teammate close to the camera drawing a picture (each picture's camera renders once per pass: dCamera_c::Render) is
// left out of it, or drawn in dots, so in a tight room one stepping up to the camera doesn't fill the picture. Their
// opacity is only read: it is the game's (0 in a Yoshi's mouth, set once, on whichever sub-step the tongue brings them in)
// A player the camera stands right in (closer than 100 units to their middle): whole to the game but not drawn -- the
// renderer leaves out what of their model lies by the camera (game_cam_hidden_alpha: nonzero while one is). Faded or
// left out by the game (see-through, or opacity 0), the camera inside the body, a patch of the floor beyond came out
// black for a frame (the black patches and lines beside a wall). Further out, to 170, the usual fade
static uint64_t g_cam_hide_at = 0;   // (the frame a player was last at the camera: kept, for its few frames)
static double g_cam_keep = 1.0;      // ... how much of them should be drawn then: 0 none, to 1 whole
static uint64_t g_cam_inside_at = 0; // the frame the camera was last inside one (within 40 of the body's line)
// 0: none at the camera; else 1 + 254 x how much of them the renderer draws (1: left out; more: drawn in a dither of dots).
// Down at once (the camera never sees inside him), back up at most a tenth a frame: at the hidden zone's edge the
// camera hovering in and out drew a faint ghost of dots on one picture and none the next
EXPORT("game_cam_hidden_alpha") uint32_t game_cam_hidden_alpha(void) {   // (named for its first try, a marking alpha)
    static double shown = 1.0;
    static uint64_t eased_at = 0;
    if (eased_at != g_frames) {
        eased_at = g_frames;
        const double want = g_cam_hide_at && g_cam_hide_at + 3 >= g_frames ? g_cam_keep : 1.0;
        // (down a fifth a frame too -- at once only with the camera inside him: hovering at the zone's edge the
        //  aim went between none and a few dots frame by frame, and a scatter of dots blinked over the whole view)
        const bool inside = g_cam_inside_at && g_cam_inside_at + 3 >= g_frames;
        shown = want < shown ? (inside ? want : std::max(want, shown - 0.2)) : std::min(want, shown + 0.1);
    }
    if (shown >= 0.999) return 0;
    return 1u + static_cast<uint32_t>(std::clamp(shown, 0.0, 1.0) * 254.0 + 0.5);
}
// (no see-through stage between: drawn see-through by the game a character's insides show through -- the eyes and
//  mouth through the head (the grass bank) -- so whole, or left out, or between
//  the two a dither of whole dots)
static void cam_fade_op(uint8_t op, double dist, double in) {   // in: left out within
    // Left out within `in` of the body, then drawn in more and more dots out to 80 units further, whole beyond: switched
    // on whole as the camera backed off (40 units past `in`, so that at the edge he did not go on and off every few
    // pictures), he appeared in one picture filling half the view
    static const double band = std::getenv("SM64DS_CAM_FADE_BAND") ? std::atof(std::getenv("SM64DS_CAM_FADE_BAND")) : 80.0;
    const double keep = band > 0 ? std::clamp((dist - in) / band, 0.0, 1.0) : (dist < in ? 0.0 : 1.0);
    if (op != 0 && dist < 40.0) g_cam_inside_at = g_frames;
    if (op != 0 && keep < 1.0) {
        if (g_cam_hide_at != g_frames) g_cam_keep = keep; else g_cam_keep = std::min(g_cam_keep, keep);
        g_cam_hide_at = g_frames;   // (whole to the game: the renderer leaves it out, or dots of it)
    }
}
// the camera's distance to a player's body: the nearest point of the line from their feet to the top of their head
// (to their middle, a camera at the head -- over a bank -- counted as clear of them)
static double cam_body_dist(const int32_t *pp, const int32_t *cp) {
    const double y0 = pp[1] / 4096.0 + 15, y1 = pp[1] / 4096.0 + 150, cy = cp[1] / 4096.0;
    const double ny = std::clamp(cy, y0, y1);
    const double dx = (pp[0] - cp[0]) / 4096.0, dy = ny - cy, dz = (pp[2] - cp[2]) / 4096.0;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}
extern "C" int sm64ds_cam_no_swing();
extern "C" void sm64ds_coop_near_cam(const void *cam) {
    extern void *gPlayers[];
    const int c = sm64ds_coop_n();
    const bool own = sm64ds_cam_no_swing() && !look_on_now();   // (the no-swing camera: one's own player too, the camera right at him -- as Odyssey)
    if ((!c && !own) || !cam || gLocalPlayerId > 3 || std::getenv("SM64DS_NO_NEAR_FADE") || cam_scene(cam)) return;   // (a scene: everyone drawn whole, as the game shows them)
    // (where the picture is drawn from: the view matrix it was last drawn with -- the group camera moves the view, not
    //  the camera's own position. eye = -R^T t; the view in game units / 8, fx12)
    const int32_t *v = data_0209b3ec;
    int32_t cp[3];
    for (int r = 0; r < 3; ++r)
        cp[r] = static_cast<int32_t>(-(static_cast<double>(v[r * 3]) * v[9] + static_cast<double>(v[r * 3 + 1]) * v[10] + static_cast<double>(v[r * 3 + 2]) * v[11]) / 4096.0 * 8.0);
    (void)cam;
    if (own && gPlayers[gLocalPlayerId]) {   // (clear within 60 units of his middle, whole past 150)
        const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]);
        const int32_t *pp = reinterpret_cast<const int32_t *>(pl + 0x5c);
        cam_fade_op(pl[0x6f5], cam_body_dist(pp, cp), 75.0);   // (left out within 75 of his body)
    }
    for (int k = 0; k < c && k < 4; ++k) {
        if (k == gLocalPlayerId || !gPlayers[k] || g_coop_out[k]) continue;
        const int32_t *pp = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[k]) + 0x5c);
        const double dx = (pp[0] - cp[0]) / 4096.0, dy = (pp[1] + (60 << 12) - cp[1]) / 4096.0, dz = (pp[2] - cp[2]) / 4096.0;
        const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (static const bool tr = std::getenv("SM64DS_NEAR_TRACE") != nullptr; tr && g_frames % 10 < 2)
            std::fprintf(stderr, "near %llu: pass %d local %d player %d dist %.0f op %d\n", (unsigned long long)g_frames, (int)g_view_pass, gLocalPlayerId, k, dist,
                         static_cast<uint8_t *>(gPlayers[k])[0x6f5]);
        if (dist >= 200.0) continue;
        cam_fade_op(static_cast<const uint8_t *>(gPlayers[k])[0x6f5], cam_body_dist(pp, cp), 75.0);   // (left out within 75 of their body)
    }
}
static bool g_snap_due[4];
static void coop_snap_later(int k) { if (k >= 0 && k < 4) g_snap_due[k] = true; }
static void coop_snap_due() {   // (test runs: a player moved by SM64DS_GOTO -- their camera snapped behind them, as coop_follow does)
    for (int k = 0; k < 4; ++k) {
        if (!g_snap_due[k] || !gCamera || g_cam_depth || g_cam_cur != 0) continue;
        g_snap_due[k] = false;
        if (k == 0) _ZN9dCamera_c13func_0200cf40Ev(gCamera);
        else if (k < g_cam_n && g_cam_have[k]) { sm64ds_cam_swap_in(k, gCamera); _ZN9dCamera_c13func_0200cf40Ev(gCamera); sm64ds_cam_swap_out(gCamera); }
    }
}
// Co-op messages : a personal message belongs to the
// player it is for, and only the players sharing that player's picture see it and can move it on -- split off, the
// others neither see it nor answer it, and play on. A team message is meant for everyone: with the
// window split it is drawn once, full size, across the whole window (game_coop_msg_view, the host's drawCoopMsg), no
// part shows it in its own picture, everyone waits for it as on the DS, and any player's A moves it on.
// Which is which, from the DS's message code (the cases: notes in coop_msg_personal):
extern "C" int _ZN7daPly_c12GetTalkStateEv(void *);   // daPly_c::GetTalkState: -1 not talking
extern "C" uint8_t data_ov002_0211022c[], data_ov002_0211046c[];   // the states NoControl, Talk
// The player a personal message is for, or -1 (none up, or a team message). Personal:
// - talking (daPly_c::ShowMessage, the Talk state past its approach) to someone or something else: a sign (tatefuda),
//   a Toad, a Bob-omb Buddy, King Bob-omb, Koopa the Quick, Peach, Lakitu's own talk, a star door ...;
// - a power-up's first-time words (func_ov002_020c43c4 events 1-6: wings, balloon, vanish, metal, fire, one more),
//   shown by that player's event (func_ov002_020c4188, mEventStep 2-3);
// - the words after a star or key is got (St_NoControl steps 20-21: the dance's message, mAttachOffsetY).
// Team (everything else): a course's opening words -- events 7-12 (Whomp's, Jolly Roger's, Cool Cool Mountain's ...,
// func_ov002_020c44c4) and the first course's own, which its player says to themself (ShowMessage(*this, 0x177): the
// Talk state with mTalkActor the player); a cutscene script's (KuppaScript KS_MESSAGE: the castle's letter, Bowser's
// voice, a star appearing); Lakitu's camera lesson on the castle grounds (daCJugem: func_0201f32c 1-3, no player's).
static int coop_msg_personal() {
    extern uint8_t data_0209d660;   // (a message up: Message.cpp)
    extern void *gPlayers[];
    const int c = sm64ds_coop_n();
    if (!c || !data_0209d660) return -1;
    for (int k = 0; k < c && k < 4; ++k) {
        const uint8_t *p = static_cast<const uint8_t *>(gPlayers[k]);
        if (!p) continue;
        const void *st = *reinterpret_cast<void *const *>(p + 0x370);   // daPly_c::mState
        const uint8_t step = p[0x6e3];                                   // ... mStateStep
        if (st == data_ov002_0211046c && step != 0 && *reinterpret_cast<void *const *>(p + 0x368) != p) return k;   // (mTalkActor)
        if (st == data_ov002_0211022c && (step == 20 || step == 21)) return k;
        const uint8_t ev = p[0x71e], ev_step = p[0x71f];                // (mEventId, mEventStep)
        if (ev >= 1 && ev <= 6 && (ev_step == 2 || ev_step == 3)) return k;
    }
    return -1;
}
// a team message up on the main screen's message layer (BG3; data_0209d698 0)
static bool coop_msg_team() {
    extern uint8_t data_0209d660, data_0209d698;
    return sm64ds_coop_n() && data_0209d660 && data_0209d698 == 0 && coop_msg_personal() < 0;
}
// ... drawn on its own (game_coop_msg_view), in no part's picture: a team message with the window split, over all of it
// ... or a personal one beside the moving split line: each part's picture is the whole window's, slid, so a box in it
// was cut by the line or had the line moved for it, the other half left too small. On its own it goes in its owner's half
static bool coop_msg_lifted() {
    extern uint8_t data_0209d698;
    return g_line_mode && data_0209d698 == 0 && coop_msg_personal() >= 0 && sm64ds_coop_team_hud();
}
static bool coop_msg_overlay() { return (coop_msg_team() && sm64ds_coop_team_hud()) || coop_msg_lifted(); }
// where game_coop_msg_view's picture goes, for the host: 0 the whole window, else bit 1, its owner's part (bits 2-3) and
// the box at its full size (bits 4-11 its left, 12-19 and 20-27 its middle), the size it is fitted by while it opens
static uint32_t coop_msg_place() {
    if (!coop_msg_lifted()) return 0;
    return 2u | static_cast<uint32_t>(g_group[coop_msg_owner()] & 3) << 2 | static_cast<uint32_t>(gMsgBoxLeft) << 4 |
           static_cast<uint32_t>(gMsgBoxCenterX) << 12 | static_cast<uint32_t>(gMsgBoxCenterY) << 20;
}
extern "C" int sm64ds_coop_pressed(int slot) {   // (a co-op player's buttons pressed this frame, whoever's update is running)
    extern uint16_t data_020a0e5a[];
    return slot >= 0 && slot < 4 ? data_020a0e5a[slot * 2] : 0;
}
static int coop_msg_owner() {   // (a personal message's player, else player 1: a team message, or a message not placed)
    extern uint8_t data_0209d660;   // (a message up: Message.cpp)
    if (!sm64ds_coop_n() || !data_0209d660) return -1;
    const int k = coop_msg_personal();
    return k >= 0 ? k : 0;
}
static bool coop_msg_shares(int k) {   // (no message, or k shares its owner's picture)
    const int o = coop_msg_owner();
    return o < 0 || (k >= 0 && k < 4 && g_group[k] == g_group[o]);
}
// the message shows in the picture of k's part: none up, or k shares a personal (or not overlaid) message's picture
static bool coop_msg_shown(int k) { return !coop_msg_overlay() && coop_msg_shares(k); }
// dScStage_c::UpdateMessage (hostfix): while it runs, player 1's input slot holds the owner's group's buttons and
// stick -- the presses of everyone in it, the first stick held -- and gets player 1's back after
extern "C" void sm64ds_msg_swap(int on) {
    extern uint16_t data_020a0e5a[];                     // (pressed this frame: a u16 every 4 bytes, by slot)
    extern int16_t data_0209f4a2[], data_0209f4a4[];      // (the stick: an s16 every 0x18 bytes, by slot)
    extern uint8_t gActivePlayerSlot;
    static bool swapped;
    static uint16_t pressed_was;
    static int16_t x_was, y_was;
    static uint8_t slot_was;
    if (!on) {
        if (swapped) { data_020a0e5a[0] = pressed_was; data_0209f4a2[0] = x_was; data_0209f4a4[0] = y_was; gActivePlayerSlot = slot_was; }
        swapped = false;
        return;
    }
    swapped = false;
    const int o = coop_msg_owner();
    if (o < 0) return;
    pressed_was = data_020a0e5a[0]; x_was = data_0209f4a2[0]; y_was = data_0209f4a4[0]; slot_was = gActivePlayerSlot;
    uint16_t p = 0;
    int16_t x = 0, y = 0;
    const bool team = coop_msg_team();   // (a team message: anyone's A)
    for (int k = 0; k < sm64ds_coop_n(); ++k) {
        if (!team && g_group[k] != g_group[o]) continue;
        p |= data_020a0e5a[k * 2];
        if (!x && !y) { x = data_0209f4a2[k * 12]; y = data_0209f4a4[k * 12]; }
    }
    data_020a0e5a[0] = p; data_0209f4a2[0] = x; data_0209f4a4[0] = y; gActivePlayerSlot = 0;
    swapped = true;
}
// The player in a talk with someone, box or no box (between two of a Bob-omb Buddy's the cannon is shown), or -1
static int coop_talker() {
    extern void *gPlayers[];
    for (int k = 0; k < sm64ds_coop_n() && k < 4; ++k) {
        const uint8_t *p = static_cast<const uint8_t *>(gPlayers[k]);
        if (p && *reinterpret_cast<void *const *>(p + 0x370) == data_ov002_0211046c && p[0x6e3] != 0 && *reinterpret_cast<void *const *>(p + 0x368) != p) return k;   // (mState, mStateStep, mTalkActor)
    }
    return -1;
}
// The camera a talk's scene plays on: the one the talker's part shows (another player's: its saved state). On gCamera,
// player 1's, player 2's Bob-omb showed the cannon to player 1
extern "C" void *sm64ds_cam_base_of(int pid);
extern "C" void *sm64ds_coop_talk_cam(const void *player, void *cam) {
    if (!sm64ds_coop_n() || !player || cam != gCamera) return cam;
    const int lead = g_group[static_cast<const uint8_t *>(player)[0x6d8] & 3];   // (daPly_c::mPlayerNo)
    void *b = lead > 0 ? sm64ds_cam_base_of(lead) : nullptr;
    return b ? b : cam;
}
static bool coop_talk_scene() {
    extern void *gPlayers[];
    const int k = coop_talker();
    return k >= 0 && gCamera && rt::cam_scene(sm64ds_coop_talk_cam(gPlayers[k], gCamera));
}
// ... and one talk at a time: the box and the pause are the game's one of each (daPly_c::StartTalk)
extern "C" int sm64ds_coop_talk_busy(const void *player) {
    extern void *gPlayers[];
    const int k = coop_talker();
    return k >= 0 && gPlayers[k] != player;
}
// the players split off from a talk play on: the game lets only the talking actors update till it is over
// (gNextActorUpdateMask 0x800000) -- they get that bit too while it lasts, the scene between two boxes as well
static void coop_msg_free_step() {
    extern void *gPlayers[];
    static bool freed[4];
    const int box = coop_msg_owner(), o = box >= 0 ? box : coop_talker();
    const bool team = coop_msg_team();   // (a team message: everyone waits, as on the DS)
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr && g_frames % 15 == 0 && o >= 0) {
        extern uint8_t data_0209d660;
        extern int16_t data_0209d6d4;   // (the message's id)
        std::fprintf(stderr, "coopmsg %llu: message %d id %d owner %d team %d overlay %d groups %d %d talk %d %d\n", (unsigned long long)g_frames, data_0209d660,
                     data_0209d6d4, o, team ? 1 : 0, coop_msg_overlay() ? 1 : 0, g_group[0], g_group[1],
                     gPlayers[0] ? _ZN7daPly_c12GetTalkStateEv(gPlayers[0]) : -9, gPlayers[1] ? _ZN7daPly_c12GetTalkStateEv(gPlayers[1]) : -9);
    }
    for (int k = 0; k < 4; ++k) {
        uint8_t *p = static_cast<uint8_t *>(gPlayers[k]);
        const bool fr = p && o >= 0 && k < sm64ds_coop_n() && g_group[k] != g_group[o] && !team;
        if (!p) { freed[k] = false; continue; }
        uint32_t &f = *reinterpret_cast<uint32_t *>(p + 0xb0);   // (dActor_c::mFlags)
        if (fr) { f |= 0x800000u; freed[k] = true; }
        else if (freed[k]) { f &= ~0x800000u; freed[k] = false; }
    }
}
// Off-screen sleep with a camera per player (the co-op checklist's item 1). On the DS an actor that sleeps
// off screen (dActor_c::mFlags bit 0, most enemies) stops while the one camera doesn't have it (BeforeBehavior: the
// camera's view and dClipper::ClipSphere against its clip distance); a 0x10000 actor skips its whole step. Co-op has a
// camera per player: an actor sleeps only when no player's camera has it -- the same test against each other player's
// camera (dCamera_c::Render's view and frustum, sm64ds_cam_clip_view, from that camera's state after its step: the next
// step's clip, as player 1's matrix is last step's render). Player 1's in-view flags stay player 1's (their picture and
// sounds); only the sleep asks the others' cameras (sm64ds_coop_seen, d_actor.cpp hostfix). Players out of the course
// don't count (they watch a teammate). SM64DS_COOP_ONE_VIEW=1: the DS's rule (player 1's camera alone), for tests;
// SM64DS_SLEEP_TRACE: each step, the actors player 1's camera alone would have put to sleep that another camera has.
extern "C" void sm64ds_cam_clip_view(const void *cam, void *mtx, void *clip);         // (d_camera.cpp hostfix)
extern "C" int sm64ds_clip_in_view(const void *actor, const void *mtx, void *clip, int scope);   // (d_actor.cpp hostfix)
static int32_t g_view_mtx[4][12];                 // each other player's camera's view (Matrix4x3, 20.12)
alignas(8) static uint8_t g_view_clip[4][0x80];   // ... and its frustum (a dClipper)
static uint8_t g_view_mask;                       // the players whose camera counts this step
static int g_seen_n;                              // (SM64DS_SLEEP_TRACE: actors kept awake by another camera, this step)
static char g_seen_ids[160];
static void coop_zoom_trace();
static void coop_views_step() {
    coop_zoom_trace();
    extern void *gCamera;
    static const bool tr = std::getenv("SM64DS_SLEEP_TRACE") != nullptr;
    if (tr && g_seen_n) std::fprintf(stderr, "sleep %llu: %d awake by another camera%s:%s\n", (unsigned long long)g_frames, g_seen_n,
                                     std::getenv("SM64DS_COOP_ONE_VIEW") ? " (one camera: asleep)" : "", g_seen_ids);
    g_seen_n = 0;
    g_seen_ids[0] = 0;
    g_view_mask = 0;
    // (split-screen VS too: every camera there is one of the players' -- gGameMode 1, g_cam_n the cameras in this one game)
    const int c = sm64ds_coop_n() ? sm64ds_coop_n() : gGameMode == 1 ? g_cam_n : 0;
    if (c < 2 || !gCamera || g_cam_depth) return;
    alignas(8) static uint8_t cam[0x1a8];
    for (int k = 1; k < c && k < g_cam_n && k < gNumPlayers && k < 4; ++k) {
        if (!g_cam_have[k] || g_coop_out[k]) continue;
        std::memcpy(cam, gCamera, 0x50);
        std::memcpy(cam + 0x50, g_cam_save[k], sizeof g_cam_save[k]);
        sm64ds_cam_clip_view(cam, g_view_mtx[k], g_view_clip[k]);
        g_view_mask |= static_cast<uint8_t>(1u << k);
    }
}
// (split-screen VS: its inputs don't come through sm64ds_coop_inputs, so from the camera's step, every player's camera
// just moved -- dCamera_c::Behavior, hostfix_manual.json)
extern "C" void sm64ds_vs_views(void) { if (gGameMode == 1) coop_views_step(); }
extern "C" int sm64ds_coop_seen(void *actor) {
    if (!g_view_mask) return 0;
    for (int k = 1; k < 4; ++k) {
        if (!(g_view_mask >> k & 1) || !sm64ds_clip_in_view(actor, g_view_mtx[k], g_view_clip[k], rt::g_scope_on[k])) continue;
        static const bool tr = std::getenv("SM64DS_SLEEP_TRACE") != nullptr;
        if (tr) {
            const uint8_t *a = static_cast<const uint8_t *>(actor);
            const int32_t *p = reinterpret_cast<const int32_t *>(a + 0x5c);
            if (g_seen_n++ < 6) {
                const size_t l = std::strlen(g_seen_ids);
                std::snprintf(g_seen_ids + l, sizeof g_seen_ids - l, " %u@%d,%d,%d(p%d)", *reinterpret_cast<const uint16_t *>(a + 0xc),
                              p[0] >> 12, p[1] >> 12, p[2] >> 12, k + 1);
            }
        }
        static const bool one = std::getenv("SM64DS_COOP_ONE_VIEW") != nullptr;
        return one ? 0 : 1;
    }
    return 0;
}
// Off screen (dActor_c::mFlags bit 3) also turns touch off, not only sleep: a coin's pickup, a solid object's collider
// (dBgActor_c::IsClsnInRangeOnScreen) and some 35 actors' own tests read it. It is player 1's camera's, so player 2 walked
// through coins, crates and platforms that player 1 couldn't see. While an actor takes its step the bit is on only when no
// player's camera has it (bit 4, past its shadow's distance, with it); player 1's comes back right after, for their picture
// (dActor_c::BeforeBehavior / AfterBehavior, hostfix_manual.json). SM64DS_COOP_ONE_VIEW=1: the DS's rule
// Bit 5 with them: an actor is made with it and loses it when player 1's camera first has it (BeforeRender draws nothing
// before then: its model is unplaced) -- player 2 couldn't see what player 1 had never seen. Its step places it, so it stays off
static void *g_step_actor;
static uint32_t g_step_bits;
extern "C" void sm64ds_step_seen(void *actor, uint32_t *flags) {
    g_step_actor = nullptr;
    if (!g_view_mask || !(*flags & 8)) return;
    if (reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(actor) + 0x74)[0] == 0x7fffffff) return;   // (mCamSpacePos: in an area not showing)
    if (!sm64ds_coop_seen(actor)) return;
    g_step_actor = actor;
    g_step_bits = *flags & 0x18;
    *flags &= ~0x38u;
}
extern "C" void sm64ds_step_seen_end(void *actor, uint32_t *flags) {
    if (g_step_actor != actor || !actor) return;
    *flags |= g_step_bits;
    g_step_actor = nullptr;
}
static void sm64ds_coop_track() {
    coop_snap_due();
    extern void *gPlayers[];
    const int c = sm64ds_coop_n();
    sm64ds_coop_leave_step();   // (a player who dropped out, taken off)
    coop_close_step();          // (everyone close together: one picture)
    coop_msg_free_step();       // (a message: the players split off from its owner play on)
    coop_views_step();          // (each other player's camera, for the off-screen sleep: sm64ds_coop_seen)
    if (static const bool tr = std::getenv("SM64DS_HELD_TRACE") != nullptr; tr) {   // (test runs: what each player holds)
        static int32_t was[4];
        for (int k = 0; k < c && k < 4; ++k) {
            const uint8_t *p = static_cast<const uint8_t *>(gPlayers[k]);
            const int32_t h = p ? *reinterpret_cast<const int32_t *>(p + 0x358) : 0;   // (daPly_c::mHeldObj)
            if (h != was[k]) {
                was[k] = h;
                const dActor_c *a = h ? reinterpret_cast<const dActor_c *>(static_cast<uintptr_t>(static_cast<uint32_t>(h))) : nullptr;
                std::fprintf(stderr, "held %llu: player %d holds %d\n", (unsigned long long)g_frames, k + 1,
                             a ? static_cast<int>(*reinterpret_cast<const uint16_t *>(reinterpret_cast<const uint8_t *>(a) + 0xc)) : -1);
            }
        }
    }
    coop_switch_step();         // (Select: another character)
    sm64ds_coop_join();   // (a player who dropped in, seated -- here, in the game's own step: seating reads files)
    coop_follow();
    for (int k = 0; k < c; ++k) if (g_coop_out[k] && gPlayers[k]) static_cast<uint8_t *>(gPlayers[k])[0x6f5] = 0;   // (out: hidden -- mOpacity)
    // (test runs: SM64DS_COOP_STICK="k:x,y[,camera[,its tilt]]@frame+frames;..." -- another player's stick)
    for (const char *e = std::getenv("SM64DS_COOP_STICK"); e && *e; e = std::strchr(e, ';') ? std::strchr(e, ';') + 1 : "") {
        int k = 0, x = 0, y = 0, cx = 0, cy = 0; unsigned at = 0, n = 0;
        const bool ok5 = std::sscanf(e, "%d:%d,%d,%d,%d@%u+%u", &k, &x, &y, &cx, &cy, &at, &n) == 7;
        if (!ok5) cy = 0;
        const bool ok4 = ok5 || std::sscanf(e, "%d:%d,%d,%d@%u+%u", &k, &x, &y, &cx, &at, &n) == 6;
        if ((ok4 || std::sscanf(e, "%d:%d,%d@%u+%u", &k, &x, &y, &at, &n) == 5) && k > 0 && k < 4 && g_frames >= at && g_frames <= at + n + 4) {   // (+4: let go even when the count steps past at + n)
            g_coop_sx[k] = g_frames < at + n ? x : 0;   // (let go at the end)
            g_coop_sy[k] = g_frames < at + n ? y : 0;
            g_coop_cx[k] = g_frames < at + n && ok4 ? cx : 0;
            g_coop_cy[k] = g_frames < at + n && ok4 ? cy : 0;
        }
    }
    // (test runs: SM64DS_COOP_KEYS="k:keys@frame+frames;..." -- another player's buttons, as the DS's key bits)
    if (const char *keys_env = std::getenv("SM64DS_COOP_KEYS")) {   // (held only inside each window: a later press is a fresh one)
        uint16_t want[4] = {}; bool named[4] = {};
        for (const char *e = keys_env; *e; e = std::strchr(e, ';') ? std::strchr(e, ';') + 1 : "") {
            int k = 0; unsigned keys = 0, at = 0, n = 0;
            if (std::sscanf(e, "%d:%i@%u+%u", &k, &keys, &at, &n) == 4 && k > 0 && k < 4) {
                named[k] = true;
                if (g_frames >= at && g_frames < at + n) want[k] |= static_cast<uint16_t>(keys & 0x2fff);
            }
        }
        for (int k = 1; k < 4; ++k) if (named[k]) g_coop_keys[k] = want[k];
    }
    coop_bubbles_step();
    for (int k = 0; k < c; ++k) {
        const uint8_t *p = static_cast<const uint8_t *>(gPlayers[k]);
        if (!p || !coop_up(k) || p[0x6de] || p[0x706]) continue;   // (in the air, under water)
        std::memcpy(g_coop_safe[k], p + 0x5c, sizeof g_coop_safe[k]);
        g_coop_safe_have[k] = true;
    }
    // (test runs) SM64DS_COOP_DROP=k@frame: player k+1 falls out of the world; SM64DS_COOP_HURT=k@frame: their
    // health to 0 (knocked down); SM64DS_COOP_LIVES=k@frame=n: their lives
    // SM64DS_COOP_BEHIND=k@frame: their camera put behind them, whatever is there
    for (const char *v = std::getenv("SM64DS_COOP_BEHIND"); v && *v; v = std::strchr(v, ',') ? std::strchr(v, ',') + 1 : "")
        if (unsigned who = 0, at = 0; std::sscanf(v, "%u@%u", &who, &at) == 2 && g_frames == at && who < 4 && gPlayers[who]) rt::cam_behind(static_cast<int>(who));
    for (const char *var : {"SM64DS_COOP_DROP", "SM64DS_COOP_HURT", "SM64DS_COOP_LIVES"})   // (k@frame, k@frame...)
        for (const char *v = std::getenv(var); v && *v; v = std::strchr(v, ',') ? std::strchr(v, ',') + 1 : "") {
            unsigned who = 0, at = 0, hp = 0;   // (HURT: "k@frame=health" leaves that much)
            if (std::sscanf(v, "%u@%u=%u", &who, &at, &hp) < 2 || g_frames != at || who >= 4 || !gPlayers[who]) continue;
            if (var[12] == 'D') reinterpret_cast<int32_t *>(static_cast<uint8_t *>(gPlayers[who]) + 0x5c)[1] = -0x7600000;
            else if (var[12] == 'L') coop_lives_set(static_cast<int>(who), static_cast<int>(hp));
            else gPlayerHealth[who] = static_cast<int16_t>(hp << 8);
        }
}
// Another player's picture (game_vs_view): the health meter shows their health -- in place while they are hurt,
// hidden at full (the game's meter is player 1's: its count and slide), put back after the picture
static bool g_coop_meter_swapped;
static uint8_t g_coop_meter_shown, *g_coop_meter_p;
static int16_t g_coop_meter_y, *g_coop_meter_yp;
extern "C" int sm64ds_coop_meter(unsigned char *shown, short *y) {
    if (sm64ds_coop_n() && !std::getenv("SM64DS_COOP_BIG_METER")) return 1;   // (co-op: the small meters by the lives rows instead)
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr && g_frames % 20 == 0)
        std::fprintf(stderr, "coop meter %llu: local %d view %d health %d\n", (unsigned long long)g_frames, gLocalPlayerId, g_view_pass, gPlayerHealth[gLocalPlayerId < 4 ? gLocalPlayerId : 0] >> 8);
    if (!sm64ds_coop_n() || gLocalPlayerId == 0 || gLocalPlayerId >= 4) return 0;
    const int h = gPlayerHealth[gLocalPlayerId] >> 8;
    if (h >= 8 || h < 0) return 1;
    if (!g_coop_meter_swapped) {
        g_coop_meter_swapped = true;
        g_coop_meter_p = shown; g_coop_meter_shown = shown[0];
        g_coop_meter_yp = y; g_coop_meter_y = *y;
    }
    shown[0] = static_cast<uint8_t>(h);
    *y = 0x19;
    return 0;
}
static bool coop_own_hud() {   // (co-op: every player's part draws its own HUD -- their meter, lives, head)
    return sm64ds_coop_n() && gLocalPlayerId > 0 && gLocalPlayerId < 4;
}
// a player's part: their lives in the game's counter, and a Yoshi's head (OBJ palette 13) in their colour -- put back after
static int8_t g_lives_was;
static bool g_lives_swapped;
static void coop_lives_swap_in() {
    extern int8_t gNumLives;
    if (!coop_own_hud()) return;
    g_lives_swapped = true;
    g_lives_was = gNumLives;
    gNumLives = static_cast<int8_t>(coop_lives_of(gLocalPlayerId));
}
// a Yoshi player's own head in their part: their colour in a spare OBJ palette (9, 12, 15 -- kept: the host reads the
// palettes after the pass), -1 the icon's own
extern "C" int sm64ds_coop_own_icon_pal(int chr) {
    static const int kSpare[4] = {13, 9, 12, 15};   // (player 1 too: their Yoshi may be any colour now -- 13, unused in play; 12 not 14,
                                                    // the cannon crosshair's own: it went pink at 3-4 players)
    if (!sm64ds_coop_n() || chr != 3 || gLocalPlayerId > 3 || (!g_lives_swapped && gLocalPlayerId != 0)) return -1;
    coop_yoshi_life_pal(0x05000200u + kSpare[gLocalPlayerId] * 0x20u, g_vs_col[gLocalPlayerId]);
    return kSpare[gLocalPlayerId];
}
static void coop_lives_swap_out() {
    extern int8_t gNumLives;
    if (!g_lives_swapped) return;
    g_lives_swapped = false;
    gNumLives = g_lives_was;
}
static void coop_meter_restore() {
    if (!g_coop_meter_swapped) return;
    g_coop_meter_swapped = false;
    g_coop_meter_p[0] = g_coop_meter_shown;
    *g_coop_meter_yp = g_coop_meter_y;
}
extern "C" int sm64ds_coop_down(void) {
    extern void *gPlayers[];
    extern uint8_t gActivePlayerSlot;
    const int c = sm64ds_coop_n(), me = gActivePlayerSlot;
    if (!c || me >= c || !gPlayers[me]) return 0;
    int mate = -1;
    for (int k = 0; k < c && mate < 0; ++k) if (k != me && coop_up(k)) mate = k;
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
        std::fprintf(stderr, "coop %llu: player %d knocked out, teammate %d, their lives %d\n", (unsigned long long)g_frames, me + 1, mate + 1, coop_lives_of(me));
    if (mate < 0) return 0;
    uint8_t *p = static_cast<uint8_t *>(gPlayers[me]);
    if (coop_lives_of(me) <= 0) { g_coop_out[me] = true; return 1; }
    coop_lives_set(me, coop_lives_of(me) - 1);   // (their own)
    const int32_t *at = g_coop_safe_have[mate] ? g_coop_safe[mate] : reinterpret_cast<const int32_t *>(static_cast<uint8_t *>(gPlayers[mate]) + 0x5c);
    std::memcpy(p + 0x53c, at, 12);                                // daPly_c::mSpawnPos: the respawn starts there (the bubble then ours)
    coop_bubble_start(me, reinterpret_cast<const int32_t *>(static_cast<uint8_t *>(gPlayers[mate]) + 0x5c), false);
    gPlayerHealth[me] = 0x800;
    *reinterpret_cast<uint16_t *>(p + 0x6ce) |= 0x80;              // mStateFlags: respawn after this step
    return 1;
}
// the input slots (func_0203df40's local step copied player 1's into all four): the others' own
extern "C" uint8_t data_020a1154[];
extern "C" int sm64ds_cam_yaw_of(int pid, int16_t *out);
// The camera's turn (or its tilt) for player i's camera: a group's leader takes every member's right stick (the strongest way
// wins: added, clamped), a member's own camera none (it shows nowhere)
static int32_t coop_group_stick(int i, int32_t host, const int32_t *others) {
    if (!sm64ds_coop_n() || i < 0 || i > 3) return i == 0 ? host : others[i & 3];
    if (g_group[i] != i) return 0;
    int32_t sum = 0;
    for (int m = 0; m < g_coop_n && m < 4; ++m) if (g_group[m] == i) sum += m == 0 ? host : others[m];
    return std::clamp(sum, -4096, 4096);
}
static int32_t coop_group_cx(int i) { return coop_group_stick(i, g_cam_x_host, g_coop_cx); }
static int32_t coop_group_cy(int i) { return coop_group_stick(i, g_cam_y_host, g_coop_cy); }
static void camyaw_trace() {   // (test runs: SM64DS_CAMYAW_TRACE -- each camera's yaw, every 10 frames)
    static uint64_t camyaw_last;
    if (static const bool ct = std::getenv("SM64DS_CAMYAW_TRACE") != nullptr; ct && g_cam_n > 1 && g_frames / 10 != camyaw_last && gCamera) {
        camyaw_last = g_frames / 10;   // (test runs: each camera's yaw)
        std::fprintf(stderr, "camyaw %llu: p1 %d", (unsigned long long)g_frames, *reinterpret_cast<const int16_t *>(static_cast<const uint8_t *>(gCamera) + 0x17c));
        for (int k = 1; k < g_cam_n && k < 4; ++k)
            std::fprintf(stderr, " | p%d %d%s", k + 1, g_cam_have[k] ? *reinterpret_cast<const int16_t *>(g_cam_save[k] + 0x17c - 0x50) : 0, g_cam_have[k] ? "" : " (none)");
        { extern uint8_t data_0209f498[]; std::fprintf(stderr, "  modes %d %d held %04x %04x", data_0209f498[0x16], data_0209f498[0x18 + 0x16], *reinterpret_cast<const uint16_t *>(data_0209f498 + 4), *reinterpret_cast<const uint16_t *>(data_0209f498 + 0x18 + 4)); }
        std::fprintf(stderr, "  groups %d %d\n", g_group[0], g_group[1]);
    }
}
// the way player k's stick is turned now: their picture's camera's
static int16_t coop_input_yaw(int k) {
    int16_t y = 0;
    if (g_group[k] > 0 && sm64ds_cam_yaw_of(g_group[k], &y)) return y;
    std::memcpy(&y, data_020a1154 + 0x10, 2);
    return y;
}
static bool coop_yaw_kept(int k, int16_t *yaw) {
    if (!g_yaw_keep[k]) return false;
    const double x = g_coop_sx[k], y = g_coop_sy[k];
    if (std::hypot(x, y) < 1200 || std::fabs(std::remainder(std::atan2(y, x) - g_yaw_stick[k], 6.283185307179586)) > 0.7) { g_yaw_keep[k] = false; return false; }
    *yaw = g_yaw_kept[k];
    return true;
}
// (test runs: where each player is and the way their stick is turned, logged -- SM64DS_COOP_WALK_LOG=file -- and given back
//  to another build -- SM64DS_COOP_WALK_PLAY=file: a recorded session walked the same way under another camera)
static void coop_walk_log(int c) {
    extern void *gPlayers[];
    static FILE *out = std::getenv("SM64DS_COOP_WALK_LOG") ? std::fopen(std::getenv("SM64DS_COOP_WALK_LOG"), "w") : nullptr;
    static FILE *in = std::getenv("SM64DS_COOP_WALK_PLAY") ? std::fopen(std::getenv("SM64DS_COOP_WALK_PLAY"), "r") : nullptr;
    static unsigned long long at = 0;
    static int got[4][5];   // (the stage, the stick's turn, the place)
    if (!c || (!in && !out)) return;
    for (int k = 0; k < c && k < 4 && k < gNumPlayers; ++k) {
        int32_t *p = gPlayers[k] ? reinterpret_cast<int32_t *>(static_cast<uint8_t *>(gPlayers[k]) + 0x5c) : nullptr;
        int16_t y;
        std::memcpy(&y, data_020a1154 + k * 0x24 + 0x10, 2);
        if (out) std::fprintf(out, "%llu %d %d %d %d %d %d\n", (unsigned long long)g_frames, k, p ? gCurrentSublevel : -1, y, p ? p[0] : 0, p ? p[1] : 0, p ? p[2] : 0);
        if (!in) continue;
        for (unsigned long long f = at; f <= g_frames;) {   // (a step's lines: read once, as its first player asks)
            static unsigned long long nf; static int nk = -1, n[5];
            if (nk < 0 && std::fscanf(in, "%llu %d %d %d %d %d %d", &nf, &nk, &n[0], &n[1], &n[2], &n[3], &n[4]) != 7) { nk = -1; break; }
            if (nf > g_frames) break;
            at = f = nf;
            std::memcpy(got[nk & 3], n, sizeof n);
            nk = -1;
        }
        if (at != g_frames) continue;
        y = static_cast<int16_t>(got[k][1]);
        std::memcpy(data_020a1154 + k * 0x24 + 0x10, &y, 2);
        if (p && got[k][0] == gCurrentSublevel) std::memcpy(p, got[k] + 2, 12);
    }
}
extern "C" void sm64ds_coop_inputs(void) {
    const int c = sm64ds_coop_n();
    if (c) { g_cam_x = coop_group_cx(0); g_cam_y = coop_group_cy(0); }   // (player 1's camera: everyone's in its group)
    camyaw_trace();
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr && g_frames % 10 == 0) {   // (debugging)
        extern uint8_t data_020a0e58[];
        extern uint8_t data_0209f498[];
        extern void *gPlayers[];
        uint16_t k1, pad1, rec1;
        std::memcpy(&k1, data_020a1154 + 0x24 + 0xe, 2); std::memcpy(&pad1, data_020a0e58 + 4, 2); std::memcpy(&rec1, data_0209f498 + 0x18 + 4, 2);
        extern short gNumCoins[];
        std::fprintf(stderr, "coop %llu: n %d mode %d keys %04x slot %04x pad %04x rec %04x players %p %p coins %d %d\n", (unsigned long long)g_frames, c, gGameMode,
                     g_coop_keys[1], k1, pad1, rec1, gPlayers[0], gPlayers[1], gNumCoins[0], gNumCoins[1]);
    }
    for (int k = 1; k < c; ++k) {
        uint8_t *r = data_020a1154 + k * 0x24;
        std::memset(r + 4, 0, 8);                                   // no touch
        const uint16_t keys = g_coop_keys[k] & ~4u;                   // its buttons (Select is the character switch: coop_switch)
        std::memcpy(r + 0xe, &keys, 2);
        int16_t yaw;   // its own camera's turn (one picture for everyone: player 1's, which the local step left there)
        // (sharing a part: its leader's camera's turn -- player 1's already there from the local copy)
        const int lead = g_group[k];
        if (coop_yaw_kept(k, &yaw)) std::memcpy(r + 0x10, &yaw, 2);
        else if (lead == k) {
            if (sm64ds_cam_yaw_of(k, &yaw)) {
                if (k > 0 && k < 4 && g_fuse[k] > 0.002f) {   // (its picture blending into player 1's as they near: the stick
                    int16_t y0;                                  //  turned by the picture's way, the same blend)
                    std::memcpy(&y0, data_020a1154 + 0x10, 2);
                    yaw = static_cast<int16_t>(yaw + std::lround(static_cast<int16_t>(y0 - yaw) * std::min(1.0f, g_fuse[k])));
                }
                std::memcpy(r + 0x10, &yaw, 2);
            }
        }
        else if (lead > 0 && sm64ds_cam_yaw_of(lead, &yaw)) std::memcpy(r + 0x10, &yaw, 2);
    }
    coop_walk_log(c);
    coop_warp_step();
    sm64ds_coop_track();
}
static int32_t coop_group_cx(int i);
static int32_t coop_group_cy(int i);
static bool port_input(int i, PortInput &in) {
    // (test runs: SM64DS_STICK_DIR="deg@frame+frames[;...]" -- player 1's stick full toward a WORLD direction, 0 +z, 90 +x,
    //  through its camera's yaw as the game reads the stick: forward is the yaw + 180 degrees, right 90 below forward)
    if (i == 0) for (const char *e = std::getenv("SM64DS_STICK_DIR"); e && *e; e = std::strchr(e, ';') ? std::strchr(e, ';') + 1 : "") {
        double deg = 0; unsigned at = 0, n = 0;
        if (std::sscanf(e, "%lf@%u+%u", &deg, &at, &n) == 3 && g_frames >= at && g_frames < at + n && gCamera) {
            const double yaw = *reinterpret_cast<const int16_t *>(static_cast<const uint8_t *>(gCamera) + 0x17c) * 3.14159265358979 / 32768.0;
            const double rel = deg * 3.14159265358979 / 180.0 - (yaw + 3.14159265358979);
            in = {static_cast<int32_t>(std::lround(-std::sin(rel) * 4096)), static_cast<int32_t>(std::lround(std::cos(rel) * 4096)), 0, false, false};
            return true;
        }
    }
    if (sm64ds_link_live()) {
        const uint8_t *e = sm64ds_link_ext(i);
        if (!e) return false;
        LinkExt x;
        std::memcpy(&x, e, sizeof x);
        in = {x.stick_x, x.stick_y, x.cam_x, x.cam_y, (x.flags & 1) != 0, (x.flags & 2) != 0};
        return true;
    }
    if (i != 0) {   // (co-op: the others' sticks; the camera's turn the group's -- its leader's camera, any member's stick)
        if (!sm64ds_coop_n() || i >= g_coop_n) return false;
        in = {g_coop_sx[i], g_coop_sy[i], coop_group_cx(i), coop_group_cy(i), g_swim_invert != 0, g_cannon_invert != 0};
        return true;
    }
    in = {g_stick_x, g_stick_y, g_cam_x, g_cam_y, g_swim_invert != 0, g_cannon_invert != 0};
    return true;
}

// coop.h's views and forwarders
namespace rt {
int coop_picture_of(int k) { return ::coop_picture_of(k); }
void camyaw_trace() { ::camyaw_trace(); }
bool coop_hall_on() { return ::coop_hall_on(); }
bool port_input(int i, PortInput &in) { return ::port_input(i, in); }
bool cam_player_looking() { return ::cam_player_looking(); }
bool cam_player_in_cannon() { return ::cam_player_in_cannon(); }
bool look_rules_on() { return ::look_rules_on(); }
bool coop_up(int k, bool respawning_too) { return ::coop_up(k, respawning_too); }
const int8_t (&g_group)[4] = ::g_group;
const uint32_t (&g_pies)[4][4] = ::g_pies;
const int (&g_wipe_type)[2] = ::g_wipe_type;
const int (&g_wipe_interp)[2] = ::g_wipe_interp;
const uint32_t *wipe_lines() { return ::wipe_lines(); }
uint32_t coop_msg_place() { return ::coop_msg_place(); }
bool coop_msg_shares(int k) { return ::coop_msg_shares(k); }
bool coop_msg_shown(int k) { return ::coop_msg_shown(k); }
bool coop_msg_overlay() { return ::coop_msg_overlay(); }
bool coop_msg_in_box(int x, int y) { return ::coop_msg_in_box(x, y); }
void coop_yoshi_life_pal(uint32_t addr, int colour) { ::coop_yoshi_life_pal(addr, colour); }
void coop_snap_later(int k) { ::coop_snap_later(k); }
void coop_meter_restore() { ::coop_meter_restore(); }
bool coop_own_hud() { return ::coop_own_hud(); }
bool coop_tele_fade(int pid, uint32_t *bldcnt, uint32_t *bldy) { return ::coop_tele_fade(pid, bldcnt, bldy); }
void coop_lives_swap_in() { ::coop_lives_swap_in(); }
void coop_lives_swap_out() { ::coop_lives_swap_out(); }
}

// ---- The wifi co-op video's checklist, item 7 ----
// (a) Music: a player's power-up or state music (daPly_c::StartPowerupMusic / StartStateMusic -> Sound::SetMusic(player,
// id)) played only for player 1 on the DS (Sound.cpp: any other player's call is dropped). Co-op: the latest asked for
// plays ("latest one wins"); when it ends, the latest another player still has takes over, else the course's music
// comes back (Sound.cpp hostfixes on SetMusic's and EndMusic's player check). The low-health alarm is left as it is.
static uint32_t g_mus_want[4], g_mus_seq[4], g_mus_n;
static int g_mus_cur = -1;   // (whose music plays now; -1 the course's)
static bool g_mus_inner;     // (our own calls back into SetMusic / EndMusic)
namespace Sound { void SetMusic(unsigned int, unsigned int); void EndMusic(unsigned int); }
static void coop_music_reset() { for (int k = 0; k < 4; ++k) g_mus_want[k] = 0; g_mus_cur = -1; }
extern "C" unsigned sm64ds_coop_music(unsigned p, unsigned m, int set) {
    if (g_mus_inner || !sm64ds_coop_n() || p > 3) return p;
    static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr;
    if (set) {
        g_mus_want[p] = m;
        g_mus_seq[p] = ++g_mus_n;
        g_mus_cur = static_cast<int>(p);
        if (tr) std::fprintf(stderr, "coop %llu: music 0x%x for player %u (the latest)\n", (unsigned long long)g_frames, m, p + 1);
        return gLocalPlayerId;
    }
    g_mus_want[p] = 0;
    if (g_mus_cur != static_cast<int>(p)) {
        if (p == 0 && g_mus_cur < 0) return p;   // (player 1 with none playing: the DS's own)
        if (tr && g_mus_cur >= 0) std::fprintf(stderr, "coop %llu: player %u's music ended, player %d's plays on\n", (unsigned long long)g_frames, p + 1, g_mus_cur + 1);
        return 0xff;
    }
    int best = -1;
    for (int k = 0; k < 4 && k < gNumPlayers; ++k) if (g_mus_want[k] && (best < 0 || g_mus_seq[k] > g_mus_seq[best])) best = k;
    if (best < 0) {
        g_mus_cur = -1;
        if (tr) std::fprintf(stderr, "coop %llu: player %u's music ended: the course's back\n", (unsigned long long)g_frames, p + 1);
        return gLocalPlayerId;
    }
    g_mus_cur = best;
    g_mus_inner = true;
    Sound::EndMusic(gLocalPlayerId);
    Sound::SetMusic(gLocalPlayerId, g_mus_want[best]);
    g_mus_inner = false;
    if (tr) std::fprintf(stderr, "coop %llu: player %u's music ended: player %d's 0x%x again\n", (unsigned long long)g_frames, p + 1, best + 1, g_mus_want[best]);
    return 0xff;
}
// (b) Shakes: dCamera_c::func_0200d8c8 (ground pounds, landings, bonks, boss steps -- dActor_c::Earthquake) shakes a
// camera within the strength's distance of the point -- on the DS the one camera, in co-op player 1's alone: player 2's
// ground pound shook player 1's picture (near player 1's camera) and never player 2's. Now every player's camera takes
// the same distance test (d_camera.cpp hostfix); player 1's runs as the DS's.
extern void *gCamera;
extern "C" void sm64ds_cam_swap_in(int pid, void *cam);
extern "C" void sm64ds_cam_swap_out(void *cam);
extern "C" void _ZN9dCamera_c13func_0200d8c8EPK7Vector3i(void *cam, const void *v, int strength);
static void coop_shake_trace(int k, const void *cam, const void *v, int strength) {
    static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr;
    if (!tr) return;
    const int32_t *cp = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(cam) + 0x8c), *vp = static_cast<const int32_t *>(v);   // (dCamera_c::pos)
    const double dx = (cp[0] - vp[0]) / 4096.0, dy = (cp[1] - vp[1]) / 4096.0, dz = (cp[2] - vp[2]) / 4096.0;
    const double d = std::sqrt(dx * dx + dy * dy + dz * dz);   // (func_0200d8c8's test: shaken when nearer than the reach)
    std::fprintf(stderr, "coop %llu: shake (reach %d) %.0f from player %d's camera: %s\n", (unsigned long long)g_frames, strength >> 12,
                 d, k + 1, d < strength / 4096.0 ? "shaken" : "too far");
}
extern "C" void sm64ds_coop_shake_others(void *cam, const void *v, int strength) {
    if (!sm64ds_coop_n() || g_cam_depth || cam != gCamera || !v) return;
    coop_shake_trace(0, cam, v, strength);   // (player 1's: the DS's own test, just after this)
    for (int k = 1; k < g_cam_n && k < gNumPlayers && k < 4; ++k) {
        if (!g_cam_have[k] || g_coop_out[k]) continue;
        sm64ds_cam_swap_in(k, cam);
        _ZN9dCamera_c13func_0200d8c8EPK7Vector3i(cam, v, strength);
        coop_shake_trace(k, cam, v, strength);
        sm64ds_cam_swap_out(cam);
    }
}
// ... and the hurt roll (dCamera_c::func_0200d89c, from St_Hurt_Init, St_HurtWater_Init, St_DeadHit_Init: they set
// sm64ds_roll_subject) on the hurt player's own camera, not player 1's
extern "C" { void *sm64ds_roll_subject; }
extern "C" int sm64ds_coop_roll(void *cam) {
    const uint8_t *s = static_cast<const uint8_t *>(sm64ds_roll_subject);
    sm64ds_roll_subject = nullptr;
    if (!sm64ds_coop_n() || g_cam_depth || !s || cam != gCamera) return 0;
    const int k = s[0x6d8];   // (daPly_c::mPlayerNo)
    static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr;
    if (tr) std::fprintf(stderr, "coop %llu: player %d hurt: their camera rolls\n", (unsigned long long)g_frames, k + 1);
    if (k <= 0 || k >= g_cam_n || k >= 4 || !g_cam_have[k]) return 0;   // (player 1's: the DS's)
    sm64ds_cam_swap_in(k, cam);
    *reinterpret_cast<int16_t *>(static_cast<uint8_t *>(cam) + 0x18c) = 384;   // (mRollShake, as func_0200d89c sets it)
    sm64ds_cam_swap_out(cam);
    return 1;
}
// (c) The sleep zoom (dCamera_c::mFlags 0x2000, Behavior easing the field of view in while it is set): set by a player
// falling asleep (func_ov002_020d2fdc), cleared as they wake (St_Wait_Main, func_ov002_020d2da0) -- on gCamera, player
// 1's: player 2 dozing off zoomed player 1's picture and woke a sleeping player 1's. Now on the sleeper's own camera
// (its saved state; d_a_ply_methods.cpp hostfixes take the camera through this)
extern "C" void *sm64ds_cam_base_of(int pid);
extern "C" void *sm64ds_coop_cam_base(const void *player, void *cam) {
    if (!sm64ds_coop_n() || !player || cam != gCamera) return cam;
    const int k = static_cast<const uint8_t *>(player)[0x6d8];
    if (k <= 0 || k >= 4) return cam;
    alignas(8) static uint8_t none[0x1a8];   // (a player with no camera of their own yet: nobody's)
    void *b = sm64ds_cam_base_of(k);
    return b ? b : none;
}
// (the trace: each camera's sleep zoom as it changes -- SM64DS_COOP_TRACE)
static void coop_zoom_trace() {
    static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr;
    static int last[4] = {-1, -1, -1, -1};
    if (!tr || !gCamera || g_cam_depth) return;
    for (int k = 0; k < g_cam_n && k < 4; ++k) {
        if (k && !g_cam_have[k]) continue;
        uint32_t f;
        std::memcpy(&f, k ? g_cam_save[k] + (0x154 - 0x50) : static_cast<const uint8_t *>(gCamera) + 0x154, sizeof f);   // (dCamera_c::mFlags)
        const int z = (f & 0x2000) != 0;
        if (last[k] >= 0 && z != last[k]) std::fprintf(stderr, "coop %llu: player %d's camera: sleep zoom %s\n", (unsigned long long)g_frames, k + 1, z ? "on" : "off");
        last[k] = z;
    }
}
