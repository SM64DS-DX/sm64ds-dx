// Smooth 2D, for art the tile pack doesn't have: Scale2x twice (Scale4x) on the DS image, read at the point's place
// in the 4x image. It rounds the stair-steps of edges and lettering without blurring and keeps every colour the game
// drew. Pixels compare with alpha, so the 3D (alpha 0) is an edge. Pixels an upscaled tile covers read as a colour
// nothing else has (-1): their DS colours must not spill into the pixels around them, where the new art may not reach
// (the old outline would show as specks beside it). So do the widescreen HUD counters drawn out at the wide edges
// (hud: zone bit 0): their part out in the margin has no smoothing, so the part inside keeps its original pixels too.
// Once a frame per screen: the 4x image (quad_fs's screen2d reads it). (Was compose.metal.)

Texture2D<float4> src : register(t0);
WTexture2D<float4> dst : register(u1);   // (Slang gives a write texture the first free slot: 1 here)
Texture2D<uint16_t4> map : register(t2);   // (16-bit, as the Metal's texture2d<ushort>)
ConstantBuffer<int> tiles : register(b0);
Texture2D<uint16_t4> zone : register(t3);
ConstantBuffer<int> hud : register(b1);

[ForceInline] float4 nat(bool tiles, bool hud, int2 p) {
    const uint2 q = uint2(clamp(p, int2(0), int2(255, 191)));
    if (hud && (uint(zone.Load(int3(q, 0)).r) & 0x1) != 0) return float4(-1);
    return tiles && (uint(map.Load(int3(q, 0)).z) & 0x200) != 0 ? float4(-1) : src.Load(int3(q, 0));
}
[ForceInline] bool same(float4 a, float4 b) { return all(abs(a - b) < 0.002); }
[ForceInline] float4 epx(float4 P, float4 A, float4 B, float4 C, float4 D, int2 q) {
    // A above, B right, C left, D below; q the quadrant
    if (q.x == 0 && q.y == 0) return same(C, A) && !same(C, D) && !same(A, B) ? A : P;
    if (q.x == 1 && q.y == 0) return same(A, B) && !same(A, C) && !same(B, D) ? B : P;
    if (q.x == 0 && q.y == 1) return same(D, C) && !same(D, B) && !same(C, A) ? C : P;
    return same(B, D) && !same(B, A) && !same(D, C) ? D : P;
}
[ForceInline] float4 s2x(bool k, bool h, int2 r) {   // the 2x image's pixel r
    const int2 p = r >> 1;
    return epx(nat(k, h, p), nat(k, h, p + int2(0, -1)), nat(k, h, p + int2(1, 0)), nat(k, h, p + int2(-1, 0)),
               nat(k, h, p + int2(0, 1)), r & 1);
}

[shader("compute")] [numthreads(16, 16, 1)]
void scale4x_kernel(uint2 gid : SV_DispatchThreadID) {
    if (gid.x >= 1024 || gid.y >= 768) return;
    const int2 r = int2(gid), p = r >> 1;
    const bool k = tiles != 0, h = hud != 0;
    float4 c = epx(s2x(k, h, p), s2x(k, h, p + int2(0, -1)), s2x(k, h, p + int2(1, 0)), s2x(k, h, p + int2(-1, 0)),
                   s2x(k, h, p + int2(0, 1)), r & 1);
    if (c.a < -0.5) c = src.Load(int3(gid / 4, 0));   // a covered pixel's own colour (its tile is drawn over it)
    dst.Store(int2(gid), c);
}
