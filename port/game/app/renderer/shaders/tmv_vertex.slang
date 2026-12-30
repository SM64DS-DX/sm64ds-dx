// MetalFX temporal: depth, motion and the reactive mask, made from the position buffer (one fullscreen triangle;
// depth through the fragment's own depth): the triangle. (Was post_sun_tone.metal; tmv_fragment.slang draws it.)
struct TVOut { float4 pos : SV_Position; };

[shader("vertex")]
TVOut tmv_vertex(uint vid : SV_VertexID) {
    const float2 uv = float2((vid << 1) & 2, vid & 2);
    TVOut o; o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); return o;
}
