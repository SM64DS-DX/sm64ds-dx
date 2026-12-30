#include <metal_stdlib>
#include <metal_raytracing>
using namespace metal;
using namespace raytracing;

#include "../../shader_types.h"   // the structs the C++ reads too
// (post_common's: the normal, toward the camera where the edge smoothing cancelled it out to nothing)
static inline float3 unit_normal(float3 n, float3 P) { return dot(n, n) > 1e-8 ? normalize(n) : -normalize(P); }
// The ray tracer's scene is in the world (walls, fences, bars along its axes: tight boxes in the
// tree -- in eye space a cage's bars seen at an angle had huge overlapping boxes, 47 ms a frame);
// rays are made in eye space and turned into the world. Distances are the same in both.
static inline float3 to_world_p(constant RTParams &p, float3 e) { const float3 d = e - p.wt.xyz; return float3(dot(p.w0.xyz, d), dot(p.w1.xyz, d), dot(p.w2.xyz, d)); }
static inline float3 to_world_d(constant RTParams &p, float3 v) { return float3(dot(p.w0.xyz, v), dot(p.w1.xyz, v), dot(p.w2.xyz, v)); }

float hash(uint2 p, uint f) {
    uint h = p.x * 1973u + p.y * 9277u + f * 26699u;
    h = (h ^ (h >> 13)) * 0x5bd1e995u;
    return float(h & 0xFFFFFFu) / 16777216.0;
}

float3 cosine_dir(float3 n, float u, float v) {
    const float r = sqrt(u), phi = 6.2831853 * v;
    float3 t = abs(n.y) < 0.99 ? normalize(cross(n, float3(0, 1, 0))) : normalize(cross(n, float3(1, 0, 0)));
    float3 b = cross(n, t);
    return normalize(t * (r * cos(phi)) + b * (r * sin(phi)) + n * sqrt(max(0.0, 1 - u)));
}

// What a reflected ray sees. The picture where it really shows that point (its depth there agrees
// -- a nearer thing in front, or the point off the screen, and it does not), blurred over the
// roughness's cone; else the world's own answer: the triangle hit, its colour (its texture's mean
// times its vertex colour) lit by the sun or moon, or the sky's colour where nothing is hit. Taken
// from the picture alone, reflections changed with the framing: a reflected thing off the screen
// vanished and whatever was drawn at its place showed instead -- the haunt's hut and cage swapped
// in and out of the tread plate as the camera panned, and a dark band slid as it tilted.
// a glossy pixel's reflection share (as the glossy branch of rt_kernel mixes it in)
static inline float gloss_weight(float4 N4, float3 V, float3 N, int cls) {
    const float gloss = saturate((N4.w - 1.0) / 64.0);
    const float rough = clamp(length(N4.xyz) - 1.0, 0.0, 1.0);
    const float ndv = saturate(dot(-V, N));
    const float f0 = cls == 2 ? 0.55 : 0.04;
    const float fres = f0 + (1.0 - f0) * pow(1.0 - ndv, 5.0) * (1.0 - rough * 0.7);
    return saturate(gloss * fres * 1.6);
}
static float3 reflected(constant RTParams &p, texture2d<float> colorS, texture2d<float, access::read> pos,
                        const device uint *cols, const device float *verts, uint ntri,
                        float3 P, float3 R, bool hit, float d, uint prim, float cone, uint2 gid) {
    float3 world = p.sky.rgb;
    if (hit && prim < ntri) {
        const uint c = cols[prim];
        const float3 base = float3(float((c >> 16) & 255u), float((c >> 8) & 255u), float(c & 255u)) / 255.0;
        const device float *v = verts + prim * 9;
        const float3 a = float3(v[0], v[1], v[2]), b = float3(v[3], v[4], v[5]), e = float3(v[6], v[7], v[8]);
        float3 n = cross(b - a, e - a);
        const float nl = length(n);
        float lit = 1.0;
        if (nl > 1e-6 && p.light.w > 0.5) {
            n /= nl;
            if (dot(n, to_world_d(p, R)) > 0) n = -n;                // the face the ray meets
            lit = 0.7 + 0.45 * max(0.0, dot(n, normalize(to_world_d(p, p.light.xyz))));
        }
        world = base * lit;
    }
    const float3 H = P + R * (hit ? d : 3000.0);
    const float4 clip = p.proj * float4(H, 1.0);
    if (clip.w <= 0) return world;
    const float2 uv = float2(clip.x / clip.w * p.xscale * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5);
    if (any(uv < 0.0) || any(uv > 1.0)) return world;
    // the picture shows it: the same point (within a little, more far off), or the sky for a miss --
    // at its pixel, or one a few to a side (where two walls meet in a corner the reflected point can be
    // hidden from the camera just round the corner's edge, a few pixels' strip: the world's flat colour
    // there showed as a line down the reflection under each corner of a room); its colour taken where
    // the picture shows it. Not further than the next pixel when the hit stands clearly in front of
    // what the picture shows there (a balustrade's post before the wall): the world's answer, as before.
    bool shows = false;
    float2 suv = uv;
    const int2 q0 = int2(clamp(uv, 0.0, 0.9999) * p.size);
    const float4 Q0 = pos.read(uint2(clamp(q0, int2(0), int2(p.size) - 1)));
    const bool in_front = hit && int(Q0.w + 0.5) - 1 >= 0 && int(Q0.w + 0.5) - 1 != 6 && length(H) < length(Q0.xyz) - 2.0;
    const int2 offs[13] = {int2(0), int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1), int2(3, 0), int2(-3, 0),
                           int2(0, 3), int2(0, -3), int2(6, 0), int2(-6, 0), int2(0, 6), int2(0, -6)};
    for (int k = 0; k < (in_front ? 5 : 13) && !shows; ++k) {
        const int2 qp = clamp(q0 + offs[k], int2(0), int2(p.size) - 1);
        const float4 Q = pos.read(uint2(qp));
        const int qcls = int(Q.w + 0.5) - 1;
        // (a pixel further off: its point as far from the hit as its pixels' width there allows)
        const float reach = 2.0 + 0.03 * d + (k > 4 ? length(float2(offs[k])) * clip.w * 2.0 / p.size.y : 0.0);
        shows = hit ? (qcls >= 0 && qcls != 6 && length(Q.xyz - H) < reach) : qcls == 6;
        if (shows && k > 0) suv = (float2(qp) + 0.5) / p.size;
    }
    if (!shows) return world;
    constexpr sampler s(filter::linear, address::clamp_to_edge);
    const float rad = min(0.08, d * cone / max(clip.w, 1.0) * 0.5);
    float3 seen = colorS.sample(s, suv).rgb;
    float wsum = 1.0;
    if (rad > 0.0005)
        for (int i = 0; i < 8; ++i) {                                // a ring of taps, turned per pixel
            const float an = (float(i) + hash(gid, 3u)) * 0.7853982;
            const float2 o = float2(cos(an), sin(an)) * rad * (i & 1 ? 1.0 : 0.55);
            seen += colorS.sample(s, suv + float2(o.x / p.xscale, o.y)).rgb;
            wsum += 1.0;
        }
    seen /= wsum;
    const float2 edge = min(uv, 1.0 - uv);
    return mix(world, seen, saturate(min(edge.x, edge.y) * 12.0));   // (into the world's answer at the screen's edge)
}

// A flat sheet lying just over a floor (a rug: the castle lobby's sun carpet floats ~2 units over
// its recess): the DS draws what is seen under its edge as plain floor; the indoor overhead
// shadow and the ambient occlusion, finding the sheet over it, darkened the gap under the edge --
// a dark wedge from the carpet's corner that grew and shrank as the camera moved. Hits on a
// level sheet no more than 3 units above a floor that faces up are not counted -- only rays
// rising from a floor into such a sheet: a step's tread beside its riser, a wall's foot, a
// character's feet, a table and a wall all still are.
static inline bool thin_layer(const device float *verts, uint ntri, uint prim, float dist, float3 from_w, float3 dir_w, float floor_up) {
    if (dist > 4.0 || prim >= ntri || floor_up < 0.9 || dir_w.y <= 0.0) return false;
    const device float *v = verts + prim * 9;
    const float3 a = float3(v[0], v[1], v[2]);
    const float3 n = cross(float3(v[3], v[4], v[5]) - a, float3(v[6], v[7], v[8]) - a);
    const float l = length(n);
    if (!(l > 1e-6 && abs(n.y) > 0.97 * l)) return false;   // a level sheet
    const float above = (from_w + dir_w * dist).y - from_w.y;   // how far over the floor it lies
    return above > 0.0 && above < 3.0;
}

// A player in the air (p.air, w 1) whose own triangle (cols bit 26) a ray met at hw (the world): which
// one, else -1. (His shadow then falls along its own way, turning straight down as he rises: below)
static inline int air_player_at(constant RTParams &p, float3 hw) {
    for (int k = 0; k < 4; ++k) {
        const float4 a = p.air[k];
        if (a.w < 0.5) continue;
        if (length(hw.xz - a.xz) < 14.0 && hw.y > a.y - 4.0 && hw.y < a.y + 30.0) return k;
    }
    return -1;
}
static inline bool passable(const device uint *cols, constant RTParams &p, uint prim, float3 hw) {   // (a hit stepped past: below)
    if (prim >= p.ntri) return false;
    const uint c = cols[prim];
    if (c & 0x01000000u) return true;
    return (c & 0x04000000u) && air_player_at(p, hw) >= 0;
}
// A sun ray blocked -- by anything but a "?" block (cols bit 24) or a player in the air (bit 26): their
// shadows fall straight down instead (below). A hit on one is stepped past and the ray goes on --
// from the nearest hit (the first hit found may be any along the ray: stepping past a far one
// skipped whatever lay nearer, and the sun leaked through it)
static inline bool blocked_past_drop(thread intersector<> &isect, ray r, primitive_acceleration_structure accel,
                                     const device uint *cols, constant RTParams &p) {
    auto h = isect.intersect(r, accel);
    if (h.type == intersection_type::none) return false;
    if (!passable(cols, p, h.primitive_id, r.origin + r.direction * h.distance)) return true;
    isect.accept_any_intersection(false);
    bool blocked = true;
    for (uint s = 0; s < 24; ++s) {   // (a ray through a player crosses a dozen of his faces: six left a faint sun shadow of him)
        h = isect.intersect(r, accel);
        if (h.type == intersection_type::none) { blocked = false; break; }
        if (!passable(cols, p, h.primitive_id, r.origin + r.direction * h.distance)) break;
        r.min_distance = h.distance + 0.01;
    }
    isect.accept_any_intersection(true);
    return blocked;
}

// The denoiser's key for a pixel, in one 8-byte texel (it read the position, the normal and the
// shade at each of its 34 taps -- three textures, 1.2 ms a frame at 50%, 2.6 at 75%): x the shade
// and the occlusion (half each, as the half-float texture held them); y the distance (half: its
// weight's tolerance is 2%), the normal (octahedral, 6 bits a side), the class (3 bits) and grass (the top bit).
static inline uint oct_pack6(float3 n) {
    n /= (abs(n.x) + abs(n.y) + abs(n.z));
    float2 o = n.z >= 0 ? n.xy : (1.0 - abs(n.yx)) * select(float2(-1), float2(1), n.xy >= 0);
    const uint2 q = uint2(clamp(round((o * 0.5 + 0.5) * 63.0), 0.0, 63.0));
    return q.x | (q.y << 6);
}
static inline float3 oct_unpack6(uint u) {
    const float2 o = float2(u & 63u, (u >> 6) & 63u) / 63.0 * 2.0 - 1.0;
    float3 n = float3(o, 1.0 - abs(o.x) - abs(o.y));
    const float t = max(-n.z, 0.0);
    n.xy += select(float2(t), float2(-t), n.xy >= 0);
    return normalize(n);
}
static inline uint2 shade_key(float shade, float ao, float4 P4, float4 N4r) {
    const uint zb = as_type<ushort>(half(min(length(P4.xyz), 65000.0)));
    const uint cls = uint(clamp(int(P4.w + 0.5), 0, 7));
    const uint grass = N4r.w > 0.993 && N4r.w < 0.999 ? 1u : 0u;
    return uint2(as_type<uint>(half2(shade, ao)), zb | (oct_pack6(normalize(N4r.xyz + 1e-5)) << 16) | (cls << 28) | (grass << 31));
}
static inline float key_z(uint y) { return float(as_type<half>(ushort(y & 0xFFFFu))); }
// A smooth normal's flat face (from the neighbouring pixels' positions, the nearer pair each way); N where the
// neighbours are not on the same surface, or the guess turns far from it
static inline float3 face_normal(texture2d<float, access::read> pos, uint2 gid, float3 P, float3 N) {
    const uint2 dim = uint2(pos.get_width(), pos.get_height());
    auto at = [&](int2 o) { return pos.read(uint2(clamp(int2(gid) + o, int2(0), int2(dim) - 1))); };
    const float4 xr = at(int2(1, 0)), xl = at(int2(-1, 0)), yd = at(int2(0, 1)), yu = at(int2(0, -1));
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
// Whether this pixel works out the soft terms (occlusion, overhead shade) this frame: one pixel of each 2x2 (which
// one turning with the frame), or every pixel of a 2x2 that is not one smooth surface (grass blades, edges, anything
// finer than it: from a neighbour's pixel the gather would find no match). Grass is shaded as its ground: sparsely.
static inline bool soft_here(texture2d<float, access::read> pos, texture2d<float, access::read> nrm, uint2 gid, uint frame,
                             float4 P4, float4 N4r, bool sparse_only) {
    const uint2 aopix = uint2(frame & 1u, (frame >> 1) & 1u);
    if ((gid.x & 1u) == aopix.x && (gid.y & 1u) == aopix.y) return true;
    const bool grass = N4r.w > 0.993 && N4r.w < 0.999;
    if (grass || sparse_only) return false;
    const uint2 dim = uint2(pos.get_width(), pos.get_height());
    const uint2 b0 = gid & ~1u;
    const float z0 = length(P4.xyz);
    for (uint k = 0; k < 4; ++k) {
        const uint2 q = min(b0 + uint2(k & 1u, k >> 1), dim - 1);
        if (all(q == gid)) continue;
        const float4 Q = pos.read(q), M = nrm.read(q);
        if (M.w > 0.993 && M.w < 0.999) continue;   // a blade beside it: shaded as this ground, no detail of its own
        if (abs(Q.w - P4.w) > 0.5 || abs(length(Q.xyz) - z0) > z0 * 0.02 ||
            dot(normalize(M.xyz + 1e-5), normalize(N4r.xyz + 1e-5)) < 0.9) return true;
    }
    return false;
}
// Screen-space ambient occlusion (Ambient occlusion: Screen space -- any Mac, no rays): the picture's own positions
// round the pixel, within the occlusion's radius on the screen, each one standing above this surface (the cosine of
// its angle over the face) darkening it, fading out toward the radius. Only what the picture shows -- nothing off the
// screen or hidden -- and only solid things (not grass blades, flowers, butterflies or anything see-through, which the
// ray tracer's scene leaves out too). Returns the occlusion, 0..1 (the share of the samples' weight).
static float ssao_occ(texture2d<float, access::read> pos, texture2d<float, access::read> nrm, float4x4 proj, float xscale,
                      float2 size, float3 P, float3 Ng, bool smooth_n, uint2 gid, uint frame, float R, uint n) {
    const float4 c0 = proj * float4(P, 1.0);
    if (c0.w <= 1e-3) return 0.0;
    const float2 sc = float2(xscale * 0.5 * size.x, -0.5 * size.y);
    // the radius on the screen, here: R across the view at this depth
    const float4 c1 = proj * float4(P + float3(0, R, 0), 1.0);
    if (c1.w <= 1e-3) return 0.0;
    float rpx = length((c1.xy / c1.w - c0.xy / c0.w) * sc);
    rpx = min(rpx, size.y * 0.2);   // (close up: the radius shrinks, not the sampling's spread -- as ssao_kernel)
    if (rpx < 0.7) return 0.0;
    const float R2 = R * R;
    const float skip = smooth_n ? 0.8 : 0.0;   // (a smooth normal over a model's facets: its nearest neighbours graze it)
    const float a0 = hash(gid, frame) * 6.2831853, j = hash(gid.yx + 17u, frame);
    float occ = 0.0;
    for (uint i = 0; i < n; ++i) {
        const float t = (float(i) + j) / float(n);   // (more of them close in: contact shading)
        const float a = a0 + float(i) * 2.3999632;   // (the golden angle)
        const float r = max(min(1.5, rpx), rpx * t);
        const int2 q = int2(gid) + int2(round(float2(cos(a), sin(a)) * r));
        if (q.x < 0 || q.y < 0 || q.x >= int(size.x) || q.y >= int(size.y)) continue;
        const float4 Q4 = pos.read(uint2(q));
        const int qc = int(Q4.w + 0.5) - 1;
        if (qc < 0 || qc == 6) continue;
        const float3 v = Q4.xyz - P;
        const float vv = dot(v, v);
        if (vv > R2 || vv < skip * skip) continue;
        const float4 M = nrm.read(uint2(q));   // (only for those within reach: most are not)
        const float mw = abs(M.w);
        if (mw < 0.9 || (mw > 0.993 && mw < 0.999) || abs(M.w - (1.0 + 1.0 / 1024.0)) < 1e-4 ||
            (M.w == 1.0 && all(M.xyz == float3(0, 0, 1)))) continue;   // see-through, grass, butterflies, flowers
        const float d = sqrt(vv) + 1e-4;
        const float hgt = dot(v, Ng);
        const float up = hgt / d;
        const float fall = 1.0 - vv / R2;
        // (and standing a little way above it: a decal laid on the floor -- the lobby's carpet -- a unit up, ringed
        //  its edge in grey)
        const float hmin = (smooth_n ? 0.3 : 2.0) + 0.002 * length(P);   // (as ssao_kernel: a model's creases kept)
        occ += saturate((up - 0.1) / 0.9) * saturate((hgt - hmin) / 1.5) * fall;
    }
    return occ / float(n);
}
// A glossy surface's reflection (one mirror ray and its two seam rays, what it sees blurred by the roughness's cone)
static float3 glossy_seen(thread intersector<> &isect, primitive_acceleration_structure accel, constant RTParams &p,
                          texture2d<float> colorS, texture2d<float, access::read> pos, const device uint *cols, const device float *verts,
                          float3 P, float3 N, float3 V, float bias, float rough, uint2 gid) {
        const float3 R = reflect(V, N);
        ray r;
        r.origin = to_world_p(p, P + N * bias);
        r.direction = normalize(to_world_d(p, R));
        r.min_distance = 0.0;
        r.max_distance = 8000.0;
        isect.accept_any_intersection(false);
        auto h = isect.intersect(r, accel);
        // ... and two more a unit to either side, the nearest hit taken: one ray alone slipped through
        // the gap where two walls' triangles meet in a corner (the DS's own drawing covers it) and
        // found nothing -- a thin pale line in the floor under each corner of a room (the castle's
        // Cool, Cool Mountain room, its ceiling too). (Closing the gaps in the scene instead -- its
        // triangles a unit bigger -- moved every shadow, and left the line's other half, above.)
        if (SM64DS_SEAM_RAYS) {
            float3 side = cross(r.direction, to_world_d(p, N));
            const float sl = length(side);
            side = sl > 1e-4 ? side / sl : normalize(cross(r.direction, float3(0, 1, 0.01)));
            for (int k = -1; k <= 1; k += 2) {
                ray r2 = r;
                r2.origin = r.origin + side * float(k);   // (1 unit: the corners' gaps are up to about that)
                // (only a hit nearer than the main ray's by a unit is taken: the search stops there -- the same answer,
                //  far fewer of the scene's boxes looked into)
                if (h.type != intersection_type::none) r2.max_distance = max(h.distance - 1.0, 0.01);
                const auto h2 = isect.intersect(r2, accel);
                if (h2.type != intersection_type::none && (h.type == intersection_type::none || h2.distance < h.distance - 1.0)) h = h2;
            }
        }
        const bool hit = h.type != intersection_type::none;
        return reflected(p, colorS, pos, cols, verts, p.ntri, P, R, hit, hit ? h.distance : 3000.0, hit ? h.primitive_id : 0u,
                                      rough * rough * 0.9, gid);
}
// The rough glossy surfaces' reflections, a quarter as often: one pixel of each 2x2 (its top left) traced, rgb what it
// sees and w its distance (-1: none here); rt_kernel takes each pixel's from the nearest of the same surface. Their
// blur is wider than a pixel's spacing -- the rays were most of Whomp's Fortress's reflection cost (its cobbles)
kernel void refl_kernel(texture2d<float> colorS [[texture(0)]], texture2d<float, access::read> pos [[texture(1)]],
                        texture2d<float, access::read> nrm [[texture(2)]], texture2d<float, access::write> qout [[texture(3)]],
                        primitive_acceleration_structure accel [[buffer(0)]], constant RTParams &p [[buffer(1)]],
                        const device uint *cols [[buffer(2)]], const device float *verts [[buffer(3)]], uint2 qid [[thread_position_in_grid]]) {
    if (qid.x >= qout.get_width() || qid.y >= qout.get_height()) return;
    const uint2 gid = min(qid * 2u, uint2(p.size) - 1u);
    const float4 P4 = pos.read(gid), N4r = nrm.read(gid);
    const float4 N4 = float4(N4r.xyz, abs(N4r.w));
    const int cls = int(P4.w + 0.5) - 1;
    const float rough = clamp(length(N4.xyz) - 1.0, 0.0, 1.0);
    if (cls < 0 || cls == 3 || cls == 4 || cls == 6 || N4.w <= 1.01 || rough < p.qrefl.y) { qout.write(float4(0, 0, 0, -1), qid); return; }
    const float3 P = P4.xyz;
    float3 N = unit_normal(N4.xyz, P);
    const float3 V = normalize(P);
    const bool smooth_n = N4r.w < -0.5 || (N4.w > 0.9 && N4.w < 0.99);
    if (dot(N, -V) < 0 && !smooth_n) N = -N;
    const float bias = p.bias * (1.0 + length(P) * 0.002) * (smooth_n ? 2.0 : 1.0);
    intersector<> isect;
    isect.assume_geometry_type(geometry_type::triangle);
    isect.force_opacity(forced_opacity::opaque);
    const float3 seen = glossy_seen(isect, accel, p, colorS, pos, cols, verts, P, N, V, bias, rough, gid);
    qout.write(float4(seen, length(P)), qid);
}
kernel void rt_kernel(texture2d<float, access::read> color [[texture(0)]],
                      texture2d<float, access::read> pos [[texture(1)]],
                      texture2d<float, access::read> nrm [[texture(2)]],
                      texture2d<float, access::write> out [[texture(3)]],
                      texture2d<float> colorS [[texture(4)]],
                      texture2d<uint, access::write> shade_out [[texture(5)]],
                      texture2d<float, access::read> qref [[texture(6)]],      // refl_kernel's
                      primitive_acceleration_structure accel [[buffer(0)]],
                      constant RTParams &p [[buffer(1)]],
                      const device uint *cols [[buffer(2)]],             // each triangle's colour
                      const device float *verts [[buffer(3)]],           // the triangles (world), 9 floats each
                      uint2 gid [[thread_position_in_grid]]) {
    if (gid.x >= uint(p.size.x) || gid.y >= uint(p.size.y)) return;
    float4 c = color.read(gid);
    const bool nan_in = any(isnan(c)) || any(isinf(c));   // where the picture itself is not a number
    // a pixel that is not a number becomes black here, alone: left in, the bloom and the denoiser spread
    // it into a black square (SM64DS_NAN_DEBUG: shown magenta instead, and the ray-traced shade's cyan)
    if (nan_in && p.pad2 < 0.5) c = float4(0, 0, 0, 1);
    const float4 P4 = pos.read(gid), N4r = nrm.read(gid);
    // a model's own smooth normal: w 0.95, or w negative (glossy) -- tri_shade
    const float4 N4 = float4(N4r.xyz, abs(N4r.w));
    const int cls = int(P4.w + 0.5) - 1;           // -1 nothing drawn, 6 sky
    if (cls < 0 || cls == 6) { out.write(c, gid); shade_out.write(uint4(shade_key(1, 1, P4, N4r), 0, 0), gid); return; }
    const float3 P = P4.xyz;
    float3 N = unit_normal(N4.xyz, P);
    const float3 V = normalize(P);                 // from the eye
    if (dot(N, -V) < 0 && !(N4r.w < -0.5 || (N4.w > 0.9 && N4.w < 0.99))) N = -N;   // (a smooth normal is already turned to its face's side)
    // a smooth normal (w 0.95: a model's own, over its low-poly faces): its rays ignore what
    // is right by them -- the neighbouring faces, which a smooth normal's rays graze, would
    // draw the facets back as shadow (the "shadow terminator")
    const bool smooth_n = N4r.w < -0.5 || (N4.w > 0.9 && N4.w < 0.99);
    const float bias = p.bias * (1.0 + length(P) * 0.002) * (smooth_n ? 2.0 : 1.0);
    const float near_skip = smooth_n ? 0.8 : 0.0;
    // ... and the flat face under it (from the neighbouring pixels' positions, the nearer
    // pair each way): rays that would leave below it, into the model, are turned back out
    float3 Nf = N;
    if (smooth_n) {
        const uint2 dim = uint2(pos.get_width(), pos.get_height());
        auto at = [&](int2 o) { return pos.read(uint2(clamp(int2(gid) + o, int2(0), int2(dim) - 1))); };
        const float4 xr = at(int2(1, 0)), xl = at(int2(-1, 0)), yd = at(int2(0, 1)), yu = at(int2(0, -1));
        const float3 dx = abs(xr.z - P.z) < abs(xl.z - P.z) ? xr.xyz - P : P - xl.xyz;
        const float3 dy = abs(yd.z - P.z) < abs(yu.z - P.z) ? yd.xyz - P : P - yu.xyz;
        const float3 f = cross(dx, dy);
        // only where both neighbours are on the same surface (not the background past an outline)
        const float span = 0.03 * max(1.0, -P.z) + 0.2;
        if (length(f) > 1e-6 && length(dx) < span && length(dy) < span) {
            Nf = normalize(f);
            if (dot(Nf, N) < 0) Nf = -Nf;
            if (dot(Nf, N) < 0.5) Nf = N;   // a crease, or a guess gone wrong: the smooth one
        }
    }
    // (plain hits -- no barycentrics are read -- and every triangle opaque and a triangle: the hardware skips
    //  what it would otherwise check for each)
    intersector<> isect;
    isect.assume_geometry_type(geometry_type::triangle);
    isect.force_opacity(forced_opacity::opaque);
    float shade = 1.0;
    // The soft, slowly changing terms -- ambient occlusion, the shade from what stands close overhead --
    // are traced for one pixel in each 2x2 (which one turning with the frame), kept apart in the shade's
    // green, and gathered from those by the denoiser (shade_kernel): a quarter of their rays.
    // Where the 2x2 is not one smooth surface -- grass blades, edges, anything finer than it -- every
    // pixel traces them: from a neighbour's pixel the gather would find no match (a blade's own shade
    // lost: the grass went flat)
    float ao = 1.0;
    const uint2 aopix = uint2(p.frame & 1u, (p.frame >> 1) & 1u);
    bool ao_here = (gid.x & 1u) == aopix.x && (gid.y & 1u) == aopix.y;
    // grass (nrm.w 0.996: grass_fs) is shaded as the ground it grows from: no blade's own
    // occlusion to keep, so it is traced sparsely like a smooth surface (every pixel traced it -- a
    // meadow is nearly all "detail" -- 1-1.2 ms a frame at 50%, 2.2 at 75%)
    const bool grass = N4r.w > 0.993 && N4r.w < 0.999;
    if (!ao_here && (p.flags & (2 | 32 | 128)) && !grass && !(p.flags & 64u)) {   // (64: debugging, SM64DS_RT_NODETAIL)
        const uint2 dim = uint2(pos.get_width(), pos.get_height());
        const uint2 b0 = gid & ~1u;
        const float z0 = length(P);
        bool detailed = false;
        for (uint k = 0; k < 4 && !detailed; ++k) {
            const uint2 q = min(b0 + uint2(k & 1u, k >> 1), dim - 1);
            if (all(q == gid)) continue;
            const float4 Q = pos.read(q), M = nrm.read(q);
            if (M.w > 0.993 && M.w < 0.999) continue;   // a blade beside it: shaded as this ground, no detail of its own
            detailed = abs(Q.w - P4.w) > 0.5 || abs(length(Q.xyz) - z0) > z0 * 0.02 ||
                       dot(normalize(M.xyz + 1e-5), normalize(N4r.xyz + 1e-5)) < 0.9;
        }
        ao_here = detailed;
    }

    if ((p.flags & 1) && p.light.w > 0 && N4.w > 0.9) {             // shadows
        const float3 L = normalize(p.light.xyz);
        const float ndl = dot(N, L);
        // Scenery (no normals of its own: its shading is baked into its colours) turned away from the
        // sun is in its own shadow -- as dark as a shadow cast on it, fading in toward the grazing
        // angle. (Left lit, the bank before the sun stood bright while the sand at its foot and the
        // slope above, turned a little toward the sun, were shaded: a shadow with nothing to cast it.)
        // A model with its own normals is darkened by its own lighting already.
        // A gradual turn into it (from facing the sun at about 25 degrees above the face to 10 below):
        // scenery's faces are flat, each lit or shaded whole, and a hard change made the bank's
        // triangles stand out in light and shade; graded, neighbours differ a little.
        // Plain scenery carries its smooth surface's turn to the sun (tri_shade: the
        // normal's length 2 marks it, pos.w's fraction holds it): the bank shades as one curve
        const bool sm_sun = !smooth_n && N4.w > 0.99 && N4.w < 1.01 && length(N4r.xyz) > 1.5;
        const float turn = sm_sun ? clamp((P4.w - float(cls + 1)) / 0.3, -1.0, 1.0) : min(ndl, dot(Nf, L));
        // Grass blades carry their ground's normal (grass_fs), but stand up off it: on a slope turned from the sun, past
        // a crest, the tips still stand in the sun -- they are traced from where they are, never darkened for the
        // ground's turn (a black band of blades along every crest, a freeze on the castle grounds)
        const float sunward = grass ? 1.0 : smoothstep(-0.17, 0.42, turn);
        if (!smooth_n && !grass && !(ndl > 0.02 && dot(Nf, L) > 0.0))
            shade *= 1.0 - p.shadow_strength * (1.0 - sunward);
        if ((ndl > 0.02 && dot(Nf, L) > 0.0) || grass) {   // (a face turned from the sun: its smooth lighting already darkens it)
            // a slightly soft sun: two rays over its disc (it was four: the sun's shadows were a third of
            // an outdoor 120 fps frame), each cell jittered and the whole turned per pixel and per frame --
            // one random ray left the penumbra a dotted 50/50 the denoiser could not smooth
            const float3 T = normalize(cross(L, abs(L.y) < 0.9 ? float3(0, 1, 0) : float3(1, 0, 0)));
            const float3 B = cross(L, T);
            const float rot = hash(gid, p.frame) * 6.2831853, cr = cos(rot), sr = sin(rot);
            // The players (p.air): each casts his own shadow along a way that turns from the sun's to
            // straight down as he rises off the ground (2 to 8 units over the ground straight under him),
            // so in the air his shadow lies under him, where he will land -- one shadow, his own shape (a
            // second, round patch beside his sun shadow read as two). On the ground it is the
            // sun's way exactly, the same rays: as before. The sun's own rays pass him by.
            const float3 W = to_world_p(p, P + Nf * bias);
            const float3 Lw = normalize(to_world_d(p, L));
            float3 Dk[4];
            bool on[4];
            bool any = false;
            for (int k = 0; k < 4; ++k) {
                on[k] = false;
                const float4 a = p.air[k];
                if (a.w < 0.5) continue;
                const float up_to = a.y + 30.0 - W.y;   // (his top over this point: none below it)
                if (up_to <= 0.0 || length(W.xz - a.xz) > 16.0 + up_to * length(Lw.xz) / max(Lw.y, 0.05)) continue;
                // his height over the ground straight under him (his own faces passed by)
                isect.accept_any_intersection(false);
                ray dr;
                dr.origin = a.xyz + float3(0, 1.0, 0);
                dr.direction = float3(0, -1, 0);
                dr.min_distance = 0.0;
                dr.max_distance = 4000.0;
                float H = 4000.0;
                for (uint s = 0; s < 24; ++s) {
                    const auto h = isect.intersect(dr, accel);
                    if (h.type == intersection_type::none) break;
                    if (h.primitive_id < p.ntri && (cols[h.primitive_id] & 0x04000000u)) { dr.min_distance = h.distance + 0.01; continue; }
                    H = h.distance - 1.0;
                    break;
                }
                const float3 D = normalize(mix(Lw, float3(0, 1, 0), smoothstep(p.jump.x, p.jump.y, H)));
                if (D.y < 0.05) continue;
                Dk[k] = D;
                on[k] = any = true;
            }
            isect.accept_any_intersection(true);
            float lit = 0;
            for (uint i = 0; i < 2; ++i) {
                const uint ii = (i * 3u + p.frame) & 3u;   // (two of the four cells, which two turning with the frame)
                const float j = (float(ii & 1) + hash(gid, p.frame * 4u + i + 11u)) * 0.5 - 0.5;
                const float k = (float(ii >> 1) + hash(gid.yx, p.frame * 4u + i + 17u)) * 0.5 - 0.5;
                const float2 jk = float2(j * cr - k * sr, j * sr + k * cr) * 0.035;
                ray r;
                r.origin = to_world_p(p, P + Nf * bias);
                r.direction = normalize(to_world_d(p, normalize(L + T * jk.x + B * jk.y)));
                r.min_distance = grass ? max(near_skip, p.qrefl.z) : near_skip;   // (grass: not its ground's own crest or lump)
                r.max_distance = 6000.0;
                bool blocked = blocked_past_drop(isect, r, accel, cols, p);
                for (int q = 0; q < 4 && any && !blocked; ++q) {   // (his rays: the sun's, turned with his way)
                    if (!on[q]) continue;
                    const float3 D = Dk[q];
                    const float3 off = to_world_d(p, T * jk.x + B * jk.y);   // (the sun's own spread: on the ground, the same ray)
                    ray pr;
                    pr.origin = r.origin;
                    pr.direction = normalize(D + off);
                    pr.min_distance = near_skip;
                    pr.max_distance = 6000.0;
                    isect.accept_any_intersection(false);
                    const auto h = isect.intersect(pr, accel);
                    isect.accept_any_intersection(true);
                    blocked = h.type != intersection_type::none && h.primitive_id < p.ntri && (cols[h.primitive_id] & 0x04000000u) &&
                              air_player_at(p, pr.origin + pr.direction * h.distance) == q;
                }
                if (!blocked) lit += 0.5;
            }
            // (scenery: in shadow toward the grazing angle too, meeting the turned-away side; a model:
            // as before, its lighting darkens it there)
            shade *= 1.0 - (1.0 - (smooth_n ? lit : lit * sunward)) * p.shadow_strength * (smooth_n ? smoothstep(0.02, 0.25, ndl) : 1.0);
        }
    }
    if ((p.flags & 16) && N4.w > 0.9) {                              // indoors: the lamps' shadows
        // Each lamp lights what is about it (tri_shade: colour times 1 + its light); where
        // something stands between the point and the lamp, that light is taken away again -- exactly
        // what it added and no more, so nothing is darker than it was without the lamp, and away from
        // the lamps the room keeps its brightness. Two rays at the lamp's small body, stopping well
        // short of it: its own fitting and the wall it hangs on are not shadows (a door under a wall
        // lamp went dark).
        isect.accept_any_intersection(true);
        for (uint i = 0; i < p.nlamp; ++i) {
            const float3 Lv = p.lamp[i].xyz - P;
            const float d = length(Lv), R = p.lamp[i].w;
            if (d >= R || d < 2.0) continue;
            const float3 L = Lv / d;
            const float ndl = dot(N, L);
            if (ndl <= 0.02 || dot(Nf, L) <= 0.0) continue;
            float fall = 1.0 - d / R;
            fall *= fall;
            const float add = 0.62 * fall * (0.35 + 0.65 * ndl);   // the lamp's light here (tri_shade's, its green)
            float lit = 0;
            for (uint k = 0; k < 2; ++k) {
                const uint s = p.frame * 8u + k * 3u + i * 17u;
                const float3 jit = (float3(hash(gid, s), hash(gid.yx, s + 1u), hash(gid + 7u, s + 2u)) - 0.5) * 6.0;
                const float3 Lj = p.lamp[i].xyz + jit - P;
                const float dj = length(Lj);
                ray r;
                r.origin = to_world_p(p, P + Nf * bias);
                r.direction = normalize(to_world_d(p, Lj / dj));
                r.min_distance = near_skip;
                r.max_distance = dj - 22.0;
                if (r.max_distance < 1.0) { lit += 0.5; continue; }
                if (isect.intersect(r, accel).type == intersection_type::none) lit += 0.5;
            }
            shade *= (1.0 + add * lit) / (1.0 + add);
        }
    }
    if ((p.flags & 32) && N4.w > 0.9 && ao_here) {                   // indoors: shadows from overhead (sparse: see ao)
        // No sun indoors to cast from (one outside threw the roof's shadow), and the DS's round blobs
        // stood in for a character's shadow: here a floor (or a table's top) is shaded by what stands
        // close over it -- a character, an enemy, a table -- in its own shape, darker the nearer it is.
        // Short rays up (32 units, a quarter of a room's height): the ceiling is out of their reach.
        const float up = to_world_d(p, N).y;
        if (up > 0.3) {
            isect.accept_any_intersection(false);
            float occ = 0;
            for (uint i = 0; i < 4; ++i) {
                const float j = (float(i & 1) + hash(gid, p.frame * 4u + i + 41u)) * 0.5 - 0.5;
                const float k = (float(i >> 1) + hash(gid.yx, p.frame * 4u + i + 47u)) * 0.5 - 0.5;
                ray r;
                r.origin = to_world_p(p, P + Nf * bias);
                r.direction = normalize(float3(j * 0.16, 1.0, k * 0.16));   // a soft light from overhead (a narrow cone: a wide one reached the wall beside a floor -- a dark band along every wall foot)
                r.min_distance = near_skip;
                r.max_distance = 32.0;
                const auto h = isect.intersect(r, accel);
                if (h.type != intersection_type::none && !thin_layer(verts, p.ntri, h.primitive_id, h.distance, r.origin, r.direction, up)) occ += 1.0 - h.distance / 32.0;
            }
            ao *= 1.0 - 0.55 * (occ * 0.25) * smoothstep(0.3, 0.7, up);
        }
    }
    if ((p.flags & (1 | 32)) && (p.drop[0].w > 0.5 || p.air[0].w + p.air[1].w + p.air[2].w + p.air[3].w > 0.5) && p.ntri && N4.w > 0.9) {   // shadows straight down: the "?" blocks', stars', ... and the players' in the air
        // A block or star in the air is hit or caught from below, lined up by its shadow; along the
        // sun it fell to one side, under nothing. So each block shades the ground straight beneath
        // it, in its own shape -- a short ray up from a floor under its box meets the block, nothing
        // between. A star spins (thin edge-on): its shadow is a round patch the size of its spin,
        // where a ray straight up meets nothing else before it.
        const float up = to_world_d(p, N).y;
        if (up > 0.3) {
            const float3 W = to_world_p(p, P + Nf * bias);
            float occ = 0;
            for (uint i = 0; i < 32; ++i) {
                const float4 lo = p.drop[i * 2], hi = p.drop[i * 2 + 1];
                if (lo.w < 0.5) break;
                if (hi.w > 0.5) {   // a star, coin, 1-up or key
                    const float2 c = (lo.xz + hi.xz) * 0.5;
                    const float rad = 0.5 * length(hi.xz - lo.xz);   // (its box's diagonal: the same at any turn)
                    const float d = length(W.xz - c);
                    if (W.y > lo.y + (hi.y - lo.y) * 0.3 || d > rad) continue;   // (one resting on the ground, a coin on its edge: the ground round its foot)
                    isect.accept_any_intersection(false);
                    ray r;
                    r.origin = W;
                    r.direction = float3(0, 1, 0);
                    r.min_distance = near_skip;
                    r.max_distance = hi.y - W.y + 1.0;
                    const auto h = isect.intersect(r, accel);
                    if (h.type == intersection_type::none || (h.primitive_id < p.ntri && (cols[h.primitive_id] & 0x01000000u)))
                        occ += 1.0 - smoothstep(rad * 0.55, rad, d);
                    continue;
                }
                if (W.y > lo.y || W.x < lo.x - 2 || W.x > hi.x + 2 || W.z < lo.z - 2 || W.z > hi.z + 2) continue;
                isect.accept_any_intersection(false);
                for (uint j = 0; j < 4; ++j) {   // a little soft at the edge
                    const float a = (float(j & 1) + hash(gid, p.frame * 4u + j + 61u)) * 0.5 - 0.5;
                    const float b = (float(j >> 1) + hash(gid.yx, p.frame * 4u + j + 67u)) * 0.5 - 0.5;
                    ray r;
                    r.origin = W + float3(a, 0, b) * 1.2;
                    r.direction = float3(0, 1, 0);
                    r.min_distance = near_skip;
                    r.max_distance = hi.y - W.y + 1.0;
                    const auto h = isect.intersect(r, accel);
                    if (h.type != intersection_type::none && h.primitive_id < p.ntri && (cols[h.primitive_id] & 0x01000000u)) occ += 0.25;
                }
            }
            // A player off the ground: a soft round patch straight under him, where he will land (his
            // sun shadow falls aside), as the DS's blob under him showed. It fades in as he leaves the
            // ground (standing, his own shadow is there) and holds however high he goes; nothing
            // between him and the ground, or no patch.
            for (uint k = 0; k < 4 && !((p.flags & 1) && p.light.w > 0); ++k) {   // (in the sun his own shadow does it: above)
                const float4 a = p.air[k];
                if (a.w < 0.5) continue;
                const float h = a.y - W.y;
                const float d = length(W.xz - a.xz);
                const float rad = 6.0;   // (view units, an eighth of the world's: about a body's width)
                if (h < 2.0 || d > rad) continue;
                isect.accept_any_intersection(true);
                ray r;
                r.origin = W;
                r.direction = float3(0, 1, 0);
                r.min_distance = near_skip;
                r.max_distance = h - 1.0;
                if (isect.intersect(r, accel).type != intersection_type::none) continue;
                occ += smoothstep(2.0, 8.0, h - d) * (1.0 - smoothstep(rad * 0.55, rad, d));   // (h - d: standing on a slope up to 45 degrees, none downhill of him)
            }
            shade *= 1.0 - 0.5 * min(occ, 1.0) * smoothstep(0.3, 0.7, up);
        }
    }
    if ((p.flags & 2) && N4.w > 0.9 && ao_here) {                    // ambient occlusion
        float occ = 0;
        isect.accept_any_intersection(false);
        const uint nao = (p.flags >> 8) & 7u ? (p.flags >> 8) & 7u : 4u;   // rays (flags bits 8-10; 0: 4)
        for (uint i = 0; i < nao; ++i) {
            ray r;
            r.origin = to_world_p(p, P + Nf * bias);
            float3 dir = cosine_dir(N, hash(gid, p.frame * 4u + i), hash(gid.yx + 31u, p.frame * 4u + i));
            if (dot(dir, Nf) < 0) dir = reflect(dir, Nf);   // not into the model
            r.direction = normalize(to_world_d(p, dir));
            r.min_distance = near_skip * 0.5;
            r.max_distance = p.ao_radius;
            const auto h = isect.intersect(r, accel);
            if (h.type != intersection_type::none &&
                !thin_layer(verts, p.ntri, h.primitive_id, h.distance, r.origin, r.direction, to_world_d(p, Nf).y)) {
                const float near = 1.0 - h.distance / p.ao_radius;
                occ += near * near;
            }
        }
        ao *= 1.0 - p.ao_strength * occ / float(nao);
    }
    if ((p.flags & 128) && N4.w > 0.9 && ao_here) {                  // ambient occlusion, screen space (flags 128)
        const uint nss = (p.flags >> 8) & 7u ? ((p.flags >> 8) & 7u) * 2u : 8u;
        ao *= 1.0 - p.ao_strength * ssao_occ(pos, nrm, p.proj, p.xscale, p.size, P, smooth_n ? Nf : N, smooth_n, gid, p.frame, p.ao_radius, nss);
    }
    // a hedge's leaf above the side's top edge (grass_fs: nrm.w 0.9945) is out in the open:
    // no shadow or occlusion of its own (traced from just under the edge, its rays met the hedge)
    if (N4r.w > 0.9940 && N4r.w < 0.9950) { shade = 1.0; ao = 1.0; ao_here = true; }
    const bool nan_shade = isnan(shade) || isinf(shade);
    if (nan_shade && p.pad2 < 0.5) shade = 1.0;
    if (p.pad2 > 0.5 && (nan_in || nan_shade)) {   // debugging
        out.write(nan_in ? float4(1, 0, 1, 1) : float4(0, 1, 1, 1), gid); shade_out.write(uint4(shade_key(1, 1, P4, N4r), 0, 0), gid); return;   // magenta: the picture; cyan: the shade
    }
    // denoised and applied next: r the shade, g the occlusion (-1: not traced at this pixel)
    shade_out.write(uint4(shade_key(shade, (p.flags & (2 | 32 | 128)) && !ao_here ? -1.0 : ao, P4, N4r), 0, 0), gid);

    if ((p.flags & 4) && (cls == 3 || cls == 4)) {                   // water / ice reflections
        const float3 R = reflect(V, N);
        ray r;
        r.origin = to_world_p(p, P + N * bias);
        r.direction = normalize(to_world_d(p, R));
        r.min_distance = 0.0;
        r.max_distance = 8000.0;
        isect.accept_any_intersection(false);
        const auto h = isect.intersect(r, accel);
        const bool hit = h.type != intersection_type::none;
        const float3 refl = reflected(p, colorS, pos, cols, verts, p.ntri, P, R, hit, hit ? h.distance : 3000.0, hit ? h.primitive_id : 0u, 0.0, gid);
        const float fres = 0.18 + 0.62 * pow(1.0 - saturate(dot(-V, N)), 4.0);
        // Not over the player: water between the camera and him reflects little in a ring about him (a
        // few of his heights across), so a swimmer is seen through the surface as the DS's clear water
        // shows him -- seen low across it, the mirror hid all of him but his head
        float keep = 1.0;
        if (p.player.w > 0.5 && cls == 3) {
            const float3 dn = normalize(P);
            const float along = dot(p.player.xyz, dn);
            if (along > length(P) - 4.0) keep = smoothstep(9.0, 20.0, length(p.player.xyz - along * dn));
        }
        c.rgb = mix(c.rgb, refl, fres * (cls == 3 ? 0.85 : 0.6) * keep);
    } else if ((p.flags & 4) && N4.w > 1.01 && gloss_weight(N4, V, N, cls) >= 1.0 / 1024.0) {   // glossy surfaces (the pack's material maps)
        // gloss from the G-buffer normal's w (1 + 64 g), roughness from its length (1 + r): one
        // mirror ray; what it sees blurred as wide as the roughness's cone there -- no noise
        // (none traced where its share of the colour would be under a quarter of one level of 255)
        const float gloss = saturate((N4.w - 1.0) / 64.0);
        const float rough = clamp(length(N4.xyz) - 1.0, 0.0, 1.0);
        float3 seen = float3(0);
        bool got = false;
        if (p.qrefl.x > 0.5 && rough >= p.qrefl.y) {   // (rough: from the quarter pass, the nearest of the same surface)
            const float z = length(P);
            const int2 qb = int2(gid) / 2, qsz = int2(qref.get_width(), qref.get_height());
            float wsum = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int2 q = qb + int2(dx, dy);
                    if (any(q < 0) || any(q >= qsz)) continue;
                    const float4 Q = qref.read(uint2(q));
                    if (Q.w < 0 || abs(Q.w - z) > z * 0.03 + 0.5) continue;
                    const float2 dd = float2(q * 2) - float2(gid);
                    const float wq = 1.0 / (1.0 + dot(dd, dd));
                    seen += Q.rgb * wq; wsum += wq;
                }
            if (wsum > 0) { seen /= wsum; got = true; }
        }
        if (!got) seen = glossy_seen(isect, accel, p, colorS, pos, cols, verts, P, N, V, bias, rough, gid);
        const float ndv = saturate(dot(-V, N));
        const bool metal = cls == 2;
        const float f0 = metal ? 0.55 : 0.04;
        const float fres = f0 + (1.0 - f0) * pow(1.0 - ndv, 5.0) * (1.0 - rough * 0.7);
        const float3 tint = metal ? saturate(c.rgb * 1.4) : float3(1);
        c.rgb = mix(c.rgb, seen * tint, saturate(gloss * fres * 1.6));
    }
    out.write(c, gid);
}

// The traced shading is noisy (a few rays a pixel): a 5x5 blur that only
// mixes neighbours at a similar depth and facing, then multiplied in.
// The occlusion kept across frames: each pixel's last value found where its point was last frame
// (this camera against the last; the history's own distance and class must agree), clamped to the
// range this frame's samples around it allow (so what moves -- a shadow under Mario -- does not
// trail), and blended in: about the last ten frames, each traced at other pixels and directions.
// (Indoors the occlusion was blotchy, each frame its own noise: at 120 fps a crawling speckle.)
kernel void shade_kernel(texture2d<float, access::read> lit [[texture(0)]],
                         texture2d<uint, access::read> key [[texture(1)]],    // shade_key's: shade and occlusion; distance, normal, class
                         texture2d<float, access::read> pos [[texture(2)]],
                         texture2d<float, access::read> nrm [[texture(3)]],
                         texture2d<float, access::write> out [[texture(4)]],
                         texture2d<float, access::read> hist_in [[texture(5)]],    // last frame's: occlusion, distance, class, frames
                         texture2d<float, access::write> hist_out [[texture(6)]],
                         texture2d<float, access::read> cov [[texture(7)]],   // how much see-through is drawn over the surface (pass3d's)
                         constant uint2 &aopix [[buffer(0)]],   // the 2x2's pixel the occlusion was traced at this frame
                         constant AOHist &h [[buffer(1)]],
                         uint2 gid [[thread_position_in_grid]]) {
    const uint2 size = uint2(out.get_width(), out.get_height());
    if (gid.x >= size.x || gid.y >= size.y) return;
    const uint2 K = key.read(gid).xy;
    const float z = key_z(K.y);
    const uint Pc = (K.y >> 28) & 7u;
    // grass (shaded as its ground, its occlusion traced sparsely): the occlusion gathered over a looser
    // depth -- the blades' and the ground's between them differ by more than 2%, and every sample
    // turned away left it unoccluded (bright specks)
    const float tol = max(z * 0.02, 1e-3);
    const float atol = max(z * 0.1, 1e-3);   // (where it or the sample is grass)
    const bool Pg = (K.y >> 31) != 0;
    const float3 Nn = oct_unpack6(K.y >> 16);
    float sum = 0, wsum = 0, asum = 0, awsum = 0, amin = 2, amax = -1;
    // (no traced shade this frame -- Shadow mapped outdoors: the sun's comes from the maps, and nothing here but 1 --
    //  so none of its 25 reads; the occlusion alone below)
    if (h.shade_on < 0.5) { sum = 1.0; wsum = 1.0; }
    else
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx) {
            const uint2 q = uint2(clamp(int2(gid) + int2(dx, dy) * 2, int2(0), int2(size) - 1));
            const uint2 Q = key.read(q).xy;
            if (((Q.y >> 28) & 7u) != Pc) continue;
            float w = exp(-float(dx * dx + dy * dy) / 6.0);
            w *= exp(-abs(key_z(Q.y) - z) / tol);
            w *= max(0.0, dot(oct_unpack6(Q.y >> 16), Nn));
            sum += float(as_type<half2>(Q.x).x) * w;
            wsum += w;
        }
    // the soft terms: from the nearest 5x5 of 2x2 blocks, each its traced pixel, weighed by its own place
    // (SM64DS_AO_GATHER=3: the nearest 3x3, as before). From 3x3 -- nine traced pixels, each shared with
    // its neighbours -- the occlusion's few rays read as a grain of 2x2 specks on flat, bright floors (the
    // lobby's sun carpet, speckled round the player, worst while the camera moves and the history is short)
    const int gr = h.pad1 > 0.5 ? int(h.pad1) / 2 : 2;
    for (int by = -gr; by <= gr; ++by)
        for (int bx = -gr; bx <= gr; ++bx) {
            const int2 b = int2(gid & ~1u) + int2(bx, by) * 2 + int2(aopix);
            if (b.x < 0 || b.y < 0 || b.x >= int(size.x) || b.y >= int(size.y)) continue;
            const uint2 Q = key.read(uint2(b)).xy;
            const float a = float(as_type<half2>(Q.x).y);
            if (a < 0) continue;
            if (((Q.y >> 28) & 7u) != Pc) continue;
            const float2 d = float2(b) - float2(gid);
            float wa = exp(-dot(d, d) / (gr > 1 ? 18.0 : 8.0));
            wa *= exp(-abs(key_z(Q.y) - z) / (Pg || (Q.y >> 31) ? atol : tol));
            wa *= max(0.0, dot(oct_unpack6(Q.y >> 16), Nn));
            asum += a * wa;
            awsum += wa;
            if (wa > 0.05) { amin = min(amin, a); amax = max(amax, a); }
        }
    {   // its own, where it was traced here (a detailed 2x2: every pixel)
        const float a = float(as_type<half2>(K.x).y);
        if (a >= 0) { asum += a * 2.0; awsum += 2.0; amin = min(amin, a); amax = max(amax, a); }
    }
    float ao = awsum > 1e-4 ? asum / awsum : 1.0;
    float frames = 1;
    float3 why = float3(0);   // (SM64DS_AO_SHOWHIST=2: r class, g distance, b no 2x2 left)
    const float4 P4 = pos.read(gid);
    const int cls = int(P4.w + 0.5) - 1;
    if (h.valid > 0.5 && awsum > 1e-4 && cls >= 0 && cls != 6) {
        // where this point was last frame
        const float3 d = P4.xyz - h.wt.xyz;
        const float3 W = float3(dot(h.w0.xyz, d), dot(h.w1.xyz, d), dot(h.w2.xyz, d));
        const float3 Ep = h.p0.xyz * W.x + h.p1.xyz * W.y + h.p2.xyz * W.z + h.pt.xyz;
        const float4 cp = h.proj * float4(Ep, 1.0), cc = h.proj * float4(P4.xyz, 1.0);
        if (cp.w > 1e-3 && cc.w > 1e-3) {
            // this pixel moved by the point's motion on the screen (projected both ways: a difference, as
            // the motion vectors are -- the point's own projection is off this pixel by up to a pixel or
            // so toward the sides, and the history was looked up beside it)
            const float2 sc = float2(h.xscale * 0.5 * h.size.x, -0.5 * h.size.y);
            const float2 px = float2(gid) + (cp.xy / cp.w - cc.xy / cc.w) * sc;
            const float2 b0 = floor(px), f = px - b0;
            const float zp = length(Ep), htol = 0.03 * zp + 0.5;
            float hs = 0, hw = 0, hn = 0;
            if (h.pad0 > 2.5) {   // debugging (3): the nearest history texel's distance against this point's, and the offset
                const float4 H = hist_in.read(uint2(clamp(int2(round(px)), int2(0), int2(size) - 1)));
                why = float3(saturate(abs(H.y - zp) / (0.03 * zp) * 0.5), saturate(abs(px.x - float(gid.x)) * 2.0), saturate(abs(px.y - float(gid.y)) * 2.0));
            }
            for (int k = 0; k < 4; ++k) {
                const int2 q = int2(b0) + int2(k & 1, k >> 1);
                if (q.x < 0 || q.y < 0 || q.x >= int(size.x) || q.y >= int(size.y)) continue;
                const float4 H = hist_in.read(uint2(q));
                if (abs(H.z - float(Pc)) > 0.5) { why.r = 1; continue; }
                if (abs(H.y - zp) > htol) { why.g = 1; continue; }
                const float bw = ((k & 1) ? f.x : 1.0 - f.x) * ((k >> 1) ? f.y : 1.0 - f.y) + 1e-4;
                hs += H.x * bw; hn += H.w * bw; hw += bw;
            }
            if (hw > 0.05) {
                float ha = hs / hw;
                if (amax >= amin) ha = clamp(ha, amin - h.clampw, amax + h.clampw);   // what this frame allows
                frames = min(hn / hw + 1.0, h.maxframes);
                // a model's own (it moves by itself: this camera's motion does not find it) keeps little
                const float nw = nrm.read(gid).w, aw = abs(nw);
                const float lo = (nw < -0.5 || (aw > 0.9 && aw < 0.99)) ? 0.5 : 0.0;
                ao = mix(ha, ao, max(1.0 / frames, lo));
            }
        }
    }
    hist_out.write(float4(ao, cls >= 0 && cls != 6 ? min(length(P4.xyz), 60000.0) : 65000.0, float(Pc), frames), gid);
    // grass: a blade takes the occlusion of the ground it grows from -- at the foot of a bank half dark -- but stands up
    // out of it, its tips in the open: none of it (a black band of blades along a crest, a freeze;
    // 30% left a soft band; across an open meadow the occlusion is near 1 and this changes nothing)
    const float aog = Pg && h.q1 < 0.5 ? 1.0 - (1.0 - ao) * h.q2 : ao;
    const float s = (wsum > 1e-4 ? sum / wsum : float(as_type<half2>(K.x).x)) * aog;
    float4 c = lit.read(gid);
    // a see-through thing in front (a puff of smoke, glass) is not the surface the shadow falls on: the shade eased by
    // how much it covers (smap_kernel's the same; a puff before a wall in shadow came out grey with the shadow's edge)
    c.rgb *= mix(s, 1.0, cov.read(gid).r);
    if (h.pad0 > 4.5) c = float4(Nn * 0.5 + 0.5, 1);   // 5: the normal the soft terms are keyed by (eye space)
    else if (h.pad0 > 3.5) c = float4(Pg ? 1.0 : 0.0, ao, Pg ? 0.0 : 1.0, 1);   // 4: r grass, b anything else, g the occlusion's light
    else if (h.pad0 > 1.5) c = float4(why, 1);   // 3: r the distance off (1 = 6%), g/b the offset x/y (1 = half a pixel)
    else if (h.pad0 > 0.5) c = float4(frames / h.maxframes, awsum > 1e-4 ? 0.3 : 0.0, cls < 0 || cls == 6 ? 1.0 : 0.0, 1);   // SM64DS_AO_SHOWHIST
    out.write(c, gid);
}


// Reflections: Ray traced, the screen first. The full ray pass (rt_kernel) costs ~12 ms at 3024x1964 for its size
// alone, however few rays it casts, and its denoiser ~5 more: with reflections the only traced option they cost
// ~18 ms. Instead the screen-space passes look first (ssr_kernel with SSRParams.first) and mix in what the picture
// shows along each reflected ray; a pixel they did not wholly find -- off the screen, hidden, the back of something,
// part of each at the screen's edge -- they list (miss: [0] the count, then each pixel x | y << 16 and how sure), and
// only those are traced here, with rt_kernel's own rays and colours (reflected, glossy_seen), the rest of the
// reflection added in with rt_kernel's shares (the same Fresnel, the ring kept clear about a swimmer, metal's tint).
// Where both find the point the colour is the same: the traced ray's hit, seen in the picture, is the picture's colour.
kernel void rtrefl_args(device const uint *miss [[buffer(0)]], device uint *args [[buffer(1)]], constant uint &cap [[buffer(2)]],
                        uint tid [[thread_position_in_grid]]) {
    if (tid != 0) return;
    args[0] = (min(miss[0], cap) + 63u) / 64u; args[1] = 1; args[2] = 1;   // (threadgroups of 64)
}
kernel void rtrefl_kernel(texture2d<float> colorS [[texture(0)]],                    // the picture before the reflections
                          texture2d<float, access::read> pos [[texture(1)]],
                          texture2d<float, access::read> nrm [[texture(2)]],
                          texture2d<float, access::read_write> out [[texture(3)]],    // ssr_kernel's picture: the rest added
                          primitive_acceleration_structure accel [[buffer(0)]],
                          constant RTParams &p [[buffer(1)]],
                          const device uint *cols [[buffer(2)]],
                          const device float *verts [[buffer(3)]],
                          device const uint *miss [[buffer(4)]],
                          constant uint &cap [[buffer(5)]],
                          uint tid [[thread_position_in_grid]]) {
    if (tid >= min(miss[0], cap)) return;
    const uint xy = miss[1 + tid * 2];
    const float sure = as_type<float>(miss[2 + tid * 2]);
    const uint2 gid = uint2(xy & 0xffffu, xy >> 16);
    const float4 c = colorS.read(gid);
    const float4 P4 = pos.read(gid), N4r = nrm.read(gid);
    const float4 N4 = float4(N4r.xyz, abs(N4r.w));
    const int cls = int(P4.w + 0.5) - 1;
    const bool wet = cls == 3 || cls == 4;
    const float3 P = P4.xyz;
    float3 N = unit_normal(N4.xyz, P);
    const float3 V = normalize(P);
    const bool smooth_n = N4r.w < -0.5 || (N4.w > 0.9 && N4.w < 0.99);
    if (dot(N, -V) < 0 && !smooth_n) N = -N;
    const float bias = p.bias * (1.0 + length(P) * 0.002) * (smooth_n ? 2.0 : 1.0);
    float a;
    if (wet) {
        const float fres = 0.18 + 0.62 * pow(1.0 - saturate(dot(-V, N)), 4.0);
        float keep = 1.0;   // (rt_kernel's ring about a swimmer)
        if (p.player.w > 0.5 && cls == 3) {
            const float3 dn = normalize(P);
            const float along = dot(p.player.xyz, dn);
            if (along > length(P) - 4.0) keep = smoothstep(9.0, 20.0, length(p.player.xyz - along * dn));
        }
        a = fres * (cls == 3 ? 0.85 : 0.6) * keep;
    } else {
        a = gloss_weight(N4, V, N, cls);
    }
    intersector<> isect;
    isect.assume_geometry_type(geometry_type::triangle);
    isect.force_opacity(forced_opacity::opaque);
    float3 t;
    if (wet) {
        const float3 R = reflect(V, N);
        ray r;
        r.origin = to_world_p(p, P + N * bias);
        r.direction = normalize(to_world_d(p, R));
        r.min_distance = 0.0;
        r.max_distance = 8000.0;
        isect.accept_any_intersection(false);
        const auto h = isect.intersect(r, accel);
        const bool hit = h.type != intersection_type::none;
        t = reflected(p, colorS, pos, cols, verts, p.ntri, P, R, hit, hit ? h.distance : 3000.0, hit ? h.primitive_id : 0u, 0.0, gid);
    } else {
        t = glossy_seen(isect, accel, p, colorS, pos, cols, verts, P, N, V, bias, clamp(length(N4.xyz) - 1.0, 0.0, 1.0), gid);
    }
    const float3 tint = !wet && cls == 2 ? saturate(c.rgb * 1.4) : float3(1);   // (metal)
    // ssr_kernel left c (1 - a sure) + a seen: the rest of rt_kernel's mix(c, all seen, a) is a (1 - sure)(t - c)
    float4 o = out.read(gid);
    o.rgb += a * (1.0 - sure) * (t * tint - c.rgb);
    out.write(o, gid);
}
