// Stepping the game: the instance started, one DS frame stepped with the players' input and everything the host hands
// the game each frame (the camera, the view, VS and co-op state, the sound's frame), native 60 / 120's in-between
// refreshes, the frame's pictures (game_present), the rumble and effects the step leaves. Portable C++; the renderer
// reads what it sets here.
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

inline constexpr int kCamRates[3] = {0x180, 0x2c0, 0x400};   // Camera speed: the camera's turn at full tilt, per step

struct Present { uint32_t top, bottom, three_d, frame; };   // game_rt.cpp's GamePresent
bool game_start();
bool game_step(uint32_t keys, int tx, int ty, bool touch, int sx = 0, int sy = 0, int cx = 0, int cy = 0);
bool coop_hud_left_step();            // the co-op HUD's sides to the game (game_coop_hud_left)
extern std::function<void()> g_before_step;   // (the renderer's: Mario's 3D minigames' other screen drawn, mg_gap.mm takeTurn)
bool game_substep();                  // native 120: a refresh between two of the DS's
const Present *game_present();
const uint32_t *guest_pixels(uint32_t addr);
void board_audio_frame();             // a board holding the game: its music plays on, a frame of it
void rumble_poll();                   // the step's rumble (to the players' controllers) and effects (g_fx_bursts)
// Frame rate: the DS steps' sub-steps (2 for 60, 4 for 120; 1 at 30 and interpolated), and DS-exact
int native_n_set();
bool native_exact_set();
int native_refreshes();               // host refreshes to a DS refresh
extern int g_split_native;            // split screen at 60: -1 trying, 0 at 30, 1 at 60 (session::split_probe)
extern uint64_t g_views_built;        // (the other players' pictures built, for the try)
extern float g_split_scale_k;         // ... and the pictures' size it found
extern int g_lead_cam_x, g_lead_cam_y, g_lead_cam_max;   // the right stick as last handed to the game (DS-exact's camera lead)
extern bool g_look_held;              // first-person look held (the controller)
extern bool g_look_active;            // ... in effect (the renderer: his own model not drawn)
extern uint64_t g_step_frame;         // the frames game_step has run
// what the renderer saw of the view, for the game's camera
extern bool g_view_indoors;           // indoors: the camera keeps inside (game_cam bit 26)
// how much of the frame's left / right halves nothing covers (0-3), per camera: [0] player 1's picture's, [k] the split
// part's drawn from player k's camera (each camera turns from its own picture's void)
extern uint32_t g_view_void_l[4], g_view_void_r[4];
// Collection and impact effects: the game's events (game_fx), by the game frame they happened on, until drawn out
struct FxBurst { float x, y, z; uint32_t frame; int kind; int32_t dir = 0; };   // (dir: game_rt fx_push's)
extern std::vector<FxBurst> g_fx_bursts;
