// The overhead's first layer: what lies over the floors in view (ov_floor_kernel) -- from the very bottom, the layers
// went to what is under them (in the lobby: the basement and the floor itself took all four, none reached Mario).
// (Was post_lamps.metal.)
struct OvOut { float4 pos : SV_Position; };
Texture2D<float4> fl : register(t0);

[shader("fragment")]
void ov_first_fs(OvOut i) {
    if (i.pos.z <= fl.Load(int3(int2(uint2(i.pos.xy)), 0)).r + 0.0002) discard;   // (half a unit over the floor)
}
