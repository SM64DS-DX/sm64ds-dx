// The host I/O bus: a real memory window at the DS I/O addresses, plus side-effect
// dispatch for the registers whose writes do something.
//
// Register semantics here are from GBATEK. No SDK source is reproduced.

#include "ntr/mmio.h"

#include "ntr/gx.h"

#include <cstring>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace ntr {
namespace {

uint8_t *g_io = nullptr;

inline uint8_t *slot(uint32_t addr) { return g_io + (addr - IO_BASE); }

// (by size: a copy of a size not known when it is built is a call, for every register the game touches)
inline uint64_t raw_read(uint32_t addr, unsigned width) {
    const uint8_t *const at = slot(addr);
    switch (width) {
        case 4: { uint32_t v; std::memcpy(&v, at, 4); return v; }
        case 2: { uint16_t v; std::memcpy(&v, at, 2); return v; }
        case 1: return *at;
        default: { uint64_t v; std::memcpy(&v, at, 8); return v; }
    }
}

inline void raw_write(uint32_t addr, uint64_t value, unsigned width) {
    uint8_t *const at = slot(addr);
    switch (width) {
        case 4: { const uint32_t v = static_cast<uint32_t>(value); std::memcpy(at, &v, 4); break; }
        case 2: { const uint16_t v = static_cast<uint16_t>(value); std::memcpy(at, &v, 2); break; }
        case 1: *at = static_cast<uint8_t>(value); break;
        default: std::memcpy(at, &value, 8); break;
    }
}

// --- CP: divider and square root -----------------------------------------------
// GBATEK: 0x4000280 DIVCNT, 0x4000290 NUMER(64), 0x4000298 DENOM(64),
//         0x40002A0 RESULT(64), 0x40002A8 REMAINDER(64),
//         0x40002B0 SQRTCNT, 0x40002B4 SQRT_RESULT(32), 0x40002B8 SQRT_PARAM(64).
// The busy bit (0x8000) is never set: the host computes synchronously, so any
// `while (DIVCNT & 0x8000);` spin-wait falls straight through.

constexpr uint32_t DIVCNT = 0x4000280, DIV_NUMER = 0x4000290, DIV_DENOM = 0x4000298;
constexpr uint32_t DIV_RESULT = 0x40002A0, DIV_REM = 0x40002A8;
constexpr uint32_t SQRTCNT = 0x40002B0, SQRT_RESULT = 0x40002B4, SQRT_PARAM = 0x40002B8;

void run_divide() {
    const uint16_t mode = static_cast<uint16_t>(raw_read(DIVCNT, 2)) & 3;
    const int64_t numer = static_cast<int64_t>(raw_read(DIV_NUMER, 8));
    const int64_t denom = static_cast<int64_t>(raw_read(DIV_DENOM, 8));

    int64_t n = numer, d = denom;
    if (mode == 0) {                       // 32 / 32
        n = static_cast<int32_t>(numer);
        d = static_cast<int32_t>(denom);
    } else if (mode == 1) {                // 64 / 32
        d = static_cast<int32_t>(denom);
    }

    int64_t quot, rem;
    if (d == 0) {
        // GBATEK: division by zero leaves remainder = numerator and a sign-based
        // quotient. Mirror that rather than trapping.
        rem = n;
        quot = (n < 0) ? 1 : -1;
        if (mode == 0) quot = (n < 0) ? 1 : -1;
    } else if (mode == 0 && d != -1) {     // (a 32-bit division: several times quicker than a 64-bit one)
        quot = static_cast<int32_t>(n) / static_cast<int32_t>(d);
        rem = static_cast<int32_t>(n) % static_cast<int32_t>(d);
    } else {
        quot = n / d;
        rem = n % d;
    }
    raw_write(DIV_RESULT, static_cast<uint64_t>(quot), 8);
    raw_write(DIV_REM, static_cast<uint64_t>(rem), 8);
}

uint32_t isqrt64(uint64_t v) {
    // Integer floor(sqrt(v)), as the DS unit's result: the double's root is at most one off it
    uint64_t r = static_cast<uint64_t>(__builtin_sqrt(static_cast<double>(v)));
    if (r > 0xFFFFFFFFull) r = 0xFFFFFFFFull;
    if (r * r > v) --r;
    else if (r < 0xFFFFFFFFull && (r + 1) * (r + 1) <= v) ++r;
    return static_cast<uint32_t>(r);
}

void run_sqrt() {
    const uint16_t mode = static_cast<uint16_t>(raw_read(SQRTCNT, 2)) & 1;
    uint64_t param = raw_read(SQRT_PARAM, 8);
    if (mode == 0) param &= 0xFFFFFFFFull;      // 32-bit mode
    raw_write(SQRT_RESULT, isqrt64(param), 4);
}

}  // namespace

namespace {

// Reserve one DS region at its real address. Fixed low bases keep (u32)&x exact.
void *map_fixed(uintptr_t base, size_t size) {
#if defined(__wasm__)
    // wasm32: the DS regions are plain linear memory. port/cmake/wasm32-wasi.cmake
    // puts the stack below 0x02000000 and data + heap above 0x08000000, so
    // nothing else ever lives here; just make sure the pages exist.
    const size_t page = 65536;
    const size_t need = (base + size + page - 1) / page;
    const size_t have = __builtin_wasm_memory_size(0);
    if (need > have && __builtin_wasm_memory_grow(0, need - have) == (size_t)-1)
        return nullptr;
    void *p = reinterpret_cast<void *>(base);
#elif defined(_WIN32)
    void *p = VirtualAlloc(reinterpret_cast<void *>(base), size,
                           MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void *p = mmap(reinterpret_cast<void *>(base), size, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) p = nullptr;
#endif
    if (p) std::memset(p, 0, size);
    return p;
}

}  // namespace

// ---- the four hardware timers (TM0..TM3 at 0x04000100 + 4n) ----------------
// On hardware, writing TMxCNT_L sets the RELOAD value while reading it returns
// the live count, so a plain memory window cannot model them; they live here.
// The SDK counts its tick on TM0 (OS_GetTick) and arms alarms on TM1.
// timers_advance runs them forward by a span of CPU cycles.
struct Timer { uint16_t reload, control; uint32_t count; uint64_t frac; };
Timer g_tm[4];

bool timer_reg(uint32_t addr, int *n, bool *hi) {
    if (addr < 0x04000100u || addr >= 0x04000110u) return false;
    *n = (int)((addr - 0x04000100u) / 4);
    *hi = (addr & 2) != 0;
    return true;
}

void timer_write(int n, bool hi, uint16_t v) {
    Timer &t = g_tm[n];
    if (!hi) { t.reload = v; return; }
    const bool was = t.control & 0x80;
    t.control = v;
    if (!was && (v & 0x80)) { t.count = t.reload; t.frac = 0; }
}

// ---- the PXI FIFO (the ARM9's link to the ARM7) ------------------------------
// FIFO_CNT 0x04000184, SEND 0x04000188, RECV 0x04100000. There is no ARM7: the
// embedder registers a stand-in that receives every sent word and answers
// through pxi_reply. A reply raises the receive-not-empty IRQ (bit 18) through
// the embedder's raiser when FIFO_CNT enables it.
void (*g_pxi_handler)(uint32_t) = nullptr;
void (*g_irq_raiser)(uint32_t) = nullptr;
uint32_t g_pxi_queue[64];
unsigned g_pxi_head, g_pxi_count;
uint16_t g_pxi_cnt;                 // the control bits the ARM9 wrote
uint32_t g_pxi_last;

uint16_t pxi_status() {
    uint16_t v = g_pxi_cnt & (0x0404u | 0x8000u | 0x4000u);   // irq enables, enable, error
    v |= 0x0001;                                               // send FIFO empty
    if (g_pxi_count == 0) v |= 0x0100;                        // recv FIFO empty
    if (g_pxi_count >= 16) v |= 0x0200;                       // recv FIFO full
    return v;
}

bool io_init() {
    if (g_io) return true;
    struct { uintptr_t base; size_t size; } regions[] = {
        {MAIN_BASE, MAIN_SIZE}, {IO_BASE, IO_SIZE}, {PLTT_BASE, PLTT_SIZE},
        {VRAM_BASE, VRAM_SIZE}, {OAM_BASE, OAM_SIZE},
    };
    void *io = nullptr;
    for (const auto &r : regions) {
        void *p = map_fixed(r.base, r.size);
        // Main RAM is only needed by the ROM-image fs backend; in the port
        // build the game's globals are host-linked symbols and file images
        // live on the game heap, so a lost race for 0x02000000 (the host
        // allocator can land anything there first) is not fatal.
        if (!p && r.base != MAIN_BASE) return false;
        if (r.base == IO_BASE) io = p;
    }
    g_io = static_cast<uint8_t *>(io);
    // Reset state: the geometry FIFO starts empty. GXSTAT bit 26 (empty) and
    // bit 25 (less than half full) are set on hardware at boot; the game's
    // display-list pump spin-waits on bit 25 before touching the FIFO, so the
    // latch must come up idle or the wait never falls through.
    raw_write(0x04000600u, 0x06000000u, 4);
    return true;
}

uint64_t io_read(uint32_t addr, unsigned width) {
    if (!g_io && !io_init()) return 0;
    if (addr >= 0x04000240u && addr < 0x04000600u) return raw_read(addr, width);   // (the divider, the square root, VRAM's banks: as they lie)
    int n;
    bool hi;
    // PXI_SYNC (0x04000180): bits 0-3 are the ARM7's output. There is no ARM7;
    // its stand-in answers the ARM9's output (bits 8-11) plus one, which walks
    // PXI_InitFifo's handshake through its count and back to 0.
    if (addr == 0x04000180u) {
        const uint32_t v = static_cast<uint32_t>(raw_read(addr, 2));
        return (v & ~0xFu) | ((((v >> 8) & 0xF) + 1) & 0xF);
    }
    if (addr == 0x04000184u) return pxi_status();
    // GXSTAT: the FIFO-state bits are read-only status. The host executes
    // geometry commands as they are written, so the FIFO is always empty and
    // under half (bits 26, 25) and never busy (bit 27), whatever the game
    // wrote there; only the IRQ condition (30-31) and the rest are stored.
    if (addr == 0x04000600u && width >= 4) {
        const uint32_t v = static_cast<uint32_t>(raw_read(addr, 4));
        return (v & ~0x0F000000u) | 0x06000000u;
    }
    if (addr == 0x04000602u) {                        // its upper half alone
        const uint32_t v = static_cast<uint32_t>(raw_read(addr, 2));
        return (v & ~0x0F00u) | 0x0600u;
    }
    if (addr == 0x04100000u) {
        if (g_pxi_count == 0) { g_pxi_cnt |= 0x4000; return g_pxi_last; }   // empty read: error
        g_pxi_last = g_pxi_queue[g_pxi_head];
        g_pxi_head = (g_pxi_head + 1) % 64;
        --g_pxi_count;
        return g_pxi_last;
    }
    if (timer_reg(addr, &n, &hi)) {
        const uint32_t lo = g_tm[n].count & 0xFFFF, h = g_tm[n].control;
        if (width >= 4 && !hi) return lo | (h << 16);
        return hi ? h : lo;
    }
    return raw_read(addr, width);
}

void io_write(uint32_t addr, uint64_t value, unsigned width) {
    if (!g_io && !io_init()) return;
    raw_write(addr, value, width);
    // Geometry: 0x4000400 is the packed FIFO, 0x4000440.. are the command ports.
    // These execute on write and leave nothing readable behind, so unlike every
    // other block they cannot be served by the memory window alone.
    if (addr >= 0x04000400u && addr <= 0x040005FFu) {
        if (addr == 0x04000400u) gx_write_fifo(static_cast<uint32_t>(value));
        else if (addr >= 0x04000440u) gx_write_port(addr, static_cast<uint32_t>(value));
        return;
    }
    // VRAMCNT_A..D: a texture bank being remapped (to LCDC for an upload,
    // back to texture slots after) means texture VRAM may change
    if (addr + width > 0x04000240u && addr < 0x0400024Au) {
        vram_cnt_write(addr, value, width);
        gx_invalidate_textures();
    }
    if (addr == 0x04000184u) {
        g_pxi_cnt = static_cast<uint16_t>(value);
        if (value & 0x4000) g_pxi_cnt &= ~0x4000;   // writing 1 clears the error
        return;
    }
    if (addr == 0x04000188u) {
        if (g_pxi_handler) g_pxi_handler(static_cast<uint32_t>(value));
        return;
    }
    int n;
    bool hi;
    if (timer_reg(addr, &n, &hi)) {
        if (width >= 4 && !hi) {                   // a word store: reload, then control
            timer_write(n, false, (uint16_t)value);
            timer_write(n, true, (uint16_t)(value >> 16));
        } else {
            timer_write(n, hi, (uint16_t)value);
        }
        return;
    }

    // Writing the low half of the operand is what starts the unit on hardware.
    // Any write to the control word or any part of an operand (their upper
    // words included) restarts the unit on hardware.
    if (addr < DIV_DENOM + 8 && addr + width > DIVCNT && !(addr >= DIVCNT + 2 && addr + width <= DIV_NUMER)) run_divide();
    else if (addr < SQRT_PARAM + 8 && addr + width > SQRTCNT && !(addr >= SQRT_RESULT && addr + width <= SQRT_PARAM)) run_sqrt();
}

// Run every enabled timer forward by `cycles` CPU cycles (33.513982 MHz).
// Returns the IRQ bits (OS_IE_TIMER0 << n, i.e. 0x8 << n) of the timers that
// overflowed with their IRQ enabled. Cascade mode (bit 2) counts the lower
// timer's overflows instead.
uint32_t timers_advance(uint64_t cycles) {
    static const unsigned shift[4] = {0, 6, 8, 10};       // prescaler 1, 64, 256, 1024
    uint32_t irq = 0, overflows_below = 0;
    for (int n = 0; n < 4; ++n) {
        Timer &t = g_tm[n];
        uint32_t ovf = 0;
        if (t.control & 0x80) {
            uint64_t ticks;
            if (n > 0 && (t.control & 0x4)) {
                ticks = overflows_below;
            } else {
                const uint64_t total = t.frac + cycles;
                ticks = total >> shift[t.control & 3];
                t.frac = total & ((1ull << shift[t.control & 3]) - 1);
            }
            uint64_t c = (uint64_t)t.count + ticks;
            while (c >= 0x10000) {
                c = c - 0x10000 + t.reload;
                ++ovf;
            }
            t.count = (uint32_t)c;
            if (ovf && (t.control & 0x40)) irq |= 0x8u << n;
        }
        overflows_below = ovf;
    }
    return irq;
}

void pxi_set_handler(void (*handler)(uint32_t word)) { g_pxi_handler = handler; }
void set_irq_raiser(void (*raise)(uint32_t bits)) { g_irq_raiser = raise; }

void pxi_reply(uint32_t word) {
    if (g_pxi_count < 64) {
        g_pxi_queue[(g_pxi_head + g_pxi_count) % 64] = word;
        ++g_pxi_count;
    }
    if ((g_pxi_cnt & 0x0400) && g_irq_raiser) g_irq_raiser(0x40000);
}

}  // namespace ntr
