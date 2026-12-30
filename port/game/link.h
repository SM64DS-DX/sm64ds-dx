// The VS link between the game (port/game/link.cpp, in the guest) and the host app
// (port/game/app/link.mm): the one import sm64ds.link(op, a, b) and the structures it fills.
// Shared by both sides: plain C layout, guest addresses as 32-bit words.
#pragma once
#include <stdint.h>

enum {
    LINK_ROLE_NONE = 0,    // no link: VS alone (game_rt.cpp's no-radio host)
    LINK_ROLE_HOST = 1,    // this game recruits: others join its lobby
    LINK_ROLE_CHILD = 2,   // this game joined a host: it boots as a download-play child
};
enum {
    LINK_OP_ROLE = 0,    // -> LINK_ROLE_*
    LINK_OP_LOBBY = 1,   // a: recruiting open (1) or not (0); b: LinkLobby * to fill
    LINK_OP_BOOT = 2,    // the host closed recruiting: its seated children boot
    LINK_OP_OPEN = 3,    // a: 3 data-sharing parent, 4 child
    LINK_OP_POLL = 4,    // a: LinkPoll * to fill; -> 1 up, 0 not yet, -1 lost
    LINK_OP_STEP = 5,    // a: this round's packet (kLinkSlot bytes); b: LinkSet * -> 1 a set, 0 not yet
    LINK_OP_CLOSE = 6,   // leave data sharing
    LINK_OP_LEVEL = 7,   // the signal icon: -1 none (no player on another Mac), else its bars 0..3
    LINK_OP_ASK = 8,     // the VS lobby opened from the title, alone: the host app asks who is playing
};
enum { kLinkGameSize = 0x20, kLinkExtSize = 0x20, kLinkSlot = kLinkGameSize + kLinkExtSize };

typedef struct LinkSeat {
    uint8_t taken;
    uint8_t mac[6];
    uint8_t pad;
    uint8_t profile[0x16];   // MBUserInfo: favourite colour, nickname
    uint8_t pad2[2];
} LinkSeat;
typedef struct LinkLobby { LinkSeat seat[3]; } LinkLobby;
typedef struct LinkPoll {
    uint16_t aid;
    uint8_t mac[4][6];   // the parent: each AID's MAC address (zeros: none)
} LinkPoll;
typedef struct LinkSet {
    uint16_t bitmap;
    uint16_t pad;
    uint32_t round;      // the round it is (the host counts them from data sharing's start)
    uint8_t data[4][kLinkSlot];
} LinkSet;

// The port's bytes after the ROM's in each packet (link.cpp's sm64ds_link_ext_fill, game_rt.cpp)
typedef struct LinkExt {
    int16_t stick_x, stick_y;   // the analogue stick, -4096..4096 (y up); 0 0 centred
    int16_t cam_x;              // the right stick's camera turn, -4096..4096 (right +)
    uint8_t flags;              // bit 0 invert swimming, bit 1 invert cannon aim
    uint8_t native;             // the frame-rate mode's sub-steps (all players must match)
    uint32_t check;             // the game's state as this console stepped it last round (desync check)
    uint32_t check_round;       // ... and which round that was
    int16_t cam_y;              // the right stick's camera tilt, -4096..4096 (up +)
    uint8_t pad[kLinkExtSize - 18];
} LinkExt;

#ifdef __cplusplus
extern "C" {
#endif
// game_rt.cpp: the port's bytes for this console's packet, and the check of every player's
void sm64ds_link_ext_fill(uint8_t *ext);
void sm64ds_link_ext_check(uint32_t round, uint16_t bitmap, const uint8_t (*set)[kLinkSlot]);
const uint8_t *sm64ds_link_ext(int i);
int sm64ds_link_live(void);
int sm64ds_link_role(void);
int sm64ds_link_waiting(void);   // the game is asleep on this frame, waiting for a round's set
#ifdef __cplusplus
}
#endif
