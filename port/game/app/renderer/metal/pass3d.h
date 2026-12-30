// The 3D pass (render3D, pass3d.mm): what its steps hand on to each other, and the steps themselves, a file a subject.
// Nobody else includes this.
//   pass3d_void.mm    the void past a room's edge, measured from the build
//   pass3d_frame.mm   what every batch is lit and marked by: lights, fog, footprints, wakes, lamps, lava's glow
//   pass3d_draw.mm    the vertices, the batches, the players' silhouette
//   pass3d_post.mm    what post-processing is told: the look, the light, the ray tracer's scene
//   pass3d_motion.mm  ... and what moves: cuts, shockwaves, motion blur, a cannon flight, eye adaptation
#pragma once

#include "renderer/metal/game_renderer.h"

struct Pass3 {
    id<MTLCommandBuffer> cb = nil;
    int out_w = 0, out_h = 0;        // the picture's size, and
    int w = 0, h = 0;                // the 3D's as drawn (scale of it), upscaled in post
    float scale = 1;
    bool temporal = false;           // MetalFX temporal: drawn a sub-pixel off, by jitter
    float jitter[2] = {0, 0};
    bool far_on = false;             // a frame wholly far off: the depth's near and far ends brought up (findFar)
    float far_n1 = 0, far_f1 = 0;
    id<MTLBuffer> vb = nil, ib = nil;   // the vertices, and the solid fences' indices
    bool sil = false;                // the players' own depth drawn (drawSilhouette), and what for
    bool mg_glow = false, menu_glow = false;
};

@interface GameRenderer (Pass3DFrame)
- (void)sunInWorld:(float *)sun;
- (Frame3)frameLights;
- (id<MTLBuffer>)framePrints;
@end

@interface GameRenderer (Pass3DDraw)
- (void)findFar:(Pass3 &)p;
- (void)takeVertices:(Pass3 &)p;
- (void)fillVertices:(const Pass3 &)p;
- (void)drawBatches:(const Pass3 &)p encoder:(id<MTLRenderCommandEncoder>)enc;
- (void)drawSilhouette:(Pass3 &)p;
@end

@interface GameRenderer (Pass3DPost)
- (void)postProcess:(const Pass3 &)p;
@end

@interface GameRenderer (Pass3DMotion)
- (void)takeCut:(PostInput &)in;
- (void)takeWaves:(PostInput &)in;
- (void)takeMotionBlur:(PostInput &)in;
- (void)takeFlight:(PostInput &)in;
- (void)takeAdaptation:(PostInput &)in;
@end
