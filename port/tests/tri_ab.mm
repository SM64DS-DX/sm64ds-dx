// tri_ab.mm (the check for what the golden routes never reach): the 3D layer's draws -- tri_vs
// with tri_fs, tri_water_fs (reading the position target in place) and tri_eq_fs -- by an old and a new scene library
// from the same made-up triangles, textures and settings, with every branch of the shading switched on in some case
// (materials, water ripples and foam, prints in snow and sand, snow glints, wet prints, lava's glow, wakes, caustics,
// lamps, storms, clouds and Rainbow Ride's tints, grass fuzz, trees' rustle, per-texel materials, shafts, fog, rim,
// the occluder dither, the debug views); and the rounded models' pn_patch_kernel on made-up patches. Every target
// (32-bit float) compared bit for bit, once added up and once depth-tested.
//   build: clang++ -std=c++20 -O1 -fobjc-arc -I port/game/app port/tests/tri_ab.mm -framework Metal -framework Foundation -o tri_ab
//   the old library: segedit <old sm64ds> -extract __TEXT __sh_scene old_scene.metallib
//   the new one:     build/game/app/gen/shaders_scene.metallib
//   tri_ab old_scene.metallib new_scene.metallib [only: a part of the case names]
#import <Metal/Metal.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <vector>
#include <string>
#include <random>
#include "renderer/shader_types.h"
using namespace shader_types;
static id<MTLDevice> dev; static id<MTLCommandQueue> q;
static const int W = 320, H = 240;
static int bad = 0; static const char *only = nullptr;
static std::mt19937 rng(4321);
static float U(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }
static id<MTLTexture> rtex(int w, int h, bool premul, float amin) {
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:w height:h mipmapped:YES];
    id<MTLTexture> t = [dev newTextureWithDescriptor:td];
    for (int l = 0; l < (int)t.mipmapLevelCount; ++l) {
        const int lw = std::max(1, w >> l), lh = std::max(1, h >> l);
        std::vector<uint8_t> px((size_t)lw * lh * 4);
        for (int i = 0; i < lw * lh; ++i) {
            const float a = U(amin, 1);
            for (int c = 0; c < 3; ++c) px[i * 4 + c] = (uint8_t)(U(0, 1) * (premul ? a : 1) * 255);
            px[i * 4 + 3] = (uint8_t)(a * 255);
        }
        [t replaceRegion:MTLRegionMake2D(0, 0, lw, lh) mipmapLevel:l withBytes:px.data() bytesPerRow:lw * 4];
    }
    return t;
}
struct Case { std::string fs; B3 b; Frame3 f; Prints *pr; std::vector<V3> v; id<MTLTexture> tex, mtex, ra, rb; bool linear; std::vector<float> under; };
static std::vector<float> draw(id<MTLLibrary> lib, const Case &c, bool depthpass) {
    MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = [lib newFunctionWithName:@"tri_vs"];
    pd.fragmentFunction = [lib newFunctionWithName:@(c.fs.c_str())];
    for (int a = 0; a < 3; ++a) {
        pd.colorAttachments[a].pixelFormat = MTLPixelFormatRGBA32Float;
        if (!depthpass && a != 1) {   // (target 1 is read in place: kept unblended)
            pd.colorAttachments[a].blendingEnabled = YES;
            pd.colorAttachments[a].sourceRGBBlendFactor = pd.colorAttachments[a].sourceAlphaBlendFactor = MTLBlendFactorOne;
            pd.colorAttachments[a].destinationRGBBlendFactor = pd.colorAttachments[a].destinationAlphaBlendFactor = MTLBlendFactorOne;
        }
    }
    pd.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
    NSError *err = nil;
    id<MTLRenderPipelineState> ps = [dev newRenderPipelineStateWithDescriptor:pd error:&err];
    if (!ps) { printf("pipeline %s: %s\n", c.fs.c_str(), err.localizedDescription.UTF8String); exit(1); }
    MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
    std::vector<id<MTLTexture>> ts;
    for (int a = 0; a < 3; ++a) {
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:W height:H mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget; td.storageMode = MTLStorageModeShared;
        ts.push_back([dev newTextureWithDescriptor:td]);
        if (a == 1 && !c.under.empty()) [ts.back() replaceRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0 withBytes:c.under.data() bytesPerRow:W * 16];
        rp.colorAttachments[a].texture = ts.back();
        rp.colorAttachments[a].loadAction = a == 1 && !c.under.empty() ? MTLLoadActionLoad : MTLLoadActionClear;
        rp.colorAttachments[a].clearColor = MTLClearColorMake(0, 0, 0, 0); rp.colorAttachments[a].storeAction = MTLStoreActionStore;
    }
    MTLTextureDescriptor *dd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float width:W height:H mipmapped:NO];
    dd.usage = MTLTextureUsageRenderTarget; dd.storageMode = MTLStorageModeShared;
    id<MTLTexture> dt = [dev newTextureWithDescriptor:dd];
    rp.depthAttachment.texture = dt; rp.depthAttachment.loadAction = MTLLoadActionClear; rp.depthAttachment.clearDepth = 1; rp.depthAttachment.storeAction = MTLStoreActionStore;
    MTLDepthStencilDescriptor *dsd = [MTLDepthStencilDescriptor new];
    dsd.depthCompareFunction = depthpass ? MTLCompareFunctionLess : MTLCompareFunctionAlways; dsd.depthWriteEnabled = depthpass;
    id<MTLCommandBuffer> cb = [q commandBuffer];
    id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
    [e setRenderPipelineState:ps]; [e setDepthStencilState:[dev newDepthStencilStateWithDescriptor:dsd]];
    [e setVertexBuffer:[dev newBufferWithBytes:c.v.data() length:c.v.size() * sizeof(V3) options:MTLResourceStorageModeShared] offset:0 atIndex:0];
    [e setFragmentBytes:&c.b length:sizeof c.b atIndex:0];
    [e setFragmentBytes:&c.f length:sizeof c.f atIndex:1];
    [e setFragmentBuffer:[dev newBufferWithBytes:c.pr length:sizeof(Prints) options:MTLResourceStorageModeShared] offset:0 atIndex:2];
    [e setFragmentTexture:c.tex atIndex:0]; [e setFragmentTexture:c.mtex atIndex:1];
    [e setFragmentTexture:c.ra atIndex:2]; [e setFragmentTexture:c.rb atIndex:3];
    MTLSamplerDescriptor *sd = [MTLSamplerDescriptor new];
    sd.minFilter = sd.magFilter = c.linear ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest;
    sd.mipFilter = MTLSamplerMipFilterLinear; sd.sAddressMode = sd.tAddressMode = MTLSamplerAddressModeRepeat;
    [e setFragmentSamplerState:[dev newSamplerStateWithDescriptor:sd] atIndex:0];
    // the shared samplers (renderer/metal/samplers.mm), for the Slang side
    MTLSamplerDescriptor *s11 = [MTLSamplerDescriptor new];   // nearest, clamp
    s11.sAddressMode = s11.tAddressMode = s11.rAddressMode = MTLSamplerAddressModeClampToEdge;
    [e setFragmentSamplerState:[dev newSamplerStateWithDescriptor:s11] atIndex:11];
    MTLSamplerDescriptor *s13 = [MTLSamplerDescriptor new];   // linear, mip linear, repeat
    s13.minFilter = s13.magFilter = MTLSamplerMinMagFilterLinear; s13.mipFilter = MTLSamplerMipFilterLinear;
    s13.sAddressMode = s13.tAddressMode = s13.rAddressMode = MTLSamplerAddressModeRepeat;
    [e setFragmentSamplerState:[dev newSamplerStateWithDescriptor:s13] atIndex:13];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:c.v.size()];
    [e endEncoding]; [cb commit]; [cb waitUntilCompleted];
    std::vector<float> out;
    for (auto t : ts) { std::vector<float> px((size_t)W * H * 4); [t getBytes:px.data() bytesPerRow:W * 16 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0]; out.insert(out.end(), px.begin(), px.end()); }
    std::vector<float> z((size_t)W * H); [dt getBytes:z.data() bytesPerRow:W * 4 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
    out.insert(out.end(), z.begin(), z.end());
    return out;
}
static void cmp(id<MTLLibrary> A, id<MTLLibrary> B, const Case &c, const char *tag) {
    if (only && !strstr(tag, only)) return;
    for (int dp = 0; dp < 2; ++dp) {
        auto x = draw(A, c, dp), y = draw(B, c, dp);
        size_t nd = 0, cov = 0, nan = 0, per[4] = {}; double mx = 0; const size_t col = x.size() - (size_t)W * H, tsz = (size_t)W * H * 4;
        for (size_t i = 0; i < x.size(); ++i) {
            if (i < col ? x[i] != 0 : x[i] != 1) ++cov;
            if (std::isnan(x[i])) ++nan;
            if (!(x[i] == y[i] || (std::isnan(x[i]) && std::isnan(y[i])))) { ++nd; ++per[std::min<size_t>(3, i / tsz)]; mx = std::max(mx, (double)std::fabs(x[i] - y[i])); }
        }
        printf("%-44s %s  covered %7zu  nan %zu  differ %zu  max %.3g", tag, dp ? "depth" : "add  ", cov, nan, nd, mx);
        if (nd) printf("  (colour %zu, position %zu, normal %zu, depth %zu)", per[0], per[1], per[2], per[3]);
        printf("\n");
        if (nd) ++bad;
        if (!cov) { printf("   (nothing drawn!)\n"); ++bad; }
    }
}
// made-up triangles in a view frustum: eye positions, their clip positions (the DS's projection), smooth fields
static std::vector<V3> tris(int n, int kind) {
    std::vector<V3> v;
    const float f = 1.2f, nr = 1, fa = 2000;
    for (int t = 0; t < n; ++t) {
        const float cz = -U(20, 600), cx = U(-0.8f, 0.8f) * -cz / f, cy = U(-0.6f, 0.6f) * -cz / f, r = -cz * U(0.05f, 0.4f) / f;
        float nx = U(-1, 1), ny = U(-1, 1), nz = U(-1, 1); const float l = std::sqrt(nx * nx + ny * ny + nz * nz);
        const float dif[4] = {U(0, 1), U(0, 1), U(0, 1), (float)(rng() % 16)};
        const float amb[4] = {U(0, 0.5f), U(0, 0.5f), U(0, 0.5f), (float)(rng() % 2)};
        const int ek = rng() % 6;
        const float emi[4] = {U(0, 0.3f), U(0, 0.3f), U(0, 0.3f), ek == 0 ? -U(1.1f, 1.9f) : ek == 1 ? -10.0f : ek == 2 ? (float)(rng() % 8) : 0.0f};
        for (int k = 0; k < 3; ++k) {
            V3 o{};
            const float ex = cx + U(-r, r), ey = cy + U(-r, r), ez = cz + U(-r, r) * 0.5f;
            o.eye[0] = ex; o.eye[1] = ey; o.eye[2] = ez; o.eye[3] = 1;
            const float A = (fa + nr) / (nr - fa), B = 2 * fa * nr / (nr - fa);
            o.clip[0] = f * ex; o.clip[1] = f * ey; o.clip[3] = -ez; o.clip[2] = ((A * ez + B) + -ez) * 0.5f;
            o.uv[0] = U(-64, 128); o.uv[1] = U(-64, 128);
            o.pad[0] = U(0, 6); o.pad[1] = kind == 1 ? 2.0f : 0.0f;
            for (int c = 0; c < 4; ++c) o.color[c] = U(0.2f, 1);
            if (kind == 2) o.color[3] = U(0.3f, 0.9f);
            const bool lit = rng() % 3 != 0;
            o.normal[0] = lit ? nx / l + U(-0.2f, 0.2f) : 0; o.normal[1] = lit ? ny / l + U(-0.2f, 0.2f) : 0; o.normal[2] = lit ? nz / l + U(-0.2f, 0.2f) : 0;
            o.normal[3] = !lit && rng() % 2 ? 2.0f : 0.0f;
            if (o.normal[3] > 1.5f) { o.normal[0] = nx / l; o.normal[1] = ny / l; o.normal[2] = nz / l; }
            std::memcpy(o.dif, dif, 16); std::memcpy(o.amb, amb, 16); std::memcpy(o.emi, emi, 16);
            v.push_back(o);
        }
    }
    return v;
}
int main(int argc, char **argv) {
    if (argc > 3) only = argv[3];
    dev = MTLCreateSystemDefaultDevice(); q = [dev newCommandQueue];
    NSError *err = nil;
    id<MTLLibrary> A = [dev newLibraryWithURL:[NSURL fileURLWithPath:@(argv[1])] error:&err];
    id<MTLLibrary> B = [dev newLibraryWithURL:[NSURL fileURLWithPath:@(argv[2])] error:&err];
    if (!A || !B) { printf("library: %s\n", err.localizedDescription.UTF8String); return 1; }
    id<MTLTexture> tex = rtex(64, 64, true, 0.0f), texs = rtex(64, 64, true, 0.9f), mtex = rtex(32, 32, false, 0.0f), ra = rtex(64, 64, false, 1), rb = rtex(64, 64, false, 1);
    std::vector<Prints> prs(1);   // (big: on the heap)
    Prints &pr = prs[0];
    // ---- the frame and the prints: everything there to be used
    auto frame = [&](int var) {
        Frame3 f{};
        for (int i = 0; i < 4; ++i) { float x = U(-1, 1), y = U(-1, 1), z = U(-1, 1); const float l = std::sqrt(x * x + y * y + z * z);
            f.light_dir[i][0] = x / l; f.light_dir[i][1] = y / l; f.light_dir[i][2] = z / l; for (int c = 0; c < 3; ++c) f.light_col[i][c] = U(0.3f, 1); }
        f.fog_color[0] = 0.6f; f.fog_color[1] = 0.7f; f.fog_color[2] = 0.8f; f.fog_color[3] = 0.9f;
        f.fog_offset = 20000; f.fog_step = 300; f.fog_on = var != 0; f.fog_alpha_only = var == 3;
        for (int i = 0; i < 32; ++i) f.fog_table[i] = std::min(127.0f, i * 4.5f);
        f.per_pixel = var != 2; f.cel = var == 1; f.wbuffer = var == 2; f.mat_debug = var >= 10 ? var - 10 : 0;
        f.sun[0] = 0.4f; f.sun[1] = 0.8f; f.sun[2] = 0.45f; f.sun[3] = var == 4 ? 1.0f : 0.0f;
        f.player[0] = 5; f.player[1] = -3; f.player[2] = -250; f.player[3] = var == 5 || var == 0 ? 1.0f : 0.0f;
        f.up[1] = 1; f.rim[0] = 0.9f; f.rim[1] = 0.8f; f.rim[2] = 0.7f; f.rim[3] = var % 2 ? 0.6f : 0.0f;
        return f;
    };
    auto prints = [&](int var) {
        std::memset(&pr, 0, sizeof pr);
        pr.r0[0] = 1; pr.r1[1] = 1; pr.r2[2] = 1; pr.t[2] = 0;   // world = eye
        pr.n = 96;
        for (int i = 0; i < 96; ++i) { pr.p[i][0] = U(-150, 150); pr.p[i][1] = U(-100, 100); pr.p[i][2] = -U(20, 600); pr.p[i][3] = U(0, 6.28f);
            pr.q[i][0] = U(0, 8); pr.q[i][1] = (float)((int)(rng() % 5) - 2); pr.q[i][2] = U(0, 1); pr.q[i][3] = U(0, 1); }
        pr.clouds = var ? 0.4f : 0; pr.time = 12.3f + var; pr.wet = var % 2 ? 1 : 0;
        for (int i = 0; i < 16; ++i) { pr.wake[i][0] = U(-150, 150); pr.wake[i][1] = U(-100, 100); pr.wake[i][2] = -U(20, 600); pr.wake[i][3] = U(0, 2.5f); }
        pr.wake_n[0] = 16; pr.wake_n[1] = 8; pr.wake_n[2] = 24; pr.wake_n[3] = var == 1 ? 1 : var == 2 ? 2 : 0;
        for (int i = 0; i < 8; ++i) { pr.wbox[i][0] = -300; pr.wbox[i][1] = -700; pr.wbox[i][2] = 300; pr.wbox[i][3] = 0; pr.wlev[i][0] = U(0, 120); }
        for (int i = 0; i < 24; ++i) { pr.lpos[i][0] = U(-150, 150); pr.lpos[i][1] = U(-100, 100); pr.lpos[i][2] = -U(20, 600); pr.lpos[i][3] = U(20, 120);
            for (int c = 0; c < 3; ++c) pr.lcol[i][c] = U(0, 0.6f); pr.lcol[i][3] = i % 2 ? U(1, 2) : 0; }
        pr.storm[0] = var == 3 ? 0.7f : 0;
        pr.lava_o[0] = -10; pr.lava_o[1] = -30; pr.lava_o[3] = var >= 1 ? 1 : 0;
        for (int k = 0; k < 576; ++k) for (int c = 0; c < 4; ++c) pr.lava_g[k][c] = rng() % 3 ? U(-120, 60) : -1e9f;
        pr.sink_col[0] = 0.9f; pr.sink_col[1] = 0.9f; pr.sink_col[2] = 0.95f; pr.sink_col[3] = var == 2 ? 1 : 0;
        for (int k = 0; k < 40; ++k) { pr.foot[k][0] = U(-150, 150); pr.foot[k][1] = -U(20, 600); pr.foot[k][2] = U(0, 6.28f); pr.foot[k][3] = rng() % 2 ? U(0, 1) : 0;
            pr.foot_e[k][0] = U(1, 3); pr.foot_e[k][1] = U(0.5f, 2); pr.foot_e[k][2] = U(-100, 100); }
    };
    // ---- the batches: each branch of tri_shade on in some
    struct BV { const char *name; int textured, mode, translucent, material, pad, cutout, matmap, water, prints, fuzz, rustle, matid, wrap, pad3; float rough; int vk; };
    const BV bvs[] = {
        {"untextured", 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, 0},
        {"modulate", 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, 0},
        {"decal", 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0.5f, 0},
        {"cutout1", 1, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, -1, 0},
        {"cutout2", 1, 0, 1, 0, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0, -1, 2},
        {"cutout3", 1, 0, 1, 0, 1, 3, 0, 0, 0, 0, 0, 0, 0, 500, -1, 2},
        {"coins", 1, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0.3f, 1},
        {"metal map", 1, 0, 0, 2, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0.4f, 0},
        {"water", 1, 0, 1, 3, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, 2},
        {"water rippled", 1, 0, 1, 3, 1, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0.2f, 2},
        {"ice", 1, 0, 1, 4, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, 2},
        {"lava", 1, 0, 0, 5, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, -1, 0},
        {"shaft", 1, 0, 1, 7, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, 2},
        {"lamp glow", 1, 0, 0, 8, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, -1, 0},
        {"sky", 1, 0, 0, 6, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, 0},
        {"prints", 1, 0, 0, 0, 1, 0, 1, 0, 1, 0, 0, 0, 0, 0, -1, 0},
        {"grass fuzz", 1, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0},
        {"hedge fuzz", 1, 0, 0, 0, 1, 0, 0, 0, 0, 2, 0, 0, 0, 0, -1, 0},
        {"part-grass", 1, 0, 0, 0, 1, 0, 1, 0, 0, 3, 0, 0, 0, 0, -1, 0},
        {"rustle", 1, 0, 0, 0, 1, 1, 0, 0, 0, 0, 70, 0, 0, 0, -1, 0},
        {"matid", 1, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 1, 15, 0, 0.5f, 0},
        {"matid clamp", 1, 0, 0, 2, 1, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0.5f, 0},
        {"no pad", 1, 0, 0, 3, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, -1, 0},
    };
    // TRI_AB_DROP (looking into a difference): one of variant 2's settings left off -- wake, sink, pp, wb
    const char *drop = getenv("TRI_AB_DROP"); auto dropped = [&](const char *k) { return drop && !strcmp(drop, k); };
    char tag[96];
    for (const BV &bv : bvs) for (int var = 0; var < 6; ++var) {
        prints(var);
        Case c{};
        c.fs = "tri_fs"; c.pr = &pr; c.tex = bv.cutout ? tex : texs; c.mtex = mtex; c.ra = ra; c.rb = rb; c.linear = var % 2 == 0;
        B3 &b = c.b;
        b.texsize[0] = 64; b.texsize[1] = 64; b.textured = bv.textured; b.mode = bv.mode; b.translucent = bv.translucent; b.material = bv.material;
        b.time = 7.7f + var; b.pad = bv.pad; b.cutout = bv.cutout; b.matmap = bv.matmap; b.rough = bv.rough; b.water = bv.water;
        b.wpar[0] = 40; b.wpar[1] = 3; b.wpar[2] = 0.7f; b.wpar[3] = 0.6f;
        b.wshallow[0] = 0.2f; b.wshallow[1] = 0.6f; b.wshallow[2] = 0.6f; b.wshallow[3] = 0.4f; b.wdeep[0] = 0.05f; b.wdeep[1] = 0.2f; b.wdeep[2] = 0.4f;
        b.prints = bv.prints; b.fuzz = bv.fuzz; b.fuzz_range = 400; b.rustle = bv.rustle; b.matid = bv.matid; b.wrap = bv.wrap; b.pad3 = bv.pad3;
        c.f = frame(var);
        if (var == 2) { if (dropped("wake")) pr.wake_n[3] = 0; if (dropped("sink")) pr.sink_col[3] = 0; if (dropped("pp")) c.f.per_pixel = 1; if (dropped("wb")) c.f.wbuffer = 0; }
        c.v = tris(120, bv.vk);
        snprintf(tag, sizeof tag, "tri_fs %s var %d", bv.name, var);
        cmp(A, B, c, tag);
        if (bv.material == 3 || bv.material == 4 || var == 0) {   // read in place: what lies beneath
            c.under.assign((size_t)W * H * 4, 0);
            for (int i = 0; i < W * H; ++i) {
                c.under[i * 4] = U(-200, 200); c.under[i * 4 + 1] = U(-200, 200); c.under[i * 4 + 2] = -U(20, 620);
                const int k = rng() % 4; c.under[i * 4 + 3] = k == 0 ? 0 : k == 1 ? 1.0f + U(0, 0.3f) : k == 2 ? 4.0f + U(0, 0.45f) : 5.0f + U(0, 0.45f);
            }
            c.fs = "tri_water_fs"; snprintf(tag, sizeof tag, "tri_water_fs %s var %d", bv.name, var); cmp(A, B, c, tag);
            c.fs = "tri_eq_fs"; snprintf(tag, sizeof tag, "tri_eq_fs %s var %d", bv.name, var); cmp(A, B, c, tag);
        }
    }
    for (int dbg = 1; dbg <= 8; ++dbg) {   // the debug views (SM64DS_MAT_DEBUG)
        prints(1);
        Case c{}; c.fs = "tri_fs"; c.pr = &pr; c.tex = texs; c.mtex = mtex; c.ra = ra; c.rb = rb; c.linear = true;
        c.b.texsize[0] = 64; c.b.texsize[1] = 64; c.b.textured = 1; c.b.pad = 1; c.b.matmap = 1; c.b.material = dbg == 6 ? 0 : 5; c.b.matid = dbg == 6; c.b.rough = 0.4f;
        c.f = frame(10 + dbg); c.v = tris(120, 0);
        snprintf(tag, sizeof tag, "tri_fs debug %d", dbg); cmp(A, B, c, tag);
    }
    // ---- the rounded models' kernel
    if (!only || strstr("pn_patch_kernel", only)) {
        std::vector<PnPatch> pp(500);
        for (size_t i = 0; i < pp.size(); ++i) {
            PnPatch &p = pp[i];
            auto vv = tris(1, 0);
            for (int k = 0; k < 3; ++k) { p.c[k] = vv[k]; for (int a = 0; a < 3; ++a) p.P[k][a] = vv[k].eye[a]; p.P[k][3] = 1; }
            for (int k = 0; k < 6; ++k) for (int a = 0; a < 3; ++a) p.B[k][a] = p.P[k % 3][a] + U(-3, 3);
            for (int k = 0; k < 3; ++k) for (int a = 0; a < 3; ++a) p.C[k][a] = (p.P[0][a] + p.P[1][a] + p.P[2][a]) / 3 + U(-2, 2);
            p.slot = (uint32_t)(i * 27); p.swap = rng() % 8; p.straight = rng() % 8; p.pa = (rng() % 4) << 6; p.flip = rng() % 2 ? 1 : -1;
        }
        PnParams par{};
        const float f = 1.2f, nr = 1, fa = 2000, Aa = (fa + nr) / (nr - fa), Bb = 2 * fa * nr / (nr - fa);
        const float m[16] = {f, 0, 0, 0, 0, f, 0, 0, 0, 0, Aa, -1, 0, 0, Bb, 0};
        std::memcpy(par.proj, m, sizeof m); par.xscale = 0.75f; par.yscale = 1.1f; par.n1 = 1; par.f1 = 2000; par.count = (uint32_t)pp.size();
        for (int far = 0; far < 2; ++far) {
            par.far_on = far;
            std::vector<V3> outs[2];
            for (int l = 0; l < 2; ++l) {
                id<MTLComputePipelineState> ps = [dev newComputePipelineStateWithFunction:[(l ? B : A) newFunctionWithName:@"pn_patch_kernel"] error:&err];
                id<MTLBuffer> ob = [dev newBufferWithLength:pp.size() * 27 * sizeof(V3) options:MTLResourceStorageModeShared];
                id<MTLCommandBuffer> cb = [q commandBuffer];
                id<MTLComputeCommandEncoder> ce = [cb computeCommandEncoder];
                [ce setComputePipelineState:ps];
                [ce setBuffer:[dev newBufferWithBytes:pp.data() length:pp.size() * sizeof(PnPatch) options:MTLResourceStorageModeShared] offset:0 atIndex:0];
                [ce setBuffer:ob offset:0 atIndex:1]; [ce setBytes:&par length:sizeof par atIndex:2];
                [ce dispatchThreads:MTLSizeMake(par.count * 9, 1, 1) threadsPerThreadgroup:MTLSizeMake(ps.maxTotalThreadsPerThreadgroup, 1, 1)];
                [ce endEncoding]; [cb commit]; [cb waitUntilCompleted];
                outs[l].assign((const V3 *)ob.contents, (const V3 *)ob.contents + pp.size() * 27);
            }
            const size_t nd = std::memcmp(outs[0].data(), outs[1].data(), outs[0].size() * sizeof(V3)) ? 1 : 0;
            size_t nf = 0; for (size_t i = 0; i < outs[0].size() * sizeof(V3) / 4; ++i) if (((const uint32_t *)outs[0].data())[i] != ((const uint32_t *)outs[1].data())[i]) ++nf;
            printf("pn_patch_kernel far %d: %zu vertices, %zu floats differ\n", far, outs[0].size(), nf);
            if (const char *dump = getenv("TRI_AB_DUMP")) for (int l = 0; l < 2; ++l) {   // (both outputs, raw, for a closer look)
                FILE *fo = fopen((std::string(dump) + (l ? ".new" : ".old") + std::to_string(far)).c_str(), "wb");
                fwrite(outs[l].data(), sizeof(V3), outs[l].size(), fo); fclose(fo);
            }
            if (nf) {   // which of V3's floats
                const size_t per = sizeof(V3) / 4; std::vector<size_t> h(per);
                for (size_t i = 0; i < outs[0].size() * per; ++i) if (((const uint32_t *)outs[0].data())[i] != ((const uint32_t *)outs[1].data())[i]) ++h[i % per];
                printf("   by float of V3:"); for (size_t i = 0; i < per; ++i) if (h[i]) printf(" %zu:%zu", i, h[i]); printf("\n");
            }
            if (nd) ++bad;
        }
    }
    printf(bad ? "DIFFERENT: %d\n" : "IDENTICAL\n", bad);
    return bad != 0;
}
