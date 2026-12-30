// The controllers in the app's terms (core/input/mapper.h).
#include "core/input/mapper.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "core/ds.h"
#include "core/input/replay.h"

bool pad_nintendo(const std::string &kind) {
    return kind.find("Pro Controller") != std::string::npos || kind.find("Joy-Con") != std::string::npos ||
           kind.find("Switch") != std::string::npos || kind.find("Nintendo") != std::string::npos;
}
bool pad_pro(const std::string &kind) { return kind.find("Pro Controller") != std::string::npos; }

PadIn pad_map(const plat::PadState &s, const remap::Setup &setup) {
    using namespace plat;
    PadIn in;
    // the face and shoulder buttons, Start and Select: this controller's own mapping
    // (Controls -> Change buttons; by default a Nintendo pad's by label, the others' by position)
    uint32_t k = remap::pad_bits(setup, s);
    if (s.pressed[pb_up]) k |= BTN_UP;
    if (s.pressed[pb_down]) k |= BTN_DOWN;
    if (s.pressed[pb_left]) k |= BTN_LEFT;
    if (s.pressed[pb_right]) k |= BTN_RIGHT;
    const float lx = s.lx, ly = s.ly;
    {   // the analogue stick for walking: its dead zone, full-speed point and response (Controls -> Sticks),
        // then the throw as 0..4096
        const float r = std::hypot(lx, ly);
        if (const float o = remap::stick_out(setup.stick[0], r); o > 0) {
            const float t = o * 4096.0f / r;   // (in this order, as before: the defaults give the same numbers)
            in.sx = (int)std::lround(lx * t);
            in.sy = (int)std::lround(ly * t);
        }
    }
    if (lx > 0.5f) k |= BTN_RIGHT;
    if (lx < -0.5f) k |= BTN_LEFT;
    if (ly > 0.5f) k |= BTN_UP;
    if (ly < -0.5f) k |= BTN_DOWN;
    in.keys = k;
    {   // right stick: the camera -- sideways, as the DS's turns; and up and down (sm64ds_cam_pitch); each axis by
        // the right stick's settings
        auto axis = [&](float v) { return (int)std::lround(std::copysign(remap::stick_out(setup.stick[1], std::fabs(v)) * 4096.0f, v)); };
        in.cx = axis(s.rx);
        in.cy = axis(s.ry);
    }
    return in;
}
PadIn pad_read(plat::Pad p) {
    plat::PadState s;
    if (!plat::pad_state(p, s)) return PadIn{};
    return pad_map(s, remap::setup_of(p));
}

// One player, several controllers: the one last used plays (its buttons, sticks, Home and Star).
// macOS's "current" controller did not follow use: with two connected the first's Home and Star
// (read from its own reports) worked while its buttons and sticks went nowhere, the game taking the
// second's. A button going down, or a stick going past half its throw, counts as use -- held on, it does not: with two
// in use at once the game went from one to the other every step, and a stick resting off centre kept taking over
plat::Pad active_pad() {
    static plat::Pad last;
    static std::vector<plat::Pad> using_;   // (the ones in use a step ago)
    const std::vector<plat::Pad> cs = plat::pads();
    const std::vector<plat::Pad> before = std::move(using_);
    using_.clear();
    plat::Pad taken = 0;
    for (plat::Pad c : cs) {
        plat::PadState s;
        if (!plat::pad_state(c, s)) continue;
        const bool used = std::fabs(s.lx) > 0.5f || std::fabs(s.ly) > 0.5f || std::fabs(s.rx) > 0.5f || std::fabs(s.ry) > 0.5f || s.any;
        if (!used) continue;
        using_.push_back(c);
        if (!taken && c != last && std::find(before.begin(), before.end(), c) == before.end()) taken = c;
    }
    if (taken) {
        if (weak_pad(last)) std::fprintf(stderr, "sm64ds: now playing with %s\n", plat::pad_vendor(taken, "a controller").c_str());
        last = taken;
    }
    if (last && plat::pad_listed(last)) return last;
    last = plat::current_pad();
    if (!last && !cs.empty()) last = cs[0];
    return last;
}

// split screen: player i's controller, in the order this Mac lists them (player 1 the first)
// (player 1: the controller in use before the board came up -- the player went through the menus with one pad and
//  at the co-op character select it became player 2's, the other listed first; set by pollController while one plays)
plat::Pad g_lead_pad;
plat::Pad split_pad(int i) {
    const std::vector<plat::Pad> cs = plat::pads();
    plat::Pad lead = g_lead_pad;
    if (lead && !plat::pad_listed(lead)) lead = 0;
    int n = 0;
    if (lead && i == 0) {
        plat::pad_set_light(lead, 0);
        return lead;
    }
    if (lead) n = 1;
    for (plat::Pad c : cs) {
        if (c == lead) continue;
        if (n++ == i) {
            plat::pad_set_light(c, i);   // (its player light)
            return c;
        }
    }
    return 0;
}
plat::Pad weak_pad(plat::Pad p) { return plat::pad_live(p) ? p : 0; }
int pads_connected_n() { return g_replay.pads >= 0 ? g_replay.pads : (int)plat::pads().size(); }   // (a replay: as many as then)
