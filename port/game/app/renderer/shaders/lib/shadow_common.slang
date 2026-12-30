// The sun's depth maps looked up (smap_kernel and ism_kernel's straight-down one; was post_shadow_map.metal). Not a
// module: it needs SMParams (shader_types.h), so the entry files #include it after shader_types.h.
// sm: the maps (Texture2DArray<float>: Slang's compare sample on it is Metal's depth2d_array sample_compare)
float sm_lit(Texture2DArray<float> sm, float3 W0, float3 Nw, ConstantBuffer<SMParams> p, int k, out bool inside) {
    // (off the surface by a texel and a half of this map's along its normal: the wide map's texels are 8x the near's,
    //  and with the near one's offset the ground there shaded itself -- a band of shadow with a straight edge, the near
    //  map's border)
    const float texel = (k == 0 ? p.reach.x : k == 1 ? p.reach.y : p.reach.w) * 2.0 / p.reach.z;
    const float3 W = W0 + Nw * texel * 1.5;
    const float4 c = mul(float4(W, 1.0), p.lvp[k]);   // (Metal's p.lvp[k] * v)
    const float2 uv = float2(c.x * 0.5 + 0.5, 0.5 - c.y * 0.5);
    const float edge = 2.0 / p.reach.z;
    inside = all(uv > edge) && all(uv < 1.0 - edge) && c.z > 0.0 && c.z < 1.0;
    if (!inside) return 1.0;
    float lit = 0;
    const float t = 1.0 / p.reach.z;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            lit += sm.SampleCmp(s_cmp, float3(uv + float2(x, y) * t * 1.25, float(k)), c.z);
    return lit / 9.0;
}
