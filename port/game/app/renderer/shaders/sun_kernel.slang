// The shafts added, and the sun drawn over open sky: a bright core (the bloom makes it glow), a soft halo, and fine
// streaks turning slowly; the whole sun as much as its disc is open (behind a hill or a cloud, dimmer). t: seconds.
// (Was post_sun_tone.metal.)
import post_common;
import samplers;

struct F4 { float4 v; };
struct F1 { float v; };
Texture2D<float4> col : register(t0);
Texture2D<float4> rays : register(t1);
Texture2D<float4> pos : register(t2);
WTexture2D<float4> dst : register(u3);
Texture2D<float4> vtex : register(t4);
ConstantBuffer<F4> sp : register(b0);
ConstantBuffer<F1> t : register(b1);
ConstantBuffer<F1> glare : register(b2);

[shader("compute")] [numthreads(16, 16, 1)]
void sun_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dd = dims(dst);
    if (gid.x >= dd.x || gid.y >= dd.y) return;
    const float4 s = sp.v;
    const float2 uv = (float2(gid) + 0.5) / float2(dd);
    float4 c = col.SampleLevel(s_linear, uv, 0);
    // (a lens mask's black -- the cannon's scope -- takes none of the sun's light: no shafts, veil, ghosts or glow)
    const float open_here = 1.0 - lens_at(pos, uv);
    c.rgb += rays.SampleLevel(s_linear, uv, 0).rgb * open_here;
    const float2 d = (uv - s.xy) * float2(s.w, 1.0);
    const float r = length(d);
    const float vis = vtex.Load(int3(0, 0, 0)).r;   // how much of the disc is open sky (sunvis_kernel)
    if (glare.v > 0.0 && vis > 0.002) {
        // into the camera: a warm veil, more the nearer the view's middle the sun is, and a few faint lens ghosts
        // along the line from the sun through the middle
        const float2 mid = float2(0.5, 0.5), axis = mid - s.xy;
        const float centred = saturate(1.0 - length(axis * float2(s.w, 1.0)) / 0.9);
        c.rgb += float3(1.0, 0.94, 0.82) * 0.035 * centred * centred * vis * glare.v * open_here;
        const float gf[5] = {0.55, 0.9, 1.25, 1.6, 2.1};
        const float gr[5] = {0.030, 0.055, 0.022, 0.085, 0.045};
        const float3 gc[5] = {float3(1.0, 0.75, 0.45), float3(0.55, 1.0, 0.65), float3(0.6, 0.75, 1.0),
                              float3(1.0, 0.6, 0.8), float3(0.7, 0.9, 1.0)};
        float3 ghosts = 0;
        for (int k = 0; k < 5; ++k) {
            const float gd = length((uv - (s.xy + axis * gf[k])) * float2(s.w, 1.0)) / gr[k];
            const float disc = (1.0 - smoothstep(0.75, 1.0, gd)) * (0.5 + 0.5 * smoothstep(0.3, 0.95, gd));   // brighter at its rim
            ghosts += gc[k] * disc;
        }
        c.rgb += ghosts * 0.07 * vis * glare.v * (0.4 + 0.6 * centred) * open_here;
    }
    if (r < 0.6) {
        const float here = sky_open(pos, col, uv, s.xy, s.w);   // open sky at this pixel
        const float ang = atan2(d.y, d.x);
        const float core = 1.0 - smoothstep(0.018, 0.026, r);
        const float halo = exp(-r / 0.04) * 0.75 + exp(-r / 0.12) * 0.18;
        const float st1 = pow(abs(cos(ang * 6.0 + t.v * 0.05)), 80.0) * exp(-r / 0.075);
        const float st2 = pow(abs(cos(ang * 4.0 - t.v * 0.03 + 0.4)), 140.0) * exp(-r / 0.13) * 0.5;
        const float fade = 1.0 - smoothstep(0.3, 0.6, r);   // none past the sun's surround (no edge)
        // the core only where the sky shows; the halo and streaks are the lens's own scatter, so they lie over
        // whatever stands in front (a little lighter there: edges still read)
        const float glow = (core * 2.2 * here + (halo + (st1 + st2) * 0.32) * lerp(0.75, 1.0, here)) * fade * vis * min(1.0, s.z * 1.4);
        c.rgb = c.rgb + float3(1.0, 0.97, 0.88) * glow * open_here;
    }
    dst.Store(int2(gid), c);
}
