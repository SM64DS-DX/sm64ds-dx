// The silhouette through walls: which pixels hide a player, and whose they are -- sil_share_kernel counts them,
// after_kernel draws them.
module sil_common;
import post_common;

// whether the scenery at a pixel hides the player there. pos, nrm: the picture's surfaces (eye space); pz: the players'
// nearest eye z (sil_vs; 0 none there)
public bool sil_hidden(int2 at, Texture2D<float4> pos, Texture2D<float4> nrm, Texture2D<float4> pz) {
    const uint2 dd = dims(pz);
    const int w = int(dd.x), h = int(dd.y);
    const float4 P = pos.Load(int3(at, 0));
    float z = pz.Load(int3(at, 0)).r;
    // (the player's nearest depth over a little area round the pixel, not the pixel's alone: a rounded model's surface
    //  -- Rounded models -- bulges past its flat triangles, so at the head's outline over the body the head stood
    // "in front of" the body's flat depth and drew dark bits round Yoshi's head, arms and legs)
    if (z != 0.0 && P.w != 0.0 && P.z > z + 1.6) {
        const float rr = max(2.0, float(h) / 180.0);
        for (int k = 0; k < 16 && P.z > z + 1.6; ++k) {
            const float ang = float(k) * 0.7853982, rad = rr * (k < 8 ? 1.0 : 0.5);
            const int2 q = clamp(int2(float2(at) + float2(cos(ang), sin(ang)) * rad), int2(0), int2(w - 1, h - 1));
            const float qz = pz.Load(int3(q, 0)).r;
            if (qz != 0.0) z = max(z, qz);   // (eye z is negative: the larger, the nearer)
        }
    }
    if (z == 0.0 || P.w == 0.0 || P.z <= z + 1.6) return false;
    // (grass blades, hedge leaves, the meadow's flowers and tufts, butterflies: nothing)
    const float4 N = nrm.Load(int3(at, 0));
    if (abs(N.w - 0.996) < 0.0007 || abs(N.w - 0.9945) < 0.0004 || abs(N.w - (1.0 + 1.0 / 1024.0)) < 0.0004 ||
        (N.w == 1.0 && N.z > 0.999 && abs(N.x) + abs(N.y) < 0.002)) return false;
    // (nor where water or another see-through surface stands in front: the player shows through it already, and frosting
    //  the bright surface turned a swimmer just under the moat's top near-white. Class in pos.w, tri_shade: 3 water;
    //  nrm.w 0.5 a translucent surface)
    return !(int(P.w + 0.5) - 1 == 3 || abs(N.w - 0.5) < 0.01);
}

// whose pixel: the player (0..3) standing nearest to its point -- P a surface seen at the pixel, z the player's own depth
// there, on the same line from the eye; pl: the players' places in eye space, w 1 if there
public int sil_whose(float4 P, float z, float4 pl[4]) {
    const float3 at = P.xyz * (z / min(P.z, -1e-3));
    int who = 0;
    float best = 1e30;
    for (int i = 0; i < 4; ++i) {
        const float3 d = at - pl[i].xyz;
        const float dd = dot(d, d);
        if (pl[i].w > 0.5 && dd < best) { best = dd; who = i; }
    }
    return who;
}
