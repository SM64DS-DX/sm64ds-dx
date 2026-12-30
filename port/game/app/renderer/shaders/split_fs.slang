// A player's picture (or the pause's) into the split screen (split.mm splitPipe). (Was compiled from a string there.)
import samplers;
struct VO { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
Texture2D<float4> t : register(t0);

[shader("fragment")]
float4 split_fs(VO i) : SV_Target { return t.Sample(s_linear, i.uv); }
