// The runtime's interface for the area files (port/game/rt/*.cpp). game_rt.cpp keeps the fibers, the interrupts and
// the frame; the areas see only this of it. A variable is written only in the file that owns it; the others get a
// read-only view, or a writable reference where there is a second writer (docs/ARCHITECTURE.md, checked by
// tests/rt_writers.py).
#pragma once
#include <cstdint>
namespace ntr { struct Framebuffer; }

// a function the host calls by name (a wasm export)
#define EXPORT(name) extern "C" __attribute__((export_name(name)))

namespace rt {
// Read-only views of the runtime's own state, defined in game_rt.cpp next to it: nothing outside game_rt.cpp writes it
extern const uint64_t &g_frames;   // the DS frame count: game_frame advances it (one a DS frame); never reset
extern const uint64_t &g_live_frames;   // the frames run live (game_frame), not those slept waiting for a VS link round: the HUD's 'drawn lately'
bool sm64ds_any_course_star();   // whether any course 0..14 has a star (core's: the save's star bytes; the pause's course arrows)
extern const bool &g_ds_play;      // Display -> Play as on the DS: game_ds_play sets it, each step
extern const bool &g_view_pass;    // VS as one game: another player's picture being drawn (game_vs_view)
extern const bool &g_sub_refresh;  // this refresh is one of the host's extra ones (native 120: game_subframe, game_vs_view)
extern const int &g_view_who;      // VS as one game: whose part is being drawn, 0 outside a view pass (game_vs_view)
extern const bool &g_test_warped;  // a test run warped into a level (SM64DS_WARP): it counts as past the title
void render_3d_layer(ntr::Framebuffer &fb);   // the 3D layer drawn into fb (core)
}

// game_rt.cpp's own: core and aim, what stays there after the split
namespace rt {
volatile uint16_t &reg16(uint32_t a);          // an I/O register (core)
bool ds_aim();                                // the DS's aims asked for by test runs (aim)
bool ds_play_aim();                           // Play as on the DS, out of Battle (aim)
void dScene_c_StartSceneFade(uint32_t s, uint32_t p, uint16_t c);   // a scene fade (core's wrapper of dScene_c::StartSceneFade)
}
