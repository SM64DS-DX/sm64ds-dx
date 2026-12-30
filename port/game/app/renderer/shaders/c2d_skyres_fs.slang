// The 2D composed layer by layer (lib/c2d_common.slang): the picture layer's art at the art's own size (4 x the layer
// maps': a texel each), its colour and alpha 1 where it is solid -- its art, else its DS colour -- and clear elsewhere;
// only within two DS pixels of where c2d_sky_fs found the sky (clear beyond: c2d_skyart_fs reads no further). Read
// once a texel here, c2d_skyart_fs's 5 x 5 round each point are plain texture reads (taken through the layer maps
// each, they cost Pinball's tables, light and smooth, 2 ms a picture).
#include "lib/c2d_common.slang"

// the picture layer's slot at q (-1 none)
int pic_slot(int2 q) {
    for (int k = 0; k < 4; ++k)
        if ((llay.Load(int4(q, k, 0)) & 0xC0000000u) == 0xC0000000u) return k;
    return -1;
}

[shader("fragment")]
float4 c2d_skyres_fs(float4 pos : SV_Position) : SV_Target {
    const float2 p = pos.xy / 4.0;
    const int2 lim = c2d_lim(), px = clamp(int2(floor(p)), int2(0), lim);
    bool near = false;
    for (int k = 0; k < 25 && !near; ++k) near = sky.Load(int3(clamp(px + int2(k % 5 - 2, k / 5 - 2), int2(0), lim), 0)).a >= 0.5;
    if (!near) return float4(0);
    const int k0 = pic_slot(px);
    if (k0 < 0) return float4(0);
    const uint slot = uint(k0);
    float4 t;
    if (layer_art(lmap, slot, lim, p, t)) return t.a < 0.5 ? float4(0) : float4(t.rgb / t.a, 1);
    const uint l = llay.Load(int4(px, int(slot), 0));
    return (l & 0x40008000u) == 0x40008000u ? float4(ds_rgb(l), 1) : float4(0);
}
