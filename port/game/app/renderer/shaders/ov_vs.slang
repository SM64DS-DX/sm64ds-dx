// Shadow mapped indoors: the overhead's depth layers, drawn from straight below (ov_first_fs, ov_peel_fs). (Was
// post_lamps.metal -- its head says the whole of it; ism_kernel.slang looks them up.)
struct OvOut { float4 pos : SV_Position; };
StructuredBuffer<float> v : register(t0);
ConstantBuffer<float4x4> m : register(b1);

[shader("vertex")]
OvOut ov_vs(uint vid : SV_VertexID) {
    OvOut o;
    o.pos = mul(float4(v[vid * 3], v[vid * 3 + 1], v[vid * 3 + 2], 1.0), m);   // (Metal's m * v)
    return o;
}
