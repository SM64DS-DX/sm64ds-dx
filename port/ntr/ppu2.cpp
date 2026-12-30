// The DS 2D engines, complete: what a screen shows, from the register file,
// VRAM, palettes and OAM -- for both engines, line by line like the hardware.
//
//   backgrounds  BG modes 0-6: text, affine, extended (affine with 16-bit map
//                entries, 256-colour bitmap, direct-colour bitmap), engine A's
//                large bitmap; scroll, extended palettes, mosaic ignored
//   3D           BG0 in 3D mode: the 3D frame's pixels and alpha, at BG0's
//                priority, blended over what is below by their alpha
//   sprites      normal and affine (double size), 16/256 colours, 1D/2D tile
//                mapping with boundaries, bitmap sprites, extended palettes,
//                semi-transparent and window sprites
//   windows      WIN0, WIN1, the OBJ window, outside
//   effects      alpha blending, brighten, darken; master brightness
//   display      off (white), normal, VRAM display (engine A)
//
// Register and memory layouts: GBATEK, "DS Video". Kept apart from ppu.cpp,
// whose minimal text-BG scan-out the port's gates pin.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_set>

#include "ntr/mmio.h"
#include "ntr/ppu.h"

// NTR_PPU_HOST: built into the macOS host as well (port/game/app/core/game/ppu_host.cpp), which draws the
// two engines at once, each on its own thread, straight from the guest's memory: DS addresses are
// offsets from g_ppu_base there, and the per-render state is per thread
#ifdef NTR_PPU_HOST
#define NTR_TLS thread_local
#else
#define NTR_TLS
#endif

namespace ntr {
#ifdef NTR_PPU_HOST
extern const uint8_t *g_ppu_base;
#endif
namespace {

#ifdef NTR_PPU_HOST
template <class T> inline T rdh(uint32_t a) { T v; std::memcpy(&v, g_ppu_base + a, sizeof v); return v; }
inline uint16_t rd16(uint32_t a) { return rdh<uint16_t>(a); }
inline uint32_t rd32(uint32_t a) { return rdh<uint32_t>(a); }
inline uint8_t rd8(uint32_t a) { return g_ppu_base[a]; }
#else
inline uint16_t rd16(uint32_t a) { return *reinterpret_cast<volatile uint16_t *>(static_cast<uintptr_t>(a)); }
inline uint32_t rd32(uint32_t a) { return *reinterpret_cast<volatile uint32_t *>(static_cast<uintptr_t>(a)); }
inline uint8_t rd8(uint32_t a) { return *reinterpret_cast<volatile uint8_t *>(static_cast<uintptr_t>(a)); }
#endif
inline uint16_t rd16p(const uint8_t *p, uint32_t off) { return static_cast<uint16_t>(p[off] | (p[off + 1] << 8)); }

constexpr int W = SCREEN_W, H = SCREEN_H;

// a layer pixel: 15-bit colour (bit 15 set = present), plus attributes
struct Px {
    uint16_t c = 0;        // BGR555 | 0x8000 when opaque
    uint8_t prio = 4;      // 0 highest .. 3; 4 = none
    uint8_t semi = 0;      // OBJ: semi-transparent (mode 1)
    uint8_t alpha = 31;    // 3D layer / bitmap OBJ alpha (0-31)
    uint64_t ref = 0;      // the tile it came from (TileRefs::ref), when tiles are wanted
    uint64_t tref = 0;     // BG: no colour, but a tile's clear texel (its upscaled art may reach here); prio is its priority
    uint8_t edge = 0;      // bit 0: a widescreen margin's pixel carried on from a screen-sized layer's edge column;
                           // bit 1: a pixel of such a layer (a picture of the screen: the title's sky), inside or out;
                           // bit 2: a HUD counter's, drawn out at the wide edge (TileRefs::zone bit 0)
};

NTR_TLS bool g_want_refs;          // set while ppu_render fills a TileRefs
NTR_TLS int16_t (*g_affine)[4];    // where the affine layers' matrices go (TileRefs::affine, or a band's own)

// TileRefs::ref for a texel of the tile at `data`, palette colour 0 at `pal`
inline uint64_t tile_ref(uint32_t data, uint32_t pal, int x, int y, bool hflip, bool vflip, bool bpp8) {
    return static_cast<uint64_t>(x) | (static_cast<uint64_t>(y) << 3) | (hflip ? 0x40u : 0u) |
           (vflip ? 0x80u : 0u) | (bpp8 ? 0x100u : 0u) | 0x200u |
           (static_cast<uint64_t>(((data - 0x06000000u) >> 5) & 0xFFFFF) << 10) |
           (static_cast<uint64_t>(((pal - 0x05000000u) >> 1) & 0xFFFFFF) << 34);
}
// a tile with no colour at all (layers of these cover whole screens: they
// carry no art, so they are no clear tile for the host)
inline bool tile_empty(uint32_t data, bool bpp8) {
    for (int i = 0; i < (bpp8 ? 16 : 8); ++i)
        if (rd32(data + i * 4)) return false;
    return true;
}
// an affine layer's texel: which layer (TileRefs::affine) and where in the
// texel the pixel samples (8.8 coordinates), so the host can follow the matrix
inline uint64_t affine_bits(int layer, int32_t u, int32_t v, int16_t pa, int16_t pb, int16_t pc, int16_t pd) {
    if (g_affine) {
        int16_t *m = g_affine[layer];
        m[0] = pa; m[1] = pb; m[2] = pc; m[3] = pd;
    }
    return (static_cast<uint64_t>((u >> 6) & 3) << 30) | (static_cast<uint64_t>((v >> 6) & 3) << 32) |
           (static_cast<uint64_t>(layer) << 58);
}
#ifdef NTR_PPU_HOST
inline uint32_t addr_of(const void *p) { return static_cast<uint32_t>(static_cast<const uint8_t *>(p) - g_ppu_base); }
#else
inline uint32_t addr_of(const void *p) { return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p)); }
#endif

struct Engine2D {
    int e;                 // 0 = A, 1 = B
    uint32_t reg, bgvram, objvram, pltt, oam;
};
const Engine2D kE[2] = {
    {0, 0x04000000u, 0x06000000u, 0x06400000u, 0x05000000u, 0x07000000u},
    {1, 0x04001000u, 0x06200000u, 0x06600000u, 0x05000400u, 0x07000400u},
};

inline uint32_t to_argb(uint16_t c) {
    const uint32_t r = c & 0x1F, g = (c >> 5) & 0x1F, b = (c >> 10) & 0x1F;
    return 0xFF000000u | ((r << 3 | r >> 2) << 16) | ((g << 3 | g >> 2) << 8) | (b << 3 | b >> 2);
}
inline uint16_t from_argb(uint32_t c) {
    return static_cast<uint16_t>(((c >> 19) & 0x1F) | (((c >> 11) & 0x1F) << 5) | (((c >> 3) & 0x1F) << 10));
}

uint16_t bg_pal(const Engine2D &en, unsigned idx) { return rd16(en.pltt + idx * 2); }
uint16_t obj_pal(const Engine2D &en, unsigned idx) { return rd16(en.pltt + 0x200 + idx * 2); }

// ---- backgrounds -----------------------------------------------------------------
struct Bg {
    bool on = false;
    int kind = 0;          // 0 text, 1 affine, 2 ext-map, 3 bmp256, 4 bmpdirect, 5 large bmp, 6 3D
    uint16_t cnt = 0;
    int prio = 0;
    uint32_t chars = 0, screen = 0;
    int w = 0, h = 0;      // pixels
    bool wrap = false;
    int16_t pa = 0x100, pb = 0, pc = 0, pd = 0x100;
    int32_t x0 = 0, y0 = 0;
};

int32_t sx28(uint32_t v) { return static_cast<int32_t>(v << 4) >> 4; }

Bg read_bg(const Engine2D &en, int i, uint32_t dispcnt) {
    Bg b;
    b.on = (dispcnt >> (8 + i)) & 1;
    if (!b.on) return b;
    const unsigned mode = dispcnt & 7;
    b.cnt = rd16(en.reg + 0x08 + i * 2);
    b.prio = b.cnt & 3;
    const uint32_t cbase = en.e == 0 ? ((dispcnt >> 24) & 7) * 0x10000u : 0;
    const uint32_t sbase = en.e == 0 ? ((dispcnt >> 27) & 7) * 0x10000u : 0;
    b.chars = en.bgvram + cbase + ((b.cnt >> 2) & 0xF) * 0x4000u;
    b.screen = en.bgvram + sbase + ((b.cnt >> 8) & 0x1F) * 0x800u;
    const unsigned size = (b.cnt >> 14) & 3;
    // which kind this BG is in this mode
    static const int kinds[7][4] = {
        {0, 0, 0, 0}, {0, 0, 0, 1}, {0, 0, 1, 1}, {0, 0, 0, 2}, {0, 0, 1, 2}, {0, 0, 2, 2}, {0, -1, 5, -1}};
    int k = kinds[mode < 7 ? mode : 0][i];
    if (k < 0) { b.on = false; return b; }
    if (i == 0 && en.e == 0 && (dispcnt & 8)) k = 6;
    if (k == 2) {                                   // extended: map, or a bitmap
        if (b.cnt & 0x80) k = (b.cnt & 4) ? 4 : 3;
    }
    b.kind = k;
    if (k == 0) {
        b.w = (size & 1) ? 512 : 256;
        b.h = (size & 2) ? 512 : 256;
        return b;
    }
    // affine-family parameters
    const uint32_t ar = en.reg + (i == 2 ? 0x20 : 0x30);
    b.pa = static_cast<int16_t>(rd16(ar + 0));
    b.pb = static_cast<int16_t>(rd16(ar + 2));
    b.pc = static_cast<int16_t>(rd16(ar + 4));
    b.pd = static_cast<int16_t>(rd16(ar + 6));
    b.x0 = sx28(rd32(ar + 8));
    b.y0 = sx28(rd32(ar + 12));
    b.wrap = (b.cnt >> 13) & 1;
    if (k == 1 || k == 2) {
        b.w = b.h = 128 << size;
    } else if (k == 3 || k == 4) {
        static const int bw[4] = {128, 256, 512, 512}, bh[4] = {128, 256, 256, 512};
        b.w = bw[size];
        b.h = bh[size];
        b.screen = en.bgvram + ((b.cnt >> 8) & 0x1F) * 0x4000u;   // bitmap base: 16K units
    } else if (k == 5) {
        b.w = (size & 1) ? 1024 : 512;
        b.h = (size & 1) ? 512 : 1024;
        b.screen = en.bgvram;
    }
    return b;
}

const uint8_t *ext_pal(const Engine2D &en, const Bg &b, int i) {
    int slot = i;
    if (i < 2 && (b.cnt & 0x2000)) slot = i + 2;
    return vram_bg_ext_pltt(en.e, slot);
}

// tile pixel of a text/ext-map entry; returns colour|0x8000 or 0
uint16_t tile_px(const Engine2D &en, const Bg &b, int i, uint16_t se, int fx, int fy, bool bpp8, bool ext,
                 uint32_t dispcnt, uint64_t *ref = nullptr) {
    const unsigned tile = se & 0x3FF;
    const bool hf = se & 0x400, vf = se & 0x800;
    if (hf) fx = 7 - fx;
    if (vf) fy = 7 - fy;
    if (bpp8) {
        const unsigned idx = rd8(b.chars + tile * 64 + fy * 8 + fx);
        if (!idx) {
            if (ref && tile_empty(b.chars + tile * 64, true)) return 0;
            if (ref && !(ext && (dispcnt & 0x40000000u)))
                *ref = tile_ref(b.chars + tile * 64, en.pltt, fx, fy, hf, vf, true) & ~0x200ull;
            else if (ref && ext_pal(en, b, i))
                *ref = tile_ref(b.chars + tile * 64, addr_of(ext_pal(en, b, i)) + (se >> 12) * 512, fx, fy, hf, vf, true) &
                       ~0x200ull;
            return 0;
        }
        if (ext && (dispcnt & 0x40000000u)) {
            const uint8_t *p = ext_pal(en, b, i);
            if (!p) return 0;
            if (ref) *ref = tile_ref(b.chars + tile * 64, addr_of(p) + (se >> 12) * 512, fx, fy, hf, vf, true);
            return rd16p(p, ((se >> 12) * 256 + idx) * 2) | 0x8000;
        }
        if (ref) *ref = tile_ref(b.chars + tile * 64, en.pltt, fx, fy, hf, vf, true);
        return bg_pal(en, idx) | 0x8000;
    }
    const uint8_t byte = rd8(b.chars + tile * 32 + fy * 4 + (fx >> 1));
    const unsigned idx = (fx & 1) ? (byte >> 4) : (byte & 0xF);
    if (ref) *ref = tile_ref(b.chars + tile * 32, en.pltt + (se >> 12) * 32, fx, fy, hf, vf, false);
    if (!idx) {
        if (ref) *ref = tile_empty(b.chars + tile * 32, false) ? 0 : *ref & ~0x200ull;   // clear here: a transparent ref
        return 0;
    }
    return bg_pal(en, (se >> 12) * 16 + idx) | 0x8000;
}

// TileRefs::bgline: a text BG's line as render_bg_line reads its map (the host finds each texel's map entry from it)
uint64_t bg_line_place(const Engine2D &en, const Bg &b, int i, int line) {
    const unsigned hofs = rd16(en.reg + 0x10 + i * 4) & 0x1FF, vofs = rd16(en.reg + 0x12 + i * 4) & 0x1FF;
    const unsigned y = (line + vofs) & (b.h - 1);
    const bool picture = b.w == W && hofs == 0;
    return hofs | y << 9 | (b.w == 512 ? 1u << 18 : 0u) | (b.h == 512 ? 1u << 19 : 0u) | (picture ? 1u << 20 : 0u) | 1u << 21 |
           static_cast<uint64_t>(b.screen) << 32;
}

// x from xfrom to xto (out indexed by x: a widescreen menu's margins are x < 0 and x >= W)
void render_bg_line(const Engine2D &en, const Bg &b, int i, int line, uint32_t dispcnt, Px *out, int xfrom = 0, int xto = W) {
    if (b.kind == 0) {                                          // text
        const int hofs = rd16(en.reg + 0x10 + i * 4) & 0x1FF, vofs = rd16(en.reg + 0x12 + i * 4) & 0x1FF;
        const bool bpp8 = (b.cnt >> 7) & 1;
        const int y = (line + vofs) & (b.h - 1);
        // a widescreen menu's margins: a layer just the screen's width, not scrolled across, is a
        // picture of the screen (the title's sky with its logo) -- its edge columns carry on, not
        // the picture again from its other side; a wider or scrolled one wraps, as the hardware's
        const bool picture = b.w == W && hofs == 0;
        for (int x = xfrom; x < xto; ++x) {
            const int xx = ((picture ? std::clamp(x, 0, W - 1) : x) + hofs) & (b.w - 1);
            // 32x32-tile screen blocks, laid out left-right then top-bottom
            int block = 0;
            if (b.w == 512 && xx >= 256) block += 1;
            if (b.h == 512 && y >= 256) block += (b.w == 512) ? 2 : 1;
            const uint32_t se_addr = b.screen + block * 0x800 + (((y >> 3) & 31) * 32 + ((xx >> 3) & 31)) * 2;
            uint64_t ref = 0;
            const uint16_t c = tile_px(en, b, i, rd16(se_addr), xx & 7, y & 7, bpp8, true, dispcnt,
                                       g_want_refs ? &ref : nullptr);
            if (c) { out[x] = Px{c, static_cast<uint8_t>(b.prio)}; out[x].ref = ref; out[x].edge = picture ? ((x < 0 || x >= W) ? 3 : 2) : 0; }
            else if (ref) { out[x].prio = static_cast<uint8_t>(b.prio); out[x].tref = ref; }
        }
        return;
    }
    // the affine family: texture coordinates from the reference point
    int32_t rx = b.x0 + b.pb * line + b.pa * xfrom, ry = b.y0 + b.pd * line + b.pc * xfrom;
    for (int x = xfrom; x < xto; ++x, rx += b.pa, ry += b.pc) {
        int tx = rx >> 8, ty = ry >> 8;
        if (b.wrap || b.kind == 1 && (b.cnt & 0x2000)) {
            tx &= b.w - 1;
            ty &= b.h - 1;
        } else if (tx < 0 || ty < 0 || tx >= b.w || ty >= b.h) {
            continue;
        }
        uint16_t c = 0;
        uint64_t ref = 0;
        switch (b.kind) {
        case 1: {                                               // affine: 8-bit map, 256 colours
            const unsigned tile = rd8(b.screen + (ty >> 3) * (b.w >> 3) + (tx >> 3));
            const unsigned idx = rd8(b.chars + tile * 64 + (ty & 7) * 8 + (tx & 7));
            if (idx) c = bg_pal(en, idx) | 0x8000;
            if (g_want_refs)
                ref = c || !tile_empty(b.chars + tile * 64, true)
                          ? (tile_ref(b.chars + tile * 64, en.pltt, tx & 7, ty & 7, false, false, true) |
                             affine_bits(1 + i, rx, ry, b.pa, b.pb, b.pc, b.pd)) & (c ? ~0ull : ~0x200ull)
                          : 0;
            break;
        }
        case 2: {                                               // extended map: 16-bit entries
            const uint16_t se = rd16(b.screen + ((ty >> 3) * (b.w >> 3) + (tx >> 3)) * 2);
            c = tile_px(en, b, i, se, tx & 7, ty & 7, true, true, dispcnt, g_want_refs ? &ref : nullptr);
            // a flipped entry is stored mirrored: its fraction counts from the other side
            // (the host negates the matrix's row by the flip bits)
            if (ref) ref |= affine_bits(1 + i, (se & 0x400) ? 0xFF - rx : rx, (se & 0x800) ? 0xFF - ry : ry,
                                        b.pa, b.pb, b.pc, b.pd);
            break;
        }
        case 3: case 5: {                                       // 256-colour bitmap
            const unsigned idx = rd8(b.screen + ty * b.w + tx);
            if (idx) c = bg_pal(en, idx) | 0x8000;
            break;
        }
        case 4: {                                               // direct colour
            const uint16_t v = rd16(b.screen + (ty * b.w + tx) * 2);
            if (v & 0x8000) c = v;
            break;
        }
        }
        if (c) { out[x] = Px{c, static_cast<uint8_t>(b.prio)}; out[x].ref = ref; }
        else if (ref) { out[x].prio = static_cast<uint8_t>(b.prio); out[x].tref = ref; }
    }
}

// For the 2D pack's makers (NTR_BG_DUMP): each tiled background's whole map
// as the game lays it out -- per map cell its tile's pack key (FNV-1a 64 of
// the 8x8 RGBA as stored, drawn palette) and flips -- so the pack can upscale
// a map or backdrop as one picture, not tile by tile. Written to stderr as
//   bgmap <engine A/B> <bg> <kind 0 text/1 affine/2 ext-map> <bpp> <w> <h> <key:f,...>
// once per distinct layout (f: bit 0 h-flip, bit 1 v-flip).
void dump_bg_maps(const Engine2D &en, const Bg *bgs, uint32_t dispcnt) {
    static std::unordered_set<uint64_t> seen;
    for (int i = 0; i < 4; ++i) {
        const Bg &b = bgs[i];
        if (!b.on || b.kind > 2) continue;
        const int tw = b.w / 8, th = b.h / 8;
        const bool bpp8 = b.kind != 0 || ((b.cnt >> 7) & 1);
        const bool ext = b.kind != 1 && bpp8 && (dispcnt & 0x40000000u);
        std::string out;
        out.reserve((size_t)tw * th * 19);
        uint64_t all = 0xcbf29ce484222325ull;
        for (int ty = 0; ty < th; ++ty)
            for (int tx = 0; tx < tw; ++tx) {
                uint16_t se;
                if (b.kind == 0) {
                    const int xx = tx * 8, yy = ty * 8;
                    int block = 0;
                    if (b.w == 512 && xx >= 256) block += 1;
                    if (b.h == 512 && yy >= 256) block += (b.w == 512) ? 2 : 1;
                    se = rd16(b.screen + block * 0x800 + (((yy >> 3) & 31) * 32 + ((xx >> 3) & 31)) * 2);
                } else if (b.kind == 1) {
                    se = rd8(b.screen + ty * tw + tx);
                } else {
                    se = rd16(b.screen + (ty * tw + tx) * 2);
                }
                const unsigned tile = b.kind == 1 ? se : se & 0x3FF, slot = b.kind == 1 ? 0 : se >> 12;
                const unsigned flips = b.kind == 1 ? 0 : ((se >> 10) & 1) | (((se >> 11) & 1) << 1);
                const uint32_t data = b.chars + tile * (bpp8 ? 64 : 32);
                const uint8_t *ep = ext ? ext_pal(en, b, i) : nullptr;
                if (ext && !ep) continue;
                auto colour = [&](unsigned idx) -> uint16_t {
                    if (ep) return rd16p(ep, (slot * 256 + idx) * 2);
                    return bpp8 ? bg_pal(en, idx) : bg_pal(en, slot * 16 + idx);
                };
                uint64_t k = 0xcbf29ce484222325ull;
                for (int p = 0; p < 64; ++p) {
                    const unsigned idx = bpp8 ? rd8(data + p) : (rd8(data + p / 2) >> ((p & 1) * 4)) & 0xF;
                    uint8_t v[4] = {0, 0, 0, 0};
                    if (idx) {
                        const uint16_t c = colour(idx);
                        const unsigned r = c & 31, g = (c >> 5) & 31, bb = (c >> 10) & 31;
                        v[0] = static_cast<uint8_t>(r << 3 | r >> 2);
                        v[1] = static_cast<uint8_t>(g << 3 | g >> 2);
                        v[2] = static_cast<uint8_t>(bb << 3 | bb >> 2);
                        v[3] = 255;
                    }
                    for (uint8_t x : v) { k ^= x; k *= 0x100000001b3ull; }
                }
                char cell[24];
                // two halves: the guest's printf has no 64-bit integers
                std::snprintf(cell, sizeof cell, "%s%08x%08x:%u", out.empty() ? "" : ",", static_cast<unsigned>(k >> 32),
                              static_cast<unsigned>(k), flips);
                out += cell;
                all = (all ^ k ^ flips) * 0x100000001b3ull;
            }
        all ^= static_cast<uint64_t>(en.e * 8 + i) << 56;
        if (!seen.insert(all).second) continue;
        std::fprintf(stderr, "bgmap\t%c\t%d\t%d\t%d\t%d\t%d\t%s\n", en.e ? 'B' : 'A', i, b.kind, bpp8 ? 8 : 4, tw, th, out.c_str());
    }
}

// ---- sprites ----------------------------------------------------------------------
// below: when given, the sprite pixel each shown one covers (the next sprite
// down at that pixel) -- what lies under an upscaled sprite's clear edges
}  // namespace
uint64_t ppu_hud_oam[2][2];
uint32_t ppu_play_margins;
const uint32_t *ppu_win_lines;
int ppu_hud_shift;
namespace {

// A widescreen host has the HUD's side counters drawn out at the wide edges (ppu_hud_shift): each
// counter as a whole. The HUD's sprites in groups -- touching rows, within 6 pixels of each other
// across -- and a group reaching into one outer quarter (and not the other) moves to that side,
// all of it. (Sprite by sprite, a row crossing the quarter's line was torn apart: the red coins'
// row with a gap after the first few, TIME 9'59"99 split after its first digit.)
NTR_TLS uint8_t g_obj_zone[128];
void hud_zones(const Engine2D &en) {
    static const int sizes[3][4][2] = {
        {{8, 8}, {16, 16}, {32, 32}, {64, 64}},
        {{16, 8}, {32, 8}, {32, 16}, {64, 32}},
        {{8, 16}, {8, 32}, {16, 32}, {32, 64}},
    };
    int x0[128], x1[128], y0[128], y1[128], parent[128];
    bool hud[128];
    for (int n = 0; n < 128; ++n) {
        g_obj_zone[n] = 0;
        parent[n] = n;
        hud[n] = false;
        if (!((ppu_hud_oam[en.e][n >> 6] >> (n & 63)) & 1)) continue;
        const uint32_t o = en.oam + n * 8;
        const uint16_t a0 = rd16(o), a1 = rd16(o + 2);
        const bool affine = a0 & 0x100;
        if (!affine && (a0 & 0x200)) continue;
        const unsigned shape = (a0 >> 14) & 3, sz = (a1 >> 14) & 3;
        if (shape == 3) continue;
        const bool dbl = affine && (a0 & 0x200);
        const int w = sizes[shape][sz][0] * (dbl ? 2 : 1), h = sizes[shape][sz][1] * (dbl ? 2 : 1);
        int y = a0 & 0xFF; if (y >= 192) y -= 256;
        int x = a1 & 0x1FF; if (x >= 256) x -= 512;
        x0[n] = x; x1[n] = x + w; y0[n] = y; y1[n] = y + h;
        hud[n] = true;
    }
    auto find = [&](int a) { while (parent[a] != a) a = parent[a] = parent[parent[a]]; return a; };
    for (int a = 0; a < 128; ++a)
        for (int b = a + 1; b < 128 && hud[a]; ++b)
            if (hud[b] && y0[a] < y1[b] && y0[b] < y1[a] && x0[a] <= x1[b] + 6 && x0[b] <= x1[a] + 6) parent[find(a)] = find(b);
    int gx0[128], gx1[128];   // each group's reach across
    for (int n = 0; n < 128; ++n) { gx0[n] = 1 << 20; gx1[n] = -(1 << 20); }
    for (int n = 0; n < 128; ++n) {
        if (!hud[n]) continue;
        const int r = find(n);
        gx0[r] = std::min(gx0[r], x0[n]);
        gx1[r] = std::max(gx1[r], x1[n]);
    }
    for (int n = 0; n < 128; ++n) {
        if (!hud[n]) continue;
        const int r = find(n);
        const bool left = gx0[r] < 64, right = gx1[r] > 192;
        g_obj_zone[n] = left && !right ? 1 : right && !left ? 2 : 0;
    }
}

// every sprite over a pixel, top first (TileRefs::sref): its tile, priority, solid or not, semi-transparent,
// its colour here (TileRefs::scol)
// a sprite over a pixel (TileRefs' sprite slots): its tile (0: a bitmap sprite), solid or clear here, semi-transparent,
// its alpha (a bitmap sprite's, 31 opaque), drawn out at the wide edge (a HUD counter), its colour
struct ObjHit { uint64_t ref; uint8_t prio, solid, semi, alpha, out; uint16_t c; };
struct ObjStack { ObjHit h[TileRefs::OBJ_STACK]; uint8_t n; };
// A turned sprite's reach entry (tiles only): a clear entry where the DS's own sample missed its picture -- past its
// texels, or in a tile with no colour -- but its upscaled art drawn through the matrix may show (a host drawing the
// sprite whole, as one picture, needs it there: the DS's rotated outline is blockier than the art's). Its ref is the
// nearest texel's, marked by the flip bit 6 (never set on an affine sprite's). It only takes a free place on the
// stack, and gives it up to any sprite: the sprites the stack holds are as without it.
inline bool obj_reach(uint64_t ref) { return (ref >> 58) >= 5 && (ref & 0x40); }
// xo: the margins' columns each side (out, objwin, below and stack reach -xo .. W + xo - 1); only the
// HUD's counters drawn out at the wide edges (shift) reach into them -- the DS clips the rest
void render_obj_line(const Engine2D &en, int line, uint32_t dispcnt, Px *out, uint8_t *objwin, ObjStack *stack = nullptr,
                     int xo = 0, int shift = 0) {
    static const int sizes[3][4][2] = {
        {{8, 8}, {16, 16}, {32, 32}, {64, 64}},
        {{16, 8}, {32, 8}, {32, 16}, {64, 32}},
        {{8, 16}, {8, 32}, {16, 32}, {32, 64}},
    };
    const bool map1d = dispcnt & 0x10;
    const uint32_t bound = 32u << ((dispcnt >> 20) & 3);
    // (the port's 256: past the hardware's 128 at OAM_MORE -- mmio.h; drawn after, so behind them as the DS orders)
    for (int n = 0; n < OAM_N; ++n) {
        const uint32_t o = n < 128 ? en.oam + n * 8 : static_cast<uint32_t>(OAM_MORE) + en.e * 0x400u + (n - 128) * 8;
        const uint16_t a0 = rd16(o), a1 = rd16(o + 2), a2 = rd16(o + 4);
        const bool affine = a0 & 0x100;
        if (!affine && (a0 & 0x200)) continue;                  // disabled
        const unsigned shape = (a0 >> 14) & 3, sz = (a1 >> 14) & 3;
        if (shape == 3) continue;
        const int w = sizes[shape][sz][0], h = sizes[shape][sz][1];
        const bool dbl = affine && (a0 & 0x200);
        const int bw = dbl ? w * 2 : w, bh = dbl ? h * 2 : h;
        int y = a0 & 0xFF;
        if (y >= 192) y -= 256;
        int x = a1 & 0x1FF;
        if (x >= 256) x -= 512;
        if (line < y || line >= y + bh) continue;
        // a HUD counter at a side: drawn out at the wide edge, into the margin
        const bool hud = n < 128 && ((ppu_hud_oam[en.e][n >> 6] >> (n & 63)) & 1);
        const int sh = hud && shift && xo ? (g_obj_zone[n] == 1 ? -shift : g_obj_zone[n] == 2 ? shift : 0) : 0;
        x += sh;
        const int clip0 = sh ? -xo : 0, clip1 = sh ? W + xo : W;
        const unsigned mode = (a0 >> 10) & 3;
        const bool bpp8 = a0 & 0x2000;
        const unsigned tile = a2 & 0x3FF, prio = (a2 >> 10) & 3, pal = a2 >> 12;
        int16_t pa = 0x100, pb = 0, pc = 0, pd = 0x100;
        if (affine) {
            const uint32_t g = en.oam + ((a1 >> 9) & 0x1F) * 32;
            pa = static_cast<int16_t>(rd16(g + 6));
            pb = static_cast<int16_t>(rd16(g + 14));
            pc = static_cast<int16_t>(rd16(g + 22));
            pd = static_cast<int16_t>(rd16(g + 30));
        }
        const int iy = line - y;
        // a turned sprite's reach (tiles only, obj_reach): its tiles with colour, a bit each; the span of one DS pixel
        // through the matrix from its sample (8.8 texels: the points of the pixel x+fx, y+fy map to au + fx pa + fy pb,
        // av + fx pc + fy pd); and a texel more round it, where the art may show past a texel with colour
        const bool reach_on = affine && stack && g_want_refs && mode < 2;
        uint64_t inked = 0;
        const int sx0 = std::min(0, (int)pa) + std::min(0, (int)pb), sx1 = std::max(0, (int)pa) + std::max(0, (int)pb);
        const int sy0 = std::min(0, (int)pc) + std::min(0, (int)pd), sy1 = std::max(0, (int)pc) + std::max(0, (int)pd);
        if (reach_on) {
            for (int trow = 0; trow < h / 8; ++trow)
                for (int tcol = 0; tcol < w / 8; ++tcol) {
                    const uint32_t ta = bpp8 ? (map1d ? en.objvram + tile * bound + (trow * (w >> 3) + tcol) * 64
                                                      : en.objvram + (tile + trow * 32 + tcol * 2) * 32)
                                             : (map1d ? en.objvram + tile * bound + (trow * (w >> 3) + tcol) * 32
                                                      : en.objvram + (tile + trow * 32 + tcol) * 32);
                    if (!tile_empty(ta, bpp8)) inked |= 1ull << (trow * (w >> 3) + tcol);
                }
        }
        auto near_ink = [&](int32_t au, int32_t av) {   // a texel with colour within a texel of the pixel's span
            if (!inked) return false;
            const int32_t u = au + (w / 2) * 256, v = av + (h / 2) * 256;
            const int x0 = std::max((u + sx0 - 256) >> 8, 0), x1 = std::min(((u + sx1 + 511) >> 8) - 1, w - 1);
            const int y0 = std::max((v + sy0 - 256) >> 8, 0), y1 = std::min(((v + sy1 + 511) >> 8) - 1, h - 1);
            for (int yy = y0; yy <= y1; ++yy)
                for (int xx = x0; xx <= x1; ++xx) {
                    const int tcol = xx >> 3, trow = yy >> 3;
                    if (!((inked >> (trow * (w >> 3) + tcol)) & 1)) { xx |= 7; continue; }   // (a tile with none: the next)
                    if (bpp8) {
                        const uint32_t ta = map1d ? en.objvram + tile * bound + (trow * (w >> 3) + tcol) * 64
                                                  : en.objvram + (tile + trow * 32 + tcol * 2) * 32;
                        if (rd8(ta + (yy & 7) * 8 + (xx & 7))) return true;
                    } else {
                        const uint32_t ta = map1d ? en.objvram + tile * bound + (trow * (w >> 3) + tcol) * 32
                                                  : en.objvram + (tile + trow * 32 + tcol) * 32;
                        if ((rd8(ta + (yy & 7) * 4 + ((xx & 7) >> 1)) >> ((xx & 1) * 4)) & 0xF) return true;
                    }
                }
            return false;
        };
        for (int ix = 0; ix < bw; ++ix) {
            const int sx = x + ix;
            if (sx < clip0 || sx >= clip1) continue;
            int tx, ty;
            int32_t au = 0, av = 0;                             // affine: 8.8 texture position
            bool outside = false;                               // (a reach entry past the sprite's texels)
            if (affine) {
                const int cx = ix - bw / 2, cy = iy - bh / 2;
                au = pa * cx + pb * cy;
                av = pc * cx + pd * cy;
                tx = (au >> 8) + w / 2;
                ty = (av >> 8) + h / 2;
                if (tx < 0 || ty < 0 || tx >= w || ty >= h) {
                    if (!reach_on || !near_ink(au, av)) continue;
                    outside = true;   // (at the nearest texel: clear)
                    tx = std::clamp(tx, 0, w - 1);
                    ty = std::clamp(ty, 0, h - 1);
                }
            } else {
                tx = (a1 & 0x1000) ? w - 1 - ix : ix;
                ty = (a1 & 0x2000) ? h - 1 - iy : iy;
            }
            uint16_t c = 0;
            uint8_t alpha = 31;
            uint64_t ref = 0;
            if (mode == 3) {                                    // bitmap sprite
                uint32_t addr;
                if (dispcnt & 0x40) {
                    addr = en.objvram + tile * (128u << ((dispcnt >> 22) & 1)) + (ty * w + tx) * 2;
                } else {
                    const unsigned dimw = (dispcnt & 0x20) ? 256 : 128, mask = dimw == 256 ? 0x1F : 0xF;
                    addr = en.objvram + (((tile & mask) * 8 + (tile & ~mask) * 64 + ty * dimw) + tx) * 2;
                }
                const uint16_t v = rd16(addr);
                if (!(v & 0x8000) || pal == 0) continue;
                c = v;
                alpha = static_cast<uint8_t>(pal * 2 + 1);
            } else {
                const int tcol = tx >> 3, trow = ty >> 3;
                uint32_t addr;
                if (bpp8) {
                    if (map1d) addr = en.objvram + tile * bound + (trow * (w >> 3) + tcol) * 64;
                    else addr = en.objvram + (tile + trow * 32 + tcol * 2) * 32;
                    const unsigned idx = rd8(addr + (ty & 7) * 8 + (tx & 7));
                    uint32_t pal_addr;
                    if (dispcnt & 0x80000000u) {
                        const uint8_t *p = vram_obj_ext_pltt(en.e);
                        if (!p) continue;
                        c = idx ? rd16p(p, (pal * 256 + idx) * 2) | 0x8000 : 0;
                        pal_addr = addr_of(p) + pal * 512;
                    } else {
                        c = idx ? obj_pal(en, idx) | 0x8000 : 0;
                        pal_addr = en.pltt + 0x200;
                    }
                    if (g_want_refs)
                        ref = affine ? tile_ref(addr, pal_addr, tx & 7, ty & 7, false, false, true) |
                                           affine_bits(5 + ((a1 >> 9) & 0x1F), au, av, pa, pb, pc, pd)
                                     : tile_ref(addr, pal_addr, tx & 7, ty & 7, a1 & 0x1000, a1 & 0x2000, true);
                } else {
                    if (map1d) addr = en.objvram + tile * bound + (trow * (w >> 3) + tcol) * 32;
                    else addr = en.objvram + (tile + trow * 32 + tcol) * 32;
                    const uint8_t byte = rd8(addr + (ty & 7) * 4 + ((tx & 7) >> 1));
                    const unsigned idx = (tx & 1) ? (byte >> 4) : (byte & 0xF);
                    c = idx ? obj_pal(en, pal * 16 + idx) | 0x8000 : 0;
                    if (g_want_refs)
                        ref = affine ? tile_ref(addr, en.pltt + 0x200 + pal * 32, tx & 7, ty & 7, false, false, false) |
                                           affine_bits(5 + ((a1 >> 9) & 0x1F), au, av, pa, pb, pc, pd)
                                     : tile_ref(addr, en.pltt + 0x200 + pal * 32, tx & 7, ty & 7, a1 & 0x1000,
                                                a1 & 0x2000, false);
                }
            }
            if (outside) c = 0;
            // a turned sprite's reach entry (obj_reach): past its texels, or clear in a tile with no colour, near colour
            bool reach = outside;
            if (!reach && reach_on && ref && !c && tile_empty(0x06000000u + static_cast<uint32_t>(((ref >> 10) & 0xFFFFF) << 5), ref & 0x100) &&
                near_ink(au, av))
                reach = true;
            if (reach) ref |= 0x40;
            // the stack: every sprite here with something to draw -- a solid texel, or a clear one in a tile with colour
            // elsewhere (its upscaled art may reach here); a bitmap sprite where it is solid -- in drawing order: lower
            // priority value on top, then lower OAM index. A reach entry only where there is room; a full stack gives
            // one up for any other entry
            if (stack && mode != 2 && (stack[sx].n < TileRefs::OBJ_STACK || !reach) &&
                (c || reach || (ref && !tile_empty(0x06000000u + static_cast<uint32_t>(((ref >> 10) & 0xFFFFF) << 5), ref & 0x100)))) {
                ObjStack &st = stack[sx];
                if (!reach && st.n >= TileRefs::OBJ_STACK)
                    for (int k = st.n - 1; k >= 0; --k)
                        if (obj_reach(st.h[k].ref)) {
                            for (int j = k; j + 1 < st.n; ++j) st.h[j] = st.h[j + 1];
                            --st.n;
                            break;
                        }
                int at = st.n;
                while (at > 0 && st.h[at - 1].prio > prio) --at;
                // a full stack: the lowest clear entry (a sprite clear here, only its art might reach in) gives way to a
                // solid one, or to a clear one above it -- not a solid sprite beneath (Pinball: a burst of sparks over
                // the pocket filled the stack with the sparks' clear corners and pushed the pocket out, its white hole
                // in the BG showing in the sparks' shapes). All solid: as before, the bottom one goes
                bool skip = false;
                if (st.n >= TileRefs::OBJ_STACK) {
                    int v = -1;
                    for (int k = st.n - 1; k >= 0; --k)
                        if (!st.h[k].solid) { v = k; break; }
                    if (v >= 0 && (c || v >= at)) {
                        for (int j = v; j + 1 < st.n; ++j) st.h[j] = st.h[j + 1];
                        --st.n;
                        if (v < at) --at;
                    } else if (v >= 0) {
                        skip = true;   // (the new one is the lowest clear entry)
                    }
                }
                if (!skip && at < TileRefs::OBJ_STACK) {
                    for (int k = std::min<int>(st.n, TileRefs::OBJ_STACK - 1); k > at; --k) st.h[k] = st.h[k - 1];
                    st.h[at] = ObjHit{ref ? (c ? ref | 0x200 : ref & ~0x200ull) : 0, static_cast<uint8_t>(prio), static_cast<uint8_t>(c != 0),
                                      static_cast<uint8_t>(mode == 1), alpha, static_cast<uint8_t>(sh != 0), c};
                    if (st.n < TileRefs::OBJ_STACK) ++st.n;
                }
            }
            if (!c) continue;
            if (mode == 2) { objwin[sx] = 1; continue; }
            // lower OAM index wins at equal priority; lower priority value wins
            if (out[sx].c && out[sx].prio <= prio) continue;
            Px np{c, static_cast<uint8_t>(prio), static_cast<uint8_t>(mode == 1), alpha, ref};
            if (sh) np.edge = 4;
            out[sx] = np;
        }
    }
}

// ---- composition --------------------------------------------------------------------
uint16_t blend(uint16_t a, uint16_t b, int eva, int evb) {
    auto ch = [&](int sh) {
        const int v = (((a >> sh) & 31) * eva + ((b >> sh) & 31) * evb) >> 4;
        return std::min(v, 31) << sh;
    };
    return static_cast<uint16_t>(ch(0) | ch(5) | ch(10));
}
uint16_t brighten(uint16_t a, int evy) {
    auto ch = [&](int sh) { const int v = (a >> sh) & 31; return (v + (((31 - v) * evy) >> 4)) << sh; };
    return static_cast<uint16_t>(ch(0) | ch(5) | ch(10));
}
uint16_t darken(uint16_t a, int evy) {
    auto ch = [&](int sh) { const int v = (a >> sh) & 31; return (v - ((v * evy) >> 4)) << sh; };
    return static_cast<uint16_t>(ch(0) | ch(5) | ch(10));
}

}  // namespace

namespace {
// stage 0: the whole frame; 1: only what comes before the lines (clearing the tiles and margins, the
// display modes that fill the screen whole), true when lines are to be drawn; 2: lines y0..y1-1 (a
// band: bands draw at once on their own threads), the affine layers' matrices into `affine`
bool render(Engine engine, Framebuffer &fb, const Framebuffer *layer3d, bool hires, TileRefs *tiles, WideMargins *wide,
            int stage, int y0, int y1, int16_t (*affine)[4]) {
    const Engine2D &en = kE[engine == ENGINE_A ? 0 : 1];
    if (tiles && stage != 2) {
        std::memset(tiles->ref, 0, sizeof tiles->ref);
        std::memset(tiles->lay, 0, sizeof tiles->lay);
        std::memset(tiles->pix, 0, sizeof tiles->pix);
        std::memset(tiles->under, 0, sizeof tiles->under);
        std::memset(tiles->affine, 0, sizeof tiles->affine);
        std::memset(tiles->zone, 0, sizeof tiles->zone);
        std::memset(tiles->bgline, 0, sizeof tiles->bgline);
    }
    struct WantRefs {   // only while this frame's tiles are wanted
        WantRefs(bool on, int16_t (*a)[4]) { g_want_refs = on; g_affine = on ? a : nullptr; }
        ~WantRefs() { g_want_refs = false; g_affine = nullptr; }
    } want_refs(tiles != nullptr && hires, affine ? affine : tiles ? tiles->affine : nullptr);
    const uint32_t dispcnt = rd32(en.reg);
    const unsigned dmode = (dispcnt >> 16) & 3;
    const uint16_t mb = rd16(en.reg + 0x6C);
    const int mb_mode = (mb >> 14) & 3, mb_f = std::min(mb & 0x1F, 16);

    auto master = [&](uint16_t c) -> uint32_t {
        if (mb_mode == 1) c = brighten(c, mb_f);
        else if (mb_mode == 2) c = darken(c, mb_f);
        return to_argb(c);
    };

    if (wide && stage != 2) {   // (the columns in use, not the widest view's; the width kept: the host set it)
        const size_t n = static_cast<size_t>(H) * 2 * wide->side();
        std::memset(wide->px, 0, n * sizeof wide->px[0]);
        std::memset(wide->pix, 0, n * sizeof wide->pix[0]);
        for (int k = 0; k < TileRefs::SLOTS; ++k) {
            std::memset(wide->ref[k], 0, n * sizeof wide->ref[k][0]);
            std::memset(wide->lay[k], 0, n * sizeof wide->lay[k][0]);
        }
    }
    auto fill_margins = [&](uint32_t c) { if (wide) std::fill_n(wide->px, H * 2 * wide->side(), c); };
    if (dmode == 0) {                                    // display off: white
        if (stage == 2) return false;
        for (auto &row : fb.px) for (auto &p : row) p = 0xFFFFFFFFu;
        fill_margins(0xFFFFFFFFu);
        return false;
    }
    if (dmode == 2 && engine == ENGINE_A) {              // VRAM display: a bank as a bitmap
        if (stage == 2) return false;
        const uint8_t *v = vram_bank(static_cast<int>((dispcnt >> 18) & 3));
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) fb.px[y][x] = v ? master(rd16p(v, (y * W + x) * 2)) : 0xFF000000u;
        fill_margins(0xFF000000u);
        return false;
    }
    if (dispcnt & 0x80) {                                // forced blank: white
        if (stage == 2) return false;
        for (auto &row : fb.px) for (auto &p : row) p = 0xFFFFFFFFu;
        fill_margins(0xFFFFFFFFu);
        return false;
    }
    const bool first_band = stage == 0 || (stage == 2 && y0 == 0), last_band = stage == 0 || (stage == 2 && y1 == H);

    if (stage != 2 && std::getenv("NTR_OAM_TRACE")) {   // debugging: every sprite not disabled
        std::fprintf(stderr, "oam engine %d dispcnt %08x bgcnt %04x %04x %04x %04x bldcnt %04x\n", en.e, dispcnt,
                     rd16(en.reg + 8), rd16(en.reg + 10), rd16(en.reg + 12), rd16(en.reg + 14), rd16(en.reg + 0x50));
        for (int n = 0; n < 128; ++n) {
            const uint32_t o = en.oam + n * 8;
            const uint16_t a0 = rd16(o), a1 = rd16(o + 2), a2 = rd16(o + 4);
            if (!(a0 & 0x100) && (a0 & 0x200)) continue;
            std::fprintf(stderr, "  obj %3d: %04x %04x %04x  y %3d x %3d tile %03x pal %x prio %u mode %u\n", n, a0, a1, a2,
                         a0 & 0xFF, a1 & 0x1FF, a2 & 0x3FF, a2 >> 12, (a2 >> 10) & 3, (a0 >> 10) & 3);
        }
    }
    if (stage == 1) return true;
    Bg bgs[4];
    for (int i = 0; i < 4; ++i) bgs[i] = read_bg(en, i, dispcnt);
    hud_zones(en);
    static const bool bg_dump = std::getenv("NTR_BG_DUMP") != nullptr;
    if (bg_dump && first_band) dump_bg_maps(en, bgs, dispcnt);
    // debugging: NTR_PPU_HIDE=<mask> hides BG0-3 (bits 0-3) and OBJ (bit 4)
    static const unsigned hide = std::getenv("NTR_PPU_HIDE") ? (unsigned)std::strtoul(std::getenv("NTR_PPU_HIDE"), nullptr, 0) : 0;
    for (int i = 0; i < 4; ++i) if (hide & (1u << i)) bgs[i].on = false;
    const uint16_t bldcnt = rd16(en.reg + 0x50), bldalpha = rd16(en.reg + 0x52);
    const int eva = std::min(bldalpha & 0x1F, 16), evb = std::min((bldalpha >> 8) & 0x1F, 16);
    const int evy = std::min(rd16(en.reg + 0x54) & 0x1F, 16);
    static const bool no_fx = std::getenv("NTR_PPU_NOFX") != nullptr;   // debugging: effects off
    const unsigned effect = no_fx ? 0 : (bldcnt >> 6) & 3;
    const uint16_t backdrop = bg_pal(en, 0);
    const bool win0 = dispcnt & 0x2000, win1 = dispcnt & 0x4000, winobj = dispcnt & 0x8000;
    const bool any_win = win0 || win1 || winobj;
    const uint16_t winin = rd16(en.reg + 0x48), winout = rd16(en.reg + 0x4A);
    // the 3D layer (BG0 in 3D mode) and its rank among the layers
    const bool has3d = bgs[0].on && bgs[0].kind == 6;
    const int rank3d = bgs[0].prio * 8 + 1;
    // (a window wipe's table: this line's WIN0H / WIN1H, as the DS's HBlank handler sets them -- ppu_win_lines)
    auto win_h = [&](int n, int y) -> uint16_t {
        if (ppu_win_lines && y >= 0 && y < H) return static_cast<uint16_t>(ppu_win_lines[y] >> (n * 16));
        return rd16(en.reg + 0x40 + n * 2);
    };
    auto in_win = [&](int n, int x, int y) {
        const uint16_t hh = win_h(n, y), vv = rd16(en.reg + 0x44 + n * 2);
        int x1 = hh >> 8, x2 = hh & 0xFF, y1 = vv >> 8, y2 = vv & 0xFF;
        // (a window to x2 255 takes the last column too, and two side by side with one column between them -- the
        // Puzzle Panel's CLEAR splits the screen as 0-127 and 128-255 that way -- meet: the DS left that column, and
        // the last, to the outside, a white line down both screens)
        if (x2 == 255 && x1 < x2) x2 = 256;
        if (win0 && win1 && n == 0 && x1 < x2) {
            const uint16_t h1 = win_h(1, y);
            if ((h1 >> 8) == x2 + 1 && (h1 >> 8) < (h1 & 0xFF)) x2 += 1;
        }
        const bool inx = x1 <= x2 ? (x >= x1 && x < x2) : (x >= x1 || x < x2);
        const bool iny = y1 <= y2 ? (y >= y1 && y < y2) : (y >= y1 || y < y2);
        return inx && iny;
    };

    // widescreen: the margins' columns too (x -xo .. W + xo - 1, WideMargins::m a side; the arrays from -xo) -- a menu's
    // backgrounds carried on, or in play (ppu_play_margins) the edge column stretched and the HUD's
    // counters drawn out there
    const int xo = wide ? wide->side() : 0;
    const bool play_margins = wide && ((ppu_play_margins >> en.e) & 1);
    if (wide && first_band && std::getenv("NTR_WIDE_TRACE")) {   // debugging: what each layer of a widescreen menu is
        std::fprintf(stderr, "wide %c: margins %d (m %u), HUD out by %d, zones", en.e ? 'B' : 'A', xo, wide->m, ppu_hud_shift);
        for (int n = 0; n < 128; ++n) if (g_obj_zone[n]) std::fprintf(stderr, " %d:%d@%d", n, g_obj_zone[n], rd16(en.oam + n * 8 + 2) & 0x1FF);
        std::fprintf(stderr, "\n");
        std::fprintf(stderr, "wide %c: dispcnt %08x win0 %04x/%04x win1 %04x/%04x winin %04x winout %04x bldcnt %04x mb %04x\n", en.e ? 'B' : 'A', dispcnt,
                     rd16(en.reg + 0x40), rd16(en.reg + 0x44), rd16(en.reg + 0x42), rd16(en.reg + 0x46), winin, winout, bldcnt, mb);
        for (int i = 0; i < 4; ++i)
            if (bgs[i].on)
                std::fprintf(stderr, "  bg%d kind %d %dx%d prio %d hofs %d vofs %d x0 %d pa %d\n", i, bgs[i].kind, bgs[i].w, bgs[i].h, bgs[i].prio,
                             rd16(en.reg + 0x10 + i * 4) & 0x1FF, rd16(en.reg + 0x12 + i * 4) & 0x1FF, bgs[i].x0 >> 8, bgs[i].pa);
    }
    for (int y = y0; y < y1; ++y) {
        static NTR_TLS Px layer_s[5][W + 2 * WIDE_MAX];            // BG0-3, OBJ (static: a wasm stack is small)
        static NTR_TLS uint8_t objwin_s[W + 2 * WIDE_MAX];
        static NTR_TLS ObjStack ostack_s[W + 2 * WIDE_MAX];        // every sprite over each pixel (tiles only)
        for (auto &row : layer_s) std::fill(row, row + W + 2 * xo, Px{});
        std::memset(objwin_s, 0, sizeof objwin_s[0] * (W + 2 * xo));
        std::memset(ostack_s, 0, sizeof ostack_s[0] * (W + 2 * xo));
        ObjStack *ostack = ostack_s + xo;
        Px *layer[5] = {layer_s[0] + xo, layer_s[1] + xo, layer_s[2] + xo, layer_s[3] + xo, layer_s[4] + xo};
        uint8_t *objwin = objwin_s + xo;
        for (int i = 0; i < 4; ++i) {
            if (!bgs[i].on) continue;
            if (bgs[i].kind == 6) {                      // the 3D layer
                if (!layer3d) continue;
                for (int x = 0; x < W; ++x) {
                    const uint32_t c = layer3d->px[y][x];
                    const uint32_t a = c >> 24;
                    if (!a) continue;
                    layer[0][x] = Px{static_cast<uint16_t>(from_argb(c) | 0x8000), static_cast<uint8_t>(bgs[0].prio), 0,
                                     static_cast<uint8_t>(std::min<uint32_t>(31, a * 31 / 255))};
                }
                continue;
            }
            render_bg_line(en, bgs[i], i, y, dispcnt, layer[i], play_margins ? 0 : -xo, play_margins ? W : W + xo);
            if (tiles && hires && bgs[i].kind == 0) tiles->bgline[i][y] = bg_line_place(en, bgs[i], i, y);
        }
        if (play_margins)   // in play: each margin column the edge column's backgrounds as they are there (no tiles)
            for (int i = 0; i < 4; ++i)
                for (int x = -xo; x < W + xo; ++x) {
                    if (x == 0) x = W;
                    Px p = layer[i][x < 0 ? 0 : W - 1];
                    p.ref = p.tref = 0;
                    p.edge = 0;
                    layer[i][x] = p;
                }
        if ((dispcnt & 0x1000) && !(hide & 0x10))
            render_obj_line(en, y, dispcnt, layer[4], objwin, tiles ? ostack : nullptr, xo, ppu_hud_shift);

        for (int x = -xo; x < W + xo; ++x) {
            const bool inside = x >= 0 && x < W;
            const int mi = y * 2 * xo + (x < 0 ? x + xo : x - W + xo);   // a margin's pixel (wide: WideMargins::at)
            // which layers and effects this pixel's window allows (a margin: its edge column's)
            unsigned mask = 0x3F;
            if (any_win) {
                const int wx = std::clamp(x, 0, W - 1);
                if (win0 && in_win(0, wx, y)) mask = winin & 0x3F;
                else if (win1 && in_win(1, wx, y)) mask = (winin >> 8) & 0x3F;
                else if (winobj && objwin[x]) mask = (winout >> 8) & 0x3F;
                else mask = winout & 0x3F;
            }
            const bool fx_ok = mask & 0x20;
            // what the last compose found: the top layer (0-4 BG/OBJ, 5 backdrop), what it did to that pixel
            // (coded as TileRefs::lay's effect) and its colour before that, whether it was a HUD counter drawn out or a
            // screen-sized layer's edge column carried on (a margin)
            int last_top = 5;
            uint16_t last_bl = 0, last_ctop = 0;
            bool last_edge = false, last_hud = false;
            // the DS's composition: the top two layers (colour, layer id 0-4 BG/OBJ, 5 backdrop) and the effect; with
            // skip3d the 3D layer is left out (the high-res path draws it itself) and three_d_top says whether it is on
            // top; no_obj leaves out the sprites
            auto compose = [&](bool skip3d, bool *three_d_top, bool no_obj = false) -> uint16_t {
            int top = 5, second = 5;
            uint16_t ctop = backdrop, csec = backdrop;
            int ptop = 5, psec = 5;
            const Px *pxtop = nullptr;
            auto consider = [&](int id, const Px &p) {
                if (!(p.c & 0x8000) || !(mask & (1u << id))) return;
                // rank: priority, then OBJ before BGs, then lower BG index
                const int rank = p.prio * 8 + (id == 4 ? 0 : 1 + id);
                const int rtop = top == 5 ? 1000 : ptop, rsec = second == 5 ? 1000 : psec;
                if (rank < rtop) {
                    second = top; csec = ctop; psec = ptop;
                    top = id; ctop = p.c & 0x7FFF; ptop = rank; pxtop = &p;
                } else if (rank < rsec) {
                    second = id; csec = p.c & 0x7FFF; psec = rank;
                }
            };
            for (int id = 0; id < 5; ++id) {
                if (skip3d && id == 0 && has3d) continue;
                if (no_obj && id == 4) continue;
                consider(id, layer[id][x]);
            }
            if (three_d_top) *three_d_top = has3d && (mask & 1) && rank3d < (top == 5 ? 1000 : ptop);
            if (static const char *pt = std::getenv("NTR_PIX_TRACE"); pt && engine == ENGINE_A) {   // debugging: "x,y" -- the layers there
                int tx = -1, ty = -1;
                if (std::sscanf(pt, "%d,%d", &tx, &ty) == 2 && tx == x && ty == y)
                    std::fprintf(stderr, "pix %d,%d skip3d %d: top %d (c %04x rank %d) second %d (c %04x) 3d alpha %d rank3d %d has3d %d bldcnt %04x eva %d evb %d\n",
                                 x, y, (int)skip3d, top, ctop, ptop, second, csec, layer[0][x].alpha, rank3d, (int)has3d, bldcnt, eva, evb);
            }
            uint16_t out = ctop;
            uint16_t bl = 0;   // what was done to the top pixel (coded as TileRefs::lay's effect)
            auto blend_w = [&](int a, int b) { bl = static_cast<uint16_t>(1 << 10 | std::min(a, 16) << 5 | std::min(b, 16)); };
            const bool second_is_target = (bldcnt >> 8) & (1u << second);
            const bool top_is_target = bldcnt & (1u << top);
            if (pxtop && top == 4 && pxtop->semi && second_is_target) {
                out = blend(ctop, csec, eva, evb);           // semi-transparent sprite
                blend_w(eva, evb);
            } else if (pxtop && top == 4 && pxtop->alpha < 31 && second_is_target) {
                out = blend(ctop, csec, (pxtop->alpha + 1) / 2, 16 - (pxtop->alpha + 1) / 2);
                blend_w((pxtop->alpha + 1) / 2, 16 - (pxtop->alpha + 1) / 2);
            } else if (pxtop && top == 0 && bgs[0].kind == 6 && pxtop->alpha < 31 && second_is_target) {
                const int a = pxtop->alpha;                 // 3D pixels blend by their own alpha
                out = blend(ctop, csec, (a + 1) / 2, 16 - (a + 1) / 2);
                blend_w((a + 1) / 2, 16 - (a + 1) / 2);
            } else if (fx_ok && top_is_target) {
                if (effect == 1 && second_is_target) { out = blend(ctop, csec, eva, evb); blend_w(eva, evb); }
                else if (effect == 2) { out = brighten(ctop, evy); bl = static_cast<uint16_t>(2 << 10 | std::min(evy, 16)); }
                else if (effect == 3) { out = darken(ctop, evy); bl = static_cast<uint16_t>(3 << 10 | std::min(evy, 16)); }
            }
            last_bl = bl; last_ctop = ctop;
            last_edge = pxtop && (pxtop->edge & 1);
            last_hud = pxtop && top == 4 && (pxtop->edge & 4);
            last_top = top;
            return out;
            };
            if (hires) {
                // high-res 3D: where the 3D layer would be on top, hand back what
                // lies under it, marked (alpha 0); the host draws the 3D there
                bool three_d_top = false;
                const uint16_t under = compose(true, &three_d_top);
                uint32_t &opx = inside ? fb.px[y][x] : wide->px[mi];
                // (a margin's pixel without the master brightness: the host fades it as it fades the art -- smoothly,
                //  not in the DS's 32 steps, so the margins and the 4:3 picture fade alike; the title's fade-in showed
                //  the 4:3 area a few levels lighter than the margins, a box round the logo)
                if (three_d_top) opx = (inside ? master(under) : to_argb(under)) & 0x00FFFFFFu;
                else {
                    const uint16_t c = compose(false, nullptr);
                    const unsigned kind = (last_bl >> 10) & 3;
                    if (kind >= 2 && (!inside || mb_mode == 0)) {   // (a fade to white or black: at full precision, as the art's -- the margins carry these pixels on)
                        const uint32_t a = to_argb(last_ctop);
                        const float yv = static_cast<float>(last_bl & 31) / 16.0f;
                        uint32_t o = a & 0xFF000000u;
                        for (int sh = 0; sh < 24; sh += 8) {
                            const float v = static_cast<float>((a >> sh) & 0xFF);
                            const float f = kind == 2 ? v + (255.0f - v) * yv : v * (1.0f - yv);
                            o |= static_cast<uint32_t>(std::clamp(f + 0.5f, 0.0f, 255.0f)) << sh;
                        }
                        opx = o;
                    } else opx = inside ? master(c) : to_argb(c);
                }
                if (tiles) {
                    // Every layer here, each in its own slot (TileRefs: BG0-3 in 0-3, the sprites in 4-7), with what
                    // the game does to it where it is the one shown -- the host draws each one's art over the ones
                    // beneath, the effect at full precision over all of them (the screen's TileRefs, or a margin's
                    // WideMargins: the same)
                    auto o_ref = [&](int k) -> uint64_t & { return inside ? tiles->ref[k][y][x] : wide->ref[k][mi]; };
                    auto o_lay = [&](int k) -> uint32_t & { return inside ? tiles->lay[k][y][x] : wide->lay[k][mi]; };
                    uint32_t &o_pix = inside ? tiles->pix[y][x] : wide->pix[mi];
                    if (inside) {
                        tiles->zone[y][x] = static_cast<uint8_t>((last_top == 4 && !three_d_top && last_hud ? 0x01 : 0) |   // a HUD counter drawn out
                                                                 (last_top == 4 && !three_d_top ? 0x10 : 0) |                // a sprite shows
                                                                 (last_top == 5 && !three_d_top ? 0x80 : 0));                // only the backdrop shows
                        tiles->under[y][x] = 0;
                        if (x == 0 || x == W - 1) {   // the edge columns: what lies beneath the sprites (carried on past the edge)
                            bool three = false;
                            const uint16_t u = compose(true, &three, true);
                            tiles->under[y][x] = to_argb(u) & (three ? 0x00FFFFFFu : 0xFFFFFFFFu);
                        }
                    }
                    const bool edge_carried = last_edge;
                    // the layers here: slot, rank (priority, OBJ before BGs, lower BG first; among sprites the slots'
                    // order), solid, layer id (0-3 BG, 4 OBJ; the 3D is 0)
                    struct Ent { int slot, key, id; bool solid; };
                    Ent ent[TileRefs::SLOTS];
                    int n = 0;
                    for (int i = 0; i < 4; ++i) {
                        o_ref(i) = 0;
                        o_lay(i) = 0;
                        if (!(mask & (1u << i)) || !bgs[i].on) continue;
                        const Px &p = layer[i][x];
                        uint32_t lay = 0;
                        if (i == 0 && has3d) {   // the 3D: present wherever it is on (its high-res picture's own coverage decides)
                            lay = (p.c & 0x8000) ? p.c : 0;
                            ent[n++] = Ent{0, rank3d * 16, 0, (p.c & 0x8000) != 0};
                        } else if (p.c & 0x8000) {
                            o_ref(i) = p.ref;
                            lay = p.c | ((p.edge & 2) ? 1u << 31 : 0);
                            ent[n++] = Ent{i, (p.prio * 8 + 1 + i) * 16 + i, i, true};
                        } else if (p.tref) {   // a clear texel in a tile with colour: its art may reach here
                            o_ref(i) = p.tref & ~0x200ull;
                            ent[n++] = Ent{i, (p.prio * 8 + 1 + i) * 16 + i, i, false};
                        } else {
                            continue;
                        }
                        o_lay(i) = lay | static_cast<uint32_t>(p.prio & 3) << 28 | 1u << 30;
                    }
                    const ObjStack &st = ostack[x];
                    for (int k = 0; k < TileRefs::OBJ_STACK; ++k) {
                        o_ref(4 + k) = 0;
                        o_lay(4 + k) = 0;
                        if (k >= st.n || !(mask & 0x10)) continue;
                        const ObjHit &h = st.h[k];
                        o_ref(4 + k) = h.ref;
                        o_lay(4 + k) = (h.solid ? h.c : 0) | static_cast<uint32_t>(h.prio & 3) << 28 | 1u << 30 | (h.out ? 1u << 31 : 0);
                        ent[n++] = Ent{4 + k, (h.prio * 8) * 16 + 4 + k, 4, h.solid != 0};
                    }
                    std::sort(ent, ent + n, [](const Ent &a, const Ent &b) { return a.key < b.key; });
                    // each layer's effect where it is the one shown: as compose's for the top layer, with the next solid
                    // layer beneath it (or the backdrop) as the second
                    for (int j = 0; j < n; ++j) {
                        int second = 5;
                        // (a sprite skips the sprites beneath it: the DS's sprites are one layer, the top one's pixel
                        // the only one it has, so what lies beneath a sprite is a BG. A sprite clear here -- only its
                        // upscaled art reaching in -- as if it were on top: a see-through torch beam's art under its
                        // solid core, over another sprite, blends as it does beside it, not solid. A solid one the
                        // same: Hide and Boo Seek's see-through light over Luigi's torch sprite blends, not drawn solid
                        // in the torch's shape)
                        const bool obj = ent[j].slot >= 4;
                        for (int k = j + 1; k < n; ++k)
                            if (ent[k].solid && !(obj && ent[k].slot >= 4)) { second = ent[k].id; break; }
                        const bool second_target = (bldcnt >> 8) & (1u << second);
                        const int id = ent[j].id, s = ent[j].slot;
                        uint32_t fx = 0;
                        if (s >= 4) {
                            const ObjHit &h = st.h[s - 4];
                            if (h.semi && second_target) fx = 1u << 10 | std::min(eva, 16) << 5 | std::min(evb, 16);
                            else if (h.alpha < 31 && second_target)
                                fx = 1u << 10 | ((h.alpha + 1) / 2) << 5 | (16 - (h.alpha + 1) / 2);
                        }
                        if (!fx && fx_ok && (bldcnt & (1u << id))) {
                            if (effect == 1 && second_target) fx = 1u << 10 | std::min(eva, 16) << 5 | std::min(evb, 16);
                            else if (effect >= 2 && evy > 0) fx = static_cast<uint32_t>(effect) << 10 | std::min(evy, 16);
                        }
                        o_lay(s) |= fx << 16;
                    }
                    uint32_t bfx = 0;   // the backdrop's: a fade (a blend needs a layer beneath it)
                    if (fx_ok && (bldcnt & 0x20) && effect >= 2 && evy > 0) bfx = static_cast<uint32_t>(effect) << 10 | std::min(evy, 16);
                    o_pix = bfx | (has3d && (mask & 1) ? 1u << 12 : 0) | (!inside && edge_carried ? 1u << 13 : 0) |
                            static_cast<uint32_t>(backdrop & 0x7FFF) << 16 | (fx_ok ? 0u : 1u << 31);
                    if (static const char *pt = std::getenv("NTR_PX_TRACE"); pt && inside) {   // debugging: one pixel's layers
                        int tx = -1, ty = -1;
                        std::sscanf(pt, "%d,%d", &tx, &ty);
                        if (tx == x && ty == y) {
                            std::fprintf(stderr, "pxlayers e%d %d,%d: mask %x pix %08x top %d, top first:", en.e, x, y, mask, o_pix, last_top);
                            for (int j = 0; j < n; ++j)
                                std::fprintf(stderr, " [slot %d ref %llx lay %08x]", ent[j].slot, (unsigned long long)o_ref(ent[j].slot), o_lay(ent[j].slot));
                            std::fprintf(stderr, "\n");
                        }
                    }
                }
                continue;
            }
            const uint16_t out = compose(false, nullptr);
            (inside ? fb.px[y][x] : wide->px[mi]) = master(out);
        }
    }
    if (wide && last_band && std::getenv("NTR_WIDE_TRACE"))
        std::fprintf(stderr, "  px row 96: margin L %08x %08x R %08x, inside %08x %08x %08x; evy %d\n", wide->px[wide->at(96, 5)], wide->px[wide->at(96, xo - 3)],
                     wide->px[wide->at(96, xo + 17)], fb.px[96][0], fb.px[96][128], fb.px[96][255], evy);
    return true;
}

}  // namespace

void ppu_render(Engine engine, Framebuffer &fb, const Framebuffer *layer3d, bool hires, TileRefs *tiles, WideMargins *wide) {
    render(engine, fb, layer3d, hires, tiles, wide, 0, 0, H, nullptr);
}
bool ppu_render_prep(Engine engine, Framebuffer &fb, TileRefs *tiles, WideMargins *wide) {
    return render(engine, fb, nullptr, false, tiles, wide, 1, 0, 0, nullptr);
}
void ppu_render_band(Engine engine, Framebuffer &fb, const Framebuffer *layer3d, bool hires, TileRefs *tiles, WideMargins *wide,
                     int y0, int y1, int16_t (*affine)[4]) {
    render(engine, fb, layer3d, hires, tiles, wide, 2, y0, y1, affine);
}

}  // namespace ntr
