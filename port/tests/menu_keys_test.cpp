// The menus' controller presses (core/input/menu_keys.cpp) and the controller in use (mapper.cpp active_pad), with several
// controllers at once: one resting on a button or off centre, another tapping; a stick chattering at the edge; what is
// held as a menu opens; a held direction's repeats.
//   c++ -std=c++20 -Iport/game/app -o /tmp/menu_keys_test port/tests/menu_keys_test.cpp port/game/app/core/input/{menu_keys,mapper,remap}.cpp
#include <cstdio>
#include <map>
#include <string>

#include "core/input/mapper.h"
#include "core/input/menu_keys.h"
#include "core/input/replay.h"

static std::map<plat::Pad, plat::PadState> st;
bool g_settings_live = false;
Replay g_replay;
namespace plat {
std::string pref(const std::string &) { return ""; }
void set_pref(const std::string &, const std::string &) {}
std::string pad_id(Pad p) { return std::to_string(p); }
std::string pad_kind(Pad p) { return p == 1 ? "Pro Controller Switch" : "8Bitdo SN30 Pro HID"; }
std::string pad_vendor(Pad, const char *n) { return n; }
bool pad_state(Pad p, PadState &s) { if (!st.count(p)) return false; s = st[p]; return true; }
bool pad_listed(Pad p) { return st.count(p); }
bool pad_live(Pad p) { return st.count(p); }
std::vector<Pad> pads() { std::vector<Pad> v; for (auto &[p, s] : st) v.push_back(p); return v; }
Pad current_pad() { return 1; }
void pad_set_light(Pad, int) {}
}  // namespace plat

static int bad;
static void check(bool ok, const char *what) { std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
static void hold(plat::Pad p, int b, bool on) { st[p].pressed[b] = on; st[p].any = on; }
int main() {
    using namespace plat;
    st[1] = {}; st[2] = {};
    MenuKeys k;
    double t = 0;
    int ok = 0, back = 0, dirs = 0;
    auto run = [&](int n) { ok = back = dirs = 0; for (int i = 0; i < n; ++i, t += 1 / 60.0) for (const MenuPress &m : k.step(pads(), t, 0.12)) { ok += m.ok; back += m.back; dirs += m.dir != 0; } };
    run(1);
    hold(1, pb_a, true); run(30);
    check(ok == 1 && !back && !dirs, "a Pro Controller's A, held half a second: one yes");
    int n = 0;
    for (int i = 0; i < 10; ++i) { hold(2, pb_b, true); run(3); n += ok; hold(2, pb_b, false); run(3); n += ok; }
    check(n == 10, "ten taps on another controller meanwhile: ten");
    hold(1, pb_a, false); run(2);
    st[1].lx = -0.7f; run(20); check(dirs == 1, "a stick pushed: one step before it repeats");
    n = 0;
    for (int i = 0; i < 5; ++i) { hold(2, pb_down, true); run(2); n += dirs; hold(2, pb_down, false); run(2); n += dirs; }
    st[1].lx = 0; run(2);
    check(n >= 5 && n <= 9, "five taps of the other's D-pad meanwhile, and the stick's own repeats");
    n = 0;
    for (int i = 0; i < 20; ++i) { st[1].ly = i & 1 ? 0.52f : 0.62f; run(1); n += dirs; }
    check(n == 1, "a stick chattering at the edge: one step");
    st[1].ly = 0; run(2);
    n = 0;
    for (int i = 0; i < 20; ++i) { st[1].lx = 0.68f; st[1].ly = i & 1 ? 0.72f : 0.64f; run(1); n += dirs; }
    check(n == 1, "a stick wobbling about a diagonal: one step");
    st[1].lx = st[1].ly = 0; run(2);
    st[2].lx = 0.16f; run(120); check(!dirs, "a stick resting off centre: nothing"); st[2].lx = 0;
    hold(2, pb_down, true); run(1); run(62); check(dirs >= 5 && dirs <= 7, "a direction held a second: repeats"); hold(2, pb_down, false); run(2);
    hold(1, pb_b, true); k.reset(); run(5); check(!back, "a button held as the menu opens: no press"); hold(1, pb_b, false); run(1);
    hold(1, pb_b, true); run(2); check(back == 1, "... let go and pressed again: one"); hold(1, pb_b, false);
    // the controller in use
    active_pad(); active_pad();
    hold(1, pb_a, true); active_pad(); hold(2, pb_a, true);
    int swaps = 0; Pad was = active_pad();
    check(was == 2, "newly pressed: it takes over");
    for (int i = 0; i < 100; ++i) { const Pad p = active_pad(); swaps += p != was; was = p; }
    check(!swaps, "both held: no going from one to the other");
    hold(1, pb_a, false); active_pad(); hold(1, pb_a, true); check(active_pad() == 1, "pressed again: back to it");
    std::printf(bad ? "%d failed\n" : "all passed\n", bad);
    return bad != 0;
}
