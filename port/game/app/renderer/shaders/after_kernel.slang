// The after-effects in one pass (each a whole-picture read and write of its own had cost 1.85 ms all told at
// 3024x1964, in Whomp's Fortress; together with the quarter-size blur, 0.96), in this order:
// - the screen-space occlusion (aop.x 1), each pixel from the four nearest at its own distance;
// - depth of field's mix (f.x 1);
// - the silhouette through walls (f.y 1; Graphics -> Silhouette through walls): where the scenery's surface stands
//   nearer than the players' own nearest (the player depth, eye z; 0 none there), a frosted pale-blue silhouette with a
//   light edge, as modern Mario games show a hidden Mario, once a good part of them is hidden -- their own parts hiding each other, grass blades and hedge
//   leaves (nrm w 0.996, 0.9945), the meadow's flowers and tufts (facing the camera, (0, 0, 1, 1)) and butterflies
//   (w 1 + 1/1024) show nothing;
// - the Bounce games' chosen Mario's glow (f.w 1), or the menus' gold stars' haze (f.w 2; Display -> Menu star glow);
// - eye adaptation (aop.y 1; Graphics -> Eye adaptation): adapt_kernel's exposure;
// - the level's colour look (f.z 1; Graphics -> Colour grading), as Odyssey's kingdoms: saturation, contrast about
//   mid-grey (HDR highlights past 1 kept), a lift of the shadows, a tint into the shadows and one into the highlights.
// d: the focus, ramp, strength; g: the level's grade, scaled. (Was post_after.metal.)
import post_common;
import post_after_common;
import samplers;
import sil_common;

struct Grade { float4 v[3]; };
struct Who { float4 pl[4]; };
Texture2D<float4> src : register(t0);
Texture2D<float4> pos : register(t1);
Texture2D<float4> blur : register(t2);
Texture2D<float4> pz : register(t3);
Texture2D<float4> nrm : register(t4);
WTexture2D<float4> dst : register(u5);
WTexture2D<float4> gout : register(u6);
Texture2D<float4> aot : register(t7);   // the screen-space occlusion, half size (ssao_resolve_kernel)
ConstantBuffer<float4> d : register(b0);
ConstantBuffer<Grade> g : register(b1);
ConstantBuffer<uint4> f : register(b2);
ConstantBuffer<float4> aop : register(b3);   // x: aot on; y: eye adaptation on (adt's w, stops)
ConstantBuffer<Who> sw : register(b4);   // the players' places, eye space (sil_whose)
StructuredBuffer<uint> sn : register(t5);   // each one's pixels, all and hidden (sil_share_kernel's; Metal buffer 5)
Texture2D<float4> adt : register(t8);   // eye adaptation's 1x1 (adapt_kernel)

float3 graded(float3 x) {
    x = max(x, 0.0);
    const float3 lo = min(x, 1.0);
    const float l = dot(lo, float3(0.2126, 0.7152, 0.0722));
    float3 y = max(lerp(float3(l), lo, g.v[0].x), 0.0);
    y = max(y + (y - 0.45) * (g.v[0].y - 1.0), 0.0);
    y += g.v[0].z * (1.0 - saturate(y)) * (1.0 - saturate(y));
    const float ws = (1.0 - l) * (1.0 - l), wh = l * l;
    y *= lerp(float3(1.0), g.v[1].rgb, ws) * lerp(float3(1.0), g.v[2].rgb, wh);
    return y + (x - lo);
}

// a menu star's pixel (f.w 2; pz -2 a star model, -1 the file boards' star, its drawn shape, build_setup.cpp): a star model's
// every pixel; of the boards' star the gold ones (the picture's colours as stored: its outline and eyes too dark)
bool menu_star_at(int2 q) {
    const float p = pz.Load(int3(q, 0)).r;
    if (p == 0.0) return false;
    if (p < -1.5) return true;
    const float3 s = src.Load(int3(q, 0)).rgb;
    const float m = max(s.r, s.g);
    return m > 0.55 && s.b < 0.5 * m && s.g > 0.4 * s.r;
}

[shader("compute")] [numthreads(16, 16, 1)]
void after_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dd = dims(dst);
    const uint w = dd.x, h = dd.y;
    if (gid.x >= w || gid.y >= h) return;
    float4 c = src.Load(int3(gid, 0));
    const float4 P = pos.Load(int3(gid, 0));
    if (aop.x > 0.5 && P.w > 0.5 && !(P.w > 6.5 && P.w < 7.5)) {   // the screen-space occlusion: the four nearest at this distance
        const uint2 ad = dims(aot);
        const float2 u = float2(gid) * 0.5;   // (texel q: pixel 2q's)
        const int2 b = int2(floor(u));
        const float2 fr = u - float2(b);
        const float z = length(P.xyz), tol = 0.03 * z + 0.5;
        float s = 0, ws = 0;
        for (int k = 0; k < 4; ++k) {
            const int2 q = clamp(b + int2(k & 1, k >> 1), int2(0), int2(ad) - 1);
            const float4 H = aot.Load(int3(q, 0));
            if (abs(H.y - z) > tol) continue;
            const float bw = ((k & 1) != 0 ? fr.x : 1.0 - fr.x) * ((k >> 1) != 0 ? fr.y : 1.0 - fr.y) + 1e-3;
            s += H.x * bw; ws += bw;
        }
        const float a = ws > 0 ? s / ws : 1.0;
        // (grass takes none of its ground's: a blade stands up out of it -- as with the traced occlusion)
        if (a < 0.999) {
            const float nw = nrm.Load(int3(gid, 0)).w;
            if (!(nw > 0.993 && nw < 0.999)) c.rgb *= a;
        }
    }
    if (f.x != 0) {   // depth of field
        const float k = dof_w(P, d) * d.z;
        if (k > 0.001) {
            const float4 b = blur.SampleLevel(s_linear, (float2(gid) + 0.5) / float2(w, h), 0);
            c.rgb = lerp(c.rgb, b.rgb / max(b.a, 1e-4), k * saturate(b.a * 3.0));
        }
    }
    if (f.y != 0) {   // the silhouette through walls
        const float z = pz.Load(int3(gid, 0)).r;
        if (z != 0.0 && P.w != 0.0 && sil_hidden(int2(gid), pos, nrm, pz)) {
            // only when a good part of the player is hidden (sil_share_kernel), coming in between 45% and 70%:
            // with only their feet behind a rise, or a post across them, there is no losing them
            const int who = sil_whose(P, z, sw.pl);
            const float on = smoothstep(0.45, 0.70, float(sn[who * 2 + 1]) / max(float(sn[who * 2]), 1.0));
            if (on > 0.0) {
                // (frosted, not a dark cut-out, which was harsh behind kelp: the
                //  scenery in front, lifted to a pale blue, its own light and shade kept, so the player reads as behind
                //  it; a light edge some 4 pixels wide at 1080 lines, softening inward)
                const float e1 = max(1.0, float(h) / 540.0), e2 = e1 * 1.8;
                float ed = 0.0;   // 1 at the outline, 0.55 a little in
                for (int k = 0; k < 8 && ed < 1.0; ++k) {
                    const float ang = float(k) * 0.7853982;
                    for (int r = 0; r < 2; ++r) {
                        const int2 q = int2(float2(gid) + float2(cos(ang), sin(ang)) * (r == 0 ? e1 : e2) + 0.5);
                        if (q.x < 0 || q.y < 0 || q.x >= int(w) || q.y >= int(h) || pz.Load(int3(q, 0)).r == 0.0) { ed = max(ed, r == 0 ? 1.0 : 0.55); break; }
                    }
                }
                const float lum = dot(c.rgb, float3(0.2126, 0.7152, 0.0722));
                const float3 fill = lerp(c.rgb, float3(0.10, 0.16, 0.32) + lum * float3(0.55, 0.70, 1.05), 0.55);
                c.rgb = lerp(c.rgb, lerp(fill, float3(0.70, 0.82, 1.0), ed * 0.85), on);
            }
        }
    }
    if (f.w != 0) {   // the Bounce games' chosen Mario (a glow tight around their outline): round
        // his outline outside him (pz: his depth, 0 elsewhere), a soft white glow some three DS dots out, strongest
        // against him -- and the glow alone into gout: the frame after shows the touch screen as the DS's capture of
        // this one, and the renderer lays it over that
        // (the menus' stars, f.w 2: a gold haze, wider and fainter -- seen on the star select's white as a warm halo)
        const bool gold = f.w == 2;
        const float3 G = gold ? float3(1.0, 0.76, 0.28) : float3(1.0, 0.98, 0.86);
        const int steps = gold ? 6 : 4;
        float ga = 0.0;
        // (gold: not on the star, nor on the dark outline drawn round the boards' star -- it stays crisp)
        if (gold ? !menu_star_at(int2(gid)) && !(pz.Load(int3(gid, 0)).r != 0.0 && dot(c.rgb, float3(0.2126, 0.7152, 0.0722)) < 0.45)
                 : pz.Load(int3(gid, 0)).r == 0.0) {
            const float R = gold ? max(5.0, float(h) * 6.0 / 192.0) : max(3.0, float(h) * 3.0 / 192.0);
            float dmin = 1e9;
            for (int r = 1; r <= steps; ++r) {
                const float rad = R * float(r) / float(steps);
                if (rad >= dmin) break;
                for (int k = 0; k < 16; ++k) {
                    const float ang = float(k) * 0.3926991;
                    const int2 q = int2(float2(gid) + float2(cos(ang), sin(ang)) * rad);
                    if (q.x < 0 || q.y < 0 || q.x >= int(w) || q.y >= int(h)) continue;
                    if (gold ? menu_star_at(q) : pz.Load(int3(q, 0)).r != 0.0) { dmin = rad; break; }
                }
            }
            if (dmin < 1e8) {
                const float a = 1.0 - (dmin - R / float(steps)) / R;
                ga = gold ? saturate(a * a) * 0.42 : saturate(a * a) * 0.9;
                // over the 3D's own coverage too: where nothing 3D is drawn (alpha 0 -- Trampoline Time's tower is 2D)
                // the glow alone, else it never showed but in the capture's overlay
                const float na = ga + c.a * (1.0 - ga);
                c.rgb = na > 1e-4 ? (G * ga + c.rgb * c.a * (1.0 - ga)) / na : G;
                c.a = na;
            }
        }
        gout.Store(int2(gid), float4(G * ga, ga));
    }
    // eye adaptation (Graphics -> Eye adaptation): the exposure the eye, catching up, sees the picture at (adapt_kernel;
    // the colours as stored, about gamma 2.2)
    if (aop.y > 0.5) c.rgb *= exp2(adt.Load(int3(0, 0, 0)).w / 2.2);
    if (f.z != 0) c.rgb = graded(c.rgb);   // the level's colour look
    dst.Store(int2(gid), c);
}
