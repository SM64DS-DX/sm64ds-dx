// Heat haze: the image shimmers above lava -- the strength from how close, straight down the screen, lava is drawn --
// and, in the desert, toward the distance. hp: x time, y lava's position w (0 none), z desert, w pixels per DS pixel.
// (Was post_after.metal.)
import post_common;
import samplers;

Texture2D<float4> src : register(t0);
Texture2D<float4> pos : register(t1);
WTexture2D<float4> dst : register(u2);
ConstantBuffer<float4> hp : register(b0);

[shader("compute")] [numthreads(16, 16, 1)]
void haze_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dd = dims(dst);
    const uint w = dd.x, h = dd.y;
    if (gid.x >= w || gid.y >= h) return;
    float s = 0;
    if (hp.y > 0.5) {
        const int stp = max(1, int(h * 0.016));
        for (int k = 0; k <= 10; ++k) {
            const int y = int(gid.y) + k * stp;
            if (y >= int(h)) break;
            if (abs(pos.Load(int3(uint2(gid.x, y), 0)).w - hp.y) < 0.25) { s = 1.0 - k / 11.0; break; }
        }
    }
    if (hp.z > 0.5) {   // the desert: far ground shimmers (not the sky)
        const float4 p = pos.Load(int3(gid, 0));
        if (p.w > 0.5 && p.w < 6.5) s = max(s, 0.45 * smoothstep(350.0, 1200.0, -p.z));
    }
    const float2 uv = (float2(gid) + 0.5) / float2(w, h);
    if (s <= 0.001) { dst.Store(int2(gid), src.SampleLevel(s_linear, uv, 0)); return; }
    const float t = hp.x;
    const float2 n = float2(sin(uv.y * 160 + t * 5.3 + sin(uv.x * 45 + t * 1.9) * 1.6),
                            0.6 * cos(uv.x * 120 - t * 4.4 + uv.y * 35));
    const float2 off = n * s * hp.w * 0.45 / float2(w, h);
    dst.Store(int2(gid), src.SampleLevel(s_linear, uv + off, 0));
}
