// Light shafts indoors (Graphics -> Light shafts): the stained-glass windows' beams, for the renderer's shafts pass.
// Portable C++.
#pragma once

#include <cstdint>
#include <vector>

namespace scene {

// tris: the windows' triangles, eye xyz x 3 + which window texture (FrameScene::win_tris); up: the world's up in eye
// space. out: a beam five rows -- the inverse of its box (3), its way and reach, its softness and fade. Returns how
// many (6 at most)
int window_beams(const std::vector<float> &tris, const float up[3], uint32_t frame, float (*out)[5][4]);

}  // namespace scene
