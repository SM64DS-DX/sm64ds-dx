// PostFX: the sun's shadow maps (Shadows: Shadow mapped): the cascades drawn from the sun, looked up per pixel.
#include "renderer/metal/post/post_fx.h"
#include "renderer/metal/samplers.h"

id<MTLTexture> post_cover(id<MTLDevice> dev, const PostInput &in) {
    if (in.cover) return in.cover;
    static id<MTLTexture> none;   // (no cover handed on: a texel of none)
    if (!none) {
        MTLTextureDescriptor *cd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm width:1 height:1 mipmapped:NO];
        none = [dev newTextureWithDescriptor:cd];
        const uint8_t zero = 0;
        [none replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:&zero bytesPerRow:1];
    }
    return none;
}

@implementation PostFX (ShadowMap)

// The sun's shadow maps: the scene's world triangles drawn from the sun, a near cascade round where the camera looks
// and a wide one; each pixel then looked up (smap_kernel). Their centres snapped to whole texels in the sun's view, so
// the shadows' edges hold still as the camera moves (not crawling a texel at a time)
- (void)shadowMap:(id<MTLCommandBuffer>)cb input:(const PostInput &)in from:(id<MTLTexture>)src to:(id<MTLTexture>)dst width:(int)w height:(int)h {
    const float *V = in.view;   // eye -> world: world = (dot(V0..2, e - t), dot(V3..5, ..), dot(V6..8, ..)), t = V9..11
    auto wd = [&](const float *e, float *o) { for (int r = 0; r < 3; ++r) o[r] = V[r * 3] * e[0] + V[r * 3 + 1] * e[1] + V[r * 3 + 2] * e[2]; };
    float Lw[3], cam[3], fwd[3];
    wd(in.light, Lw);
    { const float e[3] = {-V[9], -V[10], -V[11]}; wd(e, cam); }
    { const float e[3] = {0, 0, -1}; wd(e, fwd); }
    auto norm = [](float *v) { const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); if (l > 1e-6f) for (int k = 0; k < 3; ++k) v[k] /= l; };
    norm(Lw);
    fwd[1] = 0; norm(fwd);   // (level: the ground ahead)
    // the sun's frame: r, u across its view, Lw toward it
    float up[3] = {0, 1, 0};
    if (std::fabs(Lw[1]) > 0.95f) { up[0] = 0; up[1] = 0; up[2] = 1; }
    float r[3] = {up[1] * Lw[2] - up[2] * Lw[1], up[2] * Lw[0] - up[0] * Lw[2], up[0] * Lw[1] - up[1] * Lw[0]};
    norm(r);
    const float u[3] = {Lw[1] * r[2] - Lw[2] * r[1], Lw[2] * r[0] - Lw[0] * r[2], Lw[0] * r[1] - Lw[1] * r[0]};
    static const float near_r = std::getenv("SM64DS_SMAP_NEAR") ? (float)std::atof(std::getenv("SM64DS_SMAP_NEAR")) : 140.0f;   // (view units: a Yoshi is ~19 tall)
    static const float wide_r = std::getenv("SM64DS_SMAP_WIDE") ? (float)std::atof(std::getenv("SM64DS_SMAP_WIDE")) : 1100.0f;
    const float R[2] = {near_r, wide_r}, ahead[2] = {near_r * 0.6f, wide_r * 0.6f}, D = 4000.0f;
    SMParams sp{};
    sp.pad1 = grass_shadow_skip();   // (grass: what stands this close toward the sun casts no shadow on it)
    for (int k = 0; k < 2; ++k) {
        float C[3];
        for (int q = 0; q < 3; ++q) C[q] = cam[q] + fwd[q] * ahead[k];
        const float texel = 2.0f * R[k] / kSmapSize;
        float cx = r[0] * C[0] + r[1] * C[1] + r[2] * C[2], cy = u[0] * C[0] + u[1] * C[1] + u[2] * C[2];
        cx = std::floor(cx / texel) * texel; cy = std::floor(cy / texel) * texel;
        const float cz = Lw[0] * C[0] + Lw[1] * C[1] + Lw[2] * C[2];
        // rows: x = (r.P - cx) / R, y = (u.P - cy) / R, z = (cz + D - Lw.P) / 2D (nearer the sun: smaller)
        const float rows[4][4] = {{r[0] / R[k], r[1] / R[k], r[2] / R[k], -cx / R[k]},
                                  {u[0] / R[k], u[1] / R[k], u[2] / R[k], -cy / R[k]},
                                  {-Lw[0] / (2 * D), -Lw[1] / (2 * D), -Lw[2] / (2 * D), (cz + D) / (2 * D)},
                                  {0, 0, 0, 1}};
        for (int c = 0; c < 4; ++c) for (int rr = 0; rr < 4; ++rr) sp.lvp[k][c * 4 + rr] = rows[rr][c];   // (columns, as Metal's float4x4)
    }
    for (int k = 0; k < 3; ++k) { sp.w0[k] = V[k]; sp.w1[k] = V[3 + k]; sp.w2[k] = V[6 + k]; sp.wt[k] = V[9 + k]; sp.light[k] = in.light[k]; }
    sp.light[3] = in.light_on ? 1.0f : 0.0f;
    sp.reach[0] = R[0]; sp.reach[1] = R[1]; sp.reach[2] = (float)kSmapSize;
    static const float strength = std::getenv("SM64DS_SHADOW_STRENGTH") ? std::strtof(std::getenv("SM64DS_SHADOW_STRENGTH"), nullptr) : 0.42f;
    sp.strength = strength;
    static const float bias = std::getenv("SM64DS_SMAP_BIAS") ? (float)std::atof(std::getenv("SM64DS_SMAP_BIAS")) : 0.35f;
    sp.bias = bias;
    // Things in the air cast straight down, not along the sun: "?" blocks and stars (cols bit 24), and a player off the
    // ground (his own triangles, bit 26, near where he is: in.air) -- those go into the straight-down map instead.
    // A player is off the ground when the highest ground under his feet (the scene's other triangles there) is more
    // than 4 units below them (view units; the traced shadows turn down from 2 to 8)
    const float *TV = in.rt_verts;
    const uint32_t n = in.rt_tris;
    bool aloft[4] = {false, false, false, false};
    float jump_ground[4] = {0, 0, 0, 0}, jump_keep[4] = {0, 0, 0, 0}, jlo, jhi;
    jump_shadow_range(jlo, jhi);
    // (Lw, above: the sun's way in the world, toward it -- a rising player's triangles are sheared along it: straight down,
    //  a point of him at height y lands where the sun would have cast it; a low sun's: no further than a steep one's)
    const float jlw_y = std::max(Lw[1], 0.05f);
    for (int k = 0; k < 4; ++k) {
        const float *a = in.air[k];
        if (a[3] < 0.5f) continue;
        float ground = -1e30f;
        for (uint32_t t = 0; t < n; ++t) {
            const uint32_t col = in.rt_cols ? in.rt_cols[t] : 0u;
            if (col & 0x05000000u) continue;   // (blocks and players: not ground)
            const float *v = TV + (size_t)t * 9;
            const float x0 = v[0], z0 = v[2], x1 = v[3], z1 = v[5], x2 = v[6], z2 = v[8];
            if (a[0] < std::min({x0, x1, x2}) || a[0] > std::max({x0, x1, x2}) || a[2] < std::min({z0, z1, z2}) || a[2] > std::max({z0, z1, z2})) continue;
            const float det = (z1 - z2) * (x0 - x2) + (x2 - x1) * (z0 - z2);
            if (std::fabs(det) < 1e-6f) continue;
            const float l0 = ((z1 - z2) * (a[0] - x2) + (x2 - x1) * (a[2] - z2)) / det, l1 = ((z2 - z0) * (a[0] - x2) + (x0 - x2) * (a[2] - z2)) / det, l2 = 1 - l0 - l1;
            if (l0 < 0 || l1 < 0 || l2 < 0) continue;
            const float y = l0 * v[1] + l1 * v[4] + l2 * v[7];
            if (y <= a[1] + 1.0f && y > ground) ground = y;
        }
        // (off the ground at all: into the straight-down map, sheared there along the sun as far as he is not yet turned)
        jump_ground[k] = ground;
        const float hgt = a[1] - ground;
        aloft[k] = hgt > jlo;
        const float t = std::clamp((hgt - jlo) / std::max(jhi - jlo, 1e-3f), 0.0f, 1.0f);
        jump_keep[k] = 1.0f - t * t * (3.0f - 2.0f * t);   // (smoothstep: how much of the sun's way is left)
    }
    auto owner = [&](const float *v) {   // (as air_player_at: the player whose body this point is in)
        const float cx = (v[0] + v[3] + v[6]) / 3, cy = (v[1] + v[4] + v[7]) / 3, cz = (v[2] + v[5] + v[8]) / 3;
        for (int k = 0; k < 4; ++k) {
            const float *a = in.air[k];
            if (a[3] < 0.5f) continue;
            if (std::hypot(cx - a[0], cz - a[2]) < 14.0f && cy > a[1] - 4.0f && cy < a[1] + 30.0f) return k;
        }
        return -1;
    };
    // (the sun's maps drawn from the scene's whole list, those cast straight down marked to leave out -- a copy of nearly
    //  every triangle, made and then copied again into a buffer, was ~0.5 ms of every picture's CPU; SM64DS_SMAP_COPY:
    //  as before)
    static const bool copy_sun = std::getenv("SM64DS_SMAP_COPY") != nullptr;
    thread_local std::vector<float> sun_v, down_v;
    thread_local std::vector<uint8_t> skip;
    sun_v.clear(); down_v.clear();
    skip.assign(n, 0);
    if (copy_sun) sun_v.reserve((size_t)n * 9);
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (uint32_t t = 0; t < n; ++t) {
        const uint32_t col = in.rt_cols ? in.rt_cols[t] : 0u;
        bool down = (col & 0x01000000u) != 0;
        const float *v = TV + (size_t)t * 9;
        int jk = -1;
        if (!down && (col & 0x04000000u)) { const int k = owner(v); down = k >= 0 && aloft[k]; if (down) jk = k; }
        if (down) {
            skip[t] = 1;
            float sv[9];
            std::memcpy(sv, v, sizeof sv);
            if (jk >= 0 && jump_keep[jk] > 0.0f)   // (sheared along the sun as far as he is not yet turned straight down)
                for (int q = 0; q < 3; ++q) {
                    const float up = (sv[q * 3 + 1] - jump_ground[jk]) * jump_keep[jk] / jlw_y;
                    sv[q * 3] -= Lw[0] * up;
                    sv[q * 3 + 2] -= Lw[2] * up;
                }
            down_v.insert(down_v.end(), sv, sv + 9);
            for (int q = 0; q < 3; ++q) for (int c = 0; c < 3; ++c) { lo[c] = std::min(lo[c], sv[q * 3 + c]); hi[c] = std::max(hi[c], sv[q * 3 + c]); }
        } else if (copy_sun) sun_v.insert(sun_v.end(), v, v + 9);
    }
    const bool whole = !copy_sun && _smap_draw_skip && n > 0;   // (the sun's maps from the whole list)
    // the straight-down map: square over what is in the air, as tight as it allows (a texel a few hundredths of a unit)
    if (!down_v.empty()) {
        const float half = std::max(8.0f, 0.5f * std::max(hi[0] - lo[0], hi[2] - lo[2]) + 4.0f);
        const float cx = 0.5f * (lo[0] + hi[0]), cz = 0.5f * (lo[2] + hi[2]), top = hi[1] + 1.0f, depth = 4000.0f;
        // rows: x = (X - cx) / half, y = -(Z - cz) / half, z = (top - Y) / depth (nearer the sky: smaller)
        const float rows[4][4] = {{1.0f / half, 0, 0, -cx / half}, {0, 0, -1.0f / half, cz / half}, {0, -1.0f / depth, 0, top / depth}, {0, 0, 0, 1}};
        for (int c = 0; c < 4; ++c) for (int rr = 0; rr < 4; ++rr) sp.lvp[2][c * 4 + rr] = rows[rr][c];
        sp.down_on = 1.0f;
        sp.reach[3] = half;
    }
    // the depth: the solid triangles, both of the sun's cascades; what is in the air, straight down
    id<MTLBuffer> vb = whole ? [self worldTris:TV count:n cb:cb]
                     : sun_v.empty() ? nil : [_dev newBufferWithBytes:sun_v.data() length:sun_v.size() * sizeof(float) options:MTLResourceStorageModeShared];
    id<MTLBuffer> skipb = whole ? [self pooled:skip.data() bytes:skip.size() cb:cb] : nil;
    id<MTLBuffer> dvb = down_v.empty() ? nil : [_dev newBufferWithBytes:down_v.data() length:down_v.size() * sizeof(float) options:MTLResourceStorageModeShared];
    // indoors (no sun): no sun cascades -- the overhead and the lamps instead (ism_kernel)
    const bool indoor = in.overhead && !in.light_on && _ov_peel && _ov_first && _ov_recv && _ov_spread && _ov_floor_k && _lamp_draw && _ism_apply;
    for (int k = indoor ? 2 : 0; k < 3; ++k) {
        id<MTLBuffer> b = k < 2 ? vb : dvb;
        const NSUInteger verts = k < 2 && whole ? (NSUInteger)n * 3 : (k < 2 ? sun_v.size() : down_v.size()) / 3;
        MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
        pd.depthAttachment.texture = _smap;
        pd.depthAttachment.slice = (NSUInteger)k;
        pd.depthAttachment.loadAction = MTLLoadActionClear;
        pd.depthAttachment.storeAction = MTLStoreActionStore;
        pd.depthAttachment.clearDepth = 1.0;
        id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:pd];
        [e setRenderPipelineState:k < 2 && whole ? _smap_draw_skip : _smap_draw];
        [e setDepthStencilState:_smap_ds];
        [e setCullMode:MTLCullModeNone];
        static const float slope = std::getenv("SM64DS_SMAP_SLOPE") ? (float)std::atof(std::getenv("SM64DS_SMAP_SLOPE")) : 1.5f;
        [e setDepthBias:1.0f / (2 * D) * 0.15f * (k == 1 ? R[1] / R[0] : 1.0f) slopeScale:slope clamp:0.0f];
        if (b) {
            [e setVertexBuffer:b offset:0 atIndex:0];
            [e setVertexBytes:sp.lvp[k] length:sizeof sp.lvp[k] atIndex:1];
            if (k < 2 && whole) [e setVertexBuffer:skipb offset:0 atIndex:2];
            [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:verts];
        }
        [e endEncoding];
    }
    ISMParams ip{};
    if (indoor) {
        id<MTLBuffer> ab = whole ? vb : [self worldTris:TV count:n cb:cb];   // (every triangle: the players' and blocks' too)
        // the overhead: square round where the camera looks, snapped to its texels
        static const float ov_half = std::getenv("SM64DS_OV_HALF") ? (float)std::atof(std::getenv("SM64DS_OV_HALF")) : 260.0f;
        const float otex = 2.0f * ov_half / kOvSize;
        const float cx = std::floor((cam[0] + fwd[0] * ov_half * 0.5f) / otex) * otex, cz = std::floor((cam[2] + fwd[2] * ov_half * 0.5f) / otex) * otex;
        // (seen from below: z = (Y - bottom) / range, the lowest first; four layers, each the next one up -- ov_peel_fs)
        const float range = 2500.0f, bottom = cam[1] - 1250.0f;
        const float orows[4][4] = {{1.0f / ov_half, 0, 0, -cx / ov_half}, {0, 0, -1.0f / ov_half, cz / ov_half}, {0, 1.0f / range, 0, -bottom / range}, {0, 0, 0, 1}};
        for (int c = 0; c < 4; ++c) for (int rr = 0; rr < 4; ++rr) ip.ov[c * 4 + rr] = orows[rr][c];
        ip.ovr[0] = ov_half; ip.ovr[1] = (float)kOvSize; ip.ovr[2] = range; ip.ovr[3] = bottom;
        if (ab && n) {   // the floors in view, where the layers start (ov_recv_kernel)
            id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];
            [bl fillBuffer:_ov_fa range:NSMakeRange(0, _ov_fa.length) value:0xFF];
            [bl endEncoding];
            id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder];
            [ce setTexture:in.pos atIndex:0];
            [ce setTexture:in.nrm atIndex:1];
            [ce setBytes:&sp length:sizeof sp atIndex:0];
            [ce setBytes:&ip length:sizeof ip atIndex:1];
            [ce setBuffer:_ov_fa offset:0 atIndex:2];
            dispatch(ce, _ov_recv, (int)in.pos.width, (int)in.pos.height);
            for (uint32_t k = 0; k < 2; ++k) {
                const uint32_t dir[2] = {k, (uint32_t)kOvSize};
                [ce setBuffer:k == 0 ? _ov_fa : _ov_fb offset:0 atIndex:0];
                [ce setBuffer:k == 0 ? _ov_fb : _ov_fa offset:0 atIndex:1];
                [ce setBytes:dir length:sizeof dir atIndex:2];
                dispatch(ce, _ov_spread, kOvSize, kOvSize);
            }
            [ce setBuffer:_ov_fa offset:0 atIndex:0];
            [ce setTexture:_ov_floor atIndex:0];
            dispatch(ce, _ov_floor_k, kOvSize, kOvSize);
            [ce endEncoding];
        }
        for (int k = 0; k < 4 && ab && n; ++k) {
            MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
            pd.depthAttachment.texture = _ov[k];
            pd.depthAttachment.loadAction = MTLLoadActionClear;
            pd.depthAttachment.storeAction = MTLStoreActionStore;
            pd.depthAttachment.clearDepth = 1.0;
            id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:pd];
            [e setRenderPipelineState:k == 0 ? _ov_first : _ov_peel];
            [e setDepthStencilState:_smap_ds];
            [e setCullMode:MTLCullModeNone];
            [e setVertexBuffer:ab offset:0 atIndex:0];
            [e setVertexBytes:ip.ov length:sizeof ip.ov atIndex:1];
            [e setFragmentTexture:k == 0 ? _ov_floor : _ov[k - 1] atIndex:0];
            [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:(NSUInteger)n * 3];
            [e endEncoding];
        }
        ip.lp[3] = ab && n && !std::getenv("SM64DS_ISM_NOOV") ? (std::getenv("SM64DS_ISM_DEBUG") ? 3.0f : 1.0f) : 0.0f;   // (testing: the overhead off; its view)
        // the lamps: in the world; each a cube of depth from 22 units out to its reach
        const float lnear = 22.0f;
        float lm[24][16];
        int nl = 0;
        static const bool no_lamps = std::getenv("SM64DS_ISM_NOLAMP") != nullptr;   // (testing: the lamps' off)
        for (int i = 0; i < (no_lamps ? 0 : std::min(in.lamp_n, 4)); ++i) {
            const float R = in.lamps[i][3];
            if (R <= lnear + 2.0f) continue;
            const float e3[3] = {in.lamps[i][0] - V[9], in.lamps[i][1] - V[10], in.lamps[i][2] - V[11]};
            float Lp[3];
            wd(e3, Lp);
            for (int k = 0; k < 3; ++k) ip.lamp[nl][k] = Lp[k];
            ip.lamp[nl][3] = R;
            const float A = R / (R - lnear), B = -R * lnear / (R - lnear);
            for (int f = 0; f < 6; ++f) {
                const float *F = kFace[f][0], *Rt = kFace[f][1], *U = kFace[f][2];
                auto dotL = [&](const float *a) { return a[0] * Lp[0] + a[1] * Lp[1] + a[2] * Lp[2]; };
                const float rows[4][4] = {{Rt[0], Rt[1], Rt[2], -dotL(Rt)}, {U[0], U[1], U[2], -dotL(U)},
                                          {A * F[0], A * F[1], A * F[2], -A * dotL(F) + B}, {F[0], F[1], F[2], -dotL(F)}};
                for (int c = 0; c < 4; ++c) for (int rr = 0; rr < 4; ++rr) lm[nl * 6 + f][c * 4 + rr] = rows[rr][c];
            }
            ++nl;
        }
        ip.lp[0] = lnear; ip.lp[1] = (float)kLampSize; ip.lp[2] = (float)nl;
        if (nl > 0 && ab && n) {
            MTLRenderPassDescriptor *pd = [MTLRenderPassDescriptor renderPassDescriptor];
            pd.depthAttachment.texture = _lampmap;
            pd.depthAttachment.loadAction = MTLLoadActionClear;
            pd.depthAttachment.storeAction = MTLStoreActionStore;
            pd.depthAttachment.clearDepth = 1.0;
            pd.renderTargetArrayLength = 24;
            id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:pd];
            [e setRenderPipelineState:_lamp_draw];
            [e setDepthStencilState:_smap_ds];
            [e setCullMode:MTLCullModeNone];
            [e setDepthBias:0.0f slopeScale:1.5f clamp:0.0f];
            [e setVertexBuffer:ab offset:0 atIndex:0];
            [e setVertexBytes:lm length:sizeof(float) * 16 * 6 * nl atIndex:1];
            [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:(NSUInteger)n * 3 instanceCount:(NSUInteger)(6 * nl)];
            [e endEncoding];
        }
    }
    id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
    sm64ds_bind_samplers(_dev, e);   // (the Slang shaders' samplers)
    [e setTexture:src atIndex:0];
    [e setTexture:in.pos atIndex:1];
    [e setTexture:in.nrm atIndex:2];
    [e setTexture:dst atIndex:3];
    [e setTexture:_smap atIndex:4];
    [e setTexture:post_cover(_dev, in) atIndex:10];
    [e setBytes:&sp length:sizeof sp atIndex:0];
    if (indoor) {
        [e setTexture:_ov[0] atIndex:5];
        [e setTexture:_ov[1] atIndex:6];
        [e setTexture:_lampmap atIndex:7];
        [e setTexture:_ov[2] atIndex:8];
        [e setTexture:_ov[3] atIndex:9];
        [e setBytes:&ip length:sizeof ip atIndex:1];
        for (int rep_ = pass_repeat("smap"); rep_-- > 0;) dispatch(e, _ism_apply, w, h);
    } else
        for (int rep_ = pass_repeat("smap"); rep_-- > 0;) dispatch(e, _smap_apply, w, h);
    [e endEncoding];
}

@end
