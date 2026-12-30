// The 2D's shared code (#included after `import samplers;`; with TWOD_TILES defined, after the includer declares its
// textures `atlas`, `patlas`, `paltex`, `objt`, `atlas8` and the constant buffer `aff`): the upscaled tiles' sampling, Smooth's filters for the DS's own pixels, the effects.
// quad_fs.slang (the screens' final quads) and the 2D's compose passes (c2d_*.slang) use it.

uint2 tdims(Texture2D<uint16_t4> t) { uint w, h; t.GetDimensions(w, h); return uint2(w, h); }
uint2 tdims(Texture2D<float4> t) { uint w, h; t.GetDimensions(w, h); return uint2(w, h); }
// a map's texel: the maps are 16-bit (Metal's texture2d<ushort>; 32-bit reads of them were slower)
[ForceInline] uint4 ld(Texture2D<uint16_t4> t, int3 p) { return uint4(t.Load(p)); }
[ForceInline] uint4 lda(Texture2DArray<uint16_t4> t, int2 p, uint slice) { return uint4(t.Load(int4(p, int(slice), 0))); }

// Smooth, the 4x image (scale4x_kernel) filtered between its pixels as the Mac scales a picture -- the art the pack
// lacks smooth at any size, not the 4x image's own pixels magnified again into blocks (never the DS's rough
// scaling). Only like with like: the taps of pixels with hi-res art are left out (their DS colours must not spill
// round the new art), and the 2D's own pixels (alpha 1) apart from the ones the 3D shows through (alpha 0).
// .a: the 2D's share at this point; back: the colour behind the 3D there (the DS's backdrop)
float4 smooth4x(Texture2D<float4> big, Texture2D<uint16_t4> map, bool tiles, float2 uv, inout float3 back) {
    const float2 g = uv * float2(1024, 768) - 0.5, f = frac(g);
    const int2 b = int2(floor(g));
    float3 fr = 0, bk = 0;
    float wf = 0, wb = 0;
    for (int k = 0; k < 4; ++k) {
        const int2 o = int2(k & 1, k >> 1);
        const uint2 p = uint2(clamp(b + o, int2(0), int2(1023, 767)));
        if (tiles && (ld(map, int3(p / 4, 0)).z & 0x200) != 0) continue;
        const float w = (o.x != 0 ? f.x : 1 - f.x) * (o.y != 0 ? f.y : 1 - f.y);
        const float4 c = big.Load(int3(p, 0));
        if (c.a > 0.5) { fr += c.rgb * w; wf += w; } else { bk += c.rgb * w; wb += w; }
    }
    if (wf + wb < 1e-4) {
        const float4 c = big.Load(int3(uint2(clamp(uv * float2(1024, 768), float2(0), float2(1023, 767))), 0));
        back = c.rgb;
        return c;
    }
    back = wb > 0 ? bk / wb : fr / wf;
    return float4(wf > 0 ? fr / wf : back, wf / (wf + wb));
}
// The same for 2D pixels the 4x image keeps as they are (the HUD's counters drawn out at the widescreen edges, and
// the margins themselves): a bicubic (Catmull-Rom) between the pixels of one area -- p in its pixels, lo/hi its
// first and last column -- like with like as above (map: tiles, the pixels with art left out)
float4 smooth1x(Texture2D<float4> t, Texture2D<uint16_t4> map, bool tiles, float2 p, int lo, int hi, inout float3 back) {
    const float2 g = p - 0.5, f = frac(g);
    const int2 b = int2(floor(g));
    {   // (only the 3D shows round here -- most of a margin in play: its pixel as it is, 16 reads saved)
        bool any2d = false;
        for (int k = 0; k < 4 && !any2d; ++k) any2d = t.Load(int3(uint2(clamp(b + int2(k & 1, k >> 1), int2(lo, 0), int2(hi, 191))), 0)).a > 0.5;
        if (!any2d) { const float4 c = t.Load(int3(uint2(clamp(int2(p), int2(lo, 0), int2(hi, 191))), 0)); back = c.rgb; return c; }
    }
    const float2 w[4] = {f * (-0.5 + f * (1.0 - 0.5 * f)), 1.0 + f * f * (-2.5 + 1.5 * f),
                         f * (0.5 + f * (2.0 - 1.5 * f)), f * f * (-0.5 + 0.5 * f)};
    float3 fr = 0, bk = 0;
    float wf = 0, wb = 0, af = 0, ab = 0;   // (signed weights, and their sizes: a group with next to no say is left out)
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) {
            const uint2 qq = uint2(clamp(b + int2(i - 1, j - 1), int2(lo, 0), int2(hi, 191)));
            if (tiles && (ld(map, int3(qq, 0)).z & 0x200) != 0) continue;
            const float k = w[i].x * w[j].y;
            const float4 c = t.Load(int3(qq, 0));
            if (c.a > 0.5) { fr += c.rgb * k; wf += k; af += abs(k); } else { bk += c.rgb * k; wb += k; ab += abs(k); }
        }
    const bool hf = wf > 0.05, hb = wb > 0.05;
    if (!hf && !hb) {
        const float4 c = t.Load(int3(uint2(clamp(int2(p), int2(lo, 0), int2(hi, 191))), 0));
        back = c.rgb;
        return c;
    }
    const float3 F = hf ? saturate(fr / wf) : float3(0), B = hb ? saturate(bk / wb) : F;
    back = B;
    return float4(hf ? F : B, hf ? (hb ? saturate(wf / (wf + wb)) : 1.0) : 0.0);
}
// The DS's own 2D picture at uv: Sharp (filter 0), LCD, CRT its pixels; Smooth (3) filtered (smooth4x), and 256-colour
// art the pack lacks smoothly. tiles: the summary map holds which pixels have hi-res art (left out); hud: zone bit 0
// marks a HUD counter drawn out at the widescreen edge (its part inside wasn't smoothed 4x: smooth1x)
float4 screen2d(Texture2D<float4> t, float2 uv, float filt, bool tiles, bool hud, Texture2D<uint16_t4> map, Texture2D<float4> big,
                Texture2D<uint16_t4> zone, inout float3 back) {
    if (!(filt > 2.5)) { const float4 c = t.Load(int3(uint2(clamp(uv * float2(256, 192), float2(0), float2(255, 191))), 0)); back = c.rgb; return c; }
    if (hud) {
        const uint2 zp = uint2(clamp(uv * float2(256, 192), float2(0), float2(255, 191)));
        if ((ld(zone, int3(zp, 0)).r & 0x1) != 0) return smooth1x(t, map, tiles, uv * float2(256, 192), 0, 255, back);
    }
    // 256-colour art the pack lacks (maps, painted backdrops) is shaded and dithered, which Scale4x turns to worms:
    // filter it smoothly instead
    if (tiles) {
        const float2 dp = uv * float2(256, 192);
        const uint m = ld(map, int3(uint2(clamp(dp, float2(0), float2(255, 191))), 0)).z;
        if ((m & 0x900) == 0x900) {
            // bilinear between the texel centres, but only among pixels of the same art
            const float2 g = dp - 0.5, f = frac(g);
            const int2 b = int2(floor(g));
            float4 acc = 0;
            float wsum = 0;
            for (int k = 0; k < 4; ++k) {
                const int2 o = int2(k & 1, k >> 1);
                const uint2 pp = uint2(clamp(b + o, int2(0), int2(255, 191)));
                if ((ld(map, int3(pp, 0)).z & 0x900) != 0x900) continue;
                const float w = (o.x != 0 ? f.x : 1 - f.x) * (o.y != 0 ? f.y : 1 - f.y);
                acc += t.Load(int3(pp, 0)) * w;
                wsum += w;
            }
            if (wsum > 0.001) { back = acc.rgb / wsum; return acc / wsum; }
        }
    }
    return smooth4x(big, map, tiles, uv, back);
}
// fx: x = the 3D layer's effect (2 brighten, 3 darken), y = its EVY (0..1),
//     z = master brightness mode (1 up, 2 down), w = its factor (0..1)
float3 apply_fx3d(float3 c, float4 fx) {
    if (fx.x == 2) c = c + (1 - c) * fx.y;
    else if (fx.x == 3) c = c - c * fx.y;
    return c;
}
float3 apply_master(float3 c, float4 fx) {
    if (fx.z == 1) c = c + (1 - c) * fx.w;
    else if (fx.z == 2) c = c - c * fx.w;
    return c;
}
float3 apply_fx(float3 c, float4 fx) { return apply_master(apply_fx3d(c, fx), fx); }
// a DS colour (BGR555) as the DS's 8-bit one
float3 ds_rgb(uint c) {
    const float3 v = float3(c & 31, (c >> 5) & 31, (c >> 10) & 31);
    return (v * 8 + floor(v / 4)) / 255;
}

#ifdef TWOD_TILES   // (the includer declares atlas, patlas, paltex and aff)
// A 32x32 atlas cell at p (its own pixels), bicubic (Catmull-Rom, nine bilinear taps) and kept inside the cell: the
// 4x art is often magnified again (a big window shows a DS pixel 8-10 wide), where bilinear goes soft.
// Premultiplied; the overshoot at hard edges is clamped away. n: the cell's size (32; 64 an 8x cell, art8)
[ForceInline] float4 cell_sample(Texture2D<float4> at, float2 origin, float2 p, float n = 32) {
    const uint2 ad = tdims(at);
    const float2 inv = 1.0 / float2(ad.x, ad.y);
    const float2 sp = clamp(p, float2(0.5), float2(n - 0.5)) - 0.5;
    const float2 tc = floor(sp) + 0.5, f = sp - floor(sp);
    const float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    const float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f);
    const float2 w12 = w1 + w2;
    const float2 t0 = clamp(tc - 1.0, float2(0.5), float2(n - 0.5)), t3 = clamp(tc + 2.0, float2(0.5), float2(n - 0.5));
    const float2 t12 = clamp(tc + w2 / w12, float2(0.5), float2(n - 0.5));
    float4 c = 0;
    const float2 xs[3] = {t0, t12, t3}, ws[3] = {w0, w12, w3};
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i)
            c += at.SampleLevel(s_linear, (origin + float2(xs[i].x, xs[j].y)) * inv, 0) * (ws[i].x * ws[j].y);
    c.a = saturate(c.a);
    c.rgb = clamp(c.rgb, float3(0), float3(c.a));
    return c;
}
// The palette-indexed pack (ui_tiles_4x_pal, texture_tools/PALETTE_PACK_SPEC.md): a texel is (index A, index B,
// blend t, coverage); its colour comes from the palette the game draws the tile with this frame (paltex: one row per
// palette, BGR555). Each texel is fetched as is and resolved, and the colours are filtered after -- never the indices.
[ForceInline] float3 pal_rgb(uint row, uint i) { return ds_rgb(ld(paltex, int3(uint2(i & 255, row), 0)).r); }
[ForceInline] float4 pal_texel(uint2 origin, int2 p, uint row, bool idx) {
    const float4 e = patlas.Load(int3(origin + uint2(clamp(p, int2(0), int2(31))), 0));
    float3 c = e.rgb;   // a plain-RGBA tile of the same pack: straight alpha
    if (idx) {
        const uint3 ab = uint3(e.rgb * 255 + 0.5);
        c = lerp(pal_rgb(row, ab.x), pal_rgb(row, ab.y), ab.z / 255.0);
    }
    return float4(c * e.a, e.a);
}
// As cell_sample, Catmull-Rom over the cell's own texels, from 16 resolved taps
[ForceInline] float4 pal_cell_sample(uint2 origin, float2 p, uint row, bool idx) {
    const float2 sp = clamp(p, float2(0.5), float2(31.5)) - 0.5;
    const int2 b = int2(floor(sp));
    const float2 f = sp - floor(sp);
    const float2 w[4] = {f * (-0.5 + f * (1.0 - 0.5 * f)), 1.0 + f * f * (-2.5 + 1.5 * f),
                         f * (0.5 + f * (2.0 - 1.5 * f)), f * f * (-0.5 + 0.5 * f)};
    float4 c = 0;
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i)
            c += pal_texel(origin, b + int2(i - 1, j - 1), row, idx) * (w[i].x * w[j].y);
    c.a = saturate(c.a);
    c.rgb = clamp(c.rgb, float3(0), float3(c.a));
    return c;
}
// A cell's place in its atlas from a layer map's texel: x bits 5-10 its x within its page's column, bits 0-4 the column
// (pages of 2048: eight down a column, then the next -- core/pack/pack.h atlas_map_x); y its atlas y
uint2 atlas_origin(uint mx, uint my) { return uint2((mx & 0x7E0) | ((mx & 0x1F) << 11), my & 0x3FFF); }
// A layer map's texel (tiles2d's packing): x atlas x (atlas_origin) | palette row bits 0-4 << 11; y atlas y | source << 14 (0 the
// colour pack, 1 the palette pack's plain tiles, 2 its indexed tiles; 3 a turned sprite drawn whole, x its OAM entry:
// obj_art); z the TileRefs bits (0x200: art here) | the
// palette's number (low 4 bits) << 12; w affine layer | row bits 5-6 << 6 | fraction << 8 | row bits 7-10 << 12
uint map_row(uint4 m) { return (m.x >> 11) | (((m.w >> 6) & 3) << 5) | (((m.w >> 12) & 15) << 7); }
// a tile with its art at 8x (tiles2d's kScoped8: ui_scoped.json's png8): source 0 with the palette row all ones (the
// colour pack has no palette row), x and y its 64-texel cell in atlas8
bool art8(uint4 m) { return (m.y >> 14) == 0 && map_row(m) == 0x7FF; }
uint2 art8_origin(uint4 m) { return uint2(m.x & 0x7FF, m.y & 0x3FFF) * 64; }
// one 4x texel q (0-31) of the tile a map texel e names, from its own art: an 8x tile's 2 x 2 texels there, averaged
float4 art_tap(uint4 e, int2 q) {
    if (art8(e)) return atlas8.SampleLevel(s_linear, (float2(art8_origin(e)) + float2(q * 2) + 1.0) / float2(tdims(atlas8)), 0);
    const uint src = e.y >> 14;
    const uint2 origin = atlas_origin(e.x, e.y);
    return src == 0 ? atlas.Load(int3(int2(origin) + q, 0)) : pal_texel(origin, q, map_row(e), src == 2);
}
// an affine layer's point in its tile's texels (0-8): f its place from the corner of the pixel whose map texel is m
float2 affine_at(uint4 m, float2 f) {
    const float4 a = aff.v[m.w & 0x3F];
    float2 d = float2(dot(a.xy, f), dot(a.zw, f));
    if ((m.z & 0x40) != 0) d.x = -d.x;
    if ((m.z & 0x80) != 0) d.y = -d.y;
    return float2(m.z & 7, (m.z >> 3) & 7) + (float2((m.w >> 8) & 3, (m.w >> 10) & 3) + 0.5) / 4 + d;
}
// A turned (affine) sprite drawn whole (tiles2d's obj_px, its row n the OAM entry's): the point p of the layer maps
// through its matrix into its picture, as the DS's own sums do, and its 4x art there -- Catmull-Rom over the picture's
// own texels across its tiles (each tap from its own tile's cell), clear past the picture's edges and in its tiles with
// no colour: its edges the art's own, not where the DS's samples hit its texels. Premultiplied.
int obj_s16(uint v) { return int(v << 16) >> 16; }
// A picture the game draws turned or scaled as several pieces (a card, a button: HiresPresent::obj_group; the row's
// columns 2-3 -- the point it turns about, the piece's corner in it, flips; its first OAM entry and how many): composed,
// then turned -- the point p of the layer maps through the picture's matrix into the picture, and each of the 4x taps
// there is its pieces laid over each other in the DS's order (the lower OAM entry in front), each from its own art at
// its own place in the picture (whole DS pixels, as the game lays them out, never the DS's rounding of a scaled piece's
// place). Catmull-Rom over the composed taps, so no seam where two pieces meet and none where one lies over another.
// Premultiplied.
float4 obj_piece_tap(uint k, int2 a) {
    const uint4 h1 = ld(objt, int3(1, int(k), 0)), h2 = ld(objt, int3(2, int(k), 0));
    const int2 sz = int2(h1.z, h1.w) * 4;
    int2 u = a - int2(int(h2.z << 22) >> 22, int(h2.w << 22) >> 22) * 4;
    if ((h2.z & 0x400) != 0) u.x = sz.x - 1 - u.x;
    if ((h2.z & 0x800) != 0) u.y = sz.y - 1 - u.y;
    if (any(u < int2(0)) || any(u >= sz)) return float4(0);
    const int2 t = u >> 5;
    const uint4 e = ld(objt, int3(4 + t.y * (sz.x >> 5) + t.x, int(k), 0));
    if ((e.z & 0x200) == 0) return float4(0);
    return art_tap(e, u & 31);
}
float4 obj_group_art(uint n, float2 p) {
    const uint4 h0 = ld(objt, int3(0, int(n), 0)), h2 = ld(objt, int3(2, int(n), 0)), h3 = ld(objt, int3(3, int(n), 0));
    float4 mx = float4(obj_s16(h0.x), obj_s16(h0.y), obj_s16(h0.z), obj_s16(h0.w)) / 256.0;
    if ((h2.z & 0x400) != 0) mx.xy = -mx.xy;   // (the picture's own matrix: this piece's flips taken off it)
    if ((h2.z & 0x800) != 0) mx.zw = -mx.zw;
    const float2 d = p - float2(obj_s16(h2.x), obj_s16(h2.y));
    const float2 sp = float2(dot(mx.xy, d), dot(mx.zw, d)) * 4.0 - 0.5;
    const int2 b = int2(floor(sp));
    const float2 f = sp - floor(sp);
    const float2 w[4] = {f * (-0.5 + f * (1.0 - 0.5 * f)), 1.0 + f * f * (-2.5 + 1.5 * f),
                         f * (0.5 + f * (2.0 - 1.5 * f)), f * f * (-0.5 + 0.5 * f)};
    float4 c = 0;
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) {
            const int2 a = b + int2(i - 1, j - 1);
            float4 t = 0;
            for (uint k = h3.x; k < h3.x + h3.y && t.a < 0.999; ++k) t += obj_piece_tap(k, a) * (1.0 - t.a);
            c += t * (w[i].x * w[j].y);
        }
    c.a = saturate(c.a);
    c.rgb = clamp(c.rgb, float3(0), float3(c.a));
    return c;
}
float4 obj_art(uint n, float2 p) {
    if (ld(objt, int3(3, int(n), 0)).y != 0) return obj_group_art(n, p);
    const uint4 h0 = ld(objt, int3(0, int(n), 0)), h1 = ld(objt, int3(1, int(n), 0));
    const float4 mx = float4(obj_s16(h0.x), obj_s16(h0.y), obj_s16(h0.z), obj_s16(h0.w)) / 256.0;
    const float2 d = p - float2(obj_s16(h1.x), obj_s16(h1.y));
    const int2 sz = int2(h1.z, h1.w), nt = sz / 8;
    const float2 sp = (float2(dot(mx.xy, d), dot(mx.zw, d)) + float2(sz) * 0.5) * 4.0 - 0.5;
    const int2 b = int2(floor(sp));
    const float2 f = sp - floor(sp);
    const float2 w[4] = {f * (-0.5 + f * (1.0 - 0.5 * f)), 1.0 + f * f * (-2.5 + 1.5 * f),
                         f * (0.5 + f * (2.0 - 1.5 * f)), f * f * (-0.5 + 0.5 * f)};
    // (the taps span 4 texels of 32 a tile: at most 2 x 2 tiles)
    const int2 t0 = (b - 1) >> 5;
    uint4 te[4];
    for (int k = 0; k < 4; ++k) {
        const int2 tt = t0 + int2(k & 1, k >> 1);
        te[k] = all(tt >= int2(0)) && all(tt < nt) ? ld(objt, int3(4 + tt.y * nt.x + tt.x, int(n), 0)) : uint4(0);
    }
    float4 c = 0;
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i) {
            const int2 a = b + int2(i - 1, j - 1), tt = (a >> 5) - t0;
            const uint4 e = te[tt.y * 2 + tt.x];
            if ((e.z & 0x200) == 0) continue;
            c += art_tap(e, a & 31) * (w[i].x * w[j].y);
        }
    c.a = saturate(c.a);
    c.rgb = clamp(c.rgb, float3(0), float3(c.a));
    return c;
}
// The upscaled art of one layer (maps' slice) at the point p, in the map's own pixels (one a DS pixel): the tile's own
// 32x32 cell sampled at the point's place within its texel, flipped as the game drew it. Premultiplied; false where the
// layer has no art at p's pixel.
bool layer_art(Texture2DArray<uint16_t4> maps, uint slice, int2 lim, float2 p, inout float4 t) {
    const int2 px = clamp(int2(floor(p)), int2(0), lim);
    uint4 m = lda(maps, px, slice);
    if ((m.z & 0x200) == 0) return false;
#ifdef TWOD_FIG
    if ((m.y >> 14) == 3 && m.x == 0x7FF) {   // a minigame figure in 3D (tiles2d's kFigureCell): its picture, premultiplied
        const float2 u = (p - c.fig.xy) / c.fig.zw;
        t = all(u >= float2(0)) && all(u <= float2(1)) ? fig.SampleLevel(s_linear, u, 0) : float4(0);
        return true;
    }
#endif
    if ((m.y >> 14) == 3) { t = obj_art(m.x, p); return true; }   // (a turned sprite drawn whole: tiles2d)
    const float2 f = p - float2(px);
    float2 at;
    if ((m.w & 0x3F) != 0) {   // an affine layer: from where the pixel sampled, along its matrix
        at = affine_at(m, f);
        // Past the edge of its 8x8 tile (a rotated sprite's point beside the texel the DS sampled), the art there is a
        // neighbouring tile's: the neighbouring pixel of the same picture (affine layer, palette) whose own tile holds
        // the point draws it (Pinball's spinner star's arms)
        const float2 e2 = min(at, 8.0 - at);
        float best = min(e2.x, e2.y);
        if (best < 0.125) {
            const uint row = map_row(m);
            uint4 bm = m;
            float2 bat = at;
            for (int k = 0; k < 9; ++k) {
                if (k == 4) continue;
                const int2 qq = px + int2(k % 3 - 1, k / 3 - 1);
                if (any(qq < int2(0)) || any(qq > lim)) continue;
                const uint4 m2 = lda(maps, qq, slice);
                if ((m2.z & 0x200) == 0 || (m2.w & 0x3F) != (m.w & 0x3F) || (m2.y >> 14) != (m.y >> 14) || (m2.z >> 12) != (m.z >> 12))
                    continue;   // (z bits 12-15: the palette -- a shadow turning with its sprite shares the matrix)
                if (map_row(m2) != row) continue;
                const float2 at2 = affine_at(m2, p - float2(qq));
                const float2 e = min(at2, 8.0 - at2);
                if (min(e.x, e.y) > best) { best = min(e.x, e.y); bm = m2; bat = at2; }
            }
            m = bm;
            at = bat;
        }
    } else {
        float2 ff = f;
        if ((m.z & 0x40) != 0) ff.x = 1 - ff.x;
        if ((m.z & 0x80) != 0) ff.y = 1 - ff.y;
        at = float2(m.z & 7, (m.z >> 3) & 7) + ff;
    }
    const uint src = m.y >> 14;
    const uint2 origin = atlas_origin(m.x, m.y);
    if (art8(m)) t = cell_sample(atlas8, float2(art8_origin(m)), at * 8, 64);   // (its art at 8x)
    else if (src == 0) t = cell_sample(atlas, float2(origin), at * 4);
    else t = pal_cell_sample(origin, at * 4, map_row(m), src == 2);
    return true;
}
#endif  // TWOD_TILES
// A picture layer's pixel (the title's sky): its art is dithered, two close colours in a pattern, and the pack's
// upscale kept the pattern -- rough inside the 4:3 screen against the smooth margins beside it. Where art here is that
// sky (its colour near the smooth one, c2d_sky's), it becomes the smooth sky; anything else -- the logo, lettering
// (their straight colour, their soft edges in their coverage) -- stays
float3 sky_fix(float3 art, float4 sky) {
    if (sky.a < 0.5) return art;
    const float3 e = abs(art - sky.rgb);
    return lerp(art, sky.rgb, 1.0 - smoothstep(0.12, 0.2, max(e.r, max(e.g, e.b))));
}
float4 sky_fix_pm(float4 t, float4 sky) {   // premultiplied art
    if (sky.a < 0.5 || t.a < 1e-3) return t;
    return float4(sky_fix(t.rgb / t.a, sky) * t.a, t.a);
}
// What the game does to a layer (TileRefs::lay bits 16-27, coded: bits 10-11 the kind -- 1 a blend, bits 5-9 its weight
// and 0-4 the beneath's; 2 brighten, 3 darken, bits 0-4 evy; sixteenths) done to its art t (premultiplied), as a
// premultiplied colour to lay over what is drawn beneath it by the GPU's blending (out = src + dst (1 - src.a)): a fade
// brightens or darkens the art itself; a blend is the art by its weight plus what lies beneath by the beneath's --
// src.rgb = art eva a, src.a = a (1 - evb), so dst (1 - a + a evb): with everything drawn beneath, at full precision
float4 layer_fx(float4 t, uint fx) {
    const uint kind = (fx >> 10) & 3;
    if (kind == 0 || t.a < 1e-4) return t;
    const float3 art = t.rgb / t.a;
    if (kind == 1) return float4(art * (float((fx >> 5) & 31) / 16.0) * t.a, t.a * (1.0 - min(float(fx & 31) / 16.0, 1.0)));
    const float y = min(float(fx & 31) / 16.0, 1.0);
    return float4((kind == 2 ? art + (1.0 - art) * y : art * (1.0 - y)) * t.a, t.a);
}
