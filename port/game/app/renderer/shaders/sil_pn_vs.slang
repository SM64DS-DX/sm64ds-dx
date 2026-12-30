// The silhouette's player depth from the rounded models' pieces (Rounded models; sil_vs draws the players' flat DS
// triangles): each rounded player triangle's 27 vertices as pn_patch_kernel left them in the 3D pass's vertex list
// (V3, eight float4s a vertex: eye is the fourth), by their first slot (build.cpp's sil_pn). Without them the rounded
// surface bulging past its flat triangles over another part of the same player -- Yoshi's snout over his eye-whites,
// his jaw over his belly, an arm over the body -- stood nearer than the player's own depth there, and after_kernel's
// silhouette painted it: a dark blue band with light-blue ends round the joins. A piece the
// kernel culled is one point and draws nothing.
#include "../shader_types.h"   // the structs the C++ reads too (FxP)
struct SilOut { float4 pos : SV_Position; float z : ZEYE; };
ConstantBuffer<FxP> p : register(b0);
StructuredBuffer<float4> v : register(t1);
StructuredBuffer<uint> slots : register(t2);

[shader("vertex")]
SilOut sil_pn_vs(uint vid : SV_VertexID) {
    const uint at = slots[vid / 27] + vid % 27;
    const float3 e = v[at * 8 + 3].xyz;
    const float4 c = mul(float4(e, 1), p.proj);   // (Metal's p.proj * v)
    SilOut o;
    o.pos = float4(c.x * p.xscale, c.y, (c.z + c.w) * 0.5, c.w);
    o.z = e.z;
    return o;
}
