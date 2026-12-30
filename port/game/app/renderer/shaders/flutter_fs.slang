// The flat butterflies, petals and falling leaves (flutter_vs; was grass_flutter.metal).
#include "../shader_types.h"   // the structs the C++ reads too (GrassP, Blade, Flutter)
#include "grass_common.slang"
import scene_common;
ConstantBuffer<GrassP> p : register(b4);

[shader("fragment")]
F3 flutter_fs(GOut i) {
    const float2 q = i.q;
    float3 c = i.color;
    if (i.flags == 2u) {   // two wings either side of a dark body
        const float wing = length(float2((abs(q.x) - 0.5) / 0.5, (q.y - 0.15) / 0.75));
        const float lower = length(float2((abs(q.x) - 0.4) / 0.38, (q.y + 0.55) / 0.42));
        const bool body = abs(q.x) < 0.09 && abs(q.y) < 0.75;
        if (!body && wing > 1.0 && lower > 1.0) discard;
        if (body) c = float3(0.12, 0.1, 0.08);
        else if (wing < 1.0) c *= lerp(1.1, 0.75, wing);
    } else if (i.flags == 4u) {   // a leaf: pointed at both ends, a darker midrib
        const float edge = (1.0 - q.y * q.y) - abs(q.x);
        if (edge < 0.0) discard;
        // a darker rim (and midrib), so a leaf still reads in front of its own crown
        c *= edge < 0.16 ? 0.55 : abs(q.x) < 0.1 ? 0.78 : lerp(1.08, 0.9, abs(q.x));
    } else if (length(q) > 1.0) discard;
    F3 o;
    o.cov = float4(0, 0, 0, 0);   // (not written: its pipeline masks the coverage)
    o.color = float4(c, 1.0);
    o.pos = float4(i.eye, 1.0 + p.moving);
    o.nrm = float4(0, 0, 1, 1.0);
    return o;
}
