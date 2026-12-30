// Cel shading's ink outlines: no rays -- each pixel against its four neighbours' distance and facing (a jump in
// distance a full line, a fold a lighter one; next to nothing drawn, a full line). It had ridden in the ray pass
// (post_rt.metal's rt_kernel), which ran for it alone with every ray-traced option off; now a pass of its own, after
// the ray pass if that runs (the outline darkens the colour by a factor, as the ray pass's shade does: either order).
// ~1.2 ms at 3024x1964 on an M3 Pro -- a full-size pass's own read and write: sharing the neighbours' reads in
// threadgroup memory gave the same time.
import post_common;

Texture2D<float4> col : register(t0);
Texture2D<float4> pos : register(t1);
Texture2D<float4> nrm : register(t2);
WTexture2D<float4> outp : register(u3);

[shader("compute")] [numthreads(16, 16, 1)]
void outline_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 size = dims(pos);
    if (gid.x >= size.x || gid.y >= size.y) return;
    float4 c = col.Load(int3(gid, 0));
    const float4 P4 = pos.Load(int3(gid, 0)), N4 = nrm.Load(int3(gid, 0));
    const int cls = int(P4.w + 0.5) - 1;   // -1 nothing drawn, 6 sky: no line of their own
    if (cls >= 0 && cls != 6) {
        const float z = length(P4.xyz);
        float edge = 0;
        const int r = max(1, int(float(size.y) / 540.0));   // lines about the same weight at any resolution
        const int2 off[4] = { int2(r, 0), int2(-r, 0), int2(0, r), int2(0, -r) };
        for (int i = 0; i < 4; ++i) {
            const int2 q = clamp(int2(gid) + off[i], int2(0), int2(size) - 1);
            const float4 Q = pos.Load(int3(q, 0));
            const float4 M = nrm.Load(int3(q, 0));
            if (Q.w < 0.5) { edge = 1; break; }
            const float dz = abs(length(Q.xyz) - z) / z;
            if (dz > 0.035 || dot(normalize(M.xyz), normalize(N4.xyz)) < 0.55) edge = max(edge, dz > 0.035 ? 1.0 : 0.7);
        }
        c.rgb *= 1.0 - 0.85 * edge;
    }
    outp.Store(int2(gid), c);
}
