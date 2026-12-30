#include "core/input/menu_keys.h"

#include <algorithm>
#include <cmath>
#include "core/input/mapper.h"

int menu_dir_of(const plat::PadState &s, const float dead, const float full, int was) {
    if (s.pressed[plat::pb_up]) return 1;
    if (s.pressed[plat::pb_down]) return 2;
    if (s.pressed[plat::pb_left]) return 3;
    if (s.pressed[plat::pb_right]) return 4;
    const float r = std::hypot(s.lx, s.ly);
    if (r <= dead) return 0;
    const float t = std::min(1.0f, (r - dead) / std::max(0.05f, full - dead)) / r, x = s.lx * t, y = s.ly * t;
    const float along[5] = {0, y, -y, -x, x};
    const int best = std::fabs(x) > std::fabs(y) ? (x < 0 ? 3 : 4) : (y > 0 ? 1 : 2);
    if (was && along[was] > 0.33f && (best == was || along[best] < along[was] * 1.4f)) return was;   // (kept through a wobble to the side)
    return along[best] > 0.5f ? best : 0;
}

std::vector<MenuPress> MenuKeys::step(const std::vector<plat::Pad> &pads, double now, double again) {
    std::vector<MenuPress> out;
    held_.erase(std::remove_if(held_.begin(), held_.end(), [&](const Held &h) { return std::find(pads.begin(), pads.end(), h.pad) == pads.end(); }), held_.end());
    for (plat::Pad p : pads) {
        plat::PadState s;
        if (!p || !plat::pad_state(p, s)) continue;
        auto h = std::find_if(held_.begin(), held_.end(), [&](const Held &x) { return x.pad == p; });
        const bool fresh = h == held_.end();
        if (fresh) h = held_.insert(held_.end(), {p, 0, 0, 0});
        const remap::Stick &st = remap::setup_of(p).stick[0];
        MenuPress m;
        m.pad = p;
        const int dir = menu_dir_of(s, st.dead / 100.0f, st.full / 100.0f, h->dir);
        if (dir && !fresh && (dir != h->dir || now >= h->repeat)) m.dir = dir;
        if (dir && (fresh || dir != h->dir)) h->repeat = now + 0.40;
        else if (m.dir) h->repeat = now + again;
        h->dir = dir;
        const bool nin = pad_pro(plat::pad_kind(p));
        const uint32_t bits = (s.pressed[nin ? plat::pb_a : plat::pb_b] ? 1u : 0) | (s.pressed[nin ? plat::pb_b : plat::pb_a] ? 2u : 0) |
                              (s.pressed[plat::pb_menu] ? 4u : 0) | (s.pressed[plat::pb_l] ? 8u : 0) | (s.pressed[plat::pb_r] ? 16u : 0);
        const uint32_t down = fresh ? 0 : bits & ~h->bits;
        h->bits = bits;
        m.ok = down & 1; m.back = down & 2; m.start = down & 4; m.tab_prev = down & 8; m.tab_next = down & 16;
        if (m.dir || down) out.push_back(m);
    }
    return out;
}
