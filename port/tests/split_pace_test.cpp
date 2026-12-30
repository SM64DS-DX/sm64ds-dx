// Split screen pacing (core/app/split_pace.h) on a virtual clock: the try, the watch, merges, part counts, a heavy
// spell, an on/off load, Sharper, a link's children. Standalone, no game or GPU:
//   c++ -std=c++20 -O1 -I port/game/app port/tests/split_pace_test.cpp port/game/app/core/app/split_pace.cpp -o /tmp/split_pace_test && /tmp/split_pace_test
// Exit 0 when every check passes. The cost model is rough on purpose (a frame takes max(CPU, GPU) rounded up to a
// 120 Hz refresh; native 30 builds the other parts every other refresh); it tests decisions, not timings.
#include "core/app/split_pace.h"
#include <cstdio>
#include <cmath>
#include <functional>
using namespace pacing;
struct Sim {
    SplitPacer p; SplitOut o; double t = 1.0; uint64_t views = 0; int sub = 0; int changes = 0, natives = 0, last_native = -2;
    int w = 3024, h = 1964; bool may = true; bool smoother = true;
    double hz = 0;                   // the display's most (0: any)
    bool views_on = true;            // the other parts' pictures built
    bool give_steps = false, stepping = true; double steps = 0;   // the game's steps (30 a second while stepping)
    int win_rate = 60, merge_rate = -99, top = 60;                 // the window's rate; what a merge handed back
    // cost model: cpu ms (heavy refresh), gpu ms at k=1 for the split frame
    std::function<double(double)> cpu = [](double) { return 8.0; }, gpu = [](double) { return 8.0; };
    void run(double secs, bool shown, int players, int parts, uint32_t place = 7, bool verbose = false) {
        const double end = t + secs;
        while (t < end) {
            SplitIn in; in.now = t; in.shown = shown; in.players = players; in.parts = parts; in.place = place; in.w = w; in.h = h;
            in.views_built = views; in.may_switch = may; in.smoother = smoother;
            in.steps = give_steps ? (int64_t)steps : -1; in.single_rate = win_rate; in.top = top;
            const bool ch = p.step(in, o);
            if (o.rate > 0) { if (!shown) merge_rate = o.rate; win_rate = o.rate; }
            if (ch) { ++changes; if (o.native != last_native) { ++natives; last_native = o.native; } if (verbose) std::printf("  t=%.2f %s: native %d k %.2f rate %d (fps %.0f vps %.0f gpu %.1f cpu %.1f)\n", t, p.last_note(), o.native, o.k, o.rate, p.last_fps(), p.last_vps(), p.last_gpu(), p.last_cpu()); }
            if (!shown) { t += 1.0 / 60; if (stepping) steps += 0.5; continue; }
            const int native = o.native < 0 ? 1 : o.native;
            const int rate = o.rate ? o.rate : 60;
            const bool heavy = native == 1 || (++sub & 1) || rate == 30;
            const double c = heavy ? cpu(t) : cpu(t) * 0.3;
            const double g1 = gpu(t), g = (heavy ? g1 : g1 * 0.5) * (0.3 + 0.7 * o.k * o.k);
            const double cost = std::max(c, g);
            double frame = std::max(1000.0 / rate, std::ceil(cost / (1000.0 / 120) - 1e-9) * (1000.0 / 120));
            if (hz > 0) frame = std::max(frame, 1000.0 / hz);
            if (heavy && views_on) views += parts - 1;
            if (stepping) steps += frame / 1000.0 * 30;
            p.cpu(rate == 30 ? c + cpu(t) * 0.3 : c); p.gpu(g);
            t += frame / 1000.0;
        }
    }
};
int fails = 0;
void check(bool ok, const char *what) { std::printf("%s %s\n", ok ? "PASS" : "FAIL", what); if (!ok) ++fails; }
int main() {
    { Sim s; s.run(3, true, 2, 2, 7, true); check(s.o.native == 1 && s.o.k == 1.0f && s.o.rate == 60, "2P fast: native 60 at 100%");
      const int c = s.changes; s.run(3, false, 2, 0); s.run(0.05, true, 2, 2); check(s.o.native == 1 && s.o.k == 1.0f, "merge and split again: kept at once");
      s.run(3, true, 2, 2); check(s.changes == c + 1, "no new try after a merge (one change: the reload)"); }
    { Sim s; s.run(3, true, 4, 2, 7, true); check(s.o.native == 1, "4 players in 2 parts at 60: native 60 (was 20 a player)"); }
    { Sim s; s.run(3, true, 4, 3, 7, true); check(s.o.native == 1, "4 players in 3 parts at 60: native 60 (was 40)"); }
    { Sim s; s.run(3, true, 3, 2, 7, true); check(s.o.native == 1, "3 players in 2 parts at 60: native 60 (was 30)"); }
    { Sim s; s.run(3, true, 4, 2); s.run(3, true, 4, 3, 7, true); check(s.o.native == 1 && s.p.probed(), "2 -> 3 parts: tried again for 3");
      s.run(3, true, 4, 2, 7, true); check(s.o.native == 1 && !s.p.probed(), "3 -> 2 parts: as found for 2, no try"); }
    { Sim s; s.gpu = [](double) { return 20.0; }; s.run(4, true, 2, 2, 7, true); check(s.o.native == 1 && s.o.k <= 0.8f && s.o.k >= 0.65f, "slow GPU: native 60, parts smaller"); }
    { Sim s; s.cpu = [](double) { return 25.0; }; s.run(6, true, 2, 2, 7, true); check(s.o.native == 0 && s.o.rate == 30, "CPU-bound: the DS's 30, window at 30");
      s.run(20, true, 2, 2, 7, false); check(s.o.native == 0, "CPU-bound: no retry of 60 while it would not fit"); }
    { Sim s; s.gpu = [](double t) { return t > 5 && t < 8 ? 30.0 : 8.0; }; s.run(22, true, 2, 2, 7, true);
      check(s.o.native == 1, "a heavy spell: down to 30, then native 60 again after the wait"); }
    { Sim s; s.gpu = [](double t) { return std::fmod(t, 6.0) < 3 ? 30.0 : 8.0; }; s.run(120, true, 2, 2, 7, false);
      std::printf("  flapping load, 120 s: %d changes, %d native switches\n", s.changes, s.natives); check(s.natives < 12, "an on/off load: few switches (the wait doubles)"); }
    { Sim s; s.run(3, true, 2, 2); s.w = 1600; s.h = 900; s.run(3, true, 2, 2, 7, true); check(s.p.probed(), "window resized: tried again"); }
    { Sim s; s.may = false; s.gpu = [](double t) { return t > 5 ? 40.0 : 8.0; }; s.run(10, true, 2, 2, 7, true); check(s.o.native == 1, "a link's children: native kept mid-play"); }
    { Sim s; s.smoother = false; s.gpu = [](double) { return 20.0; }; s.run(4, true, 2, 2, 7, true); check(s.o.native == 0 && s.o.k == 1.0f, "Sharper: full size, the DS's 30"); }
    { Sim s; s.gpu = [](double) { return 20.0; }; s.run(4, true, 2, 2); s.gpu = [](double) { return 6.0; }; s.run(16, true, 2, 2, 7, true); check(s.o.k == 1.0f, "room again: back to 100%"); }
    { Sim s; s.gpu = [](double) { return 22.0; }; s.cpu = [](double){return 10.0;}; s.run(10, true, 2, 2, 7, true); std::printf("  -> native %d k %.2f rate %d\n", s.o.native, s.o.k, s.o.rate); }
    { Sim s; s.run(0.3, true, 2, 2, 7, true); for (int i = 0; i < 20; ++i) { s.run(0.3, false, 2, 0); s.run(0.5, true, 2, 2, 7, true); } check(s.o.native == 1, "flapping merge every 0.5 s: decided all the same"); }
    // after the try: cheap pictures that are not 60 a second all the same
    { Sim s; s.give_steps = true; s.run(3, true, 2, 2); check(s.o.native == 1, "60 Hz: native 60");
      s.hz = 30; s.run(3, true, 2, 2, 7, true); check(s.o.native == 0, "the display at 30 after a good try: the DS's 30");
      const int n = s.natives; s.run(40, true, 2, 2); check(s.natives == n && s.o.native == 0, "... and no native 60 again while it draws 30 a second");
      s.hz = 0; s.run(30, true, 2, 2, 7, true); check(s.o.native == 1, "... native 60 again once it draws 60"); }
    { Sim s; s.give_steps = true; s.run(3, true, 2, 2); s.views_on = false; s.run(3, true, 2, 2, 7, true); check(s.o.native == 0, "the other parts' pictures stopped at 60 Hz: the DS's 30"); }
    { Sim s; s.hz = 30; s.run(4, true, 2, 2, 7, true); check(s.o.native == 0, "a 30 Hz display from the start: the try says the DS's 30"); }
    // a stall is not load
    { Sim s; s.give_steps = true; s.run(3, true, 2, 2); s.stepping = false; s.gpu = [](double) { return 30.0; }; s.cpu = [](double) { return 30.0; };
      s.run(4, true, 2, 2, 7, true); check(s.o.native == 1, "paused (no steps), the pictures costly: native 60 kept"); }
    { Sim s; s.give_steps = true; s.stepping = false; s.run(3, true, 2, 2, 7, true); check(s.o.native == -1, "paused through the try: not decided");
      s.stepping = true; s.run(2, true, 2, 2, 7, true); check(s.o.native == 1, "... decided once it steps"); }
    // a merge: the one picture's rate back at once
    { Sim s; s.run(1, false, 2, 0); s.cpu = [](double) { return 25.0; }; s.run(6, true, 2, 2); check(s.o.rate == 30 && s.win_rate == 30, "CPU-bound split: the window at 30");
      s.cpu = [](double) { return 8.0; }; s.run(0.1, false, 2, 0); check(s.merge_rate == 60 && s.win_rate == 60, "merge: the window's 60 from before, at once"); }
    { Sim s; s.win_rate = 40; s.run(1, false, 2, 0); s.cpu = [](double) { return 25.0; }; s.run(6, true, 2, 2); s.run(0.1, false, 2, 0); check(s.merge_rate == 40, "merge: the 40 from before (its pacer climbs from there)"); }
    { Sim s; s.run(1, false, 2, 0); s.cpu = [](double) { return 25.0; }; s.run(6, true, 2, 2); s.w = 1600; s.h = 900; s.run(6, true, 2, 2); s.run(0.1, false, 2, 0);
      check(s.merge_rate == -99 && s.win_rate == 30, "merge after a resize in the split: left as it is"); }
    { Sim s; s.top = 120; s.win_rate = 120; s.run(1, false, 2, 0); s.run(3, true, 2, 2); s.run(0.1, false, 2, 0); check(s.merge_rate == 120, "merge: 120 from before at the 120 setting"); }
    { Sim s; s.cpu = [](double) { return 25.0; }; s.run(6, true, 2, 2); s.run(0.1, false, 2, 0); check(s.merge_rate == 60, "merge, no one picture seen before: the setting's most"); }
    std::printf("%d failed\n", fails);
    return fails != 0;
}
