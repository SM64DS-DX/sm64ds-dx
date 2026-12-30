// Graphics -> Cannon flight: the players' flights from a cannon, a picture at a time (flight.h)
#include "core/scene/flight.h"
#include "core/scene/hires.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace scene {

bool flight_update(FlightState &st, const HiresPresent &hp, bool on) {
    const float t = hp.hud_time, dt = t - st.last_t;
    if (!on || !hp.play) {
        st.k = 0;
        st.flash = 0;
        st.speed = 0;
        st.last_t = -1;
        st.flew = false;
        for (auto &tr : st.trail) tr.clear();
        return false;
    }
    if (dt == 0) return st.k > 0.01f || st.flash > 0 || std::any_of(std::begin(st.trail), std::end(st.trail), [](const auto &d) { return d.size() > 1; });
    const bool moved_on = st.last_t < 0 || dt < 0 || dt > 0.5f;   // (a new start: nothing to measure from)
    const float *pp = hp.players[0];
    const bool flying = (hp.cannon >> 8) & 1;
    float target = 0;
    if (!moved_on && pp[3] > 0.5f && flying) {
        float v[3];
        for (int i = 0; i < 3; ++i) v[i] = (pp[i] - st.lp[i]) / dt;
        const float s = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (s < 4000.0f) {   // (faster than that: put somewhere, not flying)
            st.speed = s;
            // (the way: eased a little, the steps of the game's 30 a second smoothed)
            const float a = st.flew ? 0.35f : 1.0f;
            for (int i = 0; i < 3; ++i) st.heading[i] += (v[i] - st.heading[i]) * a;
            const float x = std::clamp((s - 90.0f) / 210.0f, 0.0f, 1.0f);   // (a cannon shot: ~300-370 a second)
            target = x * x * (3 - 2 * x);
        }
    }
    if (!moved_on) st.k += (target - st.k) * (1.0f - std::exp(-dt / (target > st.k ? 0.12f : flying ? 0.3f : 0.15f)));
    else st.k = 0;
    if (st.k < 1e-3f) st.k = 0;
    if (flying && !st.flew) st.shot_t = t - dt * 0.5f;   // (the shot: between the last picture and this one)
    if (moved_on) st.shot_t = -1;
    const float sa = st.shot_t >= 0 ? t - st.shot_t : 1e9f;
    st.flash = sa < 0.25f ? (1.0f - sa / 0.25f) * (1.0f - sa / 0.25f) : 0.0f;
    st.flew = flying;
    for (int i = 0; i < 3; ++i) st.lp[i] = pp[i];
    st.last_t = t;
    // the paths: a point each game step while flying (a body length on at least), dropped a second on
    for (int w = 0; w < 4; ++w) {
        auto &tr = st.trail[w];
        const float *q = hp.players[w];
        if (moved_on) tr.clear();
        if (((hp.cannon >> (8 + w)) & 1) && q[3] > 0.5f) {
            const bool far = tr.empty() || std::hypot(q[0] - tr.back().p[0], std::hypot(q[1] - tr.back().p[1], q[2] - tr.back().p[2])) > 2.0f;
            if (far) tr.push_back({{q[0], q[1], q[2]}, t});
        }
        while (!tr.empty() && t - tr.front().t > kFlightTrail) tr.pop_front();
        while (tr.size() > 40) tr.pop_front();
    }
    if (static const bool tr = std::getenv("SM64DS_FLIGHT_TRACE") != nullptr; tr)
        std::fprintf(stderr, "flight %u: flying %d speed %.0f k %.2f trail %zu\n", hp.frame, flying ? 1 : 0, st.speed, st.k, st.trail[0].size());
    return st.k > 0.01f || st.flash > 0 || std::any_of(std::begin(st.trail), std::end(st.trail), [](const auto &d) { return d.size() > 1; });
}

}  // namespace scene
