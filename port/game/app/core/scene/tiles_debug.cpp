// The 2D tiles' traces (tiles2d_build.h), each off unless its environment variable is set (docs/TESTING.md).
// Nothing here changes the picture.
#include "core/scene/tiles2d_build.h"

#include <cstdio>
#include <cstdlib>
#include "core/pack/pack.h"

using namespace pack;

namespace scene {

// SM64DS_UI_DUMP=file: every tile met -- frame, key, bpp, data, palette, hit/miss, screen (0 top), 64 indices, 16/256 colours
void TileFrame::dump_tile(uint64_t ref, uint64_t key, const UiCell &uc, int s) const {
    static FILE *dump = std::getenv("SM64DS_UI_DUMP") ? std::fopen(std::getenv("SM64DS_UI_DUMP"), "w") : nullptr;
    // SM64DS_UI_DUMP_FROM=N: only from game frame N (with SM64DS_UPLOAD_EVERY, every frame after it)
    static const unsigned dump_from = std::getenv("SM64DS_UI_DUMP_FROM") ? (unsigned)std::atoi(std::getenv("SM64DS_UI_DUMP_FROM")) : 0;
    if (!dump || hp.frame < dump_from) return;
    const uint32_t data = ref_data(ref), pal = ref_pal(ref);
    const bool bpp8 = ref & 0x100;
    std::fprintf(dump, "%u %016llx %d %08x %08x %s %d ", hp.frame, (unsigned long long)key, bpp8 ? 8 : 4, data,
                 pal, uc.cell == ~0u ? "miss" : uc.src == 2 && tiles.text_ok && (uc.cell >> 16 & 0x3FFF) >= tiles.text_y0 && (uc.cell >> 16 & 0x3FFF) < tiles.text_y0 + 2048 &&
                 (uc.cell & 0xFFFF) >= tiles.text_x0 && (uc.cell & 0xFFFF) < tiles.text_x0 + 2048 ? "text" : uc.src == 2 ? "pal" : "hit", s);
    for (int k = 0; k < 64; ++k)
        std::fprintf(dump, "%02x", bpp8 ? mem[data + k] : (mem[data + k / 2] >> ((k & 1) * 4)) & 0xF);
    std::fprintf(dump, " ");
    for (int k = 0; k < (bpp8 ? 256 : 16); ++k)
        std::fprintf(dump, "%04x", mem[pal + k * 2] | (mem[pal + k * 2 + 1] << 8));
    std::fprintf(dump, "\n");
    std::fflush(dump);
}

// SM64DS_TEXT_TRACE: a running text tile and the strip taken for it (cands[which]), or that none is near enough
void TileFrame::trace_text(uint32_t data, const std::vector<TextTile> &cands, int which, const char *what, int err) const {
    const TextTile &c = cands[which];
    const TextStrip &ts = strips[c.strip];
    std::fprintf(stderr, "text: tile %08x (%zu candidates) %s, %d px off; strip %08x font %d k %d half %d codes", data, cands.size(), what, err,
                 ts.base, ts.font, c.k, c.half);
    for (int i = 0; i < ts.n; ++i)
        if (ts.x[i] - 8 * c.k < 8 && ts.x[i] - 8 * c.k + (ts.font ? 16 : 8) > 0) std::fprintf(stderr, " %d@%d", ts.code[i], ts.x[i]);
    std::fprintf(stderr, "\n");
}

// SM64DS_PLACE_LOG=file (tools): in any minigame, each place met (frame, screen, scene, map entry, tile key, tile
// data, palette, flips) -- what a "place" entry names (scene, place, key)
FILE *ScreenTiles::place_log() {
    static FILE *log = std::getenv("SM64DS_PLACE_LOG") ? std::fopen(std::getenv("SM64DS_PLACE_LOG"), "w") : nullptr;
    return log;
}
void ScreenTiles::trace_place(uint64_t ref, uint32_t pl, uint64_t key) const {
    std::fprintf(place_log(), "%u %d %03x %08x %016llx %08x %08x %d\n", hp.frame, s, place_scene, pl,
                 (unsigned long long)key, ref_data(ref), ref_pal(ref), (int)((ref >> 6) & 3));
}

// SM64DS_REF_AT="x0,y0,x1,y1[,screen]" (debugging): a screen's layers per pixel there (the top's unless screen 1)
// -- each present slot's tile (OBJ tile number, palette address, texel) and TileRefs::lay
void ScreenTiles::trace_refs() const {
    if (const char *ra = std::getenv("SM64DS_REF_AT")) {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0, rs = 0;
        if (std::sscanf(ra, "%d,%d,%d,%d,%d", &x0, &y0, &x1, &y1, &rs) >= 4 && rs == s)
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const int i = y * DS_W + x;
                    std::fprintf(stderr, "refat %u s%d %d,%d: pix %08x zone %x", hp.frame, s, x, y, tr->pix[i], tr->zone[i]);
                    for (int k = 0; k < LAYER_SLOTS; ++k) {
                        const uint32_t l = tr->lay[k][i];
                        if (!(l & 0x40000000u)) continue;
                        const uint64_t r = tr->ref[k][i];
                        const uint32_t data = ref_data(r), pal = ref_pal(r);
                        if (r) std::fprintf(stderr, " [%d t%d/%x/(%d,%d)%s lay %08x]", k, (int)((data - 0x06400000u) / 32), pal & 0xFFF, (int)(r & 7),
                                            (int)((r >> 3) & 7), (r & 0x200) ? "" : " clear", l);
                        else std::fprintf(stderr, " [%d - lay %08x]", k, l);
                    }
                    std::fprintf(stderr, "\n");
                }
    }
}

// (and which of those layers found hi-res art)
void ScreenTiles::trace_art() const {
    if (const char *ra = std::getenv("SM64DS_REF_AT")) {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0, rs = 0;
        if (std::sscanf(ra, "%d,%d,%d,%d,%d", &x0, &y0, &x1, &y1, &rs) >= 4 && rs == s)
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const size_t q = (size_t)y * LW + x + LX;
                    std::fprintf(stderr, "refart %u s%d %d,%d: pix %08x art", hp.frame, s, x, y, tiles.lpix_px[q]);
                    for (int k = 0; k < LSLICES; ++k)
                        if (tiles.lmap_px[((size_t)k * DS_H * LW + q) * 4 + 2] & 0x200) std::fprintf(stderr, " %d", k);
                    std::fprintf(stderr, "\n");
                }
    }
}

// SM64DS_SPRITE_TRACE: the whole-sprite replacements
void ScreenTiles::trace_sprites() const {
    if (std::getenv("SM64DS_SPRITE_TRACE") && s == 1)
        std::fprintf(stderr, "sprites %u: %u overrides on screen %u (cells %08x %08x) %d,%d,%d\n", hp.frame, hp.sprite_ovr_n, hp.sprite_ovr_screen,
                     tiles.sprite_ovr_cells[1][15], tiles.sprite_ovr_cells[2][15], hp.sprite_ovr[0][0], hp.sprite_ovr[0][1], hp.sprite_ovr[0][2]);
}

// SM64DS_LAYER_TRACE: the layers each screen draws (and the margins' edge-carried pixels)
void ScreenTiles::trace_layers() const {
    if (std::getenv("SM64DS_LAYER_TRACE")) {
        int carried = 0;
        for (int i = 0; wm && i < DS_H * 2 * LX; ++i) carried += (wm->pix[i] >> 13) & 1;
        std::fprintf(stderr, "sm64ds: frame %u screen %d: passes %08x 3D %d margins %d carried %d\n", hp.frame, s, tiles.passes[s], (int)tiles.any3d[s],
                     wm != nullptr, carried);
    }
}

}  // namespace scene
