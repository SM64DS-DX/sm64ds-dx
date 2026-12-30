// The 3D layer's shared pieces (were scene3d.metal's): what its vertices hand on, the G-buffer it writes and the
// clouds' shadows on the ground.
module scene_common;

// The G-buffer the post-processing reads: colour (half float, so highlights may pass 1.0), eye-space
// position with the material class in w (0 nothing drawn, 1 + class otherwise; sky is class 6), and the normal with
// the surface's flags in w (1 solid, 0.5 translucent); and how much of that surface is covered by see-through things drawn
// over it (cov: the shadow passes shade what lies behind, not the puff of smoke in front of it).
public struct F3 {
    public float4 color : SV_Target0;
    public float4 pos : SV_Target1;
    public float4 nrm : SV_Target2;
    public float4 cov : SV_Target3;   // how much see-through (particles, glass) lies over what pos/nrm hold: written (alpha
                                      // blended into one channel) only by _tri_blend / _tri_eq_blend, read by the shadows
};

// What tri_vs hands the 3D layer's fragments (tri_fs, tri_water_fs, tri_eq_fs)
public struct V3Out {
    public float4 pos : SV_Position;
    public float2 uv : UV;
    public float4 color : COLOR;
    public float3 eye : EYE;
    public float3 normal : NRM;
    public float3 snormal : SNRM;                     // plain scenery's smooth normal (sc_corner; zero: none)
    public nointerpolation float4 dif : DIF;          // material diffuse, light mask in w
    public nointerpolation float4 amb : AMB;          // material ambient, fog flag in w
    public nointerpolation float4 emi : EMI;          // emission
    public float wc : WC;                             // clip W: the depth a W-buffered frame stores
    public float2 bary : BARY;                        // a light shaft's barycentrics (its sheet's outer edges fade)
};

// Clouds' shadows drifting over the ground: soft blobs of two octaves of value noise in world x, z (view units),
// moving with the wind. 1 in the sun, less under a cloud.
// (Plain functions, not [ForceInline]: Slang inlined cloud_shade as a one-pass loop and Rainbow Ride's tinted shadows
// came out a hair off the Metal; inlined by the Metal compiler, as before, they match.)
float cnoise_h(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
public float cnoise(float2 x) {
    const float2 i = floor(x), f = frac(x), u = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(cnoise_h(i), cnoise_h(i + float2(1, 0)), u.x), lerp(cnoise_h(i + float2(0, 1)), cnoise_h(i + float2(1, 1)), u.x), u.y);
}
public float cloud_shade(float2 xz, float t, float strength) {
    if (strength <= 0.0) return 1.0;
    const float2 q = xz / 240.0 + float2(t * 0.03, t * 0.012);
    const float n = 0.65 * cnoise(q) + 0.35 * cnoise(q * 2.3 + 17.0);
    return 1.0 - strength * smoothstep(0.44, 0.64, n);
}
