// The player's own controls (Controls -> Change buttons, Sticks): which controller button or key gives each DS
// button, and how the sticks read (dead zone, full-speed point, response). Each controller keeps its own set-up, by
// the platform's id for it (plat::pad_id); one the platform can't tell from others of its kind shares its kind's.
// Saved as preferences, used whichever player has the controller.
// Portable: the keyboard's keys come from the platform as a key code and the character it types.
#pragma once

#include <cstdint>
#include <string>
#include "platform/platform.h"

namespace remap {

enum Kind { k_xbox, k_playstation, k_nintendo, k_other, k_keyboard, k_kinds };
Kind pad_kind_of(const std::string &kind);   // from plat::pad_kind
const char *kind_label(Kind k);              // "Xbox", "PlayStation", ... (English: i18n::tr it)

// the DS buttons a player can move
constexpr int kActions = 8;
const char *action_label(int a);             // "A", "B", ... "Start", "Select"
uint32_t action_bit(int a);                  // BTN_A ...

struct Stick { int dead, full, curve; };     // percents of the throw; curve 0 linear, 1 precise

// A controller's set-up. New, it starts as its kind's (which starts at the defaults). setup_of's reference lasts
// for the run.
struct Setup {
    Kind kind = k_other;
    std::string key;                 // its preferences' name ("" the kind's own)
    int button[plat::pb_count];      // the DS button each button gives (-1 none)
    Stick stick[2];                  // 0 left (walking), 1 right (camera)
    bool own() const { return !key.empty(); }
};
Setup &setup_of(plat::Pad p);
Setup &setup_for(const std::string &id, Kind k);   // (by the platform's id for a controller)
bool individual_id(const std::string &id);   // an id that is one controller's alone, and the same each time it connects

// each button (plat::PadButton) gives at most one DS button. The d-pad and Home are fixed.
bool pad_movable(int pb);
int pad_button_of(const Setup &s, int a);    // the first button giving a (-1 none)
const char *pad_button_label(Kind k, int pb);// "A", "Cross", "LB", "ZR", ...
void set_pad_button(Setup &s, int a, int pb);   // pb now gives a; what pb gave before gets a's old button (a swap)
uint32_t pad_bits(const Setup &s, const plat::PadState &p);   // the DS buttons held (not the d-pad's)
void reset_buttons(Setup &s);                // the defaults again
// the four face buttons as on the DS (by position) or by the letters printed on them (Xbox-style pads)
bool face_by_letters(const Setup &s);
void set_face_by_letters(Setup &s, bool letters);
bool has_letters(Kind k);

// the sticks (i: 0 left, 1 right)
void set_stick(Setup &s, int i, const Stick &v);
Stick stick_default(int i);
// a throw r (0..1, from the centre) as the game's 0..1, by a stick's settings
float stick_out(const Stick &s, float r);

// the keyboard: each DS button one key (by the character it types, or by its code for keys that type none)
struct Key { int code = -1; uint32_t ch = 0; std::string name; };
Key key_of(int a);
void set_key(int a, const Key &k);           // (a swap, as the buttons)
uint32_t key_bits(int code, uint32_t ch);    // the DS button this key gives (0 none)
bool keyboard_custom();                      // any key moved from the defaults
void reset_keys();                           // the defaults again

}  // namespace remap
