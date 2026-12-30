// A cannon flight (Graphics -> Cannon flight), on the 3D picture: round the point he is heading for (his motion seen on
// the picture -- where the world rushes out from), the world blurred outward, more toward the edges, that point sharp;
// speed lines -- thin pale dashes running out along the rays from it -- and wind streaks, fewer, wider and fainter,
// rushing past; the faint trail of air his flight leaves (each flying player's path over the last second: a thin pale
// tube, its newest stretch by him left out, behind what stands in front of it). The players stay sharp and clear.
// The shot itself: a warm flash a moment over the picture (its mouth is behind the camera as he flies out).
// f.a: xy the point (pixels), z how strongly (0-1, his speed), w time (s); f.b: x the flash, y 1 if pz is there, z the trail's
// segments; seg: each three rows -- its ends (x, y pixels; distance from the eye; radius, pixels), their alphas.
import post_common;

struct Flight { float4 a, b; float4 seg[48]; };
Texture2D<float4> src : register(t0);
Texture2D<float4> pos : register(t1);
Texture2D<float4> pz : register(t2);
WTexture2D<float4> dst : register(u3);
ConstantBuffer<Flight> f : register(b0);

float fh(float x) { return frac(sin(x * 12.9898 + 78.233) * 43758.5453); }

bool player_at(int2 q) {
    if (f.b.y < 0.5) return false;
    const float z = pz.Load(int3(q, 0)).r;
    return z != 0.0 && pos.Load(int3(q, 0)).z <= z + 0.5;   // (eye z negative: nothing nearer than him there)
}

// one set of dashes along the rays from the point: n of them round it, each `on` of the time; w its half width
// (pixels), len its length (share of the height), sp how fast it runs out
float dashes(float2 v, float dl, float H, float n, float w, float len, float sp, float on, float seed) {
    const float ang = atan2(v.y, v.x) / 6.2831853 + 0.5;
    const float a = ang * n, i = floor(a), fr = frac(a) - 0.5;
    const float h0 = fh(i + seed), h1 = fh(i * 1.7 + seed + 3.1), h2 = fh(i * 2.3 + seed + 7.7);
    if (h0 > on) return 0.0;
    const float cw = w / max(dl * 6.2831853 / n, 1e-3);   // (its half width in the cell's share)
    const float across = saturate(1.0 - abs(fr + (h2 - 0.5) * 0.6) / max(cw, 1e-4));
    if (across <= 0.0) return 0.0;
    const float run = frac(f.a.w * sp * (0.8 + 0.6 * h1) + h2);
    const float head = H * (0.15 + 1.1 * run), L = H * len * (0.6 + 0.8 * h1);
    const float along = smoothstep(head - L, head - 0.4 * L, dl) * (1.0 - smoothstep(head - 0.15 * L, head, dl));
    return across * across * along * (0.6 + 0.4 * h0 / max(on, 1e-3));
}

[shader("compute")] [numthreads(16, 16, 1)]
void flight_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dd = dims(dst);
    if (gid.x >= dd.x || gid.y >= dd.y) return;
    const float4 c0 = src.Load(int3(gid, 0));
    const float4 P = pos.Load(int3(gid, 0));
    const float H = float(dd.y);
    const int e = max(1, int(dd.y / 540));
    const bool him = player_at(int2(gid)) || player_at(int2(gid) + int2(e, 0)) || player_at(int2(gid) - int2(e, 0)) ||
                     player_at(int2(gid) + int2(0, e)) || player_at(int2(gid) - int2(0, e));
    const float3 flash = float3(1.0, 0.86, 0.62) * (0.22 * f.b.x);   // (the shot's flash: a warm light a moment, on him too)
    if (him) { dst.Store(int2(gid), float4(c0.rgb + flash, c0.a)); return; }
    float4 c = c0;
    const float k = f.a.z;
    const float2 p = float2(gid) + 0.5, v = p - f.a.xy;
    const float dl = length(v);
    if (k > 0.0) {
        // the world blurred outward: toward the point, more the farther out (none in the middle)
        const float L = min(k * 0.045 * dl * smoothstep(0.12 * H, 0.75 * H, dl), 0.035 * H);
        if (L > 0.75 && dl > 1e-3) {
            const float2 u = v / dl;
            float4 acc = c0;
            float ws = 1.0;
            for (int s = 1; s < 10; ++s) {
                const int2 q = clamp(int2(p - u * L * (float(s) / 9.0)), int2(0), int2(dd) - 1);
                if (player_at(q)) continue;
                acc += src.Load(int3(q, 0));
                ws += 1.0;
            }
            c = acc / ws;
        }
        // speed lines and wind streaks, out from the middle
        const float out = smoothstep(0.18 * H, 0.42 * H, dl);
        if (out > 0.0) {
            const float px = max(1.0, H / 720.0);   // (a line's width: at least a pixel)
            const float sl = dashes(v, dl, H, 96.0, 1.1 * px, 0.10, 1.6, 0.35, 0.0);
            const float ws = dashes(v, dl, H, 22.0, 3.0 * px, 0.38, 2.4, 0.5, 31.0);
            const float l = k * out * (0.38 * sl + 0.16 * ws);
            c.rgb = lerp(c.rgb, float3(1.0, 1.0, 1.0) * max(max(c.r, c.g), max(c.b, 0.75)), saturate(l));
        }
    }
    // the trail: behind what stands nearer
    const float dist = P.w == 0.0 ? 1e9 : length(P.xyz);
    float tr = 0.0;
    for (int s = 0; s < int(f.b.z); ++s) {
        const float4 A = f.seg[s * 3], B = f.seg[s * 3 + 1], al = f.seg[s * 3 + 2];
        const float2 ab = B.xy - A.xy;
        const float t = saturate(dot(p - A.xy, ab) / max(dot(ab, ab), 1e-4));
        const float r = lerp(A.w, B.w, t), d = length(p - (A.xy + ab * t));
        if (d >= r || lerp(A.z, B.z, t) > dist + 1.0) continue;
        const float q = 1.0 - (d / r) * (d / r);
        tr = max(tr, q * q * lerp(al.x, al.y, t));
    }
    if (tr > 0.0) c.rgb = lerp(c.rgb, float3(0.94, 0.96, 1.0), 0.32 * tr);
    c.rgb += flash;
    dst.Store(int2(gid), c);
}
