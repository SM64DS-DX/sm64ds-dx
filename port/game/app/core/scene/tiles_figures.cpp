// A minigame's 3D figures in the sprites' stack (mg_figures.h, tiles2d_build.h): where a figure's sprites have no
// pixel, entries of its own over its model's whole box, in the stack where the DS would put it among the other sprites
// (priority, then OAM order) -- a model is not cut to its sprites' boxes, and the sprites the DS drew in front of it stay
// in front; one figure entry a pixel (the front one: they all draw the one picture, where the figures overlap the front
// one shows)
#include "core/scene/tiles2d_build.h"

#include <algorithm>
#include <cstring>
#include "core/scene/mg_figures.h"

namespace scene {

// a map texel that is a figure's
static bool is_fig(const uint16_t *m) { return (m[2] & 0x200) && m[0] == Tiles2D::kFigureCell && (m[1] >> 14) == 3; }

// a box in DS pixels, cut to the screen
static void clip(const float *b, int &x0, int &y0, int &x1, int &y1) {
    x0 = std::max(0, (int)b[0]); y0 = std::max(0, (int)b[1]);
    x1 = std::min(DS_W, (int)(b[0] + b[2])); y1 = std::min(DS_H, (int)(b[1] + b[3]));
}

// the OAM entry of the sprite in slot k at (x, y), -1: not this figure's engine's, or not found
int ScreenTiles::oam_of(const FigureFrame &figure, int k, int x, int y) const {
    const uint16_t *m = &tiles.lmap_px[at(k, x, y) * 4];
    const uint64_t r = tr->ref[k][y * DS_W + x];
    const uint32_t data = ref_data(r);
    // (this figure's engine's sprites only: the other engine's numbers its sprites the same)
    const uint32_t ov = figure.engine ? 0x06600000u : 0x06400000u;
    if (data < ov || data >= ov + (figure.engine ? 0x20000u : 0x40000u)) return -1;
    if (is_fig(m) && (m[3] & 0x8000)) return (int)(m[3] & 0x7F);   // (an affine sprite's, named above)
    return (r >> 58) ? -1 : figure.oam_at(data, x, y, (int)(r & 7), (int)((r >> 3) & 7));
}

// a figure's layer (its effects and priority, from a pixel of its own sprites here), 0: not on this screen
uint32_t ScreenTiles::figure_layer(const FigureFrame &figure, const FigureFrame::Inst &inst) {
    uint32_t lay = 0;
    int x0, y0, x1, y1;
    clip(inst.box, x0, y0, x1, y1);
    for (int y = y0; y < y1 && !lay; ++y)
        for (int x = x0; x < x1 && !lay; ++x)
            for (int k = 4; k < LAYER_SLOTS; ++k) {
                const uint32_t l = tiles.llay_px[at(k, x, y)];
                if (!(l & 0x40000000u)) break;
                if (!is_fig(&tiles.lmap_px[at(k, x, y) * 4])) continue;
                const int n = oam_of(figure, k, x, y);
                if (n >= 0 && std::find(inst.pieces.begin(), inst.pieces.end(), n) != inst.pieces.end()) { lay = l; break; }
            }
    // (a figure's layer kept for its effects once its sprites are gone -- mg_figures gives those a box of
    //  their own, no pieces: a blast's smoke after its last sprite -- on the screen it was on only)
    const uint64_t ok = (uint64_t)figure.engine << 40 | (uint64_t)s << 32 | inst.owner;
    if (lay) {
        if (tiles.fig_owner_lay.size() > 4096) tiles.fig_owner_lay.clear();
        tiles.fig_owner_lay[ok] = lay;
    } else if (inst.pieces.empty()) {
        const auto ol = tiles.fig_owner_lay.find(ok);
        if (ol != tiles.fig_owner_lay.end()) lay = ol->second;
    }
    return lay;
}

void ScreenTiles::place_figures(FigureFrame &figure) {
    const size_t ni = figure.insts.size();
    std::vector<uint32_t> fig_lay(ni, 0);
    for (size_t f = 0; f < ni; ++f) fig_lay[f] = figure_layer(figure, figure.insts[f]);
    if (std::none_of(fig_lay.begin(), fig_lay.end(), [](uint32_t l) { return l != 0; })) return;
    figure.screen = s;
    int ux0, uy0, ux1, uy1;
    clip(figure.box, ux0, uy0, ux1, uy1);
    for (int y = uy0; y < uy1; ++y)
        for (int x = ux0; x < ux1; ++x) place_figure_at(figure, fig_lay, x, y);
}

// one pixel of the figures' boxes: their one entry in the sprites' stack there
void ScreenTiles::place_figure_at(const FigureFrame &figure, const std::vector<uint32_t> &fig_lay, int x, int y) {
    int f = -1;   // the front figure whose box is here
    for (size_t g = 0; g < figure.insts.size() && f < 0; ++g) {
        const float *b = figure.insts[g].box;
        if (fig_lay[g] && x >= b[0] && x < b[0] + b[2] && y >= b[1] && y < b[1] + b[3]) f = (int)g;
    }
    int pos = -1, seen = 0, front_pr = -1;   // (front_pr: a "front" sprite's priority behind the figure's)
    uint32_t *first = nullptr;   // (the figure entry kept here)
    for (int k = 4; k < LAYER_SLOTS; ++k) {
        uint16_t *m = &tiles.lmap_px[at(k, x, y) * 4];
        uint32_t &l = tiles.llay_px[at(k, x, y)];
        if (!(l & 0x40000000u)) { if (pos < 0) pos = k; break; }
        if (is_fig(m)) {
            // another here: dropped -- its solid pixel the kept one's (the DS drew a sprite of the
            // figure here, so the DS's colour is the old sprite's: the summary must not fall back to it)
            if (seen++) { if ((l & 0x8000u) && first) *first |= 0x8000u; m[2] = 0; l &= ~0x8000u; }
            else first = &l;
            continue;
        }
        if (pos >= 0 || seen || f < 0) continue;
        // another sprite: in front of the figure, or behind it
        const int n = oam_of(figure, k, x, y);
        if (n < 0) continue;   // (not found: kept in front)
        const int pr = (int)((l >> 28) & 3);
        const FigureFrame::Inst &in = figure.insts[f];
        if (in.front_pals) {   // (its figure's "front": these palettes' sprites kept in front)
            bool front = false;
            for (const FigureFrame::Obj &o : figure.objs)
                if (o.n == n) { front = !o.bpp8 && (in.front_pals >> o.pal & 1u); break; }
            if (front) {   // (drawn by priority: the figure's entry here goes back to its priority)
                if (pr > in.prio) front_pr = std::max(front_pr, pr);
                continue;
            }
        }
        if (pr > in.prio || (pr == in.prio && n > in.oam)) pos = k;
    }
    if (seen || f < 0 || pos < 0) return;
    {   // (the cursor's thing's marks move down with their entries)
        uint8_t &pk = tiles.lpick_px[(size_t)y * LW + x + LX];
        const uint8_t below = (uint8_t)(pk & (0xFFu << pos)), above = (uint8_t)(pk & ~(0xFFu << pos));
        pk = (uint8_t)(above | (below << 1));
    }
    for (int k = LAYER_SLOTS - 1; k > pos; --k) {
        tiles.llay_px[at(k, x, y)] = tiles.llay_px[at(k - 1, x, y)];
        std::memcpy(&tiles.lmap_px[at(k, x, y) * 4], &tiles.lmap_px[at(k - 1, x, y) * 4], 8);
        if (track) tiles.lsrc[at(k, x, y)] = tiles.lsrc[at(k - 1, x, y)];
    }
    if (track) tiles.lsrc[at(pos, x, y)] = (uint16_t)(0x8000u | (uint32_t)figure.engine << 8 | (uint32_t)(f & 0xFF));
    tiles.llay_px[at(pos, x, y)] = (fig_lay[f] & 0x3FFF0000u) | 0x40000000u;   // (not solid, no DS colour)
    if (front_pr >= 0)   // (behind a "front" sprite at a lower priority: at its priority, after it)
        tiles.llay_px[at(pos, x, y)] = (tiles.llay_px[at(pos, x, y)] & ~0x30000000u) | (uint32_t)front_pr << 28;
    uint16_t *m = &tiles.lmap_px[at(pos, x, y) * 4];
    m[0] = (uint16_t)Tiles2D::kFigureCell;
    m[1] = (uint16_t)(3u << 14);
    m[2] = 0x200;
    m[3] = 0;
}

}  // namespace scene
