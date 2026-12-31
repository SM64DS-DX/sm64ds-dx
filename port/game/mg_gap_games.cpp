// The minigames' own part of the space between the screens (rt/mg_gap.cpp): what each game's scenery needs to be whole
// there. Nothing the game reads back changes: maps drawn in for a picture are put back after it, and the playroom's
// backdrop (below) is only looked at.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "dScMgAmida_c.h"
#include "dScMgSnowball_c.h"
#include "dScMgBase_c.h"
#include "dScMgD3DBase_c.h"
#include "dScMgJump_c.h"
#include "rt/runtime.h"

extern "C" int sm64ds_gap_rows;
extern "C" int sm64ds_gap_turn_top();
extern "C" int sm64ds_gx_d3d_on();   // (ntr/gx.cpp)
extern "C" void *gCurrentScene;
extern "C" void SetBg2Offset(int x, int y);
extern "C" void *G2_GetBG0ScrPtr(void);
extern "C" void *G2_GetBG2ScrPtr(void);
extern "C" void *G2_GetBG3ScrPtr(void);
extern "C" void *G2_GetBG0CharPtr(void);
extern "C" void *G2S_GetBG0CharPtr(void);
extern "C" void *G2S_GetBG0ScrPtr(void);
extern "C" void *G2S_GetBG2ScrPtr(void);
extern "C" void *G2S_GetBG3ScrPtr(void);

extern "C" void Mg_RenderSubSpriteMtx(void *sprite, int x, int y, void *matrix);

namespace {
enum { SLIDES = 0x173, PINBALL = 0x178, SNOWBALL = 0x179, CITY = 0x180, TOWERS = 0x181 };
int scene() { return gMgScene && gCurrentScene ? *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(gCurrentScene) + 0xc) : 0; }
// the second Slides (the row of toys)
bool playroom() { return scene() == SLIDES && static_cast<dScMgAmida_c *>(gMgScene)->IsVariant2(); }
// Mario's 3D games: the main engine, which draws both screens in turn, now on the top one (what it shows; what the game makes
// is a turn on: sm64ds_gap_turn_top)
bool top_turn() { return *reinterpret_cast<volatile uint16_t *>(0x04000304u) & 0x8000; }
uint16_t *row(void *map, int r) { return static_cast<uint16_t *>(map) + (r & 31) * 32; }

// text maps (32 x 32 tiles) kept while a picture is drawn from them changed
struct Kept {
    uint32_t was[4][0x200];
    void *map[4];
    int n = 0;
    void keep(void *m) { map[n] = m; std::memcpy(was[n++], m, sizeof was[0]); }
    void put_back() { while (n) --n, std::memcpy(map[n], was[n], sizeof was[0]); }
} g_kept;

// The first Slides' ropes: with its rungs and the player's own lines on one layer, BG0, a tile for each place. In the space the
// ropes alone go on, straight down: from a line of the top screen with no rung on it (the emptier of two; nothing where the
// layer is clear), as 32 tiles past the touch screen's own and that layer's rows up from its first
void ropes() {
    void *const map = G2S_GetBG0ScrPtr();
    uint32_t *const tiles = static_cast<uint32_t *>(G2S_GetBG0CharPtr()) + 768 * 8;   // (the game's spare copy; 4 bits a pixel)
    g_kept.keep(map);
    g_kept.keep(tiles);
    const uint16_t *const from = row(G2_GetBG0ScrPtr(), 0);
    const uint32_t *const top = static_cast<const uint32_t *>(G2_GetBG0CharPtr());
    uint32_t line[2][32];
    int full[2] = {};
    for (int k = 0; k < 2; ++k)
        for (int c = 0, y = k ? 175 : 191; c < 32; ++c) {
            line[k][c] = top[(from[(y >> 3) * 32 + c] & 0x3FF) * 8 + (y & 7)];
            full[k] += line[k][c] != 0;
        }
    const uint32_t *const rope = line[full[1] < full[0]];
    for (int c = 0; c < 32; ++c) {
        for (int y = 0; y < 8; ++y) tiles[c * 8 + y] = rope[c];
        for (int r = 24; r < 32; ++r) row(map, r)[c] = static_cast<uint16_t>((row(map, 0)[c] & 0xF000) | (768 + c));
    }
}

// Pinball's board: one painting cut in two with nothing left out, both layers of it. Its columns 1-26; what the cut goes
// through on the first table are pins (their shadows' last row on the touch screen) and on both two stars, columns 19-21
// (its tip alone on the top screen) and 22-24 (its feet alone on the touch screen); columns 7 and 8 are clear board
struct Board {
    void *map[2][2];   // [0 the top screen, 1 the touch screen][layer]
    bool pins;
    static int clear(int c) { return c & 1 ? 7 : 8; }
    static bool star(int c) { return c >= 19 && c <= 21; }
    static bool pin(int c) { return c == 4 || c == 5 || c == 10 || c == 11 || c == 16 || c == 17; }
    bool feet(int c) const { return (c >= 22 && c <= 24) || (pins && pin(c)); }   // the touch screen's left of what is on the top one
    static uint16_t own(int r, int c) { return static_cast<uint16_t>(r * 32 + c); }   // (every tile of it is its own: its number its place)
};
Board board() {
    return {{{G2_GetBG2ScrPtr(), G2_GetBG3ScrPtr()}, {G2S_GetBG2ScrPtr(), G2S_GetBG3ScrPtr()}}, !(static_cast<dScMgBase_c *>(gMgScene)->IsAltVariant())};
}
// the board's tiles on the screens' edges as the game has them, [layer][screen]: the top one's last row, the touch
// screen's first
uint16_t g_edge[2][2][32];
bool g_edge_out;   // what is whole in the space taken off the edges

// What the host draws the space's rows of it from (mg_gap_fs), in place of rows of the two screens' own in the picture of
// their scenery: the top screen's row 23 and the touch screen's row 0 as the game has them (what is whole in the space in
// them), those rows clear of everything but the board, its rails and shadows (the top's 21, the touch screen's 2), and a
// tile inside a star (the touch screen's 4, column 20)
void board_rows(const Board &b) {
    for (int l = 0; l < 2; ++l) {
        for (int e = 0; e < 2; ++e) {
            g_kept.keep(b.map[e][l]);
            const uint16_t *const from = g_edge[l][e];
            uint16_t *const as_is = row(b.map[e][l], e ? 0 : 23), *const clear = row(b.map[e][l], e ? 2 : 21);
            for (int c = 0; c < 32; ++c) {
                const bool cut = Board::star(c) || (c >= 22 && c <= 24) || Board::pin(c);
                clear[c] = from[cut ? Board::clear(c) : c];
                as_is[c] = (e ? b.feet(c) : c == 20) ? from[c] : clear[c];
            }
        }
        row(b.map[1][l], 4)[20] = g_edge[l][1][20];
    }
}
// ... and those pieces off the screens' edges (or, on false, back)
void board_edges(bool on) {
    const Board b = board();
    for (int l = 0; l < 2; ++l) {
        uint16_t *const up = row(b.map[0][l], 23), *const low = row(b.map[1][l], 0);
        if (on && (up[20] & 0x3FF) == Board::own(23, 20) && (low[23] & 0x3FF) == Board::own(0, 23)) {   // (as loaded)
            std::memcpy(g_edge[l][0], up, 64);
            std::memcpy(g_edge[l][1], low, 64);
            up[20] = up[Board::clear(20)];
            for (int c = 1; c <= 26; ++c) if (b.feet(c)) low[c] = low[Board::clear(c)];
            g_edge_out = true;
        } else if (!on && g_edge_out) {
            std::memcpy(up, g_edge[l][0], 64);
            std::memcpy(low, g_edge[l][1], 64);
        }
    }
    if (!on) g_edge_out = false;
}
}  // namespace

// The space's own picture (on: about to be drawn; 0: drawn). 0: the game has no scenery there; 1: it has, the touch
// screen's backgrounds carried up into it; 2: the top screen's, carried down
extern "C" int sm64ds_gap_field(int on) {
    if (!on) { g_kept.put_back(); return 0; }
    if (scene() == SNOWBALL) {   // (the course is drawn into the maps row by row as it scrolls: the rows between, too)
        dScMgSnowball_c *s = static_cast<dScMgSnowball_c *>(gMgScene);
        g_kept.keep(G2_GetBG2ScrPtr());
        g_kept.keep(G2S_GetBG2ScrPtr());
        const int top = (s->mScrollY >> 12) + 192;   // (the course at the space's first row)
        for (int r = top >> 4; r <= (top + sm64ds_gap_rows - 1) >> 4; ++r)
            if (r >= 0 && r < s->mScrollLimit)
                for (int half = 0; half < 2; ++half) s->DrawCourseColumn(r, half);
        return 1;
    }
    if (scene() == TOWERS) return top_turn() ? 2 : 1;   // (its map goes on, once lowered: sm64ds_gap_towers)
    if (playroom()) {   // (its backdrop is lowered: sm64ds_gap_frame; the ropes go on straight down)
        void *const ropes = G2_GetBG0ScrPtr();
        g_kept.keep(ropes);
        for (int r = 24; r < 32; ++r) std::memcpy(row(ropes, r), row(ropes, 23), 64);
        return 2;
    }
    if (scene() == SLIDES) ropes();   // (on the touch screen's BG0, its one layer there: sm64ds_gap_drawn)
    return 0;
}

// The layers that are drawn on, the player's lines among them (DISPCNT's bits): no part of the scenery to carry on -- a line
// near the touch screen's top came again above it; nor is Pinball's score page, over its board
extern "C" uint32_t sm64ds_gap_drawn() {
    const int s = scene();
    return (s == SLIDES && !playroom()) || s == PINBALL ? 0x100u : s == CITY || s == TOWERS ? 0x800u : 0u;
}

// The two screens' scenery that the host carries on into the space (on: about to be drawn; 0: drawn). 1: Pinball's board, the
// what the space's rows of it are made of (board_rows)
extern "C" int sm64ds_gap_scenery(int on) {
    if (!on) { g_kept.put_back(); return 0; }
    if (scene() != PINBALL || !g_edge_out) return 0;
    board_rows(board());
    return 1;
}

// The city's map has rows the DS leaves between its screens, 16; Mario crosses more (sm64ds_gap_cameras). The host draws them from
// the top screen's picture taken 16 rows on, and on one of the map's rows of bare girders and wall -- the odd ones there, 29,
// 31 and 33 -- as many again as are wanted. Where in the 16 that is: the bare row's middle, or 16 its end, their first
extern "C" int sm64ds_gap_city(int on) {
    volatile uint16_t &scroll = *reinterpret_cast<volatile uint16_t *>(0x0400001Au);   // BG2VOFS
    if (scene() != CITY || !top_turn()) return -1;
    if (!on) { scroll = static_cast<uint16_t>((scroll - 16) & 0x1FF); return -1; }
    const int y = (scroll & 0x1FF) + 192, middle = y <= 236 ? 236 : y <= 252 ? 252 : 268;   // (those rows' middles)
    scroll = static_cast<uint16_t>((scroll + 16) & 0x1FF);
    return y <= middle ? middle - y + (y == 224 ? 32 : 0) + (middle == 268 ? 64 : 0) : 16;   // (32: where it starts; 64: no lit windows on that row)
}

// Each frame: Pinball's edges (board_edges). And the playroom's two backdrops are one painting with nothing between them, so
// the top one comes down by the space to meet the other. Over it the wallpaper goes on: its stars come again 7 tiles down and 8 across
extern "C" void sm64ds_gap_frame() {
    volatile uint16_t &scroll = *reinterpret_cast<volatile uint16_t *>(0x0400001Eu);   // BG3VOFS
    if (scene() != PINBALL) g_edge_out = false;
    else if (sm64ds_gap_rows || g_edge_out) board_edges(sm64ds_gap_rows != 0);
    static int down;
    const int want = sm64ds_gap_rows && playroom() ? sm64ds_gap_rows : 0;
    if (want) {
        void *const wall = G2_GetBG3ScrPtr();
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 32; ++c) row(wall, 28 + r)[c] = row(wall, 3 + r)[(c + 8) & 31];
        scroll = static_cast<uint16_t>(-want & 0x1FF);
    } else if (down && scene() == SLIDES) scroll = 0;
    down = want;
}

// The space between the 3D games' screens as their two cameras have it, in DS rows: they stand in one place and look a little
// up and a little down (the pictures' own space, Mg_SetTopScreenYOffset, is narrower; Mario crosses this one)
extern "C" int sm64ds_gap_cameras() {
    if (!gMgScene || static_cast<dScMgBase_c *>(gMgScene)->GetDisplayMode() != 2) return 0;
    const MgCamera *const cam = static_cast<dScMgD3DBase_c *>(gMgScene)->mCameras;
    const auto up = [](const MgCamera &c) { return std::atan2(static_cast<double>(c.mLookAt.y - c.mPos.y), static_cast<double>(c.mPos.z - c.mLookAt.z)); };
    const double half = cam[0].mFovAngle * 6.283185307179586 / 65536;
    if (half < 0.01 || half > 1.2 || cam[1].mFovAngle != cam[0].mFovAngle) return 0;
    const double between = up(cam[1]) - up(cam[0]) - 2 * half;
    return between <= 0 || between > 0.5 ? 0 : static_cast<int>(std::lround(96 * (std::tan(half + between) / std::tan(half) - 1)));
}

// Mario's towers: one painting in two with nothing between, the top screen's in the map's rows 0-23 and the touch screen's in
// 24-47 (the rest are nothing's). The top one comes down by the space to meet the other; over it, the rows before its first,
// the night sky goes on up. On each turn, its scroll just set by the game (dScMgTrampoline2_c::OnGraphCallback2)
extern "C" void sm64ds_gap_towers(void) {
    if (!sm64ds_gap_rows || !top_turn()) return;
    uint16_t *const map = static_cast<uint16_t *>(G2_GetBG2ScrPtr());
    for (int r = 0; r < 8; ++r)
        for (int c = 0; c < 32; ++c) map[(56 + r) * 32 + c] = map[r * 32 + ((c + 8) & 31)];
    SetBg2Offset(0, -sm64ds_gap_rows & 0x1FF);
    *reinterpret_cast<volatile uint32_t *>(0x04000018u) = static_cast<uint32_t>(-sm64ds_gap_rows & 0x1FF) << 16;
}

// The falling snow of the shell games and Snowball Slalom: 50 flakes, on the DS the same ones on both screens at once, each begun
// again at the top once past its foot. With the space shown, one snowfall down the whole of it: the top screen's flakes fall
// on into the space and the touch screen, so each has the two before it still falling below it, a screen's fall apart, in its
// own drift. Draws flake i's below the top screen, with it at x, y there; 0: the space is not shown, the game draws its own
extern "C" int sm64ds_gap_snow(int i, void *sprite, int x, int y) {
    struct Flake { int x, y, fell, below[2][2]; };
    static Flake flakes[50];
    static const void *of;
    static int rows;
    constexpr int AGAIN = 208;   // (from its first row, -8, to its last)
    if (!sm64ds_gap_rows || i < 0 || i >= 50) return 0;
    Flake &f = flakes[i];
    if (of != gMgScene || rows != sm64ds_gap_rows) {
        of = gMgScene;
        rows = sm64ds_gap_rows;
        for (Flake &o : flakes) o.x = -1000;
    }
    const bool again = f.x != -1000 && f.y >= 150 && y < 50;
    if (f.x == -1000 || (!again && (std::abs(y - f.y) > 60 || std::abs(x - f.x) > 40)))   // (the first time, or put elsewhere)
        for (int k = 0; k < 2; ++k) f.below[k][0] = (i * 73 + k * 151 & 31) * 8, f.below[k][1] = y + AGAIN * (k + 1);
    else {
        if (again) {
            f.below[1][0] = f.below[0][0]; f.below[1][1] = f.below[0][1];
            f.below[0][0] = f.x; f.below[0][1] = f.y;
        } else f.fell = y - f.y;
        for (auto &b : f.below) b[0] += again ? 0 : x - f.x, b[1] += again ? std::max(f.fell, 0) : y - f.y;
    }
    f.x = x;
    f.y = y;
    const int down = 192 + sm64ds_gap_rows;
    const auto draw = [&](int fx, int fy) { if (fy > -sm64ds_gap_rows - 8 && fy < 200) Mg_RenderSubSpriteMtx(sprite, fx, fy, nullptr); };
    if (y >= 184) draw(x, y - down);
    for (const auto &b : f.below) draw(b[0], b[1] - down);
    return 1;
}

// Mario's 3D games: what a thing that scrolls over both screens is at, the same for both turns -- as it was on the top one's,
// the first of the two the host shows together (mg_gap.mm). take: from the drawing of either; of: anywhere else
namespace { struct { const void *game; int v[2]; bool have[2]; } g_pair; }
static uint64_t g_turns_shut_at;   // (the last frame a pause was up in one)
static uint64_t g_two_turns_at;   // (the last frame both screens were drawn on: then each is at its own scroll, the same one)
extern "C" int sm64ds_mg_drawing_only() { return rt::g_view_pass; }   // (game_mg_turn's refresh: hostfix_manual.json, d_s_mg_base.cpp)
extern "C" int sm64ds_two_turns() {
    if (!sm64ds_gap_rows || !gMgScene || !sm64ds_gx_d3d_on()) return 0;
    dScMgBase_c *g = static_cast<dScMgBase_c *>(gMgScene);
    if (g->GetDisplayMode() != 2) return 0;
    if (g->mMenuOpen || g->mMenuScreenSaved) { g_turns_shut_at = rt::g_frames; return 0; }
    g_two_turns_at = rt::g_frames;
    return 1;
}
// The first picture as such a game's pause opens (over half the play) or shuts (one screen's alone, the other's from before
// it): the last whole one held up for it (touchless.cpp game_hold_frame)
extern "C" int sm64ds_mg_turns_edge() {
    if (!sm64ds_gap_rows || !gMgScene) return 0;
    dScMgBase_c *g = static_cast<dScMgBase_c *>(gMgScene);
    if (g->mMenuOpen) return g_two_turns_at && rt::g_frames == g_two_turns_at + 2;   // (asked for in one step, drawn from the next)
    return !g->mMenuScreenSaved && g_turns_shut_at && rt::g_frames == g_turns_shut_at + 1;
}
extern "C" int sm64ds_mg_both_turns() { return g_two_turns_at && rt::g_frames <= g_two_turns_at + 1; }   // (both screens drawn each step: ... and the tally's count)
extern "C" int sm64ds_pair_of(int k, int v) { if (sm64ds_mg_both_turns()) return v; return sm64ds_gap_rows && g_pair.game == gMgScene && g_pair.have[k] ? g_pair.v[k] : v; }
// The first Jump game's sky at a stage's clear: it speeds up as the Marios leave (State_Final) and stood still at once, from its
// fastest, as CLEAR came -- a jolt over both screens. In the picture alone it runs out instead (the game's own count stays;
// the next stage starts it at 0, behind the wipe). Worked out as the step draws, not again as its other screen does
static int jump_sky(int v) {
    static const void *game = nullptr;
    static int last = 0;
    static float speed = 0, past = 0;
    if (game != gMgScene || v == 0) game = gMgScene, last = v, speed = past = 0;
    if (!rt::g_view_pass) {
        if (v != last) speed = v - last > 8 ? static_cast<float>(v - last) : 0;   // (its pace in play, 4 a step: no run-out)
        else past += speed *= 0.92f;
        last = v;
    }
    return v + static_cast<int>(past);
}
extern "C" int sm64ds_pair_take(int k, int v) {
    if (sm64ds_gap_rows && scene() == 0x174) v = jump_sky(v);
    if (g_pair.game != gMgScene) g_pair = {gMgScene, {}, {}};
    if (sm64ds_gap_turn_top()) g_pair.v[k] = v, g_pair.have[k] = true;
    return sm64ds_pair_of(k, v);
}

// Mario's 3D games draw their two screens in turn, a frame each: whether what the game draws now is for the top one
extern "C" int sm64ds_gap_turn_top() {
    return gMgScene && static_cast<dScMgBase_c *>(gMgScene)->GetDisplayMode() == 2 && static_cast<dScMgD3DBase_c *>(gMgScene)->mDrawSubScreen == 1;
}

// SM64DS_MG_JUMP_CLEAR (game_rt.cpp; scripted test runs): the first Jump game's stage cleared, once
extern "C" void sm64ds_mg_jump_clear(int now) {
    if (scene() != 0x174) return;
    dScMgJump_c *g = static_cast<dScMgJump_c *>(gMgScene);
    static bool done = false;
    if (now && !done) { done = true; g->BeginFinal(); }
}
