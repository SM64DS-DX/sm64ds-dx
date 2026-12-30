// A surface the game draws from a sliver of a texture stretched over the screen -- on the DS one flat colour (Roulette's
// green square behind the wheel: a fifth of a texel of the pocket texture over 670 x 670 DS pixels) -- shown as a
// picture laid on the screen instead (the pack's art of that texture, smoothed, ran from one texel's colour to the next
// across it: dark on the left, light on the right). textures/screen_pictures.json:
//   [{"key": "<texture key, 16 hex>", "scene": "<minigame scene, hex>", "png": "<under textures/>",
//     "x0": -42.667, "x1": 298.667, "y0": 0, "y1": 192}]
// the picture spans DS screen x0..x1, y0..y1 (default the 16:9 screen); a triangle of that texture whose UVs span under
// one texel each way and which covers over 32 DS pixels takes it, each corner's place in the picture where it is on the
// screen (drawn clamped). Portable: the renderer only makes the picture's texture.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/scene/hires.h"

namespace scene {

struct ScreenPicture {
    uint64_t key = 0;       // the texture (texture_key)
    uint32_t scene = 0;     // the minigame scene (0x168 + its number) it is for
    std::string png;        // full path
    float x0 = -128.0f / 3, x1 = 256 + 128.0f / 3, y0 = 0, y1 = 192;
};

const std::vector<ScreenPicture> &screen_pictures();   // (read once)
// the one for texture `key` in `scene` (nullptr: none)
const ScreenPicture *screen_picture_for(uint64_t key, uint32_t scene);
// tr a stretched sliver (UVs under a texel each way, over 32 DS pixels on the screen)
bool screen_picture_sliver(const HiresTri &tr);
// tr's UVs set from its corners' screen places in the picture (tw x th texels), its texture clamped, unflipped, its
// colour white (the picture is the look on the screen)
void screen_picture_map(const ScreenPicture &p, HiresTri &tr, float tw, float th);

}  // namespace scene
