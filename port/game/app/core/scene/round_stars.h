// Rounded stars (Rounded models): the Power Star, the Silver Star and the see-through ones share one body of 20
// triangles -- a point in front, one behind and a zigzag rim of ten -- too few for curved models to round. Drawn
// instead as a full star: its points and the dips between them rounded, its body swelling to a soft edge, and its two
// eyes, six-sided on the DS, smooth ovals on that surface. Each star is found by its shape, and everything is placed
// by the DS's own corners (its size, place, turn and squash are the game's), whatever its picture's projection.
#pragma once
#include <cstdint>
#include <vector>

#include "core/scene/hires.h"

namespace scene {

// a texture (the pack's key) a star's body can have
bool star_texture(uint64_t key);

// the triangles t[0..n) with the stars among them rounded, into out (true), or false: none here (t as it is).
// body[i]: triangle i may be a star's (its texture a star's, or none)
bool round_stars(const HiresTri *t, uint32_t n, const std::vector<uint8_t> &body, std::vector<HiresTri> &out);

}  // namespace scene
