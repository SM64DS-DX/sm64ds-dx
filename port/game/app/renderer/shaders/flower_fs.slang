// The meadow flowers' heads: petals round a yellow centre (was grass_flutter.metal).
#include "../shader_types.h"   // the structs the C++ reads too (GrassP, Blade, Flutter)
#include "grass_common.slang"
import scene_common;
ConstantBuffer<GrassP> p : register(b4);

[shader("fragment")]
F3 flower_fs(GOut i) {
    const float r = length(i.q), a = atan2(i.q.y, i.q.x);
    const float petals = 0.55 + 0.45 * abs(cos(2.5 * a + float(i.flags >> 8) * 0.7));
    if (r > petals) discard;
    float3 c = i.color * lerp(1.05, 0.8, r);
    if (r < 0.3) c = lerp(float3(1.0, 0.82, 0.2), float3(0.95, 0.6, 0.1), r / 0.3);   // the centre
    F3 o;
    o.cov = float4(0, 0, 0, 0);   // (not written: its pipeline masks the coverage)
    o.color = float4(c * cloud_shade(i.world.xz, p.cam.w, p.clouds), 1.0);
    o.pos = float4(i.eye, 1.0 + p.moving);
    o.nrm = float4(0, 0, 1, 1.0);
    return o;
}
