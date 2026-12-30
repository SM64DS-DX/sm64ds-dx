// The VS link's host side (netlink.cpp): UDP between games on one Mac or a LAN.
#pragma once
#include <stdint.h>
#include <vector>

enum NetRole { NET_NONE, NET_HOST, NET_CHILD };
enum NetChildState { NET_CHILD_SEARCHING, NET_CHILD_JOINING, NET_CHILD_SEATED, NET_CHILD_BOOT, NET_CHILD_FAILED };
constexpr uint16_t kNetPort = 7070;         // a host's games talk here (melonDS's LAN is 7063/7064: no clash)
constexpr uint16_t kNetBeaconPort = 7071;   // hosts announce themselves here

struct NetHost {
    uint32_t ip;      // network order
    uint16_t port;
    uint8_t players;
    bool open;        // recruiting
    char name[32];
    double seen;
};

bool netlink_host(uint16_t port, const char *name);           // this game hosts VS
bool netlink_join(const char *where, int player_hint);        // "ip[:port]" or "auto" (the first open host found)
NetChildState netlink_child_wait(int timeout_ms);             // a joining game, before it starts
int netlink_child_native();                                   // the host's frame-rate sub-steps (from BOOT)
int32_t netlink_child_vs_rules();                             // the host's VS rules (from BOOT: game_vs_rules' low 16 bits), -1 none
NetRole netlink_role();
// split screen as ONE game: VS hosted with this Mac's other players as local children (no network)
void netlink_local(int players);
int netlink_local_players();                                  // 0: not this mode
void netlink_local_pad(int player, uint16_t keys, int16_t sx, int16_t sy, int16_t cx, int16_t cy);   // player 1..3's controller
void netlink_leave();
void netlink_tick();                                          // every frame: keep the link alive
const std::vector<NetHost> &netlink_hosts();
bool netlink_scan_start();
int32_t netlink_guest(uint8_t *guest, uint32_t op, uint32_t a, uint32_t b);   // the sm64ds.link import
int netlink_native_n();
void netlink_set_native_n(int n);
uint32_t netlink_vs_rules();                                  // the host: its VS rules, as BOOT sends them to the joiners
void netlink_set_vs_rules(uint32_t r);
bool netlink_vs_rules_set();                                  // ... once the host has set them (step.cpp, every frame)
bool netlink_batch();
void netlink_set_batch(bool b);
void netlink_expect(int children);
bool netlink_take_ask();   // the VS lobby opened alone after the title: show the choice board (once)   // a test run: wait in the lobby for this many to join
