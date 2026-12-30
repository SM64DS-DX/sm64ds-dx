// split_fs's picture, premultiplied, scaled by k: an overlay following the screen's fade (split.mm splitPipe faded).
import samplers;
struct VO { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
Texture2D<float4> t : register(t0);
ConstantBuffer<float> k : register(b0);

[shader("fragment")]
float4 split_fs_k(VO i) : SV_Target { return t.Sample(s_linear, i.uv) * k; }
