// The whole game's runtime: SDK threads on Asyncify fibers, the CPU's half of
// the interrupt system, and one host frame at a time.
//
// THREADS. The Nitro SDK's scheduler (src/engine/os/OS_Thread.cpp) switches
// threads with two asm primitives:
//
//     if (ARMSaveContext(&current->context) != 0) return;   // resumed later
//     ... switch callbacks, info->current = next ...
//     ARMRestoreContext(&next->context);                     // never returns
//
// Here every SDK thread is a fiber -- its own C stack and its own Asyncify
// unwind buffer. ARMSaveContext records which fiber owns a context and
// returns 0. ARMRestoreContext unwinds the running fiber back to the host
// loop, which rewinds (or first starts) the fiber that owns the target
// context. When a switched-away thread is later resumed it returns from its
// ARMRestoreContext call and falls off the end of OS_RescheduleThread, which
// is exactly what "ARMSaveContext returned 1, so return" does. OS_InitContext
// names a new thread's entry; OS_CreateThread then stores the argument in
// r[0] and OS_ExitThread in lr, which is where the fiber reads them.
//
// FRAMES. The main loop's frame wait (func_0201a4bc) is OS_SleepThread on a
// queue the VBlank handler wakes. With every thread asleep the scheduler runs
// the idle thread, whose OS_Halt is the frame boundary: it yields to the host.
// game_frame() then plays the hardware: it advances the timers by one
// frame's CPU cycles, raises VBlank, dispatches the pending interrupts
// through the game's own IRQ table (in IRQ mode, irqDepth 1, as the asm
// OS_IrqHandler does), and resumes. A wakeup an interrupt asked for
// (isNeedRescheduling) is honoured when OS_Halt returns, in the idle thread,
// the way the SDK's IRQ exit path reschedules.
#include <algorithm>
#include <functional>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <unordered_set>
#include <unordered_map>

#include "snd7.h"
#include "link.h"
// The player this game's screen follows: 0 alone; in VS the console's own (gLocalPlayerId, the link's
// AID, d_s_stage_methods.cpp). The port's camera, sound and drawing are about that player -- player
// one on a joined VS game was the host's: the occluder fade thinned the game's own player away

extern "C" uint8_t gLocalPlayerId;
#include "ntr/mmio.h"
#include "ntr/rt.h"
#include "ntr/gx.h"
#include "ntr/ppu.h"

#include "rt/runtime.h"   // (EXPORT, and the read-only views below)
#include "rt/text.h"      // (TextStrip, g_text: the running text, rt/text.cpp)
#include "rt/rumble_fx.h" // (rumble and the effects: rt/rumble_fx.cpp)
#include "rt/mg_gap.h"
#include "rt/minigames.h" // (the minigames' handling: rt/minigames.cpp)
#include "rt/vs_course.h" // (VS on an adventure map: rt/vs_course.cpp)
#include "rt/native.h"    // (native 60/120's state, read-only: rt/native.cpp)
#include "rt/hud.h"       // (the HUD's OAM marks and the no-radio step: rt/hud.cpp)
#include "rt/touchless.h" // (the menus by pad, Touchless mode: rt/touchless.cpp)
#include "rt/vs_colours.h" // (the VS Yoshi colours, the figures, the lobby pad: rt/vs_colours.cpp)
#include "rt/vs_play.h"    // (VS stars, the arena's Bob-ombs and shells, VS mission stars: rt/vs_play.cpp)
#include "rt/vs_flow.h"    // (the VS menus, rematch, clock, rules and Battle settings: rt/vs_flow.cpp)
#include "rt/battle.h"     // (VS Battle Mode: rt/battle.cpp)
#include "rt/split_cam.h"  // (a camera per player, the VS quit / hall / rematch hooks: rt/split_cam.cpp)
#include "rt/split_view.h" // (the fall wipes and game_cam's settings: rt/split_view.cpp)
#include "rt/camera.h"     // (the camera chain and the host's sticks: rt/camera.cpp)
#include "rt/coop.h"       // (the co-op adventure: rt/coop.cpp)
#include "rt/present.h"    // (the per-frame hand-over to the host: rt/present.cpp)
using rt::g_cam_indoors; using rt::g_cam_modern; using rt::g_void_l; using rt::g_void_r; using rt::g_swim_invert; using rt::g_cannon_invert;   // (split_view's, rt/split_view.cpp: game_cam sets them; read-only here)
using rt::g_native; using rt::g_cam_max; using rt::g_cam_x_host; using rt::vs_fall_wipe_level;
using rt::sm64ds_clip_wide; using rt::sm64ds_clip_margin; using rt::sm64ds_draw_far; using rt::sm64ds_map_fit;
// (camera's sticks and g_cam_x: no reader or writer left in game_rt.cpp since step 19 -- coop's sm64ds_coop_inputs sets g_cam_x from rt/coop.cpp)
using rt::g_cam_turned; using rt::g_cam_pitched; using rt::g_cam_at; using rt::g_cam_at_ok;   // (camera's, read-only: present hands them on)
using rt::g_uw_at; using rt::g_uw_have; using rt::g_uw_surf; using rt::g_uwv_steps;
using rt::g_pies; using rt::g_wipe_type; using rt::g_wipe_interp; using rt::wipe_lines; using rt::coop_msg_shares;   // (coop's, rt/coop.cpp: present reads them)
using rt::cam_player_in_cannon; using rt::cam_player_looking;
// (declared here for present)
extern "C" int NumStars(void);
extern unsigned char gMeterShownHealth[];   // (dMeter_c: the POWER meter's wedges shown)
extern "C" void sm64ds_mg_jump_clear(int now);   // (mg_gap_games.cpp)
extern "C" int sm64ds_wipe_armed(void);
extern volatile uint32_t data_0209f60c;   // (the table built last: the one shown -- the port has no HBlank to latch one)
extern "C" int sm64ds_battle_shield(int k);
extern "C" int _ZN7daPly_c22IsBeingShotOutOfCannonEv(void *);
#define ASYNCIFY(name) __attribute__((import_module("asyncify"), import_name(name)))
extern "C" {
ASYNCIFY("start_unwind") void asyncify_start_unwind(void *data);
ASYNCIFY("stop_unwind") void asyncify_stop_unwind(void);
ASYNCIFY("start_rewind") void asyncify_start_rewind(void *data);
ASYNCIFY("stop_rewind") void asyncify_stop_rewind(void);
}
__asm__(".globaltype __stack_pointer, i32");

extern "C" unsigned sm64ds_native_step(void);
extern "C" int sm64ds_native_step_end(void);   // (below: the update just run ended a DS step)
extern "C" uint8_t data_ov002_0210ffec[];   // the player State objects (SM64DS_DIVERGE: a state's index)
void arm7_frame();   // port/game/arm7.cpp: the ARM7's per-frame work

extern "C" uint8_t *data_ov007_0210342c;   // the title menu's work block (WORK)
// the host draws both 2D engines at once (port/game/app/core/game/ppu_host.cpp; ntr::PpuJob)
extern "C" __attribute__((import_module("sm64ds"), import_name("ppu"))) void sm64ds_host_ppu(uint32_t job);
// the 3D layer at the DS's size, filled by the host into fb (ntr::gx_render_host; SM64DS_GUEST_GX=1: here, as before)
extern "C" __attribute__((import_module("sm64ds"), import_name("gx"))) void sm64ds_host_gx(uint32_t tris, uint32_t n, uint32_t fb);
static_assert(sizeof(ntr::GxTriangle) == 224, "the host reads it: gx_host.cpp");
extern "C" void ChangeArea(int areaID);   // d_s_stage_methods.cpp (SM64DS_AREA)
extern "C" void _ZN7Message11PrepareTalkEv();   // Message::PrepareTalk, daPly_c::ShowMessage (SM64DS_MSG)
extern "C" int _ZN7daPly_c11ShowMessageER7fBase_cjPK7Vector3hh(void *, void *, unsigned, const void *, unsigned char, unsigned char);

// ---- the SDK state this reads ---------------------------------------------------
namespace {
struct OSContextView {            // include/nitro/os/thread.h's OSContext
    uint32_t cpsr, r[13], sp, lr, pc_plus4, sp_svc;
    uint8_t cp_context[0x1c];
};
struct OSThreadInfoView {         // ... and OSThreadInfo's head
    uint16_t isNeedRescheduling, max_entry, irqDepth, padding;
};
}  // namespace
extern "C" {
extern OSThreadInfoView data_020a6134;          // OSi_ThreadInfo
extern void (*data_02099fe4[])(void);           // OS_IRQTable, one entry per IE bit
void NitroMain(void);
void NitroStartUp(void);
void OS_RescheduleThread(void);
void OSi_ArrangeTimer(void);
}

namespace {
inline volatile uint32_t &reg32(uint32_t a) { return *reinterpret_cast<volatile uint32_t *>(a); }
inline volatile uint16_t &reg16(uint32_t a) { return *reinterpret_cast<volatile uint16_t *>(a); }
constexpr uint32_t REG_IME = 0x04000208, REG_IE = 0x04000210, REG_IF = 0x04000214;
constexpr uint32_t REG_DISPSTAT = 0x04000004, REG_VCOUNT = 0x04000006;
constexpr uint64_t CYCLES_PER_FRAME = 560190;   // 33.513982 MHz / 59.8261 Hz

// ---- fibers -------------------------------------------------------------------
struct AsyncifyData { void *cur; void *end; };   // binaryen's layout
struct Fiber {
    AsyncifyData data;
    uint8_t *unwind = nullptr;
    uint8_t *stack = nullptr;
    void *sp = nullptr;                            // its __stack_pointer while switched out
    void (*entry)(void *) = nullptr;
    OSContextView *ctx = nullptr;                  // where arg and lr come from
    bool started = false, done = false;
};
constexpr size_t STACK = 512 << 10, UNWIND = 512 << 10;

Fiber *g_cur, *g_next;
bool g_rewinding, g_unwinding, g_to_host, g_need_resched, g_in_irq;
bool g_in_fiber;                  // a game thread is executing (not the host loop)
std::unordered_map<const void *, Fiber *> g_by_ctx;   // SDK context -> its fiber
uint64_t g_frames;
// The frames the game ran in, not counting those it slept through waiting for a VS link round (the
// others' inputs, as a DS waits on its radio): "drawn lately" (the course HUD, play) is told by
// these -- by host frames, a joined game's few frames of waiting made the HUD count as gone (its
// counters back at their 4:3 places, the window's play flag off)
uint64_t g_live_frames;
bool g_test_warped;   // a test run warped into a level (SM64DS_WARP): it counts as past the title
int g_pending_warp = -1;   // Go to level (game_warp)
extern "C" uint8_t gGamePaused;
extern "C" uint8_t *gRunningKuppaScript;

inline void *get_sp() {
    void *sp;
    __asm__ volatile("global.get __stack_pointer\n\tlocal.set %0" : "=r"(sp));
    return sp;
}
inline void set_sp(void *sp) {
    __asm__ volatile("local.get %0\n\tglobal.set __stack_pointer" : : "r"(sp));
}

Fiber *new_fiber(void (*entry)(void *), OSContextView *ctx) {
    Fiber *f = new Fiber;
    f->unwind = static_cast<uint8_t *>(std::malloc(UNWIND));
    f->stack = static_cast<uint8_t *>(std::malloc(STACK));
    f->entry = entry;
    f->ctx = ctx;
    return f;
}

// crt0 (src/_start.c) after its hardware setup: _fp_init, NitroStartUp (OS_Init
// and the root heap), the static initializers, NitroMain. The host has done
// the rest -- zeroed memory, every overlay linked in, and the module's own
// initializer has run the C++ static constructors (none of which allocate).
extern "C" int sm64ds_link_role(void);   // port/game/link.cpp
void boot_entry(void *) {
    // a game that joined a VS host (port/game/link.cpp) boots as the DS's download-play child:
    // boot type 2 (MB_IsMultiBootChild), which the ROM's start-up, link and scenes all go by
    if (sm64ds_link_role() == 2) *reinterpret_cast<volatile uint16_t *>(0x027ffc40u) = 2;
    NitroStartUp();
    NitroMain();
}

// Every fiber's outermost frame. Asyncify rewinds through it, so it is the
// same function for all of them.
__attribute__((noinline)) void fiber_main() {
    Fiber *f = g_cur;
    void *arg = f->ctx ? reinterpret_cast<void *>(static_cast<uintptr_t>(f->ctx->r[0])) : nullptr;
    f->entry(arg);
    // A thread function returned: the SDK left OS_ExitThread in lr.
    if (f->ctx && f->ctx->lr)
        reinterpret_cast<void (*)(void)>(static_cast<uintptr_t>(f->ctx->lr))();
    f->done = true;
}

// Leave the running fiber for `next` (or for the host when to_host). Returns
// when something switches back to this fiber. The ONE place an unwind starts,
// so a rewind always lands back here.
__attribute__((noinline)) void fiber_switch(Fiber *next, bool to_host) {
    if (g_rewinding) {               // resumed: the rewind re-enters here
        g_rewinding = false;
        asyncify_stop_rewind();
        return;
    }
    g_next = next;
    g_to_host = to_host;
    Fiber *f = g_cur;
    f->sp = get_sp();
    f->data.cur = f->unwind;
    f->data.end = f->unwind + UNWIND;
    g_unwinding = true;
    asyncify_start_unwind(&f->data);
}
}  // namespace

// The scheduler's own loop: NOT instrumented (asyncify-removelist), so it is
// the host side every fiber unwinds back to.
extern "C" __attribute__((noinline)) void game_rt_host_loop() {
    for (;;) {
        Fiber *f = g_next;
        g_cur = f;
        g_unwinding = false;
        void *host_sp = get_sp();
        g_in_fiber = true;
        if (f->started) {
            set_sp(f->sp);
            g_rewinding = true;
            asyncify_start_rewind(&f->data);
            fiber_main();
        } else {
            f->started = true;
            set_sp(f->stack + STACK);
            fiber_main();
        }
        g_in_fiber = false;
        if (g_unwinding) {
            asyncify_stop_unwind();
            g_unwinding = false;
        }
        set_sp(host_sp);
        if (f->done && !g_to_host && g_next == f) {
            std::fprintf(stderr, "game_rt: the last runnable fiber finished\n");
            return;
        }
        if (g_to_host) return;
    }
}

// ---- the thread primitives (OS_Thread.cpp's asm half) --------------------------
extern "C" {
extern uint32_t data_020a621c[];   // the launcher thread (NitroMain's)
unsigned g_dbg_launcher_saves, g_dbg_trap_at;
int ARMSaveContext(void *ctx) {
    if (ctx == (void *)data_020a621c && ++g_dbg_launcher_saves == g_dbg_trap_at) __builtin_trap();
    g_by_ctx[ctx] = g_cur;
    return 0;
}

void ARMRestoreContext(void *ctx) {
    auto it = g_by_ctx.find(ctx);
    if (it == g_by_ctx.end()) {
        std::fprintf(stderr, "game_rt: restore of a context no fiber owns (%p)\n", ctx);
        __builtin_trap();
    }
    fiber_switch(it->second, false);
}

void OS_InitContext(void *ctx, uint32_t pc, uint32_t sp) {
    (void)sp;                                     // the fiber brings its own stack
    auto *c = static_cast<OSContextView *>(ctx);
    std::memset(c, 0, sizeof *c);
    c->pc_plus4 = pc + 4;
    g_by_ctx[ctx] = new_fiber(reinterpret_cast<void (*)(void *)>(static_cast<uintptr_t>(pc)), c);
}

// The idle thread's loop body, and so the frame boundary: wait for an
// interrupt -- the next host frame -- then take any reschedule it asked for.
void OS_Halt(void) {
    fiber_switch(g_cur, true);
    if (g_need_resched) {
        g_need_resched = false;
        data_020a6134.isNeedRescheduling = 0;
        OS_RescheduleThread();
    }
}

// BIOS halts that wait for a VBlank: the same wait.
void SVC_WaitVBlankIntr(void) { OS_Halt(); }
void SVC_Halt(void) { OS_Halt(); }

void OS_SpinWait(uint32_t) {}
uint32_t OS_GetProcMode(void) { return g_in_irq ? 0x12 : 0x1f; }   // IRQ : SYS

// Lock IDs (OS_SpinLock.cpp's asm entries): one owner, so any distinct id does.
int32_t OS_GetLockID(void) {
    static int32_t next = 0x40;
    return next < 0x80 ? next++ : -3;          // OS_LOCK_ID_ERROR
}
void OS_ReleaseLockID(uint16_t) {}
int32_t OS_UnLockCartridge(uint16_t) { return 0; }

// The timer-1 IRQ handler the alarm system installs (OS_Alarm.cpp's asm entry).
void OSi_AlarmHandler(void) { OSi_ArrangeTimer(); }

// The CPU exception vector's C side (OS_Exception.cpp's asm entries): a host
// trap is the exception, so these are only reachable as diagnostics.
void OSi_ExceptionHandler(void) { std::fprintf(stderr, "game_rt: CPU exception\n"); __builtin_trap(); }
void OSi_GetAndDisplayContext(void) {}
void OSi_SetExContext(void) {}
void OSi_DisplayExContext(void) {}

// Soft reset: back to the boot ROM. The host has nothing to reboot into.
void OSi_DoBoot(void) { std::fprintf(stderr, "game_rt: soft reset requested\n"); std::exit(0); }
}

// ---- interrupts -------------------------------------------------------------------
namespace {
// What the asm OS_IrqHandler does for one IRQ entry: highest-priority (lowest)
// pending enabled bit, acknowledge it, call its table entry -- in IRQ mode.
void dispatch_irqs();

// A device raised an interrupt (the PXI FIFO, ...). If a game thread is
// running with interrupts unmasked it is taken now, as the CPU would, and
// the IRQ exit's reschedule with it; otherwise it waits in IF until the
// thread unmasks or the next frame.
void deliver_now() {
    if (!g_in_fiber || g_in_irq || ntr::rt_irq_masked()) return;
    if (!(reg32(REG_IE) & reg32(REG_IF))) return;
    dispatch_irqs();
    if (g_need_resched) {
        g_need_resched = false;
        data_020a6134.isNeedRescheduling = 0;
        OS_RescheduleThread();
    }
}
void raise_irq(uint32_t bits) {
    reg32(REG_IF) |= bits;
    deliver_now();
}

void dispatch_irqs() {
    if (!(reg16(REG_IME) & 1)) return;
    g_in_irq = true;
    ++data_020a6134.irqDepth;
    for (int guard = 0; guard < 64; ++guard) {
        const uint32_t pending = reg32(REG_IE) & reg32(REG_IF);
        if (!pending) break;
        const int bit = __builtin_ctz(pending);
        reg32(REG_IF) &= ~(1u << bit);
        if (void (*h)(void) = data_02099fe4[bit]) h();
    }
    --data_020a6134.irqDepth;
    g_in_irq = false;
    if (data_020a6134.isNeedRescheduling) g_need_resched = true;
}

// Display capture (DISPCAPCNT 0x04000064): the main engine's picture -- its
// whole output, or the 3D layer alone -- written into a VRAM bank (LCDC
// storage) as 15-bit pixels, and bit 31 cleared once done. Dual-screen 3D and
// screen effects hang off it, and the game waits on bit 31.
// The 3D layer as the 2D engine sees it: CLEAR_COLOR (colour and alpha) where
// nothing was drawn, the presented frame over it.
void render_3d_layer(ntr::Framebuffer &fb) {
    const uint32_t cc = reg32(0x04000350);
    const uint32_t r = cc & 31, g = (cc >> 5) & 31, b = (cc >> 10) & 31, a = (cc >> 16) & 31;
    const uint32_t px = ((a * 255 / 31) << 24) | ((r << 3 | r >> 2) << 16) | ((g << 3 | g >> 2) << 8) | (b << 3 | b >> 2);
    for (auto &row : fb.px) for (auto &p : row) p = px;
    static const bool set = [] {
        if (!std::getenv("SM64DS_GUEST_GX"))
            ntr::gx_render_host = [](const ntr::GxTriangle *t, uint32_t n, ntr::Framebuffer &to) {
                sm64ds_host_gx(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(t)), n, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&to)));
            };
        return true;
    }();
    (void)set;
    ntr::gx_render_frame(fb);
}

void run_capture() {
    const uint32_t cnt = reg32(0x04000064);
    if (!(cnt & 0x80000000u)) return;
    static const int widths[4] = {128, 256, 256, 256}, heights[4] = {128, 64, 128, 192};
    const int size = (cnt >> 20) & 3, w = widths[size], h = heights[size];
    const uint32_t bank = (cnt >> 16) & 3, offset = ((cnt >> 18) & 3) * 0x8000;
    static ntr::Framebuffer src, g3;
    render_3d_layer(g3);
    if (cnt & (1u << 24)) src = g3;             // source A = the 3D layer alone
    else ntr::ppu_render(ntr::ENGINE_A, src, &g3);  // the main engine's whole picture
    uint8_t *dst = ntr::vram_capture_target(static_cast<int>(bank));
    for (int y = 0; dst && y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint32_t c = src.px[y][x];
            const uint16_t v = static_cast<uint16_t>(((c >> 19) & 0x1F) | (((c >> 11) & 0x1F) << 5) |
                                                     (((c >> 3) & 0x1F) << 10) | ((c >> 24) ? 0x8000 : 0));
            const uint32_t at = (offset + static_cast<uint32_t>(y * w + x) * 2) & 0x1FFFF;
            std::memcpy(dst + at, &v, 2);
        }
    reg32(0x04000064) = cnt & ~0x80000000u;
}

void run_frame_hardware() {
    run_capture();
    arm7_frame();
    // the display: a frame's scanlines, VBlank flagged in DISPSTAT
    for (uint16_t line = 0; line < 263; ++line) reg16(REG_VCOUNT) = line;
    reg16(REG_DISPSTAT) |= 1;
    uint32_t irq = ntr::timers_advance(CYCLES_PER_FRAME);
    irq |= 1;                                   // VBlank
    reg32(REG_IF) |= irq;
    dispatch_irqs();
    reg16(REG_DISPSTAT) &= ~1;
}
// Native 120 (game_subframe): a refresh between two of the DS's -- VBlank alone, so the game's main
// loop runs one more update (sm64ds_native_vblanks); no time passes for the hardware: the timers,
// the ARM7 (its sound), the scanlines and the frame count wait for the DS's own refresh.
void run_subframe_hardware() {
    reg16(REG_DISPSTAT) |= 1;
    reg32(REG_IF) |= 1;                         // VBlank
    dispatch_irqs();
    reg16(REG_DISPSTAT) &= ~1;
}
}  // namespace

// ---- the host's entry -----------------------------------------------------------------
// One frame: on the first call, boot the game (NitroMain on the launcher
// thread's fiber) up to its first wait; after that, a frame's hardware --
// timers, VBlank -- then run until the idle thread halts again.
void arm7_init();
void arm7_set_touch(int x, int y, bool down);       // port/game/arm7.cpp
void write_keys(uint32_t keys);
bool card_rom_init();   // port/game/card_rom.cpp
void card_rom_patch();   // (likewise: after rom_fill())
bool rom_fill();        // port/game/rom_fill.cpp: the ROM's own bytes into the laid-out data
void rom_fill_hash_regions(unsigned frame);   // (SM64DS_REGION_HASH)
void overlay_init();    // port/game/overlay.cpp

extern "C" uint32_t data_0209e674[], data_0209ea74[];   // the two OAM staging buffers, 256 x 8 bytes (OAM.cpp, ntr::OAM_N)
using rt::g_hud_time;   // seconds of game time (native's sm64ds_native_tick writes it, rt/native.cpp: read-only here), the effects' clock
int g_meter_frame_seen();
using rt::g_hud_count; using rt::g_hud_group_oam; using rt::g_meter_frame; using rt::hud_oam_for_ppu;   // (rt/hud.cpp: read-only here; present and g_meter_frame_seen read them)
using rt::g_vs_hold;   // (rt/hud.cpp: read-only here; vs_colours reads it)
using rt::g_vs_ask_armed;   // (hud's, rt/hud.cpp: core's game_frame arms it -- the writable reference)
extern "C" uint16_t data_020a0e5a[];   // per player, two halfwords: the keys pressed this frame
extern "C" uint8_t gActivePlayerSlot;
extern "C" void func_02012790(int sound);
extern "C" int sm64ds_touchless;
extern "C" void *gCurrentScene;   // fBase_c *: actorID at +0xc
static bool sm64ds_any_course_star();   // (below, by SM64DS_STARS: the save's star bytes)
using rt::g_menu_input_frame; using rt::g_tl_clear_frame; using rt::g_tl_clear_castle; using rt::g_tl_clear_quit;   // (rt/touchless.cpp: read-only here)
using rt::g_tl_char_frame; using rt::g_tl_char_lr; using rt::g_starsel_frame; using rt::g_starsel_at; using rt::g_tl_clear_saving_frame;
using rt::g_tl_pause_frame; using rt::g_tl_pause_lr_frame; using rt::g_tl_pause_castle; using rt::g_menu_screen; using rt::g_title_hint;
using rt::g_file_select; using rt::tl_over_up; using rt::menu_tap;   // (present, coop and vs_flow read them; menu_tap: vs_flow's taps)
// (touchless's g_tl_bottom_frame: its last reader here, present, is in rt/present.cpp
extern "C" int sm64ds_player_swimming(void *);   // (SM64DS_POS_TRACE below; hostfix_manual.json)
int sm64ds_minimap_scale();
struct Vector3;
struct Vector3_16;
struct sm64ds_Vector3 { int32_t x, y, z; };
struct dActor_c { bool DetectRaycastClsn(Vector3 &start, Vector3 &end, bool storeHitPos);   // (uses no member)
                  static dActor_c *Spawn(unsigned int, unsigned int, const Vector3 &, const Vector3_16 *, signed char, short);
                  static dActor_c *FindWithActorID(unsigned int, dActor_c *);
                  static dActor_c *Next(const dActor_c *); };
// The game's `new` (and the host's) come from libc++'s operator new, malloc, which
// hands back recycled memory as it is. Some game code relies on fresh memory being
// zero, as the DS's heap happens to be there (the intro's sub-screen scroll block never
// sets its state: with 0xff left in it, the clouds over the touch screen's map never
// faded). Hand out cleared memory.
void *operator new(std::size_t n) { void *p = std::calloc(1, n ? n : 1); if (!p) __builtin_trap(); return p; }
void *operator new[](std::size_t n) { void *p = std::calloc(1, n ? n : 1); if (!p) __builtin_trap(); return p; }
void operator delete(void *p) noexcept { std::free(p); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
void operator delete[](void *p, std::size_t) noexcept { std::free(p); }
extern "C" int data_0208ee44;
int data_0208ee44_dbg() { return data_0208ee44; }   // (SM64DS_POS_TRACE)
int sm64ds_native_sub_dbg();
extern "C" void LoadLevel(int levelID, uint32_t entranceID, int starID, uint32_t arg3, int8_t returnState);
extern "C" void _ZN7daPly_c19func_ov002_020d6368Ev(void *);   // daPly_c::func_ov002_020d6368: lay an egg (SM64DS_EGGS)
struct dScene_c { static void StartSceneFade(uint32_t sceneID, uint32_t param, uint16_t fadeColor); };
using rt::vs_stars_step;   // (rt/vs_play.cpp)
using rt::vs_bombs_step;   // (rt/vs_play.cpp)
using rt::vs_cave_step;   // (rt/vs_course.cpp)
struct OvlSlot { uint32_t id, start, size; };
extern "C" OvlSlot data_0209d3c4[12];
using rt::battle_step;   // (rt/battle.cpp)
using rt::vs_arena_rim_step;   // (rt/vs_play.cpp)
using rt::vs_shells_step;   // (rt/vs_play.cpp)
using rt::vs_shell_ride_step;   // (rt/vs_play.cpp)
using rt::g_vs_pool; using rt::vs_rand; using rt::vs_pool_build;   // (rt/vs_play.cpp: battle reads the star spots, draws numbers)
// (vs_play's star-spot count: battle, rt/battle.cpp since step 15, empties it through vs_play.h's writable reference)
// (vs_play's g_hall_leaving: coop's hall steps, rt/coop.cpp since step 19, set it through vs_play.h's writable reference)
using rt::vs_walls_step;   // (rt/vs_course.cpp)
extern "C" int sm64ds_vs_mission(void);
struct dActor_c;
using rt::vs_find;   // (rt/vs_play.cpp)
using rt::coop_snap_later;   // (coop's, rt/coop.cpp since step 19: its rt:: forwarder)
extern "C" void func_02035860(void *mesh, const void *pos);
static void dScene_c_StartSceneFade(uint32_t s, uint32_t p, uint16_t c) { dScene_c::StartSceneFade(s, p, c); }
extern "C" void StartMinigameMenu(uint8_t returnToRecRoom);
extern "C" const uint8_t sMiniGmRows[];   // (the minigame menu's 36 rows, 0x34 bytes each: MgEntry)
extern "C" uint8_t gMgMenuRow[];
extern "C" int gMgLastSelected[];
using rt::mg_debug_step;   // (rt/minigames.cpp)
extern "C" void *gMgScene;   // (dScMgBase_c *: the minigame running -- SM64DS_MG_LEVEL)
extern int16_t sHanaRoundPatterns[];   // (Wiggler's round table, by level -- SM64DS_MG_LEVEL)
extern volatile int sHanaFieldWigglerCounts[];
extern "C" void sm64ds_coop_set_entered_by(int k);   // (rt/coop.cpp: test runs' SM64DS_STARSEL_BY)
EXPORT("game_frame") uint32_t game_frame() {
    if (!g_cur) {
        if (std::getenv("GAME_UNBUFFERED")) std::setvbuf(stdout, nullptr, _IONBF, 0);   // debug prints survive a trap
        if (!ntr::io_init()) { std::fprintf(stderr, "game_rt: io_init failed\n"); return 0; }
        ntr::set_irq_raiser(raise_irq);
        ntr::rt_set_unmask_hook(deliver_now);
        arm7_init();
        write_keys(0);
        card_rom_init();
        rom_fill_hash_regions(0);   // (as the module started, before the fill)
        if (!rom_fill()) std::fprintf(stderr, "game_rt: the game's data is not from the expected dump -- it may not run\n");
        card_rom_patch();
        overlay_init();
        g_next = new_fiber(boot_entry, nullptr);
        game_rt_host_loop();
        return (uint32_t)++g_frames;
    }
    run_frame_hardware();
    rom_fill_hash_regions((unsigned)g_frames);
    if (data_ov007_0210342c != nullptr) g_vs_ask_armed = true;   // (the title: VS picked there asks who is playing)
    g_next = g_cur;
    game_rt_host_loop();
    // SM64DS_FLAGS="w1|w2" (scripted test runs): OR those bits into the live save
    // file's progress words (FileSaveData flags1/flags2) every frame -- keys,
    // doors, characters -- to reach later parts of the game
    if (const char *fl = std::getenv("SM64DS_FLAGS")) {
        extern uint8_t data_0209caa0[];
        unsigned w1 = 0, w2 = 0, w3 = 0;   // ("flags1|flags2|cannons": the third, FileSaveData::cannonFlags, a bit a course)
        std::sscanf(fl, "%x|%x|%x", &w1, &w2, &w3);
        *reinterpret_cast<uint32_t *>(data_0209caa0 + 4) |= w1;
        *reinterpret_cast<uint32_t *>(data_0209caa0 + 8) |= w2;
        *reinterpret_cast<uint32_t *>(data_0209caa0 + 0x10) |= w3;
    }
    // SM64DS_WARP="sublevel[,entrance]@frame" (scripted test runs): at that frame load
    // the sublevel the way a painting does (LoadLevel, then the stage scene fade), to
    // reach any course without a route
    if (const char *wp = std::getenv("SM64DS_WARP")) {
        int sub = -1, ent = 0;
        unsigned at = 0;
        if (std::sscanf(wp, "%d,%d@%u", &sub, &ent, &at) != 3) { ent = 0; std::sscanf(wp, "%d@%u", &sub, &at); }
        if (sub >= 0 && g_frames + 1 == at) {
            g_test_warped = true;
            if (const char *st = std::getenv("SM64DS_STARS")) {   // "course:mask": stars already collected there (save byte)
                extern uint8_t data_0209cab4[];
                unsigned course = 0, mask = 0;
                if (std::sscanf(st, "all:%x", &mask) == 1) for (int c = 0; c < 30; ++c) data_0209cab4[c] = static_cast<uint8_t>(mask);   // "all:00": no stars anywhere
                else if (std::sscanf(st, "%u:%x", &course, &mask) == 2) data_0209cab4[course] = static_cast<uint8_t>(mask);
            }
            if (const char *ch = std::getenv("SM64DS_CHAR")) {   // the character to arrive as (0 Mario, 1 Luigi, 2 Wario, 3 Yoshi)
                extern uint8_t data_02092128[];
                data_02092128[0] = static_cast<uint8_t>(std::atoi(ch));
                // and the save file's current character (FileSaveData::mCharacter, 0x41): a level's
                // load copies it into data_02092128
                extern uint8_t data_0209caa0[];
                data_0209caa0[0x41] = static_cast<uint8_t>(std::atoi(ch));
            }
            if (std::getenv("SM64DS_CANNONS")) {   // scripted runs: every course's cannon open (FileSaveData::cannonFlags, 0x10)
                extern uint8_t data_0209caa0[];
                *reinterpret_cast<uint32_t *>(data_0209caa0 + 0x10) = 0xFFFFFFFFu;
            }
            // SM64DS_WARP_ACT=n: arrive for that star (the act: Jolly Roger Bay's ship has risen from 2 on)
            const int act = std::getenv("SM64DS_WARP_ACT") ? std::atoi(std::getenv("SM64DS_WARP_ACT")) : 1;
            LoadLevel(sub, (uint32_t)ent, act, 0, -1);
            dScene_c_StartSceneFade(3, 0, 0x7fff);
            std::fprintf(stderr, "warp %u: sublevel %d entrance %d act %d\n", at, sub, ent, act);
        }
    }
    // Go to level (the host's menu, --level): once in play -- half a second of it, no cutscene
    // (the castle grounds' opening one would undo it) -- load that sublevel the way a painting
    // does (courses through their star select)
    static int steady_play;
    steady_play = g_meter_frame_seen() && !gGamePaused && !gRunningKuppaScript ? steady_play + 1 : 0;
    if (g_pending_warp >= 0 && steady_play > 30) {
        const int sub = g_pending_warp;
        g_pending_warp = -1;
        LoadLevel(sub, 0, 1, 0, -1);
        dScene_c_StartSceneFade(3, 0, 0x7fff);
        std::fprintf(stderr, "go to level %llu: sublevel %d\n", (unsigned long long)g_frames, sub);
    }
    if (std::getenv("SM64DS_SCENE_NAMES") && g_frames == 10) {   // debugging: the scenes' profile names
        extern int ACTOR_DEBUG_NAMES[];
        for (int i = 0; i < 12; ++i) std::fprintf(stderr, "scene name %d: %s\n", i, reinterpret_cast<const char *>(static_cast<uintptr_t>(ACTOR_DEBUG_NAMES[i])));
    }
    // SM64DS_STARSEL="sublevel@frame[;sublevel@frame...]" (scripted test runs): at that frame head for that course
    // through its star select, as a painting does; SM64DS_STARSEL_BY=k (co-op): player k took the team in -- the
    // star select theirs, as the painting's nearest player's
    for (const char *ss = std::getenv("SM64DS_STARSEL"); ss && *ss; ss = std::strchr(ss, ';') ? std::strchr(ss, ';') + 1 : "") {
        int sub = 0;
        unsigned at = 0;
        if (std::sscanf(ss, "%d@%u", &sub, &at) == 2 && g_frames + 1 == at) {
            if (const char *by = std::getenv("SM64DS_STARSEL_BY")) { sm64ds_coop_set_entered_by(std::atoi(by) - 1); }
            if (const char *st = std::getenv("SM64DS_STARS")) {   // as SM64DS_WARP's
                extern uint8_t data_0209cab4[];
                unsigned course = 0, mask = 0;
                if (std::sscanf(st, "all:%x", &mask) == 1) for (int c = 0; c < 30; ++c) data_0209cab4[c] = static_cast<uint8_t>(mask);
                else if (std::sscanf(st, "%u:%x", &course, &mask) == 2) data_0209cab4[course] = static_cast<uint8_t>(mask);
            }
            LoadLevel(sub, 0, 1, 0, -1);
            dScene_c_StartSceneFade(4, 0, 0x7fff);
            std::fprintf(stderr, "starsel %u: sublevel %d\n", at, sub);
        }
    }
    // SM64DS_SCENE="scene@frame" (scripted test runs): at that frame fade to that
    // scene, as the menus do -- 5 is the minigame menu (StartMinigameMenu)
    for (const char *sc = std::getenv("SM64DS_SCENE"); sc && *sc; sc = std::strchr(sc, ';') ? std::strchr(sc, ';') + 1 : "") {   // ("s@f;s@f": more than one)
        unsigned scene = 0, at = 0;
        if (std::sscanf(sc, "%u@%u", &scene, &at) == 2 && g_frames + 1 == at) {
            if (scene == 5) StartMinigameMenu(0);
            else dScene_c_StartSceneFade(scene, 0, 0x7fff);
            if (scene == 6) g_vs_ask_armed = true;   // (as VS picked on the title menu: who is playing asked again)
            std::fprintf(stderr, "scene %u: fade to %u\n", at, scene);
        }
    }
    mg_debug_step();   // Debug -> Minigames
    rt::mg_gap_step();   // (the space between the screens of a minigame played over both)
    // SM64DS_MG="row@frame" (scripted test runs): with the minigame menu up (SM64DS_SCENE=5@...), start its row
    // 0-35 (sMiniGmRows) as a tap on its picture does; every minigame unlocked first. SM64DS_MG_ROWS: list them
    if (const char *mg = std::getenv("SM64DS_MG")) {   // (every minigame unlocked: sm64ds_mg_all_unlocked)
        unsigned row = 0, at = 0;
        if (std::sscanf(mg, "%u@%u", &row, &at) == 2 && g_frames + 1 == at && row < 36) {
            if (std::getenv("SM64DS_MG_ROWS"))
                for (int r = 0; r < 36; ++r) {
                    const uint8_t *e = sMiniGmRows + r * 0x34;
                    extern int ACTOR_DEBUG_NAMES[];
                    const uint16_t id = *reinterpret_cast<const uint16_t *>(e);
                    std::fprintf(stderr, "mg row %d: scene 0x%x %s param 0x%x scoring %d\n", r, id,
                                 reinterpret_cast<const char *>(static_cast<uintptr_t>(ACTOR_DEBUG_NAMES[id])),
                                 *reinterpret_cast<const uint32_t *>(e + 4), *reinterpret_cast<const int32_t *>(e + 8));
                }
            const uint8_t *e = sMiniGmRows + row * 0x34;
            std::memcpy(gMgMenuRow, e, 0x34);
            gMgLastSelected[0] = static_cast<int>(row);
            dScene_c_StartSceneFade(*reinterpret_cast<const uint16_t *>(e), *reinterpret_cast<const uint32_t *>(e + 4), 0);
            std::fprintf(stderr, "mg %u: row %u scene 0x%x\n", at, row, *reinterpret_cast<const uint16_t *>(e));
        }
    }
    // SM64DS_MG_SCORE=N (scripted test runs): the minigame's round count (dScMgBase_c::mHudScore, 0x0b4) raised to N
    // whenever it is below -- for games that pick their rounds from it, not mLevel (Tox Box's second Yoshi from 3)
    if (const char *ms = std::getenv("SM64DS_MG_SCORE"); ms && gMgScene) {
        int32_t *sc = reinterpret_cast<int32_t *>(static_cast<uint8_t *>(gMgScene) + 0xb4);
        if (*sc < std::atoi(ms)) *sc = std::atoi(ms);
    }
    // SM64DS_MG_SNOW_TIME=N (scripted test runs): the Snowball's clock (dScMgSnowball_c::mTimeLeft, 0xb9dc, frames) kept
    // at N or more while it runs -- the test player too slow to reach the goal otherwise (its high score, its end)
    if (const char *st = std::getenv("SM64DS_MG_SNOW_TIME"); st && gMgScene && gCurrentScene &&
        *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(gCurrentScene) + 0xc) == 0x179) {
        int32_t *t = reinterpret_cast<int32_t *>(static_cast<uint8_t *>(gMgScene) + 0xb9dc);
        if (*t > 0 && *t < std::atoi(st)) *t = std::atoi(st);
    }
    // SM64DS_MG_SNOW_WARP=F (scripted test runs): at game frame F of a Snowball round the ball is put just short of the
    // goal, on its middle (mPosX/mPosY 0xab38/0xab3c, mPrevPosY 0xab44, the goal 0xba04 rows, its middle 0xab5c) -- to
    // shoot the goal and the high score without steering round the course
    if (const char *sw = std::getenv("SM64DS_MG_SNOW_WARP"); sw && gMgScene && gCurrentScene &&
        *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(gCurrentScene) + 0xc) == 0x179) {
        static uint64_t warped_at = 0;
        uint8_t *g = static_cast<uint8_t *>(gMgScene);
        int32_t &px = *reinterpret_cast<int32_t *>(g + 0xab38), &py = *reinterpret_cast<int32_t *>(g + 0xab3c);
        const int32_t goal = *reinterpret_cast<int32_t *>(g + 0xba04) << 12;
        if (g_frames >= (uint64_t)std::atoll(sw) && warped_at == 0 && py > goal + 0x60000) {
            py = goal + 0x8000; *reinterpret_cast<int32_t *>(g + 0xab44) = py;
            px = *reinterpret_cast<int32_t *>(g + 0xab5c);
            warped_at = g_frames;
        }
    }
    // SM64DS_MG_JUMP_CLEAR=F (scripted test runs): at game frame F the first of Mario's Jump games has its stage cleared
    // (dScMgJump_c::BeginFinal, as the last Goomba stomped) -- the climb out of it and the next stage's start
    if (const char *jc = std::getenv("SM64DS_MG_JUMP_CLEAR"); jc && gMgScene) sm64ds_mg_jump_clear(g_frames >= (uint64_t)std::atoll(jc));
    // SM64DS_MG_LEVEL=N (scripted test runs): the minigame running plays from level N (1 the first) -- its level
    // counter (dScMgBase_c::mLevel, 0 the first) raised to N - 1 whenever it is below (a miss puts it back to 0)
    if (const char *ml = std::getenv("SM64DS_MG_LEVEL")) {
        const uint32_t want = (uint32_t)std::atoi(ml);
        if (gMgScene && want > 1) {
            uint32_t *lv = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(gMgScene) + 0xbc);
            if (*lv + 1 < want) *lv = want - 1;
        }
        // (Wiggler's first round is set up as the level is put back to 0: its round table's first row made level N's)
        if (want > 1 && want <= 10) {
            sHanaRoundPatterns[0] = sHanaRoundPatterns[want - 1];
            sHanaFieldWigglerCounts[0] = sHanaFieldWigglerCounts[want - 1];
        }
    }
    // SM64DS_MG_PANEL_FLIPS=N (scripted test runs, Panel Pop only): the round's turn count (dScMgPanel_c::mFlipCount)
    // shown as N while its banner is up -- the "N TURNS" sprite (N >= 2) the test player's puzzles never deal
    if (const char *pf = std::getenv("SM64DS_MG_PANEL_FLIPS"); pf && gMgScene && gCurrentScene &&
        *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(gCurrentScene) + 0xc) == 0x17c) {
        uint8_t *fc = static_cast<uint8_t *>(gMgScene) + 0x4fde;
        if (*fc >= 1 && *fc < 9) *fc = (uint8_t)std::atoi(pf);
    }
    // SM64DS_MAP_INFO=frame (debugging): the level's minimap scale (LevelInfo::minimapScale, which
    // dMap_c turns into its texels a game unit: (mapWidth << 12) / scale / 10) and the sublevel
    if (const char *mi = std::getenv("SM64DS_MAP_INFO"); mi && g_frames + 1 == (uint32_t)std::atoi(mi)) {
        std::fprintf(stderr, "mapinfo %d: minimapScale %d\n", (int)(g_frames + 1), sm64ds_minimap_scale());
    }
    vs_stars_step();
    vs_bombs_step();
    vs_cave_step();
    vs_shells_step();
    vs_shell_ride_step();
    vs_arena_rim_step();
    vs_walls_step();
    battle_step();
    // SM64DS_VS_AUTOGRAB=n (test runs): in a VS match, every n frames player one is put on the marker whose star is
    // due (data_0209f344[data_0209f208]), and the turn is logged -- to watch the star order over a long match
    extern unsigned char gGameMode;
    if (static const int ag = std::getenv("SM64DS_VS_AUTOGRAB") ? std::atoi(std::getenv("SM64DS_VS_AUTOGRAB")) : 0; ag > 0 && gGameMode == 1 && (g_frames + 1) % ag == 0 &&
        !(std::getenv("SM64DS_VS_AUTOGRAB_STOP") && g_frames >= std::strtoull(std::getenv("SM64DS_VS_AUTOGRAB_STOP"), nullptr, 10))) {   // (_STOP=frame: no more after it)
        extern uint8_t *data_0209f344;
        extern uint8_t data_0209f208;
        extern void *gPlayers[];
        if (data_0209f344 && gPlayers[0]) {
            const int due = data_0209f344[data_0209f208];
            int guard = 0;
            for (dActor_c *a = dActor_c::Next(nullptr); a && guard < 2048; a = dActor_c::Next(a), ++guard) {
                const uint8_t *ab = reinterpret_cast<const uint8_t *>(a);
                if (*reinterpret_cast<const uint16_t *>(ab + 0xc) != 178) continue;   // (a STAR)
                const uint32_t prm = *reinterpret_cast<const uint32_t *>(ab + 8);
                static int last_due = -1;
                if (static_cast<int>(prm & 0xF) != due && static_cast<int>(prm & 0xF) != last_due) continue;
                last_due = due;
                const int32_t *ap = reinterpret_cast<const int32_t *>(ab + 0x5c);
                const uint8_t *mk = reinterpret_cast<const uint8_t *>(vs_find(180, due));
                std::fprintf(stderr, "vsgrab %llu: turn %d due star %d (param %x) at %d %d %d state %d | marker %s st %d flags %x timer %d at %d %d %d\n", (unsigned long long)(g_frames + 1), data_0209f208, due, prm,
                             ap[0] >> 12, ap[1] >> 12, ap[2] >> 12, *reinterpret_cast<const int32_t *>(ab + 0x440), mk ? "yes" : "no", mk ? mk[0x1d8] : -1, mk ? mk[0x1db] : 0,
                             mk ? *reinterpret_cast<const uint16_t *>(mk + 0x1d4) : 0, mk ? reinterpret_cast<const int32_t *>(mk + 0x5c)[0] >> 12 : 0,
                             mk ? reinterpret_cast<const int32_t *>(mk + 0x5c)[1] >> 12 : 0, mk ? reinterpret_cast<const int32_t *>(mk + 0x5c)[2] >> 12 : 0);
                int32_t *pp = reinterpret_cast<int32_t *>(static_cast<uint8_t *>(gPlayers[0]) + 0x5c);
                pp[0] = ap[0]; pp[1] = ap[1]; pp[2] = ap[2];
                int32_t *sp = reinterpret_cast<int32_t *>(static_cast<uint8_t *>(gPlayers[0]) + 0x98);   // (still: no speed carried over --
                sp[0] = 0; sp[3] = sp[4] = sp[5] = 0;                                                    //  it slid off ledges with the star)
                break;
            }
        }
    }
    // SM64DS_POS_TRACE=n (debugging): player one's position (world units) and whether on the ground, every n frames
    if (static const int pt = std::getenv("SM64DS_POS_TRACE") ? std::atoi(std::getenv("SM64DS_POS_TRACE")) : 0; pt > 0 && (g_frames + 1) % pt == 0) {
        extern void *gPlayers[];
        if (const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[0])) {
            const int32_t *pp = reinterpret_cast<const int32_t *>(pl + 0x5c);
            std::fprintf(stderr, "pos %d: %d %d %d air %d water %d surface %d yaw %d\n", (int)(g_frames + 1), pp[0] / 4096, pp[1] / 4096, pp[2] / 4096, pl[0x6de], pl[0x706],
                         *reinterpret_cast<const int32_t *>(pl + 0x664), (int)*reinterpret_cast<const int16_t *>(pl + 0x8e));   // (surface: daPly_c::mSurfaceType -- 13 the lobby's sun)
        }
    }
    // ... SM64DS_POS_TRACE_ALL: every player's, exact (the game's fixed point), to tell whether two runs are the same
    if (static const int pa = std::getenv("SM64DS_POS_TRACE_ALL") ? std::atoi(std::getenv("SM64DS_POS_TRACE_ALL")) : 0; pa > 0 && (g_frames + 1) % pa == 0) {
        extern int data_0209e650;   // (LevelRng: the actors' random state)
        extern uint8_t data_0209f43c[];   // (the dClipper: what is left out sleeps)
        extern int sm64ds_true_fov, sm64ds_true_aspect;
        extern int32_t data_0209b3ec_[12] __asm__("data_0209b3ec");
        auto sum = [](const void *q, size_t n) { uint32_t h = 2166136261u; for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t *>(q)[i]) * 16777619u; return (unsigned)h; };
        std::fprintf(stderr, "all %d random %08x view %08x clip %08x shape %d %d\n", (int)(g_frames + 1), (unsigned)data_0209e650, sum(data_0209b3ec_, 48),
                     sum(data_0209f43c + 4, 0x56), sm64ds_true_fov, sm64ds_true_aspect);
        extern void *gPlayers[];
        for (int k = 0; k < 4; ++k)
            if (const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[k])) {
                const int32_t *pp = reinterpret_cast<const int32_t *>(pl + 0x5c);
                std::fprintf(stderr, "all %d p%d: %d %d %d yaw %d\n", (int)(g_frames + 1), k + 1, pp[0], pp[1], pp[2], (int)*reinterpret_cast<const int16_t *>(pl + 0x8e));
            }
    }
    // SM64DS_ACTOR_DUMP=frame[,frame...] (debugging): every actor's id and position (world units) at those frames
    if (const char *ad = std::getenv("SM64DS_ACTOR_DUMP"); ad && [&] {
            for (const char *q = ad; q && *q; q = std::strchr(q, ',') ? std::strchr(q, ',') + 1 : nullptr)
                if (g_frames + 1 == (uint32_t)std::atoi(q)) return true;
            return false;
        }()) {
        int guard = 0;
        for (dActor_c *a = dActor_c::Next(nullptr); a && guard < 2048; a = dActor_c::Next(a), ++guard) {
            const uint8_t *ab = reinterpret_cast<const uint8_t *>(a);
            const int32_t *ap = reinterpret_cast<const int32_t *>(ab + 0x5c);
            const unsigned aid = *reinterpret_cast<const uint16_t *>(ab + 0xc);
            extern int ACTOR_DEBUG_NAMES[];
            const char *nm = aid < 0x188 ? reinterpret_cast<const char *>(static_cast<uintptr_t>(ACTOR_DEBUG_NAMES[aid])) : "?";
            std::fprintf(stderr, "actor %d id %u %s at %d %d %d param %08x area %d flags %08x\n", (int)(g_frames + 1), aid, nm ? nm : "?", (int)(ap[0] / 4096), (int)(ap[1] / 4096), (int)(ap[2] / 4096),
                         *reinterpret_cast<const uint32_t *>(ab + 8), static_cast<int>(static_cast<int8_t>(ab[0xcc])), *reinterpret_cast<const uint32_t *>(ab + 0xb0));
        }
        extern uint8_t gCapIconCounts[4], gCapIconRequestFlags[], gCapIconDispatchFlags[], gMapCapIconShown[];
        extern void *data_0209f3e8[];
        std::fprintf(stderr, "capicons counts %d %d %d request %02x %02x %02x dispatch %02x %02x %02x shown", gCapIconCounts[0], gCapIconCounts[1], gCapIconCounts[2],
                     gCapIconRequestFlags[0], gCapIconRequestFlags[1], gCapIconRequestFlags[2], gCapIconDispatchFlags[0], gCapIconDispatchFlags[1], gCapIconDispatchFlags[2]);
        for (int i = 0; i < 9; ++i) {
            std::fprintf(stderr, " %d", gMapCapIconShown[i]);
            if (const uint8_t *o = static_cast<const uint8_t *>(data_0209f3e8[i])) {
                const int32_t *op = reinterpret_cast<const int32_t *>(o + 0x5c);
                std::fprintf(stderr, "@%d,%d,%d", op[0] / 4096, op[1] / 4096, op[2] / 4096);
            }
        }
        std::fprintf(stderr, "\n");
    }
    if (const char *h = std::getenv("SM64DS_HIDE_P1"); h && g_frames >= static_cast<uint64_t>(std::atoll(h))) {   // (test runs: player 1 unseen from that frame -- silhouettes by difference)
        extern void *gPlayers[];
        if (gPlayers[0]) static_cast<uint8_t *>(gPlayers[0])[0x6f5] = 0;   // daPly_c::mOpacity
    }
    // SM64DS_SPAWN="actor,param,dx,dy,dz@frame" (scripted test runs): at that frame spawn
    // an actor at player one's position plus (dx, dy, dz) world units -- a power star
    // (178, star id | 0x40) to test collecting one; several separated by ';'
    for (const char *sp = std::getenv("SM64DS_SPAWN"); sp && *sp; sp = std::strchr(sp, ';') ? std::strchr(sp, ';') + 1 : nullptr) {   // (several: ';' between)
        unsigned actor = 0, param = 0, at = 0;
        int dx = 0, dy = 0, dz = 0, who = gLocalPlayerId;
        if (sp[0] == 'p' && sp[1] >= '0' && sp[1] <= '3' && sp[2] == ':') { who = sp[1] - '0'; sp += 3; }   // ("p1:...": by player 2)
        if (std::sscanf(sp, "%u,%x,%d,%d,%d@%u", &actor, &param, &dx, &dy, &dz, &at) == 6 && g_frames + 1 == at) {
            extern void *gPlayers[];
            if (const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[who])) {
                const int32_t *pos = reinterpret_cast<const int32_t *>(pl + 0x5c);
                sm64ds_Vector3 v{pos[0] + dx * 4096, pos[1] + dy * 4096, pos[2] + dz * 4096};
                void *a = dActor_c::Spawn(actor, param, reinterpret_cast<const Vector3 &>(v), nullptr, 0, -1);
                std::fprintf(stderr, "spawn %u: actor %u param %x -> %p\n", at, actor, param, a);
            }
        }
    }
    // SM64DS_DIE="lives,health@frame" (scripted test runs): at that frame set the lives left
    // and player one's health (0x880 full, 0x100 a wedge), so the next hit runs the game's
    // own death (and game over)
    // SM64DS_VS_SCORES="stars,coins;..." (scripted test runs): a VS match's counts, player by player, held all
    // through the match in every game (split players' games inherit it) -- so the results' winner, places and
    // poses can be seen without anyone playing
    if (const char *vs = std::getenv("SM64DS_VS_SCORES"); vs && g_meter_frame_seen()) {
        extern int8_t gNumStageStars[];
        extern short gNumCoins[];
        for (int p = 0; p < 4 && vs && *vs; ++p) {
            int s0 = 0, c0 = 0;
            if (std::sscanf(vs, "%d,%d", &s0, &c0) == 2) { gNumStageStars[p] = static_cast<int8_t>(s0); gNumCoins[p] = static_cast<short>(c0); }
            vs = std::strchr(vs, ';');
            if (vs) ++vs;
        }
    }
    // SM64DS_COINS="n@frame;..." (scripted test runs): at that frame set player one's coins (gNumCoins[0]) --
    // a course cleared with more than its record shows the HIGH SCORE banner
    for (const char *cp = std::getenv("SM64DS_COINS"); cp && *cp; cp = std::strchr(cp, ';') ? std::strchr(cp, ';') + 1 : nullptr) {   // (several: ";" between)
        int n = 0;
        unsigned at = 0;
        if (std::sscanf(cp, "%d@%u", &n, &at) == 2 && g_frames + 1 == at) {
            extern short gNumCoins[];
            gNumCoins[0] = static_cast<short>(n);
        }
    }
    for (const char *dp = std::getenv("SM64DS_DIE"); dp && *dp; dp = std::strchr(dp, ';') ? std::strchr(dp, ';') + 1 : nullptr) {   // (several: ";" between)
        int lives = 0;
        unsigned at = 0, health = 0;
        if (std::sscanf(dp, "%d,%x@%u", &lives, &health, &at) == 3 && g_frames + 1 == at) {
            extern int8_t gNumLives;
            extern int16_t gPlayerHealth[];
            gNumLives = static_cast<int8_t>(lives);
            gPlayerHealth[0] = static_cast<int16_t>(health);
            std::fprintf(stderr, "die %u: lives %d\n", at, lives);
        }
    }
    // SM64DS_AREA="area@frame" (scripted test runs): at that frame show that area of the stage
    // (ChangeArea: the room behind a door, as walking through it would)
    if (const char *ar = std::getenv("SM64DS_AREA")) {
        int area = 0;
        unsigned at = 0;
        if (std::sscanf(ar, "%d@%u", &area, &at) == 2 && g_frames + 1 == at) {
            ChangeArea(area);
            extern void *gPlayers[];   // (and player one's own room, dActor_c::mAreaId: the camera sets the shown area
            if (gPlayers[gLocalPlayerId]) static_cast<int8_t *>(gPlayers[gLocalPlayerId])[0xcc] = static_cast<int8_t>(area);   //  from it each frame)
        }
    }
    // SM64DS_POWER="wings,frames@frame" (scripted test runs): at that frame player one has the wing cap for that many
    // frames (daPly_c mHasWings, mPowerupTimer: the game's own update runs it down, blinks it and ends it)
    if (const char *pw = std::getenv("SM64DS_POWER")) {
        char kind[16] = {};
        unsigned n = 0, at = 0;
        if (std::sscanf(pw, "%15[a-z],%u@%u", kind, &n, &at) == 3 && g_frames + 1 == at) {
            extern void *gPlayers[];
            if (uint8_t *pl = static_cast<uint8_t *>(gPlayers[gLocalPlayerId]); pl && !std::strcmp(kind, "wings")) {
                pl[0x6ff] = 1;
                const uint16_t t = static_cast<uint16_t>(n);
                std::memcpy(pl + 0x6ae, &t, 2);
                std::fprintf(stderr, "power %u: %s for %u frames\n", at, kind, n);
            }
        }
    }
    // SM64DS_MSG="id@frame" (scripted test runs): at that frame player one is spoken to -- message id (hex) shown as a
    // talking actor shows it (Message::PrepareTalk, daPly_c::ShowMessage with the player as the speaker)
    if (const char *mp = std::getenv("SM64DS_MSG")) {
        unsigned id = 0, at = 0;
        static bool shown;   // (from that frame, the first the player can be spoken to)
        if (std::sscanf(mp, "%x@%u", &id, &at) == 2 && !shown && g_frames + 1 >= at && g_frames + 1 < at + 600) {
            extern void *gPlayers[];
            if (uint8_t *pl = static_cast<uint8_t *>(gPlayers[gLocalPlayerId])) {
                _ZN7Message11PrepareTalkEv();
                shown = _ZN7daPly_c11ShowMessageER7fBase_cjPK7Vector3hh(pl, pl, id, nullptr, 0, 0) != 0;
                if (shown) std::fprintf(stderr, "msg %u: message %x\n", static_cast<unsigned>(g_frames + 1), id);
            }
        }
    }
    // SM64DS_PLACE="x,y,z,angle@frame" (scripted test runs): at that frame put player one there
    // (game units; angle 65536 a turn, 0 facing +z)
    for (const char *pp_e = std::getenv("SM64DS_PLACE"); pp_e && *pp_e; pp_e = std::strchr(pp_e, ';') ? std::strchr(pp_e, ';') + 1 : nullptr) {   // (several: ";" between)
        int x = 0, y = 0, z = 0, ang = 0, who = gLocalPlayerId;
        unsigned at = 0;
        if (pp_e[0] == 'p' && pp_e[1] >= '0' && pp_e[1] <= '3' && pp_e[2] == ':') { who = pp_e[1] - '0'; pp_e += 3; }   // ("p1:...": player 2)
        if (std::sscanf(pp_e, "%d,%d,%d,%d@%u", &x, &y, &z, &ang, &at) == 5 && g_frames + 1 == at) {
            extern void *gPlayers[];
            if (uint8_t *pl = static_cast<uint8_t *>(gPlayers[who])) {
                int32_t *pp = reinterpret_cast<int32_t *>(pl + 0x5c);
                pp[0] = x * 4096; pp[1] = y * 4096; pp[2] = z * 4096;
                *reinterpret_cast<uint16_t *>(pl + 0x8e) = static_cast<uint16_t>(ang);
            }
        }
    }
    // SM64DS_GOTO="actor,dist@frame" (scripted test runs): at that frame put player one
    // dist world units in front of the first actor with that id (behind it when
    // negative), on its level, facing it -- to reach a boss without the route
    for (const char *gp = std::getenv("SM64DS_GOTO"); gp && *gp; gp = std::strchr(gp, ';') ? std::strchr(gp, ';') + 1 : nullptr) {
        unsigned actor = 0, at = 0;
        int dist = 0, who = gLocalPlayerId;
        if (gp[0] == 'p' && gp[1] >= '0' && gp[1] <= '3' && gp[2] == ':') { who = gp[1] - '0'; gp += 3; }   // ("p1:...": player 2)
        unsigned nth = 0;   // ("actor,dist,n@frame": the n-th of them, 0 the first)
        if ((std::sscanf(gp, "%u,%d,%u@%u", &actor, &dist, &nth, &at) == 4 || std::sscanf(gp, "%u,%d@%u", &actor, &dist, &at) == 3) && g_frames + 1 == at) {
            extern void *gPlayers[];
            uint8_t *pl = static_cast<uint8_t *>(gPlayers[who]);
            const dActor_c *found = dActor_c::FindWithActorID(actor, nullptr);
            for (unsigned i = 0; i < nth && found; ++i) found = dActor_c::FindWithActorID(actor, const_cast<dActor_c *>(found));
            const uint8_t *a = reinterpret_cast<const uint8_t *>(found);
            if (pl && a) {
                const int32_t *ap = reinterpret_cast<const int32_t *>(a + 0x5c);
                const uint16_t ay = *reinterpret_cast<const uint16_t *>(a + 0x8e);   // mAngleY
                const double r = ay * 3.14159265358979 / 32768.0;
                int32_t *pp = reinterpret_cast<int32_t *>(pl + 0x5c);
                pp[0] = ap[0] + static_cast<int32_t>(std::sin(r) * dist * 4096);
                pp[1] = ap[1] + 50 * 4096;
                pp[2] = ap[2] + static_cast<int32_t>(std::cos(r) * dist * 4096);
                // face the actor (DS angles: 0 faces +z, 0x4000 +x)
                const double fx = ap[0] - static_cast<double>(pp[0]), fz = ap[2] - static_cast<double>(pp[2]);
                const int16_t face = static_cast<int16_t>(std::atan2(fx, fz) * 32768.0 / 3.14159265358979);
                *reinterpret_cast<int16_t *>(pl + 0x8e) = face;
                func_02035860(pl + 0x380, pp);   // (its collision there too: daPly_c::mMeshClsn)
                reinterpret_cast<int32_t *>(pl + 0x98)[0] = 0; reinterpret_cast<int32_t *>(pl + 0xa8)[0] = 0;   // (still)
                coop_snap_later(who);   // (co-op: their camera put behind them, as after a door)
                std::fprintf(stderr, "goto %u: actor %u #%u at %d %d %d angle %d param %x\n", at, actor, nth, ap[0] >> 12, ap[1] >> 12, ap[2] >> 12, ay,
                             *reinterpret_cast<const uint32_t *>(a + 8));
            } else {
                std::fprintf(stderr, "goto %u: actor %u not found\n", at, actor);
            }
        }
    }
    // SM64DS_LIFT="dy@frame" (scripted test runs): at that frame raise player one dy world units
    // straight up, still -- a long fall wherever the level puts him
    if (const char *lf = std::getenv("SM64DS_LIFT")) {
        int dy = 0;
        unsigned at = 0;
        if (std::sscanf(lf, "%d@%u", &dy, &at) == 2 && g_frames + 1 == at) {
            extern void *gPlayers[];
            if (uint8_t *pl = static_cast<uint8_t *>(gPlayers[gLocalPlayerId])) {
                *reinterpret_cast<int32_t *>(pl + 0x60) += dy * 4096;
                *reinterpret_cast<int32_t *>(pl + 0x98) = 0;   // mHorzSpeed
                *reinterpret_cast<int32_t *>(pl + 0xa8) = 0;   // mVertSpeed
            }
        }
    }
    // SM64DS_PUT="x,y,z[,yaw]@frame" (scripted test runs): at that frame put player one at
    // that place (game units) facing yaw (DS angle: 0 faces +z, 16384 +x) -- any spot for a capture
    if (const char *pp = std::getenv("SM64DS_PUT")) {
        int x = 0, y = 0, z = 0, yaw = 0;
        unsigned at = 0;
        if ((std::sscanf(pp, "%d,%d,%d,%d@%u", &x, &y, &z, &yaw, &at) == 5 || (yaw = 0, std::sscanf(pp, "%d,%d,%d@%u", &x, &y, &z, &at) == 4)) &&
            g_frames + 1 == at) {
            extern void *gPlayers[];
            if (uint8_t *pl = static_cast<uint8_t *>(gPlayers[gLocalPlayerId])) {
                int32_t *p = reinterpret_cast<int32_t *>(pl + 0x5c);
                p[0] = x * 4096; p[1] = y * 4096; p[2] = z * 4096;
                *reinterpret_cast<int16_t *>(pl + 0x8e) = static_cast<int16_t>(yaw);
                std::fprintf(stderr, "put %u: %d %d %d\n", at, x, y, z);
            }
        }
    }
    // SM64DS_PUT_ON="[P:]what,dy@frame[;...]" (scripted test runs): at that frame put player one (or P) dy above a player
    // (what 1-4) or the first actor with that id (what >= 10: 269 a cap) -- Battle hits and pick-ups without walking there
    for (const char *e = std::getenv("SM64DS_PUT_ON"); e && *e; e = std::strchr(e, ';') ? std::strchr(e, ';') + 1 : "") {
        int what = 0, nth = 0, dy = 0, who = 1, ox = 0, oz = 0; unsigned at = 0;   // (what#n: that id's n-th actor, 0 the first; "P:..." moves player P;
        if (e[0] >= '1' && e[0] <= '4' && e[1] == ':') { who = e[0] - '0'; e += 2; }    //  "what,dy,dx,dz@f": that far to the side too)
        if (std::sscanf(e, "%d#%d,%d,%d,%d@%u", &what, &nth, &dy, &ox, &oz, &at) != 6 && (ox = oz = 0, std::sscanf(e, "%d#%d,%d@%u", &what, &nth, &dy, &at) != 4) &&
            (nth = 0, std::sscanf(e, "%d,%d,%d,%d@%u", &what, &dy, &ox, &oz, &at) != 5) && (ox = oz = 0, std::sscanf(e, "%d,%d@%u", &what, &dy, &at) != 3)) continue;
        if (g_frames + 1 != at) continue;
        extern void *gPlayers[];
        uint8_t *pl = static_cast<uint8_t *>(gPlayers[who == 1 ? gLocalPlayerId : who - 1]);
        const uint8_t *to = what >= 1 && what <= 4 ? static_cast<const uint8_t *>(gPlayers[what - 1]) : nullptr;
        if (what >= 10) {
            int i = 0;
            for (dActor_c *a = dActor_c::FindWithActorID(static_cast<unsigned>(what), nullptr); a; a = dActor_c::FindWithActorID(static_cast<unsigned>(what), a), ++i) {
                const int32_t *q = reinterpret_cast<const int32_t *>(reinterpret_cast<const uint8_t *>(a) + 0x5c);
                std::fprintf(stderr, "put-on %u: actor %d #%d at %d %d %d (param %08x)\n", at, what, i, q[0] >> 12, q[1] >> 12, q[2] >> 12,
                             *reinterpret_cast<const uint32_t *>(reinterpret_cast<const uint8_t *>(a) + 8));
                if (i == nth) to = reinterpret_cast<const uint8_t *>(a);
            }
        }
        if (!pl || !to) { std::fprintf(stderr, "put-on %u: %d not found\n", at, what); continue; }
        int32_t *p = reinterpret_cast<int32_t *>(pl + 0x5c);
        const int32_t *q = reinterpret_cast<const int32_t *>(to + 0x5c);
        p[0] = q[0] + ox * 4096; p[1] = q[1] + dy * 4096; p[2] = q[2] + oz * 4096;
        *reinterpret_cast<int32_t *>(pl + 0x98) = 0; *reinterpret_cast<int32_t *>(pl + 0xa8) = 0;
        if (ox || oz) *reinterpret_cast<int16_t *>(pl + 0x8e) = static_cast<int16_t>(std::lround(std::atan2(-double(ox), -double(oz)) * (32768.0 / 3.14159265358979)));   // (facing it)
        std::fprintf(stderr, "put-on %u: %d (%d %d %d)\n", at, what, q[0] >> 12, q[1] >> 12, q[2] >> 12);
    }
    // SM64DS_ACTOR_SET="actor,offset,bytes,value@frame[;...]" (scripted test runs): at that
    // frame write value into the first actor with that id (e.g. Bowser's mHealth or
    // mState) -- to reach a boss's defeat without playing the fight
    if (const char *as = std::getenv("SM64DS_ACTOR_SET")) {
        for (const char *q = as; q && *q;) {
            unsigned actor = 0, off = 0, bytes = 0, at = 0;
            int value = 0;
            if (std::sscanf(q, "%u,%x,%u,%d@%u", &actor, &off, &bytes, &value, &at) == 5 && g_frames + 1 == at) {
                if (uint8_t *a = reinterpret_cast<uint8_t *>(dActor_c::FindWithActorID(actor, nullptr))) {
                    if (bytes == 1) a[off] = static_cast<uint8_t>(value);
                    else if (bytes == 2) *reinterpret_cast<int16_t *>(a + off) = static_cast<int16_t>(value);
                    else *reinterpret_cast<int32_t *>(a + off) = value;
                    std::fprintf(stderr, "actor-set %u: actor %u +%x = %d\n", at, actor, off, value);
                }
            }
            q = std::strchr(q, ';');
            if (q) ++q;
        }
    }
    // SM64DS_POS_TRACE=N: player one's position, level and camera yaw every N frames (route scripting)
    static const int pos_every = std::getenv("SM64DS_POS_TRACE") ? std::atoi(std::getenv("SM64DS_POS_TRACE")) : 0;
    if (pos_every > 0 && g_frames % pos_every == 0) {
        extern void *gPlayers[];
        extern void *gCamera;
        extern int8_t gCurrentSublevel;
        if (const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId])) {
            const int32_t *pos = reinterpret_cast<const int32_t *>(pl + 0x5c);
            const int16_t yaw = gCamera ? *reinterpret_cast<const int16_t *>(static_cast<const uint8_t *>(gCamera) + 0x17c) : 0;
            extern uint8_t *gRunningKuppaScript;
            extern uint16_t gKuppaScriptFrame;
            extern uint8_t data_0209d660;   // a message box is open
            extern int8_t gCurrentAreaId;
            std::fprintf(stderr, "pos %llu: %.0f %.0f %.0f level %d area %d camyaw %d script %x@%u msg %u rate %d paused %d\n", (unsigned long long)(g_frames + 1), pos[0] / 4096.0,
                         pos[1] / 4096.0, pos[2] / 4096.0, (int)gCurrentSublevel, (int)gCurrentAreaId, (int)yaw,
                         (unsigned)(uintptr_t)gRunningKuppaScript, (unsigned)gKuppaScriptFrame, (unsigned)data_0209d660,
                         data_0208ee44_dbg(), (int)gGamePaused);
            if (static const bool vy = std::getenv("SM64DS_POS_VY") != nullptr; vy && gPlayers[gLocalPlayerId]) {   // debugging: the speeds, accel, state
                const uint8_t *pb = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId]);
                std::fprintf(stderr, "   vy %d accel %d horz %d ang %d motion %d sub %d\n", *reinterpret_cast<const int32_t *>(pb + 0xa8),
                             *reinterpret_cast<const int32_t *>(pb + 0x9c), *reinterpret_cast<const int32_t *>(pb + 0x98),
                             (int)*reinterpret_cast<const int16_t *>(pb + 0x8e), (int)*reinterpret_cast<const int16_t *>(pb + 0x94), sm64ds_native_sub_dbg());
            }
            extern int32_t g_stick_y_dbg();
            std::fprintf(stderr, "   swim %d stick_y %d pitch %d yaw %d\n", sm64ds_player_swimming(gPlayers[gLocalPlayerId]), g_stick_y_dbg(),
                         (int)*reinterpret_cast<const int16_t *>(pl + 0x8c), (int)*reinterpret_cast<const int16_t *>(pl + 0x8e));
        }
    }
    static const bool heap_trace = std::getenv("GAME_HEAP_TRACE") != nullptr;
    if (heap_trace && g_frames == 1) {
        extern uint8_t data_ov002_0211094c[], data_ov002_0211095c[], data_ov002_0210e7d8[], data_ov002_0210e3a0[],
            data_ov002_0210d9a8[], data_ov002_0210da48[];
        extern uint8_t data_ov002_0210da28[], data_ov002_02110954[], data_ov002_0211093c[], data_ov002_02110944[];
        auto fid = [](const uint8_t *p) { return (unsigned)(p[0] | p[1] << 8); };
        std::fprintf(stderr, "handles: da28 %p id %x | 02110954 %p id %x | 0211094c id %x 0211095c id %x 0211093c id %x 02110944(anim) id %x\n",
                     (void *)data_ov002_0210da28, fid(data_ov002_0210da28), (void *)data_ov002_02110954, fid(data_ov002_02110954),
                     fid(data_ov002_0211094c), fid(data_ov002_0211095c), fid(data_ov002_0211093c), fid(data_ov002_02110944));
        std::fprintf(stderr, "handles: star %p %p ply %p %p d9a8 %p da48 %p\n", (void *)data_ov002_0211094c,
                     (void *)data_ov002_0211095c, (void *)data_ov002_0210e7d8, (void *)data_ov002_0210e3a0,
                     (void *)data_ov002_0210d9a8, (void *)data_ov002_0210da48);
        extern void *data_020a0ea0;
        extern void *_ZN6Memory14defaultHeapPtrE;
        std::fprintf(stderr, "heap names: &data_020a0ea0 %p &Memory::defaultHeapPtr %p\n", (void *)&data_020a0ea0,
                     (void *)&_ZN6Memory14defaultHeapPtrE);
    }
    if (heap_trace) {   // the default heap: pointer, its vtable word, and the vtable's first slots
        extern void *data_020a0ea0;
        const uint32_t h = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(data_020a0ea0));
        uint32_t vt = 0, s0 = 0, s1 = 0, s2 = 0;
        if (h) std::memcpy(&vt, reinterpret_cast<const void *>(static_cast<uintptr_t>(h)), 4);
        if (vt > 0x1000 && vt < 0x10000000) {
            const uint32_t *v = reinterpret_cast<const uint32_t *>(static_cast<uintptr_t>(vt));
            s0 = v[0]; s1 = v[1]; s2 = v[2];
        }
        std::fprintf(stderr, "heap %llu: default %08x vtable %08x [%x %x %x ...]\n", (unsigned long long)g_frames + 1, h, vt, s0, s1, s2);
    }
    if (std::getenv("SM64DS_MENU_STATES")) {   // debugging: the title menu's state machines as they change
        static int last[3] = {-9, -9, -9};
        int now[3] = {-1, -1, -1};
        if (const uint8_t *w = data_ov007_0210342c)
            for (int i = 0; i < 3; ++i) {
                uint32_t st; std::memcpy(&st, w + 4 + 4 * i, 4);
                if (st) { int16_t c; std::memcpy(&c, reinterpret_cast<const void *>(static_cast<uintptr_t>(st)), 2); now[i] = c; }
            }
        if (std::memcmp(now, last, sizeof now)) {
            std::fprintf(stderr, "menu states %llu: %d %d %d\n", (unsigned long long)g_frames, now[0], now[1], now[2]);
            std::memcpy(last, now, sizeof now);
        }
    }
    static const bool star_trace = std::getenv("GAME_STAR_TRACE") != nullptr;
    if (star_trace) {   // the title menu's models: scale of WORK->model and WORK->figure->model
        extern uint8_t *data_ov007_0210342c;
        if (const uint8_t *w = data_ov007_0210342c) {
            auto rd = [](uint32_t a) { uint32_t v; std::memcpy(&v, reinterpret_cast<const void *>(static_cast<uintptr_t>(a)), 4); return v; };
            const uint32_t wa = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(w));
            const uint32_t m0 = rd(wa + 0xf4), fig = rd(wa + 0x100), m1 = fig ? rd(fig + 4) : 0;
            extern uint32_t data_ov007_02103448, data_ov007_02103444;
            const uint32_t comps = m1 ? rd(m1) : 0, xf = comps ? rd(comps + 0xc) : 0;
            std::fprintf(stderr, "  particle block %08x..%08x used %x | figure comps %08x transforms %08x bone0 r0 %x %x %x t %x %x %x\n",
                         data_ov007_02103448, data_ov007_02103448 + 0x3c00, data_ov007_02103444, comps, xf,
                         xf ? rd(xf) : 0, xf ? rd(xf + 4) : 0, xf ? rd(xf + 8) : 0, xf ? rd(xf + 36) : 0, xf ? rd(xf + 40) : 0, xf ? rd(xf + 44) : 0);
            std::fprintf(stderr, "star %llu: model %08x scale %x %x %x | figure model %08x scale %x %x %x\n",
                         (unsigned long long)g_frames + 1, m0, m0 ? rd(m0 + 0x40) : 0, m0 ? rd(m0 + 0x44) : 0, m0 ? rd(m0 + 0x48) : 0,
                         m1, m1 ? rd(m1 + 0x40) : 0, m1 ? rd(m1 + 0x44) : 0, m1 ? rd(m1 + 0x48) : 0);
        }
    }
    // SM64DS_DIVERGE=<file> (native-rate checks): at the end of every DS step -- the update at 30, the
    // DS step's last sub-step natively -- player one's state and every actor's place, so a run at 30 and
    // the same input natively can be compared step by step (port/tools/diverge.py) for outcomes that
    // depend on the step size
    if (static FILE *dv = std::getenv("SM64DS_DIVERGE") ? std::fopen(std::getenv("SM64DS_DIVERGE"), "w") : nullptr; dv) {
        static unsigned last_step = ~0u;
        if (sm64ds_native_step() != last_step && sm64ds_native_step_end()) {
            last_step = sm64ds_native_step();
            extern void *gPlayers[];
            extern int8_t gCurrentSublevel;
            if (const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[gLocalPlayerId])) {
                auto i32 = [&](int o) { return *reinterpret_cast<const int32_t *>(pl + o); };
                const uintptr_t st = *reinterpret_cast<const uint32_t *>(pl + 0x370);
                std::fprintf(dv, "P %u %d %d %d %d %d %d %d %ld %u %llu\n", last_step, (int)gCurrentSublevel, i32(0x5c), i32(0x60), i32(0x64),
                             i32(0x98), i32(0xa8), (int)*reinterpret_cast<const int16_t *>(pl + 0x8e),
                             (long)((intptr_t)st - (intptr_t)(uintptr_t)data_ov002_0210ffec) / 0x18, (unsigned)pl[0x6e5], (unsigned long long)g_frames + 1);
            }
            if (last_step % 15 == 0) {
                int guard = 0;
                for (dActor_c *a = dActor_c::Next(nullptr); a && guard < 2048; a = dActor_c::Next(a), ++guard) {
                    const uint8_t *ab = reinterpret_cast<const uint8_t *>(a);
                    const int32_t *ap = reinterpret_cast<const int32_t *>(ab + 0x5c);
                    std::fprintf(dv, "A %u %u %d %d %d\n", last_step, (unsigned)*reinterpret_cast<const uint16_t *>(ab + 0xc), ap[0] >> 12, ap[1] >> 12, ap[2] >> 12);
                }
            }
            std::fflush(dv);   // (the guest's files are not closed at the end of a run)
        }
    }
    if (!sm64ds_link_waiting()) ++g_live_frames;
    return (uint32_t)++g_frames;
}

// ---- file handles made before the asset table ----------------------------------
// SharedFilePtr's constructor stores func_02018a24(id): the asset-handle table
// entry for an ov0 handle. The host runs overlay TUs' static constructors at
// module start, before InitializeAssetHandleTable has built that table (on the
// DS they run when the overlay loads, after), so those handles are noted here
// and resolved again when the table is ready -- the order the DS has.
namespace {
struct PendingHandle { uint16_t *file_id; unsigned id; };
std::vector<PendingHandle> &pending_handles() { static std::vector<PendingHandle> v; return v; }
bool g_asset_table_ready;
}  // namespace
extern "C" unsigned int func_02018a24(unsigned int);
extern "C" void host_note_file_handle(void *handle, unsigned int id) {
    if (!g_asset_table_ready && id < 0x8000)   // archive ids (0x8000+) need no table
        pending_handles().push_back({static_cast<uint16_t *>(handle), id});   // SharedFilePtr::fileID at +0
}
extern "C" void host_asset_table_ready(void) {
    g_asset_table_ready = true;
    for (const PendingHandle &h : pending_handles()) *h.file_id = static_cast<uint16_t>(func_02018a24(h.id));
    if (std::getenv("GAME_OVERLAY_TRACE"))
        std::fprintf(stderr, "asset table ready: %zu early file handles resolved\n", pending_handles().size());
    pending_handles().clear();
}

// ---- the host app's interface ---------------------------------------------------
// Buttons as the DS numbers them: A B Select Start Right Left Up Down R L (KEYINPUT
// bits 0-9) and X Y (bits 10-11, which the ARM7 reports through 0x027fffa8, where
// bit 15 is the lid -- kept open). Both are active-low.
void write_keys(uint32_t keys) {
    reg16(0x04000130) = static_cast<uint16_t>(~keys & 0x03FF);
    *reinterpret_cast<volatile uint16_t *>(0x027fffa8u) = static_cast<uint16_t>((~keys & 0x0C00) | 0x2000);
}
extern "C" int func_0203da9c(void);
extern "C" uint8_t gGamePaused, data_0209f20c, gVsExitScreenActive;
using rt::g_cam_n; using rt::g_cam_depth; using rt::g_cam_cur; using rt::g_cam_have; using rt::g_cam_save;   // (split_cam's, rt/split_cam.cpp: read-only)
using rt::g_scope_on; using rt::g_scope_entry; using rt::cam_scene; using rt::bt_cam_behind;
using rt::g_battle; using rt::g_battle_lives; using rt::g_battle_n; using rt::g_battle_time; using rt::bt_course;   // (rt/vs_flow.cpp: VS Battle's settings, read-only)
// (vs_flow's clock, rt/vs_flow.cpp: battle, rt/battle.cpp since step 15, clears it through vs_flow.h's rt::rw reference)
using rt::g_vs_local;   // (rt/vs_flow.cpp: read-only)
// (vs_flow's quit-from-rematch flag: split_cam, rt/split_cam.cpp since step 16, sets it through vs_flow.h's writable reference)
using rt::bt_new_match;   // (rt/battle.cpp: each Battle level load: the last match's state and star spots cleared)
extern "C" int sm64ds_battle_on(void);
using rt::g_hit_seq; using rt::g_got_seq; using rt::rumble_state;   // (rt/rumble_fx.cpp: battle and present use them)
extern "C" uint8_t data_0209f498[];   // (ControllerInput[4], 0x18 each)
// The same in every mode (the tongue and the eggs snapped to particular angles -- the D-pad's
// ways kept under the analogue stick): Yoshi's tongue, spit and fire breath (St_YoshiPower_Init) and a throw of what's
// held (St_Throw_Init) leave the way the stick points, he facing it at once; the DS left them along the way he was
// turning from. SM64DS_DS_AIM (or SM64DS_EGG_DS_AIM): the DS's
// Display -> Play as on the DS (game_ds_play, each step): the port's own play changes outside VS Battle -- the aims
// below, the tongue's reach and its full-reach catch, the stick's dive rule, the swim turn's rate, the camera's keep
// and held yaw -- give the DS's
static bool g_ds_play;
EXPORT("game_ds_play") void game_ds_play(uint32_t on) { g_ds_play = on != 0; }
static bool ds_aim() { static const bool on = std::getenv("SM64DS_DS_AIM") || std::getenv("SM64DS_EGG_DS_AIM"); return on; }
static bool ds_play_aim() { return g_ds_play && !sm64ds_battle_on(); }   // (VS Battle keeps the stick's aims)
// The read-only views port/game/rt/runtime.h declares for the area files: the clock
// and Play as on the DS stay here, written only by game_frame and game_ds_play
namespace rt { const uint64_t &g_frames = ::g_frames; const bool &g_ds_play = ::g_ds_play; }
namespace rt { volatile uint16_t &reg16(uint32_t a) { return ::reg16(a); } }   // (for the area files)
// (SM64DS_DS_TONGUE, replaying a game played before 0d06b40: the tongue and throws as then -- the stick's way at once in
//  Battle only, the DS's reach for food -- the eggs as now)
static bool ds_tongue() { static const bool on = std::getenv("SM64DS_DS_TONGUE") != nullptr; return on; }
extern "C" void sm64ds_stick_aim(void *pl) {
    if (!pl || ds_aim() || ds_play_aim() || (ds_tongue() && !sm64ds_battle_on())) return;
    uint8_t *p = static_cast<uint8_t *>(pl);
    const int k = p[0x6d8] & 3;   // (mPlayerNo)
    if (*reinterpret_cast<const int16_t *>(data_0209f498 + k * 0x18 + 8) < 0x600) return;   // (ControllerInput::mag: the stick near the middle)
    const int16_t want = *reinterpret_cast<const int16_t *>(p + 0x6d2);   // (mDesiredAngleY)
    *reinterpret_cast<int16_t *>(p + 0x8e) = want;
    *reinterpret_cast<int16_t *>(p + 0x94) = want;
}
// The tongue's reach for something to eat (daPly_c::func_ov002_020d708c): within 20 degrees of his facing (the DS's
// 50 helped the D-pad's eight ways; with the stick it took things well off to the side)
extern "C" int sm64ds_tongue_full_reach(void) { return !ds_play_aim(); }
extern "C" int sm64ds_tongue_cone(void) { return ds_aim() || ds_tongue() || ds_play_aim() ? 0x238e : 0xE39; }
extern "C" uint8_t gGameMode;
extern "C" int8_t gCurrentSublevel;
extern "C" int sm64ds_coop_watch(int pid);   // (co-op: a player out of the course watches a teammate: who, or -1)
extern void *gCamera;   // dCamera_c (d_camera.cpp)
using rt::g_vs_col; using rt::kVsIconRamp;   // (rt/vs_colours.cpp: read-only here; coop and present read them)
extern "C" unsigned short func_0203dae4(int idx);
extern "C" uint8_t data_020a1040[];

using rt::g_mg_press_at; using rt::g_obj_group; using rt::mg_pad;   // (rt/minigames.cpp: present and game_input use them)

EXPORT("game_input") void game_input(uint32_t keys, int32_t touch_x, int32_t touch_y, uint32_t touch_down) {
    touchless_title(keys, touch_down != 0);
    mg_pad(keys, touch_x, touch_y, touch_down);
    // Touchless mode: Select does nothing in play (on the DS it pauses straight into the
    // Controller Modes page, a touch screen's page)
    if (sm64ds_touchless && g_meter_frame_seen()) keys &= ~0x04u;
    write_keys(keys);
    arm7_set_touch(touch_x, touch_y, touch_down != 0);
    static const bool trace = std::getenv("GAME_INPUT_TRACE") != nullptr;
    if (trace && (keys || touch_down)) {
        uint32_t frame;
        uint16_t flags, rkeys, tx, ty, tt;
        std::memcpy(&frame, data_020a1040, 4);
        std::memcpy(&tx, data_020a1040 + 4, 2); std::memcpy(&ty, data_020a1040 + 6, 2); std::memcpy(&tt, data_020a1040 + 8, 2);
        std::memcpy(&flags, data_020a1040 + 0xc, 2); std::memcpy(&rkeys, data_020a1040 + 0xe, 2);
        std::fprintf(stderr, "input: host keys %03x pen %d %d,%d | KEYINPUT %04x XY %04x | record frame %u keys %03x touch %u %u,%u flags %04x | idx %d keys %03x\n",
                     keys, touch_down, touch_x, touch_y, reg16(0x04000130), *reinterpret_cast<volatile uint16_t *>(0x027fffa8u),
                     frame, rkeys, tt, tx, ty, flags, func_0203da9c(), func_0203dae4(func_0203da9c()));
        if (const uint8_t *w = data_ov007_0210342c) {
            std::fprintf(stderr, "  menu states:");
            for (int i = 0; i < 3; ++i) {
                uint32_t sp; std::memcpy(&sp, w + 4 + 4 * i, 4);
                if (!sp) continue;
                const uint8_t *st = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(sp));
                int16_t cur, req, prev; int32_t work; uint32_t ticks;
                std::memcpy(&cur, st, 2); std::memcpy(&req, st + 2, 2); std::memcpy(&work, st + 4, 4);
                std::memcpy(&prev, st + 10, 2); std::memcpy(&ticks, st + 12, 4);
                std::fprintf(stderr, " [%d] cur %d req %d work %d prev %d ticks %u", i, cur, req, work, prev, ticks);
            }
            std::fprintf(stderr, "\n");
        }
    }
}
extern "C" int32_t data_0209b3ec[12];      // the view matrix (Matrix4x3, 20.12 fixed point)
// flags: bit 0 the camera arrows shown, bit 1 a widescreen view, bit 2 lives and stars on the main screen,
// bit 3 the whole map (sm64ds_map_fit), bit 4 touchless, bit 5 the clipper's shadow margin,
// bits 22-23 the draw distance (sm64ds_draw_far: 1 << n), bit 24 the stick's vertical swapped while
// swimming, bit 25 while aiming a cannon (sm64ds_stick_apply)
// flags bits 8-21: the right stick's vertical, -4096..4096 (+ up) biased by 4096 (sm64ds_cam_pitch)
// Go to level: the sublevel to load once in play (-1 none)
EXPORT("game_warp") void game_warp(int32_t sublevel) { g_pending_warp = sublevel; }
static bool g_sub_refresh = false;   // this refresh is one of the host's extra ones (native 120)
using rt::coop_meter_restore;   // (coop's, rt/coop.cpp since step 19: its rt:: forwarder)
extern "C" int sm64ds_coop_bubble(int k);
extern "C" void _ZN3OAM4LoadEv();   // OAM::Load
using rt::coop_own_hud;   // (co-op: this picture's player -- its own 2D, their meter and lives) (coop's, rt/coop.cpp
using rt::coop_lives_swap_in;   // (coop's, rt/coop.cpp since step 19: its rt:: forwarder)
using rt::coop_lives_swap_out;   // (coop's, rt/coop.cpp since step 19: its rt:: forwarder)
static int g_view_who;   // (game_vs_view: whose part is being drawn -- 0 outside a view pass)
static bool g_view_pass;   // VS as one game: another player's picture being drawn (game_vs_view): the main loop only draws
using rt::g_native_on; using rt::g_native_sub; using rt::g_native_odd; using rt::g_native_step;   // (rt/native.cpp: read-only here)
using rt::native_converted;   // (native's, rt/native.cpp: its rt:: forwarder; the camera chain asks it)

EXPORT("game_subframe") uint32_t game_subframe() {
    // (in a course in play only -- its HUD drawn lately: a load or a scene's fade keeps the DS's refreshes)
    if (!g_cur || !(g_native > 2 && data_0208ee44 == 2 && g_native_on && g_meter_frame_seen())) return (uint32_t)g_frames;
    g_sub_refresh = true;
    run_subframe_hardware();
    g_sub_refresh = false;
    g_next = g_cur;
    game_rt_host_loop();
    return (uint32_t)g_frames;
}
// ---- split screen as ONE game: a picture per player (phase 3) ------------------------------------
// After a DS step (player 1's picture drawn as ever), player k's: their camera swapped in as them, every
// actor's place in that camera and whether it is in view worked out again (dActor_c::BeforeBehavior's
// clip, sm64ds_reclip_actor), then one pass of the main loop that only draws (as native 120's
// in-between refreshes: no pads, lists, link or sound; nothing that advances while drawing), its
// triangles presented -- and the hi-res picture built while they are the local player. The 2D's OAM
// staging is kept as player 1's left it.
extern "C" void sm64ds_reclip_actor(void *actor);
extern "C" void sm64ds_cam_render(void *cam);
extern void *gCamera;
EXPORT("game_present_hires") uint32_t game_present_hires();
extern "C" void *sm64ds_wipe6(void);   // (d_s_stage_methods.cpp hostfix: the screen-wide wipe slot)
EXPORT("game_vs_view") uint32_t game_vs_view(uint32_t k) {
    if (!g_cur || g_cam_depth || static_cast<int>(k) <= 0 || static_cast<int>(k) >= g_cam_n || !g_cam_have[k] || !gCamera) return 0;
    static uint8_t oam_a[0x800], oam_b[0x800];
    std::memcpy(oam_a, data_0209e674, sizeof oam_a);   // (uint32_t[]: 0x800 bytes each, ntr::OAM_N)
    std::memcpy(oam_b, data_0209ea74, sizeof oam_b);
    // (co-op: a player out of the course sees a teammate's picture -- drawn as that teammate's)
    const int watch = sm64ds_coop_watch(static_cast<int>(k));
    const int who = watch >= 0 ? watch : static_cast<int>(k);
    g_view_who = static_cast<int>(k);   // (the part's own player: a co-op message shows only in its owner's group's parts)
    // (the scope as this picture's player has it: the wipe set for the pass, player 1's put back after)
    extern int data_0209d4b0;
    extern uint8_t data_0209f274;
    const int wipe_was = data_0209d4b0;
    const uint8_t scope_was = data_0209f274;
    const uint16_t win_was = reg16(0x04000050);
    uint32_t entry_was[2] = {};
    const bool scope_here = g_scope_on[who] && g_scope_entry;
    void *const w6 = sm64ds_wipe6();
    if (w6) std::memcpy(entry_was, static_cast<uint8_t *>(w6) + 4, 8);
    const int fall_level = scope_here ? -1 : vs_fall_wipe_level(who);
    if (w6 && fall_level >= 0) {   // (this player's own fall: their circle, at its level, held still for the pass)
        data_0209d4b0 = static_cast<int>(reinterpret_cast<uintptr_t>(w6));
        reinterpret_cast<int32_t *>(static_cast<uint8_t *>(w6) + 4)[0] = fall_level;
        reinterpret_cast<int32_t *>(static_cast<uint8_t *>(w6) + 4)[1] = 0;
        data_0209f274 = 0;
    } else if (scope_here) {
        data_0209d4b0 = static_cast<int>(reinterpret_cast<uintptr_t>(g_scope_entry));
        reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(g_scope_entry) + 4)[0] = 0xc00;
        reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(g_scope_entry) + 4)[1] = 0;
        data_0209f274 = 1;
    } else if (w6 && data_0209d4b0 == static_cast<int>(reinterpret_cast<uintptr_t>(w6))) {
        // (player 1's -- aiming, or the circle closing when they fall out of the course (St_Respawn_Main: only the
        //  local player's starts it): not in this picture)
        data_0209d4b0 = 0;
        reg16(0x04000050) = 0;
        data_0209f274 = 0;
    }
    sm64ds_cam_swap_in(who, gCamera);
    coop_lives_swap_in();
    // its view into the matrices the clip and the drawing read -- those only: its sprites (a cannon's crosshair, the look's
    // arrows) went out with player 1's own, over their picture
    extern int data_0209e664, data_0209e668, data_0209e66c, data_0209e670;   // (OAM's counts: sprites and affine sets, a screen each)
    const int oam_n[4] = {data_0209e664, data_0209e668, data_0209e66c, data_0209e670};
    sm64ds_cam_render(gCamera);
    std::memcpy(data_0209e674, oam_a, sizeof oam_a);
    std::memcpy(data_0209ea74, oam_b, sizeof oam_b);
    data_0209e664 = oam_n[0]; data_0209e668 = oam_n[1]; data_0209e66c = oam_n[2]; data_0209e670 = oam_n[3];
    if (static const bool tr = std::getenv("SM64DS_VIEW_TRACE") != nullptr; tr) {   // (debugging: each picture's camera)
        const int32_t *la = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gCamera) + 0x80);
        const int32_t *ps = reinterpret_cast<const int32_t *>(static_cast<const uint8_t *>(gCamera) + 0x8c);
        const void *tgt = *reinterpret_cast<void *const *>(static_cast<const uint8_t *>(gCamera) + 0x110);
        extern void *gPlayers[];
        std::fprintf(stderr, "view %u f%llu: look %d %d %d pos %d %d %d target %s\n", k, (unsigned long long)g_frames, la[0] >> 12, la[1] >> 12, la[2] >> 12,
                     ps[0] >> 12, ps[1] >> 12, ps[2] >> 12, tgt == gPlayers[k] ? "own" : tgt == gPlayers[0] ? "P1" : "other");
    }
    int guard = 0;
    for (dActor_c *a = dActor_c::Next(nullptr); a && guard < 4096; a = dActor_c::Next(a), ++guard) sm64ds_reclip_actor(a);
    // the VBlank that wakes the main loop for this pass, its count kept: the game's own updates keep their pace
    extern int data_0209d514;
    const int vblanks = data_0209d514;
    data_0209d514 = 1 << 20;
    size_t n_before = 0;
    uint64_t swaps_before = 0;
    ntr::gx_frame_polygons(n_before, &swaps_before);
    ntr::gx_presented_keep();
    g_view_pass = true;
    g_sub_refresh = true;
    run_subframe_hardware();
    g_sub_refresh = false;
    g_next = g_cur;
    game_rt_host_loop();
    size_t n_after = 0;
    uint64_t swaps_after = 0;
    ntr::gx_frame_polygons(n_after, &swaps_after);
    // no new 3D frame (the main loop was not waiting for that VBlank): the presented triangles are still player
    // 1's -- hand nothing, the player's part keeps its last picture (it flicked to player 1's view)
    // (co-op: a hurt player's picture shows its own meter -- this pass's sprites, which the hardware gets only at the
    //  next VBlank, loaded now; player 1's put back after)
    static uint8_t hw_oam[0x1000];   // (the hardware's and the port's second 128: ntr::OAM_SIZE)
    const bool own_oam = coop_own_hud() && swaps_after != swaps_before;
    if (own_oam) {
        std::memcpy(hw_oam, reinterpret_cast<void *>(static_cast<uintptr_t>(0x07000000u)), sizeof hw_oam);
        _ZN3OAM4LoadEv();
    }
    const uint32_t hp = swaps_after != swaps_before ? game_present_hires() : 0;
    if (own_oam) std::memcpy(reinterpret_cast<void *>(static_cast<uintptr_t>(0x07000000u)), hw_oam, sizeof hw_oam);
    ntr::gx_presented_restore();   // (player 1's frame presented again: a refresh with no new 3D shows it, not this one)
    if (static const bool tr = std::getenv("SM64DS_VIEW_TRACE") != nullptr; tr && swaps_after == swaps_before)
        std::fprintf(stderr, "view %u f%llu: no new frame, skipped\n", k, (unsigned long long)g_frames);
    g_view_pass = false;
    g_view_who = 0;
    coop_meter_restore();   // (co-op: player 1's meter back)
    coop_lives_swap_out();
    data_0209d4b0 = wipe_was;   // (the scope: player 1's again)
    data_0209f274 = scope_was;
    reg16(0x04000050) = win_was;
    if (w6) std::memcpy(static_cast<uint8_t *>(w6) + 4, entry_was, 8);
    data_0209d514 = vblanks;
    sm64ds_cam_swap_out(gCamera);
    sm64ds_cam_render(gCamera);   // (player 1's view matrices back: the next step's clip and sounds work from them)
    // ... and every actor's in-view flags as player 1's camera sees them again: at native 60/120 player 1's
    // in-between pictures only draw, with the flags as the last reclip left them -- another camera's, so
    // things blinked in and out of player 1's part (a lot of flickering)
    for (dActor_c *a = dActor_c::Next(nullptr); a && guard < 8192; a = dActor_c::Next(a), ++guard) sm64ds_reclip_actor(a);
    std::memcpy(data_0209e674, oam_a, sizeof oam_a);
    std::memcpy(data_0209ea74, oam_b, sizeof oam_b);
    return hp;
}

// ---- Mario's 3D minigames: both screens every step ----------------------------------------------
// They draw their two screens in turn, a frame each (the DS has one 3D engine), so each moves every second frame -- seen side
// by side at one moment (Interface -> Seamless minigames) the sky stood still and then went twice as far. Before the step's own
// refresh (the host's game_step), one more that only draws, as another player's picture is made (game_vs_view): the other
// screen, of the same moment. The 3D is shown a frame after it is drawn: this refresh shows the last step's first drawing and
// the step's own its second. The game's turns go on by themselves (two a step). The picture drawn last, or 0 (none now)
extern "C" int sm64ds_two_turns();   // (mg_gap_games.cpp: such a game on, in play)
EXPORT("game_mg_turn") uint32_t game_mg_turn() {
    if (!g_cur || !sm64ds_two_turns()) return 0;
    extern int data_0209d514;
    const int vblanks = data_0209d514;
    g_view_pass = g_sub_refresh = true;
    run_subframe_hardware();
    g_sub_refresh = false;
    g_next = g_cur;
    game_rt_host_loop();
    g_view_pass = false;
    data_0209d514 = vblanks;
    return sm64ds_two_turns() ? game_present_hires() : 0;
}

// Headless bring-up: run n frames (wasmtime --invoke game_run <module> n).
// GAME_INPUT="press:MASK@F+D;tap:X,Y@F+D;..." -- scripted input for headless
// runs (the app's --press / --tap), so a wasmtime run can reach any scene.
struct ScriptedInput { bool tap; uint32_t keys; int x, y; uint32_t frame, frames; };
std::vector<ScriptedInput> scripted_input() {
    std::vector<ScriptedInput> v;
    const char *e = std::getenv("GAME_INPUT");
    for (const char *q = e; q && *q;) {
        ScriptedInput s{false, 0, 0, 0, 0, 6};
        if (!std::strncmp(q, "press:", 6)) {
            char *end;
            s.keys = (uint32_t)std::strtoul(q + 6, &end, 0);
            std::sscanf(end, "@%u+%u", &s.frame, &s.frames);
        } else if (!std::strncmp(q, "tap:", 4)) {
            s.tap = true;
            std::sscanf(q + 4, "%d,%d@%u+%u", &s.x, &s.y, &s.frame, &s.frames);
        }
        v.push_back(s);
        q = std::strchr(q, ';');
        if (q) ++q;
    }
    return v;
}

EXPORT("game_run") uint32_t game_run(uint32_t n) {
    if (const char *t = std::getenv("GAME_TRAP_LAUNCHER_SAVE")) g_dbg_trap_at = (unsigned)std::atoi(t);
    const std::vector<ScriptedInput> script = scripted_input();
    uint32_t f = 0;
    for (uint32_t i = 0; i < n; ++i) {
        if (!script.empty()) {
            uint32_t keys = 0;
            int tx = 0, ty = 0;
            bool down = false;
            for (const ScriptedInput &s : script) {
                if (g_frames + 1 < s.frame || g_frames + 1 >= s.frame + s.frames) continue;
                if (s.tap) { down = true; tx = s.x; ty = s.y; } else keys |= s.keys;
            }
            game_input(keys, tx, ty, down);
        }
        f = game_frame();
        if (!f) break;
        if (std::getenv("GAME_TRACE_FRAMES") && i >= 440) {
            size_t pn = 0; uint64_t sw = 0;
            ntr::gx_frame_polygons(pn, &sw);
            std::fprintf(stderr, "trace %u: swaps %llu polys %zu POWCNT %04x DISPCAPCNT %08x DISPCNT %08x/%08x\n", i + 1,
                         (unsigned long long)sw, pn, (unsigned)reg16(0x04000304), (unsigned)reg32(0x04000064),
                         (unsigned)reg32(0x04000000), (unsigned)reg32(0x04001000));
        }
        if (i < 4 || (i + 1) % 30 == 0) {
            size_t polys = 0;
            uint64_t swaps = 0;
            ntr::gx_frame_polygons(polys, &swaps);
            extern uint32_t data_020a0db0[], data_0209d50c[];
            if (i == 2) std::fprintf(stderr, "game_rt: launcher saves so far %u\n", g_dbg_launcher_saves);
            std::fprintf(stderr, "game_rt: frame %u  loop %u step %u  3D frame %zu polys (%llu swaps)  DISPCNT %08x/%08x  BRIGHT %04x/%04x  BLD %04x:%02x/%04x:%02x  IE %08x\n", f,
                         data_020a0db0[0], data_0209d50c[0], polys, (unsigned long long)swaps, (unsigned)reg32(0x04000000), (unsigned)reg32(0x04001000),
                         (unsigned)reg16(0x0400006C), (unsigned)reg16(0x0400106C), (unsigned)reg16(0x04000050), (unsigned)reg16(0x04000054),
                         (unsigned)reg16(0x04001050), (unsigned)reg16(0x04001054), (unsigned)reg32(REG_IE));
        }
    }
    return f;
}

EXPORT("game_debug_trap_launcher_save") void game_debug_trap_launcher_save(uint32_t n) { g_dbg_trap_at = n; }
EXPORT("game_debug_launcher_saves") uint32_t game_debug_launcher_saves() { return g_dbg_launcher_saves; }

// Both screens as the DS shows them, from the software renderers (2D engine
// scan-out, the presented 3D frame over BG0 when DISPCNT routes it there,
// sprites on top), to <dir>/top.bmp and bottom.bmp. POWCNT bit 15 says which
// engine drives the top screen. For checking without a window.
extern "C" void *data_ov007_0210344c;
extern "C" void *data_ov007_02103450[];
extern "C" uint8_t data_020918c4[], data_020916d8[], data_020914e0[];
extern "C" void DecompressLZ16(void *src, void *dst);
EXPORT("game_shot") void game_shot() {
    const bool verbose = std::getenv("GAME_SHOT_VERBOSE") != nullptr;
    if (std::getenv("GAME_LOGO_CHECK")) {   // the boot logo's tiles: VRAM vs a fresh decode of their source
        const uint32_t size = (data_020918c4[1] | data_020918c4[2] << 8 | data_020918c4[3] << 16);
        std::vector<uint8_t> ref(size + 16);
        DecompressLZ16(data_020918c4, ref.data());
        const uint8_t *v = reinterpret_cast<const uint8_t *>(0x06010000u);
        unsigned bad = 0, first = ~0u;
        for (uint32_t i = 0; i < size; ++i)
            if (v[i] != ref[i]) { if (first == ~0u) first = i; ++bad; }
        std::fprintf(stderr, "logo check: %u bytes, %u differ (first at %#x)\n", size, bad, first);
        for (uint32_t i = first; bad && i < first + 16 && i < size; ++i) std::fprintf(stderr, " %02x/%02x", v[i], ref[i]);
        if (bad) std::fprintf(stderr, "\n");
        const uint32_t msize = (data_020916d8[1] | data_020916d8[2] << 8 | data_020916d8[3] << 16);
        std::vector<uint8_t> mref(msize + 16);
        DecompressLZ16(data_020916d8, mref.data());
        const uint32_t cnt = *reinterpret_cast<volatile uint16_t *>(0x04000008u), disp = *reinterpret_cast<volatile uint32_t *>(0x04000000u);
        const uint8_t *mv = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(
            0x06000000u + ((disp >> 27) & 7) * 0x10000u + ((cnt >> 8) & 0x1F) * 0x800u));
        unsigned mbad = 0;
        for (uint32_t i = 0; i < msize; ++i) mbad += mv[i] != mref[i];
        std::fprintf(stderr, "logo map: %u bytes at %p, %u differ\n", msize, (const void *)mv, mbad);
        for (int ty = 10; ty <= 13; ++ty) {
            std::fprintf(stderr, "map row %2d:", ty);
            for (int tx = 8; tx <= 20; ++tx) std::fprintf(stderr, " %04x", mv[(ty * 32 + tx) * 2] | mv[(ty * 32 + tx) * 2 + 1] << 8);
            std::fprintf(stderr, "\n");
        }
        for (int k = 0; k < 2; ++k) {
            const int px = k ? 140 : 98, py = k ? 96 : 94;
            const uint16_t se = mv[((py / 8) * 32 + px / 8) * 2] | mv[((py / 8) * 32 + px / 8) * 2 + 1] << 8;
            const unsigned tile = se & 0x3FF, fx = px & 7, fy = py & 7;
            const uint8_t byte = reinterpret_cast<const uint8_t *>(0x06010000u)[tile * 32 + fy * 4 + fx / 2];
            const unsigned idx = (fx & 1) ? byte >> 4 : byte & 15;
            const uint16_t col = *reinterpret_cast<volatile uint16_t *>(0x05000000u + ((se >> 12) * 16 + idx) * 2);
            std::fprintf(stderr, "probe (%d,%d): se %04x tile %u idx %u colour %04x backdrop %04x DISPCNT %08x\n", px, py, se, tile, idx, col,
                         *reinterpret_cast<volatile uint16_t *>(0x05000000u), *reinterpret_cast<volatile uint32_t *>(0x04000000u));
        }
        std::fprintf(stderr, "scroll BG0 %04x,%04x\n", *reinterpret_cast<volatile uint16_t *>(0x04000010u), *reinterpret_cast<volatile uint16_t *>(0x04000012u));
        std::fprintf(stderr, "palette 14-15 (VRAM/source):");
        for (int i = 0; i < 32; ++i) {
            const uint16_t v = *reinterpret_cast<volatile uint16_t *>(0x050001c0u + i * 2);
            const uint16_t r = data_020914e0[i * 2] | data_020914e0[i * 2 + 1] << 8;
            std::fprintf(stderr, " %04x/%04x", v, r);
        }
        std::fprintf(stderr, "\n");
        unsigned hist[16] = {};
        for (uint32_t i = 0; i < size; ++i) { ++hist[ref[i] & 15]; ++hist[ref[i] >> 4]; }
        std::fprintf(stderr, "tile index histogram:");
        for (int i = 0; i < 16; ++i) std::fprintf(stderr, " %d:%u", i, hist[i]);
        std::fprintf(stderr, "\n");
        for (uint32_t i = 0; i < msize && i < 0x800; i += 2) {
            const uint16_t se = mref[i] | mref[i + 1] << 8;
            if (se) std::fprintf(stderr, "%04x ", se);
        }
        std::fprintf(stderr, "\n");
    }
    if (verbose) {
        ntr::vram_dump();
        for (int e = 0; e < 2; ++e) {
            const uint32_t r = e ? 0x04001000u : 0x04000000u, oam = e ? 0x07000400u : 0x07000000u;
            std::fprintf(stderr, "engine %c DISPCNT %08x BG %04x %04x %04x %04x BLD %04x %04x %04x WIN %04x %04x\n", 'A' + e,
                         (unsigned)reg32(r), reg16(r + 8), reg16(r + 10), reg16(r + 12), reg16(r + 14), reg16(r + 0x50),
                         reg16(r + 0x52), reg16(r + 0x54), reg16(r + 0x48), reg16(r + 0x4A));
            for (int n = 0; n < 128; ++n) {
                const uint16_t a0 = reg16(oam + n * 8), a1 = reg16(oam + n * 8 + 2), a2 = reg16(oam + n * 8 + 4);
                if ((a0 & 0x300) == 0x200) continue;
                std::fprintf(stderr, "  obj %3d: %04x %04x %04x\n", n, a0, a1, a2);
            }
        }
        if (std::getenv("GAME_SHOT_OV007")) {   // the title menu's particle manager (only while ov007 is loaded)
            std::fprintf(stderr, "ov007 particles: manager %p systems %p %p\n", data_ov007_0210344c,
                         data_ov007_02103450[0], data_ov007_02103450[1]);
            if (const uint8_t *m = static_cast<const uint8_t *>(data_ov007_0210344c)) {
                uint32_t texs; uint16_t ntex, ndef;
                std::memcpy(&texs, m + 0x20, 4); std::memcpy(&ndef, m + 0x24, 2); std::memcpy(&ntex, m + 0x26, 2);
                std::fprintf(stderr, "  defs %u textures %u at %08x\n", ndef, ntex, texs);
                for (unsigned i = 0; i < ntex && i < 8; ++i) {
                    uint32_t e[5];
                    std::memcpy(e, reinterpret_cast<const void *>(static_cast<uintptr_t>(texs + i * 0x14)), 0x14);
                    std::fprintf(stderr, "  tex %u: res %08x texel %08x pltt %08x params %08x wh %08x\n", i, e[0], e[1], e[2], e[3], e[4]);
                }
            }
        }
        std::fprintf(stderr, "VRAMCNT raw: %08x %08x %04x\n", (unsigned)reg32(0x04000240), (unsigned)reg32(0x04000244),
                     (unsigned)reg16(0x04000248));
    }
    static ntr::Framebuffer a, b, l3;
    render_3d_layer(l3);
    ntr::ppu_render(ntr::ENGINE_A, a, &l3);
    ntr::ppu_render(ntr::ENGINE_B, b, nullptr);
    const bool a_on_top = reg16(0x04000304) & 0x8000;
    const char *dir = std::getenv("GAME_SHOT_DIR");
    std::string d = dir ? dir : std::string(PORT_REPO_ROOT) + "/build";
    {   // the presented 3D frame on its own, over black
        static ntr::Framebuffer g3;
        for (auto &row : g3.px) for (auto &px : row) px = 0xFF000000u;
        ntr::gx_render_frame(g3);
        ntr::ppu_write_bmp((d + "/3d.bmp").c_str(), g3);
        size_t n = 0;
        const ntr::GxTriangle *t = ntr::gx_frame_polygons(n);
        float x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
        for (size_t i = 0; i < n; ++i)
            for (const auto &v : t[i].v) { x0 = std::min(x0, v.x); x1 = std::max(x1, v.x); y0 = std::min(y0, v.y); y1 = std::max(y1, v.y); }
        if (verbose) std::fprintf(stderr, "game_shot: 3D frame %zu polys, screen x %.0f..%.0f y %.0f..%.0f\n", n, x0, x1, y0, y1);
        if (verbose) {
            struct G { uint64_t key; uint32_t pa; int n; float x0, x1, y0, y1; };
            std::vector<G> gs;
            for (size_t i = 0; i < n; ++i) {
                G *g = nullptr;
                for (auto &e : gs) if (e.key == t[i].tex_key && e.pa == t[i].polyattr) g = &e;
                if (!g) { gs.push_back({t[i].tex_key, t[i].polyattr, 0, 1e9f, -1e9f, 1e9f, -1e9f}); g = &gs.back(); }
                ++g->n;
                for (const auto &v : t[i].v) { g->x0 = std::min(g->x0, v.x); g->x1 = std::max(g->x1, v.x); g->y0 = std::min(g->y0, v.y); g->y1 = std::max(g->y1, v.y); }
            }
            for (auto &g : gs)
                std::fprintf(stderr, "  group tex %016llx attr %08x: %d tris, x %.0f..%.0f y %.0f..%.0f\n", (unsigned long long)g.key, g.pa, g.n, g.x0, g.x1, g.y0, g.y1);
        }
        if (const char *want = std::getenv("NTR_TEX_DUMP")) {   // one polygon ID's texture, decoded
            const unsigned wid = (unsigned)std::strtoul(want, nullptr, 0);
            for (size_t i = 0; i < n; ++i) {
                if (((t[i].polyattr >> 24) & 63) != wid || !t[i].tex) continue;
                static ntr::Framebuffer tb;
                for (auto &row : tb.px) for (auto &px : row) px = 0xFF404040u;
                for (int y = 0; y < t[i].th && y < 192; ++y)
                    for (int x = 0; x < t[i].tw && x < 256; ++x) tb.px[y][x] = t[i].tex[y * t[i].tw + x] | 0xFF000000u;
                ntr::ppu_write_bmp((d + "/tex.bmp").c_str(), tb);
                std::fprintf(stderr, "tex dump: id %02x teximage %08x %dx%d\n", wid, t[i].teximage, t[i].tw, t[i].th);
                break;
            }
        }
        for (size_t i = 0; verbose && i < n; ++i) {
            const unsigned id = (t[i].polyattr >> 24) & 63;
            if (id < 0x23 || id > 0x25) continue;
            std::fprintf(stderr, "  id %02x:", id);
            for (const auto &v : t[i].v) std::fprintf(stderr, " (%.1f %.1f z%.3f w%.3f c%08x)", v.x, v.y, v.z, v.w, v.color);
            std::fprintf(stderr, "\n");
        }
        for (size_t i = 0; verbose && i < n && i < 3; ++i)
            for (const auto &v : t[i].v)
                std::fprintf(stderr, "  v x %.1f y %.1f z %.4f w %.4f  eye %.2f %.2f %.2f\n", v.x, v.y, v.z, v.w, v.ex, v.ey, v.ez);
    }
    ntr::ppu_write_bmp((d + "/top.bmp").c_str(), a_on_top ? a : b);
    ntr::ppu_write_bmp((d + "/bottom.bmp").c_str(), a_on_top ? b : a);
}

// Run n frames, then shoot (wasmtime --invoke game_run_shot <module> n).
EXPORT("game_run_shot") uint32_t game_run_shot(uint32_t n) {
    const uint32_t f = game_run(n);
    game_shot();
    return f;
}

// the course HUD drew within the last 3 frames: in play (HiresPresent::play, sm64ds_cam_pitch)
int g_meter_frame_seen() { return g_live_frames - g_meter_frame <= 3; }

// whether any course 0..14 has a star (the pause page's course arrows show only then)
static bool sm64ds_any_course_star() {
    extern uint8_t data_0209cab4[];
    for (int c = 0; c < 15; ++c)
        if (data_0209cab4[c]) return true;
    return false;
}

extern "C" int func_0202a958(void);
int sm64ds_minimap_scale() { return func_0202a958(); }   // (SM64DS_MAP_INFO)
// runtime.h's views and forwarders of statics still here, for the area files (defined last: every one declared above)
namespace rt {
const bool &g_view_pass = ::g_view_pass;
const bool &g_sub_refresh = ::g_sub_refresh;
const uint64_t &g_live_frames = ::g_live_frames;
bool sm64ds_any_course_star() { return ::sm64ds_any_course_star(); }
bool ds_aim() { return ::ds_aim(); }
bool ds_play_aim() { return ::ds_play_aim(); }
void dScene_c_StartSceneFade(uint32_t s, uint32_t p, uint16_t c) { ::dScene_c_StartSceneFade(s, p, c); }
const int &g_view_who = ::g_view_who;
const bool &g_test_warped = ::g_test_warped;
void render_3d_layer(ntr::Framebuffer &fb) { ::render_3d_layer(fb); }
}
