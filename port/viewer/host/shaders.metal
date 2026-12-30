// SM64DS viewer shaders: the game's own triangles (world space, from the
// recompiled guest), re-projected at any resolution, with filtered textures and
// sun shadows traced against an acceleration structure built from the same
// triangles every frame.
#include <metal_stdlib>
#include <metal_raytracing>
using namespace metal;
using namespace raytracing;

struct Vertex {                 // matches GpuVertex in main.mm (24 bytes)
    packed_float3 pos;          // world space
    packed_float2 uv;           // normalized; repeat/flip live in the sampler
    uchar4 bgra;                // DS vertex colour, 0xAARRGGBB little-endian
};

struct Uniforms {
    float4x4 view_proj;
    float4 cam_pos;             // xyz
    float4 sun_dir;             // xyz: unit vector toward the sun
    float4 sun_color;           // rgb
    float ambient;              // shade where the sun is blocked
    uint shadows;               // 0 off, 1 hard, 2 soft
    uint frame;
    float sun_radius;           // soft-shadow cone half-angle, radians
    float4x4 inv_proj;          // eye-space reconstruction for the shadow-mask pass
    float2 screen;              // full-resolution size in pixels
    float2 pad;
};

struct DrawParams {
    float poly_alpha;           // POLYGON_ATTR alpha / 31
    uint textured;
    uint alpha_test;
    uint unlit;                 // skip shadowing (sky, effects)
};

struct VOut {
    float4 position [[position]];
    float3 wpos;
    float2 uv;
    float4 color;
};

vertex VOut vs_main(uint vid [[vertex_id]],
                    const device Vertex *verts [[buffer(0)]],
                    constant Uniforms &u [[buffer(1)]]) {
    const Vertex v = verts[vid];
    VOut o;
    o.wpos = float3(v.pos);
    o.position = u.view_proj * float4(o.wpos, 1.0);
    o.uv = float2(v.uv);
    o.color = float4(v.bgra.z, v.bgra.y, v.bgra.x, 255.0) / 255.0;
    return o;
}

// Cheap per-pixel hash for jittering soft-shadow rays.
static float hash12(float2 p, uint frame) {
    float3 p3 = fract(float3(p.xyx) * 0.1031 + float(frame % 64) * 0.618034);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

static float3 cone_dir(float3 axis, float radius, float u1, float u2) {
    const float3 t = normalize(abs(axis.y) < 0.99 ? cross(axis, float3(0, 1, 0)) : cross(axis, float3(1, 0, 0)));
    const float3 b = cross(axis, t);
    const float r = radius * sqrt(u1), phi = 6.2831853 * u2;
    return normalize(axis + t * (r * cos(phi)) + b * (r * sin(phi)));
}

// Depth prepass for cut-out geometry (trees, fences): alpha-tested like the
// shading pass, so the shadow mask sees the tree, not the wall behind it.
fragment void fs_prepass_cutout(VOut in [[stage_in]],
                                texture2d<float> tex [[texture(0)]],
                                sampler smp [[sampler(0)]],
                                constant DrawParams &d [[buffer(2)]]) {
    float a = d.poly_alpha;
    if (d.textured) a *= tex.sample(smp, in.uv).a;
    if (a < 0.5) discard_fragment();
}

// ---- soft shadows: a half-resolution visibility mask ------------------------
// Shadow rays cost about the same per pixel whatever is on screen, so soft
// shadows (several rays) are traced at half resolution from the prepass's
// depth, into RG16F: r = sun visibility, g = linear depth for upsampling.

static float3 eye_from_depth(uint2 p, float d, constant Uniforms &u) {
    const float2 ndc = float2((float(p.x) + 0.5) / u.screen.x * 2.0 - 1.0,
                              1.0 - (float(p.y) + 0.5) / u.screen.y * 2.0);
    const float4 e = u.inv_proj * float4(ndc, d, 1.0);
    return e.xyz / e.w;
}

kernel void shadow_mask(uint2 gid [[thread_position_in_grid]],
                        depth2d<float, access::read> depth [[texture(0)]],
                        texture2d<float, access::write> mask [[texture(1)]],
                        constant Uniforms &u [[buffer(1)]],
                        primitive_acceleration_structure accel [[buffer(3)]]) {
    if (gid.x >= mask.get_width() || gid.y >= mask.get_height()) return;
    const uint2 W = uint2(depth.get_width(), depth.get_height());
    const uint2 p = min(gid * 2, W - 2);
    const float d = depth.read(p);
    if (d >= 1.0) { mask.write(float4(1.0, 1.0e9, 0, 0), gid); return; }
    const float3 P = eye_from_depth(p, d, u);
    // normal from the depth buffer, picking the flatter neighbour on each axis
    const float3 Pr = eye_from_depth(p + uint2(1, 0), depth.read(p + uint2(1, 0)), u);
    const float3 Pd = eye_from_depth(p + uint2(0, 1), depth.read(p + uint2(0, 1)), u);
    const float3 Pl = p.x > 0 ? eye_from_depth(p - uint2(1, 0), depth.read(p - uint2(1, 0)), u) : P;
    const float3 Pu = p.y > 0 ? eye_from_depth(p - uint2(0, 1), depth.read(p - uint2(0, 1)), u) : P;
    const float3 dx = abs(Pr.z - P.z) < abs(P.z - Pl.z) ? Pr - P : P - Pl;
    const float3 dy = abs(Pd.z - P.z) < abs(P.z - Pu.z) ? Pd - P : P - Pu;
    float3 n = normalize(cross(dx, dy));
    if (dot(n, -P) < 0.0) n = -n;

    const float dist = length(P);
    const float bias = 0.08 + dist * 0.0006;
    intersector<triangle_data> isect;
    isect.accept_any_intersection(true);
    isect.assume_geometry_type(geometry_type::triangle);
    // 4 stratified directions in the sun's cone, rotated per pixel (fixed in
    // time: no shimmer); the depth-aware upsample smooths the rest
    const float rot = fract(52.9829189 * fract(dot(float2(gid), float2(0.06711056, 0.00583715))));
    float vis = 0.0;
    for (uint s = 0; s < 4; ++s) {
        const float u1 = (float(s) + 0.5) / 4.0;
        const float u2 = fract(rot + float(s) * 0.618034);
        ray r;
        r.origin = P + n * bias;
        r.direction = cone_dir(u.sun_dir.xyz, u.sun_radius, u1, u2);
        r.min_distance = 0.001;
        r.max_distance = 3000.0;
        vis += isect.intersect(r, accel).type == intersection_type::none ? 1.0 : 0.0;
    }
    mask.write(float4(vis * 0.25, -P.z, 0, 0), gid);
}

// Depth-aware bilinear fetch of the half-res mask at this pixel.
static float mask_visibility(texture2d<float> mask, float2 frag, float z) {
    const float2 hp = frag * 0.5 - 0.5;
    const int2 b = int2(floor(hp));
    const float2 f = hp - float2(b);
    const int2 lim = int2(mask.get_width() - 1, mask.get_height() - 1);
    float sum = 0.0, wsum = 0.0, nearest = 1.0, best = 1.0e9;
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) {
            const float2 t = mask.read(uint2(clamp(b + int2(i, j), int2(0), lim))).rg;
            const float bw = (i ? f.x : 1.0 - f.x) * (j ? f.y : 1.0 - f.y);
            const float dz = abs(t.g - z);
            const float w = bw * exp(-dz / max(z * 0.02, 0.05));
            sum += w * t.r;
            wsum += w;
            if (dz < best) { best = dz; nearest = t.r; }
        }
    // No mask texel at this fragment's depth (translucent surfaces, which the
    // prepass leaves out, or a silhouette edge): say so, and the caller traces
    // its own ray rather than borrow whatever lies behind it.
    if (best > max(z * 0.03, 0.5)) return -1.0;
    return wsum > 1e-4 ? sum / wsum : nearest;
}

fragment float4 fs_main(VOut in [[stage_in]],
                        texture2d<float> tex [[texture(0)]],
                        texture2d<float> shadow_mask_tex [[texture(1)]],
                        sampler smp [[sampler(0)]],
                        constant Uniforms &u [[buffer(1)]],
                        constant DrawParams &d [[buffer(2)]],
                        primitive_acceleration_structure accel [[buffer(3)]]) {
    float4 c = in.color;
    if (d.textured) c *= tex.sample(smp, in.uv);
    c.a *= d.poly_alpha;
    if (d.alpha_test && c.a < 0.5) discard_fragment();

    if (u.shadows != 0 && d.unlit == 0) {
        // Geometric normal from screen-space derivatives, turned to face the eye.
        float3 n = normalize(cross(dfdx(in.wpos), dfdy(in.wpos)));
        if (dot(n, u.cam_pos.xyz - in.wpos) < 0.0) n = -n;
        const float3 L = u.sun_dir.xyz;
        const float ndl = dot(n, L);

        float lit = 0.0;
        if (ndl > 0.0) {
            // soft: the half-res mask (eye space: depth is -z); hard, or a
            // fragment the mask does not describe: one ray from here
            float vis = u.shadows == 2 ? mask_visibility(shadow_mask_tex, in.position.xy, -in.wpos.z) : -1.0;
            if (vis < 0.0) {
                const float dist = length(u.cam_pos.xyz - in.wpos);
                const float bias = 0.05 + dist * 0.0004;
                intersector<triangle_data> isect;
                isect.accept_any_intersection(true);
                isect.assume_geometry_type(geometry_type::triangle);
                ray r;
                r.origin = in.wpos + n * bias;
                r.direction = L;
                r.min_distance = 0.001;
                r.max_distance = 3000.0;   // the level spans ~2000 drawn units
                vis = isect.intersect(r, accel).type == intersection_type::none ? 1.0 : 0.0;
            }
            // fade the sun in over grazing angles instead of a hard terminator
            lit = vis * smoothstep(0.0, 0.15, ndl);
        }
        c.rgb *= mix(float3(u.ambient), u.sun_color.rgb, lit);
    }
    return c;
}
