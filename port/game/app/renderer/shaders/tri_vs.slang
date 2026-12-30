// The 3D layer's vertices : already in clip space (from the scene build, or pn_patch_kernel for a rounded model).
#include "../shader_types.h"   // the structs the C++ reads too (V3)
import scene_common;
StructuredBuffer<V3> v : register(t0);

[shader("vertex")]
V3Out tri_vs(uint vid : SV_VertexID) {
    V3Out o;
    o.pos = v[vid].clip;
    o.wc = v[vid].clip.w;
    o.uv = v[vid].uv;
    o.bary = v[vid].pad;
    o.color = v[vid].color;
    o.eye = v[vid].eye.xyz;
    const bool sm = v[vid].normal.w > 1.5;   // (w 2: scenery's smooth normal, for the post's sun only)
    o.normal = sm ? float3(0) : v[vid].normal.xyz;
    o.snormal = sm ? v[vid].normal.xyz : float3(0);
    o.dif = v[vid].dif;
    o.amb = v[vid].amb;
    o.emi = v[vid].emi;
    return o;
}
