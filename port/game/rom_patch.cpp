// Fixes to the cartridge's own data files, made in the ROM image at start (before the game reads any of
// it): a file is found by its path in the ROM's name table, unpacked (LZ77), corrected, and put back
// unpacked at the end of the image, its allocation-table entry pointed there. The game reads a file
// without the LZ77 tag as it is (SharedFilePtr::Load), so nothing else changes.
//
// Wiggler's body balls (data/enemy/hanachan/hanachan_body01..04): each ball is a flat card turned to
// the camera (bone body_0N_bill) with a ball painted on it; its spots are 3D plates fixed to the body
// round it. Two faults in the DS's data, which the port's higher resolution shows:
//  - every body's five animations are body01's: they put the ball's card at body01's height (offset
//    0.444 from the body's root) -- body02 and body04 rest at 1.457, body03 at -0.429. Walking, their
//    painted ball sat a unit away from the spots built round it. Each body's animations get its own
//    rest offset.
//  - the ball is a flat picture through the middle of the ball, turned to the camera, while its spots,
//    the light and the camera's perspective are 3D: each spot is a flat plate lying on a ball about the
//    painted one's size (its middle at 82-97% of the painted radius, within 5 degrees of lying flat), so
//    its edges stood off the ball; near the screen's edges the spots, nearer the camera than the picture,
//    spread past its outline; and the ray-traced light cast the top plate's shadow onto the flat picture.
//    (A bigger card, tried first, sank the spots meant at the ball's edge inside it.) The ball is made
//    a real ball (its card's display list a ball the painted size, the bone no longer a billboard), and
//    each spot plate is cut into small pieces laid on it (texture_tools measures: the plates and the
//    painted ball). Its colour is the head's, lit as the head is: the picture's painted light on top of
// the real light made the balls brighter than the head, and no one place in
//    the picture has the head's colour in both its palettes (calm and angry: the BTP swaps them) -- so
//    every colour of the ball's two palettes is the head's main one, and the ball samples the middle.
// SM64DS_DS_DATA=1: the DS's data as it is (debugging).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace {
uint32_t r16(const std::vector<uint8_t> &b, size_t a) { return a + 2 <= b.size() ? b[a] | b[a + 1] << 8 : 0; }
uint32_t r32(const std::vector<uint8_t> &b, size_t a) { return r16(b, a) | r16(b, a + 2) << 16; }
void w16(std::vector<uint8_t> &b, size_t a, uint32_t v) { b[a] = v & 0xFF; b[a + 1] = v >> 8 & 0xFF; }
void w32(std::vector<uint8_t> &b, size_t a, uint32_t v) { w16(b, a, v & 0xFFFF); w16(b, a + 2, v >> 16); }

// a path's file id in the ROM's name table: -1 none
int find_file(const std::vector<uint8_t> &rom, const std::string &path) {
    const uint32_t fnt = r32(rom, 0x40);
    uint32_t dir = 0xF000;
    size_t s = 0;
    while (s < path.size()) {
        size_t e = path.find('/', s);
        const bool last = e == std::string::npos;
        if (last) e = path.size();
        const std::string part = path.substr(s, e - s);
        size_t at = fnt + r32(rom, fnt + (dir & 0xFFF) * 8);
        uint32_t file = r16(rom, fnt + (dir & 0xFFF) * 8 + 4);
        bool found = false;
        while (at < rom.size() && rom[at]) {
            const int len = rom[at] & 0x7F;
            const bool is_dir = rom[at] & 0x80;
            const bool same = part.size() == (size_t)len && at + 1 + len <= rom.size() && !std::memcmp(&rom[at + 1], part.data(), len);
            if (is_dir) {
                if (same && !last) { dir = r16(rom, at + 1 + len); found = true; break; }
                at += 1 + len + 2;
            } else {
                if (same && last) return (int)file;
                at += 1 + len;
                ++file;
            }
        }
        if (!found) return -1;
        s = e + 1;
    }
    return -1;
}

// LZ77 (type 0x10) after the "LZ77" tag: the unpacked bytes, or the file as it is
std::vector<uint8_t> unpack(const uint8_t *f, size_t n) {
    if (n < 8 || std::memcmp(f, "LZ77", 4) || f[4] != 0x10) return std::vector<uint8_t>(f, f + n);
    const size_t size = f[5] | f[6] << 8 | f[7] << 16;
    std::vector<uint8_t> out;
    out.reserve(size);
    size_t p = 8;
    while (out.size() < size && p < n) {
        const uint8_t flags = f[p++];
        for (int bit = 7; bit >= 0 && out.size() < size; --bit) {
            if (!(flags >> bit & 1)) {
                if (p >= n) return {};
                out.push_back(f[p++]);
                continue;
            }
            if (p + 1 >= n) return {};
            const int len = (f[p] >> 4) + 3, disp = ((f[p] & 0xF) << 8 | f[p + 1]) + 1;
            p += 2;
            if ((size_t)disp > out.size()) return {};
            for (int k = 0; k < len && out.size() < size; ++k) out.push_back(out[out.size() - disp]);
        }
    }
    return out.size() == size ? out : std::vector<uint8_t>{};
}

struct RomFile {
    int id = -1;
    std::vector<uint8_t> b;
};

bool load(const std::vector<uint8_t> &rom, const std::string &path, RomFile &f) {
    f.id = find_file(rom, path);
    if (f.id < 0) return false;
    const uint32_t fat = r32(rom, 0x48), a = r32(rom, fat + f.id * 8), e = r32(rom, fat + f.id * 8 + 4);
    if (e <= a || e > rom.size()) return false;
    f.b = unpack(rom.data() + a, e - a);
    return !f.b.empty();
}

// the file back, unpacked, at the end of the image (16-byte aligned)
void store(std::vector<uint8_t> &rom, const RomFile &f) {
    while (rom.size() & 15) rom.push_back(0xFF);
    const uint32_t a = (uint32_t)rom.size();
    rom.insert(rom.end(), f.b.begin(), f.b.end());
    const uint32_t fat = r32(rom, 0x48);
    w32(rom, fat + f.id * 8, a);
    w32(rom, fat + f.id * 8 + 4, a + (uint32_t)f.b.size());
}

// a BMD's bone by name: its index, -1 none
int bmd_bone(const std::vector<uint8_t> &b, const char *name) {
    const uint32_t nb = r32(b, 4), pb = r32(b, 8);
    for (uint32_t i = 0; i < nb && pb + i * 0x40 + 0x40 <= b.size(); ++i) {
        const uint32_t no = r32(b, pb + i * 0x40 + 4);
        if (no < b.size() && !std::strncmp((const char *)&b[no], name, b.size() - no)) return (int)i;
    }
    return -1;
}

// a BCA animation's channel (bone, 0-2 scale, 3-5 rotation, 6-8 offset) made one constant value: the
// value added to its table (scale and offset: 20.12), the channel pointed at it
void bca_constant(std::vector<uint8_t> &b, int bone, int ch, int32_t v) {
    const uint32_t tab = ch < 3 ? r32(b, 8) : r32(b, 16), at = r32(b, 20) + (bone * 9 + ch) * 4;
    while (b.size() & 3) b.push_back(0);
    const uint32_t idx = (uint32_t)(b.size() - tab) / 4;
    b.resize(b.size() + 4);
    w32(b, b.size() - 4, (uint32_t)v);
    b[at] = 0;       // (no interpolation)
    b[at + 1] = 0;   // (no increment: the one value)
    w16(b, at + 2, idx);
}
// GX command parameter counts (GBATEK), as port/ntr/gx.cpp's param_count
int gx_params(uint8_t c) {
    switch (c) {
        case 0x00: case 0x11: case 0x15: case 0x41: return 0;
        case 0x16: case 0x18: return 16;
        case 0x17: case 0x19: return 12;
        case 0x1A: return 9;
        case 0x1B: case 0x1C: case 0x70: return 3;
        case 0x23: case 0x71: return 2;
        case 0x34: return 32;
        default: return 1;
    }
}

// A display list as commands and their parameters, and back
using Cmds = std::vector<std::pair<uint8_t, std::vector<uint32_t>>>;
Cmds dl_decode(const std::vector<uint8_t> &b, uint32_t dp, uint32_t sz) {
    Cmds cmds;
    for (uint32_t w = 0; w < sz / 4;) {
        const uint32_t pack = r32(b, dp + w * 4);
        ++w;
        for (int q = 0; q < 4; ++q) {
            const uint8_t c = pack >> (8 * q) & 0xFF;
            std::vector<uint32_t> ps;
            for (int n = 0; n < gx_params(c) && w < sz / 4; ++n, ++w) ps.push_back(r32(b, dp + w * 4));
            if (c) cmds.push_back({c, ps});
        }
    }
    return cmds;
}
std::vector<uint8_t> dl_encode(const Cmds &cmds) {   // (packed four to a word)
    std::vector<uint8_t> o;
    auto put = [&](uint32_t v) { for (int k = 0; k < 4; ++k) o.push_back(v >> (8 * k) & 0xFF); };
    for (size_t c = 0; c < cmds.size(); c += 4) {
        uint32_t pack = 0;
        for (size_t q = 0; q < 4 && c + q < cmds.size(); ++q) pack |= (uint32_t)cmds[c + q].first << (8 * q);
        put(pack);
        for (size_t q = 0; q < 4 && c + q < cmds.size(); ++q) for (uint32_t v : cmds[c + q].second) put(v);
    }
    return o;
}

// A display list's triangles (positions in the list's own units, texture coordinates in texels, normals,
// each corner's COLOR), in their drawn order;
// its first MTX_RESTORE's slot and COLOR, if any
struct DlVert { double p[3], uv[2], n[3]; uint32_t col; };
struct DlTris { std::vector<std::array<DlVert, 3>> tris; uint32_t slot = 0, color = 0; bool has_color = false; };
DlTris dl_triangles(const Cmds &cmds) {
    DlTris o;
    bool slot_set = false;
    DlVert cur{};
    std::vector<DlVert> vs;
    int prim = 0;
    auto s10 = [](uint32_t v, int k) { int a = v >> (10 * k) & 0x3FF; return a >= 512 ? a - 1024 : a; };
    auto s16 = [](uint32_t v) { int a = v & 0xFFFF; return a >= 32768 ? a - 65536 : a; };
    auto flush = [&]() {
        if (prim == 0) for (size_t k = 0; k + 2 < vs.size(); k += 3) o.tris.push_back({vs[k], vs[k + 1], vs[k + 2]});
        else if (prim == 1) for (size_t k = 0; k + 3 < vs.size(); k += 4) { o.tris.push_back({vs[k], vs[k + 1], vs[k + 2]}); o.tris.push_back({vs[k], vs[k + 2], vs[k + 3]}); }
        else if (prim == 2) for (size_t k = 0; k + 2 < vs.size(); ++k) o.tris.push_back(k % 2 ? std::array<DlVert, 3>{vs[k + 1], vs[k], vs[k + 2]} : std::array<DlVert, 3>{vs[k], vs[k + 1], vs[k + 2]});
        else for (size_t k = 0; k + 3 < vs.size(); k += 2) { o.tris.push_back({vs[k], vs[k + 1], vs[k + 3]}); o.tris.push_back({vs[k], vs[k + 3], vs[k + 2]}); }
        vs.clear();
    };
    for (const auto &[c, p] : cmds) {
        switch (c) {
            case 0x14: if (!slot_set) { o.slot = p[0]; slot_set = true; } break;
            case 0x20: cur.col = p[0]; if (!o.has_color) { o.color = p[0]; o.has_color = true; } break;
            case 0x21: for (int k = 0; k < 3; ++k) cur.n[k] = s10(p[0], k) / 512.0; break;
            case 0x22: cur.uv[0] = s16(p[0]) / 16.0; cur.uv[1] = s16(p[0] >> 16) / 16.0; break;
            case 0x23: cur.p[0] = s16(p[0]) / 4096.0; cur.p[1] = s16(p[0] >> 16) / 4096.0; cur.p[2] = s16(p[1]) / 4096.0; vs.push_back(cur); break;
            case 0x24: for (int k = 0; k < 3; ++k) cur.p[k] = s10(p[0], k) / 64.0; vs.push_back(cur); break;
            case 0x25: cur.p[0] = s16(p[0]) / 4096.0; cur.p[1] = s16(p[0] >> 16) / 4096.0; vs.push_back(cur); break;
            case 0x26: cur.p[0] = s16(p[0]) / 4096.0; cur.p[2] = s16(p[0] >> 16) / 4096.0; vs.push_back(cur); break;
            case 0x27: cur.p[1] = s16(p[0]) / 4096.0; cur.p[2] = s16(p[0] >> 16) / 4096.0; vs.push_back(cur); break;
            case 0x28: for (int k = 0; k < 3; ++k) cur.p[k] += s10(p[0], k) / 4096.0; vs.push_back(cur); break;
            case 0x40: flush(); prim = p[0] & 3; break;
            case 0x41: flush(); break;
            default: break;
        }
    }
    flush();
    return o;
}

// Triangles as a display list: MTX_RESTORE (SLOT), COLOR (if any), then each corner's TEXCOORD, NORMAL and
// VTX_16 (4.12: the corners must lie within +-8 units). LIT false: a model lit by its corners' colours -- each
// corner's own COLOR in place of its NORMAL
std::vector<uint8_t> dl_from_triangles(const std::vector<std::array<DlVert, 3>> &tris, uint32_t slot, bool has_color, uint32_t color, bool lit = true) {
    Cmds c;
    c.push_back({0x14, {slot}});
    if (has_color) c.push_back({0x20, {color}});
    c.push_back({0x40, {0}});   // (triangles)
    auto fx = [](double v, double s, int lo, int hi) { return (uint32_t)(std::clamp((int)std::lround(v * s), lo, hi) & 0xFFFF); };
    for (const auto &t : tris)
        for (const DlVert &v : t) {
            c.push_back({0x22, {fx(v.uv[0], 16, -32768, 32767) | fx(v.uv[1], 16, -32768, 32767) << 16}});
            uint32_t n = 0;
            if (!lit) c.push_back({0x20, {v.col}});
            for (int k = 0; k < 3; ++k) n |= (uint32_t)(std::clamp((int)std::lround(v.n[k] * 511), -511, 511) & 0x3FF) << (10 * k);
            if (lit) c.push_back({0x21, {n}});
            c.push_back({0x23, {fx(v.p[0], 4096, -32768, 32767) | fx(v.p[1], 4096, -32768, 32767) << 16, fx(v.p[2], 4096, -32768, 32767)}});
        }
    c.push_back({0x41, {}});
    return dl_encode(c);
}

// The display lists of a BMD's bone whose material is MAT (-1: all of the bone's): their records' places
std::vector<uint32_t> bmd_bone_dls(const std::vector<uint8_t> &b, int bone, int mat) {
    std::vector<uint32_t> out;
    const uint32_t bo = r32(b, 8) + bone * 0x40, nd = r16(b, bo + 0x30), mids = r32(b, bo + 0x34), dids = r32(b, bo + 0x38);
    const uint32_t ng = r32(b, 0x0C), pg = r32(b, 0x10);
    for (uint32_t k = 0; k < nd && dids + k < b.size() && mids + k < b.size(); ++k) {
        if (mat >= 0 && b[mids + k] != (uint32_t)mat) continue;
        const uint32_t g = b[dids + k];
        if (g >= ng) continue;
        const uint32_t cnt = r32(b, pg + g * 8), ptr = r32(b, pg + g * 8 + 4);
        for (uint32_t i = 0; i < cnt; ++i) out.push_back(ptr + i * 0x10);
    }
    return out;
}

// New display lists in place of records' own: put in at the end of the part of the file the game keeps
// (header +0x38: TrimModelFile frees the rest once the textures are sent), what lies after them (the
// texture and palette data) moved along and every offset to it moved too
bool bmd_replace_dls(std::vector<uint8_t> &b, const std::vector<std::pair<uint32_t, std::vector<uint8_t>>> &recs) {
    const uint32_t keep = r32(b, 0x38);
    if (keep > b.size() || (keep & 3) || recs.empty()) return false;
    uint32_t grow = 0;
    for (const auto &rc : recs) grow += (uint32_t)rc.second.size();
    auto shift = [&](uint32_t a) { if (a + 4 <= b.size() && r32(b, a) >= keep && r32(b, a) <= b.size()) w32(b, a, r32(b, a) + grow); };
    for (uint32_t h : {0x08u, 0x10u, 0x18u, 0x20u, 0x28u, 0x2Cu}) shift(h);
    const uint32_t nb = r32(b, 4), pb = r32(b, 8);
    for (uint32_t i = 0; i < nb; ++i) for (uint32_t o : {0x04u, 0x34u, 0x38u}) shift(pb + i * 0x40 + o);
    const uint32_t ng = r32(b, 0x0C), pg = r32(b, 0x10);
    for (uint32_t g = 0; g < ng; ++g) {
        const uint32_t cnt = r32(b, pg + g * 8), ptr = r32(b, pg + g * 8 + 4);
        shift(pg + g * 8 + 4);
        for (uint32_t i = 0; i < cnt; ++i) { shift(ptr + i * 0x10 + 4); shift(ptr + i * 0x10 + 12); }
    }
    const uint32_t nm = r32(b, 0x24), pm = r32(b, 0x28);
    for (uint32_t i = 0; i < nm; ++i) shift(pm + i * 0x30);
    const uint32_t nt = r32(b, 0x14), pt = r32(b, 0x18);
    for (uint32_t i = 0; i < nt; ++i) { shift(pt + i * 0x14); shift(pt + i * 0x14 + 4); }
    const uint32_t np = r32(b, 0x1C), pp = r32(b, 0x20);
    for (uint32_t i = 0; i < np; ++i) { shift(pp + i * 0x10); shift(pp + i * 0x10 + 4); }
    std::vector<uint8_t> ins;
    for (const auto &rc : recs) {
        w32(b, rc.first + 8, (uint32_t)rc.second.size());
        w32(b, rc.first + 12, keep + (uint32_t)ins.size());
        ins.insert(ins.end(), rc.second.begin(), rc.second.end());
    }
    b.insert(b.begin() + keep, ins.begin(), ins.end());
    w32(b, 0x38, keep + grow);
    return true;
}

// Wiggler's body ball made a real ball, its spots laid on it (see the top). BONE: the ball's card's bone;
// its card's painted ball: centre (16, 32), radius 30.9 texels down (wig_balls.py's fit of the DS picture)
bool wiggler_ball(std::vector<uint8_t> &b, int bone) {
    const int nmat = (int)r32(b, 0x24);
    int spot_mat = -1;
    for (int i = 0; i < nmat; ++i) {
        const uint32_t no = r32(b, r32(b, 0x28) + i * 0x30);
        if (no < b.size() && !std::strncmp((const char *)&b[no], "mat_moyou", 10)) spot_mat = i;
    }
    const std::vector<uint32_t> ball_recs = bmd_bone_dls(b, bone, -1);
    if (spot_mat < 0 || ball_recs.size() != 1) return false;
    // the card: its half side (its corners' largest coordinate) and slot
    const DlTris card = dl_triangles(dl_decode(b, r32(b, ball_recs[0] + 12), r32(b, ball_recs[0] + 8)));
    double half = 0;
    for (const auto &t : card.tris) for (const DlVert &v : t) half = std::max({half, std::fabs(v.p[0]), std::fabs(v.p[1])});
    if (card.tris.empty() || half <= 0) return false;
    const double R = half * 30.9 / 32.0;   // (the painted ball's radius, in the card's units)
    // the ball: rings round its up axis (the card bone's +y: the model's own up), lit by its normals; its
    // colour the picture's middle (its palettes made one colour: below)
    constexpr int K = 12, M = 24;
    auto ball_pt = [&](int ring, int seg) {
        const double th = M_PI * ring / K, ph = 2 * M_PI * seg / M;
        DlVert v{};
        v.n[0] = std::sin(th) * std::cos(ph); v.n[1] = std::cos(th); v.n[2] = std::sin(th) * std::sin(ph);
        for (int k = 0; k < 3; ++k) v.p[k] = R * v.n[k];
        v.uv[0] = 15.5; v.uv[1] = 32.0;
        return v;
    };
    std::vector<std::array<DlVert, 3>> ball;
    for (int r = 0; r < K; ++r)
        for (int s = 0; s < M; ++s) {
            const DlVert a = ball_pt(r, s), b2 = ball_pt(r, s + 1), c = ball_pt(r + 1, s), d = ball_pt(r + 1, s + 1);
            // (the DS's front faces: corners turning so their cross product points into the ball, as the card's)
            if (r > 0) ball.push_back({a, b2, c});
            if (r < K - 1) ball.push_back({b2, d, c});
        }
    // the spots: the body root's plates (their bone's list), each corner of each piece out along its line
    // from the ball's middle -- the card bone's rest offset in the root's frame -- onto the ball, a hair
    // above it; their normals the ball's there; pieces wholly off the spot (the plates' clear corners) left out
    const uint32_t bo = r32(b, 8) + bone * 0x40;
    // (the bone's offset in the root's units; display-list positions are drawn 2^(header +0) times over)
    const double unit = 4096.0 * (1u << (r32(b, 0) & 7));
    const double C[3] = {(int32_t)r32(b, bo + 0x24) / unit, (int32_t)r32(b, bo + 0x28) / unit, (int32_t)r32(b, bo + 0x2C) / unit};
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> out;
    out.push_back({ball_recs[0], dl_from_triangles(ball, card.slot, card.has_color, card.color)});
    const int nbones = (int)r32(b, 4);
    for (int bi = 0; bi < nbones; ++bi)
        for (uint32_t rec : bmd_bone_dls(b, bi, spot_mat)) {
            const DlTris sp = dl_triangles(dl_decode(b, r32(b, rec + 12), r32(b, rec + 8)));
            std::vector<std::array<DlVert, 3>> laid;
            const double Rs = R * 1.012;   // (above the ball's flat facets and the pieces' own)
            auto on_ball = [&](DlVert v) {
                double d[3], l = 0;
                for (int k = 0; k < 3; ++k) { d[k] = v.p[k] - C[k]; l += d[k] * d[k]; }
                l = std::sqrt(l);
                if (l < 1e-9) return v;
                for (int k = 0; k < 3; ++k) { v.n[k] = d[k] / l; v.p[k] = C[k] + v.n[k] * Rs; }
                return v;
            };
            auto mix = [](const std::array<DlVert, 3> &t, double a1, double a2) {
                DlVert v{};
                const double w[3] = {1 - a1 - a2, a1, a2};
                for (int c = 0; c < 3; ++c) {
                    for (int k = 0; k < 3; ++k) v.p[k] += w[c] * t[c].p[k];
                    v.uv[0] += w[c] * t[c].uv[0]; v.uv[1] += w[c] * t[c].uv[1];
                }
                return v;
            };
            auto off_spot = [](const DlVert &v, double m) {   // (the spot: within 15.2 texels of (16, 16), mirrored)
                auto fold = [](double t) { t = std::fmod(std::fmod(t, 64.0) + 64.0, 64.0); return t < 32 ? t : 64 - t; };
                return std::hypot(fold(v.uv[0]) - 16, fold(v.uv[1]) - 16) > 15.2 + m;
            };
            for (const auto &t : sp.tris) {
                double edge = 0;
                for (int k = 0; k < 3; ++k) {
                    const DlVert &p = t[k], &q = t[(k + 1) % 3];
                    edge = std::max(edge, std::sqrt((p.p[0] - q.p[0]) * (p.p[0] - q.p[0]) + (p.p[1] - q.p[1]) * (p.p[1] - q.p[1]) + (p.p[2] - q.p[2]) * (p.p[2] - q.p[2])));
                }
                const int n = std::clamp((int)std::ceil(edge / (0.2 * R)), 1, 12);
                for (int r = 0; r < n; ++r)
                    for (int c = 0; c + r < n; ++c)
                        for (int flip = 0; flip < 2; ++flip) {
                            if (flip && c + r + 1 >= n) continue;
                            const int g[3][2] = {{flip ? r + 1 : r, flip ? c + 1 : c}, {flip ? r + 1 : r, flip ? c : c + 1}, {flip ? r : r + 1, flip ? c + 1 : c}};
                            std::array<DlVert, 3> piece;
                            for (int k = 0; k < 3; ++k) piece[k] = mix(t, g[k][1] / (double)n, g[k][0] / (double)n);
                            // (a piece wholly off the spot: every corner past it by more than the piece's size)
                            double span = 0;
                            for (int k = 0; k < 3; ++k) span = std::max(span, std::hypot(piece[k].uv[0] - piece[(k + 1) % 3].uv[0], piece[k].uv[1] - piece[(k + 1) % 3].uv[1]));
                            if (off_spot(piece[0], span) && off_spot(piece[1], span) && off_spot(piece[2], span)) continue;
                            for (DlVert &v : piece) v = on_ball(v);
                            laid.push_back(piece);
                        }
            }
            out.push_back({rec, dl_from_triangles(laid, sp.slot, sp.has_color, sp.color)});
        }
    if (out.size() < 2) return false;
    w32(b, bo + 0x3C, r32(b, bo + 0x3C) & ~1u);   // (no longer a billboard: a ball, turned with the body)
    if (!bmd_replace_dls(b, out)) return false;
    // the ball's palettes one colour each: the head's face's main colour (hanachan_head face_1_pl, face_3_pl;
    // BGR555), calm and angry
    static const struct { const char *pal; uint16_t c; } kHead[] = {{"bill_01_pl", 31 | 25 << 5}, {"bill_2_pl", 20 | 1 << 5 | 1 << 10}};
    const uint32_t np = r32(b, 0x1C), pp = r32(b, 0x20);
    for (uint32_t i = 0; i < np; ++i) {
        const uint32_t e = pp + i * 0x10, no = r32(b, e), at = r32(b, e + 4), n = r32(b, e + 8);
        for (const auto &h : kHead)
            if (no < b.size() && !std::strncmp((const char *)&b[no], h.pal, std::strlen(h.pal) + 1) && at + n <= b.size())
                for (uint32_t k = 0; k + 1 < n; k += 2) w16(b, at + k, h.c);
    }
    return true;
}

// The Mario-head screens' "mario mini" backdrop (MG/f_demo_back.bmd: the chest game's top screen): one flat
// square the DS screen's size behind the head, its pattern repeating across it -- in 16:9 the screen's sides
// past it were white. Made 1.5 times as wide about its middle, its texture coordinates with it,
// so the pattern's tiles keep their size and carry on to the sides (past 4:3 it is off the screen)
bool demo_back_wide(std::vector<uint8_t> &b) {
    constexpr double kWide = 1.5;
    const std::vector<uint32_t> recs = bmd_bone_dls(b, 0, -1);
    if (recs.empty()) return false;
    auto s16 = [](uint32_t v) { int a = v & 0xFFFF; return a >= 32768 ? a - 65536 : a; };
    auto u16 = [](long v) { return (uint32_t)(std::clamp(v, -32768L, 32767L) & 0xFFFF); };
    for (uint32_t r : recs) {
        const uint32_t sz = r32(b, r + 8), dp = r32(b, r + 12);
        if (dp + sz > b.size()) return false;
        Cmds cmds = dl_decode(b, dp, sz);
        // the square's middle in texels (its corners' texture coordinates: the middle of their range)
        double u0 = 1e9, u1 = -1e9;
        for (const auto &[c, p] : cmds) if (c == 0x22) { const double u = s16(p[0]) / 16.0; u0 = std::min(u0, u); u1 = std::max(u1, u); }
        if (u0 > u1) return false;
        const double um = (u0 + u1) / 2;
        for (auto &[c, p] : cmds) {
            if (c == 0x22) {
                const double u = um + (s16(p[0]) / 16.0 - um) * kWide;
                p[0] = u16(std::lround(u * 16)) | (p[0] & 0xFFFF0000u);
            } else if (c == 0x23 || c == 0x25 || c == 0x26) {   // (x in the low half of the first word)
                const double x = s16(p[0]) * kWide;
                if (std::fabs(x) > 32767) return false;
                p[0] = u16(std::lround(x)) | (p[0] & 0xFFFF0000u);
            } else if (c == 0x24) {   // (VTX_10: x in bits 0-9, 4.6)
                int x = p[0] & 0x3FF;
                if (x >= 512) x -= 1024;
                const long w = std::lround(x * kWide);
                if (w < -512 || w > 511) return false;
                p[0] = (p[0] & ~0x3FFu) | ((uint32_t)w & 0x3FF);
            } else if (c == 0x28) {
                return false;   // (an unexpected list: left as it is)
            }
        }
        const std::vector<uint8_t> o = dl_encode(cmds);
        if (o.size() > sz) return false;
        std::copy(o.begin(), o.end(), b.begin() + dp);
        std::fill(b.begin() + dp + o.size(), b.begin() + dp + sz, 0);   // (no-ops)
    }
    return true;
}

// Mario's ESP lake (MG/esp_irie.bmd, the top screen of the cards in the water): its forest is a ring of walls
// round the lake, and the wall on the left comes in towards the camera -- its corner at (138.7, -147.1) sits
// just past the DS screen's edge (screen x -1.58 vertical half-heights; 4:3 ends at 1.33). In 16:9 (1.78) that
// near wall stood in front of the far forest as a tall flat column of trees with no hills or sky. The corner's
// column of vertices -- the wall's, and the lake floor's that meets it -- moved out to z -200 (screen x -1.98), so
// past 16:9's edge the far forest carries on as in the middle. Every vertex of a list it touches written as VTX_16
// (its absolute place), so ones that inherit a coordinate stay put
bool esp_irie_wide(std::vector<uint8_t> &b) {
    const double S = std::ldexp(1.0, (int)r32(b, 0));   // (positions are drawn 2^(header +0) times over)
    const double tx = 138.7 / S, tz = -147.1 / S, nz = -200.0 / S, tol = 0.6 / S;
    auto s10 = [](uint32_t v, int k) { int a = v >> (10 * k) & 0x3FF; return a >= 512 ? a - 1024 : a; };
    auto s16 = [](uint32_t v) { int a = v & 0xFFFF; return a >= 32768 ? a - 65536 : a; };
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> out;
    std::set<uint32_t> done;
    int moved = 0;
    for (uint32_t bone = 0; bone < r32(b, 4); ++bone)
        for (uint32_t rec : bmd_bone_dls(b, (int)bone, -1)) {
            if (!done.insert(rec).second) continue;
            const uint32_t sz = r32(b, rec + 8), dp = r32(b, rec + 12);
            if (dp + sz > b.size()) return false;
            Cmds cmds = dl_decode(b, dp, sz), nc;
            double cur[3] = {0, 0, 0};
            bool hit = false;
            for (const auto &[c, p] : cmds) {
                switch (c) {
                    case 0x23: cur[0] = s16(p[0]) / 4096.0; cur[1] = s16(p[0] >> 16) / 4096.0; cur[2] = s16(p[1]) / 4096.0; break;
                    case 0x24: for (int k = 0; k < 3; ++k) cur[k] = s10(p[0], k) / 64.0; break;
                    case 0x25: cur[0] = s16(p[0]) / 4096.0; cur[1] = s16(p[0] >> 16) / 4096.0; break;
                    case 0x26: cur[0] = s16(p[0]) / 4096.0; cur[2] = s16(p[0] >> 16) / 4096.0; break;
                    case 0x27: cur[1] = s16(p[0]) / 4096.0; cur[2] = s16(p[0] >> 16) / 4096.0; break;
                    case 0x28: for (int k = 0; k < 3; ++k) cur[k] += s10(p[0], k) / 4096.0; break;
                    default: nc.push_back({c, p}); continue;
                }
                double v[3] = {cur[0], cur[1], cur[2]};
                if (std::fabs(v[0] - tx) < tol && std::fabs(v[2] - tz) < tol) { v[2] = nz; hit = true; ++moved; }
                long q[3];
                for (int k = 0; k < 3; ++k) {
                    q[k] = std::lround(v[k] * 4096);
                    if (q[k] < -32768 || q[k] > 32767) return false;
                }
                nc.push_back({0x23, {(uint32_t)(q[0] & 0xFFFF) | (uint32_t)(q[1] & 0xFFFF) << 16, (uint32_t)(q[2] & 0xFFFF)}});
            }
            if (hit) out.push_back({rec, dl_encode(nc)});
        }
    return moved > 0 && bmd_replace_dls(b, out);
}

// The castle's main hall (data/stage/castle_1f/castle_1f_all.bmd): the sloped tops (and the feet) of the grand staircase's
// two banisters, 50 units wide. The DS runs the wall's picture (64 texels: hedges below, sky above; clouds on the posts)
// slantwise down them, no picture at all across their width: a cut through hedges, sky and block joints smeared
// sideways, soft at the DS's size, stripes in hi-res. Each top gets the picture upright, its height as it was (level with the
// walls beside it) and across it the walls' own texel size (0.128 a unit): the low round hedge with sky over it, and
// plain sky up the post. The faces beside share the strips' corners, so every triangle is written with its own, each
// corner's colour (the baked light) kept.
bool castle_banisters(std::vector<uint8_t> &b) {
    const uint32_t nm = r32(b, 0x24), pm = r32(b, 0x28);
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> out;
    int faces = 0;
    for (uint32_t mat = 0; mat < nm; ++mat) {
        const char *name = (const char *)b.data() + r32(b, pm + mat * 0x30);
        const bool hedge = !std::strcmp(name, "mat_kabe_yama"), cloud = !std::strcmp(name, "mat_kabe_kumo1");
        if (!hedge && !cloud) continue;
        const float mid = hedge ? 49.0f : 32.7f;   // the texel up the middle: the low hedge's; clear sky between the clouds
        for (uint32_t rec : bmd_bone_dls(b, 0, (int)mat)) {
            DlTris t = dl_triangles(dl_decode(b, r32(b, rec + 12), r32(b, rec + 8)));
            int here = 0;
            for (auto &tri : t.tris) {
                double lo[3] = {9, 9, 9}, hi[3] = {-9, -9, -9};
                for (const DlVert &v : tri) for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], v.p[k]); hi[k] = std::max(hi[k], v.p[k]); }
                const bool left = lo[0] > -1.205 && hi[0] < -1.145, right = lo[0] > -0.855 && hi[0] < -0.795;
                const bool slope = hi[0] - lo[0] > 0.04 && hi[1] - lo[1] > 0.09 && hi[2] - lo[2] > 0.09 && hi[2] < 0.155 && lo[2] > -0.405;
                const bool foot = hi[0] - lo[0] > 0.04 && lo[2] > 0.145 && hi[2] < 0.155 && hi[1] < 0.055;   // (the low face at the front)
                if (!(left || right) || !(slope || foot)) continue;
                const double x0 = left ? -1.175 : -0.825;
                for (DlVert &v : tri) v.uv[0] = mid + (v.p[0] - x0) * 128;
                ++here;
            }
            if (!here) continue;
            faces += here;
            out.push_back({rec, dl_from_triangles(t.tris, t.slot, t.has_color, t.color, false)});
        }
    }
    return faces == 12 && bmd_replace_dls(b, out);   // (two triangles each: the rail's slope, its foot and the post's slope, both sides)
}
}  // namespace

void rom_patch(std::vector<uint8_t> &rom) {
    if (std::getenv("SM64DS_DS_DATA") || rom.size() < 0x200) return;
    int fixed = 0;
    // Wiggler's body balls (see the top): each body's own rest offset for its ball in its animations; its
    // ball a real ball, its spots laid on it
    static const char *const kAnims[] = {"wait", "walk", "walk_start", "walk_end", "damage"};
    const bool flat_balls = std::getenv("SM64DS_WIGGLER_FLAT") != nullptr;   // (debugging: the DS's cards, heights fixed)
    for (int n = 1; n <= 4; ++n) {
        char base[64], bone_name[32];
        std::snprintf(base, sizeof base, "data/enemy/hanachan/hanachan_body%02d", n);
        std::snprintf(bone_name, sizeof bone_name, "body_%02d_bill", n);
        RomFile m;
        const int bone = load(rom, std::string(base) + ".bmd", m) ? bmd_bone(m.b, bone_name) : -1;
        if (bone < 0) {
            std::fprintf(stderr, "rom_patch: Wiggler's body %d: left as it is (no model, or an unexpected one)\n", n);
            continue;
        }
        const uint32_t bo = r32(m.b, 8) + bone * 0x40;
        const int32_t rest[3] = {(int32_t)r32(m.b, bo + 0x24), (int32_t)r32(m.b, bo + 0x28), (int32_t)r32(m.b, bo + 0x2C)};
        for (const char *an : kAnims) {
            RomFile a;
            if (!load(rom, std::string(base) + "_" + an + ".bca", a) || (int)r16(a.b, 0) <= bone) continue;
            for (int c = 0; c < 3; ++c) bca_constant(a.b, bone, 6 + c, rest[c]);
            store(rom, a);
            ++fixed;
        }
        if (flat_balls) continue;
        if (wiggler_ball(m.b, bone)) {
            store(rom, m);
            ++fixed;
            if (const char *dd = std::getenv("SM64DS_ROM_PATCH_DUMP")) {   // (checking: the patched model)
                if (FILE *o = std::fopen((std::string(dd) + "/hanachan_body0" + char('0' + n) + ".bmd").c_str(), "wb")) {
                    std::fwrite(m.b.data(), 1, m.b.size(), o);
                    std::fclose(o);
                }
            }
        } else {
            std::fprintf(stderr, "rom_patch: %s.bmd: its ball left a card (an unexpected model)\n", base);
        }
    }
    {   // the "mario mini" backdrop carried on to 16:9's sides (see demo_back_wide)
        RomFile m;
        if (load(rom, "MG/f_demo_back.bmd", m) && demo_back_wide(m.b)) { store(rom, m); ++fixed; }
        else std::fprintf(stderr, "rom_patch: MG/f_demo_back.bmd: left as it is (an unexpected model)\n");
    }
    {   // ESP's lake: its near left wall's corner moved past 16:9's edge (see esp_irie_wide)
        RomFile m;
        if (load(rom, "MG/esp_irie.bmd", m) && esp_irie_wide(m.b)) { store(rom, m); ++fixed; }
        else std::fprintf(stderr, "rom_patch: MG/esp_irie.bmd: left as it is (an unexpected model)\n");
    }
    {   // the castle hall's banisters: their picture upright (see castle_banisters)
        RomFile m;
        if (load(rom, "data/stage/castle_1f/castle_1f_all.bmd", m) && castle_banisters(m.b)) { store(rom, m); ++fixed; }
        else std::fprintf(stderr, "rom_patch: castle_1f_all.bmd: left as it is (an unexpected model)\n");
    }
    std::fprintf(stderr, "rom_patch: %d data files fixed\n", fixed);
}
