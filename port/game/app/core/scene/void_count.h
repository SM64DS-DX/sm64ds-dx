// The void past a room's edge, measured: how much of the view the frame's triangles leave uncovered (void_count.cpp)
#pragma once

namespace scene {
struct FrameScene;
struct VoidCells { int left = 0, right = 0, past_left = 0, past_right = 0; };
VoidCells void_cells(const FrameScene &fs);
}  // namespace scene
