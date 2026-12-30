// The turned sprites drawn whole (tiles2d_build.h): an affine sprite whose every tile with colour has art is drawn as
// one picture through its matrix (twod_common's obj_art), its edges the art's own -- not cut to where the DS's own
// samples hit its texels. Each of its pixels on the stack (and its reach entries, ntr's obj_reach) is matched to its
// OAM entry by the DS's own sums; its map texel then names that entry (source 3), and the entry's row of obj_px
// holds its matrix, place and tiles. A sprite with no art, or some tiles without, is drawn as before, and its
// reach entries dropped. SM64DS_AFFINE_NATIVE=0: none drawn whole (the old rules, for comparisons)
#include "core/scene/tiles2d_build.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "core/pack/pack.h"

using namespace pack;

namespace scene {

thread_local ScreenTiles::TurnedObj ScreenTiles::turned[2][128];
thread_local uint8_t ScreenTiles::of_group[2][32][128], ScreenTiles::n_group[2][32];
thread_local std::vector<uint8_t> ScreenTiles::box;

// a sprite's size in pixels, by its OAM shape and size
static const int kObjSizes[3][4][2] = {
    {{8, 8}, {16, 16}, {32, 32}, {64, 64}}, {{16, 8}, {32, 8}, {32, 16}, {64, 32}}, {{8, 16}, {8, 32}, {16, 32}, {32, 64}}};

static bool native_off() {
    static const bool off = std::getenv("SM64DS_AFFINE_NATIVE") && std::atoi(std::getenv("SM64DS_AFFINE_NATIVE")) == 0;
    return off;
}
static bool scan_check() {
    static const bool on = std::getenv("SM64DS_TILES_SCANCHECK") != nullptr;
    return on;
}

// the minigame cursor's thing (HiresPresent::mg_pick): its sprites' entries on the stack marked, a bit a slot --
// the halo traced from their hi-res art as drawn (compose.mm haloPick), not from the DS's pixels
void ScreenTiles::mark_cursor_thing() {
    tiles.lpick_px.assign((size_t)DS_H * LW, 0);
    for (int i = 0; i < hp.mg_pick_n && i < 16; ++i) picked[hp.mg_pick_eng & 1][hp.mg_pick_oam[i] & 127] = true;
    // (the touch screen's only; a trace of the main sprite's colours (mg_box bits 30-31 = 2: Yoshi's blocks without
    //  their shadow) only where the traced shape is, a DS pixel round it for the art's own edge -- a thing covered by
    //  another in front is cut along that one's art by c2d_pick_fs)
    const bool main_colours = (hp.mg_box >> 30) == 2;
    if (s == 1 && hp.mg_pick_n && hp.mg_shape_w && hp.mg_shape_h) {
        pick_gate.assign((size_t)DS_W * DS_H, 0);
        const int w = hp.mg_shape_w, h = hp.mg_shape_h;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const int b = y * w + x;
                if (main_colours && !((hp.mg_shape[b >> 3] >> (b & 7)) & 1)) continue;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int X = hp.mg_shape_x + x + dx, Y = hp.mg_shape_y + y + dy;
                        if (X >= 0 && X < DS_W && Y >= 0 && Y < DS_H) pick_gate[(size_t)Y * DS_W + X] = 1;
                    }
            }
    }
}

void ScreenTiles::turned_sprites() {
    if (tiles.obj_px.size() != (size_t)kObjCols * 128 * 4) tiles.obj_px.assign((size_t)kObjCols * 128 * 4, 0);
    if (tiles.obj_drop.size() != (size_t)DS_H * LW_MAX) tiles.obj_drop.assign((size_t)DS_H * LW_MAX, 0);
    find_boxes();
    if (any_box) take_turned();
    if (scan_check() && !full_scan) check_scan();
    mark_plain_sprites();
    if (obj_top) join_pictures();
}

// the engine's affine sprites, as ntr's render_obj_line reads them
void ScreenTiles::decode(int e) {
    decoded[e] = true;
    const uint32_t reg = 0x04000000u + e * 0x1000u, dispcnt = r16(reg) | r16(reg + 2) << 16;
    map1d[e] = dispcnt & 0x10;
    bound[e] = 32u << ((dispcnt >> 20) & 3);
    std::memset(n_group[e], 0, sizeof n_group[e]);
    const uint32_t oam = 0x07000000u + e * 0x400u;
    for (int n = 0; n < 128; ++n) {
        const uint32_t a0 = r16(oam + n * 8), a1 = r16(oam + n * 8 + 2), a2 = r16(oam + n * 8 + 4);
        const unsigned shape = (a0 >> 14) & 3, sz = (a1 >> 14) & 3, mode = (a0 >> 10) & 3;
        if (!(a0 & 0x100) || shape == 3 || mode >= 2) continue;   // (affine, not a window or a bitmap)
        TurnedObj &o = turned[e][n];
        o.w = kObjSizes[shape][sz][0];
        o.h = kObjSizes[shape][sz][1];
        o.bw = (a0 & 0x200) ? o.w * 2 : o.w;
        o.bh = (a0 & 0x200) ? o.h * 2 : o.h;
        o.y = (int)(a0 & 0xFF);
        if (o.y >= 192) o.y -= 256;
        o.x = (int)(a1 & 0x1FF);
        if (o.x >= 256) o.x -= 512;
        const uint32_t g = oam + ((a1 >> 9) & 0x1F) * 32;
        o.pa = (int16_t)r16(g + 6);
        o.pb = (int16_t)r16(g + 14);
        o.pc = (int16_t)r16(g + 22);
        o.pd = (int16_t)r16(g + 30);
        // (one at its own size, unturned -- the title's flying star, four of them -- is drawn as any plain sprite: drawn
        // whole its edges would each fade out, a line along every join.)
        if (o.pa == 0x100 && o.pb == 0 && o.pc == 0 && o.pd == 0x100) continue;
        o.tile = a2 & 0x3FF;
        o.palno = (int)(a2 >> 12);
        o.bpp8 = (a0 & 0x2000) != 0;
        o.state = 0;
        o.pal = 0;
        const int gi = (a1 >> 9) & 0x1F;
        of_group[e][gi][n_group[e][gi]++] = (uint8_t)n;
    }
}

// a tile's data address
uint32_t ScreenTiles::tile_at(int e, const TurnedObj &o, int tcol, int trow) const {
    const uint32_t ov = e ? 0x06600000u : 0x06400000u;
    if (o.bpp8) return map1d[e] ? ov + o.tile * bound[e] + (trow * (o.w >> 3) + tcol) * 64 : ov + (o.tile + trow * 32 + tcol * 2) * 32;
    return map1d[e] ? ov + o.tile * bound[e] + (trow * (o.w >> 3) + tcol) * 32 : ov + (o.tile + trow * 32 + tcol) * 32;
}

// the OAM entry whose pixel (X, Y) of the screen this stack entry is, or -1
int ScreenTiles::match(uint64_t ref, int X, int Y, int &eng) {
    const uint32_t data = ref_data(ref);
    if (data < 0x06400000u || data >= 0x06800000u) return -1;
    const int e = (int)((data >> 21) & 1), gi = (int)(ref >> 58) - 5;
    if (!decoded[e]) decode(e);
    const bool reach = (ref & 0x40) != 0;
    for (int i = 0; i < n_group[e][gi]; ++i) {
        const int n = of_group[e][gi][i];
        const TurnedObj &o = turned[e][n];
        const int ix = X - o.x, iy = Y - o.y;
        if (ix < 0 || iy < 0 || ix >= o.bw || iy >= o.bh || o.bpp8 != ((ref & 0x100) != 0)) continue;
        const int cx = ix - o.bw / 2, cy = iy - o.bh / 2;
        int tx = ((o.pa * cx + o.pb * cy) >> 8) + o.w / 2, ty = ((o.pc * cx + o.pd * cy) >> 8) + o.h / 2;
        if (tx < 0 || ty < 0 || tx >= o.w || ty >= o.h) {
            if (!reach) continue;
            tx = std::clamp(tx, 0, o.w - 1);
            ty = std::clamp(ty, 0, o.h - 1);
        }
        if (tile_at(e, o, tx >> 3, ty >> 3) != data || (int)(ref & 7) != (tx & 7) || (int)((ref >> 3) & 7) != (ty & 7)) continue;
        eng = e;
        return n;
    }
    return -1;
}

static bool tile_empty(const uint8_t *data, bool bpp8) {
    for (int i = 0; i < (bpp8 ? 64 : 32); ++i)
        if (data[i]) return false;
    return true;
}

// whether OAM entry n (engine e) is drawn whole: every tile with colour found in the packs; its obj_px row
bool ScreenTiles::draw_whole(int e, int n, uint64_t ref) {
    TurnedObj &o = turned[e][n];
    const uint64_t pal = (ref >> 34) & 0xFFFFFF;
    if (o.state != 0) return o.state > 0 && o.pal == pal;
    o.pal = pal;
    o.state = -1;
    uint16_t *row = &tiles.obj_px[(size_t)n * kObjCols * 4];
    const int tw = o.w / 8, th = o.h / 8;
    for (int trow = 0; trow < th; ++trow)
        for (int tcol = 0; tcol < tw; ++tcol) {
            uint16_t *t = &row[(4 + trow * tw + tcol) * 4];
            const uint32_t a = tile_at(e, o, tcol, trow);
            t[0] = t[1] = t[2] = t[3] = 0;
            if (tile_empty(mem + a, o.bpp8)) continue;
            const uint64_t tref = ((uint64_t)((a - 0x06000000u) >> 5) << 10) | (pal << 34) | (o.bpp8 ? 0x100u : 0u) | 0x200u;
            uint16_t mm[4];
            if (!resolve(tref, mm)) return false;   // (a tile with no art: the sprite as before)
            t[0] = mm[0];
            t[1] = mm[1];
            t[2] = 0x200;
            t[3] = mm[3];
        }
    row[0] = (uint16_t)o.pa; row[1] = (uint16_t)o.pb; row[2] = (uint16_t)o.pc; row[3] = (uint16_t)o.pd;
    row[4] = (uint16_t)(int16_t)(o.x + o.bw / 2 + LX); row[5] = (uint16_t)(int16_t)(o.y + o.bh / 2);
    row[6] = (uint16_t)o.w; row[7] = (uint16_t)o.h;
    row[8] = row[9] = row[10] = row[11] = row[12] = row[13] = row[14] = row[15] = 0;
    if (const uint32_t gb = hp.obj_group[e][n][1]; gb >> 31) {   // (a piece of a picture drawn turned whole:
        // HiresPresent::obj_group -- the point it turns about, its place in it, its picture's OAM entries)
        const uint32_t ga = hp.obj_group[e][n][0], first = (gb >> 20) & 0x7F;
        int count = 0;
        while (first + count < 128 && (hp.obj_group[e][first + count][1] >> 31) &&
               ((hp.obj_group[e][first + count][1] >> 20) & 0x7F) == first)
            ++count;
        row[8] = (uint16_t)(int16_t)((int16_t)(ga & 0xFFFF) + LX);
        row[9] = (uint16_t)(ga >> 16);
        row[10] = (uint16_t)((gb & 0x3FF) | ((gb >> 27) & 3) << 10);
        row[11] = (uint16_t)((gb >> 10) & 0x3FF);
        row[12] = (uint16_t)first;
        row[13] = (uint16_t)count;
        row[14] = (uint16_t)e;
    }
    o.state = 1;
    obj_top = std::max<uint16_t>(obj_top, (uint16_t)(n + 1));
    return true;
}

// where a turned sprite's entries can be: each affine OAM entry's box, both engines, read first -- none, no scan.
// The box as ntr's render_obj_line draws it (x, y signed; double size on bit 9) and as the DS wraps it (row
// (y + r) & 255, column (x + c) & 511), both; in widescreen widened by the HUD's shift to the margins
// (ppu_hud_shift, at most LX) either way. The entries are matched inside it as before, in the same order
// (SM64DS_TILES_FULLSCAN=1: every texel, as before; SM64DS_TILES_SCANCHECK=1, test runs: every texel checked
// after, any turned entry outside the boxes printed). An earlier picture's tiles (TilesIn::held: a hidden screen shown
// on a held 2D refresh) are scanned whole: the game may have stepped since, its OAM not the one that drew them
void ScreenTiles::find_boxes() {
    static const bool full_scan_env = std::getenv("SM64DS_TILES_FULLSCAN") != nullptr;
    full_scan = full_scan_env || in.held;   // (a held picture's tiles: the OAM read here may have moved on)
    for (int y = 0; y < DS_H; ++y) row0[y] = cols, row1[y] = -1;
    if (full_scan) {
        for (int y = 0; y < DS_H; ++y) row0[y] = 0, row1[y] = cols - 1;
        any_box = true;
        return;
    }
    const int widen = wm ? LX : 0;
    for (int e = 0; e < 2; ++e) {
        const uint32_t oam = 0x07000000u + e * 0x400u;
        for (int n = 0; n < 128; ++n) {
            const uint32_t a0 = r16(oam + n * 8), a1 = r16(oam + n * 8 + 2);
            if (!(a0 & 0x100) || ((a0 >> 14) & 3) == 3) continue;   // (turned, any mode: a box for every one)
            if (!any_box) {
                box.assign((size_t)cols * DS_H, 0);
                any_box = true;
            }
            const unsigned shape = (a0 >> 14) & 3, sz = (a1 >> 14) & 3;
            const int bw = kObjSizes[shape][sz][0] << ((a0 >> 9) & 1), bh = kObjSizes[shape][sz][1] << ((a0 >> 9) & 1);
            const int y0 = (int)(a0 & 0xFF), x0 = (int)(a1 & 0x1FF);
            const int sy = y0 >= 192 ? y0 - 256 : y0, sx = x0 >= 256 ? x0 - 512 : x0;
            if (scan_check()) {
                ++n_boxes;
                n_edge += sx < 0 || sy < 0 || sx + bw > DS_W || sy + bh > DS_H;
                n_wrap += (y0 + bh > 256 && y0 < 192) || x0 + bw > 512;
            }
            auto span = [&](int y, int xa, int xb) {   // (screen columns xa..xb-1 on row y, to the scan's)
                if (y < 0 || y >= DS_H) return;
                int a = (wm ? xa + LX : xa), b = (wm ? xb + LX : xb);
                a = std::max(a, 0);
                b = std::min(b, cols);
                if (a >= b) return;
                std::memset(&box[(size_t)y * cols + a], 1, (size_t)(b - a));
                row0[y] = std::min(row0[y], a);
                row1[y] = std::max(row1[y], b - 1);
            };
            for (int r = 0; r < bh; ++r) {
                const int rows[2] = {sy + r, (y0 + r) & 255};
                for (int ri = 0; ri < 2; ++ri) {
                    if (ri && rows[1] == rows[0]) break;
                    span(rows[ri], sx - widen, sx + bw + widen);
                    if (x0 + bw > 512) span(rows[ri], -widen, ((x0 + bw) & 511) + widen);   // (the DS's column wrap)
                }
            }
        }
    }
}

// the stack's turned entries: a figure's, a sprite drawn whole, or one drawn as the DS samples it
void ScreenTiles::take_turned() {
    for (int k = 4; k < LAYER_SLOTS; ++k)
    for (int y = 0; y < DS_H; ++y)
        for (int cc = row0[y]; cc <= row1[y]; ++cc) {
            if (!full_scan && !box[(size_t)y * cols + cc]) continue;
            uint64_t ref;
            uint16_t *m;
            uint32_t pl;
            texel((k * DS_H + y) * cols + cc, ref, m, pl);
            if ((ref >> 58) < 5) continue;   // (not a turned sprite's)
            const int c = wm ? cc : cc + LX;
            int e = 0;
            const int n = (native_off() && !tiles.figures[0].on && !tiles.figures[1].on) || c < LX || c >= LX + DS_W ? -1 : match(ref, c - LX, y, e);
            if (n >= 0 && picked[e][n] && gated(c - LX, y)) tiles.lpick_px[(size_t)y * LW + c] |= (uint8_t)(1u << k);
            if (n >= 0 && tiles.figures[e].on && tiles.figures[e].piece[n]) {   // (a figure's: drawn from its picture)
                m[0] = (uint16_t)Tiles2D::kFigureCell;
                m[1] = (uint16_t)(3u << 14);
                m[2] = (uint16_t)(0x200 | (ref & 0x3F));
                m[3] = (uint16_t)(0x8000u | n);   // (its OAM entry, for the figures' place in the stack)
            } else if (n >= 0 && !native_off() && draw_whole(e, n, ref)) {
                m[0] = (uint16_t)n;
                m[1] = (uint16_t)(3u << 14);
                m[2] = (uint16_t)(0x200 | (ref & 0x13F));
                m[3] = (uint16_t)((ref >> 58) & 0x3F);
            } else if (ref & 0x40) {   // a reach entry of a sprite drawn as the DS samples it: taken out below
                m[2] = 0;
                tiles.obj_drop[(size_t)y * LW + c] |= (uint8_t)(1u << (k - 4));
                any_drop = true;
            }
        }
}

// SM64DS_TILES_SCANCHECK (test runs): a turned entry the boxes left out would be a wrong picture
void ScreenTiles::check_scan() const {
    static std::atomic<uint64_t> checked{0}, missed{0};
    uint64_t miss = 0, turned = 0;
    for (int k = 4; k < LAYER_SLOTS; ++k)
        for (int y = 0; y < DS_H; ++y)
            for (int cc = 0; cc < cols; ++cc) {
                uint64_t ref;
                uint16_t *m;
                uint32_t pl;
                texel((k * DS_H + y) * cols + cc, ref, m, pl);
                if ((ref >> 58) < 5) continue;
                ++turned;
                if (!any_box || !box[(size_t)y * cols + cc]) {
                    if (++miss <= 4)
                        std::fprintf(stderr, "sm64ds: tiles scan check: frame %u renderer %d screen %d: turned entry outside the boxes at slot %d %d,%d (ref %016llx)\n",
                                     hp.frame, in.split_index, s, k, cc - (wm ? LX : 0), y, (unsigned long long)ref);
                }
            }
    const uint64_t all = checked += turned, bad = missed += miss;
    static std::atomic<uint32_t> builds{0};
    static std::atomic<uint64_t> boxes{0}, edge{0}, wrap{0}, with_turned{0};
    const uint64_t nb = boxes += n_boxes, ne = edge += n_edge, nw = wrap += n_wrap, nt = with_turned += turned != 0;
    if (n_wrap || (n_edge && turned))
        std::fprintf(stderr, "sm64ds: tiles scan check: frame %u renderer %d screen %d: %u boxes, %u past an edge, %u wrapped by the DS; %llu turned entries, %llu outside\n",
                     hp.frame, in.split_index, s, n_boxes, n_edge, n_wrap, (unsigned long long)turned, (unsigned long long)miss);
    if (++builds % 300 == 0 || miss)
        std::fprintf(stderr, "sm64ds: tiles scan check: %u builds, %llu with turned entries; %llu turned entries checked, %llu outside the boxes; boxes %llu, past an edge %llu, wrapped %llu\n",
                     builds.load(), (unsigned long long)nt, (unsigned long long)all, (unsigned long long)bad, (unsigned long long)nb,
                     (unsigned long long)ne, (unsigned long long)nw);
}

// the cursor's thing's sprites drawn as they are (not turned): each of its pixels' entry on the stack -- the
// entry with its tile there (the turned ones are marked by take_turned, matched as they are drawn)
void ScreenTiles::mark_plain_sprites() {
    for (int i = 0; i < hp.mg_pick_n && i < 16; ++i) {
        const int e = hp.mg_pick_eng & 1, n = hp.mg_pick_oam[i] & 127;
        const uint32_t oam = 0x07000000u + e * 0x400u;
        const uint32_t a0 = r16(oam + n * 8), a1 = r16(oam + n * 8 + 2), a2 = r16(oam + n * 8 + 4);
        const unsigned shape = (a0 >> 14) & 3, sz = (a1 >> 14) & 3;
        if ((a0 & 0x300) || shape == 3 || ((a0 >> 10) & 3) == 3) continue;   // (turned, hidden, a bitmap)
        if (!decoded[e]) decode(e);
        TurnedObj o{};
        o.w = kObjSizes[shape][sz][0];
        o.h = kObjSizes[shape][sz][1];
        o.tile = a2 & 0x3FF;
        o.bpp8 = (a0 & 0x2000) != 0;
        int ox = (int)(a1 & 0x1FF), oy = (int)(a0 & 0xFF);
        if (ox >= 256) ox -= 512;
        if (oy >= 192) oy -= 256;
        for (int iy = 0; iy < o.h; ++iy)
            for (int ix = 0; ix < o.w; ++ix) {
                const int X = ox + ix, Y = oy + iy;
                if (X < 0 || X >= DS_W || Y < 0 || Y >= DS_H || !gated(X, Y)) continue;
                const int tx = (a1 & 0x1000) ? o.w - 1 - ix : ix, ty = (a1 & 0x2000) ? o.h - 1 - iy : iy;
                const uint32_t data = tile_at(e, o, tx >> 3, ty >> 3);
                const size_t pi = (size_t)Y * DS_W + X;
                for (int k = 4; k < LAYER_SLOTS; ++k) {
                    if (!(tr->lay[k][pi] & 0x40000000u)) break;
                    if (ref_data(tr->ref[k][pi]) != data) continue;
                    tiles.lpick_px[(size_t)Y * LW + X + LX] |= (uint8_t)(1u << k);
                    break;
                }
            }
    }
}

// the pictures drawn turned whole (HiresPresent::obj_group): drawn so only where every piece is drawn whole (else
// each piece as before), and at a pixel only from the front entry of its picture (the whole picture's there) --
// the other pieces' entries there taken out, as reach entries are
void ScreenTiles::join_pictures() {
    bool any_group = false;
    for (int n = 0; n < obj_top; ++n) {
        uint16_t *row = &tiles.obj_px[(size_t)n * kObjCols * 4];
        if (!row[13]) continue;
        const int e = row[14] & 1;
        if (!decoded[e] || turned[e][n].state != 1) { row[13] = 0; continue; }   // (a row from an earlier frame)
        bool whole = true;
        // (a piece no pixel shows -- the window wipe closing over a button, a card partly off the screen --
        // was never looked at: its art found now, in the palette a shown piece of the picture with the same
        // DS palette has; else a picture partly hidden fell back to its pieces drawn one by one, a line along
        // every join)
        for (int k = row[12]; k < row[12] + row[13] && whole; ++k) {
            if (turned[e][k].state == 0)
                for (int j = row[12]; j < row[12] + row[13]; ++j)
                    if (turned[e][j].state == 1 && turned[e][j].palno == turned[e][k].palno && turned[e][j].bpp8 == turned[e][k].bpp8) {
                        draw_whole(e, k, turned[e][j].pal << 34);
                        break;
                    }
            whole = turned[e][k].state == 1;
        }
        if (!whole) row[13] = 0; else any_group = true;
    }
    if (!any_group) return;
    for (int y = 0; y < DS_H; ++y)
        for (int c = 0; c < LW; ++c) {
            int seen[LAYER_SLOTS], ns = 0;
            for (int k = 4; k < LAYER_SLOTS; ++k) {
                const uint16_t *m = &tiles.lmap_px[((size_t)k * DS_H * LW + (size_t)y * LW + c) * 4];
                if (!(m[2] & 0x200) || (m[1] >> 14) != 3 || m[0] >= 128 || (m[3] & 0x8000)) continue;
                const uint16_t *row = &tiles.obj_px[(size_t)m[0] * kObjCols * 4];
                if (!row[13]) continue;
                bool dup = false;
                for (int i = 0; i < ns && !dup; ++i) dup = seen[i] == row[12];
                if (!dup) { seen[ns++] = row[12]; continue; }
                tiles.obj_drop[(size_t)y * LW + c] |= (uint8_t)(1u << (k - 4));
                any_drop = true;
            }
        }
}

}  // namespace scene
