#ifndef NITRO_HW_REGISTERS_H
#define NITRO_HW_REGISTERS_H

#include "types.h"

/*
 * Nintendo DS ARM9 memory-mapped I/O used by the current decomp.
 *
 * Keep these as volatile lvalues or simple address expressions. Some matched
 * functions depend on the exact source expression used to materialize an MMIO
 * address, so higher-level helpers belong beside the functions that need them.
 */

/*
 * Every address below was read out of the cartridge, not looked up: the object
 * file's relocation says which word of a function carries the register address,
 * and the retail word at that offset holds it. See notes/phantom-references.md.
 */

/* 2D display engines */
#define REG_DISPCNT      (*(volatile u32 *)0x04000000)
#define REG_DISPCNT_SUB  (*(volatile u32 *)0x04001000)

/* Display capture control (engine A only). */
#define REG_DISPCAPCNT (*(volatile u32 *)0x04000064)

#define DISPLAY_CONTROL_BG_EXT_PALETTE  (1u << 30)
#define DISPLAY_CONTROL_OBJ_EXT_PALETTE (1u << 31)

/* DISPCNT bits 8-12 enable BG0-BG3 and OBJ. The game keeps each engine's
   enabled set shifted down to bit 0 (gMainScreenLayers for engine A,
   gSubScreenLayers for engine B) and copies it in with `<< 8`, so these are
   the bits of that byte. */
#define DISPLAY_LAYER_BG0 (1u << 0)
#define DISPLAY_LAYER_BG1 (1u << 1)
#define DISPLAY_LAYER_BG2 (1u << 2)
#define DISPLAY_LAYER_BG3 (1u << 3)
#define DISPLAY_LAYER_OBJ (1u << 4)

/* BG control: engine A's BG0CNT..BG3CNT are 0x04000008..0x0400000e, engine B's
   0x04001008..0x0400100e. Bits 0-1 are the priority and bit 6 the mosaic enable. */
#define REG_BG0CNT    (*(volatile u16 *)0x04000008)
#define REG_BG1CNT    (*(volatile u16 *)0x0400000a)
#define REG_BG2CNT    (*(volatile u16 *)0x0400000c)
#define REG_BG3CNT    (*(volatile u16 *)0x0400000e)
#define REG_DB_BG0CNT (*(volatile u16 *)0x04001008)
#define REG_DB_BG1CNT (*(volatile u16 *)0x0400100a)
#define REG_DB_BG2CNT (*(volatile u16 *)0x0400100c)
#define REG_DB_BG3CNT (*(volatile u16 *)0x0400100e)

#define BG_CONTROL_MOSAIC (1u << 6)

/* Colour special effects (alpha blending and brightness), one per engine. */
#define REG_BLDCNT    (*(volatile u16 *)0x04000050)
#define REG_DB_BLDCNT (*(volatile u16 *)0x04001050)

/* DISPSTAT bit 1 is the HBlank flag; VCOUNT is the line being drawn. */
#define REG_DISPSTAT (*(volatile u16 *)0x04000004)
#define DISPSTAT_HBLANK (1u << 1)
#define REG_VCOUNT (*(volatile u16 *)0x04000006)

/* The 3D engine's display control, DISP3DCNT (engine A only). */
#define REG_DISP3DCNT (*(volatile u16 *)0x04000060)

/* BG0HOFS is 0x04000010 and BG0VOFS 0x04000012; the ROM sets the pair with one
   32-bit store, so this is typed to match that access rather than split in two. */
#define REG_BG0OFS (*(volatile u32 *)0x04000010)
#define REG_BG1OFS (*(volatile u32 *)0x04000014)
#define REG_BG2OFS (*(volatile u32 *)0x04000018)
#define REG_BG3OFS (*(volatile u32 *)0x0400001c)
#define REG_DB_BG0OFS (*(volatile u32 *)0x04001010)
#define REG_DB_BG1OFS (*(volatile u32 *)0x04001014)
#define REG_DB_BG2OFS (*(volatile u32 *)0x04001018)
#define REG_DB_BG3OFS (*(volatile u32 *)0x0400101c)

/* The BG2 and BG3 affine parameters' first word, PA. G2x_SetBGyAffine walks
   PA/PB/PC/PD from the address it is handed. */
#define REG_BG2PA    (*(volatile u16 *)0x04000020)
#define REG_BG3PA    (*(volatile u16 *)0x04000030)
#define REG_DB_BG2PA (*(volatile u16 *)0x04001020)
#define REG_DB_BG3PA (*(volatile u16 *)0x04001030)

/* Windows: WIN0H/WIN1H are the x ranges, WIN0V/WIN1V the y ranges, WININ and
   WINOUT the layers shown inside and outside them. */
#define REG_WIN0H     (*(volatile u16 *)0x04000040)
#define REG_WIN1H     (*(volatile u16 *)0x04000042)
#define REG_WIN0V     (*(volatile u16 *)0x04000044)
#define REG_WIN1V     (*(volatile u16 *)0x04000046)
#define REG_WININ     (*(volatile u16 *)0x04000048)
#define REG_WINOUT    (*(volatile u16 *)0x0400004a)
#define REG_DB_WIN0H  (*(volatile u16 *)0x04001040)
#define REG_DB_WIN1H  (*(volatile u16 *)0x04001042)
#define REG_DB_WIN0V  (*(volatile u16 *)0x04001044)
#define REG_DB_WIN1V  (*(volatile u16 *)0x04001046)
#define REG_DB_WININ  (*(volatile u16 *)0x04001048)
#define REG_DB_WINOUT (*(volatile u16 *)0x0400104a)

/* MOSAIC's two bytes, written one at a time: the BG mosaic size, then the OBJ
   mosaic size. */
#define REG_MOSAIC_BG     (*(volatile u8 *)0x0400004c)
#define REG_MOSAIC_OBJ    (*(volatile u8 *)0x0400004d)
#define REG_DB_MOSAIC_BG  (*(volatile u8 *)0x0400104c)
#define REG_DB_MOSAIC_OBJ (*(volatile u8 *)0x0400104d)

/* The geometry command FIFO port: a command word, then its parameter words.
   Packed and immediate-mode senders (nitro/gx/g3.h opcodes) write here. */
#define REG_GXFIFO       (*(volatile u32 *)0x04000400)

/* 3D geometry commands: the material colours, and a light's vector and colour
   (bits 30-31 of each pick the light). */
#define REG_DIF_AMB      (*(volatile u32 *)0x040004c0)
#define REG_SPE_EMI      (*(volatile u32 *)0x040004c4)
#define REG_LIGHT_VECTOR (*(volatile u32 *)0x040004c8)
#define REG_LIGHT_COLOR  (*(volatile u32 *)0x040004cc)

/* 3D geometry commands: matrix stack, polygon setup and the vertex list. The
   texture-parameter pair (0x040004a8, 0x040004ac) is in nitro/gx/g3imm.h. */
#define REG_MTX_MODE     (*(volatile u32 *)0x04000440)
#define REG_MTX_PUSH     (*(volatile u32 *)0x04000444)
#define REG_MTX_POP      (*(volatile u32 *)0x04000448)
#define REG_MTX_STORE    (*(volatile u32 *)0x0400044c)
#define REG_MTX_IDENTITY (*(volatile u32 *)0x04000454)
#define REG_MTX_SCALE    (*(volatile u32 *)0x0400046c)
#define REG_MTX_TRANS    (*(volatile u32 *)0x04000470)
#define REG_COLOR        (*(volatile u32 *)0x04000480)
#define REG_NORMAL       (*(volatile u32 *)0x04000484)
#define REG_TEXCOORD     (*(volatile u32 *)0x04000488)
#define REG_VTX_16       (*(volatile u32 *)0x0400048c)
#define REG_VTX_10       (*(volatile u32 *)0x04000490)
#define REG_VTX_XZ       (*(volatile u32 *)0x04000498)
#define REG_VTX_YZ       (*(volatile u32 *)0x0400049c)
#define REG_POLYGON_ATTR (*(volatile u32 *)0x040004a4)
#define REG_BEGIN_VTXS   (*(volatile u32 *)0x04000500)
#define REG_END_VTXS     (*(volatile u32 *)0x04000504)
#define REG_SWAP_BUFFERS (*(volatile u32 *)0x04000540)
#define REG_VIEWPORT     (*(volatile u32 *)0x04000580)

/* Timer 0. The counter and the control word share an address: reads see the live
   count, writes set the reload value. */
#define REG_TM0CNT_L (*(volatile u16 *)0x04000100)

/* Memory control */
#define REG_EXMEMCNT (*(volatile u16 *)0x04000204)
#define REG_WRAMCNT  (*(volatile u8  *)0x04000247)

/* Hardware square root. SQRTCNT bit 15 is the busy flag; the ROM spins on it
   through a pointer, so the address form is what that loop needs. */
#define REG_SQRTCNT     (*(volatile u16 *)0x040002b0)
#define REG_SQRT_RESULT (*(volatile s32 *)0x040002b4)

#define SQRT_CONTROL_BUSY (1u << 15)

/* Power control: bit 0 is the master enable for the 2D/3D hardware. */
#define REG_POWCNT1 (*(volatile u16 *)0x04000304)

#define POWER_CONTROL_ENABLE (1u << 0)

/* DMA channels: source, destination, and control are three u32 registers each. */
#define REG_DMA_BASE ((volatile u32 *)0x040000b0)
#define REG_DMA_CNT_PTR(channel) \
    (REG_DMA_BASE + ((channel) * 3 + 2))
#define REG_DMA_FILL_ADDR(channel) \
    ((u32)0x040000e0 + ((channel) << 2))

#define DMA_CONTROL_SRC_FIXED (1u << 24)
#define DMA_CONTROL_32_BIT    (1u << 26)
#define DMA_CONTROL_ENABLE    (1u << 31)

/* Interrupt controller. IME is the master enable; NitroSDK's OS_DisableIrq
   and OS_EnableIrq read the previous value and store 0 or 1. */
#define REG_IME (*(volatile u16 *)0x04000208)
#define REG_IE (*(volatile u32 *)0x04000210)
#define REG_IF (*(volatile u32 *)0x04000214)

#define IRQ_GAME_CARD (1u << 19)


/* Host port (port/tools/hostgen.py): inside a hostgen-emitted TU, NTR_MMIO is
   defined and these registers go through the host I/O proxy, so writes that
   trigger hardware (geometry commands, the divider) run their side effect
   even when they arrive through a macro. mwccarm never defines NTR_MMIO. */
#if defined(SM64DS_HOST) && defined(NTR_MMIO)
#undef REG_DISPCNT
#define REG_DISPCNT NTR_MMIO(u32, 0x04000000)
#undef REG_DISPCNT_SUB
#define REG_DISPCNT_SUB NTR_MMIO(u32, 0x04001000)
#undef REG_DISPCAPCNT
#define REG_DISPCAPCNT NTR_MMIO(u32, 0x04000064)
#undef REG_BG0CNT
#define REG_BG0CNT NTR_MMIO(u16, 0x04000008)
#undef REG_BG1CNT
#define REG_BG1CNT NTR_MMIO(u16, 0x0400000a)
#undef REG_BG2CNT
#define REG_BG2CNT NTR_MMIO(u16, 0x0400000c)
#undef REG_BG3CNT
#define REG_BG3CNT NTR_MMIO(u16, 0x0400000e)
#undef REG_DB_BG0CNT
#define REG_DB_BG0CNT NTR_MMIO(u16, 0x04001008)
#undef REG_DB_BG1CNT
#define REG_DB_BG1CNT NTR_MMIO(u16, 0x0400100a)
#undef REG_DB_BG2CNT
#define REG_DB_BG2CNT NTR_MMIO(u16, 0x0400100c)
#undef REG_DB_BG3CNT
#define REG_DB_BG3CNT NTR_MMIO(u16, 0x0400100e)
#undef REG_BLDCNT
#define REG_BLDCNT NTR_MMIO(u16, 0x04000050)
#undef REG_DB_BLDCNT
#define REG_DB_BLDCNT NTR_MMIO(u16, 0x04001050)
#undef REG_DISPSTAT
#define REG_DISPSTAT NTR_MMIO(u16, 0x04000004)
#undef REG_VCOUNT
#define REG_VCOUNT NTR_MMIO(u16, 0x04000006)
#undef REG_DISP3DCNT
#define REG_DISP3DCNT NTR_MMIO(u16, 0x04000060)
#undef REG_BG0OFS
#define REG_BG0OFS NTR_MMIO(u32, 0x04000010)
#undef REG_BG1OFS
#define REG_BG1OFS NTR_MMIO(u32, 0x04000014)
#undef REG_BG2OFS
#define REG_BG2OFS NTR_MMIO(u32, 0x04000018)
#undef REG_BG3OFS
#define REG_BG3OFS NTR_MMIO(u32, 0x0400001c)
#undef REG_DB_BG0OFS
#define REG_DB_BG0OFS NTR_MMIO(u32, 0x04001010)
#undef REG_DB_BG1OFS
#define REG_DB_BG1OFS NTR_MMIO(u32, 0x04001014)
#undef REG_DB_BG2OFS
#define REG_DB_BG2OFS NTR_MMIO(u32, 0x04001018)
#undef REG_DB_BG3OFS
#define REG_DB_BG3OFS NTR_MMIO(u32, 0x0400101c)
#undef REG_BG2PA
#define REG_BG2PA NTR_MMIO(u16, 0x04000020)
#undef REG_BG3PA
#define REG_BG3PA NTR_MMIO(u16, 0x04000030)
#undef REG_DB_BG2PA
#define REG_DB_BG2PA NTR_MMIO(u16, 0x04001020)
#undef REG_DB_BG3PA
#define REG_DB_BG3PA NTR_MMIO(u16, 0x04001030)
#undef REG_WIN0H
#define REG_WIN0H NTR_MMIO(u16, 0x04000040)
#undef REG_WIN1H
#define REG_WIN1H NTR_MMIO(u16, 0x04000042)
#undef REG_WIN0V
#define REG_WIN0V NTR_MMIO(u16, 0x04000044)
#undef REG_WIN1V
#define REG_WIN1V NTR_MMIO(u16, 0x04000046)
#undef REG_WININ
#define REG_WININ NTR_MMIO(u16, 0x04000048)
#undef REG_WINOUT
#define REG_WINOUT NTR_MMIO(u16, 0x0400004a)
#undef REG_DB_WIN0H
#define REG_DB_WIN0H NTR_MMIO(u16, 0x04001040)
#undef REG_DB_WIN1H
#define REG_DB_WIN1H NTR_MMIO(u16, 0x04001042)
#undef REG_DB_WIN0V
#define REG_DB_WIN0V NTR_MMIO(u16, 0x04001044)
#undef REG_DB_WIN1V
#define REG_DB_WIN1V NTR_MMIO(u16, 0x04001046)
#undef REG_DB_WININ
#define REG_DB_WININ NTR_MMIO(u16, 0x04001048)
#undef REG_DB_WINOUT
#define REG_DB_WINOUT NTR_MMIO(u16, 0x0400104a)
#undef REG_MOSAIC_BG
#define REG_MOSAIC_BG NTR_MMIO(u8, 0x0400004c)
#undef REG_MOSAIC_OBJ
#define REG_MOSAIC_OBJ NTR_MMIO(u8, 0x0400004d)
#undef REG_DB_MOSAIC_BG
#define REG_DB_MOSAIC_BG NTR_MMIO(u8, 0x0400104c)
#undef REG_DB_MOSAIC_OBJ
#define REG_DB_MOSAIC_OBJ NTR_MMIO(u8, 0x0400104d)
#undef REG_GXFIFO
#define REG_GXFIFO NTR_MMIO(u32, 0x04000400)
#undef REG_DIF_AMB
#define REG_DIF_AMB NTR_MMIO(u32, 0x040004c0)
#undef REG_SPE_EMI
#define REG_SPE_EMI NTR_MMIO(u32, 0x040004c4)
#undef REG_LIGHT_VECTOR
#define REG_LIGHT_VECTOR NTR_MMIO(u32, 0x040004c8)
#undef REG_LIGHT_COLOR
#define REG_LIGHT_COLOR NTR_MMIO(u32, 0x040004cc)
#undef REG_MTX_MODE
#define REG_MTX_MODE NTR_MMIO(u32, 0x04000440)
#undef REG_MTX_PUSH
#define REG_MTX_PUSH NTR_MMIO(u32, 0x04000444)
#undef REG_MTX_POP
#define REG_MTX_POP NTR_MMIO(u32, 0x04000448)
#undef REG_MTX_STORE
#define REG_MTX_STORE NTR_MMIO(u32, 0x0400044c)
#undef REG_MTX_IDENTITY
#define REG_MTX_IDENTITY NTR_MMIO(u32, 0x04000454)
#undef REG_MTX_SCALE
#define REG_MTX_SCALE NTR_MMIO(u32, 0x0400046c)
#undef REG_MTX_TRANS
#define REG_MTX_TRANS NTR_MMIO(u32, 0x04000470)
#undef REG_COLOR
#define REG_COLOR NTR_MMIO(u32, 0x04000480)
#undef REG_NORMAL
#define REG_NORMAL NTR_MMIO(u32, 0x04000484)
#undef REG_TEXCOORD
#define REG_TEXCOORD NTR_MMIO(u32, 0x04000488)
#undef REG_VTX_16
#define REG_VTX_16 NTR_MMIO(u32, 0x0400048c)
#undef REG_VTX_10
#define REG_VTX_10 NTR_MMIO(u32, 0x04000490)
#undef REG_VTX_XZ
#define REG_VTX_XZ NTR_MMIO(u32, 0x04000498)
#undef REG_VTX_YZ
#define REG_VTX_YZ NTR_MMIO(u32, 0x0400049c)
#undef REG_POLYGON_ATTR
#define REG_POLYGON_ATTR NTR_MMIO(u32, 0x040004a4)
#undef REG_BEGIN_VTXS
#define REG_BEGIN_VTXS NTR_MMIO(u32, 0x04000500)
#undef REG_END_VTXS
#define REG_END_VTXS NTR_MMIO(u32, 0x04000504)
#undef REG_SWAP_BUFFERS
#define REG_SWAP_BUFFERS NTR_MMIO(u32, 0x04000540)
#undef REG_VIEWPORT
#define REG_VIEWPORT NTR_MMIO(u32, 0x04000580)
#undef REG_TM0CNT_L
#define REG_TM0CNT_L NTR_MMIO(u16, 0x04000100)
#undef REG_EXMEMCNT
#define REG_EXMEMCNT NTR_MMIO(u16, 0x04000204)
#undef REG_WRAMCNT
#define REG_WRAMCNT NTR_MMIO(u8, 0x04000247)
#undef REG_SQRTCNT
#define REG_SQRTCNT NTR_MMIO(u16, 0x040002b0)
#undef REG_SQRT_RESULT
#define REG_SQRT_RESULT NTR_MMIO(s32, 0x040002b4)
#undef REG_POWCNT1
#define REG_POWCNT1 NTR_MMIO(u16, 0x04000304)
#undef REG_IME
#define REG_IME NTR_MMIO(u16, 0x04000208)
#undef REG_IE
#define REG_IE NTR_MMIO(u32, 0x04000210)
#undef REG_IF
#define REG_IF NTR_MMIO(u32, 0x04000214)
#endif

#endif /* NITRO_HW_REGISTERS_H */
