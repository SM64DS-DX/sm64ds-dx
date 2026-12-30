// A minigame figure in real-time 3D (figure_vs, figure_fs; renderer/metal/figure.mm): the varyings.
module figure_common;

public struct FigOut {
    public float4 pos : SV_Position;
    public float3 nrm : NRM;
    public float2 uv : UVS;
    public float3 col : COLOR;
};
