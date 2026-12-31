// Stepping the game (core/game/step.h).
#include "core/game/step.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include "core/app/options.h"
#include "core/app/pacing.h"   // preset_probe_start
#include "core/app/session.h"
#include "core/audio/audio.h"
#include "core/ds.h"
#include "core/game/guest.h"
#include "core/input/mapper.h"
#include "core/input/replay.h"
#include "core/layout/layout.h"
#include "core/pack/addons.h"
#include "core/pack/pack.h"
#include "core/settings/settings.h"
#include "core/ui/menu.h"
#include "core/ui/vs_board.h"
#include "core/session/netlink.h"
#include "platform/platform.h"
#include "game_guest.h"
using namespace sound;
using namespace pack;

w2c_wasi__snapshot__preview1 *wasi_shim_create(w2c_game *instance);

// the renderer: the view is indoors (a roof over the area, or Big Boo's mansion) -- the camera keeps inside (game_cam bit 26)
bool g_view_indoors = false;
// the renderer: how much of the frame's left and right halves nothing covers (0-3) -- the view past a
// room's edge, which the camera turns from (game_cam bits 6-7 left, 30-31 right; sm64ds_cam_clear)
uint32_t g_view_void_l[4] = {}, g_view_void_r[4] = {};


// (the game instance, g_game, and ok(): core/game/guest)

bool game_start() {
    // the pack's music (the Battle theme), for the game to read: set before its environment is taken
    if (!std::getenv("SM64DS_PACK_MUSIC")) setenv("SM64DS_PACK_MUSIC", (addon_textures_dir() + "/music").c_str(), 0);
    if (!ok(game_instantiate(&g_game, wasi_shim_create(&g_game)), "instantiate")) return false;
    if (!ok(game_call_initialize(&g_game), "_initialize")) return false;
    if (!ok(game_call_audio_quality(&g_game, (uint32_t)g_set.audio_quality), "game_audio_quality")) return false;
    return ok(game_call_audio_native(&g_game, g_set.native_effects ? 1 : 0), "game_audio_native");
}

// a board holding the game (How many players, the mode page, How to Play): its music plays on -- one frame of the
// sound driver's, taken as a step's (the music stopped under the board)
void board_audio_frame() { if (!g_trapped && game_call_audio_idle(&g_game) == 0) audio_frame(); }

// Frame rate: the DS steps' sub-steps (2 for 60, 4 for 120; 1 at 30 and interpolated), and DS-exact
// (the rules whole once a DS step, the in-between refreshes drawn part-way: framerate 4 and 5)
// Split screen at 60, per computer (this will be running on other macs): split screen's pacing
// (core/app/split_pace.h) tries native 60 when a place's part count is first split, keeps what it found through
// co-op's merges, and watches the cost after: the DS's 30 when 60 does not fit, native 60 again when it does.
// -1 trying (or not decided, or not split), 0 at 30, 1 at 60 (session::split_probe)
int g_split_native = -1;
uint64_t g_views_built;   // (the other players' pictures built, for the try)
float g_split_scale_k = 1.0f;   // ... and the pictures' size it found (1 as made; less: drawn smaller and scaled up)
int native_n_set() {
    // a joined VS game steps as its host does: every game in a match must take the same sub-steps
    if (netlink_role() == NET_CHILD && netlink_child_native() > 0) return netlink_child_native();
    // split screen as one game: native 60 when 60 or 120 is chosen -- 120 halved, DS-exact as plain native (the
    // in-between refreshes swapped the players' pictures between the parts once: gx_presented_keep/restore and the
    // reclip after each view keep them apart) -- if this Mac keeps up: each match tries it (g_split_native; on the
    // M3 Pro it was made on, two and three players held ~60, four only ~29); SM64DS_SPLIT_DS_RATE: 30 for all
    const int want = g_set.framerate == 2 || g_set.framerate == 4 ? 2 : g_set.framerate == 3 || g_set.framerate == 5 ? 4 : 1;
    if (const int n = local_players(); n > 1) {
        static const bool ds_rate = std::getenv("SM64DS_SPLIT_DS_RATE") != nullptr;
        if (ds_rate) return 1;
        // (SM64DS_SPLIT_NATIVE_MAX: native 60 for up to that many players, whatever the try finds -- testing)
        if (const char *mx = std::getenv("SM64DS_SPLIT_NATIVE_MAX")) return n <= std::atoi(mx) ? std::min(want, 2) : 1;
        return g_split_native == 0 ? 1 : std::min(want, 2);
    }
    return want;
}
bool native_exact_set() { return (g_set.framerate == 4 || g_set.framerate == 5) && local_players() <= 1; }
// The right stick as last handed to the game (game_cam) -- its turn and tilt, and the turn's speed at full
// tilt -- for DS-exact's camera lead (leadCamera), which turns the picture by it every refresh
int g_lead_cam_x, g_lead_cam_y, g_lead_cam_max = 0x2c0;
// First-person look (hold L two seconds; game_rt.cpp's cam_look): set by the controller, or SM64DS_LOOK="F+D[;F+D]"
// (scripted runs: held from frame F for D). While it is held he stands still -- no movement, no turn of
// the game's camera -- and the right stick turns the look instead.
bool g_look_held;
bool g_look_active;   // (the renderer: his own model not drawn)
bool look_scripted(uint64_t frame) {
    static std::vector<std::pair<uint64_t, uint64_t>> spans = [] {
        std::vector<std::pair<uint64_t, uint64_t>> v;
        for (const char *q = std::getenv("SM64DS_LOOK"); q && *q;) {
            unsigned long long f = 0, d = 0;
            if (std::sscanf(q, "%llu+%llu", &f, &d) == 2) v.push_back({f, f + d});
            q = std::strchr(q, ';'); if (q) ++q;
        }
        return v;
    }();
    for (const auto &[a, b] : spans) if (frame >= a && frame < b) return true;
    return false;
}
uint64_t g_step_frame;   // (the frames game_step has run: SM64DS_LOOK's clock)
// The co-op HUD's sides (game_coop_hud_left): the moving split line's left part, or the fixed parts on the window's
// left half -- their leaders' counters column at the window's left edge. Each step before the frame, and again the
// moment the parts change (coop_parts_step): sent before the frame only, the split's first picture had the old sides,
// player 1's castle lives row in the left half's right corner, on the team's star counter
bool coop_hud_left_step() {
    // (two parts above and below: neither on the left -- each HUD as a whole picture's; no message box fitted to a side:
    //  bit 4 off; bit 5 the host draws each part's lives rows: split.mm drawRowsLives)
    const bool rows = g_opt.split == 2 && split2_rows();
    uint32_t hl = line_wanted() && !rows && !std::getenv("SM64DS_NO_HUD_LEFT")
                      ? 1u << (g_line.p0_left ? g_part_player[0] : g_part_player[1]) : 0u;
    if (!line_wanted() && g_coop_n > 1 && g_opt.split >= 2 && g_hud_win_w > 0 && !std::getenv("SM64DS_NO_HUD_LEFT")) {
        // (fixed parts: those on the window's left half have their HUD at the window's left edge -- at their
        //  right edge it sat in the window's middle, under the team's counters)
        int r[4][4];
        split_rects(g_opt.split, g_hud_win_w, g_hud_win_h, r);
        for (int p = 0; p < g_opt.split && p < 4; ++p)
            if (r[p][2] > 0 && r[p][0] + r[p][2] * 0.5f < g_hud_win_w * 0.5f - 1) hl |= 1u << (g_part_player[p] & 3);
    }
    if (line_wanted() && g_line.on && !rows) hl |= 0x10;   // (bit 4: the moving line -- a message's box is fitted to its half)
    if (rows && g_coop_n > 1) hl |= 0x20;   // (bit 5: above and below -- the host draws each part's lives rows)
    if (coop_rows_host()) hl |= 0x40;       // (bit 6: fixed quarters -- the same, the lives rows only)
    if (!ok(game_call_coop_hud_left(&g_game, hl), "game_coop_hud_left")) return false;
    if (static const bool tr = std::getenv("SM64DS_HUD_SHIFT_TRACE") != nullptr; tr && g_coop_n > 1 && (g_step_frame % 50) == 0)
        std::fprintf(stderr, "hudleft: hl %u split %d coop_screen %d left %d\n", hl, g_opt.split, g_set.coop_screen, (int)g_line.p0_left);
    return true;
}

std::function<void()> g_before_step;
bool game_step(uint32_t keys, int tx, int ty, bool touch, int sx, int sy, int cx, int cy) {
    if (g_trapped) return false;
    if (netlink_role() == NET_HOST) netlink_set_native_n(native_n_set());   // (what its children will step)
    netlink_tick();
    {
        const bool look = g_look_held || look_scripted(++g_step_frame);
        plat::test_pads_tick(g_step_frame);   // (test runs' scripted controllers go by the game's steps)
        g_look_active = look;
        if (!ok(game_call_look(&g_game, look ? 1u : 0u, cx, cy), "game_look")) return false;
        if (look) { sx = sy = cx = cy = 0; keys &= ~(BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT); }
    }
    if (!ok(game_call_native_exact(&g_game, native_exact_set()), "game_native_exact")) return false;
    if (!ok(game_call_smooth_joints(&g_game, g_set.smooth_joints ? 1u : 0u), "game_smooth_joints")) return false;
    if (!ok(game_call_flight(&g_game, g_set.cannon_fx ? 1u : 0u), "game_flight")) return false;
    if (!ok(game_call_ds_play(&g_game, g_set.ds_original ? 1u : 0u), "game_ds_play")) return false;
    if (!ok(game_call_move_mode(&g_game, (uint32_t)std::clamp(g_set.movement, 0, 2)), "game_move_mode")) return false;
    if (!ok(game_call_view(&g_game, g_view_tall | g_view_part), "game_view")) return false;
    if (!ok(game_call_vs_hold(&g_game, vs_choice_page() == 1 && !vs_choice_adventure() ? 1u : 0u), "game_vs_hold")) return false;
    if (!ok(game_call_vs_course(&g_game, &g_vs_course_state), "game_vs_course")) return false;
    {   // (bit 0 the VS star rules; 1 Battle -- the mode page's -- with bits 4-7 its lives)
        const uint32_t battle = vs_choice_mode() == 1 ? 2u | (uint32_t)(g_set.battle_lives ? 5 : 3) << 4 | (uint32_t)(vs_choice_players() & 7) << 8 |
                                                        (uint32_t)(std::clamp(g_set.battle_time, 0, 4) & 7) << 11 |
                                                        (g_set.battle_song == 2 ? 1u << 14 : g_set.battle_song == 0 ? 1u << 15 : 0u) : 0u;   // (lives: the menu's Battle lives; 8-10 the players; 11-13 Battle time; 14 the new Battle theme, 15 the medley)
        uint32_t rules = (g_set.vs_stars && !std::getenv("SM64DS_VS_CLASSIC") ? 1u : 0u) | battle;
        // over the LAN every linked game plays by the host's rules (its mode page, its menu's Battle lives, time, music,
        // star spots -- one match): the host sends them in BOOT, its player count left to the games (gNumPlayers)
        if (netlink_role() == NET_HOST && !netlink_local_players()) netlink_set_vs_rules(rules &= ~(7u << 8));
        else if (netlink_role() == NET_CHILD && netlink_child_vs_rules() >= 0) rules = (uint32_t)netlink_child_vs_rules();
        if (!ok(game_call_vs_rules(&g_game, rules), "game_vs_rules")) return false;
    }
    {
        uint32_t st = 0;
        {   // (bit 9: two or more controllers -- a file starts in the hall; 12-14: the hall's figures, the board's count)
            const bool pads2 = pads_connected_n() >= 2 || std::getenv("SM64DS_COOP_ASK");
            uint32_t arg = (uint32_t)g_coop_n | (g_coop_shared ? 0x100u : 0u) | (pads2 ? 0x200u : 0u) | (uint32_t)(vs_choice_hall_count() & 7) << 12;
            if (vs_choice_adventure() && vs_choice_page() == 1) {   // (16-23 each one's character, 24-27 locked in, 28 the page: the hall's figures)
                arg |= 1u << 28;
                for (int k = 0; k < 4; ++k)
                    arg |= (uint32_t)(k < vs_choice_players() ? vs_choice_hall_char(k) & 3 : 3) << (16 + 2 * k) | (vs_choice_hall_locked(k) ? 1u << (24 + k) : 0u);
            }
            if (!ok(game_call_coop(&g_game, arg, &st), "game_coop")) return false;
        }
        g_coop_hall = (st & 8) != 0;
        if (!ok(game_call_coop_hall_state(&g_game, &g_coop_hall_st), "game_coop_hall_state")) return false;
        vs_choice_set_hall(g_coop_hall);
        if (g_coop_hall) g_opt.split = 0;   // (the hall: one picture, whoever is chosen -- parts from the stage on)
        g_coop_adv = st & 1;
        g_coop_out_mask = g_coop_n > 1 ? (st >> 16) & 0xF : 0;
        g_coop_bub_mask = g_coop_n > 1 ? (st >> 20) & 0xFF : 0;
        if (g_coop_bub_mask & 0xF) {   // (in a bubble with no other character to take: L / R change their Yoshi's colour)
            uint32_t asked = 0;
            if (!ok(game_call_coop_bubble_colour(&g_game, &asked), "game_coop_bubble_colour")) return false;
            for (int k = 0; k < 4; ++k) if ((asked >> k | asked >> (k + 4)) & 1) coop_col_step(k, asked >> k & 1 ? 1 : -1);
            g_coop_bub_mask |= asked & 0xF00;
        }
        g_coop_msg = g_coop_n > 1 && (st >> 31);   // (a co-op message up: the moving line stands upright meanwhile)
        {   // co-op menus : the pause is run by whoever pressed Start, the star select by
            // the player who took the team into the painting, the course-clear prompt by the star's -- their controller
            // drives player 1's slot meanwhile
            static bool was_paused;
            const bool paused = (st & 0x10) != 0, starsel = (st & 0x20) != 0;
            if (g_coop_n > 1 && paused && !was_paused) {
                int by = 0;
                for (int k = 1; k < g_coop_n && k < 4; ++k) if (g_coop_start_at[k] > g_coop_start_at[by]) by = k;
                g_coop_pause_by = by;
            }
            if (!paused) g_coop_pause_by = 0;
            was_paused = paused;
            // (bit 5: a menu that is one player's -- the star select, the course-clear prompt -- before the pause's rule)
            int by = g_coop_n > 1 ? (starsel ? (int)((st >> 6) & 3) : paused ? g_coop_pause_by : 0) : 0;
            if (static uint32_t was = 0; g_coop_n > 1 && ((st >> 4) & 0xF) != was && std::getenv("SM64DS_COOP_TRACE")) {
                was = (st >> 4) & 0xF;
                std::fprintf(stderr, "coop menus: paused %d one player's %d by player %d -> controller of player %d\n", (int)paused, (int)starsel, (int)((st >> 6) & 3) + 1, by + 1);
            }
            if (by >= g_coop_n || (!weak_pad(g_coop_pad[by]) && !g_replay.team)) by = 0;
            g_coop_menu_by = by;
        }
        if (!coop_hud_left_step()) return false;
        // a file just started (the file select): how are you playing? -- with two or more controllers, the board
        // (the adventure's: Solo / Two / Three / Four, then the characters); with one, solo as ever
        if ((st & 4) && !g_coop_asking) {
            const int pads = pads_connected_n();
            if ((pads >= 2 || std::getenv("SM64DS_COOP_ASK")) && !vs_choice_open() && g_coop_n <= 1) {
                g_coop_asking = true;
                vs_choice_set_pads(std::getenv("SM64DS_COOP_ASK") ? 4 : pads);
                vs_choice_show_adventure((int)(st >> 28) & 7);
            } else if (!vs_choice_open()) {
                if (!ok(game_call_coop_answer(&g_game, g_coop_n > 1 ? (uint32_t)g_coop_n | 0x80000000u : 1u), "game_coop_answer")) return false;
            }
        }
        if (!coop_parts_step()) return false;
    }
    if (!ok(game_call_vs_cams(&g_game, (uint32_t)local_players()), "game_vs_cams")) return false;
    if (g_vs_quit_now) { g_vs_quit_now = false; if (!ok(game_call_vs_quit(&g_game), "game_vs_quit")) return false; }
    {   // the game's Sound option from the Audio menu (0 Stereo, 1 Surround, 2 Headphones; the game's 2, 0, 1) -- set when
        // the setting changes; the game's own (the title's wrench page, on two screens) changing it, the setting follows
        static const int to_game[3] = {2, 0, 1};
        static int sent = -1;
        int32_t want = -1;
        const int sm = std::clamp(g_set.sound_mode, 0, 2);
        if (sm != sent) { want = to_game[sm]; sent = sm; }
        uint32_t cur = 0;
        if (!ok(game_call_sound_mode(&g_game, want, &cur), "game_sound_mode")) return false;
        if (want < 0 && cur <= 2 && (int)cur != to_game[sm]) {
            const int from_game[3] = {1, 2, 0};
            g_set.sound_mode = sent = from_game[cur];
            if (g_settings_live) settings_save("sound_mode");
        }
    }
    {   // the players' colours; on the colour page each player's cursor, so their Yoshi on the hall wears it as they cycle
        uint32_t cols = g_vs_colours;
        if (vs_choice_adventure() && vs_choice_page() == 1) coop_cols_from_board();   // (the co-op start's Yoshis: each player's colour, live)
        if (g_coop_n > 1 || (vs_choice_adventure() && vs_choice_page() == 1)) {   // (the co-op team: their Yoshis' colours, the start's picks)
            cols = 0x80000000u;
            for (int p = 0; p < 4; ++p) cols |= (uint32_t)(g_coop_cols[p] & 7) << (8 * p);
        } else if (vs_choice_page() == 1 && !vs_choice_adventure()) {
            const int n = vs_choice_players();
            bool used[8] = {};
            int col[4];
            for (int p = 0; p < n && p < 4; ++p) { col[p] = std::clamp(vs_choice_tag_on(p), 0, 7); used[col[p]] = true; }
            for (int p = n, c = 0; p < 4; ++p) { while (c < 7 && used[c]) ++c; col[p] = c; used[c] = true; }
            cols = 0x80000000u;
            for (int p = 0; p < 4; ++p) cols |= (uint32_t)col[p] << (8 * p);
        }
        if (!ok(game_call_vs_colours(&g_game, cols), "game_vs_colours")) return false;
    }
    {   // after a match, CONTINUE or QUIT VS: player 1 decides for everyone on this Mac
        static uint32_t seen_seq = 0;
        uint32_t st = 0;
        const bool local = g_opt.split > 0 || netlink_local_players() > 0 || g_vs_solo;   // (Practice: alone on this Mac -- no "this is you" arrow)
        if (!ok(game_call_vs_rematch(&g_game, 0xFF | (local ? 0x100 : 0), &st), "game_vs_rematch")) return false;
        g_vs_rematch_up = (st >> 31) != 0;
        g_vs_rematch_quit = (st >> 29 & 1) != 0;
        g_vs_scores_up = (st >> 28 & 1) != 0;
        if (netlink_local_players() > 1) {   // VS as one game: each player's HUD, the host's (drawSplitHud)
            if (!ok(game_call_vs_time(&g_game, &g_vs_time), "game_vs_time")) return false;
            for (uint32_t p = 0; p < 4; ++p)
                if (!ok(game_call_vs_score(&g_game, p, &g_vs_hud_scores[p]), "game_vs_score")) return false;
        }
        if (g_vs_scores_up)
            for (uint32_t p = 0; p < 4; ++p)
                if (!ok(game_call_vs_score(&g_game, p, &g_vs_scores[p]), "game_vs_score") ||
                    !ok(game_call_battle_result(&g_game, p, &g_vs_bt_result[p]), "game_battle_result")) return false;
        if (g_opt.split > 0 && ((st >> 8) & 0xFFFFF) != seen_seq) {
            seen_seq = (st >> 8) & 0xFFFFF;
            const int answer = (int)(int8_t)(st & 0xFF);
            std::fprintf(stderr, "sm64ds: VS: player 1 chose %s for everyone\n", answer ? "QUIT VS" : "CONTINUE");
            if (answer == 1) g_vs_split_end_at = 1;   // (split screen ends once the game is at the title)
        }
        if (g_vs_split_end_at && (st >> 30 & 1)) {   // QUIT VS, at the title: split screen over -- the next VS asks afresh
            g_vs_split_end_at = 0;
            g_opt.split = 0;
            g_vs_colours = 0;
            netlink_leave();
            std::fprintf(stderr, "sm64ds: VS: split screen ended\n");
        }
    }
    if (!ok(game_call_stick(&g_game, sx, sy), "game_stick")) return false;
    const int cam = g_set.cam_invert ? -cx : cx;
    const int camv = std::clamp(g_set.cam_invert ? -cy : cy, -8191, 8191);
    const bool arrows = !touchless() && (g_set.cam_arrows == 2 || (g_set.cam_arrows == 0 && !g_pad_connected));   // the stick turns it instead
    g_lead_cam_x = cam; g_lead_cam_y = camv; g_lead_cam_max = kCamRates[std::clamp(g_set.cam_speed, 0, 2)];
    {   // (the other parts' voids, each its own camera's: game_cam's bits below are player 1's picture's)
        uint32_t vv = (g_set.map_still ? 1 : 0) | (g_set.mg_gap ? 2 : 0);   // (bit 0: the map holds still; 1: the minigames' screen gap)
        for (int k = 1; k < 4; ++k) vv |= ((g_view_void_l[k] & 3) | (g_view_void_r[k] & 3) << 2) << (4 * k);
        if (!ok(game_call_view_voids(&g_game, vv), "game_view_voids")) return false;
    }
    if (!ok(game_call_cam(&g_game, cam, kCamRates[std::clamp(g_set.cam_speed, 0, 2)],
                          (arrows ? 1u : 0u) | (g_set.widescreen && !g_view_tall ? 2u : 0u) |
                              ((g_set.counters == 2 || (g_set.counters == 0 && (g_set.layout == 5 || touchless()))) ? 4u : 0u) |
                              ((g_set.layout == 5 || touchless()) ? 8u : 0u) |   // the corner map: the whole map
                              (touchless() ? 16u : 0u) |                          // touchless: the simpler pause
                              (g_view_void_l[0] << 6) | (g_view_void_r[0] << 30) |      // the view past the room's edge (sm64ds_cam_clear)
                              // ray-traced shadows: actors a little past the view's edges drawn too, to cast into it
                              (g_set.shadows >= 1 && !std::getenv("SM64DS_NO_CLIP_MARGIN") ? 32u : 0u) |
                              ((uint32_t)(camv + 8192) << 8) |
                              ((uint32_t)std::clamp(g_set.draw_distance, 0, 3) << 22) |
                              (g_set.swim_invert ? 1u << 24 : 0u) | (g_set.cannon_invert ? 1u << 25 : 0u) |
                              (g_view_indoors ? 1u << 26 : 0u) | (g_set.cam_style ? 1u << 27 : 0u) | ((uint32_t)(native_n_set() - 1) << 28)), "game_cam"))
        return false;
    {   // SM64DS_MENU_KEYS="F:keys[;F:keys]" (test runs): the in-game menu's keys pressed from game step F, one a step --
        // o open/close, T/t next/previous tab, D/U down/up a row, R/L change the row's value, N its Next, c close: a
        // setting changed mid-play through the menu itself (the 2-player split's layout)
        static const char *keys_env = std::getenv("SM64DS_MENU_KEYS");
        if (keys_env && *keys_env) {
            static std::vector<std::pair<uint64_t, std::string>> plan;
            static bool parsed = false;
            if (!parsed) {
                parsed = true;
                std::string all = keys_env;
                for (size_t a = 0; a < all.size();) {
                    size_t b = all.find(';', a);
                    if (b == std::string::npos) b = all.size();
                    const std::string one = all.substr(a, b - a);
                    if (const size_t c = one.find(':'); c != std::string::npos) plan.push_back({std::strtoull(one.c_str(), nullptr, 10), one.substr(c + 1)});
                    a = b + 1;
                }
            }
            for (const auto &[f, ks] : plan)
                if (g_step_frame >= f && g_step_frame < f + ks.size()) {
                    const char k = ks[g_step_frame - f];
                    std::fprintf(stderr, "sm64ds: menu key '%c' at step %llu\n", k, (unsigned long long)g_step_frame);
                    switch (k) {
                    case 'o': menu_toggle(); break;
                    case 'T': menu_action(MenuAction::TabNext); break;
                    case 't': menu_action(MenuAction::TabPrev); break;
                    case 'D': menu_action(MenuAction::Down); break;
                    case 'U': menu_action(MenuAction::Up); break;
                    case 'R': menu_action(MenuAction::Right); break;
                    case 'L': menu_action(MenuAction::Left); break;
                    case 'N': menu_action(MenuAction::Next); break;
                    case 'c': menu_action(MenuAction::Close); break;
                    default: break;
                    }
                }
        }
    }
    if (g_set.go_level > 0 && !menu_open()) {   // Debug -> Go to level, once the menu is closed
        if (!ok(game_call_warp(&g_game, go_level_sublevel[g_set.go_level]), "game_warp")) return false;
        g_set.go_level = 0;
    }
    if (g_set.minigames > 0 && !menu_open()) {   // Debug -> Minigames, once the menu is closed
        if (!ok(game_call_minigames(&g_game), "game_minigames")) return false;
        g_set.minigames = 0;
    }
    if (g_set.pick_preset > 0 && !menu_open()) {   // Debug -> Pick preset, once the menu is closed
        preset_probe_start();
        g_set.pick_preset = 0;
    }
    if (g_opt.level >= 0) {   // --level: the same, for a test run
        if (!ok(game_call_warp(&g_game, g_opt.level), "game_warp")) return false;
        g_opt.level = -1;
    }
    if (g_before_step) g_before_step();
    if (g_trapped) return false;
    if (!ok(game_call_input(&g_game, keys, tx, ty, touch ? 1 : 0), "game_input")) return false;
    uint32_t f = 0;
    const bool ran = ok(game_call_frame(&g_game, &f), "game_frame") && f != 0;
    if (ran && !coop_parts_step()) return false;
    if (ran) rumble_poll();
    if (ran) {   // (the VS end's question as of this step: read only before it, the board came
        uint32_t st = 0;                                //  up a step late -- two frames of the bare hall between the results and it)
        const bool local = g_opt.split > 0 || netlink_local_players() > 0 || g_vs_solo;
        if (!ok(game_call_vs_rematch(&g_game, 0xFF | (local ? 0x100 : 0), &st), "game_vs_rematch")) return false;
        g_vs_rematch_up = (st >> 31) != 0;
        g_vs_rematch_quit = (st >> 29 & 1) != 0;
        g_vs_scores_up = (st >> 28 & 1) != 0;
    }
    if (ran) {
        static const char *render_to = std::getenv("SM64DS_AUDIO_RENDER");   // debugging: the real output graph, offline
        if (render_to && !g_out) { g_audio_offline = true; audio_start(g_set.spatial == 0 ? -1 : g_set.spatial == 1 ? 1 : 0); }
        audio_frame();
        if (g_audio_offline && g_out) {
            static double acc;
            acc += 48000.0 / 59.8261;
            const uint32_t k = (uint32_t)acc;
            acc -= k;
            g_out->render_offline(k, g_render);
        }
    }
    if (ran && std::getenv("SM64DS_OAM_DUMP")) oam_dump(f);
    if (ran && std::getenv("SM64DS_AFFINE_SURVEY")) affine_survey(f);
    return ran;
}

// Native 120: a refresh between two of the DS's (the game updates once more; no hardware time passes)
int native_refreshes() { return native_n_set() == 4 ? 2 : 1; }   // host refreshes to a DS refresh
bool game_substep() {
    uint32_t f = 0;
    const bool r = ok(game_call_subframe(&g_game, &f), "game_subframe");
    if (r) rumble_poll();
    return r;
}

const Present *game_present() {
    uint32_t p = 0;
    if (g_trapped || !ok(game_call_present(&g_game, &p), "game_present")) return nullptr;
    return reinterpret_cast<const Present *>(game_memory(&g_game) + p);
}

const uint32_t *guest_pixels(uint32_t addr) { return reinterpret_cast<const uint32_t *>(game_memory(&g_game) + addr); }

// Collection and impact effects (Graphics -> Sparkles and dust): the game's events (game_fx) kept here, by the game
// frame they happened on, until the renderer has drawn them out (captureHandoff takes the live ones)
std::vector<FxBurst> g_fx_bursts;
void rumble_poll() {
    static const bool live_test = std::getenv("SM64DS_RUMBLE_LIVE") != nullptr;   // (test runs: play them anyway -- with a controller in hand)
    for (int guard = 0; guard < 32; ++guard) {
        uint32_t e = 0;
        if (game_call_rumble(&g_game, &e) != 0 || !(e >> 31)) break;   // (a call's 0: it ran)
        if (!g_set.rumble || (!g_settings_live && !live_test)) continue;
        const int k = (int)(e >> 8 & 3), kind = (int)(e & 0xFF);
        const float s = (float)(e >> 16 & 0xFF) / 255.f * (g_set.rumble == 1 ? 0.45f : g_set.rumble == 2 ? 0.75f : 1.f);
        plat::Pad c = 0;
        if (g_coop_n > 1) c = weak_pad(g_coop_pad[k]) ? g_coop_pad[k] : k == 0 ? active_pad() : 0;
        else if (netlink_local_players() > 1) c = split_pad(g_pad_of_game[k]);
        else if (e >> 24 & 1) c = g_opt.split > 0 ? split_pad(g_pad_of_game[0]) : active_pad();
        if (c) plat::pad_rumble(c, kind, s);
    }
    for (int guard = 0; guard < 32; ++guard) {   // (the effects: after the rumble)
        uint32_t at = 0;
        if (game_call_fx(&g_game, &at) != 0 || !at) break;
        int32_t e[6];
        std::memcpy(e, game_memory(&g_game) + at, sizeof e);
        // (7: the ground pound's shockwave -- its own setting; 8-11 a cannon flight's blast, landing dust and shockwave,
        //  wall spark -- Graphics -> Cannon flight)
        if (e[0] == 7 ? !g_set.pound_wave : e[0] >= 8 && e[0] <= 11 ? !g_set.cannon_fx : !g_set.impact_fx) continue;
        if (g_fx_bursts.size() >= 64) g_fx_bursts.erase(g_fx_bursts.begin());
        g_fx_bursts.push_back({(float)e[1], (float)e[2], (float)e[3], (uint32_t)e[4], (int)e[0], e[5]});
    }
}
