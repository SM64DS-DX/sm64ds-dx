// The void past a room's edge (the lobby's model ends beside its entrance; the camera turning there saw nothing, black,
// for a few pictures before it came in): where nothing was drawn, the colour of what was
// drawn nearest toward the middle of the picture -- five rays in a fan, averaged -- so the walls run on into it, a smear
// for those few pictures instead of black. Only while the renderer's measure sees the void indoors.
// (Was post_ssao.metal.)
import post_common;

Texture2D<float4> src : register(t0);
Texture2D<float4> pos : register(t1);
WTexture2D<float4> dst : register(u2);

[shader("compute")] [numthreads(16, 16, 1)]
void voidfill_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dd = dims(dst);
    const uint w = dd.x, h = dd.y;
    if (gid.x >= w || gid.y >= h) return;
    float4 c = src.Load(int3(gid, 0));
    if (pos.Load(int3(gid, 0)).w > 0.5) { dst.Store(int2(gid), c); return; }
    const float dir = gid.x < w / 2 ? 1.0 : -1.0;   // (toward the middle: the room is there)
    float3 acc = float3(0);
    float n = 0;
    for (int r = -2; r <= 2; ++r) {
        const float slope = r * 0.3;
        float s = 2;
        for (int i = 0; i < 48; ++i) {
            const float x = gid.x + dir * s, y = gid.y + slope * s;
            if (x < 0 || x >= float(w) || y < 0 || y >= float(h)) break;
            const uint2 q = uint2(x, y);
            if (pos.Load(int3(q, 0)).w > 0.5) { acc += src.Load(int3(q, 0)).rgb; n += 1; break; }
            s = s * 1.12 + 1;
        }
    }
    if (n > 0) c = float4(acc / n, 1);
    dst.Store(int2(gid), c);
}
