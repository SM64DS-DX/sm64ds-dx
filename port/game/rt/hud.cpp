// The HUD's sprites for the host: which of the frame's OAM entries the HUD drew and in which group, so the widescreen
// host can move them apart from the rest; and VS with no radio (sm64ds_no_radio_step, game_vs_hold).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ntr/ppu.h"
#include "runtime.h"
#include "hud.h"

extern "C" uint8_t gLocalPlayerId;   // (as game_rt.cpp declares it)
using rt::g_frames; using rt::g_live_frames;   // core's clocks (read-only)
// dMeter_c::Render brackets its drawing with these (hostfix_manual.json): the
// main OAM staging slots it fills are the HUD's, for a widescreen host to move
// the side counters out (ntr::ppu_hud_oam, TileRefs::zone)
extern "C" uint32_t data_0209e674[], data_0209ea74[];   // the two OAM staging buffers, 256 x 8 bytes (OAM.cpp, ntr::OAM_N)
static uint32_t g_hud_before[2][256];
static uint64_t g_hud_slots[2][2];   // per staging buffer: the slots the HUD wrote when it last drew
// the sprites the HUD drew (attributes 0-2), this draw [g_hud_gen] and the four before -- co-op split screen draws one
// HUD per part, each its own draw, so two only covered two parts: a third part's picture on the pause's first frame
// (the game's OAM still that part's) had its lives head, in that player's colour, left at its 4:3 place while the
// shared x4 went out to the wide edge
static constexpr int kHudGens = 5;
static uint64_t g_hud_keys[kHudGens][256];
static int g_hud_nkeys[kHudGens], g_hud_gen;
static uint32_t g_hud_frame;         // the frame it last drew in (g_live_frames: the game draws at 30 fps)
// the HUD's groups (the 2D effects' "hud" targets, app core/scene/fx2d.h): 1 the star counter, 2 the POWER meter, 3 the
// coin counter, 4 the lives counter -- the sprites each drew in the latest draws (dMeter_c::RenderStarCount /
// RenderHealthMeter / RenderCoinCount / RenderLifeCount bracketed by sm64ds_hud_group,
// hostfix_manual.json), found in the OAM shown by content as the HUD's are (hud_oam_for_ppu: g_hud_group_oam)
static uint32_t g_grp_before[2][256];
static uint64_t g_grp_keys[5][kHudGroups][kHudGroupKeys];   // (bit 63: drawn into the sub buffer, OAM::Render(true, ...))
static int g_grp_nkeys[5][kHudGroups], g_grp_cur;
static int g_grp_count[5][kHudGroups];               // the count each draw showed (the coins' and lives' counters: 3, 4)
static int g_hud_count[kHudGroups] = {-1, -1, -1, -1};   // ... the one the shown OAM is from (hud_oam_for_ppu)
static uint64_t g_hud_group_oam[kHudGroups][2][2];   // [group][engine A, B][entries 0-63, 64-127]
static uint32_t g_meter_frame;       // ... and the course HUD (dMeter_c, begin 2) in particular: in play
// VS with no radio. Link mode 3 (func_0203e20c) is the VS host gathering download-play children:
// it picks a channel and starts a multiboot parent through WM, which the port never answers -- the
// lobby waited for opponents forever, its host never seated, "Touch to start" doing nothing. Here
// the host is up at once with no children (step 3: one player, the parent's bits 0x9000 up) and,
// asked to stop (func_02030a38's data_020a0f40 -- the play-alone path) or to close recruiting
// (data_020a0f70), winds down as the ROM's steps 6..8 do, link mode back to 0. The game's own
// per-frame input copy after the switch still runs. SM64DS_RADIO=1: the ROM's steps (debugging).
extern "C" {
extern uint8_t data_020a0f04, data_020a0f08, data_020a0f0c;
extern uint16_t data_020a0f1c;
extern void *data_020a0f3c, *data_020a0f7c;
extern int32_t data_020a0f40, data_020a0f50, data_020a0f70;
extern uint8_t data_020a0f9d[4];
extern uint8_t data_020a1112[];
extern uint16_t data_020a0fbe[4][3];
}
extern "C" int sm64ds_link_lobby(int open);        // port/game/link.cpp: seat the children who joined
extern "C" void sm64ds_link_ask(void);
static bool g_vs_ask_armed;   // the title menu program has run since the VS lobby last asked
// the host app's VS colour page is up (game_vs_hold): a full lobby -- the DS starts by itself at four --
// waits for it to be done
static bool g_vs_hold;
EXPORT("game_vs_hold") void game_vs_hold(uint32_t on) { g_vs_hold = on != 0; }
extern "C" void sm64ds_link_boot_children(void);
extern "C" int sm64ds_no_radio_step(void) {
    static const bool radio = std::getenv("SM64DS_RADIO") != nullptr;
    if (radio) return 0;
    static const bool trace = std::getenv("SM64DS_RADIO_TRACE") != nullptr;
    const int32_t was = data_020a0f50;
    switch (data_020a0f50) {
    case 0:   // (the ROM: work, a channel; then the parent started)
        // come from the title: the host app asks who is playing (its VS choice board) -- once a visit
        if (g_vs_ask_armed) { g_vs_ask_armed = false; sm64ds_link_ask(); }
        data_020a0f3c = data_020a0f7c = nullptr;
        data_020a0f0c = 0;
        data_020a0f70 = 0;
        data_020a0f1c &= 0xFFFB;
        data_020a0f50 = 3;
        [[fallthrough]];
    case 3:   // gathering: the children who joined the host app's lobby (port/game/link.cpp), if any
        data_020a0f1c |= 0x9000;
        data_020a0f08 = static_cast<uint8_t>(sm64ds_link_lobby(data_020a0f40 == 0));
        if (data_020a0f40 != 0) { sm64ds_link_lobby(0); data_020a0f50 = 6; }
        else if (data_020a0f70 != 0 && !g_vs_hold) {   // recruiting closed: the seated children boot (the ROM's steps 4, 5)
            if (data_020a0f08 > 1) sm64ds_link_boot_children();
            data_020a0f50 = 6;
        }
        break;
    default:  // 6..8: the parent ended, link mode 0
        data_020a0f1c &= 0x6FFF;
        data_020a0f70 = 0;
        data_020a0f50 = 0;
        data_020a0f04 = 0;
        if (data_020a0f40 != 0) {
            data_020a0f40 = 0;
            data_020a0f08 = 0;
            for (int i = 0; i < 3; ++i) { data_020a0f9d[i] = 0; data_020a0fbe[i][0] = data_020a0fbe[i][1] = data_020a0fbe[i][2] = 0; }
            std::memset(data_020a1112, 0, 3 * 0x16);
        }
        break;
    }
    if (trace && was != data_020a0f50) std::fprintf(stderr, "radio: no-radio host step %d -> %d (stop %d, close %d, mode %u)\n", (int)was, (int)data_020a0f50, (int)data_020a0f40, (int)data_020a0f70, data_020a0f04);
    return 1;
}

extern "C" void sm64ds_hud_mark(int begin) {
    uint32_t *buf[2] = {data_0209e674, data_0209ea74};   // OAM::Render(false, ...) / (true, ...)
    if (begin) {
        for (int b = 0; b < 2; ++b) std::memcpy(g_hud_before[b], buf[b], sizeof g_hud_before[b]);
        if (g_hud_frame != g_live_frames) {   // the first HUD draw this frame
            std::memset(g_hud_slots, 0, sizeof g_hud_slots);
            g_hud_gen = (g_hud_gen + 1) % kHudGens;
            g_hud_nkeys[g_hud_gen] = 0;
            for (int k = 0; k < kHudGroups; ++k) g_grp_nkeys[g_hud_gen][k] = 0;
        }
        g_hud_frame = g_live_frames;
        if (begin & 2) g_meter_frame = g_live_frames;
        return;
    }
    for (int b = 0; b < 2; ++b)
        for (int i = 0; i < 128; ++i)
            if (buf[b][i * 2] != g_hud_before[b][i * 2] || buf[b][i * 2 + 1] != g_hud_before[b][i * 2 + 1]) {
                g_hud_slots[b][i >> 6] |= 1ull << (i & 63);
                if (g_hud_nkeys[g_hud_gen] < 256)
                    g_hud_keys[g_hud_gen][g_hud_nkeys[g_hud_gen]++] = buf[b][i * 2] | uint64_t(buf[b][i * 2 + 1] & 0xFFFF) << 32;
            }
}
// ... and within it, one of its groups (1 the star counter, 2 the POWER meter; 0 its end): the sprites it drew
extern "C" void sm64ds_hud_group(int group) {
    uint32_t *buf[2] = {data_0209e674, data_0209ea74};
    if (group > 0) {
        for (int b = 0; b < 2; ++b) std::memcpy(g_grp_before[b], buf[b], sizeof g_grp_before[b]);
        g_grp_cur = group;
        if (group == 3 || group == 4) {   // (the count it shows: the 2D effects' coin pop and 1-up flash)
            extern short gNumCoins[];
            extern int8_t gNumLives;
            g_grp_count[g_hud_gen][group - 1] = group == 3 ? gNumCoins[gLocalPlayerId] : static_cast<uint8_t>(gNumLives);
        }
        return;
    }
    const int k = g_grp_cur - 1;
    g_grp_cur = 0;
    if (k < 0 || k >= kHudGroups) return;
    int &n = g_grp_nkeys[g_hud_gen][k];
    for (int b = 0; b < 2; ++b)
        for (int i = 0; i < 128; ++i)
            if ((buf[b][i * 2] != g_grp_before[b][i * 2] || buf[b][i * 2 + 1] != g_grp_before[b][i * 2 + 1]) && n < kHudGroupKeys)
                g_grp_keys[g_hud_gen][k][n++] = buf[b][i * 2] | uint64_t(buf[b][i * 2 + 1] & 0xFFFF) << 32 | uint64_t(b) << 63;
}
// Before the PPU draws: an OAM entry is the HUD's when it is a sprite the HUD drew --
// the same attributes -- in its latest draws (OAM::Load sends each
// buffer to one engine, swapping with the screens, so no guess at which). By content,
// not slot: while a message shows, the counters move to the other screen and the
// sprites before them come and go, so their slots shift between draws and the OAM
// shown can be a draw behind -- matching slots made them jump between the wide edges
// and their 4:3 places.
static void hud_oam_for_ppu() {
    std::memset(ntr::ppu_hud_oam, 0, sizeof ntr::ppu_hud_oam);
    std::memset(g_hud_group_oam, 0, sizeof g_hud_group_oam);
    if (g_live_frames - g_hud_frame > 3) return;   // no HUD lately (menus, scenes without one)
    uint64_t any_grp[kHudGroups][2][2] = {};
    for (int e = 0; e < 2; ++e) {
        const uint32_t *oam = reinterpret_cast<const uint32_t *>(static_cast<uintptr_t>(e ? 0x07000400u : 0x07000000u));
        for (int i = 0; i < 128; ++i) {
            if ((oam[i * 2] & 0x0300) == 0x0200) continue;   // hidden
            const uint64_t key = oam[i * 2] | uint64_t(oam[i * 2 + 1] & 0xFFFF) << 32;
            bool hud = false;
            for (int g = 0; g < kHudGens && !hud; ++g)
                for (int k = 0; k < g_hud_nkeys[g] && !hud; ++k) hud = g_hud_keys[g][k] == key;
            if (hud) ntr::ppu_hud_oam[e][i >> 6] |= 1ull << (i & 63);
            if (hud)   // (its group: the star counter, the POWER meter -- drawn into this engine's buffer, below)
                for (int k = 0; k < kHudGroups; ++k) {
                    bool in = false;
                    for (int g = 0; g < kHudGens && !in; ++g)
                        for (int j = 0; j < g_grp_nkeys[g][k] && !in; ++j) in = (g_grp_keys[g][k][j] & ~(1ull << 63)) == key;
                    if (in) any_grp[k][e][i >> 6] |= 1ull << (i & 63);
                    bool own = false;
                    for (int g = 0; g < kHudGens && !own; ++g)
                        for (int j = 0; j < g_grp_nkeys[g][k] && !own; ++j) own = g_grp_keys[g][k][j] == (key | uint64_t(e) << 63);
                    if (own) g_hud_group_oam[k][e][i >> 6] |= 1ull << (i & 63);
                }
        }
    }
    // a group's sprites are those on the engine its buffer went to (main A, sub B: the coin counter's x and the star
    // counter's are the same sprite on the two screens); none there, wherever they are found (a buffer sent elsewhere)
    for (int k = 0; k < kHudGroups; ++k)
        if (!(g_hud_group_oam[k][0][0] | g_hud_group_oam[k][0][1] | g_hud_group_oam[k][1][0] | g_hud_group_oam[k][1][1]))
            std::memcpy(g_hud_group_oam[k], any_grp[k], sizeof g_hud_group_oam[k]);
    // the counts the counters on screen show: those of the newest draw whose sprites are all in the OAM shown (the OAM
    // can be a draw behind the game's count -- a flash on the count's own step began a picture before its digits)
    for (int k = 2; k < kHudGroups; ++k) {
        for (int a = 0; a < kHudGens; ++a) {
            const int g = (g_hud_gen - a + kHudGens) % kHudGens;
            if (g_grp_nkeys[g][k] <= 0) continue;
            bool all = true;
            for (int j = 0; j < g_grp_nkeys[g][k] && all; ++j) {
                const uint64_t key = g_grp_keys[g][k][j] & ~(1ull << 63);
                bool found = false;
                for (int e = 0; e < 2 && !found; ++e) {
                    const uint32_t *oam = reinterpret_cast<const uint32_t *>(static_cast<uintptr_t>(e ? 0x07000400u : 0x07000000u));
                    for (int i = 0; i < 128 && !found; ++i)
                        found = (oam[i * 2] & 0x0300) != 0x0200 && (oam[i * 2] | uint64_t(oam[i * 2 + 1] & 0xFFFF) << 32) == key;
                }
                all = found;
            }
            if (all) { g_hud_count[k] = g_grp_count[g][k]; break; }
        }
    }
    if (std::getenv("SM64DS_HUD_TRACE")) {
        auto pc = [](const uint64_t *m) { return __builtin_popcountll(m[0]) + __builtin_popcountll(m[1]); };
        std::fprintf(stderr, "hud %llu: slots %d/%d, on A %d, B %d\n", (unsigned long long)g_frames, pc(g_hud_slots[0]), pc(g_hud_slots[1]),
                     pc(ntr::ppu_hud_oam[0]), pc(ntr::ppu_hud_oam[1]));
    }
}

// hud.h's views, forwarder and writable reference
namespace rt {
const int (&g_hud_count)[kHudGroups] = ::g_hud_count;
const uint64_t (&g_hud_group_oam)[kHudGroups][2][2] = ::g_hud_group_oam;
const uint32_t &g_meter_frame = ::g_meter_frame;
const bool &g_vs_hold = ::g_vs_hold;
bool &g_vs_ask_armed = ::g_vs_ask_armed;
void hud_oam_for_ppu() { ::hud_oam_for_ppu(); }
}
