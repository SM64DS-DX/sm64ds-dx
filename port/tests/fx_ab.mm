// fx_ab.mm (the check for draws the golden routes never reach): the weather and ambience
// particles (fx_vs + fx_fs, every kind, at three times, the pad switches both ways), VS Battle's ammo card (card_fs),
// the silhouette's depth (sil_vs + sil_fs), and the grass, flowers, flat flutters and 3D butterflies and fish
// (grass_vs ... butterfly_fs), drawn by an old and a new scene library from the same made-up inputs; every target
// (32-bit float) compared bit for bit, once added up (every fragment counts) and once depth-tested.
//   build: clang++ -std=c++20 -O1 -fobjc-arc -I port/game/app port/tests/fx_ab.mm -framework Metal -framework Foundation -o fx_ab
//   the old library: segedit <old sm64ds> -extract __TEXT __sh_scene old_scene.metallib
//   the new one:     build/game/app/gen/shaders_scene.metallib
//   fx_ab old_scene.metallib new_scene.metallib [only: a part of the case names, e.g. "fx kind 7 "]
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
static const int W = 384, H = 384;
struct Draw { std::string vs, fs; std::vector<std::pair<int, std::vector<uint8_t>>> vb, fb; int vcount, icount; MTLPrimitiveType prim; bool a2c = false; id<MTLTexture> tex = nil; bool sil = false; };
static std::vector<float> run(id<MTLLibrary> lib, const Draw &d, bool depthpass) {
    MTLRenderPipelineDescriptor *pd = [MTLRenderPipelineDescriptor new];
    pd.vertexFunction = [lib newFunctionWithName:@(d.vs.c_str())];
    pd.fragmentFunction = [lib newFunctionWithName:@(d.fs.c_str())];
    if (!pd.vertexFunction || !pd.fragmentFunction) { printf("missing %s/%s\n", d.vs.c_str(), d.fs.c_str()); exit(1); }
    const int na = d.sil ? 1 : 3;
    for (int a = 0; a < na; ++a) {
        pd.colorAttachments[a].pixelFormat = d.sil ? MTLPixelFormatR32Float : MTLPixelFormatRGBA32Float;
        if (!depthpass) {
            pd.colorAttachments[a].blendingEnabled = YES;
            pd.colorAttachments[a].sourceRGBBlendFactor = pd.colorAttachments[a].sourceAlphaBlendFactor = MTLBlendFactorOne;
            pd.colorAttachments[a].destinationRGBBlendFactor = pd.colorAttachments[a].destinationAlphaBlendFactor = MTLBlendFactorOne;
        }
    }
    pd.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
    pd.alphaToCoverageEnabled = d.a2c;
    NSError *err = nil;
    id<MTLRenderPipelineState> ps = [dev newRenderPipelineStateWithDescriptor:pd error:&err];
    if (!ps) { printf("pipeline %s: %s\n", d.fs.c_str(), err.localizedDescription.UTF8String); exit(1); }
    MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
    std::vector<id<MTLTexture>> ts;
    for (int a = 0; a < na; ++a) {
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:d.sil ? MTLPixelFormatR32Float : MTLPixelFormatRGBA32Float width:W height:H mipmapped:NO];
        td.usage = MTLTextureUsageRenderTarget; td.storageMode = MTLStorageModeShared;
        ts.push_back([dev newTextureWithDescriptor:td]);
        rp.colorAttachments[a].texture = ts.back(); rp.colorAttachments[a].loadAction = MTLLoadActionClear;
        rp.colorAttachments[a].clearColor = MTLClearColorMake(0, 0, 0, 0); rp.colorAttachments[a].storeAction = MTLStoreActionStore;
    }
    MTLTextureDescriptor *dd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float width:W height:H mipmapped:NO];
    dd.usage = MTLTextureUsageRenderTarget; dd.storageMode = MTLStorageModeShared;
    id<MTLTexture> dt = [dev newTextureWithDescriptor:dd];
    rp.depthAttachment.texture = dt; rp.depthAttachment.loadAction = MTLLoadActionClear; rp.depthAttachment.clearDepth = 1; rp.depthAttachment.storeAction = MTLStoreActionStore;
    MTLDepthStencilDescriptor *dsd = [MTLDepthStencilDescriptor new];
    dsd.depthCompareFunction = depthpass ? MTLCompareFunctionLess : MTLCompareFunctionAlways; dsd.depthWriteEnabled = depthpass;
    id<MTLDepthStencilState> ds = [dev newDepthStencilStateWithDescriptor:dsd];
    id<MTLCommandBuffer> cb = [q commandBuffer];
    id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
    [e setRenderPipelineState:ps]; [e setDepthStencilState:ds];
    for (auto &b : d.vb) [e setVertexBuffer:[dev newBufferWithBytes:b.second.data() length:b.second.size() options:MTLResourceStorageModeShared] offset:0 atIndex:b.first];
    for (auto &b : d.fb) [e setFragmentBuffer:[dev newBufferWithBytes:b.second.data() length:b.second.size() options:MTLResourceStorageModeShared] offset:0 atIndex:b.first];
    if (d.tex) [e setFragmentTexture:d.tex atIndex:0];
    MTLSamplerDescriptor *sd = [MTLSamplerDescriptor new];
    sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterLinear; sd.sAddressMode = sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
    [e setFragmentSamplerState:[dev newSamplerStateWithDescriptor:sd] atIndex:10];
    [e drawPrimitives:d.prim vertexStart:0 vertexCount:d.vcount instanceCount:d.icount];
    [e endEncoding]; [cb commit]; [cb waitUntilCompleted];
    std::vector<float> out;
    for (auto t : ts) { const int c = d.sil ? 1 : 4; std::vector<float> px((size_t)W * H * c); [t getBytes:px.data() bytesPerRow:W * c * 4 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0]; out.insert(out.end(), px.begin(), px.end()); }
    std::vector<float> z((size_t)W * H); [dt getBytes:z.data() bytesPerRow:W * 4 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
    out.insert(out.end(), z.begin(), z.end());
    return out;
}
static int bad = 0; static const char *only = nullptr;
static void cmp(id<MTLLibrary> a, id<MTLLibrary> b, const Draw &d, const char *tag) {
    if (only && !strstr(tag, only)) return;
    for (int dp = 0; dp < 2; ++dp) {
        auto x = run(a, d, dp), y = run(b, d, dp);
        size_t nd = 0, cov = 0, nz = 0; double mx = 0; size_t col = x.size() - (size_t)W * H;
        for (size_t i = 0; i < x.size(); ++i) {
            if (i < col ? x[i] != 0 : x[i] != 1) ++cov;
            const bool same = (x[i] == y[i]) || (std::isnan(x[i]) && std::isnan(y[i]));
            if (!same) { ++nd; mx = std::max(mx, (double)std::fabs(x[i] - y[i])); }
            if (std::isnan(x[i])) ++nz;
        }
        printf("%-34s %s  covered %7zu  nan %zu  differ %zu  max %.3g\n", tag, dp ? "depth" : "add  ", cov, nz, nd, mx);
        if (nd) ++bad;
        if (!cov) { printf("   (nothing drawn!)\n"); ++bad; }
    }
}
template <class T> static std::vector<uint8_t> bytes(const T *p, size_t n) { return std::vector<uint8_t>((const uint8_t *)p, (const uint8_t *)p + n * sizeof(T)); }
static std::mt19937 rng(1234);
static float U(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }
static void view(float *proj, float *r0, float *r1, float *r2, float *t) {
    const float f = 1.0f, n = 1, fa = 1000, A = (fa + n) / (n - fa), B = 2 * fa * n / (n - fa);
    const float m[16] = {f, 0, 0, 0, 0, f, 0, 0, 0, 0, A, -1, 0, 0, B, 0};
    std::memcpy(proj, m, sizeof m);
    // a slightly turned camera
    const float c = std::cos(0.3f), s = std::sin(0.3f);
    r0[0] = c; r0[1] = 0; r0[2] = -s; r1[0] = 0; r1[1] = 1; r1[2] = 0; r2[0] = s; r2[1] = 0; r2[2] = c;
    t[0] = 0; t[1] = -5; t[2] = -90;
}
int main(int argc, char **argv) {
    if (argc > 3) only = argv[3];
    dev = MTLCreateSystemDefaultDevice(); q = [dev newCommandQueue];
    NSError *err = nil;
    id<MTLLibrary> A = [dev newLibraryWithURL:[NSURL fileURLWithPath:@(argv[1])] error:&err];
    id<MTLLibrary> B = [dev newLibraryWithURL:[NSURL fileURLWithPath:@(argv[2])] error:&err];
    if (!A || !B) { printf("library: %s\n", err.localizedDescription.UTF8String); return 1; }
    const float times[3] = {0.37f, 17.3f, 611.9f};
    // ---- weather / ambience: every kind
    const int kinds[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 27, 28};
    for (int kind : kinds) for (int ti = 0; ti < 3; ++ti) for (int pad = 0; pad < 2; ++pad) {
        if (pad && kind != 8 && kind != 13 && kind != 20 && kind != 28) continue;
        const float t = times[ti];
        FxP p{}; view(p.proj, p.r0, p.r1, p.r2, p.t);
        p.cam[0] = 0; p.cam[1] = 5; p.cam[2] = 90; p.cam[3] = t;
        p.color[0] = 0.9f; p.color[1] = 0.8f; p.color[2] = 0.7f; p.color[3] = 0.9f;
        p.box = 120; p.size = kind >= 21 && kind <= 27 ? 1 : 1.6f; p.xscale = 1; p.speed = 1; p.kind = kind; p.pad0 = pad; p.pad1 = pad;
        const int NC = 64;
        std::vector<float> c(NC * 4 * 2 + 64);
        for (int i = 0; i < NC * 2; ++i) {
            float *v = &c[i * 4];
            v[0] = U(-35, 35); v[1] = U(-25, 25); v[2] = U(-35, 35); v[3] = U(0, 1);
            if (kind == 16) v[3] = std::floor(U(0, 100)) * 1000 + U(0, 1.2f);
            if (kind == 14) v[3] = U(0, 2.5f);
            if (kind == 19) v[3] = U(0.5f, 2);
            if (kind >= 21 && kind <= 25) v[3] = U(2, 10);
            if (kind == 27) v[3] = U(2, 10) * (i & 1 ? -1 : 1);
        }
        for (int i = 0; i < NC; ++i) {
            float *a = &c[i * 8], *b = &c[i * 8 + 4];
            if (kind == 12) b[0] = a[1] - U(5, 30);
            if (kind == 15) { const float ang = U(0, 6.28f); a[2] = std::cos(ang); a[3] = std::sin(ang); b[0] = -a[3]; b[1] = a[2]; b[2] = U(-1, 1); b[3] = U(0, 40); a[0] = U(-5, 5); a[1] = U(-5, 5); }
            if (kind == 28) { a[3] = t - U(0, 1.2f); b[0] = std::floor(U(0, 7)); b[1] = U(0.5f, 2); b[2] = std::floor(U(0, 1000)); b[3] = 0; }
        }
        if (kind == 17) { c[0] = -40; c[1] = -40; c[2] = 10; c[3] = 8; for (int k = 0; k < 64; ++k) c[4 + k] = U(-40, 40); }
        int inst = 3000;
        switch (kind) {
        case 7: inst = NC * 2; break; case 8: inst = NC * 16; break; case 15: inst = NC * 96; break; case 19: inst = NC; break;
        case 18: inst = NC * 6; break; case 16: inst = NC * 16; break; case 14: inst = NC * 6; break; case 10: inst = NC * 10; break;
        case 11: inst = NC * 2; break; case 12: inst = NC * 5; break; case 13: inst = 4 * 160; break; case 9: inst = NC * 14; break;
        case 21: case 22: case 23: case 24: case 25: case 27: inst = NC; break; case 28: inst = NC * 16; break; case 3: inst = NC * 8; break;
        }
        Draw d; d.vs = "fx_vs"; d.fs = "fx_fs"; d.vb = {{0, bytes(&p, 1)}, {1, bytes(c.data(), c.size())}}; d.vcount = 4; d.icount = inst; d.prim = MTLPrimitiveTypeTriangleStrip;
        char tag[64]; snprintf(tag, sizeof tag, "fx kind %d t %.2f pad %d", kind, t, pad);
        cmp(A, B, d, tag);
    }
    {   // VS Battle's ammo card (kind 26) through card_fs
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:64 height:48 mipmapped:NO];
        id<MTLTexture> tx = [dev newTextureWithDescriptor:td];
        std::vector<uint8_t> px(64 * 48 * 4); for (auto &v : px) v = (uint8_t)(rng() & 255);
        [tx replaceRegion:MTLRegionMake2D(0, 0, 64, 48) mipmapLevel:0 withBytes:px.data() bytesPerRow:64 * 4];
        for (int ti = 0; ti < 3; ++ti) {
            FxP p{}; view(p.proj, p.r0, p.r1, p.r2, p.t);
            p.cam[3] = times[ti]; p.xscale = 1; p.speed = 1; p.kind = 26; p.size = 12; p.color[0] = 1; p.color[1] = 1.33f; p.color[2] = 1; p.color[3] = 1;
            std::vector<float> c; for (int i = 0; i < 6; ++i) { c.push_back(U(-30, 30)); c.push_back(U(-20, 20)); c.push_back(U(-30, 30)); c.push_back(12); }
            Draw d; d.vs = "fx_vs"; d.fs = "card_fs"; d.vb = {{0, bytes(&p, 1)}, {1, bytes(c.data(), c.size())}}; d.vcount = 4; d.icount = 6; d.prim = MTLPrimitiveTypeTriangleStrip; d.tex = tx;
            char tag[64]; snprintf(tag, sizeof tag, "card t %.2f", times[ti]); cmp(A, B, d, tag);
        }
    }
    {   // the silhouette's depth
        FxP p{}; view(p.proj, p.r0, p.r1, p.r2, p.t); p.xscale = 0.75f;
        std::vector<float> v; for (int i = 0; i < 300; ++i) { v.push_back(U(-40, 40)); v.push_back(U(-40, 40)); v.push_back(U(-200, -20)); v.push_back(1); }
        Draw d; d.vs = "sil_vs"; d.fs = "sil_fs"; d.vb = {{0, bytes(&p, 1)}, {1, bytes(v.data(), v.size())}}; d.vcount = 300; d.icount = 1; d.prim = MTLPrimitiveTypeTriangle; d.sil = true;
        cmp(A, B, d, "silhouette");
    }
    // ---- grass, flowers, flutters, butterflies
    for (int ti = 0; ti < 3; ++ti) for (int var = 0; var < 2; ++var) {
        GrassP p{}; view(p.proj, p.r0, p.r1, p.r2, p.t);
        p.cam[0] = 0; p.cam[1] = 5; p.cam[2] = 90; p.cam[3] = times[ti];
        p.trail_n = var ? 6 : 0;
        for (int i = 0; i < 6; ++i) { p.trail[i][0] = U(-30, 30); p.trail[i][1] = U(-10, 10); p.trail[i][2] = U(-30, 30); p.trail[i][3] = U(0, 2); }
        p.xscale = 1; p.wind = 1; p.clouds = var ? 0.6f : 0; p.range = 150; p.near = var ? 100 : 30; p.frost = var ? 0.7f : 0; p.moving = 0.25f; p.edge_fade = var;
        std::vector<Blade> bl(800);
        for (auto &b : bl) {
            b.pos_seed[0] = U(-35, 35); b.pos_seed[1] = U(-15, 5); b.pos_seed[2] = U(-35, 35); b.pos_seed[3] = U(0, 1);
            float nx = U(-1, 1), ny = U(-0.3f, 1), nz = U(-1, 1); const float l = std::sqrt(nx * nx + ny * ny + nz * nz); nx /= l; ny /= l; nz /= l;
            if (rng() % 3 == 0) { nx = 0; ny = 1; nz = 0; }
            b.nrm_h[0] = nx; b.nrm_h[1] = ny; b.nrm_h[2] = nz; b.nrm_h[3] = U(3, 12);
            b.col = rng() & 0xFFFFFF;
            const uint32_t fl[] = {0, 1, 4, 16, 32, 4, 0};
            b.flags = fl[rng() % 7] | ((rng() % 8) << 8);
            b.pad[0] = U(0, 1); b.pad[1] = U(0, 6.28f);
        }
        char tag[64];
        Draw d; d.vb = {{4, bytes(&p, 1)}, {5, bytes(bl.data(), bl.size())}}; d.fb = {{4, bytes(&p, 1)}}; d.prim = MTLPrimitiveTypeTriangleStrip; d.icount = (int)bl.size();
        d.vs = "grass_vs"; d.fs = "grass_fs"; d.vcount = 9; snprintf(tag, sizeof tag, "grass t %.2f var %d", times[ti], var); cmp(A, B, d, tag);
        d.vs = "flower_vs"; d.fs = "flower_fs"; d.vcount = 4; snprintf(tag, sizeof tag, "flower t %.2f var %d", times[ti], var); cmp(A, B, d, tag);
        std::vector<Flutter> fl(300);
        for (size_t i = 0; i < fl.size(); ++i) {
            auto &f = fl[i];
            f.home_seed[0] = U(-30, 30); f.home_seed[1] = U(-15, 5); f.home_seed[2] = U(-30, 30); f.home_seed[3] = U(0, 1);
            f.col[0] = U(0, 1); f.col[1] = U(0, 1); f.col[2] = U(0, 1);
            switch (i % 4) {
            case 0: f.col[3] = -1 - U(0, 30); break;                         // butterfly
            case 1: f.col[3] = -1000.0f - (float)(i % 7); break;             // fish
            case 2: f.home_seed[3] = -U(0.01f, 1); f.col[3] = U(0, 1); break; // leaf
            case 3: f.col[3] = times[ti] - U(0, 2); break;                   // petal
            }
        }
        Draw e; e.vb = {{4, bytes(&p, 1)}, {5, bytes(fl.data(), fl.size())}}; e.fb = {{4, bytes(&p, 1)}}; e.icount = (int)fl.size();
        e.vs = "flutter_vs"; e.fs = "flutter_fs"; e.vcount = 4; e.prim = MTLPrimitiveTypeTriangleStrip; snprintf(tag, sizeof tag, "flutter t %.2f var %d", times[ti], var); cmp(A, B, e, tag);
        e.vs = "butterfly_vs"; e.fs = "butterfly_fs"; e.vcount = 18; e.prim = MTLPrimitiveTypeTriangle; e.a2c = true; snprintf(tag, sizeof tag, "butterfly t %.2f var %d", times[ti], var); cmp(A, B, e, tag);
    }
    printf(bad ? "DIFFERENT: %d\n" : "IDENTICAL\n", bad);
    return bad != 0;
}
