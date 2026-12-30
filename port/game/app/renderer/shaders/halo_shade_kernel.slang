// The cursor's halo (compose.mm haloPick), 3: the halo by each texel's distance out from the thing's outline (its nearest
// covered texel, halo_jfa_kernel) -- the white band (its inner edge eased into the thing), the dark edge, the warm glow
// past it; and the glow alone (Display -> Menu halo glow). Premultiplied. The look is vs_pictures.mm mg_outline_texture's.
#include "../shader_types.h"
import post_common;

Texture2D<float4> nearT : register(t0);
WTexture2D<float4> halo : register(u1);   // (slots 1 and 2: the first no read takes)
WTexture2D<float4> glow : register(u2);
ConstantBuffer<HaloParams> h : register(b0);

[shader("compute")] [numthreads(16, 16, 1)]
void halo_shade_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dd = dims(halo);
    if (gid.x >= dd.x || gid.y >= dd.y) return;
    const float2 n = nearT.Load(int3(int2(gid), 0)).xy;
    float4 o = 0, g = 0;
    if (n.x > -1e4) {
        const float d = length(n - float2(gid)) - 0.5 - h.grow;   // (from the outline: a texel's middle half a texel past the last covered one)
        const float b1 = h.band, e1 = h.band + h.edge;
        if (d > -0.5) {
            float3 c;
            float a;
            if (d <= b1) {   // the white band, its inner edge eased into the thing
                c = float3(1, 1, 1);
                a = saturate(d + 0.5);
            } else if (d <= e1 + 0.5) {   // the dark edge, eased in from the white
                const float t = saturate(d - b1);
                c = float3(1 + (0.08 - 1) * t, 1 + (0.05 - 1) * t, 1 - t);
                a = 1 + (0.8 - 1) * t;
            } else {   // the glow past it, warm white, fading out
                const float x = (d - e1 - 0.5) / max(1.0, h.glow);
                const float ga = 0.6 * exp(-4.0 * x * x) * (x < 1.4 ? 1.0 : 0.0);
                const float t = saturate(d - e1 - 0.5);   // (from the dark edge into it)
                c = float3(0.08 + (1.0 - 0.08) * t, 0.05 + (0.97 - 0.05) * t, 0.86 * t);
                a = 0.8 + (ga - 0.8) * t;
                const float A = ga * t;   // (the glow alone: warm white, from nothing at the dark edge)
                g = float4(A, 0.97 * A, 0.86 * A, A);
            }
            a = saturate(a);
            o = float4(saturate(c) * a, a);
        }
    }
    halo.Store(int2(gid), o);
    glow.Store(int2(gid), g);
}
