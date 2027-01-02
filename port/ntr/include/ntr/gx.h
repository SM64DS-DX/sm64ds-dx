// DS geometry engine.
//
// Unlike the 2D engines, 3D is not readable register state -- it is a *stream*.
// Writing a geometry port or pushing a word into the FIFO at 0x4000400 executes a
// command, and the result exists only as the polygons it emitted. A host layer
// that only mirrors registers renders nothing here, which is why this is the one
// part of the port that cannot be done by mapping memory.
//
// SM64DS drives it both ways, so both are implemented:
//
//     *(volatile u32 *)0x4000400 = 0x1a;      // packed command word
//     MI_Copy36B(m, (int *)0x4000400);       // ...then its 9 parameters
//
//     MIi_DmaSetParams(ch, src, 0x4000400, 0x84400000 | (len >> 2));   // display list
//
// See notes/assessment.md section 2a and docs/mmio-inventory.md.

#ifndef NTR_GX_H
#define NTR_GX_H

#include <stdint.h>

#include "ntr/ppu.h"

namespace ntr {

// A vertex after the modelview+projection transform, in screen space.
struct GxVertex {
    float x, y, z, w;      // x/y in pixels, z in [0,1] after divide
    float u, v;            // texel coordinates (DS TEXCOORD is 1.4 fixed point)
    uint32_t color;        // 0xAARRGGBB
    float ex, ey, ez;      // eye space: after the position matrix, before the
                           // projection -- what a host renderer re-projects and
                           // ray-traces against
    float nx, ny, nz;      // eye-space unit normal (the last NORMAL since
                           // BEGIN_VTXS, through the directional matrix), or 0
    uint32_t src;          // where its VTX command came from: the address of its last
                           // parameter word in the display list sent (0: a direct write)
};

// The bound texture travels with the triangle. Material state is set by the
// game's C code around each display list, not inside it, so a triangle's
// texture is whatever was bound when it was assembled.
struct GxTriangle {
    GxVertex v[3];
    const uint32_t *tex;   // decoded RGBA, or null for untextured
    int tw, th;
    uint64_t tex_key;      // PLTT_BASE << 32 | TEXIMAGE_PARAM: stable identity of
                           // the decoded texture across frames (0 = untextured)
    uint32_t teximage;     // TEXIMAGE_PARAM: repeat/flip bits 16..19 for addressing
    uint32_t polyattr;     // POLYGON_ATTR: alpha 16..20, cull 6..7, mode 4..5
    uint32_t dif, amb, emi;   // the material (DIF_AMB / SPE_EMI) as 0xRRGGBB, for
                              // per-pixel lighting where the light mask is set
    uint32_t ident;           // the same triangle of the same model data from frame to frame
                              // (its corners' sources); 0 unknown
    uint32_t part;            // 0 a whole triangle; k >= 1 the k-th piece of one the near plane cut
                              // (the whole in gx_frame_cut, with the same ident)
    uint32_t vp;              // the viewport it was drawn with: x, y, width-1, height-1 (a byte each)
};

// Feed the engine. `gx_write_port` takes a geometry-port address in
// 0x4000440..0x40005FF; `gx_write_fifo` takes a word pushed at 0x4000400.
void gx_write_port(uint32_t addr, uint32_t value);
void gx_write_fifo(uint32_t word);
// ... a word read from memory at `src_addr` (a display list sent by copy or DMA): its vertices
// remember where they came from (GxVertex::src), so a host can tell the same triangle apart in
// the next frame (60 fps in-betweens)
void gx_write_fifo_src(uint32_t word, uint32_t src_addr);
void gx_write_fifo_block(const uint32_t *src, int n);   // words from src..src+n, each as gx_write_fifo_src

// Reset the command stream, matrix stacks and polygon list.
void gx_reset();

// Bind a decoded texture for subsequent geometry. Pass null for untextured.
void gx_bind_texture(const uint32_t *rgba, int width, int height);

// The game path: TEXIMAGE_PARAM / PLTT_BASE writes (ports 0x2A/0x2B) bind by
// decoding lazily out of the mapped VRAM texture/palette slot windows.
void gx_teximage_param(uint32_t value);
void gx_pltt_base(uint32_t value);

// Diagnostic stream hash: every word entering the engine since the last
// reset, so smokes can separate "different stream" from "ignored stream".
uint32_t gx_stream_hash_reset();
uint32_t gx_state_hash();  // pos matrix + first slots
int gx_store_count_reset();

// Preload a position-matrix stack slot. Display lists open with MTX_RESTORE
// against slots the *scene* filled in beforehand, so a model drawn on its own
// has to have them set up first. Row-major, row-vector convention.
void gx_set_matrix_slot(int slot, const float m[16]);

// Lighting. The DS computes a vertex's colour when it sees NORMAL, out of the
// current material and the four lights -- so lighting is not a rasteriser stage
// here, it happens during command decode, exactly as on hardware.
//
// Display lists carry NORMAL but never DIF_AMB or LIGHT_*: the material and the
// scene set those. Bind them before submitting geometry.
void gx_set_material(uint32_t dif_amb, uint32_t spe_emi);
void gx_set_light(int index, float dx, float dy, float dz, uint32_t bgr555);
void gx_enable_lights(uint32_t mask);           // bits 0..3

// Polygons emitted since the last gx_reset / SWAP_BUFFERS.
const GxTriangle *gx_polygons(size_t &count);
// The last frame SWAP_BUFFERS completed (what the DS would show), and how
// many swaps there have been.
const GxTriangle *gx_frame_polygons(size_t &count, uint64_t *swaps = nullptr);
// That frame's triangles the near plane cut or wholly hid, whole (unclipped; their
// screen positions meaningless): the solid scene behind the camera, for shadows.
const GxTriangle *gx_frame_cut(size_t &count);
// Forget decoded textures (the game is re-uploading texture VRAM).
void gx_invalidate_textures();
// Changes whenever a decoded texture's bytes may have changed (a VRAM bank
// remap); a host caching textures by their address re-reads them then.
uint32_t gx_texture_generation();
// The four lights of the presented frame: direction (eye space, as the
// directional matrix left it) and colour 0..1 -- {dx, dy, dz, r, g, b} each.
void gx_frame_lights(float out[4][6]);
// The presented frame put aside and back (VS as one game: another player's picture drawn and presented between
// player 1's -- player 1's own presented frame is put back after, for its next refresh without a new one)
void gx_presented_keep();
void gx_presented_restore();
// The presented frame's projection matrix (row vectors: clip = eye x M).
void gx_frame_proj(float out[16]);
// whether the presented frame was W-buffered (SWAP_BUFFERS bit 1)
bool gx_frame_wbuffer();

// Rasterise them into fb with a depth buffer. Does not clear fb -- the 3D layer
// composites over whatever the 2D engine already drew.
void gx_render(Framebuffer &fb);
// The same, for the frame SWAP_BUFFERS last presented.
void gx_render_frame(Framebuffer &fb);
// Where a host fills the triangles itself (the game's: port/game/app/core/game/gx_host.cpp, on all cores), same pixels;
// null: filled here
extern void (*gx_render_host)(const GxTriangle *tris, uint32_t n, Framebuffer &fb);

}  // namespace ntr

#endif  // NTR_GX_H
