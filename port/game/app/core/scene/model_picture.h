// A still picture of the game's own 3D models, drawn on the processor at any size: for the port's own screens (the VS
// boards' characters and weapons), where the game has only a small sprite of the thing or none. Portable C++.
#pragma once

#include <cstdint>
#include <vector>

#include "core/scene/models.h"

namespace models {

struct Picture {   // straight alpha, 4 bytes a pixel (r, g, b, a), top row first
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    bool empty() const { return rgba.empty(); }
};

// MS (posed) from yaw, pitch, roll (degrees, models::View), HEIGHT pixels tall and as wide as they are, cut to what is
// drawn; lit from the upper left. border: a black outline this many pixels wide round it (outside HEIGHT)
Picture picture(const std::vector<const Model *> &ms, double yaw, double pitch, double roll, int height, int border);

// p with a black outline round its shape, `border` pixels wide, the picture grown to hold it
Picture outlined(const Picture &p, int border);
// each pixel's opacity spread `radius` pixels outward (a soft edge a pixel wide), w x h as given
std::vector<uint8_t> grown(const std::vector<uint8_t> &alpha, int w, int h, float radius);

}  // namespace models
