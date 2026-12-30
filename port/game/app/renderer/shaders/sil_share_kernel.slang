// The silhouette through walls: how much of each player the scenery hides -- every other pixel each way of theirs counted,
// all and hidden (n[2 i], n[2 i + 1], player i's) -- for after_kernel, which draws it only when a good part of them is.
import post_common;
import sil_common;

struct Who { float4 pl[4]; };
Texture2D<float4> pos : register(t0);
Texture2D<float4> nrm : register(t1);
Texture2D<float4> pz : register(t2);
ConstantBuffer<Who> w : register(b0);
RWStructuredBuffer<uint> n : register(u1);

[shader("compute")] [numthreads(16, 16, 1)]
void sil_share_kernel(uint2 gid : SV_DispatchThreadID) {
    const int2 at = int2(gid) * 2;
    const uint2 dd = dims(pz);
    if (at.x >= int(dd.x) || at.y >= int(dd.y)) return;
    const float z = pz.Load(int3(at, 0)).r;
    if (z == 0.0) return;
    const float4 P = pos.Load(int3(at, 0));
    if (P.w == 0.0) return;
    const int i = sil_whose(P, z, w.pl);
    InterlockedAdd(n[i * 2], 1u);
    if (sil_hidden(at, pos, nrm, pz)) InterlockedAdd(n[i * 2 + 1], 1u);
}
