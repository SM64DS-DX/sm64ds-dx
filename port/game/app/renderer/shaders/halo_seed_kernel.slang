// The cursor's halo (compose.mm haloPick), 1: each texel of the thing's coverage (c2d_pick_fs) at least half covered is
// its own nearest covered texel; the rest none yet (halo_jfa_kernel finds theirs).
#include "../shader_types.h"
import post_common;

Texture2D<float4> mask : register(t0);
WTexture2D<float4> nearT : register(u1);   // (slot 1: the first no read takes)

[shader("compute")] [numthreads(16, 16, 1)]
void halo_seed_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 d = dims(nearT);
    if (gid.x >= d.x || gid.y >= d.y) return;
    const float a = mask.Load(int3(int2(gid), 0)).r;
    nearT.Store(int2(gid), a >= 0.5 ? float4(float2(gid), 0, 0) : float4(-1e5, -1e5, 0, 0));
}
