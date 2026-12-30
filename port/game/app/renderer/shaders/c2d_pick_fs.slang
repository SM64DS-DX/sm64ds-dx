// The minigame cursor's thing's coverage, from its hi-res art as the compose draws it (compose.mm haloPick): over the
// halo's box, at the halo's own density, each point's art of the sprites that are the thing (tiles2d's TileTex::lpick: a
// bit a layer slot) laid over each other -- the turned and composed ones included (twod_common's obj_art) -- or, with no
// art there, solid where the DS's pixel is. The halo is traced from this (halo_seed / halo_jfa / halo_shade_kernel).
#include "lib/c2d_common.slang"

ConstantBuffer<PickParams> pk : register(b2);
Texture2D<uint> lpick : register(t16);

[shader("fragment")]
float4 c2d_pick_fs(float4 pos : SV_Position) : SV_Target0 {
    const float2 p = pk.r.xy + pos.xy * pk.r.z;   // (the layer maps' point: DS pixels)
    // (past the screen's edges nothing: a head half off the top was its top row stretched up, the halo two lines up
    // the screen)
    if (p.x < 0 || p.y < 0 || p.x >= float(c2d_lim().x + 1) || p.y >= 192) return float4(0, 0, 0, 1);
    const int2 px = int2(floor(p));
    const uint bits = lpick.Load(int3(px, 0));
    // front to back (slot 4 the front): the thing's art, whole -- or, pk.r.w set, only where nothing drawn in front of
    // it covers it: a petal stopping along the flower face's own edge, not at the DS's steps. (Wanted's heads: the whole
    // head, another passing in front not cutting into its halo)
    const bool hide = pk.r.w > 0.5;
    float a = 0, through = 1;
    for (uint k = 4; k < 8 && through > 0.002; ++k) {
        const uint l = llay.Load(int4(px, int(k), 0));
        if ((l & 0x40000000u) == 0) break;
        float4 t;
        if (!layer_art(lmap, k, c2d_lim(), p, t)) t = float4(0, 0, 0, (l & 0x8000) ? 1.0 : 0.0);
        if (((bits >> k) & 1) != 0) a += t.a * through;
        else if (hide) through *= 1.0 - t.a;
    }
    return float4(a, 0, 0, 1);
}
