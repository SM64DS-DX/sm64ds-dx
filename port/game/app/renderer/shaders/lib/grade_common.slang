// The level's colour look (Graphics -> Colour grading; core/scene/level_look's level_grade) on a colour as stored -- the same sums
// as after_kernel's graded(), for the 2D drawn with the 3D (Graphics -> 2D matches the 3D: quad_fs, m2d_bright_kernel).
// g0: x saturation, y contrast (about 0.45), z the shadows' lift; g1 rgb the shadows' tint; g2 rgb the highlights'.
#pragma once

float3 level_graded(float3 x, float4 g0, float4 g1, float4 g2) {
    x = max(x, 0.0);
    const float3 lo = min(x, 1.0);
    const float l = dot(lo, float3(0.2126, 0.7152, 0.0722));
    float3 y = max(lerp(float3(l), lo, g0.x), 0.0);
    y = max(y + (y - 0.45) * (g0.y - 1.0), 0.0);
    y += g0.z * (1.0 - saturate(y)) * (1.0 - saturate(y));
    const float ws = (1.0 - l) * (1.0 - l), wh = l * l;
    y *= lerp(float3(1.0), g1.rgb, ws) * lerp(float3(1.0), g2.rgb, wh);
    return y + (x - lo);
}
