// The 2D composed layer by layer (lib/c2d_common.slang): the first pass -- clear where layers have hi-res art (the
// backdrop is quad_fs's, beneath lo: none on the see-through corner map); where none has, the DS's own picture as before
// (Smooth's filters): what lies behind the 3D there (lo) and the 2D's share over the 3D (hi).
#include "lib/c2d_common.slang"

// smooth1x (lib/twod_common.slang) over a margin's own pixels, those with hi-res art left out as the screen's are: the
// summary map it reads has the screen's columns alone, so the layer maps' says which (pix bit 14). The DS's digits fill
// their tiles to the edge where the art's outline stops short, and filtered in they drew a thin dark line half a DS
// pixel outside each of the counters drawn out there
float4 margin1x(float2 p, int lo, int hi, inout float3 back) {
    const float2 g = p - 0.5, f = frac(g);
    const int2 b = int2(floor(g));
    const float4 at = wpx.Load(int3(clamp(int(p.x), lo, hi), clamp(int(p.y), 0, 191), 0));
    back = at.rgb;
    bool any2d = false;
    for (int k = 0; k < 4 && !any2d; ++k)
        any2d = wpx.Load(int3(clamp(b.x + (k & 1), lo, hi), clamp(b.y + (k >> 1), 0, 191), 0)).a > 0.5;
    if (!any2d) return at;   // (only the 3D shows round here)
    const float2 w[4] = {f * (-0.5 + f * (1.0 - 0.5 * f)), 1.0 + f * f * (-2.5 + 1.5 * f),
                         f * (0.5 + f * (2.0 - 1.5 * f)), f * f * (-0.5 + 0.5 * f)};
    float3 fr = 0, bk = 0;
    float wf = 0, wb = 0;
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) {
            const int2 q = int2(clamp(b.x + i - 1, lo, hi), clamp(b.y + j - 1, 0, 191));
            if ((lpix.Load(int3(q.x < kLX ? q.x : q.x + 256, q.y, 0)) & 0x4000) != 0) continue;
            const float k = w[i].x * w[j].y;
            const float4 t = wpx.Load(int3(q, 0));
            if (t.a > 0.5) { fr += t.rgb * k; wf += k; } else { bk += t.rgb * k; wb += k; }
        }
    const bool hf = wf > 0.05, hb = wb > 0.05;
    if (!hf && !hb) return at;
    const float3 F = hf ? saturate(fr / wf) : float3(0), B = hb ? saturate(bk / wb) : F;
    back = B;
    return float4(hf ? F : B, hf ? (hb ? saturate(wf / (wf + wb)) : 1.0) : 0.0);
}

[shader("fragment")]
C2DOut c2d_base_fs(float4 pos : SV_Position) {
    C2DOut o;
    o.lo = float4(0);
    o.hi = float4(0);
#ifdef C2D_FX
    o.em = float4(0);
    o.keep = float4(0);
#endif
    const float2 dp = c2d_clamp(c2d_uv2(pos) * float2(256, 192)), uv2 = dp / float2(256, 192);
    const int2 px = clamp(int2(floor(dp)) + int2(kLX, 0), int2(0), c2d_lim());
    const uint pix = lpix.Load(int3(px, 0));
    const bool inside = dp.x >= 0.0 && dp.x < 256.0;
#ifdef C2D_FX
    const Fx2Use fu = fx2_use(9, px);   // (the effects: the DS's own picture's and the backdrop's look -- slot 9)
    if ((pix & 0x4000) != 0) {
        // (layers with art here: their passes, over the backdrop -- drawn here in its look, beneath them, where quad_fs
        //  would add it beneath them as it is; not on a see-through map, which has none)
        if ((c.flags & 16) == 0 && !fx2_none(fu)) {
            o.lo = layer_fx(float4(fx2_grade(ds_rgb(pix >> 16), fu), 1), pix & 0xFFF);
            fx2_out(o.lo, fu, o);
        }
        return o;
    }
#else
    if ((pix & 0x4000) != 0) return o;   // (layers with art here: their passes)
#endif
    // (the see-through corner map's backdrop: nothing drawn, as quad_fs shows it -- the DS's picture filtered here took
    // the map's edge, faded, into the row above it)
    if ((c.flags & 16) != 0 && inside &&
        (ld(zone, int3(uint2(clamp(dp, float2(0), float2(255, 191))), 0)).r & 0x80) != 0) return o;
    // none: the DS's picture here, its 2D (alpha: its share; 0 where the 3D is on top) over what lies behind the 3D
    float3 back;
    float4 s;
    if (inside) {
        s = screen2d(tex, uv2, c.opt.z, true, (c.flags & 4) != 0, map, big, zone, back);
        s.rgb = sky_fix(s.rgb, c2d_sky(dp + float2(kLX, 0)));   // (the pack lacks some of the sky's tiles: smoothed alike)
    } else {   // a margin's own pixels (a title menu's carried on, play's edge stretched)
        const float xm = dp.x < 0.0 ? dp.x + c.opt.w : dp.x - 256.0 + c.opt.w;
        s = wpx.Load(int3(int(clamp(xm, 0.0, 2.0 * c.opt.w - 1.0)), int(clamp(dp.y, 0.0, 191.0)), 0));
        back = s.rgb;
        if (c.opt.z > 2.5) {
            const int lo = xm < c.opt.w ? 0 : kLX, hi = (xm < c.opt.w ? kLX : 2 * kLX) - 1;
            s = margin1x(float2(xm, dp.y), lo, hi, back);
        }
    }
#ifdef C2D_FX
    back = fx2_grade(back, fu);
    s.rgb = fx2_grade(s.rgb, fu);
    fx2_out(float4(lerp(back, s.rgb, s.a), 1), fu, o);
#endif
    o.lo = float4(back, 1);
    o.hi = float4(s.rgb * s.a, s.a);
    return o;
}
