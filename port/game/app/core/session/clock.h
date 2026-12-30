// The game at the DS's own rate, whatever the display's, from the host's timer (every half a DS frame) as well as each
// draw: the controller polled, the game stepped as many times as the time since asks (native 120: its sub-steps), the
// frame built. The game, and its sound, keep going while the window is hidden, minimised or the display asleep; it
// waits while a menu, a board, How to Play or a freeze is up. Portable C++.
#pragma once

#include "core/session/input.h"

namespace session {

// what the clock asks of the window it runs in (and the input's)
struct ClockHost : InputHost {
    virtual void set_title(const char *title) = 0;   // the window's title (a joining VS game's wait)
    virtual void coop_board_watch() = 0;             // (the co-op board's watch: spots.h)
    virtual bool frozen() = 0;                       // held still for a screenshot (the star button, *)
    virtual void upload() = 0;                       // the game stepped: its new frame built and handed to the renderer
    virtual void vs_ask() = 0;                       // the game asked who plays VS: the board
};

struct Clock {
    void tick(ClockHost &host, Input &in);   // the timer's (and each draw's) tick

    double acc = 0, last = 0;   // the time not yet stepped, and the last tick's
    bool vs_booted = false;     // a joined VS game: its host started the match (netlink.cpp)
    int sub = 0;                // native 120: host refreshes into the DS refresh (game_substep)
    unsigned frames = 0;        // the game's steps so far
};

}  // namespace session
