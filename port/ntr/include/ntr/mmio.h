// Host-side DS memory-mapped I/O.
//
// Two mechanisms, deliberately:
//
//   1. Real memory is mapped at the DS I/O addresses (see port/io.cpp). Any access
//      pattern the transform does not rewrite -- a pointer bound to a register and
//      dereferenced later, a struct overlay, DMA -- still lands somewhere valid and
//      latches correctly. Most DS registers really are just latches.
//
//   2. Registers whose *write* triggers hardware behaviour (the divider starting a
//      division, the geometry FIFO consuming a command) are routed through this
//      proxy by tools/hostgen.py, so the side effect actually happens.
//
// Mechanism 1 keeps the port from crashing on the long tail; mechanism 2 is what
// makes it correct. See notes/assessment.md section 2a.

#ifndef NTR_MMIO_H
#define NTR_MMIO_H

#include <stdint.h>

namespace ntr {

// DS regions, mapped at their real addresses on the host. All below 2GB so that
// truncating 32-bit round-trips -- `int base = (int)&file`, which the BMD/BCA/KCL
// loaders do in place -- stay exact.
constexpr uintptr_t MAIN_BASE = 0x02000000u, MAIN_SIZE = 0x00400000u;  // main RAM
constexpr uintptr_t IO_BASE   = 0x04000000u, IO_SIZE   = 0x00002000u;  // 2D/3D/system
constexpr uintptr_t PLTT_BASE = 0x05000000u, PLTT_SIZE = 0x00000800u;  // palettes
constexpr uintptr_t VRAM_BASE = 0x06000000u, VRAM_SIZE = 0x00900000u;  // all banks
constexpr uintptr_t OAM_BASE  = 0x07000000u, OAM_SIZE  = 0x00001000u;  // sprites (+ the port's second 128)
// The port's sprites past the DS's 128 a screen (the Snowball's trees flashing on and off with
// its kept high score -- the game turned its last sprites away): entries 128-255 of each engine after the hardware's
// OAM, 0x07000800 the main engine's, 0x07000C00 the sub's (OAM::Load fills them, hidden past the frame's count; their
// turned sprites' matrices stay in the first 128, as the game puts them). A DS never shows them; nothing else lives here.
constexpr uintptr_t OAM_MORE = 0x07000800u;
constexpr int OAM_N = 256;   // (entries a screen, the port's)
// the address of OAM entry n (0-255) of engine e (0 main, 1 sub)
constexpr uint32_t oam_entry(int e, int n) {
    return n < 128 ? static_cast<uint32_t>(OAM_BASE) + static_cast<uint32_t>(e) * 0x400u + static_cast<uint32_t>(n) * 8u
                   : static_cast<uint32_t>(OAM_MORE) + static_cast<uint32_t>(e) * 0x400u + static_cast<uint32_t>(n - 128) * 8u;
}

// Bring every region up. Idempotent; false if any fixed mapping failed.
bool io_init();

// Host pointer to a DS address. Valid only inside a mapped region.
inline void *host_ptr(uint32_t addr) { return reinterpret_cast<void *>(addr); }

uint64_t io_read(uint32_t addr, unsigned width);
// Run the hardware timers forward by `cycles` CPU cycles; returns the IRQ
// bits (0x8 << n) of those that overflowed with their IRQ enabled.
uint32_t timers_advance(uint64_t cycles);
// The PXI FIFO's far end. `handler` receives every word the ARM9 sends;
// pxi_reply queues a word for the ARM9 and raises its receive IRQ through
// the raiser (which the embedder supplies: it owns IF and the dispatch).
void pxi_set_handler(void (*handler)(uint32_t word));
void pxi_reply(uint32_t word);
void set_irq_raiser(void (*raise)(uint32_t bits));
// VRAM bank mapping (port/ntr/vram.cpp): VRAMCNT writes, and the 3D engine's
// view of texture and texture-palette slots through whichever banks are
// mapped to them (null and *len = 0 when none is).
void vram_cnt_write(uint32_t addr, uint64_t value, unsigned width);
const uint8_t *vram_tex(uint32_t off, int32_t *len);
const uint8_t *vram_pltt(uint32_t off, int32_t *len);
void vram_dump();
const uint8_t *vram_bg_ext_pltt(int engine, int slot);
const uint8_t *vram_obj_ext_pltt(int engine);
const uint8_t *vram_bank(int index);
uint8_t *vram_capture_target(int bank);   // null unless the bank is mapped to LCDC
void     io_write(uint32_t addr, uint64_t value, unsigned width);

// Proxy standing in for `*(volatile T *)addr`. Reads and writes are dispatched so
// that write-triggered registers run their side effect.
template <class T>
struct Reg {
    uint32_t addr;
    explicit Reg(uint32_t a) : addr(a) {}

    operator T() const { return static_cast<T>(io_read(addr, sizeof(T))); }

    // Non-const on purpose: these are called on temporaries produced by the macro.
    Reg &operator=(T v) { io_write(addr, static_cast<uint64_t>(v), sizeof(T)); return *this; }
    Reg &operator|=(T v) { return *this = static_cast<T>(static_cast<T>(*this) | v); }
    Reg &operator&=(T v) { return *this = static_cast<T>(static_cast<T>(*this) & v); }
    Reg &operator^=(T v) { return *this = static_cast<T>(static_cast<T>(*this) ^ v); }
    // `&REG_GXFIFO` (G3_LoadMtx43 hands the FIFO's address to GX_SendFifo48B):
    // the register's real address, which the host primitives recognise.
    volatile T *operator&() const { return reinterpret_cast<volatile T *>(static_cast<uintptr_t>(addr)); }
};

// A pointer bound to a register and dereferenced later:
//     volatile int *p;  p = (volatile int *)0x400046c;  *p = x;
// hostgen retypes `p` to RegPtr<int> so `*p = x` still reaches io_write. Only
// the shapes the decomp uses are provided: assign, deref, and pointer steps.
template <class T>
struct RegPtr {
    uint32_t addr = 0;
    RegPtr() = default;
    explicit RegPtr(uint32_t a) : addr(a) {}
    // `p = &REG_X;` -- Reg::operator& hands back the register's address
    RegPtr &operator=(volatile T *p) { addr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p)); return *this; }
    Reg<T> operator*() const { return Reg<T>(addr); }
    Reg<T> operator[](int i) const { return Reg<T>(addr + i * (uint32_t)sizeof(T)); }
    RegPtr &operator++() { addr += sizeof(T); return *this; }
    RegPtr operator++(int) { RegPtr r = *this; addr += sizeof(T); return r; }
};

}  // namespace ntr

// What tools/hostgen.py rewrites `*(volatile T *)0xADDR` into.
#define NTR_MMIO(T, A) (::ntr::Reg<T>((A)))

#endif  // NTR_MMIO_H
