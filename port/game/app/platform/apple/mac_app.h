// The Mac app shell (mac_app.mm): the live window, its view and menu bar, the game's timer. Objective-C++.
#pragma once

#include "renderer/metal/game_renderer.h"
#include "core/ui/i18n.h"

// A dialog's or the menu bar's words in the game's language (core/ui/i18n)
inline NSString *L(const char *english) { return @(i18n::tr(english)); }

void mac_loading_begin();             // the loading window (the logo, a bar) at once, before the game and its packs load
int mac_app_run(id<MTLDevice> device);   // the live window: returns the process's exit code when it closes
