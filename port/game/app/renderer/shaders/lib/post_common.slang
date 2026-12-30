// Helpers the post shaders share (from post_after.metal, post_sun_tone.metal and post_rt.metal). No resources here: an entry
// point's own file declares those, with the Metal slots the renderer binds.
module post_common;
import samplers;

public uint2 dims(WTexture2D<float4> t) { uint w, h; t.GetDimensions(w, h); return uint2(w, h); }
public uint2 dims(Texture2D<float4> t) { uint w, h; t.GetDimensions(w, h); return uint2(w, h); }

// (post_rt.metal's, which keeps its own Metal copies: the ray tracers stay Metal)
public float hash(uint2 p, uint f) {
    uint h = p.x * 1973u + p.y * 9277u + f * 26699u;
    h = (h ^ (h >> 13)) * 0x5bd1e995u;
    return float(h & 0xFFFFFFu) / 16777216.0;
}
// a normal in 12 bits: octahedral, 6 bits a side
public uint oct_pack6(float3 n) {
    n /= (abs(n.x) + abs(n.y) + abs(n.z));
    float2 o = n.z >= 0 ? n.xy : (1.0 - abs(n.yx)) * select(n.xy >= 0, float2(1), float2(-1));
    const uint2 q = uint2(clamp(round((o * 0.5 + 0.5) * 63.0), 0.0, 63.0));
    return q.x | (q.y << 6);
}
public float3 oct_unpack6(uint u) {
    const float2 o = float2(u & 63u, (u >> 6) & 63u) / 63.0 * 2.0 - 1.0;
    float3 n = float3(o, 1.0 - abs(o.x) - abs(o.y));
    const float t = max(-n.z, 0.0);
    n.xy += select(n.xy >= 0, float2(-t), float2(t));
    return normalize(n);
}
float4 at_clamped(Texture2D<float4> pos, uint2 gid, uint2 dim, int2 o) { return pos.Load(int3(clamp(int2(gid) + o, int2(0), int2(dim) - 1), 0)); }
// The normal at a pixel, from the normal buffer (n) and its place (P): toward the camera where it came out nothing. At a
// model's outline the edge smoothing averages a face's normal with its neighbour's turned the other way: exactly opposite,
// they left zero, normalised to not-a-number -- one pixel by Luigi's cap, which the reflections' blur then spread into
// black stripes over the wall behind him (Big Boo's Haunt)
public float3 unit_normal(float3 n, float3 P) { return dot(n, n) > 1e-8 ? normalize(n) : -normalize(P); }
// A smooth normal's flat face (from the neighbouring pixels' positions, the nearer pair each way); N where the
// neighbours are not on the same surface, or the guess turns far from it
public float3 face_normal(Texture2D<float4> pos, uint2 gid, float3 P, float3 N) {
    const uint2 dim = dims(pos);
    const float4 xr = at_clamped(pos, gid, dim, int2(1, 0)), xl = at_clamped(pos, gid, dim, int2(-1, 0)),
                 yd = at_clamped(pos, gid, dim, int2(0, 1)), yu = at_clamped(pos, gid, dim, int2(0, -1));
    const float3 dx = abs(xr.z - P.z) < abs(xl.z - P.z) ? xr.xyz - P : P - xl.xyz;
    const float3 dy = abs(yd.z - P.z) < abs(yu.z - P.z) ? yd.xyz - P : P - yu.xyz;
    const float3 f = cross(dx, dy);
    const float span = 0.03 * max(1.0, -P.z) + 0.2;
    float3 Nf = N;
    if (length(f) > 1e-6 && length(dx) < span && length(dy) < span) {
        Nf = normalize(f);
        if (dot(Nf, N) < 0) Nf = -Nf;
        if (dot(Nf, N) < 0.5) Nf = N;   // a crease, or a guess gone wrong: the smooth one
    }
    return Nf;
}

// A wipe's mask at the lens -- the cannon's scope, a door's circle -- at q (uv): its solid black leaves the position
// buffer as the sky's, but for z +1 (behind the eye: no surface is there) -- tri_fs, cutout 4. 1 there, 0 elsewhere
public float lens_at(Texture2D<float4> pos, float2 q) {
    const uint2 pd = dims(pos);
    const float4 P = pos.Load(int3(uint2(clamp(q, 0.0, 0.9999) * float2(pd)), 0));
    return P.w < 0.5 && P.z > 0.5 ? 1.0 : 0.0;
}
// How open the sky is at q (uv): the position buffer's class (nothing drawn or sky), the sun's own disc open, and a
// cloud (bright, pale) mostly closed; a lens mask's black closed (the sun was drawn over the cannon's scope).
// sun: the sun (uv); aspect: w / h
public float sky_open(Texture2D<float4> pos, Texture2D<float4> col, float2 q, float2 sun, float aspect) {
    const uint2 pd = dims(pos);
    const uint2 pp = uint2(clamp(q, 0.0, 0.9999) * float2(pd));
    const float4 P = pos.Load(int3(pp, 0));
    const int cls = int(P.w + 0.5) - 1;
    if (!(cls < 0 || cls == 6)) return 0.0;
    if (P.w < 0.5 && P.z > 0.5) return 0.0;   // (the lens mask: lens_at)
    if (length((q - sun) * float2(aspect, 1.0)) < 0.06) return 1.0;   // the sun's own disc: open
    const float3 c = col.SampleLevel(s_linear, q, 0).rgb;
    return 1.0 - 0.75 * saturate((min(c.r, min(c.g, c.b)) - 0.55) * 3.0);
}
