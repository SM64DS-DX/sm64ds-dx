// The soft drop shadow under an overlay picture of the app's own (split.mm hudShadow: VS's and co-op's boards, meters,
// team counter) -- Display -> HUD shadows, the same look as the 2D's (core/scene/fx2d's "HUD shadow"): the picture's
// alpha blurred (a 5 x 5 binomial: sigma one step) in black, premultiplied, drawn under it offset down-right. The quad is
// the picture's box grown by the blur's reach: map takes its uv to the picture's (outside it: nothing).
import samplers;
struct VO { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
Texture2D<float4> t : register(t0);
// map: the picture's uv = (uv - map.xy) * map.zw; step: xy one blur step in the picture's uv, z the opacity
struct SplitShadow { float4 map; float4 step; };
ConstantBuffer<SplitShadow> sp : register(b0);

[shader("fragment")]
float4 split_fs_shadow(VO i) : SV_Target {
    const float2 c = (i.uv - sp.map.xy) * sp.map.zw;
    float a = 0;
    for (int y = 0; y < 5; ++y) {
        const float wy = y == 2 ? 6.0 : (y == 1 || y == 3) ? 4.0 : 1.0;
        for (int x = 0; x < 5; ++x) {
            const float wx = x == 2 ? 6.0 : (x == 1 || x == 3) ? 4.0 : 1.0;
            const float2 p = c + float2(x - 2, y - 2) * sp.step.xy;
            if (all(p >= float2(0)) && all(p <= float2(1))) a += wx * wy * t.SampleLevel(s_linear, p, 0).a;
        }
    }
    return float4(0, 0, 0, saturate(a / 256.0 * sp.step.z));
}
