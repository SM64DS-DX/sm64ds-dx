// The host side of the viewer guest's contract (port/viewer/guest/viewer_guest.cpp).
// Fixed-width fields only: the guest is wasm32 (4-byte pointers), the host is
// 64-bit, and "pointers" crossing the boundary are u32 offsets into guest memory.
#pragma once
#include <cstdint>

namespace guest {

struct ViewerInput {
    int32_t camera[12];        // Matrix4x3, fx12, row-vector (NitroSDK MtxFx43)
    int32_t mario_pos[3];      // world, fx12
    int32_t mario_rot_y;       // DS angle units (0x10000 = full turn)
    float light_eye[3];        // unit vector toward the sun, eye space
    int32_t advance_anim;
    int32_t anim;              // player assets: 0 wait, 1 walk, 2 run
    int32_t clip_aspect;       // fx12 width/height (actors' frustum clipper)
    int32_t clip_fov;          // DS angle units, half the vertical FOV
    int32_t mario_air;         // 1 while jumping/falling: mario_pos[1] stands
    int32_t mario_vy;          // fx12 gameplay units/frame (8x drawn), up positive
    int32_t mario_hspeed;      // fx12 gameplay units/frame
    float alpha;               // viewer_draw: 0..1 from the previous tick to the last
};

struct ViewerVertex { float ex, ey, ez, u, v; uint32_t color; };
struct ViewerTri {
    ViewerVertex v[3];
    uint32_t tex, teximage, polyattr, object;
};

struct ViewerFrame {
    uint32_t tri_count;
    uint32_t tris;             // guest offset of ViewerTri[tri_count]
    uint32_t tex_count;
    int32_t mario_ground_y;
    uint32_t mario_on_ground;
    int32_t coins, red_coins, health, invuln;
    int32_t bounce;            // fx12 gameplay units/frame upward (a stomp), else 0
    int32_t hurt;              // 1 on the frame a hit landed
    int32_t hurt_dir[2];       // fx12 unit x/z, away from the hit
    int32_t hurt_speed;        // fx12 gameplay units/frame
    int32_t push[2];           // fx12 gameplay units: cylinder pushback x/z
    int32_t mario_xz[2];       // fx12 drawn: his position after the walls had their say
    uint32_t mario_wall;       // 1 while a wall holds him back
    int32_t floor_normal[3];   // fx12 unit normal of the floor under him
    int32_t floor_class;       // CLPS floor class 0..5 (how slippery)
};

struct ViewerTexture { uint32_t width, height, rgba; };

static_assert(sizeof(ViewerInput) == 108, "ViewerInput layout");
static_assert(sizeof(ViewerVertex) == 24, "ViewerVertex layout");
static_assert(sizeof(ViewerTri) == 88, "ViewerTri layout");
static_assert(sizeof(ViewerFrame) == 92, "ViewerFrame layout");

}  // namespace guest
