// The VS / co-op boards' state and choices: who is playing -- on their own, 2, 3 or 4 on this machine (split screen, a
// controller each) or over the network (host, join) -- the mode, every controller's Yoshi colour or character, and the
// hints' buttons; and what the pictures say (the choices' names and colours, the words as the game's font codes, the
// tags' state). Portable C++: the pictures of it are the renderer's (renderer/metal/vs_pictures.mm draws them from this
// state; vs_pictures.h's textures).
#pragma once

#include <string>
#include <vector>

enum class VsChoice { None = -1, Practice = 0, Split2, Split3, Split4, LanHost, LanJoin, Count, Picked = 100, Back };   // Picked: the colour page done; Back: VS left (the title)

bool vs_choice_open();                       // the board is up
void vs_choice_show();                       // bring it up (the pick starts on Practice)
// the adventure's start (after the file select): Solo / Two / Three / Four, then each controller a character --
// unlocked: bits 0-2 Mario, Luigi, Wario on the save (Yoshis always)
void vs_choice_show_adventure(int unlocked);
bool vs_choice_adventure();
int vs_choice_hall_count();                  // the adventure's board: the figures the hall shows (0 none)                  // the board up is the adventure's
void vs_choice_set_hall(bool on);            // the adventure's board is over the VS hall (its character page: tags over the figures)
int vs_choice_hall_char(int p);              // the character player p shows (locked in, else the one they're on)
bool vs_choice_hall_locked(int p);
int vs_choice_yoshi_colour(int p);           // the adventure: player p's Yoshi colour (0 green .. 7, VS's eight)
VsChoice vs_choice_pad_dy(int pad, int dy);  // ... up / down on a Yoshi: the next free colour
int vs_choice_character(int pad);            // after it: the character a controller locked in (0 Mario .. 3 Yoshi)
VsChoice vs_choice_test_chars(const char *spec);   // (test runs) "0,3": each controller's character locked in
void vs_choice_move(int delta);              // up / down (rows: the four cards, the two LAN buttons)
void vs_choice_step(int dx, int dy);         // left / right along a row, up / down between them, past what cannot be chosen
VsChoice vs_choice_confirm();                // A / Return: the choice (None when it cannot be made); the board closes -- but for Two-Four the colour page follows, the games starting
// the colour page (after Two, Three or Four): every controller picks its Yoshi at once
int vs_choice_page();                        // -1 closed, 0 how many, 1 the colours, 2 the mode
int vs_choice_players();                     // (the colour page) how many
// the mode page (2, after Practice, Two-Four and LAN Host, before the colours): Star Search (the DS's) or Battle --
// what was picked stays until the board's next showing (Battle's lives: the menu's Battle lives)
int vs_choice_mode();                        // 0 Star Search, 1 Battle
VsChoice vs_choice_test_mode(const char *spec);   // (test runs) "battle" / "star": picked and confirmed; "show[-battle]" held up
VsChoice vs_choice_tick();                   // each poll: the adventure's Picked, a beat after the last lock-in (shown first)
VsChoice vs_choice_pad(int pad, int dx, bool a, bool b);   // controller `pad` (0..): left/right, A locks in, B unlocks; Picked once all are in
int vs_choice_tag_on(int pad);               // the colour (0 green .. 3 yellow) a controller's tag is on
int vs_choice_colour(int pad);              // after the colour page: the colour a controller locked in (0 green .. 3 yellow)
int vs_choice_game_pad(int game);            // after the colour page: the controller playing game `game` (0 the host: green)
VsChoice vs_choice_test_colours(const char *spec);   // (test runs) "1,0" each controller's colour locked in, "~k" only its cursor
VsChoice vs_choice_cancel();                 // B / Escape: Practice, as the DS's lobby is alone; closes
void vs_choice_set_pads(int pads);
// the hints' buttons: the connected controller's confirm and back buttons as it names them (SF Symbols: "a.circle",
// "circle.circle", "xmark.circle"...; "" for the DS's own)
void vs_choice_set_buttons(const char *confirm, const char *back);
// the hints' place and kind: band (the renderer's bar under the picture, the boards leave their foot strip out) and
// keyboard (no controller: key caps -- Return, Z, the arrows)
void vs_choice_set_hint_mode(bool band, bool keyboard);
int vs_choice_width();
int vs_choice_height();
void vs_choice_set_ds_buttons(const char *a, const char *b, const char *x, const char *y);   // the DS's A, B, X, Y as this controller names them

// The state the pictures are drawn from (renderer/metal/vs_pictures.mm reads it; only this file's functions change it, but for
// g_dirty, which the drawing clears once drawn).
namespace vs_board {
constexpr int kW = 1920, kH = 1080;   // the board, in texture pixels (16:9; the renderer fits it to the window)
constexpr int kCols = 8;              // VS's eight Yoshi colours
extern bool g_open, g_dirty;
extern int g_sel, g_pads;
extern int g_page, g_mode, g_players;
extern int g_hover[4], g_lock[4];
extern bool g_adv, g_hall;
extern int g_unlocked;
extern int g_ch_hover[4], g_ch_lock[4], g_ch_col[4];
extern std::string g_btn[2], g_btn_ds[4];
extern int g_btn_gen;
extern bool g_band_hints, g_keyboard_hints;
bool taken(int col, int except);          // a colour another controller is on or has locked
bool ch_allowed(int ch);                  // (the adventure) a character unlocked on the save (Yoshis always)
int ch_of(int p);                         // the character player p shows (locked in, else the one they're on)
bool ch_taken(int ch, int except);        // Mario, Luigi, Wario: another player's already
int needs(int i);                         // controllers choice i needs (0: none)
bool lan_on();                            // the LAN buttons shown (SM64DS_VS_LAN)
bool can(int i);                          // choice i can be made (controllers enough)

// What the boards' pictures say: the choices' names and colours
struct Col { const char *name; float r, g, b; };
extern const Col kCol[kCols];             // VS's eight Yoshi colours: name and RGB (0-1)
extern const char *kCard[4];              // the VS board's cards: Practice, Two, Three, Four
extern const char *kCardAdv[4];           // the adventure's: Solo, Two, Three, Four
extern const char *kChar[4];              // the adventure's characters: Mario, Luigi, Wario, Yoshi
extern const float kCharCol[4][3];        // ... their colours
extern const char *kCourse[9];            // the VS courses (the course select's names; 4 on: adventure maps)
int code_of(char ch);                     // a character's code in the game's fonts (-1: a space)
std::vector<int> codes_of(const char *s); // the port's words (translated: i18n::tr) as the game's font codes
int tag_state(int p);                     // what player p's tag shows, as one number (its picture redrawn when it changes)
}  // namespace vs_board
