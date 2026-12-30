// What the core draws through: the renderer of one window or one test run, behind an
// interface so the session and the test runs do not name a graphics API. The Mac's is the Metal one
// (renderer/metal/metal_renderer.mm, over GameRenderer); a Vulkan one comes later. Portable C++.
#pragma once

#include <string>

namespace gfx {

struct Renderer {
    virtual void upload() = 0;                                    // the game's frame taken: the scene built, handed to the GPU
    virtual bool shot(const std::string &path, int w, int h) = 0;  // the picture now, w x h, to a PNG (false: failed)
    virtual void line_step(int w, int h) = 0;                     // co-op's moving split line, worked out for a w x h picture
    virtual void wait() = 0;                                      // the work handed off (the render thread) done
    virtual ~Renderer() = default;
};

}  // namespace gfx
