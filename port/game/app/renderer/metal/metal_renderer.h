// The Metal renderer behind gfx::Renderer (renderer/renderer.h): GameRenderer's methods for it.
#pragma once

#include "renderer/renderer.h"

@class GameRenderer;

namespace gfx {

struct MetalRenderer : Renderer {
    explicit MetalRenderer(GameRenderer *r) : r(r) {}
    void upload() override;
    bool shot(const std::string &path, int w, int h) override;
    void line_step(int w, int h) override;
    void wait() override;
    GameRenderer *r;
};

}  // namespace gfx
