// The controllers in the app's own menus: presses and stick pushes as steps, each controller's told apart. Every
// controller has its own memory of what it holds, so one resting on a button or leaning on a stick neither hides
// another's presses nor repeats its own.
#pragma once

#include <cstdint>
#include <vector>
#include "platform/platform.h"

struct MenuPress {
    plat::Pad pad = 0;
    int dir = 0;             // 1 up, 2 down, 3 left, 4 right (again while it is held)
    bool ok = false;         // the right-hand face button, a DS's A: the menus' yes
    bool back = false;       // the bottom one, its B
    bool start = false;
    bool tab_prev = false, tab_next = false;   // L, R
};

class MenuKeys {
public:
    // the presses since the last step on these controllers, in their order; again: the seconds between a held
    // direction's steps (the first waits 0.4)
    std::vector<MenuPress> step(const std::vector<plat::Pad> &pads, double now, double again);
    // a menu coming up or going: what is held now is not a press in it
    void reset() { held_.clear(); }
private:
    struct Held { plat::Pad pad; uint32_t bits; int dir; double repeat; };
    std::vector<Held> held_;
};

// the way a controller's D-pad or left stick is pushed, was the way it was going: the stick by its own dead zone and
// range (Controls -> Sticks), taken past half way and let go below a third, so it does not chatter at the edge
int menu_dir_of(const plat::PadState &s, const float dead, const float full, int was);
