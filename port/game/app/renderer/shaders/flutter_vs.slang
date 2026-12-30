// Butterflies over the flower patches (flat, the old kind), petals and falling leaves (was grass_flutter.metal): each
// butterfly circles its patch's middle, rising and dipping, wings beating, and flees -- up and away -- from a player
// close by, drifting back once they have gone. Petals: a few lifted where a player runs through flowers, tumbling
// down and fading. All drawn as small quads.
#include "../shader_types.h"   // the structs the C++ reads too (GrassP, Blade, Flutter)
#include "grass_common.slang"
ConstantBuffer<GrassP> p : register(b4);
StructuredBuffer<Flutter> fl : register(t5);

[shader("vertex")]
GOut flutter_vs(uint vid : SV_VertexID, uint iid : SV_InstanceID) {
    const Flutter f = fl[iid];
    const float t = p.cam.w, sd = f.home_seed.w;
    const float2 corner = float2(vid & 1, vid >> 1) * 2 - 1;
    float3 w;
    float size, flap = 1;
    uint kind;
    if (f.col.w < 0) {   // butterfly
        const float a = t * (0.6 + 0.4 * sd) + sd * 40.0;
        w = f.home_seed.xyz + float3(cos(a) * 12.0 + sin(a * 2.3) * 4.0, 9.0 + 3.0 * sin(a * 1.7 + sd * 9.0), sin(a) * 12.0 + cos(a * 1.9) * 4.0);
        float scare = 0;
        float2 away = float2(0);
        for (int i = 0; i < min(p.trail_n, 4); ++i) {
            const float2 d = w.xz - p.trail[i].xz;
            const float dl = length(d);
            const float k = 1.0 - smoothstep(10.0, 20.0, dl);
            if (k > scare) { scare = k; away = dl > 1e-3 ? d / dl : float2(1, 0); }
        }
        w += float3(away.x * 14.0, 10.0, away.y * 14.0) * scare;
        flap = abs(sin(t * (14.0 + 6.0 * scare) + sd * 30.0));
        size = 5.0;   // a good deal bigger than the flowers, as the game draws its creatures
        kind = 2u;
    } else if (sd < 0) {   // a falling leaf: placed by gatherFlutters, turning over as it falls
        w = f.home_seed.xyz;
        size = 2.6 * f.col.w;   // shrinking away, once it has lain a while
        flap = 0.3 + 0.7 * abs(cos(t * 2.4 + sd * 17.0));
        kind = 4u;
    } else {             // petal
        const float age = t - f.col.w;
        w = f.home_seed.xyz + float3(sin(sd * 40.0) * age * 2.0, 2.5 + age * (3.0 - age * 2.2), cos(sd * 40.0) * age * 2.0)
            + float3(sin(age * 5.0 + sd * 9.0), 0, cos(age * 4.0 + sd * 7.0)) * 0.6;
        size = 1.4;
        flap = 0.5 + 0.5 * abs(cos(age * 6.0 + sd * 20.0));
        kind = 3u;
    }
    const float3 eye = w.x * p.r0.xyz + w.y * p.r1.xyz + w.z * p.r2.xyz + p.t.xyz;
    float2 off = float2(corner.x * size * flap, corner.y * size * (kind == 2u ? 0.7 : 1.0));
    if (kind == 4u) {   // a leaf, long and narrow, spinning slowly in the view
        const float a = t * (0.9 + 0.6 * frac(-sd * 7.3)) - sd * 11.0;
        off = mul(float2(off.x * 0.55, off.y), float2x2(cos(a), sin(a), -sin(a), cos(a)));   // (Metal's float2x2(...) * v)
    }
    const float4 c = mul(float4(eye + float3(off, 0), 1.0), p.proj);   // (Metal's p.proj * v)
    GOut o;
    o.pos = float4(c.x * p.xscale, c.y, (c.z + c.w) * 0.5, c.w);
    o.eye = eye;
    o.n = float3(0, 0, 1);
    o.color = f.col.xyz;
    o.q = corner;
    o.flags = kind;
    o.world = w;
    o.gn = float3(0);   // (flutter_fs reads none)
    return o;
}
