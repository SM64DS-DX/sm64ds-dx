// Screen-space reflections (Reflections: Screen space; lib/ssr_common.slang): water, ice and the pack's glossy surfaces
// reflect what the picture shows, mixed in as the traced ones are (post_rt.metal's rt_kernel: the same Fresnel shares,
// the water's ring kept clear about a swimmer, metal's tint). Runs before the ray pass (if any: the shade multiplies
// the reflection as it does the traced one). The rough glossy surfaces' from ssr_q_kernel's quarter-size pass.
#include "../shader_types.h"   // the structs the C++ reads too (SSRParams)
import post_common;
import samplers;
#include "ssr_common.slang"

Texture2D<float4> col : register(t0);
Texture2D<float4> pos : register(t1);
Texture2D<float4> nrm : register(t2);
Texture2D<float> dep : register(t3);
Texture2D<float4> qref : register(t4);   // ssr_q_kernel's (unread when s.qcut > 1)
WTexture2D<float4> outp : register(u5);
Texture2D<float4> mip : register(t6);   // the picture with mipmaps (the blur)
Texture2D<float> hiz : register(t7);   // ssr_hiz_kernel's min-depth pyramid
ConstantBuffer<SSRParams> s : register(b0);
StructuredBuffer<float4> env : register(t7);   // scene::reflect_env's (Metal buffer 7)
RWStructuredBuffer<uint> miss : register(u8);   // s.first: the pixels left for the rays (Metal buffer 8)

[shader("compute")] [numthreads(16, 16, 1)]
void ssr_kernel(uint2 gid : SV_DispatchThreadID) {
    if (gid.x >= uint(s.size.x) || gid.y >= uint(s.size.y)) return;
    float4 c = col.Load(int3(gid, 0));
    const float4 P4 = pos.Load(int3(gid, 0)), N4r = nrm.Load(int3(gid, 0));
    const float4 N4 = float4(N4r.xyz, abs(N4r.w));
    const int cls = int(P4.w + 0.5) - 1;
    if (cls < 0 || cls == 6) { outp.Store(int2(gid), c); return; }
    const float3 P = P4.xyz;
    float3 N = dot(N4.xyz, N4.xyz) > 1e-8 ? normalize(N4.xyz + 1e-6) : -normalize(P);   // (post_common's unit_normal)
    const float3 V = normalize(P);
    const bool smooth_n = ssr_smooth(N4r);
    if (dot(N, -V) < 0 && !smooth_n) N = -N;
    const float bias = s.bias * (1.0 + length(P) * 0.002) * (smooth_n ? 2.0 : 1.0);
    // what it reflects, and how much: water and ice (as the traced ones), or the pack's glossy surfaces
    float a = 0.0, cone = 0.0;
    float3 tint = float3(1);
    bool from_q = false;
    if (cls == 3 || cls == 4) {   // water / ice
        const float fres = 0.18 + 0.62 * pow(1.0 - saturate(dot(-V, N)), 4.0);
        float keep = 1.0;   // (not over the player: a swimmer seen through the surface -- as the traced one)
        if (s.player.w > 0.5 && cls == 3) {
            const float3 dn = normalize(P);
            const float along = dot(s.player.xyz, dn);
            if (along > length(P) - 4.0) keep = smoothstep(9.0, 20.0, length(s.player.xyz - along * dn));
        }
        a = fres * (cls == 3 ? 0.85 : 0.6) * keep;
        from_q = s.qcut <= 0.0;
    } else if (N4.w > 1.01) {   // glossy surfaces (the pack's material maps)
        const float rough = clamp(length(N4.xyz) - 1.0, 0.0, 1.0);
        a = ssr_gloss_weight(N4, V, N, cls);
        if (a < 1.0 / 1024.0) a = 0.0;   // (none where its share of the colour would be under a quarter of one level)
        cone = rough * rough * 0.9;
        if (cls == 2) tint = saturate(c.rgb * 1.4);   // (metal)
        from_q = s.qcut <= 1.0 && rough >= s.qcut;
    }
    if (a > 0.0) {
        float4 r = float4(0);
        bool got = false;
        if (from_q) {   // (from the quarter pass: the 2x2 about it -- as a smooth enlargement would weigh them -- of the same
                        //  surface; a 3x3 at every pixel was twice the reads)
            const float z = max(mul(float4(P, 1.0), s.proj).w, 1e-3);
            const int2 qb = int2(gid) / 2;
            const int2 qsz = int2(ssr_dims(dep));
            const int2 odd = int2(gid) & 1;   // (an even pixel is its quarter texel's own: that alone, if it matches)
            float wsum = 0;
            for (int dy = 0; dy <= odd.y; ++dy)
                for (int dx = 0; dx <= odd.x; ++dx) {
                    const int2 q = min(qb + int2(dx, dy), qsz - 1);
                    const float4 Q = qref.Load(int3(q, 0));
                    if (Q.w < 0 || abs(dep.Load(int3(q, 0)) - z) > z * 0.03 + 0.5) continue;
                    r += Q; wsum += 1.0;
                }
            if (wsum > 0) { r /= wsum; got = true; }
        }
        if (!got) r = ssr_seen(dep, hiz, col, mip, pos, nrm, env, s, P + N * bias, reflect(V, N), cone, gid);
        // (Ray traced's first look: a pixel it did not wholly find -- off the screen, hidden, at the screen's edge --
        //  listed for rtrefl_kernel, which traces it and adds the rest: miss[0] the count, then each pixel and how sure)
        if (s.first > 0.5 && r.w < 0.999) {
            uint at;
            InterlockedAdd(miss[0], 1u, at);
            if (at < s.cap) { miss[1 + at * 2] = gid.x | (gid.y << 16); miss[2 + at * 2] = asuint(r.w); }
        }
        c.rgb = c.rgb * (1.0 - a * r.w) + a * r.rgb * tint;
        if (s.show == 1 || s.show == 3) c.rgb = r.w > 0 ? r.rgb / r.w : float3(1, 0, 1);
        if (s.show == 2) c.rgb = float3(1.0 - r.w, r.w, 0);
    }
    outp.Store(int2(gid), c);
}
