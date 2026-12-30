// The Mac renderer's shared state: dynamic resolution's cap, the GPU's
// time, the 3D pass's samples, and the GPU stall guard. Declared in game_renderer.h.
#include "renderer/metal/game_renderer.h"

// (g_dyn_scale: core/app/pacing.cpp)
std::atomic<bool> g_crack_dump{false};   // (SM64DS_CRACK_RING: the J key)
double g_perf_gpu = 0, g_perf_gpu_max = 0;   // SM64DS_PERF: the window's GPU time (ms)
int g_perf_gpu_n = 0;   // VS as one game: every player's (their sounds come out of this one game)

// the 3D pass's samples a pixel (4: its edges smoothed; SM64DS_MSAA=1/2/4 -- testing)
NSUInteger g_msaa() { static const NSUInteger n = std::getenv("SM64DS_MSAA") ? (NSUInteger)std::clamp(std::atoi(std::getenv("SM64DS_MSAA")), 2, 8) : 4; return n; }
// ---- the GPU stall guard -------------------------------------------------------------
// The whole Mac once froze in a Battle match: the GPU stopped finishing the game's frames, the
// queue filled and the game stopped in [queue commandBuffer], and WindowServer -- drawing the screen on
// the same GPU -- missed its watchdog for 40 s and was killed (everything closed, a fresh login). Every
// frame's command buffer is counted (gpu_track); if the GPU makes no progress on them for
// SM64DS_GPU_STALL seconds (6; 0 off), the game says what it last drew and quits -- its GPU work goes
// with it and the Mac carries on.
std::atomic<int> g_gpu_pending{0};
std::atomic<double> g_gpu_progress_at{0};   // (the last frame finished, or when the GPU went busy from idle)
char g_gpu_what[2][768];                    // (what the last frames drew -- written on the main thread, two by turns)
std::atomic<int> g_gpu_what_i{0};
std::atomic<int> g_gpu_slow{0};             // (frames in a row the GPU took over 1.5 s on: crawling, not stopped)
std::atomic<double> g_gpu_slow_s{0};
void gpu_note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void gpu_note(const char *fmt, ...) {
    const int i = 1 - g_gpu_what_i.load();
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(g_gpu_what[i], sizeof g_gpu_what[i], fmt, ap);
    va_end(ap);
    g_gpu_what_i = i;
}
void gpu_track(id<MTLCommandBuffer> cb) {   // (before its commit)
    if (g_gpu_pending.fetch_add(1) == 0) g_gpu_progress_at = plat::now();
    [cb addCompletedHandler:^(id<MTLCommandBuffer> b) {
        g_gpu_progress_at = plat::now();
        g_gpu_pending.fetch_sub(1);
        const double took = b.GPUEndTime - b.GPUStartTime;
        if (took > 1.5) { ++g_gpu_slow; g_gpu_slow_s = took; } else g_gpu_slow = 0;
        if (b.status == MTLCommandBufferStatusError) {
            static std::atomic<int> said{0};
            if (said++ < 8) std::fprintf(stderr, "sm64ds: GPU error: %s\n", b.error.localizedDescription.UTF8String ?: "?");
        }
    }];
}
void gpu_guard_start() {
    const char *e = std::getenv("SM64DS_GPU_STALL");
    const double limit = e ? std::atof(e) : 6.0;
    if (limit <= 0) return;
    std::thread([limit] {
        for (;;) {
            usleep(250000);
            const int pending = g_gpu_pending.load();
            const double stuck = pending > 0 ? plat::now() - g_gpu_progress_at.load() : 0;
            const bool crawl = g_gpu_slow.load() >= 3;   // (three frames of 1.5 s and more: the screen as good as stopped too)
            if (stuck < limit && !crawl) continue;
            char msg[1200];
            if (crawl)
                std::snprintf(msg, sizeof msg, "sm64ds: the GPU took %.1f s a frame, %d frames running -- quitting so the Mac does not "
                              "freeze. Last frame: %s\n", g_gpu_slow_s.load(), g_gpu_slow.load(), g_gpu_what[g_gpu_what_i.load()]);
            else
                std::snprintf(msg, sizeof msg, "sm64ds: the GPU finished nothing for %.1f s (%d frames waiting) -- quitting so the Mac does "
                              "not freeze. Last frame: %s\n", stuck, pending, g_gpu_what[g_gpu_what_i.load()]);
            std::fputs(msg, stderr);
            const std::string repo_log = std::string(SM64DS_REPO_ROOT) + "/build/gpu_stall.log";
            FILE *f = std::fopen(repo_log.c_str(), "a");
            if (!f) if (const char *h = std::getenv("HOME")) f = std::fopen((std::string(h) + "/Library/Logs/sm64ds_gpu_stall.log").c_str(), "a");
            if (f) {
                const time_t now = time(nullptr);
                char ts[32];
                std::strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S ", localtime(&now));
                std::fputs(ts, f); std::fputs(msg, f); std::fclose(f);
            }
            _exit(75);
        }
    }).detach();
}

uint32_t g_pack_gen, g_ui_gen;   // the packs reloaded (player 1's renderer checks them; the others follow)

// GameRenderer's own implementation: its properties (layout, swapped, follow3D, corner) made here; every method is in a
// category file (game_renderer.h lists them).
@implementation GameRenderer
@end
