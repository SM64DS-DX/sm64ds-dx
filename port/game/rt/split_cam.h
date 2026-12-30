// What the other files use of split_cam.cpp: read-only views of each player's saved camera and of VS's rematch and
// results state.
#pragma once
#include <cstdint>

namespace rt {
extern const int &g_cam_n, &g_cam_depth;        // players with a camera of their own; a player's camera swapped in
extern const int &g_cam_cur;                    // whose camera gCamera holds now
extern const bool (&g_cam_have)[4];             // each player's camera saved
extern const uint8_t (&g_cam_save)[4][0x1a8 - 0x50];   // each player's saved camera
extern const bool (&g_scope_on)[4];             // each player looking through a scope (sm64ds_scope)
extern void *const &g_scope_entry;              // the scope's entry (sm64ds_scope)
extern const int &g_rematch_answer;             // the rematch question's answer, -1 none (sm64ds_vs_rematch_done)
extern const uint32_t &g_rematch_seq;           // its answers counted
extern const uint64_t &g_scores_up_at;          // the last frame the results were drawn (sm64ds_vs_hall_scores)
bool cam_scene(const void *cam);                // a scene holds the camera (dCamera_c::mFlags bit 3)
void bt_cam_behind(int k, const uint8_t *p);    // player k's camera put behind them
void cam_from(int k, int from);
void cam_behind(int k);        // (player k's camera cut to behind them where they are)
int16_t cam_facing(int k);     // (the way player k's camera looks, level)                 // player k's camera as another's, moved to stand to them as it does to its own
}

// (its hooks the game calls, extern "C" as defined there; core swaps cameras with them too)
extern "C" void sm64ds_cam_swap_in(int pid, void *cam);
extern "C" void sm64ds_cam_swap_out(void *cam);
