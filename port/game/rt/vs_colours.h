// What the other files use of vs_colours.cpp: each VS player's colour, the map markers' shades, and the lookups
// Battle's tints call.
#pragma once
#include <cstdint>

namespace rt {
extern const uint8_t (&g_vs_col)[4];            // each player's colour (0-7), the host's colour page's
extern const uint16_t (&kVsIconRamp)[8][8];     // the map markers' 8 shades per colour (OBJ palette entries 6-13)
uint16_t vs_icon_ramp(int col, int i);          // a colour's shade i (Battle's tints)
int vs_col_of(int player);                      // a player's colour (Battle's tints)
}
