// The in-game settings menu (core/ui/menu.cpp): its state, the panel's layout, its actions. Drawn through
// plat::Canvas; the renderer puts the pixels on the screen (renderer/metal/menu_texture.h).
#pragma once

#include <cstdint>

enum class MenuAction { Up, Down, Left, Right, Next, TabPrev, TabNext, Close };

bool menu_open();
void menu_toggle();
void menu_action(MenuAction a);
// the panel, menu_width() x menu_height() premultiplied 0xAARRGGBB, top row first: null while closed; redrawn
// when it changed (*changed: since the last call)
const uint32_t *menu_pixels(bool *changed);
int menu_width();
int menu_height();
// Controls -> Change buttons / Sticks (core/input/remap.h): the menu's controller, in hand, each frame while open (0
// none connected). True while a page waits for the press that sets a button: the controllers' buttons are its own then
bool menu_pad(uint32_t in_hand);   // (plat::Pad)
bool menu_capturing_pad();
bool menu_capturing_key();
void menu_capture_cancel();
void menu_key_captured(int code, uint32_t ch, const char *name);
