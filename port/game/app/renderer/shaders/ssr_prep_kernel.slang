// Screen-space reflections, first: the half-size depth they walk over (lib/ssr_common.slang) -- each 2x2's top-left
// pixel's view depth (clip w); -1 the sky, -2 nothing drawn. (The full-size position buffer, read at each step, was
// four times the reads.)
#include "../shader_types.h"   // the structs the C++ reads too (SSRParams)
import post_common;

Texture2D<float4> pos : register(t0);
WTexture2D<float> dep : register(u1);
ConstantBuffer<SSRParams> s : register(b0);

[shader("compute")] [numthreads(16, 16, 1)]
void ssr_prep_kernel(uint2 qid : SV_DispatchThreadID) {
    uint w, h;
    dep.GetDimensions(w, h);
    if (qid.x >= w || qid.y >= h) return;
    const uint2 gid = min(qid * 2u, dims(pos) - 1u);
    const float4 P4 = pos.Load(int3(gid, 0));
    const int cls = int(P4.w + 0.5) - 1;
    dep.Store(int2(qid), cls < 0 ? -2.0 : cls == 6 ? -1.0 : max(mul(float4(P4.xyz, 1.0), s.proj).w, 1e-3));
}
