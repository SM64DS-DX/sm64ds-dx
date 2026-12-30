// ... ov_recv_kernel's floors spread to the texels round them (the lookups' spread and blend: 6 texels), the lowest --
// once across, once down (dir: x across (0) or down (1), y the side). (Was post_lamps.metal.)
StructuredBuffer<uint> a : register(t0);
RWStructuredBuffer<uint> b : register(u1);
ConstantBuffer<uint2> dir : register(b2);

[shader("compute")] [numthreads(16, 16, 1)]
void ov_spread_kernel(uint2 gid : SV_DispatchThreadID) {
    const int n = int(dir.y);
    if (int(gid.x) >= n || int(gid.y) >= n) return;
    uint m = 0xFFFFFFFFu;
    for (int k = -6; k <= 6; ++k) {
        const int2 t = int2(gid) + (dir.x == 0 ? int2(k, 0) : int2(0, k));
        if (t.x >= 0 && t.y >= 0 && t.x < n && t.y < n) m = min(m, a[t.y * n + t.x]);
    }
    b[gid.y * n + gid.x] = m;
}
