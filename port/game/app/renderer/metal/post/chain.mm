// Post-processing for the high-res 3D layer (post.h): Metal ray tracing over
// the frame's own triangles -- shadows from the game's light, ambient
// occlusion, reflections on water and ice -- cel outlines, bloom (MPS
// Gaussian), and MetalFX spatial upscaling.
//
// The 3D pass leaves a G-buffer: colour (half float), eye-space
// position with the material class (w: 0 nothing, 1 + class; 7 = sky), the
// face normal with flags (w: 1 solid, 0.5 translucent). Each frame the solid
// triangles (no sky, no cut-out textures, no translucency) become a
// primitive acceleration structure in eye space -- a few thousand triangles,
// rebuilt in well under a millisecond -- and one compute pass traces:
//   shadows      a ray toward the light (the game's light 0) from each lit
//                solid pixel; hits darken it
//   AO           four short cosine-weighted rays; nearby hits darken it
//   reflections  water and ice reflect: the reflected ray's hit point is
//                projected back with the game's projection and the frame's
//                colour sampled there (the sky where it leaves the screen)
//   outlines     cel mode: ink where depth or normal break
// Then bloom adds a blurred copy of what is brighter than ~1.0, and MetalFX
// upscales when the 3D was rendered at a fraction of the window: spatially, or
// temporally (the frame drawn jittered; depth, motion from this camera against
// the last, and a reactive mask for what moves by itself, all made from the
// position buffer).
//
// PostFX: the chain each frame (process): ray tracing, AO, lamps, reflections, outlines, bloom, haze, the sun,
// water, grading, upscaling.
#include "renderer/metal/post/post_fx.h"
#include "renderer/metal/samplers.h"
#include "core/scene/reflect_env.h"

// the camera's motion between two pictures, for a shader (TMParams: tmv_fragment's, mblur_kernel's): this one's eye ->
// world, the last one's turned round (its inverse, not its transpose: the game's matrix is not quite orthonormal)
static void fill_tm(TMParams &tp, const float *view, const float *prev, const float *proj, int w, int h, float xscale) {
    std::memcpy(tp.proj, proj, sizeof tp.proj);
    for (int k = 0; k < 3; ++k) {
        tp.w0[k] = view[k]; tp.w1[k] = view[3 + k]; tp.w2[k] = view[6 + k]; tp.wt[k] = view[9 + k];
        tp.pt[k] = prev[9 + k];
    }
    const float *m = prev;
    const double a = m[0], b = m[1], c = m[2], d = m[3], e = m[4], f = m[5], g = m[6], hh = m[7], i = m[8];
    const double det = a * (e * i - f * hh) - b * (d * i - f * g) + c * (d * hh - e * g);
    const double inv[9] = {(e * i - f * hh) / det, (c * hh - b * i) / det, (b * f - c * e) / det,
                           (f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det,
                           (d * hh - e * g) / det, (b * g - a * hh) / det, (a * e - b * d) / det};
    float *P[3] = {tp.p0, tp.p1, tp.p2};
    for (int r = 0; r < 3; ++r)
        for (int c2 = 0; c2 < 3; ++c2) P[r][c2] = (float)inv[c2 * 3 + r];
    tp.size[0] = (float)w; tp.size[1] = (float)h;
    tp.xscale = xscale > 0 ? xscale : 1.0f;
}

@implementation PostFX (Chain)

- (id<MTLTexture>)process:(id<MTLCommandBuffer>)cb input:(const PostInput &)in {
    const int w = (int)in.color.width, h = (int)in.color.height;
    ++_frame;
    id<MTLTexture> cur = in.color;
    const MTLTextureUsage rw = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget;
    if (w != _sw || h != _sh) {
        _sw = w; _sh = h;
        _lit = make_tex(_dev, w, h, rw);
        _bloom_a = make_tex(_dev, std::max(1, w / 2), std::max(1, h / 2), rw);
        _bloom_b = make_tex(_dev, std::max(1, w / 2), std::max(1, h / 2), rw);
        _bloomed = make_tex(_dev, w, h, rw);
        for (auto &t : _ao_hist) {
            MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:w height:h mipmapped:NO];
            td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;   // (half: its distance to 0.1%, within the 3% it is matched by)
            td.storageMode = MTLStorageModePrivate;
            t = [_dev newTextureWithDescriptor:td];
        }
        _ao_reset = true;
        {   // the denoiser's keys (shade_key)
            MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRG32Uint width:w height:h mipmapped:NO];
            td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
            td.storageMode = MTLStorageModePrivate;
            _shade_tex = [_dev newTextureWithDescriptor:td];
        }
        _shaded = make_tex(_dev, w, h, rw);
        {   // the screen-space occlusion's, half size: occlusion, distance, frames kept
            MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:(w + 1) / 2 height:(h + 1) / 2 mipmapped:NO];
            td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
            td.storageMode = MTLStorageModePrivate;
            _ssao_fresh = [_dev newTextureWithDescriptor:td];
            for (auto &t : _ssao_hist) t = [_dev newTextureWithDescriptor:td];
            td.pixelFormat = MTLPixelFormatRGBA32Float;
            _ssao_g = [_dev newTextureWithDescriptor:td];
        }
        _hazed = make_tex(_dev, w, h, rw);
        _dof_qa = make_tex(_dev, std::max(1, w / 4), std::max(1, h / 4), rw);
        _dof_qb = make_tex(_dev, std::max(1, w / 4), std::max(1, h / 4), rw);
        _after = make_tex(_dev, w, h, rw);
        _shafted = make_tex(_dev, w, h, rw);
        _mblurred = make_tex(_dev, w, h, rw);
        _flown = make_tex(_dev, w, h, rw);
        _waved = make_tex(_dev, w, h, rw);
        _filled = make_tex(_dev, w, h, rw);
        _smapped = make_tex(_dev, w, h, rw);
        _watered = make_tex(_dev, w, h, rw);
        _rays_tex = make_tex(_dev, std::max(1, w / 2), std::max(1, h / 2), rw);
        _rayed = make_tex(_dev, w, h, rw);
        _ssred = make_tex(_dev, w, h, rw);
        _outlined = make_tex(_dev, w, h, rw);
        _miss_cap = (uint32_t)std::max(1024, w * h);   // (every pixel: the reflections' misses -- a lobby ~8%, water seen from under it half the picture)
        _miss = [_dev newBufferWithLength:(NSUInteger)(1 + 2 * (size_t)_miss_cap) * 4 options:MTLResourceStorageModePrivate];
        {   // screen-space reflections, half size: the depth they walk over; the rough surfaces' quarter pass
            MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Float width:(w + 1) / 2 height:(h + 1) / 2 mipmapped:NO];
            td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
            td.storageMode = MTLStorageModePrivate;
            _ssr_dep = [_dev newTextureWithDescriptor:td];
            td.pixelFormat = MTLPixelFormatRGBA16Float;
            _ssr_qref = [_dev newTextureWithDescriptor:td];
            {   // the min-depth pyramid: up to 7 levels (64 half-size texels a cell at the top)
                MTLTextureDescriptor *hd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Float width:(w + 1) / 2 height:(h + 1) / 2 mipmapped:YES];
                hd.mipmapLevelCount = std::min<NSUInteger>(hd.mipmapLevelCount, 7);
                hd.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
                hd.storageMode = MTLStorageModePrivate;
                _ssr_hz = [_dev newTextureWithDescriptor:hd];
                _ssr_hz_lv = [NSMutableArray array];
                for (NSUInteger l = 0; l < _ssr_hz.mipmapLevelCount; ++l)
                    [_ssr_hz_lv addObject:[_ssr_hz newTextureViewWithPixelFormat:MTLPixelFormatR32Float textureType:MTLTextureType2D levels:NSMakeRange(l, 1) slices:NSMakeRange(0, 1)]];
            }
            MTLTextureDescriptor *md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:w height:h mipmapped:YES];
            md.usage = MTLTextureUsageShaderRead;
            md.storageMode = MTLStorageModePrivate;
            _ssr_mip = [_dev newTextureWithDescriptor:md];
        }
    }
    // the void past a room's edge painted over, first (what follows sees it as drawn)
    if (in.void_fill && _voidfill && !std::getenv("SM64DS_NO_VOID_FILL")) {
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        [e setTexture:cur atIndex:0];
        [e setTexture:in.pos atIndex:1];
        [e setTexture:_filled atIndex:2];
        dispatch(e, _voidfill, w, h);
        [e endEncoding];
        cur = _filled;
    }
    // the sun's shadows from shadow maps (Shadows: Shadow mapped), before the traced effects
    if (in.shadow_map && (in.light_on || in.overhead) && in.rt_tris && _smap_draw && _smap_apply && _smap) {
        [self shadowMap:cb input:in from:cur to:_smapped width:w height:h];
        cur = _smapped;
    }
    // Reflections: Screen space (ssr_kernel; lib/ssr_common.slang) -- before the ray pass, which shades them as it does
    // the traced ones. Testing: SM64DS_SSR_STEPS, the march's most; SM64DS_SSR_QUARTER, the quarter-size pass from this
    // roughness (0: everything, water too; 2 none: all at full size); SM64DS_SSR_THICK, how far behind a surface still
    // hits; SM64DS_SSR_SHOW, what they see (1) or how sure (2); SM64DS_SSR_TRACE, the colours off the screen
    // Reflections: Ray traced looks there first too (ss_first): the passes mix in what they find, and list the pixels
    // they did not wholly find (_miss) -- only those traced (rtrefl_kernel), not the full ray pass. SM64DS_RT_REFL_FIRST=0:
    // off (the full ray pass traces them all, as before)
    static const bool first_off = std::getenv("SM64DS_RT_REFL_FIRST") && std::atoi(std::getenv("SM64DS_RT_REFL_FIRST")) == 0;
    // (only when reflections are the only traced option: with traced shadows or occlusion the full ray pass runs anyway,
    //  and its own reflection rays cost less than the look first -- at Whomp's Fortress 2.2 ms less, the lobby 0.8 more)
    const bool other_rt = (in.shadows && (in.light_on || in.lamp_n > 0 || in.overhead)) || in.ao == 1;
    const bool ss_first = in.reflections == 1 && !other_rt && _rt_ok && !first_off && in.rt_tris > 0;
    bool ss_found = false;
    id<MTLTexture> pre_ssr = cur;   // (the picture before them: rtrefl_kernel's shares are of it)
    if ((in.reflections == 2 || ss_first) && _ssr_prep && _ssr_hiz && _ssr_q && _ssr && _ssr_dep && _ssr_hz) {
        auto envf = [](const char *k, float d) { const char *v = std::getenv(k); return v ? std::strtof(v, nullptr) : d; };
        static const uint32_t steps = (uint32_t)std::clamp((int)envf("SM64DS_SSR_STEPS", 40), 4, 256);
        static const float qcut = envf("SM64DS_SSR_QUARTER", 0.0f), thick = envf("SM64DS_SSR_THICK", 1.0f);
        SSRParams sp{};
        std::memcpy(sp.proj, in.proj, sizeof sp.proj);
        for (int k = 0; k < 3; ++k) { sp.sky[k] = in.sky[k]; sp.w0[k] = in.view[k]; sp.up[k] = in.view[3 + k]; sp.w2[k] = in.view[6 + k]; }   // (eye -> world rows)
        sp.sky[3] = in.sky_out ? 1.0f : 0.0f;
        std::memcpy(sp.player, in.player, sizeof sp.player);
        sp.size[0] = (float)w; sp.size[1] = (float)h;
        sp.xscale = in.xscale > 0 ? in.xscale : 1.0f;
        sp.bias = 0.6f;
        sp.frame = (uint32_t)_frame;
        sp.steps = steps;
        sp.qcut = qcut;
        sp.thick = thick;
        sp.show = (uint32_t)envf("SM64DS_SSR_SHOW", 0);
        sp.levels = (int)_ssr_hz.mipmapLevelCount;
        sp.blur = envf("SM64DS_SSR_BLUR", 1.0f);
        sp.first = ss_first ? 1.0f : 0.0f;
        sp.cap = _miss_cap;
        const int qw = (int)_ssr_dep.width, qh = (int)_ssr_dep.height;
        if (cur.pixelFormat == _ssr_mip.pixelFormat && cur.sampleCount == 1) {   // the picture with mipmaps, for the blur
            id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
            [b copyFromTexture:cur sourceSlice:0 sourceLevel:0 toTexture:_ssr_mip destinationSlice:0 destinationLevel:0 sliceCount:1 levelCount:1];
            [b generateMipmapsForTexture:_ssr_mip];
            if (ss_first) [b fillBuffer:_miss range:NSMakeRange(0, 4) value:0];   // (the list's count)
            [b endEncoding];
        } else if (ss_first) {
            id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
            [b fillBuffer:_miss range:NSMakeRange(0, 4) value:0];
            [b endEncoding];
        }
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        sm64ds_bind_samplers(_dev, e);   // (the Slang shaders' samplers)
        [e setBuffer:_miss offset:0 atIndex:8];
        [e setBytes:&sp length:sizeof sp atIndex:0];
        [e setTexture:in.pos atIndex:0];
        [e setTexture:_ssr_dep atIndex:1];
        for (int rep_ = pass_repeat("ssr_prep"); rep_-- > 0;) dispatch(e, _ssr_prep, qw, qh);
        [e memoryBarrierWithScope:MTLBarrierScopeTextures];
        for (NSUInteger l = 0; l < _ssr_hz_lv.count; ++l) {   // the min-depth pyramid, a level at a time
            [e setTexture:l ? _ssr_hz_lv[l - 1] : _ssr_dep atIndex:0];
            [e setTexture:_ssr_hz_lv[l] atIndex:1];
            dispatch(e, _ssr_hiz, (int)_ssr_hz_lv[l].width, (int)_ssr_hz_lv[l].height);
            [e memoryBarrierWithScope:MTLBarrierScopeTextures];
        }
        [e setTexture:cur atIndex:0];
        [e setTexture:in.pos atIndex:1];
        [e setTexture:in.nrm atIndex:2];
        {   // what a ray meets off the screen: the scene's triangles' colours by the way they face (scene::reflect_env)
            float env[7][4] = {};
            const float *V = in.view;   // (eye -> world: world = (dot(V[0..2], e - wt), ...); the camera, e = 0)
            const float cam[3] = {-(V[0] * V[9] + V[1] * V[10] + V[2] * V[11]), -(V[3] * V[9] + V[4] * V[10] + V[5] * V[11]),
                                  -(V[6] * V[9] + V[7] * V[10] + V[8] * V[11])};
            float lw[3];
            for (int r = 0; r < 3; ++r) lw[r] = V[r * 3] * in.light[0] + V[r * 3 + 1] * in.light[1] + V[r * 3 + 2] * in.light[2];
            const float ll = std::sqrt(lw[0] * lw[0] + lw[1] * lw[1] + lw[2] * lw[2]);
            if (ll > 1e-6f) for (float &x : lw) x /= ll;
            if (!ss_first && in.rt_verts && in.rt_cols && in.rt_tris) scene::reflect_env(   // (unused by Ray traced's first look: the rays find those)
               in.rt_verts, in.rt_cols, in.rt_tris, cam, in.light_on && ll > 1e-6f ? lw : nullptr, env);
            static const bool trace = std::getenv("SM64DS_SSR_TRACE") != nullptr;   // debugging: the colours off the screen
            if (trace)
                std::fprintf(stderr, "ssr env %llu: +x %.2f %.2f %.2f -x %.2f %.2f %.2f +y %.2f %.2f %.2f -y %.2f %.2f %.2f +z %.2f %.2f %.2f -z %.2f %.2f %.2f all %.2f %.2f %.2f (%u tris)\n",
                             (unsigned long long)_frame, env[0][0], env[0][1], env[0][2], env[1][0], env[1][1], env[1][2], env[2][0], env[2][1], env[2][2],
                             env[3][0], env[3][1], env[3][2], env[4][0], env[4][1], env[4][2], env[5][0], env[5][1], env[5][2], env[6][0], env[6][1], env[6][2], in.rt_tris);
            [e setBytes:env length:sizeof env atIndex:7];
        }
        [e setTexture:_ssr_dep atIndex:3];
        if (qcut <= 1.0f) {
            [e setTexture:_ssr_qref atIndex:4];
            [e setTexture:_ssr_mip atIndex:5];
            [e setTexture:_ssr_hz atIndex:6];
            for (int rep_ = pass_repeat("ssr_q"); rep_-- > 0;) dispatch(e, _ssr_q, qw, qh);
            [e memoryBarrierWithScope:MTLBarrierScopeTextures];
        }
        [e setTexture:_ssr_qref atIndex:4];
        [e setTexture:_ssred atIndex:5];
        [e setTexture:_ssr_mip atIndex:6];
        [e setTexture:_ssr_hz atIndex:7];
        for (int rep_ = pass_repeat("ssr"); rep_-- > 0;) dispatch(e, _ssr, w, h);
        [e endEncoding];
        ss_found = ss_first;   // (for the ray pass: the misses to trace)
        cur = _ssred;
    }
    // ray tracing (only for the ray-traced options: with none of them on, no ray work at all -- no scene built)
    static const uint32_t rt_mask = std::getenv("SM64DS_RT_MASK") ? (uint32_t)std::strtoul(std::getenv("SM64DS_RT_MASK"), nullptr, 0) : ~0u;   // debugging
    const uint32_t flags = ((in.shadows && in.light_on ? 1u : 0u) | (in.ao == 1 ? 2u : 0u) | (in.reflections == 1 && !ss_found ? 4u : 0u) |
                           (in.shadows && in.lamp_n > 0 ? 16u : 0u) | (in.shadows && in.overhead ? 32u : 0u)) & rt_mask;
    static const bool build_only = std::getenv("SM64DS_RT_BUILD_ONLY") != nullptr;
    static const bool no_detail = std::getenv("SM64DS_RT_NODETAIL") != nullptr;   // debugging: occlusion sparse everywhere   // debugging: the scene's build, no rays
    if (_rt_ok && build_only) [self buildAccel:cb verts:in.rt_verts count:in.rt_tris];
    // Ambient occlusion: Screen space -- in the ray pass when it runs anyway (flags 128), else a pass of its own
    // (ssao_kernel) and the denoiser after it. Its strength: SM64DS_SSAO_STRENGTH (testing), its samples SM64DS_SSAO_N
    const bool ssao = in.ao == 2 && _ssao_prep && _ssao && _ssao_resolve && _ssao_fresh;
    const bool traced = _rt_ok && flags && !build_only;
    static const float ss_strength = std::getenv("SM64DS_SSAO_STRENGTH") ? std::strtof(std::getenv("SM64DS_SSAO_STRENGTH"), nullptr) : 1.25f;
    static const uint32_t ss_n = std::getenv("SM64DS_SSAO_N") ? (uint32_t)std::clamp(std::atoi(std::getenv("SM64DS_SSAO_N")), 1, 32) : 8u;
    if (!traced && !ssao) _ao_reset = true;   // (the occlusion's history: none from before a gap)
    // the occlusion's history (shade_kernel's AOHist): buffer 1, textures 5 and 6 (shade_on 0: no traced shade term)
    using HistP = AOHist;
    auto fill_hist = [&](HistP &hp, bool shade_on) {
        hp = HistP{};
        hp.q1 = std::getenv("SM64DS_GRASS_AO_FULL") ? 1.0f : 0.0f;
        hp.q2 = std::getenv("SM64DS_GRASS_AO_KEEP") ? std::strtof(std::getenv("SM64DS_GRASS_AO_KEEP"), nullptr) : 0.0f;   // (testing: the share of its ground's occlusion grass keeps)   // (comparisons: grass takes its ground's whole occlusion, as before)
        static const bool no_hist = std::getenv("SM64DS_AO_NOHIST") != nullptr;   // testing: each frame its own
        std::memcpy(hp.proj, in.proj, sizeof hp.proj);
        if (_ao_reset || in.cut) std::memcpy(_ao_view, in.view, sizeof _ao_view);
        for (int k = 0; k < 3; ++k) { hp.w0[k] = in.view[k]; hp.w1[k] = in.view[3 + k]; hp.w2[k] = in.view[6 + k]; hp.wt[k] = in.view[9 + k]; hp.pt[k] = _ao_view[9 + k]; }
        {   // the last frame's world -> eye: its eye -> world turned round (not the transpose: the game's matrix is not orthonormal)
            const float *m = _ao_view;
            const double a = m[0], b = m[1], c = m[2], d = m[3], e2 = m[4], f = m[5], g = m[6], hh = m[7], i = m[8];
            const double det = a * (e2 * i - f * hh) - b * (d * i - f * g) + c * (d * hh - e2 * g);
            const double inv[9] = {(e2 * i - f * hh) / det, (c * hh - b * i) / det, (b * f - c * e2) / det,
                                   (f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det,
                                   (d * hh - e2 * g) / det, (b * g - a * hh) / det, (a * e2 - b * d) / det};
            float *P[3] = {hp.p0, hp.p1, hp.p2};
            for (int r = 0; r < 3; ++r)
                for (int c2 = 0; c2 < 3; ++c2) P[r][c2] = (float)inv[c2 * 3 + r];
        }
        hp.size[0] = (float)w; hp.size[1] = (float)h;
        hp.xscale = in.xscale > 0 ? in.xscale : 1.0f;
        hp.valid = _ao_reset || in.cut || no_hist ? 0.0f : 1.0f;
        static const float clampw = std::getenv("SM64DS_AO_CLAMP") ? std::strtof(std::getenv("SM64DS_AO_CLAMP"), nullptr) : 0.03f;   // (testing)
        static const float maxf = std::getenv("SM64DS_AO_FRAMES") ? std::strtof(std::getenv("SM64DS_AO_FRAMES"), nullptr) : 12.0f;
        hp.clampw = clampw;
        hp.shade_on = shade_on || std::getenv("SM64DS_SHADE_GATHER") ? 1.0f : 0.0f;
        hp.maxframes = maxf;
        hp.pad0 = std::getenv("SM64DS_AO_SHOWHIST") ? std::strtof(std::getenv("SM64DS_AO_SHOWHIST"), nullptr) : 0.0f;   // debugging: red, the frames kept
        hp.pad1 = std::getenv("SM64DS_AO_GATHER") ? std::strtof(std::getenv("SM64DS_AO_GATHER"), nullptr) : 0.0f;   // testing: 3 the old 3x3 gather
        _ao_reset = false;
        std::memcpy(_ao_view, in.view, sizeof _ao_view);
    };
    auto set_hist = [&](id<MTLComputeCommandEncoder> e, bool shade_on) {
        HistP hp;
        fill_hist(hp, shade_on);
        [e setBytes:&hp length:sizeof hp atIndex:1];
        [e setTexture:_ao_hist[_ao_cur] atIndex:5];
        [e setTexture:_ao_hist[_ao_cur ^ 1] atIndex:6];
        _ao_cur ^= 1;
    };
    static const bool no_denoise = std::getenv("SM64DS_RT_NODENOISE") != nullptr;   // debugging: its cost
    id<MTLTexture> ssao_tex = nil;   // (after_kernel multiplies it in)
    if (ssao && !traced) {
        // no history (the first picture, a cut, switched on): that picture takes the samples of the frames the history
        // keeps (12 x 8) at once, as if it had them -- else the first picture is one frame's 8, grainier than the next
        // ones (the first-picture rule: it shows what every later one does). One picture's cost, ~10 ms at 3024 wide.
        static const bool no_hist_ss = std::getenv("SM64DS_AO_NOHIST") != nullptr;
        static const uint32_t warm = std::getenv("SM64DS_SSAO_WARM") ? (uint32_t)std::clamp(std::atoi(std::getenv("SM64DS_SSAO_WARM")), 1, 16) : 12u;
        const bool fresh_start = (_ao_reset || in.cut) && !no_hist_ss && warm > 1;
        SSAOParams sp{};   // ssao_kernel's
        std::memcpy(sp.proj, in.proj, sizeof sp.proj);
        sp.size[0] = (float)w; sp.size[1] = (float)h;
        sp.xscale = in.xscale > 0 ? in.xscale : 1.0f;
        sp.radius = 26.0f;
        sp.strength = ss_strength;
        sp.frame = (uint32_t)_frame;
        sp.n = fresh_start ? ss_n * warm : ss_n;
        static const float hmin = std::getenv("SM64DS_SSAO_HMIN") ? std::strtof(std::getenv("SM64DS_SSAO_HMIN"), nullptr) : 2.0f;
        sp.pad = hmin;
        auto envf = [](const char *k, float d) { const char *v = std::getenv(k); return v ? std::strtof(v, nullptr) : d; };
        static const float cap = envf("SM64DS_SSAO_CAP", 0.2f), hmin_m = envf("SM64DS_SSAO_HMIN_MODEL", 0.3f), ramp = envf("SM64DS_SSAO_RAMP", 1.5f);
        sp.cap = cap; sp.hmin_model = hmin_m; sp.ramp = ramp;
        // a model's pixels (characters and smooth-normal objects: their history keeps little): 24 samples a frame, not
        // 8 -- at 8 the grain showed as speckles on buttons, gloves and shirts; 24 measures as
        // smooth as no occlusion at all, ~+0.2 ms with a close-up character at 2048x1536. (A wider edge-aware smoothing in
        // ssao_resolve_kernel instead left stripy bright patches on twisting cloth.) SM64DS_SSAO_MODEL_N: testing
        static const uint32_t model_n = (uint32_t)std::clamp(std::getenv("SM64DS_SSAO_MODEL_N") ? std::atoi(std::getenv("SM64DS_SSAO_MODEL_N")) : 24, 1, 64);
        sp.model_n = model_n;
        const int qw = (int)_ssao_fresh.width, qh = (int)_ssao_fresh.height;
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        [e setTexture:in.pos atIndex:0];
        [e setTexture:in.nrm atIndex:1];
        [e setTexture:_ssao_g atIndex:2];
        for (int rep_ = pass_repeat("ssao_prep"); rep_-- > 0;) dispatch(e, _ssao_prep, qw, qh);
        [e setTexture:_ssao_g atIndex:0];
        [e setTexture:_ssao_fresh atIndex:1];
        [e setBytes:&sp length:sizeof sp atIndex:0];
        for (int rep_ = pass_repeat("ssao"); rep_-- > 0;) dispatch(e, _ssao, qw, qh);
        HistP hp;
        fill_hist(hp, false);
        hp.q3 = fresh_start ? (float)warm : 0.0f;
        [e setTexture:_ssao_fresh atIndex:0];
        [e setTexture:_ssao_g atIndex:1];
        [e setTexture:_ssao_hist[_ssao_cur] atIndex:2];
        [e setTexture:_ssao_hist[_ssao_cur ^ 1] atIndex:3];
        [e setBytes:&hp length:sizeof hp atIndex:0];
        for (int rep_ = pass_repeat("ssao_resolve"); rep_-- > 0;) dispatch(e, _ssao_resolve, qw, qh);
        [e endEncoding];
        ssao_tex = _ssao_hist[_ssao_cur ^ 1];
        _ssao_cur ^= 1;
    }
    // Reflections: Ray traced after the screen's first look (ss_found): only its misses traced, by rtrefl_kernel -- not
    // the full ray pass (rt_kernel), which runs only for the other traced options
    const bool rt_refl = ss_found && _rtrefl && _rtrefl_args && !build_only;
    if (traced || rt_refl) {
        [self buildAccel:cb verts:in.rt_verts count:in.rt_tris];
        if (_accel) {
            RTParams p{};
            std::memcpy(p.proj, in.proj, sizeof p.proj);
            for (int k = 0; k < 3; ++k) p.light[k] = in.light[k];
            p.light[3] = in.light_on ? 1.0f : 0.0f;
            for (int k = 0; k < 4; ++k) p.sky[k] = in.sky[k];
            p.size[0] = (float)w; p.size[1] = (float)h;
            p.ao_radius = 26.0f;
            p.bias = 0.6f;
            static const uint32_t ao_rays = std::getenv("SM64DS_AO_RAYS") ? (uint32_t)std::clamp(std::atoi(std::getenv("SM64DS_AO_RAYS")), 1, 7) : 0u;   // testing
            p.flags = flags | (no_detail ? 64u : 0u) | (ao_rays << 8) | (ssao ? 128u : 0u);
            p.frame = _frame;
            static const float shadow_env = std::getenv("SM64DS_SHADOW_STRENGTH") ? std::strtof(std::getenv("SM64DS_SHADOW_STRENGTH"), nullptr) : 0.42f;   // (debugging: shadows darker to see)
            p.shadow_strength = shadow_env;
            p.ao_strength = ssao ? ss_strength : 0.6f;
            p.xscale = in.xscale > 0 ? in.xscale : 1.0f;
            p.ntri = _accel && in.rt_cols && in.rt_tris ? in.rt_tris : 0;
            p.nlamp = (uint32_t)std::clamp(in.lamp_n, 0, 4);
            static const bool nan_debug = std::getenv("SM64DS_NAN_DEBUG") != nullptr;
            p.pad2 = nan_debug ? 1.0f : 0.0f;
            std::memcpy(p.lamp, in.lamps, sizeof p.lamp);
            std::memcpy(p.air, in.air, sizeof p.air);
            for (int i = 0; i < std::min(in.drop_n, 32); ++i)
                for (int k = 0; k < 3; ++k) { p.drop[i * 2][k] = in.drop[i][k]; p.drop[i * 2 + 1][k] = in.drop[i][3 + k]; p.drop[i * 2][3] = 1; p.drop[i * 2 + 1][3] = in.drop_round[i] ? 1 : 0; }
            for (int k = 0; k < 3; ++k) { p.w0[k] = in.view[k]; p.w1[k] = in.view[3 + k]; p.w2[k] = in.view[6 + k]; p.wt[k] = in.view[9 + k]; }
            std::memcpy(p.player, in.player, sizeof p.player);
            // the rough glossy surfaces' reflections a quarter as often (refl_kernel), from this roughness up
            // (SM64DS_QREFL_ROUGH: the cut, 2 none -- every pixel its own, as before)
            static const float qcut = std::getenv("SM64DS_QREFL_ROUGH") ? (float)std::atof(std::getenv("SM64DS_QREFL_ROUGH")) : 0.3f;
            const bool qrefl = (p.flags & 4) && _refl && qcut <= 1.0f;
            p.qrefl[0] = qrefl ? 1.0f : 0.0f;
            p.qrefl[1] = qcut;
            jump_shadow_range(p.jump[0], p.jump[1]);   // (a jumping player's shadow turning straight down)
            p.qrefl[2] = grass_shadow_skip();   // (grass: what stands this close toward the sun casts no shadow on it)
            if (qrefl && (!_qref || (int)_qref.width != (w + 1) / 2 || (int)_qref.height != (h + 1) / 2)) {
                MTLTextureDescriptor *qd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:(w + 1) / 2 height:(h + 1) / 2 mipmapped:NO];
                qd.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
                qd.storageMode = MTLStorageModePrivate;
                _qref = [_dev newTextureWithDescriptor:qd];
            }
            if (rt_refl) {   // (first: the ray pass, if it runs, shades the reflections as it did the traced ones)
                id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
                [e setBuffer:_miss offset:0 atIndex:0];
                [e setBuffer:_miss_args offset:0 atIndex:1];
                [e setBytes:&_miss_cap length:sizeof _miss_cap atIndex:2];
                [e setComputePipelineState:_rtrefl_args];
                [e dispatchThreads:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
                [e memoryBarrierWithScope:MTLBarrierScopeBuffers];
                [e setTexture:pre_ssr atIndex:0];
                [e setTexture:in.pos atIndex:1];
                [e setTexture:in.nrm atIndex:2];
                [e setTexture:_ssred atIndex:3];
                [e setAccelerationStructure:_accel atBufferIndex:0];
                [e setBytes:&p length:sizeof p atIndex:1];
                static const uint32_t none_col = 0x808080u;
                static const float none_v[9] = {0};
                if (p.ntri) {
                    [e setBuffer:[self pooled:in.rt_cols bytes:(NSUInteger)p.ntri * sizeof(uint32_t) cb:cb] offset:0 atIndex:2];
                    [e setBuffer:_vb offset:0 atIndex:3];
                } else {
                    [e setBytes:&none_col length:sizeof none_col atIndex:2];
                    [e setBytes:none_v length:sizeof none_v atIndex:3];
                }
                [e setBuffer:_miss offset:0 atIndex:4];
                [e setBytes:&_miss_cap length:sizeof _miss_cap atIndex:5];
                [e setComputePipelineState:_rtrefl];
                for (int rep_ = pass_repeat("rtrefl"); rep_-- > 0;)
                    [e dispatchThreadgroupsWithIndirectBuffer:_miss_args indirectBufferOffset:0 threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
                [e endEncoding];
            }
            if (traced) {
                id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
                [e setTexture:cur atIndex:0];
                [e setTexture:in.pos atIndex:1];
                [e setTexture:in.nrm atIndex:2];
                [e setTexture:_lit atIndex:3];
                [e setTexture:cur atIndex:4];
                [e setTexture:_shade_tex atIndex:5];
                [e setAccelerationStructure:_accel atBufferIndex:0];
                static_assert(sizeof p <= 4096, "setBytes takes up to 4 KB");
                [e setBytes:&p length:sizeof p atIndex:1];
                {   // the triangles' colours, and the triangles themselves (the structure's own buffer), for reflections
                    static const uint32_t none_col = 0x808080u;
                    static const float none_v[9] = {0};
                    if (p.ntri) {
                        id<MTLBuffer> cb2 = [self pooled:in.rt_cols bytes:(NSUInteger)p.ntri * sizeof(uint32_t) cb:cb];
                        [e setBuffer:cb2 offset:0 atIndex:2];
                        [e setBuffer:_vb offset:0 atIndex:3];
                    } else {
                        [e setBytes:&none_col length:sizeof none_col atIndex:2];
                        [e setBytes:none_v length:sizeof none_v atIndex:3];
                    }
                }
                if (qrefl) {   // (first: rt_kernel reads it)
                    [e setTexture:cur atIndex:0];
                    [e setTexture:in.pos atIndex:1];
                    [e setTexture:in.nrm atIndex:2];
                    [e setTexture:_qref atIndex:3];
                    for (int rep_ = pass_repeat("refl"); rep_-- > 0;) dispatch(e, _refl, (w + 1) / 2, (h + 1) / 2);
                    [e memoryBarrierWithScope:MTLBarrierScopeTextures];
                    [e setTexture:cur atIndex:0];
                    [e setTexture:in.pos atIndex:1];
                    [e setTexture:in.nrm atIndex:2];
                    [e setTexture:_lit atIndex:3];
                }
                [e setTexture:qrefl ? _qref : _lit atIndex:6];   // (unread when off: any texture of the type)
                for (int rep_ = pass_repeat("rt"); rep_-- > 0;) dispatch(e, _rt, w, h);
                [e setTexture:_lit atIndex:0];
                [e setTexture:_shade_tex atIndex:1];
                [e setTexture:in.pos atIndex:2];
                [e setTexture:in.nrm atIndex:3];
                [e setTexture:_shaded atIndex:4];
                {   // (the 2x2's pixel the occlusion was traced at: rt_kernel's, by the frame)
                    const uint32_t aopix[2] = {(uint32_t)p.frame & 1u, ((uint32_t)p.frame >> 1) & 1u};
                    [e setBytes:aopix length:sizeof aopix atIndex:0];
                }
                // (a traced shade term: the sun's rays, lamps, overhead, or blocks' and jumpers' patches -- these come
                //  with flags 1 or 32; else rt_kernel leaves every pixel's shade at 1)
                set_hist(e, (p.flags & (1u | 16u | 32u)) != 0);
                [e setTexture:post_cover(_dev, in) atIndex:7];   // (see-through things in front: not shaded -- shade_kernel)
                for (int rep_ = pass_repeat("shade"); rep_-- > 0;) if (!no_denoise) dispatch(e, _shade, w, h);
                [e endEncoding];
                cur = no_denoise ? _lit : _shaded;
            }
        }
    }
    // cel shading's ink outlines (outline_kernel: no rays)
    if (in.outlines && _outline && _outlined) {
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        [e setTexture:cur atIndex:0];
        [e setTexture:in.pos atIndex:1];
        [e setTexture:in.nrm atIndex:2];
        [e setTexture:_outlined atIndex:3];
        for (int rep_ = pass_repeat("outline"); rep_-- > 0;) dispatch(e, _outline, w, h);
        [e endEncoding];
        cur = _outlined;
    }
    // under water
    if (in.water[0] > 0.5f && _water) {
        WaterP wp{};   // water_kernel's
        wp.a[0] = in.time; wp.a[1] = in.water[1]; wp.a[2] = h / 192.0f; wp.a[3] = in.water[2];
        std::memcpy(wp.tint, in.water_tint, sizeof wp.tint);
        std::memcpy(wp.absorb, in.water_abs, sizeof wp.absorb);
        wp.surf[0] = in.water[3]; wp.surf[1] = in.water[3] > -1e8f ? 1.0f : 0.0f;
        for (int k = 0; k < 3; ++k) { wp.r0[k] = in.view[k]; wp.r1[k] = in.view[3 + k]; wp.r2[k] = in.view[6 + k]; wp.t[k] = in.view[9 + k]; }
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        sm64ds_bind_samplers(_dev, e);   // (the Slang shaders' samplers)
        [e setTexture:cur atIndex:0];
        [e setTexture:in.pos atIndex:1];
        [e setTexture:_watered atIndex:2];
        [e setBytes:&wp length:sizeof wp atIndex:0];
        for (int rep_ = pass_repeat("water"); rep_-- > 0;) dispatch(e, _water, w, h);
        [e endEncoding];
        cur = _watered;
    }
    // heat haze
    if (in.haze && _haze) {
        const float hp[4] = {in.time, in.haze >= 1 ? in.lava_w : 0.0f, in.haze >= 2 ? 1.0f : 0.0f, h / 192.0f};
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        sm64ds_bind_samplers(_dev, e);   // (the Slang shaders' samplers)
        [e setTexture:cur atIndex:0];
        [e setTexture:in.pos atIndex:1];
        [e setTexture:_hazed atIndex:2];
        [e setBytes:hp length:sizeof hp atIndex:0];
        for (int rep_ = pass_repeat("haze"); rep_-- > 0;) dispatch(e, _haze, w, h);
        [e endEncoding];
        cur = _hazed;
    }
    // depth of field, the silhouette and the level's colour look, in one pass (after_kernel), before the light shafts and
    // the bloom. Depth of field's blur first: a quarter-size copy weighted by distance, blurred
    const bool dof_on = in.dof[2] > 0.001f && _dof_down;
    const bool sil_on = in.silhouette && _sil_share && in.player_z && in.player_z.width == (NSUInteger)w && in.player_z.height == (NSUInteger)h;
    const bool glow_on = in.mg_glow && in.player_z && in.player_z.width == (NSUInteger)w && in.player_z.height == (NSUInteger)h &&
                         in.glow_out && in.glow_out.width == (NSUInteger)w && in.glow_out.height == (NSUInteger)h;
    const bool adapt_on = in.adapt[0] > 0 && _adapt;
    if (sil_on) {   // how much of each player is hidden: after_kernel shows the silhouette only when a good part is
        id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
        [b fillBuffer:_sil_n range:NSMakeRange(0, _sil_n.length) value:0];
        [b endEncoding];
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        [e setTexture:in.pos atIndex:0];
        [e setTexture:in.nrm atIndex:1];
        [e setTexture:in.player_z atIndex:2];
        [e setBytes:in.stand length:sizeof in.stand atIndex:0];
        [e setBuffer:_sil_n offset:0 atIndex:1];
        for (int rep_ = pass_repeat("silshare"); rep_-- > 0;) dispatch(e, _sil_share, (w + 1) / 2, (h + 1) / 2);
        [e endEncoding];
        if (static const bool tr = std::getenv("SM64DS_SIL_TRACE") != nullptr; tr) {   // (a batch run's: a picture at a time)
            id<MTLBuffer> n = _sil_n;
            [cb addCompletedHandler:^(id<MTLCommandBuffer>) {
                const uint32_t *k = (const uint32_t *)n.contents;
                std::fprintf(stderr, "sil share:");
                for (int i = 0; i < 4; ++i) if (k[i * 2]) std::fprintf(stderr, " p%d %.3f of %u", i, k[i * 2 + 1] / (double)k[i * 2], k[i * 2]);
                std::fprintf(stderr, "\n");
            }];
        }
    }
    if (adapt_on) {   // eye adaptation: the picture's brightness and the eye's, following it (adapt_kernel) -- after_kernel applies it
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        sm64ds_bind_samplers(_dev, e);   // (the Slang shaders' samplers)
        [e setTexture:cur atIndex:0];
        [e setTexture:_adapt_tex[_adapt_i] atIndex:1];
        [e setTexture:_adapt_tex[_adapt_i ^ 1] atIndex:2];
        [e setBytes:in.adapt length:sizeof in.adapt atIndex:0];
        dispatch(e, _adapt, 1, 1);
        [e endEncoding];
        _adapt_i ^= 1;
    }
    if ((dof_on || sil_on || in.grade_on || glow_on || ssao_tex || adapt_on) && _after_k) {
        if (dof_on) {
            id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        sm64ds_bind_samplers(_dev, e);   // (the Slang shaders' samplers)
            [e setTexture:cur atIndex:0];
            [e setTexture:in.pos atIndex:1];
            [e setTexture:_dof_qa atIndex:2];
            [e setBytes:in.dof length:sizeof in.dof atIndex:0];
            dispatch(e, _dof_down, (int)_dof_qa.width, (int)_dof_qa.height);
            [e endEncoding];
            static MPSImageGaussianBlur *dof_blur;
            static float dof_sigma;
            const float sigma = std::max(1.0f, h / 600.0f);   // (quarter size: about 7 pixels of the whole at 1080)
            if (!dof_blur || dof_sigma != sigma) { dof_blur = [[MPSImageGaussianBlur alloc] initWithDevice:_dev sigma:sigma]; dof_sigma = sigma; }
            [dof_blur encodeToCommandBuffer:cb sourceTexture:_dof_qa destinationTexture:_dof_qb];
        }
        const uint32_t fl[4] = {dof_on ? 1u : 0u, sil_on ? 1u : 0u, in.grade_on ? 1u : 0u, glow_on ? (in.glow_gold ? 2u : 1u) : 0u};
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        sm64ds_bind_samplers(_dev, e);   // (the Slang shaders' samplers)
        [e setTexture:cur atIndex:0];
        [e setTexture:in.pos atIndex:1];
        [e setTexture:_dof_qb atIndex:2];
        [e setTexture:sil_on || glow_on ? in.player_z : in.pos atIndex:3];   // (unread when off: any texture)
        [e setTexture:in.nrm atIndex:4];
        [e setTexture:_after atIndex:5];
        [e setTexture:glow_on ? in.glow_out : in.pos atIndex:6];   // (unwritten when off: any texture)
        [e setBytes:in.dof length:sizeof in.dof atIndex:0];
        [e setBytes:in.grade length:sizeof in.grade atIndex:1];
        [e setBytes:fl length:sizeof fl atIndex:2];
        [e setTexture:ssao_tex ? ssao_tex : in.pos atIndex:7];   // (unread when off: any texture)
        const float aop[4] = {ssao_tex ? 1.0f : 0.0f, adapt_on ? 1.0f : 0.0f, 0, 0};
        [e setBytes:aop length:sizeof aop atIndex:3];
        [e setBytes:in.stand length:sizeof in.stand atIndex:4];
        [e setBuffer:_sil_n offset:0 atIndex:5];   // (unread when the silhouette is off)
        [e setTexture:adapt_on ? _adapt_tex[_adapt_i] : in.pos atIndex:8];   // (the state just written; unread when off)
        dispatch(e, _after_k, w, h);
        [e endEncoding];
        cur = _after;
    }
    // the ground pounds' shockwaves (Graphics -> Ground-pound shockwave; wave_kernel): a ripple across the ground
    if (in.wave_n > 0 && _wave) {
        const float cnt[4] = {(float)in.wave_n, 0, 0, 0};
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        sm64ds_bind_samplers(_dev, e);   // (the Slang shaders' samplers)
        [e setTexture:cur atIndex:0];
        [e setTexture:in.pos atIndex:1];
        [e setTexture:_waved atIndex:2];
        [e setBytes:in.waves length:sizeof in.waves atIndex:0];
        [e setBytes:in.up length:sizeof in.up atIndex:1];
        [e setBytes:cnt length:sizeof cnt atIndex:2];
        dispatch(e, _wave, w, h);
        [e endEncoding];
        cur = _waved;
    }
    // light shafts indoors (Graphics -> Light shafts): the stained-glass windows' beams, the lamps' glow (shafts_kernel)
    if (in.shafts > 0 && (in.win_n > 0 || in.lamp_n > 0) && _shafts) {
        const float cnt[4] = {(float)in.win_n, (float)in.lamp_n, in.shafts, 0};
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        sm64ds_bind_samplers(_dev, e);   // (the Slang shaders' samplers)
        [e setTexture:cur atIndex:0];
        [e setTexture:in.pos atIndex:1];
        [e setTexture:in.nrm atIndex:2];
        [e setTexture:_shafted atIndex:3];
        [e setBytes:in.win length:sizeof in.win atIndex:0];
        [e setBytes:in.lamps length:sizeof in.lamps atIndex:1];
        [e setBytes:cnt length:sizeof cnt atIndex:2];
        dispatch(e, _shafts, w, h);
        [e endEncoding];
        cur = _shafted;
    }
    // light shafts from the sun, before the bloom (so their brightest glow too)
    if (in.sun_on > 0.001f && _rays && _sun && _sunvis) {
        const float sp[4] = {in.sun_uv[0], in.sun_uv[1], in.sun_on, (float)w / (float)h};
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        sm64ds_bind_samplers(_dev, e);   // (the Slang shaders' samplers)
        [e setTexture:cur atIndex:0];
        [e setTexture:in.pos atIndex:1];
        [e setTexture:_rays_tex atIndex:2];
        [e setBytes:sp length:sizeof sp atIndex:0];
        dispatch(e, _rays, (int)_rays_tex.width, (int)_rays_tex.height);
        [e setTexture:cur atIndex:0];
        [e setTexture:in.pos atIndex:1];
        [e setTexture:_sunvis_tex atIndex:2];
        [e setBytes:sp length:sizeof sp atIndex:0];
        dispatch(e, _sunvis, 1, 1);
        [e endEncoding];
        e = [cb computeCommandEncoder];
        sm64ds_bind_samplers(_dev, e);   // (the Slang shaders' samplers)
        [e setTexture:cur atIndex:0];
        [e setTexture:_rays_tex atIndex:1];
        [e setTexture:in.pos atIndex:2];
        [e setTexture:_rayed atIndex:3];
        [e setBytes:sp length:sizeof sp atIndex:0];
        [e setBytes:&in.time length:sizeof in.time atIndex:1];
        [e setTexture:_sunvis_tex atIndex:4];
        [e setBytes:&in.sun_glare length:sizeof in.sun_glare atIndex:2];
        for (int rep_ = pass_repeat("sun"); rep_-- > 0;) dispatch(e, _sun, w, h);
        [e endEncoding];
        cur = _rayed;
    }
    // bloom
    if (in.bloom > 0) {
        const float threshold = 0.92f, k = in.bloom == 1 ? 0.45f : 0.95f;
        // (tried: blurred at a quarter size with half the sigma -- 0.2 ms less at full screen, but small bright points'
        //  glow up to 29 levels apart: not worth it)
        id<MTLTexture> ba = _bloom_a, bb = _bloom_b;
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        sm64ds_bind_samplers(_dev, e);   // (the Slang shaders' samplers)
        [e setTexture:cur atIndex:0];
        [e setTexture:ba atIndex:1];
        [e setBytes:&threshold length:sizeof threshold atIndex:0];
        dispatch(e, _bright, (int)ba.width, (int)ba.height);
        [e endEncoding];
        static MPSImageGaussianBlur *blur_cached;   // (made again only when its sigma changes: it was made each picture)
        static float blur_sigma;
        const float sigma = std::max(2.0f, h / 140.0f);
        if (!blur_cached || blur_sigma != sigma) { blur_cached = [[MPSImageGaussianBlur alloc] initWithDevice:_dev sigma:sigma]; blur_sigma = sigma; }
        [blur_cached encodeToCommandBuffer:cb sourceTexture:ba destinationTexture:bb];
        e = [cb computeCommandEncoder];
        sm64ds_bind_samplers(_dev, e);   // (the Slang shaders' samplers)
        [e setTexture:cur atIndex:0];
        [e setTexture:bb atIndex:1];
        [e setTexture:_bloomed atIndex:2];
        [e setBytes:&k length:sizeof k atIndex:0];
        for (int rep_ = pass_repeat("bloom"); rep_-- > 0;) dispatch(e, _add, w, h);
        [e endEncoding];
        cur = _bloomed;
    }
    // motion blur for fast moments (Graphics -> Motion blur; mblur_kernel): the camera's motion since the last picture
    if (in.mblur > 0 && _mblur) {
        if (_mb_have && !in.cut) {
            TMParams tp{};
            fill_tm(tp, in.view, _mb_prev, in.proj, w, h, in.xscale);
            const bool pz = in.player_z && in.player_z.width == (NSUInteger)w && in.player_z.height == (NSUInteger)h;
            const float mp[4] = {in.mblur, pz ? 1.0f : 0.0f, 0, 0};
            id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
            sm64ds_bind_samplers(_dev, e);   // (the Slang shaders' samplers)
            [e setTexture:cur atIndex:0];
            [e setTexture:in.pos atIndex:1];
            [e setTexture:pz ? in.player_z : in.pos atIndex:2];   // (unread when not there: any texture)
            [e setTexture:_mblurred atIndex:3];
            [e setBytes:&tp length:sizeof tp atIndex:0];
            [e setBytes:mp length:sizeof mp atIndex:1];
            dispatch(e, _mblur, w, h);
            [e endEncoding];
            cur = _mblurred;
        }
    }
    if (in.mblur_track) { std::memcpy(_mb_prev, in.view, sizeof _mb_prev); _mb_have = true; }
    else _mb_have = false;
    // a cannon flight (Graphics -> Cannon flight; flight_kernel): the blur out from where he heads, speed lines, wind
    // streaks, his trail
    if ((in.flight[2] > 0 || in.flight[4] > 0 || in.flight[6] > 0) && _flight) {
        struct { float a[4], b[4], seg[48][4]; } fp{};
        std::memcpy(fp.a, in.flight, sizeof fp.a);
        std::memcpy(fp.b, in.flight + 4, sizeof fp.b);
        std::memcpy(fp.seg, in.trail, sizeof fp.seg);
        const bool pz = in.player_z && in.player_z.width == (NSUInteger)w && in.player_z.height == (NSUInteger)h;
        fp.b[1] = pz ? 1.0f : 0.0f;
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        sm64ds_bind_samplers(_dev, e);
        [e setTexture:cur atIndex:0];
        [e setTexture:in.pos atIndex:1];
        [e setTexture:pz ? in.player_z : in.pos atIndex:2];
        [e setTexture:_flown atIndex:3];
        [e setBytes:&fp length:sizeof fp atIndex:0];
        dispatch(e, _flight, w, h);
        [e endEncoding];
        cur = _flown;
    }
    // MetalFX temporal: up to the window's size, detail built up over frames
    static const bool tdebug = std::getenv("SM64DS_TEMPORAL_DEBUG") != nullptr;
    static const float jsx = std::getenv("SM64DS_JIT_SX") ? std::strtof(std::getenv("SM64DS_JIT_SX"), nullptr) : 1.0f;
    static const float jsy = std::getenv("SM64DS_JIT_SY") ? std::strtof(std::getenv("SM64DS_JIT_SY"), nullptr) : 1.0f;
    static const float mvs = std::getenv("SM64DS_MV_S") ? std::strtof(std::getenv("SM64DS_MV_S"), nullptr) : 1.0f;
    static const float react = std::getenv("SM64DS_REACTIVE") ? std::strtof(std::getenv("SM64DS_REACTIVE"), nullptr) : 0.6f;
    bool upscaled = false;
    id<MTLTexture> pre_up = cur;   // (its alpha the 3D's coverage: put back after MetalFX)
    if (in.temporal && _tmv && (in.out_w > w || in.out_h > h)) {
        if (!_tscaler || _uw != in.out_w || _uh != in.out_h || (int)_tscaler.inputWidth != w || (int)_tscaler.inputHeight != h) {
            MTLFXTemporalScalerDescriptor *d = [MTLFXTemporalScalerDescriptor new];
            d.inputWidth = w;
            d.inputHeight = h;
            d.outputWidth = in.out_w;
            d.outputHeight = in.out_h;
            d.colorTextureFormat = MTLPixelFormatRGBA16Float;
            d.depthTextureFormat = MTLPixelFormatDepth32Float;
            d.motionTextureFormat = MTLPixelFormatRG16Float;
            d.outputTextureFormat = MTLPixelFormatRGBA16Float;
            static const bool no_ae = std::getenv("SM64DS_T_NOAE") != nullptr, no_rm = std::getenv("SM64DS_T_NORM") != nullptr;
            d.autoExposureEnabled = !no_ae;
            d.reactiveMaskTextureEnabled = !no_rm;
            d.reactiveMaskTextureFormat = MTLPixelFormatR8Unorm;
            // the fast upscaler now (a pause as it is made), not a slower one while it compiles behind
            d.requiresSynchronousInitialization = YES;
            _tscaler = [d newTemporalScalerWithDevice:_dev];
            if (!_tscaler) NSLog(@"MetalFX temporal scaler: not made (%dx%d -> %dx%d)", w, h, in.out_w, in.out_h);
            _uw = in.out_w;
            _uh = in.out_h;
            _up = make_tex(_dev, _uw, _uh, MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget | MTLTextureUsageShaderWrite);
            auto tex = [&](MTLPixelFormat f) {
                MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:w height:h mipmapped:NO];
                td.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
                td.storageMode = MTLStorageModePrivate;
                return [_dev newTextureWithDescriptor:td];
            };
            _t_depth = tex(MTLPixelFormatDepth32Float);
            _t_motion = tex(MTLPixelFormatRG16Float);
            _t_react = tex(MTLPixelFormatR8Unorm);
            _t_reset = true;
        }
        if (_tscaler) {
            if (in.cut) _t_reset = true;
            if (_t_reset) std::memcpy(_prev_view, in.view, sizeof _prev_view);
            TMParams tp{};
            std::memcpy(tp.proj, in.proj, sizeof tp.proj);
            for (int k = 0; k < 3; ++k) {
                tp.w0[k] = in.view[k]; tp.w1[k] = in.view[3 + k]; tp.w2[k] = in.view[6 + k]; tp.wt[k] = in.view[9 + k];
                tp.pt[k] = _prev_view[9 + k];
            }
            {   // the last frame's world -> eye: its eye -> world turned round. (Not its transpose: the
                // game's matrix is not quite orthonormal -- the transpose put a still camera's every pixel
                // half a pixel off, and the history smeared)
                const float *m = _prev_view;   // m[r*3+c]: world_r = sum_c m[r*3+c] (e - t)_c
                const double a = m[0], b = m[1], c = m[2], d = m[3], e = m[4], f = m[5], g = m[6], hh = m[7], i = m[8];
                const double det = a * (e * i - f * hh) - b * (d * i - f * g) + c * (d * hh - e * g);
                const double inv[9] = {(e * i - f * hh) / det, (c * hh - b * i) / det, (b * f - c * e) / det,
                                       (f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det,
                                       (d * hh - e * g) / det, (b * g - a * hh) / det, (a * e - b * d) / det};
                // eye_c = sum_r inv[c*3+r] world_r + t_c; the shader's: p0 * W.x + p1 * W.y + p2 * W.z
                float *P[3] = {tp.p0, tp.p1, tp.p2};
                for (int r = 0; r < 3; ++r)
                    for (int c2 = 0; c2 < 3; ++c2) P[r][c2] = (float)inv[c2 * 3 + r];
            }
            tp.size[0] = (float)w; tp.size[1] = (float)h;
            tp.xscale = in.xscale > 0 ? in.xscale : 1.0f;
            tp.reactive = react;
            MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
            rp.colorAttachments[0].texture = _t_motion;
            rp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
            rp.colorAttachments[0].storeAction = MTLStoreActionStore;
            rp.colorAttachments[1].texture = _t_react;
            rp.colorAttachments[1].loadAction = MTLLoadActionDontCare;
            rp.colorAttachments[1].storeAction = MTLStoreActionStore;
            rp.depthAttachment.texture = _t_depth;
            rp.depthAttachment.loadAction = MTLLoadActionDontCare;
            rp.depthAttachment.storeAction = MTLStoreActionStore;
            id<MTLRenderCommandEncoder> re = [cb renderCommandEncoderWithDescriptor:rp];
            [re setRenderPipelineState:_tmv];
            [re setDepthStencilState:_tdepth];
            [re setFragmentTexture:in.pos atIndex:0];
            [re setFragmentTexture:in.nrm atIndex:1];
            [re setFragmentBytes:&tp length:sizeof tp atIndex:0];
            [re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [re endEncoding];
            if (std::getenv("SM64DS_T_MVDUMP")) {   // debugging: the motion vectors' spread, read back
                const NSUInteger bpr = (NSUInteger)w * 4;
                id<MTLBuffer> mb = [_dev newBufferWithLength:bpr * h options:MTLResourceStorageModeShared];
                id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder];
                [be copyFromTexture:_t_motion sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, h, 1)
                           toBuffer:mb destinationOffset:0 destinationBytesPerRow:bpr destinationBytesPerImage:bpr * h];
                [be endEncoding];
                const int fw = w, fh = h;
                const float jx = in.jitter[0], jy = in.jitter[1];
                const bool rs = _t_reset;
                [cb addCompletedHandler:^(id<MTLCommandBuffer>) {
                    const __fp16 *m = (const __fp16 *)mb.contents;
                    double sx = 0, sy = 0, ax = 0; float mx = 0; int n = 0;
                    for (int i = 0; i < fw * fh; ++i) { const float x = m[i * 2], y = m[i * 2 + 1]; sx += x; sy += y; ax += std::fabs(x) + std::fabs(y); mx = std::max(mx, std::fabs(x) + std::fabs(y)); ++n; }
                    const float cx = m[(fh / 2 * fw + fw / 2) * 2], cy = m[(fh / 2 * fw + fw / 2) * 2 + 1];
                    std::fprintf(stderr, "mv: mean %.3f %.3f |m| %.3f max %.2f centre %.3f %.3f jitter %.3f %.3f reset %d\n", sx / n, sy / n, ax / n, mx, cx, cy, jx, jy, (int)rs);
                }];
            }
            _tscaler.colorTexture = cur;
            _tscaler.depthTexture = _t_depth;
            _tscaler.motionTexture = _t_motion;
            if (_tscaler.reactiveMaskTextureFormat != MTLPixelFormatInvalid && !std::getenv("SM64DS_T_NORM")) _tscaler.reactiveMaskTexture = _t_react;
            _tscaler.outputTexture = _up;
            _tscaler.inputContentWidth = w;
            _tscaler.inputContentHeight = h;
            _tscaler.jitterOffsetX = jsx * in.jitter[0];
            _tscaler.jitterOffsetY = jsy * in.jitter[1];
            _tscaler.motionVectorScaleX = mvs;
            _tscaler.motionVectorScaleY = mvs;
            static const bool always_reset = std::getenv("SM64DS_T_RESET") != nullptr;
            _tscaler.reset = _t_reset || always_reset;
            _tscaler.depthReversed = NO;
            for (int rep_ = pass_repeat("scale"); rep_-- > 0;) [_tscaler encodeToCommandBuffer:cb];
            if (tdebug && (_frame % 120) == 0) NSLog(@"temporal: %dx%d -> %dx%d jitter %.3f %.3f reset %d", w, h, _uw, _uh, in.jitter[0], in.jitter[1], (int)_t_reset);
            _t_reset = false;
            std::memcpy(_prev_view, in.view, sizeof _prev_view);
            cur = _up;
            upscaled = true;
        }
    } else {
        _t_reset = true;   // when it is next used: no history from before
    }
    // MetalFX: up to the window's size
    if (!upscaled && in.spatial && (in.out_w > w || in.out_h > h)) {
        if (!_scaler || _uw != in.out_w || _uh != in.out_h || (int)_scaler.inputWidth != w || (int)_scaler.inputHeight != h) {
            // (kept by size: Dynamic resolution steps between a few, and each one made anew was a pause)
            static NSMutableDictionary<NSString *, id<MTLFXSpatialScaler>> *made;
            if (!made) made = [NSMutableDictionary dictionary];
            NSString *key = [NSString stringWithFormat:@"%d,%d,%d,%d", w, h, in.out_w, in.out_h];
            _scaler = made[key];
            if (!_scaler) {
                MTLFXSpatialScalerDescriptor *d = [MTLFXSpatialScalerDescriptor new];
                d.inputWidth = w;
                d.inputHeight = h;
                d.outputWidth = in.out_w;
                d.outputHeight = in.out_h;
                d.colorTextureFormat = MTLPixelFormatRGBA16Float;
                d.outputTextureFormat = MTLPixelFormatRGBA16Float;
                d.colorProcessingMode = MTLFXSpatialScalerColorProcessingModePerceptual;
                _scaler = [d newSpatialScalerWithDevice:_dev];
                if (_scaler) {
                    if (made.count >= 16) [made removeAllObjects];   // (a window resized many times: not kept for ever)
                    made[key] = _scaler;
                }
            }
            if (!_up || (int)_up.width != in.out_w || (int)_up.height != in.out_h)
                _up = make_tex(_dev, in.out_w, in.out_h, MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget | MTLTextureUsageShaderWrite);
            _uw = in.out_w;
            _uh = in.out_h;
        }
        if (_scaler) {
            _scaler.colorTexture = cur;
            _scaler.outputTexture = _up;
            for (int rep_ = pass_repeat("scale"); rep_-- > 0;) [_scaler encodeToCommandBuffer:cb];
            cur = _up;
        }
    }
    // MetalFX keeps no alpha: the 3D's coverage put back from the picture before it, so where the 3D lies over 2D (the
    // minigames: Snowball's ball over its slope, the 3D figures) the rest stays see-through, not black (alpha_kernel)
    if (cur == _up && pre_up != _up && _alpha_k) {
        if (!_up_a || _up_a.width != _up.width || _up_a.height != _up.height)
            _up_a = make_tex(_dev, (int)_up.width, (int)_up.height, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
        id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
        [e setTexture:pre_up atIndex:0];
        [e setTexture:_up atIndex:1];
        [e setTexture:_up_a atIndex:2];
        const float jit[2] = {upscaled ? in.jitter[0] : 0.0f, upscaled ? in.jitter[1] : 0.0f};   // (temporal's: its offset)
        [e setBytes:jit length:sizeof jit atIndex:0];
        sm64ds_bind_samplers(_dev, e);
        dispatch(e, _alpha_k, (int)_up.width, (int)_up.height);
        [e endEncoding];
        cur = _up_a;
    }
    return cur;
}

@end
