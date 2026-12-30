// The 2D composed layer by layer (lib/c2d_common.slang): a picture layer's smooth sky, per DS pixel (the layer maps'
// size) -- the title's sky, a screen-sized BG whose art is dithered, two close colours in a pattern the pack's upscale
// kept: rough inside the 4:3 screen against the smooth margins beside it. Its DS colours round each pixel (those within
// a few of the DS's 32 levels of this one's, over the layer's pixels), where they are a smooth light gradient; alpha 0
// elsewhere. c2d_skyart_fs smooths the layer's art where it is set; the base pass turns the DS's own colours (where
// there is no art) into it (sky_fix).
#include "lib/c2d_common.slang"

// the picture layer's slot at q (-1 none), and whether it is solid there
int pic_slot(int2 q, out uint lay) {
    lay = 0;
    for (int k = 0; k < 4; ++k) {
        const uint l = llay.Load(int4(q, k, 0));
        if ((l & 0xC0000000u) == 0xC0000000u) { lay = l; return k; }
    }
    return -1;
}

[shader("fragment")]
float4 c2d_sky_fs(float4 pos : SV_Position) : SV_Target {
    const int2 px = int2(pos.xy), lim = c2d_lim();
    uint l0;
    const int k = pic_slot(px, l0);
    if (k < 0) return float4(0);
    // the sky's own DS colour here: this pixel's if it is solid, else the nearest that is
    float3 c0 = 0;
    bool found = false;
    for (int r = 0; r <= 4 && !found; ++r)
        for (int dy = -r; dy <= r && !found; ++dy)
            for (int dx = -r; dx <= r && !found; ++dx) {
                if (max(abs(dx), abs(dy)) != r) continue;
                const int2 q = px + int2(dx, dy);
                if (any(q < int2(0)) || any(q > lim)) continue;
                const uint l = llay.Load(int4(q, k, 0));
                if ((l & 0xC0008000u) == 0xC0008000u) { c0 = ds_rgb(l); found = true; }
            }
    if (!found) return float4(0);
    float3 acc = 0;
    float wsum = 0;
    int all_n = 0, near = 0;
    for (int dy = -6; dy <= 6; ++dy)
        for (int dx = -6; dx <= 6; ++dx) {
            const int2 q = px + int2(dx, dy);
            if (any(q < int2(0)) || any(q > lim)) continue;
            const uint l = llay.Load(int4(q, k, 0));
            if ((l & 0xC0008000u) != 0xC0008000u) continue;   // the sky's own pixels only
            const float3 cc = ds_rgb(l);
            const float3 d = abs(cc - c0);
            ++all_n;
            if (max(d.r, max(d.g, d.b)) > 0.14) continue;   // (four of the DS's 32 levels: a dither's two colours)
            ++near;
            const float w = exp(-float(dx * dx + dy * dy) / 18.0);
            acc += cc * w;
            wsum += w;
        }
    // only a smooth dithered gradient: nearly all of the layer round here within a few levels (a painted picture -- the
    // star select's wooden course medallion -- has its detail), and light, as the title's sky is (a dark low-contrast
    // area, the medallion's carving, passes the first test with texture of its own)
    if (all_n == 0 || near < all_n * 0.9) return float4(0);
    if (dot(c0, float3(0.2126, 0.7152, 0.0722)) < 0.45) return float4(0);
    return wsum > 0 ? float4(acc / wsum, 1) : float4(0);
}
