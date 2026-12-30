// The acoustics exit race: work posted on the real acoustics queue (AppleQueue), then
// main returns at once, as a test run's end and the window's quit do. Before the fix the worker was still
// building or searching g_grid while the exit's static destructors freed it ('pointer being freed was not
// allocated' in Grid::~Grid, or a crash). Now acoustics' own exit hook stops requests and waits for it.
// No GPU, no game. Loop it; every run must exit 0 (TSan: with no report).
//
//   A=port/game/app; for san in "" -fsanitize=thread; do
//     clang++ -std=c++20 -O1 -g $san -fobjc-arc -I$A -I$A/core/audio port/tests/acoustics_exit_stress.cpp $A/core/audio/acoustics.cpp \
//       $A/platform/tasks.cpp $A/platform/apple/tasks.mm -o /tmp/acx_stress$san && \
//     ok=0; for i in $(seq 200); do /tmp/acx_stress$san >/dev/null 2>&1 && ok=$((ok+1)); done; echo "$san $ok/200"
//   done
//
// Before the fix: 117/300 clean (plain), 1/30 (TSan: Grid::~Grid on the main thread
// against Grid::build on the acoustics thread); with it 300/300 and 30/30, ASan 50/50.
#include "acoustics.h"

#include <cstdlib>
#include <memory>
#include <random>
#include <vector>

int main(int argc, char **argv) {
    const int ntris = argc > 1 ? std::atoi(argv[1]) : 20000;
    std::mt19937 rng(std::random_device{}());
    std::uniform_real_distribution<float> u(-200, 200), s(-6, 6);
    auto tris = std::make_shared<std::vector<float>>();
    tris->reserve(ntris * 9);
    for (int i = 0; i < ntris; ++i) {   // a jumble of small triangles: the grid build takes a few ms
        const float c[3] = {u(rng), u(rng) * 0.3f, u(rng)};
        for (int v = 0; v < 3; ++v)
            for (int k = 0; k < 3; ++k) tris->push_back(c[k] + s(rng));
    }
    acoustics::set_geometry(tris);
    acoustics::Request r[16];
    for (int i = 0; i < 16; ++i) r[i] = {i, {u(rng), 2, u(rng)}, {u(rng), 2, u(rng)}};
    acoustics::request(r, 16);   // posted: the worker builds the grid, then searches
    volatile int spin = std::uniform_int_distribution<int>(0, 200000)(rng);   // (exit at a random point in it)
    while (spin > 0) spin = spin - 1;
    return 0;   // the static destructors next
}
