// Weather and ambience (fx_vs, fx_fs, card_fs; were weather_fx.metal): what the particles' vertex shader hands on,
// and the hashes and lava's swell both ends use. (Plain functions, not [ForceInline]: inlined by Slang, their parts
// came in another order and the compiler's fast-math sums another way -- a hair off the Metal.)
module weather_common;

public struct FxOut {   // style 1: a lava bubble (a crusted dome) ... (fx_fs: the kinds of picture)
    public float4 pos : SV_Position;
    public float2 q : QUAD;
    public float4 color : COLOR;
    public nointerpolation float style : STYLE;
};
// lava's swell (world units, up from its surface, >= 0.25): the host's lava_swell, the same
public float lava_swell(float x, float z, float t) {
    t *= 0.33f;   // slow: molten rock, not water
    const float a = sin(x * 0.045 + t * 0.9) * cos(z * 0.038 - t * 0.7);
    const float b = sin((x + z) * 0.071 + t * 1.4) * sin((x - z) * 0.053 - t * 0.6);
    return 0.25 + 1.6 * (0.5 + 0.5 * (0.6 * a + 0.4 * b));
}
public float hash1(uint n) {
    n = (n << 13u) ^ n;
    n = n * (n * n * 15731u + 789221u) + 1376312589u;
    return float(n & 0x7fffffffu) / float(0x7fffffff);
}
public float3 hash3(uint n) { return float3(hash1(n * 3u + 1u), hash1(n * 3u + 2u), hash1(n * 3u + 3u)); }
