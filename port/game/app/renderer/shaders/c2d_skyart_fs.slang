// The 2D composed layer by layer (lib/c2d_common.slang): the picture layer's art with the title sky's dither smoothed
// out, at the art's own size (4 x the layer maps': a texel each, whatever the window) where c2d_sky_fs found a smooth
// light stretch; clear elsewhere. The title's sky kept the DS's dither in its art -- two or three neighbouring levels in
// a pattern up to 8 pixels across. Each point's art is averaged with the art a DS pixel apart round it (5 x 5), only
// that within a few hundredths of its own colour: the dither's faint speckle goes, and a picture's own detail, a tenth
// or more off what is round it (Pinball's printed dots and stars, a brick's mortar, a cloud's edge, the logo's shading),
// is not mixed in. A lone speck of the dither (fewer than two of its eight neighbours like it -- a dot, a line, a
// star's point always has two -- and those all alike) is matched against their average instead of itself.
// What it holds is the change, the smoothed colour less the art's own (alpha 1 where there is one): c2d_layer_fs adds it
// to the art it draws (that art, not this copy of it, which on a turning layer -- Pinball's swinging gate -- is a
// resampling of it, its ends a pixel off).
#include "lib/c2d_common.slang"

[shader("fragment")]
float4 c2d_skyart_fs(float4 pos : SV_Position) : SV_Target {
    const int2 q0 = int2(pos.xy), qlim = int2(c2d_lim()) * 4 + 3;
    if (sky.Load(int3(clamp(q0 / 4, int2(0), c2d_lim()), 0)).a < 0.5) return float4(0);
    // the art round it a DS pixel apart (c2d_skyres_fs's: its colour, alpha 1 where solid)
    float3 cq[25];
    bool ok[25];
    for (int k = 0; k < 25; ++k) {
        const float4 r = skyres.Load(int3(clamp(q0 + int2(k % 5 - 2, k / 5 - 2) * 4, int2(0), qlim), 0));
        cq[k] = r.rgb;
        ok[k] = r.a > 0.5;
    }
    if (!ok[12]) return float4(0);
    float3 ref = cq[12], nsum = 0;
    int like = 0, nn = 0;
    for (int k = 0; k < 9; ++k) {
        const int q = (k / 3 + 1) * 5 + k % 3 + 1;
        if (q == 12 || !ok[q]) continue;
        const float3 e = abs(cq[q] - cq[12]);
        if (max(e.r, max(e.g, e.b)) < 0.06) ++like;
        nsum += cq[q];
        ++nn;
    }
    if (like < 2 && nn >= 6) {
        const float3 m = nsum / float(nn);
        float spread = 0;
        for (int k = 0; k < 9; ++k) {
            const int q = (k / 3 + 1) * 5 + k % 3 + 1;
            if (q == 12 || !ok[q]) continue;
            const float3 e = abs(cq[q] - m);
            spread = max(spread, max(e.r, max(e.g, e.b)));
        }
        if (spread < 0.04) ref = m;
    }
    float3 acc = 0;
    float w = 0;
    for (int k = 0; k < 25; ++k) {
        if (!ok[k]) continue;
        const int dx = k % 5 - 2, dy = k / 5 - 2;
        const float3 e = abs(cq[k] - ref);
        const float wk = exp(-float(dx * dx + dy * dy) / 4.5) * (1.0 - smoothstep(0.03, 0.06, max(e.r, max(e.g, e.b))));
        acc += cq[k] * wk;
        w += wk;
    }
    return float4(w > 1e-3 ? acc / w - cq[12] : float3(0), 1);
}
