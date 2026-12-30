// MetalFX temporal: depth, motion and the reactive mask, made from the position buffer. The camera's motion only:
// each pixel's point in the world, seen with the last frame's camera. Models move by themselves, which this does not
// know: they are marked reactive (less of their history kept) instead. (Was post_sun_tone.metal.)
#include "../shader_types.h"   // the structs the C++ reads too (TMParams)

struct TVOut { float4 pos : SV_Position; };
struct TMOut { float2 motion : SV_Target0; float reactive : SV_Target1; float depth : SV_Depth; };
Texture2D<float4> pos : register(t0);
Texture2D<float4> nrm : register(t1);
ConstantBuffer<TMParams> p : register(b0);

float2 to_px(float4 clip) {
    const float2 ndc = clip.xy / clip.w;
    return float2((ndc.x * p.xscale * 0.5 + 0.5) * p.size.x, (0.5 - ndc.y * 0.5) * p.size.y);
}

[shader("fragment")]
TMOut tmv_fragment(TVOut i) {
    const uint2 gid = uint2(i.pos.xy);
    const float4 P4 = pos.Load(int3(gid, 0));
    const float nw = nrm.Load(int3(gid, 0)).w;
    const int cls = int(P4.w + 0.5) - 1;
    TMOut o; o.motion = float2(0); o.reactive = 0; o.depth = 1;
    if (cls < 0) return o;
    const bool sky = cls == 6;
    // the point in the world (the sky: a direction, as far as it gets)
    const float3 d = sky ? normalize(P4.xyz) * 1e5 : P4.xyz - p.wt.xyz;
    const float3 W = float3(dot(p.w0.xyz, d), dot(p.w1.xyz, d), dot(p.w2.xyz, d));
    // the last frame's eye: e = R^T world + t (R's rows the p0..p2)
    const float3 Ep = p.p0.xyz * W.x + p.p1.xyz * W.y + p.p2.xyz * W.z + (sky ? float3(0) : p.pt.xyz);
    // (Metal's p.proj * v: Slang's mul(v, p.proj), matrices row-major)
    const float4 c = mul(float4(sky ? normalize(P4.xyz) * 1e5 : P4.xyz, 1.0), p.proj);
    const float4 cp = mul(float4(Ep, 1.0), p.proj);
    if (c.w > 1e-4 && cp.w > 1e-4) o.motion = to_px(cp) - to_px(c);
    if (!sky && c.w > 1e-4) o.depth = clamp(0.5 * c.z / c.w + 0.5, 0.0, 1.0);
    const float aw = abs(nw);
    if (nw < -0.5 || (aw > 0.9 && aw < 0.99)) o.reactive = p.reactive;   // a model's own smooth normal
    if (cls == 0 && abs(P4.w - 1.25) < 0.05) o.reactive = p.reactive;      // grass, flowers, leaves, butterflies: swaying
    return o;
}
