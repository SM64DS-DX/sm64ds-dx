// Light shafts indoors (Graphics -> Light shafts): daylight falling in through the castle's stained-glass windows, and
// a glow in the air round the lamps -- both in eye space, along each pixel's view ray up to what it shows (so what
// stands in front hides them), added to the picture.
// - A window's beam: an oblique elliptic cylinder X = C + a U + b W + s D (the window's half extents U, W; D down into
//   the room), a^2 + b^2 <= 1, 0 <= s <= L. wn rows 0-2: the inverse of [U W D] (so (a, b, s) = M (X - C)), w: -M C;
//   row 3: D, L; row 4: the window's smaller half extent, the beam's fade length. The ray X = t d is linear in (a, b, s):
//   its span inside is solved exactly, the light along it summed at eight points (soft toward the beam's edge, fading
//   down its length). Where it lands, the surface facing it a little lit.
// - A lamp (lp: eye xyz, its light's reach): the light scattered toward the eye along the ray from a soft ball round it
//   (density R^2 / (R^2 + r^2): its integral in closed form), squared so it falls off as a glow.
// n: x the windows, y the lamps, z the strength.
import post_common;

struct Wins { float4 v[30]; };
struct Lamps { float4 v[4]; };
Texture2D<float4> src : register(t0);
Texture2D<float4> pos : register(t1);
Texture2D<float4> nrm : register(t2);
WTexture2D<float4> dst : register(u3);
ConstantBuffer<Wins> wn : register(b0);
ConstantBuffer<Lamps> lp : register(b1);
ConstantBuffer<float4> n : register(b2);

[shader("compute")] [numthreads(16, 16, 1)]
void shafts_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dd = dims(dst);
    if (gid.x >= dd.x || gid.y >= dd.y) return;
    float4 c = src.Load(int3(gid, 0));
    const float4 P = pos.Load(int3(gid, 0));
    const float tP = length(P.xyz);
    if (P.w == 0.0 || tP < 1e-4) { dst.Store(int2(gid), c); return; }
    const float3 d = P.xyz / tP;
    const float3 sunlight = float3(1.0, 0.93, 0.78), lamplight = float3(1.0, 0.72, 0.42);
    float beam = 0.0, pool = 0.0;
    const float3 N = nrm.Load(int3(gid, 0)).xyz;
    for (int i = 0; i < int(n.x); ++i) {
        const float4 r0 = wn.v[i * 5], r1 = wn.v[i * 5 + 1], r2 = wn.v[i * 5 + 2], dl = wn.v[i * 5 + 3], ex = wn.v[i * 5 + 4];
        const float3 g = float3(dot(r0.xyz, d), dot(r1.xyz, d), dot(r2.xyz, d)), h = float3(r0.w, r1.w, r2.w);
        const float L = dl.w;
        // where it lands: the surface itself in the beam
        const float3 q = g * tP + h;
        const float qr = q.x * q.x + q.y * q.y;
        if (qr < 1.0 && q.z > 0.0 && q.z < L)
            pool += (1.0 - qr) * exp(-q.z / ex.y) * saturate(dot(N, -dl.xyz)) * smoothstep(0.0, 0.05 * L, q.z);
        // the air the ray crosses inside it
        const float A = g.x * g.x + g.y * g.y, B = 2.0 * (g.x * h.x + g.y * h.y), Cq = h.x * h.x + h.y * h.y - 1.0;
        float t0, t1;
        if (A < 1e-10) { if (Cq > 0.0) continue; t0 = 0.0; t1 = tP; }
        else {
            const float disc = B * B - 4.0 * A * Cq;
            if (disc <= 0.0) continue;
            const float sq = sqrt(disc);
            t0 = (-B - sq) / (2.0 * A);
            t1 = (-B + sq) / (2.0 * A);
        }
        if (abs(g.z) > 1e-10) {
            const float sa = -h.z / g.z, sb = (L - h.z) / g.z;
            t0 = max(t0, min(sa, sb));
            t1 = min(t1, max(sa, sb));
        } else if (h.z < 0.0 || h.z > L) continue;
        t0 = max(t0, 0.0);
        t1 = min(t1, tP);
        if (t1 <= t0) continue;
        const float dt = (t1 - t0) / 8.0;
        float acc = 0.0;
        for (int k = 0; k < 8; ++k) {
            const float3 s = g * (t0 + (float(k) + 0.5) * dt) + h;
            const float rr = s.x * s.x + s.y * s.y;
            acc += saturate(1.0 - rr) * exp(-s.z / ex.y) * smoothstep(0.0, 0.25 * L, s.z);   // (rising off the glass: no bright spot on it)
        }
        beam += acc * dt / (2.0 * ex.x);
    }
    float glow = 0.0;
    for (int j = 0; j < int(n.y); ++j) {
        const float3 p = lp.v[j].xyz;
        const float R = max(lp.v[j].w * 0.25, 1e-3);
        const float s0 = dot(p, d), H = sqrt(max(dot(p, p) - s0 * s0, 0.0) + R * R);
        const float I = R * (atan((tP - s0) / H) - atan(-s0 / H)) / (3.14159265 * H);
        glow += I * I;
    }
    c.rgb += n.z * (sunlight * (0.6 * beam) + c.rgb * sunlight * (0.5 * pool) + lamplight * (0.3 * glow));
    dst.Store(int2(gid), c);
}
