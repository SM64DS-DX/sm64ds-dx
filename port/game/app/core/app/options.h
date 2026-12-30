// The command line: test runs' scripts (presses, sticks, taps, shots, replays) and the window's start
//.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/layout/layout.h"

struct Tap { int x, y, frame, frames; };
struct Press { uint32_t keys; int frame, frames; };
struct StickHold { int x, y, frame, frames; };   // also --camera X@F+D (y unused)
struct Options {
    int frames = 0;
    std::vector<Tap> taps;
    std::vector<Press> presses;
    std::vector<StickHold> sticks;   // --stick X,Y@F[+D]: the analogue stick, -4096..4096, y up
    std::vector<StickHold> cams;     // --camera X@F[+D]: the camera stick, -4096..4096
    std::vector<StickHold> psticks;  // --pstick X,Y@F[+D]: the right stick moving the minigames' pointer, -1000..1000, y up
                                     //  (and --press 0x10000: R2, touching where it is)
    Layout layout = FOCUS;
    bool swap = false;
    bool follow_3d = false;
    bool windowed = false;     // --windowed: a window whatever the Full screen setting (test runs), the setting left as saved
    int width = 1280, height = 960;
    std::string shot;
    int level = -1;                          // --level N: go to sublevel N once in play (Debug -> Go to level)
    int shot_every = 0;                      // batch: also a picture every N frames (shot_fNNNNN.png)
    float pointer_x = -1, pointer_y = -1;   // batch: draw the pointer here
    std::string replay;
    bool hires = true, filter = true, pack = true, materials = true;
    std::string wav;                         // batch: the run's audio as a WAV file
    bool audio = true, native_effects = true, reverb = true;
    int spatial = -1;                        // -1 follow the game's Sound option
    // VS with others (netlink.cpp): --vs-host [port] recruits in this game's VS lobby; --vs-join
    // ip[:port] or auto joins one (it waits for the host to start, then boots as its child)
    bool vs_host = false;
    uint16_t vs_port = 0;
    std::string vs_join;
    int vs_player = 0;                       // --vs-player N: the joining game's player number (its nickname)
    int split = 0;                           // split screen VS: the players on this Mac, one game (0 none)
};
extern Options g_opt;

void parse_args(int argc, char **argv);   // into g_opt, and any --set row into the settings (g_cli_set)
