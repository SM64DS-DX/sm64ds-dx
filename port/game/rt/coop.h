// What the other files use of coop.cpp: read-only views of its state, and its functions.
#pragma once
#include <cstdint>

struct PortInput;   // one player's sticks and inverts as port_input reads them
namespace rt {
void camyaw_trace();                          // test runs: each camera's yaw
bool coop_hall_on();                          // the co-op hall is up
int coop_picture_of(int k);                     // whose camera shows player k
bool port_input(int i, PortInput &in);          // player i's sticks and inverts this frame
bool cam_player_looking();                      // player one in first-person look
bool cam_player_in_cannon();                    // player one in a cannon or shot from one
bool look_rules_on();                           // the Modern camera's look rules (test runs: SM64DS_CAM_LOOK=0)
bool coop_up(int k, bool respawning_too);       // co-op player k in play
extern const int8_t (&g_group)[4];              // whose camera each player is in
extern const uint32_t (&g_pies)[4][4];          // each picture's players' pies (present)
extern const int (&g_wipe_type)[2], (&g_wipe_interp)[2];   // the circle wipe each built table shows (present)
const uint32_t *wipe_lines();                   // the wipe's window lines, or none (present)
uint32_t coop_msg_place();                      // where the message drawn on its own goes (present)
bool coop_msg_shares(int k);                    // no message, or k shares its owner's picture (present)
bool coop_msg_shown(int k);                     // the message shows in k's part's own picture (present)
bool coop_msg_overlay();                        // a team message drawn once over the split window (present)
bool coop_msg_in_box(int x, int y);             // a sprite on the message box (present)
void coop_yoshi_life_pal(uint32_t addr, int colour);   // a lives row's Yoshi head's palette in a colour (present)
void coop_snap_later(int k);                    // player k's camera put behind them next step (core)
void coop_meter_restore();                      // player 1's meter back after another's picture (core)
bool coop_own_hud();                            // this picture's player draws its own 2D (core)
bool coop_tele_fade(int pid, uint32_t *bldcnt, uint32_t *bldy);   // player pid's warp fade for their picture (present)
void coop_lives_swap_in();                      // this picture's player's lives in (core)
void coop_lives_swap_out();                     // ... and player 1's back (core)
}
