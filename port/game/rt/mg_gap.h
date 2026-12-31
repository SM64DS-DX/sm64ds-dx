// The space between the two screens in the minigames played over both (mg_gap.cpp).
#pragma once
#include <cstdint>

extern "C" int sm64ds_gap_rows;   // it now, in DS rows (0: none)
namespace rt {
void mg_gap_want(bool on);        // the setting (the host's)
void mg_gap_step();               // each frame, before the game draws
void mg_gap_reset(int engines);   // with OAM::Reset
void mg_gap_flush();              // with OAM::Flush
uint32_t mg_gap_open(bool touch); // HiresPresent::mg_gap_open: at the touch screen's edge, else the top one's
void mg_gap_load(uint32_t (*group)[128][2]);   // the hardware set for its picture; its sprites' groups (HiresPresent::obj_group)
void mg_gap_restore();            // ... put back, all but its sprites:
void mg_gap_taken();              // those, once the host has looked its 3D figures up in them
}
