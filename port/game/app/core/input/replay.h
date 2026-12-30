// Input recording and replay: the session's input as it
// was taken, frame by frame, with what else decides how the game takes it (a controller, the settings,
// how many play); a replay feeds it back frame-exact (--replay). The other players' part -- their controllers, joins
// and leaves, the boards' choices -- goes beside it as "acts" (core/session/team.h does them again).
#pragma once
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <set>
#include <string>
#include <utility>
#include <vector>

// ---- input recording and replay ------------------------------------------------------
extern bool g_pad_connected;   // a controller with sticks (pollController)
struct InputState { uint32_t keys; int tx, ty; bool touch; int sx = 0, sy = 0, cx = 0, cy = 0; };   // sx, sy: the left stick; cx, cy: the camera stick (cy: its tilt)
struct Recorder {
    FILE *f = nullptr;
    InputState last{0xFFFFFFFFu, -1, -1, false};
    void open();
    // What else decides how the game takes the input, as it changes (all of it at the start): a controller
    // connected (one screen, no touch -- the title's A then starts the game; a replay without it sat on the
    // title), every setting, and how many play on this Mac
    int pad_last = -1, players_last = -1;
    std::vector<int> set_last;
    void note_state(unsigned frame, int players_now);
    void note(unsigned frame, const InputState &s, int players_now);   // players_now: max(local_players(), co-op team)
    // Everyone's part: what was done before game step `frame`, `held` DS frames into the wait for it (a board up, the
    // game held). The clock keeps both; "# do frame held name values..." and, for a step waited for, "# held frame n"
    unsigned frame = 1, held = 0;
    void act(const char *name, std::initializer_list<int> v = {});
    void stepped();   // the step taken: the next one
};
extern Recorder g_rec;

extern std::set<std::string> g_cli_set;   // settings the command line set (--set): they win over a replay's
struct Replay {
    std::vector<std::pair<unsigned, InputState>> events;
    struct State { unsigned frame; int kind; std::string key; int value; };   // kind 0 a controller, 1 a setting, 2 players
    std::vector<State> states;
    size_t next = 0, next_state = 0;
    bool warned_players = false;
    InputState cur{0, 0, 0, false};
    struct Act { unsigned frame, held; char name[16]; int v[6]; };
    std::vector<Act> acts;
    std::vector<std::pair<unsigned, unsigned>> holds;   // (the steps waited for: frame, DS frames)
    size_t next_act = 0, next_hold = 0;
    bool team = false;   // everyone's part recorded ("# team"; older recordings: player 1's only)
    int pads = -1;       // the controllers connected then (pads_connected_n), -1 not a replay's
    bool same_shape = false;   // these pictures are the shape of the window it was played in
    bool shaped = false;       // player 1's view shape then (g_view_tall, g_view_part)
    uint32_t tall = 0, part = 0;
    int view = -1;       // the view past the rooms' edges then (team.cpp view_word), -1 this run's own
    // Another player's picture is a pass of the game (game_vs_view: its camera eases on, what it sees is awake), so a replay
    // does the ones live play did, drawn or not: per player, on or off and the view's shape, as they changed
    struct Pass { unsigned frame; int who; bool on; uint32_t shape; };
    std::vector<Pass> passes;
    size_t next_pass = 0;
    Pass pass_now[4] = {};
    void passes_before(unsigned frame);   // (pass_now: the ones done between the step before this one and it)
    const Act *act_due(unsigned frame, unsigned held);   // the next act due by then, nullptr none
    unsigned held_before(unsigned frame);                // how long the game was held before this step
    bool load(const std::string &path);
    // the recorded controller, settings and players as of this frame (load: the start's, before the game is up)
    void apply_states(unsigned frame);
    const InputState &at(unsigned frame);
    unsigned last_frame() const {   // (in pictures: the held ones too)
        unsigned n = events.empty() ? 0 : events.back().first;
        if (!acts.empty() && acts.back().frame > n) n = acts.back().frame;
        for (const auto &h : holds) n += h.second;
        return n;
    }
};
extern Replay g_replay;
