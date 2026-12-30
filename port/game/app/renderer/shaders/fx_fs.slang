// The weather and ambience particles' pictures (fx_vs; was weather_fx.metal): by style, glints, shadows on the water,
// the slide's portal, rings, the Super Star's glow, the co-op bubbles and arrows, lava bubbles; else a soft dot.
import weather_common;

[shader("fragment")]
float4 fx_fs(FxOut i) : SV_Target {
    if (i.style > 8.5) {   // a glint (the effects' sparkles): a four-pointed star of light round a bright core (added light)
        const float2 q = abs(i.q);
        const float d = length(i.q);
        if (d > 1 || i.color.a <= 0.003) discard;
        const float arms = pow(saturate(1 - q.x), 3.0) * saturate(1 - q.y * 7.0) + pow(saturate(1 - q.y), 3.0) * saturate(1 - q.x * 7.0);
        const float core = pow(saturate(1 - d / 0.45), 2.0), halo = 0.25 * pow(saturate(1 - d), 2.0);
        return float4(i.color.rgb * saturate(arms * 0.9 + core + halo) * i.color.a, 1);
    }
    if (i.style > 7.5) {   // a shadow on the water: soft-edged, a disc or (a box's) a rounded square
        const float2 aq = abs(i.q);   // (a box's: the corners rounded, half of it)
        const float d = i.color.r > 0.5 ? max(max(aq.x, aq.y), 0.5 + length(max(aq - 0.5, 0.0))) : length(i.q);
        const float a = (1 - smoothstep(0.55, 1.0, d)) * i.color.a;
        if (a <= 0.003) discard;
        return float4(0, 0, 0, a);
    }
    if (i.style > 5.5) {   // VS Battle's slide portal: a disc of deep blue-violet, bright arms spiralling in, a white-blue heart, a glowing rim
        const float d = length(i.q);
        if (d > 1 || i.color.a <= 0.003) discard;
        const float tt = i.color.r, ang = atan2(i.q.y, i.q.x);
        const float swirl = 0.5 + 0.5 * sin(ang * 3.0 + log(max(d, 0.02)) * 6.0 + tt * 3.5);
        const float arms = pow(swirl, 2.5) * smoothstep(0.05, 0.35, d) * (1 - smoothstep(0.74, 0.84, d));
        const float rim = exp(-pow((d - 0.84) / 0.055, 2.0));
        const float heart = pow(saturate(1 - d / 0.32), 2.0);
        const float3 deep = lerp(float3(0.07, 0.03, 0.22), float3(0.16, 0.08, 0.38), d);
        const float3 c = lerp(deep, float3(0.40, 0.62, 1.0), arms * 0.85) + float3(0.85, 0.92, 1.0) * (heart * 0.75 + rim * 0.95);
        const float a = d < 0.84 ? 0.93 : saturate(rim * 1.1 + 0.35 * (1 - smoothstep(0.84, 1.0, d)));
        return float4(saturate(c), a * i.color.a);
    }
    if (i.style > 4.5) {   // VS Battle's protection: a gold ring of light, brightest near its edge, clear over the player (added light)
        const float d = length(i.q);
        if (d > 1 || i.color.a <= 0.003) discard;
        const float ring = exp(-pow((d - 0.8) / 0.13, 2.0)), inner = 0.16 * pow(saturate(1 - d), 1.5);
        const float sparkle = 0.85 + 0.15 * sin(atan2(i.q.y, i.q.x) * 6 + i.color.r * 4.0);
        const float3 c = float3(1.0, 0.8, 0.3) * (ring * 0.85 * sparkle + inner);
        return float4(c * i.color.a, 1);
    }
    if (i.style > 3.5) {   // the Super Star's glow: a soft gold halo, a white core, slowly turning rays (added light)
        const float d = length(i.q);
        if (d > 1 || i.color.a <= 0.003) discard;
        const float ang = atan2(i.q.y, i.q.x), tt = i.color.r;
        const float halo = pow(1 - d, 2.2), core = pow(saturate(1 - d / 0.35), 3.0);
        const float rays = pow(saturate(0.5 + 0.5 * cos(ang * 8 + tt * 1.3)), 10.0) * pow(1 - d, 1.2) * 0.9
                         + pow(saturate(0.5 + 0.5 * cos(ang * 5 - tt * 0.9 + 1.0)), 14.0) * pow(1 - d, 1.4) * 0.6;
        const float3 c = float3(1.0, 0.78, 0.25) * (halo * 0.9 + rays) + float3(1.0, 0.97, 0.85) * core * 0.8;
        return float4(c * i.color.a, 1);
    }
    if (i.style > 2.5) {   // the arrows over a bubble: two yellow triangles pointing out, dark-edged, nudging outward
        const float nudge = 0.08 * (0.5 + 0.5 * sin(i.color.r * 5.0));
        const float x = abs(i.q.x) - nudge, y = i.q.y;   // (one arrow, mirrored)
        // a triangle pointing outward, outside the bubble: base at x 0.74, tip at x 0.98 (the quad 6x as wide as tall)
        const float u = (x - 0.6) / 0.18;                              // (along the arrow: 0 its base, 1 its tip -- over the bubble's rim)
        const float tri = max(max(-u, u - 1.0), abs(y) - 0.75 * (1.0 - u));
        if (tri > 0.1 || i.color.a <= 0.003) discard;
        const float3 c = tri > 0.0 ? float3(0.12, 0.07, 0.02) : float3(1.0, 0.86, 0.2) * (0.85 + 0.15 * (0.5 - y * 0.5));
        return float4(c, i.color.a);
    }
    if (i.style > 1.5) {   // a soap bubble: clear in the middle, its film thicker and coloured toward the rim, two highlights
        const float d = length(i.q);
        if (d > 1 || i.color.a <= 0.003) discard;
        const float ang = atan2(i.q.y, i.q.x);
        const float3 film = 0.55 + 0.45 * cos(6.2831853 * (d * 1.3 + ang * 0.16 + i.color.r * 0.12 + float3(0.0, 0.33, 0.67)));
        float a = 0.06 + 0.5 * pow(d, 7.0);                                   // the film, seen edge on at the rim
        a *= smoothstep(1.0, 0.96, d);                                         // (a soft outer edge)
        const float h1 = pow(saturate(1 - length((i.q - float2(-0.38, 0.42)) * float2(1.0, 1.4)) / 0.26), 2.5);
        const float h2 = pow(saturate(1 - length(i.q - float2(0.42, -0.45)) / 0.12), 3.0) * 0.6;
        const float h = max(h1, h2);
        const float3 c = lerp(film * 0.9 + 0.15, float3(1.0), h);
        return float4(c, saturate(a + h * 0.85) * i.color.a);
    }
    if (i.style > 0.5) {   // a lava bubble: a dome of dark crust over glowing lava, bright at its foot
        const float d = length(i.q);
        if (d > 1 || i.q.y < -0.05 || i.color.a <= 0.003) discard;   // its upper half: a dome out of the lava
        const float h = sqrt(1 - d * d);                       // the dome's height there
        const float3 n = normalize(float3(i.q * 0.8, h));
        const float lit = 0.55 + 0.45 * saturate(dot(n, normalize(float3(-0.4, 0.6, 0.7))));
        const float crust = smoothstep(0.1, 0.6, h);           // thin glowing skin at the rim, crust on top
        const float3 glow = float3(2.2, 0.75, 0.16), dark = float3(0.26, 0.06, 0.03);
        // cracks in the crust, glowing: cell edges (where the two nearest of a scatter of points
        // are nearly as near), stretched as the dome curves away
        const float2 qq = i.q / max(h, 0.35) * 2.6 + float2(cos(i.color.r), sin(i.color.r)) * 3.0;
        float f1 = 9, f2 = 9;
        const float2 ip = floor(qq);
        // ([ForceUnroll]: Slang unrolls it itself -- left to the Metal compiler, its loop came out a hair off the Metal one)
        [ForceUnroll] for (int j = -1; j <= 1; ++j)
            [ForceUnroll] for (int i = -1; i <= 1; ++i) {
                const float2 cc = ip + float2(i, j);
                const uint hs = uint(int(cc.x) * 73856093) ^ uint(int(cc.y) * 19349663);
                const float dd = length(qq - (cc + float2(hash1(hs), hash1(hs + 1u))));
                if (dd < f1) { f2 = f1; f1 = dd; } else if (dd < f2) f2 = dd;
            }
        const float crack = 1 - smoothstep(0.03, 0.12, f2 - f1);
        float3 c = lerp(glow, dark * lit + glow * 0.75 * saturate(crack), crust);
        c += float3(1.0, 0.75, 0.5) * pow(saturate(dot(n, normalize(float3(-0.3, 0.5, 0.8)))), 24.0) * 0.35;
        return float4(c, i.color.a * smoothstep(1.0, 0.92, d) * smoothstep(-0.05, 0.08, i.q.y));
    }
    const float a = i.color.a * (1 - smoothstep(0.3, 1.0, length(i.q)));
    if (a <= 0.003) discard;
    return float4(i.color.rgb, a);
}

