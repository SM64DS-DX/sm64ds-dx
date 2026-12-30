// Nintendo pads' own reports (nintendo_reports.h).
#include "platform/nintendo_reports.h"

#include <algorithm>
#include <mutex>

namespace {
struct Dev {
    uintptr_t id = 0;
    plat::Pad pad = 0;               // the controller it was found to be (0 not yet)
    bool home = false, capture = false, pressed = false;
    double at = 0;                   // its last report
};
constexpr double kSilent = 0.5;      // (a pad with no report for half a second is gone, or asleep)
constexpr double kForget = 60;       // (... and after a minute whose it was is forgotten)
std::mutex g_mu;
std::vector<Dev> g_devs;
double g_apart_since = -1;           // since when one device and one controller have had a button down, the same two
uintptr_t g_apart_dev;
plat::Pad g_apart_pad;
}  // namespace

namespace plat {

bool nintendo_report(uintptr_t dev, const uint8_t *r, long n, double now) {
    if (n < 3) return false;
    Dev d;
    // the standard full reports: right, shared and left buttons in bytes 3 to 5; the simple one: bytes 1 and 2
    if ((r[0] == 0x30 || r[0] == 0x21 || r[0] == 0x31) && n > 5) {
        d.home = r[4] & 0x10; d.capture = r[4] & 0x20;
        d.pressed = (r[3] & 0xCF) || (r[4] & 0x0F) || (r[5] & 0xCF);
    } else if (r[0] == 0x3F) {
        d.home = r[2] & 0x10; d.capture = r[2] & 0x20;
        d.pressed = r[1] || (r[2] & 0x0F);
    } else return false;
    d.id = dev; d.at = now;
    std::lock_guard<std::mutex> lk(g_mu);
    for (Dev &e : g_devs) if (e.id == dev) { if (now - e.at <= kForget) d.pad = e.pad; e = d; return true; }
    g_devs.erase(std::remove_if(g_devs.begin(), g_devs.end(), [&](const Dev &e) { return now - e.at > kForget; }), g_devs.end());
    g_devs.push_back(d);
    return true;
}

void nintendo_match(const std::vector<NintendoPad> &pads, double now) {
    std::lock_guard<std::mutex> lk(g_mu);
    std::vector<Dev *> live;
    for (Dev &d : g_devs) {
        if (std::none_of(pads.begin(), pads.end(), [&](const NintendoPad &p) { return p.pad == d.pad; })) d.pad = 0;   // (unplugged)
        if (now - d.at < kSilent) live.push_back(&d);
    }
    if (pads.size() == 1) { for (Dev *d : live) d->pad = pads[0].pad; return; }
    Dev *dev = nullptr;
    Pad pad = 0;
    int nd = 0, np = 0;
    for (Dev *d : live) if (d->pressed) { dev = d; ++nd; }
    for (const NintendoPad &p : pads) if (p.pressed) { pad = p.pad; ++np; }
    if (nd == 1 && np == 1) {   // (held together for a moment: the two paths' reports arrive a little apart)
        if (g_apart_since < 0 || dev->id != g_apart_dev || pad != g_apart_pad) { g_apart_since = now; g_apart_dev = dev->id; g_apart_pad = pad; }
        else if (now - g_apart_since >= 0.05) dev->pad = pad;
    } else g_apart_since = -1;
    if (live.size() != pads.size()) return;
    Dev *left = nullptr;
    int unknown = 0;
    for (Dev *d : live) if (!d->pad) { left = d; ++unknown; }
    if (unknown != 1) return;
    for (const NintendoPad &p : pads)
        if (std::none_of(live.begin(), live.end(), [&](const Dev *d) { return d->pad == p.pad; })) { left->pad = p.pad; return; }
}

HidButtons nintendo_buttons(Pad pad, double now) {
    HidButtons b;
    std::lock_guard<std::mutex> lk(g_mu);
    for (const Dev &d : g_devs) {
        if (now - d.at >= kSilent) continue;
        b.live = true;
        if (d.pad == pad) { b.home |= d.home; b.capture |= d.capture; }
    }
    return b;
}

}  // namespace plat
