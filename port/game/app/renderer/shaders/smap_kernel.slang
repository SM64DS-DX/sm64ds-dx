// Shadow mapping (Shadows: Shadow mapped -- between the DS's blobs and the ray tracer, much cheaper):
// the scene's solid triangles drawn from the sun into two depth pictures, a near one round the camera and a wide one
// (smap_vs), and each pixel looked up in them -- softened by a 3x3 of filtered compares. The same strength and the
// same turned-from-the-sun shading as the traced sun shadows (rt_kernel's). (Was post_shadow_map.metal.)
#include "../shader_types.h"   // the structs the C++ reads too (SMParams)
import post_common;
import samplers;
#include "shadow_common.slang"

Texture2D<float4> color : register(t0);
Texture2D<float4> pos : register(t1);
Texture2D<float4> nrm : register(t2);
WTexture2D<float4> out : register(u3);   // (Slang gives a write texture the first free slot: 3 here)
Texture2DArray<float> sm : register(t4);
Texture2D<float> cov : register(t10);   // how much see-through is drawn over this pixel's surface (pass3d's cover)
ConstantBuffer<SMParams> p : register(b0);

[shader("compute")] [numthreads(16, 16, 1)]
void smap_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dim = dims(out);
    if (gid.x >= dim.x || gid.y >= dim.y) return;
    const float4 c = color.Load(int3(gid, 0));
    const float4 P4 = pos.Load(int3(gid, 0)), N4r = nrm.Load(int3(gid, 0));
    const float4 N4 = float4(N4r.xyz, abs(N4r.w));
    const int cls = int(P4.w + 0.5) - 1;
    if (cls < 0 || cls == 6 || N4.w <= 0.9 || p.light.w < 0.5) { out.Store(int2(gid), c); return; }
    const float3 P = P4.xyz;
    float3 N = unit_normal(N4.xyz, P);
    const float3 V = normalize(P);
    const bool smooth_n = N4r.w < -0.5 || (N4.w > 0.9 && N4.w < 0.99);
    if (dot(N, -V) < 0 && !smooth_n) N = -N;
    const float3 L = normalize(p.light.xyz);
    const float ndl = dot(N, L);
    const bool sm_sun = !smooth_n && N4.w > 0.99 && N4.w < 1.01 && length(N4r.xyz) > 1.5;
    const float turn = sm_sun ? clamp((P4.w - float(cls + 1)) / 0.3, -1.0, 1.0) : ndl;
    const bool grass = N4r.w > 0.993 && N4r.w < 0.999;   // (blades: their ground's normal, but standing up off it -- rt_kernel's)
    const float sunward = grass ? 1.0 : smoothstep(-0.17, 0.42, turn);
    float shade = 1.0;
    if (!smooth_n && !grass && !(ndl > 0.02)) shade *= 1.0 - p.strength * (1.0 - sunward);
    if (ndl > 0.02 || grass) {
        // from just off the surface (along its normal, more far off -- a texel's width there)
        const float dist = length(P);
        const float3 Pe = P + N * (p.bias * (1.0 + dist * 0.004)) + select(grass, L * p.pad1, float3(0));   // (grass: from a little way
                                                                                                    //  toward the sun -- not its ground's own crest)
        const float3 d = Pe - p.wt.xyz;
        const float3 W = float3(dot(p.w0.xyz, d), dot(p.w1.xyz, d), dot(p.w2.xyz, d));
        const float3 Nw = float3(dot(p.w0.xyz, N), dot(p.w1.xyz, N), dot(p.w2.xyz, N));
        bool in0 = false, in1 = false;
        float lit = sm_lit(sm, W, Nw, p, 0, in0);
        if (in0) {   // (the near map's edge: into the wide one's answer, no seam)
            const float4 c0 = mul(float4(W, 1.0), p.lvp[0]);
            const float e = max(abs(c0.x), abs(c0.y));
            if (e > 0.85) { const float lw = sm_lit(sm, W, Nw, p, 1, in1); lit = lerp(lit, in1 ? lw : 1.0, smoothstep(0.85, 0.98, e)); }
        } else lit = sm_lit(sm, W, Nw, p, 1, in1);
        shade *= 1.0 - (1.0 - (smooth_n ? lit : lit * sunward)) * p.strength * (smooth_n ? smoothstep(0.02, 0.25, ndl) : 1.0);
    }
    // what is in the air -- a "?" block, a star, a player off the ground -- shades the ground straight beneath it, in its
    // own shape ("things in the air need to have shadows facing directly down, including when the character
    // jumps up"): the straight-down map, on what faces up
    if (p.down_on > 0.5) {
        const float3 d = P - p.wt.xyz;
        const float3 Nw = float3(dot(p.w0.xyz, N), dot(p.w1.xyz, N), dot(p.w2.xyz, N));
        const float upw = smoothstep(0.3, 0.7, Nw.y);
        if (upw > 0.0) {
            const float3 W = float3(dot(p.w0.xyz, d), dot(p.w1.xyz, d), dot(p.w2.xyz, d)) + float3(0, p.bias * 2.0, 0);
            bool in2 = false;
            const float ld = sm_lit(sm, W, Nw, p, 2, in2);
            shade *= 1.0 - (1.0 - ld) * p.strength * upw;
        }
    }
    // a see-through thing in front (a puff of smoke, glass) is not the surface the shadow falls on: the shade eased by
    // how much it covers (exact for a cover of 0 or 1; between, the mix shaded as a whole by the part let through)
    shade = lerp(shade, 1.0, cov.Load(int3(gid, 0)));
    out.Store(int2(gid), float4(c.rgb * shade, c.a));
}
