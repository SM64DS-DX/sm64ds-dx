// VS Battle's ammo card (fx kind 26, fx_vs): its picture, unpremultiplied over the scene (was weather_fx.metal).
import samplers;
import scene_common;
import weather_common;
Texture2D<float4> tex : register(t0);

[shader("fragment")]
F3 card_fs(FxOut i) {
    const float4 c = tex.Sample(s_linear, float2(i.q.x * 0.5 + 0.5, 0.5 - i.q.y * 0.5));
    if (c.a < 0.5) discard;   // (its edge cut: it writes the position buffer, all or nothing)
    F3 o;
    o.cov = float4(0, 0, 0, 0);   // (not written: its pipeline masks the coverage)
    o.color = float4(c.rgb / max(c.a, 1e-4), c.a * i.color.a);
    o.pos = float4(0); o.nrm = float4(0);   // (as the sky: the later shadows and shading pass it by -- the grass behind's had shown on it)
    return o;
}
