// A test run: N frames of the game with the command line's and the environment's scripted input (presses, sticks, taps,
// a replay, the VS boards' and co-op's test hooks), pictures every so many frames, then the last picture, the sound and
// the memory peeks. The renderer and the window's session logic are the host's (BatchHost: on the Mac, GameRenderer).
#pragma once

#include <cstdint>
#include <string>
#include "core/ui/vs_board.h"

struct BatchHost {
    virtual bool shot(const std::string &path, int w, int h) = 0;   // the picture now, to a PNG (false: failed)
    virtual void upload() = 0;                    // the frame's scene to the renderer (no picture)
    virtual void line_step(int w, int h) = 0;     // co-op's moving split line, worked out for a w x h picture
    virtual void howto_check() = 0;               // VS Battle's How to Play, the first time a match begins
    virtual void pause_pick() = 0;                // the split screen's pause: the picked line
    virtual void colours_due() = 0;               // the colour page's scripted picks due (SM64DS_VS_COLOURS_DELAY)
    virtual void vs_apply(VsChoice c) = 0;        // a VS / co-op board's answer
    virtual void vs_colours_test() = 0;           // the colour page's scripted picks (SM64DS_VS_COLOURS)
    virtual bool pointer(int rx, int ry, bool touch, bool a, uint32_t dpad, int *x, int *y) = 0;   // the minigames' pointer
    virtual void vs_ask() = 0;                    // the game asked who plays VS: the board
    virtual void render_wait() = 0;               // the renderer's work handed off and done
    // the controllers' poll, as the window's each refresh (SM64DS_TEST_PADS: scripted ones): player 1's slot's buttons
    // and sticks, the co-op players' to their players, joins, the menus a player owns -- false: no controllers polled
    virtual bool pad_poll(uint32_t &keys, int &sx, int &sy, int &cx, int &cy) { (void)keys; (void)sx; (void)sy; (void)cx; (void)cy; return false; }
    virtual ~BatchHost() = default;
};
int run_batch(BatchHost &host);   // g_opt.frames frames; the process's exit code
