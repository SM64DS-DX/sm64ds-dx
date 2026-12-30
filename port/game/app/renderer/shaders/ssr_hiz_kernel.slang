// Screen-space reflections: the min-depth pyramid their walk goes over (lib/ssr_common.slang). One level a dispatch:
// level 0 from ssr_prep_kernel's half-size depth, the sky and nothing drawn made far off (1e30: never in a ray's way);
// each level up, the nearest of the texels under it -- 2x2, or 3 across at an odd size's last texel (Metal's level
// sizes round down: the row or column left over goes into the last).
Texture2D<float> src : register(t0);    // the level below (or the half-size depth)
WTexture2D<float> dst : register(u1);   // this level (a view of it)

[shader("compute")] [numthreads(16, 16, 1)]
void ssr_hiz_kernel(uint2 qid : SV_DispatchThreadID) {
    uint dw, dh, sw, sh;
    dst.GetDimensions(dw, dh);
    src.GetDimensions(sw, sh);
    if (qid.x >= dw || qid.y >= dh) return;
    if (sw == dw && sh == dh) {   // level 0
        const float v = src.Load(int3(qid, 0));
        dst.Store(int2(qid), v < 0.0 ? 1e30 : v);
        return;
    }
    const uint x0 = qid.x * 2u, y0 = qid.y * 2u;
    const uint x1 = qid.x == dw - 1u ? sw - 1u : min(x0 + 1u, sw - 1u), y1 = qid.y == dh - 1u ? sh - 1u : min(y0 + 1u, sh - 1u);
    float m = 1e30;
    for (uint y = y0; y <= y1; ++y)
        for (uint x = x0; x <= x1; ++x) m = min(m, src.Load(int3(int2(x, y), 0)));
    dst.Store(int2(qid), m);
}
