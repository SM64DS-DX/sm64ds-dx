// PostFX: set-up: the passes' pipelines and textures made once (initWithDevice), the post shaders' source, whether
// it ray traces.
#include "renderer/metal/post/post_fx.h"
#include "renderer/metal/shader_lib.h"

// SM64DS_REPEAT="name=N,..." (measuring): that pass run N times -- its own cost is the rise in the picture's time
// (passes overlap on the GPU, so a trace's per-pass times are not each one's cost). Names: smap rt refl shade bloom
// scale sun water haze 3d compose c2d
int pass_repeat(const char *name) {
    static const std::string env = std::getenv("SM64DS_REPEAT") ? std::getenv("SM64DS_REPEAT") : "";
    if (env.empty()) return 1;
    const std::string key = std::string(name) + "=";
    size_t at = 0;
    while ((at = env.find(key, at)) != std::string::npos) {
        if (at == 0 || env[at - 1] == ',') return std::max(1, std::atoi(env.c_str() + at + key.size()));
        ++at;
    }
    return 1;
}

@implementation PostFX

- (instancetype)initWithDevice:(id<MTLDevice>)dev {
    if (!(self = [super init])) return nil;
    _dev = dev;
    NSError *err = nil;
    // renderer/metal/shaders/post_*.metal, compiled by the build; SM64DS_NO_SEAM_RAYS (comparisons): the copy built
    // with SM64DS_SEAM_RAYS 0, a glossy reflection's one ray, as before (a macro, not a function constant: that
    // compiles the ray tracers differently)
    id<MTLLibrary> lib = sm64ds_shader_library(dev, std::getenv("SM64DS_NO_SEAM_RAYS") ? "post1" : "post");
    if (!lib) return nil;
    _rt_ok = dev.supportsRaytracing;
    if (_rt_ok) _rt = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"rt_kernel"] error:&err];
    if (_rt_ok && !_rt) { NSLog(@"rt pipeline: %@", err); _rt_ok = false; }
    if (_rt_ok) _refl = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"refl_kernel"] error:&err];
    if (_rt_ok) _rtrefl = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"rtrefl_kernel"] error:&err];
    if (_rt_ok && !_rtrefl) NSLog(@"rtrefl pipeline: %@", err);
    if (_rt_ok) _rtrefl_args = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"rtrefl_args"] error:&err];
    _miss_args = [dev newBufferWithLength:16 options:MTLResourceStorageModePrivate];
    _bright = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"bright_kernel"] error:&err];
    _add = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"add_kernel"] error:&err];
    _shade = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"shade_kernel"] error:&err];
    _ssao = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"ssao_kernel"] error:&err];
    if (!_ssao) NSLog(@"ssao pipeline: %@", err);
    _ssao_prep = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"ssao_prep_kernel"] error:&err];
    if (!_ssao_prep) NSLog(@"ssao prep pipeline: %@", err);
    _ssao_resolve = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"ssao_resolve_kernel"] error:&err];
    if (!_ssao_resolve) NSLog(@"ssao resolve pipeline: %@", err);
    _ssr_prep = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"ssr_prep_kernel"] error:&err];
    if (!_ssr_prep) NSLog(@"ssr prep pipeline: %@", err);
    _ssr_hiz = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"ssr_hiz_kernel"] error:&err];
    if (!_ssr_hiz) NSLog(@"ssr hiz pipeline: %@", err);
    _ssr_q = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"ssr_q_kernel"] error:&err];
    if (!_ssr_q) NSLog(@"ssr quarter pipeline: %@", err);
    _ssr = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"ssr_kernel"] error:&err];
    if (!_ssr) NSLog(@"ssr pipeline: %@", err);
    _outline = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"outline_kernel"] error:&err];
    if (!_outline) NSLog(@"outline pipeline: %@", err);
    _haze = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"haze_kernel"] error:&err];
    _dof_down = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"dof_down_kernel"] error:&err];
    _after_k = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"after_kernel"] error:&err];
    _sil_share = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"sil_share_kernel"] error:&err];
    if (!_sil_share) NSLog(@"silhouette share pipeline: %@", err);
    _sil_n = [dev newBufferWithLength:8 * 4 options:MTLResourceStorageModeShared];   // (shared: SM64DS_SIL_TRACE reads it)
    _voidfill = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"voidfill_kernel"] error:&err];
    _alpha_k = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"alpha_kernel"] error:&err];
    _smap_apply = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"smap_kernel"] error:&err];
    {   // the sun's depth: no colour, depth only, both faces
        MTLRenderPipelineDescriptor *rd = [MTLRenderPipelineDescriptor new];
        rd.vertexFunction = [lib newFunctionWithName:@"smap_vs"];
        rd.fragmentFunction = nil;
        rd.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
        rd.inputPrimitiveTopology = MTLPrimitiveTopologyClassTriangle;
        _smap_draw = [dev newRenderPipelineStateWithDescriptor:rd error:&err];
        if (!_smap_draw) NSLog(@"shadow map pipeline: %@", err);
        rd.vertexFunction = [lib newFunctionWithName:@"smap_skip_vs"];
        _smap_draw_skip = [dev newRenderPipelineStateWithDescriptor:rd error:&err];
        if (!_smap_draw_skip) NSLog(@"shadow map pipeline (skip): %@", err);
        MTLDepthStencilDescriptor *dd = [MTLDepthStencilDescriptor new];
        dd.depthCompareFunction = MTLCompareFunctionLess;
        dd.depthWriteEnabled = YES;
        _smap_ds = [dev newDepthStencilStateWithDescriptor:dd];
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float width:kSmapSize height:kSmapSize mipmapped:NO];
        td.textureType = MTLTextureType2DArray;
        td.arrayLength = 3;   // (near, wide, straight down)
        td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModePrivate;
        _smap = [dev newTextureWithDescriptor:td];
        // indoors: the overhead's two layers, the lamps' cubes
        rd.vertexFunction = [lib newFunctionWithName:@"ov_vs"];
        rd.fragmentFunction = [lib newFunctionWithName:@"ov_peel_fs"];
        _ov_peel = [dev newRenderPipelineStateWithDescriptor:rd error:&err];
        if (!_ov_peel) NSLog(@"overhead peel pipeline: %@", err);
        rd.fragmentFunction = [lib newFunctionWithName:@"ov_first_fs"];
        _ov_first = [dev newRenderPipelineStateWithDescriptor:rd error:&err];
        if (!_ov_first) NSLog(@"overhead first layer pipeline: %@", err);
        _ov_recv = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"ov_recv_kernel"] error:&err];
        _ov_spread = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"ov_spread_kernel"] error:&err];
        _ov_floor_k = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"ov_floor_kernel"] error:&err];
        _ov_fa = [dev newBufferWithLength:(NSUInteger)kOvSize * kOvSize * 4 options:MTLResourceStorageModePrivate];
        _ov_fb = [dev newBufferWithLength:(NSUInteger)kOvSize * kOvSize * 4 options:MTLResourceStorageModePrivate];
        MTLTextureDescriptor *fd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Float width:kOvSize height:kOvSize mipmapped:NO];
        fd.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
        fd.storageMode = MTLStorageModePrivate;
        _ov_floor = [dev newTextureWithDescriptor:fd];
        rd.vertexFunction = [lib newFunctionWithName:@"lamp_vs"];
        rd.fragmentFunction = nil;
        _lamp_draw = [dev newRenderPipelineStateWithDescriptor:rd error:&err];
        if (!_lamp_draw) NSLog(@"lamp shadow pipeline: %@", err);
        _ism_apply = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"ism_kernel"] error:&err];
        if (!_ism_apply) NSLog(@"indoor shadow map pipeline: %@", err);
        MTLTextureDescriptor *od = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float width:kOvSize height:kOvSize mipmapped:NO];
        od.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        od.storageMode = MTLStorageModePrivate;
        for (auto &t : _ov) t = [dev newTextureWithDescriptor:od];
        MTLTextureDescriptor *ld = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float width:kLampSize height:kLampSize mipmapped:NO];
        ld.textureType = MTLTextureType2DArray;
        ld.arrayLength = 24;
        ld.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        ld.storageMode = MTLStorageModePrivate;
        _lampmap = [dev newTextureWithDescriptor:ld];
    }
    _water = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"water_kernel"] error:&err];
    _rays = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"rays_kernel"] error:&err];
    _sun = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"sun_kernel"] error:&err];
    _sunvis = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"sunvis_kernel"] error:&err];
    _sunvis_tex = make_tex(dev, 1, 1, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
    _adapt = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"adapt_kernel"] error:&err];
    _wave = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"wave_kernel"] error:&err];
    _mblur = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"mblur_kernel"] error:&err];
    _flight = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"flight_kernel"] error:&err];
    _shafts = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"shafts_kernel"] error:&err];
    for (auto &t : _adapt_tex) t = make_tex(dev, 1, 1, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
    if (!_bright || !_add) { NSLog(@"bloom pipeline: %@", err); return nil; }
    {   // MetalFX temporal's inputs
        MTLRenderPipelineDescriptor *rd = [MTLRenderPipelineDescriptor new];
        rd.vertexFunction = [lib newFunctionWithName:@"tmv_vertex"];
        rd.fragmentFunction = [lib newFunctionWithName:@"tmv_fragment"];
        rd.colorAttachments[0].pixelFormat = MTLPixelFormatRG16Float;
        rd.colorAttachments[1].pixelFormat = MTLPixelFormatR8Unorm;
        rd.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
        _tmv = [dev newRenderPipelineStateWithDescriptor:rd error:&err];
        if (!_tmv) NSLog(@"temporal inputs pipeline: %@", err);
        MTLDepthStencilDescriptor *dd = [MTLDepthStencilDescriptor new];
        dd.depthCompareFunction = MTLCompareFunctionAlways;
        dd.depthWriteEnabled = YES;
        _tdepth = [dev newDepthStencilStateWithDescriptor:dd];
    }
    return self;
}

- (bool)raytracing { return _rt_ok; }

@end
