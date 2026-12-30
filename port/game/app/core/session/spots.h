// Notes for finding a fault again, in the app's data folder's spots/ (Application Support/SM64DS/spots on the Mac):
// where a freeze for a screenshot was taken -- the camera (as SM64DS_CAM takes it, game units), the players, the level,
// the settings that shade it -- so a picture of a fault can be rendered again from exactly that view; and the co-op
// board left without its hall for 3 seconds. Portable C++.
#pragma once

#include "core/scene/hires.h"

namespace session {

bool note_spot(const HiresPresent &hp, const float *fx_view, unsigned frames);   // fx_view: the eye's view (12 floats);
                                                                                 // false: out of play (the frame alone noted)
void coop_board_watch(bool have_hp, const HiresPresent &hp, int layout);         // each tick: notes the board once, after 3 s

}  // namespace session
