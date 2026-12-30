// Under water (the camera below the surface): what the DS shows only as a colour change.
//   absorption  the water swallows red first, then green, with distance: far scenery sinks into the water's own
//               colour, what is near (the swimmer, a coin by him) stays clear
//   depth       lower down is dimmer and cooler; the shallows just under the surface brighter
//   shafts      a short march along the view through slanted beams of light from the surface, strongest just under it
//               (none with no surface over it: the sunken ship)
//   shimmer     faint on what is far, a stronger ripple a moment as the camera goes under
// wp.a: time, seconds since going under, pixels per DS pixel, shafts' strength; tint: water rgb, how far until half
// hazed (view units); absorb: per view unit rgb, w the shallows' brightening; surf: the surface's world y (view units),
// 1 if known, -, -; r0..t: eye -> world. (Was post_after.metal.)
#include "../shader_types.h"   // the structs the C++ reads too (WaterP)
import post_common;
import samplers;

Texture2D<float4> src : register(t0);
Texture2D<float4> pos : register(t1);
WTexture2D<float4> dst : register(u2);
ConstantBuffer<WaterP> wp : register(b0);

float wh(float2 q) { return frac(sin(dot(q, float2(127.1, 311.7))) * 43758.5453); }
float wnoise(float2 x) {
    const float2 i = floor(x), f = frac(x), u = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(wh(i), wh(i + float2(1, 0)), u.x), lerp(wh(i + float2(0, 1)), wh(i + float2(1, 1)), u.x), u.y);
}
// the rippling surface's bright lines (scene3d's caustic, the same iterated-sine pattern)
float wcaustic(float2 p, float t) {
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
}
float3 w_world(float3 e) { const float3 d = e - wp.t.xyz; return float3(dot(wp.r0.xyz, d), dot(wp.r1.xyz, d), dot(wp.r2.xyz, d)); }

[shader("compute")] [numthreads(16, 16, 1)]
void water_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dd = dims(dst);
    const uint w = dd.x, h = dd.y;
    if (gid.x >= w || gid.y >= h) return;
    const float2 uv = (float2(gid) + 0.5) / float2(w, h);
    const float4 p = pos.Load(int3(gid, 0));
    const int cls = int(p.w + 0.5) - 1;
    const bool open = cls < 0 || cls == 6;   // nothing drawn, or the sky: as far as it gets
    const float dist = open ? 1200.0 : length(p.xyz);
    const float t = wp.a.x;
    // shimmer: far things only (the swimmer and what is by him steady), and the ripple going under
    const float enter = wp.a.y < 1.2 ? exp(-wp.a.y * 3.5) : 0.0;
    const float s = 0.16 * smoothstep(250.0, 900.0, dist) + 2.2 * enter;
    float4 c;
    if (s > 0.002) {
        const float2 n = float2(sin(uv.y * 70 + t * 2.1 + sin(uv.x * 23 + t * 0.9) * 1.4),
                                0.7 * cos(uv.x * 55 - t * 1.7 + uv.y * 19));
        float2 q = uv + n * s * wp.a.z * 0.5 / float2(w, h);
        // (a far pixel never takes a near one's colour: the swimmer's edge would smear onto the distance)
        const float4 pq = pos.Load(int3(uint2(clamp(q, 0.0, 0.9999) * float2(w, h)), 0));
        const int qc = int(pq.w + 0.5) - 1;
        if (enter < 0.05 && !(qc < 0 || qc == 6) && length(pq.xyz) < dist * 0.7) q = uv;
        c = src.SampleLevel(s_linear, q, 0);
    } else c = src.SampleLevel(s_linear, uv, 0);
    // depth: the pixel's own depth under the surface (with none known, a middling depth)
    const float3 wpix = open ? w_world(normalize(float3((uv.x * 2 - 1), (1 - uv.y * 2), -1.0)) * 300.0) : w_world(p.xyz);
    const float depth = wp.surf.y > 0.5 ? max(wp.surf.x - wpix.y, 0.0) : 60.0;
    const float deep = smoothstep(8.0, 160.0, depth);
    c.rgb *= lerp(1.0 + wp.absorb.w * (1.0 - smoothstep(0.0, 30.0, depth)), 0.9, deep);
    c.rgb = lerp(c.rgb, c.rgb * float3(0.9, 0.98, 1.05), deep);
    // the surface seen from below: light comes through it -- hazed half as much, brightest looking straight up (the
    // window of sky overhead), dimmer toward the edges where it turns to a mirror, its ripples' bright lines drifting
    const float3 camw = w_world(float3(0));
    const bool underside = cls == 3 && wp.surf.y > 0.5 && camw.y < wpix.y - 2.0;
    float up = 0;
    if (underside) {
        up = normalize(wpix - camw).y;
        const float win = smoothstep(0.35, 0.85, up);
        const float rip = wcaustic(wpix.xz * 1.6, t * 1.3);
        c.rgb *= lerp(0.85, 1.3, win);
        c.rgb += (0.07 + 0.25 * win) * rip * float3(0.8, 0.95, 1.0);
    }
    // absorption and haze, from a little way out (the swimmer is ~65 units off)
    const float d = max(dist * (underside ? 0.5 : 1.0) - 55.0, 0.0);
    // (capped: a coin across the room stays plain to see)
    const float3 tr = max(exp(-wp.absorb.rgb * d), float3(0.55));
    const float fogk = min(1.0 - exp2(-d / max(wp.tint.w, 1.0)), 0.55);
    c.rgb = lerp(c.rgb * tr, wp.tint.rgb * lerp(1.0, 0.8, deep), fogk);
    // light shafts: slanted beams from the surface, through the water in front of what is seen
    if (wp.a.w > 0.001 && wp.surf.y > 0.5) {
        const float len = min(dist, 520.0);
        const float3 cam = camw;
        const float3 dir = open ? normalize(w_world(float3((uv.x * 2 - 1), (1 - uv.y * 2), -1.0)) - cam)
                                : normalize(wpix - cam);
        const float2 slant = float2(0.35, 0.18);   // the beams lean (the sun's way, roughly)
        float acc = 0;
        const int N = 20;   // (no per-pixel jitter: it read as grain)
        for (int i = 0; i < N; ++i) {
            const float3 q = cam + dir * (len * (float(i) + 0.5) / float(N));
            const float under = wp.surf.x - q.y;
            if (under < 0.0) continue;
            const float2 at = (q.xz + slant * under) / 46.0;
            float b = wnoise(at + float2(t * 0.04, t * 0.025)) * 0.6 + wnoise(at * 1.9 - float2(t * 0.03, -t * 0.05)) * 0.4;
            b = smoothstep(0.6, 0.82, b);   // (narrower: beams with water between them, not a wash)
            acc += b * exp(-under / 260.0);
        }
        // (twice the first pass's: at its strength the beams only lifted the water's brightness a little,
        // too faint to notice in a dive -- and a soft ceiling, so looking along the water just under the surface,
        // through many beams at once, never washes the view out)
        acc *= 2.0 * len / float(N) / 200.0;
        acc = 0.38 * (1.0 - exp(-acc / 0.38));
        c.rgb += wp.a.w * acc * float3(0.75, 0.95, 1.0) * lerp(float3(1.0), wp.tint.rgb * 2.2, 0.35);
    }
    dst.Store(int2(gid), c);
}
