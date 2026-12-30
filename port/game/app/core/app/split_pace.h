// Split screen's pacing (co-op and VS as one game): whether the game steps at native 60 or the DS's 30 while the
// screen is split, the size the parts are drawn at, and the rate the window draws at. Portable C++, no game state:
// the renderer hands it each picture's times, the session its place and layout (core/session/vs_flow's split_probe).
//
// Before (the castle lobby choppy in 2-player co-op on an M3 Pro): a two-second try when the
// screen split, forgotten each time it merged -- co-op's parts merge and split as the players move, so every split
// tried native 60 at full size again; the window kept whatever rate the one-picture pacer had left it at (a 40 there
// failed the try at once); the try divided the other pictures by the players, not by the parts drawn (3-4 players in
// fewer parts always fell short); and nothing watched the cost after the try.
//
// Now: each place (sublevel), player count and part count keeps what it found while the window keeps its size, so a
// merge and a split again pick up where they were. A part count not seen yet is tried as before (the first half
// second skipped, then 0.4 s of pictures counted: about 60 a second, 54 or more, both the window's and each other
// part's, at 100%, then 80% and 65% of the size -- Display -> Split screen: Smoother; Sharper keeps the size -- else
// the DS's 30). After that the picture's cost (its CPU and GPU times, the 90th percentile of each half second) is
// watched as the one-picture pacer does: at 60, the parts drawn smaller at once when the GPU's time is over (5% steps,
// to 65%), the DS's 30 when that is not enough or the CPU's time is over; at 30, the window at 60 or 30 by what fits
// (never 40: the DS's 30 pictures would come unevenly), smaller parts only if 30 does not fit either. Back up after
// 2 s of room: a size 5% at a time, the window's 60, then native 60 again -- that last one only after a wait that
// doubles each time native 60 failed here (5 s, 10, 20, ... a minute), so a place on the edge does not flip back and
// forth. The watch counts as well as times: native 60 needs 60 pictures a second, the
// window's and each other part's, whatever the times say (a display held at 30, other parts' pictures not built), and
// is tried again only while the window draws 60; a stall -- the game not stepping while pictures come (a pause, a
// page), or a quarter second's gap (a load, a hitch) -- decides nothing, in the try or after. On a merge the window
// goes back to the one picture's rate from before the split (not the split's 30: the one-picture pacer climbs a
// step each 2 s), unless the window's size or a setting changed in between. The game's own pace is its clock's
// either way (session::Clock): only how often it is pictured changes.
#pragma once

#include <cstdint>
#include <map>
#include <vector>

namespace pacing {

struct SplitIn {
    double now = 0;              // seconds
    bool shown = false;          // the parts are drawn (play): the rest of the time (menus, co-op's shared screen) nothing applies
    int players = 0;             // players on this machine
    int parts = 0;               // parts drawn (co-op: groups; VS: players)
    bool want60 = true;          // the frame-rate setting asks for 60 or more (else the DS's 30, as chosen)
    bool smoother = true;        // Display -> Split screen: Smoother (the parts may be drawn smaller)
    bool may_switch = true;      // native 60 may change mid-play (one game on this machine; a link's children step as told)
    uint32_t place = 0;          // the sublevel
    int w = 0, h = 0;            // the window's drawable
    uint64_t views_built = 0;    // the other parts' pictures built so far (a running count)
    int64_t steps = -1;          // the game's steps so far (DS frames, about 30 a second in play; -1 not known): a stall is
                                 //  not load -- a pause or a page (no steps while pictures come) decides nothing
    int single_rate = 0;         // the window's rate now (out of the parts: the one-picture pacer's)
    int top = 60;                // the frame-rate setting's most (120 or 60)
    double need = 54.0;          // pictures a second that keep 60 (SM64DS_SPLIT_NATIVE_NEED: testing)
};

struct SplitOut {
    int native = -1;   // -1 not decided (the game steps as the setting asks), 0 the DS's 30, 1 native 60
    float k = 1.0f;    // the parts' size, of what they would be (1 as made)
    int rate = 0;      // the rate the window should draw at (0: as it is -- the one-picture pacer's). On a merge, once:
                       //  the one picture's rate from before the split (the setting's most if none was seen), so it
                       //  does not climb back from the split's 30 a step every 2 s; none after a resize or a setting
                       //  changed in between (what was before is for another picture)
};

class SplitPacer {
public:
    void gpu(double ms) { if (watching_) gpu_.push_back(ms); }   // a split picture's GPU time, when it has run
    void cpu(double ms) { if (watching_) cpu_.push_back(ms); }   // ... its CPU time (the game's steps, the upload, the encode)
    // each split picture (and each other one: shown false): what to do now. Returns true when it changed (out written either way)
    bool step(const SplitIn &in, SplitOut &out);
    const char *last_note() const { return note_; }   // why the last change (for the log)
    double last_fps() const { return fps_; }          // the last counts (pictures a second: the window's, each other part's)
    double last_vps() const { return vps_; }
    double last_gpu() const { return last_gpu_; }     // the watch's last half second (90th percentile, ms)
    double last_cpu() const { return last_cpu_; }
    bool probed() const { return probed_; }           // the last change was the try's verdict

    static constexpr float kFloor = 0.65f;   // the smallest share (Smoother)
    static constexpr double kRetryFirst = 5.0, kRetryMax = 60.0;
    static constexpr double kGap = 0.25;        // a gap between pictures this long: a stall (a load, a hitch), not counted
    static constexpr double kStepsPlay = 15.0;  // game steps a second below which, pictures still coming (kFpsStall),
    static constexpr double kFpsStall = 20.0;   //  the game is not playing (a pause, a page): nothing decided

private:
    struct Mem {
        int native = -1; float k = 1.0f; int rate = 60; double retry_wait = kRetryFirst; double retry_at = 0;
        int plevel = 0, pframes = 0, pseg = 0; double pdt = 0; uint64_t pviews = 0; int64_t psteps = 0;   // (a try under way: its size and what it has counted)
    };
    static uint64_t key_of(const SplitIn &in) { return (uint64_t)in.place << 16 | (uint64_t)(in.players & 0xFF) << 8 | (uint64_t)(in.parts & 0xFF); }
    void enter(const SplitIn &in);           // a new key: what it found before, or a try
    void settle(double now, double t = 0.35) { gpu_.clear(); cpu_.clear(); ignore_until_ = now + t; wt0_ = 0; room_since_ = 0; }
    bool probe(const SplitIn &in);           // the try (counts)
    bool watch(const SplitIn &in);           // the cost after it (times)

    std::map<uint64_t, Mem> mem_;
    uint64_t key_ = ~0ull;
    bool in_split_ = false, watching_ = false;
    int win_w_ = 0, win_h_ = 0;
    bool smoother_ = true, want60_ = true;
    int top_ = 60;
    int single_rate_ = 0;   // the one picture's rate, last seen out of the parts (-1: a resize or setting since -- none)
    Mem cur_;
    // the try
    double t0_ = 0, seg_settle_ = 0, count_t_ = 0;
    uint64_t views0_ = 0;
    int64_t steps0_ = 0;
    // the watch
    std::vector<double> gpu_, cpu_;
    double ignore_until_ = 0, room_since_ = 0;
    double wt0_ = 0, wlast_ = 0, wgap_ = 0;   // the watch's half second: its start, the last picture, the longest gap
    int wframes_ = 0;
    uint64_t wviews0_ = 0;
    int64_t wsteps0_ = 0;
    int over_ = 0;
    const char *note_ = "";
    double fps_ = 0, vps_ = 0, last_gpu_ = 0, last_cpu_ = 0;
    bool probed_ = false;
};

}  // namespace pacing
