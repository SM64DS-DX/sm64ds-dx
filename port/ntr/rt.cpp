#include "ntr/rt.h"

#include "ntr/mmio.h"

#include <cstdio>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__wasm__)
// wasm32 fiber backend: binaryen Asyncify (the build runs `wasm-opt --asyncify`
// on every target that links rt_run, see port/CMakeLists.txt).
//
// The game fiber is the call chain under game_entry_wasm. SVC_WaitVBlankIntr
// UNWINDS it: every frame saves its wasm locals into g_unwind and returns, all
// the way out to ntr_rt_host_loop, which is excluded from instrumentation
// (asyncify-removelist) and so behaves like the host fiber. Resuming REWINDS:
// the same call chain is re-entered and each frame restores its locals from
// g_unwind, which is a stack -- unwind pushes innermost-first, rewind pops from
// where unwind stopped, so the pointer is never reset between the two.
//
// Asyncify saves wasm locals, not the C shadow stack, so the game gets its own
// shadow-stack region (g_game_stack) and the __stack_pointer global is swapped
// by hand on every switch, the way Emscripten's fibers do it.
#define NTR_ASYNCIFY(name) __attribute__((import_module("asyncify"), import_name(name)))
extern "C" {
NTR_ASYNCIFY("start_unwind") void asyncify_start_unwind(void *data);
NTR_ASYNCIFY("stop_unwind") void asyncify_stop_unwind(void);
NTR_ASYNCIFY("start_rewind") void asyncify_start_rewind(void *data);
NTR_ASYNCIFY("stop_rewind") void asyncify_stop_rewind(void);
}
__asm__(".globaltype __stack_pointer, i32");
#endif

namespace ntr {
namespace {

constexpr uint32_t REG_IME = 0x04000208;
constexpr uint32_t REG_IE = 0x04000210;
constexpr uint32_t REG_IF = 0x04000214;
constexpr uint32_t REG_VCOUNT = 0x04000006;

inline volatile uint32_t &reg32(uint32_t a) {
    return *reinterpret_cast<volatile uint32_t *>(a);
}
inline volatile uint16_t &reg16(uint32_t a) {
    return *reinterpret_cast<volatile uint16_t *>(a);
}

struct Runtime {
    void *host_fiber = nullptr;
    void *game_fiber = nullptr;
    void (*entry)() = nullptr;
    FrameHook hook = nullptr;
    uint64_t frame = 0;
    uint64_t max_frames = 0;
    bool game_done = false;
    bool stop = false;
    uint32_t cpsr_i = 0;     // 0x80 when interrupts are masked
};

Runtime g;

#if defined(_WIN32)
void CALLBACK game_trampoline(void *) {
    g.entry();
    g.game_done = true;
    // The game returned. Hand control back for good.
    for (;;) SwitchToFiber(g.host_fiber);
}
#elif defined(__wasm__)
struct AsyncifyData { void *cur; void *end; };   // binaryen's layout: two pointers

alignas(16) unsigned char g_game_stack[1u << 20];   // the game fiber's C stack
alignas(16) unsigned char g_unwind_buf[1u << 20];   // its saved wasm locals
AsyncifyData g_unwind;
void *g_host_sp = nullptr;
void *g_game_sp = nullptr;
bool g_rewinding = false;

inline void *get_sp() {
    void *sp;
    __asm__ volatile("global.get __stack_pointer\n\tlocal.set %0" : "=r"(sp));
    return sp;
}
inline void set_sp(void *sp) {
    __asm__ volatile("local.get %0\n\tglobal.set __stack_pointer" : : "r"(sp));
}

__attribute__((noinline)) void game_entry_wasm() {
    g.entry();
    g.game_done = true;
}
#endif

// Advance the scanline counter across a frame. Anything spinning on VCOUNT --
// the decomp does, in func_02013f4c -- needs this to actually move.
void run_scanlines() {
    for (uint16_t line = 0; line < 263; ++line) reg16(REG_VCOUNT) = line;
}

}  // namespace

void rt_vblank_wait() {
#if defined(_WIN32)
    if (!g.game_fiber) return;   // not running under rt_run; nothing to yield to
    reg32(REG_IF) |= IRQ_VBLANK;
    SwitchToFiber(g.host_fiber);
#elif defined(__wasm__)
    if (!g.game_fiber) return;   // not running under rt_run; nothing to yield to
    // Resumed: the rewind re-enters here, at the start_unwind call below.
    if (g_rewinding) {
        g_rewinding = false;
        asyncify_stop_rewind();
        return;
    }
    reg32(REG_IF) |= IRQ_VBLANK;
    g_game_sp = get_sp();
    g_unwind.cur = g_unwind_buf;
    g_unwind.end = g_unwind_buf + sizeof g_unwind_buf;
    asyncify_start_unwind(&g_unwind);   // returns into the unwind
#endif
}

uint64_t rt_frame() { return g.frame; }

uint32_t rt_irq_disable() {
    const uint32_t prev = g.cpsr_i;
    g.cpsr_i = 0x80;
    return prev;
}

namespace {
void (*g_unmask_hook)() = nullptr;
}  // namespace

void rt_set_unmask_hook(void (*hook)()) { g_unmask_hook = hook; }

uint32_t rt_irq_enable() {
    const uint32_t prev = g.cpsr_i;
    g.cpsr_i = 0;
    if (prev && g_unmask_hook) g_unmask_hook();     // pending interrupts land now
    return prev;
}

uint32_t rt_irq_restore(uint32_t prev) {
    const uint32_t was = g.cpsr_i;
    g.cpsr_i = prev & 0x80;
    if (was && !g.cpsr_i && g_unmask_hook) g_unmask_hook();
    return was;
}

bool rt_irq_masked() { return g.cpsr_i != 0; }

#if defined(__wasm__)
// The host fiber. C linkage so the build can name it in asyncify-removelist:
// it must stay uninstrumented, or it would try to unwind along with the game.
extern "C" __attribute__((noinline)) void ntr_rt_host_loop() {
    g_host_sp = get_sp();
    set_sp(g_game_stack + sizeof g_game_stack);
    game_entry_wasm();                       // run until the game blocks
    for (;;) {
        if (g.game_done) break;              // returned normally, not unwound
        asyncify_stop_unwind();
        set_sp(g_host_sp);

        run_scanlines();
        ++g.frame;
        if (g.hook && !g.hook(g.frame)) g.stop = true;
        if (g.max_frames && g.frame >= g.max_frames) g.stop = true;
        // The handler is what clears the pending flag on real hardware.
        reg32(REG_IF) &= ~IRQ_VBLANK;
        if (g.stop) return;                  // the parked fiber is just dropped

        g_rewinding = true;
        asyncify_start_rewind(&g_unwind);
        set_sp(g_game_sp);
        game_entry_wasm();                   // rewind into rt_vblank_wait
    }
    set_sp(g_host_sp);
}
#endif

uint64_t rt_run(void (*game)(), FrameHook hook, uint64_t max_frames) {
#if defined(__wasm__)
    if (!io_init()) {
        std::fprintf(stderr, "rt_run: io_init failed\n");
        return 0;
    }
    g = Runtime{};
    g.entry = game;
    g.hook = hook;
    g.max_frames = max_frames;
    g.game_fiber = g_game_stack;             // "a game fiber exists"
    g_rewinding = false;

    // The DS comes up with interrupts enabled and IME set by the CRT0.
    reg32(REG_IME) = 1;
    reg32(REG_IE) = IRQ_VBLANK;

    ntr_rt_host_loop();
    g.game_fiber = nullptr;
    return g.frame;
#elif !defined(_WIN32)
    (void)game; (void)hook; (void)max_frames;
    std::fprintf(stderr, "rt_run: no fiber backend for this host yet\n");
    return 0;
#else
    if (!io_init()) {
        std::fprintf(stderr, "rt_run: io_init failed\n");
        return 0;
    }

    g = Runtime{};
    g.entry = game;
    g.hook = hook;
    g.max_frames = max_frames;

    g.host_fiber = ConvertThreadToFiber(nullptr);
    if (!g.host_fiber) {
        std::fprintf(stderr, "rt_run: ConvertThreadToFiber failed\n");
        return 0;
    }
    g.game_fiber = CreateFiber(256 * 1024, game_trampoline, nullptr);
    if (!g.game_fiber) {
        std::fprintf(stderr, "rt_run: CreateFiber failed\n");
        return 0;
    }

    // The DS comes up with interrupts enabled and IME set by the CRT0.
    reg32(REG_IME) = 1;
    reg32(REG_IE) = IRQ_VBLANK;

    while (!g.game_done && !g.stop) {
        SwitchToFiber(g.game_fiber);          // run until the game blocks
        if (g.game_done) break;

        run_scanlines();
        ++g.frame;
        if (g.hook && !g.hook(g.frame)) g.stop = true;
        if (g.max_frames && g.frame >= g.max_frames) g.stop = true;

        // The handler is what clears the pending flag on real hardware.
        reg32(REG_IF) &= ~IRQ_VBLANK;
    }

    DeleteFiber(g.game_fiber);
    g.game_fiber = nullptr;
    ConvertFiberToThread();
    return g.frame;
#endif
}

}  // namespace ntr
