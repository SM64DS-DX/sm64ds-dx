// What the scene build keeps of the world between pictures and shares between its parts: the footprints and the strides
// that leave them, the petals the players kick up, the solid covers over the grass. Portable C++.
#pragma once

#include <cstdint>

namespace scene {

struct Print { float x, y, z, heading, time, side, wet; };     // a footprint (world, view units; when; left/right, a penguin's 2x)
struct Stride { float x, y, z; float side; bool on; };         // a walker's last print
struct Petal { float x, y, z, born, seed; uint32_t col; };     // a petal kicked up from a flower
// each cover: a part-grass surface's (a path with a painted verge) texture key, UVs and
// TEXIMAGE_PARAM, its map read where it lies over the grass (key 0: not part-grass)
struct CoverPart { uint64_t key; float u[3], v[3]; uint32_t teximage; };

}  // namespace scene
