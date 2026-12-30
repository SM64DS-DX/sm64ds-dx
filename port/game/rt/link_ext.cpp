// What the port adds to the multiplayer link's packets (each console's stick, camera turn, invert flags and frame-
// rate mode), and the state check every console compares each round. The link itself is port/game/link.cpp.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../link.h"
#include "runtime.h"
#include "split_view.h"   // (game_cam's settings, read-only: rt/split_view.cpp)
#include "camera.h"   // (the camera chain and the host's sticks, read-only: rt/camera.cpp)

// (declared as game_rt.cpp declares it)
int g_meter_frame_seen();
using rt::g_frames; using rt::g_stick_x; using rt::g_stick_y;   // (read-only views)
using rt::g_cam_x; using rt::g_swim_invert; using rt::g_cannon_invert; using rt::g_native;   // (camera's and split_view's, read-only here)

extern "C" uint16_t data_020a0f24;
// this console's port bytes in its packet (link.cpp's sm64ds_link_step): the inputs above, the
// frame-rate mode, and the state check of the round before
static uint32_t g_check, g_check_round, g_round;
static uint32_t state_check();
extern "C" void sm64ds_link_ext_fill(uint8_t *ext) {
    LinkExt x{};
    x.stick_x = static_cast<int16_t>(g_stick_x);
    x.stick_y = static_cast<int16_t>(g_stick_y);
    x.cam_x = static_cast<int16_t>(g_cam_x);
    x.cam_y = static_cast<int16_t>(rt::g_cam_y);
    x.flags = static_cast<uint8_t>((g_swim_invert ? 1 : 0) | (g_cannon_invert ? 2 : 0));
    x.native = static_cast<uint8_t>(g_native);
    x.check = g_check;
    x.check_round = g_check_round;
    std::memcpy(ext, &x, sizeof x);
}
// every player's check of the same round must agree -- the games stepped alike; the first that
// does not is reported (SM64DS_LINK_TRACE: every round's)
extern "C" void sm64ds_link_ext_check(uint32_t round, uint16_t bitmap, const uint8_t (*set)[kLinkSlot]) {
    static bool told_native, told_check;
    static const bool trace = std::getenv("SM64DS_LINK_TRACE") != nullptr;
    LinkExt x[4];
    for (int i = 0; i < 4; ++i) std::memcpy(&x[i], set[i] + kLinkGameSize, sizeof(LinkExt));
    int first = -1;
    for (int i = 0; i < 4; ++i) {
        if (!(bitmap >> i & 1)) continue;
        if (first < 0) { first = i; continue; }
        if (x[i].native != x[first].native && !told_native) {
            told_native = true;
            std::fprintf(stderr, "link: players %d and %d run different frame rates (%d, %d sub-steps): the games will part\n", first, i, x[first].native, x[i].native);
        }
        if (x[i].check_round == x[first].check_round && x[i].check != x[first].check && x[i].check && x[first].check && !told_check) {
            told_check = true;
            std::fprintf(stderr, "link: DESYNC at round %u: player %d %08x, player %d %08x\n", x[i].check_round, first, x[first].check, i, x[i].check);
        }
    }
    static uint16_t last_flags[4];
    bool flags_moved = false;
    for (int i = 0; i < 4; ++i) if (bitmap >> i & 1) { const uint16_t f = *reinterpret_cast<const uint16_t *>(set[i]); flags_moved |= f != last_flags[i]; last_flags[i] = f; }
    if (trace && (g_frames % 60 == 0 || flags_moved)) {   // (and whenever a player's flags change: the handshakes)
        std::fprintf(stderr, "link: round %u set %x", g_round, bitmap);
        for (int i = 0; i < 4; ++i) if (bitmap >> i & 1) std::fprintf(stderr, " | p%d keys %03x flags %04x set %02x %02x %02x chk %u:%08x", i, *reinterpret_cast<const uint16_t *>(set[i] + 6), *reinterpret_cast<const uint16_t *>(set[i]), set[i][0xf], set[i][0x10], set[i][0x11], x[i].check_round, x[i].check);
        std::fprintf(stderr, "\n");
    }
    // this round's check, sent with the next round's packet: the state as this set leaves it is
    // only known after the frame -- so the check is of the state at this step, the last round's end
    g_round = round;
    g_check = state_check();
    g_check_round = g_round;
}
// The state the check covers: the actors' random state and each player's place, speed and facing
// -- what parts first when two games step differently
extern void *gPlayers[];
extern "C" int data_0209e650;   // LevelRng (include/LevelRng.h): the actors' random state
static uint32_t state_check() {
    if (!g_meter_frame_seen()) return 0;   // in play only: each console runs its own menus and lobby
    uint32_t h = 2166136261u;
    auto mix = [&](uint32_t v) { for (int k = 0; k < 4; ++k) { h ^= (v >> (k * 8)) & 0xff; h *= 16777619u; } };
    mix(static_cast<uint32_t>(data_0209e650));
    for (int i = 0; i < 4; ++i) {
        const uint8_t *pl = static_cast<const uint8_t *>(gPlayers[i]);
        if (!pl) { mix(0); continue; }
        const int32_t *pos = reinterpret_cast<const int32_t *>(pl + 0x5c);
        for (int k = 0; k < 3; ++k) mix(static_cast<uint32_t>(pos[k]));
    }
    return h;
}
