// The session (core/app/session.h).
#include "core/app/session.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include "core/app/options.h"
#include "core/audio/audio.h"
#include "core/game/guest.h"
#include "core/game/step.h"
#include "core/input/mapper.h"
#include "core/input/replay.h"
#include "core/layout/layout.h"
#include "core/settings/settings.h"
#include "core/ui/vs_board.h"
#include "core/session/netlink.h"

// split screen: the controller (split_pad order) playing each game -- game 0 the host, green; the
// VS board's colour page sets it (vs_choice_game_pad)
int g_pad_of_game[4] = {0, 1, 2, 3};
// split screen VS: where each player's screen sits, for their sounds: across the stereo (0 left .. 1 right), and
// its row (-1 bottom, 0 the whole height, 1 top)
std::atomic<float> g_split_pans[4][3];
// Co-op adventure (game_rt.cpp's game_coop): 2-4 players in the main game on this Mac, split screen as VS's one game
// (SM64DS_COOP=n for now). The split screen's players: VS's one game, or the co-op team
// co-op adventure: the team on this Mac (0/1 off): SM64DS_COOP, or a controller's Start in the adventure (drop-in,
// coopJoinPads); g_coop_adv: the game is in the adventure (not VS) -- the team plays only there
int g_coop_n;
bool g_coop_adv;
bool g_coop_start;   // another co-op player's Start: the game's pause, as player 1's
uint32_t g_coop_out_mask;   // the players out of the course (the game's: game_coop), their parts labelled
bool g_coop_shared;         // one picture for the team now (close together, Display -> Co-op screen)
int g_part_player[4] = {0, 1, 2, 3};   // co-op: the player whose camera each part of the window shows (a group's leader)
int g_coop_lead[4] = {0, 1, 2, 3};     // ... and each player's group's leader
bool g_coop_msg;              // co-op: a message up (game_coop bit 31) -- the moving split line eases upright so its box fits its half
int g_coop_menu_by;          // co-op: whose controller drives player 1's input slot -- a menu's player (the pause: who pressed Start; the star select: who took the team into the painting), else 0
int g_coop_pause_by;
double g_coop_start_at[4];   // (each co-op controller's last Start: the pause is the latest one's)
uint32_t g_coop_bub_mask;   // the game's: bits 0-3 in a bubble, 4-7 just joined (choosing) -- the hints on their parts
// Co-op's moving split line (the LEGO games'): with two parts, both pictures fill the window and a
// line between them turns to face the other group -- its normal (n, the window's pixels, y down) points from part 0's
// side to part 1's, kept within 30 degrees of across so each side keeps its top and bottom corners (its HUD, its map)
float g_coop_fuse[4];   // the game's: each part's fuse into player 1's (0 apart .. 1 merging) -- the line fades, the slide shrinks
SplitLine g_line;
uint8_t g_part_scope;
bool g_coop_asking;         // the adventure's start board is up (a file just started)
bool g_coop_hall;           // ... over the VS hall, the game running under it (game_coop bit 3)
int g_hud_win_w, g_hud_win_h;   // the split picture's size its HUD was last laid out for
uint8_t g_coop_cols[4] = {0, 1, 2, 3};   // the co-op team's Yoshi colours (the start's picks; a player joining later: a free one)
bool g_coop_col_yoshi[4];   // (whose colour is a Yoshi's they chose: kept first)
void coop_cols_from_board() {
    for (int p = 0; p < 4; ++p) {
        g_coop_col_yoshi[p] = p < vs_choice_players() && vs_choice_hall_char(p) == 3;
        g_coop_cols[p] = (uint8_t)(g_coop_col_yoshi[p] ? vs_choice_yoshi_colour(p) : p);
    }
    coop_cols_fill();
}
void coop_cols_fill() {   // (anyone unset or clashing: the first colour nobody wears -- the Yoshis' own picks kept)
    bool used[8] = {};
    for (int pass = 0; pass < 2; ++pass)
        for (int p = 0; p < 4; ++p) {
            if (g_coop_col_yoshi[p] != (pass == 0)) continue;
            if (g_coop_cols[p] < 8 && !used[g_coop_cols[p]]) { used[g_coop_cols[p]] = true; continue; }
            g_coop_cols[p] = 0xFF;
        }
    for (int p = 0, c = 0; p < 4; ++p) if (g_coop_cols[p] == 0xFF) { while (c < 7 && used[c]) ++c; g_coop_cols[p] = (uint8_t)c; used[c] = true; }
}
void coop_col_step(int k, int dir) {
    if (k < 0 || k >= g_coop_n || k > 3) return;
    for (int i = 1; i < 8; ++i) {
        const int c = (g_coop_cols[k] + dir * i + 64) & 7;
        bool taken = false;
        for (int p = 0; p < g_coop_n && p < 4; ++p) taken |= p != k && g_coop_cols[p] == c;
        if (taken) continue;
        g_coop_cols[k] = (uint8_t)c;
        g_coop_col_yoshi[k] = true;
        coop_cols_fill();   // (an empty seat that held it: another)
        std::fprintf(stderr, "sm64ds: co-op: player %d's Yoshi is now colour %d\n", k + 1, c);
        return;
    }
}
uint8_t g_coop_start_wait;  // bit k: player k+1 joined on this press of Start -- not the pause's too, till it is let go
double g_coop_sel_at[4];    // when each extra player's Select went down (0 up): a short press switches, held 2 s leaves
plat::Pad g_coop_pad[4];   // each co-op player's controller (player 1's 0: the keyboard; held weakly -- weak_pad)
bool g_coop_pad_set;
bool g_vs_solo;   // VS Practice chosen on the board: alone on this Mac (vsApply)
int local_players() { const int n = netlink_local_players(); return n > 1 ? n : g_coop_n > 1 && g_coop_adv ? g_coop_n : n; }

// Touchless mode (Auto: with a controller): one screen, the map in a corner, no touch-only controls
// (split screen: every view is one screen and the pad's, whatever the setting)
bool touchless() { return g_opt.split > 0 || netlink_local_players() > 0 || g_set.touchless == 1 || (g_set.touchless == 0 && g_pad_connected); }

bool line_wanted() {
    static const bool fixed = std::getenv("SM64DS_COOP_SPLIT") || std::getenv("SM64DS_COOP_FIXED_SPLIT");
    // (in play: the game's gates and lineStep's; not while a player aims from a cannon -- the halves upright, the aimer's
    // scope whole in theirs)
    return g_coop_n > 1 && g_opt.split == 2 && g_set.coop_screen == 0 && !fixed && !g_part_scope;
}

// co-op in three or four parts (quarters): each part's lives rows the host's, full size at its outer corner, as above and
// below's (split.mm drawRowsLives; the game hides its own, quarter-size: game_coop_hud_left bit 6)
bool coop_rows_host() { return g_coop_n > 1 && g_opt.split >= 3; }

// each player's sounds to the side of the stereo their screen is on, the row a little height
// (what the pans were last worked out for: two parts above and below or side by side is a setting, which can be read
//  after them -- at start the co-op parts' pans come before the saved settings and the command line's -- so the sounds
//  follow it: split_sound_map)
static std::atomic<int> g_pans_n{0}, g_pans_w{1600}, g_pans_h{900}, g_pans_rows{-1};
void split_pans(int n, int W, int H) {   // (the window's size: the layout follows its shape)
    g_pans_n = n; g_pans_w = W; g_pans_h = H; g_pans_rows = split2_rows() ? 1 : 0;
    int r[4][4];
    split_rects(n, W, H, r);
    for (int i = 0; i < n && i < 4; ++i) {
        const float cx = (r[i][0] + r[i][2] * 0.5f) / W, w = r[i][2] / (float)W, cy = (r[i][1] + r[i][3] * 0.5f) / H;
        g_split_pans[i][0] = cx - w * 0.45f; g_split_pans[i][1] = cx + w * 0.45f;
        g_split_pans[i][2] = r[i][3] > H * 0.9f ? 0.0f : cy < 0.4f ? 1.0f : cy > 0.6f ? -1.0f : 0.0f;   // (a row: high, low, or the whole height)
    }
}

std::function<void()> g_coop_parts_changed;   // (the renderer's: see coop_parts_step)
void coop_leave(int k) {
    if (k < 1 || k >= g_coop_n) return;
    g_rec.act("leave", {k});
    std::fprintf(stderr, "sm64ds: co-op: player %d left\n", k + 1);
    game_call_coop_leave(&g_game, (uint32_t)k);
    g_coop_pad[k] = g_coop_pad[g_coop_n - 1];
    g_coop_pad[g_coop_n - 1] = 0;
    g_coop_sel_at[k] = g_coop_sel_at[g_coop_n - 1] > 0 ? -1 : 0;   // (the one moved in: a Select held waits for its release)
    g_coop_sel_at[g_coop_n - 1] = 0;
    // (their Yoshi's colour comes with them -- the lives head, the eggs, a switch back to Yoshi; the one who left leaves
    //  theirs for whoever joins next)
    std::swap(g_coop_cols[k], g_coop_cols[g_coop_n - 1]);
    std::swap(g_coop_col_yoshi[k], g_coop_col_yoshi[g_coop_n - 1]);
    --g_coop_n;
    if (g_coop_n < 2) { g_coop_n = 0; g_opt.split = 0; g_coop_pad_set = false; }
    else { g_opt.split = g_coop_shared ? 0 : g_coop_n; split_pans(g_coop_n); }
    // (the parts' new shape now: the first picture after a leave had the second half still a quarter's width)
    if (g_coop_parts_changed) { g_coop_parts_changed(); game_call_view(&g_game, g_view_tall | g_view_part); }
}

// the VS course select on the hall (game_vs_course): the course chosen, 0-3, +0x100 while choosing; ~0 none
uint32_t g_vs_course_state = 0xFFFFFFFFu;
// the VS colours the colour page chose (game_vs_colours), 0 the DS's; a split-screen player's comes from the lead
uint32_t g_vs_colours = 0;
bool g_settings_live;   // a live run (settings saved as they change; a test run keeps them)
uint64_t g_vs_split_end_at = 0;   // (QUIT VS: when the split players' games close)
// split screen VS: Start, any player's, pauses every game -- Continue / Quit VS over the whole window
bool g_vs_pause = false;
int g_vs_pause_sel = 0, g_vs_pause_by = 0;   // (0 Continue, 1 How to Play, 2 Quit VS)
bool g_vs_howto = false;   // VS Battle's How to Play up: the game held, like the pause, till A
bool g_vs_quit_now = false;   // (Quit VS picked: the lead's game leaves for the title)
bool g_vs_rematch_up = false;      // the game asks PLAY AGAIN / QUIT VS (game_vs_rematch)
bool g_vs_rematch_quit = false;    // ... QUIT VS picked
bool g_vs_scores_up = false;       // the results are up (each player's stars and coins over their Yoshi)
uint32_t g_vs_scores[4];           // ... stars | coins << 8, ~0 not playing
uint32_t g_vs_bt_result[4];        // ... a Battle's: each player's lives and power as it ended (game_battle_result)
uint32_t g_vs_hud_scores[4] = {~0u, ~0u, ~0u, ~0u};   // VS as one game: each player's, every step (their HUD)
uint32_t g_vs_time = ~0u;          // ... the seconds left | 0x10000 time up
// a part of the window a group of players close together (the game's groups; Display -> Co-op screen: Always split,
// everyone their own): one group, one picture; part p shows its group's leader's camera. Read before the game's frame
// and again after it: the groups the frame ended with are the ones its picture shows (a merge mid-frame drew one
// frame still split, the HUD at the left)
uint32_t g_coop_hall_st;   // game_coop_hall_state, each step
bool g_coop_hall_coming() { return (g_coop_hall_st & 1) && !(g_coop_hall_st & 2); }   // (asked for, its scene still loading)
// (the parts changed: the renderer works out player 1's view shape for them now -- it had waited for the next picture's
//  build, so the game's next frames were drawn for the old shape: a test run, which builds only its shots, drew 150 frames
//  of tall halves with the 16:9 margins, the lives rows drawn out past the halves' edges)
bool coop_parts_step() {
        if (g_coop_n > 1 && !g_coop_hall) {
            uint32_t gr = 0;
            const bool split_all = g_set.coop_screen == 1 || std::getenv("SM64DS_COOP_SPLIT");
            if (!ok(game_call_coop_groups(&g_game, split_all ? 1u : 0u, &gr), "game_coop_groups")) return false;
            int parts = 0, lead_of[4];
            for (int k = 0; k < g_coop_n && k < 4; ++k) {
                lead_of[k] = (int)(gr >> (2 * k) & 3);
                if (lead_of[k] >= g_coop_n || lead_of[k] > k) lead_of[k] = k;   // (a player just joined: their own)
                if (lead_of[k] == k) g_part_player[parts++] = k;
            }
            for (int k = 0; k < g_coop_n && k < 4; ++k) g_coop_lead[k] = lead_of[k];
            for (int k = 0; k < 4; ++k) g_coop_fuse[k] = k && (int)(gr >> 8 & 3) == k ? (float)(gr >> 10 & 0xFFFF) / 65535.0f : 0.0f;
            const bool shared = parts <= 1;
            const int want = shared ? 0 : parts;
            if (want != g_opt.split || shared != g_coop_shared) {
                g_coop_shared = shared;
                g_opt.split = want;
                std::fprintf(stderr, "sm64ds: co-op: %d part%s (players %d%d%d%d by part) at step %llu\n", std::max(1, parts), parts == 1 ? "" : "s",
                             lead_of[0] + 1, g_coop_n > 1 ? lead_of[1] + 1 : 0, g_coop_n > 2 ? lead_of[2] + 1 : 0, g_coop_n > 3 ? lead_of[3] + 1 : 0,
                             (unsigned long long)g_step_frame);
                // (and to the game now, with the HUD's sides: this step's pictures are built after the frame, for the
                //  new parts -- with what was sent before it, the split's first picture had the 16:9 margins in tall
                //  halves and player 1's counters column at its old side)
                if (g_coop_parts_changed) g_coop_parts_changed();
                if (!ok(game_call_view(&g_game, g_view_tall | g_view_part), "game_view") || !coop_hud_left_step()) return false;
            }
        } else {
            g_coop_shared = false;
            for (int k = 0; k < 4; ++k) { g_part_player[k] = k; g_coop_lead[k] = k; }
        }
    return true;
}

// split screen: the part a placed sound comes from, and its place (core/audio/audio.h)
// (taken on the game's thread with each frame's sound, read on the sound thread: split_sound_part reads only the copy)
void split_sound_map(SplitSoundMap &m) {
    if (const int n = g_pans_n; n == 2 && g_pans_rows != (split2_rows() ? 1 : 0)) split_pans(n, g_pans_w, g_pans_h);
    m.split = g_opt.split;
    m.players = local_players();
    m.coop_n = g_coop_n;
    for (int k = 0; k < 4; ++k) {
        m.coop_lead[k] = g_coop_lead[k];
        m.part_player[k] = g_part_player[k];
        for (int i = 0; i < 3; ++i) m.pans[k][i] = g_split_pans[k][i].load(std::memory_order_relaxed);
    }
}
int split_sound_part(const SplitSoundMap &m, uint32_t kind, float pan[3]) {
    int part = m.split > 0 && m.players > 1 ? (kind == 1 ? 0 : (kind & 0xFF) == 3 ? (int)(kind >> 8) : -1) : -1;
    if (part >= 0 && m.coop_n > 1) {   // (co-op: a player's sound from their group's part)
        const int lead = m.coop_lead[part & 3];
        part = 0;
        for (int q = 0; q < m.split && q < 4; ++q) if (m.part_player[q] == lead) part = q;
    }
    if (part < 0 || part >= 4) return -1;
    for (int i = 0; i < 3; ++i) pan[i] = m.pans[part][i];
    return part;
}
