// Shadow mapped indoors: a cube of depth maps round each of the four nearest lamps, one draw (24 faces as instances),
// from 22 units out (its own fitting and the wall it hangs on are no shadow). (Was post_lamps.metal.)
struct LampOut { float4 pos : SV_Position; uint layer : SV_RenderTargetArrayIndex; };
struct LampMats { float4x4 m[24]; };   // (the host sends 6 a lamp in use, up to 24)
StructuredBuffer<float> v : register(t0);
ConstantBuffer<LampMats> lm : register(b1);

[shader("vertex")]
LampOut lamp_vs(uint vid : SV_VertexID, uint iid : SV_InstanceID) {
    LampOut o;
    o.pos = mul(float4(v[vid * 3], v[vid * 3 + 1], v[vid * 3 + 2], 1.0), lm.m[iid]);   // (Metal's m[iid] * v)
    o.layer = iid;   // (lamp i's face f: slice i * 6 + f)
    return o;
}
