// The session: who is playing on this machine and how -- split screen's players and their controllers, the co-op team
// (its parts of the window, its moving split line, its menus' owner, its colours), and the VS match's state the game
// reports (the course select, the pause, the rematch question, the results).
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include "platform/platform.h"

// split screen: the controller (split_pad order) playing each game -- game 0 the host, green; the VS board's colour
// page sets it (vs_choice_game_pad)
extern int g_pad_of_game[4];
extern std::atomic<float> g_split_pans[4][3];   // each player's screen, for their sounds: across the stereo (0 .. 1) and its row
                                                // (-1, 0, 1) -- set by the renderer (split.mm), read on the game's thread
// Co-op adventure (game_rt.cpp's game_coop): 2-4 players in the main game on this machine
extern int g_coop_n;               // the team (0/1 off)
extern bool g_coop_adv;            // the game is in the adventure (not VS)
extern bool g_coop_start;          // another co-op player's Start: the game's pause, as player 1's
extern uint32_t g_coop_out_mask;   // the players out of the course, their parts labelled
extern bool g_coop_shared;         // one picture for the team now
extern int g_part_player[4];       // the player whose camera each part of the window shows (a group's leader)
extern int g_coop_lead[4];         // ... and each player's group's leader
extern bool g_coop_msg;            // a message up: the moving split line eases upright
extern int g_coop_menu_by;         // whose controller drives player 1's input slot (a menu's player), else 0
extern int g_coop_pause_by;
extern double g_coop_start_at[4];  // each co-op controller's last Start
extern uint32_t g_coop_bub_mask;   // the game's: bits 0-3 in a bubble, 4-7 just joined, 8-11 their L / R pick a Yoshi colour
void coop_col_step(int k, int dir);   // player k's Yoshi: the next (1) or previous (-1) colour no teammate has
// Co-op's moving split line: with two parts, both pictures fill the window and a line between them turns to face the
// other group (fx: where it crosses the window's middle row, 0..1 across -- a co-op message moves it)
struct SplitLine { bool on = false; float ang = 0; bool p0_left = true;
                   float fy = 0.5f;      // (fy: above and below, the line's height -- the top half's share)
                   int msg_part = -1; };  // (above and below: the part whose player a co-op message is for, else -1)
extern float g_coop_fuse[4];       // each part's fuse into player 1's (0 apart .. 1 merging)
extern SplitLine g_line;
extern uint8_t g_part_scope;       // split screen: bit k, part k's player looks through a cannon's scope (HiresPresent::scope,
                                   // the renderer's each frame): that part one 16:9 picture in its place, the line upright
extern bool g_coop_asking;         // the adventure's start board is up (a file just started)
extern bool g_coop_hall;           // ... over the VS hall, the game running under it
extern int g_hud_win_w, g_hud_win_h;   // the split picture's size (split_width) its HUD was last laid out for
extern uint8_t g_coop_cols[4];     // the co-op team's Yoshi colours
extern bool g_coop_col_yoshi[4];
void coop_cols_from_board();
void coop_cols_fill();
extern uint8_t g_coop_start_wait;  // bit k: player k+1 joined on this press of Start -- not the pause's too, till it is let go
extern double g_coop_sel_at[4];    // when each extra player's Select went down
void coop_leave(int k);            // a co-op player leaves: the last moves into their place, the split closes up
extern plat::Pad g_coop_pad[4];    // each co-op player's controller (player 1's 0: the keyboard; held weakly -- weak_pad)
extern bool g_coop_pad_set;
extern bool g_vs_solo;             // VS Practice chosen on the board: alone on this machine
int local_players();               // players on this machine: VS as one game, or the co-op team in the adventure
bool touchless();                  // Touchless mode: one screen, the map in a corner, no touch-only controls
bool coop_rows_host();             // co-op in quarters: the host draws each part's lives rows (as above and below)
bool line_wanted();                // the moving split line is on (two co-op parts, Co-op screen: Shared when close)
void split_pans(int n, int W = 1600, int H = 900);   // each player's sounds to the side of the stereo their screen is on
extern bool g_settings_live;       // a live run (settings saved as they change; a test run keeps them)
// VS: the game's state, read each step (core/game/step)
extern uint32_t g_vs_course_state; // the course select on the hall: the course chosen, 0-8, +0x100 while choosing, +0x200 the last, +0x400 the touch screen has a page to the right; ~0 none
extern uint32_t g_vs_colours;      // the colour page's colours (game_vs_colours), 0 the DS's
extern uint64_t g_vs_split_end_at; // (QUIT VS: when the split players' games close)
extern bool g_vs_pause;            // split screen VS: Start, any player's, pauses every game
extern int g_vs_pause_sel, g_vs_pause_by;   // (0 Continue, 1 How to Play, 2 Quit VS)
extern bool g_vs_howto;            // VS Battle's How to Play up
extern bool g_vs_quit_now;         // (Quit VS picked: the lead's game leaves for the title)
extern bool g_vs_rematch_up, g_vs_rematch_quit;   // the game asks PLAY AGAIN / QUIT VS; QUIT VS picked
extern bool g_vs_scores_up;        // the results are up
extern uint32_t g_vs_scores[4];    // ... stars | coins << 8, ~0 not playing
extern uint32_t g_vs_bt_result[4]; // ... a Battle's: each player's lives and power as it ended
extern uint32_t g_vs_hud_scores[4];   // VS as one game: each player's, every step (their HUD)
extern uint32_t g_vs_time;         // ... the seconds left | 0x10000 time up
extern uint32_t g_coop_hall_st;    // game_coop_hall_state, each step
bool g_coop_hall_coming();         // (the hall asked for, its scene still loading)
bool coop_parts_step();            // the co-op groups -> the window's parts (read before the game's frame and after it)
extern std::function<void()> g_coop_parts_changed;   // (the renderer's: player 1's view shape for the new parts, g_view_tall)
