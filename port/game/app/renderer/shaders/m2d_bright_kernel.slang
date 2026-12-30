// The 2D drawn with the 3D (Graphics -> 2D matches the 3D), its bloom's bright pass: the 3D screen's composed 2D as it
// shows -- hi (over the 3D) and, where the 3D leaves it bare, lo (beneath) -- at half the compose's size, in the level's
// grade when the 3D has one, and what is over the 3D bloom's threshold kept in its colour (bright_kernel's sums: the
// same light from the same colour). compose.mm's match2D blurs it by the 3D bloom's radius; quad_fs adds it, the 3D
// bloom's strength.
// a: the screen's quad (x, y, w, h: window pixels); b: xy the compose's corner (window pixels), z its texel (window
// pixels), w the 3D's uv offset x (co-op's moving split line); c: x that offset's y, y the threshold, z 1 graded;
// g0-g2: the grade (lib/grade_common)
#include "lib/grade_common.slang"
import samplers;

struct M2D { float4 a, b, c, g0, g1, g2; };
Texture2D<float4> lo : register(t0);
Texture2D<float4> hi : register(t1);
Texture2D<float4> t3 : register(t2);
WTexture2D<float4> dst : register(u3);
ConstantBuffer<M2D> m : register(b0);

[shader("compute")] [numthreads(16, 16, 1)]
void m2d_bright_kernel(uint2 gid : SV_DispatchThreadID) {
    uint dw, dh, cw, ch;
    dst.GetDimensions(dw, dh);
    if (gid.x >= dw || gid.y >= dh) return;
    lo.GetDimensions(cw, ch);
    const float2 tc = float2(gid) * 2.0 + 1.0;   // (the four compose texels' shared corner: their average)
    const float4 h = hi.SampleLevel(s_linear, tc / float2(cw, ch), 0);
    const float4 l = lo.SampleLevel(s_linear, tc / float2(cw, ch), 0);
    const float2 uv = (m.b.xy + tc * m.b.z - m.a.xy) / m.a.zw - float2(m.b.w, m.c.x);
    const float a3 = t3.SampleLevel(s_linear, clamp(uv, float2(0), float2(1)), 0).a;
    float3 v = h.rgb + (1.0 - h.a) * (1.0 - a3) * l.rgb;   // (premultiplied: the 2D's own share of the pixel)
    const float cov = h.a + (1.0 - h.a) * (1.0 - a3) * l.a;
    if (cov < 1e-4) { dst.Store(int2(gid), float4(0)); return; }
    float3 s = v / cov;
    if (m.c.z > 0.5) s = level_graded(s, m.g0, m.g1, m.g2);
    const float mx = max(s.r, max(s.g, s.b));
    dst.Store(int2(gid), float4(s * (max(mx - m.c.y, 0.0) / max(mx, 1e-4)) * cov, 1));
}
