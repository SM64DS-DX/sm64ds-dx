// A minigame figure in real-time 3D (renderer/metal/figure.mm): the texture (filtered, wrapped as its material says)
// times the vertex colour, cut where it is clear, lit as the figures were picked and fitted (texture_tools/bmd_render.py
// lit: the light from the upper left, toward the viewer). Its edges smoothed by the pass's multisampling.
#include "../shader_types.h"
import figure_common;
import samplers;
ConstantBuffer<FigParams> P : register(b0);
Texture2D<float4> tex : register(t0);

float wrap1(float c, bool rep, bool mir) {
    if (!rep) return saturate(c);
    if (mir) { const float m = c - 2.0 * floor(c * 0.5); return m > 1.0 ? 2.0 - m : m; }
    return frac(c);
}

[shader("fragment")]
float4 figure_fs(FigOut i) : SV_Target {
    float4 t = float4(1);
    if (P.tex != 0) {
        const float2 uv = float2(wrap1(i.uv.x, (P.wrap & 1) != 0, (P.wrap & 4) != 0), wrap1(i.uv.y, (P.wrap & 2) != 0, (P.wrap & 8) != 0));
        t = tex.SampleLevel(s_linear, uv, 0);
    }
    if (t.a <= 0.5) discard;
    const float3 L = normalize(float3(-0.45, -0.55, 0.70));
    const float3 H = normalize(L + float3(0, 0, 1));
    const float3 n = normalize(i.nrm);
    const float lam = saturate(dot(n, L));
    const float sp = pow(saturate(dot(n, H)), 20.0);
    const float3 c = saturate(t.rgb * i.col * (P.light.x + (1.0 - P.light.x) * lam) + P.light.y * sp);
    return float4(c, 1);
}
