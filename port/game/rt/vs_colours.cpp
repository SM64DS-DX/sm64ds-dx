// VS's Yoshi colours (eight palettes, the map markers' shades, the host's colour page), the lobby's figures, and the
// pad in the lobby and the course menu.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ntr/mmio.h"
#include "ntr/gx.h"
#include "runtime.h"
#include "split_cam.h"   // (split_cam's views: rt/split_cam.cpp)
#include "vs_flow.h"   // (vs_flow's views and writable references: rt/vs_flow.cpp
#include "hud.h"
#include "vs_colours.h"

// (declared as game_rt.cpp declares them)
extern "C" uint16_t data_020a0e5a[];   // per player, two halfwords: the keys pressed this frame
extern "C" void func_02012790(int sound);
extern "C" int sm64ds_touchless;
extern "C" int func_0203da9c(void);
extern "C" uint8_t gGamePaused, data_0209f20c, gVsExitScreenActive;
int g_meter_frame_seen();
using rt::g_frames; using rt::g_vs_hold; using rt::g_cam_n;   // core's clock, hud's colour page flag, split_cam's count
using rt::g_vs_course_at; using rt::g_vs_solo_yes_until; using rt::kVsExtraLevels; using rt::vs_extras_offered;   // vs_flow's
using rt::g_vs_course; using rt::g_vs_extra;   // vs_flow's: the writable references
// VS colours: eight (green, red, blue, yellow as the DS's, and pink, light blue, purple,
// orange -- each with its own boots: golden yellow, violet, brown, blue). The host's colour page gives each
// player one (game_vs_colours: bit 31 set, a byte a player; 0 the DS's: player n colour n).
// The DS colours a VS Yoshi by palette: its model holds four 16-colour palettes in a row (green, red, blue,
// yellow) and each player's materials point at their own number's (texPlttBase + 2n); the map's markers the
// same, an OBJ palette each. So the four become the players' own: player n's slot is repainted with the colour
// they chose -- the figures in the hall (live as the colour page cycles), the match's Yoshis, the results'
// figures and the map's markers all read their number's slot, as on the DS. A DS colour repainted is its own
// palette exactly, so the texture pack's art for it still matches; the new four have their own keys.
static const uint16_t kVsYoshiPal[8][16] = {
    {0x0d83, 0x1224, 0x1a86, 0x2eab, 0x0022, 0x075d, 0x084e, 0x0d36, 0x0d9c, 0x107c, 0x1093, 0x1a99, 0x56d7, 0x675a, 0x77bd, 0x7fff},   // green
    {0x1094, 0x083b, 0x1cdf, 0x357c, 0x0022, 0x075d, 0x084e, 0x6500, 0x7d20, 0x107c, 0x1093, 0x167a, 0x56d7, 0x675a, 0x77bd, 0x7fff},   // red
    {0x34c5, 0x4d07, 0x5949, 0x72ad, 0x0022, 0x075d, 0x084e, 0x4c33, 0x5856, 0x107c, 0x1093, 0x0dbd, 0x56d7, 0x675a, 0x77bd, 0x7fff},   // blue
    {0x167c, 0x22de, 0x033f, 0x579e, 0x0022, 0x075d, 0x084e, 0x02a6, 0x06e6, 0x107c, 0x1093, 0x167d, 0x56d7, 0x675a, 0x77bd, 0x7fff},   // yellow
    {0x4596, 0x55dd, 0x623f, 0x669e, 0x0022, 0x075d, 0x084e, 0x0e78, 0x0f1e, 0x107c, 0x1093, 0x167a, 0x56d7, 0x675a, 0x77bd, 0x7fff},   // pink
    {0x41ca, 0x5eae, 0x6f11, 0x7f95, 0x0022, 0x075d, 0x084e, 0x5550, 0x6d94, 0x107c, 0x1093, 0x0dbd, 0x56d7, 0x675a, 0x77bd, 0x7fff},   // light blue
    {0x34aa, 0x4d0e, 0x5951, 0x71d6, 0x0022, 0x075d, 0x084e, 0x110e, 0x1131, 0x107c, 0x1093, 0x0dbd, 0x56d7, 0x675a, 0x77bd, 0x7fff},   // purple
    {0x11fc, 0x1e3e, 0x01df, 0x573e, 0x0022, 0x075d, 0x084e, 0x6500, 0x7d20, 0x107c, 0x1093, 0x167d, 0x56d7, 0x675a, 0x77bd, 0x7fff},   // orange
};
static const uint16_t kVsIconRamp[8][8] = {   // the map markers' 8 shades (OBJ palette entries 6-13)
    {0x1525, 0x1987, 0x1de7, 0x2649, 0x2aaa, 0x330c, 0x3f6f, 0x4f93},   // green
    {0x0c55, 0x1078, 0x149a, 0x18bd, 0x293d, 0x39de, 0x4e5f, 0x5eff},   // red
    {0x3ca4, 0x48e5, 0x5547, 0x5da9, 0x660b, 0x6e4c, 0x76ae, 0x7f10},   // blue
    {0x0152, 0x01b5, 0x0237, 0x029a, 0x02fb, 0x035c, 0x03bd, 0x03fe},   // yellow
    {0x4577, 0x51ba, 0x59fc, 0x623f, 0x667f, 0x6adf, 0x6f1f, 0x777f},   // pink
    {0x4a0a, 0x5a8c, 0x6aef, 0x7331, 0x7b94, 0x7f94, 0x7fb5, 0x7fb6},   // light blue
    {0x3cab, 0x48cd, 0x5510, 0x5d52, 0x6594, 0x6db5, 0x75f7, 0x7e39},   // purple
    {0x0112, 0x0135, 0x0157, 0x019a, 0x019b, 0x01bc, 0x01bd, 0x01df},   // orange
};
static const uint16_t kVsFaceRamp[8][9] = {   // the results' Yoshi face on the touch screen (OBJ palette entries 2-10, dark to light)
    {0x08e2, 0x15e5, 0x1625, 0x0e86, 0x0ae7, 0x0729, 0x0b6b, 0x23b2, 0x3ff8},   // green (the DS's)
    {0x0832, 0x0c55, 0x1079, 0x149c, 0x18df, 0x251f, 0x317f, 0x3ddf, 0x4a3f},   // red (the DS's)
    {0x2c00, 0x4400, 0x5461, 0x64c2, 0x7544, 0x79a5, 0x7a27, 0x7eca, 0x7f4e},   // blue (the DS's)
    {0x0571, 0x0218, 0x0a7a, 0x12dc, 0x1f3d, 0x277e, 0x2bbf, 0x3fff, 0x63ff},   // yellow (the DS's)
    {0x2890, 0x3915, 0x4157, 0x4d9a, 0x55dd, 0x5e1e, 0x665f, 0x6edf, 0x777f},   // pink
    {0x3923, 0x51c6, 0x5a07, 0x6669, 0x72cc, 0x770e, 0x7f51, 0x7f95, 0x7fda},   // light blue
    {0x2845, 0x40aa, 0x48cb, 0x50ed, 0x590f, 0x6151, 0x6993, 0x7216, 0x7aba},   // purple
    {0x00af, 0x0116, 0x0158, 0x059b, 0x05dd, 0x0a1e, 0x125f, 0x2adf, 0x475f},   // orange
};
static const uint16_t kVsFaceFixed[4][6] = {   // the rest of the DS's four face palettes: the pupils (entry 1), the greys and white (11-15)
    {0x10e5, 0x296b, 0x4e94, 0x6339, 0x739c, 0x7fff},   // green
    {0x10e5, 0x296b, 0x4e94, 0x6b5a, 0x77bd, 0x7fff},   // red
    {0x10e5, 0x296b, 0x4e94, 0x6b5a, 0x77bd, 0x7fff},   // blue
    {0x10e5, 0x296b, 0x4e94, 0x6339, 0x739c, 0x7fff},   // yellow
};
static uint8_t g_vs_col[4] = {0, 1, 2, 3};
static bool g_vs_col_set;
static uint16_t vs_icon_ramp(int col, int i) { return kVsIconRamp[col & 7][std::clamp(i, 0, 7)]; }
static int vs_col_of(int player) { return g_vs_col[player & 3] & 7; }
// the VS Yoshi palette blocks seen (palette bases: the hall's figures, the match's Yoshis), repainted each frame
static uint32_t g_vs_pal_base[4];
static int g_vs_pal_n;
static void vs_pal_register(uint32_t base) {
    for (int i = 0; i < g_vs_pal_n; ++i) if (g_vs_pal_base[i] == base) return;
    if (g_vs_pal_n < 4) g_vs_pal_base[g_vs_pal_n++] = base;
    else { for (int i = 0; i < 3; ++i) g_vs_pal_base[i] = g_vs_pal_base[i + 1]; g_vs_pal_base[3] = base; }
}
static bool vs_pal_is_ours(const uint8_t *p) {   // 16 colours: one of the eight
    for (int c = 0; c < 8; ++c) if (std::memcmp(p, kVsYoshiPal[c], 32) == 0) return true;
    return false;
}
static void vs_pal_apply() {
    bool dirty = false;
    for (int i = 0; i < g_vs_pal_n; ++i) {
        int32_t len = 0;
        uint8_t *p = const_cast<uint8_t *>(ntr::vram_pltt(g_vs_pal_base[i] << 4, &len));
        bool ok = p && len >= 128;
        for (int s = 0; ok && s < 4; ++s) ok = vs_pal_is_ours(p + s * 32);
        if (!ok) {   // (the model gone, its palette memory someone else's: let go)
            for (int j = i; j + 1 < g_vs_pal_n; ++j) g_vs_pal_base[j] = g_vs_pal_base[j + 1];
            --g_vs_pal_n; --i;
            continue;
        }
        for (int s = 0; s < 4; ++s)
            if (std::memcmp(p + s * 32, kVsYoshiPal[g_vs_col[s]], 32) != 0) { std::memcpy(p + s * 32, kVsYoshiPal[g_vs_col[s]], 32); dirty = true; }
    }
    if (dirty) ntr::gx_invalidate_textures();   // (decoded textures by address: their colours changed)
    // the map's markers (engine B's OBJ palettes, a colour each: green 13, red 10, blue 11, yellow 12) -- only
    // while they hold a marker's palette (its fixed greys round one of the eight ramps)
    static const uint32_t kBank[4] = {0x050007a0u, 0x05000740u, 0x05000760u, 0x05000780u};
    static const uint16_t kFixed[6] = {0x7fe0, 0x0000, 0x318c, 0x4a52, 0x5ef7, 0x739c};
    for (int s = 0; s < 4; ++s) {
        uint16_t *q = reinterpret_cast<uint16_t *>(static_cast<uintptr_t>(kBank[s]));
        if (std::memcmp(q, kFixed, sizeof kFixed) != 0 || q[14] != 0 || q[15] != 0) continue;
        bool ramp = false;
        for (int c = 0; c < 8 && !ramp; ++c) ramp = std::memcmp(q + 6, kVsIconRamp[c], 16) == 0;
        if (ramp) std::memcpy(q + 6, kVsIconRamp[g_vs_col[s]], 16);
    }
    // the results' Yoshi face on the touch screen (engine B's OBJ palettes 10-13, player n's 10 + n) -- the same way,
    // while they hold a face's palette: each player's in the colour they chose, not their number's green, red, blue, yellow
    for (int s = 0; s < 4; ++s) {
        uint16_t *q = reinterpret_cast<uint16_t *>(static_cast<uintptr_t>(0x05000740u + 0x20u * s));
        if (q[1] != kVsFaceFixed[s][0] || std::memcmp(q + 11, kVsFaceFixed[s] + 1, 10) != 0) continue;
        bool ramp = false;
        for (int c = 0; c < 8 && !ramp; ++c) ramp = std::memcmp(q + 2, kVsFaceRamp[c], 18) == 0;
        if (ramp) std::memcpy(q + 2, kVsFaceRamp[g_vs_col[s]], 18);
    }
}
// For the spot note (the star key): each VS Yoshi's colour state -- its palette slot word (daPly_c::mVsYoshiMaterialParam),
// its colour pick, the first colours of the slot it reads -- to see a head in the wrong colour (not reproduced)
EXPORT("game_vs_colour_note") uint32_t game_vs_colour_note(void) {
    static char buf[1024];
    extern void *gPlayers[];
    int n = std::snprintf(buf, sizeof buf, "vs colours: set %d picks %d %d %d %d; blocks %d\n", (int)g_vs_col_set, g_vs_col[0], g_vs_col[1], g_vs_col[2], g_vs_col[3], g_vs_pal_n);
    for (int k = 0; k < 4 && n < 900; ++k) {
        const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[k]);
        if (!pl) continue;
        const uint32_t param = *reinterpret_cast<const uint32_t *>(pl + 0x61c);
        int32_t len = 0;
        const uint8_t *q = ntr::vram_pltt(param << 4, &len);
        n += std::snprintf(buf + n, sizeof buf - n, "player %d: char %d slot word %08x alt head %d colours", k + 1, pl[0x6d9], param, pl[0x714]);
        for (int c = 0; c < 4 && q && len >= 8; ++c) n += std::snprintf(buf + n, sizeof buf - n, " %04x", q[c * 2] | q[c * 2 + 1] << 8);
        n += std::snprintf(buf + n, sizeof buf - n, "\n");
    }
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(buf));
}
EXPORT("game_vs_colours") void game_vs_colours(uint32_t packed) {
    g_vs_col_set = (packed >> 31) != 0;
    for (int g = 0; g < 4; ++g) g_vs_col[g] = static_cast<uint8_t>(g_vs_col_set ? (packed >> (8 * g)) & 7 : g);
    vs_pal_apply();
}
// the palette slot (and sprite set) a player's Yoshi reads: their own number's -- repainted in their colour
extern "C" int sm64ds_vs_colour(int player) { return player & 3; }
// The lobby's figures, every lobby frame (dEntObj_c::func_ov075_02115134): figure n is player n, in their
// slot's palette (repainted in their colour)
static int32_t g_fig_x[4];   // where the figures stand (this lobby frame)
static int g_fig_base;   // the figures' palette base (colour slot 0; the model file's own, read at Init: drawing overwrites it)
EXPORT("game_vs_fig_pal") uint32_t game_vs_fig_pal(void) { return static_cast<uint32_t>(g_fig_base); }
extern "C" int sm64ds_vs_fig_base(void) { return g_fig_base; }   // (the host's tags: a figure's player by its palette)
// (debugging, SM64DS_VS_PAL_DUMP: a VS Yoshi model's four colour palettes, once a palette base)
static void vs_pal_dump(uint32_t base, uint32_t fmt, const char *who) {
    static uint32_t seen[8]; static int n;
    for (int i = 0; i < n; ++i) if (seen[i] == base) return;
    if (n < 8) seen[n++] = base;
    const uint32_t off = fmt == 2 ? base << 3 : base << 4;
    int32_t len = 0;
    const uint8_t *p = ntr::vram_pltt(off, &len);
    std::fprintf(stderr, "vspal %s: base %x fmt %u off %x len %d\n", who, base, fmt, off, len);
    for (int c = 0; p && c < 4 && len >= (c + 1) * 32; ++c) {
        std::fprintf(stderr, "vspal   col %d:", c);
        for (int k = 0; k < 16; ++k) std::fprintf(stderr, " %04x", p[c * 32 + k * 2] | p[c * 32 + k * 2 + 1] << 8);
        std::fprintf(stderr, "\n");
    }
}
extern "C" void sm64ds_vs_pal_probe(const void *mat, const char *who) {
    static const bool on = std::getenv("SM64DS_VS_PAL_DUMP") != nullptr;
    if (!on || !mat) return;
    const uint32_t base = *reinterpret_cast<const uint32_t *>(static_cast<const uint8_t *>(mat) + 0x20);
    const uint32_t fmt = (*reinterpret_cast<const uint32_t *>(static_cast<const uint8_t *>(mat) + 0x1c) >> 26) & 7;
    vs_pal_dump(base, fmt, who);
}
extern "C" int sm64ds_vs_material(int player, int base) {
    g_fig_base = base;
    vs_pal_register(static_cast<uint32_t>(base));
    return base + ((player & 3) << 1);
}
extern "C" void sm64ds_vs_yoshi_pltt(int base) { vs_pal_register(static_cast<uint32_t>(base)); }   // (the match's Yoshis)
extern "C" void sm64ds_vs_figures(char *first, int stride, int pos_off, int tgt_off, int col_off, int) {
    for (int g = 0; g < 4; ++g) {
        *reinterpret_cast<int32_t *>(first + g * stride + col_off) = g_fig_base + (g << 1);
        g_fig_x[g] = *reinterpret_cast<int32_t *>(first + g * stride + pos_off);
    }
    (void)tgt_off;
    static unsigned fig_calls; if (static const bool tr = std::getenv("SM64DS_VS_FIG_TRACE") != nullptr; tr && ++fig_calls % 30 == 0)   // (debugging)
        std::fprintf(stderr, "figs %llu: x %d %d %d %d  to %d %d %d %d  hold %d set %d\n", (unsigned long long)g_frames,
                     g_fig_x[0] >> 12, g_fig_x[1] >> 12, g_fig_x[2] >> 12, g_fig_x[3] >> 12,
                     *reinterpret_cast<int32_t *>(first + tgt_off) >> 12, *reinterpret_cast<int32_t *>(first + stride + tgt_off) >> 12,
                     *reinterpret_cast<int32_t *>(first + 2 * stride + tgt_off) >> 12, *reinterpret_cast<int32_t *>(first + 3 * stride + tgt_off) >> 12,
                     (int)g_vs_hold, (int)g_vs_col_set);
}
// ... and where they stand: on the colour page one a player, in a line spaced for them (each cycles its own
// colours); the others off the stage -- and off the stage is off a 16:9 screen too (the DS's 0x1C2000 is just
// past its 4:3 edge -- they showed, waiting, in a wide view)
extern "C" int sm64ds_vs_slot_x(int player, int x) {
    static const int kOff = 0x2A0000;   // (just past a 16:9 picture's edge: the others come on sooner)
    static const int line[5][4] = {{0}, {0}, {-327680, 327680}, {-655360, 0, 655360}, {-983040, -327680, 327680, 983040}};
    extern uint8_t data_0209fc5c[];
    const int n = g_cam_n;   // (the players on this Mac: VS as one game)
    if (player >= 0 && g_vs_hold && n >= 2 && n <= 4)
        return (player & 3) < n ? line[n][player & 3] : (g_fig_x[player & 3] < 0 ? -kOff : kOff);
    if (player >= 0 && g_vs_col_set && !data_0209fc5c[player & 3]) return g_fig_x[player & 3] < 0 ? -kOff : kOff;   // (off by the nearer side)
    return x == 0x1C2000 ? kOff : x;
}
// -1 none; else the course (0-3, 4 on the adventure maps), +0x100 while it is being chosen; +0x200 at the last
// The touch screen's course page shows four at a time (vs_flow.cpp vs_course_first): the course chosen when it is turned
// right (1) or left (-1) from course k's page, -1 no page that way
static int vs_course_page(int k, int way) {
    const int last = 3 + (vs_extras_offered() ? static_cast<int>(sizeof kVsExtraLevels / sizeof kVsExtraLevels[0]) : 0);
    if (way > 0) return k < 4 ? (last > 3 ? 4 : -1) : k < 8 && last > 7 ? 8 : -1;
    return k > 7 ? 4 : k > 3 ? 3 : -1;
}
EXPORT("game_vs_course") uint32_t game_vs_course(void) {
    if (g_meter_frame_seen() && !(gGamePaused | data_0209f20c | gVsExitScreenActive)) g_vs_course = -1;   // (in play: done)
    if (g_vs_course < 0) return 0xFFFFFFFFu;
    const int last = 3 + (vs_extras_offered() ? static_cast<int>(sizeof kVsExtraLevels / sizeof kVsExtraLevels[0]) : 0);
    return static_cast<uint32_t>(g_vs_course) | (g_frames - g_vs_course_at <= 2 ? 0x100u : 0u) | (g_vs_course >= last ? 0x200u : 0u) |
           (vs_course_page(g_vs_course, 1) >= 0 ? 0x400u : 0u);   // (0x400: the touch screen has another page to the right)
}
extern "C" void sm64ds_vs_yesno(unsigned char *sel) {
    uint16_t &pressed = data_020a0e5a[func_0203da9c() * 2];
    if (g_frames < g_vs_solo_yes_until) { *sel = 0; pressed = static_cast<uint16_t>(pressed | 0x08); return; }   // (Practice: "Practice alone?" Yes)
    if (!sm64ds_touchless) return;   // (single screen only; two screens: as the DS)
    if (pressed & 0x09) { *sel = 0; pressed = static_cast<uint16_t>((pressed & ~0x01u) | 0x08); }        // Yes
    else if (pressed & 0x02) { *sel = 1; pressed = static_cast<uint16_t>((pressed & ~0x02u) | 0x08); }  // No
}
// ... and in the hint's place, the box left empty: the touch screen's text layer cleared as the
// message drawer clears it before a message (func_020338b0) -- skipped, the box kept the last
// question's YES and NO
extern "C" void *G2S_GetBG0CharPtr(void);
extern "C" void *G2S_GetBG0ScrPtr(void);
extern "C" void func_020338b0(int a, int b, short c, int d);
extern "C" int sm64ds_vs_confirm_mask(void) { return sm64ds_touchless ? 0x09 : 0x0c; }   // A, Start -- or the DS's Start, Select
extern "C" int sm64ds_vs_quiet_mask(void) { return sm64ds_touchless ? 0x04 : 0; }        // Select: nothing at all
extern "C" void sm64ds_vs_hint(void) {
    if (!sm64ds_touchless) { func_020338b0(0x205, 0xb0, 0x21, -1); return; }   // (two screens: the DS's hint)
    std::memset(static_cast<uint8_t *>(G2S_GetBG0CharPtr()) + 0x4000, 0, 0x2000);
    uint16_t *scr = static_cast<uint16_t *>(G2S_GetBG0ScrPtr());
    for (int i = 0; i < 0x800 / 2; ++i) scr[i] = 0x2ff;
}
// The course select opens on none (4, "TOUCH TO START"): the first step goes to the first course
// (Right, Down) or the last (Left, Up), and A or Start with none chosen shows the first. Start picks
// as A does, and Select does nothing: the DS's Controller Modes and Options pages (Select, Start)
// are the port's own menu's business, their hint not shown (the line fix)
extern "C" uint8_t gTouchEdge[], gTouchX[], gTouchY[];   // (four bytes a player)
extern "C" int sm64ds_vs_course_pad(unsigned char *course) {
    // (every mode: on two screens too the D-pad and A pick, the taps as
    // the DS's; there Start and Select stay the DS's own, single screen they pick / do nothing)
    uint16_t &pressed = data_020a0e5a[func_0203da9c() * 2];
    int r = 0;
    const bool none = *course > 3;
    const uint16_t pick = sm64ds_touchless ? (0x01 | 0x08) : 0x01;
    // (to the ends, no further: the hall's arrows show only where there is a course to go to)
    const int extras = vs_extras_offered() ? static_cast<int>(sizeof kVsExtraLevels / sizeof kVsExtraLevels[0]) : 0;
    // (the touch screen's arrows beside the text box, drawn by the host app -- ui.mm drawCourseTouch -- turn the page: with
    //  the stylus alone the added courses could not be reached)
    const int pen = func_0203da9c() * 4;
    if (!none && gTouchEdge[pen] && gTouchY[pen] >= 108 && gTouchY[pen] < 150 && (gTouchX[pen] < 32 || gTouchX[pen] >= 224)) {
        if (const int k = vs_course_page(*course + g_vs_extra, gTouchX[pen] < 32 ? -1 : 1); k >= 0) {
            *course = static_cast<unsigned char>(k > 3 ? 3 : k);
            g_vs_extra = k > 3 ? k - 3 : 0;
            func_02012790(0x96);
        }
    } else if (pressed & (0x20 | 0x40)) {   // Left, Up
        if (!none && g_vs_extra > 0) { --g_vs_extra; func_02012790(0x96); }
        else if (none || *course > 0) { *course = none ? 0 : static_cast<unsigned char>(*course - 1); func_02012790(0x96); }
    } else if (pressed & (0x10 | 0x80)) {   // Right, Down
        if (!none && *course == 3 && g_vs_extra < extras) { ++g_vs_extra; func_02012790(0x96); }
        else if (none || *course < 3) { *course = none ? 0 : static_cast<unsigned char>(*course + 1); func_02012790(0x96); }
    }
    else if (pressed & pick) {   // A (single screen, Start too): the course shown -- or, none yet, the first shown
        if (none) { *course = 0; func_02012790(0x96); }
        else r = 1;
    }
    pressed &= static_cast<uint16_t>(~(0x10 | 0x20 | 0x40 | 0x80 | 0x01 | (sm64ds_touchless ? 0x04 | 0x08 : 0)));
    return r;
}

// vs_colours.h's views and forwarders
namespace rt {
const uint8_t (&g_vs_col)[4] = ::g_vs_col;
const uint16_t (&kVsIconRamp)[8][8] = ::kVsIconRamp;
uint16_t vs_icon_ramp(int col, int i) { return ::vs_icon_ramp(col, i); }
int vs_col_of(int player) { return ::vs_col_of(player); }
}
