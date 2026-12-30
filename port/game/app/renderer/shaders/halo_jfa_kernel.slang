// The cursor's halo (compose.mm haloPick), 2: jump flooding -- each texel takes the nearest covered texel known to it or
// to the texels h.step away round it; steps halving to 1 (and 1 again) leave every texel its nearest covered one.
#include "../shader_types.h"
import post_common;

Texture2D<float4> src : register(t0);
WTexture2D<float4> dst : register(u1);   // (slot 1: the first no read takes)
ConstantBuffer<HaloParams> h : register(b0);

[shader("compute")] [numthreads(16, 16, 1)]
void halo_jfa_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 d = dims(dst);
    if (gid.x >= d.x || gid.y >= d.y) return;
    const float2 me = float2(gid);
    float2 best = src.Load(int3(int2(gid), 0)).xy;
    float bd = best.x < -1e4 ? 1e30 : dot(best - me, best - me);
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) {
            const int2 q = int2(gid) + int2(i, j) * h.step;
            if (q.x < 0 || q.y < 0 || q.x >= int(d.x) || q.y >= int(d.y)) continue;
            const float2 s = src.Load(int3(q, 0)).xy;
            if (s.x < -1e4) continue;
            const float sd = dot(s - me, s - me);
            if (sd < bd) { bd = sd; best = s; }
        }
    dst.Store(int2(gid), float4(best, 0, 0));
}
