// The moving split line's composite (split.mm linePipe, line_fs.slang): one quad over the target. (Was compiled from a string in split.mm.)
struct VO { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

[shader("vertex")]
VO line_vs(uint v : SV_VertexID) { float2 p = float2(v & 1, (v >> 1) & 1); VO o; o.pos = float4(p.x * 2 - 1, 1 - p.y * 2, 0, 1); o.uv = p; return o; }
