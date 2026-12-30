// Steady pacing and Dynamic resolution: from the pictures' measured cost, the rate the view is asked to draw at (120,
// 60, 40 or 30) and the 3D's resolution. Portable C++.
#pragma once

#include <atomic>
#include <vector>

extern float g_dyn_scale;      // Dynamic resolution's cap on the 3D's resolution (0: none) -- set by the pacer, read by the 3D pass
float upscale_setting_scale();   // the Resolution setting's scale (resolution_scale)
bool dyn_res_applies();          // ... Dynamic resolution applies now

// The preset picked by this computer's speed (build the auto-pick preset on first start). On the
// first start (settings_load: nothing of the presets' rows saved yet), or Debug -> Pick preset: a few seconds of play
// measured at High, the others estimated from it (their cost against High's, measured on an M3 Pro: Low 0.35, Medium
// 0.72, Ultra 1.75), and the best whose picture fits 60 a second chosen (with Dynamic resolution on, up to a quarter
// over: it draws the heavier places a little smaller) -- never DS original (a look, not a speed), Ultra only with
// ray-tracing hardware. Kept (SM64DS.preset_auto: the one picked; the Preset row's note says so while it stands).
// SM64DS_AUTO_PRESET=1 (test runs): measure from the start, the samples from SM64DS_BENCH's.
extern std::atomic<int> g_probe_play;   // pictures of the 3D in play since the last look (the 3D pass counts them)
void preset_probe_start();               // measure from now (at High), then pick
bool preset_probe_running();
// a measured picture time (ms, GPU) with the 3D at scale of the window; now: apply at once (else on the main thread, later)
void preset_probe_sample(double gpu_ms, float scale, bool now);

namespace pacing {

// Steady pacing: asked for 120 pictures a second
// and taking 17-27 ms each there (every effect on, full screen, this M3 Pro), they reached the screen 1, 2 or 3
// refreshes apart -- uneven, a judder. The picture's cost (its GPU time, or the CPU's for the game and upload if
// more) is measured as it plays; the view runs at the highest rate that cost fits with room to spare -- 120, 60, 40 or
// 30, each an even share of a 120 Hz screen -- down at once, back up after 2 s of room. The game's own time is by the
// clock either way (tick): only how often it is pictured changes, never how it looks. (SM64DS_FIXED_PACE: as before;
// SM64DS_PACE_TRACE: each change)
struct Pacer {
    std::vector<double> gpu, cpu;   // the last pictures' GPU times (ms), the main queue's, and their CPU times
    double last_eval = 0, room_since = 0;
    // every picture (twice a second it decides): true when the rate (to ask the view for: rate) or the 3D's resolution
    // (g_dyn_scale) changed; cur: the view's rate now
    bool eval(int cur, int &rate);
};

}  // namespace pacing
