// DS 2D engine scan-out.
//
// The 2D engines are pure register state: DISPCNT and BGxCNT say where the
// tilemaps and tiles live, and VRAM holds them. Nothing about drawing is
// write-triggered, so the host can simply read the register file once per frame
// and rasterise -- no interception needed, which is why 68% of the decomp's
// hardware accesses need no more than a working memory map to behave correctly.
//
// See notes/assessment.md section 2a and docs/mmio-inventory.md.

#ifndef NTR_PPU_H
#define NTR_PPU_H

#include <stdint.h>

namespace ntr {

constexpr int SCREEN_W = 256;
constexpr int SCREEN_H = 192;

enum Engine { ENGINE_A = 0, ENGINE_B = 1 };

struct Framebuffer {
    uint32_t px[SCREEN_H][SCREEN_W];   // 0xAARRGGBB
};

// Rasterise one engine's current register state into fb. Text-mode BGs only for
// now; affine, bitmap, sprites and the blend/window units are not implemented.
void ppu_scanout(Engine eng, Framebuffer &fb);

// Rasterise one engine's OBJ layer (sprites) from its OAM + OBJ VRAM over
// whatever fb already holds. Plain and affine sprites, 16- and 256-color
// tiles, 1D mapping; bitmap OBJs, mosaic, windows and blending are not
// implemented. Transparent color-0 texels leave fb untouched.
void ppu_scanout_obj(Engine eng, Framebuffer &fb);

// The complete 2D engine (ppu2.cpp): backgrounds of every mode, sprites,
// windows, blending, master brightness and the display modes, composed the
// way the hardware does. `layer3d`, when BG0 is in 3D mode (engine A), is the
// 3D frame: its pixels' alpha (0 = nothing drawn) decides coverage and blending.
//
// hires: where the 3D layer would be the top layer, the pixel holds what lies
// UNDER it, with alpha 0 -- a host that renders the 3D itself at a higher
// resolution composites it there (port/game/app). Otherwise alpha is 0xFF.
//
// tiles (hires only): every 2D layer at each pixel, for a host that draws each layer's upscaled art itself, one
// over another in the DS's order, each with its own effect -- the DS's picture (fb) stays as it is.
//   Slots 0-3: BG0-3 (slot 0 the 3D where BG0 is the 3D layer: pix bit 12); slots 4-7: the sprites over the pixel, in
//   the order the DS draws them (lower priority value, then lower OAM index, first: slot 4 the top one), up to
//   OBJ_STACK of them. A layer is here (lay bit 30) where the window lets it show and its texel is solid, or clear in a
//   tile with colour elsewhere (its upscaled art may reach here), or -- the 3D -- wherever it is on.
//   ref: 0 (no tile: a bitmap layer or sprite, a margin's stretched edge, the 3D), or bit 9 set where the texel is
//        solid (clear where it is not), and
//        bits 0-2 x / 3-5 y within the tile as stored (flips applied),
//        bit 6 / 7 horizontal / vertical flip, bit 8 256-colour,
//        bits 10-29 (tile data address - 0x06000000) / 32,
//        bits 30-31 / 32-33 the texel's x / y fraction in quarters (affine),
//        bits 34-57 (address of its palette's colour 0 - 0x05000000) / 2,
//        bits 58-63 0, or the affine layer: 1 + BG (1-4), 5 + OBJ group (5-36);
//        a turned sprite's reach entry (affine layer 5-36 with flip bit 6, never set on an affine sprite otherwise):
//        clear, where the DS's own sample missed its picture -- past its texels, or in a tile with no colour -- but
//        its art drawn whole through the matrix may show; the nearest texel's ref. It only takes a free slot and gives
//        it up to any other sprite (ppu2.cpp obj_reach); a host not drawing the sprite whole drops it
//   lay: bits 0-14 the layer's DS colour here (BGR555, before master brightness), bit 15 set where it is solid;
//        bits 16-27 what the game does to it where it is the layer that shows (its effect as if on top -- the host
//        does it to the art, at full precision, over everything drawn beneath it): 0 nothing, else bits 26-27 the
//        kind -- 1 a blend with what lies beneath (bits 21-25 its weight, 16-20 the beneath's, sixteenths: a
//        semi-transparent or alpha sprite, or a 1st-target layer over a 2nd target), 2 brighten, 3 darken (bits
//        16-20 evy); bits 28-29 its priority; bit 30 present; bit 31 a picture layer (a screen-sized BG, the
//        title's sky) or, a sprite, a HUD counter drawn out at the wide edge (ppu_hud_shift)
//   pix: bits 0-11 the backdrop's effect (coded as lay's 16-27); bit 12 slot 0 is the 3D; bit 13 (a margin) a
//        screen-sized layer's edge column carried on (smoothed down the margin by a host: the DS's dithered gradients
//        would draw a stripe per row); bits 16-30 the backdrop's colour; bit 31 the windows turn the colour effect off
//        here (the 3D's fade, which a host does to its own picture, not here: the message box's darkened rectangle)
//   affine: each affine layer's matrix (pa, pb, pc, pd; 8.8), by that number
//   under: (the edge columns, 0 and 255) what lies beneath the sprites, 0xFFRRGGBB before master brightness, alpha
//        0 where that is the 3D -- a widescreen host carries it on past the DS's edges under a sprite there
//   zone: bit 0 a HUD counter drawn out at the wide edge shows (a host keeps its original pixels); bit 4 a sprite
//        shows; bit 7 nothing but the backdrop shows (a see-through corner map)
//   bgline: (per-place art) a text BG's line, by BG and screen line: bits 0-8 its horizontal scroll, 9-17 the map row
//        it shows (vertical scroll added, wrapped), bit 18 512 wide, 19 512 high, 20 a picture of the screen (its x
//        clamped to the screen: render_bg_line), 21 set (a text BG drawn on that line), 32-63 its screen base -- the
//        map entry of a texel at x is then the hardware's (bg_line_place); 0 on a line no text BG drew
struct TileRefs {
    static constexpr int OBJ_STACK = 4, SLOTS = 4 + OBJ_STACK;
    uint64_t ref[SLOTS][SCREEN_H][SCREEN_W];
    uint32_t lay[SLOTS][SCREEN_H][SCREEN_W];
    uint32_t pix[SCREEN_H][SCREEN_W];
    uint32_t under[SCREEN_H][SCREEN_W];
    uint8_t zone[SCREEN_H][SCREEN_W];
    int16_t affine[40][4];
    uint64_t bgline[4][SCREEN_H];
};
// Widescreen menus: the screen's backgrounds carried on past its edges, WIDE_M columns each
// side (a 4:3 screen 192 high is 256 wide, a 16:9 one 341) -- each BG layer as the hardware
// would show it on a wider screen (its map wrapped, scrolled as it is), the windows and
// effects of the nearest edge column; in play (ppu_play_margins) the edge column stretched and
// the HUD's counters drawn out there. m columns a side: WIDE_M, or as many as a view wider than 16:9
// takes, up to WIDE_MAX (32:9) -- so the counters reach its own edges. Columns 0..m-1 the left margin
// (x -m..-1), m..2m-1 the right one (x 256..), a row's 2m together (at). px as Framebuffer's (alpha 0
// where the 3D would be on top, hires); ref, lay and pix as TileRefs' are, from the same code.
constexpr int WIDE_M = 43, WIDE_MAX = 214;
struct WideMargins {
    uint32_t m, pad;   // (the host's, before the picture is drawn)
    uint32_t px[SCREEN_H * 2 * WIDE_MAX];
    uint64_t ref[TileRefs::SLOTS][SCREEN_H * 2 * WIDE_MAX];
    uint32_t lay[TileRefs::SLOTS][SCREEN_H * 2 * WIDE_MAX];
    uint32_t pix[SCREEN_H * 2 * WIDE_MAX];
    int side() const { return m >= WIDE_M && m <= WIDE_MAX ? static_cast<int>(m) : WIDE_M; }
    int at(int y, int c) const { return y * 2 * side() + c; }
};
// the OBJ slots the game's HUD (dMeter_c::Render) filled this frame, per engine (A, B)
// (port/game/game_rt.cpp sets it)
extern uint64_t ppu_hud_oam[2][2];
// Widescreen play: an engine whose WideMargins are play's (bit 0 A, bit 1 B), not a menu's --
// its backgrounds are not carried on; each margin column shows the screen's edge column as
// the DS has it there (no tiles: its own colour), as a wider screen would stretch it, and the
// HUD's counters moved out to it. Set by the job (PpuJob::pad).
extern uint32_t ppu_play_margins;
// A window wipe's scanline table (the minigames' star and circle, dWipe_c): each line's WIN0H (low half) and WIN1H
// (high half) for both engines, as the DS's HBlank handler sets them line by line (the port has no HBlank: without
// it every line had line 0's -- the wipe was all outside, black). nullptr: the registers' own. Set by the job
extern const uint32_t *ppu_win_lines;
// The HUD's counters out to a widescreen's edges, this many DS pixels (0: left at their 4:3
// places): each counter -- the HUD's sprites in a group at one side (hud_zones) -- drawn that
// far out, into the margins and the screen's edge, when that engine has margins. The host's
// Display -> Widescreen HUD (port/game/app/core/game/ppu_host.cpp).
extern int ppu_hud_shift;
void ppu_render(Engine eng, Framebuffer &fb, const Framebuffer *layer3d, bool hires = false,
                TileRefs *tiles = nullptr, WideMargins *wide = nullptr);

// ppu_render in parts, for a host drawing bands of lines at once on several threads: the prep
// (clearing tiles and margins; the display modes that fill the whole screen), false when that
// was all; then each band, lines y0..y1-1, its affine layers' matrices into its own affine[40][4]
// (zeroed; the host copies the rows a band wrote into TileRefs::affine -- every line writes the same)
bool ppu_render_prep(Engine eng, Framebuffer &fb, TileRefs *tiles, WideMargins *wide);
void ppu_render_band(Engine eng, Framebuffer &fb, const Framebuffer *layer3d, bool hires, TileRefs *tiles,
                     WideMargins *wide, int y0, int y1, int16_t (*affine)[4]);

// Both engines' hi-res render in one go, handed to the macOS host (port/game/app/core/game/ppu_host.cpp),
// which draws them at once on two threads straight into the guest's memory: guest addresses of
// each engine's Framebuffer, 3D layer, TileRefs and WideMargins (0: none), and what the VRAM
// banks hold as the guest maps them (extended palettes, banks A-D), and the HUD's OBJ slots.
struct PpuJob {
    uint32_t fb[2], layer3d[2], tiles[2], wide[2];
    uint32_t hires;
    uint32_t bg_ext[2][4], obj_ext[2], bank[4];
    uint32_t pad;        // ppu_play_margins
    uint32_t win_lines;  // ppu_win_lines (a guest address; 0 none)
    uint32_t pad2;
    uint64_t hud_oam[2][2];
};
static_assert(sizeof(PpuJob) == 136, "PpuJob: the same layout in the guest (wasm32) and the host");

// Debug output, so a frame can be inspected without a window yet.
bool ppu_write_bmp(const char *path, const Framebuffer &fb);

}  // namespace ntr

#endif  // NTR_PPU_H
