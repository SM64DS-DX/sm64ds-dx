// The 2D composed layer by layer (lib/c2d_common.slang): one layer (c.slot, at priority c.prio) over what is drawn
// beneath it, in the picture beneath the 3D or over it (c.side) as the layer's rank against the 3D's is at each pixel --
// its upscaled art with its own transparency, or where it has none its DS colours, with what the game does to it
// (layer_fx), laid on by the GPU's blending (premultiplied over).
#include "lib/c2d_common.slang"

// the layer's rank at q (lower is nearer the eye: priority, then sprites over BGs, then the lower BG)
uint slot_rank(uint slot, uint lay) { const uint pr = (lay >> 28) & 3; return slot < 4 ? pr * 8 + 1 + slot : pr * 8; }
// a layer with no hi-res art here, solid on the DS: its DS colour -- with Smooth, where it is what the DS shows here
// (no solid layer over it) and nothing is done to it, the DS's picture as the screen's own fallback draws it (Scale4x:
// pixel art the pack lacks, crisp, as before the layers were drawn one by one); elsewhere its own neighbours' (the same
// layer's, solid and with no art) filtered between them, as the Mac scales a picture; the pixel whole
float3 ds_layer(uint slot, float2 p, uint lay) {
    if (c.opt.z < 2.5) return ds_rgb(lay);
    const float2 dp = p - float2(kLX, 0);
    const int2 q0 = clamp(int2(floor(p)), int2(0), c2d_lim());
    if (slot < 8 && ((lay >> 16) & 0xC00) == 0 && dp.x >= 0.0 && dp.x < 256.0 &&
        (ld(map, int3(int2(clamp(dp, float2(0), float2(255, 191))), 0)).z & 0x900) != 0x900) {
        bool top = true;
        const uint r = slot_rank(slot, lay);
        for (uint k = 0; k < 8 && top; ++k) {
            if (k == slot) continue;
            const uint l = llay.Load(int4(q0, int(k), 0));
            // (sprites share a rank at a priority: the stack's lower slot is the one in front -- a sprite drawn whole,
            // clear where the DS's was solid, over one with no art: CLEAR's L over the twinkles and cards)
            const uint rk = slot_rank(k, l);
            if ((l & 0x40008000u) == 0x40008000u && (rk < r || (rk == r && k < slot))) top = false;
        }
        if (top) {
            float3 back;
            return smooth4x(big, map, true, dp / float2(256, 192), back).rgb;
        }
    }
    const float2 g = p - 0.5, f = frac(g);
    const int2 b = int2(floor(g));
    float3 acc = 0;
    float w = 0;
    for (int k = 0; k < 4; ++k) {
        const int2 o = int2(k & 1, k >> 1), q = clamp(b + o, int2(0), c2d_lim());
        const uint l = llay.Load(int4(q, int(slot), 0));
        if ((l & 0x40008000u) != 0x40008000u || (lda(lmap, q, slot).z & 0x200) != 0) continue;
        const float wk = (o.x != 0 ? f.x : 1 - f.x) * (o.y != 0 ? f.y : 1 - f.y);
        acc += ds_rgb(l) * wk;
        w += wk;
    }
    return w > 1e-4 ? acc / w : ds_rgb(lay);
}

// The slingshots' stretched band (c.sling: Bob-omb Squad, the basket throw). The game plots it on BG2 dot by dot, 2 x 2 dots
// at a time from each of the fork's tips to beside the ball: here the same two lines as smooth round strands, in the look of
// the pack's own band at rest (white, grey underneath, its ends just inside the wood). sling_lay: the DS's own dots within
// one of px (its colour and effect; 0 none) -- so it shows only where and when the game's line does (its windows, its clearing)
uint sling_lay(int2 px) {
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) {
            const uint l = llay.Load(int4(clamp(px + int2(i, j), int2(0), c2d_lim()), int(c.slot), 0));
            if ((l & 0x40008000u) == 0x40008000u) return l;
        }
    return 0;
}
// one strand from a to b at p: x its coverage (aa: a picture pixel in DS dots), y its shade (the side away from the light, up
// and to the left, greyer; eased as the strand turns, so it never flips)
float2 sling_strand(float2 p, float2 a, float2 b, float aa) {
    const float r = 0.95;
    const float2 d = b - a, q = p - a - d * saturate(dot(p - a, d) / max(dot(d, d), 1e-4));
    const float2 u = d / max(length(d), 1e-3), n = float2(-u.y, u.x);
    const float s = dot(q, n) / r * clamp(1.5 * dot(n, float2(0.35, 0.94)), -1.0, 1.0);
    return float2(saturate((r - length(q)) / aa + 0.5), 1.0 - 0.2 * smoothstep(0.1, 1.0, s));
}
float4 sling_art(float2 dp, float3 col) {   // (premultiplied)
    const float aa = max(length(float2(ddx(dp.x), ddy(dp.y))) * 0.7071, 1e-4);
    const float2 l = sling_strand(dp, float2(108.8, 34.2), c.sling.xz, aa), r = sling_strand(dp, float2(147.2, 34.2), c.sling.yz, aa);
    const float4 L = float4(col * l.y, 1) * l.x;
    return float4(col * r.y, 1) * r.x + L * (1 - r.x);
}

[shader("fragment")]
C2DOut c2d_layer_fs(float4 pos : SV_Position) {
    C2DOut o;
    o.lo = float4(0);
    o.hi = float4(0);
#ifdef C2D_FX
    o.em = float4(0);
    o.keep = float4(0);
#endif
    const float2 dp = c2d_clamp(c2d_uv2(pos) * float2(256, 192));
    const float2 p = dp + float2(kLX, 0);
    const int2 px = clamp(int2(floor(p)), int2(0), c2d_lim());
    const uint pix = lpix.Load(int3(px, 0));
    if ((pix & 0x4000) == 0) return o;   // (no art anywhere here: the base pass drew the DS's picture)
    const bool has3d = (pix & 0x1000) != 0;
    bool over3d;
    uint lay = 0;
    const bool sling = c.slot == 2 && c.sling.w > 0.0;
    if (c.slot < 8) {
        lay = llay.Load(int4(px, int(c.slot), 0));
        if (sling) lay = sling_lay(px);
        if ((lay & 0x40000000u) == 0 || ((lay >> 28) & 3) != c.prio) return o;
        if (c.slot == 0 && has3d) return o;   // (the 3D: quad_fs draws it, between the two pictures)
        // its rank against the 3D's (priority, sprites over BGs, lower BG first; the 3D is BG0)
        const uint rank = c.slot < 4 ? c.prio * 8 + 1 + c.slot : c.prio * 8;
        over3d = has3d && rank < ((llay.Load(int4(px, 0, 0)) >> 28) & 3) * 8 + 1;
    } else {
        over3d = has3d;   // (the whole-sprite replacements: over everything)
    }
    if (over3d != (c.side == 1)) return o;
    float4 t;
    if (sling) t = sling_art(dp, ds_rgb(lay));
    else if (!layer_art(lmap, c.slot, c2d_lim(), p, t)) {
        if ((lay & 0x8000) == 0) return o;   // (clear here, and no art)
        t = float4(ds_layer(c.slot, p, lay), 1);
    }
    if ((c.slot < 4 || c.slot == 8) && c.clip.w > 0.0) {   // Wanted!'s round window (its two curtains): the BG gone black
        // smooth round them, inside the DS's steps -- black as the layer outside them (BG2: cut, the backdrop showed white);
        // the poster's whole-sprite picture (slot 8) cut on the steps alone (its DS steps' dots round it; whatever else
        // that pass draws, further out, as it is)
        const float d = min(length(dp - c.clip.xz), length(dp - c.clip.yz)), aa = max(fwidth(d), 1e-4);
        const float k = saturate((c.clip.w - 1.0 - d) / aa + 0.5);
        if (c.slot < 4) t = t * k + float4(0, 0, 0, 1 - k);   // (opaque: the picture beneath, the DS's own, showed its steps)
        else if (d < c.clip.w + 3.0) t *= k;
    }
    bool pic = c.slot < 4 && (lay & 0xC0000000u) == 0xC0000000u && (c.flags & 8) != 0;
    for (uint k = 0; k < c.slot && pic; ++k) pic = (llay.Load(int4(px, int(k), 0)) & 0xC0000000u) != 0xC0000000u;
    if (pic) {
        // the picture layer's art (the first, as c2d_sky_fs and c2d_skyart_fs take it) on the title's dithered sky:
        // smoothed (c2d_skyart_fs's change to it; none where it is not the sky, or where the art has detail)
        const float4 f = skyart.SampleLevel(s_linear, p / c.size.xy, 0);
        t.rgb = max(t.rgb + f.rgb * t.a, 0.0);
    }   // (no other layer: a sprite or a picture over the sky -- Pinball's knobs, the title's logo -- is not the sky's
        // dither, and pulled to the sky's colour where close to it, it lost its edges)
    uint fx = (lay >> 16) & 0xFFF;
    if (fx != 0 && (c.flags & 16) != 0 && c.slot < 8) {
        // the see-through map: not faded (the game dims its touch screen; the map over the 3D stays as bright as its
        // art, as it always was), and over nothing but the backdrop (which shows nothing there) not blended -- that
        // blend is with the backdrop
        if (((fx >> 10) & 3) >= 2) fx = 0;
        bool over = false;
        const uint r = slot_rank(c.slot, lay);
        for (uint k = 0; k < 8 && !over; ++k) {
            if (k == c.slot) continue;
            const uint l = llay.Load(int4(px, int(k), 0));
            over = (l & 0x40008000u) == 0x40008000u && slot_rank(k, l) > r;
        }
        // (flags 32: over another picture, that a blend is with: a minigame's gap)
        if (!over && ((c.flags & 32) == 0 || ((fx >> 10) & 3) != 1)) fx = 0;
    }
#ifdef C2D_FX
    const Fx2Use fu = fx2_use(min(c.slot, 8u), px);   // (the effects: the art in its look, before the game's blend or fade)
    t = fx2_grade_pm(t, fu);
#endif
    const float4 a = layer_fx(t, fx);
    if (c.side == 1) o.hi = a; else o.lo = a;
#ifdef C2D_FX
    fx2_out(a, fu, o);
#endif
    return o;
}
