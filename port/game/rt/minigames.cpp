// The minigames on one screen and in Touchless mode: how the host shows them (g_mg_present, the boxes and presses it
// reads), the D-pad's cursor and A (mg_pad), and Debug -> Minigames (mg_debug_step).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "runtime.h"
#include "ntr/mmio.h"   // (OAM_MORE, OAM_N: the port's sprites past 128)
#include "minigames.h"
#include "mg_gap.h"
#include "camera.h"   // (the camera chain and the host's sticks, read-only: rt/camera.cpp)
#include "coop.h"     // (the window wipe the screen shows: rt::g_wipe_interp, rt::wipe_lines)

// (declared as game_rt.cpp declares them)
extern "C" int sm64ds_touchless;
extern "C" void func_02012790(int sound);
extern "C" void *gCurrentScene;   // fBase_c *: actorID at +0xc
extern "C" void StartMinigameMenu(uint8_t returnToRecRoom);
extern "C" uint8_t gMgMenuRow[];
using rt::g_frames;   // the runtime's clock, read-only here
using rt::reg16;      // an I/O register (game_rt.cpp's, through rt::)

// The minigames on one screen (the title's MINIGAMES and the Rec Room's): the DS plays them on the touch screen, with
// the top showing what to find, the time, the lives or the rest of a tall play field. HiresPresent::mg tells the host
// how to show them whenever the layout is one screen (Single, Single + map, or Touchless mode): 1 the minigame select
// (the touch screen alone), 2 a game played on the touch screen (it large, the top screen beside it), 3 a game whose
// play field runs over both screens (the two stacked, as on a DS). The host's pointer (the sticks move it, R2
// touches) plays them; in Touchless mode the select, a game's pause and its options page are picked with the D-pad
// and A too: a cursor that snaps between their buttons (bit 8 shown, bits 16-23 its x, 24-31 its y -- the host puts
// its pointer ring there), A tapping the one it is on
extern "C" int MiniGm_IsUnlocked(void *self, int n);
extern "C" int MiniGm_HasSecondPage(void *self);
extern "C" const int sMiniGmGroupBases[];
extern "C" int gMgGroupBase;
extern "C" uint8_t gMgMenuPage;
extern "C" void *gMgScene;   // dScMgBase_c *: the minigame running
extern "C" uint8_t gMgBanners[];   // MgBanner[3], 0x134 bytes each
extern volatile uint32_t data_0209f60c;   // (the window wipe's table built last: the one shown)
extern "C" int sm64ds_mg_fading(void *sc);   // (mg_pick.cpp: a scene fade or wipe running -- no picks, no halo)
uint32_t g_mg_present;
static uint64_t g_mg_wait_at;   // a game's page waiting for a touch anywhere (the clear, game over, the high scores) ran
extern "C" void sm64ds_mg_wait_touch(void) { g_mg_wait_at = g_frames; }
// A page that waits for a touch anywhere in the middle of a game (Memory's cards all turned up after a round), in
// Touchless mode: no button drawn over the game (the caller leaves the DS's touch picture out), and mg_pad touches it
// by itself after a look -- as the high scores (no touch step in Touchless); A still sooner
static uint64_t g_mg_auto_at = ~0ull;
extern "C" int sm64ds_mg_auto_touch(void) {
    if (!sm64ds_touchless) return 0;
    sm64ds_mg_wait_touch();
    g_mg_auto_at = g_frames;
    return 1;
}
// The DS's A RULES prompt, this frame shown (dScMgBase_c::DrawPrompt, hostfix_manual.json): in Touchless mode A is the
// cursor's and Start pauses (press A for rules does not work as A is action now) -- the game's
// sprite left out, the host draws Start (Return) RULES there (bit 15) as the DS's blinks -- on the screen the main
// engine shows (HiresPresent::mg_box bit 16: the top)
extern uint32_t g_mg_box;
extern "C" int sm64ds_mg_prompt(void) {
    if (!sm64ds_touchless) return 0;
    g_mg_present |= 1u << 15;
    if (reg16(0x04000304) & 0x8000) g_mg_box |= 1u << 16;
    return 1;
}
// The DS's touch-the-screen picture (Mg_DrawBlinkSprite: a DS, its lower screen flashing) on the pages that wait for a
// touch -- the high scores, Memory's, the coin and card games' results, Pinball's. In Touchless mode nothing is touched
// (a touch icon comes up and you have to press A ... A press doesn't appear): the sprite left
// out, the host draws the confirm button there (HiresPresent::mg_press), pressed while the DS's screen would flash;
// and the page counts as one waiting for a touch, so A touches it (mg_pad). x, y the DS's sprite's place (the
// picture's middle 2 below), phase 1 its flash
// The high scores counted in (dMgState_c::DrawRecordTable's touch picture this frame: the DS waits for a touch there):
// in Touchless mode the page moves on by itself to Play Again / Quit after a beat (mg_pad), no A asked for
static uint64_t g_mg_scores_at = ~0ull;
extern "C" void sm64ds_mg_scores_done(void) { g_mg_scores_at = g_frames; }
// ... and then kept up beside the buttons: where the DS would clear them for Play Again and Quit
// (dMgState_c::RetryPromptWide_Enter with the scores just drawn), the table stays drawn and closes up over 14
// frames, the two come in side by side under it (Mg_ShowBanner), and the HIGH SCORE banner (file 7) is not freed
static uint64_t g_mg_keep_at;   // the frame the scores stayed for the buttons (0: not kept)
static uint64_t g_mg_table_at = ~0ull;   // (the table drawn: Mg_DrawRecordTable, from its first row on -- a touch
                                         //  taken the frame the count-in ends comes before that frame's blink)
static int g_mg_table_digits = 1;   // (the longest number in it)
extern "C" void sm64ds_mg_table_drawn(int digits) { g_mg_table_at = g_frames; g_mg_table_digits = digits; }
static bool mg_scores_up() { return sm64ds_touchless && g_mg_table_at != ~0ull && g_mg_table_at + 3 >= g_frames; }
extern "C" void sm64ds_mg_scores_reset(void) { g_mg_keep_at = 0; }
// (kept: while the table is still drawn -- the next round's banners are the DS's own again)
static bool mg_keep_on() { return g_mg_keep_at && (mg_scores_up() || g_frames < g_mg_keep_at + 30); }
extern "C" int sm64ds_mg_scores_keep(void) {
    if (!mg_scores_up()) return 0;
    g_mg_keep_at = g_frames;
    return 1;
}
// The HIGH SCORE banner kept: Play Again and Quit need the two small banner slots (Banner_Init: slots 1 and 2 for
// these files; slot 0 the big banners'), the header holds one -- so it moves to slot 0 when that is free (its tiles
// copied in both engines' sprite VRAM, its sprites' tile numbers moved on by the difference). Slot 0 taken (NEW
// RECORD), the header goes as on the DS and the table stays without it
extern "C" uint8_t sMgBannerGfxSlotUsed[];
extern "C" int sm64ds_mg_keep_header(int id) {
    if (id != 7 || !mg_scores_up() || sMgBannerGfxSlotUsed[0]) return 0;
    for (int i = 0; i < 3; ++i) {
        uint8_t *b = gMgBanners + i * 0x134;
        int32_t file;
        int16_t slot, count;
        std::memcpy(&file, b + 0x20, 4); std::memcpy(&slot, b + 0x30, 2); std::memcpy(&count, b + 0x2c, 2);
        if (file != 7) continue;
        if (slot != 1 && slot != 2) return 0;
        const uint32_t from = slot == 1 ? 0x6000u : 0x6800u;
        for (uint32_t vram : {0x06400000u, 0x06600000u})
            std::memmove(reinterpret_cast<void *>(static_cast<uintptr_t>(vram + 0x7000u)), reinterpret_cast<void *>(static_cast<uintptr_t>(vram + from)), 0x800);
        const int dt = (0x7000 - static_cast<int>(from)) / 32;
        for (int k = 0; k < count && k < 32; ++k) {
            uint16_t a2;
            std::memcpy(&a2, b + 0x34 + k * 8 + 4, 2);
            a2 = static_cast<uint16_t>((a2 & ~0x3FFu) | ((a2 + dt) & 0x3FFu));
            std::memcpy(b + 0x34 + k * 8 + 4, &a2, 2);
        }
        const int16_t zero = 0;
        std::memcpy(b + 0x30, &zero, 2);
        sMgBannerGfxSlotUsed[0] = 1; sMgBannerGfxSlotUsed[slot] = 0;
        return 1;
    }
    return 0;
}
// numbers: the row's number (with its icons, modes 1, 2 and 4 -- gMgMenuRow's scoring at +8 -- closer to them; up to
// 24 dots, less for a long number so it never reaches the x: the numbers end at one x, 16 dots a big digit, and the
// DS's gap from the x is 40 dots less one digit)
extern "C" int sm64ds_mg_scores_dx(int numbers) {
    if (!mg_keep_on()) return 0;
    int32_t mode;
    std::memcpy(&mode, gMgMenuRow + 8, 4);
    const int closer = numbers && (mode == 1 || mode == 2 || mode == 4) ? std::clamp(40 - 16 * (g_mg_table_digits - 1), 0, 24) : 0;
    return -closer;
}
// The rows drawn closer together and up, for the buttons side by side under them: the five rows 0x28..0x88 24 dots
// apart become 18 apart from 0x24, and the row under them (this round's score when it placed nowhere, DS y 0xb0)
// comes up with them
extern "C" int sm64ds_mg_scores_y(int y) {
    if (!mg_keep_on()) return y;   // (at once: easing, the row under the five passed behind Play Again)
    return static_cast<int>(std::lround(0x24 + (y - 0x28) * 0.75f));
}
// Play Again / Quit drawn smaller there:
// sm64ds_oam_shrink, set over Banner_Draw, divides the DS sprite scale (20.12, 0 none). 3/4 exactly, from the
// first frame: the banners are 8-dot multiples of 32/64-dot pieces, so every piece lands on whole dots (0.8 left
// seams between them); 0x1555 is 4/3 just short, so the pieces' centres floor to the exact dot
extern "C" int sm64ds_oam_shrink = 0;
extern "C" int sm64ds_oam_shrink_x = 0;   // (across only, the same way: a turning card -- sm64ds_card_turn)
// The sprites the game draws as one picture turned or scaled (OAM::Render's list form with a scale or a turn: a card, a
// button) -- each piece's place in its picture, as the game gives it (whole DS pixels, before any scaling), and the
// point the picture turns about: the renderer composes the picture and draws it turned whole (HiresPresent::obj_group,
// tiles2d, twod_common's obj_group_art), not each piece placed by the DS's own rounding ("compose
// the card and then stretch that"). Built with the game's OAM list (OAM::Reset clears it, OAM::Flush hands it over).
static uint32_t g_obj_group_build[2][128][2], g_obj_group[2][128][2];
extern "C" void sm64ds_obj_group(int eng, int n, int px, int py, int rx, int ry, int first, int flips) {
    if (eng < 0 || eng > 1 || n < 0 || n >= 128 || first < 0 || first > n) return;
    g_obj_group_build[eng][n][0] = (static_cast<uint32_t>(px) & 0xFFFFu) | (static_cast<uint32_t>(py) & 0xFFFFu) << 16;
    g_obj_group_build[eng][n][1] = (static_cast<uint32_t>(rx) & 0x3FFu) | (static_cast<uint32_t>(ry) & 0x3FFu) << 10 |
                                   static_cast<uint32_t>(first) << 20 | static_cast<uint32_t>(flips & 3) << 27 | 1u << 31;
}
extern "C" void sm64ds_obj_group_reset(int engines) {
    for (int e = 0; e < 2; ++e)
        if (engines >> e & 1) std::memset(g_obj_group_build[e], 0, sizeof g_obj_group_build[e]);
    rt::mg_gap_reset(engines);
}
// The port's sprites past the DS's 128 a screen (ntr::OAM_N): each buffer's count as OAM::Flush leaves it (the frame
// built), and OAM::Load's copy of entries 128 on to the hardware past its OAM (ntr::OAM_MORE), the rest of those hidden
extern "C" uint32_t data_0209e674[], data_0209ea74[];   // (OAM.cpp's buffers: 256 x 8 bytes each, model_host.cpp)
extern "C" int data_0209e664, data_0209e670;            // (... how many are in each)
static int g_oam_flushed[2];
extern "C" void sm64ds_obj_group_flush(void) {
    std::memcpy(g_obj_group, g_obj_group_build, sizeof g_obj_group);
    rt::mg_gap_flush();
    g_oam_flushed[0] = data_0209e664;
    g_oam_flushed[1] = data_0209e670;
}
// main_buf / sub_buf: the buffer the main / sub engine gets this frame (0 data_0209e674, 1 data_0209ea74, -1 none)
extern "C" void sm64ds_oam_more_load(int main_buf, int sub_buf) {
    const int src[2] = {main_buf, sub_buf};
    for (int e = 0; e < 2; ++e) {
        uint32_t *hw = reinterpret_cast<uint32_t *>(static_cast<uintptr_t>(ntr::OAM_MORE + e * 0x400u));
        const int b = src[e];
        const int n = b < 0 ? 0 : std::clamp(g_oam_flushed[b] - 128, 0, ntr::OAM_N - 128);
        if (n) std::memcpy(hw, (b ? data_0209ea74 : data_0209e674) + 128 * 2, static_cast<size_t>(n) * 8);
        for (int k = n; k < ntr::OAM_N - 128; ++k) { hw[k * 2] = 0x200; hw[k * 2 + 1] = 0; }   // (hidden)
    }
}
// A card turning in the card games (the DS: five pictures -- back, back narrow, edge, face narrow, face -- held for
// times[frame] frames each): the full back, then the full face, stretched across by |cos| of the turn, smooth over the
// three in-between steps' time (the 2D engine's stretching, not more pictures). state 3 turns
// up (frame 1-3 rising), 5 down (3-1 falling). -> OAM::Render's inverse 20.12 scale across, 0 = the DS's own picture
// a card part way through its turn (u 0-1 across the DS's in-between pictures: back narrow, edge, face narrow): the
// stretch across for OAM::Render (sm64ds_oam_shrink_x, the next sprite drawn) and whether the face shows (past the
// middle) -- 0 not turning (u outside 0-1)
extern "C" int sm64ds_card_turn_u(int num, int den, int *face) {
    if (den <= 0 || num < 0 || num >= den) return 0;
    const float u = (static_cast<float>(num) + 0.5f) / static_cast<float>(den);
    *face = u >= 0.5f;
    const float s = std::max(std::fabs(std::cos(3.14159265f * u)), 1.0f / 32.0f);
    return static_cast<int>(std::lround(4096.0f / s));
}
extern "C" int sm64ds_card_turn(int state, int frame, int timer, const unsigned short *times, int *face) {
    if ((state != 3 && state != 5) || frame < 1 || frame > 3) return 0;
    const int t1 = times[1] & 0xff, t2 = times[2] & 0xff, t3 = times[3] & 0xff, total = t1 + t2 + t3;
    if (total <= 0) return 0;
    // (time along the turn from the back's side: up, frames 1-3 in order; down, 3-1 -- the face's side first)
    const int el = state == 3 ? (frame >= 2 ? t1 : 0) + (frame >= 3 ? t2 : 0) + timer
                              : (frame <= 2 ? t3 : 0) + (frame <= 1 ? t2 : 0) + timer;
    const int up = state == 3 ? el : total - 1 - el;
    return sm64ds_card_turn_u(std::clamp(up, 0, total - 1), total, face);
}
// The minigames' high-score sparkles (MgFx state 0, DrawSparkle): the DS cycles five pictures on the low four bits of
// the sparkle's falling timer -- a dot, the big X, the tall star, the small x, the plus -- so each frame swaps the + and
// x shapes and big and small ("build the smooth version", the 2D engine's turning and scaling,
// not swapped pictures). One picture, the tall star (the DS's 16 x 16 frame, data_ov004_020bea14[3]), drawn through
// OAM::Render's matrix (turned sprites come whole from their hi-res art): its size follows the DS frames' own sizes
// (ray reach over the star's), smoothed round the 16-frame cycle, and it turns a steady 11.25 degrees a frame -- half
// a turn a cycle, so the four-pointed star joins up seamlessly. m: OAM::Render's inverse 20.12 matrix; 0 = the DS's frame
extern "C" int sm64ds_mg_sparkle(int timer, int *m) {
    if (timer <= 0) return 0;
    static const float kSize[16] = {0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 1.0f, 1.0f, 1.0f,   // (timer & 15: 0-4 dot,
                                    0.55f, 0.5f, 0.55f, 0.55f, 1.0f, 1.0f, 1.0f, 0.2f};     //  5-6 X, 7 star, 8 x, 9 +...)
    const int k = timer & 15;
    const float s = std::max(0.25f * kSize[(k + 15) & 15] + 0.5f * kSize[k] + 0.25f * kSize[(k + 1) & 15], 0.1f);
    const float a = static_cast<float>(15 - k) * (3.14159265f / 16.0f);
    const float c = std::cos(a) / s, n = std::sin(a) / s;
    m[0] = static_cast<int>(std::lround(4096.0f * c));
    m[1] = static_cast<int>(std::lround(-4096.0f * n));
    m[2] = static_cast<int>(std::lround(4096.0f * n));
    m[3] = static_cast<int>(std::lround(4096.0f * c));
    return 1;
}
// Pinball's hit and pocket sparks (dScMgSmartball_c::RenderSparks): the DS shows three pictures over each spark's 16
// frames -- the big star, the middle one, the dot, the middle one, 4 frames each -- then the spark bursts again
// elsewhere. Drawn instead as the big star alone, through OAM::Render's scale and turn: its size those pictures'
// sizes (ray reach over the big star's: 1, 0.45, 0.15) eased between their middles round the 16 frames, and a gentle
// turn, 3 degrees a frame. tab[idx & ~3] is
// the set's big star (the sets: idx 4-7, 8-11, 12-15, the picture idx & 3)
extern "C" int sm64ds_oam_turn = 0;   // (OAM::Render's list form: added to the turn, 16-bit angle; 0 none)
extern "C" void Mg_RenderSpriteBoth(void *a0, int a1, int a2, int a3, int a4);
extern "C" void sm64ds_mg_spark_draw(int frame, void **tab, int idx, int x, int y, int pal, int prio) {
    static const float kMid[4] = {1.0f, 0.45f, 0.15f, 0.45f};   // (the pictures' sizes at frames 1.5, 5.5, 9.5, 13.5)
    const float f = static_cast<float>(frame & 15) - 1.5f;
    const int k = static_cast<int>(std::floor(f / 4.0f));
    const float t = (f - 4.0f * static_cast<float>(k)) / 4.0f, e = t * t * (3.0f - 2.0f * t);
    const float s = kMid[(k + 4) & 3] + (kMid[(k + 5) & 3] - kMid[(k + 4) & 3]) * e;
    sm64ds_oam_shrink = static_cast<int>(std::lround(4096.0f / std::max(s, 0.1f)));
    sm64ds_oam_turn = static_cast<int>(std::lround(static_cast<float>(frame & 15) * 65536.0f * 3.0f / 360.0f));
    Mg_RenderSpriteBoth(tab[idx & ~3], x, y, pal, prio);
    sm64ds_oam_shrink = 0;
    sm64ds_oam_turn = 0;
}
static float mg_banner_size() { return mg_keep_on() ? 0.75f : 1.0f; }
extern "C" int sm64ds_mg_banner_shrink(int file) { return file >= 0 && file <= 2 && mg_keep_on() ? 0x1555 : 0; }
extern "C" void sm64ds_mg_banner_place(int c, int *x, int *y) {   // (Play Again 0 left, Quit 1 or 2 right)
    if (!mg_keep_on() || c < 0 || c > 2) return;
    *x = c == 0 ? 0x40 : 0xc0; *y = 0xa9;
}
uint32_t g_mg_press;   // bit 31 shown, 0-7 x, 8-15 y, 16 the flash, 17 on the top screen
static uint64_t g_mg_press_at;   // (the frame it was drawn: never left up stale)
extern "C" int sm64ds_mg_press(int x, int y, int phase) {
    if (!sm64ds_touchless) return 0;
    sm64ds_mg_wait_touch();
    if (g_mg_scores_at == g_frames) return 1;   // (the high scores: no button -- the page moves on by itself)
    const bool top = !(reg16(0x04000304) & 0x8000);   // (the sub engine's sprites: the top screen when POWCNT1 bit 15 is clear)
    g_mg_press = 1u << 31 | static_cast<uint32_t>(std::clamp(x, 0, 255)) | static_cast<uint32_t>(std::clamp(y + 2, 0, 191)) << 8 |
                 (phase ? 1u << 16 : 0u) | (top ? 1u << 17 : 0u);
    g_mg_press_at = g_frames;
    return 1;
}
static int mg_kind(uint16_t scene);
// Curling's throw in Touchless mode (both curling games; hostfix_manual.json): the DS takes the throw from the held
// shell's last move, in whole dots and clamped to the shell's box -- a move of one dot is undone, a move cut short at
// the throw line halves the power -- fine for a stylus, wild for the pad's swing. Here the stylus's own path, its
// last four frames: the power and angle the DS's formula gives for that average move (the side move halved, 9 x 256
// a dot, 0xc000 at most). Only the touch is read, so replays repeat it.
static int g_curl_n, g_curl_x[5], g_curl_y[5];
extern "C" void sm64ds_curl_hist(int held, int x, int y) {
    if (!held) { g_curl_n = 0; return; }
    for (int i = 4; i > 0; --i) { g_curl_x[i] = g_curl_x[i - 1]; g_curl_y[i] = g_curl_y[i - 1]; }
    g_curl_x[0] = x; g_curl_y[0] = y;
    if (g_curl_n < 5) ++g_curl_n;
}
extern "C" int sm64ds_curl_get(int *sx, int *sy) {   // (the move over the last k frames; returns the power, 0 none)
    const int k = g_curl_n - 1;
    if (k < 1) return 0;
    *sx = g_curl_x[0] - g_curl_x[k]; *sy = g_curl_y[0] - g_curl_y[k];
    const float hx = (float)*sx * 0.5f, d = __builtin_sqrtf(hx * hx + (float)*sy * (float)*sy) / (float)k;
    const int mag = (int)(d * 9.0f * 256.0f);
    return mag >= 0xc000 ? 0xc000 : mag;
}
// Debug -> Minigames (game_minigames): the minigame select, every minigame on it -- the select's unlock check
// answered yes (MiniGm_IsUnlocked, hostfix_manual.json) while it lasts, the save's own unlocked bits never touched.
// (They had been set while the select was up and put back for each game: the select back from a game loaded its
// cards before they were set again -- no cards after quitting a minigame -- and the select's
// own saves, a NEW! seen, wrote every game unlocked into the player's save)
static int g_mg_debug;   // 0 off, 1 asked, 2 fading to the select, 3 there (or in a game from it)
EXPORT("game_minigames") void game_minigames() { if (!g_mg_debug) g_mg_debug = 1; }
extern "C" int sm64ds_mg_all_unlocked(void) {
    static const bool test = std::getenv("SM64DS_MG") != nullptr;   // (scripted test runs: SM64DS_MG starts any row)
    return g_mg_debug != 0 || test;
}
static void mg_debug_step() {
    if (!g_mg_debug || !gCurrentScene) return;
    const uint16_t scene = *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(gCurrentScene) + 0xc);
    if (g_mg_debug == 1) {
        StartMinigameMenu(0);
        g_mg_debug = 2;
        return;
    }
    if (scene == 5) g_mg_debug = 3;
    else if (g_mg_debug == 3 && !mg_kind(scene)) g_mg_debug = 0;   // (left for the title: done)
}
static int mg_kind(uint16_t scene) {
    if (scene == 5) return 1;   // (StartMinigameMenu's scene)
    if (scene < 0x169 || scene > 0x186) return 0;
    switch (scene) {   // the play field over both screens: lines drawn down them, things flung or falling from one to the other
    case 0x170: case 0x171: case 0x173: case 0x174: case 0x175: case 0x176: case 0x177: case 0x178: case 0x179:
    case 0x17a: case 0x180: case 0x181:
        return 3;
    default: return 2;
    }
}
struct MgTarget { int x, y, w, h, id = -1, r = -1, vx = 0, vy = 0, a = 0, trace = 0; };   // a button: its middle and size (the D-pad cursor's
                         // halo round it); a game's pick also its id (mg_pick.cpp), the cursor staying on it as it moves. r the
                         // corners' round in dots (-1 the halo's guess), vx, vy where the thing itself sits from the tap point,
                         // a its turn (256 a full turn: the flower's petals) -- the halo hugs the thing;
                         // trace: its outline from the sprites drawing it (mg_trace), the box only where none are found
struct MgPick { int16_t x, y, w, h, id; int16_t vx = 0, vy = 0, r = -1, a = 0, trace = 1; };
extern "C" int sm64ds_mg_pick(int scene, void *sc, MgPick *out, int max);
extern "C" int sm64ds_mg_bot_goal(int scene, void *sc, int *id, int *x, int *y);   // (mg_pick.cpp: SM64DS_MG_BOT)   // (mg_pick.cpp: what a game lets you pick now)
extern "C" void sm64ds_gx_d3d_delay(int on);                                   // (ntr gx.cpp: a frame's 3D shown the next, as the DS)
extern "C" int sm64ds_mg_jump(int scene, MgPick *out, int max);
extern "C" const void *sm64ds_mg_jump_mario(int id);                              // (mg_pick.cpp: that Mario)
extern "C" void sm64ds_gx_mark(int on);
static const void *g_mg_glow_mario;   // the Bounce games' Mario A would bounce (mg_pad), drawn marked: the host glows round him
// (hostfix_manual.json: dMgJump3DMario_c::Draw calls it round his model) -- marked as a player's own (mark 3), which the
// host reads as his in these games (mgGlow)
extern "C" void sm64ds_mg_glow(const void *m, int on) { sm64ds_gx_mark(on && m && m == g_mg_glow_mario ? 3 : 0); }            // (mg_pick.cpp: the Bounce games' Marios a tap reaches)
// The buttons the cursor moves between: the select's games (the characters by Up / Down, the pages by L / R, the exit
// by B -- mg_pad); a game's pause (Continue, Quit, Options), its options page, or the end's Play Again and Quit; in
// play what the game lets you pick (*play set: Wanted's heads, the cards, the cups -- mg_pick.cpp). 0 when there is
// nothing to pick (the pointer alone)
static int mg_targets(uint16_t scene, MgTarget *t, int max, int *back, bool *play) {
    int n = 0;
    *back = -1;
    *play = false;
    if (scene == 5) {
        void *self = gCurrentScene;
        if (gMgMenuPage == 0) {
            for (int row = 0; row < 2; ++row)
                for (int col = 0; col < 3; ++col)
                    if (MiniGm_IsUnlocked(self, gMgGroupBase + row * 0xc + col * 4)) t[n++] = {0x58 + col * 0x30, 0x3c + row * 0x48, 46, 71, -1, 3};
        } else {
            for (int col = 0; col < 3; ++col)
                if (MiniGm_IsUnlocked(self, gMgGroupBase + 0x18 + col * 4)) t[n++] = {0x78 + col * 0x30, 0x5c, 46, 72, -1, 3};
        }
        return n;
    }
    if (mg_kind(scene) < 2 || !gMgScene) return 0;
    const uint8_t *s = static_cast<const uint8_t *>(gMgScene);
    int32_t open;
    std::memcpy(&open, s + 0x4628, 4);   // dScMgBase_c::mMenuOpen
    if (!open) {
        MgPick p[128];
        const int k = sm64ds_mg_pick(scene, gMgScene, p, std::min(max, 128));
        if (k > 0) {
            for (int i = 0; i < k; ++i) t[i] = {p[i].x, p[i].y, p[i].w, p[i].h, p[i].id, p[i].r, p[i].vx, p[i].vy, p[i].a, p[i].trace};
            *play = true;
            return k;
        }
    }
    if (!open) {   // the end's Play Again and Quit (MgBanner: x 0x10, y 0x12, mFileIndex 0x20 -- 0 Play Again, 1 or 2 Quit)
        for (int i = 0; i < 3; ++i) {
            const uint8_t *b = gMgBanners + i * 0x134;
            int32_t file;
            int16_t x, y;
            std::memcpy(&file, b + 0x20, 4); std::memcpy(&x, b + 0x10, 2); std::memcpy(&y, b + 0x12, 2);
            // (from the moment one is on the screen, sliding in too, not only once it arrived: the selection always on a
            // button)
            if (file >= 0 && file <= 2 && x >= 0 && x <= 255 && y >= 0 && y <= 191) {
                if (file != 0) *back = n;
                const float k = mg_banner_size();   // (drawn smaller under kept scores)
                t[n++] = {x, y, static_cast<int>(std::lround(128 * k)), static_cast<int>(std::lround(38 * k)), -1, 5};
            }
        }
        if (n == 2 && *back == 0) { std::swap(t[0], t[1]); *back = 1; }   // (Play Again first: the cursor starts there)
        return n;
    }
    if (s[0xf4 + 0x124]) {   // mTouchOptions.mActive: the options page (the sound mode's arrows, the backlight, Back)
        static const MgTarget opt[5] = {{0x64, 0x38, 16, 20, -1, 3}, {0xf4, 0x38, 16, 20, -1, 3}, {0x8c, 0x68, 54, 32, -1, 5}, {0xcc, 0x68, 54, 32, -1, 5}, {0x80, 0xa8, 62, 32, -1, 5}};
        for (const MgTarget &o : opt) t[n++] = o;
        *back = 4;
        return n;
    }
    int16_t it[6], cur;
    std::memcpy(it, s + 0x4634, sizeof it);   // mMenuItem0X/Y, 1X/Y, 2X/Y: Continue, Quit, Options
    std::memcpy(&cur, s + 0x4646, 2);        // mMenuCursor: one already picked
    if (cur >= 0) return 0;
    for (int i = 0; i < 3; ++i) t[n++] = {it[2 * i], it[2 * i + 1], 126, 34, -1, 5};
    return n;
}
namespace { using rt::g_stick_x; using rt::g_stick_y; }   // (the left stick: rt/camera.cpp's, read-only here)
extern "C" void sm64ds_mg_slides(void *sc, int *out);              // (mg_pick.cpp: Mario's Slides' board, for the pad's rung)
extern "C" int sm64ds_mg_slides_ok(void *sc, int g, int y0, int y1);
extern "C" int sm64ds_mg_trmp(int scene, MgPick *out, int max);                // (mg_pick.cpp: the Trampoline games' Marios in the air)
extern "C" const void *sm64ds_mg_trmp_mario(int scene, int id);
extern "C" int sm64ds_mg_trmp_ok(int x0, int y0, int x1, int y1);              // (whether TrmpLine_Create would take that line)
extern "C" int sm64ds_mg_boo(void *sc);                              // (mg_pick.cpp: Hide and Boo Seek's dark rubbable now)
uint32_t g_mg_line;   // Mario's Slides' rung to come (HiresPresent::mg_line): x0, y0, x1, y1
uint32_t g_mg_box;   // the cursor's button size (HiresPresent::mg_box): w (0-7), h (8-15), bit 16 the A RULES prompt on the top screen,
                     // 17-21 the corners' round in dots + 1 (0 the halo's guess), 22-29 the halo's turn (MgTarget::a), 30-31 the
                     // thing's outline wanted (mg_trace: 1 its sprites, 2 only those in the main one's colours)
// the D-pad cursor on t: the halo round the thing itself (HiresPresent::mg's x, y its middle; mg_box its size, round, turn)
// The pick a D-pad press or a stick's lean goes to from (x, y), the way (ux, uy) points (a unit, or the D-pad's
// four): the nearest roughly that way -- within 65 degrees of it, the sideways distance counting double -- or, none
// there, the nearest on that side at all. -1: nothing that way
static int mg_nearest_way(const MgTarget *t, int n, int skip, int x, int y, float ux, float uy) {
    const float l = std::hypot(ux, uy);
    if (l <= 0) return -1;
    ux /= l; uy /= l;
    int best = -1, wide = -1;
    float bs = 1e30f, ws = 1e30f;
    for (int i = 0; i < n; ++i) {
        if (i == skip) continue;
        const float vx = static_cast<float>(t[i].x - x), vy = static_cast<float>(t[i].y - y), along = vx * ux + vy * uy;
        // (things on top of each other -- Wigglers bunched together
        //   -- taken in turn first: right or down the next in the
        //  list, left or up the one before, then on that way)
        if (skip >= 0 && std::hypot(vx, vy) < 10.0f && ((ux + uy > 0) ? i > skip : i < skip)) {
            const float sc = 0.01f * static_cast<float>(std::abs(i - skip));
            if (sc < bs) { bs = sc; best = i; }
            continue;
        }
        if (along <= 0.5f) continue;
        const float side = std::fabs(vx * uy - vy * ux), sc = along + 2 * side;
        if (side <= along * 2.15f) { if (sc < bs) { bs = sc; best = i; } }
        else if (sc < ws) { ws = sc; wide = i; }
    }
    return best >= 0 ? best : wide;
}
// The end's Play Again and Quit on the screen (sliding in too): a game's own pad handling stands aside for the general picking
static bool mg_end_buttons() {
    for (int i = 0; i < 3; ++i) {
        const uint8_t *b = gMgBanners + i * 0x134;
        int32_t file;
        int16_t x, y;
        std::memcpy(&file, b + 0x20, 4); std::memcpy(&x, b + 0x10, 2); std::memcpy(&y, b + 0x12, 2);
        if (file >= 0 && file <= 2 && x >= 0 && x <= 255 && y >= 0 && y <= 191) return true;   // (on the screen, sliding in too)
    }
    return false;
}
static void mg_show(const MgTarget &t) {
    const int x = std::clamp(t.x + t.vx, 0, 255), y = std::clamp(t.y + t.vy, 0, 191);
    g_mg_present |= 1u << 8 | static_cast<uint32_t>(x) << 16 | static_cast<uint32_t>(y) << 24;
    g_mg_box = (g_mg_box & 1u << 16) | static_cast<uint32_t>(t.w & 0xFF) | static_cast<uint32_t>(t.h & 0xFF) << 8 |
               static_cast<uint32_t>(std::clamp(t.r + 1, 0, 31)) << 17 | static_cast<uint32_t>(t.a & 0xFF) << 22 |
               static_cast<uint32_t>(t.trace & 3) << 30;
}
static void mg_pad(uint32_t &keys, int32_t &tx, int32_t &ty, uint32_t &down) {
    static uint32_t was;
    static int cur = -1, set = -1, tap_left = 0;
    static bool pointer_mode;   // the host's pointer moved since the D-pad did: A touches where it is, the cursor hidden
    static int32_t tap_x, tap_y, ptr_x = -1, ptr_y = -1;
    static uint16_t scene_was;
    static int cur_id = -1, cur_x = 128, cur_y = 96, picked_id = -1;
    static MgTarget cur_t{};   // (its halo, kept while the cursor stays on one picked)   // in play: the pick the cursor is on (it moves, its index changes)
    static int carry, carry_f;                          // Bob-omb sorting: 1 a bomb held at carry_x/y, 2 carried to a pen
    static float carry_x, carry_y, carry_to;
    // SM64DS_MG_BOT (scripted test runs): a touchless player -- the D-pad toward the pick it wants (mg_pick.cpp's
    // sm64ds_mg_bot_goal), A once the cursor is on it; the host's own A is held off meanwhile. No goal: the host's
    // keys as they are (the run's A presses go through the pages between)
    static const bool bot = std::getenv("SM64DS_MG_BOT") != nullptr;
    if (bot && gCurrentScene && sm64ds_touchless) {
        static int tick, tries, goal_was = -1;
        const uint16_t sc_id = *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(gCurrentScene) + 0xc);
        int gid, gx, gy;
        if (sm64ds_mg_bot_goal(sc_id, gMgScene, &gid, &gx, &gy)) {
            keys &= ~0xF1u;
            if (gid != goal_was) { goal_was = gid; tries = 0; }
            if (++tick % 6 == 0) {
                if (cur_id == gid) keys |= 0x01;
                else {
                    // the way it lies most, now and then (a fixed pseudo-random third) the other way, as a player
                    // would round heads in the way; a long way off still: logged (a pick the D-pad can't reach is a bug)
                    static uint32_t rnd = 12345;
                    rnd = rnd * 1103515245u + 12345u;
                    const int dx = gx - cur_x, dy = gy - cur_y;
                    const bool major_x = std::abs(dx) >= std::abs(dy), minor = major_x ? dy != 0 : dx != 0;
                    const bool across = major_x != (minor && (rnd >> 16) % 3 == 0);
                    keys |= across ? (dx > 0 ? 0x10u : 0x20u) : (dy > 0 ? 0x80u : 0x40u);
                    if (++tries % 40 == 0)
                        std::fprintf(stderr, "MGBOT %u stuck: goal %d at %d,%d, cursor %d at %d,%d\n", static_cast<unsigned>(g_frames), gid, gx, gy,
                                     cur_id, cur_x, cur_y);
                }
            }
        } else tick = 0;
    }
    uint32_t pressed = keys & ~was;
    was = keys;
    // where the cursor was shown these last frames (the host's pointer follows it there a frame or two late): the
    // pointer arriving at one is not the player moving it. Before, a pick shown off its touch point (vx, vy) or one
    // moving had the pointer "moved" after every step, and the halo fell back to the round pointer at random (the
    // user)
    static int shown_x[8], shown_y[8], shown_n;
    if (g_mg_present & 1u << 8) {
        for (int i = 7; i > 0; --i) { shown_x[i] = shown_x[i - 1]; shown_y[i] = shown_y[i - 1]; }
        shown_x[0] = static_cast<int>((g_mg_present >> 16) & 0xFF); shown_y[0] = static_cast<int>(g_mg_present >> 24);
        shown_n = std::min(shown_n + 1, 8);
    }
    // SM64DS_MG_CURSOR_LOG (test runs): each frame the last frame's cursor -- the halo up or not, where, on which pick,
    // the pointer mode -- and the pointer the host sent, to stderr
    static const bool cur_log = std::getenv("SM64DS_MG_CURSOR_LOG") != nullptr;
    if (cur_log)
        std::fprintf(stderr, "MGCUR %u halo %d at %d,%d id %d ptr %d,%d pm %d end %d press %d\n", static_cast<unsigned>(g_frames), (g_mg_present >> 8) & 1,
                     static_cast<int>((g_mg_present >> 16) & 0xFF), static_cast<int>(g_mg_present >> 24), cur_id, tx, ty, pointer_mode ? 1 : 0,
                     mg_end_buttons() ? 1 : 0, static_cast<int>(g_mg_press >> 31));
    auto was_shown = [&](int32_t x, int32_t y) {
        for (int i = 0; i < shown_n; ++i) if (shown_x[i] == x && shown_y[i] == y) return true;
        return false;
    };
    g_mg_glow_mario = nullptr;
    g_mg_line = 0;
    g_mg_press = 0;
    const uint16_t scene = gCurrentScene ? *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(gCurrentScene) + 0xc) : 0;
    const int kind = mg_kind(scene);
    const uint32_t halo_was = g_mg_present & 0xFFFF2100u, box_was = g_mg_box;   // (last frame's halo: bit 8, its red, where)
    g_mg_present = static_cast<uint32_t>(kind);
    g_mg_box = 0;
    // how the host's A (or R2) and stick touch in play (bits 9-10, and 12 for 4): 1 the slingshots (Bob-omb Squad, the
    // basket throw: A grabs, the stick pulls, letting go of A fires), 2 curling's flick (the same pull, then swung forward
    // through the grab), 3 the snowball's rub (a drag that never runs off the screen's edge), 4 Pinball's spring (pulled
    // down only), 7 the Bounce games (A is the game's here, below: the host only keeps R2 and its pointer off)
    // (7 only while there is no PLAY AGAIN / QUIT: on the end screen the halo is the buttons', not a Mario's glow --
    // no halo on the Trampoline high score, so no telling which button A would press)
    const uint32_t band = scene == 0x170 || scene == 0x171 ? 1 : scene == 0x176 || scene == 0x177 ? 2 : scene == 0x179 ? 3 : scene == 0x178 ? 4
                        : (scene == 0x174 || scene == 0x175 || scene == 0x180 || scene == 0x181) && !mg_end_buttons() ? 7 : 0;
    g_mg_present |= (band & 3) << 9 | (band & 4) << 10;
    // which game (bits 3-7: the scene less 0x168) and its pause up (bit 11): the host's controls page beside the rules
    if (kind >= 2) {
        g_mg_present |= static_cast<uint32_t>(scene - 0x168) << 3;
        int32_t open = 0;
        if (gMgScene) std::memcpy(&open, static_cast<const uint8_t *>(gMgScene) + 0x4628, 4);   // (mMenuOpen)
        if (open) g_mg_present |= 1u << 11;   // (the host's rubber band rests while it is up)
        if (scene == 0x173) {   // (Mario's Slides' GO! entry: the host's controls page says so)
            int st[4];
            sm64ds_mg_slides(gMgScene, st);
            if (st[2]) g_mg_present |= 1u << 14;
        }
    }
    if (scene != scene_was) { scene_was = scene; cur = -1; tap_left = 0; pointer_mode = false; carry = 0; shown_n = 0; }
    // the two-screen 3D games (dScMgD3DBase_c's: the Bounce and Trampoline games) show their 3D a frame late, as the DS
    sm64ds_gx_d3d_delay(scene == 0x174 || scene == 0x175 || scene == 0x180 || scene == 0x181);
    if (!kind) return;
    const int32_t host_x = tx, host_y = ty;   // (the host's own pointer, before a tap of the cursor's stands in for it)
    if (tap_left > 0) { --tap_left; tx = tap_x; ty = tap_y; down = 1; }   // a tap the cursor made: held a few frames
    if (!sm64ds_touchless) return;
    // a fade or wipe the game stops for: no picks. A window wipe closing over the screen (its shape shrinking, or not yet
    // grown) keeps last frame's halo, and the renderer hides it outside the wipe with what it is round (ui.mm
    // drawPointer); anything else -- the next round opening, a plain fade -- none: what it was round has gone
    static int wipe_last = 0x200000;
    if (sm64ds_mg_fading(gMgScene)) {
        if (rt::wipe_lines()) {
            const int w = rt::g_wipe_interp[data_0209f60c & 1];
            if (w <= wipe_last && (halo_was & 0x100u)) { g_mg_present |= halo_was; g_mg_box = box_was; }
            wipe_last = w;
        }
        // A and the D-pad held back meanwhile (Start still pauses): the game takes no picks, but its pause opened on
        // any button -- A pressed as the star wipe into Wiggler's next level ended paused it (a test run)
        if (mg_kind(scene) >= 2) keys &= ~0xF1u;
        return;
    }
    wipe_last = 0x200000;
    // The two Bounce games (A bounces the Mario in the halo -- the lowest one falling, or the one
    // B moved it to (B: the next one up, round again from the lowest) -- the way the stick leans or the D-pad points,
    // none straight up. On the DS a tap's offset across him sets how far sideways he goes (a tap on his left sends him
    // right, 24 dots off at most); here the stick's lean is that offset, the way he is to go. A on a tumbling Mario
    // cuts his tumble short, as a tap there did
    if ((scene == 0x174 || scene == 0x175) && !(g_mg_present & 1u << 11)) {
        static int jump_id = -1;
        MgPick m[3];
        const int k = sm64ds_mg_jump(scene, m, 3);
        if (k > 0) {
            int order[3];   // lowest first (his feet furthest down), then by slot
            for (int i = 0; i < k; ++i) order[i] = i;
            std::sort(order, order + k, [&](int a, int b) { return m[a].y != m[b].y ? m[a].y > m[b].y : m[a].id < m[b].id; });
            int pos = 0;
            for (int i = 0; i < k; ++i) if (m[order[i]].id == jump_id) pos = i + 1;
            if (!pos) jump_id = -1;   // (the one chosen bounced off or was lost: back to the lowest)
            int cur = pos ? order[pos - 1] : order[0];
            if ((pressed & 0x02) && k > 1) {
                cur = order[(pos ? pos : 1) % k];
                jump_id = m[cur].id;
                func_02012790(0x96);
            }
            if ((pressed & 0x01) && !down) {
                float aim = static_cast<float>(g_stick_x) / 4096.0f;
                if (std::abs(g_stick_x) < 300) aim = (keys & 0x10) ? 1.0f : (keys & 0x20) ? -1.0f : 0.0f;
                aim = std::clamp(aim, -1.0f, 1.0f);
                const int off = static_cast<int>(std::lround(aim * 23));
                tap_x = std::clamp(m[cur].x - off, 0, 255); tap_y = std::clamp(m[cur].y - 0x20, 0, 191);
                tap_left = 2; tx = tap_x; ty = tap_y; down = 1;
            }
            keys &= ~0x03u;   // (A and B are the halo's here)
            const int hy = std::clamp(m[cur].y - 14, 0, 191);
            g_mg_present |= 1u << 8 | static_cast<uint32_t>(m[cur].x & 0xFF) << 16 | static_cast<uint32_t>(hy) << 24;
            g_mg_box = 30u | 40u << 8;
            g_mg_glow_mario = sm64ds_mg_jump_mario(m[cur].id);
            return;
        }
        keys &= ~0x02u;   // (B is the halo's here, even with no Mario to move it to: it paused the game -- Start does)
    }
    // The two Trampoline games: the Mario A would put a trampoline
    // under glows -- the lowest in the air on the touch screen, or the one B moved it to (Trampoline Terror's several);
    // A draws one, as a stroke the game reads as the stylus's (2 frames down at one end, 2 at the other, let go), 28
    // dots below his feet where his drift takes him meanwhile, 60 long (the game's shortest is 48) and middled under
    // him (the strong bounce). The stick's lean (or Left / Right) tilts it to send him that way, up to 50 degrees (the
    // game takes 70): the end on his way lower. None the game would refuse (all three out, or crossing one) -- A does
    // nothing there rather than the stylus's fail sound
    if ((scene == 0x180 || scene == 0x181) && !(g_mg_present & 1u << 11)) {
        static int trmp_id = -1, seq, sx0, sy0, sx1, sy1;
        static int hx[8][8], hy[8][8], hn[8];   // each one's last 8 screen points (his screen point moves every other frame)
        static uint64_t hseen[8];                // (and when: one back on the screen starts afresh)
        static float vx[8], vy[8];
        static uint64_t seen;
        if (seen + 2 < g_frames) { trmp_id = -1; seq = 0; for (int &v : hn) v = 0; }
        seen = g_frames;
        if (seq) {
            ++seq;
            if (seq <= 2) { tx = sx0; ty = sy0; down = 1; } else if (seq <= 4) { tx = sx1; ty = sy1; down = 1; } else seq = 0;
        }
        MgPick m[8];
        const int k = sm64ds_mg_trmp(scene, m, 8);
        for (int i = 0; i < k; ++i) {   // each one's screen pace (dots a frame): across over 8 frames, down over the last 2
            const int id = m[i].id & 7;
            if (hseen[id] + 1 < g_frames) hn[id] = 0;
            hseen[id] = g_frames;
            const int n = hn[id];
            for (int j = 7; j > 0; --j) { hx[id][j] = hx[id][j - 1]; hy[id][j] = hy[id][j - 1]; }
            hx[id][0] = m[i].x; hy[id][0] = m[i].y; hn[id] = std::min(n + 1, 8);
            vx[id] = hn[id] >= 8 ? (hx[id][0] - hx[id][7]) / 7.0f : 0.0f;
            vy[id] = hn[id] >= 3 ? (hy[id][0] - hy[id][2]) / 2.0f : 0.0f;
        }
        if (k > 0) {
            int order[8];   // lowest first (his feet furthest down), then by slot
            for (int i = 0; i < k; ++i) order[i] = i;
            std::sort(order, order + k, [&](int a, int b) { return m[a].y != m[b].y ? m[a].y > m[b].y : m[a].id < m[b].id; });
            int pos = 0;
            for (int i = 0; i < k; ++i) if (m[order[i]].id == trmp_id) pos = i + 1;
            if (!pos) trmp_id = -1;
            int cur = pos ? order[pos - 1] : order[0];
            if ((pressed & 0x02) && k > 1) {
                cur = order[(pos ? pos : 1) % k];
                trmp_id = m[cur].id;
                func_02012790(0x96);
            }
            if ((pressed & 0x01) && !down && !seq) {
                float aim = static_cast<float>(g_stick_x) / 4096.0f;
                if (std::abs(g_stick_x) < 300) aim = (keys & 0x10) ? 1.0f : (keys & 0x20) ? -1.0f : 0.0f;
                aim = std::clamp(aim, -1.0f, 1.0f);
                const int id = m[cur].id & 7;
                // where he comes down to the line: up and over at the games' fall (measured: 0.1 dots a frame faster
                // each frame, to 2.15), across at his pace, off the side walls
                const float gap = 28, wall0 = scene == 0x180 ? 0x24 : 0x18, wall1 = scene == 0x180 ? 0xd4 : 0xe8;
                const float cy = m[cur].y + gap;
                float px = m[cur].x, py = m[cur].y, pvx = vx[id], pvy = vy[id];
                for (int f = 0; f < 120 && py < cy; ++f) {
                    pvy = std::min(pvy + 0.1f, 2.15f); py += pvy; px += pvx;
                    if (px < wall0 + 4 || px > wall1 + 4) { pvx = -pvx; px = std::clamp(px, wall0 + 4, wall1 + 4); }
                }
                const float cx = std::clamp(px, wall0 + 6, wall1 - 6);
                const float th = aim * 50.0f * 3.14159265f / 180.0f, h = 30;
                const int x0 = static_cast<int>(std::lround(cx - h * std::cos(th))), y0 = static_cast<int>(std::lround(cy - h * std::sin(th)));
                const int x1 = static_cast<int>(std::lround(cx + h * std::cos(th))), y1 = static_cast<int>(std::lround(cy + h * std::sin(th)));
                if (std::max(y0, y1) < 0xbc && std::min(y0, y1) >= 0 && sm64ds_mg_trmp_ok(x0, y0, x1, y1)) {
                    sx0 = x0; sy0 = y0; sx1 = x1; sy1 = y1; seq = 1;
                    tx = sx0; ty = sy0; down = 1;
                }
            }
            keys &= ~0x03u;   // (A and B are the glow's here)
            const int hy = std::clamp(m[cur].y - 14, 0, 191);
            g_mg_present |= 1u << 8 | static_cast<uint32_t>(m[cur].x & 0xFF) << 16 | static_cast<uint32_t>(hy) << 24;
            g_mg_box = 30u | 40u << 8;
            g_mg_glow_mario = sm64ds_mg_trmp_mario(scene, m[cur].id);
            return;
        }
        keys &= ~0x02u;   // (B is the glow's here, even with no Mario to move it to: it paused the game -- Start does)
        if (seq) return;
    }
    // Hide and Boo Seek (a torch ring on the dark -- either stick moves it, faster the further it
    // leans (the D-pad at a steady pace). A held rubs wherever the ring goes, as the stylus dragged (the game draws an
    // 8-dot stroke from the last point it rubbed whenever the touch has moved over 3 dots). (Once, A pinned
    // the ring and the stick scratched round the pin, 40 dots at most; the whole room can't be
    // reached in a round's 3 seconds that way, so A is held and the stick sweeps)
    if (scene == 0x183 && gMgScene && !(g_mg_present & 1u << 11)) {
        static float bx = 128, by = 96;
        static bool was_on;
        const bool on = sm64ds_mg_boo(gMgScene) != 0;
        if (on && !was_on) { bx = 128; by = 96; }   // (each round from the middle)
        was_on = on;
        if (on) {
            const float lx = g_stick_x / 4096.0f, ly = g_stick_y / 4096.0f, r = std::hypot(lx, ly);
            if (r > 0.01f) {
                const float sp = 1.5f + 8.0f * std::min(1.0f, r) * std::min(1.0f, r);   // (a full lean: the screen in under half a second)
                bx += lx / r * sp; by -= ly / r * sp;
            } else {
                bx += (keys & 0x10) ? 3.5f : (keys & 0x20) ? -3.5f : 0.0f;
                by += (keys & 0x80) ? 3.5f : (keys & 0x40) ? -3.5f : 0.0f;
            }
            bx = std::clamp(bx, 4.0f, 251.0f); by = std::clamp(by, 4.0f, 187.0f);
            const float px = bx, py = by;
            if (keys & 0x01) { tx = static_cast<int32_t>(std::lround(px)); ty = static_cast<int32_t>(std::lround(py)); down = 1; }
            g_mg_present |= 1u << 8 | static_cast<uint32_t>(std::lround(px)) << 16 | static_cast<uint32_t>(std::lround(py)) << 24;
            keys &= ~(0x01u | 0x02u | 0xF0u);
            return;
        }
    }
    // Mario's Slides, both entries (the halo round a see-through rung across a gap between two
    // lines -- Left / Right the gap, Up / Down (or the stick) its height; A held, Up / Down tilt its right end; A let go
    // draws it, as a stroke from the one line to the other (HandlePen's way: down by the left line, across, up by the
    // right). One the game would refuse (touching another) shows red, and A does nothing there. R held: the side tabs
    // held (the faster slide, the first entry); the GO! entry's GO! is under the board, Down past its foot
    // (not once the end's Play Again and Quit are up: the general picking below has those -- the
    // slides kept every press there, and neither the pad, the stick nor the keys could choose)
    if (scene == 0x173 && gMgScene && !(g_mg_present & 1u << 11) && g_mg_wait_at + 2 < g_frames && !mg_end_buttons()) {
        static int gap = 1, y0 = 48, y1 = 48, seq, rep, sx_arm = 1;
        static bool on_go, a_held;
        static uint64_t seen;
        if (seen + 2 < g_frames) { gap = 1; y0 = y1 = 48; seq = 0; rep = 0; on_go = a_held = false; }
        seen = g_frames;
        int st[4];
        sm64ds_mg_slides(gMgScene, st);
        const int L = 0x20 + 0x40 * gap, R = L + 0x40, foot = std::max(8, st[1] - 4);
        if (seq) {   // the stroke: 2 frames down by the left line, 2 by the right, then let go
            ++seq;
            if (seq <= 5) { const bool at_l = seq <= 3; tx = at_l ? L + 6 : R - 6; ty = at_l ? y0 : y1; down = 1; }
            else { seq = 0; y1 = y0; }
            g_mg_present |= 1u << 8 | static_cast<uint32_t>((L + R) / 2) << 16 | static_cast<uint32_t>(((y0 + y1) / 2) & 0xFF) << 24;
            g_mg_box = 74u | static_cast<uint32_t>(std::abs(y1 - y0) + 12) << 8;   // (the halo stays round the stroke)
            keys &= ~(0x01u | 0x02u | 0xF0u | 0x100u);
            return;
        }
        if (st[0] || (st[2] && !st[3])) {
            const bool go_ok = st[2] && !st[3];
            // Up / Down: a press a step of 4, held a while 2 a frame; the stick 0-3 a frame by its lean
            int dy = 0;
            if (keys & 0xC0) { ++rep; if ((pressed & 0xC0) || rep > 8) dy = (keys & 0x80) ? ((pressed & 0x80) ? 4 : 2) : ((pressed & 0x40) ? -4 : -2); }
            else rep = 0;
            if (std::abs(g_stick_y) > 700) dy += static_cast<int>(-g_stick_y * 3 / 4096);
            int dx = (pressed & 0x10) ? 1 : (pressed & 0x20) ? -1 : 0;
            if (std::abs(g_stick_x) < 1200) sx_arm = 1;
            else if (sx_arm && std::abs(g_stick_x) > 2400) { dx = g_stick_x > 0 ? 1 : -1; sx_arm = 0; }
            if (on_go) {
                if (dy < 0 || !go_ok) { on_go = false; func_02012790(0x96); }
            } else if (a_held) {
                y1 = std::clamp(y1 + dy, 4, foot);
            } else {
                if (dx && gap + dx >= 0 && gap + dx <= 2) { gap += dx; func_02012790(0x96); }
                if (dy > 0 && go_ok && std::max(y0, y1) >= foot && (pressed & 0x80)) { on_go = true; func_02012790(0x96); }
                else { const int t = y1 - y0; y0 = std::clamp(y0 + dy, std::max(4, 4 - t), std::min(foot, foot - t)); y1 = y0 + t; }
            }
            const int L2 = 0x20 + 0x40 * gap, R2 = L2 + 0x40;
            const bool fast = (keys & 0x100) && !st[2];
            const bool ok = st[0] && !fast && sm64ds_mg_slides_ok(gMgScene, gap, y0, y1);
            if (on_go) {
                if ((pressed & 0x01) && !down) { tap_x = 0x80; tap_y = 0xb0; tap_left = 2; tx = tap_x; ty = tap_y; down = 1; on_go = false; }
                g_mg_present |= 1u << 8 | 0x80u << 16 | 0xb0u << 24;
                g_mg_box = 66u | 32u << 8;
            } else {
                if (pressed & 0x01) a_held = true;
                if (a_held && !(keys & 0x01)) {   // let go: drawn, if the game takes it there
                    a_held = false;
                    if (ok && !down) { seq = 1; tx = L2 + 6; ty = y0; down = 1; }
                    else y1 = y0;
                }
                if (st[0]) {
                    const int cy = (y0 + y1) / 2;
                    g_mg_present |= 1u << 8 | static_cast<uint32_t>((L2 + R2) / 2) << 16 | static_cast<uint32_t>(cy & 0xFF) << 24 | (ok ? 0u : 1u << 13);
                    g_mg_box = 74u | static_cast<uint32_t>(std::abs(y1 - y0) + 12) << 8;
                    g_mg_line = static_cast<uint32_t>(L2) | static_cast<uint32_t>(y0) << 8 | static_cast<uint32_t>(R2) << 16 | static_cast<uint32_t>(y1) << 24;
                }
            }
            if (fast && !down && !seq) { tx = 4; ty = 0x60; down = 1; }   // (the side tab, held: CheckEdgeBoost)
        } else a_held = on_go = false;
        keys &= ~(0x01u | 0x02u | 0xF0u | 0x100u);
        return;
    }
    // The stick picks as the D-pad does: leant past half, the halo goes to the next pick that
    // way -- the way it leans, not just four -- and held, on again as a held D-pad repeats; back under a third, it is
    // ready for the next lean. (The host feeds either stick here and no longer drags a free pointer with them)
    static bool st_armed = true;
    static uint32_t st_next;
    float fx = 0, fy = 0;
    {
        const float sx = static_cast<float>(g_stick_x) / 4096.0f, sy = -static_cast<float>(g_stick_y) / 4096.0f, r = std::hypot(sx, sy);
        if (r < 0.33f) st_armed = true;
        else if (r > 0.55f && (st_armed || g_frames >= st_next)) {
            fx = sx / r; fy = sy / r;
            st_next = g_frames + (st_armed ? 24u : 9u);
            st_armed = false;
        }
    }
    auto stick_keys = [&]() -> uint32_t {   // (the lean as the D-pad's four, where a game takes only those)
        if (!fx && !fy) return 0;
        return std::fabs(fx) >= std::fabs(fy) ? (fx > 0 ? 0x10u : 0x20u) : (fy > 0 ? 0x80u : 0x40u);
    };
    // Bob-omb sorting's carry: A took a bomb (held where it was); Left / Right carries it to that pen and lets go, A
    // again lets go where it is. The stylus stays down the while, as a finger dragging it
    if (carry && scene == 0x172 && !(g_mg_present & 1u << 11)) {
        if (carry == 1) {
            if ((pressed | stick_keys()) & 0x30) { const uint32_t pk = pressed | stick_keys(); carry = 2; carry_f = 0; carry_to = (pk & 0x20) ? 30.0f : 226.0f; }
            else if (pressed & 0x01) carry = 0;
        }
        if (carry == 2) {   // a quick drag there, over ten DS frames, then a frame resting in the pen before the lift
            const float k = std::min(1.0f, ++carry_f / 10.0f), ease = k * k * (3 - 2 * k);
            carry_x += (carry_to - carry_x) * ease; carry_y += (96.0f - carry_y) * ease;
            if (carry_f > 11) carry = 0;
        }
        keys &= ~(0x01u | 0xF0u);
        if (carry) { tx = static_cast<int32_t>(carry_x); ty = static_cast<int32_t>(carry_y); down = 1; return; }
    } else carry = 0;
    MgTarget t[128];
    int back;
    bool play;
    const int n = mg_targets(scene, t, 128, &back, &play);
    // the host's pointer moved -- its own, not a tap A made (that tap over, the pointer it had read as one moved, and the
    // halo fell back to the round pointer after every A until the next D-pad press: the end sweep)
    const bool moved = ptr_x >= 0 && (host_x != ptr_x || host_y != ptr_y);
    ptr_x = host_x; ptr_y = host_y;
    auto tap_at = [&](int32_t x, int32_t y) {
        if (down) return;
        tap_x = x; tap_y = y; tap_left = 2; tx = x; ty = y; down = 1;
    };
    int tab = 0;
    if (scene == 5) { pressed |= stick_keys(); fx = fy = 0; }   // (the select: its rows, its characters -- the D-pad's four)
    if (scene == 5) {   // the select (as elsewhere): Up / Down the character, L / R the page, B the exit
        for (int i = 0; i < 4; ++i) if (sMiniGmGroupBases[i] == gMgGroupBase) tab = i;
        if (pressed & 0xC0) { tap_at(0x18, 0x18 + 0x30 * ((tab + ((pressed & 0x80) ? 1 : 3)) % 4)); pointer_mode = false; }
        else if ((pressed & 0x100) && gMgMenuPage == 0 && MiniGm_HasSecondPage(gCurrentScene)) tap_at(0xe8, 0x60);   // R: the next page
        else if ((pressed & 0x200) && gMgMenuPage != 0) tap_at(0x48, 0x60);                                          // L: back to the first
        else if (pressed & 0x02) tap_at(0xe8, 0xa0);                                                                // B: the exit
        keys &= ~0xFFFu;   // (on the DS every press only sounded here)
    }
    if (n == 0) {
        cur = -1; set = -1;
        // the high scores counted in: on by themselves after 40 frames more (the score seen blinking in its row)
        static uint64_t scores_from;
        if (kind >= 2 && g_mg_scores_at != ~0ull && g_mg_scores_at + 2 >= g_frames) {
            if (!scores_from) scores_from = g_frames;
            if (g_frames - scores_from >= 40) { tap_at(128, 96); scores_from = 0; }
        } else scores_from = 0;
        static uint64_t auto_from;   // (a page sm64ds_mg_auto_touch: after 100 frames up -- the DS takes a touch after 32)
        if (kind >= 2 && g_mg_auto_at != ~0ull && g_mg_auto_at + 2 >= g_frames) {
            if (!auto_from) auto_from = g_frames;
            if (g_frames - auto_from >= 100) { tap_at(128, 96); auto_from = 0; }
        } else auto_from = 0;
        // a page waiting for a touch anywhere: A touches it (not the pause, which A opened there -- B, Start, Select still do)
        if (kind >= 2 && g_mg_wait_at + 2 >= g_frames && (pressed & 0x01) && !down) {
            tap_x = 128; tap_y = 96; tap_left = 2; tx = tap_x; ty = tap_y; down = 1;
        }
        if (kind >= 2 && g_mg_wait_at + 2 >= g_frames) keys &= ~0x01u;
        if (band && !(g_mg_present & 1u << 11)) keys &= ~0x01u;   // (in play A is the host's finger down, not a button)
        // in play, nothing to pick just now (a deal, a flip, a banner): A is still the cursor's, never the pause the DS
        // opened by any button (A pressed between picks paused the game -- Start pauses, B too)
        if (kind >= 2 && !(g_mg_present & 1u << 11)) keys &= ~0x01u;
        return;
    }
    const int now_set = play ? 40 : scene == 5 ? 1 + gMgMenuPage + 2 * tab : back == 4 ? 20 : 30;   // a game's picks, the select's character and page, the options, the pause
    if (play) {   // the picks move and come and go: the one the cursor was on, by its id -- or, gone, the nearest to where it was
        const bool arriving = now_set != set;
        if (arriving) { set = now_set; cur_id = -1; cur_x = 128; cur_y = 96; }   // (arriving: the nearest the middle)
        cur = -1;
        for (int i = 0; i < n; ++i) if (t[i].id == cur_id) cur = i;
        // the one A picked (a card turned, a cup lifted) leaves the list: the cursor stays where it was, and the D-pad
        // goes on from there (Down from a turned card is the card under it). One gone by itself (a Bob-omb gone off):
        // the nearest
        if (arriving) picked_id = -1;
        if (cur < 0 && !arriving && cur_id >= 0 && cur_id == picked_id) {
            float ux = (pressed & 0x10) ? 1.0f : (pressed & 0x20) ? -1.0f : 0.0f, uy = (pressed & 0x80) ? 1.0f : (pressed & 0x40) ? -1.0f : 0.0f;
            if (!ux && !uy) { ux = fx; uy = fy; }
            if (ux || uy) {
                const int best = mg_nearest_way(t, n, -1, cur_x, cur_y, ux, uy);
                if (best >= 0) { cur = best; cur_id = t[best].id; func_02012790(0x96); }
            }
            if (cur < 0) {   // (still on the one picked)
                keys &= ~(0x01u | 0xF0u);
                if (!pointer_mode) mg_show(cur_t);
                if ((pressed & 0x01) && pointer_mode) tap_at(tx, ty);
                return;
            }
            pressed &= ~0xF0u;   // (that press is spent)
        }
        if (cur < 0) {
            int bd = 1 << 30;
            for (int i = 0; i < n; ++i) {
                const int d = (t[i].x - cur_x) * (t[i].x - cur_x) + (t[i].y - cur_y) * (t[i].y - cur_y);
                if (d < bd) { bd = d; cur = i; }
            }
        }
    } else if (now_set != set || cur < 0 || cur >= n) {   // arriving: the first game (the select), Continue (the pause), Back (options)
        set = now_set;
        cur = back == 4 ? 4 : 0;
    }
    if (moved && !down && !(tx == t[cur].x && ty == t[cur].y) && !was_shown(tx, ty)) pointer_mode = true;   // (a stick or the mouse moved it)
    const int dx = (pressed & 0x10) ? 1 : (pressed & 0x20) ? -1 : 0;
    const int dy = scene == 5 ? 0 : (pressed & 0x80) ? 1 : (pressed & 0x40) ? -1 : 0;
    float ux = static_cast<float>(dx), uy = static_cast<float>(dy);
    if (!dx && !dy) { ux = fx; uy = fy; }
    if ((ux || uy) && pointer_mode) {   // back to the cursor: the button nearest the pointer
        int best = cur, bd = 1 << 30;
        for (int i = 0; i < n; ++i) {
            const int d = (t[i].x - tx) * (t[i].x - tx) + (t[i].y - ty) * (t[i].y - ty);
            if (d < bd) { bd = d; best = i; }
        }
        cur = best;
        pointer_mode = false;
        func_02012790(0x96);
    } else if (scene == 5 && dx) {   // the select's games in reading order, the first row then the second
        if (cur + dx >= 0 && cur + dx < n) { cur += dx; func_02012790(0x96); }
    } else if (ux || uy) {   // the nearest button that way (mg_nearest_way)
        const int best = mg_nearest_way(t, n, cur, t[cur].x, t[cur].y, ux, uy);
        if (best >= 0) { cur = best; func_02012790(0x96); }
    }
    if (play) { cur_id = t[cur].id; cur_x = t[cur].x; cur_y = t[cur].y; cur_t = t[cur]; }
    if ((pressed & 0x01) && play && scene == 0x172 && !down) {   // A on a Bob-omb: take it (carried on by Left / Right)
        carry = 1;
        carry_x = static_cast<float>(pointer_mode ? tx : t[cur].x); carry_y = static_cast<float>(pointer_mode ? ty : t[cur].y);
        tx = static_cast<int32_t>(carry_x); ty = static_cast<int32_t>(carry_y); down = 1;
    } else if (pressed & 0x01) {   // A: the button the cursor is on -- or, the pointer moved, where it is
        if (pointer_mode) tap_at(tx, ty); else tap_at(t[cur].x, t[cur].y);
        if (play && !pointer_mode) picked_id = t[cur].id;
    } else if (scene != 5 && (pressed & 0x02) && back >= 0) tap_at(t[back].x, t[back].y);   // B: back -- the options' Back, Quit
    // the buttons the cursor took are not the game's: on the select every press only sounded; in a game's pause A
    // closed it and the D-pad sounded (B, Start and Select still close it, as on the DS)
    if (scene != 5) keys &= ~(0x01u | 0xF0u | ((back >= 0) ? 0x02u : 0u));
    if (!pointer_mode) mg_show(t[cur]);
}

// minigames.h's names for the rest of the runtime, bound to the statics above (nothing else writes them)
namespace rt {
const uint64_t &g_mg_press_at = ::g_mg_press_at;
const uint32_t (&g_obj_group)[2][128][2] = ::g_obj_group;
int mg_kind(uint16_t scene) { return ::mg_kind(scene); }
void obj_group_take(int eng, int n, uint32_t *g) {
    g[0] = g[1] = 0;
    if (n < 0 || n >= 128) return;
    std::memcpy(g, g_obj_group_build[eng][n], sizeof g_obj_group_build[eng][n]);
    std::memset(g_obj_group_build[eng][n], 0, sizeof g_obj_group_build[eng][n]);
}
void mg_debug_step() { ::mg_debug_step(); }
void mg_pad(uint32_t &keys, int32_t &tx, int32_t &ty, uint32_t &down) { ::mg_pad(keys, tx, ty, down); }
}
