// The floors in view, in the overhead maps: each up-facing point on screen, its depth there (the lowest per texel).
// (Was post_lamps.metal.)
#include "../shader_types.h"   // the structs the C++ reads too (SMParams, ISMParams)
import post_common;

Texture2D<float4> pos : register(t0);
Texture2D<float4> nrm : register(t1);
RWStructuredBuffer<uint> fl : register(u2);
ConstantBuffer<SMParams> p : register(b0);
ConstantBuffer<ISMParams> q : register(b1);

[shader("compute")] [numthreads(16, 16, 1)]
void ov_recv_kernel(uint2 gid : SV_DispatchThreadID) {
    uint w, h; pos.GetDimensions(w, h);
    if (gid.x >= w || gid.y >= h) return;
    const float4 P4 = pos.Load(int3(gid, 0)), N4r = nrm.Load(int3(gid, 0));
    if (int(P4.w + 0.5) - 1 < 0 || abs(N4r.w) <= 0.9) return;
    const float3 d = P4.xyz - p.wt.xyz;
    const float3 W = float3(dot(p.w0.xyz, d), dot(p.w1.xyz, d), dot(p.w2.xyz, d));
    float3 N = unit_normal(N4r.xyz, P4.xyz);
    const float ny = dot(p.w1.xyz, N);
    if (abs(ny) < 0.3) return;   // (only what faces up -- or down, the normal unturned yet -- takes the overhead's shade)
    const float4 oc = mul(float4(W, 1.0), q.ov);   // (Metal's q.ov * v)
    if (max(abs(oc.x), abs(oc.y)) >= 1.0 || oc.z <= 0.0 || oc.z >= 1.0) return;
    const int n = int(q.ovr.y);
    const uint2 t = uint2(clamp(int((oc.x * 0.5 + 0.5) * n), 0, n - 1), clamp(int((0.5 - oc.y * 0.5) * n), 0, n - 1));
    InterlockedMin(fl[t.y * n + t.x], asuint(oc.z));
}
