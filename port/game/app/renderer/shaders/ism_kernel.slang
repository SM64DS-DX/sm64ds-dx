// Shadow mapped indoors (whatever Shadows says; the DS's blobs only
// with DS blobs): what Ray traced does there, from depth maps. No sun indoors; instead, as rt_kernel's flags 32 and 16:
// - what stands close overhead shades the floor under it (a character, an enemy, a table): four depth layers drawn
//   from straight below (ov_vs), round where the camera looks, starting just over the floors in view (ov_recv_kernel:
//   from the very bottom, the basement under the lobby took them all) -- each the next one up (ov_peel_fs) -- each
//   upward-facing point taking the lowest of them over it, darker the nearer (within 32 units, rt_kernel's reach: the
//   ceiling is out of it), nine taps round it, each within rt_kernel's narrow cone;
// - each of the four nearest lamps: what stands between a point and the lamp takes its light away again (exactly what
//   it added: nothing is darker than without the lamp) -- a cube of depth maps round each lamp (lamp_vs);
// - the straight-down map for what is in the air, as outdoors.
// (Was post_lamps.metal.)
#include "../shader_types.h"   // the structs the C++ reads too (SMParams, ISMParams)
import post_common;
import samplers;
#include "shadow_common.slang"

Texture2D<float4> color : register(t0);
Texture2D<float4> pos : register(t1);
Texture2D<float4> nrm : register(t2);
WTexture2D<float4> out : register(u3);   // (Slang gives a write texture the first free slot: 3 here)
Texture2DArray<float> sm : register(t4);
Texture2D<float> cov : register(t10);   // how much see-through is drawn over this pixel's surface (pass3d's cover)
Texture2D<float> ova : register(t5);
Texture2D<float> ovb : register(t6);
Texture2DArray<float> lm : register(t7);
Texture2D<float> ovc : register(t8);
Texture2D<float> ovd : register(t9);
ConstantBuffer<SMParams> p : register(b0);
ConstantBuffer<ISMParams> q : register(b1);

// a cube face's frame: forward, right, up (the host's lamp matrices use the same)
static const float3 kFaceF[6] = {float3(1, 0, 0), float3(-1, 0, 0), float3(0, 1, 0), float3(0, -1, 0), float3(0, 0, 1), float3(0, 0, -1)};
static const float3 kFaceR[6] = {float3(0, 0, -1), float3(0, 0, 1), float3(1, 0, 0), float3(1, 0, 0), float3(1, 0, 0), float3(-1, 0, 0)};
static const float3 kFaceU[6] = {float3(0, 1, 0), float3(0, 1, 0), float3(0, 0, -1), float3(0, 0, 1), float3(0, 1, 0), float3(0, 1, 0)};

[shader("compute")] [numthreads(16, 16, 1)]
void ism_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dim = dims(out);
    if (gid.x >= dim.x || gid.y >= dim.y) return;
    const float4 c = color.Load(int3(gid, 0));
    const float4 P4 = pos.Load(int3(gid, 0)), N4r = nrm.Load(int3(gid, 0));
    const float4 N4 = float4(N4r.xyz, abs(N4r.w));
    const int cls = int(P4.w + 0.5) - 1;
    if (cls < 0 || cls == 6 || N4.w <= 0.9) { out.Store(int2(gid), c); return; }
    const float3 P = P4.xyz;
    float3 N = unit_normal(N4.xyz, P);
    const bool smooth_n = N4r.w < -0.5 || (N4.w > 0.9 && N4.w < 0.99);
    if (dot(N, -normalize(P)) < 0 && !smooth_n) N = -N;
    const float3 d = P - p.wt.xyz;
    const float3 W = float3(dot(p.w0.xyz, d), dot(p.w1.xyz, d), dot(p.w2.xyz, d));
    const float3 Nw = normalize(float3(dot(p.w0.xyz, N), dot(p.w1.xyz, N), dot(p.w2.xyz, N)));
    const float bias = p.bias * (1.0 + length(P) * 0.002) * (smooth_n ? 2.0 : 1.0);
    float shade = 1.0;
    float dbg_ov = 0, dbg_in = 0, dbg_h = 0;   // (SM64DS_ISM_DEBUG: r the overhead's darkening, g in its maps, b the height it found)
    // the lamps
    for (uint i = 0; i < uint(q.lp.z); ++i) {
        const float3 Lv = q.lamp[i].xyz - W;
        const float dl = length(Lv), R = q.lamp[i].w;
        if (dl >= R || dl < 2.0) continue;
        const float3 L = Lv / dl;
        const float ndl = dot(Nw, L);
        if (ndl <= 0.02) continue;
        float fall = 1.0 - dl / R;
        fall *= fall;
        const float add = 0.62 * fall * (0.35 + 0.65 * ndl);   // the lamp's light here (tri_shade's)
        float lit = 1.0;
        const float3 dd = (W + Nw * bias) - q.lamp[i].xyz;
        const float3 ad = abs(dd);
        const uint f = ad.x >= ad.y && ad.x >= ad.z ? (dd.x > 0 ? 0u : 1u) : ad.y >= ad.z ? (dd.y > 0 ? 2u : 3u) : (dd.z > 0 ? 4u : 5u);
        const float z = dot(kFaceF[f], dd);
        const float n = q.lp.x, fr = R;
        if (z > n + 1.0) {
            const float2 xy = float2(dot(kFaceR[f], dd), dot(kFaceU[f], dd)) / z;
            const float2 uv = float2(xy.x * 0.5 + 0.5, 0.5 - xy.y * 0.5);
            const float dep = fr / (fr - n) - fr * n / ((fr - n) * z);
            const float t = 1.5 / q.lp.y;
            lit = 0;
            for (int y = -1; y <= 1; ++y)
                for (int x = -1; x <= 1; ++x)
                    lit += lm.SampleCmp(s_cmp, float3(uv + float2(x, y) * t, float(i * 6u + f)), dep);
            lit /= 9.0;
        }
        shade *= (1.0 + add * lit) / (1.0 + add);
    }
    // what stands close overhead
    const float upw = smoothstep(0.3, 0.7, Nw.y);
    if (q.lp.w > 0.5 && upw > 0.0) {
        const float4 oc = mul(float4(W, 1.0), q.ov);   // (Metal's q.ov * v)
        const float2 uv = float2(oc.x * 0.5 + 0.5, 0.5 - oc.y * 0.5);
        const float e = max(abs(oc.x), abs(oc.y));
        if (e < 0.98) {
            const float base = W.y + bias + 0.5;
            // (rt_kernel's narrow cone, blurred by its denoiser: about 5 units across)
            const float spread = 2.5 / (2.0 * q.ovr.x);
            float occ = 0, taps = 0;
            for (int k = 0; k < 9; ++k) {
                const float2 o = k == 0 ? float2(0) : float2(cos(float(k) * 0.785398), sin(float(k) * 0.785398)) * ((k & 1) != 0 ? 1.0 : 0.55);
                const float2 u2 = uv + o * spread;
                const float rk = k == 0 ? 0.0 : ((k & 1) != 0 ? 2.5 : 1.375);   // (o's length in world units)
                // (this point's own surface there, if it slopes: o * 2.5 is the tap's way in the world, x and z -- a
                // banister's slope found itself higher up beside each point and shaded itself)
                const float rise = max(0.0, -(Nw.x * o.x + Nw.z * o.y) * 2.5 / max(Nw.y, 0.3)) + rk * 0.5 * length(Nw.xz) / max(Nw.y, 0.3);
                // the 2x2 texels round it in each layer, blended (one texel's answer alone was blocky)
                const float4 g[4] = {ova.Gather(s_nearest, u2), ovb.Gather(s_nearest, u2), ovc.Gather(s_nearest, u2), ovd.Gather(s_nearest, u2)};
                const float2 f = frac(u2 * q.ovr.y - 0.5);
                const float4 wq = float4((1.0 - f.x) * f.y, f.x * f.y, f.x * (1.0 - f.y), (1.0 - f.x) * (1.0 - f.y));   // (gather's order)
                for (int cc = 0; cc < 4; ++cc) {
                    // the lowest of the four layers that stands above this point: what a ray straight up meets first (seen
                    // from below: the floor, then a character's feet -- from above, his head and body took all four)
                    float hh = -1e9;
                    float hh2 = 1e9;
                    for (int l = 0; l < 4; ++l) {
                        const float dl = g[l][cc];
                        const float hl = dl < 1.0 ? q.ovr.w + dl * q.ovr.z : -1e9;
                        // (what lies no more than 3 units over an up-facing floor is passed, as rt_kernel's thin_layer: the
                        // carpet's sheet that runs on under the floor past its edge left a dark wedge beside the lobby's carpet)
                        if (hl > base + rise && !(Nw.y > 0.9 && hl - W.y < 3.0)) hh2 = min(hh2, hl);
                    }
                    if (hh2 < 1e8) hh = hh2;
                    const float h = hh - W.y - rise;
                    if (k == 0 && cc == 0) dbg_h = hh < -1e8 ? 0.0 : saturate(h / 64.0) * 0.8 + 0.2;
                    // (a tap off to the side counts only within rt_kernel's cone, widened by its denoiser's blur: the
                    // top of a step beside its foot is not over it): one outside it is left out (not a miss -- a foot 4 units
                    // up, only the middle tap in its cone, shaded a ninth as much as rt_kernel's)
                    if (h > 0.0 && h < 32.0) {
                        if (rk <= 0.08 * h + 1.5) { occ += (1.0 - h / 32.0) * wq[cc]; taps += wq[cc]; }
                    } else
                        taps += wq[cc];
                }
            }
            occ /= max(taps, 1e-3);
            shade *= 1.0 - 0.55 * saturate(occ * 1.6) * upw * (1.0 - smoothstep(0.85, 0.98, e));   // (rt_kernel's 0.55, no darker; x1.6: as dark round a character as it after its denoiser, measured in two rooms)
            dbg_ov = occ; dbg_in = 1;
        }
    }
    // what is in the air: straight down (as smap_kernel)
    if (p.down_on > 0.5 && upw > 0.0) {
        const float3 W2 = W + float3(0, p.bias * 2.0, 0);
        bool in2 = false;
        const float ld = sm_lit(sm, W2, Nw, p, 2, in2);
        shade *= 1.0 - (1.0 - ld) * p.strength * upw;
    }
    if ((int(q.lp.w) & 2) != 0) { out.Store(int2(gid), float4(dbg_ov * 2.0, dbg_in * 0.3, dbg_h, 1)); return; }
    // a see-through thing in front (a puff of smoke, glass) is not the surface the shadow falls on: the shade eased by
    // how much it covers (exact for a cover of 0 or 1; between, the mix shaded as a whole by the part let through)
    shade = lerp(shade, 1.0, cov.Load(int3(gid, 0)));
    out.Store(int2(gid), float4(c.rgb * shade, c.a));
}
