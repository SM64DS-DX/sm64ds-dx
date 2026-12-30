// Shadow mapping (Shadows: Shadow mapped): the scene's solid triangles (the ray tracer's, in the world) drawn from the
// sun into its depth maps. (Was post_shadow_map.metal; smap_kernel.slang looks them up.)
StructuredBuffer<float> v : register(t0);
ConstantBuffer<float4x4> m : register(b1);

[shader("vertex")]
float4 smap_vs(uint vid : SV_VertexID) : SV_Position {
    return mul(float4(v[vid * 3], v[vid * 3 + 1], v[vid * 3 + 2], 1.0), m);   // (Metal's m * v)
}
