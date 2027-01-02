// Where the two DS screens go in the window, by the Screen layout setting.
#pragma once
#include <cstdint>

#include "core/ds.h"

enum Layout { FOCUS = 1, STACKED, SIDE, SINGLE, MAP };   // MAP: single, the touch screen a see-through corner map in play

// ---- layout -------------------------------------------------------------------------
struct Box { float x = 0, y = 0, w = 0, h = 0; bool on = false; };   // pixels, top-left origin
struct Placement { Box top, bottom; bool inset_is_top = false, has_inset = false, overlay = false; float gap = 0; };   // overlay: a see-through inset, no frame; gap: place()'s rows
extern bool g_in_play;   // the game is in play (game_rt.cpp's HiresPresent::play): MAP shows its corner map

// Each screen's shape: 4:3, or 16:9 for the 3D screen in widescreen
// (set from the frame: g_aspect[0] top, [1] bottom).
extern float g_aspect[2];
// A view taller than the DS's 4:3 in play (split screen's side-by-side halves, a tall window): the DS's
// width shown and more above and below, the 2D picture a 4:3 band at its top. (4:3) / the view's
// aspect, x4096, for the game's culling (game_view); 0 none. Set by the renderer as it uploads.
extern uint32_t g_view_tall;
// Player 1's part as laid out in play, for the game's 16:9 HUD margins (game_view's bits 27-29, sent with g_view_tall):
// the window's shape alone, not the last picture's (GameRenderer viewPartFor)
extern uint32_t g_view_part;
// Widescreen's Fill, one player: the shape a 16:9 picture takes in a window of shape a between 4:3 and 16:9 (a 16:10
// screen): the window's own, 16:9's height kept and less to each side -- no bars, nothing stretched. Else 16:9
constexpr float WIDE = 16.0f / 9.0f;
float wide_shape(float a);
// ... in a layout whose main screen has the whole window
bool main_whole(Layout l);
// ... and how far out its counters go, in DS pixels a side (ntr::ppu_hud_shift); -1: 16:9's, or a wider view's. By the
// window as it is: a picture's 2D is drawn before its shape is worked out
int hud_side();
extern int g_window_w, g_window_h;   // the window's size in pixels (the renderer, before a picture; 0 x 0 before the first)

// The largest box of that shape inside (x, y, w, h), centred; with
// "2D scaling: Whole pixels", a whole multiple of the DS's 192 lines.
Box fit(float x, float y, float w, float h, float aspect = (float)DS_W / DS_H);
// rows: (STACKED) a minigame's own space between the screens, in DS rows (HiresPresent::mg_gap), 0 the usual thin line
Placement place(Layout layout, float W, float H, bool main_is_top, int corner, int rows = 0);
// A screen's DS picture inside its box: the middle 3/4 of a widescreen one.
Box ds_area(const Box &b, int screen);
const char *layout_name(Layout l);

// Split screen: the parts' arrangement for n players in a W x H window (columns x rows, the one whose parts come nearest
// 16:9), and each part's rect (x, y, w, h; an unused part 0 x 0)
// Two parts above and below (Multiplayer -> Co-op split / VS split, 2 players: each the window's width, half its height),
// else side by side as the window's shape picks; three and four as the shape picks, whatever the setting
bool split2_rows();
// Split screen's picture: the window's whole width, or (Widescreen not on Fill) 16:9 at most, in the window's middle
int split_width(int W, int H);
// Split screen's HUD in three or four parts (quarters): every player's pieces and the shared counters and clocks at this
// share of the window's scale (1-2 parts: always the window's) -- "in 3 and 4 player mode the
// indicators need to be smaller as they take up a lot of space?"; from 100 / 75 / 60% he picked 75%
constexpr float kQuarterHud = 0.75f;
inline float hud_parts_scale(int parts) { return parts >= 3 ? kQuarterHud : 1.0f; }
void split_layout(int n, int W, int H, int *cols, int *rows);
void split_rects(int n, int W, int H, int r[4][4]);
// Co-op's counters in split screen (rt/present.cpp game_coop_hud_view's sheet), in DS pixels: cell i's icon's middle at
// kCoopHudX[i / 4], kCoopHudY + i % 4 kCoopHudPitch (0-3 the players' lives, 4 stars, 5 coins, 6 red coins, 7 silver
// stars); half an icon; a part's rows' distance and margin; how far apart red coins and silver stars are, one drawn for each
// got as the game does; and how wide cell i is with value in it
constexpr float kCoopHudX[2] = {16, 144}, kCoopHudY = 16, kCoopHudPitch = 32, kCoopHudIcon = 8, kCoopHudRow = 18, kCoopHudPad = 5;
constexpr float kCoopHudStep[2] = {11, 17};
inline float coop_hud_width(int i, int value) { return i >= 6 ? 2 * kCoopHudIcon : kCoopHudIcon + 16 + (i < 4 ? 8 : 9) + 9.0f * (value > 99 ? 3 : value > 9 ? 2 : 1); }
// Co-op's team message drawn once over the split window (the Mac host's drawCoopMsg): its box's darkening -- or a sign's
// lightening -- from the DS's colour effect (BLDCNT, BLDY: what the box's window does to the picture inside it), as a
// colour laid over what is beneath (rgba, alpha its strength); false when the effect is neither
bool coop_msg_shade(uint32_t bldcnt, uint32_t bldy, float rgba[4]);
