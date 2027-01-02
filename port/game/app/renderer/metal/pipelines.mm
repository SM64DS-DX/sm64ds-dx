// The Mac renderer's set-up: the device's pipelines, textures, buffers and samplers made once (initWithDevice), the
// scene shaders' source: GameRenderer (Pipelines).
#include "renderer/metal/game_renderer.h"
#include "renderer/metal/shader_lib.h"

@implementation GameRenderer (Pipelines)

- (instancetype)initWithDevice:(id<MTLDevice>)device format:(MTLPixelFormat)format {
    return [self initWithDevice:device format:format figures:NO];
}

- (instancetype)initWithDevice:(id<MTLDevice>)device format:(MTLPixelFormat)format figures:(BOOL)figures {
    if (!(self = [super init])) return nil;
    _flow.r = self;
    _device = device;
    _out_format = format;
    _map_ext_level = -1;
    _map_key_screen = -1;
    _queue = [device newCommandQueue];
    NSError *err = nil;
    // the scene library (renderer/shaders/*.slang and renderer/metal/shaders/pn_patch.metal), compiled by the build
    id<MTLLibrary> lib = sm64ds_shader_library(device, "scene");
    if (!lib) return nil;
    // (the minigame figures' renderers: the 3D layer's shading seen orthographically -- lib/tri_shade.slang's
    //  SM64DS_FIGURES)
    NSString *const tri_fs_name = figures ? @"tri_fig_fs" : @"tri_fs", *const tri_eq_name = figures ? @"tri_fig_eq_fs" : @"tri_eq_fs";
    _scale4x = [device newComputePipelineStateWithFunction:[lib newFunctionWithName:@"scale4x_kernel"] error:&err];
    _m2d_bright = [device newComputePipelineStateWithFunction:[lib newFunctionWithName:@"m2d_bright_kernel"] error:&err];
    if (!_m2d_bright) NSLog(@"m2d_bright_kernel: %@", err);
    _pn_kernel = [device newComputePipelineStateWithFunction:[lib newFunctionWithName:@"pn_patch_kernel"] error:&err];
    if (!_pn_kernel) NSLog(@"pn_patch_kernel: %@ -- the rounded models made on the CPU", err);
    // the minigame cursor's halo from the thing's hi-res art (compose.mm): its distance out, then its look
    _halo_seed = [device newComputePipelineStateWithFunction:[lib newFunctionWithName:@"halo_seed_kernel"] error:&err];
    _halo_jfa = [device newComputePipelineStateWithFunction:[lib newFunctionWithName:@"halo_jfa_kernel"] error:&err];
    _halo_shade = [device newComputePipelineStateWithFunction:[lib newFunctionWithName:@"halo_shade_kernel"] error:&err];
    if (!_halo_seed || !_halo_jfa || !_halo_shade) NSLog(@"halo kernels: %@ -- the halo traced from the DS's pixels", err);
    {
        MTLTextureDescriptor *zd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Uint width:1 height:1 mipmapped:NO];
        _map_zone_blank = [device newTextureWithDescriptor:zd];
        const uint8_t z = 0;
        [_map_zone_blank replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:&z bytesPerRow:1];
    }
    if (!_scale4x) NSLog(@"scale4x pipeline: %@", err);
    MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = [lib newFunctionWithName:@"quad_vs"];
    pd.fragmentFunction = [lib newFunctionWithName:@"quad_fs"];
    pd.colorAttachments[0].pixelFormat = format;
    _pipe = [device newRenderPipelineStateWithDescriptor:pd error:&err];
    if (!_pipe) { NSLog(@"pipeline: %@", err); return nil; }
    pd.fragmentFunction = [lib newFunctionWithName:@"mg_gap_fs"];   // (the room between a minigame's screens: mg_gap.mm)
    _gap_pipe = [device newRenderPipelineStateWithDescriptor:pd error:&err];
    if (!_gap_pipe) NSLog(@"mg_gap pipeline: %@", err);
    pd.fragmentFunction = [lib newFunctionWithName:@"quad_fs"];
    pd.colorAttachments[0].blendingEnabled = YES;
    pd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
    pd.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    pd.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
    pd.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    _blend = [device newRenderPipelineStateWithDescriptor:pd error:&err];
    pd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
    _blend_pm = [device newRenderPipelineStateWithDescriptor:pd error:&err];   // (premultiplied: mg_gap.mm)
    pd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
    if (!_blend) { NSLog(@"pipeline: %@", err); return nil; }
    {   // the 2D composed layer by layer (compose2D): its two pictures -- the backdrop (no blending), each layer over
        // what is beneath it (premultiplied over: the GPU's blending), the picture layer's smooth sky
        MTLRenderPipelineDescriptor *cd = [MTLRenderPipelineDescriptor new];
        cd.vertexFunction = [lib newFunctionWithName:@"c2d_vs"];
        cd.fragmentFunction = [lib newFunctionWithName:@"c2d_base_fs"];
        for (int k = 0; k < 2; ++k) cd.colorAttachments[k].pixelFormat = MTLPixelFormatRGBA8Unorm;
        _c2d_base_pipe = [device newRenderPipelineStateWithDescriptor:cd error:&err];
        if (!_c2d_base_pipe) { NSLog(@"c2d_base pipeline: %@", err); return nil; }
        cd.fragmentFunction = [lib newFunctionWithName:@"c2d_layer_fs"];
        for (int k = 0; k < 2; ++k) {
            MTLRenderPipelineColorAttachmentDescriptor *a = cd.colorAttachments[k];
            a.blendingEnabled = YES;
            a.sourceRGBBlendFactor = a.sourceAlphaBlendFactor = MTLBlendFactorOne;
            a.destinationRGBBlendFactor = a.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        }
        _c2d_layer_pipe = [device newRenderPipelineStateWithDescriptor:cd error:&err];
        if (!_c2d_layer_pipe) { NSLog(@"c2d_layer pipeline: %@", err); return nil; }
        {   // the minigame cursor's thing's coverage from its art (compose.mm, the halo)
            MTLRenderPipelineDescriptor *kd = [MTLRenderPipelineDescriptor new];
            kd.vertexFunction = cd.vertexFunction;
            kd.fragmentFunction = [lib newFunctionWithName:@"c2d_pick_fs"];
            kd.colorAttachments[0].pixelFormat = MTLPixelFormatR16Float;
            _c2d_pick_pipe = kd.fragmentFunction ? [device newRenderPipelineStateWithDescriptor:kd error:&err] : nil;
            if (!_c2d_pick_pipe) NSLog(@"c2d_pick pipeline: %@", err);
        }
        {   // the 2D effects' builds (core/scene/fx2d.h): the two pictures, the emissive buffer and the keep mask (all four
            // premultiplied over, as the layers); the base pass writes every pixel of each
            MTLRenderPipelineDescriptor *fd = [MTLRenderPipelineDescriptor new];
            fd.vertexFunction = cd.vertexFunction;
            fd.fragmentFunction = [lib newFunctionWithName:@"c2d_base_fx_fs"];
            const MTLPixelFormat fmt[4] = {MTLPixelFormatRGBA8Unorm, MTLPixelFormatRGBA8Unorm, MTLPixelFormatRGBA16Float, MTLPixelFormatRGBA8Unorm};
            for (int k = 0; k < 4; ++k) fd.colorAttachments[k].pixelFormat = fmt[k];
            _c2d_base_fx_pipe = fd.fragmentFunction ? [device newRenderPipelineStateWithDescriptor:fd error:&err] : nil;
            if (!_c2d_base_fx_pipe) NSLog(@"c2d_base_fx pipeline: %@ -- no 2D effects", err);
            fd.fragmentFunction = [lib newFunctionWithName:@"c2d_layer_fx_fs"];
            for (int k = 0; k < 4; ++k) {
                MTLRenderPipelineColorAttachmentDescriptor *a = fd.colorAttachments[k];
                a.blendingEnabled = YES;
                a.sourceRGBBlendFactor = a.sourceAlphaBlendFactor = MTLBlendFactorOne;
                a.destinationRGBBlendFactor = a.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
            }
            _c2d_layer_fx_pipe = fd.fragmentFunction ? [device newRenderPipelineStateWithDescriptor:fd error:&err] : nil;
            if (!_c2d_layer_fx_pipe) { NSLog(@"c2d_layer_fx pipeline: %@ -- no 2D effects", err); _c2d_base_fx_pipe = nil; }
        }
        MTLRenderPipelineDescriptor *sd = [MTLRenderPipelineDescriptor new];
        sd.vertexFunction = [lib newFunctionWithName:@"c2d_vs"];
        sd.fragmentFunction = [lib newFunctionWithName:@"c2d_sky_fs"];
        sd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA16Float;
        _c2d_sky_pipe = [device newRenderPipelineStateWithDescriptor:sd error:&err];
        if (!_c2d_sky_pipe) { NSLog(@"c2d_sky pipeline: %@", err); return nil; }
        sd.fragmentFunction = [lib newFunctionWithName:@"c2d_skyart_fs"];
        _c2d_skyart_pipe = [device newRenderPipelineStateWithDescriptor:sd error:&err];
        if (!_c2d_skyart_pipe) { NSLog(@"c2d_skyart pipeline: %@", err); return nil; }
        sd.fragmentFunction = [lib newFunctionWithName:@"c2d_skyres_fs"];
        sd.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm;
        _c2d_skyres_pipe = [device newRenderPipelineStateWithDescriptor:sd error:&err];
        if (!_c2d_skyres_pipe) { NSLog(@"c2d_skyres pipeline: %@", err); return nil; }
    }
    {   // the 3D layer: 4x MSAA, depth; opaque and translucent variants
        MTLRenderPipelineDescriptor *td3 = [MTLRenderPipelineDescriptor new];
        td3.vertexFunction = [lib newFunctionWithName:@"tri_vs"];
        td3.fragmentFunction = [lib newFunctionWithName:tri_fs_name];
        td3.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA16Float;   // HDR-capable colour
        td3.colorAttachments[1].pixelFormat = MTLPixelFormatRGBA16Float;   // eye position, material
        td3.colorAttachments[2].pixelFormat = MTLPixelFormatRGBA16Float;   // normal, flags
        td3.colorAttachments[3].pixelFormat = MTLPixelFormatR8Unorm;       // see-through cover (only the blends write it)
        td3.colorAttachments[3].writeMask = MTLColorWriteMaskNone;
        td3.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float_Stencil8;
        td3.stencilAttachmentPixelFormat = MTLPixelFormatDepth32Float_Stencil8;
        td3.rasterSampleCount = g_msaa();
        _tri_opaque = [device newRenderPipelineStateWithDescriptor:td3 error:&err];
        if (!_tri_opaque) { NSLog(@"pipeline: %@", err); return nil; }
        {   // grass blades and flower heads: opaque, into the G-buffer like the scenery
            id<MTLFunction> vs = td3.vertexFunction, fs = td3.fragmentFunction;
            td3.vertexFunction = [lib newFunctionWithName:@"grass_vs"];
            td3.fragmentFunction = [lib newFunctionWithName:@"grass_fs"];
            _grass_pipe = [device newRenderPipelineStateWithDescriptor:td3 error:&err];
            td3.vertexFunction = [lib newFunctionWithName:@"flower_vs"];
            td3.fragmentFunction = [lib newFunctionWithName:@"flower_fs"];
            _flower_pipe = [device newRenderPipelineStateWithDescriptor:td3 error:&err];
            td3.vertexFunction = [lib newFunctionWithName:@"flutter_vs"];
            td3.fragmentFunction = [lib newFunctionWithName:@"flutter_fs"];
            _flutter_pipe = [device newRenderPipelineStateWithDescriptor:td3 error:&err];
            td3.vertexFunction = [lib newFunctionWithName:@"butterfly_vs"];
            td3.fragmentFunction = [lib newFunctionWithName:@"butterfly_fs"];
            td3.alphaToCoverageEnabled = YES;
            td3.alphaToOneEnabled = YES;
            _butterfly_pipe = [device newRenderPipelineStateWithDescriptor:td3 error:&err];
            td3.alphaToCoverageEnabled = NO;
            td3.alphaToOneEnabled = NO;
            if (!_butterfly_pipe) { NSLog(@"butterfly pipeline: %@", err); return nil; }
            if (!_grass_pipe || !_flower_pipe || !_flutter_pipe) { NSLog(@"grass pipeline: %@", err); return nil; }
            td3.vertexFunction = vs;
            td3.fragmentFunction = fs;
        }
        id<MTLFunction> eq_fs = [lib newFunctionWithName:tri_eq_name];
        td3.fragmentFunction = eq_fs;   // depth-equal polygons (tri_eq_fs)
        _tri_eq = [device newRenderPipelineStateWithDescriptor:td3 error:&err];
        if (!_tri_eq) { NSLog(@"pipeline: %@", err); return nil; }
        td3.fragmentFunction = [lib newFunctionWithName:tri_fs_name];
        td3.alphaToCoverageEnabled = YES;   // cut-out textures: smooth edges
        td3.alphaToOneEnabled = YES;
        _tri_cut = [device newRenderPipelineStateWithDescriptor:td3 error:&err];
        if (!_tri_cut) { NSLog(@"pipeline: %@", err); return nil; }
        td3.alphaToCoverageEnabled = NO;
        td3.alphaToOneEnabled = NO;
        {   // weather particles: colour only, over the scene (alpha) or glowing (additive)
            MTLRenderPipelineDescriptor *fd = [MTLRenderPipelineDescriptor new];
            fd.vertexFunction = [lib newFunctionWithName:@"fx_vs"];
            fd.fragmentFunction = [lib newFunctionWithName:@"fx_fs"];
            for (int a = 0; a < 3; ++a) fd.colorAttachments[a].pixelFormat = MTLPixelFormatRGBA16Float;
            fd.colorAttachments[3].pixelFormat = MTLPixelFormatR8Unorm;
            fd.colorAttachments[3].writeMask = MTLColorWriteMaskNone;
            fd.colorAttachments[1].writeMask = fd.colorAttachments[2].writeMask = MTLColorWriteMaskNone;
            fd.depthAttachmentPixelFormat = fd.stencilAttachmentPixelFormat = MTLPixelFormatDepth32Float_Stencil8;
            fd.rasterSampleCount = g_msaa();
            MTLRenderPipelineColorAttachmentDescriptor *c0 = fd.colorAttachments[0];
            c0.blendingEnabled = YES;
            c0.sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
            c0.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
            c0.sourceAlphaBlendFactor = MTLBlendFactorOne;
            c0.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
            _fx_alpha = [device newRenderPipelineStateWithDescriptor:fd error:&err];
            fd.fragmentFunction = [lib newFunctionWithName:@"card_fs"];   // (VS Battle's ammo cards: the same, textured, the
            fd.colorAttachments[1].writeMask = fd.colorAttachments[2].writeMask = MTLColorWriteMaskAll;   //  position buffer cleared under them)
            _fx_card = [device newRenderPipelineStateWithDescriptor:fd error:&err];
            fd.colorAttachments[1].writeMask = fd.colorAttachments[2].writeMask = MTLColorWriteMaskNone;
            fd.fragmentFunction = [lib newFunctionWithName:@"fx_fs"];
            c0.destinationRGBBlendFactor = MTLBlendFactorOne;
            c0.sourceAlphaBlendFactor = MTLBlendFactorZero;
            c0.destinationAlphaBlendFactor = MTLBlendFactorOne;
            _fx_add = [device newRenderPipelineStateWithDescriptor:fd error:&err];
            if (!_fx_alpha || !_fx_add) { NSLog(@"fx pipeline: %@", err); return nil; }
            {   // the silhouette's player depth: eye z into a float target, nearest kept
                MTLRenderPipelineDescriptor *sd = [MTLRenderPipelineDescriptor new];
                sd.vertexFunction = [lib newFunctionWithName:@"sil_vs"];
                sd.fragmentFunction = [lib newFunctionWithName:@"sil_fs"];
                sd.colorAttachments[0].pixelFormat = MTLPixelFormatR32Float;
                sd.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
                _sil_pipe = [device newRenderPipelineStateWithDescriptor:sd error:&err];
                if (!_sil_pipe) NSLog(@"silhouette pipeline: %@", err);
                sd.vertexFunction = [lib newFunctionWithName:@"sil_pn_vs"];   // (the rounded players' pieces)
                _sil_pn_pipe = [device newRenderPipelineStateWithDescriptor:sd error:&err];
                if (!_sil_pn_pipe) NSLog(@"silhouette pieces pipeline: %@", err);
                MTLDepthStencilDescriptor *dd = [MTLDepthStencilDescriptor new];
                dd.depthCompareFunction = MTLCompareFunctionLess;
                dd.depthWriteEnabled = YES;
                _sil_dss = [device newDepthStencilStateWithDescriptor:dd];
            }
        }
        for (int a = 0; a < 3; ++a) td3.colorAttachments[a].writeMask = MTLColorWriteMaskNone;   // shadow masks: stencil only
        _tri_mask = [device newRenderPipelineStateWithDescriptor:td3 error:&err];
        if (!_tri_mask) { NSLog(@"pipeline: %@", err); return nil; }
        for (int a = 0; a < 3; ++a) td3.colorAttachments[a].writeMask = MTLColorWriteMaskAll;   // (the cover's stays none)
        td3.colorAttachments[0].blendingEnabled = YES;
        td3.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
        td3.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        td3.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
        td3.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        // translucent surfaces that reflect (water, ice) take the G-buffer;
        // the rest (particles, glass, shadows) leave what is behind them
        td3.fragmentFunction = [lib newFunctionWithName:@"tri_water_fs"];
        _tri_blend_g = [device newRenderPipelineStateWithDescriptor:td3 error:&err];
        if (!_tri_blend_g) { NSLog(@"pipeline: %@", err); return nil; }
        td3.fragmentFunction = [lib newFunctionWithName:tri_fs_name];
        // a wipe's mask at the lens (the cannon's scope, a door's circle): its solid black over the G-buffer too,
        // cleared there as the sky's (tri_fs, cutout 4) -- left as it was, the ray-traced reflections lit what lay
        // behind the black: a character outside the cannon's scope showed through, dimly
        _tri_lens = [device newRenderPipelineStateWithDescriptor:td3 error:&err];
        if (!_tri_lens) { NSLog(@"pipeline: %@", err); return nil; }
        td3.colorAttachments[1].writeMask = td3.colorAttachments[2].writeMask = MTLColorWriteMaskNone;
        // the see-through things over the scene (particles, glass) note how much they cover it: the shadow passes after
        // shade what lies behind them, not them (a puff of smoke in front of a wall in shadow came out grey, with the
        // wall's shadow edge cut across it)
        td3.colorAttachments[3].writeMask = MTLColorWriteMaskRed;
        td3.colorAttachments[3].blendingEnabled = YES;
        td3.colorAttachments[3].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
        td3.colorAttachments[3].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        _tri_blend = [device newRenderPipelineStateWithDescriptor:td3 error:&err];
        if (!_tri_blend) { NSLog(@"pipeline: %@", err); return nil; }
        td3.fragmentFunction = eq_fs;
        _tri_eq_blend = [device newRenderPipelineStateWithDescriptor:td3 error:&err];
        if (!_tri_eq_blend) { NSLog(@"pipeline: %@", err); return nil; }
        td3.colorAttachments[3].writeMask = MTLColorWriteMaskNone;
        td3.colorAttachments[3].blendingEnabled = NO;
        td3.fragmentFunction = [lib newFunctionWithName:tri_fs_name];
        // light shafts (material class 7): added light, the scene behind brightened, never hidden
        td3.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOne;
        td3.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorZero;
        td3.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOne;
        _tri_add = [device newRenderPipelineStateWithDescriptor:td3 error:&err];
        if (!_tri_add) { NSLog(@"pipeline: %@", err); return nil; }
        td3.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        td3.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
        td3.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        MTLDepthStencilDescriptor *dd = [MTLDepthStencilDescriptor new];
        dd.depthCompareFunction = MTLCompareFunctionLessEqual;
        dd.depthWriteEnabled = YES;
        _depth_write = [device newDepthStencilStateWithDescriptor:dd];
        dd.depthWriteEnabled = NO;
        _depth_test = [device newDepthStencilStateWithDescriptor:dd];
        dd.depthCompareFunction = MTLCompareFunctionAlways;   // depth-equal polygons: tri_eq_fs tests
        _eq_test = [device newDepthStencilStateWithDescriptor:dd];
        dd.depthWriteEnabled = YES;
        _eq_write = [device newDepthStencilStateWithDescriptor:dd];
        dd.depthWriteEnabled = NO;
        dd.depthCompareFunction = MTLCompareFunctionLessEqual;
        // Shadow volumes, as the DS does them: a mask polygon (ID 0) marks
        // the stencil where it FAILS the depth test (the volume's back face is
        // behind what is drawn there); a shadow polygon then draws only where
        // marked and passing, and clears the mark -- and never on a pixel of
        // its own polygon ID (so a coin or a player is not in its own shadow).
        // Stencil bit 0 is the shadow mark; bits 1-6 the polygon ID drawn
        // there, bit 7 set when that was a translucent one: for the DS's rule
        // that a translucent pixel is not drawn over one of its own ID
        MTLStencilDescriptor *st = [MTLStencilDescriptor new];
        st.stencilCompareFunction = MTLCompareFunctionAlways;
        st.depthStencilPassOperation = MTLStencilOperationReplace;
        st.readMask = 0xFE;
        st.writeMask = 0xFE;   // an opaque polygon: its ID (bit 7 clear)
        dd.depthCompareFunction = MTLCompareFunctionLessEqual;
        dd.frontFaceStencil = st;
        dd.backFaceStencil = st;
        dd.depthWriteEnabled = YES;
        _op_write = [device newDepthStencilStateWithDescriptor:dd];
        dd.depthWriteEnabled = NO;
        _op_test = [device newDepthStencilStateWithDescriptor:dd];
        st = [MTLStencilDescriptor new];
        st.stencilCompareFunction = MTLCompareFunctionNotEqual;   // not over the shadow's own ID
        st.depthFailureOperation = MTLStencilOperationReplace;
        st.readMask = 0xFE;
        st.writeMask = 0x01;
        dd.frontFaceStencil = st;
        dd.backFaceStencil = st;
        _shadow_mask = [device newDepthStencilStateWithDescriptor:dd];
        st = [MTLStencilDescriptor new];
        st.stencilCompareFunction = MTLCompareFunctionEqual;
        st.depthStencilPassOperation = MTLStencilOperationZero;
        st.readMask = st.writeMask = 0x01;
        dd.frontFaceStencil = st;
        dd.backFaceStencil = st;
        _shadow_draw = [device newDepthStencilStateWithDescriptor:dd];
        st = [MTLStencilDescriptor new];
        st.stencilCompareFunction = MTLCompareFunctionNotEqual;
        st.depthStencilPassOperation = MTLStencilOperationReplace;
        st.readMask = st.writeMask = 0xFE;
        dd.frontFaceStencil = st;
        dd.backFaceStencil = st;
        dd.depthWriteEnabled = NO;
        _trans_test = [device newDepthStencilStateWithDescriptor:dd];
        dd.depthWriteEnabled = YES;
        _trans_write = [device newDepthStencilStateWithDescriptor:dd];
        st = [MTLStencilDescriptor new];   // the rim pass: tested against the IDs drawn, writing none
        st.stencilCompareFunction = MTLCompareFunctionNotEqual;
        st.depthStencilPassOperation = MTLStencilOperationKeep;
        st.readMask = 0xFE;
        st.writeMask = 0;
        dd.frontFaceStencil = st;
        dd.backFaceStencil = st;
        dd.depthWriteEnabled = NO;
        _trans_rim = [device newDepthStencilStateWithDescriptor:dd];
    }
    _post = [[PostFX alloc] initWithDevice:device];
    _hdr_target = format == MTLPixelFormatRGBA16Float;
    _hires = g_set.resolution > 0;
    _filter = g_set.texfilter;
    _pack_on = g_set.texpack;
    if (_pack_on) g_pack.load();
    _pack_checked = plat::now();
    [self loadUiPack];
    _materials_on = g_set.materials;
    load_materials();
    {   // texture(1) for a texture without a material map (never sampled: B3.matmap 0)
        MTLTextureDescriptor *md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                      width:1 height:1 mipmapped:NO];
        _mat_none = [device newTextureWithDescriptor:md];
        const uint8_t flat[4] = {128, 0, 0, 255};
        [_mat_none replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:flat bytesPerRow:4];
    }
    for (int i = 0; i < 2; ++i) {   // the pack's ripple normal maps, mipmapped (distant water stays calm, not noisy)
        std::vector<uint8_t> px;
        uint32_t w = 0, h = 0;
        if (g_water_maps[i].empty() || !load_png_raw(g_water_maps[i], px, w, h)) continue;
        MTLTextureDescriptor *md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                      width:w height:h mipmapped:YES];
        _ripple[i] = [device newTextureWithDescriptor:md];
        [_ripple[i] replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:px.data() bytesPerRow:w * 4];
        id<MTLCommandBuffer> cb = [_queue commandBuffer];
        id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
        [bl generateMipmapsForTexture:_ripple[i]];
        [bl endEncoding];
        [cb commit];
    }
    _in.px = DS_W / 2.0f;
    _in.mg_cur_x = _in.mg_cur_y = -1;
    _in.py = DS_H / 2.0f;
    if (g_opt.pointer_x >= 0) { _in.px = g_opt.pointer_x; _in.py = g_opt.pointer_y; _in.pointer_active = 1e30; }
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                  width:DS_W height:DS_H mipmapped:NO];
    for (auto &t : _screen) t = [device newTextureWithDescriptor:td];
    {   // the widescreen margins' own pixels (their layers are in the layer maps)
        MTLTextureDescriptor *pd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:2 * WIDE_MAX height:DS_H mipmapped:NO];
        for (int i = 0; i < 2; ++i) {
            _wm_px[i] = [device newTextureWithDescriptor:pd];
            _wm_pix[i] = [device newTextureWithDescriptor:[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Uint
                                                                                                         width:2 * WIDE_MAX height:DS_H mipmapped:NO]];
            _wm_m[i] = WIDE_M;
            _wide2d[i] = _wideplay[i] = _t2d.wm_ready[i] = false;
            _wshare = 0.75f;
            _c2d_ok[i] = false;
        }
    }
    {
        MTLTextureDescriptor *bd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                      width:DS_W * 4 height:DS_H * 4 mipmapped:NO];
        bd.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
        bd.storageMode = MTLStorageModePrivate;
        for (auto &t : _screen4x) t = [device newTextureWithDescriptor:bd];
        _no_map = [device newTextureWithDescriptor:[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Uint
                                                                                                    width:1 height:1 mipmapped:NO]];
    }
    _layout = (Layout)std::clamp(g_set.layout, 1, 5);
    _swapped = g_set.swap;
    _follow3D = g_opt.follow_3d;
    _corner = 3;   // bottom-right
    _main_is_top = true;
    return self;
}

@end
