// Running text, glyph by glyph: the message writers' hooks record each line's glyphs, so the host can draw the text
// sharp.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "runtime.h"
#include "text.h"

using rt::g_frames;   // the runtime's clock, read-only here

static uint32_t g_text_serial;
TextStrip g_text[48];
uint32_t g_text_next;   // the slot a new strip takes, round robin
extern "C" unsigned char sm64ds_text_codes[64];   // Message::AddChar's codes, by its glyph count
unsigned char sm64ds_text_codes[64];
static TextStrip &text_strip(uint32_t base, int font) {
    for (TextStrip &t : g_text)
        if (t.base == base && t.font == font) return t;
    TextStrip &t = g_text[g_text_next++ % 48];
    std::memset(&t, 0, sizeof t);
    t.base = base;
    t.font = static_cast<uint8_t>(font);
    return t;
}
extern "C" void sm64ds_text_line(const void *base, int pitch, int start, int n, const unsigned char *widths, int mask) {
    TextStrip &t = text_strip(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(base)), 0);
    t.pitch = static_cast<uint16_t>(pitch);
    t.serial = ++g_text_serial;
    t.color = static_cast<uint8_t>(15 & mask);
    t.n = static_cast<uint8_t>(n < 48 ? n : 48);
    int x = start;
    for (int i = 0; i < t.n; ++i) {
        t.code[i] = sm64ds_text_codes[i];
        t.x[i] = static_cast<int16_t>(x);
        x = (x + widths[i]) & 0xFF;
    }
    if (std::getenv("SM64DS_TEXT_TRACE")) {   // debugging: each line the message writer records
        std::fprintf(stderr, "textline %llu: base %08x pitch %d start %d n %d codes", (unsigned long long)g_frames, t.base, pitch, start, n);
        for (int i = 0; i < t.n; ++i) std::fprintf(stderr, " %d", t.code[i]);
        std::fprintf(stderr, "\n");
    }
}
// A message's text scrolled up one line (func_0201adfc, 16 frames): each line's record takes the
// one below's, and the foot line is the line just drawn in (codes from AddChar, widths, start).
// area: the box's text tiles (line k's strip at area + k * pitch * 2 tiles), lines: its lines.
void sm64ds_text_scrolled(const void *area, int pitch, int lines, int start, int n, const unsigned char *widths) {
    const uint32_t a = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(area));
    const uint32_t stride = static_cast<uint32_t>(pitch) * 2 * 32;
    for (int k = 0; k + 1 < lines; ++k) {
        TextStrip &dst = text_strip(a + k * stride, 0);
        const TextStrip &src = text_strip(a + (k + 1) * stride, 0);
        dst.pitch = src.pitch ? src.pitch : static_cast<uint16_t>(pitch);
        dst.color = src.color; dst.n = src.n;
        std::memcpy(dst.code, src.code, sizeof dst.code);
        std::memcpy(dst.x, src.x, sizeof dst.x);
        dst.serial = ++g_text_serial;
    }
    if (lines > 0) {
        TextStrip &t = text_strip(a + (lines - 1) * stride, 0);
        const uint8_t color = text_strip(a, 0).color;
        t.pitch = static_cast<uint16_t>(pitch);
        t.serial = ++g_text_serial;
        if (!t.color) t.color = color ? color : 15;
        t.n = static_cast<uint8_t>(n < 48 ? (n > 0 ? n : 0) : 48);
        int x = start;
        for (int i = 0; i < t.n; ++i) {
            t.code[i] = sm64ds_text_codes[i];
            t.x[i] = static_cast<int16_t>(x);
            x = (x + widths[i]) & 0xFF;
        }
    }
    if (std::getenv("SM64DS_TEXT_TRACE")) std::fprintf(stderr, "textscroll %llu: area %08x pitch %d lines %d new n %d\n", (unsigned long long)g_frames, a, pitch, lines, n);
}
// (the VS copy of the message code calls it from a C function: Message3.cpp's func_020326ac)
extern "C" void sm64ds_text_scrolled_c(const void *area, int pitch, int lines, int start, int n, const unsigned char *widths) {
    sm64ds_text_scrolled(area, pitch, lines, start, n, widths);
}
extern "C" void sm64ds_text_glyph16(const void *base, int pitch, int x, int code, int first) {
    TextStrip &t = text_strip(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(base)), 1);
    if (first) t.n = 0;   // a new line on this strip
    t.pitch = static_cast<uint16_t>(pitch);
    t.serial = ++g_text_serial;
    for (int i = 0; i < t.n; ++i)
        if (t.x[i] == x) { t.code[i] = static_cast<uint8_t>(code); return; }
    if (t.n < 48) { t.code[t.n] = static_cast<uint8_t>(code); t.x[t.n] = static_cast<int16_t>(x); ++t.n; }
}
