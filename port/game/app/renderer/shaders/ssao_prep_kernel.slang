// Screen-space occlusion with no ray pass this frame (Ambient occlusion: Screen space, and nothing traced -- a Mac
// without ray tracing, or Shadow mapped with reflections off), all at half size: ssao_kernel works it out at each 2x2's
// top-left pixel, ssao_resolve_kernel smooths it over its neighbours of a like distance and keeps it across frames (as
// shade_kernel does the traced one), and after_kernel multiplies it in, each pixel from the four nearest at its own
// distance. (At full size, through the traced occlusion's keys and denoiser, it cost ~7 ms a picture at 3024x1964 --
// more than the rays: each full-size pass that reads the position and the normal is ~1.5 ms.)
// This: the half-size copy it reads (each 2x2's top-left pixel): xyz the eye position, w's bits: 0-2 the class + 1 (0:
// nothing, 7: sky), 3 not an occluder (grass, flowers, butterflies, see-through), 4 a smooth normal, 5 no occlusion of
// its own (see-through, a hedge's leaf above its top edge), 6 a model's own (it moves by itself), 8-19 the normal it is
// shaded by (octahedral: oct_pack6) -- a smooth normal's flat face. Its neighbours' positions for each sample were the
// full-size buffer's, scattered: 1.7 ms of reads at 3024x1964. (Was post_ssao.metal.)
import post_common;

Texture2D<float4> pos : register(t0);
Texture2D<float4> nrm : register(t1);
WTexture2D<float4> g : register(u2);

[shader("compute")] [numthreads(16, 16, 1)]
void ssao_prep_kernel(uint2 qid : SV_DispatchThreadID) {
    const uint2 gd = dims(g);
    if (qid.x >= gd.x || qid.y >= gd.y) return;
    const uint2 gid = min(qid * 2u, dims(pos) - 1u);
    const float4 P4 = pos.Load(int3(gid, 0)), N4r = nrm.Load(int3(gid, 0));
    const float4 N4 = float4(N4r.xyz, abs(N4r.w));
    const uint cls1 = uint(clamp(int(P4.w + 0.5), 0, 7));
    const float mw = N4.w;
    const bool see = mw < 0.9;
    const bool notocc = see || (mw > 0.993 && mw < 0.999) || abs(N4r.w - (1.0 + 1.0 / 1024.0)) < 1e-4 ||
                        (N4r.w == 1.0 && all(N4r.xyz == float3(0, 0, 1)));
    const bool smooth_n = N4r.w < -0.5 || (mw > 0.9 && mw < 0.99);
    const bool leaf = N4r.w > 0.9940 && N4r.w < 0.9950;
    const bool model = N4r.w < -0.5 || (mw > 0.9 && mw < 0.99);
    float3 N = normalize(N4.xyz + 1e-6);
    if (cls1 >= 1u && cls1 != 7u) {
        if (dot(N, -normalize(P4.xyz)) < 0 && !smooth_n) N = -N;
        if (smooth_n) N = face_normal(pos, gid, P4.xyz, N);
    }
    const uint bits = cls1 | (notocc ? 8u : 0u) | (smooth_n ? 16u : 0u) | (see || leaf ? 32u : 0u) | (model ? 64u : 0u) |
                      (oct_pack6(N) << 8);
    g.Store(int2(qid), float4(P4.xyz, asfloat(bits)));
}
