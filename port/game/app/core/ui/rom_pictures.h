// The port's own screens without the texture pack: their lettering and pictures made from the player's own ROM when they
// are first wanted -- the game's two fonts, its characters and weapons (its 3D models, drawn: core/scene/model_picture),
// its course pictures and maps -- and the plain parts (panels, bars, the power pie) drawn here. The app carries none of
// them, only where each lies in the ROM. Portable C++.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/scene/model_picture.h"

namespace rom_pictures {

struct Glyph { int font, code, x, y, w, h, advance; };
struct Font {   // as the pack's ui_font_4x: (index A, index B, how far from A to B, alpha) a texel, 4 texels a DS pixel
    int w = 0, h = 0;
    std::vector<uint8_t> px;
    std::vector<Glyph> glyph;   // font 0 the messages' 8 x 16, font 1 the big 16 x 16; advance in DS pixels
};
// false: no ROM, or not one that has them
bool font(Font &out);

// a picture by the name the pack's file of it has in vs_board/ ("head_mario", "icon_bill", "course_4", "pie_7",
// "frame_box", ...). Empty: none such, or no ROM
models::Picture picture(const std::string &name);
// the same as the pack's pictures load (premultiplied, 0xAARRGGBB). False: none
bool picture_premultiplied(const std::string &name, std::vector<uint32_t> &px, uint32_t &w, uint32_t &h);

}  // namespace rom_pictures
