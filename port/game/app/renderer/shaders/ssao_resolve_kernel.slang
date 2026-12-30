// The screen-space occlusion smoothed over its neighbours of a like distance and kept across frames (as shade_kernel
// does the traced one). (Was post_ssao.metal.)
#include "../shader_types.h"   // the structs the C++ reads too (AOHist)
import post_common;

Texture2D<float4> fresh : register(t0);
Texture2D<float4> g : register(t1);
Texture2D<float4> hist_in : register(t2);
WTexture2D<float4> hist_out : register(u3);
ConstantBuffer<AOHist> h : register(b0);

[shader("compute")] [numthreads(16, 16, 1)]
void ssao_resolve_kernel(uint2 qid : SV_DispatchThreadID) {
    const uint2 dim = dims(hist_out);
    if (qid.x >= dim.x || qid.y >= dim.y) return;
    const float4 F = fresh.Load(int3(qid, 0));
    const float z = F.y;
    if (z > 64000.0) { hist_out.Store(int2(qid), float4(1, 65000, 1, 0)); return; }
    // its neighbours at a like distance (each frame's few samples are grainy)
    const float tol = 0.03 * z + 0.3;
    float sum = 0, wsum = 0, amin = 2, amax = -1;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            const int2 q = int2(qid) + int2(dx, dy);
            if (q.x < 0 || q.y < 0 || q.x >= int(dim.x) || q.y >= int(dim.y)) continue;
            const float4 Q = fresh.Load(int3(q, 0));
            if (abs(Q.y - z) > tol) continue;
            const float w = dx == 0 && dy == 0 ? 1.0 : (dx == 0 || dy == 0 ? 0.6 : 0.4);
            sum += Q.x * w; wsum += w;
            amin = min(amin, Q.x); amax = max(amax, Q.x);
        }
    float ao = wsum > 0 ? sum / wsum : F.x;
    // (no history -- the first picture, a cut: ssao_kernel took h.q3 frames' worth of samples at once, so this counts as
    //  that many -- the next frames come in at the rate they would after so many, not each as half of it)
    float frames = max(1.0, h.q3);
    if (h.valid > 0.5) {
        const uint2 gid = min(qid * 2u, uint2(h.size) - 1u);
        const float4 P4 = g.Load(int3(qid, 0));
        // where this point was last frame (as shade_kernel), in the last frame's half-size texels
        const float3 d = P4.xyz - h.wt.xyz;
        const float3 W = float3(dot(h.w0.xyz, d), dot(h.w1.xyz, d), dot(h.w2.xyz, d));
        const float3 Ep = h.p0.xyz * W.x + h.p1.xyz * W.y + h.p2.xyz * W.z + h.pt.xyz;
        // (Metal's h.proj * v: mul(v, h.proj), matrices row-major)
        const float4 cp = mul(float4(Ep, 1.0), h.proj), cc = mul(float4(P4.xyz, 1.0), h.proj);
        if (cp.w > 1e-3 && cc.w > 1e-3) {
            const float2 sc = float2(h.xscale * 0.5 * h.size.x, -0.5 * h.size.y);
            const float2 px = (float2(gid) + (cp.xy / cp.w - cc.xy / cc.w) * sc) * 0.5;
            const float2 b0 = floor(px), f = px - b0;
            const float zp = length(Ep), htol = 0.03 * zp + 0.5;
            float hs = 0, hw = 0, hn = 0;
            for (int k = 0; k < 4; ++k) {
                const int2 q = int2(b0) + int2(k & 1, k >> 1);
                if (q.x < 0 || q.y < 0 || q.x >= int(dim.x) || q.y >= int(dim.y)) continue;
                const float4 H = hist_in.Load(int3(q, 0));
                if (abs(H.y - zp) > htol) continue;
                const float bw = ((k & 1) != 0 ? f.x : 1.0 - f.x) * ((k >> 1) != 0 ? f.y : 1.0 - f.y) + 1e-4;
                hs += H.x * bw; hn += H.z * bw; hw += bw;
            }
            if (hw > 0.05) {
                float ha = hs / hw;
                if (amax >= amin) ha = clamp(ha, amin - h.clampw, amax + h.clampw);   // what this frame allows
                frames = min(hn / hw + 1.0, h.maxframes);
                const float lo = (asuint(P4.w) & 64u) != 0 ? 0.5 : 0.0;   // a model's own (it moves by itself): keeps little
                ao = lerp(ha, ao, max(1.0 / frames, lo));
            }
        }
    }
    hist_out.Store(int2(qid), float4(ao, z, frames, 0));
}
