// Screen-space reflections, a quarter as often (as the traced ones' refl_kernel does the rough glossy surfaces'): one
// pixel of each 2x2 (its top left), rgb what it sees times how sure, w that (-1: none here); ssr_kernel takes each
// pixel's from the nearest of the same surface. Water, ice and the glossy surfaces from SSRParams.qcut's roughness up
// (0, the default: all of them -- at full size the pass cost twice as much, and the picture moved by about a tenth of a
// level on average).
#include "../shader_types.h"   // the structs the C++ reads too (SSRParams)
import post_common;
import samplers;
#include "ssr_common.slang"

Texture2D<float4> col : register(t0);
Texture2D<float4> pos : register(t1);
Texture2D<float4> nrm : register(t2);
Texture2D<float> dep : register(t3);
WTexture2D<float4> qout : register(u4);
Texture2D<float4> mip : register(t5);   // the picture with mipmaps (the blur)
Texture2D<float> hiz : register(t6);   // ssr_hiz_kernel's min-depth pyramid
ConstantBuffer<SSRParams> s : register(b0);
StructuredBuffer<float4> env : register(t7);   // scene::reflect_env's (Metal buffer 7)

[shader("compute")] [numthreads(16, 16, 1)]
void ssr_q_kernel(uint2 qid : SV_DispatchThreadID) {
    const uint2 qd = dims(qout);
    if (qid.x >= qd.x || qid.y >= qd.y) return;
    const uint2 gid = min(qid * 2u, uint2(s.size) - 1u);
    const float4 P4 = pos.Load(int3(gid, 0)), N4r = nrm.Load(int3(gid, 0));
    const float4 N4 = float4(N4r.xyz, abs(N4r.w));
    const int cls = int(P4.w + 0.5) - 1;
    const float rough = clamp(length(N4.xyz) - 1.0, 0.0, 1.0);
    const bool wet = cls == 3 || cls == 4;   // water, ice
    if (cls < 0 || cls == 6 || (!wet && (N4.w <= 1.01 || rough < s.qcut)) || (wet && s.qcut > 0.0)) { qout.Store(int2(qid), float4(0, 0, 0, -1)); return; }
    const float3 P = P4.xyz;
    float3 N = unit_normal(N4.xyz, P);
    const float3 V = normalize(P);
    const bool smooth_n = ssr_smooth(N4r);
    if (dot(N, -V) < 0 && !smooth_n) N = -N;
    // (none where its share of the colour would be under a quarter of one level: as ssr_kernel, which would not take it)
    if (!wet && ssr_gloss_weight(N4, V, N, cls) < 1.0 / 1024.0) { qout.Store(int2(qid), float4(0, 0, 0, -1)); return; }
    const float bias = s.bias * (1.0 + length(P) * 0.002) * (smooth_n ? 2.0 : 1.0);
    qout.Store(int2(qid), ssr_seen(dep, hiz, col, mip, pos, nrm, env, s, P + N * bias, reflect(V, N), wet ? 0.0 : rough * rough * 0.9, gid));
}
