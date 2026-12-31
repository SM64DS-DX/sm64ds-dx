// One screen's 2D layers, from the tiles the game drew to the maps the 2D shader reads (tiles2d_build.h).
#include "core/scene/tiles2d_build.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include "core/pack/pack.h"
#include "core/scene/mg_figures.h"
#include "platform/platform.h"

using namespace pack;

namespace scene {

ScreenTiles::ScreenTiles(TileFrame &f, int screen, uint32_t refs)
    : frame(f), tiles(f.tiles), in(f.in), sink(f.sink), hp(f.hp), mem(f.mem), s(screen),
      tr(reinterpret_cast<const TileRefs *>(f.in.mem + refs)),
      wm(f.in.wide[screen] ? reinterpret_cast<const WideMargins *>(f.in.mem + (screen ? f.hp.wide_bottom : f.hp.wide_top)) : nullptr),
      LX(wm ? wm->side() : WIDE_M), LW(DS_W + 2 * LX), cols(wm ? LW : DS_W), place_scene(minigame_scene(f.hp)),
      place_on(place_scene && (((f.tiles.place_scenes >> (place_scene - 0x168u)) & 1) || place_log())),
      wide_on(wm && (((f.hp.wide_play >> screen) & 1) || !place_scene) && f.tiles.wide_scenes.count(wide_scene(f.hp)) != 0) {}

void ScreenTiles::build() {
    trace_refs();
    if (blank()) return;
    find_tiles();
    mark_cursor_thing();
    turned_sprites();
    lay_out();
    close_gaps();
    for (FigureFrame &figure : tiles.figures)
        if (figure.on && figure.screen < 0) place_figures(figure);
    replace_sprites();
    const bool any = sum_up();
    trace_art();
    if (!any) return;
    if (track)   // the 2D effects on this screen: from the layer maps as they will be drawn
        fx2d_frame(*tiles.fx_set, mem, tr, Fx2DLayers{tiles.llay_px.data(), tiles.lsrc.data(), tiles.figures, &hp, LX, &tiles.art_emit}, s, place_scene, hp.frame, tiles.fx[s]);
    for (int l = 0; l < 40; ++l)
        for (int k = 0; k < 4; ++k) tiles.affine[s][l][k] = tr->affine[l][k] / 256.0f;
    put();
    tiles.ready[s] = true;
    tiles.wm_ready[s] = wm != nullptr;
}

// A screen with nothing for the 2D to draw (VS play's top screens: the 3D, and the host's own HUD): no layer texel
// with a tile, on the screen or in its margins, and no figure, whole-sprite replacement or wide picture. The full
// build would resolve nothing (a texel with no tile only gets m[2] = 0, rewritten by the next screen's build),
// match no turned sprite, find no art and stage nothing -- ready stays false and the compose draws the DS's
// picture -- so it is left out. SM64DS_TILES_FULLBUILD=1: built anyway (comparisons)
bool ScreenTiles::blank() const {
    static const bool full_build = std::getenv("SM64DS_TILES_FULLBUILD") != nullptr;
    if (full_build || wide_on || tiles.figures[0].on || tiles.figures[1].on || (hp.sprite_ovr_n && (int)hp.sprite_ovr_screen == s)) return false;
    uint64_t drawn = 0;
    for (int k = 0; k < LAYER_SLOTS && !drawn; ++k)
        for (int i = 0; i < DS_PX; ++i) drawn |= (tr->lay[k][i] & 0x40000000u) ? tr->ref[k][i] : 0;
    for (int k = 0; wm && k < LAYER_SLOTS && !drawn; ++k)
        for (int i = 0; i < DS_H * 2 * LX; ++i) drawn |= (wm->lay[k][i] & 0x40000000u) ? wm->ref[k][i] : 0;
    return !drawn;
}

// the map entry a text BG's texel comes from (its VRAM address), 0 none or no per-place art here
uint32_t ScreenTiles::place_of(int k, int y, int c, uint64_t ref) const {
    if (!place_on || k >= 4 || !ref || (ref >> 58)) return 0;
    const uint64_t bl = tr->bgline[k][y];
    if (!(bl & (1u << 21))) return 0;
    const int x = c - LX, w = (bl & (1u << 18)) ? 512 : 256;
    const int xx = (((bl & (1u << 20)) ? std::clamp(x, 0, DS_W - 1) : x) + (int)(bl & 0x1FF)) & (w - 1);
    const int yy = (int)((bl >> 9) & 0x1FF);
    int block = 0;
    if (w == 512 && xx >= 256) block += 1;
    if ((bl & (1u << 19)) && yy >= 256) block += w == 512 ? 2 : 1;
    return (uint32_t)(bl >> 32) + (uint32_t)block * 0x800u + (uint32_t)(((yy >> 3) & 31) * 32 + ((xx >> 3) & 31)) * 2u;
}

// a margin's texel (play's, or a menu's) of a BG layer the DS stretches there (no tile: its edge column's colour), from the
// layer's wide picture (textures/ui_wide: ui_wide_key) at its place on the layer -- false: none (as it was)
bool ScreenTiles::wide_texel(int k, int y, int c, uint16_t *m) const {
    if (!wide_on || k >= 4 || (c >= LX && c < LX + DS_W)) return false;
    const uint32_t l = wm->lay[k][y * 2 * LX + (c < LX ? c : c - DS_W)];
    if ((l & 0x40008000u) != 0x40008000u) return false;   // (the layer shows here, with colour)
    const uint64_t bl = tr->bgline[k][y];
    if (!(bl & (1u << 21))) return false;
    const int bx = c - LX + (int)(bl & 0x1FF), by = (int)((bl >> 9) & 0x1FF);
    if (by >= DS_H) return false;
    const int tx = bx >= 0 ? bx / 8 : -((7 - bx) / 8);
    auto it = tiles.wide.find(ui_wide_key(wide_scene(hp), (uint32_t)(bl >> 32), tx, by / 8));
    if (it == tiles.wide.end()) return false;
    m[2] = 0;
    return TileFrame::fill(Tiles2D::scoped_cell(it->second),
                (uint64_t)((bx - tx * 8) | (by & 7) << 3), m);
}

// (texel j's, as texel() reads it: a margin's)
bool ScreenTiles::wide_at(int j, uint16_t *m) const {
    const int k = j / (cols * DS_H), r = j - k * cols * DS_H, y = r / cols, cc = r - y * cols;
    return wide_texel(k, y, wm ? cc : cc + LX, m);
}

static uint64_t place_cache_key(uint64_t ref, uint32_t pl) {
    return ((ref | 0x200) & kCacheMask) * 0x9E3779B97F4A7C15ull ^ (uint64_t)pl * 0xC2B2AE3D27D4EB4Full;
}

// a texel with a map entry: that place's art, else its tile's (resolve)
bool ScreenTiles::resolve_place(uint64_t ref, uint32_t pl, uint16_t *m) {
    const uint64_t pk = place_cache_key(ref, pl);
    auto it = tiles.cell_by_place.find(pk);
    if (it == tiles.cell_by_place.end()) {
        UiCell uc{~0u, 0, 255};
        const uint64_t key = ui_tile_key(mem, ref | 0x200);
        if (auto sc = tiles.places.find(ui_place_key(key, pl, place_scene)); sc != tiles.places.end())
            uc = Tiles2D::scoped_cell(sc->second);
        else if (sc = tiles.places.find(ui_place_key(0, pl, place_scene)); sc != tiles.places.end())
            uc = Tiles2D::scoped_cell(sc->second), uc.upside_down = true;   // (ui_place_above)
        else if (const uint32_t from = ui_place_borrowed(pl, place_scene)) {   // (another place's tile, its palette and its flips)
            const auto entry = [&](uint32_t a) { return (uint32_t)mem[a] | (uint32_t)mem[a + 1] << 8; };
            const uint32_t here = entry(pl), there = entry(from), flips = here ^ there;
            const uint64_t as = ref + ((uint64_t)(int64_t)((int)(there & 0x3FF) - (int)(here & 0x3FF)) << 10) +
                                ((uint64_t)(int64_t)((int)(there >> 12) - (int)(here >> 12)) << 38);
            if (sc = tiles.places.find(ui_place_key(ui_tile_key(mem, (as & ~0xC0ull) | (there >> 4 & 0xC0) | 0x200), from, place_scene)); sc != tiles.places.end())
                uc = Tiles2D::scoped_cell(sc->second), uc.upside_down = flips & 0x800, uc.mirrored = flips & 0x400;
        }
        if (place_log()) trace_place(ref, pl, key);
        it = tiles.cell_by_place.emplace(pk, uc).first;
    }
    if (it->second.src == 255) return resolve(ref, m);
    m[2] = 0;
    return TileFrame::fill(it->second, ref, m);
}

// every texel's art, on all cores: the tiles already met this frame (the map only read), each chunk listing the texels
// whose tile is new; then those in order on this thread, so the cells, palette rows and counts come out the same
// (SM64DS_TILES_SERIAL=1: all on one)
void ScreenTiles::find_tiles() {
    constexpr int kChunks = 16;
    const int kTexels = LAYER_SLOTS * cols * DS_H, kPer = (kTexels + kChunks - 1) / kChunks;
    static const bool tiles_serial = std::getenv("SM64DS_TILES_SERIAL") != nullptr;
    if (tiles_serial) {
        for (int j = 0; j < kTexels; ++j) {
            uint64_t ref; uint16_t *m; uint32_t pl;
            texel(j, ref, m, pl);
            if (!ref && wide_on && wide_at(j, m)) continue;
            if (pl) resolve_place(ref, pl, m);
            else resolve(ref, m);
        }
        return;
    }
    static std::vector<int> fresh_of[4][kChunks];   // (each renderer's: theirs may build at once)
    auto &fresh = fresh_of[in.split_index & 3];
    const auto &known = tiles.cell_by_ref;
    const auto &known_place = tiles.cell_by_place;
    auto chunk = [&](size_t c) {
        fresh[c].clear();
        for (int j = (int)c * kPer, e = std::min(j + kPer, kTexels); j < e; ++j) {
            uint64_t ref; uint16_t *m; uint32_t pl;
            texel(j, ref, m, pl);
            m[2] = 0;
            if (!ref) {
                if (wide_on) wide_at(j, m);
                continue;
            }
            if (pl) {
                auto ip = known_place.find(place_cache_key(ref, pl));
                if (ip == known_place.end()) { fresh[c].push_back(j); continue; }
                if (ip->second.src != 255) { TileFrame::fill(ip->second, ref, m); continue; }
            }
            auto it = known.find((ref | 0x200) & kCacheMask);
            if (it == known.end()) { fresh[c].push_back(j); continue; }
            TileFrame::fill(it->second, ref, m);
        }
    };
    plat::tasks().parallel_for(kChunks, [&](size_t c) { chunk(c); }, plat::Priority::inherit);
    for (int c = 0; c < kChunks; ++c)
        for (int j : fresh[c]) {
            uint64_t ref; uint16_t *m; uint32_t pl;
            texel(j, ref, m, pl);
            if (pl) resolve_place(ref, pl, m);
            else resolve(ref, m);
        }
}

// the layers' TileRefs::lay and pix, LW wide (the margins' columns from WideMargins, else none)
void ScreenTiles::lay_out() {
    for (int y = 0; y < DS_H; ++y) {
        for (int k = 0; k < LAYER_SLOTS; ++k) {
            uint32_t *row = &tiles.llay_px[(size_t)k * DS_H * LW + (size_t)y * LW];
            std::memcpy(row + LX, &tr->lay[k][y * DS_W], DS_W * 4);
            if (wm) {
                std::memcpy(row, &wm->lay[k][y * 2 * LX], LX * 4);
                std::memcpy(row + LX + DS_W, &wm->lay[k][y * 2 * LX + LX], LX * 4);
            } else {
                std::memset(row, 0, LX * 4);
                std::memset(row + LX + DS_W, 0, LX * 4);
            }
        }
        uint32_t *prow = &tiles.lpix_px[(size_t)y * LW];
        std::memcpy(prow + LX, &tr->pix[y * DS_W], DS_W * 4);
        if (wm) {
            std::memcpy(prow, &wm->pix[y * 2 * LX], LX * 4);
            std::memcpy(prow + LX + DS_W, &wm->pix[y * 2 * LX + LX], LX * 4);
        } else {
            std::memset(prow, 0, LX * 4);
            std::memset(prow + LX + DS_W, 0, LX * 4);
        }
    }
    // (the 2D effects: each entry's origin, kept with it as the stack moves below)
    track = tiles.fx_set && !tiles.fx_set->empty();
    if (track) {
        tiles.lsrc.assign((size_t)LAYER_SLOTS * DS_H * LW, 0);
        for (int k = 0; k < LAYER_SLOTS; ++k)
            for (int i = 0; i < DS_PX; ++i)
                if (tr->lay[k][i] & 0x40000000u) tiles.lsrc[(size_t)k * DS_H * LW + (size_t)(i / DS_W) * LW + LX + i % DS_W] = (uint16_t)(1 + k);
    }
}

// the reach entries of sprites drawn as the DS samples them, taken out: the sprites beneath each move up a slot,
// as they were without them (the DS colours' filter reads a layer's neighbours in the same slot)
void ScreenTiles::close_gaps() {
    if (!any_drop) return;
    for (size_t q = 0; q < (size_t)DS_H * LW; ++q) {
        const uint8_t d = tiles.obj_drop[q];
        if (!d) continue;
        tiles.obj_drop[q] = 0;
        int to = 4;
        const uint8_t pb = tiles.lpick_px[q];
        uint8_t nb = pb & 15;
        for (int k = 4; k < LAYER_SLOTS; ++k) {
            if ((d >> (k - 4)) & 1) continue;
            if ((pb >> k) & 1) nb |= (uint8_t)(1u << to);
            if (to != k) {
                tiles.llay_px[(size_t)to * DS_H * LW + q] = tiles.llay_px[(size_t)k * DS_H * LW + q];
                std::memcpy(&tiles.lmap_px[((size_t)to * DS_H * LW + q) * 4], &tiles.lmap_px[((size_t)k * DS_H * LW + q) * 4], 8);
                if (track) tiles.lsrc[(size_t)to * DS_H * LW + q] = tiles.lsrc[(size_t)k * DS_H * LW + q];
            }
            ++to;
        }
        tiles.lpick_px[q] = nb;
        for (; to < LAYER_SLOTS; ++to) {
            tiles.llay_px[(size_t)to * DS_H * LW + q] = 0;
            std::memset(&tiles.lmap_px[((size_t)to * DS_H * LW + q) * 4], 0, 8);
            if (track) tiles.lsrc[(size_t)to * DS_H * LW + q] = 0;
        }
    }
}

// the whole-sprite replacements on this screen (slice 8, over every layer): their image's cells over the 32x32
// the sprite covered (its pieces hidden by the game's side, rt/)
void ScreenTiles::replace_sprites() {
    uint16_t *ov = &tiles.lmap_px[(size_t)LAYER_SLOTS * DS_H * LW * 4];
    std::memset(ov, 0, (size_t)DS_H * LW * 4 * sizeof(uint16_t));
    trace_sprites();
    if (!hp.sprite_ovr_n || (int)hp.sprite_ovr_screen != s) return;
    for (uint32_t o = 0; o < std::min<uint32_t>(hp.sprite_ovr_n, 4); ++o) {
        const int which = hp.sprite_ovr[o][0], ox = hp.sprite_ovr[o][1], oy = hp.sprite_ovr[o][2];
        if (which < 1 || which > 2 || !tiles.sprite_ovr_cells[which][15]) continue;
        for (int py = 0; py < 32; ++py)
            for (int px = 0; px < 32; ++px) {
                const int sx = ox + px, sy = oy + py;
                if (sx < 0 || sx >= DS_W || sy < 0 || sy >= DS_H) continue;
                uint16_t *m = &ov[((size_t)sy * LW + sx + LX) * 4];
                const uint32_t c = tiles.sprite_ovr_cells[which][(py / 8) * 4 + px / 8];
                m[0] = atlas_map_x(c);
                m[1] = (uint16_t)((c >> 16) & 0x3FFF);   // the colour pack (src 0)
                m[2] = (uint16_t)(0x200 | (px & 7) | ((py & 7) << 3));
                m[3] = 0;
            }
    }
}

// the screen's summary (TileTex::map: 0x200 where what the DS shows here -- the top solid layer, or a whole-sprite
// replacement -- has art, so the fallbacks' filters leave its DS colour out; 0x900 where that is 256-colour art the
// pack lacks), the layers to draw, and whether the 3D is one. False: no art anywhere on it
bool ScreenTiles::sum_up() {
    const uint16_t *ov = &tiles.lmap_px[(size_t)LAYER_SLOTS * DS_H * LW * 4];
    bool any = false;
    for (int y = 0; y < DS_H; ++y)
        for (int c = 0; c < LW; ++c) {
            if (!wm && (c < LX || c >= LX + DS_W)) continue;
            const size_t q = (size_t)y * LW + c;
            uint32_t &pix = tiles.lpix_px[q];
            const bool ovart = (ov[q * 4 + 2] & 0x200) != 0;
            bool art = ovart;
            int top_key = 1 << 30;
            uint16_t top_z = 0;
            for (int k = 0; k < LAYER_SLOTS; ++k) {
                const uint32_t l = tiles.llay_px[(size_t)k * DS_H * LW + q];
                if (!(l & 0x40000000u)) continue;
                const int prio = (int)((l >> 28) & 3);
                if (k == 0 && (pix & 0x1000)) { tiles.any3d[s] = true; continue; }   // (the 3D: drawn by the host, between)
                if (k < 4 && (l & 0x80000000u)) tiles.any_pic[s] = true;
                const uint16_t z = tiles.lmap_px[((size_t)k * DS_H * LW + q) * 4 + 2];
                art |= (z & 0x200) != 0;
                tiles.passes[s] |= 1u << ((3 - prio) * 8 + (k < 4 ? 3 - k : 4 + (7 - k)));
                const int key = (prio * 8 + (k < 4 ? 1 + k : 0)) * 16 + k;
                if ((l & 0x8000) && key < top_key) { top_key = key; top_z = z; }
            }
            any |= art;
            if (art) pix |= 0x4000;   // (TileRefs::pix bit 14, the host's: art here -- the compose draws the layers)
            if (c >= LX && c < LX + DS_W)
                tiles.map_px[((size_t)y * DS_W + c - LX) * 4 + 2] = (uint16_t)((ovart || (top_z & 0x200) ? 0x200 : 0) | ((top_z & 0x900) == 0x900 ? 0x900 : 0));
        }
    return any;
}

// the maps to the renderer's textures
void ScreenTiles::put() {
    const Rect r = wm ? rect(0, 0, LW, DS_H) : rect(LX, 0, DS_W, DS_H);
    const size_t off = wm ? 0 : LX;
    for (int k = 0; k < LSLICES; ++k) sink.put(TileTex::lmap, k, s, r, &tiles.lmap_px[((size_t)k * DS_H * LW + off) * 4], LW * 8);
    for (int k = 0; k < LAYER_SLOTS; ++k) sink.put(TileTex::llay, k, s, r, &tiles.llay_px[(size_t)k * DS_H * LW + off], LW * 4);
    sink.put(TileTex::lpix, 0, s, r, &tiles.lpix_px[off], LW * 4);
    sink.put(TileTex::lpick, 0, s, r, &tiles.lpick_px[off], LW);
    sink.put(TileTex::map, 0, s, rect(0, 0, DS_W, DS_H), tiles.map_px.data(), DS_W * 8);
    sink.put(TileTex::under, 0, s, rect(0, 0, DS_W, DS_H), tr->under, DS_W * 4);
    sink.put(TileTex::zone, 0, s, rect(0, 0, DS_W, DS_H), tr->zone, DS_W);
    if (obj_top) sink.put(TileTex::aobj, 0, s, rect(0, 0, kObjCols, obj_top), tiles.obj_px.data(), kObjCols * 8);
    trace_layers();
}

}  // namespace scene
