// The overhead's next layer up: what lies under the one before (first) by more than a little. (Was post_lamps.metal.)
struct OvOut { float4 pos : SV_Position; };
Texture2D<float> first : register(t0);   // (a depth texture, read)

[shader("fragment")]
void ov_peel_fs(OvOut i) {
    const float d0 = first.Load(int3(int2(uint2(i.pos.xy)), 0));
    if (i.pos.z <= d0 + 0.0004) discard;   // (a unit at the 2500-unit depth range)
}
