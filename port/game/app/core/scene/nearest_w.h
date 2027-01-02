// The nearest point of a frame's 3D in front of the camera: how near the picture's depths must reach (find_far)
#pragma once

namespace scene {
struct FrameScene;
// its w (1e30: nothing there). One at `enough` or nearer ends the search: the answer is then any such point's
float nearest_w(const FrameScene &fs, float enough);
}  // namespace scene
