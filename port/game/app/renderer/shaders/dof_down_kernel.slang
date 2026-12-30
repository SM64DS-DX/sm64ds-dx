// Depth of field (Graphics -> Depth of field; the pick from modern Mario games): the far distance softly out of
// focus, as Odyssey and Bowser's Fury in play. dof_down: quarter size, each pixel weighted by how far past the focus it
// stands (near ones weigh nothing, so a blurred background never takes in Mario's colours); blurred (MPS); after_kernel
// mixes the weighted blur over the sharp picture by the pixel's own distance. d: focus, ramp, strength.
// (Was post_after.metal.)
import post_common;
import post_after_common;

Texture2D<float4> src : register(t0);
Texture2D<float4> pos : register(t1);
WTexture2D<float4> dst : register(u2);
ConstantBuffer<float4> d : register(b0);

[shader("compute")] [numthreads(16, 16, 1)]
void dof_down_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dd = dims(dst);
    if (gid.x >= dd.x || gid.y >= dd.y) return;
    const uint2 sd = dims(src);
    const uint2 lim = uint2(sd.x - 1, sd.y - 1);
    float3 c = 0; float w = 0;
    for (uint k = 0; k < 16; k += 3) {   // (quarter size: six of the block's sixteen, spread over it)
        const uint2 q = min(gid * 4 + uint2((k * 5) & 3, k >> 2), lim);
        const float wk = dof_w(pos.Load(int3(q, 0)), d);
        c += min(src.Load(int3(q, 0)).rgb, 8.0) * wk;   // (a hot highlight held in, or it rings in the blur)
        w += wk;
    }
    dst.Store(int2(gid), float4(c, w) / 6.0);
}
