// Scripted controllers for test runs (platform/platform.h: test_pads_*). SM64DS_TEST_PADS=n puts n controllers in
// place of the real ones -- the same handles, states and routing as real pads (each platform's pad backend asks here
// first), so a test run reaches the code a live window's controllers go through: who plays with which controller,
// co-op drop-in, the menus a player owns. The real controllers are left out meanwhile (a test run on someone's Mac
// takes no input from the pad in their hand).
// SM64DS_TEST_PAD_INPUT="i:what[,what...]@frame+frames;..." -- controller i (0..n-1), from that game step for that many:
//   a b x y l r menu options home up down left right   its buttons, as the platform names them (menu: Start)
//   lx=v ly=v rx=v ry=v lt=v rt=v                       a stick or trigger, -1..1 (y up)
//   off                                                 not connected meanwhile
// (in a live run's own path -- SM64DS_LIVE_TEST -- the DS frames a board holds the game for count too)
// SM64DS_TEST_PAD_NAMES="name[=id],..." -- the controllers' names (their kind goes by it) and ids, in order; without
// it "Test pad n", with no id
#include "platform/platform.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {
constexpr plat::Pad kBase = 0x7F000000u;   // (the platforms' own handles count up from 1)
struct Hold { int pad = 0; unsigned from = 0, to = 0; bool off = false; bool btn[plat::pb_count] = {}; float ax[6] = {}; bool has_ax[6] = {}; };
std::atomic<unsigned long long> g_frame{0}, g_held{0};
int count() {
    static const int n = [] {
        const char *e = std::getenv("SM64DS_TEST_PADS");
        return e ? std::max(0, std::min(8, std::atoi(e))) : 0;
    }();
    return n;
}
const std::vector<Hold> &holds() {
    static const std::vector<Hold> hs = [] {
        std::vector<Hold> out;
        static const char *kNames[plat::pb_count] = {"a", "b", "x", "y", "l", "r", "menu", "options", "home", "up", "down", "left", "right", "zl", "zr", "lstick", "rstick"};
        static const char *kAxes[6] = {"lx", "ly", "rx", "ry", "lt", "rt"};
        const char *e = std::getenv("SM64DS_TEST_PAD_INPUT");
        for (const char *q = e; q && *q; q = std::strchr(q, ';') ? std::strchr(q, ';') + 1 : "") {
            const char *end = std::strchr(q, ';');
            const std::string item(q, end ? (size_t)(end - q) : std::strlen(q));
            const size_t colon = item.find(':'), at = item.find('@');
            if (colon == std::string::npos || at == std::string::npos || at < colon) continue;
            Hold h;
            h.pad = std::atoi(item.c_str());
            unsigned from = 0, len = 1;
            if (std::sscanf(item.c_str() + at + 1, "%u+%u", &from, &len) < 1) continue;
            h.from = from; h.to = from + std::max(1u, len);
            const std::string what = item.substr(colon + 1, at - colon - 1);
            for (size_t p = 0; p <= what.size();) {
                const size_t c = what.find(',', p);
                const std::string t = what.substr(p, c == std::string::npos ? std::string::npos : c - p);
                p = c == std::string::npos ? what.size() + 1 : c + 1;
                if (t == "off") { h.off = true; continue; }
                const size_t eq = t.find('=');
                if (eq != std::string::npos) {
                    for (int a = 0; a < 6; ++a)
                        if (t.compare(0, eq, kAxes[a]) == 0) { h.ax[a] = std::strtof(t.c_str() + eq + 1, nullptr); h.has_ax[a] = true; }
                    continue;
                }
                for (int b = 0; b < plat::pb_count; ++b) if (t == kNames[b]) h.btn[b] = true;
            }
            out.push_back(h);
        }
        return out;
    }();
    return hs;
}
struct Name { std::string name, id; };
const std::vector<Name> &names() {
    static const std::vector<Name> v = [] {
        std::vector<Name> out;
        const char *e = std::getenv("SM64DS_TEST_PAD_NAMES");
        const std::string s = e ? e : "";
        for (size_t p = 0; e && p <= s.size();) {
            const size_t c = std::min(s.find(',', p), s.size());
            const std::string t = s.substr(p, c - p);
            const size_t eq = t.find('=');
            out.push_back({t.substr(0, eq), eq == std::string::npos ? std::string() : t.substr(eq + 1)});
            p = c + 1;
        }
        return out;
    }();
    return v;
}
bool connected(int i, unsigned long long f) {
    for (const Hold &h : holds()) if (h.pad == i && h.off && f >= h.from && f < h.to) return false;
    return true;
}
}  // namespace

namespace plat {

bool test_pads_on() { return count() > 0; }
bool test_pad(Pad p) { return p >= kBase && p < kBase + (Pad)count(); }
void test_pads_tick(unsigned long long frame) { g_frame = frame + g_held; }
void test_pads_hold() { ++g_held; ++g_frame; }
std::vector<Pad> test_pads_list() {
    std::vector<Pad> out;
    const unsigned long long f = g_frame;
    for (int i = 0; i < count(); ++i) if (connected(i, f)) out.push_back(kBase + (Pad)i);
    return out;
}
bool test_pad_listed(Pad p) { return test_pad(p) && connected((int)(p - kBase), g_frame); }
bool test_pad_state(Pad p, PadState &s) {
    s = PadState{};
    if (!test_pad_listed(p)) return false;
    const int i = (int)(p - kBase);
    const unsigned long long f = g_frame;
    float *ax[6] = {&s.lx, &s.ly, &s.rx, &s.ry, &s.lt, &s.rt};
    for (const Hold &h : holds()) {
        if (h.pad != i || h.off || f < h.from || f >= h.to) continue;
        for (int b = 0; b < pb_count; ++b) if (h.btn[b]) { s.pressed[b] = true; s.any = true; }
        for (int a = 0; a < 6; ++a) if (h.has_ax[a]) *ax[a] = h.ax[a];
    }
    s.has_home = true;
    return true;
}
std::string test_pad_vendor(Pad p) { return p - kBase < names().size() ? names()[p - kBase].name : "Test pad " + std::to_string(p - kBase + 1); }
std::string test_pad_id(Pad p) { return p - kBase < names().size() ? names()[p - kBase].id : std::string(); }

}  // namespace plat
