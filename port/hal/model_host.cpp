// Host side of the dExtSimpleModel_c pipeline (gate 4b).
//
// The game's own code does the loading, rebasing, VRAM upload and render
// walk; this file provides only what hardware/asm provided on the DS:
//
// - the two asm copy/matrix primitives the walk calls,
// - the VRAM window globals GX_LoadTex/GX_LoadTexPltt resolve against
//   (on hardware these come from bank assignment at GX init; here they
//   point into the ntr mapped VRAM so a slot offset IS a host address),
// - the texture-VRAM budget globals dExtSimpleModel_c::GetVramOffset bump-allocates
//   from,
// - storage for the render context globals the walk stores through.
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

typedef unsigned int u32;

extern "C" {

// ---- asm primitives ------------------------------------------------------
/* 4x3 fx32 scale matrix from (sx,sy,sz): rows {sx,0,0},{0,sy,0},{0,0,sz},0 */
void MTX_Scale43_(int *m, int sx, int sy, int sz)
{
    memset(m, 0, 12 * sizeof(int));
    m[0] = sx;
    m[4] = sy;
    m[8] = sz;
}

/* word copy primitive used by the VRAM upload CPU path */
// Forward, one word at a time, as the SDK's ldm/stm loop: an overlapping copy
// to a higher address replicates (OAM::Reset builds its fill that way).
// Debugging: NTR_VRAM_LOG=1 prints every CPU copy or fill that lands in the
// texture slots (LCDC 0x06800000..0x06880000; palettes from 0x06880000 as off 80000+) -- texture VRAM collisions.
extern "C" void ntr_vram_note(const char *what, const void *src, const void *dst, int len)
{
    static const int on = getenv("NTR_VRAM_LOG") != NULL;
    const unsigned long d = (unsigned long)dst;
    if (!on || d + (unsigned long)len <= 0x06800000ul || d >= 0x068A0000ul) return;
    static unsigned n;
    fprintf(stderr, "vram %u %s off %05lx len %05x src %08lx\n", n++, what, d - 0x06800000ul, len, (unsigned long)src);
}

void MIi_CpuCopy32(int *src, int *dst, int len)
{
    ntr_vram_note("copy", src, dst, len);
    volatile int *d = dst;
    const volatile int *s = src;
    for (int i = 0; i < len / 4; ++i) d[i] = s[i];
}

/* 32-byte-block copy primitive (asm on the DS) */
// Forward, eight words read then eight written, then a word tail -- the
// SDK's ldmia/stmia {r2-r9} loop, overlap behaviour included.
void MIi_CpuCopyFast(const void *src, void *dst, int len) {
    ntr_vram_note("fast", src, dst, len);
    const volatile int *s = static_cast<const volatile int *>(src);
    volatile int *d = static_cast<volatile int *>(dst);
    int n = len / 4, i = 0;
    for (; i + 8 <= (len >> 5) * 8; i += 8) {
        int t[8];
        for (int k = 0; k < 8; ++k) t[k] = s[i + k];
        for (int k = 0; k < 8; ++k) d[i + k] = t[k];
    }
    for (; i < n; ++i) d[i] = s[i];
}

// ---- OAM shadow state (BSS on the DS) -------------------------------------
// On the DS, data_0209e67c/data_0209e694 are addresses INSIDE the main
// shadow buffer (Reset's fill-pattern copies rely on that adjacency). Host
// symbols cannot alias at an offset, so the HAL runs the engine in the mode
// where Reset loops every entry directly (data_0209e660 = 1) and adjacency
// is never exercised; the split fill buffers below are then inert.
#ifndef SM64DS_WHOLE_GAME
unsigned char data_0209e660 = 1;
int data_0209e664, data_0209e668, data_0209e66c, data_0209e670;
unsigned int data_0209e674[0x200];   /* main OAM shadow, 0x400 bytes (+ the port's second 128: ntr::OAM_N) */
unsigned int data_0209ea74[0x200];   /* sub OAM shadow */
int data_0209e67c[0x20];
int data_0209e694[0x100];
#else
// The whole game runs the engine as the DS does: both buffers (one per
// screen, swapped with POWCNT's display swap), data_0209e660 0 as BSS, and
// Reset's fill relying on the ROM's adjacency -- data_0209e67c and
// data_0209e694 are entries 1 and 4 of the main buffer, so its overlapping
// copies spread the hidden entry over all 128. With separate arrays (above)
// the reset reached one entry: stale sprites stayed on screen (the stray
// HUD pieces and 8x8 squares in play). Laid out as 0x0209e660..0x0209ee74 on the DS; each buffer is 256 entries here (the port's
// sprites past 128, ntr::OAM_N), entries 1 and 4 of the main one still the fill copies' targets.
__asm__(
    ".section .bss.sm64ds_oam,\"\",@\n"
    ".p2align 5\n"
    ".globl data_0209e660\n" "data_0209e660:\n" ".skip 4\n" ".size data_0209e660, 4\n"
    ".globl data_0209e664\n" "data_0209e664:\n" ".skip 4\n" ".size data_0209e664, 4\n"
    ".globl data_0209e668\n" "data_0209e668:\n" ".skip 4\n" ".size data_0209e668, 4\n"
    ".globl data_0209e66c\n" "data_0209e66c:\n" ".skip 4\n" ".size data_0209e66c, 4\n"
    ".globl data_0209e670\n" "data_0209e670:\n" ".skip 4\n" ".size data_0209e670, 4\n"
    ".globl data_0209e674\n" "data_0209e674:\n" ".skip 8\n" ".size data_0209e674, 0x800\n"
    ".globl data_0209e67c\n" "data_0209e67c:\n" ".skip 0x18\n" ".size data_0209e67c, 0x18\n"
    ".globl data_0209e694\n" "data_0209e694:\n" ".skip 0x3e0\n" ".size data_0209e694, 0x3e0\n"
    // (each buffer's entries 128-255: the port's sprites past the DS's 128 -- ntr::OAM_N, OAM.cpp's caps)
    ".skip 0x400\n"
    ".globl data_0209ea74\n" "data_0209ea74:\n" ".skip 0x800\n" ".size data_0209ea74, 0x800\n");
#endif

/* asm primitive: 4x3 fx32 identity */
void MTX_Identity43_(int *m)
{
    memset(m, 0, 12 * sizeof(int));
    m[0] = m[4] = m[8] = 0x1000;
}

/* asm primitive: expand a 3x3 fx32 matrix (read from a) into a 4x4 (b):
 * fourth column zero, last row {0,0,0,1.0}. NitroSDK's MTX_Copy33To44_
 * takes (src, dst). */
void MTX_Copy33To44_(int *a, int *b)
{
    for (int r = 0; r < 3; ++r) {
        b[r * 4 + 0] = a[r * 3 + 0];
        b[r * 4 + 1] = a[r * 3 + 1];
        b[r * 4 + 2] = a[r * 3 + 2];
        b[r * 4 + 3] = 0;
    }
    b[12] = b[13] = b[14] = 0;
    b[15] = 0x1000;
}

/* ITCM fast-path display-list submit: same (channel, src, size) contract as
 * MI_SendGXCommandAsync (func_02044534 calls that one with identical arguments), so
 * the host forwards to the pump that gate 4a already proved byte-exact. */
void MI_SendGXCommandAsync(int ch, int src, int size, void (*cb)(int), int arg);
void MI_SendGXCommand(int ch, int src, int size)
{
    MI_SendGXCommandAsync(ch, src, size, 0, 0);
}

// GX_LoadTex destination resolution (see src/engine/gx/GX.cpp):
//   data_020a60ac  base window address        -> texture slots at 0x06800000
//   data_020a60bc  secondary bank address     -> 0 = single flat window
//   data_020a60c0  where the window splits    -> unused while _bc is 0
//   GXi_DmaId      preferred DMA channel      -> -1 = CPU copy path
u32 data_020a60ac = 0x06800000u;
u32 data_020a60bc = 0;
u32 data_020a60b4 = 0;      /* texture-palette bank selector (BeginLoadTexPltt result) */
u32 data_020a60b8 = 0;      /* texture bank selector (BeginLoadTex result) */
/* gGXState (include/private/gx_state.h): which VRAM banks each engine owns;
   GX_VramCnt.cpp's SetBankFor and ResetBankFor read and write it. 0x1a bytes.
   Boot assigns banks before anything loads; the port seeds the assignment
   its texture decoder assumes (ntr/gx.cpp): textures in A-D (mask 0xF ->
   LCDC 0x06800000, 512 KB contiguous, format-5 index data in B) and palettes
   in E (0x10 -> 0x06880000). With the BSS zero, GX_BeginLoadTex picked mask
   0 and uploaded texels to linear-memory address 0 -- the C stack. */
unsigned short data_020a6088[0x1a / 2] = {
    0,      /* 0x00 lcdc */
    0,      /* 0x02 bg */
    0,      /* 0x04 obj */
    0,      /* 0x06 arm7 */
    0x0F,   /* 0x08 tex: A|B|C|D */
    0x10,   /* 0x0a texPltt: E */
};
u32 data_020a60c0 = 0;
int GXi_DmaId = -1;

// LoadTexPltt destination base (palette slots, same convention)
u32 data_020a60b0 = 0x06880000u;

// ---- dExtSimpleModel_c texture-VRAM budget -------------------------------------------
// Two shared arenas (semantics recovered from LoadCompressedTextureToVram +
// GetVramOffset together):
//   arena A (slot 0): compressed 4x4 BLOCKS rise from _bc8, plain textures
//     fall from _be8 (the ceiling); the loader crashes when they meet.
//   arena B (slot 1): compressed INDEX words rise from _be0 in lockstep
//     (half the block bytes), plain textures fall from _bdc.
// Starting _bc8 at 0 and _be0 at slot 1 (0x20000) keeps the hardware rule
// "index address = slot1 + block_offset/2" true for every compressed
// texture, which is exactly what the GX-side decoder assumes.
u32 data_020a4bc8 = 0;
u32 data_020a4be8 = 0x20000u;
u32 data_020a4be0 = 0x20000u;
u32 data_020a4bdc = 0x40000u;
u32 data_020a4be4 = 0;      /* running total of uploaded texture bytes */
// Palette window: small palettes bump UP from _bcc, large ones DOWN from
// _bd8 (the ceiling); LoadTexAndPal crashes when they meet. 96K = banks
// E+F+G, the full DS texture-palette budget.
u32 data_020a4bcc = 0;
u32 data_020a4bd8 = 0x18000u;

// ---- render context globals ----------------------------------------------
u32 data_020a4bd4;          /* 1 << (scaleShift + 12), set by Render */
void *data_020a4bd0;        /* current model matrix */
unsigned char data_020a4bbc;    /* texture-matrix mode of the bound material */
short data_020a4bc0;
short data_020a4bc4;

/* processing-list heads the actor lifecycle links into */
/* Weak: storage for gates that do not link src/fListNode.cpp, which defines
   these itself (the scene lists) once the actor slice is in. */
#if defined(__clang__) || defined(__GNUC__)
#define HAL_WEAK __attribute__((weak))
#else
#define HAL_WEAK
#endif
HAL_WEAK int data_020a4b78[4];
HAL_WEAK int data_020a4b88[4];
HAL_WEAK int data_020a4b98[4];
int data_02099f24[4];

// ---- common model data array (BSS on the DS) ------------------------------
int data_0209cefc[3 * 100]; /* 100 records x 0xc: 0x0209cefc..0x0209d3ac on the DS (a stage with
                               more than 64 shared models -- the castle grounds has 70 -- overran 64) */
int data_0209cef8[1];       /* record count */
int data_0208e738[1] = { 1 };   /* nonzero: upload textures on registration */
/* _ZTV* storage below is MSVC-only: an Itanium-ABI host (clang) emits the real
   vtables under these names from the src/ key functions. */
#ifdef _MSC_VER
int _ZTV11dExtModel_c[8];       /* dExtModel_c vtable storage; never dispatched */
#endif
int data_0209b3ec[12];      /* camera Matrix4x3 the render walk composes */

// dExtSimpleModel_c's Itanium vtable storage: installed by the C ctor. The gates call
// every method non-virtually (qualified), so plain zero slots are fine; if
// anything ever dispatches through them it faults immediately and loudly.
#ifdef _MSC_VER
void *_ZTV17dExtSimpleModel_c[8];
#endif
// Same story for the animated-model hierarchy. The secondary (dExtFrameCtrl_c
// at +0x50) table needs no storage here: on the DS it is _ZTV14dExtAnmModel_c
// + 0x24, inside the same vtable group, and nothing in src/ names it.
#ifdef _MSC_VER
void *_ZTV15dExtFrameCtrl_c[8];
void *_ZTV14dExtAnmModel_c[10];
void *_ZTV4dBgW[13];   /* base: never dispatched in the gates */
#endif
unsigned char data_020a0c78[8]; /* the default CLPS ENTRY (8-byte storage,
                                   func_02037e9c fills it on first lookup) */

// BSS globals of the render/animation walk (0x02099xxx is past bss_start;
// their DS values come from init code not yet in any slice):
// - data_02099f80/f84: 3-byte weight tables for the BCA keyframe samplers.
//   The interpolation is (lo*frac + hi*rem) over 2^shift steps and frac
//   starts at b[shift] minus the step remainder, so b[shift] = 1 << shift.
//   b[0] is unreachable (shift==0 early-returns).
// - data_02099f88/f94 live in BSS, filled by game init the port does not run
//   yet. Seeded with what that init leaves (ModelComponents.cpp banner): the
//   {1.0, 1.0, 1.0} scale func_02044534 uses when Render passes none -- zero
//   collapses every billboard bone (the Bob-omb's body) -- and the half-size
//   table {4 .. 512} the normal-texgen (environment map) path indexes.
unsigned char data_02099f80[4] = { 1, 2, 4, 0 };
unsigned char data_02099f84[4] = { 1, 2, 4, 0 };
int data_02099f88[3] = { 0x1000, 0x1000, 0x1000 };
unsigned short data_02099f94[8] = { 4, 8, 16, 32, 64, 128, 256, 512 };

} /* extern "C" */

// The LoadTex TU declares its globals at C++ linkage; alias them to the
// C-named storage above (same mechanism as gate 3a's data aliases).
#pragma comment(linker, "/alternatename:?data_020a60ac@@3IA=_data_020a60ac")
#pragma comment(linker, "/alternatename:?data_020a60bc@@3IA=_data_020a60bc")
#pragma comment(linker, "/alternatename:?data_020a60c0@@3IA=_data_020a60c0")
#pragma comment(linker, "/alternatename:?GXi_DmaId@@3HA=_GXi_DmaId")

// ---- upload-chain bridges -------------------------------------------------
// OAM::Reset declares its globals at C++ linkage; alias them onto the
// C-named storage above (same mechanism as the LoadTex globals).
#pragma comment(linker, "/alternatename:?data_0209e660@@3EA=_data_0209e660")
#pragma comment(linker, "/alternatename:?data_0209e664@@3HC=_data_0209e664")
#pragma comment(linker, "/alternatename:?data_0209e668@@3HC=_data_0209e668")
#pragma comment(linker, "/alternatename:?data_0209e66c@@3HC=_data_0209e66c")
#pragma comment(linker, "/alternatename:?data_0209e670@@3HC=_data_0209e670")
#pragma comment(linker, "/alternatename:?data_0209e674@@3PATGXOamAttr@@A=_data_0209e674")
#pragma comment(linker, "/alternatename:?data_0209ea74@@3PATGXOamAttr@@A=_data_0209ea74")
#pragma comment(linker, "/alternatename:?data_0209e67c@@3PAHA=_data_0209e67c")
#pragma comment(linker, "/alternatename:?data_0209e694@@3PAHA=_data_0209e694")
