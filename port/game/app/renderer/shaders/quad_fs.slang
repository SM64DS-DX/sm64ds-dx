// The 2D screens and the composite: the DS's 2D over the high-res 3D, the margins of a wide screen, the stylus
// pointer, the menu panel. (Was compose.metal; quad_vs.slang draws the quad.) With the 2D tile packs, a screen's 2D is
// composed layer by layer first (c2d_*.slang: `lo` beneath the 3D, `hi` over it, premultiplied): here the 3D goes
// between them.
#include "../shader_types.h"   // the structs the C++ reads too (QuadParams, C2DParams)
import samplers;

struct VOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

ConstantBuffer<QuadParams> q : register(b0);
ConstantBuffer<C2DParams> cp : register(b2);   // the composed pictures' (q.tiles 1)
Texture2D<float4> tex : register(t0);
Texture2D<float4> hires : register(t1);
Texture2D<uint16_t4> tilemap : register(t2);   // (the summary: tiles2d's TileTex::map)
Texture2D<float4> under : register(t3);
Texture2D<float4> gpos : register(t5);
Texture2D<float4> big : register(t7);
Texture2D<uint16_t4> zone : register(t10);
Texture2D<float4> wpx : register(t13);
Texture2D<uint> wpix : register(t14);         // the margins' ntr::WideMargins::pix (bit 13: an edge column carried on)
Texture2D<float4> c2lo : register(t16);       // the composed 2D: beneath the 3D (premultiplied: the corner map's see-through)
Texture2D<float4> c2hi : register(t17);       // ... over it, premultiplied
Texture2D<uint> lpix : register(t18);         // TileRefs::pix, the layer maps' width -- or, q.tiles 65536, the DS's own 256 (bit 12 the 3D, 13 a margin's carried edge, 14 art, 31 no effect)
Texture2D<float4> c2halo : register(t19);     // (q.tiles 128) the 2D effects' bloom: the emissive buffer blurred, smaller
Texture2D<float4> c2keep : register(t20);     // ... and the keep mask (r), the composed pictures' size: no halo there;
                                              // (q.tiles 256) b: a drop shadow's caster (none on its own pixels)
Texture2D<float4> world_soft : register(t22); // (q.tiles 512) the 3D blurred, smaller (the 2D effects' world_* look)
Texture2D<float4> c2shade : register(t21);    // (q.tiles 256) the 2D effects' drop shadow: the keep mask's g blurred, offset
Texture2D<float4> c2glow : register(t23);     // (q.tiles 8192) the 2D drawn with the 3D, its bloom (Graphics -> 2D matches
                                              // the 3D; m2d_bright_kernel blurred): half the compose's size

#include "twod_common.slang"
#include "fx2d_common.slang"
#include "grade_common.slang"

// tall: x the 2D picture's share of the box's height (a 4:3 band at the top of a view taller than 4:3), else 1
// opt: x HDR (0 clamps to 1), y the 2D filter (0 sharp, 1 LCD, 2 CRT, 3 smooth), z output
// pixels per DS pixel, w the 2D image's share of the width (0.75 when the 3D is 16:9)
float3 screen_filter(float3 c, float2 uv) {
    if (q.opt.y < 0.5 || q.opt.y > 2.5 || q.opt.z < 2.0) return c;
    const float2 f = frac(uv * float2(256, 192));
    if (q.opt.y < 1.5) {                       // LCD: a fine dark grid between the pixels
        const float w = clamp(1.2 / q.opt.z, 0.04, 0.25);
        const float g = smoothstep(0.0, w, f.x) * smoothstep(0.0, w, 1 - f.x) * smoothstep(0.0, w, f.y) * smoothstep(0.0, w, 1 - f.y);
        return c * lerp(0.62, 1.04, g);
    }
    // CRT: scanlines, an aperture-grille tint, and a little glow to compensate
    const float scan = 0.62 + 0.38 * pow(sin(3.14159 * f.y), 1.4);
    const float col = frac(uv.x * 256 * 3);
    const float3 mask = col < 0.333 ? float3(1.08, 0.92, 0.92) : col < 0.666 ? float3(0.92, 1.08, 0.92) : float3(0.92, 0.92, 1.08);
    return c * scan * mask * 1.22;
}
// TileRefs::zone at a 2D image coordinate (0 past the DS's edges)
uint hud_zone(float2 u) {
    if (u.x < 0.0 || u.x >= 1.0) return 0;
    return ld(zone, int3(uint2(clamp(u * float2(256, 192), float2(0), float2(255, 191))), 0)).r;
}
// The high-res 3D under the 2D: where nothing was drawn (the clear colour) no light
// past white -- the bloom's faint spill there made a white backdrop brighter than the
// same white beyond the DS's edges and under the HUD (on an extended-range display, a
// seam at the 4:3 edges and odd patches where the counters were)
// how much of the window pixel at the DS point p (pixels) lies inside the rectangle r (left, top, right, bottom)
float box_cov(float2 p, float4 r) {
    const float w = 1.0 / max(q.opt.z, 1.0);   // (a window pixel, DS pixels)
    const float2 a = saturate((p - r.xy) / w + 0.5) * saturate((r.zw - p) / w + 0.5);
    return a.x * a.y;
}
// smooth value noise, 0-1 (the corner frost's uneven edge)
float vhash(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
float vnoise(float2 p) {
    const float2 i = floor(p), f = frac(p), u = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(vhash(i), vhash(i + float2(1, 0)), u.x), lerp(vhash(i + float2(0, 1)), vhash(i + float2(1, 1)), u.x), u.y);
}
// the 3D at uv; uv2 its DS point (x < -1: none -- the message box's frost left out)
float4 hi3d2(float2 uv, float2 uv2) {
    // (co-op's moving split line slides the 3D: what it bares at an edge is the picture mirrored there, not its last
    //  column smeared across)
    float4 c3 = hires.Sample(s_linear_mirror, uv);
    if ((q.tiles & 2560) == 2560 && q.boxfx.x > 0.0 && uv2.x > -1.0) {   // the message box's frost: the 3D through it blurred
        const float f = q.boxfx.x * box_cov(uv2 * float2(256.0, 192.0), q.box);
        if (f > 0.0) c3.rgb = lerp(c3.rgb, world_soft.SampleLevel(s_linear_mirror, uv, 0).rgb, f);
    }
    if ((q.tiles & 512) != 0) {   // the 2D effects' look on the 3D (the pause blur): blurred toward q.world.x, graded
        if (q.world.x > 0.0) c3.rgb = lerp(c3.rgb, world_soft.SampleLevel(s_linear_mirror, uv, 0).rgb, q.world.x);
        const float l = dot(c3.rgb, float3(0.2126, 0.7152, 0.0722));
        c3.rgb = max(lerp(float3(l), c3.rgb, q.world.y), float3(0.0)) * exp2(q.world.z);
        if (q.glow.w > 0.0) {   // a glow from its bright parts (the star glow): the blurred picture's, from q.glow.w up, tinted
            const float3 s = world_soft.SampleLevel(s_linear_mirror, uv, 0).rgb;
            c3.rgb += s * q.glow.rgb * smoothstep(q.glow.w, 1.0, dot(s, float3(0.2126, 0.7152, 0.0722)));
        }
        if (q.frost.w > 0.0) {   // a frost in its corners (the snow courses): softened and filtered cool there, faintly
            uint fw, fh;
            hires.GetDimensions(fw, fh);
            const float2 p = abs(uv - 0.5) * 2.0;   // (0 the middle, 1 an edge)
            const float2 a = float2(float(fw) / max(float(fh), 1.0), 1.0);
            // (its inner edge gently uneven: two octaves of smooth noise, the same on any picture size)
            const float n = 0.65 * vnoise(uv * a * 5.0) + 0.35 * vnoise(uv * a * 11.0 + 17.0);
            const float d = length(p);   // (1 at an edge's middle, 1.41 at a corner: the corners alone)
            const float m = q.frost.w * smoothstep(0.85, 1.38, d + (n - 0.5) * 0.24);
            if (m > 0.0) {
                const float3 s = world_soft.SampleLevel(s_linear_mirror, uv, 0).rgb;
                c3.rgb = lerp(c3.rgb, lerp(s, q.frost.rgb, 0.35), m);   // (a milky veil, as frosted glass)
            }
        }
        if (q.edge.w > 0.0) {   // a colour filter toward its edges (the hit flash): from ~40% of the way out, most at the corners
            const float v = smoothstep(0.4, 1.05, length((uv - 0.5) * 2.0) * 0.7071);
            c3.rgb *= lerp(float3(1.0), q.edge.rgb, q.edge.w * v);
        }
    }
    if (gpos.Sample(s_nearest_mirror, uv).w < 0.5) c3.rgb = min(c3.rgb, float3(1.0));
    return c3;
}
float4 hi3d(float2 uv) { return hi3d2(uv, float2(-2.0, -2.0)); }

// The minigames' window wipe (dWipe_c; q.wipe, q.tiles 1024) at the DS point p (pixels): 1 inside its shape -- the
// circle or the star its scanline tables cut (d_wipe.cpp's BuildCircleTable / BuildStarTable, in their own terms), its
// edge moved q.wipe.w inside the DS's stepped one (so everything inside it is what the DS shows inside)
float wipe_in(float2 p) {
    const float e = q.wipe.w;
    const float2 d = p - float2(128.0, 96.0);
    if (q.wipe.x > 1.5) return dot(d, d) < max(floor(q.wipe.y) - e, 0.0) * max(floor(q.wipe.y) - e, 0.0) ? 1.0 : 0.0;
    // the star: P its table's height measure at this line (0 its top point .. 1897984 its legs' ends), a row
    // 2^32 / wipeInterp of it; the half-width at each part (px, per row: +0x53 / 256, -0x160 / 256)
    const float dur = q.wipe.y * 4096.0;
    if (dur <= 0.0) return 0.0;
    const float R = dur / 4294967296.0;   // (rows a unit of P)
    const float P = 1048576.0 + (p.y - 96.0) / R;
    const float k = 21293.0 / 65536.0, m = 1.375;
    float hw, inner = -1.0;
    if (P < 0.0 || P >= 1897984.0) return 0.0;
    if (P < 724480.0) hw = k * P;
    else if (P < 1171968.0) hw = 997161.2 - m * (P - 724480.0);
    else if (P < 1449216.0) hw = 381865.2 + k * (P - 1171968.0);
    else { hw = 471944.2 + k * (P - 1449216.0); inner = m * (P - 1449216.0); }
    const float ax = abs(d.x);
    // (eroded: e in from each side and from its top and bottom, the slopes' own distance)
    const float row = 1.0 / R;   // (P a row)
    if ((P - e * row) < 0.0 || (P + e * row) >= 1897984.0) return 0.0;
    if (ax > hw * R - e * 1.06) return 0.0;
    if (inner >= 0.0 && ax < inner * R + e * 1.7) return 0.0;
    // the arms' flat top (P 724480): e below it where the arm reaches past the point's own sides
    if (P >= 724480.0 && P < 724480.0 + e * row && ax > k * 724480.0 * R - e) return 0.0;
    return 1.0;
}
// ... its coverage of the window pixel at p: 4 x 4 samples across it (q.opt.z window pixels a DS pixel)
float wipe_cov(float2 p) {
    const float s = 1.0 / max(q.opt.z, 1.0);
    float c = 0.0;
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) c += wipe_in(p + (float2(i, j) - 1.5) * 0.25 * s);
    return c / 16.0;
}

// The composed 2D (c2d_*) at the DS point uv2 (its x -43/256..299/256 with the margins): hi over the high-res 3D (c3,
// mode 3) over lo over the backdrop (with its own effect), then the master brightness. Premultiplied, alpha the 2D's:
// the corner map (q.tiles 4) has no backdrop, see-through, nor where only its backdrop shows on the DS.
float4 composed(float2 uv2, float4 c3) {
    // the picture's pixel for this point: where the compose put it (drawn in the same box: exactly its pixel)
    const float2 o = float2(cp.box.x + ((uv2.x - 0.5) * cp.opt.x + 0.5) * cp.box.z, cp.box.y + uv2.y * cp.opt.y * cp.box.w);
    const float2 tc = (o - cp.org.xy) / cp.org.z;   // (its texels)
    float4 lo, hi;
    if (cp.org.w > 2.5) {   // drawn small, 3 x 3 texels a window pixel: their average
        lo = 0;
        hi = 0;
        const int2 b = int2(floor(tc)) - 1;
        for (int k = 0; k < 9; ++k) {
            const int3 t = int3(clamp(b + int2(k % 3, k / 3), int2(0), int2(cp.size.zw) - 1), 0);
            lo += c2lo.Load(t);
            hi += c2hi.Load(t);
        }
        lo /= 9.0;
        hi /= 9.0;
    } else {   // one texel (2 x 2: the four, the point at their corner)
        lo = c2lo.SampleLevel(s_linear, tc / cp.size.zw, 0);
        hi = c2hi.SampleLevel(s_linear, tc / cp.size.zw, 0);
    }
    const int2 lp = clamp(int2(floor(uv2 * float2(256, 192))) + int2(int(cp.opt.w), 0), int2(0), int2(int(cp.size.x) - 1, 191));
    const uint pix = lpix.Load(int3(lp, 0));
    if ((pix & 0x4000) != 0) {   // layers with art here: over the backdrop
        if ((q.tiles & 4) == 0) lo += (1.0 - lo.a) * layer_fx(float4(ds_rgb(pix >> 16), 1), pix & 0xFFF);
    } else if ((q.tiles & 4) != 0 && uv2.x >= 0.0 && uv2.x < 1.0 &&
               (ld(zone, int3(uint2(clamp(uv2 * float2(256, 192), float2(0), float2(255, 191))), 0)).r & 0x80) != 0) {
        return float4(0);   // (the DS's own picture: the corner map's backdrop)
    }
    // the 3D between: where it is a layer, or where the DS's own picture is drawn (its 2D's share in hi)
    // (its fade where the windows leave the colour effect on: pix bit 31 off -- the message box's darkened rectangle)
    const float4 fx3 = (pix & 0x80000000u) != 0 ? float4(0.0, 0.0, q.fx.zw) : q.fx;
    if ((q.tiles & 4096) != 0) {   // the 2D drawn with the 3D in the level's grade, as the 3D is (Graphics -> 2D matches the 3D)
        if (hi.a > 1e-4) hi.rgb = level_graded(hi.rgb / hi.a, q.g2d[0], q.g2d[1], q.g2d[2]) * hi.a;
        if (lo.a > 1e-4) lo.rgb = level_graded(lo.rgb / lo.a, q.g2d[0], q.g2d[1], q.g2d[2]) * lo.a;
    }
    if (q.textured == 3 && ((pix & 0x1000) != 0 || (pix & 0x4000) == 0)) lo = float4(lerp(lo.rgb, apply_fx3d(c3.rgb, fx3), c3.a), 1);
    float4 r = hi + (1.0 - hi.a) * lo;
    if ((q.tiles & 8192) != 0)   // ... and its bloom, the 3D bloom's strength, over what is round it (faded with the picture below)
        r.rgb += c2glow.SampleLevel(s_linear, tc / cp.size.zw, 0).rgb * q.m2d.x * r.a;
    float wcov = 1.0;
    if ((q.tiles & 1024) != 0) {   // the minigames' window wipe drawn smooth: its shape at this size, the backdrop outside
        wcov = wipe_cov(uv2 * float2(256.0, 192.0));
        if (wcov < 1.0) r = lerp(float4(ds_rgb(uint(q.wipe.z)), 1.0), r, wcov);
    }
    if ((q.tiles & 2048) != 0 && q.boxfx.y > 0.0) {   // the message box's shadow: round it (its window moved, softened), not in it
        const float2 p = uv2 * float2(256.0, 192.0);
        const float2 d = abs(p - (q.boxsh.xy + q.boxsh.zw) * 0.5) - (q.boxsh.zw - q.boxsh.xy) * 0.5;
        const float dist = length(max(d, float2(0.0))) + min(max(d.x, d.y), 0.0);
        r.rgb *= 1.0 - q.boxfx.y * (1.0 - smoothstep(-0.5 * q.boxfx.z, q.boxfx.z, dist)) * (1.0 - box_cov(p, q.box));
    }
    if ((q.tiles & 256) != 0) {   // the 2D effects' drop shadow: what lies under it darkened, its caster itself not
        const float2 hu = tc / cp.size.zw;
        const float sh = saturate(c2shade.SampleLevel(s_linear, hu, 0).g);
        // (only inside a window wipe's smooth shape: its sprites, cut by the DS's stepped window, cast a sawtooth of
        // shadow onto the backdrop outside it -- the menu's star wipe)
        r.rgb *= 1.0 - sh * wcov * (1.0 - saturate(c2keep.SampleLevel(s_linear, hu, 0).b));
    }
    if ((q.tiles & 128) != 0 && r.a > 1e-4) {
        // the 2D effects' bloom (core/scene/fx2d.h): its halo added in linear light after the master brightness, faded
        // with it (a fade to black or white takes the light with the picture, as smoothly), and no past white
        const float2 hu = tc / cp.size.zw;
        float3 h = c2halo.SampleLevel(s_linear, hu, 0).rgb * (1.0 - c2keep.SampleLevel(s_linear, hu, 0).r) * wcov;
        if (q.fx.z == 1 || q.fx.z == 2) h *= pow(saturate(1.0 - q.fx.w), 2.2);
        r.rgb = min(fx2_srgb(fx2_lin(apply_master(r.rgb / r.a, q.fx)) + h), float3(1.0)) * r.a;
    } else if (r.a > 1e-4) r.rgb = apply_master(r.rgb / r.a, q.fx) * r.a;
    return r;
}

// A screen with no art composed (q.tiles 65536, while the 3D has a fade): the 3D's effect at uv2 -- its fade only where
// the windows leave it on (TileRefs::pix bit 31 off, the margins' own past the DS's edges), as composed() does: a
// message's box dimmed, not the whole picture
float4 fade_at(float2 uv2) {
    if ((q.tiles & 65536) == 0) return q.fx;
    const int y = clamp(int(uv2.y * 192.0), 0, 191);
    uint pix;
    if ((q.tiles & 32) != 0 && (uv2.x < 0.0 || uv2.x > 1.0)) {
        const int m = int(q.m2d.y);
        pix = wpix.Load(int3(uv2.x < 0.0 ? clamp(int(floor(uv2.x * 256.0)) + m, 0, m - 1) : clamp(int((uv2.x - 1.0) * 256.0) + m, m, 2 * m - 1), y, 0));
    } else pix = lpix.Load(int3(clamp(int(floor(uv2.x * 256.0)), 0, 255), y, 0));
    return (pix & 0x80000000u) != 0 ? float4(0.0, 0.0, q.fx.zw) : q.fx;
}

float4 quad_fs_body(VOut i) {
    // the 2D image's coordinates: the middle of a widescreen 3D screen (the HUD's counters out at
    // its edges are in the 2D itself: ntr::ppu_hud_shift, the margins drawn by quad_fs)
    // (tall.y: the band's top, a share of the quad -- co-op's moving line above and below; else 0, exact)
    const float2 uv2 = float2((i.uv.x - 0.5) / q.opt.w + 0.5, (i.uv.y - q.tall.y) / q.tall.x);
    const bool inside = uv2.x >= 0.0 && uv2.x <= 1.0 && uv2.y <= 1.0 && uv2.y >= 0.0;
    if ((q.tiles & 1) != 0 && inside) {   // the composed 2D (the corner map: see-through where only its backdrop is)
        const float4 c3 = q.textured == 3 ? hi3d2(i.uv - q.tall.zw, uv2) : float4(0);
        const float4 r = composed(uv2, c3);
        if ((q.tiles & 131072) != 0) {   // (premultiplied, what only adds light too: a minigame's gap, mg_gap.mm)
            if (max(max(r.r, r.g), max(r.b, r.a)) <= 0.002) discard;
            return r;
        }
        if (r.a <= 0.002) discard;
        return float4(r.rgb / r.a, r.a);
    }
    if (q.textured == 3 && !inside) {          // beyond the DS's edges: the 3D over the nearest backdrop
        const float4 c3 = hi3d(i.uv - q.tall.zw);
        // (tiles 16384: past the DS's edges is outside a message box's window -- above and below -- so not dimmed with it)
        // (to the sides, past the margins of a view wider than 16:9: as the row's outermost column, which the windows may
        //  leave out of the fade -- pix bit 31, as composed() -- or a message box left dark bands either side of 16:9)
        bool nofade = (q.tiles & 16384) != 0;
        if (!nofade && (q.tiles & 1) != 0 && uv2.y >= 0.0 && uv2.y <= 1.0) {
            const int m = (q.tiles & 64) != 0 ? 0 : int(cp.opt.w);
            nofade = (lpix.Load(int3(uv2.x < 0.0 ? m : int(cp.size.x) - 1 - m, clamp(int(uv2.y * 192.0), 0, 191), 0)) & 0x80000000u) != 0;
        }
        // (below or above it, in a tall view -- side by side: as the row nearest, or a message left its half's foot dark)
        if (!nofade && (q.tiles & 1) != 0 && (uv2.y > 1.0 || uv2.y < 0.0)) {
            const int m = (q.tiles & 64) != 0 ? 0 : int(cp.opt.w);
            nofade = (lpix.Load(int3(m + int(clamp(uv2.x, 0.0, 1.0) * (int(cp.size.x) - 1 - 2 * m)), uv2.y < 0.0 ? 0 : 191, 0)) & 0x80000000u) != 0;
        }
        const float4 fxo = nofade ? float4(0.0, 0.0, q.fx.zw) : fade_at(uv2);
        if (uv2.y > 1.0 || uv2.y < 0.0) return float4(apply_fx(c3.rgb, fxo) * c3.a, 1);   // below (or above) a tall view's 2D band: the 3D alone
        const float2 eu = float2(clamp(uv2.x, 0.002, 0.998), uv2.y);
        float4 edge = tex.Sample(s_nearest, eu);
        // a sprite at the edge (the lives counter sliding off it) stays inside
        // the DS's screen, as the DS clips it: what lies beneath it carries
        // on, not the sprite's edge column smeared sideways (zone bit 4)
        if ((q.tiles & 8) != 0 && (hud_zone(eu) & 0x1F) != 0)
            edge = under.Load(int3(uint2(clamp(eu * float2(256, 192), float2(0), float2(255, 191))), 0));
        if (edge.a > 0.5) return float4(edge.rgb, 1);   // the 2D is in front at the edge: it carries on
        // the 3D over it -- where nothing is drawn, its clear colour as inside the DS's edges (an
        // opaque clear colour hides the backdrop there too: the penguin slide's black void, not the
        // lime backdrop the DS never shows)
        return float4(lerp(edge.rgb, apply_fx(c3.rgb, fxo), c3.a), 1);
    }
    if (q.textured == 3) {   // the 3D screen: high-res 3D where the 2D image is marked (alpha 0)
        float3 back;
        const float4 s = screen2d(tex, uv2, q.opt.y, false, (q.tiles & 8) != 0, tilemap, big, zone, back);
        if (s.a > 0.999) return float4(screen_filter(s.rgb, uv2), 1);
        const float4 c3 = hi3d(i.uv - q.tall.zw);
        const float3 under3 = lerp(back, apply_fx(c3.rgb, fade_at(uv2)), c3.a);   // (the 2D's smooth edge over the 3D)
        return float4(lerp(under3, screen_filter(s.rgb, uv2), s.a), 1);
    }
    if (q.textured == 2) {   // the stylus pointer: a soft ring with a faint centre
        const float d = length(i.uv - 0.5) * 2;
        const float edge = 1 - smoothstep(0.82, 1.0, d);
        const float ring = smoothstep(0.52, 0.72, d) * edge;
        const float a = max(ring, 0.22 * edge);
        return float4(q.color.rgb, q.color.a * a);
    }
    if (q.textured == 4) {   // the menu panel: premultiplied, filtered
        const float4 m = tex.Sample(s_linear, i.uv);
        if ((q.tiles & 65536) != 0) return float4(min(m.rgb, float3(1.0)), m.a);   // (the 3D between a minigame's screens: mg_gap.mm)
        float4 o = float4(m.a > 0 ? m.rgb / m.a : m.rgb, m.a) * q.color;
        // (q.tiles 1024: the minigame cursor's halo under a window wipe -- only inside its shape, as what it is round;
        //  q.box its screen's place: x, y, a DS pixel's window pixels; ui.mm drawPointer)
        if ((q.tiles & 1024) != 0) o.a *= wipe_cov((q.rect.xy + i.uv * q.rect.zw - q.box.xy) / q.box.z);
        return o;
    }
    if (q.textured != 0) {
        float3 back;
        const float4 s = screen2d(tex, uv2, q.opt.y, false, (q.tiles & 8) != 0, tilemap, big, zone, back);
        return float4(screen_filter(lerp(back, s.rgb, saturate(s.a)), uv2), 1) * q.color;
    }
    return q.color;
}
// A widescreen title menu's or play's margins (q.tiles 32): the game's own 2D carried on past the DS's edges
// (ntr::WideMargins, columns 0..m-1 the left, m.. the right) -- with the tile packs (q.tiles 64) composed with
// the screen's, else its own pixels; the wide 3D over them where the game marked the 3D on top
#define kWideM q.m2d.y
// the margin's colour at uv2 (one row of it): composed with the screen's layers, else its own pixels
float3 margin_row(float2 uv2, float4 c3) {
    if ((q.tiles & 65) == 65) {
        const float4 r = composed(uv2, c3);
        return r.a > 1e-4 ? r.rgb / r.a : r.rgb;
    }
    float xm = uv2.x < 0.0 ? uv2.x * 256.0 + kWideM : (uv2.x - 1.0) * 256.0 + kWideM;
    xm = uv2.x < 0.0 ? clamp(xm, 0.0, kWideM - 0.001) : clamp(xm, kWideM, 2.0 * kWideM - 0.001);
    const float yr = uv2.y * 192.0;
    const uint2 mp = uint2(uint(xm), uint(clamp(yr, 0.0, 191.0)));
    float4 s = wpx.Load(int3(mp, 0));   // (the margins come without the master brightness: done here, smoothly)
    float3 back = s.rgb;
    if (q.opt.y > 2.5) {   // Smooth: smooth between the margin's pixels (smooth1x), over the 3D
        const int lo = xm < kWideM ? 0 : int(kWideM), hi = xm < kWideM ? int(kWideM) - 1 : int(2.0 * kWideM) - 1;
        s = smooth1x(wpx, tilemap, false, float2(xm, yr), lo, hi, back);
    }
    float3 o = s.rgb;
    if (q.textured == 3 && s.a < 0.999) o = lerp(lerp(back, apply_fx3d(c3.rgb, fade_at(uv2)), c3.a), s.rgb, s.a);
    return apply_master(o, q.fx);
}
// whether the margin's row ry (DS rows) at uv2's column is an edge column carried on (ntr::WideMargins::pix bit 13)
bool margin_carried(float2 uv2, float ry) {
    if (ry < 0.0 || ry >= 192.0) return false;
    const float xm = uv2.x < 0.0 ? uv2.x * 256.0 + kWideM : (uv2.x - 1.0) * 256.0 + kWideM;
    const int mx = uv2.x < 0.0 ? clamp(int(xm), 0, int(kWideM) - 1) : clamp(int(xm), int(kWideM), int(2.0 * kWideM) - 1);
    return (wpix.Load(int3(mx, int(ry), 0)) & 0x2000u) != 0;
}
// A widescreen title menu's or play's margins (q.tiles 32): the game's own 2D carried on past the DS's edges
// (ntr::WideMargins, columns 0..m-1 the left, m.. the right) -- with the tile packs (q.tiles 64) composed with
// the screen's, else its own pixels; the wide 3D over them where the game marked the 3D on top. An edge column carried
// on (the title's sky) is smoothed down the margin, as a gradient reads, not a stripe per row of the DS's dither --
// over rows carried on alike, whatever the filter
float4 margin_2d(VOut i, float2 uv2) {
    const float4 c3 = q.textured == 3 ? hi3d(i.uv - q.tall.zw) : float4(0);
    float3 r = margin_row(uv2, c3);
    const float yr = uv2.y * 192.0;
    if (margin_carried(uv2, yr)) {
        float3 acc = r;
        float n = 1;
        for (int k = -6; k <= 6; ++k) {
            if (k == 0) continue;
            const float ry = yr + float(k);
            if (!margin_carried(uv2, ry)) continue;
            acc += margin_row(float2(uv2.x, ry / 192.0), c3);
            n += 1;
        }
        r = acc / n;
    }
    return float4(r, 1);
}

// A see-through picture's own pixels where it has no hi-res art (co-op's counters without the pack; tiles 32768), smooth
// as a counter at the widescreen edge is (smooth1x's bicubic): its pixels alone, their share of the point as alpha
float4 keyed_smooth(float2 p) {
    const float2 g = p - 0.5, f = frac(g);
    const int2 b = int2(floor(g));
    const float2 w[4] = {f * (-0.5 + f * (1.0 - 0.5 * f)), 1.0 + f * f * (-2.5 + 1.5 * f),
                         f * (0.5 + f * (2.0 - 1.5 * f)), f * f * (-0.5 + 0.5 * f)};
    float3 c = 0;
    float a = 0;
    for (int j = 0; j < 4; ++j)
        for (int k = 0; k < 4; ++k) {
            const int3 at = int3(clamp(b + int2(k - 1, j - 1), int2(0), int2(255, 191)), 0);
            if ((ld(zone, at).r & 0x80) != 0) continue;
            const float s = w[k].x * w[j].y;
            c += tex.Load(at).rgb * s;
            a += s;
        }
    return a > 0.02 ? float4(saturate(c / a), saturate(a)) : float4(0);
}

[shader("fragment")]
float4 quad_fs(VOut i) : SV_Target {
    if ((q.tiles & 32768) != 0) {
        float4 k = keyed_smooth(i.uv * float2(256, 192));
        k.a *= q.color.a;
        return k;
    }
    if ((q.tiles & 32) != 0) {   // widescreen margins of their own (a title menu's, play's): past the DS's edges
        const float2 uw = float2((i.uv.x - 0.5) / q.opt.w + 0.5, (i.uv.y - q.tall.y) / q.tall.x);
        // (only the margins' own columns: a view wider than 16:9 -- above and below -- has the 3D alone past them, as a
        //  tall view's below its band; quad_fs_body)
        if ((uw.x < 0.0 || uw.x > 1.0) && uw.x >= -kWideM / 256.0 && uw.x <= 1.0 + kWideM / 256.0 && uw.y >= 0.0 && uw.y <= 1.0) {
            float4 m = margin_2d(i, uw);
            if (q.opt.x < 0.5) m.rgb = saturate(m.rgb);
            m.a = q.color.a;
            return m;
        }
    }
    float4 c = quad_fs_body(i);
    if (q.opt.x < 0.5) c.rgb = saturate(c.rgb);   // SDR: no light past white
    if ((q.tiles & 4) != 0) {   // the corner map: see-through where only its backdrop is, soft at the frame
        if ((q.tiles & 1) == 0 && (ld(zone, int3(uint2(clamp(i.uv * float2(256, 192), float2(0), float2(255, 191))), 0)).r & 0x80) != 0) c.a = 0;
        const float e = min(min(i.uv.x, 1 - i.uv.x), min(i.uv.y, 1 - i.uv.y));
        c.a *= q.color.a * ((q.tiles & 16) != 0 ? 1.0 : smoothstep(0.0, 0.04, e));
        if ((q.tiles & 131073) == 131072) c.rgb *= c.a;
    } else if (q.textured == 1 || q.textured == 3) {
        c.a = q.color.a;   // a screen: see-through as its quad says
    }
    return c;
}
