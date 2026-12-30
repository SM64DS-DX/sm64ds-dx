// The slices' interrupt registry: just the GX FIFO half-empty IRQ (mask
// 0x200000) the display-list pump re-arms on, and IE as a word in the mapped
// I/O page. Its own TU so that a target linking the SDK's real registry
// (src/engine/os/OS_Interrupt.cpp -- the whole game) never pulls this in.
namespace {
void (*g_gxfifo_handler)(void);     // handler for mask 0x200000
inline volatile unsigned &reg_ie() { return *reinterpret_cast<volatile unsigned *>(0x04000210u); }
}  // namespace

extern "C" void (*OS_GetIrqFunction(unsigned mask))(void) {
    return mask == 0x200000u ? g_gxfifo_handler : nullptr;
}
extern "C" void OS_SetIrqFunction(unsigned mask, void (*h)(void)) {
    if (mask == 0x200000u) g_gxfifo_handler = h;
}
extern "C" unsigned OS_EnableIrqMask(unsigned mask) {
    const unsigned prev = reg_ie();
    reg_ie() = prev | mask;
    return prev;
}
extern "C" unsigned OS_DisableIrqMask(unsigned mask) {
    const unsigned prev = reg_ie();
    reg_ie() = prev & ~mask;
    return prev;
}
// The host has no IF register to acknowledge; MIi_FIFOCallback calls this after
// every chunk it starts and ignores the result.
extern "C" unsigned OS_ResetRequestIrqMask(unsigned) { return 0; }
