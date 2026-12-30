// The VS link's host side: what the DS's radio did between consoles, over UDP -- between game
// windows on one Mac (localhost) or between Macs on a LAN. The game's side is port/game/link.cpp
// (the sm64ds.link import); this carries its packets.
//
// One game hosts (it recruits in its VS lobby); the others join it. Steps, as Download Play and
// data sharing take them on the DS:
//   lobby   a joining game sends JOIN (its profile and an address standing for its MAC) until the
//           host SEATs it -- seat 0..2, AID 1..3 -- while the host's lobby is recruiting. The host
//           game shows the seated children as a DS host shows downloaders.
//   boot    the host closes recruiting: BOOT to each seated child, which then starts its game as a
//           download-play child (boot type 2; game_rt.cpp's boot_entry), the host's frame-rate mode
//           with it (every game must step alike)
//   share   data sharing: each child sends DSJOIN until WELCOMEd with its AID and the round it
//           joins at. Then every frame each game sends its round-r packet (PKT; children to the
//           host) and the host, once it has every member's, sends the round's SET (all of them) to
//           every child. A game waits for its set: all of them step the same rounds in lockstep, as
//           the DS's WM_StepDataSharing makes them. A lost datagram costs a resend, not the game:
//           a child resends its PKT until the SET comes, the host answers a PKT for a round it has
//           finished with that round's SET again.
//   beacon  a host announces itself on the LAN (broadcast, and to this Mac) twice a second, so a
//           joining game can find it (--vs-join auto, the menu's LAN list).
// A game silent for 3 seconds is dropped (the DS's link loss: the game shows its disconnect).
//
// melonDS: its LAN play (src/net/LAN.cpp) carries the emulated Wi-Fi chip's 802.11 MP frames over
// ENet (port 7064, discovery on 7063). Playing against a melonDS would mean producing those frames:
// the ARM7's WM firmware side (MP parent/child, beacons, Download Play's own transfer), not this
// packet-level link. Not attempted here; the ports differ so the two never clash.
#include "core/session/netlink.h"
#include "../../../link.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {
constexpr uint32_t kMagic = 0x4C343653;   // "S64L"
constexpr uint8_t kVersion = 2;
enum : uint8_t { M_JOIN = 1, M_SEAT, M_BOOT, M_LEAVE, M_DSJOIN, M_WELCOME, M_PKT, M_SET, M_BEACON, M_PING };
constexpr int kHistory = 64;   // finished sets the host keeps to resend
constexpr int kAhead = 16;     // rounds of packets a member may send ahead
constexpr const char *kBeaconGroup = "239.255.64.71";   // beacons by multicast: every listening game on a Mac gets one

double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
uint64_t now_us() { return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }
bool loopback(const sockaddr_in &a) { return (ntohl(a.sin_addr.s_addr) >> 24) == 127; }
bool trace() { static const bool t = std::getenv("SM64DS_LINK_TRACE") != nullptr; return t; }

#pragma pack(push, 1)
struct Head { uint32_t magic; uint8_t version, type; uint16_t pad; uint32_t session; };
struct MJoin { Head h; uint32_t nonce; uint8_t mac[6]; uint8_t profile[0x16]; };
struct MSeat { Head h; uint32_t nonce; uint8_t seat; uint8_t players; };   // seat 0xFF: refused
// rules: the host's VS rules (game_vs_rules, bits 0-15: rules[0] low, rules[1] high), rules[2] bit 0 when it sent them --
// in what was padding, so an older host's BOOT reads as none (the joiner keeps its own)
struct MBoot { Head h; uint32_t nonce; uint8_t native; uint8_t rules[3]; };
struct MLeave { Head h; uint32_t nonce; };
struct MDsJoin { Head h; uint32_t nonce; };
struct MWelcome { Head h; uint32_t nonce; uint8_t aid; uint8_t pad[3]; uint32_t round; };
// stamp: the child's clock (microseconds) as it sent; rtt_ms: its last round trip, for the host's
// signal icon
struct MPkt { Head h; uint8_t aid; uint8_t rtt_ms; uint8_t pad[2]; uint32_t round; uint32_t stamp; uint8_t data[kLinkSlot]; };
// echo: each child's stamp from the packet the set holds, back to it (its round trip)
struct MSet { Head h; uint32_t round; uint16_t bitmap; uint16_t pad; uint32_t echo[4]; uint8_t data[4][kLinkSlot]; };
struct MBeacon { Head h; uint16_t port; uint8_t players; uint8_t open; char name[32]; };
#pragma pack(pop)

struct Child {
    bool used = false, seated = false, booted = false, member = false, lost = false;
    uint32_t nonce = 0;
    sockaddr_in addr{};
    uint8_t mac[6]{}, profile[0x16]{};
    double heard = 0, boot_sent = 0;
    uint32_t join_round = 0;
    uint8_t rtt_ms = 0;              // its round trip, as it last told
    uint32_t stamp[kAhead]{};        // each packet's stamp, echoed in the set
    uint32_t have_round[kAhead]{};   // ring of rounds with a packet: round r at r % kAhead
    bool have[kAhead]{};
    uint8_t pkt[kAhead][kLinkSlot]{};
};

struct Link {
    NetRole role = NET_NONE;
    int fd = -1;
    uint16_t port = kNetPort;
    uint32_t session = 0;
    std::string name = "SM64DS";
    // the host
    bool lobby_open = false, ds_open = false;
    Child kids[3];
    uint32_t round = 0;                 // the round being gathered
    bool own_have = false;
    uint8_t own[kLinkSlot]{};
    MSet history[kHistory]{};
    bool history_ok[kHistory]{};
    double beacon_at = 0;
    // a child
    sockaddr_in host{};
    bool host_known = false, seated = false, booted = false, welcomed = false, lost = false;
    uint32_t nonce = 0;
    uint8_t seat = 0xFF, aid = 0, host_native = 0;
    int32_t host_rules = -1;           // the host's VS rules (BOOT), -1 none
    uint8_t mac[6]{}, profile[0x16]{};
    double host_heard = 0, sent_at = 0;
    bool ds_wanted = false;
    uint32_t my_round = 0;
    bool my_have = false;
    uint8_t my_pkt[kLinkSlot]{};
    bool set_ready = false;
    MSet set{};
    double rtt_ms = 0;                  // the round trip to the host and back, smoothed
    // every host this game has heard announce itself (the menu's LAN list)
    std::vector<NetHost> found;
} L;

void head(Head &h, uint8_t type) { h.magic = kMagic; h.version = kVersion; h.type = type; h.pad = 0; h.session = L.session; }
void send_to(const sockaddr_in &a, const void *p, size_t n) {
    if (L.fd >= 0) sendto(L.fd, p, n, 0, reinterpret_cast<const sockaddr *>(&a), sizeof a);
}
bool same(const sockaddr_in &a, const sockaddr_in &b) { return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port; }
std::string addr_str(const sockaddr_in &a) {
    char b[64];
    std::snprintf(b, sizeof b, "%s:%u", inet_ntoa(a.sin_addr), ntohs(a.sin_port));
    return b;
}

bool open_socket(uint16_t bind_port) {
    L.fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (L.fd < 0) { std::perror("netlink: socket"); return false; }
    int one = 1;
    setsockopt(L.fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
    setsockopt(L.fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    setsockopt(L.fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);   // (several joining games on one Mac all hear the beacons)
    fcntl(L.fd, F_SETFL, fcntl(L.fd, F_GETFL) | O_NONBLOCK);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(bind_port);
    if (bind(L.fd, reinterpret_cast<sockaddr *>(&a), sizeof a) != 0) {
        std::fprintf(stderr, "netlink: cannot use UDP port %u: %s\n", bind_port, std::strerror(errno));
        close(L.fd);
        L.fd = -1;
        return false;
    }
    return true;
}
// a second socket a joining game listens to the beacons on (the host's port is the host's)
int g_beacon_fd = -1;
void open_beacon_listener() {
    g_beacon_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (g_beacon_fd < 0) return;
    int one = 1;
    setsockopt(g_beacon_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    setsockopt(g_beacon_fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
    fcntl(g_beacon_fd, F_SETFL, fcntl(g_beacon_fd, F_GETFL) | O_NONBLOCK);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(kNetBeaconPort);
    if (bind(g_beacon_fd, reinterpret_cast<sockaddr *>(&a), sizeof a) != 0) { close(g_beacon_fd); g_beacon_fd = -1; return; }
    // the group on every interface that has an address (and loopback): a unicast datagram goes to
    // one of the sockets sharing the port, a multicast or broadcast one to each
    ip_mreq m{};
    inet_pton(AF_INET, kBeaconGroup, &m.imr_multiaddr);
    m.imr_interface.s_addr = htonl(INADDR_LOOPBACK);
    setsockopt(g_beacon_fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m);
    ifaddrs *ifs = nullptr;
    if (getifaddrs(&ifs) == 0) {
        for (ifaddrs *i = ifs; i; i = i->ifa_next)
            if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_UP) && (i->ifa_flags & IFF_MULTICAST) && !(i->ifa_flags & IFF_LOOPBACK)) {
                m.imr_interface = reinterpret_cast<sockaddr_in *>(i->ifa_addr)->sin_addr;
                setsockopt(g_beacon_fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m);
            }
        freeifaddrs(ifs);
    }
}

// ---- the host -------------------------------------------------------------------------------
int seated_count() { int n = 0; for (const Child &c : L.kids) n += c.seated; return n; }
void beacon() {
    if (now() < L.beacon_at) return;
    L.beacon_at = now() + 0.5;
    MBeacon b{};
    head(b.h, M_BEACON);
    b.port = L.port;
    b.players = static_cast<uint8_t>(1 + seated_count());
    b.open = L.lobby_open && !L.ds_open;
    std::snprintf(b.name, sizeof b.name, "%s", L.name.c_str());
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(kNetBeaconPort);
    inet_pton(AF_INET, kBeaconGroup, &a.sin_addr);
    // the group, out of loopback (games on this Mac) and each interface (the LAN)
    in_addr via{};
    via.s_addr = htonl(INADDR_LOOPBACK);
    setsockopt(L.fd, IPPROTO_IP, IP_MULTICAST_IF, &via, sizeof via);
    send_to(a, &b, sizeof b);
    {
        ifaddrs *ifs = nullptr;
        if (getifaddrs(&ifs) == 0) {
            for (ifaddrs *i = ifs; i; i = i->ifa_next)
                if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_UP) && (i->ifa_flags & IFF_MULTICAST) && !(i->ifa_flags & IFF_LOOPBACK)) {
                    via = reinterpret_cast<sockaddr_in *>(i->ifa_addr)->sin_addr;
                    setsockopt(L.fd, IPPROTO_IP, IP_MULTICAST_IF, &via, sizeof via);
                    send_to(a, &b, sizeof b);
                }
            freeifaddrs(ifs);
        }
    }
    // every interface's broadcast address (255.255.255.255 leaves by the default route only)
    ifaddrs *ifs = nullptr;
    if (getifaddrs(&ifs) == 0) {
        for (ifaddrs *i = ifs; i; i = i->ifa_next)
            if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_BROADCAST) && i->ifa_broadaddr &&
                !(i->ifa_flags & IFF_LOOPBACK)) {
                a.sin_addr = reinterpret_cast<sockaddr_in *>(i->ifa_broadaddr)->sin_addr;
                send_to(a, &b, sizeof b);
            }
        freeifaddrs(ifs);
    }
}
Child *kid_by_nonce(uint32_t nonce) {
    for (Child &c : L.kids) if (c.used && c.nonce == nonce) return &c;
    return nullptr;
}
void drop(Child &c, const char *why) {
    if (trace() || c.member) std::fprintf(stderr, "netlink: player %d (%s) %s\n", int(&c - L.kids) + 1, addr_str(c.addr).c_str(), why);
    MLeave m{};
    head(m.h, M_LEAVE);
    m.nonce = c.nonce;
    send_to(c.addr, &m, sizeof m);
    c = Child{};
}
void send_set(const MSet &s, const Child &c) { send_to(c.addr, &s, sizeof s); }
void host_recv(const uint8_t *buf, size_t n, const sockaddr_in &from) {
    const Head &h = *reinterpret_cast<const Head *>(buf);
    switch (h.type) {
    case M_JOIN: {
        if (n < sizeof(MJoin)) return;
        const MJoin &m = *reinterpret_cast<const MJoin *>(buf);
        Child *c = kid_by_nonce(m.nonce);
        if (!c && L.lobby_open && !L.ds_open)
            for (Child &k : L.kids) if (!k.used) { c = &k; break; }
        MSeat r{};
        head(r.h, M_SEAT);
        r.nonce = m.nonce;
        if (!c) { r.seat = 0xFF; send_to(from, &r, sizeof r); return; }
        if (!c->used) {
            c->used = c->seated = true;
            c->nonce = m.nonce;
            std::memcpy(c->mac, m.mac, 6);
            std::memcpy(c->profile, m.profile, 0x16);
            std::fprintf(stderr, "netlink: player %d joined from %s\n", int(c - L.kids) + 2, addr_str(from).c_str());
        }
        c->addr = from;
        c->heard = now();
        r.seat = static_cast<uint8_t>(c - L.kids);
        r.players = static_cast<uint8_t>(1 + seated_count());
        send_to(from, &r, sizeof r);
        break;
    }
    case M_PING: case M_LEAVE: {
        if (n < sizeof(MLeave)) return;
        const MLeave &m = *reinterpret_cast<const MLeave *>(buf);
        if (Child *c = kid_by_nonce(m.nonce)) {
            c->heard = now();
            if (h.type == M_LEAVE) drop(*c, "left");
            else {   // still here, both ways (a seated child waits on the host's word)
                MLeave r{};
                head(r.h, M_PING);
                r.nonce = c->nonce;
                send_to(c->addr, &r, sizeof r);
            }
        }
        break;
    }
    case M_DSJOIN: {
        if (n < sizeof(MDsJoin)) return;
        const MDsJoin &m = *reinterpret_cast<const MDsJoin *>(buf);
        Child *c = kid_by_nonce(m.nonce);
        if (!c || !c->booted || !L.ds_open) return;   // (data sharing not up on this side yet: it asks again)
        c->heard = now();
        c->addr = from;
        if (!c->member) {
            c->member = true;
            c->join_round = L.round + 1;   // the round being gathered finishes without it
            for (bool &h2 : c->have) h2 = false;
            std::fprintf(stderr, "netlink: player %d in data sharing from round %u\n", int(c - L.kids) + 2, c->join_round);
        }
        MWelcome w{};
        head(w.h, M_WELCOME);
        w.nonce = c->nonce;
        w.aid = static_cast<uint8_t>(c - L.kids + 1);
        w.round = c->join_round;
        send_to(from, &w, sizeof w);
        break;
    }
    case M_PKT: {
        if (n < sizeof(MPkt)) return;
        const MPkt &m = *reinterpret_cast<const MPkt *>(buf);
        if (m.aid < 1 || m.aid > 3) return;
        Child &c = L.kids[m.aid - 1];
        if (!c.member || !same(c.addr, from)) return;
        c.heard = now();
        if (m.round < L.round) {   // it missed that round's set: again
            const MSet &s = L.history[m.round % kHistory];
            if (L.history_ok[m.round % kHistory] && s.round == m.round) send_set(s, c);
            return;
        }
        if (m.round >= L.round + kAhead) return;
        const int k = m.round % kAhead;
        c.have[k] = true;
        c.have_round[k] = m.round;
        c.stamp[k] = m.stamp;
        c.rtt_ms = m.rtt_ms;
        std::memcpy(c.pkt[k], m.data, kLinkSlot);
        break;
    }
    default: break;
    }
}
// the round being gathered, if every member's packet is in
bool host_try_finish(LinkSet *out) {
    if (!L.own_have) return false;
    const int k = L.round % kAhead;
    for (const Child &c : L.kids)
        if (c.member && c.join_round <= L.round && !(c.have[k] && c.have_round[k] == L.round)) return false;
    MSet &s = L.history[L.round % kHistory];
    std::memset(&s, 0, sizeof s);
    head(s.h, M_SET);
    s.round = L.round;
    s.bitmap = 1;
    std::memcpy(s.data[0], L.own, kLinkSlot);
    for (int i = 0; i < 3; ++i) {
        Child &c = L.kids[i];
        if (!c.member || c.join_round > L.round) continue;
        s.bitmap |= static_cast<uint16_t>(1u << (i + 1));
        s.echo[i + 1] = c.stamp[k];
        std::memcpy(s.data[i + 1], c.pkt[k], kLinkSlot);
        c.have[k] = false;
    }
    L.history_ok[L.round % kHistory] = true;
    for (const Child &c : L.kids) if (c.member) send_set(s, c);
    out->bitmap = s.bitmap;
    out->pad = 0;
    out->round = s.round;
    std::memcpy(out->data, s.data, sizeof out->data);
    ++L.round;
    L.own_have = false;
    return true;
}
void host_housekeeping() {
    const double t = now();
    for (Child &c : L.kids) {
        if (!c.used) continue;
        // a booted child is starting its game (Download Play's boot): it may be quiet a while
        const double quiet = c.booted && !c.member ? 30.0 : 3.0;
        if (t - c.heard > quiet) { drop(c, c.booted && !c.member ? "never started (30 seconds)" : "is gone (no word for 3 seconds)"); continue; }
        if (c.booted && !c.member && t - c.boot_sent > 0.1) {   // BOOT until it is in data sharing
            c.boot_sent = t;
            MBoot b{};
            head(b.h, M_BOOT);
            b.nonce = c.nonce;
            b.native = static_cast<uint8_t>(netlink_native_n());
            const uint32_t r = netlink_vs_rules();
            b.rules[0] = static_cast<uint8_t>(r & 0xFF);
            b.rules[1] = static_cast<uint8_t>(r >> 8 & 0xFF);
            b.rules[2] = netlink_vs_rules_set() ? 1 : 0;   // (none yet: the joiner keeps its own)
            send_to(c.addr, &b, sizeof b);
        }
    }
    beacon();
}

// ---- a child -------------------------------------------------------------------------------
void child_recv(const uint8_t *buf, size_t n, const sockaddr_in &from) {
    const Head &h = *reinterpret_cast<const Head *>(buf);
    if (h.type == M_BEACON) return;   // (on the game's own socket too when it is on this Mac)
    if (L.host_known && !same(from, L.host)) return;
    switch (h.type) {
    case M_SEAT: {
        if (n < sizeof(MSeat)) return;
        const MSeat &m = *reinterpret_cast<const MSeat *>(buf);
        if (m.nonce != L.nonce) return;
        L.host_heard = now();
        if (m.seat == 0xFF) {   // not recruiting now (not in its VS lobby yet, or full): ask again
            static bool told;
            if (!L.seated && !told) { told = true; std::fprintf(stderr, "netlink: the host is not recruiting yet (or is full): waiting\n"); }
            return;
        }
        if (!L.seated) std::fprintf(stderr, "netlink: seated as player %d of %d\n", m.seat + 2, m.players);
        L.seated = true;
        L.seat = m.seat;
        L.session = m.h.session;
        break;
    }
    case M_BOOT: {
        if (n < sizeof(MBoot)) return;
        const MBoot &m = *reinterpret_cast<const MBoot *>(buf);
        if (m.nonce != L.nonce) return;
        L.host_heard = now();
        if (!L.booted) std::fprintf(stderr, "netlink: the host started: booting (%d sub-steps a frame)\n", m.native);
        L.booted = true;
        L.host_native = m.native;
        if (m.rules[2] & 1) L.host_rules = m.rules[0] | m.rules[1] << 8;
        break;
    }
    case M_LEAVE: {
        if (n < sizeof(MLeave)) return;
        if (reinterpret_cast<const MLeave *>(buf)->nonce != L.nonce) return;
        std::fprintf(stderr, "netlink: the host ended the session\n");
        L.lost = true;
        break;
    }
    case M_WELCOME: {
        if (n < sizeof(MWelcome)) return;
        const MWelcome &m = *reinterpret_cast<const MWelcome *>(buf);
        if (m.nonce != L.nonce) return;
        L.host_heard = now();
        if (!L.welcomed) {
            L.welcomed = true;
            L.aid = m.aid;
            L.my_round = m.round;
            L.my_have = false;
            if (trace()) std::fprintf(stderr, "netlink: in data sharing as AID %u from round %u\n", m.aid, m.round);
        }
        break;
    }
    case M_SET: {
        if (n < sizeof(MSet)) return;
        const MSet &m = *reinterpret_cast<const MSet *>(buf);
        L.host_heard = now();
        if (L.welcomed && m.round == L.my_round && !L.set_ready) {
            L.set = m;
            L.set_ready = true;
            if (L.aid >= 1 && L.aid <= 3 && m.echo[L.aid]) {   // the round trip of the packet in it
                const double rtt = (static_cast<uint32_t>(now_us()) - m.echo[L.aid]) / 1000.0;
                if (rtt >= 0 && rtt < 5000) L.rtt_ms = L.rtt_ms ? L.rtt_ms * 0.9 + rtt * 0.1 : rtt;
            }
        }
        break;
    }
    case M_PING:
        if (n >= sizeof(MLeave) && reinterpret_cast<const MLeave *>(buf)->nonce == L.nonce) L.host_heard = now();
        break;
    default: break;
    }
}
void child_housekeeping() {
    const double t = now();
    // (knocking, not seated yet: the host may still be starting -- keep knocking)
    if (L.seated && L.host_known && L.host_heard > 0 && t - L.host_heard > (L.booted && !L.welcomed ? 30.0 : 3.0) && !L.lost) {
        std::fprintf(stderr, "netlink: the host is gone (no word for 3 seconds)\n");
        L.lost = true;
    }
    if (!L.host_known || L.lost) return;
    if (t - L.sent_at < (L.welcomed ? 0.25 : 0.05)) return;
    L.sent_at = t;
    if (!L.seated) {
        MJoin j{};
        head(j.h, M_JOIN);
        j.nonce = L.nonce;
        std::memcpy(j.mac, L.mac, 6);
        std::memcpy(j.profile, L.profile, 0x16);
        send_to(L.host, &j, sizeof j);
    } else if (L.booted && L.ds_wanted && !L.welcomed) {
        MDsJoin d{};
        head(d.h, M_DSJOIN);
        d.nonce = L.nonce;
        send_to(L.host, &d, sizeof d);
    } else {
        MLeave p{};
        head(p.h, M_PING);
        p.nonce = L.nonce;
        send_to(L.host, &p, sizeof p);
    }
}
void child_send_pkt() {
    MPkt p{};
    head(p.h, M_PKT);
    p.aid = L.aid;
    p.round = L.my_round;
    p.stamp = static_cast<uint32_t>(now_us());
    p.rtt_ms = static_cast<uint8_t>(std::min(255.0, L.rtt_ms));
    std::memcpy(p.data, L.my_pkt, kLinkSlot);
    send_to(L.host, &p, sizeof p);
}

void note_beacon(const uint8_t *buf, size_t n, const sockaddr_in &from) {
    if (n < sizeof(MBeacon)) return;
    const MBeacon &b = *reinterpret_cast<const MBeacon *>(buf);
    NetHost h;
    h.ip = from.sin_addr.s_addr;
    h.port = b.port;
    h.players = b.players;
    h.open = b.open != 0;
    std::snprintf(h.name, sizeof h.name, "%.31s", b.name);
    h.seen = now();
    if (trace()) std::fprintf(stderr, "netlink: beacon from %s: \"%s\", %d player(s), %s\n", addr_str(from).c_str(), h.name, h.players, h.open ? "recruiting" : "not recruiting");
    for (NetHost &o : L.found)
        if (o.ip == h.ip && o.port == h.port) { o = h; return; }
    L.found.push_back(h);
}

// read whatever has come in (and wait up to timeout_ms for something)
void pump(int timeout_ms) {
    pollfd p[2] = {{L.fd, POLLIN, 0}, {g_beacon_fd, POLLIN, 0}};
    const int np = g_beacon_fd >= 0 ? 2 : 1;
    if (L.fd < 0) return;
    if (timeout_ms > 0) poll(p, np, timeout_ms);
    for (int s = 0; s < np; ++s) {
        const int fd = s == 0 ? L.fd : g_beacon_fd;
        for (int guard = 0; guard < 256; ++guard) {
            alignas(8) uint8_t buf[2048];
            sockaddr_in from{};
            socklen_t fl = sizeof from;
            const ssize_t n = recvfrom(fd, buf, sizeof buf, 0, reinterpret_cast<sockaddr *>(&from), &fl);
            if (n <= 0) break;
            if (static_cast<size_t>(n) < sizeof(Head)) continue;
            const Head &h = *reinterpret_cast<const Head *>(buf);
            if (h.magic != kMagic || h.version != kVersion) continue;
            if (h.type == M_BEACON) { note_beacon(buf, static_cast<size_t>(n), from); continue; }
            if (s != 0) continue;
            if (h.type != M_SEAT && h.type != M_JOIN && h.session != L.session) continue;   // (an old session's)
            if (L.role == NET_HOST) host_recv(buf, static_cast<size_t>(n), from);
            else if (L.role == NET_CHILD) child_recv(buf, static_cast<size_t>(n), from);
        }
    }
    if (L.role == NET_HOST) host_housekeeping();
    else if (L.role == NET_CHILD) child_housekeeping();
}
int wait_ms() {   // how long a step may wait for its round's set before the game waits a frame
    static const int ms = std::getenv("SM64DS_LINK_WAIT_MS") ? std::atoi(std::getenv("SM64DS_LINK_WAIT_MS")) : -1;
    return ms >= 0 ? ms : netlink_batch() ? 3000 : 12;
}
}  // namespace

// ---- the app's side ------------------------------------------------------------------------
static int g_native_n = 1;
static int g_expect;   // (a test run: children to wait for in the lobby)
static bool g_ask;     // the game asked who is playing (LINK_OP_ASK)
bool netlink_take_ask() { const bool a = g_ask; g_ask = false; return a; }
void netlink_expect(int children) { g_expect = children; }
static bool g_batch;
int netlink_native_n() { return g_native_n; }
void netlink_set_native_n(int n) { g_native_n = n; }
static uint32_t g_vs_rules_out;
static bool g_vs_rules_known;
uint32_t netlink_vs_rules() { return g_vs_rules_out; }
bool netlink_vs_rules_set() { return g_vs_rules_known; }
void netlink_set_vs_rules(uint32_t r) { g_vs_rules_out = r & 0xFFFF; g_vs_rules_known = true; }
bool netlink_batch() { return g_batch; }
void netlink_set_batch(bool b) { g_batch = b; }

bool netlink_host(uint16_t port, const char *name) {
    L = Link{};
    L.role = NET_HOST;
    L.port = port ? port : kNetPort;
    if (name) L.name = name;
    L.session = static_cast<uint32_t>(arc4random()) | 1;
    if (!open_socket(L.port)) { L.role = NET_NONE; return false; }
    std::fprintf(stderr, "netlink: hosting VS on UDP port %u\n", L.port);
    return true;
}
bool netlink_join(const char *where, int player_hint) {
    L = Link{};
    L.role = NET_CHILD;
    L.nonce = static_cast<uint32_t>(arc4random()) | 1;
    // an address standing for the DS's MAC: locally administered, from the nonce
    L.mac[0] = 0x02; L.mac[1] = 0x53;
    std::memcpy(L.mac + 2, &L.nonce, 4);
    // the profile a DS sends (MBUserInfo): a favourite colour and a nickname
    char nick[11];
    std::snprintf(nick, sizeof nick, "Player %d", player_hint > 0 ? player_hint : 2);
    L.profile[0] = static_cast<uint8_t>(player_hint > 0 ? player_hint * 3 % 16 : 6);
    L.profile[1] = static_cast<uint8_t>(std::strlen(nick));
    for (size_t i = 0; i < std::strlen(nick); ++i) { L.profile[2 + i * 2] = static_cast<uint8_t>(nick[i]); L.profile[3 + i * 2] = 0; }
    if (!open_socket(0)) { L.role = NET_NONE; return false; }
    if (!where || std::strcmp(where, "auto") == 0) open_beacon_listener();
    if (where && std::strcmp(where, "auto") != 0) {
        std::string w = where;
        uint16_t port = kNetPort;
        const size_t c = w.rfind(':');
        if (c != std::string::npos) { port = static_cast<uint16_t>(std::atoi(w.c_str() + c + 1)); w.resize(c); }
        L.host.sin_family = AF_INET;
        L.host.sin_port = htons(port);
        if (inet_pton(AF_INET, w.c_str(), &L.host.sin_addr) != 1) {
            std::fprintf(stderr, "netlink: %s is not an IPv4 address\n", where);
            return false;
        }
        L.host_known = true;
        L.host_heard = now();
        std::fprintf(stderr, "netlink: joining the VS host at %s\n", addr_str(L.host).c_str());
    } else {
        std::fprintf(stderr, "netlink: looking for a VS host on this Mac and the LAN\n");
    }
    return true;
}
// a joining game before its game starts: find a host (auto), get seated, wait for BOOT
NetChildState netlink_child_wait(int timeout_ms) {
    if (L.role != NET_CHILD) return NET_CHILD_FAILED;
    const double until = now() + timeout_ms / 1000.0;
    do {
        pump(10);
        if (!L.host_known) {
            // a recruiting host; else, after a second of listening, the first one heard (it is not in
            // its VS lobby yet: the join knocks until it is)
            static double listening_since = 0;
            if (listening_since == 0) listening_since = now();
            const bool any = now() - listening_since > 1.0;
            for (const NetHost &h : L.found)
                if (h.open || any) {
                    L.host.sin_family = AF_INET;
                    L.host.sin_addr.s_addr = h.ip;
                    L.host.sin_port = htons(h.port);
                    L.host_known = true;
                    L.host_heard = now();
                    std::fprintf(stderr, "netlink: found \"%s\" at %s\n", h.name, addr_str(L.host).c_str());
                    break;
                }
        }
        if (L.lost) return NET_CHILD_FAILED;
        if (L.booted) return NET_CHILD_BOOT;
    } while (now() < until);
    return L.seated ? NET_CHILD_SEATED : L.host_known ? NET_CHILD_JOINING : NET_CHILD_SEARCHING;
}
int netlink_child_native() { return L.host_native; }
int32_t netlink_child_vs_rules() { return L.host_rules; }
NetRole netlink_role() { return L.role; }
static bool local_leave();   // (the one-game mode: below)
void netlink_leave() {
    if (local_leave()) return;
    if (L.role == NET_CHILD && L.host_known) {
        MLeave m{};
        head(m.h, M_LEAVE);
        m.nonce = L.nonce;
        for (int i = 0; i < 3; ++i) send_to(L.host, &m, sizeof m);
    } else if (L.role == NET_HOST) {
        for (Child &c : L.kids) if (c.used) drop(c, "was sent off (host quit)");
    }
    if (L.fd >= 0) close(L.fd);
    L.fd = -1;
}
const std::vector<NetHost> &netlink_hosts() {
    pump(0);
    return L.found;
}
bool netlink_scan_start() {
    if (g_beacon_fd < 0) open_beacon_listener();
    return g_beacon_fd >= 0;
}

// the sm64ds.link import (port/game/link.h): guest is the game's memory
// ---- one game for everyone on this Mac (split screen as ONE game) -----------------
// The game runs VS as a host whose children are this Mac's other players: no network. Their seats are
// filled at once, and each round's set is this game's own packet, then each other player's as a copy of
// it -- the same handshakes and frame (they would step alongside it anyway) -- with that player's own
// keys, no touch, and their analogue stick and camera turn in the port's bytes.
namespace {
int g_local_n;                       // players on this Mac in the one game (0: not this mode)
struct LocalPad { uint16_t keys; int16_t sx, sy, cx, cy; } g_local_pad[4];
uint32_t g_local_round;
bool g_local_open;
// each virtual child's side of the data-sharing handshake (func_0203ea5c in child mode, as a real one
// was seen to answer the host round by round): it asks for the profiles (flag 1) until the host's chunk
// 0 comes; then it echoes the host's frame-sync request (0x1000), raises 0x4000 once to be counted in,
// and drops it when the host shows 0x2000
struct LocalChild { bool need_profiles = true, counted = false, raised = false; } g_local_kid[4];
}
void netlink_local(int players) {
    L = Link{};
    g_local_n = players;
    g_local_round = 0;
    g_local_open = false;
    L.role = NET_HOST;
    std::fprintf(stderr, "netlink: VS for %d in one game on this Mac\n", players);
}
int netlink_local_players() { return g_local_n; }
static bool local_leave() {
    if (!g_local_n) return false;
    g_local_n = 0;
    g_local_open = false;
    L = Link{};
    return true;
}
void netlink_local_pad(int player, uint16_t keys, int16_t sx, int16_t sy, int16_t cx, int16_t cy) {
    if (player >= 0 && player < 4) g_local_pad[player] = LocalPad{keys, sx, sy, cx, cy};
}
static int32_t local_guest(uint8_t *guest, uint32_t op, uint32_t a, uint32_t b) {
    switch (op) {
    case LINK_OP_ROLE: return LINK_ROLE_HOST;
    case LINK_OP_LOBBY: {
        auto *lobby = reinterpret_cast<LinkLobby *>(guest + b);
        std::memset(lobby, 0, sizeof *lobby);
        for (int i = 0; i + 1 < g_local_n && i < 3; ++i) {
            LinkSeat &s = lobby->seat[i];
            s.taken = 1;
            const uint8_t mac[6] = {0x02, 0x53, 0x4c, 0x4f, 0x43, static_cast<uint8_t>(i + 2)};
            std::memcpy(s.mac, mac, 6);
            char nick[11];
            std::snprintf(nick, sizeof nick, "Player %d", i + 2);
            s.profile[0] = static_cast<uint8_t>((i + 2) * 3 % 16);
            s.profile[1] = static_cast<uint8_t>(std::strlen(nick));
            for (size_t k = 0; k < std::strlen(nick); ++k) { s.profile[2 + k * 2] = static_cast<uint8_t>(nick[k]); s.profile[3 + k * 2] = 0; }
        }
        return g_local_n;
    }
    case LINK_OP_BOOT: return 1;
    case LINK_OP_OPEN:
        if (a == 3) { g_local_open = true; g_local_round = 0; for (LocalChild &k : g_local_kid) k = LocalChild{}; }
        return 1;
    case LINK_OP_CLOSE: g_local_open = false; return 1;
    case LINK_OP_POLL: {
        auto *p = reinterpret_cast<LinkPoll *>(guest + a);
        std::memset(p, 0, sizeof *p);
        for (int i = 0; i + 1 < g_local_n && i < 3; ++i) {
            const uint8_t mac[6] = {0x02, 0x53, 0x4c, 0x4f, 0x43, static_cast<uint8_t>(i + 2)};
            std::memcpy(p->mac[i + 1], mac, 6);
        }
        return g_local_open ? 1 : 0;
    }
    case LINK_OP_STEP: {
        if (!g_local_open) return 0;
        const uint8_t *send = guest + a;
        auto *out = reinterpret_cast<LinkSet *>(guest + b);
        out->bitmap = static_cast<uint16_t>((1u << g_local_n) - 1);
        out->pad = 0;
        out->round = g_local_round++;
        std::memset(out->data, 0, sizeof out->data);
        std::memcpy(out->data[0], send, kLinkSlot);
        const uint16_t host_flags = static_cast<uint16_t>(send[0] | send[1] << 8);
        for (int p = 1; p < g_local_n && p < 4; ++p) {
            uint8_t *d = out->data[p];
            std::memcpy(d, send, kLinkSlot);   // (the frame, the settings: as this game's)
            LocalChild &kid = g_local_kid[p];
            if (kid.need_profiles && (host_flags & 1) && send[2] == 0) kid.need_profiles = false;   // (chunk 0 came)
            uint16_t f = 0x8000;
            if (kid.need_profiles) f |= 1;
            else {
                f |= host_flags & 0x1000;
                if (!kid.counted) {
                    if (host_flags & 0x2000) { kid.counted = true; kid.raised = false; }
                    else if ((host_flags & 0x1000) || kid.raised) kid.raised = true;
                }
                if (kid.raised) f |= 0x4000;
                if ((host_flags & 0x4000) && !(host_flags & 0x2000)) f |= 0x4000;   // (a later re-sync -- the match loading: both raise it)
            }
            d[0] = static_cast<uint8_t>(f & 0xFF);
            d[1] = static_cast<uint8_t>(f >> 8);
            const LocalPad &pad = g_local_pad[p];
            d[6] = static_cast<uint8_t>(pad.keys & 0xFF);   // +6 keys
            d[7] = static_cast<uint8_t>(pad.keys >> 8);
            d[8] = d[9] = d[10] = 0;                         // +8 touch x, y, down: none
            LinkExt x;
            std::memcpy(&x, d + kLinkGameSize, sizeof x);
            x.stick_x = pad.sx; x.stick_y = pad.sy; x.cam_x = pad.cx; x.cam_y = pad.cy;
            std::memcpy(d + kLinkGameSize, &x, sizeof x);
        }
        return 1;
    }
    case LINK_OP_LEVEL: return -1;   // (no signal icon: nobody is on another Mac)
    case LINK_OP_ASK: return 1;
    default: return 0;
    }
}

int32_t netlink_guest(uint8_t *guest, uint32_t op, uint32_t a, uint32_t b) {
    if (g_local_n > 0) return local_guest(guest, op, a, b);
    switch (op) {
    case LINK_OP_ROLE:
        return L.role == NET_HOST ? LINK_ROLE_HOST : L.role == NET_CHILD ? LINK_ROLE_CHILD : LINK_ROLE_NONE;
    case LINK_OP_LOBBY: {
        if (L.role != NET_HOST) return 0;
        const bool was = L.lobby_open;
        L.lobby_open = a != 0;
        if (!L.lobby_open && was)   // recruiting stopped (play alone, quit): the unbooted are sent off
            for (Child &c : L.kids) if (c.used && !c.booted) drop(c, "was sent off (recruiting ended)");
        pump(0);
        // a test run of split screen: its players' games take a moment to start -- wait for them
        if (L.lobby_open && netlink_batch() && g_expect > 0) {
            const double give_up = now() + 60.0;
            while (seated_count() < g_expect && now() < give_up) pump(10);
            g_expect = 0;
        }
        auto *lobby = reinterpret_cast<LinkLobby *>(guest + b);
        std::memset(lobby, 0, sizeof *lobby);
        for (int i = 0; i < 3; ++i)
            if (L.kids[i].seated) {
                lobby->seat[i].taken = 1;
                std::memcpy(lobby->seat[i].mac, L.kids[i].mac, 6);
                std::memcpy(lobby->seat[i].profile, L.kids[i].profile, 0x16);
            }
        return 1 + seated_count();
    }
    case LINK_OP_BOOT:
        if (L.role != NET_HOST) return 0;
        L.lobby_open = false;
        for (Child &c : L.kids) if (c.seated) { c.booted = true; c.boot_sent = 0; }
        std::fprintf(stderr, "netlink: recruiting closed, %d player(s) booting\n", seated_count());
        pump(0);
        return 1;
    case LINK_OP_OPEN:
        if (L.role == NET_HOST && a == 3) {
            if (!L.ds_open) { L.ds_open = true; L.round = 0; L.own_have = false; for (bool &h : L.history_ok) h = false; }
            if (trace()) std::fprintf(stderr, "netlink: data sharing open (parent)\n");
        } else if (L.role == NET_CHILD && a == 4) {
            L.ds_wanted = true;
        }
        pump(0);
        return 1;
    case LINK_OP_ASK:
        g_ask = true;
        return 1;
    case LINK_OP_LEVEL: {
        // The DS's signal icon: only when a player is on another Mac (on this one there is no signal
        // to speak of), its bars from the worst round trip: the DS's four levels
        bool remote = false;
        double rtt = 0;
        if (L.role == NET_HOST) {
            for (const Child &c : L.kids)
                if (c.used && !loopback(c.addr)) { remote = true; rtt = std::max(rtt, (double)c.rtt_ms); }
        } else if (L.role == NET_CHILD) {
            remote = L.host_known && !loopback(L.host);
            rtt = L.rtt_ms;
        }
        static const int force = std::getenv("SM64DS_LINK_ICON") ? std::atoi(std::getenv("SM64DS_LINK_ICON")) : -2;   // (tests: as if remote, this rtt)
        if (force >= 0) { remote = true; rtt = force; }
        if (!remote) return -1;
        return rtt < 8 ? 3 : rtt < 20 ? 2 : rtt < 50 ? 1 : 0;
    }
    case LINK_OP_CLOSE:
        if (L.role == NET_HOST) {
            if (L.ds_open && trace()) std::fprintf(stderr, "netlink: data sharing closed (parent) at round %u\n", L.round);
            L.ds_open = false;
            for (Child &c : L.kids) if (c.member) drop(c, "was sent off (the host left data sharing)");
        } else if (L.role == NET_CHILD) {
            L.ds_wanted = false;
        }
        return 1;
    case LINK_OP_POLL: {
        pump(0);
        auto *p = reinterpret_cast<LinkPoll *>(guest + a);
        std::memset(p, 0, sizeof *p);
        if (L.role == NET_HOST) {
            for (int i = 0; i < 3; ++i) if (L.kids[i].member) std::memcpy(p->mac[i + 1], L.kids[i].mac, 6);
            return L.ds_open ? 1 : 0;
        }
        if (L.lost) return -1;
        p->aid = L.aid;
        return L.welcomed ? 1 : 0;
    }
    case LINK_OP_STEP: {
        const uint8_t *send = guest + a;
        auto *out = reinterpret_cast<LinkSet *>(guest + b);
        const double until = now() + wait_ms() / 1000.0;
        if (L.role == NET_HOST) {
            if (!L.ds_open) return 0;
            if (!L.own_have) { std::memcpy(L.own, send, kLinkSlot); L.own_have = true; }
            pump(0);
            // a test run has no clock to hold it to the others' pace: while a booted child is still
            // starting its game, wait for it (live, the 60 Hz clock and the game's own waits do)
            if (netlink_batch()) {
                const double give_up = now() + 60.0;
                auto starting = [] { for (const Child &c : L.kids) if (c.used && c.booted && !c.member) return true; return false; };
                while (starting() && now() < give_up) pump(5);
            }
            while (!host_try_finish(out)) {
                if (now() >= until) return 0;
                pump(1);
            }
            return 1;
        }
        if (L.role != NET_CHILD || !L.welcomed || L.lost) { pump(0); return 0; }
        if (!L.my_have) { std::memcpy(L.my_pkt, send, kLinkSlot); L.my_have = true; L.set_ready = false; }
        double resend = 0;
        for (;;) {
            if (now() >= resend) { child_send_pkt(); resend = now() + 0.004; }
            pump(1);
            if (L.set_ready) break;
            if (now() >= until || L.lost) return 0;
        }
        out->bitmap = L.set.bitmap;
        out->pad = 0;
        out->round = L.set.round;
        std::memcpy(out->data, L.set.data, sizeof out->data);
        ++L.my_round;
        L.my_have = false;
        L.set_ready = false;
        return 1;
    }
    default: return 0;
    }
}
void netlink_tick() { if (L.role != NET_NONE && g_local_n == 0) pump(0); }
