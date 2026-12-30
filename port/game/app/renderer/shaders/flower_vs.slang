// The meadow flowers' heads: a petalled disc at the stem's tip, facing the camera (was grass_flutter.metal).
#include "../shader_types.h"   // the structs the C++ reads too (GrassP, Blade, Flutter)
#include "grass_common.slang"
ConstantBuffer<GrassP> p : register(b4);
StructuredBuffer<Blade> bl : register(t5);

[shader("vertex")]
GOut flower_vs(uint vid : SV_VertexID, uint iid : SV_InstanceID) {
    const Blade b = bl[iid];
    float3 nw;
    const float3 tip = blade_point(b, p, 1.0, 0.0, nw);
    GOut o = grass_out(p, tip, float3(0, 1, 0), unpack_rgb(b.col), float2(0), b.flags);
    const float2 corner = float2(vid & 1, vid >> 1) * 2 - 1;
    const float fdc = distance(b.pos_seed.xyz, p.cam.xyz);
    const float size = 1.25 * (0.8 + 0.4 * frac(b.pos_seed.w * 311.7))
                     * smoothstep(p.near * 0.45, p.near, fdc)   // none in a cutscene camera's face
                     * (p.edge_fade < 0.5 ? 1.0 : smoothstep(0.0, 0.22, dot(b.nrm_h.xyz, (p.cam.xyz - b.pos_seed.xyz) / max(fdc, 1e-3))));   // (as its stem: grass_vs)
    o.eye += float3(corner * size, 0);
    const float4 c = mul(float4(o.eye, 1.0), p.proj);   // (Metal's p.proj * v)
    o.pos = float4(c.x * p.xscale, c.y, (c.z + c.w) * 0.5, c.w);
    o.n = float3(0, 0, 1);
    o.q = corner;
    return o;
}
