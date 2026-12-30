// Light shafts: for each pixel, a march toward the sun gathering the open sky on the way, the sun's close surround
// weighted most: the gaps past hills, trees, the castle and the clouds stream light, the solid parts throw shadow.
// At half size. sp: x, y the sun (uv), z the strength, w the image's aspect (w / h). (Was post_sun_tone.metal.)
import post_common;

struct F4 { float4 v; };
Texture2D<float4> col : register(t0);
Texture2D<float4> pos : register(t1);
WTexture2D<float4> dst : register(u2);
ConstantBuffer<F4> sp : register(b0);

[shader("compute")] [numthreads(16, 16, 1)]
void rays_kernel(uint2 gid : SV_DispatchThreadID) {
    const uint2 dd = dims(dst);
    if (gid.x >= dd.x || gid.y >= dd.y) return;
    const float4 s = sp.v;
    const float2 uv = (float2(gid) + 0.5) / float2(dd);
    const int N = 48;
    const float2 step = (s.xy - uv) / float(N);
    const float j = frac(sin(dot(float2(gid), float2(12.9898, 78.233))) * 43758.5453);   // jitter: no banding
    float2 q = uv + step * j;
    float acc = 0, decay = 1;
    for (int i = 0; i < N; ++i) {
        q += step;
        const float r = length((q - s.xy) * float2(s.w, 1.0));
        acc += sky_open(pos, col, q, s.xy, s.w) * exp(-r * 7.0) * decay;
        decay *= 0.985;
    }
    const float v = acc / float(N) * s.z * 0.55;
    dst.Store(int2(gid), float4(float3(1.0, 0.92, 0.74) * v, 1));
}
