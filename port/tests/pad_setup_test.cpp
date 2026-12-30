// Each controller's own buttons and sticks (core/input/remap.cpp), with the preferences kept in a map: which ids count as one
// controller's, two of a kind kept apart, a new one starting as the settings saved before there were any per controller,
// all of it read back by a second run, and the ones that can't be told apart sharing.
//   c++ -std=c++20 -Iport/game/app -o /tmp/pad_setup_test port/tests/pad_setup_test.cpp port/game/app/core/input/remap.cpp port/game/app/core/input/mapper.cpp
//   /tmp/pad_setup_test FILE && /tmp/pad_setup_test FILE again      (FILE: the preferences, between the two runs)
#include <cstdio>
#include <fstream>
#include <map>
#include <string>

#include "core/input/mapper.h"
#include "core/input/remap.h"

static std::map<std::string, std::string> prefs;
bool g_settings_live = true;
namespace plat {
std::string pref(const std::string &k) { auto i = prefs.find(k); return i == prefs.end() ? "" : i->second; }
void set_pref(const std::string &k, const std::string &v) { prefs[k] = v; }
std::string pad_id(Pad) { return ""; }
std::string pad_kind(Pad) { return ""; }
std::string pad_vendor(Pad, const char *n) { return n; }
bool pad_state(Pad, PadState &) { return false; }
bool pad_listed(Pad) { return false; }
bool pad_live(Pad) { return false; }
std::vector<Pad> pads() { return {}; }
Pad current_pad() { return 0; }
void pad_set_light(Pad, int) {}
}  // namespace plat

static int bad;
static void check(bool ok, const char *what) { std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
int main(int argc, char **argv) {
    using namespace remap;
    if (argc < 2) return 2;
    const std::string A = "LOGICAL_DEVICE(e4-17-d8-01-02-03)", B = "LOGICAL_DEVICE(e4-17-d8-01-02-04)";
    const std::string stock = "LOGICAL_DEVICE(000000000001)", uuid = "LOGICAL_DEVICE(1b2c3d4e-5f60-4a1b-8c2d-3e4f5a6b7c8d)";
    const bool again = argc > 2;
    if (again) {
        std::ifstream f(argv[1]);
        for (std::string l; std::getline(f, l);) prefs[l.substr(0, l.find('\t'))] = l.substr(l.find('\t') + 1);
        check(setup_for(A, k_nintendo).stick[0].dead == 25, "A's dead zone read back");
        check(setup_for(B, k_nintendo).stick[0].dead == 8, "B still has the old shared one");
        check(pad_button_of(setup_for(A, k_nintendo), 0) == plat::pb_zr, "A's button read back");
        check(pad_button_of(setup_for(B, k_nintendo), 0) == plat::pb_a, "B's buttons untouched");
        check(setup_for(stock, k_nintendo).stick[1].dead == 11, "the shared set-up read back");
        check(setup_for("", k_xbox).stick[1].dead == 18, "another kind's shared set-up untouched");
        check(setup_for("LOGICAL_DEVICE(aa-bb-cc-dd-ee-ff)", k_xbox).stick[0].dead == 8, "a new controller starts as the old settings");
        return bad ? 1 : 0;
    }
    prefs["SM64DS.stick.0"] = "8,90,1";   // (as saved before controllers had their own)
    check(individual_id(A) && individual_id("LOGICAL_DEVICE(A96BA260)"), "an address or a real serial is one controller's");
    check(!individual_id("") && !individual_id(stock) && !individual_id(uuid) && !individual_id("LOGICAL_DEVICE(FFFFFFFFFFFF)") &&
              !individual_id("<Device: 0x600001234560>"), "none, a stock serial, a made-up id: not");
    Setup &a = setup_for(A, k_nintendo), &b = setup_for(B, k_nintendo);
    check(&a != &b && &a == &setup_for(A, k_nintendo), "two of a kind: two set-ups");
    check(&setup_for(stock, k_nintendo) == &setup_for(uuid, k_nintendo) && !setup_for(stock, k_nintendo).own(), "the ones that can't be told apart share");
    check(a.stick[0].dead == 8 && a.stick[0].full == 90 && a.stick[0].curve == 1, "a new one starts as the old settings");
    set_stick(a, 0, {25, 100, 0});
    set_pad_button(a, 0, plat::pb_zr);
    set_stick(setup_for(stock, k_nintendo), 1, {11, 100, 0});
    check(b.stick[0].dead == 8 && pad_button_of(b, 0) == plat::pb_a, "setting A leaves B alone");
    plat::PadState s;
    s.lx = 0.2f;
    check(pad_map(s, a).sx == 0 && pad_map(s, b).sx > 0, "a small push: inside A's dead zone, a step on B");
    s = {};
    s.pressed[plat::pb_zr] = true;
    check(pad_map(s, a).keys != 0 && pad_map(s, b).keys == 0, "ZR: A's button, nothing on B");
    bool address = false;
    std::ofstream f(argv[1]);
    for (auto &[k, v] : prefs) { f << k << '\t' << v << '\n'; address |= (k + v).find("e4-17") != std::string::npos; }
    check(!address, "no hardware address is written down");
    return bad ? 1 : 0;
}
