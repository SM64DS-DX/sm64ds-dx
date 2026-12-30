// ---- grass and meadow flowers (grass_vs, flower_vs ... butterfly_fs; were grass_flutter.metal) ----------------------
// Blades on grassy ground (the pack's "grass" kind): each a curved strip of four segments rooted on the surface and
// growing toward the sky, its colour the ground's; swaying in the wind and pushed aside -- springing back -- where the
// players are and have just been (trail: world xyz, w seconds ago). Flowers are blades with a petalled head at the tip.
// World units: the view's (game / 8). Not a module: it needs GrassP and Blade (shader_types.h), so the entry files
// #include it after shader_types.h.
struct GOut {   // gn: the ground's normal (eye), for the ray tracer (grass)
    float4 pos : SV_Position;
    float3 eye : EYE;
    float3 n : NRM;
    float3 color : COLOR;
    float2 q : QUAD;
    nointerpolation uint flags : FLAGS;
    float3 world : WORLD;
    float3 gn : GNRM;
};
// a point along the blade: s 0 root .. 1 tip, w across (-1 .. 1); its eye-space normal
[ForceInline] float3 blade_point(Blade b, ConstantBuffer<GrassP> p, float s, float w, out float3 nw) {
    const float3 base = b.pos_seed.xyz, n = b.nrm_h.xyz;
    const float seed = b.pos_seed.w, h = b.nrm_h.w;
    const float r1 = frac(seed * 13.37), r2 = frac(seed * 71.13), r3 = frac(seed * 173.31);
    const bool leaf = (b.flags & 4u) != 0;    // a hedge's leaf: out from the face, tilted a little up
    const bool kelp = (b.flags & 16u) != 0;   // seaweed: tall ribbons swaying slowly in the water, not the wind
    const bool tuftb = (b.flags & 32u) != 0;  // desert grass: a thin blade leaning out from its clump's middle (pad.y: which way)
    // grass grows toward the sky on any slope, leaning a little out from the ground (the steep banks' blades are lit
    // lighter at the root, grass_vs, so their rows read). A hedge's leaf lies along its face, lifted 24..44 degrees
    // off it, turned a way of its own (on a side, mostly upward): seen face on, it shows its face. (Out from the face,
    // a face seen square on showed its leaves edge on -- slivers, a few catching the light, a different few as the
    // camera moved.)
    const float3 lt0 = abs(n.y) < 0.9 ? normalize(float3(0, 1, 0) - n * n.y) : normalize(cross(n, float3(0, 0, 1)));
    const float3 lt1 = normalize(cross(n, lt0));
    const float lang = (abs(n.y) < 0.9 ? 2.2 : 6.2831853) * (r1 - 0.5);
    const float3 up = leaf ? normalize(lt0 * cos(lang) + lt1 * sin(lang) + n * (0.45 + 0.5 * r2))
                    : kelp ? float3(0, 1, 0)
                    : tuftb ? normalize(float3(0, 1, 0) + float3(cos(b.pad.y), 0, sin(b.pad.y)) * (0.12 + 0.5 * r3))
                           : normalize(float3(0, 1, 0) * 0.8 + n * 0.2 + float3(n.x, 0, n.z) * 0.25);
    const float yaw = r1 * 6.2831853;
    const float3 side = leaf ? normalize(cross(up, n)) : normalize(cross(up, float3(cos(yaw), 0, sin(yaw))));   // (a leaf's broad side to the face's outside)
    const float t = p.cam.w;
    float2 bend = tuftb ? float2(cos(b.pad.y), sin(b.pad.y)) * (0.05 + 0.3 * r2)   // arching out, the tips drooping
                        : float2(cos(r2 * 6.2831853), sin(r2 * 6.2831853)) * (0.2 + 0.35 * r3);   // its own lean
    if (kelp)   // the water's slow to and fro, each its own way (no wind down there)
        bend = float2(cos(r2 * 6.2831853), sin(r2 * 6.2831853)) * 0.12 +
               float2(sin(t * 0.45 + base.x * 0.05 + r1 * 6.28), cos(t * 0.38 + base.z * 0.05 + r2 * 6.28)) * 0.32;
    else
        bend += float2(1.0, 0.35) * (0.32 * sin(t * 1.6 + base.x * 0.07 + base.z * 0.05) +
                                     0.14 * sin(t * 3.3 + base.x * 0.31 + r1 * 6.28)) * p.wind;   // the wind
    float2 push = float2(0);
    float flat = 0;
    for (int i = 0; i < p.trail_n; ++i) {   // parted where the players are and were
        const float4 q = p.trail[i];
        const float3 d = base - q.xyz;
        if (d.y < -4.0 - (kelp ? h : 0.0) || d.y > 18.0) continue;   // (kelp: anything passing anywhere along it)
        const float dl = length(d.xz), R = 9.0;   // about a character's width
        if (dl >= R) continue;
        float k = 1.0 - dl / R;
        k = k * k * exp(-q.w * 1.3);
        push += select(dl > 1e-3, d.xz / dl, float2(1, 0)) * k;
        flat = max(flat, k);
    }
    bend += push * 1.8;
    if (leaf) bend *= 0.4;   // (a leaf, lying close to its face, sways less: not into the hedge)
    // shorter toward the edge of the grass's range, so it fades into the ground's texture
    const float dc = distance(base, p.cam.xyz);
    const float rng = kelp ? p.range * 1.6 : p.range;   // (kKelpRange: the kelp reaches further)
    const float hh = h * (1.0 - 0.55 * saturate(flat)) * (1.0 - 0.75 * smoothstep(rng * 0.64, rng, dc))
                   * lerp(0.15, 1.0, smoothstep(p.near * 0.3, p.near, dc))   // low tufts right by a cutscene's camera
                   * ((b.flags & (4u | 16u)) != 0 || p.edge_fade < 0.5 ? 1.0 : smoothstep(0.0, 0.22, dot(b.nrm_h.xyz, (p.cam.xyz - base) / max(dc, 1e-3))));
                   // (grass on ground turning edge-on to the camera -- the far side of a crest -- shrinks smoothly to
                   //  nothing: dropped all at once, a row came and went as the camera tilted; kept whole, it stood
                   // along the crest as an obvious line. Not a hedge's leaves, nor kelp)
    const float droop = 1.0 - 0.3 * min(dot(bend, bend), 1.6);
    // broad, stylised blades: full width most of the way, then to a point; a leaf is a pointed oval
    const float width = leaf ? 1.5 * (0.8 + 0.4 * r3) * sin(3.14159 * pow(s, 0.8))
                      : kelp ? 3.6 * (0.8 + 0.4 * r3) * (s < 0.15 ? 0.6 + s * 2.6 : 1.0)   // a ribbon, slender (its end: grass_vs)
                      : tuftb ? 0.3 * (0.8 + 0.4 * r3) * (1.0 - 0.85 * s)                   // thin, tapering all the way
                             : 0.95 * (0.8 + 0.4 * r3) * (s < 0.6 ? 1.0 - 0.25 * s : 0.85 * (1.0 - s) / 0.4);
    float3 pos = base + up * (hh * s * droop) + float3(bend.x, 0, bend.y) * (hh * s * s) + side * (width * w * 0.5);
    if (kelp) pos += side * (sin(s * 4.0 - t * 0.9 + r1 * 6.28) * 2.6 * s);   // a ribbon's slow ripple up its length
    const float3 tang = normalize(up * droop + float3(bend.x, 0, bend.y) * (2.0 * s) + 1e-4);
    nw = normalize(cross(side, tang));
    return pos;
}
[ForceInline] GOut grass_out(ConstantBuffer<GrassP> p, float3 w, float3 nw, float3 color, float2 q, uint flags) {
    GOut o;
    o.eye = w.x * p.r0.xyz + w.y * p.r1.xyz + w.z * p.r2.xyz + p.t.xyz;
    o.n = nw.x * p.r0.xyz + nw.y * p.r1.xyz + nw.z * p.r2.xyz;
    const float4 c = mul(float4(o.eye, 1.0), p.proj);   // (Metal's p.proj * v)
    o.pos = float4(c.x * p.xscale, c.y, (c.z + c.w) * 0.5, c.w);
    o.color = color;
    o.q = q;
    o.flags = flags;
    o.world = w;
    o.gn = float3(0);
    return o;
}
[ForceInline] float3 unpack_rgb(uint c) { return float3((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF) / 255.0; }

// Butterflies (butterfly_vs): r is the share of its full circle (up to 16 out from its patch) it has room for
// (gatherFlutters measures the walls round each patch): near a wall it circles closer in
[ForceInline] float3 bfly_path(float3 home, float sd, float t, float r) {
    const float a = t * (0.6 + 0.4 * sd) + sd * 40.0;
    return home + float3((cos(a) * 12.0 + sin(a * 2.3) * 4.0) * r, 9.0 + 3.0 * sin(a * 1.7 + sd * 9.0), (sin(a) * 12.0 + cos(a * 1.9) * 4.0) * r);
}
[ForceInline] float3 bfly_flee(float3 w, ConstantBuffer<GrassP> p, out float scare, float room) {
    scare = 0;
    float2 away = float2(0);
    for (int i = 0; i < min(p.trail_n, 4); ++i) {
        const float2 d = w.xz - p.trail[i].xz;
        const float dl = length(d);
        const float k = 1.0 - smoothstep(10.0, 20.0, dl);
        if (k > scare) { scare = k; away = dl > 1e-3 ? d / dl : float2(1, 0); }
    }
    const float reach = min(14.0, room);   // away no further than there is room (it rises instead)
    return w + float3(away.x * reach, 10.0 + (14.0 - reach) * 0.5, away.y * reach) * scare;
}
