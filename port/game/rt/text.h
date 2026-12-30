// The running text's records (text.cpp fills them; game_rt.cpp hands the host their address).
#pragma once
#include <cstdint>

// ---- running text, glyph by glyph -------------------------------------------------
// The message system writes text into BG character memory at pixel positions
// (proportional spacing), so its tiles are composites no tile pack can match. The
// writers (hostfix_manual.json) report each line here: where its tile strip
// starts, the second row's offset in tiles, and each glyph's code and pen x; the
// host draws those glyphs from the hi-res font atlas in place of the tiles.
//   font 0: the 8x16 message font (Message::AddChar + func_0201b388), one colour
//           index (15 masked by the box style)
//   font 1: the 16x16 big font (func_0201b100), its own indices
struct TextStrip {
    uint32_t base;          // the strip's first tile (char RAM address)
    uint32_t serial;        // when it was last written: the newest strip owns a tile
    uint16_t pitch;         // tiles from a top-half tile to the one below it
    uint8_t font, color;    // font 0/1; font 0's colour index
    uint8_t n, pad[3];
    uint8_t code[48];
    int16_t x[48];          // pen x in the strip, pixels
};
static_assert(sizeof(TextStrip) == 160, "TextStrip layout (the host reads it)");
extern TextStrip g_text[48];   // (defined in rt/text.cpp; game_rt.cpp hands the host its address)
