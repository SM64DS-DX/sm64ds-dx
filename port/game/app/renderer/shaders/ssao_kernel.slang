// Screen-space occlusion at half size, from ssao_prep_kernel's copy (see there). (Was post_ssao.metal.)
#include "../shader_types.h"   // the structs the C++ reads too (SSAOParams)
import post_common;

Texture2D<float4> g : register(t0);
WTexture2D<float4> fresh : register(u1);
ConstantBuffer<SSAOParams> s : register(b0);

[shader("compute")] [numthreads(16, 16, 1)]
void ssao_kernel(uint2 qid : SV_DispatchThreadID) {
    const uint2 dim = dims(fresh);
    if (qid.x >= dim.x || qid.y >= dim.y) return;
    const float4 G = g.Load(int3(qid, 0));
    const uint bits = asuint(G.w);
    const uint cls1 = bits & 7u;
    if (cls1 == 0u || cls1 == 7u) { fresh.Store(int2(qid), float4(1, 65000, 0, 0)); return; }
    const float3 P = G.xyz;
    if ((bits & 32u) != 0) { fresh.Store(int2(qid), float4(1, min(length(P), 60000.0), 0, 0)); return; }
    const float3 Ng = oct_unpack6(bits >> 8);
    const bool smooth_n = (bits & 16u) != 0;
    // (as post_rt's ssao_occ, on the half-size copy: the radius in its texels)
    float occ = 0.0;
    // (Metal's s.proj * v: mul(v, s.proj), matrices row-major)
    const float4 c0 = mul(float4(P, 1.0), s.proj);
    const float4 c1 = mul(float4(P + float3(0, s.radius, 0), 1.0), s.proj);
    if (c0.w > 1e-3 && c1.w > 1e-3) {
        const float2 sc = float2(s.xscale * 0.5 * s.size.x, -0.5 * s.size.y);
        float rpx = length((c1.xy / c1.w - c0.xy / c0.w) * sc) * 0.5;   // (half-size texels)
        rpx = min(rpx, s.size.y * 0.5 * s.cap);
        if (rpx >= 0.35) {
            const float R2 = s.radius * s.radius;
            const float skip = smooth_n ? 0.8 : 0.0;
            const float hmin = (smooth_n ? s.hmin_model : s.pad) + 0.002 * length(P);   // (a decal on scenery left out; a model's creases kept)
            const float a0 = hash(qid, s.frame) * 6.2831853, j = hash(qid.yx + 17u, s.frame);
            // (a model's pixels -- characters, and anything drawn with smooth normals: railings, fences, trunks --
            //  keep few frames, so their grain is not averaged away over time: more samples each frame instead;
            //  the rest keeps s.n and its history)
            const uint n = (bits & 64u) != 0 ? max(s.model_n, s.n) : s.n;
            for (uint i = 0; i < n; ++i) {
                const float t = (float(i) + j) / float(n);
                const float a = a0 + float(i) * 2.3999632;
                const float r = max(min(1.0, rpx), rpx * t);
                const int2 q = int2(qid) + int2(round(float2(cos(a), sin(a)) * r));
                if (q.x < 0 || q.y < 0 || q.x >= int(dim.x) || q.y >= int(dim.y)) continue;
                const float4 Q = g.Load(int3(q, 0));
                const uint qb = asuint(Q.w);
                if ((qb & 7u) == 0u || (qb & 7u) == 7u || (qb & 8u) != 0) continue;
                const float3 v = Q.xyz - P;
                const float vv = dot(v, v);
                if (vv > R2 || vv < skip * skip) continue;
                const float hgt = dot(v, Ng);
                const float up = hgt / (sqrt(vv) + 1e-4);
                occ += saturate((up - 0.1) / 0.9) * saturate((hgt - hmin) / s.ramp) * (1.0 - vv / R2);
            }
            occ /= float(n);
        }
    }
    fresh.Store(int2(qid), float4(1.0 - s.strength * occ, min(length(P), 60000.0), 0, 0));
}
