// The hand-over of each frame to the host: game_present, and game_present_hires, which fills HiresPresent with the
// frame's triangles, lights, camera, players and minigame state. Owns g_in_painting and g_p1_2d_fresh.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "../link.h"
#include "ntr/mmio.h"
#include "ntr/gx.h"
#include "ntr/ppu.h"
#include "ntr/rt.h"
#include "runtime.h"
#include "text.h"
#include "rumble_fx.h"
#include "minigames.h"
#include "mg_gap.h"
#include "native.h"
#include "hud.h"
#include "touchless.h"
#include "battle.h"
#include "split_cam.h"
#include "split_view.h"
#include "view.h"   // (this picture's part: rt::view_margins)
#include "camera.h"
#include "coop.h"
#include "vs_colours.h"   // (a Yoshi's colour: the counters' heads)
#include "present.h"
#include "dScMgLuigi_c.h"   // (Wanted!'s curtains: HiresPresent::iris)

// (dActor_c, game_rt.cpp:460-463)
extern "C" uint8_t gLocalPlayerId;   // (game_rt.cpp:49)
extern "C" uint8_t *data_ov007_0210342c;   // (game_rt.cpp:100)
extern "C" __attribute__((import_module("sm64ds"), import_name("ppu"))) void sm64ds_host_ppu(uint32_t job);   // (game_rt.cpp:102)
inline volatile uint32_t &reg32(uint32_t a) { return *reinterpret_cast<volatile uint32_t *>(a); }   // (game_rt.cpp:127)
inline volatile uint16_t &reg16(uint32_t a) { return *reinterpret_cast<volatile uint16_t *>(a); }   // (game_rt.cpp:128)
int g_meter_frame_seen();   // (game_rt.cpp:438)
extern "C" int sm64ds_touchless;   // (game_rt.cpp:445)
extern "C" void *gCurrentScene;   // (game_rt.cpp:446)
extern "C" int _ZN7daPly_c6IsAnimEj(void *self, unsigned anim);   // (game_rt.cpp:458)
struct Vector3;   // (game_rt.cpp:455)
struct Vector3_16;   // (game_rt.cpp:456)
struct dActor_c { bool DetectRaycastClsn(Vector3 &start, Vector3 &end, bool storeHitPos);   // (uses no member)
                  static dActor_c *Spawn(unsigned int, unsigned int, const Vector3 &, const Vector3_16 *, signed char, short);
                  static dActor_c *FindWithActorID(unsigned int, dActor_c *);
                  static dActor_c *Next(const dActor_c *); };
extern "C" uint8_t gGameMode;   // (game_rt.cpp:1154)
extern "C" int8_t gCurrentSublevel;   // (game_rt.cpp:1155)
extern void *gCamera;   // (game_rt.cpp:1157)
extern "C" int32_t data_0209b3ec[12];   // (game_rt.cpp:1205)
extern "C" int NumStars(void);   // (game_rt.cpp:80)
extern unsigned char gMeterShownHealth[];   // (game_rt.cpp:81)
extern "C" int sm64ds_wipe_armed(void);   // (game_rt.cpp:82)
extern volatile uint32_t data_0209f60c;   // (game_rt.cpp:83)
extern "C" int sm64ds_battle_shield(int k);   // (game_rt.cpp:84)
extern "C" int _ZN7daPly_c22IsBeingShotOutOfCannonEv(void *);   // (game_rt.cpp:85)
extern "C" int sm64ds_coop_bubble(int k);   // (game_rt.cpp:1219)
using rt::g_frames; using rt::g_live_frames; using rt::g_view_pass; using rt::g_view_who; using rt::g_test_warped; using rt::render_3d_layer;   // (core's, game_rt.cpp: read-only; render_3d_layer its forwarder)
using rt::sm64ds_clip_wide; using rt::sm64ds_map_fit;   // (split_view's)
using rt::g_cam_turned; using rt::g_cam_pitched; using rt::g_cam_at; using rt::g_cam_at_ok;   // (camera's)
using rt::g_uw_at; using rt::g_uw_have; using rt::g_uw_surf; using rt::g_uwv_steps;
using rt::g_pies; using rt::g_wipe_type; using rt::g_wipe_interp; using rt::wipe_lines; using rt::coop_msg_place; using rt::coop_msg_shares;   // (coop's)
using rt::coop_msg_shown; using rt::coop_msg_overlay; using rt::coop_msg_in_box;
using rt::cam_player_in_cannon; using rt::cam_player_looking; using rt::coop_own_hud; using rt::coop_tele_fade;
using rt::g_hud_time; using rt::g_native_on; using rt::g_native_sub; using rt::g_native_step;   // (native's)
using rt::g_hud_count; using rt::g_hud_group_oam; using rt::g_meter_frame; using rt::hud_oam_for_ppu;   // (hud's)
using rt::g_menu_input_frame; using rt::g_tl_clear_frame; using rt::g_tl_clear_castle; using rt::g_tl_clear_quit;   // (touchless')
using rt::g_tl_char_frame; using rt::g_tl_char_lr; using rt::g_starsel_frame; using rt::g_tl_clear_saving_frame;
using rt::g_tl_pause_frame; using rt::g_tl_bare_frame; using rt::g_tl_pause_lr_frame; using rt::g_tl_pause_castle; using rt::g_tl_pause_vs; using rt::g_menu_screen; using rt::g_title_hint; using rt::g_title_start;
using rt::g_file_select; using rt::tl_over_up; using rt::g_tl_bottom_frame;
using rt::g_cam_n; using rt::cam_scene;   // (split_cam's)
using rt::g_stage_gone;   // (battle's)
using rt::g_hit_seq; using rt::g_got_seq;   // (rumble_fx's)
using rt::g_mg_press_at; using rt::g_obj_group;   // (minigames')

// Both screens for the host to show: the 2D engines composed with the 3D layer,
// 0xAARRGGBB, 256x192 each, top and bottom as the DS shows them.
struct GamePresent {
    uint32_t top, bottom;        // guest addresses of the two framebuffers
    uint32_t three_d;            // which screen shows the 3D layer: 0 top, 1 bottom, 2 neither
    uint32_t frame;
};
namespace {
static bool g_in_painting_k[4];   // each player inside a painting (their pass's in_painting): their camera left as the game has it   // game_cam: the view's halves uncovered, 0-3   // the renderer says the view is indoors (game_cam flags bit 26; sm64ds_cam_clear)
}
static bool g_p1_2d_fresh;   // player 1's last picture composed its 2D afresh (another player's takes it too)

extern "C" int sm64ds_gx_d3d_on();   // (ntr/gx.cpp: the two-screen 3D minigames are on)

EXPORT("game_present") uint32_t game_present() {
    static ntr::Framebuffer a, b, l3;
    static GamePresent out;
    const uint32_t dispcnt_a = reg32(0x04000000);
    const bool a_on_top = reg16(0x04000304) & 0x8000;
    render_3d_layer(l3);
    ntr::ppu_render(ntr::ENGINE_A, a, &l3);
    ntr::ppu_render(ntr::ENGINE_B, b, nullptr);
    const bool a_has_3d = (dispcnt_a & 0x8) && (dispcnt_a & 0x100) && ((dispcnt_a >> 16) & 3) == 1;
    out.top = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(a_on_top ? &a : &b));
    out.bottom = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(a_on_top ? &b : &a));
    out.three_d = a_has_3d ? (a_on_top ? 0u : 1u) : 2u;
    out.frame = g_frames;
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&out));
}

// The high-res path: the same two screens, but where the 3D layer would be on
// top the 2D image holds what lies under it (alpha 0), and the 3D itself comes
// as triangles for the host to draw at its own resolution. Plain structs with
// a fixed layout, read by the host (core/scene/hires.h).
struct HiresTri {
    float x[3], y[3], z[3], w[3], u[3], v[3];   // DS screen pixels, depth 0..1, clip w, texels
    uint32_t color[3];                          // 0xAARRGGBB
    uint32_t tex;                               // index into the texture list, or ~0u
    uint32_t teximage, polyattr;                // TEXIMAGE_PARAM, POLYGON_ATTR
    float ex[3], ey[3], ez[3];                  // eye space (materials' lighting)
    float nx[3], ny[3], nz[3];                  // eye-space normals, or 0
    uint32_t dif, amb, emi;                     // the material, 0xRRGGBB (per-pixel lighting)
    uint32_t ident;                             // the same triangle of the same model from frame to frame, 0 unknown (ntr::GxTriangle)
    uint32_t part, vp;                          // 0 whole, k a piece the near plane cut; its viewport (ntr::GxTriangle)
};
struct HiresTex { uint32_t rgba, w, h, teximage, pltt_base; };   // decoded texels (guest address); its registers
struct HiresPresent {
    uint32_t top, bottom, three_d, frame;
    uint32_t tris, tri_count, texs, tex_count;
    uint32_t bldcnt, bldalpha, bldy, master;    // the 3D engine's (A's) effect registers
    uint32_t clear_color;                       // CLEAR_COLOR
    uint32_t disp3dcnt;
    uint32_t tex_generation;                    // ntr::gx_texture_generation()
    uint32_t tiles_top, tiles_bottom;           // ntr::TileRefs of each screen
    uint32_t master_top, master_bottom;         // each screen's MASTER_BRIGHT
    uint32_t fog_color, fog_offset;             // FOG_COLOR, FOG_OFFSET
    uint32_t fog_table[8];                      // FOG_TABLE: 32 densities, 4 a word
    float lights[4][6];                         // gx_frame_lights
    uint32_t swaps;                             // 3D frames so far (a new one when it changes)
    uint32_t sublevel;                          // gCurrentSublevel (the stage)
    float proj[16];                             // gx_frame_proj
    float view[12];                             // the camera's view matrix (data_0209b3ec), 4 rows of 3
    uint32_t text, text_count;                  // the running-text strips (TextStrip[])
    uint32_t play;                              // 1 while in play: the HUD drawing, nothing paused or prompting
    uint32_t cannon;                            // the camera's player in a cannon: aiming it or shot out of it (no depth of field)
    float players[4][4];                        // gPlayers' positions in the view's units (game units / 8), w 1 there, 2 in water, 3 sliding
    float movers[24][4];                        // other actors that moved this frame: position (view units), w unique id (0 none)
    uint32_t tl_pause;                          // Touchless mode's pause -- its buttons alone on the other screen: 1 a course's, 2 the castle's, 3 the course-clear prompt, 4 game over, 5 VS's
    int32_t menu_screen;                        // Touchless mode's title menu: the screen to show whole (0 top, 1 bottom), else -1
    uint32_t cutscene;                          // 1 while a cutscene script runs (the intro, a star appearing ...), unpaused
    uint32_t menu_input;                        // 1 while a menu or prompt takes pad input (a pause page, game over, save prompt)
    uint32_t tl_lr;                             // Touchless star select's row of heads: L's x | R's x << 8 | y << 16, bit 24 shown
    // whole-sprite replacements (textures/sprite_overrides): the map's Luigi and Wario markers --
    // which (1 Luigi, 2 Wario), and the 32x32 face piece's top-left on engine B's screen; their
    // pieces are hidden for the picture, the host draws the image there
    uint32_t sprite_ovr_n, sprite_ovr_screen;   // how many; the screen engine B shows (0 top, 1 bottom)
    int32_t sprite_ovr[4][3];
    float chars[16][4];                         // the other actors nearest player one, still or not: position (view units), w unique id (0 none)
    uint32_t cut, cut_count;                    // HiresTri[]: the frame's triangles the near plane cut, whole (ntr::gx_frame_cut) -- for shadows
    int32_t area;                               // gCurrentAreaId: the part of the stage shown (Big Boo's Haunt: 0 the yard, 1 the mansion)
    uint32_t talking;                           // a message box is open (data_0209d660): the game lowers its music then
    uint32_t wide_top, wide_bottom;             // ntr::WideMargins of each screen (widescreen title menus), or 0
    float water[4];                             // the camera under water (dCamera_c::mFlags bit 0): x 1 if so; y the surface
                                                // over player one (view units, -1e9 unknown); z 1 player one under water; w game frames it has been under
    uint32_t in_painting;                       // player one has passed through a painting's face (daPicGate_c): hidden behind it, as the game means
    uint32_t wide_play;                         // which screen's margins (bit 0 top, 1 bottom) are play's (ntr::ppu_play_margins), not a menu's
    int32_t cam_turn;                           // the right stick's turns the camera has taken, in all (g_cam_turned)
    float cam_pitch;                            // and its tilt (g_cam_pitched, radians)
    float cam_at[4];                            // the camera's look-at (view units), w 1 known
    uint32_t hints;                             // Touchless mode's button hints (the host's strip): which page is up, 0 none --
                                                // 1 title menu, 3 file select, 4 star select, 5 pause, 6 quit prompt,
                                                // 7 course-clear prompt, 8 a list prompt (game over, save)
    uint32_t coop_bubble;                       // co-op: which of players[] float back in a bubble (bit i: players[i])
    uint32_t coop_pie[4];                       // co-op: small POWER meters by the lives rows -- bit 31 on, 24-27 health,
                                                // 0-9 the pie's middle x + 256, 10-17 its y (the DS's 2D, after the HUD shift)
    uint32_t mg;                                // a minigame (g_mg_present): 0-2 how to show it (1 the select, 2 the touch screen's,
                                                // 3 both screens'), 3-7 the game (its scene less 0x168), bit 8 the D-pad's
                                                // cursor shown at x (16-23), y (24-31), 9-10 the stick's rubber band, 11 paused,
                                                // 13 Mario's Slides' rung refused there (mg_line), 14 Mario's Slides' GO! entry
    uint32_t mg_box;                            // ... and the button it is on: w (0-7), h (8-15), in the DS's pixels
    uint32_t mg_line;                           // Mario's Slides: the pad's rung to come, x0 y0 x1 y1 (a byte each, the touch
                                                // screen's dots; 0 none) -- mg bit 13 when the game would refuse it there
    uint32_t sil_off;                           // the silhouette through walls off: a player going into or out of a painting
    uint32_t cam_scene;                         // a scene holds the camera (cam_scene): the Modern camera's fading stands aside
    int16_t mg_shape_x, mg_shape_y;             // the cursor's thing traced from its sprites (mg_trace): the picture's corner on
    uint16_t mg_shape_w, mg_shape_h;            // the touch screen, its size in dots (0 none: the halo a rounded box), and
    uint8_t mg_shape[160 * 96 / 8];             // its pixels, a bit each, rows of w from the top (the halo drawn round them)
    uint8_t mg_pick_n, mg_pick_eng;             // the sprites the thing is: how many, their engine, their OAM entries (the
    uint8_t mg_pick_oam[16];                    // halo traced from their hi-res art: hires.h)
    uint32_t cam_stick;                         // 1: the right stick turns the game's camera now -- in play, not a scene's
                                                // camera, a painting's or the cannon's (its aim: the left stick's alone)
    uint32_t hud_state;                         // the HUD's state for the 2D effects (22-25: stars and keys got; 26 file select, 27 star select): bit 31 the course HUD drew lately, 30 paused,
                                                // 0-3 the POWER meter's wedges shown (gMeterShownHealth), 4-13 the star count
    float hud_time;                             // seconds of game time (g_hud_time): the effects' clock
    uint32_t wipe;                              // the minigames' window wipe (dWipe_c): bit 31 armed, 0-1 its type (0 star,
                                                // 2 circle), 2 engine A's windows on, 3 engine B's; 0 none
    float wipe_size;                            // ... the shape the windows show (the latched table's): its wipeInterp / 4096
    uint32_t wipe_back;                         // ... the backdrop outside it: engine A's colour (BGR555), B's << 16
    float iris[4];                              // Wanted!'s round window: its two curtains (window sprites, d_s_mg_luigi.cpp
                                                // DrawCurtains) on engine A -- x of each (-1e4 not shown), y, radius; r 0 none
    uint32_t text_box;                          // the message box (Message::UpdateWindow's window 0): bit 31 shown, 0 on
                                                // engine B; 0 none
    uint32_t text_rect;                         // ... the window this frame, DS pixels: left | top << 8 | right << 16 |
                                                // bottom << 24 (right and bottom past its last pixel)
    uint32_t power;                             // the picture's player's power-ups (daPly_c): bits 0 fire, 1 metal, 2 vanish,
                                                // 3 balloon, 4 wings, 5 mega; 8 one running out (its timer below 0x3f:
                                                // the DS's blink)
    uint32_t hud_counts;                        // the counters' counts: the picture's player's coins (bits 0-15), the
                                                // lives (16-23) -- the 2D effects' coin pop and 1-up flash
    uint64_t hud_group[4][2][2];                // the HUD's groups' OAM entries (g_hud_group_oam): [0 the star counter,
                                                // 1 the POWER meter, 2 the coins, 3 the lives][engine A, B][entries 0-63, 64-127]
    uint32_t mg_press;                          // Touchless: the confirm button where the DS's touch-the-screen picture was
                                                // (sm64ds_mg_press): bit 31 shown, 0-7 x, 8-15 y, 16 pressed, 17 the top screen
    uint32_t obj_group[2][128][2];              // the sprites drawn as one picture turned or scaled (game_rt.cpp
                                                // sm64ds_obj_group): [engine A, B][OAM entry] -- [0] the point the picture
                                                // turns about (x bits 0-15, y 16-31, signed, the screen's own); [1] the
                                                // piece's place in it (its corner from that point, unscaled: x bits 0-9, y
                                                // 10-19, signed), 20-26 the picture's first OAM entry, 27 flipped across,
                                                // 28 up and down, 31 set (0: no picture)
    uint32_t scope;                             // 1: the picture's player looks through the cannon's scope (data_0209f274)
    uint32_t alt_screen;                        // the two-screen 3D games (the Bounce and Trampoline games): the screen engine A
                                                // draws this frame, 0 top / 1 bottom, 3D on or not -- the other shows the DS's
                                                // capture of its last frame (their high score has no 3D but still swaps); 2 none
    uint32_t scene;                             // the game's scene (its actor id; 0 none): the 3D figures' table by scene
    uint32_t sub_bld;                           // engine B's effect registers: BLDCNT | BLDY << 16 (the VS course page's fade)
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
static_assert(sizeof(HiresTri) == 192, "HiresTri layout");

// Touchless minigames: the thing the D-pad's cursor is on, traced from the sprites that draw it
//  -- the touch screen's sprites whose solid
// pixels lie mostly inside the thing's box (mg_box, turned by its angle), their pixels handed to the host to outline.
// Asked for by mg_box bit 31 (mg_pick.cpp: a thing the game draws as sprites); none found, the halo stays a rounded box
static void mg_trace(HiresPresent &out) {
    out.mg_shape_w = out.mg_shape_h = 0;
    out.mg_pick_n = 0;
    const unsigned mode = g_mg_box >> 30;   // 1 the sprites mostly in the box, 2 only those in the main one's colours
    if (!(g_mg_present & 1u << 8) || !mode) return;
    const int cx = (g_mg_present >> 16) & 0xFF, cy = static_cast<int>(g_mg_present >> 24);
    const int bw = g_mg_box & 0xFF, bh = (g_mg_box >> 8) & 0xFF;
    const float ang = ((g_mg_box >> 22) & 0xFF) * 3.14159265f / 128, ca = std::cos(ang), sa = std::sin(ang);
    const bool b_bottom = reg16(0x04000304) & 0x8000;   // POWCNT1 bit 15: engine A on the top screen, B the touch screen
    const uint32_t reg = b_bottom ? 0x04001000u : 0x04000000u, oam = b_bottom ? 0x07000400u : 0x07000000u,
                   objvram = b_bottom ? 0x06600000u : 0x06400000u;
    const uint32_t dispcnt = *reinterpret_cast<volatile uint32_t *>(static_cast<uintptr_t>(reg));
    if (!(dispcnt & 0x1000)) return;   // (sprites off)
    auto rd8 = [](uint32_t a) { return *reinterpret_cast<volatile uint8_t *>(static_cast<uintptr_t>(a)); };
    auto rd16 = [](uint32_t a) { return *reinterpret_cast<volatile uint16_t *>(static_cast<uintptr_t>(a)); };
    static const int sizes[3][4][2] = {{{8, 8}, {16, 16}, {32, 32}, {64, 64}}, {{16, 8}, {32, 8}, {32, 16}, {64, 32}},
                                       {{8, 16}, {8, 32}, {16, 32}, {32, 64}}};
    const bool map1d = dispcnt & 0x10;
    const uint32_t bound = 32u << ((dispcnt >> 20) & 3);
    struct Spr { int x, y, bw, bh, w, h, n; uint16_t a0, a1, a2; int16_t pa, pb, pc, pd; };
    const int eng = b_bottom ? 1 : 0;
    // a piece of a picture drawn turned whole (sm64ds_obj_group): its pixels as the renderer composes the picture (each
    // piece at its own place in it, not the DS's rounding of a scaled piece's place) -- a dot of slack round its box
    auto grouped = [&](const Spr &o) { return (o.a0 & 0x100) && (g_obj_group[eng][o.n][1] >> 31); };
    // a sprite's pixel at (sx, sy) on the screen solid -- ntr/ppu2.cpp render_obj_line's own reading
    auto solid = [&](const Spr &o, int ix, int iy) {
        const bool affine = o.a0 & 0x100, bpp8 = o.a0 & 0x2000;
        int tx, ty;
        if (grouped(o)) {
            const uint32_t ga = g_obj_group[eng][o.n][0], gb = g_obj_group[eng][o.n][1];
            const bool fx = (gb >> 27) & 1, fy = (gb >> 28) & 1;
            const int ux = o.x + ix - static_cast<int16_t>(ga & 0xFFFF), uy = o.y + iy - static_cast<int16_t>(ga >> 16);
            const int pa = fx ? -o.pa : o.pa, pb = fx ? -o.pb : o.pb, pc = fy ? -o.pc : o.pc, pd = fy ? -o.pd : o.pd;
            tx = ((pa * ux + pb * uy) >> 8) - (static_cast<int>(gb << 22) >> 22);
            ty = ((pc * ux + pd * uy) >> 8) - (static_cast<int>((gb >> 10) << 22) >> 22);
            if (fx) tx = o.w - 1 - tx;
            if (fy) ty = o.h - 1 - ty;
            if (tx < 0 || ty < 0 || tx >= o.w || ty >= o.h) return false;
        } else if (affine) {
            const int ux = ix - o.bw / 2, uy = iy - o.bh / 2;
            tx = ((o.pa * ux + o.pb * uy) >> 8) + o.w / 2;
            ty = ((o.pc * ux + o.pd * uy) >> 8) + o.h / 2;
            if (tx < 0 || ty < 0 || tx >= o.w || ty >= o.h) return false;
        } else {
            tx = (o.a1 & 0x1000) ? o.w - 1 - ix : ix;
            ty = (o.a1 & 0x2000) ? o.h - 1 - iy : iy;
        }
        const unsigned tile = o.a2 & 0x3FF;
        if (((o.a0 >> 10) & 3) == 3) {   // a bitmap sprite
            uint32_t addr;
            if (dispcnt & 0x40) addr = objvram + tile * (128u << ((dispcnt >> 22) & 1)) + (ty * o.w + tx) * 2;
            else {
                const unsigned dimw = (dispcnt & 0x20) ? 256 : 128, mask = dimw == 256 ? 0x1F : 0xF;
                addr = objvram + (((tile & mask) * 8 + (tile & ~mask) * 64 + ty * dimw) + tx) * 2;
            }
            return (rd16(addr) & 0x8000) && (o.a2 >> 12);
        }
        const int tcol = tx >> 3, trow = ty >> 3;
        if (bpp8) {
            const uint32_t addr = map1d ? objvram + tile * bound + (trow * (o.w >> 3) + tcol) * 64 : objvram + (tile + trow * 32 + tcol * 2) * 32;
            return rd8(addr + (ty & 7) * 8 + (tx & 7)) != 0;
        }
        const uint32_t addr = map1d ? objvram + tile * bound + (trow * (o.w >> 3) + tcol) * 32 : objvram + (tile + trow * 32 + tcol) * 32;
        const uint8_t byte = rd8(addr + (ty & 7) * 4 + ((tx & 7) >> 1));
        return ((tx & 1) ? (byte >> 4) : (byte & 0xF)) != 0;
    };
    auto in_box = [&](int x, int y) {   // a pixel's middle in the thing's (turned) box, a dot of slack
        const float dx = x + 0.5f - cx, dy = y + 0.5f - cy, u = dx * ca + dy * sa, v = -dx * sa + dy * ca;
        return std::fabs(u) <= bw / 2.0f + 1 && std::fabs(v) <= bh / 2.0f + 1;
    };
    const float rx = (std::fabs(ca) * bw + std::fabs(sa) * bh) / 2 + 2, ry = (std::fabs(sa) * bw + std::fabs(ca) * bh) / 2 + 2;
    Spr pick[16];
    int pin[16], px0[16], py0[16], px1[16], py1[16];
    int np = 0, x0 = 256, y0 = 192, x1 = -1, y1 = -1;
    for (int n = 0; n < 128 && np < 16; ++n) {
        const uint32_t o = oam + n * 8;
        Spr s{};
        s.a0 = rd16(o); s.a1 = rd16(o + 2); s.a2 = rd16(o + 4); s.n = n;
        const bool affine = s.a0 & 0x100;
        if (!affine && (s.a0 & 0x200)) continue;   // disabled
        const unsigned shape = (s.a0 >> 14) & 3, mode = (s.a0 >> 10) & 3;
        if (shape == 3 || mode == 1 || mode == 2) continue;   // (a see-through shadow, a window: not the thing)
        s.w = sizes[shape][(s.a1 >> 14) & 3][0]; s.h = sizes[shape][(s.a1 >> 14) & 3][1];
        const bool dbl = affine && (s.a0 & 0x200);
        s.bw = dbl ? s.w * 2 : s.w; s.bh = dbl ? s.h * 2 : s.h;
        s.y = s.a0 & 0xFF; if (s.y >= 192) s.y -= 256;
        s.x = s.a1 & 0x1FF; if (s.x >= 256) s.x -= 512;
        if (s.x + s.bw <= cx - rx || s.x >= cx + rx || s.y + s.bh <= cy - ry || s.y >= cy + ry) continue;   // (nowhere near)
        s.pa = 0x100; s.pb = 0; s.pc = 0; s.pd = 0x100;
        if (affine) {
            const uint32_t g = oam + ((s.a1 >> 9) & 0x1F) * 32;
            s.pa = static_cast<int16_t>(rd16(g + 6)); s.pb = static_cast<int16_t>(rd16(g + 14));
            s.pc = static_cast<int16_t>(rd16(g + 22)); s.pd = static_cast<int16_t>(rd16(g + 30));
        }
        int all = 0, in = 0, sx0 = 256, sy0 = 192, sx1 = -1, sy1 = -1;
        const int slack = grouped(s) ? 1 : 0;
        for (int iy = -slack; iy < s.bh + slack; ++iy) {
            const int y = s.y + iy;
            if (y < 0 || y >= 192) continue;
            for (int ix = -slack; ix < s.bw + slack; ++ix) {
                const int x = s.x + ix;
                if (x < 0 || x >= 256 || !solid(s, ix, iy)) continue;
                ++all;
                if (in_box(x, y)) ++in;
                sx0 = std::min(sx0, x); sy0 = std::min(sy0, y); sx1 = std::max(sx1, x); sy1 = std::max(sy1, y);
            }
        }
        static const bool trace_log = std::getenv("SM64DS_MG_TRACE") != nullptr;   // debugging: each sprite near the thing
        if (trace_log && all)
            std::fprintf(stderr, "mgtrace %llu: oam %d at %d,%d %dx%d mode %u prio %u pal %u 8bpp %d: %d solid, %d in box %d,%d %dx%d\n",
                         (unsigned long long)g_frames, n, s.x, s.y, s.bw, s.bh, (s.a0 >> 10) & 3, (s.a2 >> 10) & 3, s.a2 >> 12,
                         (s.a0 >> 13) & 1, all, in, cx, cy, bw, bh);
        if (all < 4 || in * 10 < all * 7) continue;   // (mostly another thing's: a neighbour overlapping)
        pin[np] = in; px0[np] = sx0; py0[np] = sy0; px1[np] = sx1; py1[np] = sy1;
        pick[np++] = s;
    }
    if (!np) return;
    if (mode == 2) {   // only the main sprite's colours: not its shadow (Where's Yoshi), not a bubble passing (the water's cards)
        int main = 0;
        for (int k = 1; k < np; ++k) if (pin[k] > pin[main]) main = k;
        int m = 0;
        for (int k = 0; k < np; ++k)
            if ((pick[k].a2 >> 12) == (pick[main].a2 >> 12)) { pick[m] = pick[k]; px0[m] = px0[k]; py0[m] = py0[k]; px1[m] = px1[k]; py1[m] = py1[k]; ++m; }
        np = m;
    }
    for (int k = 0; k < np; ++k) { x0 = std::min(x0, px0[k]); y0 = std::min(y0, py0[k]); x1 = std::max(x1, px1[k]); y1 = std::max(y1, py1[k]); }
    constexpr int M = 8;   // (round it: the halo, its edge and glow, some 6.5 dots)
    x0 -= M; y0 -= M; x1 += M; y1 += M;
    const int w = x1 - x0 + 1, h = y1 - y0 + 1;
    if (w > 160 || h > 96) return;
    std::memset(out.mg_shape, 0, sizeof out.mg_shape);
    // the flower's petals: only past its face (drawn over their roots, 28 dots round 128, 96), the halo meeting its rim
    const bool flower = ((g_mg_present >> 3) & 31) + 0x168 == 0x186;
    for (int k = 0; k < np; ++k) {
        const Spr &s = pick[k];
        const int slack = grouped(s) ? 1 : 0;
        for (int iy = -slack; iy < s.bh + slack; ++iy) {
            const int y = s.y + iy;
            if (y < 0 || y >= 192 || y < y0 || y > y1) continue;
            for (int ix = -slack; ix < s.bw + slack; ++ix) {
                const int x = s.x + ix;
                if (x < 0 || x >= 256 || x < x0 || x > x1 || !solid(s, ix, iy)) continue;
                if (flower && (x + 0.5f - 128) * (x + 0.5f - 128) + (y + 0.5f - 96) * (y + 0.5f - 96) < 30.5f * 30.5f) continue;
                const int i = (y - y0) * w + (x - x0);
                out.mg_shape[i >> 3] |= static_cast<uint8_t>(1u << (i & 7));
            }
        }
    }
    out.mg_shape_x = static_cast<int16_t>(x0); out.mg_shape_y = static_cast<int16_t>(y0);
    out.mg_shape_w = static_cast<uint16_t>(w); out.mg_shape_h = static_cast<uint16_t>(h);
    out.mg_pick_eng = static_cast<uint8_t>(eng);
    for (int k = 0; k < np; ++k) out.mg_pick_oam[k] = static_cast<uint8_t>(pick[k].n);
    out.mg_pick_n = static_cast<uint8_t>(np);
}

extern "C" uint8_t gGamePaused, data_0209f20c, gVsExitScreenActive;   // pause, course clear, VS exit (d_s_stage_methods.cpp)
extern "C" uint8_t *gRunningKuppaScript;   // the cutscene script running, or null (KuppaScript.cpp)
extern "C" void sm64ds_mg_sling(void *sc, int scene, float out[4]);   // (mg_pick.cpp: the slingshots' band, HiresPresent::sling)
// Co-op's message box: engine A's shown sprites on it (in_box) or off it hidden for a picture -- each one's place and
// its attribute 0 as it was (hidden: a plain sprite's disable bit, an affine one's too, its affine bit cleared), put back
// after by msg_sprites_back. Returns how many
struct MsgHid { uint16_t *e; uint16_t a0; };
static int msg_sprites_hide(bool in_box, MsgHid *hid, int max) {
    uint16_t *oam = reinterpret_cast<uint16_t *>(static_cast<uintptr_t>(0x07000000u));
    int n = 0;
    for (int i = 0; i < 128 && n < max; ++i) {
        uint16_t *e = oam + 4 * i;
        if ((e[0] & 0x0300) == 0x0200) continue;   // (hidden already)
        const int x = (e[1] & 0x1FF) >= 256 ? (e[1] & 0x1FF) - 512 : (e[1] & 0x1FF);
        const int y = (e[0] & 0xFF) >= 192 ? (e[0] & 0xFF) - 256 : (e[0] & 0xFF);
        if (coop_msg_in_box(x, y) != in_box) continue;
        hid[n++] = MsgHid{e, e[0]};
        e[0] = static_cast<uint16_t>((e[0] & ~0x0300u) | 0x0200u);
    }
    return n;
}
static void msg_sprites_back(const MsgHid *hid, int n) {
    for (int i = n - 1; i >= 0; --i) hid[i].e[0] = hid[i].a0;
}
static uint32_t scene_id();   // (below)
EXPORT("game_present_hires") uint32_t game_present_hires() {
    // Each picture's 2D in its own buffers: player 1's here (VS's other players show player 1's: bit 22); a co-op part's
    // leader, who composes their own HUD (coop_own_hud), in theirs -- kept until the host builds that picture, which may
    // be after the next player's pass (the host's builds side by side, bit 23). One shared set had made co-op build its
    // pictures one after another (castle 4P: three 8 ms builds in a row). Made on first use (~14 MB a player)
    struct Bufs2D { ntr::Framebuffer a, b; ntr::TileRefs ta, tb; ntr::WideMargins wa, wb; };
    static Bufs2D own0;
    static Bufs2D *own[4] = {&own0, nullptr, nullptr, nullptr};
    static ntr::Framebuffer l3;
    const int slot = g_view_pass && coop_own_hud() ? gLocalPlayerId : 0;   // (coop_own_hud: 1-3)
    if (!own[slot]) own[slot] = static_cast<Bufs2D *>(std::calloc(1, sizeof(Bufs2D)));
    ntr::Framebuffer &a = own[slot]->a, &b = own[slot]->b;
    ntr::TileRefs &ta = own[slot]->ta, &tb = own[slot]->tb;
    ntr::WideMargins &wa = own[slot]->wa, &wb = own[slot]->wb;
    static HiresPresent out;
    static std::vector<HiresTri> tris, cut;
    static std::vector<HiresTex> texs;
    const uint32_t dispcnt_a = reg32(0x04000000);
    const bool a_on_top = reg16(0x04000304) & 0x8000;
    // Native 60/120: on a held sub-step only converted processes ran -- the 2D (HUD, map, second screen)
    // is the DS step's, as it was: the software 3D layer and both engines' pictures are kept from the
    // last whole step (the host keeps its uploads too, disp3dcnt bit 17), the new triangles handed on.
    // (Each refresh's 2D at 60/120 cost 11 ms, most of a refresh.)
    // (composed on the DS step's FIRST sub-step -- its 2D is the last whole step's, unchanged since -- so the
    // heavy work is spread over the refreshes: the 2D here, the host's upload of it and the grass on later ones)
    // -- in play only: there the 2D is the HUD, drawn once a DS step. A menu's layers change within the
    // step (the VS lobby at 120 kept the sub-step without its backgrounds: a blank touch screen
    //  after the VS choice board), so out of play every sub-step composes its own
    // (VS as one game, another player's picture: the 2D is player 1's step's, as it was -- per player's 2D: later)
    // (only a 2D this DS step has composed already: presented only on later sub-steps -- VS practice at 120 took its
    //  pictures on sub-steps 1 and 3, never 0 -- the 2D was never composed in play at all: the fade-in left black, no
    //  HUD, the touch screen still the course select)
    static uint32_t composed_step = ~0u;
    const bool reuse2d = (g_native_on && g_native_sub != 0 && g_meter_frame_seen() && composed_step == g_native_step && !std::getenv("SM64DS_NATIVE_FULL2D")) || (g_view_pass && g_meter_frame_seen() && !coop_own_hud());   // (co-op: a hurt player's picture draws its own meter)
    if (!reuse2d && !g_view_pass) composed_step = g_native_step;
    static const bool no_sw3d = std::getenv("SM64DS_NO_SW3D") != nullptr;   // debugging: timing without the software 3D layer
    // In play (the course HUD drawn) the 3D covers the whole screen -- its sky is 3D -- so where the 3D
    // is, which is all the 2D engines need the software 3D layer for here (the high-res path draws the
    // 3D itself), is everywhere: an opaque layer stands in, the 2.8 ms rasterising saved. (Menus, the
    // title and the file select, 3D models over 2D backgrounds, keep the software layer.)
    static const bool sw3d_always = std::getenv("SM64DS_SW3D_ALWAYS") != nullptr;   // (comparisons)
    // (native 60/120; at the DS's rate only while no 2D blends (BLDCNT 0, as in play but for fades and messages): a cave's 2D
    // blended over a soft 3D edge came out up to 3 levels apart) -- and VS as one game (split screen, at the DS's rate): its HUD is
    // the host's, the time 4 players' pictures take wants the 3-4 ms (4 players: 17 fps, the main thread full)
    // (and Mario's Jump minigames' other screen, game_mg_turn: their sky too is 3D, over all of it)
    const bool sky3d = (((g_native_on || g_cam_n > 1 || !reg16(0x04000050)) && g_meter_frame_seen()) || (g_view_pass && (scene_id() == 0x174 || scene_id() == 0x175))) && !sw3d_always;
    if (!reuse2d && !no_sw3d) {
        if (sky3d) { for (auto &row : l3.px) for (auto &p : row) p = 0xFF000000u; }
        else render_3d_layer(l3);
    }
    hud_oam_for_ppu();
    // Touchless mode's pause (a course's or the castle's) and course-clear prompt: the host
    // draws the second screen's buttons (BG1, labels BG0) along the foot of the main screen,
    // so that screen keeps only them -- the rest is backdrop, which the host leaves clear --
    // and the main screen drops its TOUCH TO SELECT (BG2, or BG1 in the castle, where BG2 is
    // the CASTLE SECRET STARS board; the arrows beside it are hostfixed off)
    const bool tl_clear = sm64ds_touchless && g_tl_clear_frame + 2 >= g_frames;   // a three-button prompt (course clear, quit), the same way
    const bool tl_pause = (sm64ds_touchless && gGamePaused && g_tl_pause_frame + 2 >= g_frames) || tl_clear;
    const bool tl_castle = tl_clear ? g_tl_clear_castle : g_tl_pause_castle;
    const bool tl_over = tl_over_up() && !tl_pause;   // the game-over prompt, the same way
    const uint32_t dispcnt_a0 = reg32(0x04000000), dispcnt_b = reg32(0x04001000);
    if (const char *dt = std::getenv("SM64DS_DISP_TRACE"); dt && g_frames % std::max(1, std::atoi(dt)) == 0) {   // debugging
        auto bg = [](uint32_t base, int i) { return *reinterpret_cast<volatile uint16_t *>(static_cast<uintptr_t>(base + 8 + 2 * i)); };
        std::fprintf(stderr, "disp %llu: A %08x [%04x %04x %04x %04x] B %08x [%04x %04x %04x %04x] paused %d\n",
                     (unsigned long long)g_frames, dispcnt_a0, bg(0x04000000, 0), bg(0x04000000, 1), bg(0x04000000, 2),
                     bg(0x04000000, 3), dispcnt_b, bg(0x04001000, 0), bg(0x04001000, 1), bg(0x04001000, 2),
                     bg(0x04001000, 3), (int)gGamePaused);
    }
    // Touchless mode's logo: its TOUCH TO START reads PRESS START (the host's pad art), and
    // the arrows beside it, pointing down to a touch screen, go -- the sprites in the
    // screen's bottom corners, hidden for this frame's picture
    uint16_t *hid[8];
    int nhid = 0;
    if (g_menu_screen == 0) {
        uint16_t *oam = reinterpret_cast<uint16_t *>(static_cast<uintptr_t>(a_on_top ? 0x07000000u : 0x07000400u));
        for (int i = 0; i < 128 && nhid < 8; ++i) {
            uint16_t *e = oam + 4 * i;
            if (e[0] & 0x0300) continue;   // hidden already, or scaled
            const int y = e[0] & 0xFF, x = e[1] & 0x1FF;
            if (y >= 160 && y < 192 && (x < 24 || (x >= 232 && x < 256))) { e[0] ^= 0x0200; hid[nhid++] = e; }
        }
    }
    // VS with the corner map (Single + map, touchless, split screen): the touch screen's counters --
    // dMeter_c's coins and side bars there, ppu_hud_oam's -- hidden for this picture, so the corner map
    // is the map and its markers alone, as in a course (show the map like in single screen)
    uint16_t *vs_hid[64];
    int nvs_hid = 0;
    if (gGameMode == 1 && g_cam_n > 1 && g_meter_frame_seen() && !g_view_pass) {   // VS as one game: the main screen's top strip, the host app's per player
        const int em = a_on_top ? 0 : 1;
        uint16_t *oam = reinterpret_cast<uint16_t *>(static_cast<uintptr_t>(em ? 0x07000400u : 0x07000000u));
        for (int i = 0; i < 128 && nvs_hid < 64; ++i) {
            uint16_t *e = oam + 4 * i;
            if (e[0] & 0x0300) continue;
            if (!((ntr::ppu_hud_oam[em][i >> 6] >> (i & 63)) & 1)) continue;
            const int y = e[0] & 0xFF;
            if (y >= 40 && y < 192) continue;   // (a banner)
            e[0] ^= 0x0200;
            vs_hid[nvs_hid++] = e;
        }
    }
    if (gGameMode == 1 && sm64ds_map_fit && g_meter_frame_seen()) {
        const int eb = a_on_top ? 1 : 0;   // the touch screen's engine
        uint16_t *oam = reinterpret_cast<uint16_t *>(static_cast<uintptr_t>(eb ? 0x07000400u : 0x07000000u));
        for (int i = 0; i < 128 && nvs_hid < 64; ++i) {
            uint16_t *e = oam + 4 * i;
            if (e[0] & 0x0300) continue;   // hidden already, or scaled
            if (!((ntr::ppu_hud_oam[eb][i >> 6] >> (i & 63)) & 1)) continue;
            e[0] ^= 0x0200;
            vs_hid[nvs_hid++] = e;
        }
    }
    // ... and its TOUCH TO START sprites (OBJ tiles 0x80-0x760 on either engine, as
    // textures/ui_pad_prompts.json gives them) 18 to the right: their PRESS START art sits
    // where TOUCH stood, 18.5 left of the phrase's centre (texture_tools/pad_prompts.py)
    uint16_t *moved[32];
    int nmoved = 0;
    if (g_menu_screen >= 0) {
        for (int e = 0; e < 2; ++e) {
            const uint32_t dc = reg32(e == 0 ? 0x04000000u : 0x04001000u);
            const uint32_t bound = (dc & 0x10) ? 32u << ((dc >> 20) & 3) : 32u;
            uint16_t *oam = reinterpret_cast<uint16_t *>(static_cast<uintptr_t>(e == 0 ? 0x07000000u : 0x07000400u));
            for (int i = 0; i < 128 && nmoved < 32; ++i) {
                uint16_t *o = oam + 4 * i;
                if ((o[0] & 0x0300) == 0x0200) continue;   // hidden
                const uint32_t addr = (o[2] & 0x3FF) * bound;
                if (addr < 0x80 || addr >= 0x760) continue;
                o[1] = static_cast<uint16_t>((o[1] & ~0x1FFu) | (((o[1] & 0x1FF) + 18) & 0x1FF));
                moved[nmoved++] = o;
            }
        }
    }
    // Touchless, the castle's pause page: its row of a course's stars centred between L and R (the app's, x 46 and 210 --
    // the middle 128); the DS starts the row at the left, for seven. Engine A's sprites
    // on the row (tops 80-100) between the arrows (x 40-215), moved for this picture and put back after it
    uint16_t *star_mv[16];
    int nstar = 0, star_dx = 0;
    if (sm64ds_touchless && gGamePaused && g_tl_pause_lr_frame + 2 >= g_frames) {
        static const int kw[3][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}};
        uint16_t *oam = reinterpret_cast<uint16_t *>(static_cast<uintptr_t>(0x07000000u));
        int x0 = 1000, x1 = -1000;
        for (int i = 0; i < 128 && nstar < 16; ++i) {
            uint16_t *o = oam + 4 * i;
            if ((o[0] & 0x0300) == 0x0200 || (o[0] >> 14) > 2) continue;   // hidden
            const int x = o[1] & 0x1FF, y = o[0] & 0xFF, w = kw[o[0] >> 14][o[1] >> 14];
            if (y < 80 || y > 100 || x < 40 || x + w > 215) continue;
            x0 = std::min(x0, x); x1 = std::max(x1, x + w);
            star_mv[nstar++] = o;
        }
        star_dx = nstar ? 128 - (x0 + x1) / 2 : 0;
        if (static const bool tr = std::getenv("SM64DS_STAR_ROW_TRACE") != nullptr; tr)
            std::fprintf(stderr, "star row %llu: %d sprites, x %d-%d, moved %d\n", (unsigned long long)g_frames, nstar, x0, x1, star_dx);
        for (int i = 0; i < nstar; ++i) star_mv[i][1] = static_cast<uint16_t>((star_mv[i][1] & ~0x1FFu) | (((star_mv[i][1] & 0x1FF) + star_dx) & 0x1FF));
    }
    // The map's Luigi and Wario markers (OAM::MM_PLAYER_ICONS[1], [2], dMap_c::Render, engine B): the
    // 32x32 face (OBJ tile 384, palette 10) with a cap (tiles 265/267 palette 11, 329/331 palette 12)
    // over its top -- drawn by the host as each one's own portrait (textures/sprite_overrides), so
    // their pieces are hidden for this picture
    uint16_t *ovr_hid[12];
    int novr_hid = 0;
    out.sprite_ovr_n = 0;
    out.sprite_ovr_screen = a_on_top ? 1 : 0;
    {
        uint16_t *oam = reinterpret_cast<uint16_t *>(static_cast<uintptr_t>(0x07000400u));
        auto shown = [](const uint16_t *o) { return (o[0] & 0x0300) != 0x0200; };
        static const bool trace = std::getenv("SM64DS_SPRITE_TRACE") != nullptr;
        if (trace)
            for (int i = 0; i < 128; ++i) {   // (engine A's too)
                const uint16_t *o = reinterpret_cast<const uint16_t *>(static_cast<uintptr_t>(0x07000000u)) + 4 * i;
                if ((o[0] & 0x0300) == 0x0200) continue;
                std::fprintf(stderr, "oamA %llu: #%d tile %d pal %d x %d y %d shape %d size %d\n", (unsigned long long)g_frames, i, o[2] & 0x3FF,
                             o[2] >> 12, o[1] & 0x1FF, o[0] & 0xFF, o[0] >> 14, o[1] >> 14);
            }
        if (trace)
            for (int i = 0; i < 128; ++i) {
                const uint16_t *o = oam + 4 * i;
                if ((o[0] & 0x0300) == 0x0200) continue;
                std::fprintf(stderr, "oamB %llu: #%d tile %d pal %d x %d y %d shape %d size %d\n", (unsigned long long)g_frames, i, o[2] & 0x3FF,
                             o[2] >> 12, o[1] & 0x1FF, o[0] & 0xFF, o[0] >> 14, o[1] >> 14);
            }
        for (int i = 0; i < 128 && out.sprite_ovr_n < 4; ++i) {
            uint16_t *f = oam + 4 * i;
            if (!shown(f) || (f[0] & 0x0100) || (f[0] >> 14) != 0 || (f[1] >> 14) != 2) continue;   // a plain 32x32 square
            // as drawn in play: each one's own face, one piece -- Luigi's tile 388 palette 11, Wario's 392 palette 12
            const int ft = f[2] & 0x3FF, fp = f[2] >> 12;
            const int whole = ft == 388 && fp == 11 ? 1 : ft == 392 && fp == 12 ? 2 : 0;
            if (whole && novr_hid < 12) {
                out.sprite_ovr[out.sprite_ovr_n][0] = whole;
                out.sprite_ovr[out.sprite_ovr_n][1] = (f[1] & 0x1FF) >= 256 ? (f[1] & 0x1FF) - 512 : (f[1] & 0x1FF);
                out.sprite_ovr[out.sprite_ovr_n][2] = (f[0] & 0xFF) >= 192 ? (f[0] & 0xFF) - 256 : (f[0] & 0xFF);
                ++out.sprite_ovr_n;
                f[0] ^= 0x0200;
                ovr_hid[novr_hid++] = f;
                continue;
            }
            // or Mario's face with a cap over it (the manifest's rule)
            if (ft != 384 || fp != 10) continue;
            const int fx = f[1] & 0x1FF, fy = f[0] & 0xFF;
            uint16_t *cap[2] = {nullptr, nullptr};
            int which = 0;
            for (int j = 0; j < 128; ++j) {
                uint16_t *c = oam + 4 * j;
                if (j == i || !shown(c)) continue;
                const int tile = c[2] & 0x3FF, pal = c[2] >> 12;
                const int dx = (((c[1] & 0x1FF) - fx) & 0x1FF), dy = (((c[0] & 0xFF) - fy) & 0xFF);
                if (dy != 0) continue;
                const int w = (tile == 265 || tile == 267) && pal == 11 ? 1 : (tile == 329 || tile == 331) && pal == 12 ? 2 : 0;
                if (!w || (which && w != which)) continue;
                if ((tile == 265 || tile == 329) && dx == 4) { cap[0] = c; which = w; }
                if ((tile == 267 || tile == 331) && dx == 20) { cap[1] = c; which = w; }
            }
            if (!cap[0] || !cap[1] || novr_hid + 3 > 12) continue;
            out.sprite_ovr[out.sprite_ovr_n][0] = which;
            out.sprite_ovr[out.sprite_ovr_n][1] = fx >= 256 ? fx - 512 : fx;
            out.sprite_ovr[out.sprite_ovr_n][2] = fy >= 192 ? fy - 256 : fy;
            ++out.sprite_ovr_n;
            for (uint16_t *h : {f, cap[0], cap[1]}) { h[0] ^= 0x0200; ovr_hid[novr_hid++] = h; }
        }
    }
    // (co-op: a message not in this part's picture -- another group's personal one, or one drawn on its own,
    //  game_coop_msg_view -- none of its box here: its text (BG3), the darkening its window 0 does
    //  (WININ's window-0 layers and effect as outside it: WINOUT's), its sprites, its frost and shadow (text_box below).
    //  The darkening had stayed: an empty dimmed box in the other parts)
    const bool msg_hidden = !coop_msg_shown(g_view_who);
    const uint16_t winin_was = reg16(0x04000048);
    MsgHid box_hid[16];
    int nbox_hid = 0;
    if (msg_hidden) {
        reg32(0x04000000) = reg32(0x04000000) & ~0x800u;
        reg16(0x04000048) = static_cast<uint16_t>((winin_was & ~0x3Fu) | (reg16(0x0400004A) & 0x3Fu));
        nbox_hid = msg_sprites_hide(true, box_hid, 16);
    }
    if (const char *ha = std::getenv("SM64DS_HIDE_LAYERS_A")) {   // debugging: the same on engine A's (the main screen: 0x1E its HUD)
        reg32(0x04000000) = reg32(0x04000000) & ~(static_cast<uint32_t>(std::strtoul(ha, nullptr, 0)) << 8);
    }
    if (const char *hb = std::getenv("SM64DS_HIDE_LAYERS_B")) {   // debugging: DISPCNT layer bits (0x01 BG0 .. 0x10 OBJ) off on engine B's picture
        reg32(0x04001000) = reg32(0x04001000) & ~(static_cast<uint32_t>(std::strtoul(hb, nullptr, 0)) << 8);
    }
    if (tl_pause) {
        reg32(0x04000000) = dispcnt_a0 & ~(tl_castle ? 0x200u : 0x400u);   // no TOUCH TO SELECT: BG1 in the castle, BG2 in a course
        reg32(0x04001000) = dispcnt_b & ~0x1C00u;   // no BG2, BG3 (the map), OBJ (its icons)
    } else if (tl_over) {
        reg32(0x04000000) = dispcnt_a0 & ~0x100u;   // the game over: no TOUCH TO SELECT (BG0)
        reg32(0x04001000) = dispcnt_b & ~0x1C00u;   // the buttons alone (BG0 labels, BG1 buttons)
    } else if (sm64ds_touchless && g_tl_clear_saving_frame + 2 >= g_frames) {
        reg32(0x04000000) = dispcnt_a0 & ~0x400u;   // the course clear chosen, saving: still no TOUCH TO SELECT (BG2)
    }
    // a widescreen host in the title menu program (the opening star, the logo, the menus, the
    // file boards): both screens' backgrounds carried on past their edges
    // -- and before it first runs, the boot screens (the Nintendo logo)
    static bool title_seen = false;
    title_seen |= data_ov007_0210342c != nullptr;
    // a test run warped into a level (SM64DS_WARP) never saw the title: as if it had -- left as before
    // the title, the widescreen counters were cut at the 4:3 edge in test shots, never in play
    title_seen |= g_test_warped;
    // ... nor does a VS game that never runs the title: a Download Play child (it boots into the
    // multiboot scene, 0x168) or one started in the VS lobby. Past the boot scenes is past them: a
    // VS match had menu margins on both screens -- the touch screen's edge columns stretched into
    // green bars beside the corner map, the 3D screen without play's HUD margins
    {
        extern void *gCurrentScene;   // fBase_c *: actorID at +0xc (0 the boot scene)
        if (gCurrentScene) {
            const uint16_t scene = *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(gCurrentScene) + 0xc);
            title_seen |= scene != 0 && scene != 0x168;
        }
    }
    // (and two frames after the title program ends: the window still shows its screen whole for a picture --
    //  the file select's white fade-out drawn 4:3 between black bars for one picture)
    static uint64_t ov7_seen_at = 0;
    if (data_ov007_0210342c != nullptr) ov7_seen_at = g_frames;
    const bool in_title = data_ov007_0210342c != nullptr || (ov7_seen_at && g_frames <= ov7_seen_at + 2);
    const bool wide2d = sm64ds_clip_wide && (in_title || !title_seen) && !std::getenv("SM64DS_NO_WIDE_MENUS");
    // widescreen play: engine A (the 3D screen, the HUD) has margins too -- its edge column stretched,
    // the HUD's counters drawn out into them (ntr::ppu_play_margins, ppu_hud_shift). Not in a part narrower than 16:9
    // (split screen's tall halves, a 16:10 window's quarters: rt::view_margins, this picture's own part): the host
    // shows no margins there, and counters drawn out went past the part's edge
    const bool play_now = g_meter_frame_seen() && !(gGamePaused | data_0209f20c | gVsExitScreenActive);   // (as out.play, below)
    const bool play_margins = !wide2d && rt::view_margins(play_now);
    // (SM64DS_GUEST_PPU=1: drawn here, one engine after the other, as before)
    static const bool guest_ppu = std::getenv("SM64DS_GUEST_PPU") != nullptr;
    if (!reuse2d && guest_ppu) {
        ntr::ppu_play_margins = play_margins ? 1u : 0u;
        ntr::ppu_win_lines = wipe_lines();
        ntr::ppu_render(ntr::ENGINE_A, a, &l3, true, &ta, wide2d || play_margins ? &wa : nullptr);
        ntr::ppu_render(ntr::ENGINE_B, b, nullptr, true, &tb, wide2d ? &wb : nullptr);
    } else if (!reuse2d) {
        static ntr::PpuJob job;
        auto ad = [](const void *p) { return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p)); };
        job = ntr::PpuJob{};
        job.fb[0] = ad(&a); job.fb[1] = ad(&b);
        job.layer3d[0] = ad(&l3);
        job.tiles[0] = ad(&ta); job.tiles[1] = ad(&tb);
        job.wide[0] = wide2d || play_margins ? ad(&wa) : 0; job.wide[1] = wide2d ? ad(&wb) : 0;
        job.pad = play_margins ? 1u : 0u;   // (ntr::ppu_play_margins)
        job.win_lines = ad(wipe_lines());   // (ntr::ppu_win_lines)
        job.hires = 1;
        for (int e = 0; e < 2; ++e) {
            for (int k = 0; k < 4; ++k) job.bg_ext[e][k] = ad(ntr::vram_bg_ext_pltt(e, k));
            job.obj_ext[e] = ad(ntr::vram_obj_ext_pltt(e));
        }
        for (int k = 0; k < 4; ++k) job.bank[k] = ad(ntr::vram_bank(k));
        std::memcpy(job.hud_oam, ntr::ppu_hud_oam, sizeof job.hud_oam);
        sm64ds_host_ppu(ad(&job));
    }
    reg32(0x04000000) = dispcnt_a0;
    reg32(0x04001000) = dispcnt_b;
    if (msg_hidden) { reg16(0x04000048) = winin_was; msg_sprites_back(box_hid, nbox_hid); }
    for (int i = 0; i < nhid; ++i) hid[i][0] ^= 0x0200;
    for (int i = 0; i < nvs_hid; ++i) vs_hid[i][0] ^= 0x0200;
    for (int i = 0; i < novr_hid; ++i) ovr_hid[i][0] ^= 0x0200;
    for (int i = 0; i < nmoved; ++i) moved[i][1] = static_cast<uint16_t>((moved[i][1] & ~0x1FFu) | (((moved[i][1] & 0x1FF) - 18) & 0x1FF));
    for (int i = 0; i < nstar; ++i) star_mv[i][1] = static_cast<uint16_t>((star_mv[i][1] & ~0x1FFu) | (((star_mv[i][1] & 0x1FF) - star_dx) & 0x1FF));
    const bool a_has_3d = (dispcnt_a & 0x8) && (dispcnt_a & 0x100) && ((dispcnt_a >> 16) & 3) == 1;

    size_t n = 0;
    uint64_t swaps = 0;
    const ntr::GxTriangle *t0 = ntr::gx_frame_polygons(n, &swaps);
    size_t ncut = 0;
    const ntr::GxTriangle *tc = ntr::gx_frame_cut(ncut);
    tris.clear();
    cut.clear();
    texs.clear();
    std::vector<const uint32_t *> seen;
    for (size_t i0 = 0; i0 < n + ncut; ++i0) {
        const ntr::GxTriangle *t = i0 < n ? t0 : tc;   // the drawn ones, then the cut ones
        const size_t i = i0 < n ? i0 : i0 - n;
        HiresTri h;
        for (int k = 0; k < 3; ++k) {
            const ntr::GxVertex &v = t[i].v[k];
            h.x[k] = v.x; h.y[k] = v.y; h.z[k] = v.z; h.w[k] = v.w;
            h.u[k] = v.u; h.v[k] = v.v; h.color[k] = v.color;
            h.ex[k] = v.ex; h.ey[k] = v.ey; h.ez[k] = v.ez;
            h.nx[k] = v.nx; h.ny[k] = v.ny; h.nz[k] = v.nz;
        }
        h.tex = ~0u;
        if (t[i].tex && t[i].tw > 0 && t[i].th > 0) {
            size_t j = 0;
            while (j < seen.size() && seen[j] != t[i].tex) ++j;
            if (j == seen.size()) {
                seen.push_back(t[i].tex);
                texs.push_back({static_cast<uint32_t>(reinterpret_cast<uintptr_t>(t[i].tex)),
                                static_cast<uint32_t>(t[i].tw), static_cast<uint32_t>(t[i].th),
                                static_cast<uint32_t>(t[i].tex_key), static_cast<uint32_t>(t[i].tex_key >> 32)});
            }
            h.tex = static_cast<uint32_t>(j);
        }
        h.teximage = t[i].teximage;
        h.polyattr = t[i].polyattr;
        h.ident = t[i].ident;
        h.part = t[i].part;
        h.vp = t[i].vp;
        h.dif = t[i].dif;
        h.amb = t[i].amb;
        h.emi = t[i].emi;
        (i0 < n ? tris : cut).push_back(h);
    }
    out.top = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(a_on_top ? &a : &b));
    out.bottom = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(a_on_top ? &b : &a));
    out.three_d = a_has_3d ? (a_on_top ? 0u : 1u) : 2u;
    out.alt_screen = sm64ds_gx_d3d_on() ? (a_on_top ? 0u : 1u) : 2u;
    out.frame = static_cast<uint32_t>(g_frames);
    {   // the HUD's state and groups (the 2D effects' star glow and low-health pulse)
        const bool meter = g_live_frames - g_meter_frame <= 3;
        out.hud_state = (meter ? 1u << 31 : 0u) | (gGamePaused ? 1u << 30 : 0u) | (gMeterShownHealth[0] & 15u) |
                        static_cast<uint32_t>(std::clamp(NumStars(), 0, 999)) << 4 |
                        ((g_hit_seq[std::clamp(g_view_who > 0 ? g_view_who : static_cast<int>(gLocalPlayerId), 0, 3)] & 0xFFu) << 14) |   // (the picture's player's hits)
                        ((g_got_seq[std::clamp(g_view_who > 0 ? g_view_who : static_cast<int>(gLocalPlayerId), 0, 3)] & 0xFu) << 22) |   // (... stars and keys got)
                        (g_file_select ? 1u << 26 : 0u) | (g_starsel_frame + 2 >= g_frames ? 1u << 27 : 0u);   // (the file select, the star select)
        out.hud_time = static_cast<float>(g_hud_time);
        std::memcpy(out.hud_group, g_hud_group_oam, sizeof out.hud_group);
        extern short gNumCoins[];
        extern int8_t gNumLives;
        const int who = std::clamp(g_view_who > 0 ? g_view_who : static_cast<int>(gLocalPlayerId), 0, 3);
        // (as the counters on screen show them; the game's own where none is known yet -- co-op parts: their player's)
        const int coins = g_view_who > 0 || g_hud_count[2] < 0 ? gNumCoins[who] : g_hud_count[2];
        const int lives = g_hud_count[3] < 0 ? static_cast<uint8_t>(gNumLives) : g_hud_count[3];
        out.hud_counts = static_cast<uint16_t>(coins) | static_cast<uint32_t>(lives & 0xFF) << 16;
    }
    {   // the minigames' window wipe (the 2D effects' smooth wipe edges): the shape of the table the windows show
        const int armed = sm64ds_wipe_armed();
        const uint32_t idx = data_0209f60c & 1;
        const uint32_t dA = *reinterpret_cast<volatile uint32_t *>(0x04000000u), dB = *reinterpret_cast<volatile uint32_t *>(0x04001000u);
        out.wipe = armed && g_wipe_type[idx] >= 0 ? 0x80000000u | static_cast<uint32_t>(g_wipe_type[idx] & 3) |
                   ((dA & 0x6000) ? 4u : 0u) | ((dB & 0x6000) ? 8u : 0u) : 0u;
        out.wipe_size = out.wipe ? static_cast<float>(g_wipe_interp[idx]) / 4096.0f : 0.0f;
        out.wipe_back = *reinterpret_cast<volatile uint16_t *>(0x05000000u) |
                        static_cast<uint32_t>(*reinterpret_cast<volatile uint16_t *>(0x05000400u)) << 16;
    }
    {   // Wanted!'s round window: its curtains, circles of window sprites (d_s_mg_luigi.cpp DrawCurtains: inside the poster,
        // outside black) -- the 2D's BG cut smooth round them (c2d_layer_fs; "the circle surround
        // is pixely")
        out.iris[0] = out.iris[1] = -1e4f; out.iris[2] = 96; out.iris[3] = 0;
        const uint32_t dA = *reinterpret_cast<volatile uint32_t *>(0x04000000u);
        if (((g_mg_present >> 3) & 31) + 0x168 == 0x16e && (g_mg_present & 7) >= 2 && (dA & 0x8000) && gMgScene) {
            const dScMgLuigi_c *w = reinterpret_cast<const dScMgLuigi_c *>(gMgScene);
            for (int k = 0; k < 2; ++k)
                if (w->mCurtain[k].shown) {
                    out.iris[k] = static_cast<float>(w->mCurtain[k].x >> 12);
                    out.iris[2] = static_cast<float>(w->mCurtain[k].y >> 12);
                    out.iris[3] = 63.5f;   // (the curtain's circle: 64 dots round -- half a dot in, for its steps)
                }
        }
    }
    // the slingshots' stretched band: where the game's own line (DrawAimLine) ends, for it drawn smooth (c2d_layer_fs)
    out.sling[0] = out.sling[1] = out.sling[2] = out.sling[3] = 0;
    if (const uint32_t sc = ((g_mg_present >> 3) & 31) + 0x168; (g_mg_present & 7) >= 2 && (sc == 0x170 || sc == 0x171) && gMgScene)
        sm64ds_mg_sling(gMgScene, static_cast<int>(sc), out.sling);
    {   // the message box (the 2D effects' text box shadow): window 0 of its engine, while it is the box's own window
        extern uint8_t gMsgBoxWinLeft, gMsgBoxWinTop, gMsgBoxCenterX, gMsgBoxCenterY, data_0209d698;
        const uint32_t io = data_0209d698 ? 0x04001000u : 0x04000000u;
        const uint32_t x1 = gMsgBoxWinLeft, y1 = gMsgBoxWinTop;
        const uint32_t x2 = (gMsgBoxCenterX * 2u - x1 + 1u) & 0xFFu, y2 = (gMsgBoxCenterY * 2u - y1 + 1u) & 0xFFu;
        const bool on = (*reinterpret_cast<volatile uint32_t *>(io) & 0x2000u) != 0 &&
                        *reinterpret_cast<volatile uint16_t *>(io + 0x40) == ((x1 << 8) | x2) &&
                        *reinterpret_cast<volatile uint16_t *>(io + 0x44) == ((y1 << 8) | y2) && x2 > x1 && y2 > y1;
        out.text_box = on && !(msg_hidden && !data_0209d698) ? 0x80000000u | (data_0209d698 ? 1u : 0u) : 0u;
        out.text_rect = on ? x1 | y1 << 8 | x2 << 16 | y2 << 24 : 0u;
    }
    {   // the picture's player's power-ups (the 2D effects' power-up edge tint): daPly_c's flags and timers
        extern void *gPlayers[];
        const int who = std::clamp(g_view_who > 0 ? g_view_who : static_cast<int>(gLocalPlayerId), 0, 3);
        out.power = 0;
        if (const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[who])) {
            auto u16at = [&](int o) { uint16_t v; std::memcpy(&v, pl + o, 2); return v; };
            const uint16_t pt = u16at(0x6ae), bt = u16at(0x6c0), mt = u16at(0x6c2);   // mPowerupTimer, mBalloonTimer, mMegaTimer
            const bool fire = pl[0x6f8], metal = pl[0x6f9], vanish = pl[0x6fb], balloon = pl[0x6fd], wings = pl[0x6ff], mega = pl[0x703];
            out.power = (fire ? 1u : 0u) | (metal ? 2u : 0u) | (vanish ? 4u : 0u) | (balloon ? 8u : 0u) | (wings ? 16u : 0u) | (mega ? 32u : 0u);
            const bool ending = ((metal || vanish || wings) && pt > 0 && pt < 0x3f) || (balloon && bt > 0 && bt < 0x3f) ||
                                (mega && mt > 0 && mt < 0x3f);
            if (ending) out.power |= 256u;
            if (static const bool tr = std::getenv("SM64DS_POWER_TRACE") != nullptr; tr && (g_frames % 30) < 2)
                std::fprintf(stderr, "power trace %u: %03x timers %u %u %u\n", static_cast<unsigned>(g_frames), out.power, pt, bt, mt);
        }
    }
    out.tris = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(tris.data()));
    out.tri_count = static_cast<uint32_t>(tris.size());
    out.cut = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(cut.data()));
    out.cut_count = static_cast<uint32_t>(cut.size());
    { extern int8_t gCurrentAreaId; out.area = gCurrentAreaId; }
    { extern uint8_t data_0209d660; out.talking = data_0209d660 != 0; }
    out.texs = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(texs.data()));
    out.tex_count = static_cast<uint32_t>(texs.size());
    out.bldcnt = reg16(0x04000050);
    out.bldalpha = reg16(0x04000052);
    out.bldy = reg16(0x04000054);
    out.master = reg16(0x0400006C);
    // (a part that leaves the message out leaves its darkening out too: the window's brightness effect, which past the
    //  DS's edges -- a part's margins -- has no window to keep it to the box)
    if (msg_hidden && ((out.bldcnt >> 6) & 3) >= 2) out.bldcnt &= ~0xC0u;
    // (co-op: a warp pad's fade, the picture's player's own -- coop.cpp sm64ds_coop_tele_fade)
    coop_tele_fade(std::clamp(g_view_who > 0 ? g_view_who : static_cast<int>(gLocalPlayerId), 0, 3), &out.bldcnt, &out.bldy);
    out.clear_color = reg32(0x04000350);
    out.disp3dcnt = reg16(0x04000060) | (ntr::gx_frame_wbuffer() ? 0x10000u : 0u)   // bit 16: W-buffered frame
                  | (reuse2d && !(g_view_pass && g_p1_2d_fresh) ? 0x20000u : 0u)   // bit 17: the 2D kept (native held sub-step; another player's
                                                                                   //  picture takes player 1's step's: the countdown in every part)
                  | (g_native_on ? 0x100000u | (uint32_t)g_native_sub << 18 : 0u)   // bit 20: native sub-steps; 18-19 this one
                  | (g_view_pass && reuse2d ? 0x400000u : 0u)    // bit 22: another player's picture, the 2D not composed again (the
                                                                 //  screens, tiles and margins as player 1's): the host may build it later
                  | (slot != 0 ? 0x800000u : 0u);                // bit 23: another player's picture, its 2D in its own buffers (co-op's
                                                                 //  own HUD): the host may build it later too
    if (!g_view_pass) g_p1_2d_fresh = !reuse2d;
    out.tex_generation = ntr::gx_texture_generation();
    if (static const bool tr = std::getenv("SM64DS_TEX_STALE_TRACE") != nullptr; tr) {   // (debugging: an address with other texels than this picture's renderer knows it by, as upload_textures.mm keeps them)
        static struct { uint32_t gen = 0; std::unordered_map<uint32_t, uint64_t> by; } know[4];
        auto &k = know[slot & 3];
        if (slot == 0 && g_frames % 600 == 0) std::fprintf(stderr, "textures %llu: generation %u, %zu in the picture, %zu triangles\n", (unsigned long long)g_frames, out.tex_generation, texs.size(), tris.size());
        if (k.gen != out.tex_generation) { k.by.clear(); k.gen = out.tex_generation; }
        for (const HiresTex &x : texs) {
            const uint32_t *px = reinterpret_cast<const uint32_t *>(static_cast<uintptr_t>(x.rgba));
            if (!px) continue;
            uint64_t h = 1469598103934665603ull ^ (static_cast<uint64_t>(x.w) << 32 | x.h);
            for (uint32_t i = 0; i < x.w * x.h; ++i) h = (h ^ px[i]) * 1099511628211ull;
            auto [it, fresh] = k.by.emplace(x.rgba, h);
            if (!fresh && it->second != h)
                std::fprintf(stderr, "stale %llu: picture %d, %08x %ux%u teximage %08x generation %u\n", (unsigned long long)g_frames, slot, x.rgba, x.w, x.h, x.teximage, k.gen);
        }
    }
    out.tiles_top = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(a_on_top ? &ta : &tb));
    out.tiles_bottom = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(a_on_top ? &tb : &ta));
    {   // each screen's margins: a menu's, or (play) engine A's
        const uint32_t m[2] = {wide2d || play_margins ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&wa)) : 0,
                               wide2d ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&wb)) : 0};
        out.wide_top = m[a_on_top ? 0 : 1];
        out.wide_bottom = m[a_on_top ? 1 : 0];
        out.wide_play = play_margins ? (a_on_top ? 1u : 2u) : 0u;
    }
    out.master_top = reg16(a_on_top ? 0x0400006C : 0x0400106C);
    out.master_bottom = reg16(a_on_top ? 0x0400106C : 0x0400006C);
    out.sub_bld = reg16(0x04001050) | static_cast<uint32_t>(reg16(0x04001054)) << 16;
    out.fog_color = reg32(0x04000358);
    out.fog_offset = reg16(0x0400035C);
    for (int i = 0; i < 8; ++i) out.fog_table[i] = reg32(0x04000360 + i * 4);
    ntr::gx_frame_lights(out.lights);
    ntr::gx_frame_proj(out.proj);
    for (int k = 0; k < 12; ++k) out.view[k] = data_0209b3ec[k] / 4096.0f;
    out.cam_turn = g_cam_turned;   // (the DS-exact camera's lead)
    out.cam_pitch = g_cam_pitched;
    // (... which turns the picture only where the stick turns the camera: in a cannon it turned the picture a step's
    // worth and eased back, the scope's ring with it)
    {   // the cannon's scope up for this picture's player (game_vs_view sets each pass's own)
        extern uint8_t data_0209f274;
        out.scope = data_0209f274 != 0 ? 1u : 0u;
        // (debugging: the main screen's sprites near the middle while the scope is up -- place, palette and its colours)
        if (static const bool tr = std::getenv("SM64DS_SCOPE_TRACE") != nullptr; tr && out.scope && g_frames % 30 == 0) {
            const volatile uint16_t *oam = reinterpret_cast<const volatile uint16_t *>(static_cast<uintptr_t>(0x07000000u));
            for (int n = 0; n < 128; ++n) {
                const uint16_t a0 = oam[n * 4], a1 = oam[n * 4 + 1], a2 = oam[n * 4 + 2];
                if (!(a0 & 0x100) && (a0 & 0x200)) continue;   // (disabled)
                const int y = a0 & 0xff, x = a1 & 0x1ff, pal = a2 >> 12;
                if (x < 80 || x > 176 || y < 48 || y > 144) continue;
                const volatile uint16_t *pp = reinterpret_cast<const volatile uint16_t *>(static_cast<uintptr_t>(0x05000200u + pal * 0x20u));
                std::fprintf(stderr, "scope %llu: who %d oam %d at %d,%d pal %d 8bpp %d colours %04x %04x %04x %04x\n", (unsigned long long)g_frames,
                             gLocalPlayerId, n, x, y, pal, (a0 >> 13) & 1, pp[1], pp[2], pp[3], pp[4]);
            }
        }
    }
    if (static const bool tr = std::getenv("SM64DS_OBJPAL_TRACE") != nullptr; tr && g_frames % 30 == 0) {   // (debugging: which OBJ palettes the main screen's sprites use)
        const volatile uint16_t *oam = reinterpret_cast<const volatile uint16_t *>(static_cast<uintptr_t>(0x07000000u));
        unsigned mask = 0;
        for (int n = 0; n < 128; ++n) {
            const uint16_t a0 = oam[n * 4], a2 = oam[n * 4 + 2];
            if (!(a0 & 0x100) && (a0 & 0x200)) continue;
            if (!((a0 >> 13) & 1)) mask |= 1u << (a2 >> 12);
        }
        std::fprintf(stderr, "objpal %llu: who %d scope %u mask %04x\n", (unsigned long long)g_frames, gLocalPlayerId, out.scope, mask);
    }
    out.cam_stick = g_meter_frame_seen() && !(gGamePaused | data_0209f20c | gVsExitScreenActive) && !g_in_painting_k[gLocalPlayerId & 3] && !cam_scene(gCamera) &&
                    !cam_player_in_cannon() && !cam_player_looking();   // (the look: its own turn, from the stick in the game's input)
    for (int k = 0; k < 3; ++k) out.cam_at[k] = g_cam_at[k] / 32768.0f;
    out.cam_at[3] = g_cam_at_ok ? 1.0f : 0.0f;
    {   // where the players stand, for the host's grass (they part it); the view works in game units / 8
        // -- this screen's player first: the host's "player one" (the occluder fade, footprints, the look)
        extern void *gPlayers[];
        for (int i = 0; i < 4; ++i) {
            const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[(i + gLocalPlayerId) & 3]);
            const int32_t *pp = pl ? reinterpret_cast<const int32_t *>(pl + 0x5c) : nullptr;
            for (int k = 0; k < 3; ++k) out.players[i][k] = pp ? pp[k] / 32768.0f : 0.0f;
            // 2: in the water (daPly_c::mIsUnderwater); 3: sliding on the belly or seat (its animations)
            out.players[i][3] = !pp ? 0.0f : pl[0x706] ? 2.0f
                              : (_ZN7daPly_c6IsAnimEj(const_cast<uint8_t *>(pl), 0x40) || _ZN7daPly_c6IsAnimEj(const_cast<uint8_t *>(pl), 0x41) ||
                                 _ZN7daPly_c6IsAnimEj(const_cast<uint8_t *>(pl), 0x43)) ? 3.0f : 1.0f;
        }
        for (int i = 0; i < 4; ++i) out.coop_pie[i] = gLocalPlayerId < 4 ? g_pies[gLocalPlayerId][i] : 0;
        out.coop_bubble = 0;
        for (int i = 0; i < 4; ++i) if (sm64ds_coop_bubble((i + gLocalPlayerId) & 3)) out.coop_bubble |= 1u << i;
        for (int i = 0; i < 4; ++i) if (sm64ds_battle_shield((i + gLocalPlayerId) & 3)) out.coop_bubble |= 0x100u << i;   // (VS Battle: floating back in, in a bubble)
        out.water[0] = g_uwv_steps > 0 && g_frames - g_uw_at < 8 ? 1.0f : 0.0f;   // (the drawn camera: uw_view_track; sm64ds_cam_clear keeps the rest every game step)
        out.water[1] = g_uw_have ? g_uw_surf / 32768.0f : -1e9f;
        out.water[2] = gPlayers[gLocalPlayerId] && static_cast<const uint8_t *>(gPlayers[gLocalPlayerId])[0x706] ? 1.0f : 0.0f;
        out.water[3] = static_cast<float>(g_uwv_steps * 2);   // (60 Hz frames)
        // Player one through a painting's face (jumping into a course): behind its plane, within its frame --
        // the painting's own test (daPicGate_c::HitTest: the player in the gate's space, mInvMtx 0x104, the
        // picture's size from param1's nibbles, the margins it allows). The renderer's occluder fade must not
        // thin the painting then: it hid him as the DS does, and the fade showed him through a hole in it.
        out.in_painting = 0;
        // through its face: in front of it (within its frame) one frame, behind it the next -- the painting's
        // own test (HitTest's straddle). Then held while he stays just behind that painting. (Behind a
        // painting's plane alone was most of the lobby: the Modern camera was off there)
        // (each player's own: split screen runs this once a part, gLocalPlayerId that part's player -- one shared state had
        //  player 2's pass write Yoshi's z over Mario's every frame, his crossing never seen, the Modern camera never held:
        // it kept going down as he went in)
        const int me = gLocalPlayerId & 3;
        static const dActor_c *went_in_k[4] = {};
        static std::unordered_map<const void *, int64_t> last_z_k[4];   // each painting's: his gate-space z last frame
        static uint32_t lz_sub = ~0u;
        if (lz_sub != gCurrentSublevel) { for (int q = 0; q < 4; ++q) { last_z_k[q].clear(); went_in_k[q] = nullptr; } lz_sub = gCurrentSublevel; }
        const dActor_c *&went_in = went_in_k[me];
        std::unordered_map<const void *, int64_t> &last_z = last_z_k[me];
        bool held = false;
        if (const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId])) {
            const int32_t *pp = reinterpret_cast<const int32_t *>(pl + 0x5c);
            const int64_t v[3] = {pp[0] >> 3, pp[1] >> 3, pp[2] >> 3};
            for (const dActor_c *g = dActor_c::FindWithActorID(307, nullptr); g; g = dActor_c::FindWithActorID(307, const_cast<dActor_c *>(g))) {
                const uint8_t *ga = reinterpret_cast<const uint8_t *>(g);
                const int32_t *m = reinterpret_cast<const int32_t *>(ga + 0x104);
                int64_t o[3];
                for (int k = 0; k < 3; ++k) o[k] = ((v[0] * m[k] + v[1] * m[3 + k] + v[2] * m[6 + k]) >> 12) + m[9 + k];
                const uint32_t param = *reinterpret_cast<const uint32_t *>(ga + 8);
                const int64_t x = o[0] << 3, y = o[1] << 3;
                const int64_t wx = ((param & 0xf) + 1) * 0x64000LL, wy = (((param >> 4) & 0xf) + 1) * 0x64000LL;
                const bool in_frame = x >= -0x46000 && x <= wx + 0x46000 && y >= -0xc8000 && y <= wy + 0xc8000;
                const auto it = last_z.find(g);
                const bool crossed = it != last_z.end() && it->second > 0 && o[2] <= 0 && in_frame;
                last_z[g] = o[2];
                if (crossed) went_in = g;
                if (g == went_in) {
                    if (o[2] < 0) held = true;   // (behind it, wherever he falls inside: he drops out below the frame)
                    else went_in = nullptr;
                }
            }
        } else went_in = nullptr;
        out.in_painting = held ? 1 : 0;
        g_in_painting_k[me] = held;   // (each player's own camera held: split screen, one pass a part)
        // The silhouette through walls is off while a player is going into or coming out of a painting (a dark
        // figure jumped through and down behind the painting, and popped out of it after a star): the game means him
        // hidden there. Any player within a painting's frame (its own margins, and further below: he drops inside)
        // from just in front of its face (his body crosses before his middle) to well behind it.
        out.sil_off = held ? 1 : 0;
        out.cam_scene = cam_scene(gCamera) ? 1 : 0;
        for (int p = 0; p < 4 && !out.sil_off; ++p) {
            const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[p]);
            if (!pl) continue;
            const int32_t *pp = reinterpret_cast<const int32_t *>(pl + 0x5c);
            const int64_t v[3] = {pp[0] >> 3, pp[1] >> 3, pp[2] >> 3};
            for (const dActor_c *g = dActor_c::FindWithActorID(307, nullptr); g && !out.sil_off; g = dActor_c::FindWithActorID(307, const_cast<dActor_c *>(g))) {
                const uint8_t *ga = reinterpret_cast<const uint8_t *>(g);
                const int32_t *m = reinterpret_cast<const int32_t *>(ga + 0x104);
                int64_t o[3];
                for (int k = 0; k < 3; ++k) o[k] = ((v[0] * m[k] + v[1] * m[3 + k] + v[2] * m[6 + k]) >> 12) + m[9 + k];
                const uint32_t param = *reinterpret_cast<const uint32_t *>(ga + 8);
                const int64_t x = o[0] << 3, y = o[1] << 3;   // (fx32 game units; o[2] is in 1/512 units)
                const int64_t wx = ((param & 0xf) + 1) * 0x64000LL, wy = (((param >> 4) & 0xf) + 1) * 0x64000LL;
                if (x >= -0x46000 && x <= wx + 0x46000 && y >= -0x3e8000 && y <= wy + 0xc8000 && o[2] <= 80 * 512 && o[2] >= -800 * 512)
                    out.sil_off = 1;
            }
        }
        static const bool pt_trace = std::getenv("SM64DS_PAINT_TRACE") != nullptr;   // debugging
        if (pt_trace && gPlayers[gLocalPlayerId]) {
            const int32_t *pp = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]) + 0x5c);
            if (const dActor_c *g = dActor_c::FindWithActorID(307, nullptr)) {
                const uint8_t *ga = reinterpret_cast<const uint8_t *>(g);
                const int32_t *m = reinterpret_cast<const int32_t *>(ga + 0x104);
                const int64_t v[3] = {pp[0] >> 3, pp[1] >> 3, pp[2] >> 3};
                int64_t o[3];
                for (int k = 0; k < 3; ++k) o[k] = ((v[0] * m[k] + v[1] * m[3 + k] + v[2] * m[6 + k]) >> 12) + m[9 + k];
                std::fprintf(stderr, "painting %u: in %u gate %lld %lld %lld param %08x\n", (unsigned)g_frames, out.in_painting, (long long)(o[0] << 3), (long long)(o[1] << 3), (long long)o[2],
                             *reinterpret_cast<const uint32_t *>(ga + 8));
            }
        }
        // and the other actors that are moving (enemies walking, a Chain Chomp
        // lunging): props that stand still are left out, so grass is not flattened
        // round every sign and tree. Nearest the first player first, 24 at most.
        static std::unordered_map<uint32_t, std::array<int32_t, 3>> last;
        std::unordered_map<uint32_t, std::array<int32_t, 3>> now;
        struct M { float d; float p[4]; };
        std::vector<M> ms;
        const int32_t *p0 = gPlayers[gLocalPlayerId] ? reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]) + 0x5c) : nullptr;
        int guard = 0;
        for (dActor_c *a = dActor_c::Next(nullptr); a && guard < 2048; a = dActor_c::Next(a), ++guard) {
            const uint8_t *ab = reinterpret_cast<const uint8_t *>(a);
            const uint32_t id = *reinterpret_cast<const uint32_t *>(ab + 4);
            bool player = false;
            for (int i = 0; i < 4; ++i) player |= gPlayers[i] == a;
            if (player) continue;
            const int32_t *ap = reinterpret_cast<const int32_t *>(ab + 0x5c);
            now[id] = {ap[0], ap[1], ap[2]};
            auto l = last.find(id);
            if (l == last.end() || (std::abs(l->second[0] - ap[0]) < 0x800 && std::abs(l->second[2] - ap[2]) < 0x800)) continue;   // still (under half a unit)
            M m;
            for (int k = 0; k < 3; ++k) m.p[k] = ap[k] / 32768.0f;
            // w: its unique id (23 bits), bit 23 a penguin's (they leave webbed prints in the snow)
            static std::unordered_map<unsigned, bool> penguin_type;
            const unsigned aid = *reinterpret_cast<const uint16_t *>(ab + 0xc);
            auto pt = penguin_type.find(aid);
            if (pt == penguin_type.end()) {
                extern int ACTOR_DEBUG_NAMES[];
                const char *nm = aid < 0x188 ? reinterpret_cast<const char *>(static_cast<uintptr_t>(ACTOR_DEBUG_NAMES[aid])) : nullptr;
                pt = penguin_type.emplace(aid, nm && std::strstr(nm, "PENGUIN") != nullptr).first;
            }
            m.p[3] = (float)((id & 0x7FFFFF) | (pt->second ? 0x800000u : 0u));
            m.d = p0 ? std::hypot((float)(ap[0] - p0[0]), (float)(ap[2] - p0[2])) : 0;
            ms.push_back(m);
        }
        last.swap(now);
        {   // and the nearest actors whatever they do (characters settle into snow and sand standing
            // still too): not coins, not the players
            struct C { float d; float p[4]; };
            std::vector<C> cs;
            int g2 = 0;
            for (dActor_c *a = dActor_c::Next(nullptr); a && g2 < 2048; a = dActor_c::Next(a), ++g2) {
                const uint8_t *ab = reinterpret_cast<const uint8_t *>(a);
                bool player = false;
                for (int i = 0; i < 4; ++i) player |= gPlayers[i] == a;
                if (player) continue;
                static std::unordered_map<unsigned, bool> skip_type;
                const unsigned aid = *reinterpret_cast<const uint16_t *>(ab + 0xc);
                auto st = skip_type.find(aid);
                if (st == skip_type.end()) {
                    extern int ACTOR_DEBUG_NAMES[];
                    const char *nm = aid < 0x188 ? reinterpret_cast<const char *>(static_cast<uintptr_t>(ACTOR_DEBUG_NAMES[aid])) : nullptr;
                    st = skip_type.emplace(aid, !nm || std::strstr(nm, "COIN") || std::strstr(nm, "STAR") || std::strstr(nm, "TREE")).first;
                }
                if (st->second) continue;
                const int32_t *ap = reinterpret_cast<const int32_t *>(ab + 0x5c);
                C c;
                for (int k = 0; k < 3; ++k) c.p[k] = ap[k] / 32768.0f;
                c.p[3] = (float)(*reinterpret_cast<const uint32_t *>(ab + 4) & 0x7FFFFF);
                c.d = p0 ? std::hypot((float)(ap[0] - p0[0]), (float)(ap[2] - p0[2])) : 0;
                if (c.d < 4000.0f * 4096 && c.p[3] != 0) cs.push_back(c);
            }
            std::sort(cs.begin(), cs.end(), [](const C &x, const C &y) { return x.d < y.d; });
            for (int i = 0; i < 16; ++i)
                for (int k = 0; k < 4; ++k) out.chars[i][k] = i < (int)cs.size() ? cs[i].p[k] : 0.0f;
        }
        std::sort(ms.begin(), ms.end(), [](const M &x, const M &y) { return x.d < y.d; });
        for (int i = 0; i < 24; ++i)
            for (int k = 0; k < 4; ++k) out.movers[i][k] = i < (int)ms.size() ? ms[i].p[k] : 0.0f;
    }
    out.swaps = static_cast<uint32_t>(swaps);
    out.sublevel = static_cast<uint32_t>(g_stage_gone ? -1 : static_cast<int32_t>(gCurrentSublevel));
    out.text = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_text));
    out.text_count = 48;
    {   // in play: the HUD (dMeter_c::Render, sm64ds_hud_mark) drew lately, and no pause, course-clear or VS-exit screen
        out.play = g_meter_frame_seen() && !(gGamePaused | data_0209f20c | gVsExitScreenActive);
        out.cannon = cam_player_in_cannon();   // (aiming one or shot out of it: no depth of field there)
        extern void *gPlayers[];
        for (int i = 0; i < 4; ++i)   // bits 8-11: players[i] (this screen's first, as players[]) flying from a cannon
            if (void *pl = gPlayers[(i + gLocalPlayerId) & 3]; pl && _ZN7daPly_c22IsBeingShotOutOfCannonEv(pl)) out.cannon |= 1u << (8 + i);
    }
    if (std::getenv("SM64DS_CUT_TRACE")) {   // debugging: cutscene script, play, pause, course clear as they change
        static uint32_t last = ~0u;
        const uint32_t now = (gRunningKuppaScript ? 1u : 0u) | (out.play ? 2u : 0u) | (gGamePaused ? 4u : 0u) |
                             (data_0209f20c ? 8u : 0u) | (static_cast<uint32_t>(gCurrentSublevel) & 0xFF) << 8;
        if (now != last) std::fprintf(stderr, "cut %llu: kuppa %d play %d paused %d clear %d sublevel %d\n",
                                      (unsigned long long)g_frames, now & 1, (now >> 1) & 1, (now >> 2) & 1, (now >> 3) & 1, now >> 8);
        last = now;
    }
    out.tl_pause = tl_clear ? 3 : tl_pause ? (g_tl_pause_vs ? 5 : tl_castle ? 2 : 1) : tl_over ? 4 : 0;
    out.cutscene = gRunningKuppaScript && !gGamePaused;
    out.menu_input = g_menu_input_frame + 4 >= g_frames;
    out.tl_lr = sm64ds_touchless && g_tl_char_frame + 2 >= g_frames ? g_tl_char_lr | 1u << 24
              : sm64ds_touchless && g_tl_pause_lr_frame + 2 >= g_frames && gGamePaused ? (46u | 210u << 8 | 96u << 16 | 1u << 24)   // inside the panel by its arrows
              : 0;
    out.mg = g_mg_present;
    out.scene = gCurrentScene ? *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(gCurrentScene) + 0xc) : 0;
    out.mg_box = g_mg_box;
    out.mg_press = g_mg_press_at + 1 >= g_frames ? g_mg_press : 0;
    std::memcpy(out.obj_group, g_obj_group, sizeof out.obj_group);
    out.mg_gap = static_cast<uint32_t>(sm64ds_gap_rows);
    for (int k = 0; k < 2; ++k) out.mg_gap_open[k] = rt::mg_gap_open(k != 0);
    mg_trace(out);
    out.mg_line = g_mg_line;
    out.title_start = g_title_start ? 1u : 0u;
    out.menu_screen = g_menu_screen >= 0 ? g_menu_screen : sm64ds_touchless && g_tl_bottom_frame + 2 >= g_frames ? 1 : -1;
    {   // Touchless mode's button hints: the page up, for the host's strip (VS: the host's own screens have theirs)
        uint32_t h = 0;
        if (sm64ds_touchless && gGameMode != 1) {
            if (g_title_hint) h = static_cast<uint32_t>(g_title_hint);
            else if (g_starsel_frame + 2 >= g_frames) h = 4;
            else if (out.tl_pause == 1 || out.tl_pause == 2) h = 5;
            else if (out.tl_pause == 3) h = g_tl_clear_quit ? 6 : 7;
            else if (out.tl_pause == 4) h = 7;   // (two buttons side by side: Choose, Select)
            else if (out.menu_input) h = 8;
        }
        if (sm64ds_touchless && gGamePaused && g_tl_bare_frame + 2 >= g_frames) h = 17;   // (the bare pause: Continue)
        if (sm64ds_touchless && out.tl_pause == 5) h = 5;   // (VS's pause, as the adventure's: Choose, Continue, Select)
        if (sm64ds_touchless && (g_mg_present & 0x100)) {   // the minigame select
            const uint16_t sc = gCurrentScene ? *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(gCurrentScene) + 0xc) : 0;
            if (sc == 5) h = 16;   // (Game, Character, Page, Back, Select: the select only -- in a game the bar would shrink the picture as it came and went)
        }
        out.hints = h;
    }
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&out));
}

// A picture of the 2D on its own, for the host to put where it likes (co-op's message, its counters): its buffers, both
// engines drawn into them as their registers stand, and what the host needs to know of them
struct Own2D { ntr::Framebuffer a, b, l3; ntr::TileRefs ta, tb; };
static void own_2d_draw(Own2D &m) {
    static const bool guest_ppu = std::getenv("SM64DS_GUEST_PPU") != nullptr;
    if (guest_ppu) {
        ntr::ppu_play_margins = 0;
        ntr::ppu_win_lines = nullptr;
        ntr::ppu_render(ntr::ENGINE_A, m.a, &m.l3, true, &m.ta, nullptr);
        ntr::ppu_render(ntr::ENGINE_B, m.b, nullptr, true, &m.tb, nullptr);
    } else {
        static ntr::PpuJob job;
        auto ad = [](const void *p) { return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p)); };
        job = ntr::PpuJob{};
        job.fb[0] = ad(&m.a); job.fb[1] = ad(&m.b);
        job.layer3d[0] = ad(&m.l3);
        job.tiles[0] = ad(&m.ta); job.tiles[1] = ad(&m.tb);
        job.hires = 1;
        for (int e = 0; e < 2; ++e) {
            for (int k = 0; k < 4; ++k) job.bg_ext[e][k] = ad(ntr::vram_bg_ext_pltt(e, k));
            job.obj_ext[e] = ad(ntr::vram_obj_ext_pltt(e));
        }
        for (int k = 0; k < 4; ++k) job.bank[k] = ad(ntr::vram_bank(k));
        sm64ds_host_ppu(ad(&job));
    }
}
static void own_2d_present(Own2D &m, HiresPresent &mo) {
    const bool a_on_top = reg16(0x04000304) & 0x8000;
    mo = HiresPresent{};
    mo.top = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(a_on_top ? &m.a : &m.b));
    mo.bottom = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(a_on_top ? &m.b : &m.a));
    mo.tiles_top = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(a_on_top ? &m.ta : &m.tb));
    mo.tiles_bottom = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(a_on_top ? &m.tb : &m.ta));
    mo.three_d = 2;   // (no 3D: the 2D alone)
    mo.alt_screen = 2;
    mo.frame = static_cast<uint32_t>(g_frames);
    mo.bldcnt = reg16(0x04000050);
    mo.bldalpha = reg16(0x04000052);
    mo.bldy = reg16(0x04000054);
    mo.master = reg16(0x0400006C);
    mo.master_top = reg16(a_on_top ? 0x0400006C : 0x0400106C);
    mo.master_bottom = reg16(a_on_top ? 0x0400106C : 0x0400006C);
    mo.tex_generation = ntr::gx_texture_generation();
    mo.sublevel = static_cast<uint32_t>(static_cast<int32_t>(gCurrentSublevel));
    mo.menu_screen = -1;
    mo.sprite_ovr_screen = a_on_top ? 1 : 0;
}
// The space between the two screens of a minigame played over both (rt/mg_gap.cpp), two pictures: field 0, its rows (the
// first ones of the touch screen's picture) -- every sprite there, and the backgrounds in a game that has its own there
// (mg_gap 1; 3 the same, the top screen's its picture; 2: none, the sprites alone); field 1, the two screens' scenery as they show it, no sprites, for the others:
// the host carries it on into the space. 0: none now
extern "C" int sm64ds_gap_field(int on);   // (mg_gap_games.cpp: each game's scenery made whole there, and put back)
extern "C" int sm64ds_gap_scenery(int on);
extern "C" uint32_t sm64ds_gap_drawn();
extern "C" int sm64ds_gap_city(int on);
static uint32_t scene_id() { return gCurrentScene ? *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(gCurrentScene) + 0xc) : 0; }
static void gap_dump(const char *what, const Own2D &m) {   // debugging, SM64DS_GAP_DUMP="folder/name": both engines' pictures
    static const char *d = std::getenv("SM64DS_GAP_DUMP");
    if (!d || g_frames % 200) return;
    for (int e = 0; e < 2; ++e) {
        char path[512];
        std::snprintf(path, sizeof path, "%s_%05u_%s%s.bmp", d, static_cast<unsigned>(g_frames), what, e ? "B" : "A");
        ntr::ppu_write_bmp(path, e ? m.b : m.a);
    }
}
EXPORT("game_mg_gap_view") uint32_t game_mg_gap_view(uint32_t field) {   // (0 its sprites, 1 the scenery it carries on, 2 the sprites taken)
    if (field == 2) { rt::mg_gap_taken(); return 0; }
    if (!sm64ds_gap_rows) return 0;
    static Own2D *m[2] = {};
    static HiresPresent mo[2];
    static uint32_t group[2][128][2];
    const int k = field ? 1 : 0;
    if (!m[k]) m[k] = static_cast<Own2D *>(std::calloc(1, sizeof(Own2D)));
    const uint32_t da = reg32(0x04000000), db = reg32(0x04001000);
    const uint16_t ba = reg16(0x04000050), bb = reg16(0x04001050);
    int own = 0, city = -1;
    if (field) {   // (no sprites, no 3D)
        own = sm64ds_gap_scenery(1);
        city = sm64ds_gap_city(1);
        reg32(0x04000000) = da & ~(0x1000u | (da & 8 ? 0x108u : 0u));
        reg32(0x04001000) = db & ~0x1000u;
        for (const uint32_t a : {0x04000000u, 0x04001000u}) reg32(a) = reg32(a) & ~sm64ds_gap_drawn();
        if (wipe_lines()) for (const uint32_t a : {0x04000000u, 0x04001000u}) reg32(a) = reg32(a) & ~0xE000u;   // (all of it: mg_gap_open)
    } else {
        rt::mg_gap_load(group);
        own = sm64ds_gap_field(1);
        const uint32_t drawn = sm64ds_gap_drawn();
        // (the scenery it lies over is another picture: what is blended with a background is, here, with the backdrop)
        if (!own) for (const uint32_t a : {0x04000050u, 0x04001050u}) reg16(a) = static_cast<uint16_t>(reg16(a) | 0x2000);
        if (!own) for (const uint32_t a : {0x04000000u, 0x04001000u}) reg32(a) = reg32(a) & ~(drawn == 0x100u && scene_id() != 0x178 && a != 0x04000000u ? 0xE00u : 0xF00u);   // (Slides' ropes)
        else if (da & 8) reg32(0x04000000) = reg32(0x04000000) & ~0x108u;   // (its 3D goes there by itself: mg_gap.mm gap3D)
        if (own) reg32(0x04000000) = reg32(0x04000000) & ~drawn;
    }
    own_2d_draw(*m[k]);
    if (field) {
        sm64ds_gap_scenery(0);
        sm64ds_gap_city(0);
        reg32(0x04000000) = da;
        reg32(0x04001000) = db;
    } else {
        sm64ds_gap_field(0);
        reg16(0x04000050) = ba;
        reg16(0x04001050) = bb;
        reg32(0x04000000) = da;
        reg32(0x04001000) = db;
    }
    own_2d_present(*m[k], mo[k]);
    if (!field) {
        rt::mg_gap_restore();
        std::memcpy(mo[k].obj_group, group, sizeof mo[k].obj_group);
    }
    mo[k].mg_gap = field ? (own ? 4 : 2) : own == 1 ? 1 : own ? 3 : 2;   // (4: Pinball's board, the space's own rows in it)
    if (city >= 0) mo[k].mg_gap = 5u | static_cast<uint32_t>(city) << 8;   // (5: the city's top screen, taken 16 rows on)
    if (sm64ds_gx_d3d_on()) mo[k].alt_screen = reg16(0x04000304) & 0x8000 ? 0u : 1u;   // (the 3D games: only this turn's screen is there)
    mo[k].scene = scene_id();
    mo[k].mg = g_mg_present & 0xFFu;   // (the game's number: its own art and its 3D figures)
    gap_dump(field ? "field" : "", *m[k]);
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&mo[k]));
}
// Co-op's message drawn on its own over the split window (coop.cpp coop_msg_overlay): its picture alone --
// engine A's message layer (BG3, inside the box's window) and the box's own sprites (the next-page arrow, a choice's
// cursor), the rest of the screen its backdrop (the host draws it see-through) -- for the host to draw once, full size,
// across the whole window (split.mm drawCoopMsg), the box's darkening its own from bldcnt, bldy and text_rect. In buffers
// of its own (the parts keep theirs; made on first use); every part's own picture leaves the box out (msg_hidden). 0: none
EXPORT("game_coop_msg_view") uint32_t game_coop_msg_view() {
    if (!coop_msg_overlay()) return 0;
    static Own2D *m = nullptr;
    if (!m) m = static_cast<Own2D *>(std::calloc(1, sizeof(Own2D)));
    static HiresPresent mo;
    const uint32_t da = reg32(0x04000000), db = reg32(0x04001000);
    const bool a_on_top = reg16(0x04000304) & 0x8000;
    reg32(0x04000000) = (da & ~0x1F08u) | 0x1800u;   // (BG3 and the sprites: no 3D, no HUD backgrounds)
    reg32(0x04001000) = db & ~0x1F00u;               // (the other screen: nothing)
    static MsgHid hid[128];
    const int nh = msg_sprites_hide(false, hid, 128);   // (the sprites off the box: the HUD's)
    // (its backdrop black: the picture is drawn see-through where only the backdrop is, and the level's colour -- BoB's
    //  green -- showed as a thin line round the text where the 2D's smoothing met it; black is lost in the dark box)
    volatile uint16_t &back = *reinterpret_cast<volatile uint16_t *>(0x05000000u);
    const uint16_t back_was = back;
    back = 0;
    own_2d_draw(*m);
    msg_sprites_back(hid, nh);
    back = back_was;
    reg32(0x04000000) = da;
    reg32(0x04001000) = db;
    own_2d_present(*m, mo);
    mo.text = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_text));   // (its sharp text)
    mo.text_count = 48;
    mo.menu_screen = -1;
    mo.talking = 1;
    mo.sprite_ovr_screen = a_on_top ? 1 : 0;
    if (da & 0x2000) {   // the box: window 0 as the game has it this frame (opening, closing: its size)
        const uint16_t h = reg16(0x04000040), v = reg16(0x04000044);
        mo.text_box = 0x80000000u | coop_msg_place();
        mo.text_rect = static_cast<uint32_t>(h >> 8) | static_cast<uint32_t>(v >> 8) << 8 | static_cast<uint32_t>(h & 0xFF) << 16 | static_cast<uint32_t>(v & 0xFF) << 24;
    }
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&mo));
}

// Co-op, split screen: the team's counters and the players' lives in the game's own icons and digits, as one player's and
// the shared picture's are (dMeter_c's) -- on a sheet of their own, each in a cell the host puts at its part's corner or on
// the line (split.mm CoopHud). Cells: players 1-4's lives down the left, the stars, coins, red coins and silver stars down
// the right (core/layout kCoopHudCell). 0: no counters now. The host asks again only when what they say changes.
// The sheet's colours stay in the sprites' palettes till the host has taken it (game_coop_hud_taken): it looks its sharp
// icons up, and paints them, from the palettes themselves
static uint16_t g_hud_pal_was[256];
static bool g_hud_pal_out;
EXPORT("game_coop_hud_taken") void game_coop_hud_taken() {
    if (!g_hud_pal_out) return;
    g_hud_pal_out = false;
    std::memcpy(reinterpret_cast<void *>(static_cast<uintptr_t>(0x05000200u)), g_hud_pal_was, sizeof g_hud_pal_was);
}
struct OamAttr { uint16_t a0, a1, a2, last; };   // (include/OamAttr.h: last 0xffff ends a list)
extern "C" OamAttr *_ZN3OAM10LIFE_ICONSE[], *_ZN3OAM7NUMBERSE[];
extern "C" OamAttr _ZN3OAM5TIMESE[], _ZN3OAM10POWER_STARE[], _ZN3OAM4COINE[], _ZN3OAM8RED_COINE[], data_ov001_020abac8[];
EXPORT("game_coop_row") uint32_t game_coop_row(uint32_t k);
EXPORT("game_coop_team") uint32_t game_coop_team(void);
extern "C" int sm64ds_coop_head_dx(int chr);
EXPORT("game_coop_hud_view") uint32_t game_coop_hud_view() {
    const uint32_t team = game_coop_team();
    if (!(team >> 31)) return 0;
    static Own2D *m = nullptr;
    if (!m) m = static_cast<Own2D *>(std::calloc(1, sizeof(Own2D)));
    static HiresPresent mo;
    uint16_t *const oam = reinterpret_cast<uint16_t *>(static_cast<uintptr_t>(0x07000000u));
    uint16_t *const pal = reinterpret_cast<uint16_t *>(static_cast<uintptr_t>(0x05000200u));
    static uint16_t oam_was[512];
    std::memcpy(oam_was, oam, sizeof oam_was);
    game_coop_hud_taken();
    std::memcpy(g_hud_pal_was, pal, sizeof g_hud_pal_was);
    g_hud_pal_out = true;
    for (int i = 0; i < 128; ++i) oam[4 * i] = 0x0200;   // (hidden)
    int n = 0;
    auto put = [&](const OamAttr *t, int x, int y, int palette = -1) {
        for (; n < 128; ++t) {
            const int tx = (t->a1 & 0x1FF) >= 256 ? (t->a1 & 0x1FF) - 512 : (t->a1 & 0x1FF), ty = static_cast<int8_t>(t->a0 & 0xFF);
            oam[4 * n] = static_cast<uint16_t>((t->a0 & 0xFF00) | ((ty + y) & 0xFF));
            oam[4 * n + 1] = static_cast<uint16_t>((t->a1 & 0xFE00) | ((tx + x) & 0x1FF));
            oam[4 * n + 2] = palette < 0 ? t->a2 : static_cast<uint16_t>((t->a2 & 0x0FFF) | palette << 12);
            ++n;
            if (t->last == 0xffff) return;
        }
    };
    // (as dMeter_c: the x 16 past the icon's middle, the first digit 9 past the x -- 8 on a lives row -- and 9 a digit)
    auto count = [&](int v, int x, int y, int first) {
        put(_ZN3OAM5TIMESE, x + 16, y);
        char d[8];
        std::snprintf(d, sizeof d, "%d", v);
        for (int i = 0; d[i]; ++i) put(_ZN3OAM7NUMBERSE[d[i] - '0'], x + 16 + first + 9 * i, y - 8);
    };
    constexpr int kX[2] = {16, 144}, kY = 16, kPitch = 32;   // (the cells' icons' middles: core/layout kCoopHudCell)
    static const int kSpare[4] = {13, 9, 12, 15};            // (a Yoshi's head in their colour: sm64ds_coop_life_row's palettes)
    for (int k = 0; k < 4; ++k) {
        const uint32_t row = game_coop_row(static_cast<uint32_t>(k));
        if (!(row >> 31)) continue;
        const int chr = static_cast<int>(row >> 12 & 3), y = kY + kPitch * k;
        if (chr == 3) rt::coop_yoshi_life_pal(0x05000200u + kSpare[k] * 0x20u, rt::g_vs_col[k]);
        put(_ZN3OAM10LIFE_ICONSE[chr], kX[0] + sm64ds_coop_head_dx(chr), y, chr == 3 ? kSpare[k] : -1);
        count(static_cast<int>(row & 0xFF), kX[0], y, 8);
    }
    const int red = static_cast<int>(team >> 20 & 15), silver = static_cast<int>(team >> 24 & 15);
    put(_ZN3OAM10POWER_STARE, kX[1], kY);
    count(static_cast<int>(team & 0x3FF), kX[1], kY, 9);
    put(_ZN3OAM4COINE, kX[1], kY + kPitch - 8);
    count(static_cast<int>(team >> 10 & 0x3FF), kX[1], kY + kPitch, 9);
    if (red) put(_ZN3OAM8RED_COINE, kX[1], kY + 2 * kPitch);   // (one of each: the host puts as many side by side as are got)
    if (silver) put(data_ov001_020abac8, kX[1], kY + 3 * kPitch);
    // engine A's sprites alone, no window, blend or fade: the host's own fade is on what it draws
    const uint32_t da = reg32(0x04000000), db = reg32(0x04001000);
    const uint16_t bld = reg16(0x04000050), ma = reg16(0x0400006C), mb = reg16(0x0400106C);
    volatile uint16_t &back = *reinterpret_cast<volatile uint16_t *>(0x05000000u);
    const uint16_t back_was = back;
    reg32(0x04000000) = (da & ~0xFF08u) | 0x1000u;
    reg32(0x04001000) = db & ~0x1F00u;
    reg16(0x04000050) = 0; reg16(0x0400006C) = 0; reg16(0x0400106C) = 0;
    back = 0;
    own_2d_draw(*m);
    own_2d_present(*m, mo);
    back = back_was;
    reg32(0x04000000) = da; reg32(0x04001000) = db;
    reg16(0x04000050) = bld; reg16(0x0400006C) = ma; reg16(0x0400106C) = mb;
    std::memcpy(oam, oam_was, sizeof oam_was);
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&mo));
}

// present.h's views and forwarders
namespace rt {
bool in_painting(int k) { return ::g_in_painting_k[k & 3]; }
}
