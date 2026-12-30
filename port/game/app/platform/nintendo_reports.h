// Nintendo pads' own reports (Switch Pro Controller, Joy-Con): their Home and Capture buttons, which a platform's
// controller layer may hand on late or never, and which of the connected controllers sent them. Portable: a platform
// feeds in the raw reports (nintendo_report) and says which controllers are Nintendo's and in use (nintendo_match).
#pragma once

#include <cstdint>
#include <vector>

#include "platform/platform.h"

namespace plat {

// one report from a device (dev: any value of its own); false: not a report with buttons
bool nintendo_report(uintptr_t dev, const uint8_t *r, long n, double now);
struct NintendoPad { Pad pad = 0; bool pressed = false; };   // a connected Nintendo pad; pressed: any of its buttons, Home and Capture aside
// Which device is which controller. One controller: every report is its (a pair of Joy-Con sends two devices'). More:
// told apart as they are played -- one device with a button down while one controller has -- and the last by elimination
void nintendo_match(const std::vector<NintendoPad> &pads, double now);
// a controller's Home and Capture; pad 0: those of the devices not told apart yet
HidButtons nintendo_buttons(Pad pad, double now);

}  // namespace plat
