// Bloom's add: the blurred bright pass over the picture, k strong. (Was post_sun_tone.metal.)
import post_common;
import samplers;

struct F1 { float v; };
Texture2D<float4> a : register(t0);
Texture2D<float4> b : register(t1);
WTexture2D<float4> dst : register(u2);
ConstantBuffer<F1> k : register(b0);

[shader("compute")] [numthreads(16, 16, 1)]
void add_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dd = dims(dst);
    if (gid.x >= dd.x || gid.y >= dd.y) return;
    const float2 uv = (float2(gid) + 0.5) / float2(dd);
    const float4 c = a.SampleLevel(s_linear, uv, 0);
    dst.Store(int2(gid), float4(c.rgb + b.SampleLevel(s_linear, uv, 0).rgb * k.v, c.a));
}
