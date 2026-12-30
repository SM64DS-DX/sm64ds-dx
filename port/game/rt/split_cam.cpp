// A camera per player when split screen runs as one game: saved, and swapped in to run that player's camera; the
// stick's yaw for each; scopes; and VS's quit, hall, results and rematch hooks.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "runtime.h"
#include "vs_flow.h"
#include "split_cam.h"
#include "coop.h"   // (the co-op adventure's forwarders and views: rt/coop.cpp)
#include "camera.h"   // (the camera chain and the host's sticks, read-only: rt/camera.cpp)

// (declared as game_rt.cpp declares them: lines 49, 424, 426, 461 and 481 at HEAD)
extern "C" uint8_t gLocalPlayerId;
extern "C" uint8_t gActivePlayerSlot;
extern "C" int sm64ds_touchless;
struct dScene_c { static void StartSceneFade(uint32_t sceneID, uint32_t param, uint16_t fadeColor); };
static void dScene_c_StartSceneFade(uint32_t s, uint32_t p, uint16_t c) { dScene_c::StartSceneFade(s, p, c); }
// (statics that stay in game_rt.cpp: the body's own forward declarations of them redeclare these)
static void cam_ctx_reset() { rt::cam_ctx_reset(); }
static void cam_ctx_in(int pid) { rt::cam_ctx_in(pid); }
static void cam_ctx_out(int pid) { rt::cam_ctx_out(pid); }
static void cam_free_forget_k(int k) { rt::cam_free_forget_k(k); }
static bool coop_hall_on() { return rt::coop_hall_on(); }
using rt::g_frames;
using rt::g_vs_local;
using rt::g_quit_from_rematch;   // (vs_flow's, rt/vs_flow.cpp: sm64ds_vs_rematch_done and sm64ds_vs_quit_confirm set it -- the writable reference
static int g_rematch_answer = -1;
static uint32_t g_rematch_seq;
static uint64_t g_scores_up_at;   // (the last frame the results were drawn)
// ---- split screen as ONE game: a camera per player (phase 2) ------------------------------------
// The one gCamera holds each player's camera in turn: its own part (from the view matrix at 0x50 to
// its end, 0x1a8 -- not the process node before it) is saved per player and swapped in to run that
// player's camera (its Behavior once per step each, a setter a player's actions call) with
// gLocalPlayerId and gActivePlayerSlot set to that player; then player 1's is put back.
static int g_cam_n;                       // players with a camera of their own (game_vs_cams), 0/1 off
static uint8_t g_cam_save[4][0x1a8 - 0x50];
extern "C" int sm64ds_coop_watch(int pid);   // (co-op: a player out of the course watches a teammate: who, or -1)
static bool g_cam_have[4];
static int g_cam_cur;                     // whose camera gCamera holds now
static int g_cam_depth;                   // swapped in (a nested call runs as that player)
static uint8_t g_cam_prev_local, g_cam_prev_slot;
static int16_t g_cam_yaw[4];              // each player's camera's input yaw (their stick turns by it)
static bool g_cam_yaw_have[4];
extern void *gCamera;   // dCamera_c (d_camera.cpp)
extern uint8_t gGameMode;
// A scene holds the camera: dCamera_c::mFlags bit 3 (SetFlag_3 -- Lakitu waking Yoshi, a boss's entrance, a star or
// key appearing, the scripts' shots; UpdateState then leaves the camera to them). The Modern camera's rules -- the
// wall clearance and squeeze, keeping him in view, the stick's tilt, fading him close up -- are for the camera that
// follows him: in a scene the game's shots are drawn as they are (the wake-up's shots of
// Lakitu, of Yoshi stretching and turning to the camera, were aimed at the ground, pulled in and faded)
static bool cam_scene(const void *cam) {
    return cam && (*reinterpret_cast<const uint32_t *>(static_cast<const uint8_t *>(cam) + 0x154) & 8);
}
static void cam_ctx_reset();   // (each camera's right-stick state: below)
EXPORT("game_vs_cams") void game_vs_cams(uint32_t n) {
    // (a new camera -- a new stage or area, the co-op adventure's paintings and doors: the others' saved ones are
    // another place's, each starts again from player 1's)
    static void *last_cam;
    const bool fresh = gCamera != last_cam;
    last_cam = gCamera;
    // (co-op, someone left: the others keep theirs, the last player's moving with them -- sm64ds_cam_player_moved. All
    //  started again before, and a part whose player had no camera yet kept its last picture, of its old shape, a frame)
    const bool left = !fresh && gGameMode == 0 && n > 1 && static_cast<int>(n) < g_cam_n;
    if ((static_cast<int>(n) != g_cam_n || fresh) && !left) { for (bool &h : g_cam_have) h = false; for (bool &h : g_cam_yaw_have) h = false; g_cam_cur = 0; cam_ctx_reset(); }
    g_cam_n = n > 4 ? 4 : static_cast<int>(n);
}
// player `from` is player `to` from now on (co-op's leave: the last takes the place): their camera and what goes with it
static bool g_scope_on[4];
extern "C" void sm64ds_cam_player_moved(int from, int to) {
    if (from < 1 || from > 3 || to < 1 || to > 3 || g_cam_depth) return;
    if (to != from) {
        std::memcpy(g_cam_save[to], g_cam_save[from], sizeof g_cam_save[0]);
        g_cam_have[to] = g_cam_have[from];
        g_cam_yaw[to] = g_cam_yaw[from];
        g_cam_yaw_have[to] = g_cam_yaw_have[from];
        g_scope_on[to] = g_scope_on[from];
    }
    g_cam_have[from] = g_cam_yaw_have[from] = g_scope_on[from] = false;
    rt::cam_ctx_move(from, to);
}
extern "C" int sm64ds_cam_n(void) { return g_cam_depth ? 0 : g_cam_n; }
extern "C" int sm64ds_cam_swapped(void) { return g_cam_depth != 0; }   // (another player's camera in gCamera now)
// The first-person scope (a cannon: FUN_02029ab0 on, FUN_02029a68 off, the one wipe for the screen) per player: another
// player's camera step only marks theirs (1: handled), player 1's runs as the game's; each player's picture
// (game_vs_view) has the wipe as its player's while it is drawn (g_scope_on, above)
static void *g_scope_entry;
extern "C" int sm64ds_scope(int on, void *entry) {
    if (entry) g_scope_entry = entry;
    const int k = g_cam_depth ? g_cam_cur : 0;
    if (k >= 0 && k < 4) g_scope_on[k] = on != 0;
    return g_cam_depth != 0;
}
// The port's right-stick camera state is each camera's own (co-op: player 2's right stick only made the turn
// sound, and player 1 walking swung player 2's camera -- every camera's step read player 1's stick and held player 1's
// free yaw): swapped with the camera (cam_ctx_in / cam_ctx_out, after the camera code below)
static void cam_ctx_in(int pid);
static void cam_ctx_out(int pid);
// a setter or a step for player pid's camera, called while another's is in gCamera
// player pid's saved camera as a dCamera_c base (its bytes from 0x50 on: g_cam_save), for a write the player's own code
// makes on gCamera (co-op: the sleep zoom's flag -- coop.cpp sm64ds_coop_cam_base); null when there is none
extern "C" void *sm64ds_cam_base_of(int pid) {
    return g_cam_n > 1 && !g_cam_depth && pid > 0 && pid < g_cam_n && pid < 4 && g_cam_have[pid] ? g_cam_save[pid] - 0x50 : nullptr;
}
extern "C" int sm64ds_cam_other(int pid) { return g_cam_n > 1 && !g_cam_depth && pid >= 0 && pid < g_cam_n && pid != gLocalPlayerId; }
// A camera copied from another player's while a message or a scene holds that one (dCamera_c::mFlags bit 3, or 0x4000 the
// talk's close-up): the copy starts following its own player. What holds the camera lets go of gCamera, player 1's, alone
// -- split at the course's opening message, player 2's stood where it was copied for the rest of the course
extern "C" void _ZN9dCamera_c13func_0200d81cEi(void *cam, int pid);   // dCamera_c::func_0200d81c: following the player
extern "C" void _ZN9dCamera_c13func_0200cf40Ev(void *cam);            // dCamera_c::func_0200cf40: behind the player at once
extern "C" void *gPlayers[];
static void cam_let_go(int pid, void *cam) {   // (pid's camera swapped in)
    uint8_t *c = static_cast<uint8_t *>(cam);
    uint32_t f;
    std::memcpy(&f, c + 0x154, sizeof f);
    if (!(f & 0x4008)) return;
    const bool scene = f & 8;
    f &= ~8u;
    std::memcpy(c + 0x154, &f, sizeof f);
    _ZN9dCamera_c13func_0200d81cEi(cam, pid);
    // (a scene's shot of somewhere else: not one to glide home from)
    const int32_t *look = reinterpret_cast<const int32_t *>(c + 0x80);
    const int32_t *p = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[pid]) + 0x5c);
    const double far_ = std::hypot((look[0] - p[0]) / 4096.0, (look[2] - p[2]) / 4096.0);
    if (scene && far_ > 500) _ZN9dCamera_c13func_0200cf40Ev(cam);
    if (static const bool tr = std::getenv("SM64DS_COOP_TRACE") != nullptr; tr)
        std::fprintf(stderr, "coop %llu: player %d's camera let go of the %s it was copied in\n", (unsigned long long)g_frames, pid + 1, scene ? "scene" : "talk");
}
extern "C" void sm64ds_cam_swap_in(int pid, void *cam) {
    extern uint8_t gActivePlayerSlot;
    extern void *gPlayers[];
    uint8_t *c = static_cast<uint8_t *>(cam) + 0x50;
    std::memcpy(g_cam_save[g_cam_cur], c, sizeof g_cam_save[0]);
    g_cam_have[g_cam_cur] = true;
    const bool first = !g_cam_have[pid];
    if (!first) std::memcpy(c, g_cam_save[pid], sizeof g_cam_save[0]);
    else *reinterpret_cast<void **>(static_cast<uint8_t *>(cam) + 0x110) = gPlayers[pid];   // (a first time: player 1's, aimed at this player)
    g_cam_prev_local = gLocalPlayerId;
    g_cam_prev_slot = gActivePlayerSlot;
    gLocalPlayerId = static_cast<uint8_t>(pid);
    gActivePlayerSlot = static_cast<uint8_t>(pid);
    g_cam_depth = 1;
    g_cam_cur = pid;
    cam_ctx_in(pid);
    if (first && gPlayers[pid]) cam_let_go(pid, cam);
}
extern "C" void sm64ds_cam_swap_out(void *cam) {
    extern uint8_t gActivePlayerSlot;
    uint8_t *c = static_cast<uint8_t *>(cam) + 0x50;
    std::memcpy(g_cam_save[g_cam_cur], c, sizeof g_cam_save[0]);
    g_cam_have[g_cam_cur] = true;
    std::memcpy(c, g_cam_save[0], sizeof g_cam_save[0]);
    cam_ctx_out(g_cam_cur);
    g_cam_cur = 0;
    gLocalPlayerId = g_cam_prev_local;
    gActivePlayerSlot = g_cam_prev_slot;
    g_cam_depth = 0;
}
// (VS Battle) player k's camera's saved state put behind them and above: where it looks, where it is, and last frame's
static void cam_free_forget_k(int k);   // (the no-swing camera's held yaw: taken afresh -- below)
static void bt_cam_behind(int k, const uint8_t *p) {
    cam_free_forget_k(k);
    // (player 1's: the live camera's own, the same places -- in Battle on Hazy Maze Cave it glided all the way
    //  through the cave from the entrance to find them)
    if (k == 0 && gCamera && !g_cam_depth && g_cam_cur == 0) {
        const int32_t *pp = reinterpret_cast<const int32_t *>(p + 0x5c);
        const double a = *reinterpret_cast<const int16_t *>(p + 0x8e) * 3.14159265358979 / 32768.0;
        const int32_t look[3] = {pp[0], pp[1] + (60 << 12), pp[2]};
        const int32_t pos[3] = {pp[0] - static_cast<int32_t>(std::sin(a) * (700 << 12)), pp[1] + (320 << 12), pp[2] - static_cast<int32_t>(std::cos(a) * (700 << 12))};
        uint8_t *c = static_cast<uint8_t *>(gCamera);
        for (int off : {0x80, 0xc8}) std::memcpy(c + off, look, sizeof look);
        for (int off : {0x8c, 0xd4}) std::memcpy(c + off, pos, sizeof pos);
        if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
            std::fprintf(stderr, "battle %llu: player 1's camera brought behind them (at %d %d %d, facing %d)\n", (unsigned long long)g_frames,
                         pp[0] >> 12, pp[1] >> 12, pp[2] >> 12, *reinterpret_cast<const int16_t *>(p + 0x8e));
        return;
    }
    if (k > 0 && k < g_cam_n && g_cam_have[k] && !g_cam_depth) {
        const int32_t *pp = reinterpret_cast<const int32_t *>(p + 0x5c);
        const double a = *reinterpret_cast<const int16_t *>(p + 0x8e) * 3.14159265358979 / 32768.0;
        const int32_t look[3] = {pp[0], pp[1] + (60 << 12), pp[2]};
        const int32_t pos[3] = {pp[0] - static_cast<int32_t>(std::sin(a) * (700 << 12)), pp[1] + (320 << 12), pp[2] - static_cast<int32_t>(std::cos(a) * (700 << 12))};
        uint8_t *c = g_cam_save[k];
        for (int off : {0x80, 0xc8}) std::memcpy(c + (off - 0x50), look, sizeof look);
        for (int off : {0x8c, 0xd4}) std::memcpy(c + (off - 0x50), pos, sizeof pos);
        if (static const bool tr = std::getenv("SM64DS_BATTLE_TRACE") != nullptr; tr)
            std::fprintf(stderr, "battle %llu: player %d's camera brought behind them\n", (unsigned long long)g_frames, k + 1);
    }
}
// Player k's camera set up as player `from`'s (co-op, a part splitting off a shared picture): the same way round, the same
// height and distance, the same rules in force, about k instead -- the picture they leave and the one they get look alike
static void cam_from(int k, int from) {
    extern void *gPlayers[];
    extern uint8_t data_020a1154[];
    if (k < 1 || k >= g_cam_n || k > 3 || from == k || g_cam_depth || g_cam_cur != 0 || !gCamera || !gPlayers[k] || !gPlayers[from]) return;
    if (from > 0 && !g_cam_have[from]) return;
    uint8_t *c = g_cam_save[k];
    std::memcpy(c, from == 0 ? static_cast<const uint8_t *>(gCamera) + 0x50 : g_cam_save[from], sizeof g_cam_save[0]);
    const int32_t *a = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[from]) + 0x5c);
    const int32_t *b = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[k]) + 0x5c);
    for (int off : {0x80, 0x8c, 0x98, 0xb0, 0xbc, 0xc8, 0xd4}) {   // (dCamera_c: lookAt, pos, mTargetPos, the saved pair, last frame's pair)
        int32_t v[3];
        std::memcpy(v, c + (off - 0x50), sizeof v);
        for (int i = 0; i < 3; ++i) v[i] += b[i] - a[i];
        std::memcpy(c + (off - 0x50), v, sizeof v);
    }
    void *me = gPlayers[k];
    std::memcpy(c + (0x110 - 0x50), &me, sizeof me);   // (mTargetPlayer)
    g_cam_have[k] = true;
    if (from == 0) std::memcpy(&g_cam_yaw[k], data_020a1154 + 0x10, 2);
    else g_cam_yaw[k] = g_cam_yaw[from];
    g_cam_yaw_have[k] = true;
    rt::cam_ctx_from(k, from);
    sm64ds_cam_swap_in(k, gCamera);
    cam_let_go(k, gCamera);
    sm64ds_cam_swap_out(gCamera);
}
// Player k's camera cut to behind them where they are now, as the game's reset puts it (clear of ceilings), whoever's
// camera gCamera holds; last frame's pair with it, so no in-between picture is drawn half way there
extern "C" void sm64ds_cam_behind(void *cam);   // (d_camera.cpp hostfix)
static void cam_behind(int k) {
    if (k < 0 || k > 3 || g_cam_depth || g_cam_cur != 0 || !gCamera || !gPlayers[k] || (k > 0 && (k >= g_cam_n || !g_cam_have[k]))) return;
    if (k > 0) sm64ds_cam_swap_in(k, gCamera);
    uint8_t *c = static_cast<uint8_t *>(gCamera);
    sm64ds_cam_behind(gCamera);
    std::memcpy(c + 0xc8, c + 0x80, 12);
    std::memcpy(c + 0xd4, c + 0x8c, 12);
    if (k > 0) sm64ds_cam_swap_out(gCamera);
}
// the way player k's camera looks, level, as a facing (their own way when there is none)
static int16_t cam_facing(int k) {
    const uint8_t *c = k == 0 && gCamera && g_cam_cur == 0 ? static_cast<const uint8_t *>(gCamera) + 0x50
                       : k > 0 && k < g_cam_n && g_cam_have[k] ? g_cam_save[k] : nullptr;
    int32_t v[6] = {};
    if (c) std::memcpy(v, c + (0x80 - 0x50), sizeof v);   // (lookAt, pos)
    const double x = v[0] - v[3], z = v[2] - v[5];
    if (!c || std::hypot(x, z) < 4096) return gPlayers[k] ? *reinterpret_cast<const int16_t *>(static_cast<const uint8_t *>(gPlayers[k]) + 0x8e) : 0;
    return static_cast<int16_t>(std::lround(std::atan2(x, z) * 32768.0 / 3.14159265358979));
}
// ChangeArea and the input yaw from another player's camera: the area stays player 1's (VS courses are one
// area), the yaw is kept for that player's packet (sm64ds_link_step)
extern "C" int sm64ds_cam_skip_area(void) { return g_cam_depth != 0; }
extern "C" int sm64ds_cam_yaw(int v) {
    if (!g_cam_depth) return 0;
    g_cam_yaw[g_cam_cur] = static_cast<int16_t>(v);
    g_cam_yaw_have[g_cam_cur] = true;
    return 1;
}
extern "C" int sm64ds_cam_yaw_of(int pid, int16_t *out) {
    if (pid <= 0 || pid >= g_cam_n || !g_cam_yaw_have[pid]) return 0;
    *out = g_cam_yaw[pid];
    return 1;
}
// (test runs: SM64DS_VIEW_CAM=k draws the picture from player k's camera)
extern "C" int sm64ds_view_cam(void) {
    static const int k = std::getenv("SM64DS_VIEW_CAM") ? std::atoi(std::getenv("SM64DS_VIEW_CAM")) : 0;
    return k > 0 && k < g_cam_n && g_cam_have[k] && !g_cam_depth ? k : 0;
}
// Split screen VS, Quit VS from the host app's pause: leave the session and fade to the title, as the game's own
// VS exit screen does for its second button
extern "C" void func_02030a78(void);
EXPORT("game_vs_quit") void game_vs_quit(void) {
    extern uint8_t data_02092778;
    func_02030a78();
    dScene_c_StartSceneFade(1, 0, 0);
    data_02092778 = 1;
}
extern "C" int sm64ds_vs_hall_results(void) { return sm64ds_touchless && g_vs_local; }
extern "C" int sm64ds_vs_hall_scores(void) { g_scores_up_at = g_frames; return sm64ds_vs_hall_results(); }
// The results' poses on one screen: the winner keeps the DS's victory pose and the
// bottom place one of its sad ones; the places between stand in their lobby stance -- and so does everyone in a
// complete draw, nobody scoring included (the DS made them all sad, or all winners)
extern "C" int sm64ds_vs_neutral_pose(int player) {
    extern uint8_t data_0209fc5c[], data_0209b2f0[];
    extern int8_t gNumStageStars[];
    extern short gNumCoins[];
    if (!sm64ds_vs_hall_results() || player < 0 || player > 3) return 0;
    bool any = false, bottom = true, level = true;   // (level: a complete draw -- everyone neutral)
    for (int q = 0; q < 4; ++q) {
        if (!data_0209fc5c[q]) continue;
        any |= gNumStageStars[q] != 0 || gNumCoins[q] != 0;
        level &= gNumStageStars[q] == gNumStageStars[player] && gNumCoins[q] == gNumCoins[player];
        if (q != player && (gNumStageStars[q] < gNumStageStars[player] ||
                            (gNumStageStars[q] == gNumStageStars[player] && gNumCoins[q] < gNumCoins[player])))
            bottom = false;   // (someone below)
    }
    if (!any || level) return 1;
    return !data_0209b2f0[player] && !bottom;
}
// a player's stars | coins << 8 | wins << 18 (as the results show them: wins the matches won this session, the
// rematch board's count), ~0 not playing
EXPORT("game_vs_score") uint32_t game_vs_score(uint32_t player) {
    extern uint8_t data_0209fc5c[];
    extern int8_t gNumStageStars[];
    extern short gNumCoins[];
    extern char data_0209ee90[];
    if (player > 3 || !data_0209fc5c[player]) return 0xFFFFFFFFu;
    extern uint8_t data_0209b2ec[];
    const int base = *reinterpret_cast<int *>(data_0209ee90 + 0x1d4);
    const int coins = (base + gNumCoins[player]) % 1000, wins = (base + data_0209b2ec[player]) % 100;
    return static_cast<uint32_t>(static_cast<uint8_t>(gNumStageStars[player])) | static_cast<uint32_t>(coins) << 8 |
           static_cast<uint32_t>(wins) << 18;
}
extern "C" void sm64ds_vs_rematch_done(int quit) {
    if (static const bool tr = std::getenv("SM64DS_VS_TRACE") != nullptr; tr)
        std::fprintf(stderr, "vs %llu: rematch answer %d\n", (unsigned long long)g_frames, quit);
    g_rematch_answer = quit;
    ++g_rematch_seq;
    if (quit) g_quit_from_rematch = true;
}
// ... and the lobby's red "this is you" arrow is only drawn with a player on another Mac: on one screen it
// could only point at player 1
static bool coop_hall_on();
extern "C" int sm64ds_vs_you_marker(void) { return !g_vs_local && !coop_hall_on(); }
extern "C" int sm64ds_vs_one_mac(void) { return g_vs_local ? 1 : 0; }   // (VS on this Mac alone: the DSes' own bottom screens unseen)
// UpdateQuitConfirm: on one Mac, after QUIT VS, no question -- straight to the title, as the game's own quit step goes
// (UpdateQuit: leave the session, fade to scene 1); Yes there waited on games already gone
extern "C" void func_02030a78(void);
extern "C" void sm64ds_vs_quit_confirm(unsigned char *) {
    if (static const bool tr = std::getenv("SM64DS_VS_TRACE") != nullptr; tr)
        std::fprintf(stderr, "vs %llu: quit confirm (local %d, from rematch %d)\n", (unsigned long long)g_frames, (int)g_vs_local, (int)g_quit_from_rematch);
    if (!g_vs_local || !g_quit_from_rematch) return;
    g_quit_from_rematch = false;
    extern uint8_t data_02092778;
    func_02030a78();
    dScene_c_StartSceneFade(1, 0, 0);
    data_02092778 = 1;
}

// split_cam.h's views and forwarders
namespace rt {
const int &g_cam_n = ::g_cam_n;
const int &g_cam_depth = ::g_cam_depth;
const int &g_cam_cur = ::g_cam_cur;
const bool (&g_cam_have)[4] = ::g_cam_have;
const uint8_t (&g_cam_save)[4][0x1a8 - 0x50] = ::g_cam_save;
const bool (&g_scope_on)[4] = ::g_scope_on;
void *const &g_scope_entry = ::g_scope_entry;
const int &g_rematch_answer = ::g_rematch_answer;
const uint32_t &g_rematch_seq = ::g_rematch_seq;
const uint64_t &g_scores_up_at = ::g_scores_up_at;
bool cam_scene(const void *cam) { return ::cam_scene(cam); }
void bt_cam_behind(int k, const uint8_t *p) { ::bt_cam_behind(k, p); }
void cam_from(int k, int from) { ::cam_from(k, from); }
void cam_behind(int k) { ::cam_behind(k); }
int16_t cam_facing(int k) { return ::cam_facing(k); }
}
