// What the other files use of split_view.cpp: read-only views of the settings game_cam writes, and the fall wipes.
#pragma once
#include <cstdint>

namespace rt {
extern const int &g_swim_invert, &g_cannon_invert;   // the Invert swimming / Invert cannon aim settings (controls')
extern const int &g_native;                     // native sub-steps to a DS step, 1 off (native's)
extern const int &sm64ds_clip_margin, &sm64ds_clip_wide, &sm64ds_draw_far;   // the shadow margin, 16:9, the Draw distance
extern const int &sm64ds_map_fit;               // the corner map's zoom, 0 the level's own
extern const bool &g_cam_indoors, &g_cam_modern;   // a roof over the area; Controls -> Camera: Modern
extern const int &g_void_l, &g_void_r;          // player 1's picture's left / right half uncovered, 0-3
void void_of(int slot, int *l, int *r);         // camera slot's own picture's (0 player 1's, 1-3 the others' while swapped in)
extern const int32_t &g_cam_max;                // the right stick's turn at full tilt
extern const int32_t &g_cam_x_host;             // player 1's right stick as the host gave it
extern const int32_t &g_cam_y_host;             // ... its tilt
int vs_fall_wipe_level(int p);                  // player p's fall circle now (0 open .. 0x1000 shut), -1 none
}
