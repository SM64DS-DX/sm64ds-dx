// VS over a link: one game per player, as on the DS, linked the way the DS's wireless links them.
//
// The DS plays VS as one console per player. The host recruits by Download Play (link mode 3,
// func_0203e20c), the children boot what it sends and all of them then run WM data sharing (link
// modes 1 and 2, func_0203ea5c): every frame each console hands the link its 0x20-byte input
// packet and gets back the set of every player's packet from the same round, so all of them step
// the same game in lockstep. The port has no radio; this file stands in at the game's own wireless
// driver (the 0x0203f..0x02042 functions func_0203ea5c and func_0203db64 call -- status, start,
// reset, the data-sharing step, the shared data, the file share) and hands the packets to the host
// app (port/game/app/link.mm), which carries them over UDP -- between windows on one Mac
// (localhost) or between Macs on a LAN. Everything above that seam is the ROM's: the lobby's
// seating, the profiles, the handshakes, the frame sync, the disconnect checks.
//
// What the port gives a child in Download Play's place: the host app joins a host's lobby before
// the game starts and boots the game as a download-play child (boot type 2 at 0x027ffc40) once the
// host closes recruiting. The child reads its files from its own copy of the ROM -- the same ROM the
// DS's host would send it -- so the file share (WBT) is skipped: it reports ready at once.
//
// The packet: the ROM's 0x20 bytes, then the port's own (kExtSize): the port feeds the game input
// the DS has no way to send -- the analogue stick, the right stick's camera turn, the invert
// settings -- and in VS every console must see every player's, or the games part ways.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "link.h"

extern "C" __attribute__((import_module("sm64ds"), import_name("link"))) int32_t sm64ds_host_link(uint32_t op, uint32_t a, uint32_t b);
extern "C" int sm64ds_cam_yaw_of(int pid, int16_t *out);   // game_rt.cpp: each player's own camera's input yaw (one game for several)

extern "C" {
extern uint8_t data_020a0f04, data_020a0f08, data_020a0f10;
extern uint16_t data_020a0f1c, data_020a0f24;
extern int32_t data_020a0f5c, data_020a0f94;
extern uint16_t data_020a0fa0[4][3];   // the MAC address of each AID (func_02040014 on a connect)
extern uint16_t data_020a0fbe[4][3];   // the recruited children's MAC addresses (mode 3)
extern uint8_t data_020a0f9d[4];       // a recruited child in that seat
extern uint8_t data_020a1112[];        // ... and its 0x16-byte profile (data_020a10fc[1..3])
}

namespace {
int g_role = -1;              // LINK_ROLE_*, from the host app
uint16_t g_bitmap;            // the last set's AIDs
uint8_t g_set[4][kLinkSlot];  // ... and their packets (the ROM's 0x20 bytes, then the port's)
bool g_set_live;              // a data-sharing set this frame (modes 1, 2)
bool g_waiting;               // the last step found no set: the game sleeps a frame and asks again
bool trace() { static const bool t = std::getenv("SM64DS_LINK_TRACE") != nullptr; return t; }
}

extern "C" int sm64ds_link_role(void) {
    // (asked again while alone: the host app can start hosting in the VS lobby -- the choice board)
    if (g_role <= LINK_ROLE_NONE) g_role = sm64ds_host_link(LINK_OP_ROLE, 0, 0);
    return g_role;
}
// The VS lobby opening alone after the title (game_rt.cpp's no-radio step): who is playing?
extern "C" void sm64ds_link_ask(void) {
    // (the role asked afresh: kept from the last VS visit it stayed HOST after QUIT VS had ended that link, so a second
    //  VS from the title never asked who is playing -- the lobby sat alone waiting for opponents, the board never up)
    g_role = sm64ds_host_link(LINK_OP_ROLE, 0, 0);
    if (sm64ds_link_role() == LINK_ROLE_NONE) sm64ds_host_link(LINK_OP_ASK, 0, 0);
}

// ---- the lobby (link mode 3, game_rt.cpp's sm64ds_no_radio_step) -----------------------------
// Seat the children who have joined the host app's lobby: seat i+1 (AID i+1) is child i, with its
// profile and MAC address where the ROM's step 3 puts a download-play child's. Returns the count
// of players, the host's own seat included.
extern "C" int sm64ds_link_lobby(int open) {
    LinkLobby lobby;
    std::memset(&lobby, 0, sizeof lobby);   // (no link: nobody ever comes)
    if (sm64ds_link_role() == LINK_ROLE_HOST)
        sm64ds_host_link(LINK_OP_LOBBY, open ? 1u : 0u, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&lobby)));
    int n = 1;
    for (int i = 0; i < 3; ++i) {
        const LinkSeat &s = lobby.seat[i];
        data_020a0f9d[i] = s.taken;
        if (s.taken) {
            std::memcpy(data_020a1112 + i * 0x16, s.profile, 0x16);
            std::memcpy(data_020a0fbe[i], s.mac, 6);
            ++n;
        } else {
            std::memset(data_020a1112 + i * 0x16, 0, 0x16);
            std::memset(data_020a0fbe[i], 0, 6);
        }
    }
    return n;
}
// Recruiting closed with children seated: the host app tells them to boot (Download Play's
// "start" -- the ROM's steps 4 and 5)
extern "C" void sm64ds_link_boot_children(void) {
    if (sm64ds_link_role() == LINK_ROLE_HOST) sm64ds_host_link(LINK_OP_BOOT, 0, 0);
}

// ---- the wireless driver -----------------------------------------------------------------------
// func_0203fd28's place (WM_Enable): start the link in the target mode data_020a0f5c, 3 parent or
// 4 child; the status stays 2 (starting) until sm64ds_link_poll finds it up
extern "C" uint8_t data_020a1040[];   // (this console's input record: flags at +0xc)
extern "C" int sm64ds_link_enable(void) {
    // The handshake and load requests (0x1000, 0x2000, 0x4000) left raised by what ran before: the co-op start's hall and
    // Practice go through the match's loading step, which raises 0x4000, but lower it only with a link. Up as a session
    // began, the two sides waited on each other for good (no course select in VS after a co-op game)
    *reinterpret_cast<uint16_t *>(data_020a1040 + 0xc) &= 0x8FFF;
    sm64ds_host_link(LINK_OP_OPEN, static_cast<uint32_t>(data_020a0f5c), 0);
    if (trace()) std::fprintf(stderr, "link: open as %s\n", data_020a0f5c == 3 ? "parent" : "child");
    return 1;
}
// Wireless_Reset's place: down, then up again in the target mode if there is one (func_020402a0's
// work, then func_02040504's)
extern "C" void sm64ds_link_reset(void) {
    sm64ds_host_link(LINK_OP_CLOSE, 0, 0);
    data_020a0f24 = 0;
    g_set_live = false;
    g_waiting = false;
    g_bitmap = 0;
    if (data_020a0f5c == 3 || data_020a0f5c == 4) {
        data_020a0f94 = 2;
        sm64ds_link_enable();
    } else {
        data_020a0f94 = 0;
    }
    if (trace()) std::fprintf(stderr, "link: reset (target %d)\n", (int)data_020a0f5c);
}
// func_02040714's read of the status: while starting, whether the link is up yet -- the parent at
// once, a child once the host app's parent has given it an AID. A child that lost its parent is in
// error (1), as the DS's WM reports a lost connection.
extern "C" void sm64ds_link_poll(void) {
    if (data_020a0f94 != 2 && data_020a0f94 != 3 && data_020a0f94 != 4) return;
    if (data_020a0f94 == 2 && data_020a0f5c == 0) { data_020a0f94 = 0; return; }   // (asked down while starting)
    LinkPoll p;
    std::memset(&p, 0, sizeof p);
    const int st = sm64ds_host_link(LINK_OP_POLL, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&p)), 0);
    if (st < 0) {
        if (data_020a0f94 != 1 && trace()) std::fprintf(stderr, "link: lost\n");
        data_020a0f94 = 1;
        return;
    }
    if (data_020a0f94 == 2 && st > 0) {
        data_020a0f94 = data_020a0f5c;
        data_020a0f24 = p.aid;
        if (trace()) std::fprintf(stderr, "link: up as %s, aid %u\n", data_020a0f94 == 3 ? "parent" : "child", p.aid);
    }
    // the parent: each connected child's MAC address under its AID (func_02040014 on a connect),
    // which func_0203ea5c matches against the recruited ones for their profiles
    if (data_020a0f94 == 3)
        for (int a = 0; a < 4; ++a) std::memcpy(data_020a0fa0[a], p.mac[a], 6);
}
// func_020406b4's place (WM_StepDataSharing): send this round's packet; 1 with the round's set (its
// AIDs into *bitmap) once every player's is in, else 0 (the ROM waits a frame and asks again)
extern "C" int sm64ds_link_step(const uint8_t *send, uint16_t *bitmap) {
    uint8_t out[kLinkSlot];
    std::memset(out, 0, sizeof out);
    std::memcpy(out, send, kLinkGameSize);
    sm64ds_link_ext_fill(out + kLinkGameSize);
    LinkSet set;
    const int got = sm64ds_host_link(LINK_OP_STEP, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(out)),
                                     static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&set)));
    g_waiting = got <= 0;
    if (got <= 0) return 0;
    g_bitmap = set.bitmap;
    std::memcpy(g_set, set.data, sizeof g_set);
    {   // one game for several players: each other player's stick turns by their own camera (+0xb input yaw)
        for (int p = 1; p < 4; ++p) {
            int16_t yaw;
            if ((g_bitmap >> p & 1) && sm64ds_cam_yaw_of(p, &yaw)) { g_set[p][0xb] = static_cast<uint8_t>(yaw & 0xFF); g_set[p][0xc] = static_cast<uint8_t>((yaw >> 8) & 0xFF); }
        }
    }
    g_set_live = true;
    *bitmap = g_bitmap;
    sm64ds_link_ext_check(set.round, g_bitmap, g_set);
    return 1;
}
// func_0204068c's place (WM_GetSharedDataAddress): that AID's packet in the last set, or none
extern "C" void *sm64ds_link_shared(unsigned aid) {
    if (aid >= 4 || !(g_bitmap >> aid & 1)) return nullptr;
    return g_set[aid];
}
// the port's bytes of player i's packet in this frame's set, or none (not linked, or not in it)
extern "C" const uint8_t *sm64ds_link_ext(int i) {
    if (!g_set_live || data_020a0f04 == 0 || data_020a0f04 == 3 || i < 0 || i >= 4 || !(g_bitmap >> i & 1)) return nullptr;
    return g_set[i] + kLinkGameSize;
}
extern "C" int sm64ds_link_live(void) { return g_set_live && (data_020a0f04 == 1 || data_020a0f04 == 2); }
extern "C" int sm64ds_link_waiting(void) { return g_waiting && (data_020a0f04 == 1 || data_020a0f04 == 2); }
// The DS's signal icon (func_0203083c): -1 hides it -- no link, or every player on this Mac -- else
// the bars, from the network's round trip (the radio's link level on the DS)
extern "C" int sm64ds_link_icon(void) {
    if (sm64ds_link_role() == LINK_ROLE_NONE) return -1;
    return sm64ds_host_link(LINK_OP_LEVEL, 0, 0);
}
