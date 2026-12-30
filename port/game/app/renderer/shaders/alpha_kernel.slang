// MetalFX's upscalers keep no alpha (their picture comes out opaque): the 3D's coverage put back from the picture
// before them (a, the render's own size, filtered up) onto theirs (b), into dst. The layer is straight alpha (quad_fs
// lerps by it) over black where nothing is drawn, so their edges came out mixed with that black: divided back out by
// the coverage; nothing drawn: clear, no ringing over the 2D beneath (the minigames' 3D over 2D).
import post_common;
import samplers;

// jit: the render's own offset, its pixels (MetalFX temporal draws each frame moved by it: its viewport's origin)
struct AlphaP { float2 jit; };
Texture2D<float4> a : register(t0);
Texture2D<float4> b : register(t1);
WTexture2D<float4> dst : register(u2);
ConstantBuffer<AlphaP> p : register(b0);

[shader("compute")] [numthreads(16, 16, 1)]
void alpha_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dd = dims(dst);
    if (gid.x >= dd.x || gid.y >= dd.y) return;
    const float2 uv = (float2(gid) + 0.5) / float2(dd);
    const float al = saturate(a.SampleLevel(s_linear, uv + p.jit / float2(dims(a)), 0).a);
    const float4 c = b.Load(int3(int2(gid), 0));
    dst.Store(int2(gid), al < 1.0 / 512.0 ? float4(0, 0, 0, 0) : float4(al < 0.999 ? c.rgb / al : c.rgb, al));
}
