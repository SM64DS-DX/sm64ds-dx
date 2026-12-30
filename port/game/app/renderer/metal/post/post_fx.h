// PostFX's private side (renderer/metal/post/*.mm): its ivars as a class extension, the
// helpers its files share, each file's methods.
#pragma once

#import <Metal/Metal.h>
#import <MetalFX/MetalFX.h>
#import <MetalPerformanceShaders/MetalPerformanceShaders.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#include "renderer/metal/post/post.h"
#include "renderer/shader_types.h"   // the structs the shaders read too (RTParams, SMParams, ISMParams, AOHist, TMParams...)

// Grass and the ground's own bumps (a thin dark line along a ridge, the blades just behind it in its
// shadow): a blade tests its sun shadow from this far toward the sun (view units; 1.5 = 12 game units: 1, 2 and 3 all
// cleared the ridge alike, the trees' and Yoshi's shadows on the grass unchanged) -- a crest or a
// lump of the ground it grows on casts none on it; trees, hedges, walls and characters further off still do.
// SM64DS_GRASS_SHADOW_SKIP: another distance (0: none, as before)
// A player's shadow in a jump ("smoothly move to directly below on the way up and smoothly go back
// again when nearing the ground"): from the sun's way to straight down as his height over the ground goes from LO to HI
// view units (8 to 112 game units; it had been 2 to 8, a turn over three or four frames -- and Shadow mapped switched
// at 4, all at once). SM64DS_JUMP_SHADOW="lo,hi": another range
inline void jump_shadow_range(float &lo, float &hi) {
    static float l = 1.0f, h = 14.0f;
    static const bool once = [] { if (const char *e = std::getenv("SM64DS_JUMP_SHADOW")) std::sscanf(e, "%f,%f", &l, &h); return true; }();
    (void)once; lo = l; hi = h;
}
inline float grass_shadow_skip() {
    static const float v = std::getenv("SM64DS_GRASS_SHADOW_SKIP") ? std::strtof(std::getenv("SM64DS_GRASS_SHADOW_SKIP"), nullptr) : 1.5f;
    return v;
}
static constexpr int kOvSize = 1024, kLampSize = 256;   // the overhead maps' side; each lamp face's
// a lamp cube face's frame (as the shader's kFaceF/R/U)
static const float kFace[6][3][3] = {{{1, 0, 0}, {0, 0, -1}, {0, 1, 0}}, {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
                                     {{0, 1, 0}, {1, 0, 0}, {0, 0, -1}}, {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
                                     {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}}, {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}}};


inline id<MTLTexture> make_tex(id<MTLDevice> d, int w, int h, MTLTextureUsage usage) {
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
                                                                                  width:w height:h mipmapped:NO];
    td.usage = usage;
    td.storageMode = MTLStorageModePrivate;
    return [d newTextureWithDescriptor:td];
}
inline void dispatch(id<MTLComputeCommandEncoder> e, id<MTLComputePipelineState> p, int w, int h) {
    [e setComputePipelineState:p];
    const NSUInteger tw = p.threadExecutionWidth, th = std::max<NSUInteger>(1, p.maxTotalThreadsPerThreadgroup / tw);
    [e dispatchThreads:MTLSizeMake(w, h, 1) threadsPerThreadgroup:MTLSizeMake(tw, th, 1)];
}
static constexpr int kSmapSize = 2048;   // each shadow map's side, texels

@interface PostFX () {
    id<MTLDevice> _dev;
    id<MTLComputePipelineState> _refl;   // refl_kernel
    id<MTLTexture> _qref;                // its quarter-size answers
    id<MTLComputePipelineState> _rt, _bright, _add, _shade, _haze, _rays, _sun, _sunvis, _water, _voidfill, _alpha_k;
    id<MTLTexture> _sunvis_tex;
    id<MTLComputePipelineState> _adapt;   // eye adaptation (adapt_kernel): its 1x1 state, ping-pong
    id<MTLTexture> _adapt_tex[2];
    int _adapt_i;
    id<MTLComputePipelineState> _shafts;   // light shafts indoors (shafts_kernel)
    id<MTLTexture> _shafted;
    id<MTLComputePipelineState> _wave;   // the ground pounds' shockwaves (wave_kernel)
    id<MTLTexture> _waved;
    id<MTLComputePipelineState> _mblur;   // motion blur for fast moments (mblur_kernel), and the last picture's camera
    id<MTLTexture> _mblurred;
    id<MTLComputePipelineState> _flight;   // a cannon flight (flight_kernel)
    id<MTLTexture> _flown;
    float _mb_prev[12];
    bool _mb_have;
    id<MTLTexture> _rays_tex, _rayed;
    id<MTLTexture> _shade_tex, _shaded;
    id<MTLTexture> _ao_hist[2];   // the occlusion kept across frames (shade_kernel), ping-pong
    id<MTLComputePipelineState> _ssao_prep, _ssao, _ssao_resolve;   // screen-space occlusion with no ray pass (half size)
    id<MTLTexture> _ssao_g, _ssao_fresh, _ssao_hist[2];             // its copy of the G-buffer; this frame's; kept, ping-pong
    int _ssao_cur;
    id<MTLComputePipelineState> _ssr_prep, _ssr_hiz, _ssr_q, _ssr;   // screen-space reflections (Reflections: Screen space)
    id<MTLTexture> _ssr_hz;                     // their min-depth pyramid (ssr_hiz_kernel)
    NSMutableArray<id<MTLTexture>> *_ssr_hz_lv;   // a view of each of its levels
    id<MTLTexture> _ssr_dep, _ssr_qref, _ssred, _ssr_mip;    // its half-size depth; the rough surfaces' quarter pass; the picture after; the picture with mipmaps (the blur)
    id<MTLComputePipelineState> _outline;   // cel shading's ink outlines (no rays)
    id<MTLTexture> _outlined;               // the picture after them
    id<MTLComputePipelineState> _rtrefl, _rtrefl_args;   // Reflections: Ray traced -- what the screen-space look missed, traced
    id<MTLBuffer> _miss, _miss_args;        // its list of those pixels (ssr_kernel's: [0] the count); the dispatch's size
    uint32_t _miss_cap;                     // the list's room
    float _ao_view[12];           // the camera they were made with
    bool _ao_reset;
    int _ao_cur;
    bool _rt_ok;
    id<MTLTexture> _lit, _bloom_a, _bloom_b, _bloomed, _up, _up_a, _hazed, _watered, _filled, _smapped;   // (_up_a: _up with its alpha)
    id<MTLTexture> _dof_qa, _dof_qb, _after;
    id<MTLComputePipelineState> _sil_share;    // how much of each player is hidden (sil_share_kernel), for the silhouette,
    id<MTLBuffer> _sil_n;                      // ... its counts: each player's pixels, all and hidden
    id<MTLComputePipelineState> _dof_down, _after_k;   // (depth of field's blur; it, the silhouette and the grade in one pass)
    id<MTLRenderPipelineState> _smap_draw;     // the sun's depth (smap_vs)
    id<MTLRenderPipelineState> _smap_draw_skip;   // ... from the whole list, some left out (smap_skip_vs)
    id<MTLBuffer> _wtris;                      // this picture's scene in the world, for the shadow maps and the ray tracer's tree
    // buffers and trees kept for reuse: each back in the pool once the GPU has finished the picture that used it (made
    // new each picture, the memory's first touch cost ~0.5 ms of every picture's CPU)
    NSObject *_pool_lock;
    NSMutableArray<id<MTLBuffer>> *_buf_pool;
    NSMutableArray<id<MTLAccelerationStructure>> *_accel_pool;
    const float *_wtris_src;
    uint32_t _wtris_n, _wtris_frame;
    id<MTLComputePipelineState> _smap_apply;   // smap_kernel
    id<MTLDepthStencilState> _smap_ds;
    id<MTLTexture> _smap;                      // two layers: near, wide
    id<MTLRenderPipelineState> _ov_peel, _lamp_draw;   // indoors (Shadow mapped): the overhead's later layers; the lamps' cubes
    id<MTLRenderPipelineState> _ov_first;              // ... its first (over the floors in view)
    id<MTLComputePipelineState> _ov_recv, _ov_spread, _ov_floor_k;   // the floors in view (ov_recv_kernel ...)
    id<MTLBuffer> _ov_fa, _ov_fb;                      // ... the lowest per texel, spread
    id<MTLTexture> _ov_floor;                          // ... as a picture (ov_first_fs)
    id<MTLComputePipelineState> _ism_apply;            // ism_kernel
    id<MTLTexture> _ov[4], _lampmap;                   // the overhead maps (topmost, then each next one down); the lamps' faces (4 x 6)
    id<MTLBuffer> _vb, _scratch;
    id<MTLAccelerationStructure> _accel;
    NSUInteger _accel_size, _scratch_size;
    id<MTLFXSpatialScaler> _scaler;
    id<MTLFXTemporalScaler> _tscaler;
    id<MTLRenderPipelineState> _tmv;
    id<MTLDepthStencilState> _tdepth;
    id<MTLTexture> _t_depth, _t_motion, _t_react;
    float _prev_view[12];
    bool _t_reset;
    int _sw, _sh, _uw, _uh;
    uint32_t _frame;
}
@end


@interface PostFX (ShadowMap)   // renderer/metal/post/shadow_map.mm
- (void)shadowMap:(id<MTLCommandBuffer>)cb input:(const PostInput &)in from:(id<MTLTexture>)src to:(id<MTLTexture>)dst width:(int)w height:(int)h;
@end

@interface PostFX (RtAccel)   // renderer/metal/post/rt_accel.mm
- (id<MTLBuffer>)worldTris:(const float *)v count:(uint32_t)tris cb:(id<MTLCommandBuffer>)cb;
- (id<MTLBuffer>)pooled:(const void *)src bytes:(NSUInteger)bytes cb:(id<MTLCommandBuffer>)cb;
- (void)buildAccel:(id<MTLCommandBuffer>)cb verts:(const float *)v count:(uint32_t)tris;
@end

