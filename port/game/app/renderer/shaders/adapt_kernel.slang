// Eye adaptation (Graphics -> Eye adaptation), once a frame (one thread): the 3D picture's brightness -- the log
// average of a 24x16 grid of its pixels, those near the middle weighted more -- and the eye's, which follows it slowly
// (quickly into the light, slowly into the dark). Into a 1x1 texture: x the eye's (log2), y the picture's (log2), z 1 (kept),
// w the exposure the picture is drawn at (stops): a share of how far the eye is behind, held to a small range -- 0 when
// it has caught up, so the steady picture is the art as drawn. after_kernel applies w.
// a: x strength (the share), y seconds since the last frame (game time), z 1 to start again (a new place: no catching up)
import post_common;

struct F4 { float4 v; };
Texture2D<float4> col : register(t0);
Texture2D<float4> prev : register(t1);
WTexture2D<float4> dst : register(u2);
ConstantBuffer<F4> a : register(b0);

[shader("compute")] [numthreads(1, 1, 1)]
void adapt_kernel(uint2 gid : SV_DispatchThreadID) {
    if (gid.x > 0 || gid.y > 0) return;
    const uint2 dd = dims(col);
    float s = 0, ws = 0;
    for (int j = 0; j < 16; ++j)
        for (int i = 0; i < 24; ++i) {
            const float2 u = float2((i + 0.5) / 24.0, (j + 0.5) / 16.0);
            const float4 c = col.Load(int3(int2(u * float2(dd)), 0));
            // (the picture's colours as stored, roughly gamma 2.2: into light for the average)
            const float l = pow(max(dot(min(c.rgb, 4.0), float3(0.2126, 0.7152, 0.0722)), 0.0), 2.2);
            const float2 o = (u - 0.5) * 2.0;
            const float wt = 1.0 - 0.6 * saturate(dot(o, o) * 0.5);
            s += log2(l + 0.01) * wt;
            ws += wt;
        }
    const float now = s / ws;
    const float4 p = prev.Load(int3(0, 0, 0));
    float eye = now;
    if (a.v.z < 0.5 && p.z > 0.5) {
        const float tau = now > p.x ? 0.4 : 1.4;   // (seconds: into the light quickly, into the dark slowly)
        eye = p.x + (now - p.x) * (1.0 - exp(-max(a.v.y, 0.0) / tau));
    }
    const float st = clamp(a.v.x * (now - eye), -0.6, 0.35);
    dst.Store(int2(0, 0), float4(eye, now, 1.0, st));
}
