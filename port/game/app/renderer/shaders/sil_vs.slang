// The silhouette through walls (was weather_fx.metal): the players' own triangles (the game's mark, POLYGON_ATTR bit
// 30 alone) drawn again on their own into a target of their nearest eye depth -- after_kernel compares the
// scene's against it.
#include "../shader_types.h"   // the structs the C++ reads too (FxP)
struct SilOut { float4 pos : SV_Position; float z : ZEYE; };
ConstantBuffer<FxP> p : register(b0);
StructuredBuffer<float4> v : register(t1);

[shader("vertex")]
SilOut sil_vs(uint vid : SV_VertexID) {
    const float4 c = mul(float4(v[vid].xyz, 1), p.proj);   // (Metal's p.proj * v)
    SilOut o;
    o.pos = float4(c.x * p.xscale, c.y, (c.z + c.w) * 0.5, c.w);
    o.z = v[vid].z;
    if (v[vid].w > 1.5) { o.pos = float4(v[vid].xyz, 1); o.z = v[vid].w > 2.5 ? -2.0 : -1.0; }   // (the menus' stars: their screen
                                                                                                // place as given, build.cpp; -2 a star model, -1 the boards' star)
    return o;
}
