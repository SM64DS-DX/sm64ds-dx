// The Mac renderer's 3D pass, step by step (render3D; pass3d.h: the steps' files); then the 2D effects' look on it and
// the two-screen games' kept picture: GameRenderer (Pass3D).
#include "renderer/metal/pass3d.h"
#include "renderer/metal/samplers.h"
#import <MetalPerformanceShaders/MetalPerformanceShaders.h>   // (the 2D effects' look on the 3D: worldSoft)

// How big the 3D is drawn, and whether each frame a sub-pixel off
static void pick_resolution(Pass3 &p, const HiresPresent &hp, bool mg_figs, uint32_t &jitter_turn) {
    float scale = mg_figs ? 1.0f : resolution_scale();
    if (!mg_figs && g_dyn_scale > 0 && dyn_res_applies()) scale = std::min(scale, g_dyn_scale);   // (Dynamic resolution: pace's cap)
    // SM64DS_DYN_TEST="a,b,N" (testing, batch runs have no pacing): the resolution a and b in turn, N game frames each --
    // the buffers made again mid-play, as Dynamic resolution's steps do
    if (static const char *dt = std::getenv("SM64DS_DYN_TEST"); dt && !mg_figs) {
        static float ta = 0, tb = 0; static int tn = 0;
        if (!tn && std::sscanf(dt, "%f,%f,%d", &ta, &tb, &tn) != 3) tn = -1;
        if (tn > 0) scale = (hp.frame / (uint32_t)tn) & 1 ? tb : ta;
    }
    // SM64DS_RES_SCALE (testing): the internal resolution's share of the window, in place of the setting's
    if (static const float force = std::getenv("SM64DS_RES_SCALE") ? std::strtof(std::getenv("SM64DS_RES_SCALE"), nullptr) : 0.0f; !mg_figs && force > 0.2f && force <= 1.0f) scale = force;
    // MetalFX temporal: each frame drawn a sub-pixel off (a Halton 2,3 sequence of 8, the viewport's
    // origin: everything in the pass moves alike), so the scaler builds detail up across frames.
    // (each view of a split screen its own turn: one shared, two views got every other place, all to one side)
    p.temporal = !mg_figs && g_set.upscaler == 2 && g_caps.metalfx && !std::getenv("SM64DS_NO_TEMPORAL");
    if (p.temporal) {
        auto halton = [](uint32_t i, uint32_t b) { float f = 1, r = 0; for (; i; i /= b) { f /= b; r += f * (i % b); } return r; };
        const uint32_t i = (jitter_turn++ % 8) + 1;
        p.jitter[0] = halton(i, 2) - 0.5f;
        p.jitter[1] = halton(i, 3) - 0.5f;
    }
    p.scale = scale;
    p.w = std::max(1, (int)(p.out_w * scale)), p.h = std::max(1, (int)(p.out_h * scale));
}

@implementation GameRenderer (Pass3D)

// The pass's images at w x h, made again when the size changes
- (void)makeTargets:(int)w height:(int)h {
    if (_t3 && (int)_t3.width == w && (int)_t3.height == h) return;
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
                                                                                 width:w height:h mipmapped:NO];
    d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
    d.storageMode = MTLStorageModePrivate;
    _t3 = [_device newTextureWithDescriptor:d];
    _t3_pos = [_device newTextureWithDescriptor:d];
    _t3_nrm = [_device newTextureWithDescriptor:d];
    d.pixelFormat = MTLPixelFormatR8Unorm;
    _t3_cov = [_device newTextureWithDescriptor:d];
    d.pixelFormat = MTLPixelFormatRGBA16Float;
    // the samples live in tile memory only: 4x MSAA costs no RAM
    d.textureType = MTLTextureType2DMultisample;
    d.sampleCount = g_msaa();
    d.usage = MTLTextureUsageRenderTarget;
    d.storageMode = MTLStorageModeMemoryless;
    _t3_msaa = [_device newTextureWithDescriptor:d];
    _t3_pos_msaa = [_device newTextureWithDescriptor:d];
    _t3_nrm_msaa = [_device newTextureWithDescriptor:d];
    d.pixelFormat = MTLPixelFormatR8Unorm;
    _t3_cov_msaa = [_device newTextureWithDescriptor:d];
    d.pixelFormat = MTLPixelFormatDepth32Float_Stencil8;
    _t3_depth = [_device newTextureWithDescriptor:d];
}

- (MTLRenderPassDescriptor *)passTargets {
    MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
    pd.colorAttachments[0].texture = _t3_msaa;
    pd.colorAttachments[0].resolveTexture = _t3;
    pd.colorAttachments[0].loadAction = MTLLoadActionClear;
    pd.colorAttachments[0].storeAction = MTLStoreActionMultisampleResolve;
    const uint32_t cc = _hp.clear_color;
    pd.colorAttachments[0].clearColor = MTLClearColorMake((cc & 31) / 31.0, ((cc >> 5) & 31) / 31.0,
                                                          ((cc >> 10) & 31) / 31.0, ((cc >> 16) & 31) / 31.0);
    id<MTLTexture> gms[3] = {_t3_pos_msaa, _t3_nrm_msaa, _t3_cov_msaa}, gres[3] = {_t3_pos, _t3_nrm, _t3_cov};
    for (int a = 0; a < 3; ++a) {
        pd.colorAttachments[a + 1].texture = gms[a];
        pd.colorAttachments[a + 1].resolveTexture = gres[a];
        pd.colorAttachments[a + 1].loadAction = MTLLoadActionClear;
        pd.colorAttachments[a + 1].clearColor = MTLClearColorMake(0, 0, 0, 0);
        pd.colorAttachments[a + 1].storeAction = MTLStoreActionMultisampleResolve;
    }
    pd.depthAttachment.texture = _t3_depth;
    pd.depthAttachment.loadAction = MTLLoadActionClear;
    pd.depthAttachment.storeAction = MTLStoreActionDontCare;
    pd.depthAttachment.clearDepth = 1.0;
    pd.stencilAttachment.texture = _t3_depth;
    pd.stencilAttachment.loadAction = MTLLoadActionClear;
    pd.stencilAttachment.storeAction = MTLStoreActionDontCare;
    pd.stencilAttachment.clearStencil = 0;
    return pd;
}

// Draw the 3D layer for a picture out_w x out_h into _t3 (alpha = coverage), for the composite.
- (void)render3D:(id<MTLCommandBuffer>)cb width:(int)out_w height:(int)out_h {
    _m2d_k = 0;   // (2D matches the 3D: what this picture's 3D has, set below)
    _m2d_grade = false;
    _m2d_glow_ok[0] = _m2d_glow_ok[1] = false;
    if (!_have_hp || out_w <= 0 || out_h <= 0) return;
    if (_hp.play && !_hp.cutscene && !_hp.in_painting && !menu_open() && !_split_index) ++g_probe_play;   // (a preset being picked: play)
    // Resolution: render at a fraction of the screen's size, upscale in post -- not a minigame figures' renderer
    // (mg3d.mm, split index 8+): its picture's alpha marks the figures, which the upscalers drop (a black box round
    // them); the figures are small, so always at the window's size, no jitter
    const bool mg_figs = _split_index >= 8;
    Pass3 p;
    p.cb = cb;
    p.out_w = out_w;
    p.out_h = out_h;
    pick_resolution(p, _hp, mg_figs, _jitter_turn);
    [self makeTargets:p.w height:p.h];
    [self findFar:p];        // (before the pass: the rounded models' pieces take it on the GPU)
    [self takeVertices:p];
    id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:[self passTargets]];
    sm64ds_bind_samplers(_device, enc);   // (the 3D layer's Slang shaders: tri_shade's repeating maps and per-texel materials)
    // (tri_fs names its batch's sampler (smp, index 0) whether or not the batch has a texture: one bound before the first
    //  batch, which an untextured one leaves as it was -- Metal validation's "missing Sampler binding at index 0")
    [enc setFragmentSamplerState:[self samplerFor:0] atIndex:0];
    if (p.temporal) [enc setViewport:(MTLViewport){p.jitter[0], p.jitter[1], (double)p.w, (double)p.h, 0.0, 1.0}];
    const Frame3 f = [self frameLights];
    [enc setFragmentBytes:&f length:sizeof f atIndex:1];
    [enc setFragmentBuffer:[self framePrints] offset:0 atIndex:2];   // over setFragmentBytes' 4 KB
    if (!_void_done) { _void_counted = false; [self measureVoid]; }   // (a view the build's end did not measure: split screen's)
    _void_done = false;
    if (_fs.vert_count()) {
        [self fillVertices:p];
        [self drawBatches:p encoder:enc];
    }
    [self drawWaterShadows:enc];
    [self drawWeather:enc];
    [self drawBubbles:enc];
    [self drawBursts:enc];
    [self drawSuperStar:enc];
    [self drawSlidePortal:enc];
    [self drawAmmoCards:enc];
    [enc endEncoding];
    [self drawSilhouette:p];
    _t3_out = _t3;
    if (_post) [self postProcess:p];
    [self worldSoft:cb];
    [self match2D:cb];
    [self keepAltPicture:cb width:out_w height:out_h];
}

// The 2D effects' look on the 3D (core/scene/fx2d's world_* entries -- Display -> Pause blur): the 3D screen's picture
// made smaller (Lanczos) to the size where the blur's sigma is 2.5-5 texels, blurred once (MPS Gaussian), for quad_fs
// to mix in and grade (q.tiles 512). Nothing while no entry asks
- (void)worldSoft:(id<MTLCommandBuffer>)cb {
    _world_ok = false;
    const int s = (int)_hp.three_d;
    if (s > 1 || !_t3_out) return;
    const scene::Fx2DFrame &fx = _t2d.fx[s];
    const bool wblur = fx.world_blur > 0 && fx.world_mix > 0.001f;
    const bool frost = fx.box && fx.box_frost > 0 && fx.box_mix > 0.001f;   // (the message box's frost: the same blurred picture)
    const bool glow = fx.world_glow > 1e-3f;   // (the glow: the same blurred picture, its bright parts added)
    const bool cold = fx.world_frost > 1e-3f;   // (the corners' frost: the same blurred picture there)
    const bool blur = wblur || frost || glow || cold;
    if (!blur && std::fabs(fx.world_sat - 1) < 1e-4f && std::fabs(fx.world_exp) < 1e-4f && fx.world_edge_amount < 1e-3f) return;
    for (int c = 0; c < 3; ++c) _world_frost[c] = fx.world_frost_tint[c];
    _world_frost[3] = cold ? fx.world_frost : 0.0f;
    for (int c = 0; c < 3; ++c) _world_glow[c] = glow ? fx.world_glow * fx.world_glow_tint[c] : 0.0f;
    _world_glow[3] = glow ? std::max(fx.world_glow_from, 1e-3f) : 0.0f;
    for (int c = 0; c < 3; ++c) _world_edge[c] = fx.world_edge[c];
    _world_edge[3] = fx.world_edge_amount;
    _world_q[0] = wblur ? std::min(fx.world_mix, 1.0f) : 0.0f;
    _world_q[1] = fx.world_sat;
    _world_q[2] = fx.world_exp;
    _world_q[3] = 0;
    _world_ok = true;
    if (!blur) return;
    const float ppd = (float)_t3_out.height / 192.0f;   // (the picture's texels a DS pixel)
    const float px = std::max({wblur ? fx.world_blur : 0.0f, frost ? fx.box_frost : 0.0f, glow ? fx.world_glow_radius : 0.0f, cold ? fx.world_frost_radius : 0.0f});   // (the largest, at once)
    const float sigma0 = std::max(0.25f, px / 2.5f) * ppd;
    const int L = std::clamp((int)std::floor(std::log2(std::max(1.0f, sigma0 / 2.5f))), 0, 5);
    const float sigma = std::max(0.5f, sigma0 / (float)(1 << L));
    const int w = std::max(1, (int)_t3_out.width >> L), h = std::max(1, (int)_t3_out.height >> L);
    if (!_world_soft || (int)_world_soft.width != w || (int)_world_soft.height != h) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:w height:h mipmapped:NO];
        d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
        d.storageMode = MTLStorageModePrivate;
        _world_small = [_device newTextureWithDescriptor:d];
        _world_soft = [_device newTextureWithDescriptor:d];
    }
    id<MTLTexture> src = _t3_out;
    if (L > 0) {
        static MPSImageLanczosScale *scale;
        if (!scale) scale = [[MPSImageLanczosScale alloc] initWithDevice:_device];
        [scale encodeToCommandBuffer:cb sourceTexture:_t3_out destinationTexture:_world_small];
        src = _world_small;
    }
    static std::map<int, MPSImageGaussianBlur *> blurs;
    const int key = (int)std::lround(sigma * 4);
    MPSImageGaussianBlur *__strong &g = blurs[key];
    if (!g) {
        g = [[MPSImageGaussianBlur alloc] initWithDevice:_device sigma:key / 4.0f];
        g.edgeMode = MPSImageEdgeModeClamp;
    }
    [g encodeToCommandBuffer:cb sourceTexture:src destinationTexture:_world_soft];
}

// The two-screen 3D games: the 3D screen's whole high-res picture (its 2D and 3D, as encode draws it), kept for the
// next frame, when the DS shows its capture of it there (encode draws this in the capture's place)
- (void)keepAltPicture:(id<MTLCommandBuffer>)cb width:(int)w height:(int)h {
    const float whole = (float)h;   // (with the space between the screens: _gap3d)
    if (_gap3d > 0) h = (int)_gap3d_h, _gap3d_h = (float)h;
    const int s = (int)_hp.alt_screen;   // (engine A's screen this frame, 3D on or not)
    if (s > 1 || _alt_run < 2 || g_opt.split > 0) { _alt_ok[0] = _alt_ok[1] = false; return; }
    if (!_alt_pic[s] || (int)_alt_pic[s].width != w || (int)_alt_pic[s].height != h) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:_out_format width:w height:h mipmapped:NO];
        d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        d.storageMode = MTLStorageModePrivate;
        _alt_pic[s] = [_device newTextureWithDescriptor:d];
    }
    MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
    pd.colorAttachments[0].texture = _alt_pic[s];
    pd.colorAttachments[0].loadAction = MTLLoadActionDontCare;
    pd.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pd];
    [enc setRenderPipelineState:_pipe];
    static const float white[4] = {1, 1, 1, 1};
    const int mode = _t3 && (int)_hp.three_d == s ? 3 : 1;   // (its 3D with it only while there is 3D: as encode draws it)
    const bool more = _gap3d > 0 && mode == 3;
    _gap3d_quad = more;
    [self quad:enc box:more ? Box{0, s == 1 ? h - whole : 0, (float)w, whole, true} : Box{0, 0, (float)w, (float)h, true} tex:_screen[s] color:white width:(float)w height:(float)h mode:mode screen:s];
    _gap3d_quad = false;
    [enc endEncoding];
    _alt_ok[s] = true;
    _alt_at[s] = _hp.frame;
    if (_turn_of) return;
    if ([self turnFresh]) [self keepTurns:cb];
    else if (s == 1) [self keepPair:cb];
}

@end
