// The player's own controls (core/input/remap.h): each controller's buttons and sticks, and the keyboard's keys.
// Saved as preferences: a controller's own SM64DS.pad.<its id, hashed>.buttons and .stick.<i>; the kinds' (for
// controllers that can't be told apart, and where a new one starts) SM64DS.remap.<kind> and SM64DS.stick.<kind>.<i>;
// SM64DS.stick.<i>, one for every controller until 2026-12-24, where the kinds' sticks start; SM64DS.remap.keyboard.
#include "core/input/remap.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <sstream>
#include <vector>
#include "core/app/session.h"   // g_settings_live: a test run neither reads nor writes the saved ones
#include "core/ds.h"

namespace remap {
namespace {

const char *kKindKey[k_kinds] = {"xbox", "playstation", "nintendo", "other", "keyboard"};
const char *kKindLabel[k_kinds] = {"Xbox", "PlayStation", "Nintendo", "Other controller", "Keyboard"};
const char *kActionLabel[kActions] = {"A", "B", "X", "Y", "L", "R", "Start", "Select"};
const uint32_t kActionBit[kActions] = {BTN_A, BTN_B, BTN_X, BTN_Y, BTN_L, BTN_R, BTN_START, BTN_SELECT};

using namespace plat;
std::string saved(const std::string &key) { return g_settings_live ? pref(key) : std::string(); }
void save(const std::string &key, const std::string &v) { if (g_settings_live) set_pref(key, v); }

// the defaults: a Nintendo pad by its labels (its A is the right-hand button, as on a DS); the others by position
// (the right face button gives A, the bottom B, the top X, the left Y), as the port always played
void defaults(Kind k, int *t) {
    for (int b = 0; b < pb_count; ++b) t[b] = -1;
    if (k == k_nintendo) { t[pb_a] = 0; t[pb_b] = 1; t[pb_x] = 2; t[pb_y] = 3; }
    else { t[pb_b] = 0; t[pb_a] = 1; t[pb_y] = 2; t[pb_x] = 3; }
    t[pb_l] = 4; t[pb_r] = 5; t[pb_menu] = 6; t[pb_options] = 7;
}

Key default_key(int a) {
    static const uint32_t ch[kActions] = {'x', 'z', 's', 'a', 'q', 'w', 13, 127};
    Key k;
    k.ch = ch[a];
    return k;
}

std::string key_save(const Key &k) {
    char buf[96];
    if (k.ch) std::snprintf(buf, sizeof buf, "c%u", k.ch);
    else std::snprintf(buf, sizeof buf, "k%d=%s", k.code, k.name.c_str());
    return buf;
}
Key key_load(const std::string &s) {
    Key k;
    if (s.size() > 1 && s[0] == 'c') k.ch = (uint32_t)std::strtoul(s.c_str() + 1, nullptr, 10);
    else if (s.size() > 1 && s[0] == 'k') {
        k.code = (int)std::strtol(s.c_str() + 1, nullptr, 10);
        const size_t eq = s.find('=');
        if (eq != std::string::npos) k.name = s.substr(eq + 1);
    }
    return k;
}

Key *keys() {
    static Key k[kActions];
    static const bool loaded = [] {
        for (int a = 0; a < kActions; ++a) k[a] = default_key(a);
        std::stringstream in(saved("SM64DS.remap.keyboard"));
        std::string item;
        std::vector<Key> got;
        while (std::getline(in, item, ',')) got.push_back(key_load(item));
        if ((int)got.size() == kActions) std::copy(got.begin(), got.end(), k);
        return true;
    }();
    (void)loaded;
    return k;
}
void save_keys() {
    std::string s;
    for (int a = 0; a < kActions; ++a) s += (a ? "," : "") + key_save(keys()[a]);
    save("SM64DS.remap.keyboard", s);
}

std::string buttons_pref(const Setup &s) { return s.own() ? s.key + ".buttons" : std::string("SM64DS.remap.") + kKindKey[s.kind]; }
std::string stick_pref(const Setup &s, int i) {
    return (s.own() ? s.key + ".stick." : std::string("SM64DS.stick.") + kKindKey[s.kind] + ".") + std::to_string(i);
}
void load_buttons(int *t, const std::string &v) {   // (none saved, or for a different set of buttons: left as they are)
    std::stringstream in(v);
    std::string item;
    int vals[pb_count], n = 0;
    while (std::getline(in, item, ',') && n < pb_count) vals[n++] = std::atoi(item.c_str());
    if (n != pb_count) return;
    for (int b = 0; b < pb_count; ++b) t[b] = pad_movable(b) && vals[b] >= -1 && vals[b] < kActions ? vals[b] : -1;
}
Stick clamped(const Stick &s) { return {std::clamp(s.dead, 0, 30), std::clamp(s.full, 50, 100), std::clamp(s.curve, 0, 1)}; }
void load_stick(Stick &t, const std::string &v) {
    Stick s;
    if (std::sscanf(v.c_str(), "%d,%d,%d", &s.dead, &s.full, &s.curve) == 3) t = clamped(s);
}
void save_buttons(const Setup &s) {
    std::string v;
    for (int b = 0; b < pb_count; ++b) v += (b ? "," : "") + std::to_string(s.button[b]);
    save(buttons_pref(s), v);
}
// (hashed: a controller's id is its hardware address, which has no need to be written down)
std::string id_key(const std::string &id) {
    uint64_t h = 1469598103934665603ull;   // FNV-1a
    for (unsigned char c : id) h = (h ^ c) * 1099511628211ull;
    char buf[40];
    std::snprintf(buf, sizeof buf, "SM64DS.pad.%016llx", (unsigned long long)h);
    return buf;
}
bool same_key(const Key &x, const Key &y) { return x.ch ? x.ch == y.ch : !y.ch && x.code == y.code; }
uint32_t lower(uint32_t c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

}  // namespace

Kind pad_kind_of(const std::string &kind) {
    auto has = [&](const char *w) { return kind.find(w) != std::string::npos; };
    if (has("Pro Controller") || has("Joy-Con") || has("Switch") || has("Nintendo")) return k_nintendo;
    if (has("DualSense") || has("DualShock") || has("PlayStation") || has("PS4") || has("PS5")) return k_playstation;
    if (has("Xbox") || has("XBOX")) return k_xbox;
    return k_other;
}
const char *kind_label(Kind k) { return kKindLabel[k]; }
const char *action_label(int a) { return kActionLabel[a]; }
uint32_t action_bit(int a) { return kActionBit[a]; }

// macOS's ids: a Bluetooth controller's is its hardware address (LOGICAL_DEVICE(e4-17-d8-..)); a cabled one's its serial
// number, which for some makes is one stock number (a Pro Controller's 000000000001); and some get a made-up one
// (a UUID), which nothing says is the same next time. The last two share their kind's set-up, or it would be lost
bool individual_id(const std::string &id) {
    const size_t open = id.find('('), close = id.rfind(')');
    const std::string in = open != std::string::npos && close != std::string::npos && close > open ? id.substr(open + 1, close - open - 1) : id;
    if (in.find("0x") != std::string::npos) return false;   // (an object's address)
    std::string t;
    for (char c : in) if (std::isalnum((unsigned char)c)) t += c;
    if (in.size() == 36 && t.size() == 32 && in[8] == '-' && in[13] == '-' && in[18] == '-' && in[23] == '-') return false;
    const size_t lead = t.find_first_not_of('0');
    if (lead == std::string::npos || t.size() - lead < 4) return false;   // (none, or 0000...0001)
    return t.find_first_not_of(t[0]) != std::string::npos;                // (ffffffffffff)
}
Setup &setup_for(const std::string &id, Kind k) {
    static std::mutex mu;
    static std::map<std::string, Setup> all;   // (a map: its entries stay where they are)
    const std::string key = individual_id(id) ? id_key(id) : std::string();
    if (k >= k_keyboard) k = k_other;
    std::lock_guard<std::mutex> lk(mu);
    auto get = [&](const std::string &name, const std::string &own_key, const Setup *from) -> Setup & {
        auto it = all.find(name);
        if (it != all.end()) return it->second;
        Setup s;
        if (from) s = *from;
        else {
            s.kind = k;
            defaults(k, s.button);
            for (int i = 0; i < 2; ++i) { s.stick[i] = stick_default(i); load_stick(s.stick[i], saved("SM64DS.stick." + std::to_string(i))); }
        }
        s.key = own_key;
        load_buttons(s.button, saved(buttons_pref(s)));
        for (int i = 0; i < 2; ++i) load_stick(s.stick[i], saved(stick_pref(s, i)));
        std::fprintf(stderr, "sm64ds: %s controller's set-up: %s\n", kKindKey[k], own_key.empty() ? "its kind's" : ("its own, " + own_key.substr(11, 6)).c_str());
        return all.emplace(name, s).first->second;
    };
    auto it = all.find(key);
    if (!key.empty() && it != all.end()) return it->second;
    auto kind_it = all.find(kKindKey[k]);
    Setup &kind = kind_it != all.end() ? kind_it->second : get(kKindKey[k], "", nullptr);
    return key.empty() ? kind : get(key, key, &kind);
}
Setup &setup_of(plat::Pad p) { return setup_for(plat::pad_id(p), pad_kind_of(plat::pad_kind(p))); }

bool pad_movable(int pb) {
    return pb != pb_home && pb != pb_up && pb != pb_down && pb != pb_left && pb != pb_right && pb >= 0 && pb < pb_count;
}
int pad_button_of(const Setup &s, int a) {
    for (int b = 0; b < pb_count; ++b) if (s.button[b] == a) return b;
    return -1;
}
const char *pad_button_label(Kind k, int pb) {
    static const char *nin[pb_count] = {"A", "B", "X", "Y", "L", "R", "+", "−", "Home", "Up", "Down", "Left", "Right", "ZL", "ZR", "L stick click", "R stick click"};
    static const char *ps[pb_count] = {"Cross", "Circle", "Square", "Triangle", "L1", "R1", "Options", "Create", "PS", "Up", "Down", "Left", "Right", "L2", "R2", "L3", "R3"};
    static const char *xb[pb_count] = {"A", "B", "X", "Y", "LB", "RB", "Menu", "View", "Xbox", "Up", "Down", "Left", "Right", "LT", "RT", "Left stick click", "Right stick click"};
    static const char *ot[pb_count] = {"Bottom button", "Right button", "Left button", "Top button", "L", "R", "Start", "Select", "Home", "Up", "Down", "Left", "Right", "L trigger", "R trigger", "Left stick click", "Right stick click"};
    if (pb < 0 || pb >= pb_count) return "None";
    return (k == k_nintendo ? nin : k == k_playstation ? ps : k == k_xbox ? xb : ot)[pb];
}
void set_pad_button(Setup &s, int a, int pb) {
    if (!pad_movable(pb) || a < 0 || a >= kActions) return;
    const int old_button = pad_button_of(s, a), old_action = s.button[pb];
    if (old_button == pb) return;
    if (old_button >= 0) s.button[old_button] = old_action;   // (the swap: a's old button gives what pb gave, or nothing)
    s.button[pb] = a;
    save_buttons(s);
}
uint32_t pad_bits(const Setup &s, const plat::PadState &p) {
    uint32_t bits = 0;
    for (int b = 0; b < pb_count; ++b)
        if (p.pressed[b] && s.button[b] >= 0) bits |= kActionBit[s.button[b]];
    return bits;
}
void reset_buttons(Setup &s) {
    defaults(s.kind, s.button);
    save_buttons(s);
}
bool has_letters(Kind k) { return k == k_xbox || k == k_other; }
bool face_by_letters(const Setup &s) {
    const int *t = s.button;
    return has_letters(s.kind) && t[pb_a] == 0 && t[pb_b] == 1 && t[pb_x] == 2 && t[pb_y] == 3;
}
void set_face_by_letters(Setup &s, bool letters) {
    if (!has_letters(s.kind)) return;
    int *t = s.button;
    for (int b : {pb_a, pb_b, pb_x, pb_y}) t[b] = -1;
    for (int b = 0; b < pb_count; ++b) if (t[b] >= 0 && t[b] <= 3) t[b] = -1;   // (face buttons moved elsewhere: back)
    if (letters) { t[pb_a] = 0; t[pb_b] = 1; t[pb_x] = 2; t[pb_y] = 3; }
    else { t[pb_b] = 0; t[pb_a] = 1; t[pb_y] = 2; t[pb_x] = 3; }
    save_buttons(s);
}

Key key_of(int a) {
    Key k = a >= 0 && a < kActions ? keys()[a] : Key{};
    if (k.ch) {   // its name, from the character
        switch (k.ch) {
        case 13: k.name = "Return"; break;
        case 127: case 8: k.name = "Delete"; break;
        case 9: k.name = "Tab"; break;
        case 32: k.name = "Space"; break;
        default:
            if (k.ch >= 0xF704 && k.ch <= 0xF70F) k.name = "F" + std::to_string(k.ch - 0xF704 + 1);
            else if (k.ch < 0x80) k.name = std::string(1, (char)(k.ch >= 'a' && k.ch <= 'z' ? k.ch - 32 : k.ch));
            else {   // (UTF-8)
                std::string u;
                const uint32_t c = k.ch;
                if (c < 0x800) { u += (char)(0xC0 | (c >> 6)); u += (char)(0x80 | (c & 63)); }
                else { u += (char)(0xE0 | (c >> 12)); u += (char)(0x80 | ((c >> 6) & 63)); u += (char)(0x80 | (c & 63)); }
                k.name = u;
            }
        }
    } else if (k.name.empty()) k.name = k.code >= 0 ? "Key " + std::to_string(k.code) : "None";
    return k;
}
void set_key(int a, const Key &key) {
    if (a < 0 || a >= kActions) return;
    Key k = key;
    k.ch = lower(k.ch);
    for (char &c : k.name) if (c == ',' || c == '=') c = ' ';
    for (int o = 0; o < kActions; ++o)
        if (o != a && same_key(keys()[o], k)) keys()[o] = keys()[a];   // (the swap)
    keys()[a] = k;
    save_keys();
}
uint32_t key_bits(int code, uint32_t ch) {
    ch = lower(ch);
    for (int a = 0; a < kActions; ++a) {
        const Key &k = keys()[a];
        if (k.ch ? (ch && k.ch == ch) || (k.ch == 127 && ch == 8) : k.code >= 0 && k.code == code) return kActionBit[a];
    }
    return 0;
}
bool keyboard_custom() {
    for (int a = 0; a < kActions; ++a) if (!same_key(keys()[a], default_key(a))) return true;
    return false;
}

void reset_keys() {
    for (int a = 0; a < kActions; ++a) keys()[a] = default_key(a);
    save_keys();
}

Stick stick_default(int i) { return i == 0 ? Stick{15, 100, 0} : Stick{18, 100, 0}; }
void set_stick(Setup &s, int i, const Stick &v) {
    Stick &t = s.stick[i & 1];
    t = clamped(v);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%d,%d,%d", t.dead, t.full, t.curve);
    save(stick_pref(s, i & 1), buf);
}
float stick_out(const Stick &s, float r) {
    const float dead = s.dead / 100.0f, full = std::max(dead + 0.05f, s.full / 100.0f);
    if (r <= dead) return 0;
    float t = std::min(1.0f, (r - dead) / (full - dead));
    if (s.curve) t = 0.3f * t + 0.7f * t * t;   // precise: finer near the middle, the same at full speed
    return t;
}

}  // namespace remap
