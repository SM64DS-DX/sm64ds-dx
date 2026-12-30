// A minigame figure in real-time 3D (renderer/metal/figure.mm; core/scene/mg_figures): its triangles, already posed and
// seen as the DS's picture of it is (in the screen's DS pixels), into its picture -- the box round it.
#include "../shader_types.h"   // the structs the C++ reads too (FigV, FigParams)
import figure_common;
ConstantBuffer<FigParams> P : register(b0);
StructuredBuffer<FigV> verts : register(t1);

[shader("vertex")]
FigOut figure_vs(uint vid : SV_VertexID) {
    const FigV v = verts[vid];
    FigOut o;
    const float2 f = (v.pos.xy - P.box.xy) / P.box.zw;
    o.pos = float4(f.x * 2 - 1, 1 - f.y * 2, v.pos.z, 1);
    o.nrm = v.nrm.xyz;
    o.uv = v.uv.xy;
    o.col = v.col.rgb;
    return o;
}
