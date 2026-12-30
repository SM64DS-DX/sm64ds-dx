// The footprints: the prints the players and penguins leave on sand and snow. Portable C++.
#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>
#include "core/scene/hires.h"
#include "core/scene/world.h"

namespace scene {

struct Prints {
    // Footprints: a print every stride a player moves along the ground, left and right in turn; kept 25 s (the
    // last 64), fading over the last 8. Drawn only on sand and snow, and only on ground at the print's height (a
    // jump leaves none in the air). (now: the game's time, s)
    void stamp(const HiresPresent &hp, float now);
    std::vector<Print> prints;                          // the footprints left, oldest first
    Stride stride[4] = {};                              // each player's last print
    std::unordered_map<uint32_t, Stride> pg_stride;     // each penguin's last print (by its mover id)
    float wet_until[4] = {};                            // each player dripping after a swim, until
};

}  // namespace scene
