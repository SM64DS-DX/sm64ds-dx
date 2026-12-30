// The minigame figures in real-time 3D (core/scene/mg_figures: the poses, the triangles; figure_vs / figure_fs): drawn
// on the GPU each frame they change, 4x multisampled, into a picture of the box round them at the 2D compose's own density
// (DS pixels to its pixels: scale), which the compose then draws as the sprite's layer (twod_common's layer_art,
// tiles2d's kFigureCell). The Mac's side of it: Metal.
#include "renderer/metal/game_renderer.h"
#include "renderer/metal/samplers.h"
#include "renderer/metal/shader_lib.h"

@implementation GameRenderer (Figure)

- (id<MTLTexture>)drawFigure:(id<MTLCommandBuffer>)cb figures:(const scene::FigureFrame &)f screen:(int)i scale:(float)scale {
    if (!f.on || f.verts.empty() || f.box[2] <= 0 || f.box[3] <= 0) return nil;
    if (!_fig_pipe) {
        static id<MTLLibrary> lib = sm64ds_shader_library(_device, "scene");
        if (!lib) return nil;
        MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
        d.vertexFunction = [lib newFunctionWithName:@"figure_vs"];
        d.fragmentFunction = [lib newFunctionWithName:@"figure_fs"];
        d.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm;
        d.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
        d.rasterSampleCount = 4;
        NSError *e = nil;
        _fig_pipe = [_device newRenderPipelineStateWithDescriptor:d error:&e];
        if (!_fig_pipe) { NSLog(@"figure pipeline: %@", e); return nil; }
        MTLDepthStencilDescriptor *dd = [MTLDepthStencilDescriptor new];
        dd.depthCompareFunction = MTLCompareFunctionLess;
        dd.depthWriteEnabled = YES;
        _fig_depth_state = [_device newDepthStencilStateWithDescriptor:dd];
    }
    scale = std::min(scale, 4096.0f / std::max(f.box[2], f.box[3]));
    const int w = std::max(1, (int)std::ceil(f.box[2] * scale)), h = std::max(1, (int)std::ceil(f.box[3] * scale));
    const bool fresh = !_fig_tex[i] || (int)_fig_tex[i].width != w || (int)_fig_tex[i].height != h;
    if (!fresh && _fig_drawn[i] == f.gen) return _fig_tex[i];   // (as it was)
    if (fresh) {
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:w height:h mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModePrivate;
        _fig_tex[i] = [_device newTextureWithDescriptor:td];
    }
    _fig_drawn[i] = f.gen;
    MTLTextureDescriptor *md = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:w height:h mipmapped:NO];
    md.textureType = MTLTextureType2DMultisample;
    md.sampleCount = 4;
    md.usage = MTLTextureUsageRenderTarget;
    md.storageMode = MTLStorageModeMemoryless;
    id<MTLTexture> ms = [_device newTextureWithDescriptor:md];
    md.pixelFormat = MTLPixelFormatDepth32Float;
    id<MTLTexture> depth = [_device newTextureWithDescriptor:md];
    // the triangles, and each material's texture (made once)
    std::vector<FigV> v(f.verts.size());
    for (size_t k = 0; k < v.size(); ++k) {
        const models::MeshVert &m = f.verts[k];
        v[k] = FigV{{m.x, m.y, m.z, 1}, {m.nx, m.ny, m.nz, 0}, {m.u, m.v, 0, 0}, {m.r, m.g, m.b, 1}};
    }
    id<MTLBuffer> vb = [_device newBufferWithBytes:v.data() length:v.size() * sizeof(FigV) options:MTLResourceStorageModeShared];
    auto tex_of = [&](const models::Material *m) -> id<MTLTexture> {
        if (m->rgba.empty() || m->w <= 0 || m->h <= 0) return nil;
        auto it = _fig_mats.find(m);
        if (it != _fig_mats.end()) return it->second;
        MTLTextureDescriptor *xd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:m->w height:m->h mipmapped:NO];
        id<MTLTexture> t = [_device newTextureWithDescriptor:xd];
        [t replaceRegion:MTLRegionMake2D(0, 0, m->w, m->h) mipmapLevel:0 withBytes:m->rgba.data() bytesPerRow:m->w * 4];
        _fig_mats[m] = t;
        return t;
    };
    MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
    pd.colorAttachments[0].texture = ms;
    pd.colorAttachments[0].resolveTexture = _fig_tex[i];
    pd.colorAttachments[0].loadAction = MTLLoadActionClear;
    pd.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
    pd.colorAttachments[0].storeAction = MTLStoreActionMultisampleResolve;
    pd.depthAttachment.texture = depth;
    pd.depthAttachment.loadAction = MTLLoadActionClear;
    pd.depthAttachment.clearDepth = 1.0;
    pd.depthAttachment.storeAction = MTLStoreActionDontCare;
    id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:pd];
    e.label = @"minigame figure";
    [e setRenderPipelineState:_fig_pipe];
    [e setDepthStencilState:_fig_depth_state];
    [e setVertexBuffer:vb offset:0 atIndex:1];
    sm64ds_bind_samplers(_device, e);
    // a draw a run of triangles in one material
    const size_t n = f.verts.size() / 3 * 3;
    for (size_t a = 0; a < n;) {
        const int mi = f.verts[a].mat;
        size_t b = a + 3;
        while (b < n && f.verts[b].mat == mi) b += 3;
        if (mi >= 0 && (size_t)mi < f.mats.size()) {
            const models::Material *m = f.mats[mi];
            id<MTLTexture> t = tex_of(m);
            FigParams P{{f.box[0], f.box[1], f.box[2], f.box[3]}, {f.amb, f.spec, 0, 0},
                        (m->rs ? 1u : 0u) | (m->rt ? 2u : 0u) | (m->fs ? 4u : 0u) | (m->ft ? 8u : 0u), t ? 1u : 0u, 0, 0};
            [e setVertexBytes:&P length:sizeof P atIndex:0];
            [e setFragmentBytes:&P length:sizeof P atIndex:0];
            [e setFragmentTexture:t ? t : _screen[i] atIndex:0];   // (untextured: any other texture, unread)
            [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:a vertexCount:b - a];
        }
        a = b;
    }
    [e endEncoding];
    return _fig_tex[i];
}

@end
