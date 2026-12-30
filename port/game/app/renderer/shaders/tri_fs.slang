// The 3D layer's fragments (lib/tri_shade.slang; was scene3d.metal).
#include "../shader_types.h"   // the structs the C++ reads too (B3, Frame3, Prints)
#include "tri_shade.slang"

[shader("fragment")]
F3 tri_fs(V3Out vin) {
    // A see-through polygon with a clear-or-solid DS texture, drawn twice (cutout 2, then 3): where its upscaled art is
    // at least half covered it claims the polygon ID, as the DS's solid texels do; its soft rim, drawn after, claims
    // nothing. (The rim of Peach's signature took the ID over the sky, and the letter's paper -- the same ID, drawn
    // after -- left it as a blue outline.)
    // (cutout 4: the same solid part of a wipe's mask at the lens -- the cannon's scope -- which also clears the
    // G-buffer under it, as the sky has it but for z +1, so nothing behind the black is lit after and the sun is
    // neither seen through it nor drawn over it: _tri_lens writes it)
    if (b.cutout >= 2) {
        const bool claims = tex.Sample(smp, vin.uv / b.texsize).a >= 0.5;
        if (claims != (b.cutout == 2 || b.cutout == 4)) discard;
    }
    F3 o = tri_shade(vin, -1.0);
    if (b.pad3 > 0) o.color.a *= float(b.pad3) / 1000.0;   // (an object faded whole between the camera and the player)
    o.cov.a = o.color.a;
    if (b.cutout == 4) { o.pos = float4(0, 0, 1, 0); o.nrm = float4(0, 0, 0, 0); }   // (z +1: post_common's lens_at)
    return o;
}
