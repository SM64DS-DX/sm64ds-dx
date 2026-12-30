// The 3D layer's shading (tri_fs, tri_water_fs, tri_eq_fs; was scene3d.metal's tri_shade and its helpers): the DS's
// colours and textures, per-pixel lighting, the pack's material maps, water, prints, glints, the lights round lamps
// and lava, fog -- into the G-buffer. Not a module: it needs B3, Frame3 and Prints (shader_types.h), so the entry files
// #include it after shader_types.h. Its resources are the three entry points' own (all the same slots).
import samplers;
// Toward the camera at a pixel: from the point (the game's camera, in front of it); the minigame figures' own build of
// these shaders (tri_fig_fs, tri_fig_eq_fs: SM64DS_FIGURES) has an orthographic view, straight out of the screen
// everywhere -- from the point, a big figure off the screen's middle had its rim light and highlights turned the wrong
// way, and a face turned to the wrong side tore the shading (the Boo's band with a crease round it, streaks
// across Yoshi's belly). A build of its own, so the game's shaders
// are the very same code
#ifdef SM64DS_FIGURES
#define SM64DS_TO_CAM float3(0, 0, 1)
#define SM64DS_CAM_SIDE float3(0, 0, 1)
#else
#define SM64DS_TO_CAM normalize(-vin.eye)
#define SM64DS_CAM_SIDE -vin.eye
#endif
import scene_common;
ConstantBuffer<B3> b : register(b0);
ConstantBuffer<Frame3> f : register(b1);
ConstantBuffer<Prints> pr : register(b2);
Texture2D<float4> tex : register(t0);
SamplerState smp : register(s0);   // (the batch's own: the host's, nearest or filtered)
Texture2D<float4> mtex : register(t1);
Texture2D<float4> ra : register(t2);
Texture2D<float4> rb : register(t3);

// Material effects, by the texture's class (texture_materials.py): light
// from the upper left, in eye space (the camera looks down -z). Normals are
// the model's where it sends them (lit models), else the face's own.
// A specular exponent from the texture's roughness (the pack's, 0 mirror ..
// 1 matte: GGX alpha = r^2, as Blinn-Phong), and the gain that keeps a
// highlight's energy as it narrows, relative to the exponent it replaces
float spec_exp(float r) { const float a = max(r * r, 0.03); return clamp(2.0 / (a * a) - 2.0, 2.0, 2048.0); }
float spec(float ndh, float def, float r) {
    if (r < 0) return pow(ndh, def);
    const float n = spec_exp(r);
    return pow(ndh, n) * min((n + 2.0) / (def + 2.0), 8.0);
}
float3 material_fx(float3 c, int m, float3 P, float3 Nv, float2 uv, float t, float r, bool rippled, float3 L) {
    // L: toward the sun in eye space, from the world's -- a fixed eye-space light turned with the
    // camera, and the floors' highlights and relief slid about as it tilted
    const float3 V = normalize(-P);
    float3 N = length(Nv) > 0.1 ? normalize(Nv) : normalize(cross(ddx(P), ddy(P)));
    if (dot(N, V) < 0) N = -N;
    if (m == 3 && !rippled) {   // water: rippling highlights (where the pack has no ripple maps)
        const float2 w = uv * 0.35;
        N = normalize(N + 0.22 * float3(sin(w.x * 1.7 + t * 1.9) + sin(w.y * 2.3 - t * 1.3), 0,
                                        cos(w.y * 1.9 + t * 1.6) + cos(w.x * 2.9 + t * 1.1)));
    }
    const float3 H = normalize(L + V);
    const float ndh = max(dot(N, H), 0.0), ndv = saturate(dot(N, V));
    const float fres = pow(1 - ndv, 3);
    const float3 tint = lerp(float3(1), saturate(c * 1.6), 0.55);
    switch (m) {
    case 1: {   // coins and stars: a glint in their own gold, a faint rim -- the stars' texture is
                // already their shine (sphere-mapped), so little more (more washed them pale)
        const float3 gold = lerp(float3(1), saturate(c * 1.6), 0.85);
        return c * 1.03 + gold * (spec(ndh, 48, r) * 0.5 + fres * 0.15);
    }
    case 2: {   // metal: its own highlight (the oily rainbow film on dark metal is gone: it tinted whole
                // floors -- Big Boo's Haunt's tread plate -- purple, green and red)
        return c + tint * (spec(ndh, 32, r) * 0.8 + fres * 0.3);
    }
    case 3:   // water
        return c + float3(0.9, 0.95, 1) * (spec(ndh, 70, r) * 0.9 + fres * 0.18);
    case 4:   // ice, glass
        return c + float3(0.85, 0.93, 1) * (spec(ndh, 56, r) * 0.75 + fres * 0.4);
    case 5:   // lava: a slow glow
        return c * (1.08 + 0.14 * sin(t * 2.1 + uv.x * 0.25 + uv.y * 0.18));
    }
    return c;
}
// Caustics: the light a rippling surface focuses on the floor beneath it (the
// well-known iterated-sine pattern), world x, z and time
float caustic(float2 p, float t) {
    p = p / 9.0;
    float2 i = p;
    float c = 0.0;
    for (int n = 0; n < 4; ++n) {
        const float tt = t * 0.45 * (1.0 - 3.5 / float(n + 1));
        i = p + float2(cos(tt - i.x) + sin(tt + i.y), sin(tt - i.y) + cos(tt + i.x));
        c += 1.0 / length(float2(p.x / (sin(i.x + tt) / 0.006), p.y / (cos(i.y + tt) / 0.006)));
    }
    c = 1.17 - pow(c / 4.0, 1.4);
    return pow(saturate(abs(c)), 8.0);
}   // clouds: shadow strength (outdoors); wet: any wet prints
// a print's depth at a world point: a sole and a heel, soft-edged; rim: sand
// pushed up about it
// ([ForceInline] on footprint, wet_print and key_light: the Metal compiler inlined them in the Metal, but left them
// calls in Slang's (which hands them its resources through a pointer), and BoB's scenery pass was 4% slower.)
[ForceInline] float2 footprint(float3 w) {
    float dent = 0, rim = 0;
    for (int i = 0; i < pr.n; ++i) {
        const float3 d = w - pr.p[i].xyz;
        if (d.y < -2.5 || d.y > 1.5 || dot(d.xz, d.xz) > 72.0) continue;
        const float h = pr.p[i].w, c = cos(h), s = sin(h);
        const float life = pr.q[i].z;
        const float2 r = float2(d.x * c - d.z * s, d.x * s + d.z * c);   // across, along
        if (abs(pr.q[i].y) > 1.5) {   // a penguin's webbed foot: three toes fanned from the heel, webbed between
            const float2 l = (r - float2(sign(pr.q[i].y) * 0.9, 0)) / 2.2;
            const float2 hp = l - float2(0, -0.55);   // from the heel
            float toes = 1e3;
            for (int t = -1; t <= 1; ++t) {
                const float2 dir = float2(sin(t * 0.5), cos(t * 0.5));
                const float along = clamp(dot(hp, dir), 0.0, 1.15);
                toes = min(toes, length(hp - dir * along) / 0.13);
            }
            // the web: the fan between the outer toes, short of their tips
            const float ang = atan2(hp.x, max(hp.y, 1e-3)), rad = length(hp);
            const float web = max(abs(ang) / 0.56, max(rad / 1.0, hp.y < 0.0 ? 2.0 : 0.0));
            // the web pressed in nearly as deep as the toes, its front edge scalloped between them
            const float scallop = 0.08 * cos(ang * 6.2832 / 0.5);
            dent = max(dent, max(1.0 - smoothstep(0.0, 1.0, toes), 0.6 * (1.0 - smoothstep(0.3, 1.0, web + scallop * smoothstep(0.55, 0.85, rad)))) * life);
            rim = max(rim, smoothstep(0.85, 1.15, min(toes, web)) * (1.0 - smoothstep(1.15, 1.6, min(toes, web))) * life * 0.6);
            continue;
        }
        const float2 l = (r - float2(pr.q[i].y * 2.0, 0)) / 4.0;   // a character's foot
        const float sole = length(float2(l.x / 0.42, (l.y - 0.35) / 0.75));
        const float heel = length(float2(l.x / 0.36, (l.y + 0.75) / 0.42));
        // side 0: a slide's groove -- a wide trough, the segments overlapping into one
        const float e = pr.q[i].y == 0.0 ? length(float2(l.x / 0.6, l.y / 0.8)) : min(sole, heel);
        // a smooth bowl, deepest at the sole's middle; a low, soft ridge about it
        dent = max(dent, (1.0 - smoothstep(0.0, 1.05, e)) * life);
        rim = max(rim, smoothstep(0.85, 1.15, e) * (1.0 - smoothstep(1.15, 1.7, e)) * life);
    }
    // a player settled into snow or sand: about each sole (its oval, measured from the model) the
    // snow or sand is pushed up in a low, lumpy rim, hugging the shoe's own outline
    for (int k = 0; k < 40; ++k) {
        const float depth = pr.foot[k].w;
        if (depth < 0.01) continue;
        const float2 d = w.xz - pr.foot[k].xy;
        if (abs(w.y - pr.foot_e[k].z) > 3.0 || dot(d, d) > 100.0) continue;
        const float c = cos(pr.foot[k].z), s = sin(pr.foot[k].z);
        const float2 l = float2(d.x * c + d.y * s, -d.x * s + d.y * c) / max(pr.foot_e[k].xy, float2(0.2));
        const float q = length(l);                                   // 1 at the sole's outline
        const float lumps = 0.75 + 0.5 * (cnoise(w.xz * 2.3 + float(k) * 5.1) - 0.5);
        const float ring = smoothstep(0.85, 1.12, q) * (1.0 - smoothstep(1.2, 1.75, q)) * lumps;
        dent = max(dent, (1.0 - smoothstep(0.7, 1.0, q)) * depth * 0.8);   // pressed in under the shoe (where it shows)
        rim = max(rim, ring * depth * 4.0);   // (a little: the heap itself is geometry now)
    }
    return float2(dent, rim);
}
// Wet prints (q.w: wetness when stamped) on hard ground after a swim: the same
// shape, darker, drying out over six seconds
[ForceInline] float wet_print(float3 w) {
    float m = 0;
    for (int i = 0; i < pr.n; ++i) {
        const float wet = pr.q[i].w * (1.0 - saturate(pr.q[i].x / 6.0));
        if (wet <= 0.0) continue;
        const float3 d = w - pr.p[i].xyz;
        if (d.y < -2.5 || d.y > 1.5 || dot(d.xz, d.xz) > 72.0) continue;
        const float h = pr.p[i].w, c = cos(h), s = sin(h);
        const float2 l = (float2(d.x * c - d.z * s, d.x * s + d.z * c) - float2(pr.q[i].y * 2.0, 0)) / 4.0;
        const float e = min(length(float2(l.x / 0.42, (l.y - 0.35) / 0.75)), length(float2(l.x / 0.36, (l.y + 0.75) / 0.42)));
        m = max(m, (1.0 - smoothstep(0.7, 1.0, e)) * wet);
    }
    return m;
}
float ghash(uint n) {   // 0..1 (tri_shade's snow glints)
    n = (n << 13u) ^ n;
    n = n * (n * n * 15731u + 789221u) + 1376312589u;
    return float(n & 0x7fffffffu) / float(0x7fffffff);
}
// The light the port's surface shading (relief, glints, materials) takes: outdoors the sun's (or the
// moon's); indoors (f.sun.w 1) the room's light from overhead, leaning toward the lamps and flames near
// the point -- by how near, so between lamps it turns from one to the next. Relief shading is relative
// (a slope against the flat), so this moves where faces brighten and shade, never the room's brightness.
[ForceInline] float3 key_light(float3 eye, int material) {
    const float3 up = normalize(f.sun.xyz);
    if (f.sun.w < 0.5 || material == 8) return up;   // (a lamp or flame itself: in among its own light points)
    float3 acc = up * 0.25;
    for (int i = 0; i < pr.wake_n.z; ++i) {
        const float3 d = pr.lpos[i].xyz - eye;
        const float l = length(d), R = pr.lpos[i].w * 2.0;
        if (l >= R || l < 1e-3) continue;
        const float w = 1.0 - l / R;
        acc += d / l * w * w;
    }
    // (the pulls of the lamps about a point can cancel to nothing -- normalised, that was not a number,
    // and the bloom spread it into a black square: on Yoshi, by the mansion's red fire)
    const float al = length(acc);
    return al > 1e-3 ? acc / al : up;
}
// thick: how much water lies over what is beneath (tri_water_fs; -1 unknown); over_model: that is a model -- a player,
// a creature, a thing -- not the ground
F3 tri_shade(V3Out vin, float thick, bool over_model = false) {
    // The occluder fade: what stands between the camera and player one -- a pillar, a tree, a post the
    // camera stays behind (game_rt.cpp sm64ds_cam_clear), a low wall -- is thinned to a dither inside a
    // cone from the camera to the player, so he shows through. Not floors (no holes in the ground
    // before him), nor anything at his own depth (himself, what he stands by).
    // (not what glows -- a star, a coin: an item before him is meant to be seen, and a star by him showed
    // a patch of the dither's dots on its arm. Posts, trees and walls give off no light of their own)
    if (vin.emi.w < -0.5) {   // a player the camera is right at: only this much of them, in dots (body_keep)
        const uint2 q = uint2(vin.pos.xy) & 3u;
        const float bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
        if ((bayer[q.y * 4 + q.x] + 0.5) / 16.0 > -vin.emi.w - 1.0) discard;
    }
    if (f.player.w > 0.5 && b.material != 6 && max(vin.emi.r, max(vin.emi.g, vin.emi.b)) < 0.2) {
        const float3 M = f.player.xyz;
        const float mm = dot(M, M);
        const float t = dot(vin.eye, M) / max(mm, 1e-4);
        const float reach = 1.0 - 12.0 / max(sqrt(mm), 1.0);   // short of the player by 12 units
        if (t > 0.08 && t < reach) {
            // only where this pixel's line of sight passes through his body (feet to head, ~45 units round), in
            // front of it: what is thinned shows him. (A cone from the camera to him thinned the wall beside him
            // too -- by a door's recess the wall beside him, its plane across the line, showed the level's fake
            // outside through its dots as the camera turned)
            const float3 ua = M - f.up.xyz * 8.0, sv = f.up.xyz * 17.0;   // (view units: his middle is 10 over his feet)
            const float3 r = normalize(vin.eye);
            const float bb = dot(r, sv), cc = dot(sv, sv), dd = dot(r, -ua), ee = dot(sv, -ua), D = cc - bb * bb;
            const float tc = D > 1e-6 ? clamp((ee - bb * dd) / D, 0.0, 1.0) : 0.0;
            const float3 pc = ua + sv * tc;
            const float sc = max(dot(pc, r), 0.0);
            const float d = length(r * sc - pc);
            float fade = (length(vin.eye) < sc - 1.5 ? 1.0 : 0.0) * (1.0 - smoothstep(4.0, 6.0, d));   // (nearer than his body)
            fade *= smoothstep(0.08, 0.2, t) * (1.0 - smoothstep(reach - 0.06, reach, t));
            const float3 fn = normalize(cross(ddx(vin.eye), ddy(vin.eye)));
            fade *= 1.0 - smoothstep(0.55, 0.75, abs(dot(fn, f.up.xyz)));   // walls, posts, trunks: not floors
            // only a surface across the line to him: its plane must cut the line between the camera
            // and him. A wall running alongside the line, beside him, lies in the cone too, but does
            // not hide him -- thinned, it opened a hole onto the outside. Its plane meets the line far off, or never.
            const float den = dot(M, fn);
            const float th = abs(den) > 1e-4 ? dot(vin.eye, fn) / den : 1e9;
            fade *= step(0.05, th) * (1.0 - step(reach, th));
            if (fade > 0.0) {
                const uint2 q = uint2(vin.pos.xy) & 3u;
                const float bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
                if ((bayer[q.y * 4 + q.x] + 0.5) / 16.0 < fade * 0.85) discard;
            }
        }
    }
    float4 c = vin.color;
    // the face's normal from the position's change across the pixel -- nothing on a sliver of a
    // triangle (the mansion's red fire: zero, normalised to not-a-number, and the bloom spread it into
    // a black square): toward the camera then
    const float3 fc = cross(ddx(vin.eye), ddy(vin.eye));
    const float fl = length(fc);
    float3 face = fl > 1e-12 && isfinite(fl) ? fc / fl : SM64DS_TO_CAM;
    if (dot(face, SM64DS_CAM_SIDE) < 0) face = -face;   // the side the camera sees
    // a model's own (smooth) normal turned to the face's side, not the camera's: at an
    // outline it can point a little away from the camera while its face does not
    float3 N = length(vin.normal) > 0.1 ? normalize(vin.normal) : face;
    if (dot(N, face) < 0) N = -N;
    // Per pixel: the DS's own lighting equation -- emission, then per light
    // diffuse x colour x max(0, -L.N) plus ambient x colour -- at each pixel
    // with the interpolated normal, instead of at the vertices
    const uint mask = uint(vin.dif.w);
    if ((f.per_pixel != 0) && mask != 0 && length(vin.normal) > 0.1) {
        float3 lit = vin.emi.rgb;
        const float3 n = normalize(vin.normal);
        for (int i = 0; i < 4; ++i) {
            if ((mask & (1u << i)) == 0) continue;
            float d = max(0.0, -dot(f.light_dir[i].xyz, n));
            if ((f.cel != 0)) d = d > 0.55 ? 1.0 : d > 0.12 ? 0.55 : 0.15;   // banded, for the cartoon look
            lit += vin.dif.rgb * f.light_col[i].rgb * d + vin.amb.rgb * f.light_col[i].rgb;
        }
        // refining the DS's per-vertex light, never far below it: across a deep dip (a painting's ripple,
        // where Yoshi went in) the normals turn away from the light, and the pixels between went black
        // where the DS's own lighting -- per vertex, its colour here -- stays lit
        c.rgb = max(min(lit, 1.0), vin.color.rgb * 0.6);
    }
    if (f.mat_debug == 8) c.rgb = float3(1.0);   // debugging (SM64DS_MAT_DEBUG=8): the textures' own colours, unlit
    float cover = 1;
    // A round tree (one flat picture): its leaves rustle, the trunk below them still.
    // Nothing travels across it (a moving ripple reads as water): the crown's lobes
    // bob in place, each to its own beat, more toward the top; and small clumps of
    // leaves flicker lighter and darker on their own timing, as leaves turning in the
    // wind catch the light. vin.bary.x: the tree's phase (from where it stands).
    float glint = 0;
    if (b.rustle > 0) {
        const float2 p = vin.uv / b.texsize;
        const float end = b.rustle / 100.0, canopy = 1.0 - smoothstep(end - 0.14, end, p.y);
        const float t = b.time + vin.bary.x;
        const float gust = 0.5 + 0.5 * smoothstep(-0.3, 0.8, sin(t * 0.8 + 1.3 * sin(t * 0.31)));
        // the lobes: standing, a few across the crown (space and time apart)
        float2 o;
        o.x = sin(p.x * 6.0 + 1.1) * sin(t * 2.1 + 0.7) + 0.7 * sin(p.y * 7.0 + 2.3) * sin(t * 2.9 + 1.9)
            + 0.5 * sin((p.x + p.y) * 9.0) * sin(t * 4.3 + 0.4);
        o.y = 0.5 * sin(p.x * 8.0 + 0.4) * sin(t * 2.5 + 2.6) + 0.4 * sin(p.y * 6.0 + 1.7) * sin(t * 3.7);
        const float top = 1.0 - 0.6 * p.y;
        vin.uv += o * (canopy * gust * top * 0.4 * b.texsize.x / 64.0);
        // the clumps: a grid of about 7 texels a cell, each its own beat, blended smoothly
        const float2 g = p * 9.0, gi = floor(g), gf = g - gi, s = gf * gf * (3.0 - 2.0 * gf);
        float fla[4];
        for (int k = 0; k < 4; ++k) {
            const float2 cg = gi + float2(k & 1, k >> 1);
            const float h1 = frac(sin(dot(cg, float2(127.1, 311.7))) * 43758.55), h2 = frac(sin(dot(cg, float2(269.5, 183.3))) * 43758.55);
            fla[k] = sin(t * (3.0 + 4.0 * h1) + h2 * 6.2831853);
        }
        glint = canopy * gust * lerp(lerp(fla[0], fla[1], s.x), lerp(fla[2], fla[3], s.x), s.y);
    }
    if ((b.textured != 0)) {
        float4 t = tex.Sample(smp, vin.uv / b.texsize);   // stored premultiplied: filtering weighs by alpha
        // Opaque polygons cut out at half coverage: a filtered edge stays sharp
        // and smooth, and neither a decal's own colour (the castle windows'
        // green) nor a clear texel's shows at the rim. Translucent ones keep it.
        // Cut-out textures (fences, leaves, grilles) spread that half-coverage
        // edge over the pixel as coverage (alpha to coverage): MSAA smooths it
        // A translucent polygon with a cut-out texture (cutout 2: Peach's letter fading in, its signature
        // over the paper): cut at half coverage too, solid inside. Its soft upscaled rim blended with
        // what was behind the letter (the sky) and took the polygon ID there, so the paper -- the same
        // ID, drawn after -- left that rim as a blue outline round the signature.
        if (b.cutout == 1) {
            cover = saturate((t.a - 0.5) / max(fwidth(t.a), 1e-4) + 0.5);
            if (cover <= 0.0) discard;
        } else if (t.a < ((b.translucent != 0) ? 0.02 : 0.5)) discard;
        t.rgb /= max(t.a, 1e-3);
        if (!(b.translucent != 0)) t.a = 1;
        if (b.mode == 1) c = float4(lerp(c.rgb, t.rgb, t.a), c.a);   // decal
        else c = c * t;                                // modulate (toon/highlight approximated)
        c.rgb *= 1.0 + 0.09 * glint;
    }
    if (c.a <= 0.0) discard;
    // The texture's material map (the pack's mat/<key>.png, with Materials
    // on): R height (0.5 flat), G glow, B specular, A where the class's
    // effect applies. Without one: flat, no glow or specular, the class
    // everywhere -- as before.
    // Water with the pack's ripples (materials_override.json "water"): two
    // tiling wave normal maps drifting across its texture -- a broad swell
    // and a finer chop at a third the size, 110 degrees off and 1.6 times
    // faster -- bending the normal (the surface-gradient way, as the relief);
    // and a tint from the shallow to the deep colour by how much water lies
    // over what is beneath (thick: eye units, -1 unknown) and its clarity
    float3 Nw = N;
    const bool rippled = (b.pad != 0) && (b.water != 0) && (b.textured != 0);
    if (rippled) {
        const float sc = max(b.wpar.x, 1.0);
        const float2 d1 = float2(cos(b.wpar.z), sin(b.wpar.z));
        const float2 d2 = float2(cos(b.wpar.z + 1.9198622), sin(b.wpar.z + 1.9198622));
        const float2 sa = ra.Sample(s_linear_mip_repeat, (vin.uv - d1 * b.wpar.y * b.time) / sc).rg * 2.0 - 1.0;
        const float2 sb = rb.Sample(s_linear_mip_repeat, (vin.uv - d2 * b.wpar.y * 1.6 * b.time) / (sc / 3.0)).rg * 2.0 - 1.0;
        // rise per run along +u, +v; flatter toward edge-on, where a bent
        // normal only aliases into streaks
        const float ndv = abs(dot(N, SM64DS_TO_CAM));
        const float2 slope = b.wpar.w * (sa + 0.6 * sb) * smoothstep(0.03, 0.45, ndv);
        const float3 dpx = ddx(vin.eye), dpy = ddy(vin.eye);
        const float2 dsx = ddx(vin.uv), dsy = ddy(vin.uv);
        const float uv_area = abs(dsx.x * dsy.y - dsx.y * dsy.x);
        const float texel = sqrt(length(cross(dpx, dpy)) / max(uv_area, 1e-10));
        const float3 r1 = cross(dpy, N), r2 = cross(N, dpx);
        const float det = dot(dpx, r1);
        float3 sg = sign(det) * (dot(slope, dsx) * texel * r1 + dot(slope, dsy) * texel * r2) / max(abs(det), 1e-12);
        const float sl = length(sg);
        if (sl > 0.45) sg *= 0.45 / sl;
        if (uv_area > 1e-10) Nw = normalize(N - sg);
        if (thick > 0.0) {
            const float k = 1.0 - exp(-thick / (500.0 * max(b.wshallow.w, 0.05)));
            c.rgb = lerp(c.rgb, lerp(b.wshallow.rgb, b.wdeep.rgb, k), 0.55 * k);
            if ((b.translucent != 0)) c.a = lerp(c.a, 1.0, 0.45 * k);
        }
    }
    // Foam where the water is shallow over what lies beneath -- along shores, against walls and
    // round anything standing in it: a band that laps in and out, broken up by drifting noise.
    // Not over a model: a swimmer is all within the band's reach of the surface, so the foam covered
    // the whole body, near white (their own water ring is the wakes')
    if (thick > 2.0 && b.material == 3 && !over_model) {   // (under 2: its own edge, read back -- lines along its triangles)
        const float2 fu = vin.uv * 0.07;
        const float n = 0.6 * cnoise(fu * 3.0 + float2(b.time * 0.15, b.time * 0.1)) + 0.4 * cnoise(fu * 9.0 - b.time * 0.2);
        const float lap = 0.5 + 0.5 * sin(b.time * 1.3 + n * 4.0);
        const float edge = 70.0 * (0.55 + 0.45 * lap);
        const float near_shore = 1.0 - smoothstep(edge * 0.35, edge, thick);
        const float foam = near_shore * smoothstep(0.38, 0.55, n + 0.45 * near_shore);
        c.rgb = lerp(c.rgb, float3(0.95, 0.97, 1.0), foam * 0.85);
        if ((b.translucent != 0)) c.a = max(c.a, foam * 0.8);
    }
    if ((b.prints != 0) && (pr.n > 0 || pr.sink_col.w > 0.5) && !(b.translucent != 0)) {   // (and the soles of settled players)   // footprints pressed into sand or snow
        const float3 e = vin.eye - pr.t.xyz;
        const float2 fp = footprint(float3(dot(e, pr.r0.xyz), dot(e, pr.r1.xyz), dot(e, pr.r2.xyz)));
        // a dent, not a stain: the print as relief (down in the print, up in its rim),
        // lit by the scene's light -- the wall facing it bright, the far wall shaded --
        // the surface-gradient way, as the material relief
        const float hgt = (fp.x - 0.2 * fp.y) * 0.22;   // (the gradient's sign here: a dent reads as one)
        const float3 dpx = ddx(vin.eye), dpy = ddy(vin.eye);
        const float3 r1 = cross(dpy, N), r2 = cross(N, dpx);
        const float det = dot(dpx, r1);
        float3 sg = sign(det) * (ddx(hgt) * r1 + ddy(hgt) * r2) / max(abs(det), 1e-12);
        const float sl = length(sg);
        if (sl > 0.6) sg *= 0.6 / sl;
        const float3 Np = normalize(N - sg);
        const float3 Ls = normalize(f.sun.xyz);   // the world's sun (the game's light 0 turns with the camera)
        c.rgb *= clamp(1.0 + (pr.sink_col.w > 0.5 ? 1.1 : 0.75) * (dot(Np, Ls) - dot(N, Ls)), pr.sink_col.w > 0.5 ? 0.68 : 0.84, pr.sink_col.w > 0.5 ? 1.2 : 1.12) * (1.0 - 0.02 * fp.x);   // subtle
        // about each settled player's soles: the crease where the shoe meets the snow or sand in
        // shade, and the churned ground just round it (snow a touch brighter, sand darker)
        for (int k = 0; k < 40; ++k) {
            if (pr.foot[k].w < 0.01) continue;
            const float3 w3 = float3(dot(e, pr.r0.xyz), dot(e, pr.r1.xyz), dot(e, pr.r2.xyz));
            const float2 d = w3.xz - pr.foot[k].xy;
            if (abs(w3.y - pr.foot_e[k].z) > 3.0 || dot(d, d) > 100.0) continue;
            const float cs = cos(pr.foot[k].z), sn = sin(pr.foot[k].z);
            const float q = length(float2(d.x * cs + d.y * sn, -d.x * sn + d.y * cs) / max(pr.foot_e[k].xy, float2(0.2)));
            const float kk = saturate(pr.foot[k].w * 1.4);
            c.rgb *= 1.0 - 0.25 * kk * (1.0 - smoothstep(0.95, 1.35, q));   // the crease at the shoe
            const float churn = kk * smoothstep(1.0, 1.2, q) * (1.0 - smoothstep(1.4, 1.9, q)) * (0.5 + 0.5 * cnoise(w3.xz * 1.9 + 11.0));
            c.rgb *= pr.wake_n.w == 1 ? 1.0 + 0.1 * churn : 1.0 - 0.12 * churn;
        }
    }
    // Settled into snow or sand: a standing player's soles under its surface -- what is drawn
    // there (shoes, feet) takes the snow's or sand's colour up to the depth, its edge a little
    // uneven, lit like the ground about it
    if (false && pr.sink_col.w > 0.5 && !(b.translucent != 0) && !(b.prints != 0)) {   // (the models are lowered now: the floor hides the soles)
        const float3 e = vin.eye - pr.t.xyz;
        const float3 wp = float3(dot(e, pr.r0.xyz), dot(e, pr.r1.xyz), dot(e, pr.r2.xyz));
        for (int i = 0; i < 4; ++i) {
            const float depth = pr.sink[i].w;
            if (depth < 0.01) continue;
            const float3 d = wp - pr.sink[i].xyz;
            const float r = length(d.xz);
            if (r > 5.5 || d.y > depth + 0.3 || d.y < -1.0) continue;
            const float a = atan2(d.z, d.x);
            const float ragged = 0.1 * sin(a * 3.0 + 1.3) + 0.05 * sin(a * 7.0 + r * 1.7);   // soft lumps
            const float scover = (1.0 - smoothstep(depth - 0.35, depth + 0.1, d.y + ragged)) * (1.0 - smoothstep(4.5, 5.5, r));
            // the floor's own colour there, shaded as the floor by the feet is (in the player's own
            // shadow, darker still where it meets the ground)
            if (scover > 0.0) c.rgb = lerp(c.rgb, pr.sink_col.rgb * lerp(0.6, 0.78, saturate(d.y / max(depth, 0.05))), scover);
        }
    }
    // Lava's glow on what stands in it: the faces of rock and platforms just above a pool
    // take a faint orange light from below, strongest at the lava's line and on faces that
    // look down or across at it, gone a dozen units up or a cell or so back from its edge;
    // it breathes slowly as the lava does
    if (pr.lava_o.w > 0.5 && !(b.translucent != 0) && b.material != 5 && (b.pad != 0)) {
        const float3 e = vin.eye - pr.t.xyz;
        const float3 wp = float3(dot(e, pr.r0.xyz), dot(e, pr.r1.xyz), dot(e, pr.r2.xyz));
        const float3 nw = normalize(float3(dot(N, pr.r0.xyz), dot(N, pr.r1.xyz), dot(N, pr.r2.xyz)));
        const float2 g = wp.xz / 22.0 - pr.lava_o.xy - 0.5;
        const int2 gi = int2(floor(g + 0.5));
        float glow = 0;
        for (int dz = -2; dz <= 2; ++dz)
            for (int dx = -2; dx <= 2; ++dx) {
                const int2 c = gi + int2(dx, dz);
                if (any(c < 0) || any(c > 47)) continue;
                const int k = c.y * 48 + c.x;
                const float ly = pr.lava_g[k / 4][k % 4];
                if (ly < -1e8) continue;
                const float dh = wp.y - ly;
                if (dh < -3.0) continue;   // below the lava: nothing
                const float dxz = length(wp.xz - (float2(c) + pr.lava_o.xy + 0.5) * 22.0);
                glow = max(glow, exp(-max(dh, 0.0) / 10.0) * (1.0 - smoothstep(10.0, 27.0, dxz)));
            }
        if (f.mat_debug == 7) c.rgb = float3(glow * 3.0, saturate(0.5 - 0.5 * nw.y), 0);   // debugging: the glow (red), facing (green)
        if (glow > 0.002) {
            // walls, sides and overhangs only: a top facing the sky gets almost none (the lava often
            // carries on beneath a platform, and its light reaches a top only at a graze)
            const float face = lerp(0.55, 1.0, 1.0 - smoothstep(0.1, 0.55, nw.y));   // a top's rim by the open lava, walls more
            const float breathe = 0.85 + 0.15 * sin(b.time * 0.9 + wp.x * 0.013 + wp.z * 0.011);
            c.rgb += float3(1.0, 0.42, 0.1) * (0.45 * glow * face * breathe);
        }
    }
    if ((b.prints != 0) && pr.wake_n.w == 1 && !(b.translucent != 0)) {   // snow glints: tiny facets of ice that catch the light as the view moves
        const float3 e = vin.eye - pr.t.xyz;
        const float3 wp = float3(dot(e, pr.r0.xyz), dot(e, pr.r1.xyz), dot(e, pr.r2.xyz));
        const float2 g = wp.xz * 0.3;   // (game units here: cells about 3)
        const float px = length(fwidth(g));            // cells a pixel: none where they shrink below about two pixels
        const float near_k = 1 - smoothstep(0.25, 0.6, px);
        if (near_k > 0) {
            const float2 ip = floor(g), fp = frac(g) - 0.5;
            const uint hs = uint(int(ip.x) * 73856093) ^ uint(int(ip.y) * 19349663) ^ 0x5bd1e995u;
            if (ghash(hs) < 0.2) {
                const float3 jit = float3(ghash(hs + 1u), ghash(hs + 2u), ghash(hs + 3u)) - 0.5;
                // which way it is seen from, coarsely: a facet catches the light from a few of
                // these and not the rest, so the glints come and go as the view moves
                const float2 va = floor(float2(atan2(vin.eye.x, -vin.eye.z), atan2(vin.eye.y, -vin.eye.z)) * 14.0);
                const uint vk = uint(int(va.x) * 2654435761u) ^ uint(int(va.y) * 40503u);
                const float gl = smoothstep(0.86, 0.95, ghash(hs ^ vk));
                const float2 sp = fp + jit.xy * 0.4;   // a tiny four-pointed star
                const float spot = (1 - smoothstep(0.0, 0.22, length(sp))) + 0.5 * (1 - smoothstep(0.0, 0.03, min(abs(sp.x), abs(sp.y)))) * (1 - smoothstep(0.1, 0.35, length(sp)));
                c.rgb += float3(2.4, 2.5, 2.7) * gl * spot * near_k;
            }
        }
    }
    if (!(b.prints != 0) && pr.wet > 0.0 && !(b.translucent != 0) && b.material != 3 && b.material != 6) {   // wet prints on hard ground
        const float3 e = vin.eye - pr.t.xyz;
        c.rgb *= 1.0 - 0.3 * wet_print(float3(dot(e, pr.r0.xyz), dot(e, pr.r1.xyz), dot(e, pr.r2.xyz)));
    }
    const bool mapped = (b.textured != 0) && (b.matmap != 0) && (b.pad != 0);
    float4 mm = float4(0.5, 0.0, 0.0, 1.0);
    float3 Nr = N;
    const float3 L = key_light(vin.eye, b.material);   // the world's sun, in eye space (as material_fx's); indoors the lamps'
    if (mapped) {
        mm = mtex.Sample(smp, vin.uv / b.texsize);
        // relief: the height as a bump on the surface (the surface-gradient
        // method: no tangents), a full swing of about one DS texel deep
        const float3 dpx = ddx(vin.eye), dpy = ddy(vin.eye);
        const float2 dsx = ddx(vin.uv), dsy = ddy(vin.uv);
        // eye units per DS texel, by area (a stretched mapping -- a thin strip
        // with little texture across it -- would exaggerate the slope by the
        // stretch through a per-axis measure; the area's square root, by its
        // square root, and the tilt is capped besides)
        const float uv_area = abs(dsx.x * dsy.y - dsx.y * dsy.x);
        const float texel = sqrt(length(cross(dpx, dpy)) / max(uv_area, 1e-10));
        // flat is 128 (0.502), exactly: the slope from the map alone, the texel size
        // held constant (its estimate jumps across triangle edges and 2x2 quads, and
        // a near-flat map times it made speckled normals -- dots on Yoshi)
        // The height's slope from the map itself, in texture space -- central differences a mat
        // texel apart (wider where the pixel covers more), carried to the screen through the uv's
        // own derivatives -- not the screen derivatives of the filtered height: those are one
        // value per 2x2 pixels and, under bilinear filtering, one slope per map texel, so a steep
        // groove running across the screen at a slant came out as a row of steps (the pyramid's
        // block joints, the Bowser plates' bolt rims).
        uint mw, mh;
        mtex.GetDimensions(mw, mh);
        const float2 mts = float2(mw, mh);
        const float2 one = b.texsize / max(mts, float2(1.0));          // a map texel, in DS texels
        const float2 dd = max(one, max(abs(dsx), abs(dsy)) * 0.5);      // the step: a texel, or half the pixel's footprint
        const float2 uvn = vin.uv / b.texsize, dn = dd / b.texsize;
        const float gx = mtex.Sample(smp, uvn + float2(dn.x, 0)).r - mtex.Sample(smp, uvn - float2(dn.x, 0)).r;
        const float gy = mtex.Sample(smp, uvn + float2(0, dn.y)).r - mtex.Sample(smp, uvn - float2(0, dn.y)).r;
        const float2 g = float2(gx, gy) / (2.0 * dd);                  // height per DS texel
        const float hdx = dot(g, dsx), hdy = dot(g, dsy);                // ... per screen pixel
        const float3 r1 = cross(dpy, N), r2 = cross(N, dpx);
        const float det = dot(dpx, r1);
        float3 sg = sign(det) * (hdx * r1 + hdy * r2) * (texel * 1.2) / max(abs(det), 1e-12);   // surface gradient
        {   // none where the texture is stretched far more one way than the other: a model's narrow strip
            // of texture drawn across a wide face (the back of a Goomba's head) drew the map's grain as
            // stripes. The eye-space length of a texel along u and along v, from the uv's derivatives.
            const float jd = dsx.x * dsy.y - dsx.y * dsy.x;
            if (abs(jd) > 1e-12) {
                const float3 pu = (dpx * dsy.y - dpy * dsx.y) / jd, pv = (dpy * dsx.x - dpx * dsy.x) / jd;   // dP/du, dP/dv
                // the longest a texel is drawn over the shortest, whichever way it is pulled: a picture laid
                // slantwise along a strip (the castle's banisters) is stretched the same along u and along v
                const float E = dot(pu, pu), F = dot(pu, pv), G = dot(pv, pv);
                const float D = sqrt((E - G) * (E - G) + 4.0 * F * F);
                const float stretch = (E + G + D) / max(2.0 * length(cross(pu, pv)), 1e-6);
                sg *= 1.0 - smoothstep(2.5, 6.0, stretch);
            } else sg = float3(0.0);   // (no width of picture at all)
            // ... nor on a character's sheet where it is magnified far past its size elsewhere (a texel
            // over 2.5 eye units, gone by 5: the back of Wario's cap, a few texels across it): the
            // map's few height steps there came out as hard bands. (Scenery's texels are often that
            // big, and keep their relief.)
            if ((b.matid != 0)) sg *= 1.0 - smoothstep(2.5, 5.0, texel);
        }
        const float sl = length(sg);
        if (sl > 0.7) sg *= 0.7 / sl;                     // at most ~35 degrees of tilt
        if (uv_area > 1e-10) Nr = normalize(N - sg);
        // most scenery is lit in its vertex colours, with no normals for the
        // lights to use: the relief shades against the material light instead
        if (f.mat_debug != 1) c.rgb *= clamp(1.0 + 1.3 * (dot(Nr, L) - dot(N, L)), 0.55, 1.5);
        // specular: a glint where the map says the surface is shiny
        const float3 H = normalize(L + SM64DS_TO_CAM);
        if ((b.matid != 0)) {
            // Materials per texel (a character's sheet: cloth, skin, leather, metal, hair ...):
            // the map's alpha names each texel's material in steps of 32 (read unfiltered, so
            // two materials never blend into a third at their border), blue scales its shine.
            //   32 cloth   matte, a soft fuzzy rim             128 metal    its own highlight, a bright rim
            //   64 skin    soft, warm at the rim, a faint sheen 160 hair     a streaky sheen
            //   96 leather a broad smeared gloss                192 plastic  a tight gloss (rubber, enamel)
            //                                                   224 glossy   a wet hard glint (eyes)
            // (wrapped by hand as the picture is -- b.wrap: TEXIMAGE_PARAM's repeat s, t, flip s, t -- so
            // a sheet's mirrored half reads its own side's materials)
            float2 wu = vin.uv / b.texsize;
            for (int a = 0; a < 2; ++a) {
                if (((b.wrap >> a) & 1) == 0) continue;   // clamped: the sampler's edge does it
                wu[a] = ((b.wrap >> (a + 2)) & 1) != 0 ? 1.0 - abs(frac(wu[a] * 0.5) * 2.0 - 1.0) : frac(wu[a]);
            }
            const int id = int(mtex.SampleLevel(s_nearest, wu, 0).a * 255.0 + 0.5) / 32;
            // a glint no smaller than the pixel: where the normal turns within a pixel (a lead came's
            // edge in stained glass) the tight highlight widens -- at full sharpness it lit single
            // pixels white that jumped about as the camera moved (Peach's window: "flashing white pixels")
            const float3 dNx = ddx(Nr), dNy = ddy(Nr);
            const float nvar = max(dot(dNx, dNx), dot(dNy, dNy));
            const float3 Vv = SM64DS_TO_CAM;
            const float ndv = saturate(dot(Nr, Vv)), ndh = max(dot(Nr, H), 0.0), rim = pow(1.0 - ndv, 2.5);
            const float k = 0.5 + mm.b;   // blue: the texel's shine, 0.5 .. 1.5
            const float3 tint = lerp(float3(1), saturate(c.rgb * 1.7), 0.8);
            if (f.mat_debug != 2) switch (id) {
            case 1: c.rgb += c.rgb * 0.26 * rim + 0.035 * k * spec(ndh, 6, 0.95); break;
            case 2: c.rgb += float3(0.1, 0.035, 0.02) * rim + 0.18 * k * spec(ndh, 14, 0.6) * float3(1, 0.95, 0.9); break;
            case 3: c.rgb += 0.3 * k * lerp(float3(1), saturate(c.rgb * 1.6), 0.5) * spec(ndh, 20, 0.5) + c.rgb * 0.1 * rim; break;
            case 4: c.rgb = c.rgb * 0.92 + tint * (1.05 * k * spec(ndh, 48, 0.22) + 0.35 * rim); break;
            case 5: c.rgb += c.rgb * 0.62 * k * spec(ndh, 16, 0.5) * (0.6 + 0.4 * sin(vin.uv.x * 2.1 + vin.uv.y * 0.4)); break;
            case 6: c.rgb += 0.4 * k * spec(ndh, 40, 0.3); break;
            case 7: c.rgb += 0.9 * k * spec(ndh, 96, sqrt(0.0064 + 4.0 * nvar)); break;
            default: c.rgb += mm.b * lerp(float3(1), saturate(c.rgb * 1.6), 0.55) * spec(ndh, 32.0, b.rough) * 0.9; break;
            }
            if (f.mat_debug == 6) {   // debugging: each material its own colour
                const float3 cols[8] = {float3(0.3), float3(0.2, 0.4, 1), float3(1, 0.7, 0.5), float3(0.5, 0.3, 0.1),
                                        float3(1, 0.9, 0.2), float3(0.4, 0.2, 0.05), float3(0.2, 1, 0.4), float3(1, 1, 1)};
                c.rgb = cols[id & 7];
            }
        } else
        if (f.mat_debug != 2) c.rgb += mm.b * lerp(float3(1), saturate(c.rgb * 1.6), 0.55) * spec(max(dot(Nr, H), 0.0), 32.0, b.rough) * 0.9;
        if (f.mat_debug == 3) c.rgb = Nr * 0.5 + 0.5;
        if (f.mat_debug == 4) c.rgb = mm.rgb;
    }
    const int mclass = rippled ? 3 : b.material;   // the pack's water is water
    // Wakes: rings spreading from where the players and others move through the
    // water (pr.wake: world xyz, w seconds ago), each a travelling crest that bends
    // the surface and catches a little foam; gone after 2.5 s
    bool waked = false;
    if ((b.pad != 0) && mclass == 3 && pr.wake_n.x > 0) {
        const float3 e = vin.eye - pr.t.xyz;
        const float3 wp = float3(dot(e, pr.r0.xyz), dot(e, pr.r1.xyz), dot(e, pr.r2.xyz));
        float2 slope = float2(0);
        float foam = 0;
        for (int i = 0; i < pr.wake_n.x; ++i) {
            const float4 k = pr.wake[i];
            const float dy = wp.y - k.y;
            if (dy < -3.0 || dy > 14.0 || k.w > 2.5) continue;
            const float2 d = wp.xz - k.xz;
            const float r = length(d), R = 1.5 + k.w * 9.0;
            const float x = (r - R) / 1.6;
            const float amp = exp(-x * x) * (1.0 - k.w / 2.5);
            if (amp < 0.01) continue;
            slope += (r > 1e-3 ? d / r : float2(0)) * amp * sin(x * 2.4) * 1.3;
            foam = max(foam, amp * smoothstep(0.2, 0.0, abs(x + 0.3)) * (1.0 - k.w / 2.5));
        }
        if (dot(slope, slope) > 1e-6) {
            const float3 bend = slope.x * pr.r0.xyz + slope.y * pr.r2.xyz;   // world x, z -> eye
            Nw = normalize((rippled ? Nw : N) - bend);
            waked = true;
        }
        c.rgb = lerp(c.rgb, float3(0.95, 0.98, 1.0), 0.5 * foam);
    }
    if ((b.pad != 0) && mclass != 0 && mclass < 6) {
        const float3 fx = material_fx(c.rgb, mclass, vin.eye, mapped ? Nr : (rippled || waked) ? Nw : vin.normal, vin.uv, b.time, b.rough, rippled || waked, L);
        // (a round sprite's dome, bary.y 2: its picture is painted with its own highlight -- the effect at 40%)
        const float fx_k = vin.bary.y > 1.5 ? 0.4 : 1.0;
        c.rgb = mapped ? ((b.matid != 0) ? c.rgb : lerp(c.rgb, fx, mm.a * fx_k)) : lerp(c.rgb, fx, fx_k);   // (per-texel materials: shaded above)
    }
    // glow: brighter, a little past white for the bloom -- but its own colour kept: multiplied straight
    // through, a lamp's amber clipped to pale yellow-white (red and green both pinned at 1) and the
    // bloom spread that white about it. At most the brightest channel to 1.15, the others in proportion.
    // (lamps and flames, class 8; lava's glow as it was)
    if (mapped && mm.g > 0.002) {
        const float mx = max(max(c.r, c.g), max(c.b, 1e-4));
        c.rgb *= b.material == 8 ? min(1.0 + 1.6 * mm.g, max(1.0, 1.15 / mx)) : 1.0 + 1.6 * mm.g;
    }
    // A light shaft (class 7, added to the scene by _tri_add): fainter than the
    // DS's flat sheet, a touch over white for the bloom, and gone edge-on so the
    // sheet's plane never shows
    const bool shaft = (b.pad != 0) && b.material == 7;
    if (shaft) {
        const float facing = abs(dot(face, SM64DS_TO_CAM));
        // and soft at the sheet's outer edges (emi.w: which of this triangle's
        // edges, opposite each corner, no other shaft triangle shares)
        const float3 bc = float3(vin.bary, 1.0 - vin.bary.x - vin.bary.y);
        const int outer = int(vin.emi.w + 0.5);
        float rim = 1.0;
        for (int e = 0; e < 3; ++e)
            if ((outer & (1 << e)) != 0) rim = min(rim, smoothstep(0.0, 0.35, bc[e]));
        c.a *= 0.5 * smoothstep(0.08, 0.6, facing) * rim;
        c.rgb *= 1.9;
    }
    // Where the 3D grass and hedge leaves give out, their look carries on in the
    // surface: the tone of dense blades (a little darker, as they shade each
    // other), a fine fuzz of grassy flecks (gone where it would shimmer), and for
    // grass soft bands rolling in step with the blades' sway. Faded in as they thin.
    if (b.fuzz > 0 && !(b.translucent != 0)) {
        const float3 e = vin.eye - pr.t.xyz;
        const float3 wp = float3(dot(e, pr.r0.xyz), dot(e, pr.r1.xyz), dot(e, pr.r2.xyz));
        const float d = length(vin.eye);
        const bool hedge = b.fuzz == 2;
        float w = hedge ? smoothstep(110.0, 300.0, d) : smoothstep(b.fuzz_range * 0.3, b.fuzz_range * 0.62, d);
        if (b.fuzz == 3) w *= mapped ? smoothstep(0.4, 0.6, mm.a) : 0.0;   // part-grass: only its grass
        if (w > 0.001) {
            const float2 q = select(hedge, float2(wp.x + wp.z, wp.y), wp.xz);   // (select: as ?: it was summed a hair differently)
            const float fw = length(fwidth(q));
            const float fine = 1.0 - smoothstep(0.6, 2.2, fw / 2.5);      // the fleck size against the pixel
            const float mid = 1.0 - smoothstep(0.6, 2.2, fw / 9.0);
            const float n1 = cnoise(q / 2.5), n2 = cnoise(q / 9.0 + 31.0);
            float k = lerp(1.0, hedge ? 0.86 : 0.9, w);
            k *= 1.0 + w * ((hedge ? 0.16 : 0.11) * fine * (n1 - 0.5) * 2.0 + 0.07 * mid * (n2 - 0.5) * 2.0);
            if (!hedge) k *= 1.0 + w * 0.05 * sin(b.time * 1.6 + wp.x * 0.07 + wp.z * 0.05);
            c.rgb *= k;
        }
    }
    if (pr.storm.x > 0.0)   // a lightning flash: everything lit up a moment, cold blue-white
        c.rgb = c.rgb * (1.0 + 1.8 * pr.storm.x) + pr.storm.x * 0.12 * float3(0.75, 0.85, 1.0);
    if (pr.clouds > 0.0 && b.material != 6 && !shaft) {   // a cloud's shadow passing over
        const float3 e = vin.eye - pr.t.xyz;
        const float2 xz = float2(dot(e, pr.r0.xyz), dot(e, pr.r2.xyz));
        const float sh = cloud_shade(xz, pr.time, pr.clouds);
        if (pr.wake_n.w == 2) {   // Rainbow Ride: each cloud's shadow tinted, the hue drifting across them
            const float k = (1.0 - sh) / max(pr.clouds, 1e-3);
            const float hue = frac(xz.x / 700.0 + xz.y / 1100.0 + pr.time * 0.02);
            float3 tint = 0.5 + 0.5 * cos(6.2832 * (hue + float3(0.0, 0.33, 0.67)));
            tint /= max(dot(tint, float3(0.3, 0.59, 0.11)), 0.2);   // the hue alone, no darker or lighter
            c.rgb *= sh * lerp(float3(1.0), tint, 0.22 * k);
        } else
        c.rgb *= sh;
    }
    if (!(b.translucent != 0) && b.material != 6 && !shaft && (pr.wake_n.y > 0 || pr.wake_n.z > 0)) {
        const float3 e = vin.eye - pr.t.xyz;
        const float3 wp = float3(dot(e, pr.r0.xyz), dot(e, pr.r1.xyz), dot(e, pr.r2.xyz));
        // under water: the surface's focused light dancing on the floor, fading with depth
        if (b.material != 3)
            for (int i = 0; i < pr.wake_n.y; ++i) {
                const float4 bx = pr.wbox[i];
                const float depth = pr.wlev[i].x - wp.y;
                if (depth < 0.5 || depth > 160.0 || wp.x < bx.x || wp.x > bx.z || wp.z < bx.y || wp.z > bx.w) continue;
                const float k = caustic(wp.xz, pr.time) * smoothstep(0.5, 4.0, depth) * (1.0 - smoothstep(60.0, 160.0, depth));
                c.rgb *= 1.0 + 0.55 * k;
                break;
            }
        // lamps, flames and lava light what is about them (not themselves: a lamp's own panes, at its
        // light's centre, were brightened twice over)
        float3 add = float3(0);
        if (b.material != 8)
        for (int i = 0; i < pr.wake_n.z; ++i) {
            const float3 L = pr.lpos[i].xyz - vin.eye;
            const float d = length(L), R = pr.lpos[i].w;
            if (d >= R) continue;
            const float fall = (1.0 - d / R) * (1.0 - d / R);
            float flick = 1.0;
            if (pr.lcol[i].w > 0.5) {   // a candle's or a torch's: wavering, each its own
                const float ph = (pr.lcol[i].w - 1.0) * 40.0, t = pr.time;
                flick = 0.84 + 0.1 * sin(t * 7.3 + ph) + 0.06 * sin(t * 17.9 + ph * 2.3) + 0.04 * sin(t * 31.1 + ph * 0.7);
            }
            add += pr.lcol[i].rgb * fall * flick * (0.35 + 0.65 * max(dot(N, L / max(d, 1e-3)), 0.0));
        }
        c.rgb *= 1.0 + add;
    }
    if (f.mat_debug == 5) {   // debugging: the clouds' strength (red) and their shade (green)
        const float3 e = vin.eye - pr.t.xyz;
        c.rgb = float3(pr.clouds * 4.0, cloud_shade(float2(dot(e, pr.r0.xyz), dot(e, pr.r2.xyz)), pr.time, 1.0), 0);
    }
    // Rim lighting (Graphics -> Rim lighting; the pick from modern Mario games): a soft light round the edges of
    // the lit models -- characters, enemies, items -- where their surface turns away from the camera, brighter on the
    // side the light comes from, as Odyssey's and 3D World's. The scenery (not lit by the DS's lights) has none
    if (f.rim.w > 0.0 && mask != 0 && length(vin.normal) > 0.1) {
        const float ndv = saturate(dot(N, SM64DS_TO_CAM));
        const float edge = pow(1.0 - ndv, 2.5) * smoothstep(0.0, 0.06, ndv);   // (the outline's last pixels eased in: a hard halo there flickers)
        const float side = 0.45 + 0.55 * saturate(dot(N, f.sun.xyz) + 0.3);
        c.rgb += f.rim.rgb * (edge * side * f.rim.w * c.a);
    }
    // The DS's fog: by the 15-bit depth, FOG_OFFSET and steps of 0x400 >>
    // FOG_SHIFT through the 32-entry density table (0..127, interpolated)
    if ((f.fog_on != 0) && vin.amb.w > 0.5) {
        // a W-buffered frame (SWAP_BUFFERS bit 1) stores W (20.12) as its depth: 15 bits are W * 8
        const float depth = (f.wbuffer != 0) ? vin.wc * 8.0 : vin.pos.z * 32767.0;
        const float t = (depth - f.fog_offset) / f.fog_step - 1.0;
        const int i0 = clamp(int(floor(t)), 0, 31), i1 = clamp(i0 + 1, 0, 31);
        const float dens = t <= 0 ? f.fog_table[0] : t >= 31 ? f.fog_table[31]
                                  : lerp(f.fog_table[i0], f.fog_table[i1], frac(t));
        const float k = clamp(dens / 128.0, 0.0, 1.0);
        if (shaft) c.a *= 1.0 - k;   // added light fades into the fog, never takes its colour
        else {
            if (!(f.fog_alpha_only != 0)) c.rgb = lerp(c.rgb, f.fog_color.rgb, k);
            c.a = lerp(c.a, f.fog_color.a, k);
        }
    }
    // a small see-through thing right at the camera -- the dust and smoke the game puffs out by him: faded out over
    // the last 30 view units before the lens (the build marks them: emi.w -10). Pressed to a wall in Whomp's Fortress,
    // the camera sat in his dust, each puff a pale sheet over the whole view, one with a hard edge across it
    if (vin.emi.w < -5.0) c.a *= smoothstep(6.0, 30.0, length(vin.eye));
    F3 o;
    o.color = c;
    if (b.cutout == 1) o.color.a = cover;   // the coverage (the pipeline writes alpha 1)
    o.cov = float4(1, 1, 1, o.color.a);
    // the class for the post effects (reflections, heat haze) only where the map applies it
    o.pos = float4(vin.eye, 1.0 + float(mapped && mm.a < 0.5 ? 0 : mclass));
    // water and ice: the depth beneath kept in w's fraction (under the class's rounding), for the
    // pixel's other sample groups (tri_water_fs): 0.02 .. 0.42, as thick / (thick + 20); below the class over a model
    if ((b.translucent != 0) && thick >= 0.0 && (o.pos.w > 3.5 && o.pos.w < 5.5)) o.pos.w += (over_model ? -1.0 : 1.0) * (0.02 + 0.4 * thick / (thick + 20.0));
    // w: 0.5 translucent, else 1 + 64 x the map's gloss (B) for the traced
    // reflections, and then the normal's length 1 + roughness:
    // both still mean something where MSAA averages an edge
    const float gloss = mapped && !(b.translucent != 0) ? mm.b : 0.0;
    // A model with its own normals (characters, enemies) hands on its smooth normal, marked
    // (w 0.95, or w negative when glossy): the face's flat one made the ray-traced AO and
    // shadows shade each face on its own
    const bool own_n = !rippled && !(b.translucent != 0) && length(vin.normal) > 0.1;
    if (own_n) o.pos.w += 0.4;   // ... and in pos.w's fraction, for the water drawn over it (tri_water_fs: no foam)
    // plain scenery: how far its smooth surface turns toward the sun (-1..1), x 0.3 in pos.w's
    // fraction (it averages true over an edge's samples); marked by the normal's length 2
    const int wcls = int(o.pos.w + 0.5) - 1;
    const bool sm_sun = !own_n && !rippled && !(b.translucent != 0) && gloss <= 0.004 && f.sun.w < 0.5 && length(vin.snormal) > 0.1 &&
                        wcls != 3 && wcls != 4 && wcls != 6;
    if (sm_sun) {
        float3 Ns = normalize(vin.snormal);
        if (dot(Ns, face) < 0) Ns = -Ns;
        o.pos.w += 0.3 * clamp(dot(Ns, normalize(f.sun.xyz)), -1.0, 1.0);
    }
    o.nrm = gloss > 0.004 ? float4((own_n ? N : face) * (1.0 + (b.rough < 0 ? 0.5 : b.rough)), (1.0 + 64.0 * gloss) * (own_n ? -1.0 : 1.0))
                          : own_n
                                ? float4(N, 0.95)
                                : float4(rippled ? normalize(N + (Nw - N) * 0.5) : face * (sm_sun ? 2.0 : 1.0), (b.translucent != 0) ? 0.5 : 1.0);   // ripples bend the reflections (half as much)
    return o;
}
