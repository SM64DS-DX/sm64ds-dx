// The VS choice board (vs_pictures.h): "Select Number of Players", built from the game's own pictures --
// the VS lobby's parchment, its gold-framed panel (the cards) and its orange bar (the LAN buttons), the
// YOU ARE screen's Yoshi as silhouettes (one Yoshi a player: in VS everyone starts as one), the game's
// own fonts and its button glyphs. They are the texture pack's (textures/vs_board, ui_font_4x), or without it made
// from the player's own ROM (core/ui/rom_pictures.h: Nintendo's art stays out of the app), drawn here with CoreGraphics
// into a texture the renderer lays over the window. With neither, a plain board of the same choices.
//
//   Practice  Two  Three  Four   (2-4: that many controllers connected; short of them, greyed)
// LAN: host LAN: join (hidden for now -- LAN waits for the new flow and a
//                                mobile port; SM64DS_VS_LAN=1 shows them)
// then, for two to four: "Choose Your Yoshi" -- every controller picks its colour at once
#import <AppKit/AppKit.h>
#import <Metal/Metal.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <array>
#include <map>
#include <string>
#include <vector>

#include "core/pack/addons.h"
#include "core/ui/i18n.h"
#include "core/ui/rom_pictures.h"
#include "renderer/metal/vs_pictures.h"

// (the boards' state and choices: core/ui/vs_board.cpp -- drawn here from it)
using namespace vs_board;

namespace {
id<MTLTexture> g_tex;
constexpr int kN = (int)VsChoice::Count;


// ---- the game's pictures (the pack's, or the ROM's) -----------------------------------------------------------
struct Img { CGImageRef im = nullptr; int w = 0, h = 0; };
struct Glyph { int x, y, w, h, advance; };
struct Art {
    bool tried = false, ok = false;
    Img frame, bar, sil, ring, head[4], body[4], mode[2];   // mode: the mode page's cards (the pictures: Star Search, Battle) // head: the characters' portrait heads (the lives icons' art); body: their side-on silhouettes (rendered from the game), Mario .. Yoshi
    std::vector<uint8_t> font;        // the font atlas's texels (RGBA: index A, index B, t, alpha)
    int fw = 0, fh = 0;
    std::map<int, Glyph> glyph;       // font << 8 | code
} g_art;

Img load_png(const std::string &path) {
    Img r;
    NSImage *ns = [[NSImage alloc] initWithContentsOfFile:@(path.c_str())];
    if (!ns) return r;
    NSRect rect = NSMakeRect(0, 0, ns.size.width, ns.size.height);
    CGImageRef im = [ns CGImageForProposedRect:&rect context:nil hints:nil];
    if (!im) return r;
    r.im = CGImageRetain(im);
    r.w = (int)CGImageGetWidth(im);
    r.h = (int)CGImageGetHeight(im);
    return r;
}
// the board's picture NAME: the pack's (vs_board/NAME.png), else made from the ROM
Img board_picture(const std::string &name) {
    const char *e = std::getenv("SM64DS_VS_BOARD");   // (tests: another folder of the board's pictures)
    if (const Img im = load_png((e ? std::string(e) : addon_textures_dir() + "/vs_board") + "/" + name + ".png"); im.im) return im;
    Img r;
    const models::Picture p = rom_pictures::picture(name);
    if (p.empty()) return r;
    NSData *d = [NSData dataWithBytes:p.rgba.data() length:p.rgba.size()];
    CGDataProviderRef dp = CGDataProviderCreateWithCFData((__bridge CFDataRef)d);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    r.im = CGImageCreate((size_t)p.w, (size_t)p.h, 8, 32, (size_t)p.w * 4, cs, (CGBitmapInfo)kCGImageAlphaLast, dp, nullptr, true, kCGRenderingIntentDefault);
    CGColorSpaceRelease(cs);
    CGDataProviderRelease(dp);
    r.w = p.w;
    r.h = p.h;
    return r;
}
void load_art() {
    if (g_art.tried) return;
    g_art.tried = true;
    g_art.frame = board_picture("frame_box");
    g_art.bar = board_picture("bar");
    g_art.sil = board_picture("yoshi_sil");
    g_art.ring = board_picture("yoshi_ring");
    g_art.mode[0] = board_picture("mode_star_search");
    g_art.mode[1] = board_picture("mode_battle");
    static const char *kHead[4] = {"mario", "luigi", "wario", "yoshi"};
    for (int k = 0; k < 4; ++k) g_art.body[k] = board_picture(std::string("body_") + kHead[k]);
    for (int k = 0; k < 4; ++k) {   // (each cut to its drawn part: the art's empty margins differ, and the cards size them alike)
        Img im = board_picture(std::string("head_") + kHead[k]);
        if (!im.im) continue;
        std::vector<uint8_t> a((size_t)im.w * im.h * 4, 0);
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGContextRef bc = CGBitmapContextCreate(a.data(), im.w, im.h, 8, im.w * 4, cs, kCGImageAlphaPremultipliedLast);
        CGColorSpaceRelease(cs);
        CGContextDrawImage(bc, CGRectMake(0, 0, im.w, im.h), im.im);
        CGContextRelease(bc);
        int x0 = im.w, y0 = im.h, x1 = -1, y1 = -1;
        for (int y = 0; y < im.h; ++y)
            for (int x = 0; x < im.w; ++x)
                if (a[((size_t)y * im.w + x) * 4 + 3] > 16) { x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); }
        if (x1 < x0) { g_art.head[k] = im; continue; }
        CGImageRef cut = CGImageCreateWithImageInRect(im.im, CGRectMake(x0, y0, x1 - x0 + 1, y1 - y0 + 1));
        g_art.head[k].im = cut;
        g_art.head[k].w = x1 - x0 + 1;
        g_art.head[k].h = y1 - y0 + 1;
    }
    // the font: its atlas's texels as they are (no colour management), and each glyph's place
    const std::string fdir = addon_textures_dir() + "/ui_font_4x";
    Img atlas = load_png(fdir + "/glyphs_00.png");
    NSData *jd = [NSData dataWithContentsOfFile:@((fdir + "/index.json").c_str())];
    NSDictionary *j = jd ? [NSJSONSerialization JSONObjectWithData:jd options:0 error:nil] : nil;
    if (atlas.im && j) {
        // the texels as stored: palette indices and a mix in the colour channels, straight alpha -- read raw
        // (drawn through a colour space they would be converted)
        NSBitmapImageRep *rep = [NSBitmapImageRep imageRepWithData:[NSData dataWithContentsOfFile:@((fdir + "/glyphs_00.png").c_str())]];
        g_art.fw = (int)rep.pixelsWide;
        g_art.fh = (int)rep.pixelsHigh;
        g_art.font.assign((size_t)g_art.fw * g_art.fh * 4, 0);
        const int spp = (int)rep.samplesPerPixel;
        const bool alpha_first = rep.bitmapFormat & NSBitmapFormatAlphaFirst;
        const uint8_t *src = rep.bitmapData;
        for (int y = 0; src && spp >= 4 && rep.bitsPerSample == 8 && y < g_art.fh; ++y)
            for (int x = 0; x < g_art.fw; ++x) {
                const uint8_t *q = src + (size_t)y * rep.bytesPerRow + (size_t)x * spp;
                uint8_t *o = &g_art.font[((size_t)y * g_art.fw + x) * 4];
                if (alpha_first) { o[0] = q[1]; o[1] = q[2]; o[2] = q[3]; o[3] = q[0]; }
                else { o[0] = q[0]; o[1] = q[1]; o[2] = q[2]; o[3] = q[3]; }
            }
        NSDictionary *gl = j[@"glyphs"];
        for (NSString *k in gl) {
            NSDictionary *g = gl[k];
            const int font = [g[@"font"] intValue], code = [g[@"code"] intValue];
            g_art.glyph[font << 8 | code] = Glyph{[g[@"x"] intValue], [g[@"y"] intValue], [g[@"w"] intValue], [g[@"h"] intValue],
                                                  [g[@"advance"] intValue]};
        }
        CGImageRelease(atlas.im);
    }
    if (rom_pictures::Font f; g_art.glyph.empty() && rom_pictures::font(f)) {   // (no pack: the game's own letters)
        g_art.fw = f.w;
        g_art.fh = f.h;
        g_art.font = std::move(f.px);
        for (const rom_pictures::Glyph &g : f.glyph) g_art.glyph[g.font << 8 | g.code] = Glyph{g.x, g.y, g.w, g.h, g.advance};
    }
    g_art.ok = g_art.frame.im && g_art.bar.im && g_art.sil.im && !g_art.glyph.empty();
}

// Text in the game's font: font 1 (16x16) outlined -- index 1 the outline, 2..6 the face, darker down
// it; font 0 (8x16) plain (index 15). Glyph texels mix two palette entries (index A, index B, t).
// codes < 0 in `codes` are spaces; >= 0x100 a raw code (the button glyphs). Returns the width drawn.
struct Ink { float r, g, b; };
float text_codes(CGContextRef c, const std::vector<int> &codes, int font, float x, float y_top, float px, Ink face_hi, Ink face_lo,
                 Ink edge, bool measure = false) {
    const float s = px / 64.0f;   // hi-res cell 64 tall (16 native x 4)
    Ink pal[16];
    for (int i = 0; i < 16; ++i) pal[i] = face_hi;
    pal[1] = edge;
    for (int i = 2; i <= 6; ++i) {
        const float t = (i - 2) / 4.0f;
        pal[i] = {face_hi.r + (face_lo.r - face_hi.r) * t, face_hi.g + (face_lo.g - face_hi.g) * t, face_hi.b + (face_lo.b - face_hi.b) * t};
    }
    pal[15] = face_hi;
    float pen = x;
    for (int code : codes) {
        auto it = g_art.glyph.find(font << 8 | (code < 0 ? 0 : code & 0xFF));
        if (code < 0 || it == g_art.glyph.end()) { pen += (font ? 6 : 4) * 4 * s; continue; }
        const Glyph &g = it->second;
        if (!measure) {
            std::vector<uint8_t> px((size_t)g.w * g.h * 4, 0);
            for (int yy = 0; yy < g.h; ++yy)
                for (int xx = 0; xx < g.w; ++xx) {
                    const uint8_t *t = &g_art.font[((size_t)(g.y + yy) * g_art.fw + (g.x + xx)) * 4];
                    const float a = t[3] / 255.0f;
                    if (a <= 0) continue;
                    const int ia = std::min<int>(15, t[0]), ib = std::min<int>(15, t[1]);
                    const float f = t[2] / 255.0f;
                    const Ink &A = pal[ia], &B = pal[ib];
                    uint8_t *o = &px[((size_t)yy * g.w + xx) * 4];
                    o[0] = (uint8_t)std::lround((A.r + (B.r - A.r) * f) * 255 * a);
                    o[1] = (uint8_t)std::lround((A.g + (B.g - A.g) * f) * 255 * a);
                    o[2] = (uint8_t)std::lround((A.b + (B.b - A.b) * f) * 255 * a);
                    o[3] = t[3];
                }
            CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
            CGContextRef gc = CGBitmapContextCreate(px.data(), g.w, g.h, 8, g.w * 4, cs, kCGImageAlphaPremultipliedLast);
            CGImageRef im = CGBitmapContextCreateImage(gc);
            CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
            CGContextDrawImage(c, CGRectMake(pen, kH - y_top - g.h * s, g.w * s, g.h * s), im);
            CGImageRelease(im);
            CGContextRelease(gc);
            CGColorSpaceRelease(cs);
        }
        pen += g.advance * 4 * s;
    }
    return pen - x;
}
float text(CGContextRef c, const char *s, int font, float cx, float y_top, float px, Ink hi, Ink lo, Ink edge) {
    const std::vector<int> v = codes_of(s);
    const float w = text_codes(c, v, font, 0, 0, px, hi, lo, edge, true);
    text_codes(c, v, font, cx - w / 2, y_top, px, hi, lo, edge);
    return w;
}

// The hints' buttons: the connected controller's own (match the connected controller's buttons) --
// which physical button confirms and which goes back, as the controller names them (its SF Symbol: "a.circle",
// "circle.circle", "xmark.circle", ...), drawn in the game's style: its own circled letter glyphs (A B X Y), and for
// the PlayStation shapes the same solid disc with the shape cut out. No controller (the keyboard): the DS's A and B.
// a key cap: a rounded outline round the key's name in the game's plain font (arrows: arrowheads inside)
float key_cap(CGContextRef c, const char *label, int arrows, float x, float y_top, float px, Ink ink, bool measure) {
    const float lw = label ? text_codes(c, codes_of(label), 0, 0, 0, px * 0.72f, ink, ink, ink, true) : 0;
    const float aw = arrows ? px * 1.05f : 0, pad = px * 0.22f, w = std::max(px * 0.9f, lw + aw + 2 * pad);
    if (measure || !c) return w;
    const float top = y_top + px * 0.06f, h = px * 0.86f;
    CGContextSetRGBStrokeColor(c, ink.r, ink.g, ink.b, 1);
    CGContextSetLineWidth(c, std::max(2.0f, px * 0.06f));
    CGPathRef r = CGPathCreateWithRoundedRect(CGRectMake(x + 1, kH - top - h, w - 2, h), px * 0.16f, px * 0.16f, nullptr);
    CGContextAddPath(c, r); CGContextStrokePath(c); CGPathRelease(r);
    if (label) text_codes(c, codes_of(label), 0, x + (w - lw) / 2, top + (h - px * 0.72f) / 2, px * 0.72f, ink, ink, ink);
    if (arrows) {   // 2 left / right, 3 up / down: two arrowheads (CoreGraphics y up)
        const float cx = x + w / 2, cy = kH - (top + h / 2), a = px * 0.2f, g = px * 0.06f;
        CGContextSetRGBFillColor(c, ink.r, ink.g, ink.b, 1);
        for (int sgn : {-1, 1}) {
            if (arrows == 2) {
                const float tip = cx + sgn * (g + 2 * a);
                CGContextMoveToPoint(c, tip, cy); CGContextAddLineToPoint(c, tip - sgn * 1.6f * a, cy + a); CGContextAddLineToPoint(c, tip - sgn * 1.6f * a, cy - a);
            } else {
                const float tip = cy + sgn * (g + 2 * a);
                CGContextMoveToPoint(c, cx, tip); CGContextAddLineToPoint(c, cx + a, tip - sgn * 1.6f * a); CGContextAddLineToPoint(c, cx - a, tip - sgn * 1.6f * a);
            }
            CGContextClosePath(c); CGContextFillPath(c);
        }
    }
    return w;
}
// (which: 0 confirm, 1 back, 2 left / right, 3 up / down; 10-13 the DS's A, B, X, Y; 20 R, 21 Start, 22 the stick, 25 L and R)
float button_glyph(CGContextRef c, int which, float x, float y_top, float px, Ink ink, bool measure = false) {
    if (which == 25) {   // L and R (the pages): two caps
        const float a = key_cap(c, "L", 0, x, y_top, px, ink, measure);
        return a + px * 0.18f + key_cap(c, "R", 0, x + a + px * 0.18f, y_top, px, ink, measure);
    }
    if (which >= 20) return key_cap(c, which == 20 ? "R" : which == 21 ? "Start" : "Stick", 0, x, y_top, px, ink, measure);
    if (which >= 10 && g_keyboard_hints) { static const char *k[4] = {"A", "B", "X", "Y"}; return key_cap(c, k[which - 10], 0, x, y_top, px, ink, measure); }
    if (g_keyboard_hints && which == 4) which = 3;   // (the arrows' cap)
    if (g_keyboard_hints)   // the keys: Return (A, and Start), Z (B), the arrows
        return which == 0 ? key_cap(c, "Return", 0, x, y_top, px, ink, measure) : which == 1 ? key_cap(c, "Z", 0, x, y_top, px, ink, measure)
                                                                                : key_cap(c, nullptr, which, x, y_top, px, ink, measure);
    if (which == 4) {   // the D-pad every way (picking things in a minigame): four arrowheads round a point
        const float w = px * 1.25f;
        if (measure || !c) return w;
        const float cx = x + w / 2, cy = kH - (y_top + px * 0.47f), r0 = px * 0.13f, r1 = px * 0.47f, hw = px * 0.19f;   // (CoreGraphics y up)
        CGContextSetRGBFillColor(c, ink.r, ink.g, ink.b, 1);
        for (int k = 0; k < 4; ++k) {
            const float dx = k == 0 ? 1.0f : k == 1 ? -1.0f : 0.0f, dy = k == 2 ? 1.0f : k == 3 ? -1.0f : 0.0f;
            CGContextMoveToPoint(c, cx + dx * r1, cy + dy * r1);
            CGContextAddLineToPoint(c, cx + dx * r0 - dy * hw, cy + dy * r0 + dx * hw);
            CGContextAddLineToPoint(c, cx + dx * r0 + dy * hw, cy + dy * r0 - dx * hw);
            CGContextClosePath(c); CGContextFillPath(c);
        }
        return w;
    }
    if (which == 2 || which == 3) {   // left / right, up / down (the D-pad or the stick): two arrowheads, in the hints' ink
        const float w = px * 1.25f;
        if (measure || !c) return w;
        const float h = px * 0.62f, cy = kH - (y_top + px * 0.47f), aw = px * 0.5f, cx = x + w / 2;   // (CoreGraphics y up)
        CGContextSetRGBFillColor(c, ink.r, ink.g, ink.b, 1);
        if (which == 2) {
            CGContextMoveToPoint(c, x, cy); CGContextAddLineToPoint(c, x + aw, cy + h / 2); CGContextAddLineToPoint(c, x + aw, cy - h / 2);
            CGContextClosePath(c); CGContextFillPath(c);
            CGContextMoveToPoint(c, x + w, cy); CGContextAddLineToPoint(c, x + w - aw, cy + h / 2); CGContextAddLineToPoint(c, x + w - aw, cy - h / 2);
        } else {
            const float hh = px * 0.42f, half = px * 0.36f;
            CGContextMoveToPoint(c, cx, cy + half + hh * 0.1f); CGContextAddLineToPoint(c, cx - hh * 0.7f, cy + 0.1f * hh); CGContextAddLineToPoint(c, cx + hh * 0.7f, cy + 0.1f * hh);
            CGContextClosePath(c); CGContextFillPath(c);
            CGContextMoveToPoint(c, cx, cy - half - hh * 0.1f); CGContextAddLineToPoint(c, cx - hh * 0.7f, cy - 0.1f * hh); CGContextAddLineToPoint(c, cx + hh * 0.7f, cy - 0.1f * hh);
        }
        CGContextClosePath(c); CGContextFillPath(c);
        return w;
    }
    const std::string &n = which >= 10 ? g_btn_ds[which - 10] : g_btn[which];
    auto letter = [&](int lo) { std::vector<int> v = {lo | 0x100, (lo + 1) | 0x100}; return text_codes(c, v, 0, x, y_top, px, ink, ink, ink, measure); };
    if (n.rfind("a.", 0) == 0) return letter(0xF4);
    if (n.rfind("b.", 0) == 0) return letter(0xF6);
    if (n.rfind("x.", 0) == 0) return letter(0xF8);
    if (n.rfind("y.", 0) == 0) return letter(0xFA);
    const bool shape = n.rfind("circle.", 0) == 0 || n.rfind("xmark.", 0) == 0 || n.rfind("square.", 0) == 0 || n.rfind("triangle.", 0) == 0;
    if (!shape) return letter(which >= 10 ? 0xF4 + 2 * (which - 10) : which == 0 ? 0xF4 : 0xF6);   // (the DS's own)
    const float w = px, h = px;   // (the glyph pair's cell: 64 x 64 at px 64)
    if (measure || !c) return w;
    // the disc as the font's (48 x 56 of the 64 cell, centred on 32, 30), the shape knocked out of it, drawn apart
    // and laid on (a hole straight in the board would clear what lies under it too)
    const int S = 128;
    std::vector<uint32_t> buf((size_t)S * S, 0);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef g = CGBitmapContextCreate(buf.data(), S, S, 8, S * 4, cs, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(cs);
    const float k = S / 64.0f;
    CGContextSetRGBFillColor(g, ink.r, ink.g, ink.b, 1);
    CGContextFillEllipseInRect(g, CGRectMake(8 * k, (64 - 58) * k, 48 * k, 56 * k));
    CGContextSetBlendMode(g, kCGBlendModeClear);
    CGContextSetLineWidth(g, 6.5f * k);
    CGContextSetLineJoin(g, kCGLineJoinRound);
    CGContextSetLineCap(g, kCGLineCapRound);
    const float cx = 32 * k, cy = 34 * k, r = 11.5f * k;   // (y up: the disc's middle)
    if (n.rfind("circle.", 0) == 0) CGContextStrokeEllipseInRect(g, CGRectMake(cx - r, cy - r, 2 * r, 2 * r));
    else if (n.rfind("square.", 0) == 0) CGContextStrokeRect(g, CGRectMake(cx - r * 0.9f, cy - r * 0.9f, 1.8f * r, 1.8f * r));
    else if (n.rfind("xmark.", 0) == 0) {
        CGContextMoveToPoint(g, cx - r, cy - r); CGContextAddLineToPoint(g, cx + r, cy + r);
        CGContextMoveToPoint(g, cx - r, cy + r); CGContextAddLineToPoint(g, cx + r, cy - r);
        CGContextStrokePath(g);
    } else {
        CGContextMoveToPoint(g, cx, cy + r * 1.05f); CGContextAddLineToPoint(g, cx + r * 1.1f, cy - r * 0.8f);
        CGContextAddLineToPoint(g, cx - r * 1.1f, cy - r * 0.8f); CGContextClosePath(g);
        CGContextStrokePath(g);
    }
    CGImageRef im = CGBitmapContextCreateImage(g);
    CGContextRelease(g);
    CGContextDrawImage(c, CGRectMake(x, kH - y_top - h, w, h), im);
    CGImageRelease(im);
    return w;
}
// a hint: the button, then its word
float hint(CGContextRef c, int which, const char *word, float x, float y_top, float px, Ink ink) {
    x += button_glyph(c, which, x, y_top, px, ink) + 14;
    return x + text_codes(c, codes_of(word), 0, x, y_top, px, ink, ink, ink);
}
// a row of hints (which 0 confirm, 1 back, 2 left / right), right-aligned to the board's edge, as the VS screens
// show them along the foot (y_top kH - 66, 52 px)
struct Hint { int which; const char *word; };
void hints_right(CGContextRef c, std::initializer_list<Hint> hs, float right = kW - 60, float y_top = kH - 66, float px = 52) {
    const Ink ink{1, 1, 1};
    const float gap = 60;
    float total = 0;
    for (const Hint &h : hs) total += (total ? gap : 0) + button_glyph(c, h.which, 0, 0, px, ink, true) + 14 + text_codes(c, codes_of(h.word), 0, 0, 0, px, ink, ink, ink, true);
    float x = right - total;
    for (const Hint &h : hs) x = hint(c, h.which, h.word, x, y_top, px, ink) + gap;
}

// a picture stretched to a box by its nine parts: the corners kept, the edges and middle stretched
void nine(CGContextRef c, const Img &im, CGRect r, float border_src, float border_dst) {
    const float bs = border_src, bd = border_dst;
    const float sx[4] = {0, bs, im.w - bs, (float)im.w}, sy[4] = {0, bs, im.h - bs, (float)im.h};
    const float dx[4] = {(float)r.origin.x, (float)r.origin.x + bd, (float)(r.origin.x + r.size.width) - bd, (float)(r.origin.x + r.size.width)};
    // (CoreGraphics' y up: the destination rows from the box's top)
    const float top = (float)(r.origin.y + r.size.height);
    const float dy[4] = {top, top - bd, (float)r.origin.y + bd, (float)r.origin.y};
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i) {
            CGImageRef part = CGImageCreateWithImageInRect(im.im, CGRectMake(sx[i], sy[j], sx[i + 1] - sx[i], sy[j + 1] - sy[j]));
            if (!part) continue;
            CGContextDrawImage(c, CGRectMake(dx[i], dy[j + 1], dx[i + 1] - dx[i], dy[j] - dy[j + 1]), part);
            CGImageRelease(part);
        }
}
CGRect box(float x, float y_top, float w, float h) { return CGRectMake(x, kH - y_top - h, w, h); }

// ---- the board ------------------------------------------------------------------------------------
void draw_board(CGContextRef c) {
    const Ink white{1, 1, 1}, cream{0.98f, 0.95f, 0.82f}, dark{0.16f, 0.09f, 0.02f}, ink{0.22f, 0.13f, 0.04f};
    // bands over the game: the title's along the top, the question's, the prompts' along the foot
    CGContextSetRGBFillColor(c, 0, 0, 0, 0.82f);
    CGContextFillRect(c, box(0, 0, kW, 120));
    if (!g_band_hints) CGContextFillRect(c, box(0, kH - 80, kW, 80));
    CGContextSetRGBFillColor(c, 0, 0, 0, 0.45f);
    CGContextFillRect(c, box(0, 220, kW, 130));
    text(c, g_adv ? "How Are You Playing?" : "Select Number of Players", 1, kW / 2.0f, 26, 68, white, Ink{0.86f, 0.88f, 0.95f}, dark);
    text(c, "How many players?", 1, kW / 2.0f, 248, 72, white, Ink{0.9f, 0.9f, 0.9f}, dark);

    // the cards: the lobby's gold-framed panel; the pick lit warm (the game's YES), its frame ringed white
    const float cw = 360, chh = 300, gap = 44, x0 = (kW - 4 * cw - 3 * gap) / 2, cy = 420;
    for (int i = 0; i < 4; ++i) {
        const CGRect r = box(x0 + i * (cw + gap), cy, cw, chh);
        const bool sel = g_sel == i, ok = can(i);
        if (sel) {   // a glow behind: white, then the frame over it
            CGContextSetRGBFillColor(c, 1, 1, 1, 1);
            CGContextAddPath(c, CGPathCreateWithRoundedRect(CGRectInset(r, -12, -12), 26, 26, nullptr));
            CGContextFillPath(c);
        }
        nine(c, g_art.frame, r, 110, 46);
        // the panel's face: cream as the game's, warm when picked, grey when it cannot be picked
        const CGRect face = CGRectInset(r, 30, 30);
        if (sel) { CGContextSetRGBFillColor(c, 1.0f, 0.83f, 0.18f, 1); CGContextFillRect(c, face); }
        const int n = i + 1;
        if (g_adv && g_art.body[0].im) {   // (the adventure: the characters as silhouettes -- those unlocked first, then Yoshis)
            int who[4], m = 0;
            for (int ch = 0; ch < 3 && m < n; ++ch) if (g_unlocked >> ch & 1) who[m++] = ch;
            while (m < n) who[m++] = 3;
            // all one height, side by side overlapping a little, inside the panel's face above the label
            float bh = 150, ws = 0;
            const float ov = n == 1 ? 1.0f : 0.78f;   // (each next one starts at this share of the last's width)
            for (int k = 0; k < n; ++k) { const Img &im = g_art.body[who[k]]; ws += (k + 1 < n ? ov : 1.0f) * im.w * bh / std::max(1, im.h); }
            const float room = (float)face.size.width - 24;
            if (ws > room) { bh *= room / ws; ws = room; }
            float x = (float)face.origin.x + ((float)face.size.width - ws) / 2;
            const float y = kH - (cy + 30 + (150 + bh) / 2 + (150 - bh) * 0.5f);
            float xs[4];
            for (int k = 0; k < n; ++k) { const Img &im = g_art.body[who[k]]; xs[k] = x; x += ov * im.w * bh / std::max(1, im.h); }
            for (int k = n - 1; k >= 0; --k) {   // (the front one last: the leftmost)
                const Img &im = g_art.body[who[k]];
                if (!im.im) continue;
                const CGRect hr = CGRectMake(xs[k], y, im.w * bh / std::max(1, im.h), bh);
                if (n > 1) {   // (a ring of the face's colour round each, between them -- as the Yoshis')
                    CGContextSaveGState(c);
                    CGContextClipToMask(c, CGRectInset(hr, -5, -5), im.im);
                    if (sel) CGContextSetRGBFillColor(c, 1.0f, 0.83f, 0.18f, 1); else CGContextSetRGBFillColor(c, 0.84f, 0.81f, 0.6f, 1);
                    CGContextFillRect(c, CGRectInset(hr, -5, -5));
                    CGContextRestoreGState(c);
                }
                CGContextSaveGState(c);
                CGContextClipToMask(c, hr, im.im);
                CGContextSetRGBFillColor(c, 0, 0, 0, ok ? 1.0f : 0.35f);
                CGContextFillRect(c, hr);
                CGContextRestoreGState(c);
            }
        } else {
        // the Yoshis: one a player, overlapping, each with a ring of the face's colour between them
        // (inside the panel, above the label: as large as fits, the four overlapping by half)
        const float overlap = n == 1 ? 0 : n == 2 ? 0.8f : n == 3 ? 0.66f : 0.56f;
        const float room = (float)face.size.width - 28;
        float sh = 132, sw = sh * g_art.sil.w / g_art.sil.h;
        if (sw * (1 + overlap * (n - 1)) > room) { sw = room / (1 + overlap * (n - 1)); sh = sw * g_art.sil.h / g_art.sil.w; }
        const float step = sw * overlap, total = sw + step * (n - 1);
        const float sx0 = (float)face.origin.x + ((float)face.size.width - total) / 2;
        const float sy = kH - (cy + 40 + (132 + sh) / 2);   // (centred on the 132 rows above the label)
        for (int k = n - 1; k >= 0; --k) {   // (the front one last: the leftmost)
            const CGRect sr = CGRectMake(sx0 + k * step, sy, sw, sh);
            if (n > 1 && g_art.ring.im) {
                CGContextSaveGState(c);
                CGContextClipToMask(c, sr, g_art.ring.im);
                if (sel) CGContextSetRGBFillColor(c, 1.0f, 0.83f, 0.18f, 1); else CGContextSetRGBFillColor(c, 0.84f, 0.81f, 0.6f, 1);
                CGContextFillRect(c, sr);
                CGContextRestoreGState(c);
            }
            CGContextSetAlpha(c, ok ? 1.0f : 0.35f);
            CGContextDrawImage(c, sr, g_art.sil.im);
            CGContextSetAlpha(c, 1);
        }
        }
        // (a long label -- "Practice" -- smaller, to sit inside the panel's face, on the same middle line)
        const char *label = g_adv ? kCardAdv[i] : kCard[i];
        const float lw = text_codes(c, codes_of(label), 1, 0, 0, 62, ink, dark, dark, true), room_l = (float)face.size.width - 36;
        const float lpx = lw > room_l ? 62 * room_l / lw : 62;
        text(c, label, 1, (float)(r.origin.x + r.size.width / 2), cy + 200 + (62 - lpx) / 2, lpx, ok ? ink : Ink{0.5f, 0.45f, 0.36f},
             ok ? dark : Ink{0.45f, 0.4f, 0.3f}, sel ? Ink{1.0f, 0.83f, 0.18f} : Ink{0.84f, 0.81f, 0.6f});
        if (!ok) {
            char note[96];
            std::snprintf(note, sizeof note, i18n::tr("Needs %d controllers"), needs(i));
            text(c, note, 0, (float)(r.origin.x + r.size.width / 2), cy + chh + 14, 34, cream, cream, cream);
        }
    }
    // the LAN buttons: the lobby's orange bar, the game's lettering on it
    const float bw = 560, bh = 92, by = 800, bx0 = (kW - 2 * bw - 60) / 2;
    const char *lan[2] = {"LAN: Host", "LAN: Join"};
    for (int i = 0; i < 2 && lan_on(); ++i) {
        const CGRect r = box(bx0 + i * (bw + 60), by, bw, bh);
        const bool sel = g_sel == 4 + i;
        if (sel) {
            CGContextSetRGBFillColor(c, 1, 1, 1, 1);
            CGContextAddPath(c, CGPathCreateWithRoundedRect(CGRectInset(r, -10, -10), 22, 22, nullptr));
            CGContextFillPath(c);
        }
        nine(c, g_art.bar, r, 60, 28);
        text(c, lan[i], 1, (float)(r.origin.x + r.size.width / 2), by + bh * 0.45f - 56.0f * 60 / 64 / 2, 56, Ink{1.0f, 0.97f, 0.55f}, Ink{0.95f, 0.75f, 0.1f}, dark);   // (on the face, as the results' buttons)
    }
    // the prompts, the game's own button glyphs: B back, A select
    const Ink pw{1, 1, 1};
    (void)pw;
    if (!g_band_hints) hints_right(c, {{1, "Back"}, {0, "Select"}});
}

// The mode page (a way of selecting the mode in keeping with the rest): after Two, Three or
// Four, before the colours -- two cards, pictures of their own (vs_board/mode_star_search.png,
// mode_battle.png) with the mode's name under each in the game's font, the pick ringed white as the count cards are
// (Battle's lives are a menu item: Battle lives, 3 or 5)
void draw_modes(CGContextRef c) {
    const Ink white{1, 1, 1}, dark{0.16f, 0.09f, 0.02f}, cream{1.0f, 0.97f, 0.55f}, gold{0.95f, 0.75f, 0.1f};
    CGContextSetRGBFillColor(c, 0, 0, 0, 0.82f);
    CGContextFillRect(c, box(0, 0, kW, 120));
    if (!g_band_hints) CGContextFillRect(c, box(0, kH - 80, kW, 80));
    CGContextSetRGBFillColor(c, 0, 0, 0, 0.45f);
    CGContextFillRect(c, box(0, 200, kW, 120));
    text(c, "Select a Mode", 1, kW / 2.0f, 26, 68, white, Ink{0.86f, 0.88f, 0.95f}, dark);
    text(c, g_mode == 1 ? "Last one standing wins!" : "Most stars wins!", 1, kW / 2.0f, 222, 66, white, Ink{0.9f, 0.9f, 0.9f}, dark);
    const char *name[2] = {"Star Search", "Battle"};
    const float cs = 420, gap = 160, x0 = (kW - 2 * cs - gap) / 2, cy = 350;
    for (int i = 0; i < 2; ++i) {
        const CGRect r = box(x0 + i * (cs + gap), cy, cs, cs);
        const bool sel = g_mode == i;
        if (sel) {   // (the pick: a white ring round it)
            CGContextSetRGBFillColor(c, 1, 1, 1, 1);
            CGPathRef rr = CGPathCreateWithRoundedRect(CGRectInset(r, -12, -12), 30, 30, nullptr);
            CGContextAddPath(c, rr);
            CGContextFillPath(c);
            CGPathRelease(rr);
        }
        if (g_art.mode[i].im) CGContextDrawImage(c, r, g_art.mode[i].im);
        else nine(c, g_art.frame, r, 110, 46);   // (no picture in the pack: the lobby's panel)
        if (!sel) { CGContextSetRGBFillColor(c, 0, 0, 0, 0.38f); CGContextFillRect(c, r); }   // (the other card: shaded, as a choice not on)
        text(c, name[i], 1, (float)(r.origin.x + r.size.width / 2), cy + cs + 18, 64, sel ? cream : Ink{0.85f, 0.82f, 0.7f}, sel ? gold : Ink{0.6f, 0.55f, 0.45f}, dark);
    }
}

// The colour page, over the lobby itself: the hall's own Yoshis (the players' games joining walk in,
// green, red, blue, yellow) are what is picked -- the board only its title, who is still choosing and
// the prompts; each controller's tag (vs_choice_tag_texture) is drawn by the renderer over the Yoshi
// it is on
void draw_colours(CGContextRef c) {
    const Ink white{1, 1, 1}, dark{0.16f, 0.09f, 0.02f};
    CGContextSetRGBFillColor(c, 0, 0, 0, 0.82f);
    CGContextFillRect(c, box(0, 0, kW, 120));
    if (!g_band_hints) CGContextFillRect(c, box(0, kH - 80, kW, 80));
    text(c, "Choose Your Yoshi", 1, kW / 2.0f, 26, 68, white, Ink{0.86f, 0.88f, 0.95f}, dark);
    std::string wait;
    for (int p = 0; p < g_players; ++p)
        if (g_lock[p] < 0) wait += std::string(" P") + char('1' + p);   // (the font has no comma)
    const std::string line = wait.empty() ? std::string("Ready!") : i18n::tr("Still choosing:") + wait;
    if (!g_band_hints) {
        text_codes(c, codes_of(line.c_str()), 0, 60, kH - 66, 52, white, white, white);
        hints_right(c, {{2, "Colour"}, {1, "Unlock"}, {0, "Lock in"}});
    }
}

// The adventure's character page: a card a player -- P1..P4, their character's name in its colour (a Yoshi in theirs)
// between the left / right arrows, ringed white with OK! once locked in -- every controller choosing at once
void draw_chars(CGContextRef c) {
    const Ink white{1, 1, 1}, dark{0.16f, 0.09f, 0.02f}, ink{0.22f, 0.13f, 0.04f};
    if (g_hall) {   // (over the hall, as VS's colour page: the figures are the characters, each with its tag)
        CGContextSetRGBFillColor(c, 0, 0, 0, 0.82f);
        CGContextFillRect(c, box(0, 0, kW, 120));
        if (!g_band_hints) CGContextFillRect(c, box(0, kH - 80, kW, 80));
        text(c, "Choose Your Character", 1, kW / 2.0f, 26, 68, white, Ink{0.86f, 0.88f, 0.95f}, dark);
        std::string wait;
        for (int p = 0; p < g_players; ++p)
            if (g_ch_lock[p] < 0) wait += std::string(" P") + char('1' + p);
        const std::string line = wait.empty() ? std::string("Ready!") : i18n::tr("Still choosing:") + wait;
        if (!g_band_hints) {
            text_codes(c, codes_of(line.c_str()), 0, 60, kH - 66, 52, white, white, white);
            hints_right(c, {{2, "Character"}, {3, "Yoshi colour"}, {1, "Unlock"}, {0, "Lock in"}});
        }
        return;
    }
    CGContextSetRGBFillColor(c, 0, 0, 0, 0.55f);
    CGContextFillRect(c, box(0, 0, kW, kH));
    CGContextSetRGBFillColor(c, 0, 0, 0, 0.82f);
    CGContextFillRect(c, box(0, 0, kW, 120));
    if (!g_band_hints) CGContextFillRect(c, box(0, kH - 80, kW, 80));
    text(c, "Choose Your Character", 1, kW / 2.0f, 26, 68, white, Ink{0.86f, 0.88f, 0.95f}, dark);
    const float cw = 380, chh = 470, gap = 40, x0 = (kW - g_players * cw - (g_players - 1) * gap) / 2, cy = 260;
    for (int p = 0; p < g_players; ++p) {
        const int lk = g_ch_lock[p], ch = lk >= 0 ? lk : g_ch_hover[p];
        const CGRect r = box(x0 + p * (cw + gap), cy, cw, chh);
        if (lk >= 0) {
            CGContextSetRGBFillColor(c, 1, 1, 1, 1);
            CGContextAddPath(c, CGPathCreateWithRoundedRect(CGRectInset(r, -12, -12), 26, 26, nullptr));
            CGContextFillPath(c);
        }
        nine(c, g_art.frame, r, 110, 46);
        const CGRect face = CGRectInset(r, 30, 30);
        if (lk >= 0) { CGContextSetRGBFillColor(c, 1.0f, 0.83f, 0.18f, 1); CGContextFillRect(c, face); }
        char tag[8];
        std::snprintf(tag, sizeof tag, "P%d", p + 1);
        text(c, tag, 1, (float)(r.origin.x + r.size.width / 2), cy + 50, 70, ink, dark, lk >= 0 ? Ink{1.0f, 0.83f, 0.18f} : Ink{0.84f, 0.81f, 0.6f});
        // the character: a Yoshi's silhouette in the player's colour (theirs: green, red, blue, yellow); the others' names
        const float *col = kCharCol[ch];
        float yc[3] = {col[0], col[1], col[2]};
        if (ch == 3) { yc[0] = kCol[g_ch_col[p]].r; yc[1] = kCol[g_ch_col[p]].g; yc[2] = kCol[g_ch_col[p]].b; }
        if (ch == 3 && g_art.sil.im && !g_art.head[3].im) {
            const float sh = 160, sw = sh * g_art.sil.w / g_art.sil.h;
            const CGRect sr = CGRectMake(r.origin.x + (r.size.width - sw) / 2, kH - (cy + 150 + sh), sw, sh);
            CGContextSaveGState(c);
            CGContextClipToMask(c, sr, g_art.sil.im);
            CGContextSetRGBFillColor(c, yc[0], yc[1], yc[2], 1);
            CGContextFillRect(c, sr);
            CGContextRestoreGState(c);
        } else if (g_art.head[ch].im) {   // (the character's own portrait head)
            const float hh = 250, iw = hh * g_art.head[ch].w / std::max(1, g_art.head[ch].h);
            CGContextDrawImage(c, CGRectMake(r.origin.x + (r.size.width - iw) / 2, kH - (cy + 100 + hh), iw, hh), g_art.head[ch].im);
        } else {
            CGContextSetRGBFillColor(c, yc[0], yc[1], yc[2], 1);
            CGContextFillEllipseInRect(c, CGRectMake(r.origin.x + r.size.width / 2 - 70, kH - (cy + 160 + 140), 140, 140));
            const char ini[2] = {kChar[ch][0], 0};
            text(c, ini, 1, (float)(r.origin.x + r.size.width / 2), cy + 192, 90, white, white, dark);
        }
        const Ink name_hi{yc[0] * 0.7f + 0.3f, yc[1] * 0.7f + 0.3f, yc[2] * 0.7f + 0.3f}, name_lo{yc[0], yc[1], yc[2]};
        text(c, kChar[ch], 1, (float)(r.origin.x + r.size.width / 2), cy + 330, 62, name_hi, name_lo, dark);
        if (lk < 0) {   // the arrows: another character either way
            button_glyph(c, 2, (float)(r.origin.x + 26), cy + 336, 52, white);
        } else {
            text(c, "OK!", 1, (float)(r.origin.x + r.size.width / 2), cy + 400, 56, white, Ink{0.9f, 0.9f, 0.9f}, dark);
        }
    }
    std::string wait;
    for (int p = 0; p < g_players; ++p)
        if (g_ch_lock[p] < 0) wait += std::string(" P") + char('1' + p);
    const std::string line = wait.empty() ? std::string("Ready!") : i18n::tr("Still choosing:") + wait;
    if (!g_band_hints) {
        text_codes(c, codes_of(line.c_str()), 0, 60, kH - 66, 52, white, white, white);
        hints_right(c, {{2, "Character"}, {1, "Unlock"}, {0, "Lock in"}});
    }
}

// A controller's tag: P1..P4 on a pill -- white while it chooses, the Yoshi's colour once locked in
struct Tag { id<MTLTexture> tex; int state = -2; } g_tag[4];
constexpr int kTagW = 340, kTagPill = 110, kTagH = kTagPill + 50;   // the pill, and the swatches under it
void draw_tag(CGContextRef c, int p, int w, int h) {
    const int lk = g_adv ? g_ch_lock[p] : g_lock[p];
    if (g_adv) {   // the four characters' heads under the pill: this player's ringed, one they can't have dimmed
        const float d = 46, gap = 18, x0 = (w - (4 * d + 3 * gap)) / 2, y = 4;
        for (int k = 0; k < 4; ++k) {
            const CGRect e = CGRectMake(x0 + k * (d + gap), y, d, d);
            const bool mine = (lk >= 0 ? lk : g_ch_hover[p]) == k, no = ch_taken(k, p) || !ch_allowed(k);
            if (mine) { CGContextSetRGBFillColor(c, 1, 1, 1, 1); CGContextFillEllipseInRect(c, CGRectInset(e, -5, -5)); }
            CGContextSetRGBFillColor(c, 0.1f, 0.06f, 0.02f, mine ? 1.0f : 0.55f);
            CGContextFillEllipseInRect(c, CGRectInset(e, -2, -2));
            if (g_art.head[k].im) {
                const float iw = d * g_art.head[k].w / std::max(1, g_art.head[k].h);
                const CGRect hr = CGRectMake(e.origin.x + (d - iw) / 2, y, iw, d);
                CGContextSetAlpha(c, no && !mine ? 0.3f : 1.0f);
                CGContextDrawImage(c, hr, g_art.head[k].im);
                if (k == 3 && g_ch_col[p] != 0) {   // (their Yoshi's colour: the green recoloured, its shading kept)
                    CGContextSaveGState(c);
                    CGContextClipToMask(c, hr, g_art.head[k].im);
                    CGContextSetBlendMode(c, kCGBlendModeColor);
                    const Col &yc = kCol[g_ch_col[p]];
                    CGContextSetRGBFillColor(c, yc.r, yc.g, yc.b, 1);
                    CGContextFillRect(c, hr);
                    CGContextRestoreGState(c);
                }
                CGContextSetAlpha(c, 1);
            }
        }
    } else {   // the eight colours under the pill: this player's ringed, another's dimmed (CoreGraphics y up: the bottom 50)
        const float d = 30, gap = 8, x0 = (w - (kCols * d + (kCols - 1) * gap)) / 2, y = 10;
        for (int k = 0; k < kCols; ++k) {
            const CGRect e = CGRectMake(x0 + k * (d + gap), y, d, d);
            const bool mine = (lk >= 0 ? lk : g_hover[p]) == k, other = taken(k, p);
            if (mine) { CGContextSetRGBFillColor(c, 1, 1, 1, 1); CGContextFillEllipseInRect(c, CGRectInset(e, -5, -5)); }
            CGContextSetRGBFillColor(c, 0.1f, 0.06f, 0.02f, 1);
            CGContextFillEllipseInRect(c, CGRectInset(e, -2, -2));
            const float dim = other && !mine ? 0.35f : 1.0f;
            CGContextSetRGBFillColor(c, kCol[k].r * dim, kCol[k].g * dim, kCol[k].b * dim, 1);
            CGContextFillEllipseInRect(c, e);
        }
    }
    h = kTagPill;   // (the pill above them)
    const CGRect r = CGRectMake(6, kTagH - h + 6, w - 12, h - 12);
    CGContextSetRGBFillColor(c, 0.1f, 0.06f, 0.02f, 1);
    CGContextAddPath(c, CGPathCreateWithRoundedRect(r, 22, 22, nullptr));
    CGContextFillPath(c);
    const int lc = g_adv ? (lk == 3 ? g_ch_col[p] : p) : lk;   // (the adventure: the player's own colour once locked in -- a Yoshi's its own)
    if (lk >= 0) CGContextSetRGBFillColor(c, kCol[lc].r, kCol[lc].g, kCol[lc].b, 1); else CGContextSetRGBFillColor(c, 1, 1, 1, 1);
    CGContextAddPath(c, CGPathCreateWithRoundedRect(CGRectInset(r, 6, 6), 17, 17, nullptr));
    CGContextFillPath(c);
    char tag[16];
    std::snprintf(tag, sizeof tag, lk >= 0 ? "P%d OK!" : "P%d", p + 1);
    const Ink white{1, 1, 1}, ink{0.22f, 0.13f, 0.04f}, dark{0.16f, 0.09f, 0.02f};
    const float tw = text_codes(c, codes_of(tag), 1, 0, 0, 64, white, white, dark, true);
    // (text() works from the board's top: here the tag's own height)
    text_codes(c, codes_of(tag), 1, (w - tw) / 2, (float)kH - kTagH + 18, 64, lk >= 0 ? white : ink, lk >= 0 ? Ink{0.9f, 0.9f, 0.9f} : dark, dark);
}

// (without the pack's pictures: the same choices, plainly)
void draw_plain(CGContextRef c) {
    static const char *labels[kN] = {"1 Player", "2 Player", "3 Player", "4 Player", "LAN: host", "LAN: join"};
    CGContextSetRGBFillColor(c, 0, 0, 0, 0.6f);
    CGContextFillRect(c, CGRectMake(0, 0, kW, kH));
    NSGraphicsContext *gc = [NSGraphicsContext graphicsContextWithCGContext:c flipped:NO];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:gc];
    NSDictionary *t = @{NSFontAttributeName : [NSFont boldSystemFontOfSize:64], NSForegroundColorAttributeName : NSColor.whiteColor};
    [@(i18n::tr("How many players?")) drawAtPoint:NSMakePoint(640, kH - 200) withAttributes:t];
    for (int i = 0; i < (lan_on() ? kN : 4); ++i) {
        NSColor *col = !can(i) ? [NSColor grayColor] : i == g_sel ? [NSColor yellowColor] : NSColor.whiteColor;
        NSDictionary *a = @{NSFontAttributeName : [NSFont boldSystemFontOfSize:48], NSForegroundColorAttributeName : col};
        NSString *s = can(i) ? @(i18n::tr(labels[i])) : [NSString stringWithFormat:@(i18n::tr("%s (needs %d controllers)")), i18n::tr(labels[i]), needs(i)];
        [s drawAtPoint:NSMakePoint(700, kH - 320 - i * 90) withAttributes:a];
    }
    [NSGraphicsContext restoreGraphicsState];
}

void draw_plain_colours(CGContextRef c) {
    CGContextSetRGBFillColor(c, 0, 0, 0, 0.6f);
    CGContextFillRect(c, CGRectMake(0, 0, kW, kH));
    NSGraphicsContext *gc = [NSGraphicsContext graphicsContextWithCGContext:c flipped:NO];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:gc];
    NSDictionary *t = @{NSFontAttributeName : [NSFont boldSystemFontOfSize:64], NSForegroundColorAttributeName : NSColor.whiteColor};
    [@(i18n::tr("Choose your Yoshi")) drawAtPoint:NSMakePoint(640, kH - 200) withAttributes:t];
    for (int p = 0; p < g_players; ++p) {
        const int k = g_lock[p] >= 0 ? g_lock[p] : g_hover[p];
        NSDictionary *a = @{NSFontAttributeName : [NSFont boldSystemFontOfSize:48],
                            NSForegroundColorAttributeName : [NSColor colorWithRed:kCol[k].r green:kCol[k].g blue:kCol[k].b alpha:1]};
        [[NSString stringWithFormat:@"P%d: %s%s", p + 1, i18n::tr(kCol[k].name), g_lock[p] >= 0 ? i18n::tr("  (ready)") : ""]
            drawAtPoint:NSMakePoint(700, kH - 320 - p * 90) withAttributes:a];
    }
    [NSGraphicsContext restoreGraphicsState];
}

void redraw(id<MTLDevice> dev) {
    load_art();
    if (!g_tex) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                     width:kW height:kH mipmapped:NO];
        g_tex = [dev newTextureWithDescriptor:d];
    }
    std::vector<uint32_t> px((size_t)kW * kH, 0);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(px.data(), kW, kH, 8, kW * 4, cs, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(cs);
    CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
    if (g_page == 1 && g_adv) {
        if (g_art.ok) draw_chars(ctx);
        else draw_plain_colours(ctx);
    } else if (g_page == 1) {
        if (g_art.ok) draw_colours(ctx);
        else draw_plain_colours(ctx);
    } else if (g_page == 2 && g_art.ok) draw_modes(ctx);
    else if (g_art.ok) draw_board(ctx);
    else draw_plain(ctx);
    CGContextRelease(ctx);
    [g_tex replaceRegion:MTLRegionMake2D(0, 0, kW, kH) mipmapLevel:0 withBytes:px.data() bytesPerRow:kW * 4];
    g_dirty = false;
}
}  // namespace

// The course select on the hall: the course's name in the game's font, and the arrows beside its
// painting (vs_pictures.h)
id<MTLTexture> small_texture(id<MTLDevice> dev, int w, int h, void (^draw)(CGContextRef)) {
    std::vector<uint32_t> px((size_t)w * h, 0);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(px.data(), w, h, 8, w * 4, cs, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(cs);
    CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
    draw(ctx);
    CGContextRelease(ctx);
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO];
    id<MTLTexture> t = [dev newTextureWithDescriptor:d];
    [t replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:px.data() bytesPerRow:w * 4];
    return t;
}
id<MTLTexture> vs_course_name_texture(int course, id<MTLDevice> dev) {
    static id<MTLTexture> t[9];
    load_art();
    if (course < 0 || course > 8 || !g_art.fw) return nil;
    if (!t[course]) {
        const Ink white{1, 1, 1}, dark{0.16f, 0.09f, 0.02f};
        const float tw = text_codes(nullptr, codes_of(kCourse[course]), 1, 0, 0, 80, white, white, dark, true);
        const int w = (int)tw + 80, h = 130;
        t[course] = small_texture(dev, w, h, ^(CGContextRef c) {
            CGContextSetRGBFillColor(c, 0, 0, 0, 0.55f);
            CGContextAddPath(c, CGPathCreateWithRoundedRect(CGRectMake(4, 4, w - 8, h - 8), 34, 34, nullptr));
            CGContextFillPath(c);
            text_codes(c, codes_of(kCourse[course]), 1, 40, (float)kH - h + 22, 80, Ink{1.0f, 0.97f, 0.55f}, Ink{0.95f, 0.72f, 0.1f}, dark);
        });
    }
    return t[course];
}
id<MTLTexture> vs_course_title_texture(int course, id<MTLDevice> dev) {
    static id<MTLTexture> t[9];
    load_art();
    if (course < 0 || course > 8 || !g_art.fw) return nil;
    if (!t[course]) {
        std::vector<int> v = codes_of(kCourse[course]);
        for (int &q : v) {   // (capitals: a-z, and the accented letters -- Latin-1's, kept less 0x30)
            if (q >= 0x2D && q <= 0x46) q += 0x0A - 0x2D;
            else if (q >= 0xB0 && q <= 0xCE && q != 0xC7) q -= 0x20;
        }
        const Ink hi{1.0f, 0.95f, 0.12f}, lo{1.0f, 0.1f, 0.04f}, dark{0.08f, 0.02f, 0.0f};
        const float tw = text_codes(nullptr, v, 1, 0, 0, 150, hi, lo, dark, true);
        const int w = (int)tw + 80, h = 210;
        t[course] = small_texture(dev, w, h, ^(CGContextRef c) { text_codes(c, v, 1, 40, (float)kH - h + 26, 150, hi, lo, dark); });
    }
    return t[course];
}
// After a match, on one screen: PLAY AGAIN and QUIT VS as two of the lobby's orange bar buttons on the results hall,
// under the results board -- the picked one ringed white, as the VS board's (the results lobby with the
// choice on it, not a menu of its own, no hints along the foot)
id<MTLTexture> vs_rematch_texture(int sel, id<MTLDevice> dev) {
    static id<MTLTexture> t[2];
    load_art();
    if (!g_art.fw || !g_art.bar.im || sel < 0 || sel > 1) return nil;
    if (!t[sel])
        t[sel] = small_texture(dev, kW, kH, ^(CGContextRef c) {
            const Ink dark{0.16f, 0.09f, 0.02f};
            const char *lab[2] = {"Play Again", "Quit VS"};
            // (low, under the Yoshis' feet with room between)
            const float bw = 440, bh = 88, gap = 200, by = kH - bh - 32, bx0 = (kW - 2 * bw - gap) / 2;
            for (int i = 0; i < 2; ++i) {
                const CGRect r = box(bx0 + i * (bw + gap), by, bw, bh);
                if (i == sel) {
                    CGContextSetRGBFillColor(c, 1, 1, 1, 1);
                    CGContextAddPath(c, CGPathCreateWithRoundedRect(CGRectInset(r, -12, -12), 24, 24, nullptr));
                    CGContextFillPath(c);
                }
                nine(c, g_art.bar, r, 60, 30);
                // (centred on the bar's face -- its lit part, above the dark lip along its foot; the letters' ink is
                //  60 of the font's 64 rows)
                const float px = 50, face_mid = by + bh * 0.45f;
                text(c, lab[i], 1, (float)(r.origin.x + r.size.width / 2), face_mid - px * 60 / 64 / 2, px, Ink{1.0f, 0.97f, 0.55f}, Ink{0.95f, 0.75f, 0.1f}, dark);
            }
        });
    return t[sel];
}
// The matches a player has won this session (the DS's rematch board count): "1 Win", "3 Wins", on a dark pill
id<MTLTexture> vs_label_texture(const char *s_in, id<MTLDevice> dev) {
    static std::map<std::string, id<MTLTexture>> cache;
    load_art();
    if (!g_art.fw || !s_in) return nil;
    const std::string s = s_in;
    if (auto it = cache.find(s); it != cache.end()) return it->second;
    const Ink w{1, 1, 1};
    const float px = 64, tw = text_codes(nullptr, codes_of(s.c_str()), 0, 0, 0, px, w, w, w, true);
    const int W = (int)tw + 72, H = 92;
    id<MTLTexture> t = small_texture(dev, W, H, ^(CGContextRef c) {
        CGContextSetRGBFillColor(c, 0, 0, 0, 0.6f);
        CGContextAddPath(c, CGPathCreateWithRoundedRect(CGRectMake(4, 4, W - 8, H - 8), 36, 36, nullptr));
        CGContextFillPath(c);
        text_codes(c, codes_of(s.c_str()), 0, 36, (float)kH - H + 14, px, w, w, w);
    });
    cache[s] = t;
    return t;
}
// VS Battle: a player's own panel at the top middle of their part, in place of the clock -- their Yoshi's head and lives
// (x3), and their POWER as the meter's pie (vs_board/pie_0..8.png, co-op's); out: "Out"
// the Yoshi head (the lives icons' art, green) in colour `col` -- through the map markers' own ramps (game_rt.cpp
// kVsIconRamp: each colour's 8 shades, BGR555), so a player's lives head is their marker's colour: a green texel's
// lightness placed on the green ramp, the same place on theirs; the white, the red and the outline kept
static const uint16_t kIconRamp[8][8] = {
    {0x1525, 0x1987, 0x1de7, 0x2649, 0x2aaa, 0x330c, 0x3f6f, 0x4f93},   // green
    {0x0c55, 0x1078, 0x149a, 0x18bd, 0x293d, 0x39de, 0x4e5f, 0x5eff},   // red
    {0x3ca4, 0x48e5, 0x5547, 0x5da9, 0x660b, 0x6e4c, 0x76ae, 0x7f10},   // blue
    {0x0152, 0x01b5, 0x0237, 0x029a, 0x02fb, 0x035c, 0x03bd, 0x03fe},   // yellow
    {0x4577, 0x51ba, 0x59fc, 0x623f, 0x667f, 0x6adf, 0x6f1f, 0x777f},   // pink
    {0x4a0a, 0x5a8c, 0x6aef, 0x7331, 0x7b94, 0x7f94, 0x7fb5, 0x7fb6},   // light blue
    {0x3cab, 0x48cd, 0x5510, 0x5d52, 0x6594, 0x6db5, 0x75f7, 0x7e39},   // purple
    {0x0112, 0x0135, 0x0157, 0x019a, 0x019b, 0x01bc, 0x01bd, 0x01df},   // orange
};
static void ramp_rgb(int col, int i, float *o) {
    const uint16_t v = kIconRamp[col][std::clamp(i, 0, 7)];
    o[0] = (v & 31) / 31.0f; o[1] = ((v >> 5) & 31) / 31.0f; o[2] = ((v >> 10) & 31) / 31.0f;
}
static float lum(const float *c) { return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]; }
static CGImageRef yoshi_head_in(int col) {
    static CGImageRef cache[kCols];
    if (col <= 0 || col >= kCols || !g_art.head[3].im) return g_art.head[3].im;
    if (cache[col]) return cache[col];
    const int w = g_art.head[3].w, h = g_art.head[3].h;
    std::vector<uint8_t> px((size_t)w * h * 4, 0);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef bc = CGBitmapContextCreate(px.data(), w, h, 8, w * 4, cs, kCGImageAlphaPremultipliedLast);
    CGContextDrawImage(bc, CGRectMake(0, 0, w, h), g_art.head[3].im);
    float gl[8];
    for (int i = 0; i < 8; ++i) { float c[3]; ramp_rgb(0, i, c); gl[i] = lum(c); }
    for (size_t i = 0; i < (size_t)w * h; ++i) {
        uint8_t *q = &px[i * 4];
        if (!q[3]) continue;
        const float a = q[3] / 255.0f, src[3] = {q[0] / 255.0f / a, q[1] / 255.0f / a, q[2] / 255.0f / a};
        const float m = std::clamp((src[1] - std::max(src[0], src[2])) * 3.0f, 0.0f, 1.0f);   // (how green)
        if (m <= 0) continue;
        // (its place on the green ramp by lightness, between shades; past the ends, the end shades scaled)
        const float L = lum(src);
        float t;
        if (L <= gl[0]) t = 0; else if (L >= gl[7]) t = 7; else { int k = 0; while (k < 6 && L > gl[k + 1]) ++k; t = k + (L - gl[k]) / std::max(1e-4f, gl[k + 1] - gl[k]); }
        const int k0 = (int)std::floor(t), k1 = std::min(7, k0 + 1);
        float c0[3], c1[3];
        ramp_rgb(col, k0, c0); ramp_rgb(col, k1, c1);
        const float f = t - k0, ends = L < gl[0] ? L / std::max(1e-4f, gl[0]) : L > gl[7] ? L / gl[7] : 1.0f;
        for (int ch = 0; ch < 3; ++ch) {
            const float n = std::min(1.0f, (c0[ch] + (c1[ch] - c0[ch]) * f) * ends);
            q[ch] = (uint8_t)std::lround((src[ch] + (n - src[ch]) * m) * a * 255);
        }
    }
    cache[col] = CGBitmapContextCreateImage(bc);
    CGContextRelease(bc);
    CGColorSpaceRelease(cs);
    return cache[col];
}
// the map's direction arrow, as the one-player map's: a gold arrowhead, light at its back, in a black outline -- turned to
// the way a player faces (a picture for every 1/128 turn)
id<MTLTexture> map_arrow_texture(int heading, id<MTLDevice> dev) {
    static id<MTLTexture> cache[128];
    const int step = ((heading + 8) >> 4) & 127;
    if (cache[step]) return cache[step];
    const int W = 96;
    return cache[step] = small_texture(dev, W, W, ^(CGContextRef c) {
        CGContextTranslateCTM(c, W / 2.0, W / 2.0);
        CGContextRotateCTM(c, -step * 2 * M_PI / 128);   // (y up: clockwise)
        CGMutablePathRef tri = CGPathCreateMutable();   // (its tip up)
        CGPathMoveToPoint(tri, nullptr, 0, 30);
        CGPathAddLineToPoint(tri, nullptr, 25, -21);
        CGPathAddLineToPoint(tri, nullptr, -25, -21);
        CGPathCloseSubpath(tri);
        CGContextSetLineJoin(c, kCGLineJoinRound);
        CGContextSetLineWidth(c, 17);
        CGContextSetRGBStrokeColor(c, 0, 0, 0, 1);
        CGContextAddPath(c, tri);
        CGContextStrokePath(c);
        CGContextAddPath(c, tri);
        CGContextClip(c);
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        const CGFloat col[12] = {1, 0.98, 0.72, 1, 1, 0.87, 0.20, 1, 0.93, 0.70, 0.05, 1}, at[3] = {0, 0.45, 1};
        CGGradientRef g = CGGradientCreateWithColorComponents(cs, col, at, 3);
        CGContextDrawLinearGradient(c, g, CGPointMake(0, -21), CGPointMake(0, 30), kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation);
        CGGradientRelease(g);
        CGColorSpaceRelease(cs);
        CGPathRelease(tri);
    });
}
// a character's outlined head (the lives icons' art; Yoshi in colour col) alone -- co-op's map markers
id<MTLTexture> vs_head_texture(int chr, int col, id<MTLDevice> dev) {
    static std::map<int, id<MTLTexture>> cache;
    load_art();
    chr = std::clamp(chr, 0, 3);
    col = std::clamp(col, 0, kCols - 1);
    const int key = chr * 8 + (chr == 3 ? col : 0);
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    CGImageRef im = chr == 3 ? yoshi_head_in(col) : g_art.head[chr].im;
    const int w = g_art.head[chr].w, h = g_art.head[chr].h;
    if (!im || w <= 0 || h <= 0) return nil;
    id<MTLTexture> t = small_texture(dev, w, h, ^(CGContextRef c) { CGContextDrawImage(c, CGRectMake(0, 0, w, h), im); });
    cache[key] = t;
    return t;
}
id<MTLTexture> vs_battle_texture(int power, int lives, bool out, int col, id<MTLDevice> dev, int chr) {
    static std::map<int, id<MTLTexture>> cache;
    static Img pie[9];
    static bool pies_tried;
    load_art();
    if (!g_art.fw) return nil;
    if (!pies_tried) {
        pies_tried = true;
        for (int i = 0; i <= 8; ++i) pie[i] = board_picture("pie_" + std::to_string(i));
    }
    power = std::clamp(power, 0, 8);
    lives = std::clamp(lives, 0, 99);
    col = std::clamp(col, 0, kCols - 1);
    chr = std::clamp(chr, 0, 3);
    const int key = out ? -1 : power | lives << 4 | col << 12 | (chr == 3 ? 0 : (chr + 1) << 16);
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    const Ink white{1, 1, 1}, dark{0.16f, 0.09f, 0.02f};
    const std::string ln = out ? std::string("Out") : "x" + std::to_string(lives);
    const float px = 72, tw = text_codes(nullptr, codes_of(ln.c_str()), 1, 0, 0, px, white, white, dark, true);
    const float hs = 80, ps = 84;
    const int W = (int)(24 + (out ? 0 : hs + 10) + tw + (out ? 0 : 22 + ps) + 24), H = 104;
    id<MTLTexture> t = small_texture(dev, W, H, ^(CGContextRef c) {
        CGContextSetRGBFillColor(c, 0, 0, 0, 0.55f);
        CGPathRef rr = CGPathCreateWithRoundedRect(CGRectMake(2, 2, W - 4, H - 4), 40, 40, nullptr);
        CGContextAddPath(c, rr);
        CGContextFillPath(c);
        CGPathRelease(rr);
        float x = 24;
        if (!out && g_art.head[chr].im) {
            const float hw = hs * g_art.head[chr].w / std::max(1, g_art.head[chr].h);
            CGContextDrawImage(c, CGRectMake(x, (H - hs) / 2, hw, hs), chr == 3 ? yoshi_head_in(col) : g_art.head[chr].im);
            x += hw + 10;
        }
        text_codes(c, codes_of(ln.c_str()), 1, x, (float)kH - H + (H - px) / 2, px, white, Ink{0.9f, 0.9f, 0.9f}, dark);
        x += tw + 22;
        if (!out && pie[power].im) CGContextDrawImage(c, CGRectMake(x, (H - ps) / 2, ps, ps), pie[power].im);
    });
    cache[key] = t;
    return t;
}
// VS Battle's weapon under the lives marker (an icon, not words, and the count in the lives' lettering): the
// Bob-omb Cannon's or the Bullet Bill Launcher's icon (vs_board/icon_bobomb.png, icon_bill.png) and its shots left
id<MTLTexture> vs_weapon_texture(int kind, int shots, id<MTLDevice> dev) {
    static std::map<int, id<MTLTexture>> cache;
    static Img icon[2];
    static bool tried;
    load_art();
    if (!g_art.fw || kind < 1 || kind > 2) return nil;
    if (!tried) {
        tried = true;
        icon[0] = board_picture("icon_bobomb");
        icon[1] = board_picture("icon_bill");
    }
    shots = std::clamp(shots, 0, 99);
    const int key = kind | shots << 4;
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    const Ink white{1, 1, 1}, dark{0.16f, 0.09f, 0.02f};
    const std::string ln = "x" + std::to_string(shots);
    const float px = 72, tw = text_codes(nullptr, codes_of(ln.c_str()), 1, 0, 0, px, white, white, dark, true);
    const Img &ic = icon[kind - 1];
    const float is = 88, iw = ic.im ? is * ic.w / std::max(1, ic.h) : 0;
    const int W = (int)(24 + (ic.im ? iw + 10 : 0) + tw + 24), H = 104;
    id<MTLTexture> t = small_texture(dev, W, H, ^(CGContextRef c) {
        CGContextSetRGBFillColor(c, 0, 0, 0, 0.55f);
        CGPathRef rr = CGPathCreateWithRoundedRect(CGRectMake(2, 2, W - 4, H - 4), 40, 40, nullptr);
        CGContextAddPath(c, rr);
        CGContextFillPath(c);
        CGPathRelease(rr);
        float x = 24;
        if (ic.im) { CGContextDrawImage(c, CGRectMake(x, (H - is) / 2, iw, is), ic.im); x += iw + 10; }
        text_codes(c, codes_of(ln.c_str()), 1, x, (float)kH - H + (H - px) / 2, px, white, Ink{0.9f, 0.9f, 0.9f}, dark);
    });
    cache[key] = t;
    return t;
}
// VS Battle's item row under the lives marker (X changes what you use, A uses it): a slot for each thing this player
// has -- basic moves (their Yoshi's head), eggs, the Bob-omb Cannon, the Bullet Bill Launcher -- the selected one
// full size in a gold frame, the others smaller and dimmed; each with its count
static void draw_egg(CGContextRef c, CGRect r) {   // (an egg: white, green spots, a black edge -- as the other icons)
    const CGFloat lw = r.size.height * 0.07f;
    CGRect o = CGRectInset(r, lw / 2, lw / 2);
    CGContextSetRGBFillColor(c, 0.05f, 0.05f, 0.05f, 1); CGContextFillEllipseInRect(c, r);
    CGContextSetRGBFillColor(c, 1, 1, 1, 1); CGContextFillEllipseInRect(c, CGRectInset(o, lw * 0.6f, lw * 0.6f));
    CGContextSaveGState(c);
    CGContextAddEllipseInRect(c, CGRectInset(o, lw * 0.6f, lw * 0.6f)); CGContextClip(c);
    CGContextSetRGBFillColor(c, 0.19f, 0.65f, 0.19f, 1);
    const CGFloat w = o.size.width, h = o.size.height, x = o.origin.x, y = o.origin.y;
    const CGFloat sp[5][3] = {{0.28f, 0.68f, 0.17f}, {0.68f, 0.72f, 0.14f}, {0.5f, 0.38f, 0.18f}, {0.18f, 0.25f, 0.12f}, {0.82f, 0.3f, 0.12f}};
    for (const auto &s : sp) CGContextFillEllipseInRect(c, CGRectMake(x + w * s[0] - w * s[2], y + h * s[1] - w * s[2], w * s[2] * 2, w * s[2] * 2));
    CGContextSetRGBFillColor(c, 1, 1, 1, 0.45f);
    CGContextFillEllipseInRect(c, CGRectMake(x + w * 0.22f, y + h * 0.62f, w * 0.22f, h * 0.18f));   // (a shine)
    CGContextRestoreGState(c);
}
static Img g_item_icon[3];   // (the Bob-omb, the Bullet Bill, the blue shell)
static void load_item_icons() {
    static bool tried;
    if (tried) return;
    tried = true;
    g_item_icon[0] = board_picture("icon_bobomb");
    g_item_icon[1] = board_picture("icon_bill");
    g_item_icon[2] = board_picture("icon_shell_blue");
}
static void draw_item_icon(CGContextRef c, int s, int col, CGRect r) {   // (s: 0 basic, 1 eggs, 2 cannon, 3 launcher, 4 blue shell; fitted in r)
    if (s == 1) { const CGFloat h = r.size.height, w = h * 0.8f; draw_egg(c, CGRectMake(r.origin.x + (r.size.width - w) / 2, r.origin.y, w, h)); return; }
    CGImageRef im = nullptr; float iw = 1, ih = 1;
    if (s == 0 && g_art.head[3].im) { im = yoshi_head_in(col); iw = g_art.head[3].w; ih = g_art.head[3].h; }
    else if (s >= 2 && s <= 4 && g_item_icon[s - 2].im) { im = g_item_icon[s - 2].im; iw = g_item_icon[s - 2].w; ih = g_item_icon[s - 2].h; }
    if (!im) return;
    const CGFloat k = std::min(r.size.width / iw, r.size.height / ih), w = iw * k, h = ih * k;
    CGContextDrawImage(c, CGRectMake(r.origin.x + (r.size.width - w) / 2, r.origin.y + (r.size.height - h) / 2, w, h), im);
}
id<MTLTexture> vs_items_texture(int sel, int cannon, int launcher, int eggs, int col, id<MTLDevice> dev, int blue, int held) {
    static std::map<uint32_t, id<MTLTexture>> cache;
    load_art();
    load_item_icons();
    if (!g_art.fw) return nil;
    struct Row { int count[5], slots[5]; float widths[5]; } row{{0, eggs, cannon, launcher, blue}, {}, {}};   // (a struct: a block copies it)
    int ns = 0;
    for (int s = 0; s < 5; ++s) if (s == 0 || row.count[s] > 0 || (s == 2 && (held & 1)) || (s == 3 && (held & 2))) row.slots[ns++] = s;   // (an emptied weapon: x0, for an ammo card)
    if (ns < 2) return nil;   // (nothing but the basic moves: no row)
    const uint32_t key = (uint32_t)(sel & 7) | (uint32_t)(cannon & 15) << 3 | (uint32_t)(launcher & 15) << 7 | (uint32_t)(eggs & 15) << 11 | (uint32_t)(col & 7) << 15 | (uint32_t)(blue & 1) << 18 | (uint32_t)(held & 3) << 19;
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    const Ink white{1, 1, 1}, dark{0.16f, 0.09f, 0.02f};
    const float big = 92, small = 64, px = 58, gap = 18;
    float W = 20;
    for (int i = 0; i < ns; ++i) {
        const int s = row.slots[i];
        const float is = s == sel ? big : small, iw = s == 0 ? is * 0.95f : s == 1 ? is * 0.8f : s == 2 ? is * 1.05f : s == 4 ? is * 1.15f : is * 1.55f;
        float tw = 0;
        if (s > 0) tw = text_codes(nullptr, codes_of(("x" + std::to_string(row.count[s])).c_str()), 1, 0, 0, s == sel ? px : px * 0.75f, white, white, dark, true) + 4;
        row.widths[i] = iw + tw + (s == sel ? 28 : 8);
        W += row.widths[i] + gap;
    }
    W += 20 - gap;
    const int Wi = (int)W, H = 124;
    id<MTLTexture> t = small_texture(dev, Wi, H, ^(CGContextRef c) {
        CGContextSetRGBFillColor(c, 0, 0, 0, 0.55f);
        CGPathRef rr = CGPathCreateWithRoundedRect(CGRectMake(2, 8, Wi - 4, H - 16), 40, 40, nullptr);
        CGContextAddPath(c, rr); CGContextFillPath(c); CGPathRelease(rr);
        float x = 20;
        for (int i = 0; i < ns; ++i) {
            const int s = row.slots[i];
            const bool on = s == sel;
            const float is = on ? big : small, iw = row.widths[i] - (on ? 28 : 8);
            if (on) {   // (the gold frame)
                CGContextSetRGBStrokeColor(c, 1.0f, 0.8f, 0.15f, 1);
                CGContextSetLineWidth(c, 6);
                CGPathRef fr = CGPathCreateWithRoundedRect(CGRectMake(x, 6, row.widths[i], H - 12), 26, 26, nullptr);
                CGContextAddPath(c, fr); CGContextStrokePath(c); CGPathRelease(fr);
            }
            CGContextSaveGState(c);
            CGContextSetAlpha(c, on ? 1.0f : s > 0 && row.count[s] <= 0 ? 0.3f : 0.5f);   // (empty: fainter)
            const float ix = x + (on ? 14 : 4);
            const float tw = s > 0 ? text_codes(nullptr, codes_of(("x" + std::to_string(row.count[s])).c_str()), 1, 0, 0, on ? px : px * 0.75f, white, white, dark, true) + 4 : 0;
            const float icw = iw - tw;
            draw_item_icon(c, s, col, CGRectMake(ix, (H - is) / 2, icw, is));
            if (s > 0) {
                const float tp = on ? px : px * 0.75f;
                text_codes(c, codes_of(("x" + std::to_string(row.count[s])).c_str()), 1, ix + icw + 4, (float)kH - H + (H - tp) / 2, tp, white, Ink{0.9f, 0.9f, 0.9f}, dark);
            }
            CGContextRestoreGState(c);
            x += row.widths[i] + gap;
        }
    });
    cache[key] = t;
    return t;
}
// ... and as X changes it (something pop up in the middle with the icon): the item large, its name in gold under it
id<MTLTexture> vs_item_pop_texture(int sel, int col, id<MTLDevice> dev) {   // (the icon alone: the host puts the gold name under it)
    static std::map<int, id<MTLTexture>> cache;
    load_art();
    load_item_icons();
    if (!g_art.fw) return nil;
    const int key = (sel & 7) | (col & 7) << 3;
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    const float is = 200, iw = (sel & 7) == 3 ? is * 1.6f : (sel & 7) == 1 ? is * 0.8f : (sel & 7) == 4 ? is * 1.15f : is;
    const int W = (int)iw + 8, H = (int)is + 8;
    id<MTLTexture> t = small_texture(dev, W, H, ^(CGContextRef c) { draw_item_icon(c, sel & 7, col, CGRectMake(4, 4, iw, is)); });
    cache[key] = t;
    return t;
}
// VS Battle's How to Play (the controls and rules explained -- before the first match, and from the pause): the
// rules on the left, the controls on the right with this controller's own buttons, Continue along the foot
id<MTLTexture> vs_howto_texture(id<MTLDevice> dev) {   // ("more compelling", the items as icons with what each takes)
    static id<MTLTexture> t;
    static int gen = -1;
    load_art();
    load_item_icons();
    if (!g_art.fw) return nil;
    if (gen != g_btn_gen) { gen = g_btn_gen; t = nil; }
    if (t) return t;
    static Img shell[2], pie[9];
    static bool tried;
    if (!tried) {
        tried = true;
        shell[0] = board_picture("icon_shell_green");
        shell[1] = board_picture("icon_shell_red");
        for (int i = 0; i <= 8; ++i) pie[i] = board_picture("pie_" + std::to_string(i));
    }
    t = small_texture(dev, kW, kH, ^(CGContextRef c) {
        const Ink white{1, 1, 1}, dark{0.16f, 0.09f, 0.02f}, ink{0.22f, 0.14f, 0.05f}, gold1{1.0f, 0.86f, 0.2f}, gold2{1.0f, 0.62f, 0.08f};
        auto fit = [&](const Img &im, float x, float y_top, float w, float h) {   // (an image fitted in a box, centred)
            if (!im.im) return;
            const float k = std::min(w / im.w, h / im.h), iw = im.w * k, ih = im.h * k;
            CGContextDrawImage(c, box(x + (w - iw) / 2, y_top + (h - ih) / 2, iw, ih), im.im);
        };
        auto line = [&](const char *s, float x, float y, float px, Ink k) { return text_codes(c, codes_of(s), 0, x, y, px, k, k, k); };
        auto taken = [&](int n, float x, float y_top, float d) {   // (power taken: n of the eight segments red, the rest dark; 8 all)
            const CGFloat cx = x + d / 2, cy = kH - (y_top + d / 2), r = d / 2 - 3;
            CGContextSetRGBFillColor(c, 0.05f, 0.05f, 0.05f, 1); CGContextFillEllipseInRect(c, CGRectMake(cx - r - 3, cy - r - 3, 2 * r + 6, 2 * r + 6));
            CGContextSetRGBFillColor(c, 0.25f, 0.22f, 0.2f, 1); CGContextFillEllipseInRect(c, CGRectMake(cx - r, cy - r, 2 * r, 2 * r));
            CGContextSetRGBFillColor(c, 0.9f, 0.12f, 0.08f, 1);
            for (int i = 0; i < std::min(n, 8); ++i) {
                const CGFloat a0 = M_PI / 2 - i * M_PI / 4, a1 = a0 - M_PI / 4;
                CGContextMoveToPoint(c, cx, cy); CGContextAddArc(c, cx, cy, r, a0, a1, 1); CGContextClosePath(c); CGContextFillPath(c);
            }
            CGContextSetRGBStrokeColor(c, 0.05f, 0.05f, 0.05f, 1); CGContextSetLineWidth(c, 3);
            for (int i = 0; i < 8; ++i) { const CGFloat a = M_PI / 2 - i * M_PI / 4; CGContextMoveToPoint(c, cx, cy); CGContextAddLineToPoint(c, cx + r * cos(a), cy + r * sin(a)); }
            CGContextStrokePath(c);
        };
        auto clock = [&](float x, float y_top, float d) {   // (a stopwatch: white face, black rim, hands at ten to)
            const CGFloat cx = x + d / 2, cy = kH - (y_top + d / 2 + 4), r = d / 2 - 4;
            CGContextSetRGBFillColor(c, 0.05f, 0.05f, 0.05f, 1); CGContextFillRect(c, CGRectMake(cx - 7, cy + r, 14, 12));
            CGContextFillEllipseInRect(c, CGRectMake(cx - r - 4, cy - r - 4, 2 * r + 8, 2 * r + 8));
            CGContextSetRGBFillColor(c, 1, 1, 1, 1); CGContextFillEllipseInRect(c, CGRectMake(cx - r, cy - r, 2 * r, 2 * r));
            CGContextSetRGBStrokeColor(c, 0.85f, 0.1f, 0.08f, 1); CGContextSetLineWidth(c, 5); CGContextSetLineCap(c, kCGLineCapRound);
            CGContextMoveToPoint(c, cx, cy); CGContextAddLineToPoint(c, cx, cy + r * 0.7f);
            CGContextMoveToPoint(c, cx, cy); CGContextAddLineToPoint(c, cx - r * 0.55f, cy + r * 0.25f); CGContextStrokePath(c);
        };
        // the page: a dark board edged in gold
        CGContextSetRGBFillColor(c, 0.03f, 0.04f, 0.09f, 0.96f);
        CGPathRef rr = CGPathCreateWithRoundedRect(box(40, 30, kW - 80, kH - 60), 46, 46, nullptr);
        CGContextAddPath(c, rr); CGContextFillPath(c);
        CGContextSetRGBStrokeColor(c, 1.0f, 0.78f, 0.2f, 1); CGContextSetLineWidth(c, 8);
        CGContextAddPath(c, rr); CGContextStrokePath(c); CGPathRelease(rr);
        // the title: Battle's own picture, HOW TO PLAY in the headings' gold
        fit(g_art.mode[1], 80, 52, 170, 170);
        {   // (made smaller to stay clear of the hint at its right, in the longer languages: i18n)
            const float hw = 52 * 1.6f + text_codes(nullptr, codes_of("Continue"), 0, 0, 0, 52, gold1, gold1, gold1, true) + 40;
            const float room = kW - 90 - hw - 280, tw = text_codes(nullptr, codes_of("HOW  TO  PLAY"), 1, 0, 0, 118, gold1, gold2, dark, true);
            const float tpx = tw > room ? 118 * room / tw : 118;
            text_codes(c, codes_of("HOW  TO  PLAY"), 1, 280, 66 + (118 - tpx) / 2, tpx, gold1, gold2, dark);
        }
        line("VS Battle -- knock the others out", 286, 186, 44, Ink{0.85f, 0.88f, 0.95f});
        hints_right(c, {{0, "Continue"}}, kW - 90, 92, 52);
        // two panels: how to win, the controls
        const float py = 262, ph = 478, lw = 860, rx = 980, rw = 860;
        nine(c, g_art.frame, box(80, py, lw, ph), 110, 46);
        nine(c, g_art.frame, box(rx, py, rw, ph), 110, 46);
        text_codes(c, codes_of("Win the Battle"), 1, 130, py + 40, 58, gold1, gold2, dark);
        text_codes(c, codes_of("Controls"), 1, rx + 50, py + 40, 58, gold1, gold2, dark);
        struct Rule { int icon; const char *a, *b; };   // (icon: 0 a Yoshi head, 1 a full power pie, 2 the launcher, 3 TIME, 4 HURRY)
        static const Rule rules[] = {
            {1, "Hits take power -- none left or a fall", "and you lose a life."},
            {0, "Out of lives? You are out --", "the last one standing wins."},
            {2, "Lose a life and your weapons", "are left where you fell."},
            {3, "At TIME UP the most lives", "then the most power wins."}};
        float y = py + 116;
        for (const Rule &r : rules) {
            if (r.icon == 0 && g_art.head[3].im) fit(Img{yoshi_head_in(0), g_art.head[3].w, g_art.head[3].h}, 116, y - 4, 86, 70);
            else if (r.icon == 1) taken(2, 122, y - 2, 74);
            else if (r.icon == 2) fit(g_item_icon[1], 108, y + 4, 100, 60);
            else clock(122, y - 6, 76);
            line(r.a, 228, y + 2, 38, ink);
            line(r.b, 228, y + 44, 38, ink);
            y += 82;
        }
        struct Ctl { int b; const char *what; };
        static const Ctl ctl[] = {{22, "Move"}, {11, "Jump"}, {13, "Run (hold)"}, {20, "Crouch or ground pound"}, {12, "Change item"}, {10, "Use it"},
                                  {10, "As a shot reaches you: catch or return it"}, {21, "Pause"}};   // (the counters: the tongue catches, a punch sends back)
        y = py + 108;
        for (const Ctl &k : ctl) {
            const float x = rx + 70;
            const float gw = button_glyph(c, k.b, x, y + 1, 40, ink);   // (40: eight lines 41 apart, the circles clear of each other)
            line(k.what, x + std::max(gw, 70.0f) + 24, y + 2, 40, ink);
            y += 41;
        }
        // the items: what each takes, as the power pie shows it
        const float iy = 772, ih = 250;
        nine(c, g_art.frame, box(80, iy, kW - 160, ih), 110, 46);
        text_codes(c, codes_of("What each hit takes"), 1, 130, iy + 26, 50, gold1, gold2, dark);
        struct Item { int kind; const char *name; int seg; };   // (kind: 0 head, 1 head + pound, 2 shell, 3 red shell, 4 Bob-omb, 5 Bill, 6 egg)
        static const Item items[] = {{0, "Punch kick tongue", 1}, {1, "Ground pound", 2}, {2, "Green shell", 2}, {4, "Bob-omb", 2},
                                     {5, "Bullet Bill", 3}, {3, "Red shell", 8}, {7, "Blue shell", 8}, {6, "Egg: what is in it", -1}};   // (the blue shell after the red: the stronger)
        const int n = sizeof items / sizeof items[0];
        const float cw = (kW - 220) / (float)n;
        for (int i = 0; i < n; ++i) {
            const Item &it = items[i];
            const float cx = 110 + cw * i, top = iy + 82;
            const float isz = 88;
            if (it.kind <= 1 && g_art.head[3].im) {
                fit(Img{yoshi_head_in(0), g_art.head[3].w, g_art.head[3].h}, cx + 8, top, isz, isz);
                if (it.kind == 1) {   // (a gold arrow down beside it: the pound)
                    CGContextSetRGBFillColor(c, 1.0f, 0.78f, 0.15f, 1);
                    const float ax = cx + isz + 16, ay = kH - (top + isz * 0.85f);
                    CGContextMoveToPoint(c, ax, ay); CGContextAddLineToPoint(c, ax - 16, ay + 26); CGContextAddLineToPoint(c, ax + 16, ay + 26); CGContextClosePath(c); CGContextFillPath(c);
                    CGContextFillRect(c, CGRectMake(ax - 6, ay + 24, 12, 30));
                }
            } else if (it.kind == 2 || it.kind == 3) fit(shell[it.kind - 2], cx + 8, top, isz * 1.2f, isz);
            else if (it.kind == 4) fit(g_item_icon[0], cx + 8, top, isz * 1.1f, isz);
            else if (it.kind == 5) fit(g_item_icon[1], cx, top + 8, isz * 1.4f, isz * 0.75f);
            else if (it.kind == 7) fit(g_item_icon[2], cx + 8, top, isz * 1.2f, isz);
            else draw_egg(c, box(cx + 22, top, isz * 0.72f, isz));
            const float px2 = cx + isz * 1.25f + 14;   // (the pie: the segments it takes; red shell all, egg what is inside)
            if (it.seg > 0) taken(it.seg, px2, top + 12, 64);
            else text_codes(c, codes_of("?"), 1, px2 + 14, top + 14, 56, gold1, gold2, dark);
            line(it.name, cx + 6, top + 104, 30, ink);
            if (it.seg == 8) text_codes(c, codes_of("All"), 0, px2 + 66, top + 27, 31, ink, ink, ink);   // (smaller: clear of the next one's icon)
            else if (it.seg > 0) text_codes(c, codes_of(std::to_string(it.seg).c_str()), 0, px2 + 72, top + 22, 40, ink, ink, ink);
        }
    });
    return t;
}
// ... and its first-time tips, a line on the player's own part (1 a weapon: change and fire; 2 an egg; 3 weapons dropped)
id<MTLTexture> vs_tip_texture(int kind, id<MTLDevice> dev) {
    static id<MTLTexture> t[4];
    static int gen = -1;
    load_art();
    if (!g_art.fw || kind < 1 || kind > 3) return nil;
    if (gen != g_btn_gen) { gen = g_btn_gen; for (auto &x : t) x = nil; }
    if (t[kind]) return t[kind];
    const Ink white{1, 1, 1};
    const float px = 52, H = 96;
    auto measure = [&](int w1, const char *s1, int w2, const char *s2) {   // (the pill as wide as its line)
        return button_glyph(nullptr, w1, 0, 0, px, white, true) + 14 + text_codes(nullptr, codes_of(s1), 0, 0, 0, px, white, white, white, true) + 60 +
               button_glyph(nullptr, w2, 0, 0, px, white, true) + 14 + text_codes(nullptr, codes_of(s2), 0, 0, 0, px, white, white, white, true);
    };
    const float W = 80 + (kind == 1 ? measure(12, "Change item", 10, "Fire") : kind == 2 ? measure(12, "Pick Eggs", 10, "Throw")
                                    : text_codes(nullptr, codes_of("Your weapons were left where you fell"), 0, 0, 0, px, white, white, white, true));
    t[kind] = small_texture(dev, (int)W, (int)H, ^(CGContextRef c) {
        CGContextSetRGBFillColor(c, 0, 0, 0, 0.65f);
        CGPathRef rr = CGPathCreateWithRoundedRect(CGRectMake(2, 2, W - 4, H - 4), 40, 40, nullptr);
        CGContextAddPath(c, rr); CGContextFillPath(c); CGPathRelease(rr);
        const float y = (float)kH - H + (H - px) / 2;
        float x = 40;
        if (kind == 1) { x = hint(c, 12, "Change item", x, y, px, white) + 60; hint(c, 10, "Fire", x, y, px, white); }
        else if (kind == 2) { x = hint(c, 12, "Pick Eggs", x, y, px, white) + 60; hint(c, 10, "Throw", x, y, px, white); }
        else text_codes(c, codes_of("Your weapons were left where you fell"), 0, x, y, px, white, white, white);
    });
    return t[kind];
}
// ... and an ammo pickup's card (drawn in the world, facing the camera; "a card rather than the same as the ammo
// indicators"): a portrait card -- black edge, a thick border in the weapon's colour (Bob-omb orange, Bullet Bill steel blue),
// a cream face with the icon large and a shine across its top, and "x5" on a dark band along its foot
id<MTLTexture> vs_ammo_texture(int kind, id<MTLDevice> dev) {
    static id<MTLTexture> t[2];
    if (kind < 1 || kind > 2) return nil;
    if (t[kind - 1]) return t[kind - 1];
    load_art();
    if (!g_art.fw) return nil;
    static Img icon[2];
    if (!icon[kind - 1].im) icon[kind - 1] = board_picture(kind == 1 ? "icon_bobomb" : "icon_bill");
    const Img &ic = icon[kind - 1];
    const Ink white{1, 1, 1}, dark{0.16f, 0.09f, 0.02f};
    const int W = 200, H = 270;
    const float br = kind == 1 ? 0.96f : 0.38f, bg = kind == 1 ? 0.55f : 0.52f, bb = kind == 1 ? 0.12f : 0.72f;   // (the border)
    t[kind - 1] = small_texture(dev, W, H, ^(CGContextRef c) {
        auto round = [&](float x, float y, float w, float h, float r) {
            CGPathRef rr = CGPathCreateWithRoundedRect(CGRectMake(x, y, w, h), r, r, nullptr);
            CGContextAddPath(c, rr);
            CGContextFillPath(c);
            CGPathRelease(rr);
        };
        CGContextSetRGBFillColor(c, 0.05f, 0.05f, 0.05f, 1); round(2, 2, W - 4, H - 4, 26);             // (the black edge)
        CGContextSetRGBFillColor(c, br, bg, bb, 1); round(9, 9, W - 18, H - 18, 20);                    // (the border)
        CGContextSetRGBFillColor(c, 1.0f, 0.97f, 0.86f, 1); round(22, 22, W - 44, H - 44, 12);          // (the face)
        if (ic.im) {   // (the icon, as large as the face allows above the band)
            const float fw = W - 64, fh = H - 44 - 70 - 12;
            const float s = std::min(fw / ic.w, fh / ic.h), iw = ic.w * s, ih = ic.h * s;
            CGContextDrawImage(c, CGRectMake((W - iw) / 2, 22 + 66 + (fh - ih) / 2 + 6, iw, ih), ic.im);
        }
        CGContextSetRGBFillColor(c, 0.12f, 0.1f, 0.08f, 0.92f); round(22, 22, W - 44, 64, 10);          // (the band at the foot)
        const float px = 56, tw = text_codes(nullptr, codes_of("x5"), 1, 0, 0, px, white, white, dark, true);
        text_codes(c, codes_of("x5"), 1, (W - tw) / 2, (float)kH - H + (H - 22 - 64) + (64 - px) / 2 + 2, px, Ink{1, 0.86f, 0.2f}, Ink{1, 0.7f, 0.1f}, dark);
        CGContextSetRGBFillColor(c, 1, 1, 1, 0.22f); round(30, H - 70, W - 60, 40, 14);                 // (a shine across the top)
    });
    return t[kind - 1];
}
// VS's Super Star: "SUPER STAR TIME!" across the screen as it appears -- the headings' lettering, gold
id<MTLTexture> vs_super_texture(id<MTLDevice> dev) {
    static id<MTLTexture> t;
    load_art();
    if (!g_art.fw) return nil;
    if (t) return t;
    const char *s = "SUPER STAR TIME!";
    const Ink hi{1.0f, 0.97f, 0.55f}, lo{1.0f, 0.62f, 0.08f}, dark{0.25f, 0.1f, 0.0f};
    const float px = 150, tw = text_codes(nullptr, codes_of(s), 1, 0, 0, px, hi, lo, dark, true);
    const int W = (int)tw + 80, H = 210;
    t = small_texture(dev, W, H, ^(CGContextRef c) {
        text_codes(c, codes_of(s), 1, 40, (float)kH - H + 26, px, hi, lo, dark);
    });
    return t;
}
// VS Battle's countdown: "BATTLE!" in the Super Star's gold lettering (over the game's 3-2-1, in place of GET THE STAR!)
id<MTLTexture> vs_battle_banner_texture(id<MTLDevice> dev) {
    static id<MTLTexture> t;
    load_art();
    if (!g_art.fw) return nil;
    if (t) return t;
    const char *s = "BATTLE!";
    const Ink hi{1.0f, 0.97f, 0.55f}, lo{1.0f, 0.62f, 0.08f}, dark{0.25f, 0.1f, 0.0f};
    const float px = 150, tw = text_codes(nullptr, codes_of(s), 1, 0, 0, px, hi, lo, dark, true);
    const int W = (int)tw + 80, H = 210;
    t = small_texture(dev, W, H, ^(CGContextRef c) {
        text_codes(c, codes_of(s), 1, 40, (float)kH - H + 26, px, hi, lo, dark);
    });
    return t;
}
// VS Battle's time limit: any words or count in the same gold lettering -- the last ten seconds' big numbers, TIME UP!
id<MTLTexture> vs_gold_texture(const char *s, bool red, id<MTLDevice> dev) {
    static std::map<std::string, id<MTLTexture>> cache;
    load_art();
    if (!g_art.fw || !s) return nil;
    const std::string key = std::string(red ? "r" : "g") + s;
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    const Ink hi = red ? Ink{1.0f, 0.62f, 0.5f} : Ink{1.0f, 0.97f, 0.55f}, lo = red ? Ink{0.92f, 0.16f, 0.1f} : Ink{1.0f, 0.62f, 0.08f};
    const Ink dark{0.25f, 0.1f, 0.0f};
    const std::string str(s);
    const float px = 150, tw = text_codes(nullptr, codes_of(str.c_str()), 1, 0, 0, px, hi, lo, dark, true);
    const int W = (int)tw + 80, H = 210;
    id<MTLTexture> t = small_texture(dev, W, H, ^(CGContextRef c) {
        text_codes(c, codes_of(str.c_str()), 1, 40, (float)kH - H + 26, px, hi, lo, dark);
    });
    cache[key] = t;
    return t;
}
// ... and the match clock, M:SS in the outlined lettering on a dark pill (red the last ten seconds)
id<MTLTexture> vs_clock_texture(int secs, id<MTLDevice> dev) {
    static std::map<int, id<MTLTexture>> cache;
    load_art();
    if (!g_art.fw || secs < 0) return nil;
    if (auto it = cache.find(secs); it != cache.end()) return it->second;
    const bool red = secs <= 10;
    const Ink hi = red ? Ink{1.0f, 0.6f, 0.5f} : Ink{1.0f, 1.0f, 1.0f}, lo = red ? Ink{0.92f, 0.16f, 0.1f} : Ink{0.85f, 0.85f, 0.85f};
    const Ink dark{0.1f, 0.06f, 0.02f};
    char buf[16];
    std::snprintf(buf, sizeof buf, "%d:%02d", secs / 60, secs % 60);
    const std::string str(buf);
    const float px = 72, tw = text_codes(nullptr, codes_of(str.c_str()), 1, 0, 0, px, hi, lo, dark, true);
    const int W = (int)tw + 56, H = 96;
    id<MTLTexture> t = small_texture(dev, W, H, ^(CGContextRef c) {
        CGContextSetRGBFillColor(c, 0, 0, 0, 0.5f);
        CGPathRef pth = CGPathCreateWithRoundedRect(CGRectMake(4, 4, W - 8, H - 8), 38, 38, nullptr);
        CGContextAddPath(c, pth);
        CGContextFillPath(c);
        CGPathRelease(pth);
        text_codes(c, codes_of(str.c_str()), 1, 28, (float)kH - H + (H - px) / 2 + 2, px, hi, lo, dark);
    });
    cache[secs] = t;
    return t;
}
id<MTLTexture> vs_wins_texture(int wins, id<MTLDevice> dev) {
    static std::map<int, id<MTLTexture>> cache;
    load_art();
    if (!g_art.fw) return nil;
    if (auto it = cache.find(wins); it != cache.end()) return it->second;
    char sw[64];
    std::snprintf(sw, sizeof sw, i18n::tr(wins == 1 ? "%d Win" : "%d Wins"), wins);
    const std::string s = sw;
    const Ink w{1, 1, 1};
    const float px = 64, tw = text_codes(nullptr, codes_of(s.c_str()), 0, 0, 0, px, w, w, w, true);
    const int W = (int)tw + 56, H = 84;
    id<MTLTexture> t = small_texture(dev, W, H, ^(CGContextRef c) {
        CGContextSetRGBFillColor(c, 0, 0, 0, 0.55f);
        CGContextAddPath(c, CGPathCreateWithRoundedRect(CGRectMake(4, 4, W - 8, H - 8), 32, 32, nullptr));
        CGContextFillPath(c);
        text_codes(c, codes_of(s.c_str()), 0, 28, (float)kH - H + 10, px, w, w, w);
    });
    cache[wins] = t;
    return t;
}
// Split screen VS paused: the whole window dimmed, "Paused" (and by whom) and the two orange buttons
id<MTLTexture> vs_pause_texture(int sel, int by, id<MTLDevice> dev) {
    static id<MTLTexture> t[3][4];
    static int gen = -1;
    load_art();
    if (!g_art.fw || !g_art.bar.im || sel < 0 || sel > 2 || by < 0 || by > 3) return nil;
    if (gen != g_btn_gen) { gen = g_btn_gen; for (auto &r : t) for (auto &x : r) x = nil; }   // (another controller's buttons)
    if (!t[sel][by])
        t[sel][by] = small_texture(dev, kW, kH, ^(CGContextRef c) {
            const Ink white{1, 1, 1}, dark{0.16f, 0.09f, 0.02f};   // (the window dimmed under it: vs_dim_texture)
            text(c, "Paused", 1, kW / 2.0f, 330, 150, white, Ink{0.86f, 0.88f, 0.95f}, dark);
            char who[64];
            std::snprintf(who, sizeof who, i18n::tr("by P%d"), by + 1);
            text(c, who, 0, kW / 2.0f, 500, 64, white, white, white);
            const char *lab[3] = {"Continue", "How to Play", "Quit VS"};   // (the rules and controls here too)
            const float bw = 440, bh = 88, gap = 70, by_ = 640, bx0 = (kW - 3 * bw - 2 * gap) / 2;
            for (int i = 0; i < 3; ++i) {
                const CGRect r = box(bx0 + i * (bw + gap), by_, bw, bh);
                if (i == sel) {
                    CGContextSetRGBFillColor(c, 1, 1, 1, 1);
                    CGContextAddPath(c, CGPathCreateWithRoundedRect(CGRectInset(r, -12, -12), 24, 24, nullptr));
                    CGContextFillPath(c);
                }
                nine(c, g_art.bar, r, 60, 30);
                const float px = 50;
                text(c, lab[i], 1, (float)(r.origin.x + r.size.width / 2), by_ + bh * 0.45f - px * 60 / 64 / 2, px, Ink{1.0f, 0.97f, 0.55f}, Ink{0.95f, 0.75f, 0.1f}, dark);
            }
        });
    return t[sel][by];
}
// The VS time for a player's HUD: TIME over the seconds, in the game's outlined lettering (red the last five)
id<MTLTexture> vs_time_texture(int secs, bool up, id<MTLDevice> dev) {
    static std::map<int, id<MTLTexture>> cache;
    load_art();
    if (!g_art.fw) return nil;
    const int key = up ? 1000 : secs;
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    const Ink dark{0.16f, 0.09f, 0.02f};
    const bool red = !up && secs <= 5;
    const Ink hi = red ? Ink{1.0f, 0.55f, 0.45f} : Ink{1.0f, 0.95f, 0.45f}, lo = red ? Ink{0.9f, 0.15f, 0.1f} : Ink{0.95f, 0.62f, 0.05f};
    const std::string num = up ? std::string("0") : std::to_string(secs);
    const float tw = text_codes(nullptr, codes_of("TIME"), 1, 0, 0, 48, hi, lo, dark, true), nw = text_codes(nullptr, codes_of(num.c_str()), 1, 0, 0, 96, hi, lo, dark, true);
    const int w = (int)std::max(tw, nw) + 24, h = 48 + 96 + 12;
    id<MTLTexture> t = small_texture(dev, w, h, ^(CGContextRef c) {
        text(c, "TIME", 1, w / 2.0f, (float)kH - h, 48, Ink{0.75f, 1.0f, 0.5f}, Ink{0.2f, 0.7f, 0.15f}, dark);
        text(c, num.c_str(), 1, w / 2.0f, (float)kH - h + 50, 96, hi, lo, dark);
    });
    cache[key] = t;
    return t;
}
// A player's placing over their results: 1st gold, 2nd silver, 3rd bronze, Last grey -- the game's outlined lettering
id<MTLTexture> vs_place_texture(int rank, bool last, bool draw, id<MTLDevice> dev) {
    static id<MTLTexture> t[6];
    load_art();
    if (!g_art.fw || rank < 0 || rank > 3) return nil;
    const int slot = draw ? 5 : last ? 4 : rank;
    if (!t[slot]) {
        static const char *names[6] = {"1st", "2nd", "3rd", "4th", "Last", "Draw"};
        static const Ink hi[6] = {{1.0f, 0.95f, 0.45f}, {0.97f, 0.97f, 1.0f}, {1.0f, 0.8f, 0.55f}, {0.85f, 0.85f, 0.85f}, {0.85f, 0.85f, 0.85f}, {0.8f, 0.92f, 1.0f}};
        static const Ink lo[6] = {{0.95f, 0.62f, 0.05f}, {0.62f, 0.66f, 0.75f}, {0.75f, 0.42f, 0.2f}, {0.55f, 0.55f, 0.55f}, {0.55f, 0.55f, 0.55f}, {0.35f, 0.6f, 0.95f}};
        const Ink dark{0.16f, 0.09f, 0.02f};
        const char *nm = names[slot];
        const float px = 96, w0 = text_codes(nullptr, codes_of(nm), 1, 0, 0, px, hi[slot], lo[slot], dark, true);
        const int w = (int)w0 + 24, h = 112;
        const Ink a = hi[slot], b = lo[slot];
        t[slot] = small_texture(dev, w, h, ^(CGContextRef c) { text_codes(c, codes_of(nm), 1, 12, (float)kH - h + 8, px, a, b, dark); });
    }
    return t[slot];
}
// A player's results over their Yoshi: the game's star and coin glyphs, the counts in its outlined digits, on a dark pill
id<MTLTexture> vs_score_texture(int stars, int coins, id<MTLDevice> dev) {
    static std::map<int, id<MTLTexture>> cache;
    load_art();
    if (!g_art.fw) return nil;
    const int key = stars << 16 | coins;
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    const Ink white{1, 1, 1}, dark{0.16f, 0.09f, 0.02f}, gold{1.0f, 0.84f, 0.15f};
    const std::string sn = std::to_string(stars), cn = std::to_string(coins);
    const float px = 72, sp = 10, gap = 34;
    const float w0 = text_codes(nullptr, {0xF0}, 0, 0, 0, px, gold, gold, gold, true), w1 = text_codes(nullptr, codes_of(sn.c_str()), 1, 0, 0, px, white, white, dark, true);
    const float w2 = text_codes(nullptr, {0xEE}, 0, 0, 0, px, gold, gold, gold, true), w3 = text_codes(nullptr, codes_of(cn.c_str()), 1, 0, 0, px, white, white, dark, true);
    const int w = (int)(w0 + sp + w1 + gap + w2 + sp + w3 + 60), h = 104;
    id<MTLTexture> t = small_texture(dev, w, h, ^(CGContextRef c) {
        CGContextSetRGBFillColor(c, 0, 0, 0, 0.55f);
        CGContextAddPath(c, CGPathCreateWithRoundedRect(CGRectMake(4, 4, w - 8, h - 8), 40, 40, nullptr));
        CGContextFillPath(c);
        const float y = (float)kH - h + 16;
        float x = 30;
        x += text_codes(c, {0xF0}, 0, x, y, px, gold, gold, gold) + sp;
        x += text_codes(c, codes_of(sn.c_str()), 1, x, y, px, white, Ink{0.88f, 0.88f, 0.9f}, dark) + gap;
        x += text_codes(c, {0xEE}, 0, x, y, px, gold, gold, gold) + sp;
        text_codes(c, codes_of(cn.c_str()), 1, x, y, px, white, Ink{0.88f, 0.88f, 0.9f}, dark);
    });
    cache[key] = t;
    return t;
}
id<MTLTexture> vs_course_arrow_texture(bool right, id<MTLDevice> dev) {
    static id<MTLTexture> t[2];
    if (!t[right]) {
        const int w = 120, h = 160;
        t[right] = small_texture(dev, w, h, ^(CGContextRef c) {
            CGMutablePathRef p = CGPathCreateMutable();
            const float x0 = right ? 18 : w - 18, x1 = right ? w - 14 : 14;
            CGPathMoveToPoint(p, nullptr, x0, 14);
            CGPathAddLineToPoint(p, nullptr, x1, h / 2.0f);
            CGPathAddLineToPoint(p, nullptr, x0, h - 14);
            CGPathCloseSubpath(p);
            CGContextSetLineJoin(c, kCGLineJoinRound);
            CGContextAddPath(c, p);
            CGContextSetRGBStrokeColor(c, 0.16f, 0.09f, 0.02f, 1);
            CGContextSetLineWidth(c, 18);
            CGContextStrokePath(c);
            CGContextAddPath(c, p);
            CGContextSetRGBFillColor(c, 1.0f, 0.83f, 0.18f, 1);
            CGContextFillPath(c);
            CGPathRelease(p);
        });
    }
    return t[right];
}
// The VS screens' hints along the foot, as the board's and the colour page's: 0 the course select on the hall
// (Course, Select), 1 the split screen's pause (Choose, Continue, Select) -- 16:9 the board's size, clear above
// the strip; the connected controller's buttons
id<MTLTexture> vs_hints_texture(int which, id<MTLDevice> dev) {
    static id<MTLTexture> t[2];
    static int gen = -1;
    load_art();
    if (!g_art.fw || which < 0 || which > 1) return nil;
    if (gen != g_btn_gen) { gen = g_btn_gen; t[0] = t[1] = nil; }
    if (!t[which])
        t[which] = small_texture(dev, kW, kH, ^(CGContextRef c) {
            CGContextSetRGBFillColor(c, 0, 0, 0, 0.82f);
            CGContextFillRect(c, box(0, kH - 80, kW, 80));
            if (which == 0) hints_right(c, {{2, "Course"}, {0, "Select"}});
            else hints_right(c, {{2, "Choose"}, {1, "Continue"}, {0, "Select"}});
        });
    return t[which];
}
// a plain dimming (black, 55%), to stretch over the window under the pause
id<MTLTexture> vs_dim_texture(id<MTLDevice> dev) {
    static id<MTLTexture> t;
    if (!t) t = small_texture(dev, 4, 4, ^(CGContextRef c) { CGContextSetRGBFillColor(c, 0, 0, 0, 0.55f); CGContextFillRect(c, CGRectMake(0, 0, 4, 4)); });
    return t;
}
id<MTLTexture> vs_choice_tag_texture(int pad, id<MTLDevice> dev) {
    load_art();
    if (pad < 0 || pad >= 4 || !g_art.ok) return nil;
    Tag &t = g_tag[pad];
    const int w = kTagW, h = kTagH;
    if (!t.tex) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:w height:h mipmapped:NO];
        t.tex = [dev newTextureWithDescriptor:d];
    }
    if (t.state != tag_state(pad)) {
        std::vector<uint32_t> px((size_t)w * h, 0);
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGContextRef ctx = CGBitmapContextCreate(px.data(), w, h, 8, w * 4, cs, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
        CGColorSpaceRelease(cs);
        draw_tag(ctx, pad, w, h);
        CGContextRelease(ctx);
        [t.tex replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:px.data() bytesPerRow:w * 4];
        t.state = tag_state(pad);
    }
    return t.tex;
}
// The hint bar's strip for a page (vs_pictures.h: kinds), kW x 80 (the board's foot, at its scale): the hints right-
// aligned; the colour page's who-is-still-choosing on the left. Clear behind: the renderer lays its band first
id<MTLTexture> vs_hint_bar_texture(int kind, id<MTLDevice> dev) {
    static std::map<std::string, id<MTLTexture>> cache;
    static int gen = -1;
    load_art();
    if (!g_art.fw) return nil;
    if (gen != g_btn_gen) { gen = g_btn_gen; cache.clear(); }
    std::string left;
    if (kind == 11 || kind == 13) {
        for (int p = 0; p < g_players; ++p) if ((kind == 13 ? g_ch_lock[p] : g_lock[p]) < 0) left += std::string(" P") + char('1' + p);
        left = left.empty() ? std::string("Ready!") : i18n::tr("Still choosing:") + left;
    }
    const std::string key = std::to_string(kind) + "|" + left;
    if (id<MTLTexture> t = cache[key]) return t;
    if (cache.size() > 64) cache.clear();
    const std::string lft = left;
    id<MTLTexture> t = small_texture(dev, kW, 80, ^(CGContextRef c) {
        // (the board's coordinates work as they are: its foot, kH - 80 .. kH, is this context's 0 .. 80)
        const Ink white{1, 1, 1};
        if (!lft.empty()) text_codes(c, codes_of(lft.c_str()), 0, 60, kH - 66, 52, white, white, white);
        switch (kind) {
        case 1: hints_right(c, {{2, "Choose"}, {0, "Select"}}); break;                       // the title menu
        case 3: hints_right(c, {{2, "Choose"}, {1, "Back"}, {0, "Select"}}); break;          // the file select
        case 4: hints_right(c, {{2, "Star"}, {0, "Select"}}); break;                         // the star select (no Back: the DS
                                                                                             // has none -- A, B, Select and Start all pick the star, IsButtonInputValid's 0xf)
        case 5: case 6: hints_right(c, {{2, "Choose"}, {1, "Continue"}, {0, "Select"}}); break;   // the pause, Quit's prompt
        case 7: hints_right(c, {{2, "Choose"}, {0, "Select"}}); break;                       // the course-clear prompt
        case 8: hints_right(c, {{3, "Choose"}, {0, "Select"}}); break;                       // game over, save
        case 10: hints_right(c, {{1, "Back"}, {0, "Select"}}); break;                        // VS: how many
        case 11: hints_right(c, {{2, "Colour"}, {1, "Unlock"}, {0, "Lock in"}}); break;      // VS: the colours
        case 13: hints_right(c, {{2, "Character"}, {3, "Yoshi colour"}, {1, "Unlock"}, {0, "Lock in"}}); break;   // the adventure: the characters
        case 12: hints_right(c, {{2, "Course"}, {0, "Select"}}); break;                      // VS: the course
        case 15: hints_right(c, {{2, "Mode"}, {1, "Back"}, {0, "Select"}}); break;           // VS: the mode
        case 14: hints_right(c, {{2, "Choose"}, {1, "Quit VS"}, {0, "Select"}}); break;      // VS: the end -- Play Again / Quit VS (we need to make these standard)
        case 16: hints_right(c, {{2, "Game"}, {3, "Character"}, {25, "Page"}, {1, "Back"}, {0, "Select"}}); break;   // the minigame select
        case 17: hints_right(c, {{0, "Continue"}}); break;                                   // a pause where the course can't be left
        default: break;
        }
    });
    cache[key] = t;
    return t;
}
id<MTLTexture> vs_choice_texture(id<MTLDevice> dev) {
    if (!g_open) return nil;
    if (g_dirty || !g_tex) redraw(dev);
    return g_tex;
}

// A minigame's pause in Touchless mode or on one screen: the pad's controls beside the DS's rules. band: 0 point and
// touch, 1 a slingshot, 2 curling's flick, 3 the snowball's push, 4 Pinball's spring (mgBand: A held is the finger),
// 5 a game of picking things (the D-pad's cursor and A), 6 Bob-omb sorting (picked, then carried). The keyboard: the
// mouse touches as it always did. mg_controls_width() x kH
id<MTLTexture> mg_controls_texture(int band, id<MTLDevice> dev) {
    static id<MTLTexture> t[12][2];
    static int gen = -1;
    load_art();
    if (!g_art.fw || band < 0 || band > 11) return nil;
    if (gen != g_btn_gen) { gen = g_btn_gen; for (auto &b : t) b[0] = b[1] = nil; }
    const int kb = g_keyboard_hints ? 1 : 0;
    if (t[band][kb]) return t[band][kb];
    t[band][kb] = small_texture(dev, mg_controls_width(), kH, ^(CGContextRef c) {
        const float W = mg_controls_width();
        const Ink dark{0.16f, 0.09f, 0.02f}, ink{0.22f, 0.14f, 0.05f}, gold1{1.0f, 0.86f, 0.2f}, gold2{1.0f, 0.62f, 0.08f};
        CGContextSetRGBFillColor(c, 0.03f, 0.04f, 0.09f, 0.96f);   // (the VS How to Play's board: dark, edged in gold)
        CGPathRef rr = CGPathCreateWithRoundedRect(box(8, 8, W - 16, kH - 16), 40, 40, nullptr);
        CGContextAddPath(c, rr); CGContextFillPath(c);
        CGContextSetRGBStrokeColor(c, 1.0f, 0.78f, 0.2f, 1); CGContextSetLineWidth(c, 8);
        CGContextAddPath(c, rr); CGContextStrokePath(c); CGPathRelease(rr);
        const char *title = kb ? "Controls" : "Pad controls";
        const float tw0 = text_codes(nullptr, codes_of(title), 1, 0, 0, 80, gold1, gold2, dark, true);
        const float tpx = tw0 > W - 70 ? 80 * (W - 70) / tw0 : 80, tw = tw0 * tpx / 80;   // (narrowed to the panel: i18n)
        text_codes(c, codes_of(title), 1, (W - tw) / 2, 30 + (80 - tpx) / 2, tpx, gold1, gold2, dark);
        const float px = 48;
        // a row: its glyph (a key cap's name, or button_glyph's which), then one or two lines
        struct Row { const char *cap; int which; const char *a, *b; };
        auto rows = [&](const std::vector<Row> &rs, float x, float y, float tx) {
            for (const Row &r : rs) {
                if (r.cap) key_cap(c, r.cap, 0, x, y, px, ink, false);
                else button_glyph(c, r.which, x, y, px, ink);
                text_codes(c, codes_of(r.a), 0, tx, y + 2, px, ink, ink, ink);
                if (r.b) text_codes(c, codes_of(r.b), 0, tx, y + 56, px, ink, ink, ink);
                y += r.b ? 124 : 68;
            }
        };
        // in the game
        const float py = 132, ph = 580;
        nine(c, g_art.frame, box(30, py, W - 60, ph), 110, 46);
        text_codes(c, codes_of("In the game"), 1, 66, py + 26, 50, gold1, gold2, dark);
        std::vector<Row> play;
        if (kb) {
            switch (band) {
            case 1: play = {{"Mouse", -1, "Drag the slingshot", "back -- let go: fire!"}}; break;
            case 2: play = {{"Mouse", -1, "Drag the stone back", "then flick it ahead"}}; break;
            case 3: play = {{"Mouse", -1, "Drag up: roll it on", "sideways: steer"}}; break;
            case 4: play = {{"Mouse", -1, "Drag the spring down", "-- let go: shoot!"}}; break;
            case 5: play = {{nullptr, 4, "Choose", nullptr}, {"X", -1, "Touch it", nullptr}, {"Mouse", -1, "Or click it", nullptr}}; break;
            case 6:
                play = {{nullptr, 4, "Choose a Bob-omb", nullptr}, {"X", -1, "Pick it up", nullptr},
                        {nullptr, 2, "Left or Right: carry", "it to that pen"}, {"Mouse", -1, "Or drag it", nullptr}};
                break;
            case 7:
                play = {{"X", -1, "Bounce the Mario", "that glows"}, {nullptr, 2, "Hold Left or Right:", "he goes that way"},
                        {"Z", -1, "The next Mario", nullptr}};
                break;
            case 8: case 9:   // (game_rt.cpp mg_pad: Mario's Slides' rung; 9 the GO! entry)
                play = {{nullptr, 2, "The gap", nullptr}, {nullptr, 3, "Its height", nullptr},
                        {"X", -1, "Draw it -- hold to", "tilt with Up or Down"}};
                play.push_back(band == 8 ? Row{"W", -1, "Hold: slide faster", nullptr} : Row{nullptr, 3, "Down at foot: GO!", nullptr});
                break;
            case 11:   // (game_rt.cpp mg_pad: the Trampoline games, the Bounce games' way)
                play = {{"X", -1, "A trampoline under", "the Mario that glows"}, {nullptr, 2, "Hold Left or Right:", "he goes that way"},
                        {"Z", -1, "The next Mario", nullptr}};
                break;
            case 10:   // (game_rt.cpp mg_pad: Hide and Boo Seek's torch)
                play = {{nullptr, 4, "Move the torch", nullptr}, {"X", -1, "Hold: rub as it moves", nullptr}, {"Mouse", -1, "Or drag to rub", nullptr}};
                break;
            default: play = {{"Mouse", -1, "Click: touch", nullptr}, {"Mouse", -1, "Hold and move:", "drag or draw a line"}}; break;
            }
            play.push_back({nullptr, 0, "Pause", nullptr});
        } else {
            switch (band) {
            case 1:
                play = {{nullptr, 10, "Hold: grab it", nullptr}, {"Stick", -1, "Pull back to aim --", "further pulls harder"},
                        {nullptr, 10, "Let go: fire!", nullptr}};
                break;
            case 2:
                play = {{nullptr, 10, "Hold: grab the stone", nullptr}, {"Stick", -1, "Pull back to aim --", "further throws faster"},
                        {nullptr, 10, "Let go: slide!", nullptr}};
                break;
            case 3:   // (mgBand: a tap is a rub)
                play = {{nullptr, 10, "Tap: roll it on --", "quicker taps: faster"}, {"Stick", -1, "Which way: sideways", "steers -- down brakes"},
                        {nullptr, 4, "Or the D-pad", nullptr}};
                break;
            case 4:
                play = {{nullptr, 10, "Hold: grab the spring", nullptr}, {"Stick", -1, "Pull down --", "further shoots harder"},
                        {nullptr, 10, "Let go: shoot!", nullptr}};
                break;
            case 5:
                play = {{nullptr, 4, "Choose", nullptr}, {nullptr, 10, "Touch it", nullptr},
                        {"Stick", -1, "Or move the pointer:", "R2 touches there"}};
                break;
            case 6:
                play = {{nullptr, 4, "Choose a Bob-omb", nullptr}, {nullptr, 10, "Pick it up", nullptr},
                        {nullptr, 2, "Left or Right: carry", "it to that pen"}};
                break;
            case 7:   // (game_rt.cpp mg_pad: the lowest Mario falling, B the next one up)
                play = {{nullptr, 10, "Bounce the Mario", "that glows"}, {"Stick", -1, "Lean: he goes that way", "(none: straight up)"},
                        {nullptr, 2, "Or Left or Right", nullptr}, {nullptr, 11, "The next Mario", nullptr}};
                break;
            case 8: case 9:
                play = {{nullptr, 2, "The gap", nullptr}, {nullptr, 3, "Its height", "(or the stick)"},
                        {nullptr, 10, "Draw it -- hold to", "tilt with Up or Down"}};
                play.push_back(band == 8 ? Row{nullptr, 20, "Hold: slide faster", nullptr} : Row{nullptr, 3, "Down at foot: GO!", nullptr});
                break;
            case 11:
                play = {{nullptr, 10, "A trampoline under", "the Mario that glows"}, {"Stick", -1, "Lean: he goes that way", "(none: straight up)"},
                        {nullptr, 2, "Or Left or Right", nullptr}, {nullptr, 11, "The next Mario", nullptr}};
                break;
            case 10:
                play = {{"Stick", -1, "Move the torch", "(either stick)"}, {nullptr, 4, "Or the D-pad", nullptr},
                        {nullptr, 10, "Hold: rub as it moves", nullptr}};
                break;
            default:
                play = {{"Stick", -1, "Move the pointer", "(either stick)"}, {"R2", -1, "Touch", nullptr},
                        {"R2", -1, "Hold it and move:", "drag or draw a line"}, {"L2", -1, "Pointer to the middle", nullptr}};
                break;
            }
            play.push_back({"Start", -1, "Pause", nullptr});
        }
        rows(play, 66, py + 100, 236);
        // the menus: the pause, its options, the results, Play Again
        const float my = py + ph + 18, mh = kH - 24 - my;
        nine(c, g_art.frame, box(30, my, W - 60, mh), 110, 46);
        text_codes(c, codes_of("Menus"), 1, 66, my + 22, 50, gold1, gold2, dark);
        rows({{nullptr, 3, "Choose", nullptr}, {nullptr, kb ? 0 : 10, "Select -- and on", nullptr}, {nullptr, kb ? 1 : 11, "Back", nullptr}}, 66, my + 86, 236);
    });
    return t[band][kb];
}
int mg_controls_width() { return 720; }
// A minigame's rules prompt in Touchless mode (game_rt.cpp sm64ds_mg_prompt): where the DS showed A RULES -- A is the
// cursor's there -- the pause's button, as the DS's: a red pill edged dark with the key's name in white, then RULES in
// the game's lettering. Start on a pad, Return on the keyboard
id<MTLTexture> mg_rules_texture(id<MTLDevice> dev) {
    static id<MTLTexture> t[2];
    static int gen = -1;
    load_art();
    if (!g_art.fw) return nil;
    if (gen != g_btn_gen) { gen = g_btn_gen; t[0] = t[1] = nil; }
    const int kb = g_keyboard_hints ? 1 : 0;
    if (t[kb]) return t[kb];
    const char *key = kb ? "Return" : "Start";
    const Ink white{1, 1, 1}, dark{0.16f, 0.09f, 0.02f}, gold1{1.0f, 0.97f, 0.55f}, gold2{0.95f, 0.72f, 0.1f};
    const float kpx = 44, rpx = 72;
    const float kw = text_codes(nullptr, codes_of(key), 0, 0, 0, kpx, white, white, white, true);
    const float rw = text_codes(nullptr, codes_of("RULES"), 1, 0, 0, rpx, gold1, gold2, dark, true);
    const float pw = kw + 44, ph = 70, gap = 14;
    const int w = (int)std::ceil(8 + pw + gap + rw + 8), h = 96;
    t[kb] = small_texture(dev, w, h, ^(CGContextRef c) {
        CGPathRef r = CGPathCreateWithRoundedRect(CGRectMake(8, (h - ph) / 2, pw, ph), ph / 2, ph / 2, nullptr);
        CGContextSetRGBFillColor(c, 0.86f, 0.1f, 0.08f, 1);
        CGContextAddPath(c, r); CGContextFillPath(c);
        CGContextSetRGBStrokeColor(c, dark.r, dark.g, dark.b, 1); CGContextSetLineWidth(c, 7);
        CGContextAddPath(c, r); CGContextStrokePath(c); CGPathRelease(r);
        text_codes(c, codes_of(key), 0, 8 + (pw - kw) / 2, (float)kH - h + (h - kpx) / 2, kpx, white, white, white);
        text_codes(c, codes_of("RULES"), 1, 8 + pw + gap, (float)kH - h + (h - rpx) / 2 - 2, rpx, gold1, gold2, dark);
    });
    return t[kb];
}
// Touchless: the confirm button where the DS showed its touch-the-screen picture (game_rt.cpp sm64ds_mg_press) --
// the controller's own confirm button (Return on the keyboard) in white, edged dark so it reads on any backdrop;
// pressed: a little smaller and lower, as the DS's picture flashes
id<MTLTexture> mg_press_texture(bool pressed, id<MTLDevice> dev) {
    static id<MTLTexture> t[2][2];
    static int gen = -1;
    load_art();
    if (!g_art.fw) return nil;
    if (gen != g_btn_gen) { gen = g_btn_gen; t[0][0] = t[0][1] = t[1][0] = t[1][1] = nil; }
    const int kb = g_keyboard_hints ? 1 : 0;
    if (t[kb][pressed]) return t[kb][pressed];
    const Ink white{1, 1, 1}, dark{0.06f, 0.05f, 0.08f};
    const float px0 = 112, px = pressed ? px0 * 0.88f : px0, edge = 7;
    const float gw0 = button_glyph(nullptr, 0, 0, 0, px0, white, true);
    const int w = (int)std::ceil(gw0 + 2 * edge + 8), h = (int)std::ceil(px0 + 2 * edge + 8);
    t[kb][pressed] = small_texture(dev, w, h, ^(CGContextRef c) {
        const float gw = button_glyph(nullptr, 0, 0, 0, px, white, true);
        const float x = (w - gw) / 2, top = (float)kH - h + (h - px) / 2 + (pressed ? px0 * 0.07f : 0);
        for (int k = 0; k < 16; ++k) {   // (the dark edge: the glyph laid round in a ring)
            const float a = k * 3.14159265f / 8;
            button_glyph(c, 0, x + edge * std::cos(a), top + edge * std::sin(a), px, dark);
        }
        button_glyph(c, 0, x, top, px, pressed ? Ink{0.86f, 0.86f, 0.86f} : white);
    });
    return t[kb][pressed];
}
// The minigame menus' D-pad cursor: the VS boards' pick -- a white rounded halo hugging the button (one look across
// the menus) -- here as a ring of `band` pixels round a w x h button (the game draws the button, so the halo goes
// round it rather than behind), edged dark outside so it shows on the select's pale backdrop. The texture is the
// button grown by band + edge each side Curling's pull ("a circle with a dotted tether to the shell ... the circle
// moves depending on where the analogue stick is pointed and only shows up when A is pressed down"): a d px disc
// (ring > 0: a ring that wide), in the halo's white edged dark, edge px of it
id<MTLTexture> mg_dot_texture(int d, int ring, int edge, id<MTLDevice> dev) {
    static std::map<uint64_t, id<MTLTexture>> cache;
    const uint64_t key = (uint64_t)d | (uint64_t)ring << 16 | (uint64_t)edge << 32;
    if (id<MTLTexture> t = cache[key]) return t;
    const int n = d + 2 * edge + 2;
    id<MTLTexture> t = small_texture(dev, n, n, ^(CGContextRef c) {
        const float m = n / 2.0f, r = d / 2.0f;
        auto disc = [&](float out, float in, CGFloat g, CGFloat a) {
            CGMutablePathRef p = CGPathCreateMutable();
            CGPathAddEllipseInRect(p, nullptr, CGRectMake(m - out, m - out, 2 * out, 2 * out));
            if (in > 0) CGPathAddEllipseInRect(p, nullptr, CGRectMake(m - in, m - in, 2 * in, 2 * in));
            CGContextAddPath(c, p);
            CGContextSetRGBFillColor(c, g, g * 0.6f, 0, a);
            if (g > 0.5f) CGContextSetRGBFillColor(c, 1, 1, 1, a);
            CGContextEOFillPath(c);
            CGPathRelease(p);
        };
        disc(r + edge, ring > 0 ? std::max(0.0f, r - ring - edge) : 0.0f, 0.08f, 0.8f);   // the dark edge
        disc(r, ring > 0 ? r - ring : 0.0f, 1, 1);                                          // the white
    });
    cache[key] = t;
    return t;
}
// Mario's Slides' rung to come: a see-through line (the game's rungs' white, edged dark like the halo; red where the
// game would refuse it) from (x0, y0) to (x1, y1) in a w x h texture, thick px wide -- drawn as one, so its
// see-through is even
id<MTLTexture> mg_rung_texture(int w, int h, int x0, int y0, int x1, int y1, int thick, int edge, bool refused, id<MTLDevice> dev) {
    static std::map<std::vector<int>, id<MTLTexture>> cache;
    const std::vector<int> key = {w, h, x0, y0, x1, y1, thick, edge, refused};
    if (id<MTLTexture> t = cache[key]) return t;
    if (cache.size() > 48) cache.clear();
    id<MTLTexture> t = small_texture(dev, w, h, ^(CGContextRef c) {
        CGContextSetAlpha(c, 0.62f);
        CGContextBeginTransparencyLayer(c, nullptr);
        CGContextSetLineCap(c, kCGLineCapRound);
        auto line = [&](float wd, CGFloat r, CGFloat g, CGFloat b, CGFloat a) {
            CGContextSetRGBStrokeColor(c, r, g, b, a);
            CGContextSetLineWidth(c, wd);
            CGContextMoveToPoint(c, x0, h - y0); CGContextAddLineToPoint(c, x1, h - y1);
            CGContextStrokePath(c);
        };
        line(thick + 2.0f * edge, 0.08f, 0.05f, 0.0f, 0.8f);   // the dark edge
        if (refused) line(thick, 1.0f, 0.25f, 0.2f, 1);
        else line(thick, 1, 1, 1, 1);
        CGContextEndTransparencyLayer(c);
    });
    cache[key] = t;
    return t;
}
// The minigames' cursor round a thing's own outline: bits the thing's pixels (game_rt.cpp mg_trace: w x h dots, a
// bit each), drawn s screen pixels a dot. The halo's white band, dark edge and glow lie at their distance out from
// the outline -- the DS's steps smoothed first (each pixel's coverage read between the dots), so the line runs
// round, not in stairs
id<MTLTexture> mg_outline_texture(const uint8_t *bits, int w, int h, float s, float band, float edge, float glow, id<MTLDevice> dev,
                                  id<MTLTexture> *glow_out, float smooth, float grow) {
    static uint64_t last_key;
    static id<MTLTexture> last, last_glow;
    uint64_t key = 1469598103934665603ull;
    auto mix = [&](uint64_t v) { key = (key ^ v) * 1099511628211ull; };
    mix((uint64_t)w | (uint64_t)h << 16); mix((uint64_t)std::lround(s * 64)); mix((uint64_t)std::lround(band * 64)); mix((uint64_t)std::lround(glow * 64));
    for (int i = 0; i < (w * h + 7) / 8; ++i) mix(bits[i]);
    mix((uint64_t)std::lround(smooth * 64)); mix((uint64_t)std::lround(grow * 64));
    if (last && key == last_key && (!glow_out || last_glow)) { if (glow_out) *glow_out = last_glow; return last; }
    const int ow = std::max(1, (int)std::lround(w * s)), oh = std::max(1, (int)std::lround(h * s));
    auto bit = [&](int x, int y) -> float {
        if (x < 0 || y < 0 || x >= w || y >= h) return 0;
        const int i = y * w + x;
        return (bits[i >> 3] >> (i & 7)) & 1;
    };
    // smooth: the bits blurred (a Gaussian, smooth dots across) -- the DS's one-dot steps read as the curve they stand
    // for; straight edges stay where they are (half way), corners round a little
    std::vector<float> cov;
    if (smooth > 0) {
        const int R = std::max(1, (int)std::ceil(smooth * 2.5f));
        std::vector<float> k(2 * R + 1);
        float ks = 0;
        for (int i = -R; i <= R; ++i) ks += k[i + R] = std::exp(-0.5f * i * i / (smooth * smooth));
        for (float &v : k) v /= ks;
        std::vector<float> tmp((size_t)w * h);
        cov.assign((size_t)w * h, 0);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) { float a = 0; for (int i = -R; i <= R; ++i) a += k[i + R] * bit(x + i, y); tmp[(size_t)y * w + x] = a; }
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                float a = 0;
                for (int i = -R; i <= R; ++i) if (y + i >= 0 && y + i < h) a += k[i + R] * tmp[(size_t)(y + i) * w + x];
                cov[(size_t)y * w + x] = a;
            }
    }
    // (the level read as inside: half way, or past it by grow -- a blurred edge's level grow bits out)
    const float thr = smooth > 0 && grow > 0 ? 0.5f * std::erfc(grow / (smooth * 1.41421356f)) : 0.5f;
    auto at = [&](int x, int y) -> float {
        if (cov.empty()) return bit(x, y);
        if (x < 0 || y < 0 || x >= w || y >= h) return 0;
        return cov[(size_t)y * w + x];
    };
    // inside: the dots read between, as a picture scaled smooth would show them
    constexpr float INF = 1e20f;
    std::vector<float> f((size_t)ow * oh);
    for (int py = 0; py < oh; ++py)
        for (int px = 0; px < ow; ++px) {
            const float u = (px + 0.5f) / s - 0.5f, v = (py + 0.5f) / s - 0.5f;
            const int x = (int)std::floor(u), y = (int)std::floor(v);
            const float fx = u - x, fy = v - y;
            const float c = (at(x, y) * (1 - fx) + at(x + 1, y) * fx) * (1 - fy) + (at(x, y + 1) * (1 - fx) + at(x + 1, y + 1) * fx) * fy;
            f[(size_t)py * ow + px] = c >= thr ? 0 : INF;
        }
    // each pixel's distance to the nearest inside one: the squared distance transform, down the columns then along
    // the rows (Felzenszwalb and Huttenlocher)
    auto pass = [](float *g, int n, int stride, std::vector<double> &d, std::vector<int> &vv, std::vector<double> &z) {
        int k = 0;
        vv[0] = 0; z[0] = -1e30; z[1] = 1e30;
        for (int q = 1; q < n; ++q) {
            const double fq = g[q * stride] + (double)q * q;
            double sx = (fq - (g[vv[k] * stride] + (double)vv[k] * vv[k])) / (2.0 * (q - vv[k]));
            while (sx <= z[k]) { --k; sx = (fq - (g[vv[k] * stride] + (double)vv[k] * vv[k])) / (2.0 * (q - vv[k])); }
            ++k; vv[k] = q; z[k] = sx; z[k + 1] = 1e30;
        }
        k = 0;
        for (int q = 0; q < n; ++q) {
            while (z[k + 1] < q) ++k;
            d[q] = (double)(q - vv[k]) * (q - vv[k]) + g[vv[k] * stride];
        }
        for (int q = 0; q < n; ++q) g[q * stride] = (float)std::min(d[q], (double)INF);
    };
    {
        const int n = std::max(ow, oh);
        std::vector<double> d(n); std::vector<int> vv(n); std::vector<double> z(n + 1);
        for (int x = 0; x < ow; ++x) pass(&f[x], oh, ow, d, vv, z);
        for (int y = 0; y < oh; ++y) pass(&f[(size_t)y * ow], ow, 1, d, vv, z);
    }
    std::vector<uint32_t> px((size_t)ow * oh, 0), gpx((size_t)ow * oh, 0);
    const float b1 = band, e1 = band + edge;
    for (size_t i = 0; i < px.size(); ++i) {
        if (f[i] >= INF) continue;
        const float d = std::sqrt(f[i]) - 0.5f;   // (from the outline: a pixel's middle half a pixel past the last inside one)
        if (d <= -0.5f) continue;
        float r, g, b, a;
        if (d <= b1) {   // the white band, its inner edge eased into the thing
            r = g = b = 1; a = std::clamp(d + 0.5f, 0.0f, 1.0f);
        } else if (d <= e1 + 0.5f) {   // the dark edge, eased in from the white
            const float t = std::clamp(d - b1, 0.0f, 1.0f);
            r = 1 + (0.08f - 1) * t; g = 1 + (0.05f - 1) * t; b = 1 - t; a = 1 + (0.8f - 1) * t;
        } else {   // the glow past it, warm white, fading out
            const float x = (d - e1 - 0.5f) / std::max(1.0f, glow);
            const float ga = 0.6f * std::exp(-4.0f * x * x) * (x < 1.4f ? 1.0f : 0.0f);
            const float t = std::clamp(d - e1 - 0.5f, 0.0f, 1.0f);   // (from the dark edge into it)
            r = 0.08f + (1.0f - 0.08f) * t; g = 0.05f + (0.97f - 0.05f) * t; b = 0.86f * t; a = 0.8f + (ga - 0.8f) * t;
            const float A = ga * t;   // (the glow alone: warm white, from nothing at the dark edge)
            gpx[i] = (uint32_t)std::lround(A * 255) << 24 | (uint32_t)std::lround(A * 255) << 16 | (uint32_t)std::lround(0.97f * A * 255) << 8 |
                     (uint32_t)std::lround(0.86f * A * 255);
        }
        auto q = [](float v) { return (uint32_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255); };
        px[i] = q(a) << 24 | q(r * a) << 16 | q(g * a) << 8 | q(b * a);   // (BGRA, premultiplied)
    }
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:ow height:oh mipmapped:NO];
    id<MTLTexture> t = [dev newTextureWithDescriptor:td];
    [t replaceRegion:MTLRegionMake2D(0, 0, ow, oh) mipmapLevel:0 withBytes:px.data() bytesPerRow:ow * 4];
    id<MTLTexture> gt = nil;   // (the glow alone only when asked for: Display -> Menu halo glow)
    if (glow_out) {
        gt = [dev newTextureWithDescriptor:td];
        [gt replaceRegion:MTLRegionMake2D(0, 0, ow, oh) mipmapLevel:0 withBytes:gpx.data() bytesPerRow:ow * 4];
    }
    last = t; last_glow = gt; last_key = key;
    if (glow_out) *glow_out = gt;
    return t;
}

id<MTLTexture> mg_cursor_texture(int w, int h, int band, int edge, int round, int turn, int glow, id<MTLDevice> dev, bool glow_only) {
    // w, h the thing's size (the halo's inside); round its corners (-1 a guess); turn 0-255 a full turn clockwise (the
    // flower's petals); glow the soft light past the dark edge (maybe even glowing slightly)
    static std::map<std::array<int, 8>, id<MTLTexture>> cache;
    const std::array<int, 8> key{w, h, band, edge, round, turn, glow, glow_only ? 1 : 0};
    if (id<MTLTexture> t = cache[key]) return t;
    if (cache.size() > 48) cache.clear();
    const int o = band + edge + glow;
    const float ang = turn * 3.14159265f / 128;
    const float ow = w + 2.0f * o, oh = h + 2.0f * o, ca = std::abs(std::cos(ang)), sa = std::abs(std::sin(ang));
    const int tw = (int)std::ceil(ow * ca + oh * sa), th = (int)std::ceil(ow * sa + oh * ca);
    const int tw2 = tw + ((tw ^ w) & 1), th2 = th + ((th ^ h) & 1);   // (the same oddness as the thing: its middle on a pixel's edge or middle alike)
    id<MTLTexture> t = small_texture(dev, tw2, th2, ^(CGContextRef c) {
        CGContextTranslateCTM(c, tw2 / 2.0f, th2 / 2.0f);
        CGContextRotateCTM(c, -ang);   // (the context's y is up: the screen's clockwise)
        const float r_in = round >= 0 ? std::min((float)round, std::min(w, h) / 2.0f) : std::min(w, h) * 0.12f + 1;
        auto rr = [&](CGMutablePathRef p, float out) {
            const float r = std::max(0.5f, std::min(r_in + out, std::min(w, h) / 2.0f + out));
            CGPathAddRoundedRect(p, nullptr, CGRectMake(-w / 2.0f - out, -h / 2.0f - out, w + 2 * out, h + 2 * out), r, r);
        };
        auto ring = [&](float out, float in, CGFloat cr, CGFloat cg, CGFloat cb, CGFloat ca2) {
            CGMutablePathRef p = CGPathCreateMutable();
            rr(p, out); rr(p, in);
            CGContextAddPath(c, p);
            CGContextSetRGBFillColor(c, cr, cg, cb, ca2);
            CGContextEOFillPath(c);
            CGPathRelease(p);
        };
        const float e_out = (float)(band + edge);
        if (glow > 0) {   // the glow: a white ring's blurred light, kept outside the halo (the thing itself stays clear)
            CGContextSaveGState(c);
            CGMutablePathRef clip = CGPathCreateMutable();
            CGPathAddRect(clip, nullptr, CGRectMake(-tw2, -th2, 2 * tw2, 2 * th2));
            rr(clip, e_out - 0.5f);
            CGContextAddPath(c, clip);
            CGContextEOClip(c);
            CGPathRelease(clip);
            CGColorRef gc = CGColorCreateSRGB(1.0, 0.97, 0.86, 0.85);
            CGContextSetShadowWithColor(c, CGSizeZero, glow * 1.1f, gc);
            ring(e_out, (float)band * 0.5f, 1, 0.97, 0.86, 0.9);
            CGColorRelease(gc);
            CGContextRestoreGState(c);
        }
        if (glow_only) return;
        ring(e_out, (float)band - 0.5f, 0.08f, 0.05f, 0.0f, 0.8f);   // the dark edge
        ring((float)band, 0.0f, 1, 1, 1, 1);                          // the white halo
    });
    cache[key] = t;
    return t;
}
