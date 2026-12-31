// The controller and its pointer: each poll's buttons and sticks for the game, the pointer on the touch screen (the
// gyro, the right stick on the touchless menu screens, the minigames' sticks and their rubber band / snowball /
// spring), the in-game menu's and the VS boards' presses, co-op's and one-game-for-everyone's other controllers,
// Home and the star button. Portable C++.
#pragma once

#include <cstdint>
#include <string>
#include "core/input/menu_keys.h"
#include "core/scene/hires.h"
#include "core/ui/vs_board.h"
#include "platform/platform.h"

namespace session {

// what the input asks of the window it runs in
struct InputHost {
    virtual bool have_frame() = 0;               // a frame has been drawn
    virtual const HiresPresent &frame() = 0;     // ... the last one (what the minigame is, the menu screen, play)
    virtual void vs_apply(VsChoice c) = 0;       // a VS / co-op board's answer (vs_flow's vs_apply)
    virtual void coop_join_pads() = 0;           // co-op: a pad's press joins
    virtual void vs_pause_pads() = 0;            // the split pause's pads
    virtual void toggle_freeze() = 0;            // the star button: the game held still (and freed)
    virtual ~InputHost() = default;
};

struct Input {
    void poll(InputHost &host, double dt);   // the first connected controller: buttons, D-pad / left stick, the pointer
    void system_buttons(InputHost &host);    // every controller's Home and Star
    plat::Pad menu_owner(plat::Pad lead);    // whose controller works the in-game menu
    // the minigames: the sticks move the pointer, and the games that read how the stylus moves (the rubber band)
    void mg_pointer(InputHost &host, double dt, float rx, float ry, float lx, float ly);
    bool mg_band(InputHost &host, double dt, bool r2, bool a, uint32_t dpad, float sx, float sy);   // the touch to send
    // a test run's pointer (--pstick, --press 0x10000): as the controller's, a DS frame at a time
    bool batch_pointer(InputHost &host, int rx, int ry, bool touch, bool a, uint32_t dpad, int *x, int *y);

    // the keyboard's buttons and the mouse's stylus (the window's key and mouse events set them)
    uint32_t keys = 0;
    bool touch = false;
    int tx = 0, ty = 0;
    uint32_t click_keys = 0;   // buttons a click on the picture pressed (the course select's arrows): the next step's only
    // the mouse off the touch screen (the window's shell sends it here when its press was not the stylus's)
    bool mouse_press(InputHost &host);           // a click on the picture: starts the title; true if a drag from it is a look
    void mouse_look(float dx, float dy) { look_x += dx; look_y += dy; }   // that drag: points moved, right and down +
    void take_look(InputHost &host, int *cx, int *cy);   // a game step's share of it, as the right stick's turn (game_cam)
    float look_x = 0, look_y = 0;     // the drag not yet turned into the camera's turn
    float look_px = 0, look_py = 0;   // ... and what the step before took of it (each is given for two)
    // the controller's
    uint32_t pad_keys = 0;
    int stick_x = 0, stick_y = 0;   // the left stick for walking (game_stick), -4096..4096
    int cam_x = 0;                  // the right stick turning the camera (game_cam), -4096..4096
    int cam_y = 0;                  // and tilting it (up +)
    bool pad_touch = false, pad_l2_was = false;
    plat::Pad menu_by = 0;  // the in-game menu's controller: the one that opened it (0: not known, any)
    double pad_l1_at = 0;   // (L held since: a press recentres the camera, held two seconds the first-person look)
    MenuKeys menu_keys;     // the menus' presses, each controller's own
    float px = 0, py = 0;
    double pointer_active = 0;        // last time the pointer moved or touched
    int mg_cur_x = 0, mg_cur_y = 0;   // the minigame cursor the pointer last went to (game_rt.cpp's mg_pad), -1 none
    // the minigames' rubber band (mg_band): 0 idle, 1 pulling, 2 the flick, 3 done (till R2 is let go), 4 the rub re-gripping
    int band_state = 0;
    double band_t = 0, band_at = 0;                  // its own clock (the polls' dt summed: test runs keep time) and a step's start
    float band_peak = 0, band_vx = 0, band_vy = 0;   // the furthest pull and its direction (stick units, y up)
    float snow_left = 0, snow_dx = 0, snow_dy = 0;   // the snowball's A taps: the stroke still to draw (dots) and its way
    bool snow_a_was = false;
    float band_x0 = 0, band_y0 = 0;                  // where the flick starts
    std::string pad_name;                            // the controller in use (its vendor name), empty: none
};

}  // namespace session
