// The 2D layers' tiles resolved to the packs' cells: each screen's tile references (ntr::TileRefs) and a widescreen
// menu's margins looked up in the colour pack, the palette pack and the hi-res running text, into the tile maps the 2D
// shader reads (ui_tile). Portable C++.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "core/ds.h"
#include "core/scene/flat_map.h"
#include "core/scene/hires.h"
#include "core/scene/mg_figures.h"
#include "core/scene/fx2d.h"

namespace scene {

// textures/ui_scoped.json's lookup: a tile's content key at one VRAM address in one palette -- and, for an entry that
// names one, in one minigame only (scene: its scene id, 0 any): two pictures on one identical tile in two minigames
// (YOU WIN's N and Pinball's HIGH SCORE O) each keep their own art
inline uint64_t ui_scoped_key(uint64_t key, uint32_t data, uint32_t pal, uint32_t scene = 0) {
    return key ^ (uint64_t)data * 0x9E3779B97F4A7C15ull ^ ((uint64_t)pal << 1) * 0xC2B2AE3D27D4EB4Full ^
           (uint64_t)scene * 0xD6E8FEB86659FD93ull;
}
// "with": [addr, pat] (optional): only while the tile at VRAM address addr holds that 4bpp pattern (pat: FNV-1a 64 of
// its 32 bytes, hex; ui_vram_pat) -- a sheet loaded whole into a slot other sheets also use, named by a tile only it
// has: the minigames' message words (TIME'S UP, TOO BAD, YOU WIN, Pinball's words ... all at 0x06x07000) share many
// identical tiles at one address in one palette, so each word keeps its own art. Looked up ahead of scene and plain
inline uint64_t ui_with_key(uint64_t key, uint32_t data, uint32_t pal, uint32_t with_addr, uint64_t with_pat) {
    return ui_scoped_key(key ^ with_pat * 0x9FB21C651E98DF25ull ^ (uint64_t)with_addr * 0xC13FA9A902A6328Full, data, pal,
                         0x3117u);
}
inline uint64_t ui_vram_pat(const uint8_t *mem, uint32_t addr) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint32_t i = 0; i < 32; ++i) h = (h ^ mem[addr + i]) * 0x100000001b3ull;
    return h;
}
// The minigame menu's cards (MG/d_2d_thum_*, 6 x 9 tiles each) load into a ring of 10 slots of a 32-tile-wide sheet at
// 0x06210000 (slot s at tile x 6 (s % 4), block row s / 4; the next character's cards go on from the slot after the
// last one's), so a card's tile has no fixed address. ui_scoped.json's "card_cell": [r, c] entries name it by its
// place in the card and the card's palette (colours 1-15, 15 bits each: menu_card_pal) instead -- the same DS tile at
// the same place of two cards keeps each card's own art. menu_card_cell: data -> (r, c), false outside the sheet
inline bool menu_card_cell(uint32_t data, uint32_t &r, uint32_t &c) {
    if (data < 0x06210000u) return false;
    const uint32_t i = (data - 0x06210000u) >> 5, row = i >> 5, col = i & 31;
    if (row >= 27 || col >= 24) return false;
    r = row % 9;
    c = col % 6;
    return true;
}
inline uint64_t menu_card_pal(const uint8_t *mem, uint32_t pal) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint32_t i = 1; i < 16; ++i) h = (h ^ ((mem[pal + i * 2] | mem[pal + i * 2 + 1] << 8) & 0x7FFFu)) * 0x100000001b3ull;
    return h;
}
// left (optional, "card_left"): the colour key of the tile left of it in the card, for two cards with one palette and
// one tile at one place whose art differs (the card table's card edges: a back's and a face's last texels)
inline uint64_t ui_card_key(uint64_t key, uint32_t r, uint32_t c, uint64_t pal_hash, uint64_t left = 0) {
    return ui_scoped_key(key ^ pal_hash * 0x94D049BB133111EBull ^ left * 0xBF58476D1CE4E5B9ull, 0xCA000000u | r << 8 | c,
                         0xCA000000u);
}

// textures/ui_scoped.json's "place" entries: art for one place of a minigame's backdrop -- the map entry at that VRAM
// address, showing that tile (its content key), in that minigame (scene) -- where a painting of the whole layer needs
// different art for one DS tile at its different places (Trampoline's city and towers). Looked up ahead of every
// other pack for a text BG's texel (TileRefs::bgline gives its map entry); its art in the tile's own orientation
inline uint64_t ui_place_key(uint64_t key, uint32_t map_addr, uint32_t scene) {
    return ui_scoped_key(key ^ 0x5A17C0DE9ACE0001ull, map_addr, 0x9A000000u, scene);
}
// The second Slides' room lowered to meet the touch screen's (Interface -> Seamless minigames: rt mg_gap_games.cpp): over the
// top of its painting the map's rows 28-31 show, where the painted wall goes on up as its first four rows turned over. The
// map entry that a painted one so stands at a second time (0 none); its art is found there by place alone (tile key 0).
// The second Trampoline's towers the same: over them the map's last eight rows, the night sky's first turned over
inline uint32_t ui_place_above(uint32_t map_addr, uint32_t scene) {
    const bool room = scene == 0x173u;
    const uint32_t base = room ? 0x0600A000u : 0x06008800u, row = (map_addr - base) / 64;
    if ((!room && scene != 0x181u) || map_addr < base || row >= (room ? 4u : 8u)) return 0;
    return base + ((room ? 31 : 63) - row) * 64 + map_addr % 64;
}

// Trampoline's city was painted as it first stands, the map's rows 4-27 and 30-53; it scrolls on as the catches add up, and the
// space between the screens shows its rows 28 and 29. The painted map entry an unpainted one is drawn as (0 none): the dark girder
// (28, 55) as the next one's, the wall and sky (29) as two rows down -- where a roof is by then, the sky beside it -- the
// red crossbars as those above, and past the end as the last row
inline uint32_t ui_place_borrowed(uint32_t map_addr, uint32_t scene) {
    constexpr uint32_t kMap = 0x06008800u;
    if (scene != 0x180u || map_addr < kMap || map_addr >= kMap + 64 * 64) return 0;
    const uint32_t row = (map_addr - kMap) / 64, col = map_addr % 64 / 2;
    const bool side = col < 4 || col >= 28, post = col == 2 || col == 3 || col == 28 || col == 29;
    uint32_t r, c = col;
    if (row == 28) r = post ? 25 : side && col >= 30 ? 46 : 37;
    else if (row == 29) {
        r = post ? 26 : 31;
        if (col >= 20 && col <= 25 && col != 24) c = col == 25 ? 18 : col - 6;
    }
    else if (row == 55) r = side ? 44 : 46;
    else if (row == 56) r = side ? 45 : 50;
    else if (row >= 54) r = 53;
    else return 0;
    return kMap + r * 64 + c * 2;
}

// textures/ui_wide/<scene>_<engine>_<map base>.png: a minigame's or menu's backdrop painted 16:9 wide -- one text BG layer (by its
// map's screen base: 0600a000 engine A, 0620.... B; engine "A" or "B" as the base says), in that minigame only (scene, 3-4
// hex digits: 186 Loves Me; 5 the minigame menu), 768 high (the 192 lines at 4x) and wider than 1024, the 4:3 screen (the layer at hofs/vofs
// 0, its art as the packs draw it there) its middle 1024, centred (a whole 16:9 screen at 4x is 1365.33: 1365 puts the
// middle half a pixel in, read so), the rest the margins (a 16:9 screen's 42.67 DS pixels a side). In play's widescreen
// margins (HiresPresent::wide_play), where that layer shows (the DS's edge column stretched: no tile of its own), it is
// drawn from this picture instead, at its own place on the layer (x + hofs, the line's map row). Cut at load into the
// 8x8-pixel tiles of the layer's grid past the screen (tile columns < 0 or >= 32), each a cell of the colour atlas:
// ui_wide_key names one
inline uint64_t ui_wide_key(uint32_t scene, uint32_t map_base, int tx, int ty) {
    return ui_scoped_key(0x31DE5CA1EB0A2D17ull ^ (uint64_t)(uint32_t)(tx + 64) << 8 ^ (uint64_t)(uint32_t)ty, map_base,
                         0x31000000u, scene);
}
// a ui_wide file name -> its scene and map base (false: not one)
bool ui_wide_name(const char *file, uint32_t &scene, uint32_t &map_base);
// a ui_wide picture (w x h 4-byte pixels, row-major) cut into its margin tiles: put(tx, ty, cell) for each, cell 32 x 32
// (the picture's pixels past its edges: its edge pixels; a middle half a pixel in: each byte the two pixels' mean).
// False: not a usable size
template <class F> bool ui_wide_cells(const uint32_t *px, int w, int h, F &&put) {
    if (h != 4 * DS_H || w <= 4 * DS_W) return false;
    const int off = (w - 4 * DS_W) / 2;   // the 4:3 screen's first column (+ a half with an odd width)
    const bool half = ((w - 4 * DS_W) & 1) != 0;
    const int t0 = -((off + 32) / 32), t1 = DS_W / 8 + (off + 32) / 32;
    auto at = [&](int sx, int sy) { return px[(size_t)sy * w + std::clamp(sx, 0, w - 1)]; };
    std::vector<uint32_t> cell(32 * 32);
    for (int ty = 0; ty < DS_H / 8; ++ty)
        for (int tx = t0; tx < t1; ++tx) {
            if (tx >= 0 && tx < DS_W / 8) continue;   // (the screen's own: the packs')
            for (int y = 0; y < 32; ++y)
                for (int x = 0; x < 32; ++x) {
                    const int sx = off + tx * 32 + x, sy = ty * 32 + y;
                    uint32_t v = at(sx, sy);
                    if (half) {
                        const uint32_t b = at(sx + 1, sy);
                        v = (v | b) - (((v ^ b) & 0xFEFEFEFEu) >> 1);   // (each byte's mean, rounded up)
                    }
                    cell[y * 32 + x] = v;
                }
            put(tx, ty, cell.data());
        }
    return true;
}

struct Rect { int x, y, w, h; };
inline Rect rect(int x, int y, int w, int h) { return Rect{x, y, w, h}; }

// the renderer's textures the build writes (k: an array texture's slice; s: the screen, 0 top). The layer maps are
// LW wide: the screen's 256 columns at LX, a widescreen's margins either side (ntr::WideMargins)
// (the widest's; a screen's own maps are ScreenTiles::LW wide, its margins' columns either side, rows together)
constexpr int LW_MAX = DS_W + 2 * WIDE_MAX, LSLICES = LAYER_SLOTS + 1;   // (slice 8: the whole-sprite replacements)
enum class TileTex : uint8_t {
    patlas,   // the palette pack's atlas (the running text's cells below its pack's)
    paltex,   // this frame's palettes, a row each
    map,      // a screen's summary, 256 wide (z: 0x200 art drawn here, 0x900 what shows is 256-colour art the pack lacks)
    under,    // what lies beneath the sprites at the screen's edge columns (TileRefs::under)
    lmap,     // each layer's tile resolved (ui_tile's packing), LW wide, a slice per layer slot
    llay,     // each layer's TileRefs::lay, LW wide, a slice per layer slot
    lpix,     // TileRefs::pix, LW wide (bit 14: art here)
    zone,     // TileRefs::zone, 256 wide
    aobj,     // the turned sprites drawn whole (Tiles2D::obj_px): kObjCols x 128, a row an OAM entry
    lpick,    // the minigame cursor's thing (HiresPresent::mg_pick): a bit a layer slot whose entry is one of its sprites, LW wide
};
// a turned (affine) sprite's row in TileTex::aobj, RGBA16 texels: 0 its matrix (pa, pb, pc, pd, 8.8, as int16); 1 its
// centre in the layer maps' columns and rows and its size in DS pixels (int16: x, y, w, h); 2.. its tiles, row-major,
// each as a layer map's texel (ui_tile's packing; z 0x200 art, 0 a tile with no colour)
constexpr int kObjCols = 4 + 64;   // (a row: the matrix, the middle + size, the picture it is a piece of, its tiles)
// a texel's size in bytes, by texture
constexpr size_t tile_texel_bytes(TileTex t) {
    switch (t) {
    case TileTex::patlas: case TileTex::under: case TileTex::llay: case TileTex::lpix: return 4;
    case TileTex::paltex: return 2;
    case TileTex::map: case TileTex::lmap: case TileTex::aobj: return 8;
    case TileTex::zone: case TileTex::lpick: return 1;
    }
    return 4;
}
// r's rows, bytes_per_row apart from bytes: only r.w texels of each are read (tile_texel_bytes each) -- a layer map's
// screen without margins is the middle 256 of its LW columns, and the rows' margins (and the bytes past the last
// row's 256th texel, beyond its array's end) are not copied
struct TilePut {
    virtual void put(TileTex t, int k, int s, Rect r, const void *bytes, size_t bytes_per_row) = 0;
    virtual ~TilePut() = default;
};

struct TilesIn {
    const uint8_t *mem;           // the game's memory (the tiles' data and palettes, TileRefs, WideMargins)
    // the DS's 2D hardware the tiles read -- I/O registers, palettes, VRAM, OAM -- at their own addresses: a copy taken
    // before other players' game passes rewrite them (split screen's player 1, built beside them), or null: mem's
    const uint8_t *hw = nullptr;
    const HiresPresent *hp;       // the frame
    const TextStrip *strips;      // this frame's running text (hp->text_count of them), or null: not redrawn
    bool wide[2];                 // a screen has widescreen margins (a title menu's, or play's)
    int split_index;              // which picture's renderer (each has its own scratch)
    bool skip[2];                 // a screen this picture draws nowhere (a split view's hidden touch screen): not built
    bool held = false;            // the tiles of an earlier picture (a hidden screen shown on a held 2D refresh): the game may
                                  // have stepped since, its OAM no longer the one that drew them (the turned-sprite scan: whole)
};

struct Tiles2D {
    void build(const TilesIn &in, TilePut &sink);

    // set as the packs load (the renderer's loadUiPack)
    uint32_t text_x0 = 0, text_y0 = 0, text_next = 0;   // running text's cells: the palette atlas's page at text_x0,
                                                         // text_y0 (pack::atlas_page_x/y); the next free
    bool text_ok = false;
    std::unordered_map<uint64_t, uint32_t> text_cells;   // composition -> atlas x | y << 16
    std::unordered_map<uint64_t, uint32_t> scoped;       // textures/ui_scoped.json: art for one tile at one address in one palette
    std::unordered_map<uint32_t, std::vector<uint32_t>> with_at;   // its "with" entries: tile address -> the probe addresses
    std::unordered_map<uint64_t, uint32_t> places;       // its "place" entries (ui_place_key), as scoped's values
    uint64_t place_scenes = 0;                           // the minigame scenes that have any (bit scene - 0x168)
    ArtEmitTable art_emit;                               // its entries' own light ("emit": fx2d.h, Display -> Glowing art)
    std::unordered_map<uint64_t, uint32_t> wide;         // textures/ui_wide's margin tiles (ui_wide_key), as scoped's values
    std::unordered_set<uint32_t> wide_scenes;            // the scenes that have any (wide_scene)
    // a scoped cell past the colour atlas's room: in the palette atlas's overflow page, as a plain (straight) RGBA tile
    static constexpr uint32_t kScopedInPal = 1u << 31;
    // ... or its art at 8x (ui_scoped.json's png8: a 64x64 picture, the minigame cards' frames soft
    // in a big window): the cell is then (x | y << 16) in 64-texel cells of the 8x atlas (TileTex-less: GameRenderer's
    // _ui_atlas8), its map texels source 0 with the palette row all ones (twod_common's art8)
    static constexpr uint32_t kScoped8 = 1u << 30;
    static constexpr uint16_t kRow8 = 0x7FF;
    // whole-sprite replacements (textures/sprite_overrides): each image's 16 8x8-tile cells in the
    // colour atlas (x | y << 16), by which (1 Luigi's map marker, 2 Wario's); 0 none
    uint32_t sprite_ovr_cells[3][16] = {};
    // the layer maps (see ui_tile, the shader, for the packing): LW x 192 a slice, LSLICES of them; the summary map
    std::vector<uint16_t> lmap_px, map_px;
    std::vector<uint32_t> llay_px, lpix_px;
    std::vector<uint16_t> obj_px;   // the turned sprites drawn whole (TileTex::aobj), kObjCols x 128
    std::vector<uint8_t> obj_drop;  // (a pixel's reach entries to take out: a bit a sprite slot 4-7)
    std::vector<uint8_t> lpick_px;  // the cursor's thing's entries (TileTex::lpick): a bit a layer slot, LW x 192
    // the build's results
    float affine[2][40][4] = {};   // each screen's affine layers (TileRefs::affine), as floats
    bool ready[2] = {};            // a screen's tiles are uploaded
    bool wm_ready[2] = {};         // its margins' tiles are uploaded
    // the layers to draw, a bit each, bottom first as (3 - priority) * 8 + slot order: bits p*8 + 0-3 BG3..BG0 at
    // priority 3 - p, + 4-7 sprite slots 7..4 (not the 3D's slot 0: the host draws it itself, between). In tiles2d's
    // lpix, bit 14 (TileRefs::pix's spare): a layer here has art
    uint32_t passes[2] = {};
    bool any3d[2] = {};            // the 3D is a layer somewhere on the screen (pix bit 12)
    bool any_pic[2] = {};          // a picture layer (a screen-sized BG: the title's sky) is somewhere on it (lay bit 31)
    unsigned pal_hits = 0, hits = 0, misses = 0;
    // a minigame's characters in real-time 3D (mg_figures.h): this frame's, each sprite engine's, for the renderer's
    // figure pass. Their tiles' map texels are source 3 with x kFigureCell (the compose draws the figures' picture there)
    FigureFrame figures[2];
    std::unordered_map<uint64_t, uint32_t> fig_owner_lay;   // (each figure's layer by engine, screen and owner: its effects', once it is gone)
    static constexpr uint32_t kFigureCell = 0x7FF;
    // the 2D effects (fx2d.h): this frame's list (the renderer's; null or empty: none, and nothing below is made), and
    // each screen's result -- its groups and local mask, made from the layer maps as they are drawn (the sprites'
    // stack as tiles2d left it: reach entries out, the figures' entries in)
    const Fx2DSet *fx_set = nullptr;
    Fx2DFrame fx[2];
    // (while effects are on) each layer-map entry's origin, LW x 192 a slot: 0 none, 1 + the TileRefs slot it came
    // from, 0x8000 | engine << 8 | n a figure's own entry (figures[engine].insts[n])
    std::vector<uint16_t> lsrc;

private:
    friend struct TileFrame;     // (the build's own working state: tiles2d_build.h)
    friend struct ScreenTiles;
    struct UiCell { uint32_t cell; uint16_t row; uint8_t src; bool upside_down = false, mirrored = false; };   // src 0 colour pack, 1 palette pack rgba, 2 indexed
    // a ui_scoped.json value (kScopedInPal, kScoped8) as the cell its map texels name
    static UiCell scoped_cell(uint32_t v) {
        return (v & kScoped8) ? UiCell{v & ~(kScoped8 | kScopedInPal), kRow8, 0}
                              : UiCell{v & ~kScopedInPal, 0, (uint8_t)((v & kScopedInPal) ? 1 : 0)};
    }
    FlatMap<UiCell> cell_by_ref;                        // this frame's tiles -> atlas cell (cell ~0u: none)
    FlatMap<UiCell> cell_by_place;                      // this frame's places (tile and map entry) -> cell (src 255: none)
    struct TextTile { uint16_t strip, k; uint8_t half; };
    std::unordered_map<uint32_t, std::vector<TextTile>> text_tiles;   // this frame: a char address -> the strip tiles there
    std::unordered_map<uint64_t, uint16_t> pal_row_of;     // palette address | 256-colour << 32 -> paltex row
    std::vector<uint64_t> pal_rows;
};

}  // namespace scene
