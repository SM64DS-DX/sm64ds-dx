// Running text -- a message box's, a menu's -- redrawn in the hi-res font: the tiles the game wrote its glyphs to are
// matched against this frame's strips of text, and each is drawn anew from the font's own glyphs (tiles2d_build.h).
#include "core/scene/tiles2d_build.h"

#include <cstdlib>
#include <cstring>
#include "core/pack/pack.h"

using namespace pack;

namespace scene {

// the tiles of this frame's text strips, by char address
void TileFrame::find_text() {
    tiles.text_tiles.clear();
    if (!strips) return;
    for (uint32_t si = 0; si < hp.text_count; ++si) {
        const TextStrip &t = strips[si];
        const int cw = t.font ? 16 : 8;
        auto claim = [&](uint32_t addr, int k, int half) {   // every strip written there is a candidate
            auto &v = tiles.text_tiles[addr];
            for (const TextTile &e : v) if (e.strip == si) return;
            v.push_back(TextTile{(uint16_t)si, (uint16_t)k, (uint8_t)half});
        };
        for (int i = 0; i < t.n; ++i)
            for (int k = t.x[i] / 8; k <= (t.x[i] + cw - 1) / 8 && k < 64; ++k) {
                claim(t.base + k * 32, k, 0);
                claim(t.base + (t.pitch + k) * 32, k, 1);
            }
    }
}

// the candidate (an index into cands) whose glyphs, where its strip put them, make the tile at data as it is now
// (stale and overlapping records lose; none close: the packs draw it)
TileFrame::TextMatch TileFrame::match_text(const std::vector<TextTile> &cands, uint32_t data) const {
    uint64_t have = 0;
    for (int p = 0; p < 64; ++p) have |= (uint64_t)(((mem[data + p / 2] >> ((p & 1) * 4)) & 0xF) != 0) << p;
    const int ink = __builtin_popcountll(have);
    TextMatch r;
    r.ink = ink;
    for (size_t ci = 0; ci < cands.size(); ++ci) {
        const TextTile &cand = cands[ci];
        const TextStrip &ts = strips[cand.strip];
        const int ccw = ts.font ? 16 : 8;
        uint64_t want = 0;
        for (int i = 0; i < ts.n; ++i) {
            const int dx = ts.x[i] - 8 * cand.k;
            if (dx >= 8 || dx + ccw <= 0) continue;
            auto g = g_font.glyph.find((uint32_t)ts.font << 8 | ts.code[i]);
            if (g == g_font.glyph.end()) continue;
            const int nw = g->second.w / 4, nh = g->second.h / 4;
            for (int py = 0; py < 8; ++py)
                for (int px = 0; px < 8; ++px) {
                    const int gx = px - dx, gy = py + 8 * cand.half;
                    if (gx >= 0 && gx < nw && gy < nh && g->second.ink[gy * nw + gx]) want |= 1ull << (py * 8 + px);
                }
        }
        const int err = __builtin_popcountll(want ^ have);
        if (err < r.min_err) { r.min_err = err; r.min_ci = (int)ci; }
        // a few pixels (at most half the tile's own ink); up to 12 only where that is
        // a small share of it (a sparse tile -- an icon's corner -- matches anything
        // loosely). A blank tile is never text: a stale record's few glyph pixels
        // came within 6 of nothing and drew letter scraps on the minigame menu floor
        const bool close = ink > 0 && ((err <= 6 && err * 2 <= ink) || err * 5 <= ink);
        if (close && err < r.best_err) { r.best_err = err; r.best = (int)ci; }
    }
    return r;
}

// A strip is redrawn in the glyph font only where most of its inked tiles match it:
// text in another lettering style (the minigame menu's drop-shadowed TOUCH TO
// SELECT) matches here and there by chance, and redrawing just those tiles mixed
// two styles and left scraps of the font's outline about the letters
bool TileFrame::strip_fits(uint32_t si) {
    auto v = strip_ok.find(si);
    if (v != strip_ok.end()) return v->second;
    int total = 0, fit = 0;
    for (const auto &e : tiles.text_tiles) {
        bool mine = false;
        for (const TextTile &c : e.second) mine |= c.strip == si;
        if (!mine) continue;
        bool inked = false;
        for (int p = 0; p < 32 && !inked; ++p) inked = mem[e.first + p] != 0;
        if (!inked) continue;
        ++total;
        const int b = match_text(e.second, e.first).best;
        if (b >= 0 && e.second[b].strip == si) ++fit;
    }
    return strip_ok[si] = total == 0 || fit * 2 >= total;
}

// the strip's tile the DS tile at ref is, or null: not running text, or text in a lettering style of its own
const TileFrame::TextTile *TileFrame::text_at(uint64_t ref) {
    if (!strips || (ref & 0x100)) return nullptr;
    const uint32_t data = ref_data(ref);
    auto tt = tiles.text_tiles.find(data);
    if (tt == tiles.text_tiles.end()) return nullptr;
    const std::vector<TextTile> &cands = tt->second;
    const TextMatch mt = match_text(cands, data);
    int best = mt.best, err = mt.best >= 0 ? mt.best_err : mt.min_err;
    // a near miss in a name that otherwise matches: drawn in the glyph font too (left to the
    // packs, its tile showed the DS's own lettering among the redrawn letters -- the bottoms
    // of BEHIND's B, E, N and D on star select, 7 px off; an S's edge, an apostrophe, a few px off
    // a little ink)
    if (best < 0 && mt.min_ci >= 0 && mt.ink > 0 && (mt.min_err <= 8 || (mt.min_err <= 12 && mt.min_err * 3 <= mt.ink)) &&
        strip_fits(cands[mt.min_ci].strip))
        best = mt.min_ci;
    static const bool trace = std::getenv("SM64DS_TEXT_TRACE") != nullptr;   // debugging
    if (best >= 0 && !strip_fits(cands[best].strip)) {
        if (trace) trace_text(data, cands, best, "matched, but its strip mostly does not", err);
        return nullptr;
    }
    if (trace) trace_text(data, cands, best >= 0 ? best : 0, best >= 0 ? "matched" : "unmatched", err);
    return best >= 0 ? &cands[best] : nullptr;
}

// a text tile: the glyphs over it, composed at 4x into the text region (cached by what it holds)
bool TileFrame::text_cell(uint64_t ref, UiCell &out) {
    const TextTile *tile = text_at(ref);
    if (!tile) return false;
    const TextStrip &t = strips[tile->strip];
    const int k = tile->k, half = tile->half, cw = t.font ? 16 : 8;
    uint64_t sig = 1469598103934665603ull;
    auto mixin = [&](uint64_t v) { sig = (sig ^ v) * 1099511628211ull; };
    mixin(t.font); mixin(t.color); mixin(half);
    int used = 0;
    for (int i = 0; i < t.n; ++i)
        if (t.x[i] < 8 * k + 8 && t.x[i] + cw > 8 * k) { mixin(t.code[i]); mixin((uint64_t)(t.x[i] - 8 * k) & 0xFFFF); ++used; }
    if (!used) return false;
    const int row = pal_row(ref);
    if (row < 0) return false;
    auto c = tiles.text_cells.find(sig);
    if (c == tiles.text_cells.end()) {
        if (tiles.text_next >= 64 * 64) { tiles.text_cells.clear(); tiles.text_next = 0; }   // full: start over
        const uint32_t idx = tiles.text_next++, cx = tiles.text_x0 + (idx % 64) * 32, cy = tiles.text_y0 + (idx / 64) * 32;
        uint8_t px[32 * 32 * 4] = {};
        for (int i = 0; i < t.n; ++i) {
            if (!(t.x[i] < 8 * k + 8 && t.x[i] + cw > 8 * k)) continue;
            auto g = g_font.glyph.find((uint32_t)t.font << 8 | t.code[i]);
            if (g == g_font.glyph.end()) continue;   // no ink (a space)
            const int dx = 4 * (t.x[i] - 8 * k);
            for (int ty = 0; ty < 32; ++ty) {
                const int gy = ty + 32 * half;
                if (gy >= g->second.h) break;
                for (int tx = 0; tx < 32; ++tx) {
                    const int gx = tx - dx;
                    if (gx < 0 || gx >= g->second.w) continue;
                    const uint8_t *src = &g_font.px[((size_t)(g->second.y + gy) * g_font.w + g->second.x + gx) * 4];
                    uint8_t *dst = &px[(ty * 32 + tx) * 4];
                    if (!src[3] || src[3] < dst[3]) continue;   // overlapping glyphs: the stronger ink
                    if (t.font) std::memcpy(dst, src, 4);
                    else { dst[0] = dst[1] = t.color; dst[2] = 0; dst[3] = src[3]; }
                }
            }
        }
        sink.put(TileTex::patlas, 0, 0, rect(cx, cy, 32, 32), px, 32 * 4);
        c = tiles.text_cells.emplace(sig, cx | (cy << 16)).first;
    }
    out = UiCell{c->second, (uint16_t)row, 2};
    return true;
}

}  // namespace scene
