// The DS's own numbers the host works in: its screens' size, its refresh, its buttons
//.
#pragma once
#include <cstdint>

constexpr int DS_W = 256, DS_H = 192;
constexpr double DS_HZ = 59.8261;   // the DS's refresh: 33.513982 MHz / (263 * 2130)

// DS button bits (KEYINPUT order, then X/Y)
enum : uint32_t {
    BTN_A = 1 << 0, BTN_B = 1 << 1, BTN_SELECT = 1 << 2, BTN_START = 1 << 3, BTN_RIGHT = 1 << 4,
    BTN_LEFT = 1 << 5, BTN_UP = 1 << 6, BTN_DOWN = 1 << 7, BTN_R = 1 << 8, BTN_L = 1 << 9,
    BTN_X = 1 << 10, BTN_Y = 1 << 11,
};
