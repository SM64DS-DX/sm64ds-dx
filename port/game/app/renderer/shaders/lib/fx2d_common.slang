// The 2D effects' colour (core/scene/fx2d.h): the sRGB curve both ways, and one group's look in linear light -- tint,
// exposure, saturation. #included by the effects' builds of the compose (c2d_common's C2D_FX) and by quad_fs (the
// bloom's halo, added in linear light).
#pragma once

float3 fx2_lin(float3 c) {
    c = max(c, float3(0));
    return select(c <= float3(0.04045), c / 12.92, pow((c + 0.055) / 1.055, float3(2.4)));
}
float3 fx2_srgb(float3 l) {
    l = max(l, float3(0));
    return select(l <= float3(0.0031308), l * 12.92, 1.055 * pow(l, float3(1.0 / 2.4)) - 0.055);
}
// one group's look on a linear colour: exposure (a gain), saturation about its luminance, then the tint (a colour
// filter: on a desaturated colour it gives that colour's shades)
float3 fx2_look(float3 lin, float4 grade, float sat) {
    lin *= exp2(grade.w);
    const float y = dot(lin, float3(0.2126, 0.7152, 0.0722));
    return max(y + (lin - y) * sat, float3(0)) * grade.rgb;
}
