// Motion blur for fast moments (Graphics -> Motion blur): each pixel smeared along the way the camera's motion carried
// it on the screen since the last picture (the camera's motion only, as tmv_fragment's: its point in the world seen with
// the last picture's camera), scaled to a fixed shutter -- m.x: the shutter over the time between the pictures, times
// how fast the moment is (0-1, pass3d_motion.mm: the player's speed). Flying forward that is a blur out from where he is
// heading, the middle sharp. The players stay sharp (pz: their nearest eye z, sil_vs -- a pixel showing them), and
// none of them is smeared into what is round them.
#include "../shader_types.h"   // TMParams
import post_common;

Texture2D<float4> src : register(t0);
Texture2D<float4> pos : register(t1);
Texture2D<float4> pz : register(t2);
WTexture2D<float4> dst : register(u3);
ConstantBuffer<TMParams> p : register(b0);
ConstantBuffer<float4> m : register(b1);   // x the scale, y 1 if pz is there

float2 to_px(float4 clip) {
    const float2 ndc = clip.xy / clip.w;
    return float2((ndc.x * p.xscale * 0.5 + 0.5) * p.size.x, (0.5 - ndc.y * 0.5) * p.size.y);
}

bool player_at(int2 q) {
    if (m.y < 0.5) return false;
    const float z = pz.Load(int3(q, 0)).r;
    return z != 0.0 && pos.Load(int3(q, 0)).z <= z + 0.5;   // (eye z negative: nothing nearer than him there)
}

[shader("compute")] [numthreads(16, 16, 1)]
void mblur_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dd = dims(dst);
    if (gid.x >= dd.x || gid.y >= dd.y) return;
    const float4 c0 = src.Load(int3(gid, 0));
    const float4 P4 = pos.Load(int3(gid, 0));
    const int cls = int(P4.w + 0.5) - 1;
    // (a pixel beside him too: a rounded model's edge stands a little past its flat triangles' -- sil_vs draws those)
    const int e = max(1, int(dd.y / 540));
    if (cls < 0 || player_at(int2(gid)) || player_at(int2(gid) + int2(e, 0)) || player_at(int2(gid) - int2(e, 0)) ||
        player_at(int2(gid) + int2(0, e)) || player_at(int2(gid) - int2(0, e))) { dst.Store(int2(gid), c0); return; }
    const bool sky = cls == 6;
    const float3 d = sky ? normalize(P4.xyz) * 1e5 : P4.xyz - p.wt.xyz;
    const float3 W = float3(dot(p.w0.xyz, d), dot(p.w1.xyz, d), dot(p.w2.xyz, d));
    const float3 Ep = p.p0.xyz * W.x + p.p1.xyz * W.y + p.p2.xyz * W.z + (sky ? float3(0) : p.pt.xyz);
    const float4 c = mul(float4(sky ? normalize(P4.xyz) * 1e5 : P4.xyz, 1.0), p.proj);
    const float4 cp = mul(float4(Ep, 1.0), p.proj);
    if (c.w < 1e-4 || cp.w < 1e-4) { dst.Store(int2(gid), c0); return; }
    float2 v = (to_px(c) - to_px(cp)) * m.x;   // (the way it moved, over the shutter)
    const float lim = 0.015 * float(dd.y);   // (at most 1.5% of the picture's height: never a smear across it)
    const float vl = length(v);
    if (vl > lim) v *= lim / vl;
    if (length(v) < 0.75) { dst.Store(int2(gid), c0); return; }
    float4 acc = c0;
    float wsum = 1.0;
    for (int k = 0; k < 12; ++k) {
        const float t = (float(k) + 0.5) / 12.0 - 0.5;
        const int2 q = clamp(int2(float2(gid) + 0.5 + v * t), int2(0), int2(dd) - 1);
        if (player_at(q)) continue;
        acc += src.Load(int3(q, 0));
        wsum += 1.0;
    }
    dst.Store(int2(gid), acc / wsum);
}
