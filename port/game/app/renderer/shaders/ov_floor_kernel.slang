// ... and as a picture, for ov_first_fs (no floor in view here: from the bottom). (Was post_lamps.metal.)
StructuredBuffer<uint> a : register(t0);
WTexture2D<float4> fl : register(u0);

[shader("compute")] [numthreads(16, 16, 1)]
void ov_floor_kernel(uint2 gid : SV_DispatchThreadID) {
    uint w, h; fl.GetDimensions(w, h);
    const uint n = w;
    if (gid.x >= n || gid.y >= n) return;
    const uint v = a[gid.y * n + gid.x];
    fl.Store(int2(gid), float4(v == 0xFFFFFFFFu ? 0.0 : asfloat(v)));
}
