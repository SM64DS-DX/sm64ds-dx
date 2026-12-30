// kernel_ab.mm (the check for passes the golden routes never reach): one compute kernel from an
// old and a new shader library, run on the same made-up inputs with every branch switched on by the arguments; the
// outputs compared bit for bit, and the GPU time (median of 11 alternate runs).
//   build: clang++ -std=c++17 -O2 -fobjc-arc port/tests/kernel_ab.mm -framework Metal -framework Foundation -o kernel_ab
//   the old library: segedit <old sm64ds> -extract __TEXT __sh_post old_post.metallib (or __sh_scene)
//   the new one:     build/game/app/gen/shaders_post.metallib
// Example (water, under the surface, shafts and the going-under ripple on):
//   kernel_ab old_post.metallib new_post.metallib water_kernel 1280 720 t0:col t1:pos u2 \
//     b0:12.3,0.4,3,1.0,0.1,0.3,0.4,400,0.002,0.001,0.0005,0.3,50,1,0,0,1,0,0,0,0,1,0,0,0,0,1,0,0,-20,0,0
// kab OLD.metallib NEW.metallib KERNEL W H SPEC...: one compute kernel, old vs new library, on the same made-up inputs.
// SPEC: tN:kind[@w,h] a texture it reads (kind: pos nrm col pz aot rnd), uN[@w,h] one it writes (compared),
//       bN:f1,f2,... float bytes, bN:i1,i2,... uint bytes. The 5 shared samplers are bound at 10-14 (Slang's).
#import <Metal/Metal.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <vector>
#include <string>
#include <algorithm>
static uint32_t S = 12345;
static float rnd() { S = S * 1664525u + 1013904223u; return (S >> 8) / 16777216.0f; }
struct Tex { int slot; bool write; int w, h; std::string kind; id<MTLTexture> t[2]; };
int main(int argc, char **argv) { @autoreleasepool {
    if (argc < 6) { fprintf(stderr, "usage\n"); return 2; }
    id<MTLDevice> D = MTLCreateSystemDefaultDevice(); id<MTLCommandQueue> Q = [D newCommandQueue];
    NSError *e = nil;
    id<MTLLibrary> L[2] = {[D newLibraryWithURL:[NSURL fileURLWithPath:@(argv[1])] error:&e], [D newLibraryWithURL:[NSURL fileURLWithPath:@(argv[2])] error:&e]};
    if (!L[0] || !L[1]) { NSLog(@"%@", e); return 1; }
    const char *kn = argv[3]; const int W = atoi(argv[4]), H = atoi(argv[5]);
    id<MTLComputePipelineState> P[2];
    for (int i = 0; i < 2; ++i) { id<MTLFunction> f = [L[i] newFunctionWithName:@(kn)]; if (!f) { fprintf(stderr, "no %s in lib %d\n", kn, i); return 1; }
        P[i] = [D newComputePipelineStateWithFunction:f error:&e]; if (!P[i]) { NSLog(@"%@", e); return 1; } }
    std::vector<Tex> texs; std::vector<std::pair<int, std::vector<uint32_t>>> bufs;
    for (int a = 6; a < argc; ++a) {
        std::string s = argv[a];
        if (s[0] == 't' || s[0] == 'u') {
            Tex t; t.write = s[0] == 'u'; t.slot = atoi(s.c_str() + 1); t.w = W; t.h = H;
            size_t c = s.find(':'), at = s.find('@');
            if (c != std::string::npos) t.kind = s.substr(c + 1, at == std::string::npos || at < c ? std::string::npos : at - c - 1);
            if (at != std::string::npos) sscanf(s.c_str() + at + 1, "%d,%d", &t.w, &t.h);
            texs.push_back(t);
        } else if (s[0] == 'b') {
            const int slot = atoi(s.c_str() + 1); std::vector<uint32_t> v;
            const char *p = strchr(s.c_str(), ':') + 1;
            while (*p) { if (*p == 'i') { ++p; v.push_back((uint32_t)strtoul(p, (char **)&p, 10)); } else { float f = strtof(p, (char **)&p); uint32_t u; memcpy(&u, &f, 4); v.push_back(u); } if (*p == ',') ++p; }
            bufs.push_back({slot, v});
        }
    }
    for (auto &t : texs) {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float width:t.w height:t.h mipmapped:NO];
        d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
        std::vector<float> px((size_t)t.w * t.h * 4, 0.0f);
        if (!t.write) {
            for (int y = 0; y < t.h; ++y) for (int x = 0; x < t.w; ++x) {
                float *q = &px[((size_t)y * t.w + x) * 4];
                // coherent 8x8 blocks: a plane each (neighbour logic sees surfaces), a block's class and flags shared
                uint32_t bs = (uint32_t)((x / 8) * 7919 + (y / 8) * 104729) ^ 0x9e3779b9u; auto br = [&] { bs = bs * 1664525u + 1013904223u; return (bs >> 8) / 16777216.0f; };
                const float b0 = br(), b1 = br(), b2 = br(), b3 = br();
                if (t.kind == "pos") {
                    const float z = -(5 + b0 * 1500) - (x % 8) * b1 * 3 - (y % 8) * b2 * 3;
                    const float cls[] = {0, 1, 2, 3, 4, 5, 7, 1.25f, 4};
                    q[0] = (x - t.w * 0.5f) * -z / t.w; q[1] = (t.h * 0.5f - y) * -z / t.h; q[2] = z; q[3] = cls[(int)(b3 * 9) % 9];
                } else if (t.kind == "nrm") {
                    float n[3] = {b0 * 2 - 1, b1 * 2 - 1, b2 * 2 - 1}; const float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) + 1e-6f;
                    const float ws[] = {1, 0.996f, 0.9945f, 1 + 1.0f / 1024, -1, 0.95f, 0.5f, 0.995f};
                    q[0] = n[0] / l; q[1] = n[1] / l; q[2] = n[2] / l; q[3] = ws[(int)(b3 * 8) % 8];
                } else if (t.kind == "pz") {
                    const float dx = x - t.w * 0.5f, dy = y - t.h * 0.5f; q[0] = dx * dx + dy * dy < (t.h * 0.2f) * (t.h * 0.2f) ? -40.0f - rnd() * 5 : 0;
                } else if (t.kind == "aot") {
                    q[0] = 0.3f + rnd() * 0.7f; q[1] = 5 + b0 * 1500; q[2] = 1 + rnd() * 8; q[3] = 0;
                } else {   // col / rnd
                    q[0] = rnd() * 2; q[1] = rnd() * 2; q[2] = rnd() * 2; q[3] = t.kind == "col" ? 1 : rnd();
                }
            }
        }
        for (int i = 0; i < 2; ++i) { t.t[i] = [D newTextureWithDescriptor:d];
            [t.t[i] replaceRegion:MTLRegionMake2D(0, 0, t.w, t.h) mipmapLevel:0 withBytes:px.data() bytesPerRow:t.w * 16]; }
    }
    id<MTLSamplerState> smp[5];
    auto mk = [&](MTLSamplerMinMagFilter f, MTLSamplerAddressMode a, MTLSamplerMipFilter m, MTLCompareFunction c) {
        MTLSamplerDescriptor *d = [MTLSamplerDescriptor new]; d.minFilter = d.magFilter = f; d.mipFilter = m; d.sAddressMode = d.tAddressMode = d.rAddressMode = a; d.compareFunction = c; return [D newSamplerStateWithDescriptor:d]; };
    smp[0] = mk(MTLSamplerMinMagFilterLinear, MTLSamplerAddressModeClampToEdge, MTLSamplerMipFilterNotMipmapped, MTLCompareFunctionNever);
    smp[1] = mk(MTLSamplerMinMagFilterNearest, MTLSamplerAddressModeClampToEdge, MTLSamplerMipFilterNotMipmapped, MTLCompareFunctionNever);
    smp[2] = mk(MTLSamplerMinMagFilterLinear, MTLSamplerAddressModeMirrorRepeat, MTLSamplerMipFilterNotMipmapped, MTLCompareFunctionNever);
    smp[3] = mk(MTLSamplerMinMagFilterLinear, MTLSamplerAddressModeRepeat, MTLSamplerMipFilterLinear, MTLCompareFunctionNever);
    smp[4] = mk(MTLSamplerMinMagFilterLinear, MTLSamplerAddressModeClampToEdge, MTLSamplerMipFilterNotMipmapped, MTLCompareFunctionLessEqual);
    std::vector<double> tm[2];
    auto run = [&](int i, int n) {
        id<MTLCommandBuffer> cb = [Q commandBuffer]; id<MTLComputeCommandEncoder> en = [cb computeCommandEncoder];
        [en setComputePipelineState:P[i]];
        for (auto &t : texs) [en setTexture:t.t[i] atIndex:t.slot];
        for (auto &b : bufs) [en setBytes:b.second.data() length:b.second.size() * 4 atIndex:b.first];
        [en setSamplerStates:smp withRange:NSMakeRange(10, 5)];
        const NSUInteger tw = P[i].threadExecutionWidth, th = P[i].maxTotalThreadsPerThreadgroup / tw;
        for (int k = 0; k < n; ++k) [en dispatchThreads:MTLSizeMake(W, H, 1) threadsPerThreadgroup:MTLSizeMake(tw, th, 1)];
        [en endEncoding]; [cb commit]; [cb waitUntilCompleted];
        return (cb.GPUEndTime - cb.GPUStartTime) * 1e3 / n;
    };
    for (int i = 0; i < 2; ++i) run(i, 1);
    for (int w = 0; w < 30; ++w) run(w & 1, 10);   // (warm the GPU's clocks)
    for (int r = 0; r < 11; ++r) for (int i = 0; i < 2; ++i) tm[(i + r) & 1].push_back(run((i + r) & 1, 20));
    double ms[2];
    for (int i = 0; i < 2; ++i) { std::sort(tm[i].begin(), tm[i].end()); ms[i] = tm[i][tm[i].size() / 2]; }
    // (the timed runs wrote again over the same inputs: same outputs, unless a kernel reads what it writes)
    long diff = 0, total = 0, nonzero = 0;
    for (auto &t : texs) if (t.write) {
        std::vector<float> a((size_t)t.w * t.h * 4), b(a.size());
        [t.t[0] getBytes:a.data() bytesPerRow:t.w * 16 fromRegion:MTLRegionMake2D(0, 0, t.w, t.h) mipmapLevel:0];
        [t.t[1] getBytes:b.data() bytesPerRow:t.w * 16 fromRegion:MTLRegionMake2D(0, 0, t.w, t.h) mipmapLevel:0];
        long d = 0, nz = 0; float mx = 0;
        for (size_t k = 0; k < a.size(); ++k) { if (memcmp(&a[k], &b[k], 4)) { ++d; mx = std::max(mx, std::fabs(a[k] - b[k])); } if (a[k] != 0) ++nz; }
        printf("  %s u%d: %ld of %zu values differ (max %.3g); %ld non-zero\n", kn, t.slot, d, a.size(), mx, nz);
        diff += d; total += a.size(); nonzero += nz;
    }
    printf("%s %dx%d: %s; GPU old %.3f ms, new %.3f ms (%.2fx)\n", kn, W, H, diff ? "DIFFERENT" : "IDENTICAL", ms[0], ms[1], ms[1] / ms[0]);
    return diff ? 3 : 0;
} }
