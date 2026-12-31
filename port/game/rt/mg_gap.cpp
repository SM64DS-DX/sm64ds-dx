// The space between the two screens, in the minigames whose play field runs over both: on a DS the hinge covers a strip of
// the field, and each game counts it in (Mg_SetTopScreenYOffset: 16 DS rows in the jump and trampoline games, 80 in the
// snowball's), so a thing crossing over goes missing for that long. With the setting on (HiresPresent::mg_gap) the host
// leaves that room between the screens and shows the field there: the game's own backgrounds scrolled to it and every
// sprite of the game's drawn once more, moved to it (sm64ds_gap_enter, in OAM::Render), as a picture of its own
// (present.cpp game_mg_gap_view). Nothing the game keeps changes: the second drawing's sprites are taken off its lists.
#include <algorithm>
#include <cstdint>
#include <cstring>

#include "runtime.h"
#include "ntr/mmio.h"
#include "coop.h"       // (rt::wipe_lines)
#include "mg_gap.h"
#include "minigames.h"

extern "C" uint32_t data_0209e674[], data_0209ea74[];   // (OAM.cpp's lists: 256 x 8 bytes each, the main and the sub engine's)
extern "C" int data_0209e664, data_0209e670;            // (... how many are in each)
extern "C" int data_0209e668, data_0209e66c;            // (... and how many of their matrix words)
extern "C" uint8_t data_0209e660;                         // (1: both screens drawn by the main engine in turn, one list)
extern "C" int sMgTopScreenYOffset;                     // (the game's own space: Mg_SetTopScreenYOffset)
extern "C" void *gMgScene;
extern "C" void *gCurrentScene;
using rt::reg16;
static volatile uint32_t &reg32(uintptr_t a) { return *reinterpret_cast<volatile uint32_t *>(a); }

extern "C" int sm64ds_gap_rows;
int sm64ds_gap_rows = 0;   // the space now, in DS rows (0: none -- off, or not such a game)
extern "C" int sm64ds_mg_gap_on(void) { return sm64ds_gap_rows; }   // (for the games' own code: Pinball's pipe)
extern "C" void sm64ds_gap_frame();   // (mg_gap_games.cpp)
static bool g_gap_wanted;  // the setting (the host's: game_view_voids bit 1)

extern "C" int sm64ds_gap_cameras();   // (... the room their two cameras leave between the screens, 0 not such a game)
extern "C" int sm64ds_gap_turn_top();   // (mg_gap_games.cpp: the 3D games' two screens, drawn in turn)

namespace {
struct List {
    uint32_t oam[128][2];        // attr0-1, attr2 | a matrix word (attr3), as the hardware's
    uint32_t group[128][2];      // HiresPresent::obj_group's
    int n, words;
};
List g_build[2], g_shown[2];
int g_keep_n, g_keep_words, g_list = -1, g_to;   // the sprite being drawn again: its list as it was, and the screen it is on

uint32_t *buf(int l) { return l ? data_0209ea74 : data_0209e674; }
int &count(int l) { return l ? data_0209e670 : data_0209e664; }
int &words(int l) { return l ? data_0209e66c : data_0209e668; }
uint32_t word(const uint32_t *b, int k) { return b[2 * k + 1] >> 16; }
void set_word(uint32_t *b, int k, uint32_t v) { b[2 * k + 1] = (b[2 * k + 1] & 0xFFFFu) | v << 16; }

// a matrix of the game's list into ours, or the one already there; -1 full
int matrix(List &to, const uint32_t *from, int idx) {
    uint32_t *o = to.oam[0];
    for (int i = 0; i < to.words; i += 4) {
        bool same = true;
        for (int k = 0; k < 4; ++k) same &= word(o, i + k) == word(from, idx * 4 + k);
        if (same) return i / 4;
    }
    if (to.words >= 128) return -1;
    for (int k = 0; k < 4; ++k) set_word(o, to.words + k, word(from, idx * 4 + k));
    to.words += 4;
    return to.words / 4 - 1;
}
bool in_gap(uint32_t a01, bool spare) {
    static const uint8_t kH[3][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}};
    const unsigned shape = a01 >> 14 & 3;
    if (shape == 3) return false;
    int y = a01 & 0xFF, h = kH[shape][a01 >> 30];
    if (y >= 192) y -= 256;
    if ((a01 & 0x300) == 0x300) h *= 2;
    // (one wholly past an edge too, near it, while there is room: a 3D figure is known by one of its sprites)
    return (y < sm64ds_gap_rows && y + h > 0) || (spare && y < sm64ds_gap_rows + 48);
}
}  // namespace

// OAM::Render, each call: whether to draw it once more in the gap, at its place there (sm64ds_gap_y; then sm64ds_gap_leave)
extern "C" int sm64ds_gap_enter(int sub) {
    if (!sm64ds_gap_rows || g_list >= 0) return 0;
    g_to = data_0209e660 ? (sm64ds_gap_turn_top() ? 0 : 1) : sub ? 1 : 0;   // (one list, the screens in turn: this turn's screen)
    g_list = data_0209e660 ? 0 : g_to;
    g_keep_n = count(g_list);
    g_keep_words = words(g_list);
    if (g_keep_n >= ntr::OAM_N) { g_list = -1; return 0; }
    return 1;
}
// The row there of a sprite the game puts at row y of its screen (the first list is the top one's: Mg_RenderSpriteBoth). The
// 3D games' space is wider than the one their sprites cross by (sm64ds_gap_cameras): over it they go quicker, so that both
// turns have them in one place
extern "C" int sm64ds_gap_y(int y) {
    const int own = std::clamp(sMgTopScreenYOffset, 1, 96), rows = sm64ds_gap_rows;
    if (own == rows) return g_to ? y + rows : y - 192;
    const int in = g_to ? y + own : y - 192;   // (rows into the space as the game has it)
    return in <= 0 ? in : in >= own ? in + rows - own : in * rows / own;
}
extern "C" void sm64ds_gap_leave(void) {
    const int l = g_list, n1 = count(l);
    List &to = g_build[g_to];
    uint32_t *b = buf(l);
    int first_was = -1, first = 0;   // (a picture of several pieces turned whole: its first piece, in the game's list and ours)
    for (int n = g_keep_n; n < n1; ++n) {
        uint32_t group[2];
        rt::obj_group_take(l, n, group);
        if (to.n >= 128 || !in_gap(b[2 * n], to.n < 96)) continue;
        uint32_t a01 = b[2 * n];
        if (a01 & 0x100) {
            const int m = matrix(to, b, static_cast<int>(a01 >> 25 & 31));
            if (m < 0) continue;
            a01 = (a01 & ~(31u << 25)) | static_cast<uint32_t>(m) << 25;
        }
        if (group[1] >> 31) {
            const int was = static_cast<int>(group[1] >> 20 & 0x7F);
            if (was != first_was) { first_was = was; first = to.n; }
            group[1] = (group[1] & ~(0x7Fu << 20)) | static_cast<uint32_t>(first) << 20;
        }
        to.oam[to.n][0] = a01;
        to.oam[to.n][1] = (to.oam[to.n][1] & 0xFFFF0000u) | (b[2 * n + 1] & 0xFFFFu);
        std::memcpy(to.group[to.n], group, sizeof group);
        ++to.n;
    }
    // (and off the list: the DS is handed all 128 of it, and what was left past its end showed on the screen)
    for (int n = g_keep_n; n < n1; ++n) b[2 * n] = 0xC0, b[2 * n + 1] &= 0xFFFF0000u;   // (as OAM::Reset leaves them)
    count(l) = g_keep_n;
    words(l) = g_keep_words;
    g_list = -1;
}
// The lists cleared and handed over with the game's (OAM::Reset, OAM::Flush)
void rt::mg_gap_reset(int engines) {
    if (data_0209e660) engines = 3;   // (one list for both)
    for (int e = 0; e < 2; ++e) if (engines >> e & 1) std::memset(&g_build[e], 0, sizeof g_build[e]);
}
void rt::mg_gap_flush() { if (sm64ds_gap_rows) std::memcpy(g_shown, g_build, sizeof g_shown); }

// (from the wipe's first open column to its last on the screen's row next to the space, either window's)
uint32_t rt::mg_gap_open(bool touch) {
    const uint32_t *const wipe = rt::wipe_lines();
    if (!wipe) return 256u << 16;
    uint32_t from = 256, to = 0;
    for (uint32_t v = wipe[touch ? 0 : 191], w = 0; w < 2; ++w, v >>= 16) {
        const uint32_t a = v >> 8 & 0xFF, b = v & 0xFF;
        if (a == b) continue;
        from = std::min(from, a);
        to = std::max(to, b < a || b == 255 ? 256u : b);
    }
    return to > from ? from | to << 16 : 128u | 128u << 16;
}
void rt::mg_gap_want(bool on) { g_gap_wanted = on; }
// each frame, before the game draws: the space this scene has
void rt::mg_gap_step() {
    int rows = 0;
    if (g_gap_wanted && gMgScene && gCurrentScene)
        if (rt::mg_kind(*reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(gCurrentScene) + 0xc)) == 3)
            if ((rows = std::clamp(sMgTopScreenYOffset, 0, 96)))
                if (const int seen = sm64ds_gap_cameras()) rows = std::clamp(seen, rows, 64);
    if (rows != sm64ds_gap_rows) {
        sm64ds_gap_rows = rows;
        std::memset(g_build, 0, sizeof g_build);
        std::memset(g_shown, 0, sizeof g_shown);
    }
    sm64ds_gap_frame();
}

// The hardware set for the gap's picture -- its rows the first ones of each engine's: the top screen's from under it, the
// touch screen's from over it (the two sprite lists are the screens', whichever engine shows each) -- and put back after
namespace {
uint32_t g_hw_oam[2][2][256], g_hw_reg[2][0x70 / 4];
bool g_hw_oam_out;
constexpr uintptr_t kIo[2] = {0x04000000u, 0x04001000u}, kOam[2] = {0x07000000u, 0x07000400u};
}
void rt::mg_gap_load(uint32_t (*group)[128][2]) {
    mg_gap_taken();
    g_hw_oam_out = true;
    const uint32_t *wipe = rt::wipe_lines();
    const bool a_top = reg16(0x04000304) & 0x8000;
    for (int e = 0; e < 2; ++e) {
        const uintptr_t io = kIo[e];
        const List &l = g_shown[(e == 0) == a_top ? 0 : 1];
        uint32_t *const oam = reinterpret_cast<uint32_t *>(kOam[e]);
        uint32_t *const more = reinterpret_cast<uint32_t *>(static_cast<uintptr_t>(ntr::OAM_MORE + e * 0x400u));
        std::memcpy(g_hw_oam[e][0], oam, 0x400);
        std::memcpy(g_hw_oam[e][1], more, 0x400);
        for (uintptr_t r = 0; r < 0x70; r += 4) g_hw_reg[e][r / 4] = reg32(io + r);
        for (int n = 0; n < 128; ++n) {
            oam[2 * n] = n < l.n ? l.oam[n][0] : 0x200u;
            oam[2 * n + 1] = l.oam[n][1];
            more[2 * n] = 0x200u; more[2 * n + 1] = 0;
        }
        std::memcpy(group[e], l.group, sizeof l.group);
        const bool top = &l == &g_shown[0];
        const int dy = top ? 192 : -sm64ds_gap_rows, edge = top ? 191 : 0;
        for (int i = 0; i < 4; ++i) reg16(io + 0x12 + i * 4) = static_cast<uint16_t>((reg16(io + 0x12 + i * 4) + dy) & 0x1FF);
        for (int i = 0; i < 2; ++i) {   // (BG2 and 3 as turned layers: their corner moved down their own way)
            const uintptr_t a = io + 0x20 + i * 0x10;
            reg32(a + 8) = reg32(a + 8) + static_cast<uint32_t>(static_cast<int16_t>(reg16(a + 2)) * dy);
            reg32(a + 12) = reg32(a + 12) + static_cast<uint32_t>(static_cast<int16_t>(reg16(a + 6)) * dy);
        }
        // (the windows: as they are on the screen's row next to the gap, all the way down it)
        for (int w = 0; w < 2; ++w) {
            const uint16_t v = reg16(io + 0x44 + w * 2);
            const int y1 = v >> 8, y2 = v & 0xFF;
            const bool in = y1 <= y2 ? edge >= y1 && edge < y2 : edge >= y1 || edge < y2;
            reg16(io + 0x44 + w * 2) = in ? 192 : 0;
            if (wipe) reg16(io + 0x40 + w * 2) = static_cast<uint16_t>(wipe[edge] >> (w * 16));
        }
        if (!e && (reg32(io) & 8)) reg32(io) = reg32(io) & ~0x108u;   // (no 3D here)
    }
}
void rt::mg_gap_taken() {
    if (!g_hw_oam_out) return;
    g_hw_oam_out = false;
    for (int e = 0; e < 2; ++e) {
        std::memcpy(reinterpret_cast<void *>(kOam[e]), g_hw_oam[e][0], 0x400);
        std::memcpy(reinterpret_cast<void *>(static_cast<uintptr_t>(ntr::OAM_MORE + e * 0x400u)), g_hw_oam[e][1], 0x400);
    }
}
void rt::mg_gap_restore() {
    for (int e = 0; e < 2; ++e) {
        reg32(kIo[e]) = g_hw_reg[e][0];
        for (uintptr_t r = 0x10; r < 0x48; r += 4) reg32(kIo[e] + r) = g_hw_reg[e][r / 4];
    }
}
