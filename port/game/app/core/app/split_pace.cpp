// Split screen's pacing (split_pace.h). Portable C++.
#include "core/app/split_pace.h"

#include <algorithm>
#include <cmath>

namespace pacing {

namespace {
constexpr float kLevels[3] = {1.0f, 0.8f, 0.65f};   // the try's sizes
constexpr double kB60 = 0.85 * 1000.0 / 60, kB30 = 0.85 * 1000.0 / 30;   // a picture's budget at 60 and 30, with room to spare
float step5(float k) { return std::round(k * 20.0f) / 20.0f; }
double p90(std::vector<double> &v) { std::sort(v.begin(), v.end()); return v[std::min(v.size() - 1, v.size() * 9 / 10)]; }
}  // namespace

bool SplitPacer::step(const SplitIn &in, SplitOut &out) {
    // a new window size or setting: what was found is for another picture
    if (in.w != win_w_ || in.h != win_h_ || in.smoother != smoother_ || in.want60 != want60_ || in.top != top_) {
        mem_.clear();
        key_ = ~0ull;
        win_w_ = in.w; win_h_ = in.h; smoother_ = in.smoother; want60_ = in.want60; top_ = in.top;
        if (in_split_) single_rate_ = -1;   // (the one picture's rate from before: for another picture now)
        in_split_ = false;
    }
    const bool split = in.shown && in.parts >= 2 && in.players >= 2;
    if (!split) {   // (out of the parts: kept for when they come back)
        out = SplitOut{};
        if (in_split_) {   // a merge: the one picture's rate from before (its pacer checks it within half a second: down at once)
            mem_[key_] = cur_;
            out.rate = single_rate_ > 0 ? std::min(single_rate_, in.top) : single_rate_ == 0 ? in.top : 0;
            single_rate_ = 0;
        } else if (in.single_rate > 0) single_rate_ = in.single_rate;
        in_split_ = watching_ = false;
        return false;
    }
    bool changed = false;
    if (const uint64_t key = key_of(in); !in_split_ || key != key_) {
        if (in_split_) mem_[key_] = cur_;
        key_ = key;
        in_split_ = true;
        enter(in);
        changed = true;
    }
    changed |= cur_.native < 0 ? probe(in) : watch(in);
    out.native = cur_.native;
    out.k = cur_.k;
    out.rate = cur_.native < 0 ? 60 : cur_.rate;
    return changed;
}

void SplitPacer::enter(const SplitIn &in) {
    probed_ = false;
    const auto it = mem_.find(key_);
    if (it != mem_.end() && it->second.native >= 0) {   // found before: as it was (its buffers made again first)
        cur_ = it->second;
        watching_ = true;
        over_ = 0;
        settle(in.now, 0.5);
        note_ = "as found before here";
        return;
    }
    cur_ = it != mem_.end() ? it->second : Mem{};   // (a try cut short by a merge goes on from where it was)
    cur_.native = -1;
    cur_.rate = 60;
    watching_ = false;
    t0_ = 0;
    note_ = "trying native 60";
}

// The try (as before, but for the divisor: the other PARTS' pictures -- 4 players in 2 parts build one other picture a
// refresh, not three): the first half second skipped (the match's loading, a new size's buffers; 0.3 s at a new size
// or after a merge), then 0.4 s counted. A merge part-way keeps what was counted (co-op's parts may merge and split
// again within a try: it had started over every time, never deciding)
bool SplitPacer::probe(const SplitIn &in) {
    const double now = in.now;
    if (!want60_) {   // (the DS's 30 chosen: nothing to try; the window's rate and the size still watched)
        cur_.native = 0; cur_.k = 1.0f; cur_.rate = 60;
        watching_ = true; over_ = 0; settle(now);
        note_ = "the DS's 30, as set";
        return true;
    }
    if (t0_ == 0) {
        t0_ = now; count_t_ = 0;
        seg_settle_ = cur_.plevel == 0 && cur_.pseg++ == 0 ? 0.5 : 0.3;
        cur_.k = kLevels[cur_.plevel];
        return false;
    }
    if (now - t0_ < seg_settle_) return false;
    const bool gap = count_t_ != 0 && now - count_t_ > kGap;   // (a hitch -- a load, the window hidden: not counted)
    if (count_t_ == 0 || gap) { count_t_ = now; views0_ = in.views_built; steps0_ = in.steps; return false; }
    cur_.pdt += now - count_t_;
    ++cur_.pframes;
    cur_.pviews += in.views_built - views0_;
    if (in.steps >= 0) cur_.psteps += in.steps - steps0_;
    count_t_ = now; views0_ = in.views_built; steps0_ = in.steps;
    if (cur_.pdt < 0.4) return false;
    fps_ = cur_.pframes / cur_.pdt;
    vps_ = (double)cur_.pviews / cur_.pdt / std::max(1, in.parts - 1);
    const bool stalled = in.steps >= 0 && cur_.psteps / cur_.pdt < kStepsPlay && fps_ >= kFpsStall;
    cur_.pdt = 0; cur_.pframes = 0; cur_.pviews = 0; cur_.psteps = 0;
    if (stalled) { note_ = "a stall: counted again"; return false; }   // (the game not stepping: a pause, a page -- says nothing of this computer)
    if (fps_ >= in.need && vps_ >= in.need) {
        cur_.native = 1; cur_.rate = 60;
        note_ = "60 kept";
    } else if (cur_.plevel < 2 && smoother_) {
        cur_.k = kLevels[++cur_.plevel];
        t0_ = 0;
        return true;
    } else {
        cur_.native = 0; cur_.k = 1.0f; cur_.rate = 30;
        cur_.retry_at = now + cur_.retry_wait;
        cur_.retry_wait = std::min(cur_.retry_wait * 2, kRetryMax);
        note_ = "back to 30, this computer";
    }
    cur_.plevel = 0;
    watching_ = true; over_ = 0; settle(now);
    probed_ = true;
    return true;
}

bool SplitPacer::watch(const SplitIn &in) {
    const double now = in.now;
    watching_ = true;
    if (now < ignore_until_) { gpu_.clear(); cpu_.clear(); wt0_ = 0; return false; }
    // the half second's counts as well as its times (after the try, too: a window drawn at 30 by the display or the
    // system, other parts' pictures not built -- cheap pictures that are not 60 a second all the same)
    if (wt0_ == 0) { wt0_ = wlast_ = now; wframes_ = 0; wgap_ = 0; wviews0_ = in.views_built; wsteps0_ = in.steps; return false; }
    wgap_ = std::max(wgap_, now - wlast_);
    wlast_ = now;
    ++wframes_;
    if (now - wt0_ < 0.5) return false;
    const double dt = now - wt0_;
    const double fps = wframes_ / dt, vps = (double)(in.views_built - wviews0_) / dt / std::max(1, in.parts - 1);
    const double sps = in.steps >= 0 ? (double)(in.steps - wsteps0_) / dt : 30.0;
    const bool stall = wgap_ > kGap || (sps < kStepsPlay && fps >= kFpsStall);
    wt0_ = wlast_ = now; wframes_ = 0; wgap_ = 0; wviews0_ = in.views_built; wsteps0_ = in.steps;
    if (stall) { gpu_.clear(); cpu_.clear(); room_since_ = 0; return false; }   // (a stall, not load: a pause, a page, a load, a hitch)
    fps_ = fps; vps_ = vps;
    if (gpu_.size() < 8 || cpu_.size() < 8) { gpu_.clear(); cpu_.clear(); return false; }
    const double g = p90(gpu_), c = p90(cpu_);
    gpu_.clear(); cpu_.clear();
    last_gpu_ = g; last_cpu_ = c;
    const bool full = fps >= in.need && vps >= in.need;   // (60 pictures a second, the window's and each other part's)
    const float floor_k = smoother_ ? kFloor : 1.0f;
    auto gpu_at = [&](float k) { const double r = k / cur_.k; return g * (0.3 + 0.7 * r * r); };   // (the one-picture pacer's model)
    auto fit_k = [&](double budget) -> float {
        for (float k = 1.0f; k >= floor_k - 1e-4f; k = step5(k - 0.05f)) if (gpu_at(k) <= budget) return k;
        return -1.0f;
    };
    auto changed = [&](const char *why, double t = 0.35) { note_ = why; probed_ = false; settle(now, t); return true; };
    if (cur_.native == 1) {
        const float kf = c <= kB60 ? fit_k(kB60) : -1.0f;
        if (kf < 0 || !full) {   // (the CPU's time over, the GPU's even at the smallest size, or short of 60 pictures a
                                 //  second whatever the times: twice running, the DS's 30)
            if (!in.may_switch) { if (kf < 0 && cur_.k > floor_k + 1e-3f && c <= kB60) { cur_.k = floor_k; return changed("smallest size"); } return false; }
            if (++over_ < 2) return false;
            over_ = 0;
            cur_.native = 0; cur_.k = 1.0f; cur_.rate = 30;
            cur_.retry_at = now + cur_.retry_wait;
            cur_.retry_wait = std::min(cur_.retry_wait * 2, kRetryMax);
            return changed(c > kB60 ? "back to 30 (the CPU's time)" : kf < 0 ? "back to 30 (the GPU's time at the smallest size)"
                                    : fps < in.need ? "back to 30 (short of 60 pictures a second)" : "back to 30 (the other parts' pictures short)", 0.5);
        }
        over_ = 0;
        if (kf < cur_.k - 1e-3f) { room_since_ = 0; cur_.k = kf; return changed("smaller"); }   // (down at once)
        if (kf > cur_.k + 1e-3f) {                                                             // (up after 2 s of room, 5%)
            if (room_since_ == 0) room_since_ = now;
            if (now - room_since_ >= 2.0) { cur_.k = std::min(kf, step5(cur_.k + 0.05f)); return changed("larger"); }
            return false;
        }
        room_since_ = 0;
        return false;
    }
    // the DS's 30: the window at 60 if a picture fits a 60th (its 30 pictures each shown twice), else 30 -- a sharper
    // picture at 30 before a smaller one at 60 (no more pictures either way); smaller only when 30 does not fit
    int rate = 30;
    float k = 1.0f;
    if (c <= kB60 && gpu_at(1.0f) <= kB60) rate = 60;
    else if (c <= kB30 && gpu_at(1.0f) > kB30) { const float kf = fit_k(kB30); k = kf > 0 ? kf : floor_k; }
    const bool worse = rate < cur_.rate || (rate == cur_.rate && k < cur_.k - 1e-3f);
    const bool better = rate > cur_.rate || (rate == cur_.rate && k > cur_.k + 1e-3f);
    if (worse) { room_since_ = 0; cur_.rate = rate; cur_.k = k; return changed(rate == 30 ? "the window at 30" : "smaller"); }
    if (better) {
        if (room_since_ == 0) room_since_ = now;
        if (now - room_since_ < 2.0) return false;
        if (cur_.k < 1.0f - 1e-3f) { cur_.k = std::min(k, step5(cur_.k + 0.05f)); return changed("larger"); }
        cur_.rate = rate;
        return changed("the window at 60");
    }
    // as good as the DS's 30 gets: native 60 again, if a picture would fit a 60th (its cost now is about native 60's
    // busier refreshes: every other one builds the others' pictures) and the window draws 60 a second now (not held
    // to 30 by the display or the system) -- after the wait (doubled each time it failed)
    const float k60 = c <= kB60 ? fit_k(kB60) : -1.0f;
    if (in.may_switch && want60_ && cur_.rate == 60 && fps >= in.need && k60 > 0 && now >= cur_.retry_at) {
        if (room_since_ == 0) room_since_ = now;
        if (now - room_since_ < 2.0) return false;
        cur_.native = 1; cur_.k = k60; cur_.rate = 60; over_ = 0;
        return changed("native 60 again", 0.5);
    }
    room_since_ = 0;
    return false;
}

}  // namespace pacing
