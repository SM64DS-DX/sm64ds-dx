// A 2D tile's art: found in the packs, or in the art kept for one place only (tiles2d_build.h).
#include "core/scene/tiles2d_build.h"

#include <algorithm>
#include <cstdlib>
#include "core/app/session.h"
#include "core/input/replay.h"
#include "core/pack/pack.h"
#include "core/settings/settings.h"

using namespace pack;

namespace scene {

void TileFrame::start() {
    tiles.cell_by_ref.reset(4096);
    tiles.cell_by_place.reset(1024);
    load_pad_regions();
    tiles.pal_row_of.clear();
    tiles.pal_rows.clear();
}

// a minigame's characters in real-time 3D (mg_figures.h): their sprites' tiles drawn from the figures' picture
void TileFrame::find_figures() {
    for (int e = 0; e < 2; ++e) {
        FigureFrame &figure = tiles.figures[e];
        figure.on = false;
        figure.screen = -1;
        // (a minigame's by its number; elsewhere the game's scene -- star select's face -- when the table has figures there)
        const uint32_t fig_scene = minigame_scene(hp) ? minigame_scene(hp) : hp.scene;
        if (g_set.mg_models && fig_scene) {
            static MgFigures figs_of[8][2];   // (each renderer's, each engine's: a part's, co-op's 2D, a minigame's gap and other turn)
            figs_of[in.split_index & 7][e].frame(in.mem, hp, fig_scene, e, figure);
            if (figure.on)
                for (uint64_t tk : figure.tile_keys)
                    for (uint64_t f = 0; f < 0x100; f += 0x40) tiles.cell_by_ref.get(tk | f) = UiCell{Tiles2D::kFigureCell, 0, 3};   // (any flips)
        }
    }
}

// this tile's palette's row in paltex (-1: none free)
int TileFrame::pal_row(uint64_t ref) {
    const uint64_t pk = (((ref >> 34) & 0xFFFFFF) << 1) | ((ref & 0x100) ? 1ull << 32 : 0);
    auto r = tiles.pal_row_of.find(pk);
    if (r == tiles.pal_row_of.end() && tiles.pal_rows.size() < 2048) {
        r = tiles.pal_row_of.emplace(pk, (uint16_t)tiles.pal_rows.size()).first;
        tiles.pal_rows.push_back(pk);
    }
    return r == tiles.pal_row_of.end() ? -1 : r->second;
}

void TileFrame::put_palettes() {
    if (tiles.pal_rows.empty()) return;
    std::vector<uint16_t> rows(tiles.pal_rows.size() * 256, 0);
    for (size_t r = 0; r < tiles.pal_rows.size(); ++r) {
        const uint32_t pal = 0x05000000u + (uint32_t)(tiles.pal_rows[r] & 0xFFFFFFFFu);
        const int n = (tiles.pal_rows[r] >> 32) ? 256 : 16;
        for (int k = 0; k < n; ++k) rows[r * 256 + k] = (uint16_t)(mem[pal + k * 2] | (mem[pal + k * 2 + 1] << 8));
    }
    sink.put(TileTex::paltex, 0, 0, rect(0, 0, 256, tiles.pal_rows.size()), rows.data(), 256 * 2);
}

bool TileFrame::resolve(uint64_t ref, uint16_t *m, int s, const uint64_t *content) {
    m[2] = 0;
    if (!ref) return false;
    ref |= 0x200;   // (a clear texel's tile: looked up as any other)
    const uint64_t tile = ref & kCacheMask;   // the tile, palette and flips: not the texel or affine bits
    if (const UiCell *known = tiles.cell_by_ref.find(tile)) return fill(*known, ref, m);
    if (ref & 0x100)   // (a figure's 256-colour sprite: by its tile data, any palette)
        for (const FigureFrame &fg : tiles.figures)
            if (fg.on && std::binary_search(fg.data8.begin(), fg.data8.end(), (uint32_t)((ref >> 10) & 0xFFFFF))) {
                const UiCell uc{Tiles2D::kFigureCell, 0, 3};
                tiles.cell_by_ref.put_new(tile, uc);
                return fill(uc, ref, m);
            }
    const uint64_t key = content ? *content : ui_tile_key(mem, ref);
    const UiCell uc = find_cell(ref, key, s);
    static const bool dumping = std::getenv("SM64DS_UI_DUMP") != nullptr;
    if (dumping) dump_tile(ref, key, uc, s);
    tiles.cell_by_ref.put_new(tile, uc);
    ++(uc.cell == ~0u ? tiles.misses : uc.src == 2 ? tiles.pal_hits : tiles.hits);
    return fill(uc, ref, m);
}

// art for this tile in this place only (ui_scoped.json); cell ~0u: none
TileFrame::UiCell TileFrame::find_scoped(uint64_t ref, uint64_t key) const {
    if (tiles.scoped.empty()) return UiCell{~0u, 0, 0};
    const uint32_t data = ref_data(ref), pal = ref_pal(ref);
    // this minigame's own first (in a game), then any place's
    const uint32_t mg_scene = minigame_scene(hp);
    auto sc = tiles.scoped.end();
    if (auto wa = tiles.with_at.find(data); wa != tiles.with_at.end())   // while one sheet is loaded ("with")
        for (uint32_t pa : wa->second)
            if ((sc = tiles.scoped.find(ui_with_key(key, data, pal, pa, ui_vram_pat(mem, pa)))) != tiles.scoped.end()) break;
    if (sc == tiles.scoped.end() && mg_scene) sc = tiles.scoped.find(ui_scoped_key(key, data, pal, mg_scene));
    if (sc == tiles.scoped.end()) sc = tiles.scoped.find(ui_scoped_key(key, data, pal));
    // (a minigame's sprites are on both screens' engines, and its art may name them on one: Slides' heads)
    if (sc == tiles.scoped.end() && mg_scene && (data & 0xFFC00000u) == 0x06400000u && (pal & 0xFFFFFA00u) == 0x05000200u)
        sc = tiles.scoped.find(ui_scoped_key(key, data ^ 0x200000u, pal ^ 0x400u, mg_scene));
    if (uint32_t cr, cc; sc == tiles.scoped.end() && menu_card_cell(data, cr, cc)) {   // a menu card's place
        const uint64_t ph = menu_card_pal(mem, pal);
        if (cc > 0) sc = tiles.scoped.find(ui_card_key(key, cr, cc, ph, ui_tile_key(mem, ref - (1ull << 10))));
        if (sc == tiles.scoped.end()) sc = tiles.scoped.find(ui_card_key(key, cr, cc, ph));
    }
    return sc != tiles.scoped.end() ? Tiles2D::scoped_cell(sc->second) : UiCell{~0u, 0, 0};
}

// the colour pack (per-palette art), the palette pack's plain tiles, then its indexed ones
TileFrame::UiCell TileFrame::find_cell(uint64_t ref, uint64_t key, int s) {
    UiCell uc = find_scoped(ref, key);
    static const bool force_pad = std::getenv("SM64DS_PAD_PROMPTS") != nullptr;   // scripted runs: as with a controller
    const bool pad = (g_pad_connected || touchless() || force_pad) && in_pad_region(s, ref);
    if (uc.cell != ~0u) {
        // its own art in this place (ui_scoped.json)
    } else if (text_cell(ref, uc)) {
        // running text, from the hi-res font (ahead of the packs)
    } else if (auto p0 = pad ? g_ui.cell.find(key ^ kPadArtSalt) : g_ui.cell.end(); p0 != g_ui.cell.end()) {
        uc = UiCell{p0->second, 0, 0};                         // a controller's prompt, colour pack
    } else if (auto p1 = pad ? g_uip.cell.find(key ^ kPadArtSalt) : g_uip.cell.end(); p1 != g_uip.cell.end()) {
        uc = UiCell{p1->second, 0, 1};
    } else if (auto m1 = (ref & 0xC0) ? g_uip.cell.find(key ^ kMirrorArtSalt * ((ref >> 6) & 3)) : g_uip.cell.end();
               m1 != g_uip.cell.end()) {
        uc = UiCell{m1->second, 0, 1};                         // its own art where the map mirrors it
    } else if (auto c0 = g_ui.cell.find(key); c0 != g_ui.cell.end()) {
        uc = UiCell{c0->second, 0, 0};
    } else if (auto c1 = g_uip.cell.find(key); c1 != g_uip.cell.end()) {
        uc = UiCell{c1->second, 0, 1};
    } else if (!g_uip.icell.empty()) {
        auto c2 = g_uip.icell.end();
        if (pad) c2 = g_uip.icell.find(ui_index_key(mem, ref) ^ kPadArtSalt);   // a controller's prompt, indexed
        if (c2 == g_uip.icell.end()) c2 = g_uip.icell.find(ui_index_key(mem, ref));
        if (c2 != g_uip.icell.end()) {
            const int row = pal_row(ref);
            if (row >= 0) uc = UiCell{c2->second, (uint16_t)row, 2};
        }
    }
    return uc;
}

}  // namespace scene
