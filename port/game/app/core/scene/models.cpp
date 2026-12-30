// The game's own 3D models drawn on the processor (models.h): a port of texture_tools/bmd_render.py.
#include "core/scene/models.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>

namespace models {

namespace {

uint32_t u32(const uint8_t *b, size_t o) { return b[o] | b[o + 1] << 8 | b[o + 2] << 16 | (uint32_t)b[o + 3] << 24; }
uint16_t u16(const uint8_t *b, size_t o) { return (uint16_t)(b[o] | b[o + 1] << 8); }
int16_t s16(const uint8_t *b, size_t o) { return (int16_t)u16(b, o); }
int32_t s32(const uint8_t *b, size_t o) { return (int32_t)u32(b, o); }

// ---- files -------------------------------------------------------------------------------------------------------
// LZ10 ("LZ77" + type 0x10, the unpacked size, then 8 blocks a flag byte, high bit first)
bool lz10(const uint8_t *in, size_t n, std::vector<uint8_t> &out) {
    if (n < 4 || in[0] != 0x10) return false;
    size_t size = in[1] | in[2] << 8 | in[3] << 16, p = 4;
    if (!size) {
        if (n < 8) return false;
        size = u32(in, 4);
        p = 8;
    }
    out.clear();
    out.reserve(size);
    while (out.size() < size && p < n) {
        const uint8_t flags = in[p++];
        for (int b = 7; b >= 0 && out.size() < size; --b) {
            if (!(flags >> b & 1)) {
                if (p >= n) return false;
                out.push_back(in[p++]);
                continue;
            }
            if (p + 1 >= n) return false;
            const int len = (in[p] >> 4) + 3, disp = ((in[p] & 0xF) << 8 | in[p + 1]) + 1;
            p += 2;
            if ((size_t)disp > out.size()) return false;
            for (int k = 0; k < len && out.size() < size; ++k) out.push_back(out[out.size() - disp]);
        }
    }
    return out.size() == size;
}

void unpack(std::vector<uint8_t> &f) {
    if (f.size() > 4 && std::memcmp(f.data(), "LZ77", 4) == 0) {
        std::vector<uint8_t> o;
        if (lz10(f.data() + 4, f.size() - 4, o)) f.swap(o);
    }
}

// a path's file id in a NitroFS name table (the ROM's, or a NARC's): -1 none
int fnt_find(const uint8_t *fnt, size_t fnt_n, const std::string &path) {
    uint32_t dir = 0xF000;
    size_t at = 0;
    while (at <= path.size()) {
        const size_t slash = path.find('/', at);
        const std::string part = path.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
        const bool last = slash == std::string::npos;
        const size_t me = (size_t)(dir & 0xFFF) * 8;
        if (me + 8 > fnt_n) return -1;
        size_t p = u32(fnt, me);
        int file = u16(fnt, me + 4);
        bool found = false;
        while (p < fnt_n) {
            const uint8_t len = fnt[p++];
            if (!len) break;
            const size_t nl = len & 0x7F;
            if (p + nl > fnt_n) return -1;
            const bool is_dir = len & 0x80, same = nl == part.size() && std::memcmp(fnt + p, part.data(), nl) == 0;
            p += nl;
            if (is_dir) {
                if (p + 2 > fnt_n) return -1;
                const uint32_t id = u16(fnt, p);
                p += 2;
                if (same && !last) { dir = id; found = true; break; }
            } else {
                if (same && last) return file;
                ++file;
            }
        }
        if (!found) return -1;
        at = slash + 1;
    }
    return -1;
}

struct Rom {
    std::mutex m;
    bool tried = false, ok = false;
    std::string path;
    std::vector<uint8_t> fnt, fat;
    bool read(size_t off, size_t n, std::vector<uint8_t> &out) {
        FILE *f = std::fopen(path.c_str(), "rb");
        if (!f) return false;
        out.resize(n);
        const bool good = std::fseek(f, (long)off, SEEK_SET) == 0 && std::fread(out.data(), 1, n, f) == n;
        std::fclose(f);
        return good;
    }
    bool open() {   // (under m)
        if (tried) return ok;
        tried = true;
        const char *p = std::getenv("SM64DS_ROM");
        if (!p || !*p) return false;
        path = p;
        std::vector<uint8_t> h;
        if (!read(0, 0x200, h)) return false;
        ok = read(u32(h.data(), 0x40), u32(h.data(), 0x44), fnt) && read(u32(h.data(), 0x48), u32(h.data(), 0x4C), fat);
        if (!ok) std::fprintf(stderr, "sm64ds: models: cannot read the ROM's file tables (%s)\n", path.c_str());
        return ok;
    }
    bool file(const std::string &name, std::vector<uint8_t> &out) {
        std::lock_guard<std::mutex> l(m);
        if (!open()) return false;
        const int id = fnt_find(fnt.data(), fnt.size(), name);
        if (id < 0 || (size_t)id * 8 + 8 > fat.size()) return false;
        const uint32_t a = u32(fat.data(), id * 8), e = u32(fat.data(), id * 8 + 4);
        return e > a && read(a, e - a, out);
    }
};
Rom g_rom;

// a file inside a NARC (BTAF: the files' places; BTNF: their names; GMIF: their bytes)
bool narc_file(const std::vector<uint8_t> &n, const std::string &name, std::vector<uint8_t> &out) {
    if (n.size() < 0x1C || std::memcmp(n.data(), "NARC", 4) != 0) return false;
    const size_t fatb = u16(n.data(), 0x0C), fat_n = u32(n.data(), fatb + 4);
    const size_t fntb = fatb + fat_n;
    if (fntb + 8 > n.size()) return false;
    const size_t fnt_n = u32(n.data(), fntb + 4), gmif = fntb + fnt_n;
    if (gmif + 8 > n.size() || fnt_n < 8) return false;
    const int id = fnt_find(n.data() + fntb + 8, fnt_n - 8, name);
    const size_t nfiles = u16(n.data(), fatb + 8);
    if (id < 0 || (size_t)id >= nfiles) return false;
    const size_t a = gmif + 8 + u32(n.data(), fatb + 12 + id * 8), e = gmif + 8 + u32(n.data(), fatb + 16 + id * 8);
    if (e <= a || e > n.size()) return false;
    out.assign(n.begin() + (long)a, n.begin() + (long)e);
    return true;
}

}  // namespace

namespace {
// backwards LZ ("code compression"), as the game's rom_fill.cpp unpacks the ARM9 inside the game (ndspy's
// codeCompression.decompress)
bool code_decompress(const std::vector<uint8_t> &in, std::vector<uint8_t> &out) {
    const size_t n = in.size();
    int appended = -1;
    for (int amt = 0; amt < 0x20; amt += 4) {
        if (n < (size_t)amt + 8) break;
        const uint32_t cl = u32(in.data(), n - amt - 8);
        if ((cl >> 24) < 8 || (cl & 0xFFFFFF) > n) continue;
        appended = amt;
        break;
    }
    if (appended < 0) { out = in; return true; }
    std::vector<uint8_t> data(in.begin(), in.end() - appended);
    const size_t L = data.size();
    if (L >= 4 && u32(data.data(), L - 4) == 0) { out = data; return true; }
    const uint32_t cl = u32(data.data(), L - 8), extra = u32(data.data(), L - 4);
    const uint32_t header_len = cl >> 24;
    size_t comp_len = cl & 0xFFFFFF;
    if (comp_len >= L) comp_len = L;
    if (header_len > comp_len) return false;
    const size_t pass = L - comp_len;
    const uint8_t *comp = data.data() + pass;
    const size_t comp_size = comp_len - header_len;
    std::vector<uint8_t> dec(L + extra - pass);
    const size_t dec_len = dec.size();
    size_t cur = 0, rb = 0;
    uint8_t flags = 0, mask = 1;
    auto C = [&](size_t i) -> int { return i < comp_size ? comp[comp_size - 1 - i] : -1; };
    while (cur < dec_len) {
        if (mask == 1) {
            const int f = C(rb++);
            if (f < 0) return false;
            flags = (uint8_t)f;
            mask = 0x80;
        } else {
            mask >>= 1;
        }
        if (flags & mask) {
            const int b1 = C(rb++), b2 = C(rb++);
            if (b1 < 0 || b2 < 0) return false;
            const size_t len = (size_t)(b1 >> 4) + 3;
            size_t disp = (size_t)(((b1 & 0xF) << 8) | b2) + 3;
            if (disp > cur) {
                if (cur < 2) return false;
                disp = 2;
            }
            size_t bi = cur - disp;
            for (size_t k = 0; k < len && cur < dec_len; ++k) {
                const uint8_t v = dec[dec_len - 1 - bi++];
                dec[dec_len - 1 - cur++] = v;
            }
        } else {
            const int v = C(rb++);
            if (v < 0) return false;
            dec[dec_len - 1 - cur++] = (uint8_t)v;
        }
    }
    out.assign(data.begin(), data.begin() + (long)pass);
    out.insert(out.end(), dec.begin(), dec.end());
    out.insert(out.end(), in.end() - appended, in.end());
    return true;
}
}  // namespace

bool rom_arm9(std::vector<uint8_t> &out, uint32_t &base) {
    std::vector<uint8_t> h, packed;
    {
        std::lock_guard<std::mutex> l(g_rom.m);
        if (!g_rom.open() || !g_rom.read(0, 0x200, h)) return false;
        if (!g_rom.read(u32(h.data(), 0x20), u32(h.data(), 0x2C), packed)) return false;
    }
    base = u32(h.data(), 0x28);
    return code_decompress(packed, out);
}

bool rom_file(const std::string &path, std::vector<uint8_t> &out) {
    const size_t c = path.find(':');
    if (c == std::string::npos) {
        if (!g_rom.file(path, out)) return false;
    } else {
        std::vector<uint8_t> narc;
        if (!g_rom.file(path.substr(0, c), narc)) return false;
        unpack(narc);
        if (!narc_file(narc, path.substr(c + 1), out)) return false;
    }
    unpack(out);
    return true;
}

bool unpack_lz10(std::vector<uint8_t> &f) {
    std::vector<uint8_t> o;
    if (!lz10(f.data(), f.size(), o)) return false;
    f.swap(o);
    return true;
}

bool rom_file_any(const std::vector<std::string> &paths, std::vector<uint8_t> &out) {
    for (const std::string &p : paths)
        if (rom_file(p, out)) return true;
    return false;
}

// ---- matrices ------------------------------------------------------------------------------------------------------
M4 m4_identity() { return M4{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; }
M4 m4_mul(const M4 &a, const M4 &b) {
    M4 r{};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            double s = 0;
            for (int k = 0; k < 4; ++k) s += a[i * 4 + k] * b[k * 4 + j];
            r[i * 4 + j] = s;
        }
    return r;
}

namespace {
void euler(double rx, double ry, double rz, double m[9]) {   // bmd_render.euler
    const double a0 = std::sin(rx), a1 = std::cos(rx), b0 = std::sin(ry), b1 = std::cos(ry), c0 = std::sin(rz), c1 = std::cos(rz);
    const double r[9] = {b1 * c1, b1 * c0, -b0,
                         b0 * a0 * c1 - a1 * c0, a1 * c1 + b0 * a0 * c0, b1 * a0,
                         a0 * c0 + b0 * a1 * c1, b0 * a1 * c0 - a0 * c1, b1 * a1};
    std::memcpy(m, r, sizeof r);
}
double pmod(double a, double n) { const double r = std::fmod(a, n); return r < 0 ? r + n : r; }   // (numpy's %)
constexpr double kPi = 3.14159265358979323846;
}  // namespace

// ---- animations ----------------------------------------------------------------------------------------------------
bool load_anim(const std::vector<uint8_t> &bv, Anim &a) {
    const uint8_t *b = bv.data();
    if (bv.size() < 24) return false;
    a.bones = u16(b, 0);
    a.frames = u16(b, 2);
    if (!a.bones || !a.frames) return false;
    const size_t o_s = u32(b, 8), o_r = u32(b, 12), o_t = u32(b, 16), o_a = u32(b, 20);
    a.v.assign((size_t)a.bones * 9 * a.frames, 0.f);
    for (int bi = 0; bi < a.bones; ++bi)
        for (int c = 0; c < 9; ++c) {
            const size_t e = o_a + ((size_t)bi * 9 + c) * 4;
            if (e + 4 > bv.size()) return false;
            const int interp = b[e], inc = b[e + 1], start = u16(b, e + 2);
            auto get = [&](int i) -> double {
                if (c < 3) { const size_t o = o_s + 4 * (size_t)i; return o + 4 <= bv.size() ? s32(b, o) / 4096.0 : 0; }
                if (c < 6) { const size_t o = o_r + 2 * (size_t)i; return o + 2 <= bv.size() ? s16(b, o) / 4096.0 * 2 * kPi : 0; }
                const size_t o = o_t + 4 * (size_t)i;
                return o + 4 <= bv.size() ? s32(b, o) / 4096.0 : 0;
            };
            float *out = &a.v[((size_t)bi * 9 + c) * a.frames];
            for (int f = 0; f < a.frames; ++f) {
                double v;
                if (!inc) v = get(start);
                else if (interp) {
                    const int i = start + f / 2;
                    if (f % 2 && f < a.frames - 1) {
                        const double a0 = get(i), a1 = get(i + 1);
                        v = c >= 3 && c < 6 ? a0 + (pmod(a1 - a0 + kPi, 2 * kPi) - kPi) / 2 : (a0 + a1) / 2;
                    } else v = get(i);
                } else v = get(start + f);
                out[f] = (float)v;
            }
        }
    return true;
}

// ---- models --------------------------------------------------------------------------------------------------------
namespace {
struct NParam {   // (bmd_render's NPARAM; the rest 0)
    int n[256] = {};
    NParam() {
        const int t[][2] = {{0x10, 1}, {0x12, 1}, {0x13, 1}, {0x14, 1}, {0x16, 16}, {0x17, 12}, {0x18, 16}, {0x19, 12},
                            {0x1A, 9}, {0x1B, 3}, {0x1C, 3}, {0x20, 1}, {0x21, 1}, {0x22, 1}, {0x23, 2}, {0x24, 1},
                            {0x25, 1}, {0x26, 1}, {0x27, 1}, {0x28, 1}, {0x29, 1}, {0x2A, 1}, {0x2B, 1}, {0x30, 1},
                            {0x31, 1}, {0x32, 1}, {0x33, 1}, {0x34, 32}, {0x40, 1}, {0x50, 1}, {0x60, 1}, {0x70, 3},
                            {0x71, 2}, {0x72, 1}};
        for (const auto &e : t) n[e[0]] = e[1];
    }
};
const NParam kNParam;

void rgb555(uint32_t v, float o[3]) {   // bmd_textures.rgb555 (8 bits, the low ones repeated), as 0-1
    for (int k = 0; k < 3; ++k) {
        const uint32_t c = v >> (5 * k) & 31;
        o[k] = (float)((c << 3) | (c >> 2)) / 255.f;
    }
}

// bmd_textures.decode
void decode_f(const uint8_t *tex, size_t tn, const uint8_t *pal, size_t pn, int fmt, int w, int h, bool c0clear, std::vector<float> &px);
void decode(const uint8_t *tex, size_t tn, const uint8_t *pal, size_t pn, int fmt, int w, int h, bool c0clear, Material &m) {
    std::vector<float> f;
    decode_f(tex, tn, pal, pn, fmt, w, h, c0clear, f);
    m.rgba.resize(f.size());
    for (size_t i = 0; i < f.size(); ++i) m.rgba[i] = (uint8_t)std::lround(std::clamp(f[i], 0.f, 1.f) * 255);
}
void decode_f(const uint8_t *tex, size_t tn, const uint8_t *pal, size_t pn, int fmt, int w, int h, bool c0clear, std::vector<float> &px) {
    struct { std::vector<float> &rgba; } m{px};
    m.rgba.assign((size_t)w * h * 4, 0.f);
    const size_t ncol = pn / 2;
    auto put = [&](int i, uint32_t idx, float a) {
        float *o = &m.rgba[(size_t)i * 4];
        if (idx < ncol) rgb555(u16(pal, idx * 2), o);
        else { o[0] = 1; o[1] = 0; o[2] = 1; }
        o[3] = a;
    };
    auto byte = [&](size_t i) -> uint8_t { return i < tn ? tex[i] : 0; };
    if (fmt == 2 || fmt == 3 || fmt == 4) {
        const int bpp = fmt == 2 ? 2 : fmt == 3 ? 4 : 8, mask = (1 << bpp) - 1;
        for (int i = 0; i < w * h; ++i) {
            const size_t bit = (size_t)i * bpp;
            const uint32_t v = byte(bit >> 3) >> (bit & 7) & mask;
            put(i, v, c0clear && v == 0 ? 0.f : 1.f);
        }
    } else if (fmt == 1) {
        for (int i = 0; i < w * h; ++i) put(i, byte(i) & 31, (float)((byte(i) >> 5) * 255 / 7) / 255.f);
    } else if (fmt == 6) {
        for (int i = 0; i < w * h; ++i) put(i, byte(i) & 7, (float)((byte(i) >> 3) * 255 / 31) / 255.f);
    } else if (fmt == 7) {
        for (int i = 0; i < w * h; ++i) {
            const uint32_t v = (size_t)i * 2 + 1 < tn ? u16(tex, (size_t)i * 2) : 0;
            float *o = &m.rgba[(size_t)i * 4];
            rgb555(v, o);
            o[3] = v & 0x8000 ? 1.f : 0.f;
        }
    } else if (fmt == 5) {
        const size_t texel_size = (size_t)w * h / 4;
        const int bw = w / 4;
        auto col = [&](uint32_t i, float o[3]) {
            if (i < ncol) {
                const uint32_t v = u16(pal, i * 2);
                for (int k = 0; k < 3; ++k) { const uint32_t c = v >> (5 * k) & 31; o[k] = (float)((c << 3) | (c >> 2)); }
            } else { o[0] = 255; o[1] = 0; o[2] = 255; }
        };
        for (int blk = 0; blk < w * h / 16; ++blk) {
            const int bx = (blk % bw) * 4, by = (blk / bw) * 4;
            const size_t io = texel_size + (size_t)blk * 2;
            const uint32_t pi = io + 1 < tn ? u16(tex, io) : 0, base = (pi & 0x3FFF) * 2, mode = pi >> 14;
            float p[4][4] = {};
            float c0[3], c1[3];
            col(base, c0);
            col(base + 1, c1);
            for (int k = 0; k < 3; ++k) { p[0][k] = c0[k]; p[1][k] = c1[k]; }
            p[0][3] = p[1][3] = 255;
            if (mode == 0 || mode == 2) { col(base + 2, p[2]); p[2][3] = 255; }
            if (mode == 2) { col(base + 3, p[3]); p[3][3] = 255; }
            if (mode == 1) { for (int k = 0; k < 3; ++k) p[2][k] = std::floor((c0[k] + c1[k]) / 2); p[2][3] = 255; }
            if (mode == 3) {
                for (int k = 0; k < 3; ++k) {
                    p[2][k] = std::floor((5 * c0[k] + 3 * c1[k]) / 8);
                    p[3][k] = std::floor((3 * c0[k] + 5 * c1[k]) / 8);
                }
                p[2][3] = p[3][3] = 255;
            }
            for (int y = 0; y < 4; ++y) {
                const uint8_t row = byte((size_t)blk * 4 + y);
                for (int x = 0; x < 4; ++x) {
                    const float *s = p[row >> (x * 2) & 3];
                    float *o = &m.rgba[((size_t)(by + y) * w + bx + x) * 4];
                    for (int k = 0; k < 4; ++k) o[k] = s[k] / 255.f;
                }
            }
        }
    } else {
        m.rgba.clear();   // (unknown: drawn untextured)
    }
}

std::string cstr(const std::vector<uint8_t> &b, size_t o) {
    std::string s;
    while (o < b.size() && b[o]) s.push_back((char)b[o++]);
    return s;
}
}  // namespace

bool Model::mirror_locals(std::vector<Local> &l) {
    if (mirror_state == 0) {
        mirror_state = -1;
        const std::vector<M4> keep = world;
        std::vector<Local> rest;
        locals(nullptr, 0, {}, rest);
        pose_locals(rest);
        const std::vector<M4> W = world;
        world = keep;
        mirror_pair.assign(bones.size(), -1);
        for (size_t i = 0; i < bones.size(); ++i) {
            std::string q = bones[i].name;
            for (const auto &[a, b] : {std::pair<const char *, const char *>{"_l", "_r"}, {"_r", "_l"}}) {
                const size_t at = q.find(a);
                if (at != std::string::npos) { q.replace(at, 2, b); break; }
            }
            const int p = bone(q);
            mirror_pair[i] = p >= 0 ? p : (int)i;
        }
        const double tol = 1e-3 * (double)(1 << shift);
        auto sgn = [](int axis) { std::array<double, 3> s{1, 1, 1}; s[axis] = -1; return s; };
        for (int side = 0; side < 3 && mirror_state < 0; ++side) {
            const std::array<double, 3> s0 = sgn(side);
            std::vector<std::array<double, 3>> si(bones.size());
            bool ok = W.size() == bones.size();
            for (size_t i = 0; i < bones.size() && ok; ++i) {
                double best = 1e30;
                for (int ax = 0; ax < 3; ++ax) {
                    const std::array<double, 3> s = sgn(ax);
                    const M4 &P = W[mirror_pair[i]];
                    double err = 0;
                    for (int a = 0; a < 4; ++a)
                        for (int c = 0; c < 3; ++c)
                            err = std::max(err, std::fabs((a < 3 ? s[a] : 1.0) * P[a * 4 + c] * s0[c] - W[i][a * 4 + c]));
                    if (err < best) { best = err; si[i] = s; }
                }
                ok = best < tol;
            }
            if (ok) { mirror_state = 1; mirror_sign = si; mirror_side = s0; }
        }
        if (mirror_state < 0) std::fprintf(stderr, "sm64ds: models: no mirror image of this skeleton (anim_mirror ignored)\n");
    }
    if (mirror_state < 0 || l.size() != bones.size()) return false;
    std::vector<Local> out(l.size());
    for (size_t i = 0; i < l.size(); ++i) {
        const Local &L = l[mirror_pair[i]];
        const std::array<double, 3> &s = mirror_sign[i];
        const std::array<double, 3> &q = bones[i].parent >= 0 ? mirror_sign[bones[i].parent] : mirror_side;
        Local &o = out[i];
        for (int a = 0; a < 3; ++a) {
            o.sc[a] = L.sc[a];
            o.tr[a] = L.tr[a] * q[a];
            for (int c = 0; c < 3; ++c) o.r[a * 3 + c] = s[a] * L.r[a * 3 + c] * q[c];
        }
    }
    l.swap(out);
    return true;
}

int Model::bone(const std::string &name) const {
    for (size_t i = 0; i < bones.size(); ++i)
        if (bones[i].name == name) return (int)i;
    return -1;
}

namespace {
// a corner's place for welding: its bone and its position (in the bone's own space) to 1/4096 unit
struct WeldKey {
    int bone;
    int64_t p[3];
    bool operator<(const WeldKey &o) const {
        return bone != o.bone ? bone < o.bone : p[0] != o.p[0] ? p[0] < o.p[0] : p[1] != o.p[1] ? p[1] < o.p[1] : p[2] < o.p[2];
    }
};
WeldKey weld_key(const Vertex &v) {
    return WeldKey{v.bone, {std::llround(v.pos[0] * 4096.0), std::llround(v.pos[1] * 4096.0), std::llround(v.pos[2] * 4096.0)}};
}
bool in_list(const std::vector<std::string> &l, const std::string &s) { return std::find(l.begin(), l.end(), s) != l.end(); }
}  // namespace

void Model::smooth(const std::vector<std::string> &round, int levels, const std::vector<std::string> &soft, bool patches) {
    // (patches: their material numbered -2 - mat while rounding, so they count as not rounded; given back before the normals)
    if (patches) {
        std::map<WeldKey, int> vid;
        std::vector<int> up;
        auto find = [&](int x) { while (up[x] != x) x = up[x] = up[up[x]]; return x; };
        std::vector<std::array<int, 3>> tv(tris.size(), {-1, -1, -1});
        for (size_t i = 0; i < tris.size(); ++i)
            if (in_list(round, tris[i].mat >= 0 && tris[i].mat < (int)mats.size() ? mats[tris[i].mat].name : std::string()))
                for (int k = 0; k < 3; ++k) {
                    auto [it, fresh] = vid.emplace(weld_key(tris[i].v[k]), (int)up.size());
                    if (fresh) up.push_back((int)up.size());
                    tv[i][k] = it->second;
                }
        for (const auto &t : tv)
            if (t[0] >= 0) { up[find(t[1])] = find(t[0]); up[find(t[2])] = find(t[0]); }
        std::map<std::tuple<int, int, int>, int> count;   // (bone, material, group) -> its triangles
        std::map<std::pair<int, int>, int> most;          // (bone, material) -> its biggest group's
        for (size_t i = 0; i < tris.size(); ++i)
            if (tv[i][0] >= 0) ++count[{tris[i].v[0].bone, tris[i].mat, find(tv[i][0])}];
        for (const auto &[k, n] : count) { int &m = most[{std::get<0>(k), std::get<1>(k)}]; m = std::max(m, n); }
        for (size_t i = 0; i < tris.size(); ++i)
            if (tv[i][0] >= 0 && count[{tris[i].v[0].bone, tris[i].mat, find(tv[i][0])}] * 4 < most[{tris[i].v[0].bone, tris[i].mat}])
                tris[i].mat = -2 - tris[i].mat;
    }
    auto is_round = [&](int mat) { return mat >= 0 && mat < (int)mats.size() && in_list(round, mats[mat].name); };
    auto is_soft = [&](int mat) { return mat >= 0 && mat < (int)mats.size() && in_list(soft, mats[mat].name); };
    // (each bone's rounded corners before: their middle and mean distance from it, to grow the shape back to)
    struct Size { double c[3] = {0, 0, 0}, r = 0; int n = 0; };
    auto sizes = [&]() {
        std::map<int, Size> out;
        std::map<WeldKey, const Vertex *> seen;
        for (const Tri &t : tris)
            if (is_round(t.mat))
                for (const Vertex &v : t.v) seen.emplace(weld_key(v), &v);
        for (const auto &[k, v] : seen) {
            Size &s = out[k.bone];
            for (int a = 0; a < 3; ++a) s.c[a] += v->pos[a];
            ++s.n;
        }
        for (auto &[b, s] : out)
            for (int a = 0; a < 3; ++a) s.c[a] /= s.n;
        for (const auto &[k, v] : seen) {
            Size &s = out[k.bone];
            s.r += std::sqrt((v->pos[0] - s.c[0]) * (v->pos[0] - s.c[0]) + (v->pos[1] - s.c[1]) * (v->pos[1] - s.c[1]) +
                             (v->pos[2] - s.c[2]) * (v->pos[2] - s.c[2])) / s.n;
        }
        return out;
    };
    const std::map<int, Size> before = sizes();
    // the rounded shape's own corners, followed through the levels (where each is now): the other triangles' corners
    // move as the nearest of them does -- an arm's base on the body stays on it, a mouth's teeth stay in the mouth
    struct Track { int bone; double was[3], now[3]; WeldKey key; };
    std::vector<Track> track;
    {
        std::map<WeldKey, bool> seen;
        for (const Tri &t : tris)
            if (is_round(t.mat))
                for (const Vertex &v : t.v)
                    if (seen.emplace(weld_key(v), true).second)
                        track.push_back({v.bone, {v.pos[0], v.pos[1], v.pos[2]}, {v.pos[0], v.pos[1], v.pos[2]}, weld_key(v)});
    }
    // each hole in the rounded shape (a loop of edges only one of its triangles has) closed with a fan to its middle,
    // in the material beside it: the part sitting there (an arm, the tail) hides it, and the shape rounds as one
    {
        std::map<WeldKey, const Vertex *> at;
        std::map<std::pair<WeldKey, WeldKey>, int> owner;   // a directed edge -> its triangle
        for (size_t i = 0; i < tris.size(); ++i)
            if (is_round(tris[i].mat))
                for (int k = 0; k < 3; ++k) {
                    const Vertex &a = tris[i].v[k], &b = tris[i].v[(k + 1) % 3];
                    at.emplace(weld_key(a), &a);
                    owner[{weld_key(a), weld_key(b)}] = (int)i;
                }
        std::map<WeldKey, std::pair<WeldKey, int>> succ;   // a border edge's start -> its end, its triangle
        bool clean = true;
        for (const auto &[e, i] : owner)
            if (!(e.first < e.second || e.second < e.first)) continue;
            else if (!owner.count({e.second, e.first}) && !succ.emplace(e.first, std::make_pair(e.second, i)).second) clean = false;
        std::vector<Tri> fill;
        std::map<WeldKey, bool> used;
        for (const auto &[start, first] : succ) {
            if (!clean || used.count(start)) continue;
            std::vector<WeldKey> loop;
            std::vector<int> by;
            WeldKey k = start;
            while (!used.count(k)) {
                used[k] = true;
                const auto it = succ.find(k);
                if (it == succ.end()) { loop.clear(); break; }
                loop.push_back(k);
                by.push_back(it->second.second);
                k = it->second.first;
            }
            if (loop.size() < 3 || !(k.bone == start.bone && !(k < start) && !(start < k))) continue;
            Vertex mid{};
            for (const WeldKey &q : loop) {
                const Vertex &v = *at[q];
                for (int a = 0; a < 3; ++a) { mid.pos[a] += v.pos[a] / loop.size(); mid.nrm[a] += v.nrm[a] / loop.size(); mid.col[a] += v.col[a] / loop.size(); }
                for (int a = 0; a < 2; ++a) mid.uv[a] += v.uv[a] / loop.size();
            }
            mid.bone = start.bone;
            for (size_t j = 0; j < loop.size(); ++j) {
                const Vertex &a = *at[loop[j]], &b = *at[loop[(j + 1) % loop.size()]];
                fill.push_back({tris[by[j]].mat, {b, a, mid}});   // (the border edge the other way round: the same winding)
            }
        }
        tris.insert(tris.end(), fill.begin(), fill.end());
    }
    const std::vector<Tri> old_tris = tris;   // (the shape as it was, closed: the other parts kept as high over it)
    for (int level = 0; level < levels; ++level) {
        // the rounded triangles' welded corners and edges (an edge: the corners across it, one each triangle)
        std::map<WeldKey, int> id_of;
        std::vector<std::array<double, 3>> P;
        std::vector<std::array<int, 3>> face(tris.size(), {-1, -1, -1});
        for (size_t i = 0; i < tris.size(); ++i) {
            if (!is_round(tris[i].mat)) continue;
            for (int k = 0; k < 3; ++k) {
                const Vertex &v = tris[i].v[k];
                auto [it, fresh] = id_of.emplace(weld_key(v), (int)P.size());
                if (fresh) P.push_back({v.pos[0], v.pos[1], v.pos[2]});
                face[i][k] = it->second;
            }
        }
        if (P.empty()) return;
        auto ekey = [](int a, int b) { return std::make_pair(std::min(a, b), std::max(a, b)); };
        std::map<std::pair<int, int>, std::vector<int>> opp;
        for (const auto &f : face)
            if (f[0] >= 0)
                for (int k = 0; k < 3; ++k) opp[ekey(f[k], f[(k + 1) % 3])].push_back(f[(k + 2) % 3]);
        std::vector<std::vector<int>> nb(P.size()), crease(P.size());
        for (const auto &[e, o] : opp) {
            if (e.first == e.second) continue;
            nb[e.first].push_back(e.second);
            nb[e.second].push_back(e.first);
            if (o.size() != 2) { crease[e.first].push_back(e.second); crease[e.second].push_back(e.first); }
        }
        // the old corners moved (Loop's weights; along a crease its curve's; a corner where creases meet stays)
        std::vector<std::array<double, 3>> Q(P);
        for (size_t i = 0; i < P.size(); ++i) {
            if (crease[i].size() == 2) {
                for (int a = 0; a < 3; ++a) Q[i][a] = 0.75 * P[i][a] + 0.125 * (P[crease[i][0]][a] + P[crease[i][1]][a]);
            } else if (crease[i].empty() && nb[i].size() >= 3) {
                const double n = (double)nb[i].size(), c = 0.375 + 0.25 * std::cos(2.0 * M_PI / n), beta = (0.625 - c * c) / n;
                for (int a = 0; a < 3; ++a) {
                    double s = 0;
                    for (int j : nb[i]) s += P[j][a];
                    Q[i][a] = (1.0 - n * beta) * P[i][a] + beta * s;
                }
            }
        }
        auto edge_point = [&](int a, int b, double out[3]) {
            const auto it = opp.find(ekey(a, b));
            if (it != opp.end() && it->second.size() == 2) {
                const int c = it->second[0], d = it->second[1];
                for (int k = 0; k < 3; ++k) out[k] = 0.375 * (P[a][k] + P[b][k]) + 0.125 * (P[c][k] + P[d][k]);
            } else {
                for (int k = 0; k < 3; ++k) out[k] = 0.5 * (P[a][k] + P[b][k]);
            }
        };
        for (Track &tr : track)
            if (const auto it = id_of.find(tr.key); it != id_of.end()) {
                for (int a = 0; a < 3; ++a) tr.now[a] = Q[it->second][a];
                Vertex v{};
                v.bone = tr.bone;
                for (int a = 0; a < 3; ++a) v.pos[a] = (float)tr.now[a];
                tr.key = weld_key(v);
            }
        std::vector<Tri> next;
        next.reserve(tris.size() * 4);
        for (size_t i = 0; i < tris.size(); ++i) {
            const Tri &t = tris[i];
            if (face[i][0] < 0) { next.push_back(t); continue; }
            Vertex V[3], M[3];
            for (int k = 0; k < 3; ++k) {
                V[k] = t.v[k];
                for (int a = 0; a < 3; ++a) V[k].pos[a] = (float)Q[face[i][k]][a];
                const Vertex &A = t.v[k], &B = t.v[(k + 1) % 3];
                Vertex &m = M[k];
                m = A;
                double p[3];
                edge_point(face[i][k], face[i][(k + 1) % 3], p);
                for (int a = 0; a < 3; ++a) {
                    m.pos[a] = (float)p[a];
                    m.nrm[a] = 0.5f * (A.nrm[a] + B.nrm[a]);
                    m.col[a] = 0.5f * (A.col[a] + B.col[a]);
                }
                for (int a = 0; a < 2; ++a) m.uv[a] = 0.5f * (A.uv[a] + B.uv[a]);
            }
            next.push_back({t.mat, {V[0], M[0], M[2]}});
            next.push_back({t.mat, {M[0], V[1], M[1]}});
            next.push_back({t.mat, {M[2], M[1], V[2]}});
            next.push_back({t.mat, {M[0], M[1], M[2]}});
        }
        tris.swap(next);
    }
    // grown back about each bone's middle to the size it had
    const std::map<int, Size> after = sizes();
    auto grow = [&](int bone, float *p) {
        const auto b = before.find(bone), a = after.find(bone);
        if (b == before.end() || a == after.end() || a->second.r <= 0) return;
        const double g = b->second.r / a->second.r;
        for (int k = 0; k < 3; ++k) p[k] = (float)(b->second.c[k] + (p[k] - a->second.c[k]) * g);
    };
    for (Tri &t : tris)
        if (is_round(t.mat))
            for (Vertex &v : t.v) grow(v.bone, v.pos);
    for (Track &tr : track) {
        float p[3] = {(float)tr.now[0], (float)tr.now[1], (float)tr.now[2]};
        grow(tr.bone, p);
        for (int a = 0; a < 3; ++a) tr.now[a] = p[a];
    }
    // the other triangles' corners (on the same bone) kept as high over the rounded surface as they were over the
    // old one, along the line from the shape's middle (a ball's: an arm's base stays on it, its tip as far out, a mouth's
    // teeth at the lip); where that line meets no surface, moved as the four nearest rounded corners were
    auto surface = [&](const std::vector<std::array<float, 9>> &F, const double c[3], const double dir[3]) {
        double best = -1;   // (the farthest crossing: the outside)
        for (const auto &f : F) {
            const double e1[3] = {f[3] - f[0], f[4] - f[1], f[5] - f[2]}, e2[3] = {f[6] - f[0], f[7] - f[1], f[8] - f[2]};
            const double p[3] = {dir[1] * e2[2] - dir[2] * e2[1], dir[2] * e2[0] - dir[0] * e2[2], dir[0] * e2[1] - dir[1] * e2[0]};
            const double det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
            if (std::fabs(det) < 1e-12) continue;
            const double s0[3] = {c[0] - f[0], c[1] - f[1], c[2] - f[2]};
            const double u = (s0[0] * p[0] + s0[1] * p[1] + s0[2] * p[2]) / det;
            if (u < -1e-6 || u > 1 + 1e-6) continue;
            const double q[3] = {s0[1] * e1[2] - s0[2] * e1[1], s0[2] * e1[0] - s0[0] * e1[2], s0[0] * e1[1] - s0[1] * e1[0]};
            const double v = (dir[0] * q[0] + dir[1] * q[1] + dir[2] * q[2]) / det;
            if (v < -1e-6 || u + v > 1 + 1e-6) continue;
            const double t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
            if (t > 0) best = std::max(best, t);
        }
        return best;
    };
    auto faces = [&](const std::vector<Tri> &ts, int bone) {
        std::vector<std::array<float, 9>> F;
        for (const Tri &t : ts)
            if (is_round(t.mat) && t.v[0].bone == bone)
                F.push_back({t.v[0].pos[0], t.v[0].pos[1], t.v[0].pos[2], t.v[1].pos[0], t.v[1].pos[1], t.v[1].pos[2],
                             t.v[2].pos[0], t.v[2].pos[1], t.v[2].pos[2]});
        return F;
    };
    std::map<int, std::vector<std::array<float, 9>>> old_f, new_f;
    for (const auto &[b, sz] : before) { old_f[b] = faces(old_tris, b); new_f[b] = faces(tris, b); }
    for (Tri &t : tris) {
        if (is_round(t.mat)) continue;
        for (Vertex &v : t.v) {
            if (const auto b = before.find(v.bone); b != before.end()) {
                const double *c = b->second.c;
                double dir[3] = {v.pos[0] - c[0], v.pos[1] - c[1], v.pos[2] - c[2]};
                const double len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
                if (len > 1e-9) {
                    for (double &x : dir) x /= len;
                    const double r0 = surface(old_f[v.bone], c, dir), r1 = surface(new_f[v.bone], c, dir);
                    if (r0 > 0 && r1 > 0) {
                        for (int a = 0; a < 3; ++a) v.pos[a] = (float)(c[a] + dir[a] * (r1 + len - r0));
                        continue;
                    }
                }
            }
            std::vector<std::pair<double, const Track *>> near;
            for (const Track &tr : track) {
                if (tr.bone != v.bone) continue;
                near.push_back({(v.pos[0] - tr.was[0]) * (v.pos[0] - tr.was[0]) + (v.pos[1] - tr.was[1]) * (v.pos[1] - tr.was[1]) +
                                    (v.pos[2] - tr.was[2]) * (v.pos[2] - tr.was[2]),
                                &tr});
            }
            if (near.empty()) continue;
            const size_t n = std::min<size_t>(4, near.size());
            std::partial_sort(near.begin(), near.begin() + n, near.end(),
                              [](const auto &a, const auto &b) { return a.first < b.first; });
            double d[3] = {0, 0, 0}, wsum = 0;
            for (size_t j = 0; j < n; ++j) {
                const double w = 1.0 / std::max(near[j].first, 1e-12);
                wsum += w;
                for (int a = 0; a < 3; ++a) d[a] += w * (near[j].second->now[a] - near[j].second->was[a]);
            }
            for (int a = 0; a < 3; ++a) v.pos[a] += (float)(d[a] / wsum);
        }
    }
    for (Tri &t : tris)
        if (t.mat <= -2) t.mat = -2 - t.mat;   // (the patches' own materials back)
    // the normals: each welded corner's the sum of its triangles' (by area), each triangle's turned to the side its
    // own normals face; a rounded corner from the rounded triangles, a soft one from its material's
    std::map<std::pair<int, WeldKey>, std::array<double, 3>> acc;
    auto group = [&](int mat) { return is_round(mat) ? -1 : mat; };
    for (const Tri &t : tris) {
        if (!is_round(t.mat) && !is_soft(t.mat)) continue;
        double e1[3], e2[3], n[3], o[3] = {0, 0, 0};
        for (int a = 0; a < 3; ++a) { e1[a] = t.v[1].pos[a] - t.v[0].pos[a]; e2[a] = t.v[2].pos[a] - t.v[0].pos[a]; }
        n[0] = e1[1] * e2[2] - e1[2] * e2[1];
        n[1] = e1[2] * e2[0] - e1[0] * e2[2];
        n[2] = e1[0] * e2[1] - e1[1] * e2[0];
        for (const Vertex &v : t.v)
            for (int a = 0; a < 3; ++a) o[a] += v.nrm[a];
        const double sgn = n[0] * o[0] + n[1] * o[1] + n[2] * o[2] < 0 ? -1.0 : 1.0;
        for (const Vertex &v : t.v) {
            auto &s = acc[{group(t.mat), weld_key(v)}];
            for (int a = 0; a < 3; ++a) s[a] += sgn * n[a];
        }
    }
    for (Tri &t : tris) {
        if (!is_round(t.mat) && !is_soft(t.mat)) continue;
        for (Vertex &v : t.v) {
            const auto it = acc.find({group(t.mat), weld_key(v)});
            if (it == acc.end()) continue;
            const auto &s = it->second;
            const double l = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
            if (l > 0)
                for (int a = 0; a < 3; ++a) v.nrm[a] = (float)(s[a] / l);
        }
    }
}

void Model::curve(int level) {
    if (level < 2) return;
    using V3 = std::array<double, 3>;
    using Key = std::array<int, 4>;   // (the bone, the place in its space to 1/32)
    auto dot = [](const V3 &a, const V3 &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    auto unit = [&](V3 a) {
        const double l = std::sqrt(dot(a, a));
        if (l > 1e-9) for (double &c : a) c /= l;
        return a;
    };
    auto pos = [](const Vertex &v) { return V3{v.pos[0], v.pos[1], v.pos[2]}; };
    auto nrm = [](const Vertex &v) { return V3{v.nrm[0], v.nrm[1], v.nrm[2]}; };
    auto bone_of = [](const Vertex &v) { return v.bone < 0 ? -1 - v.bone : v.bone; };
    auto key = [&](const Vertex &v) {
        return Key{bone_of(v), (int)std::lround(v.pos[0] * 32), (int)std::lround(v.pos[1] * 32), (int)std::lround(v.pos[2] * 32)};
    };
    auto flat = [&](const Tri &t) {   // (corners on two bones; no normals; or every normal in the face's own plane)
        if (t.v[0].bone != t.v[1].bone || t.v[0].bone != t.v[2].bone) return true;
        V3 a = pos(t.v[0]), b = pos(t.v[1]), c = pos(t.v[2]);
        for (int k = 0; k < 3; ++k) { b[k] -= a[k]; c[k] -= a[k]; }
        const V3 f{b[1] * c[2] - b[2] * c[1], b[2] * c[0] - b[0] * c[2], b[0] * c[1] - b[1] * c[0]};
        const double fl = std::sqrt(dot(f, f));
        if (fl <= 1e-9) return true;
        for (const Vertex &v : t.v)
            if (const V3 n = nrm(v); std::sqrt(dot(n, n)) < 0.1) return true;
        for (const Vertex &v : t.v)
            if (const V3 n = unit(nrm(v)); std::fabs(dot(f, n)) >= 0.1 * fl) return false;
        return true;
    };
    std::map<std::pair<Key, Key>, int> edges;
    std::map<Key, std::vector<std::pair<V3, V3>>> corners;   // (a group's first normal, its sum)
    auto edge = [](const Key &a, const Key &b) { return a < b ? std::make_pair(a, b) : std::make_pair(b, a); };
    for (const Tri &t : tris) {
        if (flat(t)) continue;
        for (int k = 0; k < 3; ++k) {
            const Key a = key(t.v[k]), b = key(t.v[(k + 1) % 3]);
            if (a != b) ++edges[edge(a, b)];
            const V3 n = unit(nrm(t.v[k]));
            auto &gs = corners[a];
            auto g = std::find_if(gs.begin(), gs.end(), [&](const auto &q) { return dot(n, q.first) >= 0.766; });
            if (g == gs.end()) gs.push_back({n, n});
            else for (int c = 0; c < 3; ++c) g->second[c] += n[c];
        }
    }
    std::vector<Tri> out;
    for (const Tri &t : tris) {
        if (flat(t)) { out.push_back(t); continue; }
        V3 P[3], N[3];
        Key K[3];
        for (int k = 0; k < 3; ++k) {
            P[k] = pos(t.v[k]); K[k] = key(t.v[k]); N[k] = unit(nrm(t.v[k]));
            for (const auto &g : corners[K[k]])
                if (dot(N[k], g.first) >= 0.766) { N[k] = unit(g.second); break; }
        }
        auto ctl = [&](int i, int j) {   // (the edge's control point a third of the way from corner i to j)
            V3 r, d;
            for (int c = 0; c < 3; ++c) d[c] = P[j][c] - P[i][c];
            const double w = edges[edge(K[i], K[j])] < 2 ? 0.0 : dot(d, N[i]);
            for (int c = 0; c < 3; ++c) r[c] = (2 * P[i][c] + P[j][c] - w * N[i][c]) / 3;
            return r;
        };
        auto mid = [&](int i, int j) {
            V3 d, s;
            for (int c = 0; c < 3; ++c) { d[c] = P[j][c] - P[i][c]; s[c] = N[i][c] + N[j][c]; }
            const double dd = dot(d, d), v = dd > 1e-12 ? 2 * dot(d, s) / dd : 0.0;
            for (int c = 0; c < 3; ++c) s[c] -= v * d[c];
            return unit(s);
        };
        const V3 b210 = ctl(0, 1), b120 = ctl(1, 0), b021 = ctl(1, 2), b012 = ctl(2, 1), b102 = ctl(2, 0), b201 = ctl(0, 2);
        const V3 n110 = mid(0, 1), n011 = mid(1, 2), n101 = mid(2, 0);
        auto point = [&](int i, int j) {
            const double u = (double)i / level, v = (double)j / level, w = 1 - u - v;
            Vertex o = t.v[0];
            V3 n;
            for (int c = 0; c < 3; ++c) {
                const double e = (b210[c] + b120[c] + b021[c] + b012[c] + b102[c] + b201[c]) / 6, m = (P[0][c] + P[1][c] + P[2][c]) / 3;
                o.pos[c] = (float)(P[0][c] * u * u * u + P[1][c] * v * v * v + P[2][c] * w * w * w + 3 * (b210[c] * u * u * v + b120[c] * u * v * v +
                                   b201[c] * u * u * w + b021[c] * v * v * w + b102[c] * u * w * w + b012[c] * v * w * w) + 6 * (e + (e - m) / 2) * u * v * w);
                n[c] = N[0][c] * u * u + N[1][c] * v * v + N[2][c] * w * w + n110[c] * u * v + n011[c] * v * w + n101[c] * u * w;
                o.col[c] = (float)(t.v[0].col[c] * u + t.v[1].col[c] * v + t.v[2].col[c] * w);
            }
            n = unit(n);
            for (int c = 0; c < 3; ++c) o.nrm[c] = (float)n[c];
            for (int c = 0; c < 2; ++c) o.uv[c] = (float)(t.v[0].uv[c] * u + t.v[1].uv[c] * v + t.v[2].uv[c] * w);
            return o;
        };
        for (int i = 0; i < level; ++i)
            for (int j = 0; j < level - i; ++j) {
                out.push_back({t.mat, {point(i, j), point(i + 1, j), point(i, j + 1)}});
                if (i + j < level - 1) out.push_back({t.mat, {point(i + 1, j), point(i + 1, j + 1), point(i, j + 1)}});
            }
    }
    tris = std::move(out);
}

bool Model::texture(const std::string &name, const Material &like, Material &out) const {
    const uint8_t *b = raw.data();
    const size_t n = raw.size();
    if (n < 0x30) return false;
    const uint32_t ntex = u32(b, 0x14), ptex = u32(b, 0x18), npal = u32(b, 0x1c), ppal = u32(b, 0x20);
    for (uint32_t ti = 0; ti < ntex && ptex + (size_t)(ti + 1) * 0x14 <= n; ++ti) {
        const size_t to = ptex + (size_t)ti * 0x14;
        if (cstr(raw, u32(b, to)) != name) continue;
        const uint32_t td = u32(b, to + 4), tsz = u32(b, to + 8), tfl = u32(b, to + 0x10);
        const int fmt = tfl >> 26 & 7, w = 8 << (tfl >> 20 & 7), h = 8 << (tfl >> 23 & 7);
        // its palette
        int best = -1, best_len = -1;
        for (uint32_t pi = 0; pi < npal && ppal + (size_t)(pi + 1) * 0x10 <= n; ++pi) {
            std::string pn = cstr(raw, u32(b, ppal + (size_t)pi * 0x10));
            if (pn == name + "_pl" || pn == name) { best = (int)pi; break; }
            if (pn.size() > 3 && pn.compare(pn.size() - 3, 3, "_pl") == 0) pn.resize(pn.size() - 3);
            size_t k = 0;
            while (k < pn.size() && k < name.size() && pn[k] == name[k]) ++k;
            if ((int)k > best_len) best_len = (int)k, best = (int)pi;
        }
        const uint8_t *pal = nullptr;
        size_t pn = 0;
        if (best >= 0 && fmt != 7) {
            const size_t po = ppal + (size_t)best * 0x10, pd = u32(b, po + 4), ps = u32(b, po + 8);
            if (pd + ps <= n) { pal = b + pd; pn = ps; }
        }
        const size_t tn = std::min<size_t>(tsz + (fmt == 5 ? tsz / 2 : 0), td < n ? n - td : 0);
        out = like;
        out.name = like.name + ":" + name;
        out.w = w;
        out.h = h;
        out.rgba.clear();
        if (td < n) decode(b + td, tn, pal, pn, fmt, w, h, tfl >> 29 & 1, out);
        return !out.rgba.empty();
    }
    return false;
}

bool Model::load(const std::vector<uint8_t> &bv) {
    const uint8_t *b = bv.data();
    const size_t n = bv.size();
    if (n < 0x30) return false;
    raw = bv;
    shift = b[0];
    const uint32_t nb = u32(b, 4), pb = u32(b, 8);
    if ((size_t)pb + (size_t)nb * 0x40 > n) return false;
    bones.clear();
    struct Lists { std::vector<uint8_t> mats, dls; };
    std::vector<Lists> lists;
    for (uint32_t i = 0; i < nb; ++i) {
        const size_t o = pb + (size_t)i * 0x40;
        Bone bn;
        bn.name = cstr(bv, u32(b, o + 4));
        for (int k = 0; k < 3; ++k) {
            bn.sc[k] = s32(b, o + 0x10 + 4 * k) / 4096.0;
            bn.rot[k] = s16(b, o + 0x1c + 2 * k) / 4096.0 * 2 * kPi;
            bn.tr[k] = s32(b, o + 0x24 + 4 * k) / 4096.0;
        }
        bn.bill = u32(b, o + 0x3C) & 1;
        const int idx = s16(b, o), par = idx + s16(b, o + 8);
        bn.parent = par >= 0 && par < (int)i && par != idx ? par : -1;
        bones.push_back(bn);
        const uint32_t cnt = u16(b, o + 0x30), pm = u32(b, o + 0x34), pd = u32(b, o + 0x38);
        Lists l;
        if (pm + cnt <= n && pd + cnt <= n) {
            l.mats.assign(b + pm, b + pm + cnt);
            l.dls.assign(b + pd, b + pd + cnt);
        }
        lists.push_back(l);
    }
    // materials and their textures
    const uint32_t nmat = u32(b, 0x24), pmat = u32(b, 0x28), ntex = u32(b, 0x14), ptex = u32(b, 0x18), npal = u32(b, 0x1c),
                   ppal = u32(b, 0x20);
    mats.clear();
    for (uint32_t i = 0; i < nmat && pmat + (size_t)(i + 1) * 0x30 <= n; ++i) {
        const size_t o = pmat + (size_t)i * 0x30;
        Material m;
        m.name = cstr(bv, u32(b, o));
        const uint32_t ti = u32(b, o + 4), pi = u32(b, o + 8), teximg = u32(b, o + 0x20);
        m.polyattr = u32(b, o + 0x24);
        m.difamb = u32(b, o + 0x28);
        m.specemi = u32(b, o + 0x2C);
        if (teximg >> 30 == 1) {
            m.tsrt = true;
            m.ss = s32(b, o + 0x0c) / 4096.f;
            m.st = s32(b, o + 0x10) / 4096.f;
            m.ts = s32(b, o + 0x18) / 4096.f;
            m.tt = s32(b, o + 0x1c) / 4096.f;
        }
        if (ti < ntex && ptex + (size_t)(ti + 1) * 0x14 <= n) {
            const size_t to = ptex + (size_t)ti * 0x14;
            const uint32_t td = u32(b, to + 4), tsz = u32(b, to + 8), tfl = u32(b, to + 0x10);
            const int fmt = tfl >> 26 & 7, w = 8 << (tfl >> 20 & 7), h = 8 << (tfl >> 23 & 7);
            const uint8_t *pal = nullptr;
            size_t pn = 0;
            if (pi < npal && ppal + (size_t)(pi + 1) * 0x10 <= n) {
                const size_t po = ppal + (size_t)pi * 0x10, pd = u32(b, po + 4), ps = u32(b, po + 8);
                if (pd + ps <= n) { pal = b + pd; pn = ps; }
            }
            const size_t tn = std::min<size_t>(tsz + (fmt == 5 ? tsz / 2 : 0), td < n ? n - td : 0);
            m.w = w;
            m.h = h;
            if (td < n) decode(b + td, tn, pal, pn, fmt, w, h, tfl >> 29 & 1, m);
            m.rs = teximg >> 16 & 1;
            m.rt = teximg >> 17 & 1;
            m.fs = teximg >> 18 & 1;
            m.ft = teximg >> 19 & 1;
        }
        mats.push_back(std::move(m));
    }
    // the display lists, run once: each vertex in its bone's own space (bmd_render.Model.run)
    pose(nullptr, 0, {});
    const uint32_t ng = u32(b, 0x0c), pg = u32(b, 0x10), tbm = u32(b, 0x2c);
    tris.clear();
    for (size_t bi = 0; bi < bones.size(); ++bi)
        for (size_t j = 0; j < lists[bi].mats.size(); ++j) {
            const int mi = lists[bi].mats[j], di = lists[bi].dls[j];
            if (mi >= (int)mats.size() || (uint32_t)di >= ng || pg + (size_t)di * 8 + 8 > n) continue;
            const uint32_t cnt = u32(b, pg + di * 8), ptr = u32(b, pg + di * 8 + 4);
            for (uint32_t k = 0; k < cnt; ++k) {
                const size_t r = ptr + (size_t)k * 0x10;
                if (r + 0x10 > n) break;
                const uint32_t nm = u32(b, r), pm = u32(b, r + 4), sz = u32(b, r + 8), dp = u32(b, r + 12);
                if (pm + nm > n || dp + sz > n) continue;
                // run it
                std::vector<uint32_t> words;
                for (uint32_t q = 0; q + 3 < sz; q += 4) words.push_back(u32(b, dp + q));
                int cur = (int)bi;
                bool nrot = false;   // normals turned by the bone (only after a MTX_RESTORE, as bmd_render)
                double pos[3] = {0, 0, 0};
                float nrm[3] = {0, 1, 0}, uv[2] = {0, 0}, colr[3] = {1, 1, 1};
                int prim = 0;
                std::vector<Vertex> verts;
                // a vertex: its place in the bone's space; its normal in the bone's (nrot) or the model's
                auto emit = [&]() {
                    Vertex v;
                    for (int a = 0; a < 3; ++a) { v.pos[a] = (float)pos[a]; v.nrm[a] = nrm[a]; v.col[a] = colr[a]; }
                    v.uv[0] = uv[0];
                    v.uv[1] = uv[1];
                    v.bone = nrot ? cur : -1 - cur;   // (negative: the normal as it is)
                    verts.push_back(v);
                };
                auto flush = [&]() {
                    const size_t nv = verts.size();
                    auto add = [&](const Vertex &a, const Vertex &c, const Vertex &d) { tris.push_back(Tri{mi, {a, c, d}}); };
                    if (prim == 0) for (size_t q = 0; q + 2 < nv; q += 3) add(verts[q], verts[q + 1], verts[q + 2]);
                    else if (prim == 1)
                        for (size_t q = 0; q + 3 < nv; q += 4) { add(verts[q], verts[q + 1], verts[q + 2]); add(verts[q], verts[q + 2], verts[q + 3]); }
                    else if (prim == 2)
                        for (size_t q = 0; q + 2 < nv; ++q) {
                            if (q % 2 == 0) add(verts[q], verts[q + 1], verts[q + 2]);
                            else add(verts[q + 1], verts[q], verts[q + 2]);
                        }
                    else if (prim == 3)
                        for (size_t q = 0; q + 3 < nv; q += 2) { add(verts[q], verts[q + 1], verts[q + 3]); add(verts[q], verts[q + 3], verts[q + 2]); }
                };
                auto sx = [](uint32_t v) { return (double)(int16_t)(v & 0xFFFF); };
                auto s10 = [](uint32_t v) { return (double)(v >= 512 ? (int)v - 1024 : (int)v); };
                size_t i = 0;
                while (i < words.size()) {
                    const uint32_t w = words[i++];
                    for (int c4 = 0; c4 < 4; ++c4) {
                        const int c = w >> (8 * c4) & 0xFF, np = kNParam.n[c];
                        uint32_t p[32] = {};
                        for (int q = 0; q < np; ++q) p[q] = i + q < words.size() ? words[i + q] : 0;
                        i += np;
                        if (c == 0x14) {
                            const uint32_t s = p[0] & 31;
                            const int bone_i = s < nm ? s16(b, tbm + 2 * (size_t)b[pm + s]) : (int)s;
                            if (bone_i >= 0 && bone_i < (int)bones.size()) { cur = bone_i; nrot = true; }
                        } else if (c == 0x20) {
                            const uint32_t v = p[0];   // (vertex colour: 5 bits a channel, /31)
                            colr[0] = (v & 31) / 31.f; colr[1] = (v >> 5 & 31) / 31.f; colr[2] = (v >> 10 & 31) / 31.f;
                        } else if (c == 0x21) {
                            for (int a = 0; a < 3; ++a) { const uint32_t q = p[0] >> (10 * a) & 0x3FF; nrm[a] = (float)(s10(q) / 512); }
                        } else if (c == 0x22) {
                            uv[0] = (float)(sx(p[0]) / 16);
                            uv[1] = (float)(sx(p[0] >> 16) / 16);
                        } else if (c == 0x23) {
                            pos[0] = sx(p[0]) / 4096; pos[1] = sx(p[0] >> 16) / 4096; pos[2] = sx(p[1]) / 4096;
                            emit();
                        } else if (c == 0x24) {
                            for (int a = 0; a < 3; ++a) pos[a] = s10(p[0] >> (10 * a) & 0x3FF) / 64;
                            emit();
                        } else if (c == 0x25 || c == 0x26 || c == 0x27) {
                            const double a = sx(p[0]) / 4096, d = sx(p[0] >> 16) / 4096;
                            if (c == 0x25) { pos[0] = a; pos[1] = d; }
                            else if (c == 0x26) { pos[0] = a; pos[2] = d; }
                            else { pos[1] = a; pos[2] = d; }
                            emit();
                        } else if (c == 0x28) {
                            for (int a = 0; a < 3; ++a) pos[a] += s10(p[0] >> (10 * a) & 0x3FF) / 4096;
                            emit();
                        } else if (c == 0x40) {
                            flush();
                            prim = p[0] & 3;
                            verts.clear();
                        } else if (c == 0x41) {
                            flush();
                            verts.clear();
                        }
                    }
                }
                flush();
            }
        }
    return !tris.empty();
}

void Model::pose(const Anim *anim, double frame, const std::vector<Extra> &extras) {
    std::vector<Local> l;
    locals(anim, frame, extras, l);
    pose_locals(l);
}

void Model::locals(const Anim *anim, double frame, const std::vector<Extra> &extras, std::vector<Local> &out) const {
    const bool use = anim && anim->frames > 0 && anim->bones > 0;
    int f0 = 0, f1 = 0;
    double wt = 0;
    if (use) {
        const double fl = std::floor(frame);
        f0 = (int)pmod(fl, anim->frames);
        f1 = (f0 + 1) % anim->frames;
        wt = frame - fl;
    }
    out.resize(bones.size());
    for (size_t i = 0; i < bones.size(); ++i) {
        const Bone &bn = bones[i];
        Local &L = out[i];
        double rot[3];
        for (int k = 0; k < 3; ++k) { L.sc[k] = bn.sc[k]; rot[k] = bn.rot[k]; L.tr[k] = bn.tr[k]; }
        if (use && (int)i < anim->bones)
            for (int c = 0; c < 9; ++c) {
                const double a0 = anim->at((int)i, c, f0);
                double a1 = anim->at((int)i, c, f1);
                if (c >= 3 && c < 6) a1 = a0 + pmod(a1 - a0 + kPi, 2 * kPi) - kPi;
                const double v = a0 + (a1 - a0) * wt;
                (c < 3 ? L.sc : c < 6 ? rot : L.tr)[c % 3] = v;
            }
        for (const Extra &e : extras)
            if (e.bone == bn.name)
                for (int k = 0; k < 3; ++k) { rot[k] += e.rot[k] * kPi / 180; L.tr[k] += e.tr[k]; }
        euler(rot[0], rot[1], rot[2], L.r);
    }
}

void Model::pose_locals(const std::vector<Local> &l) {
    world.assign(bones.size(), m4_identity());
    for (size_t i = 0; i < bones.size() && i < l.size(); ++i) {
        const Local &L = l[i];
        M4 m = m4_identity();
        for (int a = 0; a < 3; ++a)
            for (int c = 0; c < 3; ++c) m[a * 4 + c] = L.r[a * 3 + c] * L.sc[a];
        for (int c = 0; c < 3; ++c) m[12 + c] = L.tr[c];
        if (bones[i].parent >= 0) m = m4_mul(m, world[bones[i].parent]);
        world[i] = m;
    }
    M4 s = m4_identity();
    s[0] = s[5] = s[10] = (double)(1 << shift);
    for (M4 &w : world) w = m4_mul(s, w);
}

namespace {
void quat_of(const double m[9], double q[4]) {   // (w, x, y, z) of a rotation matrix; quat_mat undoes it
    const double t = m[0] + m[4] + m[8];
    if (t > 0) {
        const double s = std::sqrt(t + 1.0) * 2;
        q[0] = s / 4; q[1] = (m[7] - m[5]) / s; q[2] = (m[2] - m[6]) / s; q[3] = (m[3] - m[1]) / s;
    } else if (m[0] > m[4] && m[0] > m[8]) {
        const double s = std::sqrt(1.0 + m[0] - m[4] - m[8]) * 2;
        q[0] = (m[7] - m[5]) / s; q[1] = s / 4; q[2] = (m[1] + m[3]) / s; q[3] = (m[2] + m[6]) / s;
    } else if (m[4] > m[8]) {
        const double s = std::sqrt(1.0 + m[4] - m[0] - m[8]) * 2;
        q[0] = (m[2] - m[6]) / s; q[1] = (m[1] + m[3]) / s; q[2] = s / 4; q[3] = (m[5] + m[7]) / s;
    } else {
        const double s = std::sqrt(1.0 + m[8] - m[0] - m[4]) * 2;
        q[0] = (m[3] - m[1]) / s; q[1] = (m[2] + m[6]) / s; q[2] = (m[5] + m[7]) / s; q[3] = s / 4;
    }
}
void quat_mat(const double q[4], double m[9]) {
    const double w = q[0], x = q[1], y = q[2], z = q[3];
    m[0] = 1 - 2 * (y * y + z * z); m[1] = 2 * (x * y - z * w);     m[2] = 2 * (x * z + y * w);
    m[3] = 2 * (x * y + z * w);     m[4] = 1 - 2 * (x * x + z * z); m[5] = 2 * (y * z - x * w);
    m[6] = 2 * (x * z - y * w);     m[7] = 2 * (y * z + x * w);     m[8] = 1 - 2 * (x * x + y * y);
}
}  // namespace

void blend_locals(const std::vector<Local> &a, const std::vector<Local> &b, double w, std::vector<Local> &out) {
    const size_t n = std::min(a.size(), b.size());
    out.resize(n);
    for (size_t i = 0; i < n; ++i) {
        Local &o = out[i];
        for (int k = 0; k < 3; ++k) {
            o.sc[k] = a[i].sc[k] + (b[i].sc[k] - a[i].sc[k]) * w;
            o.tr[k] = a[i].tr[k] + (b[i].tr[k] - a[i].tr[k]) * w;
        }
        double qa[4], qb[4], q[4];
        quat_of(a[i].r, qa);
        quat_of(b[i].r, qb);
        double d = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
        if (d < 0) { for (double &c : qb) c = -c; d = -d; }   // (the shorter way round)
        double ka = 1 - w, kb = w;
        if (d < 0.9995) {
            const double th = std::acos(std::min(1.0, d)), sn = std::sin(th);
            ka = std::sin((1 - w) * th) / sn;
            kb = std::sin(w * th) / sn;
        }
        double l = 0;
        for (int c = 0; c < 4; ++c) q[c] = qa[c] * ka + qb[c] * kb, l += q[c] * q[c];
        l = std::sqrt(l) + 1e-12;
        for (double &c : q) c /= l;
        quat_mat(q, o.r);
    }
}

// ---- the view ----------------------------------------------------------------------------------------------------
void project(const std::vector<const Model *> &ms, const View &vw, std::vector<MeshVert> &out) {
    out.clear();
    // the view (bmd_render.view_matrix: flip(y) @ Rz @ Rx @ Ry)
    const double y = vw.yaw * kPi / 180, p = vw.pitch * kPi / 180, r = vw.roll * kPi / 180;
    const double Ry[9] = {std::cos(y), 0, std::sin(y), 0, 1, 0, -std::sin(y), 0, std::cos(y)};
    const double Rx[9] = {1, 0, 0, 0, std::cos(p), -std::sin(p), 0, std::sin(p), std::cos(p)};
    const double Rz[9] = {std::cos(r), -std::sin(r), 0, std::sin(r), std::cos(r), 0, 0, 0, 1};
    auto mul3 = [](const double *a, const double *b, double *o) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) o[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
    };
    double t1[9], R[9];
    mul3(Rx, Ry, t1);
    mul3(Rz, t1, R);
    for (int j = 0; j < 3; ++j) R[3 + j] = -R[3 + j];
    const double kx = (vw.mirror ? -vw.k : vw.k) * vw.xs, nx = vw.mirror ? -1 : 1;
    double pc[3];   // (vw.piv in the view)
    for (int a = 0; a < 3; ++a) pc[a] = R[a * 3] * vw.piv[0] + R[a * 3 + 1] * vw.piv[1] + R[a * 3 + 2] * vw.piv[2];
    int mat0 = 0;
    for (const Model *m : ms) {
        if (m->world.empty()) { mat0 += (int)m->mats.size(); continue; }
        // each bone's normal matrix: its rotation rows made unit length (bmd_render's N)
        std::vector<std::array<double, 9>> N(m->world.size());
        for (size_t bi = 0; bi < m->world.size(); ++bi)
            for (int a = 0; a < 3; ++a) {
                const double *row = &m->world[bi][a * 4];
                const double l = std::sqrt(row[0] * row[0] + row[1] * row[1] + row[2] * row[2]) + 1e-9;
                for (int c = 0; c < 3; ++c) N[bi][a * 3 + c] = row[c] / l;
            }
        for (const Tri &t : m->tris) {
            const Material &mt = m->mats[t.mat];
            for (int k = 0; k < 3; ++k) {
                const Vertex &s = t.v[k];
                const int bi = std::min(s.bone >= 0 ? s.bone : -1 - s.bone, (int)m->world.size() - 1);
                const M4 &M = m->world[bi];
                double w[3], n[3];
                for (int c = 0; c < 3; ++c) w[c] = s.pos[0] * M[c] + s.pos[1] * M[4 + c] + s.pos[2] * M[8 + c] + M[12 + c];
                if (s.bone >= 0)
                    for (int c = 0; c < 3; ++c) n[c] = s.nrm[0] * N[bi][c] + s.nrm[1] * N[bi][3 + c] + s.nrm[2] * N[bi][6 + c];
                else
                    for (int c = 0; c < 3; ++c) n[c] = s.nrm[c];
                double pv[3], pn[3];
                for (int a = 0; a < 3; ++a) {
                    pv[a] = R[a * 3] * w[0] + R[a * 3 + 1] * w[1] + R[a * 3 + 2] * w[2];
                    pn[a] = R[a * 3] * n[0] + R[a * 3 + 1] * n[1] + R[a * 3 + 2] * n[2];
                }
                if (bi < (int)m->bones.size() && m->bones[bi].bill) {   // a billboard: its own piece flat to the viewer, round its bone
                    double o3[3];
                    for (int a = 0; a < 3; ++a) o3[a] = R[a * 3] * M[12] + R[a * 3 + 1] * M[13] + R[a * 3 + 2] * M[14];
                    const double sx = std::sqrt(M[0] * M[0] + M[1] * M[1] + M[2] * M[2]), sy = std::sqrt(M[4] * M[4] + M[5] * M[5] + M[6] * M[6]);
                    pv[0] = o3[0] + s.pos[0] * sx * nx;   // (mirrored: the picture itself not)
                    pv[1] = o3[1] - s.pos[1] * sy;
                    pv[2] = o3[2];
                    pn[0] = 0; pn[1] = 0; pn[2] = 1;
                }
                if (vw.persp > 0) {   // (nearer the camera, larger)
                    const double f = vw.persp / std::max(vw.persp - (pv[2] - pc[2]), vw.persp * 0.1);
                    for (int a = 0; a < 2; ++a) pv[a] = pc[a] + (pv[a] - pc[a]) * f;
                }
                MeshVert o;
                o.x = (float)(vw.ax + kx * pv[0]);
                o.y = (float)(vw.ay + vw.k * pv[1]);
                o.z = (float)pv[2];
                o.nx = (float)(pn[0] * nx); o.ny = (float)pn[1]; o.nz = (float)pn[2];
                double u = s.uv[0], v = s.uv[1];
                if (mt.tsrt) { u = u * mt.ss + mt.ts * mt.w; v = v * mt.st + mt.tt * mt.h; }
                o.u = mt.w > 0 ? (float)(u / mt.w) : 0.f;
                o.v = mt.h > 0 ? (float)(v / mt.h) : 0.f;
                o.r = s.col[0]; o.g = s.col[1]; o.b = s.col[2];
                o.mat = mat0 + t.mat;
                out.push_back(o);
            }
            // (mirrored, the picture's x turned over turns each triangle's corners the other way round: two swapped back,
            // so its front stays its front -- else a one-sided model shows the inside of its far side, dark and faceless)
            if (vw.mirror) std::swap(out[out.size() - 1], out[out.size() - 2]);
        }
        mat0 += (int)m->mats.size();
    }
}

bool bone_point(const Model &m, int bone, const View &vw, const double off[3], double out[3]) {
    if (bone < 0 || bone >= (int)m.world.size()) return false;
    const double y = vw.yaw * kPi / 180, p = vw.pitch * kPi / 180, r = vw.roll * kPi / 180;
    const double Ry[9] = {std::cos(y), 0, std::sin(y), 0, 1, 0, -std::sin(y), 0, std::cos(y)};
    const double Rx[9] = {1, 0, 0, 0, std::cos(p), -std::sin(p), 0, std::sin(p), std::cos(p)};
    const double Rz[9] = {std::cos(r), -std::sin(r), 0, std::sin(r), std::cos(r), 0, 0, 0, 1};
    auto mul3 = [](const double *a, const double *b, double *o) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) o[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
    };
    double t1[9], R[9];
    mul3(Rx, Ry, t1);
    mul3(Rz, t1, R);
    for (int j = 0; j < 3; ++j) R[3 + j] = -R[3 + j];
    const M4 &M = m.world[bone];
    double w[3];
    for (int c = 0; c < 3; ++c) w[c] = off[0] * M[c] + off[1] * M[4 + c] + off[2] * M[8 + c] + M[12 + c];
    double pv[3];
    for (int a = 0; a < 3; ++a) pv[a] = R[a * 3] * w[0] + R[a * 3 + 1] * w[1] + R[a * 3 + 2] * w[2];
    const double kx = (vw.mirror ? -vw.k : vw.k) * vw.xs;
    out[0] = vw.ax + kx * pv[0];
    out[1] = vw.ay + vw.k * pv[1];
    out[2] = pv[2];
    return true;
}

}  // namespace models
