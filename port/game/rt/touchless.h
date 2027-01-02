// What the other files use of touchless.cpp: the title's step, the menus' frames and flags, the game-over prompt's
// state, and the touch-only pages' frame, which sm64ds_vs_menu also sets.
#pragma once
#include <cstdint>

void touchless_title(uint32_t &keys, bool touch);   // Touchless mode in the title menu program (core's game_input)
namespace rt {
extern const uint64_t &g_menu_input_frame;      // the frame a menu or prompt last took pad input
extern const uint64_t &g_tl_clear_frame;        // the frame the three-button prompt (course clear, quit) last showed
extern const int &g_tl_clear_castle;            // ... over the castle's pause
extern const int &g_tl_clear_quit;              // ... Quit's, not the course clear's
extern const uint64_t &g_tl_char_frame;         // the star select's character row last shown
extern const uint32_t &g_tl_char_lr;            // ... L's x, R's x and the row's y (DS pixels)
extern const uint64_t &g_starsel_frame;         // the star select is up (the button hints)
extern const uint64_t &g_starsel_at;            // the star select's last frame (co-op)
extern const uint64_t &g_tl_clear_saving_frame; // the course-clear prompt chosen, saving
extern const uint64_t &g_tl_bottom_frame;   // the touch-screen-only pages last showed (present reads it)
namespace rw { extern uint64_t &g_tl_bottom_frame; }   // writable: vs_flow's sm64ds_vs_menu sets it too
extern const uint64_t &g_tl_pause_frame;        // the touchless pause last showed its buttons
extern const uint64_t &g_tl_pause_lr_frame;     // ... the castle's page, its course arrows
extern const uint64_t &g_tl_bare_frame;         // ... the bare page (the course can't be left now): Continue alone
extern const int &g_tl_pause_castle;            // ... and whether it was the castle's
extern const int &g_tl_pause_vs;                // ... or VS's (three buttons)
extern const int &g_menu_screen;                // the title program's screen the host shows whole (-1: not there)
extern const bool &g_title_start;               // the title waits for a start (the opening star, the logo)
extern const int &g_title_hint;                 // the button hints: 1 the title menu, 3 the file select
extern const bool &g_file_select;               // the title program shows the file select
bool tl_over_up();                              // Touchless mode's game-over prompt is up (present)
void menu_tap(int x, int y);                    // a one-frame tap on the touch screen (vs_flow)
}
