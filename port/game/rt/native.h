// What the other files use of native.cpp: its state, read-only; the effects' clock; and whether a process runs in
// sub-steps.
#pragma once

namespace rt {
extern const bool &g_native_on;       // a native rate in effect: native set, in a 2-refresh scene
extern const int &g_native_sub;       // this update's sub-step, 0 .. N-1 (N-1 while not in effect)
extern const bool &g_native_odd;      // a held sub-step: not the DS step's last
extern const unsigned &g_native_step;  // DS steps so far
extern const double &g_hud_time;      // seconds of game time, the effects' clock
bool native_converted(void *base);    // the process at base runs in sub-steps (converted)
}
