// Steady pacing and Dynamic resolution (pacing.h).
#include "core/app/pacing.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "core/app/options.h"
#include "core/app/session.h"
#include "core/settings/settings.h"
#include "platform/platform.h"

float g_dyn_scale = 0.0f;   // Dynamic resolution's cap on the 3D's resolution (0: none) -- set by pace, read by render3D

// Dynamic resolution (Display -> Dynamic resolution; "down to 50%"): with the rate, pace picks the 3D's
// resolution -- the highest rate whose budget the picture fits at some resolution from the Upscaling setting's down to 50%,
// at the highest such resolution, in steps of 5% (each a new size of buffers: not every picture). Its GPU time taken as
// 30% fixed and 70% by the pixels (Whomp's Fortress, full screen: 12.5 ms at 75%, 7.7 at 50%). Down at once, up after 2 s
// of room, as the rate. Not with the Temporal upscalers (a new size makes the scaler again, a pause), in split screen
// (its own scaling: core/app/split_pace.h) or where the CPU is what takes the time; co-op's shared screen (one
// picture, the parts merged) has it as one player does. SM64DS_NO_DYN_RES: off.
float upscale_setting_scale() { return resolution_scale(); }
bool dyn_res_applies() {
    static const bool off = std::getenv("SM64DS_NO_DYN_RES") != nullptr;
    return !off && g_set.dyn_res && g_set.resolution > 0 && g_set.upscaler != 2 && g_opt.split <= 0;
}

std::atomic<int> g_probe_play{0};
static int g_probe_on = 0, g_probe_skip = 0;
static std::vector<double> g_probe_ms;

void preset_probe_start() {
    if (g_set.preset != 4) settings_preset_apply(4, false);   // (measured at High; the pick is saved, not this)
    g_probe_on = 1;
    g_probe_skip = 6;   // (the first 3 s: shaders made, buffers filled)
    g_probe_ms.clear();
    g_probe_play = 0;
    std::fprintf(stderr, "sm64ds: picking a preset -- measuring a few seconds of play at High\n");
}
bool preset_probe_running() { return g_probe_on != 0; }

static void preset_pick(double high_ms) {
    static const double kRatio[] = {0.0, 0.35, 0.72, 1.0, 1.75};   // DS original, Low, Medium, High, Ultra against High
    const double budget = 0.85 * 1000.0 / 60.0, room = g_set.dyn_res ? 1.25 : 1.0;
    int q = 2;
    for (int k = 5; k >= 2; --k) {
        if (k == 5 && g_caps.rt < 2) continue;
        if (high_ms * kRatio[k - 1] <= budget * room) { q = k; break; }
    }
    static const char *const kName[] = {"", "DS original", "Low", "Medium", "High", "Ultra"};
    std::fprintf(stderr, "sm64ds: preset picked: %s (High measured %.1f ms a picture at full resolution; fits %.1f)\n",
                 kName[q], high_ms, budget * room);
    settings_preset_apply(q, true);
    g_preset_auto = q;
    if (g_settings_live) plat::set_pref_int("SM64DS.preset_auto", q);
}

void preset_probe_sample(double gpu_ms, float scale, bool now) {
    if (!g_probe_on) return;
    if (g_probe_skip > 0) { --g_probe_skip; return; }
    g_probe_ms.push_back(gpu_ms / (0.3 + 0.7 * scale * scale));   // (to the full resolution: the pacer's own model)
    if (g_probe_ms.size() < 12) return;
    std::sort(g_probe_ms.begin(), g_probe_ms.end());
    const double m = g_probe_ms[g_probe_ms.size() / 2];
    g_probe_on = 0;
    g_probe_ms.clear();
    if (now) preset_pick(m);
    else plat::tasks().post_main([m] { preset_pick(m); });   // (between pictures, as a menu change)
}

namespace pacing {

bool Pacer::eval(int cur, int &rate) {
    const double now = plat::now();
    if (now - last_eval < 0.5) return false;
    last_eval = now;
    if (gpu.size() < 8 || cpu.size() < 8) { gpu.clear(); cpu.clear(); return false; }
    auto p90 = [](std::vector<double> &v) { std::sort(v.begin(), v.end()); return v[std::min(v.size() - 1, v.size() * 9 / 10)]; };
    const size_t pictures = gpu.size();
    const double gcost = p90(gpu), ccost = p90(cpu), cost = std::max(gcost, ccost);
    {   // a preset being picked: this half second, if it was all play (no menu, cutscene, title...)
        const int play = g_probe_play.exchange(0);
        const float s = dyn_res_applies() && g_dyn_scale > 0 ? std::min(g_dyn_scale, upscale_setting_scale()) : upscale_setting_scale();
        if (play >= (int)(pictures * 9 / 10) && local_players() <= 1 && g_opt.split <= 0) preset_probe_sample(gcost, s, false);
    }
    gpu.clear(); cpu.clear();
    const int top = g_set.framerate == 3 || g_set.framerate == 5 ? 120 : 60;   // (the setting's own rate is the most)
    const int rates[4] = {120, 60, 40, 30};
    const bool dyn = dyn_res_applies();
    const float base = upscale_setting_scale(), floor_s = std::min(base, 0.5f);
    const float s_now = dyn && g_dyn_scale > 0 ? std::min(g_dyn_scale, base) : base;
    auto step = [](float s) { return std::round(s * 20.0f) / 20.0f; };   // (5% steps)
    auto gpu_at = [&](float s) { const double k = s / s_now; return gcost * (0.3 + 0.7 * k * k); };
    int fit = 30;
    float fit_s = base;
    for (int r : rates) {
        if (r > top) continue;
        const double budget = 0.85 * 1000.0 / r;
        if (ccost > budget) continue;   // (the CPU's time: no resolution helps)
        if (!dyn) { if (gcost <= budget) { fit = r; break; } continue; }
        float got = -1;
        for (float s = base; s >= floor_s - 1e-4f; s = step(s - 0.05f)) if (gpu_at(s) <= budget) { got = s; break; }
        if (got > 0) { fit = r; fit_s = got; break; }
    }
    if (fit == 30 && dyn) fit_s = base;   // (nothing fits: the slowest rate, at the setting's resolution)
    // better or worse than now: a higher rate first, then a sharper picture
    const bool worse = fit < cur || (fit == cur && fit_s < s_now - 1e-3f), better = fit > cur || (fit == cur && fit_s > s_now + 1e-3f);
    int next = cur;
    float next_s = s_now;
    if (worse) { next = fit; next_s = fit_s; room_since = 0; }   // (down at once)
    else if (better) {                                           // (up after 2 s of room: a rate a step, a resolution 5%)
        if (room_since == 0) room_since = now;
        if (now - room_since >= 2.0) {
            if (fit > cur) { next = std::min(fit, cur == 30 ? 40 : cur == 40 ? 60 : 120); next_s = next == fit ? fit_s : base; }
            else next_s = std::min(fit_s, step(s_now + 0.05f));
            room_since = 0;
        }
    } else room_since = 0;
    const float was_s = g_dyn_scale;
    g_dyn_scale = dyn ? next_s : 0.0f;
    if (next != cur || g_dyn_scale != was_s) {
        rate = next;
        static const bool tr = std::getenv("SM64DS_PACE_TRACE") != nullptr;
        if (tr) std::fprintf(stderr, "sm64ds: pace %d -> %d, 3D at %.0f%% (GPU %.1f ms, CPU %.1f ms a picture)\n", cur, next, (dyn ? next_s : base) * 100, gcost, ccost);
        return true;
    }
    return false;
}

}  // namespace pacing
