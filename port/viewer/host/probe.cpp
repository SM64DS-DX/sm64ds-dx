// Headless check of the recompiled guest: one frame, then the numbers a renderer
// needs (triangle counts, eye-space bounds per object, textures, ground hit).
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "guest_vm.h"

int main(int argc, char **argv) {
    const uint32_t stage = argc > 1 ? (uint32_t)atoi(argv[1]) : 1765;
    const uint32_t kcl = argc > 2 ? (uint32_t)atoi(argv[2]) : 1763;
    GuestVM vm;
    if (!vm.start(stage, kcl, 0, 0)) return 1;   // the player's own assets

    guest::ViewerInput &in = vm.input();
    std::memset(in.camera, 0, sizeof in.camera);
    in.camera[0] = in.camera[4] = in.camera[8] = 0x1000;   // identity camera: eye == world
    const float px = argc > 3 ? (float)atof(argv[3]) : -350, pz = argc > 4 ? (float)atof(argv[4]) : 520;
    in.mario_pos[0] = (int32_t)(px * 4096); in.mario_pos[2] = (int32_t)(pz * 4096);
    in.light_eye[0] = 0.4f; in.light_eye[1] = 0.8f; in.light_eye[2] = 0.45f;
    in.advance_anim = 1;

    const guest::ViewerFrame *f = vm.frame();
    if (!f) return 2;
    const guest::ViewerTri *t = vm.tris(*f);
    float lo[2][3], hi[2][3];
    unsigned count[2] = {0, 0}, textured = 0, translucent = 0;
    for (int o = 0; o < 2; ++o)
        for (int k = 0; k < 3; ++k) { lo[o][k] = FLT_MAX; hi[o][k] = -FLT_MAX; }
    for (uint32_t i = 0; i < f->tri_count; ++i) {
        const int o = t[i].object ? 1 : 0;
        ++count[o];
        if (t[i].tex) ++textured;
        if (((t[i].polyattr >> 16) & 31) < 31) ++translucent;
        for (const auto &v : t[i].v) {
            const float p[3] = {v.ex, v.ey, v.ez};
            for (int k = 0; k < 3; ++k) { if (p[k] < lo[o][k]) lo[o][k] = p[k]; if (p[k] > hi[o][k]) hi[o][k] = p[k]; }
        }
    }
    std::printf("triangles: %u (stage %u, mario %u), textured %u, translucent %u, textures %u\n",
                f->tri_count, count[0], count[1], textured, translucent, f->tex_count);
    for (int o = 0; o < 2; ++o)
        std::printf("  %s bounds: x %.2f..%.2f  y %.2f..%.2f  z %.2f..%.2f\n", o ? "mario" : "stage",
                    lo[o][0], hi[o][0], lo[o][1], hi[o][1], lo[o][2], hi[o][2]);
    std::printf("  ground under (%.0f,%.0f): %s at y=%.3f (fx %d)\n", px, pz, f->mario_on_ground ? "hit" : "none",
                f->mario_ground_y / 4096.0, f->mario_ground_y);
    // the rendered stage surface under the same point: highest stage triangle covering (px, pz)
    float top = -1e30f;
    for (uint32_t i = 0; i < f->tri_count; ++i) {
        if (t[i].object) continue;
        const auto &a = t[i].v[0], &b = t[i].v[1], &c = t[i].v[2];
        const float d = (b.ez - c.ez) * (a.ex - c.ex) + (c.ex - b.ex) * (a.ez - c.ez);
        if (std::fabs(d) < 1e-6f) continue;
        const float l1 = ((b.ez - c.ez) * (px - c.ex) + (c.ex - b.ex) * (pz - c.ez)) / d;
        const float l2 = ((c.ez - a.ez) * (px - c.ex) + (a.ex - c.ex) * (pz - c.ez)) / d;
        const float l3 = 1 - l1 - l2;
        if (l1 < 0 || l2 < 0 || l3 < 0) continue;
        const float y = l1 * a.ey + l2 * b.ey + l3 * c.ey;
        if (y > top) top = y;
    }
    std::printf("  rendered stage surface there: y=%.3f; Mario's lowest vertex y=%.3f (float %.3f)\n",
                top, lo[1][1], lo[1][1] - top);
    for (uint32_t id = 1; id <= f->tex_count && id <= 4; ++id) {
        uint32_t w = 0, h = 0;
        const uint32_t *px = vm.texture(id, w, h);
        std::printf("  texture %u: %ux%u first texel %08x\n", id, w, h, px ? px[0] : 0);
    }
    // a second frame proves the guest state survives between calls
    const guest::ViewerFrame *f2 = vm.frame();
    std::printf("second frame: %u triangles\n", f2 ? f2->tri_count : 0);
    return 0;
}
