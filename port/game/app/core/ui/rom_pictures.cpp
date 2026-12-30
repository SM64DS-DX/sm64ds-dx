// (rom_pictures.h) The port's own screens' lettering and pictures, made from the player's ROM
//
//   the lettering      the game's two fonts, each letter's pixel steps smoothed out
//   characters, items  its 3D models in a pose of the game's own animations
//   courses            the VS course select's pictures, the castle's paintings, the levels' maps
//   panels, bars, pie  drawn here, to the pack's measures (vs_pictures.mm stretches and places them the same)
#include "core/ui/rom_pictures.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace rom_pictures {
namespace {
using models::Picture;
using Bytes = std::vector<uint8_t>;

const std::string kArc0 = "ARCHIVE/arc0.narc:data/", kC2d = "ARCHIVE/c2d.narc:data/2D_cad/EUR/",
                  kCee = "ARCHIVE/cee.narc:data/2D_cad/EUR/ENG/", kEn1 = "ARCHIVE/en1.narc:data/2D_cad/";

// the 2D graphics (tiles and tile maps), unpacked
bool graphics_file(const std::string &path, Bytes &out) {
    if (!models::rom_file(path, out)) return false;
    models::unpack_lz10(out);
    return true;
}
uint16_t u16(const Bytes &b, size_t o) { return o + 1 < b.size() ? (uint16_t)(b[o] | b[o + 1] << 8) : 0; }

// ---- pixels ---------------------------------------------------------------------------------------
struct Rgb { float r, g, b; };
Picture blank(int w, int h) { Picture p; p.w = w; p.h = h; p.rgba.assign((size_t)w * h * 4, 0); return p; }
// colour C over the pixel, as much as `cover` says
void over(Picture &p, int x, int y, Rgb c, float cover) {
    if (x < 0 || y < 0 || x >= p.w || y >= p.h || cover <= 0) return;
    cover = std::min(cover, 1.0f);
    uint8_t *q = &p.rgba[((size_t)y * p.w + x) * 4];
    const float a = q[3] / 255.0f, oa = cover + a * (1 - cover), in[3] = {c.r, c.g, c.b};
    for (int k = 0; k < 3; ++k) q[k] = (uint8_t)std::lround(std::clamp((in[k] * cover + q[k] * a * (1 - cover)) / oa, 0.0f, 255.0f));
    q[3] = (uint8_t)std::lround(oa * 255);
}
void lay(Picture &p, const Picture &top, int x0, int y0) {
    for (int y = 0; y < top.h; ++y)
        for (int x = 0; x < top.w; ++x) {
            const uint8_t *s = &top.rgba[((size_t)y * top.w + x) * 4];
            over(p, x0 + x, y0 + y, Rgb{(float)s[0], (float)s[1], (float)s[2]}, s[3] / 255.0f);
        }
}
// how much of a pixel lies inside an edge `d` pixels away (negative: inside)
float inside(float d) { return std::clamp(0.5f - d, 0.0f, 1.0f); }
// from (x, y) to a box's rounded edge (negative: inside it)
float rounded_box(float x, float y, float x0, float y0, float x1, float y1, float r) {
    const float qx = std::fabs(x - (x0 + x1) / 2) - (x1 - x0) / 2 + r, qy = std::fabs(y - (y0 + y1) / 2) - (y1 - y0) / 2 + r;
    return std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - r;
}
// a small picture enlarged smoothly (Mitchell's cubic: no steps, no ringing)
Picture enlarged(const Picture &s, int w, int h) {
    if (s.empty()) return {};
    auto cubic = [](float t) {
        t = std::fabs(t);
        const float B = 1 / 3.0f, C = 1 / 3.0f;
        if (t < 1) return ((12 - 9 * B - 6 * C) * t * t * t + (-18 + 12 * B + 6 * C) * t * t + (6 - 2 * B)) / 6;
        if (t < 2) return ((-B - 6 * C) * t * t * t + (6 * B + 30 * C) * t * t + (-12 * B - 48 * C) * t + (8 * B + 24 * C)) / 6;
        return 0.0f;
    };
    Picture o = blank(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float sx = (x + 0.5f) * s.w / w - 0.5f, sy = (y + 0.5f) * s.h / h - 0.5f;
            const int ix = (int)std::floor(sx), iy = (int)std::floor(sy);
            float c[4] = {0, 0, 0, 0};
            for (int j = -1; j <= 2; ++j)
                for (int i = -1; i <= 2; ++i) {
                    const uint8_t *q = &s.rgba[((size_t)std::clamp(iy + j, 0, s.h - 1) * s.w + std::clamp(ix + i, 0, s.w - 1)) * 4];
                    const float k = cubic(sx - ix - i) * cubic(sy - iy - j);
                    for (int n = 0; n < 4; ++n) c[n] += k * q[n];
                }
            for (int n = 0; n < 4; ++n) o.rgba[((size_t)y * w + x) * 4 + n] = (uint8_t)std::lround(std::clamp(c[n], 0.0f, 255.0f));
        }
    return o;
}

// ---- the lettering --------------------------------------------------------------------------------
// A shape of whole pixels redrawn `scale` texels a pixel with its steps gone: the diagonals' corners first cut (each
// pixel in four, a corner taking its two neighbours' where they agree: "EPX"), then blurred by half a pixel and cut at
// the half again. The coverage of each texel, 0-1.
std::vector<float> smooth_shape(const std::vector<uint8_t> &m, int w, int h, int scale) {
    auto at = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && m[(size_t)y * w + x]; };
    std::vector<uint8_t> two((size_t)w * h * 4, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const bool c = at(x, y), u = at(x, y - 1), d = at(x, y + 1), l = at(x - 1, y), r = at(x + 1, y);
            uint8_t *o = &two[((size_t)y * 2 * w + x) * 2];
            o[0] = l == u && l != d && u != r ? l : c;
            o[1] = u == r && u != l && r != d ? r : c;
            o[2 * w] = d == l && d != r && l != u ? l : c;
            o[2 * w + 1] = r == d && r != u && d != l ? d : c;
        }
    const int kSub = scale % 2 ? 2 : 1;   // (samples a texel, each way: whole ones to half a pixel)
    const int s = scale * kSub, W = w * s, H = h * s, R = (3 * s) / 2;
    const float sigma = 0.5f * s;
    std::vector<float> k((size_t)R + 1), a((size_t)W * H), b((size_t)W * H);
    float sum = 0;
    for (int i = 0; i <= R; ++i) { k[i] = std::exp(-0.5f * i * i / (sigma * sigma)); sum += i ? 2 * k[i] : k[i]; }
    for (float &v : k) v /= sum;
    auto full = [&](int x, int y) { return x >= 0 && x < W ? (float)two[(size_t)(y * 2 / s) * 2 * w + x * 2 / s] : 0.0f; };
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float v = k[0] * full(x, y);
            for (int i = 1; i <= R; ++i) v += k[i] * (full(x - i, y) + full(x + i, y));
            a[(size_t)y * W + x] = v;
        }
    std::vector<float> out((size_t)w * scale * h * scale, 0);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float v = k[0] * a[(size_t)y * W + x];
            for (int i = 1; i <= R; ++i) {
                if (y >= i) v += k[i] * a[(size_t)(y - i) * W + x];
                if (y + i < H) v += k[i] * a[(size_t)(y + i) * W + x];
            }
            // (the blur's slope at an edge, 1 / (sigma sqrt(2 pi)) a sample, makes the edge one texel wide)
            out[(size_t)(y / kSub) * w * scale + x / kSub] += std::clamp((v - 0.5f) * sigma * 2.507f / kSub + 0.5f, 0.0f, 1.0f) / (kSub * kSub);
        }
    return out;
}
// a sheet's tiles as it stores them (4 bits a pixel, the low half first)
uint8_t tile_pixel4(const Bytes &sheet, int tile, int x, int y) {
    const size_t at = (size_t)tile * 32 + (size_t)y * 4 + x / 2;
    return at < sheet.size() ? (x & 1 ? sheet[at] >> 4 : sheet[at] & 15) : 0;
}
constexpr int kTexels = 4;                             // a DS pixel (the pack's font's)
constexpr uint32_t kAdvance[2] = {0x0208F074, 0x0208F174};   // the fonts' letter widths, a byte a code, in the game's program
constexpr int kButtons = 0xF4;                         // font 0's round button signs, two codes each: A, B, X, Y
constexpr int kShoulders = 0xFC;                       // ... and L, R

struct Cell { std::vector<uint8_t> px; int w = 0, h = 0; };   // (a letter's colour numbers)
Cell cell_of(const Bytes &sheet, int font, int code) {
    Cell c;
    c.w = font ? 16 : 8;
    c.h = 16;
    c.px.resize((size_t)c.w * c.h);
    const int first = font ? (code / 16) * 64 + (code % 16) * 2 : (code / 32) * 64 + code % 32;   // (two rows of 32 tiles hold a row of letters)
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < c.w; ++x) c.px[(size_t)y * c.w + x] = tile_pixel4(sheet, first + (y / 8) * 32 + x / 8, x % 8, y % 8);
    return c;
}
std::vector<uint8_t> at_least(const Cell &c, int v) {
    std::vector<uint8_t> m(c.px.size());
    for (size_t i = 0; i < m.size(); ++i) m[i] = c.px[i] >= v;
    return m;
}
// one letter's texels at (x0, y0) of the atlas
void put_letter(Font &f, const Cell &c, int font, int x0, int y0) {
    const int W = c.w * kTexels, H = c.h * kTexels;
    const std::vector<float> ink = smooth_shape(at_least(c, 1), c.w, c.h, kTexels);
    const std::vector<float> face = font ? smooth_shape(at_least(c, 2), c.w, c.h, kTexels) : std::vector<float>();
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            uint8_t *o = &f.px[((size_t)(y0 + y) * f.w + x0 + x) * 4];
            const size_t i = (size_t)y * W + x;
            if (!font) {   // (one colour)
                o[0] = o[1] = 15;
                o[3] = (uint8_t)std::lround(ink[i] * 255);
                continue;
            }
            // the face's shade there: its pixels' about it, by nearness
            float shade = 0, weight = 0;
            const float px = (x + 0.5f) / kTexels - 0.5f, py = (y + 0.5f) / kTexels - 0.5f;
            for (int j = std::max(0, (int)py - 2); j <= std::min(c.h - 1, (int)py + 3); ++j)
                for (int k = std::max(0, (int)px - 2); k <= std::min(c.w - 1, (int)px + 3); ++k) {
                    const int v = c.px[(size_t)j * c.w + k];
                    if (v < 2) continue;
                    const float g = std::exp(-((k - px) * (k - px) + (j - py) * (j - py)));
                    shade += g * v;
                    weight += g;
                }
            shade = weight > 0 ? std::clamp(shade / weight, 2.0f, 6.0f) : 2;
            if (face[i] >= 1) { o[0] = (uint8_t)shade; o[1] = (uint8_t)std::min(6, (int)shade + 1); o[2] = (uint8_t)((shade - (int)shade) * 255); }
            else { o[0] = 1; o[1] = (uint8_t)std::lround(shade); o[2] = (uint8_t)std::lround(face[i] * 255); }   // (the outline into the face)
            o[3] = (uint8_t)std::lround(std::max(ink[i], face[i]) * 255);
        }
}
// a round button sign (its two cells): a disc with its letter cut out of it
void put_button(Font &f, const Bytes &sheet, int letter, const int x0[2], const int y0[2]) {
    constexpr int kSmall = 3;   // (the letter's texels a pixel: it fits the disc)
    const Cell c = cell_of(sheet, 0, letter);
    const std::vector<float> ink = smooth_shape(at_least(c, 1), c.w, c.h, kSmall);
    int lx0 = 99, lx1 = -1, ly0 = 99, ly1 = -1;
    for (int y = 0; y < c.h; ++y)
        for (int x = 0; x < c.w; ++x)
            if (c.px[(size_t)y * c.w + x]) { lx0 = std::min(lx0, x); lx1 = std::max(lx1, x); ly0 = std::min(ly0, y); ly1 = std::max(ly1, y); }
    const float cx = 32, cy = 30, rx = 24, ry = 27;
    const int ox = (int)std::lround(cx - (lx0 + lx1 + 1) * kSmall / 2.0f), oy = (int)std::lround(cy - (ly0 + ly1 + 1) * kSmall / 2.0f);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            const float dx = (x + 0.5f - cx) / rx, dy = (y + 0.5f - cy) / ry, d = std::sqrt(dx * dx + dy * dy);
            float a = inside((d - 1) * (rx + ry) / 2);
            const int lx = x - ox, ly = y - oy;
            if (lx >= 0 && ly >= 0 && lx < c.w * kSmall && ly < c.h * kSmall) a *= 1 - ink[(size_t)ly * c.w * kSmall + lx];
            uint8_t *o = &f.px[((size_t)(y0[x / 32] + y) * f.w + x0[x / 32] + x % 32) * 4];
            o[0] = o[1] = 15;
            o[3] = (uint8_t)std::lround(a * 255);
        }
}
}  // namespace

bool font(Font &out) {
    out = Font();
    Bytes sheet[2], arm9;
    uint32_t base = 0;
    if (!graphics_file(kC2d + "d_2d_mario_3Dfont_PAL_ncg.bin", sheet[0]) ||
        !graphics_file(kC2d + "d_2d_mario_3Dfont_16_16_PAL_ncg.bin", sheet[1]) || !models::rom_arm9(arm9, base)) return false;
    if (sheet[0].size() < 512 * 32 || sheet[1].size() < 1024 * 32 || base > kAdvance[0] || kAdvance[1] - base + 256 > arm9.size()) return false;
    // the atlas: 32 of font 0's cells a row, then 16 of font 1's (32 x 64 and 64 x 64 texels)
    out.w = 1024;
    out.h = 8 * 64 + 16 * 64;
    out.px.assign((size_t)out.w * out.h * 4, 0);
    for (int font = 0; font < 2; ++font)
        for (int code = 0; code < 256; ++code) {
            const Cell c = cell_of(sheet[font], font, code);
            if (std::none_of(c.px.begin(), c.px.end(), [](uint8_t v) { return v != 0; })) continue;   // (no such letter)
            const int per = font ? 16 : 32, w = c.w * kTexels;
            const Glyph g{font, code, (code % per) * w, (font ? 512 : 0) + code / per * 64, w, 64, arm9[kAdvance[font] - base + code]};
            put_letter(out, c, font, g.x, g.y);
            out.glyph.push_back(g);
        }
    static const int kLetter[4] = {0x0A, 0x0B, 0x21, 0x22};   // A, B, X, Y
    for (int b = 0; b < 4; ++b) {
        const int c = kButtons + 2 * b, x[2] = {(c % 32) * 32, (c + 1) % 32 * 32}, y[2] = {c / 32 * 64, (c + 1) / 32 * 64};
        put_button(out, sheet[0], kLetter[b], x, y);
    }
    // the shoulder buttons' signs lie across two cells too: smoothed as one
    for (int b = 0; b < 2; ++b) {
        const int c0 = kShoulders + 2 * b;
        const Cell half[2] = {cell_of(sheet[0], 0, c0), cell_of(sheet[0], 0, c0 + 1)};
        std::vector<uint8_t> m(16 * 16);
        for (int i = 0; i < 256; ++i) m[i] = half[i % 16 / 8].px[(size_t)(i / 16) * 8 + i % 8] != 0;
        const std::vector<float> ink = smooth_shape(m, 16, 16, kTexels);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x) {
                const int c = c0 + x / 32;
                out.px[((size_t)(c / 32 * 64 + y) * out.w + c % 32 * 32 + x % 32) * 4 + 3] = (uint8_t)std::lround(ink[(size_t)y * 64 + x] * 255);
            }
    }
    return true;
}

namespace {
// ---- characters and items: the models ---------------------------------------------------------------
struct Figure {   // a model posed, a character's head on its body's neck
    models::Model body, head;
    bool ok = false, has_head = false;
};
bool load_model(const std::string &path, models::Model &m) {
    Bytes b;
    return models::rom_file(path, b) && m.load(b);
}
std::unique_ptr<Figure> figure(const std::string &body, const std::string &head, const std::vector<std::string> &anim, double frame) {
    std::unique_ptr<Figure> f(new Figure);
    Bytes b;
    models::Anim a;
    if (!load_model(body, f->body)) return f;
    const bool moving = !anim.empty() && models::rom_file_any(anim, b) && models::load_anim(b, a);
    f->body.pose(moving ? &a : nullptr, frame, {});
    f->ok = true;
    if (head.empty() || !load_model(head, f->head)) return f;
    // Luigi's head as the model has it is stippled, for his see-through self: the solid one
    for (models::Material &m : f->head.mats)
        if (models::Material solid; m.name == "mat_head" && f->head.texture("luigi_head_1", m, solid)) m = solid;
    const int neck = f->body.bone("face_1");
    if (neck < 0) return f;
    f->head.pose(nullptr, 0, {});
    for (models::M4 &w : f->head.world) w = models::m4_mul(w, f->body.world[(size_t)neck]);
    // Yoshi's tongue, out as the model rests: folded into the mouth
    const int root = f->head.bone("tongue1"), tip = f->head.bone("tongue_tip");
    for (const int t : {root, tip}) {
        if (t < 0 || root < 0) continue;
        models::M4 at = f->head.world[(size_t)root];
        for (int i = 0; i < 12; ++i) if (i % 4 != 3) at[(size_t)i] *= 0.001;
        f->head.world[(size_t)t] = at;
    }
    f->has_head = true;
    return f;
}
const char *const kWho[4] = {"mario", "luigi", "wario", "yoshi"};
std::unique_ptr<Figure> character(int who) {
    static const char *const kStand[4] = {"wait", "L_wait", "W_wait", "Y_wait"};
    const std::string n = kWho[who], anim = std::string("data/player/") + kStand[who] + ".bca";
    return figure(kArc0 + "player/" + n + "_model.bmd", kArc0 + "player/" + n + (who == 3 ? "_head.bmd" : "_head_cap.bmd"),
                  {"ARCHIVE/arc0.narc:" + anim, anim}, 0);
}
Picture head_picture(int who, int height, int border) {
    const std::unique_ptr<Figure> f = character(who);
    return f->has_head ? models::picture({&f->head}, who == 3 ? -52 : -24, 4, 0, height, border) : Picture();
}
// a picture's shape alone, in black, the model's corners rounded off: its opacity averaged over `soft` pixels about
// each (twice), cut at the half
Picture silhouette(const Picture &src, int soft) {
    Picture p = blank(src.w + 2 * soft, src.h + 2 * soft);
    lay(p, src, soft, soft);
    std::vector<float> a((size_t)p.w * p.h), b(a.size());
    for (size_t i = 0; i < a.size(); ++i) a[i] = p.rgba[i * 4 + 3] / 255.0f;
    auto average = [&](size_t step, int along, int across, int next) {   // (a running sum down each line)
        for (int l = 0; l < across; ++l) {
            float sum = 0;
            auto at = [&](int i) { return i < 0 || i >= along ? 0.0f : a[(size_t)l * next + (size_t)i * step]; };
            for (int i = -soft; i < along; ++i) {
                sum += at(i + soft) - at(i - soft - 1);
                if (i >= 0) b[(size_t)l * next + (size_t)i * step] = sum / (2 * soft + 1);
            }
        }
        a.swap(b);
    };
    for (int k = 0; k < 2; ++k) { average(1, p.w, p.h, p.w); average(p.w, p.h, p.w, 1); }
    for (size_t i = 0; i < a.size(); ++i) {
        p.rgba[i * 4] = p.rgba[i * 4 + 1] = p.rgba[i * 4 + 2] = 0;
        p.rgba[i * 4 + 3] = (uint8_t)std::lround(std::clamp((a[i] - 0.5f) * soft * 1.6f + 0.5f, 0.0f, 1.0f) * 255);
    }
    return p;
}
Picture body_picture(int who) {   // (a silhouette, side on, facing left)
    const std::unique_ptr<Figure> f = character(who);
    if (!f->has_head) return {};
    return silhouette(models::picture({&f->body, &f->head}, -72, 4, 0, 320, 0), 3);
}
// the Yoshi of the player count's cards: his silhouette, or that grown by the ring that parts one from the next
Picture yoshi_mask(bool ring) {
    const Picture yoshi = body_picture(3);
    if (yoshi.empty()) return {};
    Picture p = blank(yoshi.w + 22, yoshi.h + 22);
    lay(p, yoshi, 11, 11);
    std::vector<uint8_t> a((size_t)p.w * p.h);
    for (size_t i = 0; i < a.size(); ++i) a[i] = p.rgba[i * 4 + 3];
    if (ring) a = models::grown(a, p.w, p.h, 7.5f);
    for (size_t i = 0; i < a.size(); ++i) {
        p.rgba[i * 4] = p.rgba[i * 4 + 1] = p.rgba[i * 4 + 2] = ring ? 255 : 0;
        p.rgba[i * 4 + 3] = a[i];
    }
    return p;
}
Picture bobomb(int height, int border) {
    const std::unique_ptr<Figure> f = figure("data/enemy/bombhei/bombhei.bmd", "", {"data/enemy/bombhei/bombhei_walk.bca"}, 5);
    return f->ok ? models::picture({&f->body}, 58, 10, 0, height, border) : Picture();
}
Picture bullet_bill(int height, int border) {
    models::Model body, face;
    if (!load_model("data/enemy/killer/killer_body.bmd", body) || !load_model("data/enemy/killer/killer_face.bmd", face)) return {};
    body.pose(nullptr, 0, {});
    face.pose(nullptr, 0, {});
    return models::picture({&body, &face}, 72, 6, 0, height, border);
}
// a shell; blue: the green one's green turned blue (the game has none)
Picture shell(const std::string &colour, int height, int border) {
    models::Model m;
    if (!load_model("data/enemy/nokonoko/shell_" + std::string(colour == "red" ? "red" : "green") + ".bmd", m)) return {};
    if (colour == "blue")
        for (models::Material &t : m.mats)
            for (size_t i = 0; i + 3 < t.rgba.size(); i += 4) {
                uint8_t *q = &t.rgba[i];
                if (q[1] > q[0] + 16 && q[1] > q[2] + 16) { const uint8_t g = q[1]; q[1] = (uint8_t)(q[0] + (g - q[0]) * 2 / 5); q[2] = g; }
            }
    m.pose(nullptr, 0, {});
    return models::picture({&m}, -28, 14, 0, height, border);
}
Picture star(double yaw, int height) {
    models::Model m;
    if (!load_model(kArc0 + "normal_obj/star/obj_star.bmd", m)) return {};
    m.pose(nullptr, 0, {});
    return models::picture({&m}, yaw, 4, 0, height, 0);
}

// ---- panels, bars, the pie: drawn --------------------------------------------------------------------
struct Band { float in; Rgb c; };   // from this far inside the edge on
Picture panel(int w, int h) {   // the lobby's gold-framed panel: 60 pixels of frame, a thicker black foot
    static const Band kBands[] = {{0, {0, 0, 0}}, {9, {232, 199, 108}}, {15.5f, {189, 156, 74}}, {24, {107, 82, 33}}, {32, {0, 0, 0}}, {40, {140, 132, 82}}};
    Picture p = blank(w, h);
    const float foot = 8;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float X = x + 0.5f, Y = y + 0.5f;
            over(p, x, y, kBands[0].c, inside(rounded_box(X, Y, 0, 0, (float)w, (float)h, 26)));
            for (size_t i = 1; i < sizeof kBands / sizeof kBands[0]; ++i) {
                const float b = kBands[i].in;
                over(p, x, y, kBands[i].c, inside(rounded_box(X, Y, b, b, w - b, h - foot - b, std::max(8.0f, 26 - b * 0.4f))));
            }
            // the face, in the frame's shade along the top and the left
            over(p, x, y, Rgb{181, 173, 115}, inside(rounded_box(X, Y, 48, 48, w - 40.0f, h - foot - 40, 8)));
            over(p, x, y, Rgb{214, 206, 156}, inside(rounded_box(X, Y, 59, 59, w - 40.0f, h - foot - 40, 8)));
        }
    return p;
}
Picture bar() {   // the lobby's orange bar: a dark lip along its foot, clear below it
    const int w = 1928, h = 296;
    const float foot = 273;
    Picture p = blank(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float X = x + 0.5f, Y = y + 0.5f;
            over(p, x, y, Rgb{0, 0, 0}, inside(rounded_box(X, Y, 0, 0, (float)w, foot, 26)));
            over(p, x, y, Rgb{165, 82, 0}, inside(rounded_box(X, Y, 8, 8, w - 8.0f, 257, 18)));
            over(p, x, y, Rgb{199, 112, 0}, inside(rounded_box(X, Y, 8, 8, w - 8.0f, 231, 18)));
            over(p, x, y, Rgb{222, 132, 0}, inside(rounded_box(X, Y, 8, 8, w - 8.0f, 223, 18)));
            const float line = std::fabs(rounded_box(X, Y, 28, 28, w - 28.0f, 203, 12));   // (a light line round the face)
            over(p, x, y, Rgb{231, 160, 50}, std::clamp(1.4f - line / 9, 0.0f, 1.0f) * inside(rounded_box(X, Y, 8, 8, w - 8.0f, 223, 18)));
        }
    return p;
}
Picture pie(int power) {   // the power meter: eight slices, `power` of them lit clockwise from the top, in the meter's colours
    static const Rgb kLit[4] = {{255, 41, 41}, {250, 246, 10}, {10, 246, 10}, {10, 111, 249}};
    const Rgb c = kLit[std::clamp((power - 1) / 2, 0, 3)];
    const int w = 168, h = 152;
    const float cx = w / 2.0f, cy = h / 2.0f, rx = 84, ry = 76, rim = 5;
    Picture p = blank(w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float dx = (x + 0.5f - cx) / rx, dy = (y + 0.5f - cy) / ry, d = std::sqrt(dx * dx + dy * dy), R = (rx + ry) / 2;
            over(p, x, y, Rgb{14, 16, 26}, inside((d - 1) * R));
            float turn = std::atan2(dx, -dy) / (2 * 3.14159265f);   // (0 the top, clockwise)
            if (turn < 0) turn += 1;
            const int slice = std::min(7, (int)(turn * 8));
            const float along = turn * 8 - slice, edge = std::min(along, 1 - along) / 8 * 2 * 3.14159265f;   // (radians from the nearer spoke)
            const float spoke = edge < 1.5f ? d * R * std::sin(edge) : 99.0f;
            const float in = std::min(inside((d - 1) * R + rim), inside(2.6f - spoke));
            const bool lit = slice < power;
            // round, as a button: darker toward the lower right's edge, a shine at the upper left
            const float shade = lit ? 1 - 0.34f * std::clamp((d - 0.62f) / 0.38f, 0.0f, 1.0f) * std::clamp(0.5f + 0.5f * (dx + dy), 0.0f, 1.0f) : 0.12f;
            const float sx = (dx + 0.45f) * 0.7071f - (dy + 0.45f) * 0.7071f, sy = (dx + 0.45f) * 0.7071f + (dy + 0.45f) * 0.7071f;
            const float shine = 0.6f * std::exp(-(sx * sx / 0.055f + sy * sy / 0.012f)) * (lit ? 1.0f : 0.55f);
            const float light = lit ? 255.0f : 150.0f;
            auto mix = [&](float v) { v *= shade; return v + (std::max(light * (lit ? 1.0f : 0.4f), v) - v) * shine; };
            over(p, x, y, Rgb{mix(c.r), mix(c.g), mix(c.b)}, in);
        }
    return p;
}
// a mode's card: things standing on the panel, each over a soft shadow (at x, their feet at y, in the card's 640)
struct Stood { Picture p; int x, y; };
Picture card(const std::vector<Stood> &things) {
    const int n = 640;
    Picture p = panel(n, n);
    for (const Stood &t : things)
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const float dx = (x - t.x) / (t.p.w * 0.46f), dy = (y - t.y) / (t.p.w * 0.09f);
                over(p, x, y, Rgb{120, 100, 60}, 0.5f * std::exp(-2 * (dx * dx + dy * dy)));
            }
    for (const Stood &t : things) lay(p, t.p, t.x - t.p.w / 2, t.y - t.p.h);
    return p;
}

// ---- the courses ------------------------------------------------------------------------------------
Rgb colour(const Bytes &pal, int i) {
    const uint16_t v = u16(pal, (size_t)i * 2);
    return Rgb{(v & 31) * 255 / 31.0f, (v >> 5 & 31) * 255 / 31.0f, (v >> 10 & 31) * 255 / 31.0f};
}
constexpr int kCourseSize = 512;
// the VS course select's own pictures, on its sheet (32 tiles across): the castle and the slide whole, inside their
// frames; the isles' and the fort's in two halves
Picture select_picture(int course) {
    struct Piece { int x, y, h; };
    static const struct { int palette; Piece piece[2]; int n; } kAt[4] = {
        {2, {{9, 25, 46}}, 1}, {3, {{1, 81, 23}, {49, 81, 23}}, 2}, {4, {{137, 25, 46}}, 1}, {5, {{209, 81, 23}, {161, 81, 23}}, 2}};
    Bytes sheet, pal;
    if (!graphics_file(kCee + "d_2d_battle_btm_course_player_select_EU_ncg.bin", sheet) ||
        !models::rom_file(kEn1 + "d_2d_battle_btm_course_player_select_ncl.bin", pal)) return {};
    Picture p = blank(46, 46);
    int row = 0;
    for (int k = 0; k < kAt[course].n; ++k) {
        const Piece &q = kAt[course].piece[k];
        for (int y = 0; y < q.h; ++y, ++row)
            for (int x = 0; x < 46; ++x) {
                const int sx = q.x + x, sy = q.y + y;
                over(p, x, row, colour(pal, kAt[course].palette * 16 + tile_pixel4(sheet, sy / 8 * 32 + sx / 8, sx % 8, sy % 8)), 1);
            }
    }
    return enlarged(p, kCourseSize, kCourseSize);
}
Picture painting(const std::string &name) {   // a painting of the castle's: its model's one picture
    models::Model m;
    if (!load_model("data/picture/" + name + ".bmd", m) || m.mats.empty() || m.mats[0].rgba.empty()) return {};
    Picture p;
    p.w = m.mats[0].w;
    p.h = m.mats[0].h;
    p.rgba = m.mats[0].rgba;
    return enlarged(p, kCourseSize, kCourseSize);
}
Picture level_map(const std::string &stage) {   // a level's map, as the touch screen shows it (16 x 16 tiles, 256 colours)
    Bytes sheet, pal, map;
    const std::string at = "data/stage/" + stage + "/" + stage;
    if (!graphics_file(at + "_icg.bin", sheet) || !models::rom_file(at + "_icl.bin", pal) || !graphics_file(at + "_00_isc.bin", map)) return {};
    Picture p = blank(128, 128);
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 128; ++x) {
            const uint16_t e = u16(map, (size_t)(y / 8 * 16 + x / 8) * 2);
            const int tx = e & 0x400 ? 7 - x % 8 : x % 8, ty = e & 0x800 ? 7 - y % 8 : y % 8;
            const size_t o = (size_t)(e & 1023) * 64 + (size_t)ty * 8 + tx;
            over(p, x, y, colour(pal, o < sheet.size() ? sheet[o] : 0), 1);
        }
    return enlarged(p, kCourseSize, kCourseSize);
}
Picture course(int k) {   // (vs_board.cpp's kCourse)
    switch (k) {
    case 0: case 1: case 2: case 3: return select_picture(k);
    case 4: return painting("for_bh");          // Bob-omb Battlefield
    case 5: return level_map("main_garden");    // the castle courtyard
    case 6: return painting("for_bk");          // Whomp's Fortress
    case 7: return level_map("koopa1_boss");    // Bowser's arena
    case 8: return level_map("cave");           // Hazy Maze Cave
    default: return {};
    }
}
}  // namespace

models::Picture picture(const std::string &name) {
    constexpr int kIcon = 220, kIconEdge = 14;   // (the pack's: an outline about 5% of the height)
    auto ends = [&](const char *head) { const size_t n = std::strlen(head); return name.compare(0, n, head) == 0 ? name.c_str() + n : nullptr; };
    auto who = [](const char *s) { for (int k = 0; k < 4; ++k) if (!std::strcmp(s, kWho[k])) return k; return -1; };
    if (const char *s = ends("head_")) return who(s) < 0 ? Picture() : head_picture(who(s), 192, 10);
    if (const char *s = ends("body_")) return who(s) < 0 ? Picture() : body_picture(who(s));
    if (const char *s = ends("pie_")) return pie(std::clamp(std::atoi(s), 0, 8));
    if (const char *s = ends("course_")) return course(std::atoi(s));
    if (const char *s = ends("icon_shell_")) return shell(s, kIcon, kIconEdge);
    if (name == "icon_bobomb") return bobomb(kIcon, kIconEdge);
    if (name == "icon_bill") return bullet_bill(kIcon, kIconEdge);
    if (name == "frame_box") return panel(896, 768);
    if (name == "bar") return bar();
    if (name == "yoshi_sil") return yoshi_mask(false);
    if (name == "yoshi_ring") return yoshi_mask(true);
    if (name == "mode_star_search") return card({{star(18, 170), 165, 425}, {star(-18, 170), 475, 425}, {star(0, 270), 320, 400}});
    if (name == "mode_battle") return card({{bobomb(250, 0), 315, 355}, {shell("red", 150, 0), 480, 420}, {shell("green", 190, 0), 175, 490}});
    return {};
}

bool picture_premultiplied(const std::string &name, std::vector<uint32_t> &px, uint32_t &w, uint32_t &h) {
    const models::Picture p = picture(name);
    if (p.empty()) return false;
    w = (uint32_t)p.w;
    h = (uint32_t)p.h;
    px.resize((size_t)w * h);
    for (size_t i = 0; i < px.size(); ++i) {
        const uint8_t *q = &p.rgba[i * 4];
        const uint32_t a = q[3];
        auto times = [&](uint32_t v) { return (v * a + 127) / 255; };
        px[i] = a << 24 | times(q[0]) << 16 | times(q[1]) << 8 | times(q[2]);
    }
    return true;
}
}  // namespace rom_pictures
