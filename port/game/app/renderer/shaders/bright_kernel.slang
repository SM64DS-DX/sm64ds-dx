// Bloom's bright pass: what is over the threshold, kept in its colour. (Was post_sun_tone.metal.)
import post_common;
import samplers;

struct F1 { float v; };
Texture2D<float4> src : register(t0);
WTexture2D<float4> dst : register(u1);
ConstantBuffer<F1> threshold : register(b0);

[shader("compute")] [numthreads(16, 16, 1)]
void bright_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dd = dims(dst);
    if (gid.x >= dd.x || gid.y >= dd.y) return;
    const float2 uv = (float2(gid) + 0.5) / float2(dd);
    const float3 c = src.SampleLevel(s_linear, uv, 0).rgb;
    const float l = max(c.r, max(c.g, c.b));
    dst.Store(int2(gid), float4(c * (max(l - threshold.v, 0.0) / max(l, 1e-4)), 1));
}
