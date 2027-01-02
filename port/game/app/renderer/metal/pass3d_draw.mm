// The 3D pass's drawing (pass3d.h): the vertices handed to the GPU, the batches in their order, and the players' own
// depth for the silhouette through walls.
#include "renderer/metal/pass3d.h"

// How near the frame's nearest point is (its w)
static float nearest_w(const scene::FrameScene &fs) {
    float wmin = 1e30f;
    // (the rounded models' nearest from their patches; the flat vertices' across the cores, each part of the list
    //  around the patches' slots -- one core walking every vertex was ~0.7 ms of every picture)
    for (const PnPatch &pp : fs.patches) if (pp.wlo > 0) wmin = std::min(wmin, pp.wlo);
    {
        constexpr size_t kChunks = 8;
        const size_t nv = fs.verts.size(), np = fs.patches.size(), per = (nv + kChunks - 1) / kChunks;
        const PnPatch *pt = fs.patches.data();
        const V3 *vs = fs.verts.data();
        size_t edge[kChunks + 1];
        for (size_t c = 0; c <= kChunks; ++c) {   // (each part's start, moved past a patch it would split)
            size_t b = std::min(nv, c * per);
            const size_t i = std::upper_bound(pt, pt + np, b, [](size_t v, const PnPatch &p) { return v < p.slot; }) - pt;
            if (i > 0 && b < pt[i - 1].slot + 27) b = pt[i - 1].slot + 27;
            edge[c] = std::min(std::max(b, c ? edge[c - 1] : 0), nv);
        }
        edge[kChunks] = nv;
        float mins[kChunks];
        float *mp = mins;
        const size_t *ep = edge;
        plat::tasks().parallel_for(kChunks, [&](size_t c) {
            float m = 1e30f;
            size_t pi = std::lower_bound(pt, pt + np, ep[c], [](const PnPatch &p, size_t v) { return p.slot < v; }) - pt;
            for (size_t q = ep[c]; q < ep[c + 1]; ++q) {
                if (pi < np && q == pt[pi].slot) { q += 26; ++pi; continue; }
                if (vs[q].clip[3] > 0) m = std::min(m, vs[q].clip[3]);
            }
            mp[c] = m;
        }, plat::Priority::interactive);
        for (size_t c = 0; c < kChunks; ++c) wmin = std::min(wmin, mins[c]);
        for (int k = 0; k < 2; ++k)   // (the fences' own lists)
            for (uint32_t q = 0; q < fs.fence_vn[k]; ++q)
                if (const float w = fs.fence_out[k].verts[q].clip[3]; w > 0) wmin = std::min(wmin, w);
    }
    return wmin;
}

@implementation GameRenderer (Pass3DDraw)

// A frame wholly far off: the depth's near end brought up to just before it. The DS W-buffers its 3D (depth
// linear in w, as fine far off as near); the depth here is the usual 1/w kind, at float precision -- by ~4000
// units off (the star select's stars) a star's eyes and its face, a hair apart, got the same depths and fought:
// yellow showed through the eyes. With nothing near the camera the near end is moved up to 90% of the nearest
// point, which spreads the depths over what is there. (Frames with anything near, all the levels', keep their
// depths as they are.) Decided here, before the pass: the rounded triangles' pieces take it on the GPU (their
// nearest: their control points', which they lie within); the flat ones' in fillVertices
- (void)findFar:(Pass3 &)p {
    if (!_fs.vert_count()) return;
    const float *P = _hp.proj;
    const float n0 = std::fabs(P[10] - 1) > 1e-6f ? P[14] / (P[10] - 1) : 0, f0 = std::fabs(P[10] + 1) > 1e-6f ? P[14] / (P[10] + 1) : 0;
    const float wmin = nearest_w(_fs);
    const float n1 = 0.9f * wmin, f1 = std::max(f0, wmin * 2);
    if (n0 > 0 && f0 > n0 && wmin < 1e29f && n1 > 8 * n0 && n1 < f1) {
        p.far_on = true; p.far_n1 = n1; p.far_f1 = f1;
        static const bool tr = std::getenv("SM64DS_WB_TRACE") != nullptr;
        if (tr) std::fprintf(stderr, "far frame %u: near %.3f -> %.1f, far %.1f\n", _hp.frame, n0, n1, f1);
    }
}

// the 3D pass's vertices: into one of a few kept buffers, grown as needed (a new one each picture -- 15 MB in
// Whomp's Fortress -- was a fresh allocation and its pages touched for the first time, every picture). Four in turn:
// never one the GPU may still be reading -- at most three pictures are in flight. Taken here: the rounded models'
// pieces are made into it on the GPU before the pass (pn_patch_kernel); the flat ones copied in by fillVertices
- (void)takeVertices:(Pass3 &)p {
    if (!_fs.vert_count()) return;
    const size_t vbytes = _fs.vert_count() * sizeof(V3);
    if (!_vb_free) _vb_free = dispatch_semaphore_create(4);
    dispatch_semaphore_wait(_vb_free, DISPATCH_TIME_FOREVER);   // (a buffer the GPU is done with: the 4th picture back finished)
    const uint32_t ring = _vb_next++ & 3;
    __strong id<MTLBuffer> &slot = _vb_ring[ring];
    if (!slot || slot.length < vbytes) slot = [_device newBufferWithLength:std::max<size_t>(vbytes + vbytes / 4, 1 << 20) options:MTLResourceStorageModeShared];
    p.vb = slot;
    if (!_fs.indices.empty()) {   // the indexed batches' indices (the solid fences), in turn likewise
        const size_t ibytes = _fs.indices.size() * sizeof(uint32_t);
        __strong id<MTLBuffer> &islot = _ib_ring[ring];
        if (!islot || islot.length < ibytes) islot = [_device newBufferWithLength:std::max<size_t>(ibytes + ibytes / 4, 1 << 16) options:MTLResourceStorageModeShared];
        std::memcpy(islot.contents, _fs.indices.data(), ibytes);
        p.ib = islot;
    }
    dispatch_semaphore_t done = _vb_free;
    [p.cb addCompletedHandler:^(id<MTLCommandBuffer>) { dispatch_semaphore_signal(done); }];
    if (!_fs.patches.empty() && _pn_kernel) [self roundModels:p ring:ring];
}

// The rounded models' pieces, made into the pass's vertices on the GPU (pn_patch_kernel)
- (void)roundModels:(const Pass3 &)p ring:(uint32_t)ring {
    const size_t pbytes = _fs.patches.size() * sizeof(PnPatch);
    __strong id<MTLBuffer> &pslot = _pb_ring[ring];
    if (!pslot || pslot.length < pbytes) pslot = [_device newBufferWithLength:std::max<size_t>(pbytes + pbytes / 4, 1 << 16) options:MTLResourceStorageModeShared];
    std::memcpy(pslot.contents, _fs.patches.data(), pbytes);
    PnParams par{};
    std::memcpy(par.proj, _fs.pn_proj, sizeof par.proj);
    par.xscale = _fs.pn_xscale; par.yscale = _fs.pn_yscale;
    par.n1 = p.far_n1; par.f1 = p.far_f1; par.far_on = p.far_on ? 1u : 0u;
    par.count = (uint32_t)_fs.patches.size();
    id<MTLComputeCommandEncoder> ce = [p.cb computeCommandEncoder];
    [ce setComputePipelineState:_pn_kernel];
    [ce setBuffer:pslot offset:0 atIndex:0];
    [ce setBuffer:p.vb offset:0 atIndex:1];
    [ce setBytes:&par length:sizeof par atIndex:2];
    const NSUInteger tg = std::min<NSUInteger>(64, _pn_kernel.maxTotalThreadsPerThreadgroup);
    [ce dispatchThreads:MTLSizeMake(par.count * 9, 1, 1) threadsPerThreadgroup:MTLSizeMake(tg, 1, 1)];   // (a thread a piece)
    [ce endEncoding];
}

// The flat triangles' vertices into the buffer, around the rounded ones' slots (the GPU fills those)
- (void)fillVertices:(const Pass3 &)p {
    if (p.far_on) {   // a frame wholly far off (findFar): the flat triangles' depths here, the rounded ones' on the GPU
        const float n1 = p.far_n1, f1 = p.far_f1;
        auto bring_up = [n1, f1](V3 &v) {
            if (v.clip[3] <= 0) return;
            // depth f (1 - n / w) / (f - n), times w -- w the flat triangle's on a rounded one (its eye.w)
            const float wd = v.eye[3] < 0 ? -v.eye[3] : v.clip[3];
            v.clip[2] = f1 * (wd - n1) / (f1 - n1) * v.clip[3] / wd;
        };
        for (size_t q = 0, pi = 0; q < _fs.verts.size(); ++q) {
            if (pi < _fs.patches.size() && q == _fs.patches[pi].slot) { q += 26; ++pi; continue; }
            bring_up(_fs.verts[q]);
        }
        for (int k = 0; k < 2; ++k)   // (the fences' own lists: no rounded ones)
            for (uint32_t q = 0; q < _fs.fence_vn[k]; ++q) bring_up(_fs.fence_out[k].verts[q]);
    }
    uint8_t *dst = static_cast<uint8_t *>(p.vb.contents);
    size_t from = 0;
    for (const PnPatch &pp : _fs.patches) {
        if (pp.slot > from) std::memcpy(dst + from * sizeof(V3), _fs.verts.data() + from, (pp.slot - from) * sizeof(V3));
        from = pp.slot + 27;
    }
    if (_fs.verts.size() > from) std::memcpy(dst + from * sizeof(V3), _fs.verts.data() + from, (_fs.verts.size() - from) * sizeof(V3));
    for (int k = 0; k < 2; ++k)   // the fences' own lists after them (FrameScene::fence_vat)
        if (_fs.fence_vn[k]) std::memcpy(dst + (size_t)_fs.fence_vat[k] * sizeof(V3), _fs.fence_out[k].verts.data(), (size_t)_fs.fence_vn[k] * sizeof(V3));
}

// The pipeline and depth test a batch is drawn with
- (void)setState:(const Batch &)b fade:(int)fmode cutout:(bool)cut encoder:(id<MTLRenderCommandEncoder>)enc {
    [enc setRenderPipelineState:b.equal ? (b.translucent ? _tri_eq_blend : _tri_eq)
                                : b.shadow == 1 ? _tri_mask
                                : b.translucent ? (b.material == 7 && _materials_on ? _tri_add
                                                   : (b.material == 3 || b.material == 4) ? _tri_blend_g : _tri_blend)
                                : cut ? _tri_cut : _tri_opaque];
    if (fmode) [enc setRenderPipelineState:fmode == 1 ? _tri_mask : _tri_blend];   // (a faded object: depth alone, then its colour)
    [enc setDepthStencilState:b.equal ? (b.depth_write ? _eq_write : _eq_test)
                              : b.shadow == 1 ? _shadow_mask : b.shadow == 2 ? _shadow_draw
                              : b.translucent ? (b.depth_write ? _trans_write : _trans_test)
                              : b.depth_write ? _op_write : _op_test];
    if (fmode) [enc setDepthStencilState:fmode == 1 ? _depth_write : _depth_test];
    [enc setStencilReferenceValue:b.shadow ? (uint32_t)(b.shadow_id << 1) | 1u
                                  : b.translucent ? 0x80u | (uint32_t)b.poly_id << 1 : (uint32_t)b.poly_id << 1];
}

// What the shader is told of a batch; mat: its material map
- (B3)describe:(const Batch &)b fade:(int)fmode cutout:(bool)cut maps:(__strong id<MTLTexture> &)mat {
    B3 u{{b.tw, b.th}, b.tex ? 1 : 0, b.mode, b.translucent ? 1 : 0, b.material,
         (float)std::fmod(_hp.frame / 60.0, 3600.0), _materials_on ? 1 : 0,
         cut ? 1 : 0, 0, -1.0f, 0, {}, {}, {}, 0, {}};
    if (fmode == 2) u.pad3 = (int)std::lround(b.fade * 1000.0f);   // (tri_fs: its opacity)
    auto mi = b.tex ? _mat_by_key.find(b.tex) : _mat_by_key.end();
    u.matmap = mi != _mat_by_key.end();
    u.matid = u.matmap && _fs.matid_keys.count(b.tex);
    u.wrap = (int)b.wrap;
    u.prints = b.tex && _fs.soft_keys.count(b.tex) ? 1 : 0;
    if (auto ti = b.tex && g_set.ambience ? _fs.tree_keys.find(b.tex) : _fs.tree_keys.end(); ti != _fs.tree_keys.end() && ti->second.rustle)
        u.rustle = (int)std::lround(ti->second.canopy_end * 100);   // a tree's foliage, down to this % of the picture
    static const bool no_fuzz = std::getenv("SM64DS_NO_FUZZ") != nullptr;   // debugging: without it
    if (g_set.grass && b.tex && !no_fuzz) {   // beyond the grass and the hedge leaves: their look carried on in the texture
        u.fuzz = _fs.grass.grass_tex.count(b.tex) ? (_fs.grass.grass_masks.count(b.tex) ? 3 : 1) : _fs.hedge_tex.count(b.tex) ? 2 : 0;
        u.fuzz_range = std::getenv("SM64DS_GRASS_RANGE") ? (float)std::atof(std::getenv("SM64DS_GRASS_RANGE")) : 800.0f;
    }
    auto ri = b.tex ? _rough_by_key.find(b.tex) : _rough_by_key.end();
    u.rough = ri != _rough_by_key.end() ? ri->second : -1.0f;
    mat = u.matmap ? mi->second : _mat_none;
    auto wi = b.tex && _ripple[0] && _ripple[1] ? _water_by_key.find(b.tex) : _water_by_key.end();
    if (wi != _water_by_key.end()) {
        u.water = 1;
        std::memcpy(u.wpar, wi->second.par, sizeof u.wpar);
        std::memcpy(u.wshallow, wi->second.shallow, sizeof u.wshallow);
        std::memcpy(u.wdeep, wi->second.deep, sizeof u.wdeep);
    }
    return u;
}

- (void)drawBatches:(const Pass3 &)p encoder:(id<MTLRenderCommandEncoder>)enc {
    [enc setVertexBuffer:p.vb offset:0 atIndex:0];
    id<MTLBuffer> ib = p.ib;
    // a batch: its vertices three a triangle, or (ifirst: the solid fences) its indices, each a vertex after its first
    auto draw = [&](const Batch &b) {
        if (b.ifirst < 0) [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:b.first vertexCount:b.count];
        else if (b.count && ib)
            [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:b.count indexType:MTLIndexTypeUInt32 indexBuffer:ib
                     indexBufferOffset:(NSUInteger)b.ifirst * sizeof(uint32_t) instanceCount:1 baseVertex:(NSInteger)b.first baseInstance:0];
    };
    bool grass_drawn = false;   // the grass after the opaque scenery, before anything see-through
    // (the faded objects last: their depth, then their colour over the scene -- only their nearest surface, once)
    std::vector<std::pair<const Batch *, int>> order;
    order.reserve(_fs.batches.size() + 8);
    for (const Batch &b : _fs.batches) if (b.fade >= 0.999f) order.push_back({&b, 0});
    for (int fm = 1; fm <= 2; ++fm) for (const Batch &b : _fs.batches) if (b.fade < 0.999f) order.push_back({&b, fm});
    for (int rep3d = pass_repeat("3d"); rep3d-- > 0;)   // (SM64DS_REPEAT 3d=N: measuring)
    for (const auto &[bp, fmode] : order) {
        const Batch &b = *bp;
        if (!grass_drawn && (b.translucent || b.shadow || fmode)) { [self drawGrass:enc]; grass_drawn = true; }
        const bool cut = !b.translucent && !b.shadow && b.tex && _tex_cutout[b.tex];
        [self setState:b fade:fmode cutout:cut encoder:enc];
        id<MTLTexture> mat = nil;
        B3 u = [self describe:b fade:fmode cutout:cut maps:mat];
        // a see-through polygon of a clear-or-solid DS texture, blended plainly: its two passes (tri_fs)
        static const bool no_two_pass = std::getenv("SM64DS_NO_TWO_PASS") != nullptr;   // debugging
        const bool two_pass = !no_two_pass && b.translucent && !b.shadow && !b.equal && b.tex && !(b.material == 7 && _materials_on) &&
                              b.material != 3 && b.material != 4 && (_tex_binary_alpha[b.tex] || b.lens);   // (a lens mask: its solid part with depth)
        [enc setFragmentTexture:mat atIndex:1];
        [enc setFragmentTexture:_ripple[0] ? _ripple[0] : _mat_none atIndex:2];
        [enc setFragmentTexture:_ripple[1] ? _ripple[1] : _mat_none atIndex:3];
        [enc setFragmentBytes:&u length:sizeof u atIndex:0];
        if (b.tex) {
            auto tk = _tex_by_key.find(b.tex);   // find, not []: [] would cache an empty entry
            if (tk == _tex_by_key.end() || !tk->second) continue;   // not built yet: next frame
            id<MTLTexture> bt = tk->second;
            if (b.tex == kHallPaintingKey && g_vs_course_state != 0xFFFFFFFFu)   // the VS course select: the course's painting
                if (id<MTLTexture> cp = [self coursePainting:(int)(g_vs_course_state & 0xFF)]) bt = cp;
            [enc setFragmentTexture:bt atIndex:0];
            [enc setFragmentSamplerState:[self samplerFor:b.wrap] atIndex:0];
        }
        if (two_pass) {
            u.cutout = b.lens ? 4 : 2;   // (a lens mask's solid part clears the G-buffer under it: _tri_lens)
            if (b.lens && !fmode) [enc setRenderPipelineState:_tri_lens];
            [enc setFragmentBytes:&u length:sizeof u atIndex:0];
            draw(b);
            if (b.lens && !fmode) [enc setRenderPipelineState:_tri_blend];
            u.cutout = 3;
            [enc setFragmentBytes:&u length:sizeof u atIndex:0];
            [enc setDepthStencilState:_trans_rim];
            draw(b);
            continue;
        }
        draw(b);
    }
    if (!grass_drawn) [self drawGrass:enc];
}

// The silhouette through walls: the players' nearest eye depth, on its own
- (void)drawSilhouette:(Pass3 &)p {
    p.menu_glow = [self menuGlow] && _sil_pipe && !_fs.sil_tris.empty();   // (the menus' gold stars: their haze)
    p.mg_glow = ([self mgGlow] || p.menu_glow) && _sil_pipe && !_fs.sil_tris.empty();   // (the Bounce games' chosen Mario: his depth for the glow)
    p.sil = ((g_set.silhouette || g_set.motion_blur || g_set.cannon_fx) && _sil_pipe && !_fs.sil_tris.empty() && _hp.play) || p.mg_glow;
    if (!p.sil) return;
    if (!_sil_z || _sil_z.width != _t3.width || _sil_z.height != _t3.height) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Float width:_t3.width height:_t3.height mipmapped:NO];
        d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        d.storageMode = MTLStorageModePrivate;
        _sil_z = [_device newTextureWithDescriptor:d];
        d.pixelFormat = MTLPixelFormatDepth32Float;
        d.usage = MTLTextureUsageRenderTarget;
        d.storageMode = MTLStorageModeMemoryless;
        _sil_depth = [_device newTextureWithDescriptor:d];
    }
    MTLRenderPassDescriptor *sp = [MTLRenderPassDescriptor renderPassDescriptor];
    sp.colorAttachments[0].texture = _sil_z;
    sp.colorAttachments[0].loadAction = MTLLoadActionClear;
    sp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
    sp.colorAttachments[0].storeAction = MTLStoreActionStore;
    sp.depthAttachment.texture = _sil_depth;
    sp.depthAttachment.loadAction = MTLLoadActionClear;
    sp.depthAttachment.clearDepth = 1.0;
    sp.depthAttachment.storeAction = MTLStoreActionDontCare;
    id<MTLRenderCommandEncoder> se = [p.cb renderCommandEncoderWithDescriptor:sp];
    FxP fx{};
    std::memcpy(fx.proj, _hp.proj, sizeof fx.proj);
    scene::clip_rows(fx.proj, _yscale, _yshift);
    fx.xscale = (_ultra || _hplus ? _xscale : _wide ? _wshare : 1.0f);
    [se setRenderPipelineState:_sil_pipe];
    [se setDepthStencilState:_sil_dss];
    [se setCullMode:MTLCullModeNone];
    [se setVertexBytes:&fx length:sizeof fx atIndex:0];
    id<MTLBuffer> tb = [_device newBufferWithBytes:_fs.sil_tris.data() length:_fs.sil_tris.size() * sizeof(float) options:MTLResourceStorageModeShared];
    [se setVertexBuffer:tb offset:0 atIndex:1];
    [se drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:_fs.sil_tris.size() / 4];
    // the rounded players' pieces too, nearest kept (sil_pn_vs; vb: the 3D pass's vertices, pn_patch_kernel's pieces in them)
    if (!_fs.sil_pn.empty() && p.vb && _sil_pn_pipe && _pn_kernel) {
        id<MTLBuffer> sb = [_device newBufferWithBytes:_fs.sil_pn.data() length:_fs.sil_pn.size() * sizeof(uint32_t) options:MTLResourceStorageModeShared];
        [se setRenderPipelineState:_sil_pn_pipe];
        [se setVertexBuffer:p.vb offset:0 atIndex:1];
        [se setVertexBuffer:sb offset:0 atIndex:2];
        [se drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:_fs.sil_pn.size() * 27];
    }
    [se endEncoding];
}

@end
