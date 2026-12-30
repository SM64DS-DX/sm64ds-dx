// Water and ice (the G-buffer's translucent pipeline; lib/tri_shade.slang; was scene3d.metal): the eye position already
// there (read in place: Metal's [[color(1)]] input) is what lies beneath, for the depth tint.
#include "../shader_types.h"   // the structs the C++ reads too (B3, Frame3, Prints)
#include "tri_shade.slang"
[[vk::input_attachment_index(1)]] SubpassInput<float4> there_in;

[shader("fragment")]
F3 tri_water_fs(V3Out vin) {
    const float4 there = there_in.SubpassLoad();
    float thick = there.w > 0.5 ? length(there.xyz - vin.eye) : -1.0;
    const int cls = int(there.w + 0.5) - 1;
    const float e = there.w - float(cls + 1);   // what is kept in its fraction
    bool over_model = there.w > 0.5 && cls != 3 && cls != 4 && abs(e - 0.4) < 0.05;   // (a model's mark: tri_shade)
    // On a pixel whose samples differ beneath (a model's triangle edges, its outline) the shader runs once for each
    // group of samples, each writing its own -- but the eye position read is the pixel's, which the first group has
    // already overwritten with the water's own: no depth beneath, and a swimmer's triangles showed through as lines of
    // untinted water. The water keeps the depth it measured in its eye position's w (below the class's rounding,
    // tri_shade): read back at its own position, that is used.
    if ((cls == 3 || cls == 4) && thick >= 0.0 && thick < max(0.05, length(vin.eye) * 0.003)) {
        if (abs(e) > 0.01) {   // (below the class: that was over a model)
            const float t = saturate((abs(e) - 0.02) / 0.4);
            thick = 20.0 * t / max(1.0 - t, 1e-3);
            over_model = e < 0.0;
        }
    }
    return tri_shade(vin, thick, over_model);
}
