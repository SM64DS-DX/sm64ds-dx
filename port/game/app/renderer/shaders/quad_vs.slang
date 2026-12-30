// The 2D screens and the composite (quad_fs.slang): one quad. (Was compose.metal.)
#include "../shader_types.h"   // the structs the C++ reads too (QuadParams)

struct VOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
ConstantBuffer<QuadParams> q : register(b0);

[shader("vertex")]
VOut quad_vs(uint vid : SV_VertexID) {
    const float2 c = float2(vid & 1, vid >> 1);
    const float2 p = q.rect.xy + c * q.rect.zw;
    VOut o;
    o.pos = float4(p.x / q.viewport.x * 2 - 1, 1 - p.y / q.viewport.y * 2, 0, 1);
    o.uv = c;
    return o;
}
