// The Metal renderer behind gfx::Renderer (metal_renderer.h).
#include "renderer/metal/metal_renderer.h"
#include "renderer/metal/game_renderer.h"

namespace gfx {

void MetalRenderer::upload() { [r upload]; }
bool MetalRenderer::shot(const std::string &path, int w, int h) { return [r shotTo:path width:w height:h]; }
void MetalRenderer::line_step(int w, int h) { [r lineStep:w height:h]; }
void MetalRenderer::wait() { [r renderWait]; }

}  // namespace gfx
