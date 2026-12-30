// Grass blades into the G-buffer like the scenery (was grass_flutter.metal).
#include "../shader_types.h"   // the structs the C++ reads too (GrassP, Blade, Flutter)
#include "grass_common.slang"
import scene_common;
ConstantBuffer<GrassP> p : register(b4);

[shader("fragment")]
F3 grass_fs(GOut i) {
    F3 o;
    o.cov = float4(0, 0, 0, 0);   // (not written: its pipeline masks the coverage)
    o.color = float4(i.color * cloud_shade(i.world.xz, p.cam.w, p.clouds), 1.0);
    o.pos = float4(i.eye, 1.0 + p.moving);
    float3 n = normalize(i.n);
    if (dot(n, -i.eye) < 0) n = -n;
    const bool as_ground = dot(i.gn, i.gn) > 0.25;
    if (as_ground) n = normalize(i.gn);   // grass: the ground's (grass_vs)
    o.nrm = float4(n, as_ground ? 0.996 : 1.0);   // (0.996: grass, the ray tracer's occlusion sparse over it -- the post passes)
    // a hedge's leaf rising above the side's top edge: in the open, the sun on it (0.9945: the ray tracer leaves it
    // unshadowed -- from just under the edge its rays met the hedge behind it, and the edge's leaves stood dark against
    // the sunlit lawn)
    if ((i.flags & 64u) != 0) o.nrm.w = 0.9945;
    return o;
}
