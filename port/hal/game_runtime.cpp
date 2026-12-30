// The whole game's hand-written ARM primitives, as host C.
//
// 79 src/ TUs are assembly in the original (hostgen's asm-shims.txt): the
// toolchain's soft-float and integer-division runtime, NitroSDK matrix and
// memory primitives, BIOS (SVC) calls, CPU-mode and CP15 control. None can
// compile for a host, so each callable entry the game reaches is written here
// from the semantics its src/ TU documents. Signatures are the ones the game's
// own callers use (port/tools/wasm_sigs.py), because wasm traps on a mismatch.
//
// Threads, interrupts, timers and alarms -- the primitives with control-flow
// consequences -- are port/game/game_rt.cpp.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ntr/rt.h"

namespace {
inline float f_of(int32_t b) { float f; std::memcpy(&f, &b, 4); return f; }
inline int32_t b_of(float f) { int32_t b; std::memcpy(&b, &f, 4); return b; }
}  // namespace

extern "C" {

// ---- soft-float (ITCM 0x01ff8000..0x01ffab00) -------------------------------
// Single-precision values travel as their IEEE-754 bits in an int.

// _ffix (0x01ffa344): float -> signed 32-bit, truncating; out of range
// saturates, NaN gives 0 (the runtime raises the invalid flag there).
int32_t func_01ffa344(int32_t bits) {
    const float f = f_of(bits);
    if (std::isnan(f)) return 0;
    if (f >= 2147483648.0f) return INT32_MAX;
    if (f <= -2147483648.0f) return INT32_MIN;
    return (int32_t)f;
}
// _fflt (0x01ffa4bc): signed 32-bit -> float
int32_t func_01ffa4bc(int32_t a) { return b_of((float)a); }
// _fadd (0x01ff9378) and _fsub (0x01ffa594)
int32_t func_01ff9378(int32_t a, int32_t b) { return b_of(f_of(a) + f_of(b)); }
int32_t func_01ffa594(int32_t a, int32_t b) { return b_of(f_of(a) - f_of(b)); }
// The compare block (src/unnamed/arm9/01ff/func_01ff97d8.c): two of its
// predicate entries, read off the transcribed asm -- `movlt r0,#1` at
// 0x01ff98f4, `movgt r0,#1` at 0x01ff99a4. A NaN operand returns 0.
int32_t func_01ff98f4(int32_t a, int32_t b) { return f_of(a) < f_of(b); }
int32_t func_01ff99a4(int32_t a, int32_t b) { return f_of(a) > f_of(b); }
// double less-than (0x01ff9e2c; float2str's caller declares it on doubles)
int32_t func_01ff9e2c(double a, double b) { return a < b; }
// _dmul (0x01ff8708)
double func_01ff8708(double a, double b) { return a * b; }
// _ll_sdiv (0x01ffaa34): its one caller keeps the low word of the quotient
int32_t func_01ffaa34(int64_t a, int64_t b) { return b ? (int32_t)(a / b) : 0; }

// ARM EABI integer division, reached by name from mwccarm-era sources
int __aeabi_idiv(int a, int b) { return b ? a / b : 0; }
unsigned __aeabi_uidiv(unsigned a, unsigned b) { return b ? a / b : 0; }

// ---- NitroSDK matrices (fx12, row-vector) -----------------------------------
void MTX_Identity33_(int32_t *m) {
    std::memset(m, 0, 9 * 4);
    m[0] = m[4] = m[8] = 0x1000;
}
void MTX_Identity44_(int32_t *m) {
    std::memset(m, 0, 16 * 4);
    m[0] = m[5] = m[10] = m[15] = 0x1000;
}
void MTX_RotX43_(int32_t *m, int32_t s, int32_t c) {
    m[0] = 0x1000; m[1] = 0;  m[2] = 0;
    m[3] = 0;      m[4] = c;  m[5] = s;
    m[6] = 0;      m[7] = -s; m[8] = c;
    m[9] = m[10] = m[11] = 0;
}
void MTX_RotY43_(int32_t *m, int32_t s, int32_t c) {
    m[0] = c; m[1] = 0;      m[2] = -s;
    m[3] = 0; m[4] = 0x1000; m[5] = 0;
    m[6] = s; m[7] = 0;      m[8] = c;
    m[9] = m[10] = m[11] = 0;
}
void MTX_RotZ43_(int32_t *m, int32_t s, int32_t c) {
    m[0] = c;  m[1] = s; m[2] = 0;
    m[3] = -s; m[4] = c; m[5] = 0;
    m[6] = 0;  m[7] = 0; m[8] = 0x1000;
    m[9] = m[10] = m[11] = 0;
}
void MTX_RotY33_(int32_t *m, int32_t s, int32_t c) {
    m[0] = c; m[1] = 0;      m[2] = -s;
    m[3] = 0; m[4] = 0x1000; m[5] = 0;
    m[6] = s; m[7] = 0;      m[8] = c;
}
void MTX_RotZ33_(int32_t *m, int32_t s, int32_t c) {
    m[0] = c;  m[1] = s; m[2] = 0;
    m[3] = -s; m[4] = c; m[5] = 0;
    m[6] = 0;  m[7] = 0; m[8] = 0x1000;
}

// ---- NitroSDK memory primitives (MI_Memory) ---------------------------------
// Forward copies, as the SDK's loops (overlap replicates rather than moves).
void MI_CpuCopy8(const void *src, void *dst, uint32_t size) {
    const volatile uint8_t *s = (const volatile uint8_t *)src;
    volatile uint8_t *d = (volatile uint8_t *)dst;
    for (uint32_t i = 0; i < size; ++i) d[i] = s[i];
}
void MI_CpuFill8(void *dst, uint32_t value, uint32_t size) { std::memset(dst, (int)(value & 0xFF), size); }
void MIi_CpuCopy16(const void *src, void *dst, uint32_t size) {
    const volatile uint16_t *s = (const volatile uint16_t *)src;
    volatile uint16_t *d = (volatile uint16_t *)dst;
    for (uint32_t i = 0; i < size / 2; ++i) d[i] = s[i];
}
void MIi_CpuClear16(uint32_t value, void *dst, uint32_t size) {
    uint16_t *d = (uint16_t *)dst;
    for (uint32_t i = 0; i < size / 2; ++i) d[i] = (uint16_t)value;
}
void MIi_CpuClearFast(uint32_t value, void *dst, uint32_t size) {
    uint32_t *d = (uint32_t *)dst;
    for (uint32_t i = 0; i < size / 4; ++i) d[i] = value;
}
void MI_Copy32B(const void *src, void *dst) { std::memcpy(dst, src, 32); }
void MI_Copy48B(const void *src, void *dst) { std::memcpy(dst, src, 48); }

// MIi_UncompressBackward: the overlay loader's in-place backward-LZ inflate.
// Every overlay's code and data are linked into the host module already
// (see game_rt.cpp's overlay notes), so there is nothing to inflate.
void MIi_UncompressBackward(void *) {}

// ---- BIOS, CPU modes, CP15 --------------------------------------------------
void SVC_WaitByLoop(int32_t) {}                           // a busy-wait
uint32_t func_0206dab4(uint32_t value, uint32_t *lock) {  // `swp r0, r0, [r1]`
    const uint32_t old = *lock;
    *lock = value;
    return old;
}
// IRQ::SetFIQState's two entries (cstd4 / func_0206d9cc): FIQ disable/enable,
// returning the previous state. The host has no FIQ.
int32_t func_0206d9cc(void) { return 0; }
int32_t func_0206da18(void) { return 0; }
// ... and the C++ entry points into those blocks: the FIQ has no host
// meaning; the IRQ state is the CPSR I-bit (on = interrupts enabled).
int32_t _ZN3IRQ11SetFIQStateEb(int32_t) { return 0; }
int32_t _ZN3IRQ11SetIRQStateEb(int32_t on) {
    const uint32_t prev = on ? ntr::rt_irq_enable() : ntr::rt_irq_disable();
    return prev ? 0 : 1;
}

void _ZN4CP1514MPUDataRegion7Ej(uint32_t) {}
uint32_t _ZN4CP1517MPUGetDataRegion7Ev(void) { return 0; }
void OS_SetProtectionRegion1(uint32_t) {}
void OS_EnableDTCM(void) {}
uint32_t OS_GetDTCMAddress(void) { return 0x027E0000; }  // the DS's DTCM base
uint32_t OS_GetProcMode(void);                            // game_rt.cpp (IRQ vs SYS)

// The C++ exception runtime's landing-pad entry: the host build compiles
// without exceptions, so reaching it means a throw the host cannot take.
void func_02071790(void *, void *, int32_t) {
    std::fprintf(stderr, "FATAL: C++ exception landing pad reached (func_02071790)\n");
    __builtin_trap();
}
void _ZN4cstd14__builtin_trapEv(void) { __builtin_trap(); }

// The semihosting console (MSL's __read/__write_console)
void sys_writec(int32_t c) { std::fputc(c, stderr); }
int32_t sys_readc(void) { return -1; }
void sys_exit(void) { std::exit(0); }

// Linker-defined symbols the sources take the address of, declared as
// functions there (src/engine/os/OS_Arena.cpp, func_02071844.c). Their
// "address" is meaningless on the host; OS_InitThread's stack bookkeeping and
// the exception index read them, and the host uses neither for real.
void ARM9_INIT_START(void) {}

// MI_SwapWord (mi_swap.c): `swp` -- store setData, return the old word.
uint32_t MI_SwapWord(uint32_t setData, volatile uint32_t *destp) {
    const uint32_t old = *destp;
    *destp = setData;
    return old;
}
// IRQ3.cpp's IRQ+FIQ masking: the host has no FIQ, so it is the IRQ mask.
uint32_t OS_DisableInterrupts_IrqAndFiq(void) { return ntr::rt_irq_disable(); }
uint32_t OS_RestoreInterrupts_IrqAndFiq(uint32_t prev) { return ntr::rt_irq_restore(prev); }

// CARDi_TryReadCardDma.cpp takes `&func_01ff8000` (the ITCM's _dadd) as an
// address bound for "this buffer is in ITCM". Host buffers never are; any
// address above them keeps that test false.
char func_01ff8000;

// The RAM gap between overlay 75's end and overlay 100's start, which
// func_0201a458 turns into a heap for the download-play scenes. The arm9.lcf
// defines both bounds (0x0211d9c0 and 0x02140d80); on the host they bound one
// buffer of that size, defined together so their difference is exact.
__asm__(
    ".section .bss.sm64ds_ov_gap,\"\",@\n"
    ".p2align 5\n"
    ".globl OV075_BSS_END\n"
    "OV075_BSS_END:\n"
    ".skip 0x233c0\n"
    ".size OV075_BSS_END, 0x233c0\n"
    ".globl OV100_TEXT_START\n"
    "OV100_TEXT_START:\n"
    ".skip 32\n"
    ".size OV100_TEXT_START, 32\n");

// The DTCM (16 KB): the SDK keeps the IRQ stack's guard words, the IRQ check
// flags and the IRQ handler's scratch here (data_023c0000, HW_DTCM). A whole
// block, so nothing written into it lands on a neighbouring global.
alignas(32) short data_023c0000[0x2000];

// port/tools/sigfix.py's spills: a 64-bit value an old declaration passes
// where the definition takes an 8-byte struct by value -- which wasm passes as
// a pointer to a copy. A ring of slots, so nested adapters do not collide.
namespace {
alignas(8) unsigned char g_spill[256][8];
unsigned g_spill_next;
}  // namespace
__attribute__((export_name("sigfix_spill_i64"))) uint32_t sigfix_spill_i64(int64_t v) {
    unsigned char *slot = g_spill[g_spill_next++ & 255];
    std::memcpy(slot, &v, 8);
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(slot));
}
__attribute__((export_name("sigfix_spill_f64"))) uint32_t sigfix_spill_f64(double v) {
    unsigned char *slot = g_spill[g_spill_next++ & 255];
    std::memcpy(slot, &v, 8);
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(slot));
}

// The MSL's soft-float status word accessor (cstd4.cpp's asm entry): which
// IEEE exception flags are raised, masked and set. The host's floats raise
// none the game inspects.
uint32_t __ieee_status(uint32_t mask, uint32_t flags) {
    static uint32_t status;
    const uint32_t old = status;
    status = (status & ~mask) | (flags & mask);
    return old;
}
// The MSL's stdio teardown hook exit() calls (renamed from __stdio_exit,
// which is the host libc's own function): nothing to tear down.
void (*msl___stdio_exit)(void) = nullptr;

// ROM's empty `bx lr` destructor (Vector3 is trivial on the host; see types.h)
void *_ZN7Vector3D1Ev(void *self) { return self; }
}
