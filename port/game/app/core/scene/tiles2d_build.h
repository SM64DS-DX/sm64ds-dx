// How a picture's 2D tiles are built (Tiles2D::build), for the files that build them: TileFrame is what both screens
// share -- a tile's art looked up in the packs, the running text, the palettes -- and ScreenTiles is one screen's
// layers, from the tiles the game drew to the maps the 2D shader reads. Nobody else includes this.
//   tiles_lookup.cpp   a tile's art: the packs, art for one place only, a controller's prompts
//   tiles_text.cpp     running text, redrawn in the hi-res font
//   tiles_screen.cpp   a screen: its texels, layers, summary and what goes to the renderer
//   tiles_turned.cpp   turned (affine) sprites drawn whole, and the minigame cursor's marks
//   tiles_figures.cpp  a minigame's 3D figures in the sprites' stack
//   tiles_debug.cpp    the traces (docs/TESTING.md)
#pragma once

#include <cstdint>
#include <cstdio>
#include <unordered_map>
#include <vector>
#include "core/pack/pack.h"
#include "core/scene/tiles2d.h"

namespace scene {

// this frame's tile cache key (cell_by_ref): the tile, its palette and its flips (a mirrored place may have its own
// art: kMirrorArtSalt) -- not the texel or the affine bits
constexpr uint64_t kCacheMask = 0x03FFFFFC3FFFFFC0ull;

// a tile reference's data and palette, as DS addresses
inline uint32_t ref_data(uint64_t ref) { return 0x06000000u + (uint32_t)(((ref >> 10) & 0xFFFFF) << 5); }
inline uint32_t ref_pal(uint64_t ref) { return 0x05000000u + (uint32_t)(((ref >> 34) & 0xFFFFFF) << 1); }

struct TileFrame {
    using UiCell = Tiles2D::UiCell;
    using TextTile = Tiles2D::TextTile;

    Tiles2D &tiles;
    const TilesIn &in;
    TilePut &sink;
    const HiresPresent &hp;
    // (every read by a DS address -- tile data, palettes, OAM, registers -- through hw; the game's own arrays (TileRefs,
    //  WideMargins, the minigame figures) through in.mem)
    const uint8_t *mem;
    const TextStrip *strips;

    TileFrame(Tiles2D &t, const TilesIn &i, TilePut &out)
        : tiles(t), in(i), sink(out), hp(*i.hp), mem(i.hw ? i.hw : i.mem), strips(i.strips) {}

    void start();          // last picture's lookups emptied
    void find_figures();   // the minigame's 3D figures, whose sprites' tiles name their picture
    void find_text();      // the tiles the running text was written to
    void put_palettes();   // the palettes the indexed tiles are drawn with, as the game has them now

    // a tile's art into its map texel m: true where it has any. s: the screen
    bool resolve(uint64_t ref, uint16_t *m, int s);

    // a found tile's cell to its map texel (see ui_tile, the shader, for the packing): true where it has art
    static bool fill(const UiCell &uc, uint64_t ref, uint16_t *m) {
        if (uc.upside_down) ref ^= 0x80u | 7u << 3;   // (turned over: its texel's row and its flip)
        if (uc.mirrored) ref ^= 0x40u | 7u;
    if (uc.cell == ~0u) {   // not in the pack: say whether it's 256-colour art (Smooth filters that)
        m[2] = (uint16_t)(0x800 | (ref & 0x100));
        return false;
    }
    // (source 3, a minigame figure: its kFigureCell as it is -- not an atlas place)
    // (8x art: its cell's place in the 8x atlas as it is -- kScoped8)
    m[0] = (uint16_t)((uc.src == 3 || (uc.src == 0 && uc.row == Tiles2D::kRow8) ? uc.cell & 0x7FF : pack::atlas_map_x(uc.cell)) |
                      ((uc.row & 31u) << 11));
    m[1] = (uint16_t)(((uc.cell >> 16) & 0x3FFF) | ((unsigned)uc.src << 14));
    m[2] = (uint16_t)((ref & 0x3FF) | 0x200 | (((ref >> 38) & 0xF) << 12));   // (bits 12-15: its palette's number, low bits)
    m[3] = (uint16_t)(((ref >> 58) & 0x3F) | (((ref >> 30) & 0xF) << 8) |   // affine layer, fraction
                      (((uc.row >> 5) & 3u) << 6) | (((uc.row >> 7) & 15u) << 12));
    return true;
    }

private:
    // the text tile a strip's glyphs make: the best candidate close enough (-1: none), and the nearest however far
    struct TextMatch { int best = -1, best_err = 13, min_err = 64, min_ci = -1, ink = 0; };   // (within 12 px: the redrawn glyphs round some edge pixels differently)

    UiCell find_cell(uint64_t ref, uint64_t key, int s);
    UiCell find_scoped(uint64_t ref, uint64_t key) const;
    int pal_row(uint64_t ref);
    TextMatch match_text(const std::vector<TextTile> &cands, uint32_t data) const;
    bool strip_fits(uint32_t si);
    const TextTile *text_at(uint64_t ref);
    bool text_cell(uint64_t ref, UiCell &out);

    void dump_tile(uint64_t ref, uint64_t key, const UiCell &uc, int s) const;
    void trace_text(uint32_t data, const std::vector<TextTile> &cands, int which, const char *what, int err) const;

    std::unordered_map<uint32_t, bool> strip_ok;   // strip_fits' answers
};

struct ScreenTiles {
    using UiCell = Tiles2D::UiCell;

    TileFrame &frame;
    Tiles2D &tiles;
    const TilesIn &in;
    TilePut &sink;
    const HiresPresent &hp;
    const uint8_t *mem;
    const int s;              // the screen, 0 top
    const TileRefs *tr;
    const WideMargins *wm;    // null: no margins
    const int LX, LW;         // the layer maps' column of the screen's x 0 -- a margin's columns -- and their width
    const int cols;           // the columns with tiles: the screen's, or with margins LW (the screen's at LX)
    // per-place art (ui_place_key): in a minigame with any, a text BG texel's map entry (its VRAM address), found as
    // the guest's render_bg_line finds it from the line's scroll (TileRefs::bgline); 0 none
    const uint32_t place_scene;
    const bool place_on;
    const bool wide_on;       // a play margin may have the layer's own wide picture (textures/ui_wide)

    ScreenTiles(TileFrame &f, int screen, uint32_t refs);
    void build();

private:
    // -- tiles_screen.cpp
    bool blank() const;
    void find_tiles();
    void lay_out();
    void close_gaps();
    void replace_sprites();
    bool sum_up();
    void put();
    uint32_t place_of(int k, int y, int c, uint64_t ref) const;
    bool wide_texel(int k, int y, int c, uint16_t *m) const;
    bool wide_at(int j, uint16_t *m) const;
    bool resolve(uint64_t ref, uint16_t *m) { return frame.resolve(ref, m, s); }
    bool resolve_place(uint64_t ref, uint32_t pl, uint16_t *m);
    // every layer slot's texel, in order (slot, row, column): its tile and its map texel -- the screen's columns,
    // and with margins theirs too (LW columns: the screen's at LX); pl its map entry where per-place art may be
    void texel(int j, uint64_t &ref, uint16_t *&m, uint32_t &pl) const {
    const int k = j / (cols * DS_H), r = j - k * cols * DS_H, y = r / cols, cc = r - y * cols;
    const int c = wm ? cc : cc + LX;
    if (c >= LX && c < LX + DS_W) ref = tr->lay[k][y * DS_W + c - LX] & 0x40000000u ? tr->ref[k][y * DS_W + c - LX] : 0;
    else ref = wm->lay[k][y * 2 * LX + (c < LX ? c : c - DS_W)] & 0x40000000u ? wm->ref[k][y * 2 * LX + (c < LX ? c : c - DS_W)] : 0;
    m = &tiles.lmap_px[((size_t)k * DS_H * LW + (size_t)y * LW + c) * 4];
    pl = place_of(k, y, c, ref);
    }

    // -- tiles_turned.cpp
    struct TurnedObj { int x, y, w, h, bw, bh, pa, pb, pc, pd; uint32_t tile; bool bpp8; int state; uint64_t pal; int palno; };
    static thread_local TurnedObj turned[2][128];             // each engine's affine sprites, by OAM entry
    static thread_local uint8_t of_group[2][32][128], n_group[2][32];
    static thread_local std::vector<uint8_t> box;             // the scan's texels: where a turned sprite can be
    void mark_cursor_thing();
    bool gated(int x, int y) const { return !pick_gate.empty() && x >= 0 && x < DS_W && pick_gate[(size_t)y * DS_W + x]; }
    void turned_sprites();
    void find_boxes();
    void take_turned();
    void check_scan() const;
    void mark_plain_sprites();
    void join_pictures();
    uint32_t r16(uint32_t a) const { return (uint32_t)(mem[a] | mem[a + 1] << 8); }
    void decode(int e);
    uint32_t tile_at(int e, const TurnedObj &o, int tcol, int trow) const;
    int match(uint64_t ref, int X, int Y, int &eng);
    bool draw_whole(int e, int n, uint64_t ref);

    // -- tiles_figures.cpp
    size_t at(int k, int x, int y) const { return (size_t)k * DS_H * LW + (size_t)y * LW + x + LX; }
    int oam_of(const FigureFrame &figure, int k, int x, int y) const;
    uint32_t figure_layer(const FigureFrame &figure, const FigureFrame::Inst &inst);
    void place_figures(FigureFrame &figure);
    void place_figure_at(const FigureFrame &figure, const std::vector<uint32_t> &fig_lay, int x, int y);

    // -- tiles_debug.cpp
    static FILE *place_log();
    void trace_place(uint64_t ref, uint32_t pl, uint64_t key) const;
    void trace_refs() const;
    void trace_art() const;
    void trace_sprites() const;
    void trace_layers() const;

    // the turned sprites
    bool decoded[2] = {false, false};
    uint32_t map1d[2] = {}, bound[2] = {};
    uint16_t obj_top = 0;   // (rows of obj_px in use: the highest OAM entry drawn whole + 1)
    bool any_drop = false;  // (reach entries to take out: obj_drop)
    int row0[DS_H], row1[DS_H];   // (each row's first and last column of the scan, inclusive; row0 > row1: none)
    bool full_scan = false, any_box = false;
    uint32_t n_boxes = 0, n_edge = 0, n_wrap = 0;   // (SM64DS_TILES_SCANCHECK: boxes, ones past a screen edge, ones the DS wraps)
    // the minigame cursor's thing
    bool picked[2][128] = {};
    std::vector<uint8_t> pick_gate;
    // the 2D effects: each entry's origin is kept with it as the stack moves
    bool track = false;
};

}  // namespace scene
