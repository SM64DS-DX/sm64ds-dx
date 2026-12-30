// Screen-space reflections (Reflections: Screen space): what a reflected ray sees, found in the picture itself -- no ray
// tracing. The traced reflections (post_rt.metal's reflected()) find the point a ray hits with the ray tracer, then take
// its colour from the picture where the picture shows that point; this finds the point by walking along the ray's line
// on the screen over a min-depth pyramid of ssr_prep_kernel's half-size depth (ssr_hiz_kernel) until the ray passes
// just behind what the picture shows there.
// What the picture cannot show -- off the screen, or hidden behind something nearer -- it does not know: there it takes
// the scene's triangles' mean colour, of those facing back along the ray (scene::reflect_env), or outdoors, for a ray
// that rises, the sky's colour -- where the traced one shows the hit triangle's own flat colour.
// Reflections: Ray traced looks here first too (SSRParams.first, when it is the only traced option): what this finds
// is taken, and only what it does not -- or only partly, at the screen's edge -- is traced (ssr_kernel lists those
// pixels; post_rt.metal's rtrefl_kernel).
// #included (it needs SSRParams) after shader_types.h; the entry file imports post_common and samplers.

uint2 ssr_dims(Texture2D<float> t) { uint w, h; t.GetDimensions(w, h); return uint2(w, h); }
float2 ssr_uv(SSRParams s, float4 c) { return float2(c.x / c.w * s.xscale * 0.5 + 0.5, 0.5 - c.y / c.w * 0.5); }
bool ssr_smooth(float4 N4r) { const float mw = abs(N4r.w); return N4r.w < -0.5 || (mw > 0.9 && mw < 0.99); }
// a glossy pixel's reflection share (as post_rt.metal's gloss_weight, and ssr_kernel mixes it in)
float ssr_gloss_weight(float4 N4, float3 V, float3 N, int cls) {
    const float gloss = saturate((N4.w - 1.0) / 64.0);
    const float rough = clamp(length(N4.xyz) - 1.0, 0.0, 1.0);
    const float ndv = saturate(dot(-V, N));
    const float f0 = cls == 2 ? 0.55 : 0.04;
    const float fres = f0 + (1.0 - f0) * pow(1.0 - ndv, 5.0) * (1.0 - rough * 0.7);
    return saturate(gloss * fres * 1.6);
}

// What a ray along R (eye space) meets where the picture cannot show it: what faces back along it, from the scene's
// triangles' colours by the way each faces (scene::reflect_env); outdoors, a ray that rises, the sky. rgb times how sure,
// w that.
float4 ssr_off(SSRParams s, StructuredBuffer<float4> env, float3 R) {
    const float3 d = normalize(float3(dot(s.w0.xyz, R), dot(s.up.xyz, R), dot(s.w2.xyz, R)) + 1e-6);   // (the world's)
    const float3 pp = max(-d, 0.0), nn = max(d, 0.0);   // (it meets faces turned back toward it: -d)
    // (each way's faces as likely as their area across the ray: its share of them, times how square on the ray meets them)
    const float4 e0 = env[0], e1 = env[1], e2 = env[2], e3 = env[3], e4 = env[4], e5 = env[5];
    const float w0 = pp.x * e0.w, w1 = nn.x * e1.w, w2 = pp.y * e2.w, w3 = nn.y * e3.w, w4 = pp.z * e4.w, w5 = nn.z * e5.w;
    const float3 c = e0.rgb * w0 + e1.rgb * w1 + e2.rgb * w2 + e3.rgb * w3 + e4.rgb * w4 + e5.rgb * w5;
    const float ws = w0 + w1 + w2 + w3 + w4 + w5;
    float3 e = ws > 1e-5 ? c / ws : env[6].rgb;
    float f = ws > 1e-5 ? 1.0 : env[6].w;
    const float sk = s.sky.w > 0.5 ? saturate(d.y * 3.0) : 0.0;
    e = lerp(e, s.sky.rgb, sk);
    f = lerp(f, 1.0, sk);
    return float4(e * f, f);
}

// What the ray from P along R (eye space, unit) sees: rgb premultiplied by how sure it is, w that (0: nothing known).
// cone: the roughness's blur (as the traced one's); mip: the picture with its mipmaps, for it. gid: the pixel.
// hiz: ssr_hiz_kernel's min-depth pyramid; dep: the half-size depth (its sky -1)
float4 ssr_seen(Texture2D<float> dep, Texture2D<float> hiz, Texture2D<float4> col, Texture2D<float4> mip, Texture2D<float4> pos,
                Texture2D<float4> nrm, StructuredBuffer<float4> env, SSRParams s, float3 P, float3 R, float cone, uint2 gid) {
    const float2 hsz = float2(ssr_dims(dep));
    // off the screen or hidden: the scene's colours of what faces back along it (ssr_off)
    // (Ray traced's first look, s.first: nothing -- the ray pass traces what this does not find)
    const float4 none = s.show == 3 ? float4(1, 0, 1, 1) : s.first > 0.5 ? float4(0) : ssr_off(s, env, R);   // (debugging: 3 shows it magenta)
    float L = 3000.0;
    const float4 c0 = mul(float4(P, 1.0), s.proj);
    const float dw = mul(float4(R, 0.0), s.proj).w;
    if (c0.w <= 1e-3) return none;
    if (c0.w + dw * L < 1.0) L = max((1.0 - c0.w) / dw, 0.0);   // (toward the camera: it ends before it)
    if (L < 1.0) return none;
    const float4 c1 = mul(float4(P + R * L, 1.0), s.proj);
    const float2 s0 = ssr_uv(s, c0) * hsz, s1 = ssr_uv(s, c1) * hsz;
    const float k0 = 1.0 / c0.w, k1 = 1.0 / c1.w;   // (1/w goes straight along the screen)
    const float2 d = s1 - s0;
    // the part of it on the screen
    float tmax = 1.0;
    if (d.x > 1e-4) tmax = min(tmax, (hsz.x - 0.5 - s0.x) / d.x); else if (d.x < -1e-4) tmax = min(tmax, (0.5 - s0.x) / d.x);
    if (d.y > 1e-4) tmax = min(tmax, (hsz.y - 0.5 - s0.y) / d.y); else if (d.y < -1e-4) tmax = min(tmax, (0.5 - s0.y) / d.y);
    tmax = max(tmax, 0.0);
    const float dl = length(d);
    if (dl * tmax < 1.5) return none;
    // The walk, over the min-depth pyramid (hiz: level 0 the half-size depth, the sky and nothing drawn far off; each
    // level up the nearest of the 2x2 under it): in a cell whose nearest thing is still beyond the ray all the way
    // across it, the ray passes clear -- on past the cell, a level up; else a level down, to the texel, where it meets
    // what shows there if it passes no further behind it than a thickness. (Fixed steps along the ray jumped over
    // what is thin -- a balustrade's posts -- and cost more.)
    const float t0 = min(1.5 / dl, tmax);   // (past its own texel)
    const float eps = 0.02 / max(abs(d.x), abs(d.y));   // (a fiftieth of a texel along it)
    const float dk = k1 - k0;
    const int2 hdim = int2(hsz);
    // (fewer looks on a rough surface: its blur hides a rougher answer -- half as many at roughness 1)
    const uint n = max(8u, uint(float(s.steps) * (1.0 - 0.5 * saturate(cone / 0.9))));
    int lv = 0, behind = 0;
    float t = t0;
    bool found = false;
    float th = 0.0;
    for (uint i = 0; i < n && t < tmax; ++i) {
        const float cs = float(1 << lv);
        const float2 sp = s0 + d * t;
        const int2 cell = int2(floor(sp / cs));
        const float tx = d.x > 1e-6 ? (float(cell.x + 1) * cs - s0.x) / d.x : d.x < -1e-6 ? (float(cell.x) * cs - s0.x) / d.x : 1e30;
        const float ty = d.y > 1e-6 ? (float(cell.y + 1) * cs - s0.y) / d.y : d.y < -1e-6 ? (float(cell.y) * cs - s0.y) / d.y : 1e30;
        const float te = min(min(tx, ty), tmax);
        const float wa = 1.0 / lerp(k0, k1, t), wb = 1.0 / lerp(k0, k1, te);
        const float wn = min(wa, wb), wf = max(wa, wb);
        const int2 ld = max(int2(1), hdim >> lv);
        const float m = hiz.Load(int3(min(cell, ld - 1), lv));
        if (wf < m) { t = te + eps; lv = min(lv + 1, s.levels - 1); behind = 0; continue; }   // clear of everything in it
        if (lv > 0) {   // something here may stand in its way: from where it reaches the nearest's distance, closer
            if (abs(dk) > 1e-12 && m < 1e29) { const float tm = (1.0 / m - k0) / dk; if (tm > t && tm < te) t = tm; }
            --lv;
            continue;
        }
        const float thick = (1.5 + 0.015 * m) * s.thick;
        if (wn <= m + thick) {   // it meets what shows here
            th = (abs(dk) > 1e-12 && wa < m) ? clamp((1.0 / m - k0) / dk, t, te) : t;
            found = true;
            break;
        }
        // behind it, further than a thickness: it passes behind -- on, a texel at a time; a few texels on (more than
        // a post's or a bar's width) it is hidden behind something solid, and what it meets there the picture does not
        // show (walking on behind a wall to its end took most of a ray's steps)
        if (++behind > 6) break;
        t = te + eps;
    }
    if (!found) {
        // the end on the screen, over the sky: the sky as the picture draws it
        if (tmax >= 0.999) {
            const float2 e = s1 / hsz;
            if (dep.Load(int3(int2(s1), 0)) > -1.5 && dep.Load(int3(int2(s1), 0)) < -0.5) {
                const float2 edge = min(e, 1.0 - e);
                const float cf = saturate(min(edge.x, edge.y) * 12.0);
                return float4(col.SampleLevel(s_linear, e, 0).rgb * cf, cf) + none * (1.0 - cf);
            }
        }
        return none;
    }
    const float2 uv = (s0 + d * th) / hsz;
    // the point the picture shows there: one turned away from the ray is the back of something -- not what it meets
    const int2 q = clamp(int2(uv * s.size), int2(0), int2(s.size) - 1);
    const float4 Q = pos.Load(int3(q, 0));
    const float4 M = nrm.Load(int3(q, 0));
    if (!ssr_smooth(M)) {
        float3 Nm = normalize(M.xyz + 1e-6);
        if (dot(Nm, Q.xyz) > 0.0) Nm = -Nm;   // (the side the camera sees)
        if (dot(Nm, R) > 0.3) return none;
    }
    const float dist = length(Q.xyz - P);
    const float wq = max(mul(float4(Q.xyz, 1.0), s.proj).w, 1.0);
    const float rad = min(0.08, dist * cone / wq * 0.5);
    float3 seen = col.SampleLevel(s_linear, uv, 0).rgb;
    // the blur: the traced one's ring of taps reaches rad each way -- here the mip level that wide, one look-up (eight
    // taps spread over up to a twelfth of the screen, at every pixel, were most of this pass's time). SSRParams.blur:
    // the level's width in rad (the ring's taps, few and apart, keep more of an edge than a box as wide)
    const float px = rad * s.blur * s.size.y;
    if (px > 1.0) {
        const float2 h = 0.5 / s.size;
        const float3 b = mip.SampleLevel(s_linear_mip_repeat, clamp(uv, h, 1.0 - h), log2(px)).rgb;
        seen = lerp(seen, b, saturate(px - 1.0));
    }
    const float2 edge = min(uv, 1.0 - uv);
    const float cf = saturate(min(edge.x, edge.y) * 12.0);   // (into what it does not know at the screen's edge)
    return float4(seen * cf, cf) + none * (1.0 - cf);
}
