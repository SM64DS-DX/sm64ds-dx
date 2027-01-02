// Touchless mode's menus by pad: the game-over, course-clear and quit prompts, the star select's characters, the
// pause and its pages, the frame the host holds (game_hold_frame), and the title (touchless_title).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "runtime.h"
#include "touchless.h"

// (decomp data, declared as game_rt.cpp declares them)
extern "C" uint8_t *data_ov007_0210342c;   // the title menu's work block (WORK)
extern "C" uint8_t gGamePaused;
using rt::g_frames;                 // core's clock (read-only)
using rt::sm64ds_any_course_star;   // core's (the save's star bytes): the pause's course arrows
// Pad control of the touch menus: Up/Down move the menu's own selection (which the
// game then draws highlighted, as it does a touched button) and A confirms it, as
// START does there. Called by the menus (hostfix_manual.json) with their selection,
// its button count, and whether that menu page takes input now; returns whether the
// selection moved (the caller repaints its buttons).
extern "C" uint16_t data_020a0e5a[];   // per player, two halfwords: the keys pressed this frame
extern "C" uint8_t gActivePlayerSlot;
extern "C" void func_02012790(int sound);
int sm64ds_menu_nav(unsigned char *sel, int count, int active);
uint64_t g_menu_input_frame;   // the frame a menu or prompt last took pad input (Touchless mode shows its screen)
// the game-over prompt (dScGameOver_c::Behavior): continue / quit while it waits
static int three_nav(unsigned char *sel, int count, int active, int opened);
extern "C" int sm64ds_touchless;
extern "C" void *gCurrentScene;   // fBase_c *: actorID at +0xc
uint64_t g_tl_over_frame;   // Touchless mode's game-over prompt is up
uint16_t g_tl_over_scene;   // ... and its scene: the layout kept to the scene's end (the choice made, the fade out --
                            // the prompt's code stops then, and TOUCH TO SELECT was back for the fade)
static bool tl_over_up() {
    if (!sm64ds_touchless) return false;
    if (g_tl_over_frame + 2 >= g_frames) return true;
    const uint16_t scene = gCurrentScene ? *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(gCurrentScene) + 0xc) : 0;
    if (g_tl_over_scene && scene == g_tl_over_scene) return true;
    g_tl_over_scene = 0;
    return false;
}
int sm64ds_gameover_nav(unsigned char *sel, int cursor_state) {
    const int active = cursor_state == 0;
    static int was_active;
    const int opened = active && !was_active;
    was_active = active;
    // touchless: CONTINUE and QUIT side by side along the main screen's foot, as the pause's (the host) -- not the whole
    // touch screen boxed over GAME OVER, its TOUCH TO SELECT showing beside it, the box's first frame black
    if (sm64ds_touchless) {
        g_tl_over_frame = g_frames;
        g_tl_over_scene = gCurrentScene ? *reinterpret_cast<const uint16_t *>(static_cast<const uint8_t *>(gCurrentScene) + 0xc) : 0;
        return three_nav(sel, 2, active, opened);
    }
    return sm64ds_menu_nav(sel, 2, active) | opened;
}
// the course-clear prompt (dScStage_c::LC_Update): its buttons at step 3
extern "C" int sm64ds_touchless;
uint64_t g_tl_clear_frame;   // the frame Touchless mode's three-button prompt (course clear, quit) last showed its buttons
int g_tl_clear_castle;       // ... and whether it was over the castle's pause (TOUCH TO SELECT on BG1)
int g_tl_clear_quit;         // ... and whether it was Quit's (CONTINUE, SAVE, DON'T SAVE: B continues), not the course clear's
// touchless: a prompt's three buttons side by side along the foot of the main screen
// (the host) -- Left/Right (or Up/Down) move along them, without wrapping
static int three_nav(unsigned char *sel, int count, int active, int opened) {
    if (!active) return opened;
    uint16_t &pressed = data_020a0e5a[gActivePlayerSlot * 2];
    int moved = 0;
    if (*sel >= count) { *sel = 0; moved = 1; }
    if ((pressed & (0x20 | 0x40)) && *sel > 0) { --*sel; moved = 1; }
    if ((pressed & (0x10 | 0x80)) && *sel < count - 1) { ++*sel; moved = 1; }
    if (pressed & 0x01) pressed |= 0x08;
    pressed &= static_cast<uint16_t>(~(0x10 | 0x20 | 0x40 | 0x80 | 0x01));
    if (moved) func_02012790(0x96);
    return moved | opened;
}
// Touchless star select, as Yoshi with others unlocked: the DS picks who to play as on
// the touch screen (Yoshi's face, or another's cap in the strip). Here L and R step
// through them in a row of heads along the main screen's foot (drawn by the hostfix in
// dScStarSel_c::Render, the app adds L and R from the message font either side), and A on
// a star starts with that pick: sm64ds_starsel_nav aims the game's own cursor at it.
static int g_tl_char = 3;    // 3 Yoshi; 0, 1, 2 Mario, Luigi, Wario
static uint64_t g_tl_char_frame;
uint32_t g_tl_char_lr;       // for the app: L's x, R's x and the row's y (DS pixels)
static int tl_char_order(int unlocked, int *chars) {
    int n = 0;
    chars[n++] = 3;
    for (int c = 0; c < 3; ++c)
        if (unlocked >> c & 1) chars[n++] = c;
    return n;
}
static bool tl_char_live(int strip) {
    if (!sm64ds_touchless || !strip) return false;
    if (g_tl_char_frame + 2 < g_frames) g_tl_char = 3;   // a new star select: as he came
    g_tl_char_frame = g_frames;
    return true;
}
uint64_t g_starsel_frame;   // (the button hints: the star select is up)
static uint64_t g_starsel_at;   // (the star select's last frame: co-op, its menu is its painting's player's)
int sm64ds_starsel_nav(int strip, int unlocked, int idle, int confirm) {
    g_starsel_at = g_frames;
    g_starsel_frame = g_frames;
    if (!tl_char_live(strip)) return -1;
    uint16_t &pressed = data_020a0e5a[0];
    if (idle && (pressed & 0x300)) {
        int chars[4];
        const int n = tl_char_order(unlocked, chars);
        int i = 0;
        while (i < n && chars[i] != g_tl_char) ++i;
        if (i == n) i = 0;
        g_tl_char = chars[(i + ((pressed & 0x200) ? n - 1 : 1)) % n];
        func_02012790(0x12e);
    }
    pressed &= static_cast<uint16_t>(~(0x40 | 0x80 | 0x100 | 0x200));   // Up/Down would walk the hidden cursor off the stars
    return idle && confirm ? g_tl_char : -1;
}
// x[k] for each head (k 0 Yoshi, 1..3 Mario, Luigi, Wario; -1 not drawn); returns the pick
int sm64ds_starsel_row(int strip, int unlocked, int *x) {
    for (int k = 0; k < 4; ++k) x[k] = -1;
    if (!tl_char_live(strip)) return -1;
    int chars[4];
    // 24 apart; L and R 28 out from the ends (Yoshi's head, first, is wider than the rest)
    const int n = tl_char_order(unlocked, chars), gap = 24, x0 = 128 - (n - 1) * gap / 2;
    for (int i = 0; i < n; ++i) x[chars[i] == 3 ? 0 : chars[i] + 1] = x0 + i * gap;
    g_tl_char_lr = static_cast<uint32_t>(x0 - 28) | static_cast<uint32_t>(x0 + (n - 1) * gap + 28) << 8 | 0xb6u << 16;
    return g_tl_char;
}
uint64_t g_tl_clear_saving_frame;   // the course-clear prompt chosen (steps 4, 5: saving -- the DS's "Saving file..." on the touch screen)
int sm64ds_clear_nav(unsigned char *sel, int count, int step, int wait) {
    const int active = step == 3 && wait == 0;
    static int was_active;
    const int opened = active && !was_active;
    was_active = active;
    // (once chosen: the wait before step 4 had the DS's TOUCH TO SELECT back on the main screen for half a second, the
    // buttons gone -- no frames with the wrong layout)
    if (sm64ds_touchless && count == 3 && (step == 4 || step == 5)) g_tl_clear_saving_frame = g_frames;
    if (sm64ds_touchless && count == 3 && step == 3) {
        g_tl_clear_frame = g_frames;
        g_tl_clear_castle = 0;
        g_tl_clear_quit = 0;
        return three_nav(sel, count, active, opened);
    }
    return sm64ds_menu_nav(sel, count, active) | opened;
}
// A one-frame tap at (x, y) on the touch screen, for a page that only takes touch
extern "C" uint8_t gTouchHeld[], gTouchEdge[], gTouchX[], gTouchY[];
static void menu_tap(int x, int y) {
    const int s = gActivePlayerSlot * 4;
    gTouchHeld[s] = 1; gTouchEdge[s] = 1;
    gTouchX[s] = static_cast<uint8_t>(x); gTouchY[s] = static_cast<uint8_t>(y);
}
// The Controller Modes page (pause state 8) takes only touch: a tap on a mode row
// selects it (drawn highlighted), a tap on the selected one sets it. Up/Down tap
// the next row, A the selected one, B the Back button.
static void controller_modes_nav(unsigned char *mode) {
    uint16_t &pressed = data_020a0e5a[gActivePlayerSlot * 2];
    static const int row_y[3] = {0x30, 0x58, 0x80};
    const int cur = *mode < 3 ? *mode : 0;
    if (pressed & 0x40) { menu_tap(0x80, row_y[(cur + 2) % 3]); func_02012790(0x96); }
    else if (pressed & 0x80) { menu_tap(0x80, row_y[(cur + 1) % 3]); func_02012790(0x96); }
    else if (pressed & 0x01) menu_tap(0x80, row_y[cur]);
    else if (pressed & 0x02) menu_tap(0xe8, 0xa8);   // Back
    pressed &= static_cast<uint16_t>(~(0x40 | 0x80 | 0x01 | 0x02));
}
// The Options page (pause state 0xa): rows SOUND, BACKLIGHT and OK, the row in the
// selection (its star and label colour, PS_UpdateOptionsMenu). Up/Down change the
// row; Left/Right tap the sound arrows or ON/OFF; A on OK, or B, confirms (START).
// Returns 2 when the row moved (the caller repaints the page).
static int options_nav(unsigned char *row) {
    uint16_t &pressed = data_020a0e5a[gActivePlayerSlot * 2];
    int moved = 0;
    if (*row > 2) *row = 0;
    if (pressed & 0x40) { *row = static_cast<unsigned char>((*row + 2) % 3); moved = 2; }
    else if (pressed & 0x80) { *row = static_cast<unsigned char>((*row + 1) % 3); moved = 2; }
    else if (pressed & (0x20 | 0x10)) {   // Left / Right
        const bool left = pressed & 0x20;
        if (*row == 0) menu_tap(left ? 0x64 : 0xf4, 0x38);        // the sound mode arrows
        else if (*row == 1) menu_tap(left ? 0x8c : 0xcc, 0x68);   // backlight ON / OFF
    }
    if ((pressed & 0x01 && *row == 2) || (pressed & 0x02)) pressed |= 0x08;   // OK
    pressed &= static_cast<uint16_t>(~(0x40 | 0x80 | 0x20 | 0x10 | 0x01 | 0x02));
    if (moved) func_02012790(0x96);
    return moved;
}
// the pause screen (dScStage_c::PS_Update), once a page takes input: the button
// lists -- the main page (state 1 in the castle, 3 in a course: CONTINUE,
// CONTROLLER MODES, OPTIONS, EXIT), the VS pause (5), the exit/save prompt (0xd) --
// and the Controller Modes page (8)
extern "C" int sm64ds_touchless;   // (below, with game_cam)
uint64_t g_tl_bottom_frame;   // the touchless pause's touch-screen-only pages last showed
// The boot's erase-all question (dScBoot_c::Behavior, A+B+X+Y+L+R held at start-up): its two questions and the
// erasing messages are on the touch screen alone, so one screen hid them -- Touchless shows that screen whole while
// they are up (states 1-6: the question, the second one, erasing, and the No's flash before it closes), to the frame it
// closes (called after each step). Not on the step that opens it: the touch screen's picture then is still the boot's
// copyright line, the question drawn a frame later. Left/Right choose, A picks, as on the DS
void sm64ds_boot_erase(int state) {
    static int was;
    const bool up = state >= 1 && state <= 6, held = up && was >= 1 && was <= 6;
    was = state;
    if (!sm64ds_touchless) return;
    g_tl_bottom_frame = held ? g_frames : 0;
}
uint64_t g_tl_pause_frame;   // the frame the touchless pause last showed its buttons
uint64_t g_tl_pause_lr_frame;   // ... the castle's page, whose course arrows L and R step (the app shows them)
int g_tl_pause_castle;        // ... and whether it was the castle's (CONTINUE, QUIT) or a course's
int g_tl_pause_vs;            // ... or VS's (CONTINUE, EXIT COURSE, QUIT VS)
uint64_t g_tl_bare_frame;     // the bare pause page last took input
int sm64ds_pause_nav(unsigned char *sel, int count, int state, int next, int wait, int lockout, unsigned char *mode) {
    // The bare page (0xb): paused where the course can't be left (mid-air, say) -- no buttons, and only Start or Select
    // closes it. Touchless turns Start to A and drops Select (below), so nothing closed it: any of the four does here
    if (sm64ds_touchless && state == 0xb) {
        uint16_t &pressed = data_020a0e5a[gActivePlayerSlot * 2];
        if (next == state && wait == 0) g_tl_bare_frame = g_frames;   // (the hint strip: Continue)
        pressed = static_cast<uint16_t>((pressed & ~0x0fu) | (pressed & 0x0fu ? 0x08u : 0u));
        return 0;
    }
    if (sm64ds_touchless) {   // single screen: Start does what A does, Select nothing (the DS: both an OK -- on
        // Controller Modes and Options they left the page whatever was highlighted)
        uint16_t &pressed = data_020a0e5a[gActivePlayerSlot * 2];
        pressed &= static_cast<uint16_t>(~0x04u);
        if (pressed & 0x08) pressed = static_cast<uint16_t>((pressed & ~0x08u) | 0x01u);
    }
    const bool ready = next == state && wait == 0 && lockout == 0;
    if (ready && (state == 8 || state == 0xa)) g_menu_input_frame = g_frames;
    if (ready && state == 8) { controller_modes_nav(mode); return 0; }
    if (ready && state == 0xa) return options_nav(sel);
    if (std::getenv("SM64DS_MENU_TRACE"))
        std::fprintf(stderr, "pause %llu: state %d next %d wait %d lockout %d sel %d of %d\n", (unsigned long long)g_frames,
                     state, next, wait, lockout, *sel, count);
    const int active = (state == 1 || state == 3 || state == 5 || state == 0xd) && ready;
    static int was_active;
    const int opened = active && !was_active;   // the page just took input: show its selection at once
    was_active = active;
    // the Quit prompt's follow-ups, on the touch screen alone: saving (0xe, 0xf: "Saving...",
    // "Saved"), and Don't Save's are-you-sure (0x10, 0x11: Yes / No, touch only on the DS).
    // Touchless shows that screen whole (g_tl_bottom_frame), and Left/Right pick, A confirms
    if (sm64ds_touchless && state >= 0xe && state <= 0x12) {
        g_tl_bottom_frame = g_frames;
        // Don't Save's are-you-sure: Quit and Don't Save were both chosen already, so straight
        // out, as Yes (a tap on it) -- and the question's page never shown
        if (state >= 0x10 && state <= 0x12) {
            if (state == 0x11 && ready) { *sel = 0; menu_tap(80, 168); }
            g_tl_bottom_frame = 0;
            return 0;
        }
        static uint64_t ask_seen;   // the question's last frame: a new one shows its choice at once
        if (state == 0x11 && ready) {
            uint16_t &pressed = data_020a0e5a[gActivePlayerSlot * 2];
            int r = ask_seen + 2 < g_frames ? 3 : 0;
            ask_seen = g_frames;
            if (*sel > 1) { *sel = 1; r = 3; }
            if (pressed & (0x10 | 0x20)) { *sel ^= 1; func_02012790(0x96); r = 3; }
            if (pressed & 0x01) menu_tap(*sel == 0 ? 80 : 176, 168);   // a tap on the chosen button, as the DS takes it
            pressed &= static_cast<uint16_t>(~(0x10 | 0x20 | 0x40 | 0x80 | 0x01 | 0x08));
            return r;
        }
        return 0;
    }
    // the castle's pause page (state 1) steps through the courses' stars and coin records with
    // two arrows that only a tap works (top corners of the touch screen): L and R tap them, and
    // touchless mode shows L and R beside the arrows on the main screen (the app)
    if (ready && state == 1) {
        uint16_t &pressed = data_020a0e5a[gActivePlayerSlot * 2];
        if (pressed & 0x200) menu_tap(0x18, 0x10);         // L: the left arrow
        else if (pressed & 0x100) menu_tap(0xe0, 0x10);    // R: the right arrow
        pressed &= static_cast<uint16_t>(~(0x100 | 0x200));
    }
    // the glyphs only with the arrows: the game hides those (sCourseArrowsHidden) until some course 0..14 has a star --
    // before that the page is the castle's total alone. From the page's first frame, as its arrows (not once it takes
    // input: the opening's frames had the arrows without L and R)
    if ((state == 1 || (state == 0 && next == 1)) && sm64ds_touchless && sm64ds_any_course_star()) g_tl_pause_lr_frame = g_frames;
    // B goes back: on the pause page (a course's, 3, or the castle's, 1), Quit's prompt (0xd) and, touchless, VS's (5),
    // back out of the menu -- CONTINUE, chosen and confirmed (the DS takes only a tap on it there)
    // (if going back means closing the menu it should also do that)
    if (ready && (((state == 3 || state == 1) && count == 4) || (state == 0xd && count == 3) || (state == 5 && count == 3 && sm64ds_touchless))) {
        uint16_t &pressed = data_020a0e5a[gActivePlayerSlot * 2];
        if (pressed & 0x02) {
            *sel = 0;
            pressed = static_cast<uint16_t>((pressed & ~0x02u) | 0x08);   // CONTINUE, as A/START confirms it
            if (state == 0xd) { g_tl_clear_frame = sm64ds_touchless ? g_frames : g_tl_clear_frame; return 3; }
        }
    }
    // (from the page's opening: state 0 with the page next -- two frames of the DS's TOUCH TO SELECT, no buttons, the
    // picture its whole-window size before it settled; no frames with the wrong layout)
    const int page = state == 0 && (next == 1 || next == 3 || next == 5) ? next : state;
    const bool tl = sm64ds_touchless && (page == 3 || page == 1) && count == 4;
    // VS's pause (5: CONTINUE, EXIT COURSE, QUIT VS) the same way: its three buttons along the main screen's foot, no
    // boxed touch screen over TOUCH TO START (VS Practice on one screen) -- picked as the quit prompt's
    const bool tl_vs = sm64ds_touchless && page == 5 && count == 3;
    if (tl || tl_vs) { g_tl_pause_frame = g_frames; g_tl_pause_castle = page == 1; g_tl_pause_vs = tl_vs; }   // the host draws its buttons
    if (tl_vs) return three_nav(sel, count, active, opened);
    if (sm64ds_touchless && state == 0xd && count == 3) {   // QUIT's prompt: CONTINUE, SAVE, DON'T SAVE
        g_tl_clear_frame = g_frames;
        g_tl_clear_castle = g_tl_pause_castle;
        g_tl_clear_quit = 1;
        return three_nav(sel, count, active, opened);
    }
    if (active && tl) {
        // touchless: Continue (0) and Exit Course / Quit (3) only, side by side on the main
        // screen (the host) -- any direction moves between them
        uint16_t &pressed = data_020a0e5a[gActivePlayerSlot * 2];
        int moved = 0;
        if (*sel != 0 && *sel != 3) { *sel = 0; moved = 1; }
        if (pressed & (0x10 | 0x20 | 0x40 | 0x80)) { *sel = *sel == 0 ? 3 : 0; moved = 1; }
        if (pressed & 0x01) pressed |= 0x08;
        pressed &= static_cast<uint16_t>(~(0x10 | 0x20 | 0x40 | 0x80 | 0x01));
        if (moved) func_02012790(0x96);
        return moved | opened;
    }
    return sm64ds_menu_nav(sel, count, active) | opened;
}
// Frames to hold back (no frame may show the wrong layout): the touchless pause's opening and closing frames
// before its own layout is up -- paused, the first frame was the castle's picture with the last part's HUD still on
// it (co-op: on the left edge, a part's), the next the DS's TOUCH TO SELECT at the whole window's size; unpaused, the
// first part's picture still had the pause's panel in it. The host keeps the last picture it showed instead. Two
// frames at most in a row, so a pause that never brings its page (no touchless page for it) still shows
extern "C" int sm64ds_mg_turns_edge();   // (mg_gap_games.cpp: Mario's 3D minigames, as their pause opens or shuts)
EXPORT("game_hold_frame") uint32_t game_hold_frame(void) {
    static uint64_t at = ~0ull, edge;
    static uint32_t res;
    static uint8_t was;
    static int run;
    static bool was_tl;   // (the pause just closed was ours)
    if (at == g_frames) return res;
    at = g_frames;
    if (gGamePaused != was) { was = gGamePaused; edge = g_frames; }
    const bool tl_up = g_tl_pause_frame + 2 >= g_frames;
    bool h = false;
    if (sm64ds_touchless && edge && g_frames - edge <= 2) {
        if (gGamePaused) h = !tl_up;
        else h = was_tl && g_frames - edge <= 1;   // (the panel lingered a frame: co-op the first, alone the second)
    }
    if (gGamePaused) was_tl = tl_up;
    if (sm64ds_mg_turns_edge()) h = true;
    {   // the game-over prompt's first frame: its buttons not on the touch screen yet
        static uint64_t over_seen;
        if (g_tl_over_frame != over_seen) {
            if (over_seen + 3 < g_tl_over_frame) h = sm64ds_touchless;
            over_seen = g_tl_over_frame;
        }
    }
    run = h ? run + 1 : 0;
    if (run > 2) h = false;
    res = h;
    if (static const bool tr = std::getenv("SM64DS_HOLD_TRACE") != nullptr; tr && (h || (edge && g_frames - edge <= 3)))
        std::fprintf(stderr, "hold %llu: paused %d edge %llu tl %d -> %d\n", (unsigned long long)g_frames, (int)gGamePaused, (unsigned long long)edge, tl_up, (int)h);
    return res;
}
int sm64ds_menu_nav(unsigned char *sel, int count, int active) {
    if (active && count > 0) g_menu_input_frame = g_frames;
    if (std::getenv("SM64DS_MENU_TRACE"))
        std::fprintf(stderr, "menu %llu: active %d count %d sel %d keys %04x\n", (unsigned long long)g_frames, active, count,
                     *sel, data_020a0e5a[gActivePlayerSlot * 2]);
    if (!active || count <= 0) return 0;
    uint16_t &pressed = data_020a0e5a[gActivePlayerSlot * 2];
    int moved = 0;
    if (*sel >= count) { *sel = 0; moved = 1; }
    if (pressed & 0x40) { *sel = static_cast<unsigned char>((*sel + count - 1) % count); moved = 1; }   // Up, wrapping to the bottom
    if (pressed & 0x80) { *sel = static_cast<unsigned char>((*sel + 1) % count); moved = 1; }           // Down, wrapping to the top
    if (pressed & 0x01) pressed |= 0x08;                                   // A: as START
    pressed &= static_cast<uint16_t>(~(0x40 | 0x80 | 0x01));              // not the wrong-button buzz
    if (moved) func_02012790(0x96);                                        // the choice-moved sound
    return moved;
}
extern "C" unsigned short func_0203dae4(int idx);
extern "C" uint8_t data_020a1040[];
// Touchless mode in the title menu program (ov007): which screen the host shows whole --
// the opening star's (bottom; top while it flies up), the logo until A or Start (which
// the game doesn't see: on the DS they would pick ADVENTURE unseen), then the menu
// screen -- Mario's face, the menu, the file boards -- from there on. -1: not there.
// The program's state machines (Ov007Work::states, currentState first): [2] 0 the
// opening star, 3 the title menu, 8 file select; [0] 0 the title menu's page, 5 files;
// [1] the page's phase, 0 idle, 10 the star flying up.
int g_menu_screen = -1;
bool g_title_start;   // the title waits for a start: the opening star, the logo
int g_title_hint;   // (the button hints: 1 the title menu, 3 the file select; 0 neither)
static bool g_file_select;   // the title program shows the file select (its state [2] 8): the 2D effects' menu star haze
void touchless_title(uint32_t &keys, bool touch) {
    static const uint8_t *work;
    static int phase;        // 0 the logo, 1 the menu
    static uint64_t launched;   // when the opening star was sent up (Start, A, B or a touch), else 0
    static uint32_t held;    // the press that switched: kept from the game until let go
    const uint8_t *w = data_ov007_0210342c;
    if (w != work) { work = w; phase = 0; held = 0; launched = 0; }
    g_menu_screen = -1;
    g_title_start = false;
    g_title_hint = 0;
    g_file_select = false;
    if (!w) return;
    if (!sm64ds_touchless) {   // (the file select's state alone: Display -> Menu star haze)
        uint32_t a;
        std::memcpy(&a, w + 12, 4);
        if (a) { int16_t c; std::memcpy(&c, reinterpret_cast<const void *>(static_cast<uintptr_t>(a)), 2); g_file_select = c == 8; }
        return;
    }
    keys &= ~0x04u;   // single screen: Select does nothing on the title and file select (the DS: it only woke the cursor, with a sound)
    int st[3] = {-1, -1, -1};
    for (int i = 0; i < 3; ++i) {
        uint32_t a;
        std::memcpy(&a, w + 4 + 4 * i, 4);
        if (a) { int16_t c; std::memcpy(&c, reinterpret_cast<const void *>(static_cast<uintptr_t>(a)), 2); st[i] = c; }
    }
    g_file_select = st[2] == 8;
    if (static const bool tr = std::getenv("SM64DS_TITLE_TRACE") != nullptr; tr && g_frames % 15 == 0)   // (debugging: the title's states)
        std::fprintf(stderr, "title %llu: st %d %d %d phase %d\n", (unsigned long long)g_frames, st[0], st[1], st[2], phase);
    if (st[2] == 0) {   // the opening star: on the bottom until sent up, then the top
        if (st[1] == 11 && !launched && ((keys & 0x0B) || touch)) { launched = g_frames; keys |= 0x01u; }   // (B: the pads' bottom button, a new player's first try)
        g_title_start = st[1] == 11 && !launched;
        // it leaves the bottom screen about a second and a half after
        g_menu_screen = st[1] == 11 && (!launched || g_frames < launched + 95) ? 1 : 0;
    }
    else if (st[2] == 3 && st[0] == 0 && phase == 0) {
        g_menu_screen = 0;
        g_title_start = st[1] == 0;
        if (st[1] == 0 && (keys & 0x0B)) { phase = 1; held = keys & 0x0B; g_title_start = false; }
        keys &= ~0xFBu;   // A, B, Start and the D-pad: nothing to pick on the logo (B went on to Mario's face)
    } else {
        g_menu_screen = 1;
    }
    // the button hints' page; and on one screen the title menu's wrench (the DS's Options: SOUND, now the port's
    // Audio menu, and BACKLIGHT, nothing on a Mac) is not drawn (the host) and Up, the only way to it, does nothing
    g_title_hint = 0;
    if (g_menu_screen == 1 && phase == 1) {
        if (st[2] == 3 && st[0] == 0) {
            g_title_hint = 1; keys &= ~0x40u;
            // B picks too: it is where an Xbox or PlayStation pad has A and cross, a new player's first try. (The DS's B
            // opens Mario's face to pull about, all touch with no button out: never on one screen, hostfix_manual.json)
            if (keys & 0x02u) keys = (keys & ~0x02u) | 0x01u;
        }
        else if (st[2] == 8) g_title_hint = 3;
    }
    held &= keys;
    keys &= ~held;
    // The file select's cursor awake from the start (no marker on arrival, a press to wake it before one
    // could move it): the DS shows it only after a button -- Select alone wakes it without moving it (the D-pad woke
    // it and was spent). One Select, once the boards are up, the player's own Select being stripped above
    {
        static bool in_files = false, woke = false;
        static uint64_t at = 0;
        if (st[2] == 8 && g_menu_screen == 1) {
            if (!in_files) { in_files = true; woke = false; at = g_frames; }
            static const int delay = std::getenv("SM64DS_FILE_WAKE") ? std::atoi(std::getenv("SM64DS_FILE_WAKE")) : 0;   // (at once: the marker there as the boards fade in)
            if (!woke && delay >= 0 && g_frames >= at + static_cast<uint64_t>(delay)) { woke = true; keys |= 0x04u; }   // (-1: off, an older replay)
        } else in_files = false;
    }
}

// touchless.h's views, forwarders and writable reference
namespace rt {
const uint64_t &g_menu_input_frame = ::g_menu_input_frame;
const uint64_t &g_tl_clear_frame = ::g_tl_clear_frame;
const int &g_tl_clear_castle = ::g_tl_clear_castle;
const int &g_tl_clear_quit = ::g_tl_clear_quit;
const uint64_t &g_tl_char_frame = ::g_tl_char_frame;
const uint32_t &g_tl_char_lr = ::g_tl_char_lr;
const uint64_t &g_starsel_frame = ::g_starsel_frame;
const uint64_t &g_starsel_at = ::g_starsel_at;
const uint64_t &g_tl_clear_saving_frame = ::g_tl_clear_saving_frame;
const uint64_t &g_tl_bottom_frame = ::g_tl_bottom_frame;
namespace rw { uint64_t &g_tl_bottom_frame = ::g_tl_bottom_frame; }
const uint64_t &g_tl_pause_frame = ::g_tl_pause_frame;
const uint64_t &g_tl_pause_lr_frame = ::g_tl_pause_lr_frame;
const uint64_t &g_tl_bare_frame = ::g_tl_bare_frame;
const int &g_tl_pause_castle = ::g_tl_pause_castle;
const int &g_tl_pause_vs = ::g_tl_pause_vs;
const int &g_menu_screen = ::g_menu_screen;
const int &g_title_hint = ::g_title_hint;
const bool &g_title_start = ::g_title_start;
const bool &g_file_select = ::g_file_select;
bool tl_over_up() { return ::tl_over_up(); }
void menu_tap(int x, int y) { ::menu_tap(x, y); }
}
