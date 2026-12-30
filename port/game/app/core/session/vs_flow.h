// The VS and co-op boards' flow: who plays VS asked (the board), the colour page's scripted picks, an answer applied
// (players, layout, the link), the split pause's pads and pick, VS Battle's How to Play the first time, co-op's joining
// pads, split screen's probe line. Portable C++.
#pragma once

#include "core/layout/layout.h"
#include "core/scene/hires.h"
#include "core/ui/vs_board.h"
#include "platform/platform.h"

void vs_hint_buttons(plat::Pad c);   // the VS screens' hints: this controller's confirm and back buttons
int pads_connected();                // the controllers connected (SM64DS_PADS in test runs)

namespace session {

// what the flow asks of the window it runs in
struct FlowHost {
    virtual void render_wait() = 0;                 // the renderer's work handed off and done
    virtual bool have_frame() = 0;                  // a frame has been drawn
    virtual const HiresPresent &frame() = 0;        // ... the last one
    virtual void vs_exec(bool lan_host, bool lan_join) = 0;   // LAN: the game started again as the host or a joining game
    virtual void set_layout(Layout l) = 0;          // the window's layout
    virtual bool colours_due() = 0;                 // (test runs: SM64DS_VS_COLOURS_DELAY reached)
    virtual ~FlowHost() = default;
};

void vs_ask(FlowHost &host, bool batch);               // the game asked who plays VS: the board (batch: a test run's)
void vs_colours_test(FlowHost &host, bool batch);      // the colour page's scripted picks (SM64DS_VS_COLOURS)
void vs_apply(FlowHost &host, VsChoice c, bool batch); // a VS / co-op board's answer
// a choice on a board, the pads' or the keyboard's: noted in the recording (core/session/team.h), then made
void vs_board_step(int dx, int dy);
VsChoice vs_board_confirm();
VsChoice vs_board_cancel();
void vs_quit();                                        // the pause's Quit VS
void coop_join(plat::Pad p1, plat::Pad pc);            // co-op: the next player in, on controller pc (player 1 on p1)
void vs_pause_pick();                                  // the split screen's pause: the picked line
void vs_pause_pads(FlowHost &host);                    // ... the pads' presses on it
void vs_course_arrows(const Box &left, const Box &right);   // the course select's arrows, where the hall's picture has them (off: not there)
uint32_t vs_course_click(float x, float y);            // ... a click on one: the D-pad's button for it, 0 none
void vs_howto_check();                                 // VS Battle's How to Play, the first time a match begins
void coop_join_pads(FlowHost &host);                   // co-op: a pad's press joins
int split_probe(bool shown, uint32_t place, int w, int h, int rate);   // split screen's pacing, each picture (rate: the window's now): the window's rate (0: as it is)
void split_pace_cpu(double ms);                        // ... a split picture's CPU time
void split_pace_gpu(double ms);                        // ... its GPU time, when it has run (the main thread)

}  // namespace session
