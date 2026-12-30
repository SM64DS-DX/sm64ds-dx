// A butterfly in 3D (was grass_flutter.metal): a thin body and two wings hinged along it, beating; the body heads
// along its flight path and banks into the turns, so each is seen at its own angle and the angle changes as it flies.
// Wing edges are soft (alpha to coverage). Also the small fish circling the seaweed: a body and a forked tail.
#include "../shader_types.h"   // the structs the C++ reads too (GrassP, Blade, Flutter)
#include "grass_common.slang"
ConstantBuffer<GrassP> p : register(b4);
StructuredBuffer<Flutter> fl : register(t5);

[shader("vertex")]
GOut butterfly_vs(uint vid : SV_VertexID, uint iid : SV_InstanceID) {
    const Flutter f = fl[iid];
    const float t = p.cam.w, sd = f.home_seed.w;
    const uint corner[6] = {0, 1, 2, 2, 1, 3};
    if (f.col.w <= -999.0) {   // a small fish (gatherFlutters: col.w -1000 - its place in the school), circling its seaweed
        const float fi = -1000.0 - f.col.w;
        const float dir = frac(sd * 7.7) < 0.5 ? 1.0 : -1.0;
        float3 pos = float3(0), ahead = float3(0);
        for (int ps = 0; ps < 2; ++ps) {
            const float tt = t + 0.1 * ps;
            const float a = dir * tt * 0.45 + sd * 40.0 - dir * fi * 0.24;
            const float R = 9.0 + 2.2 * sin(fi * 1.7 + sd * 9.0);
            float3 q = f.home_seed.xyz + float3(cos(a) * R, 13.0 + 2.0 * sin(tt * 0.7 + fi * 1.3) + (frac(fi * 0.37) - 0.5) * 3.0, sin(a) * R);
            float scare = 0;   // darting off from a player close by
            float2 away = float2(0);
            for (int k = 0; k < min(p.trail_n, 4); ++k) {
                const float2 d = q.xz - p.trail[k].xz;
                const float dl = length(d);
                const float kk = (1.0 - smoothstep(8.0, 18.0, dl)) * (1.0 - smoothstep(12.0, 30.0, abs(q.y - p.trail[k].y)));
                if (kk > scare) { scare = kk; away = dl > 1e-3 ? d / dl : float2(1, 0); }
            }
            q += float3(away.x, 0, away.y) * 12.0 * scare;
            if (ps == 0) pos = q; else ahead = q;
        }
        float3 fwd = ahead - pos;
        fwd = length(fwd) > 1e-3 ? normalize(fwd) : float3(1, 0, 0);
        const float3 side = normalize(cross(float3(0, 1, 0), fwd) + 1e-4), up = normalize(cross(fwd, side));
        const float shy = smoothstep(p.near * 0.3, p.near, distance(pos, p.cam.xyz));
        const float len = 2.3 * shy, ht = 0.85 * shy;
        const uint c = vid % 6, k = corner[c];
        const float u = float(k & 1) * 2.0 - 1.0, v = float(k >> 1) * 2.0 - 1.0;
        float3 w;
        uint kind;
        if (vid < 6) {          // the body: an oval side-on, along its way
            w = pos + fwd * (u * len) + up * (v * ht);
            kind = 6u;
        } else if (vid < 12) {  // the tail: a forked fan behind, wagging
            const float wag = sin(t * 9.0 + fi * 1.9 + sd * 20.0) * 0.55;
            const float3 back = -(fwd * cos(wag) + side * sin(wag));
            w = pos - fwd * (len * 0.85) + back * ((u * 0.5 + 0.5) * len * 0.7) + up * (v * ht * 1.1);
            kind = 7u;
        } else {                // (the butterfly's body: nothing for a fish)
            w = pos;
            kind = 7u;
        }
        return grass_out(p, w, side, f.col.xyz, float2(u, v), kind);
    }
    // its room (col.w = -1 - the clear distance round its patch): the circle and its flight from a player kept inside
    // it, clear of the wings' span
    const float clear = -f.col.w - 1.0;
    const float r = clamp((clear - 4.0) / 16.0, 0.12, 1.0), room = max(0.0, clear - 4.0 - 16.0 * r);
    float scare, s2;
    const float3 pos = bfly_flee(bfly_path(f.home_seed.xyz, sd, t, r), p, scare, room);
    const float3 ahead = bfly_flee(bfly_path(f.home_seed.xyz, sd, t + 0.12, r), p, s2, room);
    const float3 behind = bfly_path(f.home_seed.xyz, sd, t - 0.12, r);
    float3 fwd = ahead - pos;
    fwd = length(fwd) > 1e-3 ? normalize(fwd) : float3(0, 0, 1);
    const float3 turn = (ahead - pos) - (pos - behind);                 // which way it is turning
    float3 side = normalize(cross(float3(0, 1, 0), fwd) + 1e-4);
    const float bank = clamp(dot(turn, side) * 0.8, -0.7, 0.7);         // leans into the turn
    float3 up = normalize(cross(fwd, side));
    const float3 side_b = side * cos(bank) + up * sin(bank), up_b = up * cos(bank) - side * sin(bank);
    const float shy = smoothstep(p.near * 0.3, p.near, distance(pos, p.cam.xyz));   // none in a cutscene camera's face
    const float span = 3.9 * shy, len = 2.2 * shy;
    // the beat: quick, never quite flat or closed; faster when it flees
    const float beat = sin(t * (13.0 + 7.0 * scare) + sd * 30.0);
    const float ang = 0.15 + 0.95 * (0.5 + 0.5 * beat);
    float3 w;
    float2 q;
    uint kind = 4u;
    if (vid < 12) {   // the wings: two quads, each two triangles
        const uint wing = vid / 6, c = vid % 6;
        const uint k = corner[c];
        const float u = float(k & 1), v = float(k >> 1) * 2.0 - 1.0;   // u: out from the body, v: tail to head
        const float sgn = wing == 0 ? 1.0 : -1.0;
        const float3 outw = side_b * (sgn * cos(ang)) + up_b * sin(ang);
        w = pos + fwd * (v * len) + outw * (u * span);
        q = float2(u, v);
    } else {          // the body
        const uint c = (vid - 12) % 6;
        const uint k = corner[c];
        const float u = float(k & 1) * 2.0 - 1.0, v = float(k >> 1) * 2.0 - 1.0;
        w = pos + fwd * (v * len * 0.9) + side_b * (u * 0.18) + up_b * 0.05;
        q = float2(u, v);
        kind = 5u;
    }
    return grass_out(p, w, up_b, f.col.xyz, q, kind);
}
