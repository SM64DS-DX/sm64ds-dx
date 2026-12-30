// The VS / co-op boards' state and choices (core/ui/vs_board.h).
#include "core/ui/vs_board.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "core/game/step.h"   // (g_step_frame: the last lock-in's beat)
#include "core/ui/i18n.h"   // (codes_of: the words translated)

namespace vs_board {
bool g_open, g_dirty = true;
int g_sel, g_pads;

// the colour page (after Two, Three or Four): each player's own Yoshi on the hall, its colour cycled with
// left / right through eight (the DS's four -- player 1 green, 2 red, 3 blue, 4
// yellow -- and pink, light blue, purple, orange; game_rt.cpp repaints each player's Yoshi), a colour
// another player is on or has locked skipped
int g_page;                    // 0 how many, 1 the colours, 2 the mode (Two-Four, before the colours)
int g_mode;                    // the mode picked: 0 Star Search (the DS's), 1 Battle
int g_players;                 // (the colour page) players, 2-4
int g_hover[4], g_lock[4];     // each controller's colour under its cursor / locked in (-1 none)
bool taken(int col, int except) {
    for (int p = 0; p < g_players; ++p)
        if (p != except && (g_lock[p] == col || g_hover[p] == col)) return true;   // (two Yoshis never alike on the hall)
    return false;
}
// a controller's cursor off a colour someone else locked in: to the nearest free one
void hover_free(int p) {
    if (g_lock[p] >= 0 || !taken(g_hover[p], p)) return;
    for (int d = 1; d < kCols; ++d) {
        const int k = (g_hover[p] + d) % kCols;
        if (!taken(k, p)) { g_hover[p] = k; return; }
    }
}
// The adventure's start (the co-op adventure):
// after the file select the same board -- Solo, Two, Three, Four -- then each controller picks a character: Mario,
// Luigi or Wario once unlocked on the save (one each), or a Yoshi in their colour (any number)
bool g_adv;                    // the board is the adventure's
bool g_hall;                   // ... over the VS hall: its character page the hall's figures, tags over them (no cards)
int g_unlocked;                // (the adventure) bits 0-2: Mario, Luigi, Wario unlocked
int g_ch_hover[4], g_ch_lock[4];
int g_ch_col[4] = {0, 1, 2, 3};   // the adventure: each player's Yoshi colour (VS's eight; up / down on a Yoshi, locked in or not)
bool ch_allowed(int ch) { return ch == 3 || (g_unlocked >> ch & 1); }
int ch_of(int p) { return g_ch_lock[p] >= 0 ? g_ch_lock[p] : g_ch_hover[p]; }
bool col_taken(int c, int except) {   // (another player's Yoshi already wears it)
    for (int q = 0; q < g_players; ++q) if (q != except && ch_of(q) == 3 && g_ch_col[q] == c) return true;
    return false;
}
void col_free(int p) {   // (a Yoshi in a colour another Yoshi wears: the next free one)
    for (int s = 0; s < 8 && col_taken(g_ch_col[p], p); ++s) g_ch_col[p] = (g_ch_col[p] + 1) % 8;
}
bool ch_taken(int ch, int except) {   // (Mario, Luigi, Wario: one player each; Yoshis any number)
    if (ch == 3) return false;
    for (int p = 0; p < g_players; ++p)
        if (p != except && (g_ch_lock[p] == ch || (g_ch_lock[p] < 0 && g_ch_hover[p] == ch))) return true;
    return false;
}
void ch_hover_free(int p) {
    if (g_ch_lock[p] >= 0 || (ch_allowed(g_ch_hover[p]) && !ch_taken(g_ch_hover[p], p))) return;
    for (int d = 1; d <= 4; ++d) { const int k = (g_ch_hover[p] + d) % 4; if (ch_allowed(k) && !ch_taken(k, p)) { g_ch_hover[p] = k; return; } }
}
int needs(int i) { return i >= 1 && i <= 3 ? i + 1 : 0; }   // controllers a choice needs (0: none)
bool lan_on() { static const bool on = std::getenv("SM64DS_VS_LAN") != nullptr; return on; }   // (the LAN buttons shown)
bool can(int i) { return (i < 4 || lan_on()) && (needs(i) == 0 || g_pads >= needs(i)); }


// The hints' buttons: the connected controller's own (match the connected controller's buttons) --
// which physical button confirms and which goes back, as the controller names them (its SF Symbol: "a.circle",
// "circle.circle", "xmark.circle", ...), drawn in the game's style: its own circled letter glyphs (A B X Y), and for
// the PlayStation shapes the same solid disc with the shape cut out. No controller (the keyboard): the DS's A and B.
std::string g_btn[2] = {"", ""};   // 0 confirm, 1 back
std::string g_btn_ds[4] = {"", "", "", ""};   // the DS's A, B, X, Y as this controller names them (play's mapping): the controls page
int g_btn_gen;   // (bumped when they change: the hint textures are drawn again)
bool g_band_hints = false;   // the hints in the renderer's band under the picture (vs_hint_bar_texture), not on the VS boards
bool g_keyboard_hints;   // no controller: the keys (key names), drawn as key caps

// What the pictures say (renderer/metal/vs_pictures.mm draws them)
// the colour page's eight (game_rt.cpp repaints each player's Yoshi in its colour)
const Col kCol[kCols] = {{"Green", 0.22f, 0.74f, 0.2f}, {"Red", 0.9f, 0.16f, 0.12f}, {"Blue", 0.22f, 0.36f, 0.92f}, {"Yellow", 1.0f, 0.84f, 0.1f},
                         {"Pink", 1.0f, 0.55f, 0.76f}, {"Light Blue", 0.55f, 0.83f, 1.0f}, {"Purple", 0.56f, 0.32f, 0.84f}, {"Orange", 1.0f, 0.52f, 0.08f}};
const char *kCard[4] = {"Practice", "Two", "Three", "Four"};   // (the DS calls playing alone Practice)
// The adventure's start (the co-op adventure):
// after the file select the same board -- Solo, Two, Three, Four -- then each controller picks a character: Mario,
// Luigi or Wario once unlocked on the save (one each), or a Yoshi in their colour (any number)
const char *kCardAdv[4] = {"Solo", "Two", "Three", "Four"};
const char *kChar[4] = {"Mario", "Luigi", "Wario", "Yoshi"};
const float kCharCol[4][3] = {{0.92f, 0.16f, 0.12f}, {0.16f, 0.7f, 0.2f}, {0.98f, 0.82f, 0.12f}, {0.22f, 0.74f, 0.2f}};
const char *kCourse[9] = {"Castle Grounds", "Sunshine Isles", "Princess's Secret Slide", "Battle Fort",
                         "Bob-omb Battlefield", "Castle Courtyard", "Whomp's Fortress", "Bowser's Arena", "Hazy Maze Cave"};   // (4 on: the adventure maps made VS courses, game_rt.cpp kVsExtraLevels)
// the game's character codes (both fonts): 0-9, A-Z, a-z and a few marks
int code_of(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'A' && ch <= 'Z') return 0x0A + (ch - 'A');
    if (ch >= 'a' && ch <= 'z') return 0x2D + (ch - 'a');
    switch (ch) {
    case '?': return 0x26;
    case '!': return 0x27;
    case '-': return 0x47;
    case '.': return 0x48;
    case '\'': return 0x49;
    case ':': return 0x4A;
    case ',': return 0x29;   // (these four for the other languages' text: the game's own codes, as its messages use them)
    case ';': return 0x4B;
    case '&': return 0x4C;
    case '/': return 0x4E;
    case '(': return 0xD0;
    case ')': return 0xD1;
    default: return -1;   // (a space)
    }
}
// The port's words in the game's language (core/ui/i18n), as the font's codes: UTF-8, the accented letters as the
// game keeps them (the font's codes from 0x70 on are Latin-1's from 0xA0, less 0x30: é 0xB9, ß 0xAF, ñ 0xC1), œ as oe
std::vector<int> codes_of(const char *s) {
    std::vector<int> v;
    s = i18n::tr(s);
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(s); *p;) {
        unsigned cp = *p++;
        if (cp >= 0xC0 && (*p & 0xC0) == 0x80) {   // (two or three bytes)
            const int more = cp >= 0xE0 ? 2 : 1;
            cp &= more == 2 ? 0x0F : 0x1F;
            for (int i = 0; i < more && (*p & 0xC0) == 0x80; ++i) cp = cp << 6 | (*p++ & 0x3F);
        }
        if (cp == 0x153) { v.push_back(code_of('o')); v.push_back(code_of('e')); }   // (no small oe in the font)
        else if (cp == 0x152) v.push_back(0x5C);   // OE
        else if (cp == 0x201C) v.push_back(0x2A);   // the quotes: 66, 99 and German low 99
        else if (cp == 0x201D) v.push_back(0x2B);
        else if (cp == 0x201E) v.push_back(0x54);
        else if (cp == 0x20AC) v.push_back(0x50);   // euro
        else if (cp >= 0xA1 && cp <= 0xFF) v.push_back((int)cp - 0x30);
        else if (cp < 0x80) v.push_back(code_of((char)cp));
        else v.push_back(-1);   // (anything else: a space)
    }
    return v;
}
// A controller's tag: P1..P4 on a pill -- white while it chooses, the Yoshi's colour once locked in
int tag_state(int p) {   // (what the tag shows: redrawn when it changes)
    if (g_adv) {   // (the adventure's: the character, locked or not, and which the others hold)
        int held = 0;
        for (int k = 0; k < 4; ++k) held |= ch_taken(k, p) || !ch_allowed(k) ? 1 << k : 0;
        return 1 << 20 | (g_ch_lock[p] + 1) | g_ch_hover[p] << 4 | held << 8 | g_ch_col[p] << 12;
    }
    int taken_mask = 0;
    for (int k = 0; k < kCols; ++k) taken_mask |= taken(k, p) ? 1 << k : 0;
    return (g_lock[p] + 1) | g_hover[p] << 4 | taken_mask << 8;
}
}  // namespace vs_board

using namespace vs_board;

bool vs_choice_open() { return g_open; }
void vs_choice_show() { g_open = true; g_sel = 0; g_page = 0; g_adv = false; g_dirty = true; }
// the adventure's last lock-in: shown (its tag, the figure's hand up) for a beat before the team sets off -- the board
// had closed on the press itself, the walk to the painting starting before the last pick was ever drawn. 0: none
// waiting; else the step it came on. A B in the meantime unlocks as ever, and the wait with it
static uint64_t g_all_at;
constexpr uint64_t kLockBeat = 45;   // (steps: three quarters of a second)
static bool all_locked() {
    bool all = true;
    for (int p = 0; p < g_players; ++p) all &= g_ch_lock[p] >= 0;
    return all;
}
VsChoice vs_choice_tick() {
    if (!g_all_at) return VsChoice::None;
    if (!g_open || !g_adv || g_page != 1 || !all_locked()) { g_all_at = 0; return VsChoice::None; }
    if (g_step_frame < g_all_at + kLockBeat) return VsChoice::None;
    g_all_at = 0;
    g_open = false;
    return VsChoice::Picked;
}
void vs_choice_show_adventure(int unlocked) { g_all_at = 0; g_open = true; g_sel = 0; g_page = 0; g_adv = true; g_unlocked = unlocked & 7; g_dirty = true; }
bool vs_choice_adventure() { return g_open && g_adv; }
int vs_choice_character(int pad) { return pad >= 0 && pad < 4 ? g_ch_lock[pad] : -1; }
int vs_choice_page() { return g_open ? g_page : -1; }
int vs_choice_mode() { return g_mode; }
VsChoice vs_choice_test_mode(const char *spec) {   // (test runs, the mode page up: "battle[,5]" or "star" -- picked and confirmed)
    if (!g_open || g_page != 2) return VsChoice::None;
    if (spec && std::strncmp(spec, "show", 4) == 0) {   // ("show", "show-battle": the page held up as that, for a picture)
        g_mode = std::strstr(spec, "battle") ? 1 : 0;
        g_dirty = true;
        return VsChoice::None;
    }
    g_mode = spec && std::strncmp(spec, "battle", 6) == 0 ? 1 : 0;
    return vs_choice_confirm();
}
int vs_choice_players() { return g_players; }
// the adventure's board over the hall: how many figures stand there -- the card picked on the first page (as the
// cursor moves), the team on the characters' page; 0 with no adventure board up
void vs_choice_set_hall(bool on) { if (g_hall != on) { g_hall = on; g_dirty = true; } }
int vs_choice_hall_char(int p) { return p < 0 || p > 3 || !g_adv ? 3 : g_ch_lock[p] >= 0 ? g_ch_lock[p] : g_ch_hover[p]; }
int vs_choice_yoshi_colour(int p) { return p >= 0 && p < 4 ? g_ch_col[p] : 0; }
// the adventure's characters: up / down on a Yoshi steps its colour, past the other Yoshis'. Locked in too, until the team
// sets off: the lock is the character's, and the hint bar offers the colour all the while
VsChoice vs_choice_pad_dy(int pad, int dy) {
    if (!g_open || !g_adv || g_page != 1 || pad < 0 || pad >= g_players || !dy || ch_of(pad) != 3) return VsChoice::None;
    for (int s = 1; s < 8; ++s) {
        const int c = ((g_ch_col[pad] + dy * s) % 8 + 8) % 8;
        if (!col_taken(c, pad)) { g_ch_col[pad] = c; g_dirty = true; break; }
    }
    return VsChoice::None;
}
bool vs_choice_hall_locked(int p) { return p >= 0 && p < 4 && g_adv && g_ch_lock[p] >= 0; }
int vs_choice_hall_count() {
    if (!g_open || !g_adv) return 0;
    if (g_page == 1) return std::clamp(g_players, 1, 4);
    return g_sel >= 0 && g_sel < 4 ? g_sel + 1 : 1;
}
int vs_choice_tag_on(int pad) { return pad < 0 || pad >= g_players ? -1 : g_lock[pad] >= 0 ? g_lock[pad] : g_hover[pad]; }
VsChoice vs_choice_pad(int pad, int dx, bool a, bool b) {
    if (!g_open || g_page != 1 || pad < 0 || pad >= g_players) return VsChoice::None;
    if (g_adv) {   // (the adventure's characters)
        if (dx && g_ch_lock[pad] < 0)
            for (int s = 1; s <= 4; ++s) {
                const int k = ((g_ch_hover[pad] + dx * s) % 4 + 4) % 4;
                if (ch_allowed(k) && !ch_taken(k, pad)) { g_ch_hover[pad] = k; if (k == 3) col_free(pad); g_dirty = true; break; }
            }
        if (a && g_ch_lock[pad] < 0 && ch_allowed(g_ch_hover[pad]) && !ch_taken(g_ch_hover[pad], pad)) {
            g_ch_lock[pad] = g_ch_hover[pad];
            for (int p = 0; p < g_players; ++p) ch_hover_free(p);
            g_dirty = true;
            if (all_locked()) g_all_at = std::max<uint64_t>(g_step_frame, 1);   // (Picked after the beat: vs_choice_tick)
        } else if (b && g_ch_lock[pad] >= 0) {
            g_ch_lock[pad] = -1;
            g_dirty = true;
        } else if (b && pad == 0) {   // (player 1 back, nobody locked in: how many again)
            bool any = false;
            for (int p = 0; p < g_players; ++p) any |= g_ch_lock[p] >= 0;
            if (!any) { g_page = 0; g_dirty = true; }
        }
        return VsChoice::None;
    }
    if (dx && g_lock[pad] < 0)
        for (int s = 1; s < kCols; ++s) {   // (round the eight, past the others')
            const int k = ((g_hover[pad] + dx * s) % kCols + kCols) % kCols;
            if (!taken(k, pad)) { g_hover[pad] = k; g_dirty = true; break; }
        }
    if (a && g_lock[pad] < 0 && !taken(g_hover[pad], pad)) {
        g_lock[pad] = g_hover[pad];
        for (int p = 0; p < g_players; ++p) hover_free(p);
        g_dirty = true;
        bool all = true;
        for (int p = 0; p < g_players; ++p) all &= g_lock[p] >= 0;
        if (all) { g_open = false; return VsChoice::Picked; }
    } else if (b && g_lock[pad] >= 0) {   // (no going back to how many: the games are already running)
        g_lock[pad] = -1;
        g_dirty = true;
    }
    return VsChoice::None;
}
int vs_choice_colour(int pad) { return pad >= 0 && pad < 4 ? g_lock[pad] : -1; }
int vs_choice_game_pad(int game) {
    for (int p = 0; p < g_players; ++p)
        if (g_lock[p] == game) return p;
    return game;
}
VsChoice vs_choice_test_chars(const char *spec) {   // (test runs) "0,3": controller 1 locks in Mario, 2 a Yoshi
    bool hold[4] = {};
    for (int p = 0; p < g_players && spec && *spec; ++p) {
        if (*spec == '~') { hold[p] = true; ++spec; }   // ("~2": on Wario, not locked in)
        g_ch_hover[p] = std::atoi(spec);
        if (const char *sl = std::strchr(spec, '/'); sl && (!std::strchr(spec, ',') || sl < std::strchr(spec, ','))) g_ch_col[p] = std::atoi(sl + 1) & 7;   // ("3/5": a Yoshi in colour 5)
        spec = std::strchr(spec, ',');
        if (spec) ++spec;
    }
    g_dirty = true;
    for (int p = 0; p < g_players; ++p)
        if (!hold[p])
            if (VsChoice r = vs_choice_pad(p, 0, true, false); r != VsChoice::None) return r;
    return VsChoice::None;
}
VsChoice vs_choice_test_colours(const char *spec) {
    // (test runs) "1,0": controller 1 locks in colour 1, controller 2 colour 0; "~2": only its cursor there --
    // every cursor placed first (two cursors never share a colour), then the locks
    int k[4] = {-1, -1, -1, -1};
    bool lock[4] = {};
    for (int p = 0; p < g_players && spec && *spec; ++p) {
        lock[p] = *spec != '~';
        k[p] = std::atoi(spec + !lock[p]);
        spec = std::strchr(spec, ',');
        if (spec) ++spec;
    }
    for (int p = 0; p < g_players; ++p) if (k[p] >= 0 && k[p] < kCols) g_hover[p] = k[p];
    g_dirty = true;
    for (int p = 0; p < g_players; ++p)
        if (lock[p] && k[p] >= 0)
            if (VsChoice r = vs_choice_pad(p, 0, true, false); r != VsChoice::None) return r;
    return VsChoice::None;
}
// Up / down and left / right: the cards a row (One .. Four), the LAN buttons the row under them --
// past the choices that cannot be made
void vs_choice_move(int delta) { vs_choice_step(0, delta); }
void vs_choice_step(int dx, int dy) {
    if (g_page == 1) { vs_choice_pad(0, dx, false, false); vs_choice_pad_dy(0, dy); return; }   // (the keyboard: player 1)
    if (g_page == 2) {   // the mode page: left / right the cards (on Battle's lives bar: 3 or 5), down to the lives, up back
        if (dx) g_mode = std::clamp(g_mode + dx, 0, 1);   // (Battle's lives: the menu's Battle lives)
        g_dirty = true;
        return;
    }
    if (dy > 0 && g_sel < 4 && lan_on()) g_sel = g_sel < 2 ? 4 : 5;
    else if (dy < 0 && g_sel >= 4) g_sel = g_sel == 4 ? 0 : (can(2) ? 2 : can(1) ? 1 : 0);
    else if (dx) {
        const int lo = g_sel < 4 ? 0 : 4, hi = g_sel < 4 ? 3 : 5;
        for (int k = g_sel + dx; k >= lo && k <= hi; k += dx)
            if (can(k)) { g_sel = k; break; }
    }
    g_dirty = true;
}
VsChoice vs_choice_confirm() {
    if (g_page == 1) return vs_choice_pad(0, 0, true, false);
    if (!can(g_sel)) return VsChoice::None;
    // two to four here: who is which Yoshi first -- and Practice too, one Yoshi (the adventure's Solo has no page)
    // the mode first: two to four, and Practice and LAN Host too -- Star Search or Battle alone (to try the weapons), and
    // the host's pick for everyone it links (netlink's BOOT carries its rules to the joiners)
    if (g_page == 0 && !g_adv && ((g_sel >= (int)VsChoice::Practice && g_sel <= (int)VsChoice::Split4) || g_sel == (int)VsChoice::LanHost)) {
        g_page = 2;
        g_dirty = true;
        return VsChoice::None;
    }
    if (g_page == 2) g_page = 0;   // (the mode picked: on to the colours, as before)
    else if (g_sel == (int)VsChoice::Practice) g_mode = 0;   // (the adventure's Solo: no mode)
    if ((g_sel >= (int)VsChoice::Split2 && g_sel <= (int)VsChoice::Split4) || (g_sel == (int)VsChoice::Practice && !g_adv)) {
        g_page = 1;
        g_players = g_sel + 1;
        for (int p = 0; p < 4; ++p) { g_hover[p] = p; g_lock[p] = -1; }
        if (g_adv) {   // (the adventure: each starts on the first character free to them -- player 1 on Mario if unlocked)
            for (int p = 0; p < 4; ++p) { g_ch_hover[p] = 3; g_ch_lock[p] = -1; g_ch_col[p] = p; }
            for (int p = 0; p < g_players; ++p)
                for (int k = 0; k < 4; ++k) if (ch_allowed(k) && !ch_taken(k, p)) { g_ch_hover[p] = k; break; }
            g_dirty = true;
            return VsChoice::None;   // (the adventure waits on the page)
        }
        g_dirty = true;
        return (VsChoice)g_sel;   // (the players' games start now: their Yoshis walk into the hall)
    }
    g_open = false;
    return (VsChoice)g_sel;
}
VsChoice vs_choice_cancel() {
    if (g_page == 1) return vs_choice_pad(0, 0, false, true);
    if (g_page == 2) { g_page = 0; g_dirty = true; return VsChoice::None; }   // (back to how many)
    if (g_adv) { g_open = false; return VsChoice::Practice; }   // (the adventure: B on how many -- Solo)
    g_open = false;   // (VS: Back on how many leaves VS for the title -- it had chosen Practice, its colour page: Back
    g_dirty = true;   //  led on to the character page)
    return VsChoice::Back;
}
void vs_choice_set_buttons(const char *confirm, const char *back) {
    if (g_btn[0] == (confirm ? confirm : "") && g_btn[1] == (back ? back : "")) return;
    g_btn[0] = confirm ? confirm : "";
    g_btn[1] = back ? back : "";
    ++g_btn_gen;
    g_dirty = true;
}
void vs_choice_set_ds_buttons(const char *a, const char *b, const char *x, const char *y) {
    const char *v[4] = {a, b, x, y};
    bool same = true;
    for (int i = 0; i < 4; ++i) same &= g_btn_ds[i] == (v[i] ? v[i] : "");
    if (same) return;
    for (int i = 0; i < 4; ++i) g_btn_ds[i] = v[i] ? v[i] : "";
    ++g_btn_gen;
}
void vs_choice_set_hint_mode(bool band, bool keyboard) {
    if (band == g_band_hints && keyboard == g_keyboard_hints) return;
    g_band_hints = band;
    g_keyboard_hints = keyboard;
    ++g_btn_gen;
    g_dirty = true;
}
void vs_choice_set_pads(int pads) {
    if (pads == g_pads) return;
    g_pads = pads;
    if (!can(g_sel)) g_sel = 0;
    g_dirty = true;
}
int vs_choice_width() { return kW; }
int vs_choice_height() { return kH; }
