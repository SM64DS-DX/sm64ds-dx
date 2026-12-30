// How much of the sun's disc is open sky, once a frame (into a 1x1 texture). (Was post_sun_tone.metal.)
import post_common;

struct F4 { float4 v; };
Texture2D<float4> col : register(t0);
Texture2D<float4> pos : register(t1);
WTexture2D<float4> dst : register(u2);
ConstantBuffer<F4> sp : register(b0);

[shader("compute")] [numthreads(1, 1, 1)]
void sunvis_kernel(uint2 gid : SV_DispatchThreadID) {
    if (gid.x > 0 || gid.y > 0) return;
    const float4 s = sp.v;
    float vis = 0;
    for (int k = 0; k < 12; ++k) {
        const float a = 6.2831853 * k / 12.0;
        vis += sky_open(pos, col, s.xy + float2(cos(a) / s.w, sin(a)) * 0.02, s.xy, s.w);
    }
    vis = (vis + sky_open(pos, col, s.xy, s.xy, s.w) * 4.0) / 16.0;
    // on screen (the disc's own samples clamp to the edge past it): fading off it
    const float2 o = max(max(-s.xy, s.xy - 1.0), 0.0);
    vis *= saturate(1.0 - max(o.x, o.y) / 0.3);
    dst.Store(int2(0, 0), float4(vis));
}
