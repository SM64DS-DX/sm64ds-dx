// The DS 2D engines drawn by the host (ntr::PpuJob): the guest's ppu2.cpp built natively, reading
// the guest's memory, both engines at once in bands of lines on all cores. In the guest they ran one after
// the other inside the single-threaded recompiled game, ~5.5 ms of each 2D frame.
// SM64DS_PPU_SERIAL=1: one engine after the other, whole, here too.

#include <algorithm>
#include <cmath>
#include <vector>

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

// An engine's picture kept: nearly every refresh the 2D is the last one's again (a course's HUD and map, any menu at
// rest), and the two engines' drawing is ~10 ms of work over the cores. Everything the drawing reads is the 2D hardware's
// -- registers, palettes, VRAM, OAM -- the job and the 3D layer: where all of it is as it was when the same buffers were
// last drawn into (they are nobody else's to write), they hold the picture already. SM64DS_PPU_ALWAYS=1: drawn all the
// same; SM64DS_PPU_CHECK=1: drawn all the same and compared with what was kept
namespace {
struct Kept {
    struct Span { uint32_t at, n; };
    uint32_t fb = 0;                 // the picture's buffer (a player's own set: a few)
    int engine = 0;
    std::vector<uint32_t> job;       // the job as this engine sees it
    std::vector<Span> spans;
    std::vector<uint8_t> bytes;      // the spans' as drawn from, one after another
    // the same again? If not, kept as it is now
    bool same(const uint8_t *base, std::vector<uint32_t> &&j, std::vector<Span> &&sp) {
        size_t n = 0;
        for (const Span &x : sp) n += x.n;
        bool as_was = j == job && n == bytes.size() && sp.size() == spans.size();
        for (size_t i = 0; as_was && i < sp.size(); ++i) as_was = sp[i].at == spans[i].at && sp[i].n == spans[i].n;
        if (!as_was) bytes.assign(n, 0);
        job = std::move(j); spans = std::move(sp);
        size_t o = 0;
        for (const Span &x : spans) {   // (each whole: what changed is copied, and only that)
            if (!as_was || std::memcmp(&bytes[o], base + x.at, x.n)) { as_was = false; std::memcpy(&bytes[o], base + x.at, x.n); }
            o += x.n;
        }
        return as_was;
    }
};
std::vector<Kept> g_kept;

bool kept_picture(int e, const uint8_t *base, const ntr::PpuJob &job) {
    static const bool always = std::getenv("SM64DS_PPU_ALWAYS") != nullptr;
    if (always || !job.fb[e]) return false;
    auto k = std::find_if(g_kept.begin(), g_kept.end(), [&](const Kept &x) { return x.fb == job.fb[e] && x.engine == e; });
    if (k == g_kept.end()) {
        if (g_kept.size() >= 16) g_kept.clear();
        k = g_kept.insert(g_kept.end(), Kept{});
        k->fb = job.fb[e]; k->engine = e;
    }
    const ntr::Engine2D &en = ntr::kE[e];
    std::vector<uint32_t> j = {job.layer3d[e], job.tiles[e], job.wide[e], job.hires, job.obj_ext[e], job.pad, job.win_lines, (uint32_t)ntr::ppu_hud_shift,
                               job.wide[e] ? reinterpret_cast<const ntr::WideMargins *>(base + job.wide[e])->m : 0};
    for (int i = 0; i < 2; ++i) { j.push_back((uint32_t)job.hud_oam[e][i]); j.push_back((uint32_t)(job.hud_oam[e][i] >> 32)); }
    for (uint32_t a : job.bg_ext[e]) j.push_back(a);
    std::vector<Kept::Span> sp = {{en.reg, 0x70}, {en.pltt, 0x400}, {en.oam, 0x400}, {(uint32_t)ntr::OAM_MORE + (uint32_t)e * 0x400, 0x400}, {en.bgvram, e ? 0x20000u : 0x80000u}, {en.objvram, e ? 0x20000u : 0x40000u}};
    for (uint32_t a : job.bg_ext[e]) if (a) sp.push_back({a, 0x2000});
    if (job.obj_ext[e]) sp.push_back({job.obj_ext[e], 0x2000});
    if (job.win_lines) sp.push_back({job.win_lines, (uint32_t)ntr::H * 4});
    if (job.layer3d[e]) sp.push_back({job.layer3d[e], (uint32_t)sizeof(ntr::Framebuffer)});
    uint32_t dispcnt;
    std::memcpy(&dispcnt, base + en.reg, 4);
    if (((dispcnt >> 16) & 3) >= 2) { k->job.clear(); return false; }   // (a VRAM bank shown whole: drawn each time)
    return k->same(base, std::move(j), std::move(sp));
}
}  // namespace

struct w2c_sm64ds {
    w2c_game *instance;
};

extern "C" struct w2c_sm64ds *sm64ds_host_create(w2c_game *inst) {
    static w2c_sm64ds h;
    h.instance = inst;
    g_kept.clear();   // (another game's memory)
    return &h;
}

// the VS link (port/game/link.h): netlink.cpp carries the game's packets
int32_t netlink_guest(uint8_t *guest, uint32_t op, uint32_t a, uint32_t b);
extern "C" u32 w2c_sm64ds_link(struct w2c_sm64ds *h, u32 op, u32 a, u32 b) {
    return static_cast<u32>(netlink_guest(w2c_game_memory(h->instance)->data, op, a, b));
}

// the 3D layer at the DS's size (gx_host.cpp)
void gx_host_fill(uint8_t *base, uint32_t tris, uint32_t n, uint32_t to);
extern "C" void w2c_sm64ds_gx(struct w2c_sm64ds *h, u32 tris, u32 n, u32 to) { gx_host_fill(w2c_game_memory(h->instance)->data, tris, n, to); }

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
    const int near = hud_side();   // (a 16:10 window's: wide_shape)
    ppu_hud_shift = !g_set.widescreen || !g_set.hud_wide ? 0 : near >= 0 ? near : side;
    for (int e = 0; e < 2; ++e)
        if (job.wide[e]) reinterpret_cast<WideMargins *>(base + job.wide[e])->m = (ppu_play_margins >> e) & 1 ? side : WIDE_M;
    auto fb = [&](int e) -> Framebuffer & { return *reinterpret_cast<Framebuffer *>(base + job.fb[e]); };
    auto l3 = [&](int e) { return job.layer3d[e] ? reinterpret_cast<const Framebuffer *>(base + job.layer3d[e]) : nullptr; };
    auto tl = [&](int e) { return job.tiles[e] ? reinterpret_cast<TileRefs *>(base + job.tiles[e]) : nullptr; };
    auto wd = [&](int e) { return job.wide[e] ? reinterpret_cast<WideMargins *>(base + job.wide[e]) : nullptr; };
    static const bool serial = std::getenv("SM64DS_PPU_SERIAL") != nullptr, check = std::getenv("SM64DS_PPU_CHECK") != nullptr;
    bool kept[2];
    for (int e = 0; e < 2; ++e) kept[e] = kept_picture(e, base, job);
    std::vector<uint8_t> was[2];   // (the check's: what was kept)
    auto outputs = [&](int e, auto &&f) {
        f(base + job.fb[e], sizeof(Framebuffer));
        if (job.tiles[e]) f(base + job.tiles[e], sizeof(TileRefs));
        if (!job.wide[e]) return;
        const WideMargins &m = *wd(e);
        const size_t n = (size_t)H * 2 * m.side();
        f(m.px, n * 4); f(m.pix, n * 4);
        for (int k = 0; k < TileRefs::SLOTS; ++k) { f(m.ref[k], n * 8); f(m.lay[k], n * 4); }
    };
    if (check) {
        static unsigned skips[2], jobs;
        for (int e = 0; e < 2; ++e) {
            skips[e] += kept[e];
            if (kept[e]) outputs(e, [&](const void *p, size_t n) { const auto *b = static_cast<const uint8_t *>(p); was[e].insert(was[e].end(), b, b + n); });
            kept[e] = false;
        }
        if (++jobs % 300 == 0) std::fprintf(stderr, "ppu check: %u pictures, kept %u and %u\n", jobs, skips[0], skips[1]);
    }
    if (serial) {   // as the guest does: one engine, then the other
        for (int e = 0; e < 2; ++e) if (!kept[e]) ppu_render(e ? ENGINE_B : ENGINE_A, fb(e), l3(e), job.hires != 0, tl(e), wd(e));
    } else {
    // bands of lines, both engines', all at once
    constexpr int kBandsA = 8, kBandsB = 8, kBands = kBandsA + kBandsB;
    static int16_t affine[kBands][40][4];
    bool lines[2];
    for (int e = 0; e < 2; ++e) lines[e] = !kept[e] && ppu_render_prep(e ? ENGINE_B : ENGINE_A, fb(e), tl(e), wd(e));
    std::memset(affine, 0, sizeof affine);
    auto band = [&](size_t k) {
        const int e = k < (size_t)kBandsA ? 0 : 1, n = e ? kBandsB : kBandsA, i = e ? (int)k - kBandsA : (int)k;
        if (!lines[e]) return;
        ppu_render_band(e ? ENGINE_B : ENGINE_A, fb(e), l3(e), job.hires != 0, tl(e), wd(e), H * i / n, H * (i + 1) / n, affine[k]);
    };
    if (lines[0] || lines[1]) plat::tasks().parallel_for(kBands, band, plat::Priority::inherit);
    for (int k = 0; k < kBands; ++k) {   // each band's affine matrices (every line writes the same ones)
        TileRefs *t = tl(k < kBandsA ? 0 : 1);
        if (!t || !lines[k < kBandsA ? 0 : 1]) continue;
        for (int l = 0; l < 40; ++l)
            if (affine[k][l][0] | affine[k][l][1] | affine[k][l][2] | affine[k][l][3]) std::memcpy(t->affine[l], affine[k][l], sizeof t->affine[l]);
    }
    }
    for (int e = 0; check && e < 2; ++e) {
        size_t o = 0, bad = 0;
        if (!was[e].empty()) outputs(e, [&](const void *p, size_t n) { bad += std::memcmp(p, &was[e][o], n) != 0; o += n; });
        if (bad) std::fprintf(stderr, "ppu check: engine %c: %zu parts NOT as kept\n", "AB"[e], bad);
    }
    if (std::getenv("SM64DS_PPU_HASH")) {   // debugging: the 3D layer, each engine's picture and tiles, hashed
        auto fnv = [](const void *p, size_t n) {
            uint64_t h = 1469598103934665603ull;
            for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t *>(p)[i]) * 1099511628211ull;
            return h;
        };
        static unsigned calls = 0;
        std::fprintf(stderr, "ppuhash %u: 3D %016llx, %016llx %016llx %016llx %016llx\n", calls++, (unsigned long long)(job.layer3d[0] ? fnv(base + job.layer3d[0], sizeof(Framebuffer)) : 0), (unsigned long long)fnv(&fb(0), sizeof(Framebuffer)),
                     (unsigned long long)fnv(&fb(1), sizeof(Framebuffer)), (unsigned long long)(tl(0) ? fnv(tl(0), sizeof(TileRefs)) : 0),
                     (unsigned long long)(tl(1) ? fnv(tl(1), sizeof(TileRefs)) : 0));
    }
    g_job = nullptr;
}
