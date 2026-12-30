// DS-exact's camera lead. Portable C++.
#pragma once

#include <cstdint>
#include <vector>
#include "core/scene/hires.h"
#include "core/scene/interp.h"

namespace scene {

// DS-exact's camera (Frame rate 4/5): the game turns its camera once a DS step, by the right stick as it
// stands then, and the refreshes between draw the steps part-way -- a turn shown late, begun and ended
// on DS steps. Here the picture turns ahead by the live stick every refresh: about the camera's look-at,
// round the world's up (the stick's turn) and the view's sideways axis (its tilt), by a lead -- what the
// stick has turned the picture less what the DS steps have taken (cam_turn / cam_pitch, drawn part-way
// as the steps are). Held steady, the lead stays within one step's turn; let go, the picture stops at
// once and the steps' turn runs into the lead; what is left over (a step took a refresh's turn more or
// less than the picture did) eases out. A camera that does not take the stick (a fixed view, a limit
// reached) loses its lead after a step. Only the picture turns: the game's camera, and so which way
// the stick moves the player, stay the DS's. SM64DS_LEAD_OFF (debugging): none; SM64DS_LEAD_DBG: a trace.
struct Lead {
    // the frame's triangles (*t, *count) turned ahead by the lead; hp: the frame as the game handed it, shown: the
    // renderer's copy (its eye-space lights turned too), fx_view: the effects' view (turned), step_ok: an in-between
    // can be drawn, interp: the in-between's cut list (turned, or let go), snap_cut: the frame's cut list (hp->cut);
    // fresh: a DS step's own picture, k of n: this refresh's share of the step, mixed: an in-between was drawn
    void apply(const HiresPresent *hp, HiresPresent &shown, float *fx_view, bool step_ok, Interp &interp, const HiresTri *snap_cut, bool fresh,
               int k, int n, bool mixed, const HiresTri **t, uint32_t *count);
    // the stick's turn taken by the last two DS steps, their look-ats,
    // the picture's lead on the steps' turn (yaw: DS angle units; pitch: radians), the taken turn as
    // last drawn, and DS steps since the stick was pushed (its way)
    int32_t lead_L[2] = {};
    float lead_P[2] = {};
    float lead_at[2][3] = {};
    double lead_yaw = 0, lead_pitch = 0, lead_Ty = 0, lead_Tp = 0, lead_last_y = 0, lead_last_p = 0;
    int lead_push_y = 0, lead_push_p = 0, lead_dir_y = 0, lead_dir_p = 0;
    bool lead_have = false;
    std::vector<HiresTri> lead_tris;
};

}  // namespace scene
