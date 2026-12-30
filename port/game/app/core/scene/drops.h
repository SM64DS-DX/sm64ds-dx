// The things whose shadow falls straight down: "?" blocks, stars, coins, 1-ups, keys. Portable C++.
#pragma once

#include <cstdint>

namespace scene {

// Each one's box in the world (min xyz, max xyz), the 32 nearest the player: from the ray tracer's triangles (cols:
// bit 24 marks them, bit 25 a round shadow; world: 9 floats each). Returns how many
int drop_boxes(const uint32_t *cols, const float *world, uint32_t tris, const float player[4], float (*drop)[6], bool *drop_round);

}  // namespace scene
