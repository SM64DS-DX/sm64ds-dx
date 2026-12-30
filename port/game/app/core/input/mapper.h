// The controllers in the app's terms: a controller's controls as DS buttons and sticks, which controller one player
// plays with, and which each split-screen player has. The controllers themselves are the platform's (plat::Pad,
// platform/platform.h).
#pragma once

#include <cstdint>
#include <string>
#include "core/input/remap.h"
#include "platform/platform.h"

// A controller's buttons and sticks in the app's terms (pollController's mapping): DS buttons --
// by label on Nintendo pads, whose A is the right-hand button as on a DS, by position elsewhere --
// the left stick as walking (and the d-pad past half way), the right stick as the camera
struct PadIn { uint32_t keys = 0; int sx = 0, sy = 0, cx = 0, cy = 0; };
bool pad_nintendo(const std::string &kind);   // a Nintendo pad (plat::pad_kind): its face buttons by their labels
bool pad_pro(const std::string &kind);        // a Pro Controller: the menus confirm with its A (the others: B, east)
PadIn pad_map(const plat::PadState &s, const remap::Setup &setup);   // (the controller's buttons and sticks: core/input/remap.h)
PadIn pad_read(plat::Pad p);                  // (none: all clear)
// One player, several controllers: the one last used plays (0 none connected)
plat::Pad active_pad();
// split screen: player i's controller (its player light set), player 1 the lead one if it is still connected
extern plat::Pad g_lead_pad;
plat::Pad split_pad(int i);
plat::Pad weak_pad(plat::Pad p);   // p while the platform still knows it, else 0 (as a cleared weak reference)
int pads_connected_n();            // controllers with a gamepad's controls
