// The DS 2D engines drawn by the host (ntr::PpuJob): the guest's ppu2.cpp built natively, reading
// the guest's memory, both engines at once in bands of lines on all cores. In the guest they ran one after
// the other inside the single-threaded recompiled game, ~5.5 ms of each 2D frame.
// SM64DS_PPU_SERIAL=1: one engine after the other, whole, here too.

#define NTR_PPU_HOST 1
#include "core/layout/layout.h"
#include "../../../../ntr/ppu2.cpp"

#include "game_guest.h"
#include "core/settings/settings.h"
#include "platform/platform.h"   // plat::tasks

namespace ntr {
const uint8_t *g_ppu_base;
namespace {
const PpuJob *g_job;
const uint8_t *at(uint32_t a) { return a ? g_ppu_base + a : nullptr; }
}  // namespace
// what the guest's VRAM mapping said (vram.cpp), for this job
const uint8_t *vram_bg_ext_pltt(int engine, int slot) { return at(g_job->bg_ext[engine & 1][slot & 3]); }
const uint8_t *vram_obj_ext_pltt(int engine) { return at(g_job->obj_ext[engine & 1]); }
const uint8_t *vram_bank(int index) { return index >= 0 && index < 4 ? at(g_job->bank[index]) : nullptr; }
}  // namespace ntr

struct w2c_sm64ds {
    w2c_game *instance;
};

extern "C" struct w2c_sm64ds *sm64ds_host_create(w2c_game *inst) {
    static w2c_sm64ds h;
    h.instance = inst;
    return &h;
}

// the VS link (port/game/link.h): netlink.cpp carries the game's packets
int32_t netlink_guest(uint8_t *guest, uint32_t op, uint32_t a, uint32_t b);
extern "C" u32 w2c_sm64ds_link(struct w2c_sm64ds *h, u32 op, u32 a, u32 b) {
    return static_cast<u32>(netlink_guest(w2c_game_memory(h->instance)->data, op, a, b));
}

extern "C" void w2c_sm64ds_ppu(struct w2c_sm64ds *h, u32 job_addr) {
    using namespace ntr;
    uint8_t *base = w2c_game_memory(h->instance)->data;
    g_ppu_base = base;
    PpuJob job;
    std::memcpy(&job, base + job_addr, sizeof job);
    g_job = &job;
    std::memcpy(ppu_hud_oam, job.hud_oam, sizeof ppu_hud_oam);
    ppu_play_margins = job.pad;
    ppu_win_lines = job.win_lines ? reinterpret_cast<const uint32_t *>(base + job.win_lines) : nullptr;
    // Display -> Widescreen HUD: at the edges -- the picture's own: 16:9's, or with Widescreen's Fill a wider view's
    // (g_view_tall bits 31 and 26: its low bits how many times 16:9 it is, of 4096), up to 32:9
    int side = WIDE_M;
    if (g_set.hud_wide && (g_view_tall >> 26 & 0x21) == 0x21)
        side = std::clamp((int)std::ceil(((g_view_tall & 0x3FFFFFF) / 4096.0 * H * 16 / 9 - W) / 2 - 0.02), WIDE_M, WIDE_MAX);
    ppu_hud_shift = g_set.widescreen && g_set.hud_wide ? side : 0;
    for (int e = 0; e < 2; ++e)
        if (job.wide[e]) reinterpret_cast<WideMargins *>(base + job.wide[e])->m = (ppu_play_margins >> e) & 1 ? side : WIDE_M;
    auto fb = [&](int e) -> Framebuffer & { return *reinterpret_cast<Framebuffer *>(base + job.fb[e]); };
    auto l3 = [&](int e) { return job.layer3d[e] ? reinterpret_cast<const Framebuffer *>(base + job.layer3d[e]) : nullptr; };
    auto tl = [&](int e) { return job.tiles[e] ? reinterpret_cast<TileRefs *>(base + job.tiles[e]) : nullptr; };
    auto wd = [&](int e) { return job.wide[e] ? reinterpret_cast<WideMargins *>(base + job.wide[e]) : nullptr; };
    static const bool serial = std::getenv("SM64DS_PPU_SERIAL") != nullptr;
    if (serial) {   // as the guest does: one engine, then the other
        for (int e = 0; e < 2; ++e) ppu_render(e ? ENGINE_B : ENGINE_A, fb(e), l3(e), job.hires != 0, tl(e), wd(e));
    } else {
    // bands of lines, both engines', all at once: engine A (the 3D screen, the HUD) costs the most,
    // so it has more of them
    constexpr int kBandsA = 8, kBandsB = 4, kBands = kBandsA + kBandsB;
    static int16_t affine[kBands][40][4];
    bool lines[2];
    for (int e = 0; e < 2; ++e) lines[e] = ppu_render_prep(e ? ENGINE_B : ENGINE_A, fb(e), tl(e), wd(e));
    std::memset(affine, 0, sizeof affine);
    auto band = [&](size_t k) {
        const int e = k < (size_t)kBandsA ? 0 : 1, n = e ? kBandsB : kBandsA, i = e ? (int)k - kBandsA : (int)k;
        if (!lines[e]) return;
        ppu_render_band(e ? ENGINE_B : ENGINE_A, fb(e), l3(e), job.hires != 0, tl(e), wd(e), H * i / n, H * (i + 1) / n, affine[k]);
    };
    plat::tasks().parallel_for(kBands, band, plat::Priority::inherit);
    for (int k = 0; k < kBands; ++k) {   // each band's affine matrices (every line writes the same ones)
        TileRefs *t = tl(k < kBandsA ? 0 : 1);
        if (!t) continue;
        for (int l = 0; l < 40; ++l)
            if (affine[k][l][0] | affine[k][l][1] | affine[k][l][2] | affine[k][l][3]) std::memcpy(t->affine[l], affine[k][l], sizeof t->affine[l]);
    }
    }
    if (std::getenv("SM64DS_PPU_HASH")) {   // debugging: each engine's picture and tiles, hashed
        auto fnv = [](const void *p, size_t n) {
            uint64_t h = 1469598103934665603ull;
            for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t *>(p)[i]) * 1099511628211ull;
            return h;
        };
        static unsigned calls = 0;
        std::fprintf(stderr, "ppuhash %u: %016llx %016llx %016llx %016llx\n", calls++, (unsigned long long)fnv(&fb(0), sizeof(Framebuffer)),
                     (unsigned long long)fnv(&fb(1), sizeof(Framebuffer)), (unsigned long long)(tl(0) ? fnv(tl(0), sizeof(TileRefs)) : 0),
                     (unsigned long long)(tl(1) ? fnv(tl(1), sizeof(TileRefs)) : 0));
    }
    g_job = nullptr;
}
