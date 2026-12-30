// Grass blades (lib/grass_common.slang's head says the whole of it; was grass_flutter.metal): a strip of four
// segments a blade, coloured as its ground.
#include "../shader_types.h"   // the structs the C++ reads too (GrassP, Blade, Flutter)
#include "grass_common.slang"
ConstantBuffer<GrassP> p : register(b4);
StructuredBuffer<Blade> bl : register(t5);

[shader("vertex")]
GOut grass_vs(uint vid : SV_VertexID, uint iid : SV_InstanceID) {
    const Blade b = bl[iid];
    // kelp: its rows to 92% of its length at full width, then a short blunt end (grass: to a point)
    const float s = vid >= 8 ? 1.0 : (b.flags & 16u) != 0 ? float(vid / 2) / 3.0 * 0.92 : float(vid / 2) / 4.0;
    const float w = vid >= 8 ? 0.0 : ((vid & 1) != 0 ? 1.0 : -1.0);
    float3 nw;
    const float3 pos = blade_point(b, p, s, w, nw);
    // darker at the root (the blades shade each other), lighter and warmer at the tip
    const float3 base = (b.flags & 1) != 0 ? float3(0.36, 0.62, 0.24) * 0.85 : unpack_rgb(b.col);
    // a leaf: a little lighter where its face turns to the sun, lighter toward the tip -- gently: the scene's light
    // shades it again as the hedge face it grows from (below)
    const float lit = 0.9 + 0.2 * saturate(abs(dot(nw, normalize(float3(0.35, 0.85, 0.4)))));
    const float steep = 1.0 - smoothstep(0.25, 0.75, b.nrm_h.y);   // steep banks: lighter roots, the blades seen side-on
    float3 color = (b.flags & 4u) != 0 ? base * lit * lerp(0.82, 1.12, s)
                 : (b.flags & 16u) != 0 ? base * lerp(0.62, 1.35, s) + float3(0.06, 0.06, 0.0) * s * s   // kelp: dark at its holdfast, lit olive-gold up top
                 : (b.flags & 32u) != 0 ? base * lerp(0.68, 1.1, sqrt(s))                              // desert grass: shaded in the clump's heart, sun-bleached tips
                                        : base * lerp(lerp(0.74, 0.92, steep), 1.08, s) + float3(0.04, 0.035, 0.0) * s * s;   // a gentle, painted gradient
    // on the snowy stages: rime on the upper blade, whitening toward the tip
    color = lerp(color, float3(0.9, 0.94, 1.0), p.frost * smoothstep(0.35, 1.0, s) * (0.45 + 0.35 * frac(b.pos_seed.w * 57.3)));
    GOut o = grass_out(p, pos, nw, color, float2(w, s), (b.flags & 16u) | ((b.flags & 4u) != 0 && b.pad.x > 0.3 ? 64u : 0u));   // 64: a leaf above its hedge's top edge (grass_fs)
    // Grass and the desert's tufts are shaded by the ray tracer as the ground they grow from (its normal, not the
    // blade's): by their own, the occlusion's rays from a blade standing sideways met the ground beside it and the
    // blades turned from the sun were taken as in their own shadow -- the blades a quarter darker than the ground under
    // them (BoB's grass "much darker than the grass texture under it"; its yellow-green went olive). Their
    // own gradient, root to tip, still shades them; shadows cast on them still fall. A hedge's leaves likewise, as the
    // face they grow from: by their own tilted normals, lit and occluded twice over (their colour already shaded by
    // the sun), they came out near-black against the lawn and a sixth darker than the face. (Kelp keeps its own.)
    if ((b.flags & 16u) == 0) {
        float3 gn = b.nrm_h.xyz;
        if ((b.flags & 4u) != 0) gn = normalize(lerp(gn, float3(0, 1, 0), b.pad.x));   // a leaf above its side's top edge: lit as the top
        o.gn = normalize(gn.x * p.r0.xyz + gn.y * p.r1.xyz + gn.z * p.r2.xyz);
    }
    return o;
}
