// The game's hi-res structs (game_rt.cpp's, fixed layout: the guest writes them, the host reads them) and the view
// maths the scene build shares.
#pragma once

#include <cmath>
#include <cstdint>
#include "core/ds.h"

// game_rt.cpp's high-res structs (fixed layout)
struct HiresTri {
    float x[3], y[3], z[3], w[3], u[3], v[3]; uint32_t color[3]; uint32_t tex, teximage, polyattr;
    float ex[3], ey[3], ez[3], nx[3], ny[3], nz[3];
    uint32_t dif, amb, emi;
    uint32_t ident;   // the same triangle of the same model from frame to frame, 0 unknown
    uint32_t part;    // 0 whole; k >= 1 a piece the near plane cut (its whole in the cut list, the same ident)
    uint32_t vp;      // its viewport: x, y, width-1, height-1 (a byte each)
};
static_assert(sizeof(HiresTri) == 192, "game_rt.cpp's HiresTri");
struct HiresTex { uint32_t rgba, w, h, teximage, pltt_base; };
struct HiresPresent {
    uint32_t top, bottom, three_d, frame, tris, tri_count, texs, tex_count;
    uint32_t bldcnt, bldalpha, bldy, master, clear_color, disp3dcnt, tex_generation;
    uint32_t tiles_top, tiles_bottom, master_top, master_bottom;
    uint32_t fog_color, fog_offset, fog_table[8];
    float lights[4][6];
    uint32_t swaps, sublevel;
    float proj[16];
    float view[12];
    uint32_t text, text_count;   // game_rt.cpp's TextStrip[]
    uint32_t play;               // in play (MAP's corner map)
    uint32_t cannon;             // the camera's player in a cannon: aiming it or shot out of it
    float players[4][4];         // where the players stand (view units), w 1 if there
    float movers[24][4];         // other actors moving this frame (view units), w unique id (0 none)
    uint32_t tl_pause;           // Touchless mode's pause: its two buttons, alone on the other screen (1 a course's, 2 the castle's, 3 a three-button prompt, 4 game over, 5 VS's three)
    int32_t menu_screen;         // Touchless mode's title menu: the screen shown whole (0 top, 1 bottom), else -1
    uint32_t cutscene;           // a cutscene script runs (the intro, a star appearing ...)
    uint32_t menu_input;         // a menu or prompt takes pad input
    uint32_t tl_lr;              // touchless star select: L's x | R's x << 8 | y << 16, bit 24 shown
    uint32_t sprite_ovr_n, sprite_ovr_screen;   // whole-sprite replacements: how many; engine B's screen (0 top, 1 bottom)
    int32_t sprite_ovr[4][3];                   // which (1 Luigi's map marker, 2 Wario's), the face piece's top-left
    float chars[16][4];                         // the other actors nearest player one: position (view units), w unique id (0 none)
    uint32_t cut, cut_count;                    // HiresTri[]: triangles the near plane cut, whole, for shadows
    int32_t area;                               // the stage's area shown (gCurrentAreaId)
    uint32_t talking;                           // a message box is open (the game lowers its music then)
    uint32_t wide_top, wide_bottom;             // ntr::WideMargins of each screen (widescreen title menus), or 0
    float water[4];                             // camera under water (x 1); the surface over player one (y, view units, -1e9 unknown); z player one under
    uint32_t in_painting;                       // player one has passed through a painting's face: the game hides him behind it
    uint32_t wide_play;                         // which screen's margins (bit 0 top, 1 bottom) are play's: the edge column stretched, the HUD's counters drawn out
    int32_t cam_turn;                           // the right stick's turns the camera has taken, in all (DS angle units, + right)
    float cam_pitch;                            // and its tilt up and down (radians, + up)
    float cam_at[4];                            // the camera's look-at (view units), w 1 known
    uint32_t hints;                             // Touchless mode's button hints: the page up (vs_hint_bar_texture's kinds), 0 none
    uint32_t coop_bubble;                       // co-op: which of players[] float back in a bubble (drawBubbles)
    uint32_t coop_pie[4];                       // co-op: small POWER meters by the lives rows (drawCoopPies)
    uint32_t mg;                                // a minigame: 0-7 how to show it on one screen (1 the select, 2 the touch
                                                // screen's, 3 both screens'), bit 8 the D-pad's cursor at x (16-23), y (24-31)
    uint32_t mg_box;                            // ... and the button it is on: w (0-7), h (8-15), the DS's pixels
    uint32_t mg_line;                           // Mario's Slides: the pad's rung to come, x0 y0 x1 y1 (bytes; 0 none), mg bit 13 refused
    uint32_t sil_off;                           // the silhouette through walls off: a player going into or out of a painting (game_rt)
    uint32_t cam_scene;                         // a scene holds the camera (dCamera_c::mFlags bit 3): the game's shots, nothing faded
    int16_t mg_shape_x, mg_shape_y;             // the cursor's thing traced from its sprites (game_rt.cpp mg_trace): its picture's
    uint16_t mg_shape_w, mg_shape_h;            // corner on the touch screen and size in dots (0 none: the halo a rounded box),
    uint8_t mg_shape[160 * 96 / 8];             // its pixels a bit each, rows of w from the top (ui.mm drawPointer outlines them)
    uint8_t mg_pick_n, mg_pick_eng;             // the sprites the thing is (mg_trace's picks): how many, their engine (0 A,
    uint8_t mg_pick_oam[16];                    // 1 B), their OAM entries -- the halo traced from their hi-res art (tiles2d
                                                // marks their pixels, compose.mm haloPick draws it)
    uint32_t cam_stick;                         // 1: the right stick turns the game's camera now (not a scene's, a painting's
                                                // or a cannon's -- its aim is the left stick's): DS-exact's lead turns the picture
    uint32_t hud_state;                         // the HUD for the 2D effects (core/scene/fx2d): bit 31 the course HUD drew
                                                // lately, 30 the game paused, 0-3 the POWER meter's wedges shown, 4-13
                                                // the star count, 14-21 the picture's player's hits, 22-25 the stars and
                                                // keys it collected, 26 the file select up, 27 the star select up
    float hud_time;                             // seconds of game time: the effects' clock
    uint32_t wipe;                              // the minigames' window wipe (dWipe_c): bit 31 armed, 0-1 its type (0 star,
                                                // 2 circle), 2 engine A's windows on, 3 engine B's; 0 none
    float wipe_size;                            // ... the shape the windows show: its wipeInterp / 4096
    uint32_t wipe_back;                         // ... the backdrop outside it: engine A's colour (BGR555), B's << 16
    float iris[4];                              // Wanted!'s round window: its two curtains (window sprites, d_s_mg_luigi.cpp
                                                // DrawCurtains) on engine A -- x of each (-1e4 not shown), y, radius; r 0 none
    uint32_t text_box;                          // the message box (its window 0): bit 31 shown, 0 on engine B; 0 none
    uint32_t text_rect;                         // ... its window this frame, DS pixels: left | top << 8 | right << 16 |
                                                // bottom << 24 (right, bottom past its last pixel)
    uint32_t power;                             // the picture's player's power-ups: bits 0 fire, 1 metal, 2 vanish, 3 balloon,
                                                // 4 wings, 5 mega; 8 one running out (the DS's blink)
    uint32_t hud_counts;                        // the counters: the picture's player's coins (bits 0-15), the lives (16-23)
    uint64_t hud_group[4][2][2];                // the HUD's groups' OAM entries: [0 the star counter, 1 the POWER meter,
                                                // 2 the coins, 3 the lives]
                                                // [engine A, B][entries 0-63, 64-127]
    uint32_t mg_press;                          // Touchless: the confirm button where the DS's touch-the-screen picture was
                                                // (game_rt.cpp sm64ds_mg_press): bit 31 shown, 0-7 x, 8-15 y (its middle),
                                                // 16 pressed, 17 the top screen
    uint32_t obj_group[2][128][2];              // the sprites drawn as one picture turned or scaled (game_rt.cpp
                                                // sm64ds_obj_group): [engine A, B][OAM entry] -- [0] the point the picture
                                                // turns about (x bits 0-15, y 16-31, signed, the screen's own); [1] the
                                                // piece's place in it (its corner from that point, unscaled: x bits 0-9, y
                                                // 10-19, signed), 20-26 the picture's first OAM entry, 27 flipped across,
                                                // 28 up and down, 31 set (0: no picture)
    uint32_t scope;                             // 1: the picture's player looks through the cannon's scope (the game's
                                                // FUN_02029ab0 on, data_0209f274; each co-op / VS pass its own player's):
                                                // the split screen draws that part as one 16:9 picture, the line upright
    uint32_t alt_screen;                        // the two-screen 3D games (the Bounce and Trampoline games): the screen engine A
                                                // draws this frame, 0 top / 1 bottom, 3D on or not -- the other shows the DS's
                                                // capture of its last frame (their high score has no 3D but still swaps); 2 none
    uint32_t scene;                             // the game's scene (its actor id, gCurrentScene + 0xc; 0 none): the 3D figures'
                                                // table (mg_figures) by scene -- the minigames' and star select's
    uint32_t sub_bld;                           // engine B's effect registers: BLDCNT | BLDY << 16
    float sling[4];                             // the slingshots' band (Bob-omb Squad, the basket throw), as the game drew it last:
                                                // x of its left and right strands' lower ends, their y (the touch screen's DS
                                                // pixels), 1 stretched / 0 none -- from the fork's tips (108, 34) and (148, 34)
    uint32_t title_start;                       // Touchless: the title waits for a start -- the opening star or the logo (TOUCH TO
                                                // START), nothing to pick: any main button or a click anywhere will do (core/session/input)
    uint32_t mg_gap;                            // a minigame over both screens: the DS rows of its field between them
                                                // (rt/mg_gap.cpp; its picture game_mg_gap_view), 0 none or the setting off
    uint32_t mg_gap_open[2];                    // ... while the window wipe opens or shuts: how much of it shows, from DS column to
                                                // column (x | end << 16; the same: none), at the top screen's edge and at the touch screen's
};
// the running minigame's scene id (HiresPresent::mg bits 3-7), 0 outside a game
inline uint32_t minigame_scene(const HiresPresent &hp) { return (hp.mg & 7) >= 2 ? 0x168u + ((hp.mg >> 3) & 31) : 0u; }
// the scene a wide backdrop (textures/ui_wide) is for: the running minigame's, else the game's own (5 the minigame menu)
inline uint32_t wide_scene(const HiresPresent &hp) { return minigame_scene(hp) ? minigame_scene(hp) : hp.scene; }
// The eye -> world map of a view V (the eye = V[9..11] + w0 V[0..2] + w1 V[3..5] + w2 V[6..8]), as the
// 3x3 inverse M: w[r] = sum_c M[r*3+c] (e[c] - V[9+c]). Exactly the inverse -- not V's transpose: the
// DS's fixed-point camera rows are up to 4 parts in 10,000 off a true rotation, and with the scenery
// ~700 units from the world's origin a corner carried eye -> world -> the in-between eye by the
// transpose landed 0.15 units from where blending it put it -- the carried near-plane pieces of the
// ground drawn apart from their blended neighbours, a V of sky (and the sun through the walls'
// shadows) across the path at DS-exact 60/120 only
void view_inverse(const float *V, float M[9]);

// the 2D screens' tile references and running text, as game_rt.cpp and ntr hand them over
constexpr int DS_PX = 256 * 192;
struct TextStrip { uint32_t base, serial; uint16_t pitch; uint8_t font, color, n, pad[3]; uint8_t code[48]; int16_t x[48]; };   // game_rt.cpp
static_assert(sizeof(TextStrip) == 160, "game_rt.cpp's TextStrip");
// ntr::TileRefs (ppu.h): every 2D layer at each pixel -- slots 0-3 BG0-3, 4-7 the sprites over it, top first --
// each one's tile (ref) and DS colour, effect, priority, present (lay); the pixel's backdrop and 3D (pix)
constexpr int LAYER_SLOTS = 8;
struct TileRefs { uint64_t ref[LAYER_SLOTS][DS_PX]; uint32_t lay[LAYER_SLOTS][DS_PX]; uint32_t pix[DS_PX]; uint32_t under[DS_PX];
                  uint8_t zone[DS_PX]; int16_t affine[40][4]; uint64_t bgline[4][192]; };
static_assert(sizeof(TileRefs) == 8 * DS_PX * 12 + DS_PX * 9 + 320 + 4 * 192 * 8, "ntr::TileRefs (ppu.h): the same layout in the guest");
// ntr::WideMargins: m columns a side (WIDE_M; as many as a view wider than 16:9 takes, up to WIDE_MAX), a row's 2m together
constexpr int WIDE_M = 43, WIDE_MAX = 214, WM_PX = 2 * WIDE_MAX * 192;
struct WideMargins {
    uint32_t m, pad;
    uint32_t px[WM_PX]; uint64_t ref[LAYER_SLOTS][WM_PX]; uint32_t lay[LAYER_SLOTS][WM_PX]; uint32_t pix[WM_PX];
    int side() const { return m >= (uint32_t)WIDE_M && m <= (uint32_t)WIDE_MAX ? (int)m : WIDE_M; }
};
static_assert(sizeof(WideMargins) == 8 + WM_PX * (8 + 8 * 12), "ntr::WideMargins (ppu.h): the same layout in the guest");

inline float len3(float x, float y, float z) { return std::sqrt(x * x + y * y + z * z); }
inline float fhyp(float x, float y) { return std::sqrt(x * x + y * y); }   // (std::hypot is exact past overflow, and slow)
