// The path finder on a made-up wall with a doorway (port/game/app/core/audio/acoustics.cpp):
//   clang++ -std=c++17 -O2 -I port/game/app port/game/app/core/audio/acoustics.cpp port/tools/acoustics_test.cpp -o /tmp/at && /tmp/at
// expected: a way through the doorway (bend at x 0, z within 10, length ~117 against 100 direct), none with no wall

// a wall at x = 0 (z -200..200, y 0..60) with a doorway at z -10..10 (y 0..30); camera at x -50, the
// sound at x +50, both 40 off the doorway: blocked straight, a way round through the doorway
#include "core/audio/acoustics.h"
#include <cstdio>
#include <unistd.h>
static void quad(std::vector<float> &t, float x, float z0, float z1, float y0, float y1) {
    float v[4][3] = {{x, y0, z0}, {x, y0, z1}, {x, y1, z1}, {x, y1, z0}};
    int ix[6] = {0, 1, 2, 0, 2, 3};
    for (int i : ix) for (int k = 0; k < 3; ++k) t.push_back(v[i][k]);
}
int main() {
    auto t = std::make_shared<std::vector<float>>();
    quad(*t, 0, -200, -10, 0, 60);   // the wall left of the doorway
    quad(*t, 0, 10, 200, 0, 60);     // right of it
    quad(*t, 0, -10, 10, 30, 60);    // the lintel
    acoustics::set_geometry(t);
    for (int pass = 0; pass < 2; ++pass) {   // (the second: a sound at the open end, no wall between)
        acoustics::Request r{0, {-50, 10, 40}, {50, 10, 40}};
        if (pass) { r.src[0] = -20; }
        for (int i = 0; i < 12; ++i) { acoustics::request(&r, 1); usleep(20000); }
        acoustics::Path p;
        const bool f = acoustics::path(0, p);
        std::printf("%s: found %d, bend at %.1f %.1f %.1f, length %.1f (direct %.1f), angle %.0f deg\n", pass ? "no wall between" : "through the doorway",
                    f, p.bend[0], p.bend[1], p.bend[2], p.length, pass ? 30.0f : 100.0f, p.angle * 57.3f);
    }
}
