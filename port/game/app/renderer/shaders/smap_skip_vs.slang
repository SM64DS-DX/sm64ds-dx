// The sun's maps from the scene's whole list (the ray tracer's): a triangle marked in skip (one cast straight down
// instead, in the third map) made a point -- no pixels, as if left out. (Was post_shadow_map.metal.)
StructuredBuffer<float> v : register(t0);
ConstantBuffer<float4x4> m : register(b1);
StructuredBuffer<uint8_t> skip : register(t2);

[shader("vertex")]
float4 smap_skip_vs(uint vid : SV_VertexID) : SV_Position {
    if (skip[vid / 3] != 0) return float4(0, 0, 0, 1);
    return mul(float4(v[vid * 3], v[vid * 3 + 1], v[vid * 3 + 2], 1.0), m);
}
