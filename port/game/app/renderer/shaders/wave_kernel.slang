// The ground pounds' shockwaves (Graphics -> Ground-pound shockwave): from where a ground pound lands, a ring running
// out across the ground for half a second -- the picture there bent a little outward and back (a ripple's slope) with a
// faint light at its crest, fading as it goes. On what is near the ground's height round the landing (each pixel's
// point in the eye: its height over the landing along world up, its distance across), so walls and what stands high
// are left alone; the player standing in the middle too (it starts a little out from his feet).
// w: per wave rows 0-1 -- the landing (eye xyz), its age (s); its place on the picture (pixels). up: world up (eye).
// n: x the waves.
import post_common;
import samplers;

struct Waves { float4 v[8]; };
Texture2D<float4> src : register(t0);
Texture2D<float4> pos : register(t1);
WTexture2D<float4> dst : register(u2);
ConstantBuffer<Waves> w : register(b0);
ConstantBuffer<float4> up : register(b1);
ConstantBuffer<float4> n : register(b2);

[shader("compute")] [numthreads(16, 16, 1)]
void wave_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dd = dims(dst);
    if (gid.x >= dd.x || gid.y >= dd.y) return;
    const float4 c0 = src.Load(int3(gid, 0));
    const float4 P = pos.Load(int3(gid, 0));
    if (P.w == 0.0 || (P.w > 6.5 && P.w < 7.5)) { dst.Store(int2(gid), c0); return; }   // (nothing, the sky)
    float2 off = float2(0);
    float lift = 0.0;
    const float T = 0.5;   // (seconds it runs)
    for (int i = 0; i < int(n.x); ++i) {
        const float4 L = w.v[i * 2], S = w.v[i * 2 + 1];
        const float a = L.w / T;
        if (a <= 0.0 || a >= 1.0) continue;
        const float3 rel = P.xyz - L.xyz;
        const float hgt = dot(rel, up.xyz);
        const float r = length(rel - up.xyz * hgt);
        const float R = 4.0 + 40.0 * (1.0 - (1.0 - a) * (1.0 - a));   // (view units: from beside his feet out past the DS's clouds, slowing)
        const float width = 2.5 + 4.0 * a;
        const float x = (r - R) / width;
        if (abs(x) > 3.0) continue;
        const float fade = (1.0 - a) * smoothstep(0.0, 0.06, a) * smoothstep(-5.0, -1.0, hgt) * exp(-max(hgt, 0.0) / 5.0);
        const float slope = -x * exp(-x * x);   // (out, then back: a ripple)
        const float2 dir = float2(gid) + 0.5 - S.xy;
        const float dl = length(dir);
        if (dl > 1e-3) off += dir / dl * slope * fade * 0.016 * float(dd.y);
        lift += exp(-x * x) * fade;
    }
    if (dot(off, off) < 1e-6 && lift < 1e-4) { dst.Store(int2(gid), c0); return; }
    float4 c = src.SampleLevel(s_linear, (float2(gid) + 0.5 + off) / float2(dd), 0);
    c.rgb = lerp(c.rgb, float3(1.0, 0.98, 0.92) * max(max(c.r, c.g), c.b) * 1.15 + 0.06, 0.3 * saturate(lift));   // (a soft pale light at the crest)
    dst.Store(int2(gid), c);
}
