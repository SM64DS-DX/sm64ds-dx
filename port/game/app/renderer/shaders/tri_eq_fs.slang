// The DS's depth-equal test (POLYGON_ATTR bit 14; lib/tri_shade.slang; was scene3d.metal): the polygon draws only where
// what is already there is at its own depth, within a margin -- decals that hug the surface below, like the shockwave
// rings on Bowser's arena, which a plain depth test would draw wherever they lift off the floor. Here the G-buffer's
// eye position (read in place: Metal's [[color(1)]] input) stands for the depth buffer: the DS's W-buffer margin, 0xFF
// in 20.12, is 16 eye units, widened with distance for the half-float store.
#include "../shader_types.h"   // the structs the C++ reads too (B3, Frame3, Prints)
#include "tri_shade.slang"
[[vk::input_attachment_index(1)]] SubpassInput<float4> there_in;

[shader("fragment")]
F3 tri_eq_fs(V3Out vin) {
    const float4 there = there_in.SubpassLoad();
    if (there.w < 0.5 || abs(there.z - vin.eye.z) > max(16.0, abs(vin.eye.z) * (1.0 / 512.0))) discard;
    return tri_shade(vin, -1.0);
}
