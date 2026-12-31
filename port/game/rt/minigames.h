// What the other files use of minigames.cpp: what present hands the host, and the two calls the frame makes.
// (mg_trace, the per-frame record, is in present.cpp.)
#pragma once
#include <cstdint>

extern uint32_t g_mg_present;   // how to show a minigame (HiresPresent::mg)
extern uint32_t g_mg_press;     // the press mark (HiresPresent::mg_press)
extern uint32_t g_mg_line;      // Mario's Slides' rung to come (HiresPresent::mg_line)
extern uint32_t g_mg_box;       // the cursor's button size (HiresPresent::mg_box)
namespace rt {
extern const uint64_t &g_mg_press_at;                // the frame the press mark was drawn (read-only view)
extern const uint32_t (&g_obj_group)[2][128][2];     // the sprites' groups (read-only view)
int mg_kind(uint16_t scene);                         // how a scene is shown on one screen (HiresPresent::mg's low bits)
void obj_group_take(int eng, int n, uint32_t *g);    // a sprite's group, taken off the list being built (mg_gap.cpp)
void mg_debug_step();                                // Debug -> Minigames, each frame (core's game_frame)
void mg_pad(uint32_t &keys, int32_t &tx, int32_t &ty, uint32_t &down);   // the D-pad's cursor (core's game_input)
}
