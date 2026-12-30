// The moving line's composite (split.mm linePipe): a picture where its side of the line is (L[0]: the normal, the
// side, half the line's width; L[1]: the window's middle), dark on the line. (Was compiled from a string there.)
import samplers;
struct VO { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
struct LineP { float4 v[2]; };
Texture2D<float4> t : register(t0);
ConstantBuffer<LineP> L : register(b0);

[shader("fragment")]
float4 line_fs(VO i) : SV_Target {
    const float d = dot(i.pos.xy - L.v[1].xy, L.v[0].xy) * L.v[0].z;
    if (d < -L.v[0].w) discard;
    if (d < L.v[0].w) return float4(0.03, 0.03, 0.03, 1);
    return t.Sample(s_linear, i.uv);
}
