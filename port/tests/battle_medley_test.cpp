// The Mario medley as the app builds it, against the tool's own (port/tools/battle_medley.py --files DIR): byte for byte.
//   c++ -std=c++20 -o battle_medley_test port/tests/battle_medley_test.cpp port/game/rt/battle_medley.cpp
//   battle_medley_test sound_data.sdat DIR
// Then with the archive cut short and with bytes of it changed: it must say no or build something, never crash.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "../game/rt/battle_medley.h"
#include "../game/rt/sound_archive.h"

static std::vector<uint8_t> read(const std::string &p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
int main(int argc, char **argv) {
    if (argc < 3) return 2;
    std::vector<uint8_t> sdat = read(argv[1]), seq = read(std::string(argv[2]) + "/battle.sseq"), bank = read(std::string(argv[2]) + "/battle.sbnk");
    if (bank.size() > 0x38) std::memset(&bank[0x18], 0, 32);   // (the tool leaves the archives' numbers in the links)
    SoundArchive a;
    BattleMedley m;
    const auto t0 = std::chrono::steady_clock::now();
    const bool built = a.open_file(sdat) && battle_medley_build(a, m);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    const bool same = built && m.seq == seq && m.bank == bank;
    std::printf("built %d in %.1f ms: song %zu bytes %s, instruments %zu bytes %s, waves %d %d %d %d\n", built, ms, m.seq.size(), m.seq == seq ? "same" : "DIFFERENT",
                m.bank.size(), m.bank == bank ? "same" : "DIFFERENT", m.waves[0], m.waves[1], m.waves[2], m.waves[3]);
    int no = 0, yes = 0;
    uint32_t r = 1;
    const auto next = [&] { return r = r * 1664525u + 1013904223u; };
    for (int i = 0; i < 400; ++i) {
        std::vector<uint8_t> bad = sdat;
        if (i % 4 == 0) bad.resize(next() % bad.size());
        else for (int k = 0; k < 4000; ++k) bad[next() % (i % 4 == 1 ? 0x20000 : bad.size() / 8)] = static_cast<uint8_t>(next() >> 24);
        SoundArchive b;
        (b.open_file(bad) && battle_medley_build(b, m) ? yes : no)++;
    }
    std::printf("damaged archives: %d refused, %d built, no crash\n", no, yes);
    return same ? 0 : 1;
}
