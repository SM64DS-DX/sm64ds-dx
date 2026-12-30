#include <metal_stdlib>
using namespace metal;
// A rounded model's triangles (Graphics -> Rounded models; emit_curved): each made into its 9 pieces on the curved
// (PN) patch through its corners, straight into the 3D pass's vertex buffer. (Was scene3d.metal's. The rest of the 3D
// layer is in Slang, renderer/shaders/; this kernel stays Metal: written in Slang it came out a hair off, its texture
// coordinates about 1 bit in 2 of 3 vertices -- Slang's control flow made the compiler pair the curve's sum
// differently, and no way of writing it put that back.)
#include "../../shader_types.h"   // the structs the C++ reads too
float3 pn_b(const device PnPatch &p, int a, int b) {
    const int k = a == 0 ? (b == 1 ? 0 : 5) : a == 1 ? (b == 0 ? 1 : 2) : (b == 1 ? 3 : 4);
    return p.B[k].xyz;
}
float3 pn_at(const device PnPatch &p, float u, float v, float w) {   // u at corner 0, v at 1, w at 2
    // the centre: each side's own, by the corners' weights (build.cpp emit_curved's at, the same sums)
    const float q0 = v * w, q1 = w * u, q2 = u * v, qs = q0 + q1 + q2;
    const float3 cc = qs > 1e-12f ? (p.C[0].xyz * q0 + p.C[1].xyz * q1 + p.C[2].xyz * q2) / qs : p.C[0].xyz;
    return p.P[0].xyz * u * u * u + p.P[1].xyz * v * v * v + p.P[2].xyz * w * w * w +
           3 * (pn_b(p, 0, 1) * u * u * v + pn_b(p, 1, 0) * u * v * v + pn_b(p, 0, 2) * u * u * w +
                pn_b(p, 1, 2) * v * v * w + pn_b(p, 2, 0) * u * w * w + pn_b(p, 2, 1) * v * w * w) + 6 * cc * u * v * w;
}
// lattice point (i, j): i steps toward corner 1, j toward corner 2 (emit_curved's vert)
V3 pn_vert(const device PnPatch &p, constant PnParams &par, int i, int j) {
    const int L = 3;
    const float v = (float)i / L, w = (float)j / L, u = 1 - v - w;
    V3 o = p.c[0];
    int ea = 0, eb = 0, em = 0, ei = -1;
    if (j == 0) { ea = 0; eb = 1; em = i; ei = 0; }
    else if (i == 0) { ea = 0; eb = 2; em = j; ei = 1; }
    else if (i + j == L) { ea = 1; eb = 2; em = j; ei = 2; }
    if (ei >= 0 && ((p.swap >> ei) & 1)) { const int q = ea; ea = eb; eb = q; em = L - em; }
    float3 e;
    if (ei >= 0) {
        const float t1 = (float)em / L, t0 = (float)(L - em) / L;
        e = p.P[ea].xyz * t0 * t0 * t0 + 3 * pn_b(p, ea, eb) * t0 * t0 * t1 + 3 * pn_b(p, eb, ea) * t0 * t1 * t1 + p.P[eb].xyz * t1 * t1 * t1;
    } else e = pn_at(p, u, v, w);
    o.color = p.c[0].color * u + p.c[1].color * v + p.c[2].color * w;
    if (ei >= 0 && ((p.smooth >> ei) & 1)) {   // texture: along a smooth edge, from its own two corners, the same on
        // both sides (build.cpp's smooth_edge: from each side's own plane the picture jumped along the edge)
        const float3 d = p.P[eb].xyz - p.P[ea].xyz;
        const float dd = dot(d, d);
        const float t = dd > 1e-12f ? clamp(dot(e - p.P[ea].xyz, d) / dd, 0.0f, 1.0f) : (float)em / L;
        o.uv = p.c[ea].uv * (1 - t) + p.c[eb].uv * t;
    } else {   // texture: where the point lies over the triangle's own plane
        const float3 e1 = p.P[1].xyz - p.P[0].xyz, e2 = p.P[2].xyz - p.P[0].xyz, q = pn_at(p, u, v, w) - p.P[0].xyz;
        const float d00 = dot(e1, e1), d01 = dot(e1, e2), d11 = dot(e2, e2), d20 = dot(q, e1), d21 = dot(q, e2);
        const float den = d00 * d11 - d01 * d01;
        float pv = v, pw = w;
        if (fabs(den) > 1e-12f) { pv = (d11 * d20 - d01 * d21) / den; pw = (d00 * d21 - d01 * d20) / den; }
        const float pu = 1 - pv - pw;
        o.uv = p.c[0].uv * pu + p.c[1].uv * pv + p.c[2].uv * pw;
    }
    o.normal.xyz = p.c[0].normal.xyz * u + p.c[1].normal.xyz * v + p.c[2].normal.xyz * w;
    o.eye = float4(e, 1);
    float cl[4];
    for (int q = 0; q < 4; ++q) cl[q] = par.proj[q] * e.x + par.proj[4 + q] * e.y + par.proj[8 + q] * e.z + par.proj[12 + q];
    if (cl[3] <= 1e-4f) { o.clip = float4(0, 0, 0, -1); return o; }   // (emit_curved sent none such)
    o.clip = float4(cl[0] * par.xscale, cl[1] * par.yscale, 0, cl[3]);
    float fz = 0, fw = 0;
    for (int q = 0; q < 3; ++q) { const float bq = q == 0 ? u : q == 1 ? v : w; fz += p.c[q].clip.z * bq; fw += p.c[q].clip.w * bq; }
    o.clip.z = fw > 1e-6f ? fz / fw * cl[3] : (cl[2] + cl[3]) * 0.5f;
    if (fw > 1e-6f) o.eye.w = -fw;
    if (ei >= 0 && ((p.straight >> ei) & 1)) {   // a straight edge: where the triangle's own edge is, exactly
        const float t1 = (float)em / L, t0 = (float)(L - em) / L;
        o.clip = p.c[ea].clip * t0 + p.c[eb].clip * t1;
        if (em == 0) o.clip = p.c[ea].clip;
        if (em == L) o.clip = p.c[eb].clip;
    }
    if (par.far_on && o.clip.w > 0) {   // render3D's far frame: the depth's near end brought up
        const float wd = o.eye.w < 0 ? -o.eye.w : o.clip.w;
        o.clip.z = par.f1 * (wd - par.n1) / (par.f1 - par.n1) * o.clip.w / wd;
    }
    return o;
}
float pn_area(V3 a, V3 b, V3 c) {
    const float x0 = a.clip.x / a.clip.w, y0 = a.clip.y / a.clip.w, x1 = b.clip.x / b.clip.w, y1 = b.clip.y / b.clip.w;
    const float x2 = c.clip.x / c.clip.w, y2 = c.clip.y / c.clip.w;
    return (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
}
void pn_piece(const device PnPatch &p, device V3 *out, uint at, V3 a, V3 b, V3 c) {   // kept as the DS keeps a triangle; else nothing (one point)
    bool keep = true;
    if ((p.pa & 0xC0) != 0xC0) {
        const float ds = pn_area(a, b, c) * p.flip;
        keep = ds > 0 ? (p.pa & 0x40) != 0 : (p.pa & 0x80) != 0;
    }
    out[at] = a; out[at + 1] = keep ? b : a; out[at + 2] = keep ? c : a;
}
// each rounded triangle's 9 pieces (27 vertices) into its slots in the 3D pass's vertex buffer: a thread a piece (its
// three lattice points; a thread a triangle held all ten, and was slower), in emit_curved's order
constant short2 pn_pieces[9][3] = {
    {short2(0, 0), short2(1, 0), short2(0, 1)}, {short2(1, 0), short2(1, 1), short2(0, 1)},
    {short2(0, 1), short2(1, 1), short2(0, 2)}, {short2(1, 1), short2(1, 2), short2(0, 2)},
    {short2(0, 2), short2(1, 2), short2(0, 3)},
    {short2(1, 0), short2(2, 0), short2(1, 1)}, {short2(2, 0), short2(2, 1), short2(1, 1)},
    {short2(1, 1), short2(2, 1), short2(1, 2)},
    {short2(2, 0), short2(3, 0), short2(2, 1)}};
kernel void pn_patch_kernel(const device PnPatch *pp [[buffer(0)]], device V3 *out [[buffer(1)]], constant PnParams &par [[buffer(2)]],
                            uint id [[thread_position_in_grid]]) {
    const uint pi = id / 9, k = id % 9;
    if (pi >= par.count) return;
    const device PnPatch &p = pp[pi];
    const V3 a = pn_vert(p, par, pn_pieces[k][0].x, pn_pieces[k][0].y);
    const V3 b = pn_vert(p, par, pn_pieces[k][1].x, pn_pieces[k][1].y);
    const V3 c = pn_vert(p, par, pn_pieces[k][2].x, pn_pieces[k][2].y);
    pn_piece(p, out, p.slot + k * 3, a, b, c);
}
