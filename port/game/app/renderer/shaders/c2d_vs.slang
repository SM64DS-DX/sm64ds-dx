// The 2D's compose passes (lib/c2d_common.slang): one triangle over the whole target.
struct VOut { float4 pos : SV_Position; };

[shader("vertex")]
VOut c2d_vs(uint vid : SV_VertexID) {
    VOut o;
    o.pos = float4(float(vid & 1) * 4.0 - 1.0, float(vid >> 1) * 4.0 - 1.0, 0, 1);
    return o;
}
