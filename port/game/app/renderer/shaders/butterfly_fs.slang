// The 3D butterflies and the fish (butterfly_vs; was grass_flutter.metal): soft-edged, alpha to coverage.
#include "../shader_types.h"   // the structs the C++ reads too (GrassP, Blade, Flutter)
#include "grass_common.slang"
import scene_common;
ConstantBuffer<GrassP> p : register(b4);

[shader("fragment")]
F3 butterfly_fs(GOut i) {
    float3 c = i.color;
    float a = 1.0;
    if (i.flags == 6u) {   // a fish's body: an oval, dark back, light belly, an eye
        const float2 q = i.q;
        const float r = length(float2(q.x, q.y * (q.x > 0 ? 1.0 : 1.0 - 0.6 * q.x)));
        a = saturate((1.0 - r) / max(fwidth(r), 1e-3) * 0.5 + 0.5);
        c = lerp(c * 1.25 + 0.08, c * 0.55, smoothstep(-0.4, 0.5, q.y));
        if (length(float2((q.x - 0.62) / 0.11, (q.y - 0.15) / 0.2)) < 1.0) c = float3(0.05, 0.05, 0.07);
    } else if (i.flags == 7u) {   // its tail: a fan opening away from the body, forked
        const float2 q = i.q;
        const float g = q.x * 0.5 + 0.5;   // 0 at the body, 1 at the tip
        const float e = abs(q.y) - (0.25 + 0.75 * g);
        const float notch = g > 0.65 ? (g - 0.65) * 1.6 - abs(q.y) : -1.0;
        const float d = max(e, notch);
        a = saturate(-d / max(fwidth(d), 1e-3) * 0.5 + 0.5);
        c *= 0.85;
    } else if (i.flags == 5u) {   // body: a slim rounded rod
        const float r = length(float2(i.q.x, i.q.y * 0.35));
        a = saturate((1.0 - r) / max(fwidth(r), 1e-3) * 0.5 + 0.5);
        c = float3(0.13, 0.1, 0.08);
    } else {                // a forewing and a hindwing, soft-edged; a darker rim and a spot
        const float2 q = i.q;
        const float fore = length(float2((q.x - 0.5) / 0.52, (q.y - 0.3) / 0.62));
        const float hind = length(float2((q.x - 0.38) / 0.4, (q.y + 0.52) / 0.42));
        const float e = min(fore, hind);
        a = saturate((1.0 - e) / max(fwidth(e), 1e-3) * 0.5 + 0.5);
        c *= lerp(1.08, 0.8, smoothstep(0.55, 0.95, e));
        c = lerp(c, c * 0.35, smoothstep(0.82, 0.9, e));
        const float spot = length(float2((q.x - 0.62) / 0.12, (q.y - 0.42) / 0.12));
        c = lerp(c * 0.4, c, smoothstep(0.8, 1.0, spot));
    }
    if (a <= 0.0) discard;
    F3 o;
    o.cov = float4(0, 0, 0, 0);   // (not written: its pipeline masks the coverage)
    o.color = float4(c, a);
    o.pos = float4(i.eye, 1.0 + p.moving);
    o.nrm = float4(normalize(i.n), 1.0 + 1.0 / 1024.0);   // (w a hair over 1 -- solid to everything else: silhouette
                                                          //  leaves a butterfly out of what hides the player)
    return o;
}
