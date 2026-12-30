// Overlay loading on the host.
//
// On a DS, FS_LoadOverlay reads an overlay's code and data from the cartridge
// into RAM at its address, and FS_StartOverlay clears its BSS and runs its
// static initializers. On the host every overlay is linked in already and
// its data laid out (port/tools/rom_layout.py), so loading one means putting
// that data back the way the cartridge has it: each overlay's data block is
// snapshotted at boot, and FS_StartOverlay restores it and clears the BSS.
// (FS_LoadOverlay's own image read still runs; it lands in the DS RAM window,
// which the host does not use.) The SDK's FS_StartOverlay, which would call
// the ARM addresses in the overlay's initializer table, is renamed away in
// its TU (port/game/game.cmake).
//
// Then it runs the overlay's static-initializer list, as the SDK does: the
// entries the layout resolved to host functions -- the decomp's explicit
// __sinit_* functions (d_a_ply_methods.cpp's assigns the player's file
// handles) -- are called; an entry left as an ARM address belongs to a TU of
// real C++ globals, whose constructors the host ran at module start.
//
// Not yet: re-running those C++ constructors on a RE-load, and resetting
// src/-defined globals of overlay TUs.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <unordered_map>
#include <vector>

extern "C" int32_t __romlayout_table[];
// {word, overlay id, value} rows, ended by overlay -2 (port/tools/rom_layout.py):
// pointers into RAM that several overlays share, resolved for the one loaded
extern "C" int32_t __romlayout_fixups[];

namespace {
struct Region { uint8_t *d0, *d1, *b0, *b1; uint32_t ds_lo; std::vector<uint8_t> snap; };
std::unordered_map<int32_t, Region> g_ov;
// Which overlays are in RAM now, with their DS spans: loading one evicts any
// that share its RAM (FSOverlayInfoHeader: ram_address +4, ram_size +8,
// bss_size +0xC).
struct Span { uint32_t lo, hi; };
std::unordered_map<int32_t, Span> g_loaded;
}  // namespace

void overlay_init() {
    for (int32_t *e = __romlayout_table; e[0] != -2; e += 6) {
        if (e[0] < 0) continue;
        Region r;
        r.d0 = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(e[1]));
        r.d1 = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(e[2]));
        r.b0 = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(e[3]));
        r.b1 = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(e[4]));
        r.ds_lo = static_cast<uint32_t>(e[5]);
        r.snap.assign(r.d0, r.d1);
        g_ov[e[0]] = std::move(r);
    }
}

// An overlay not loaded, its data put back as the cartridge has it: another overlay over the same RAM mirrored its own
// data over this copy (below) -- what a scene leaving that RAM's overlays must undo when the next scene reads this one's
// data before loading it (game_rt.cpp sm64ds_vs_ovl_unload: VS on an adventure map, the hall's overlay 75 under the
// course's object overlays -- the results' scene's profile was another overlay's code; and the hostfix on
// LoadLevelOverlays, VS: overlay 79's data, for Battle's Bullet Bill, wherever 79 isn't loaded -- Hazy Maze Cave's 80 had
// mirrored over it and the Bill's profile was 80's data)
extern "C" void overlay_restore_data(int32_t id) {
    if (g_loaded.count(id)) return;
    auto it = g_ov.find(id);
    if (it == g_ov.end()) return;
    std::memcpy(it->second.d0, it->second.snap.data(), it->second.snap.size());
}

extern "C" void FS_StartOverlay(void *info) {
    const int32_t id = *static_cast<int32_t *>(info);       // FSOverlayInfoHeader.id
    {
        const uint32_t *h = static_cast<const uint32_t *>(info);
        const Span sp{h[1], h[1] + h[2] + h[3]};
        for (auto i = g_loaded.begin(); i != g_loaded.end();)
            i = (i->first != id && i->second.lo < sp.hi && sp.lo < i->second.hi) ? g_loaded.erase(i) : std::next(i);
        g_loaded[id] = sp;
    }
    auto it = g_ov.find(id);
    if (it == g_ov.end()) return;                            // no data the game references
    Region &r = it->second;
    std::memcpy(r.d0, r.snap.data(), r.snap.size());
    if (r.b1 > r.b0) std::memset(r.b0, 0, static_cast<size_t>(r.b1 - r.b0));

    // pointers elsewhere that mean "this overlay's object at that address" now;
    // and this overlay's own words, just restored to their defaults, that point
    // into an overlay already loaded (the stage's minimap icon table into the
    // HUD overlay, loaded first: Yoshi's map icon was another overlay's bytes)
    unsigned fixed = 0;
    for (int32_t *f = __romlayout_fixups; f[1] != -2; f += 3) {
        uint8_t *w = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(f[0]));
        if (f[1] == id || (w >= r.d0 && w < r.d1 && g_loaded.count(f[1]))) {
            *reinterpret_cast<int32_t *>(w) = f[2];
            ++fixed;
        }
    }

    // The DS has one RAM, where overlays that share addresses take turns; the
    // host gives each its own copy. Code outside an overlay names an object in
    // that RAM after ONE of the overlays relocs.txt lists for it (Goomboss's
    // material animation as ov010's, the player's level words as ov055's), so
    // that name must see whichever overlay is loaded: mirror this overlay's data
    // over every other copy of the same addresses. (Each restores its own
    // snapshot when it loads.)
    for (auto &kv : g_ov) {
        if (kv.first == id) continue;
        Region &o = kv.second;
        const uint32_t lo = std::max(r.ds_lo, o.ds_lo);
        const uint32_t hi = std::min(r.ds_lo + static_cast<uint32_t>(r.d1 - r.d0),
                                     o.ds_lo + static_cast<uint32_t>(o.d1 - o.d0));
        if (lo < hi) std::memcpy(o.d0 + (lo - o.ds_lo), r.d0 + (lo - r.ds_lo), hi - lo);
    }

    // FSOverlayInfoHeader: sinit_init at +0x10, sinit_init_end at +0x14 (DS addresses)
    const uint32_t *hdr = static_cast<const uint32_t *>(info);
    const uint32_t s0 = hdr[4], s1 = hdr[5];
    const uint32_t size = static_cast<uint32_t>(r.d1 - r.d0);
    if (s1 <= s0 || s0 < r.ds_lo || s1 > r.ds_lo + size) {
        if (std::getenv("GAME_OVERLAY_TRACE")) std::fprintf(stderr, "overlay %d: %u pointers fixed\n", id, fixed);
        return;
    }
    const uint32_t *list = reinterpret_cast<const uint32_t *>(r.d0 + (s0 - r.ds_lo));
    unsigned called = 0, skipped = 0;
    for (uint32_t i = 0; i < (s1 - s0) / 4; ++i) {
        const uint32_t fn = list[i];
        if (fn == 0) continue;
        if (fn >= 0x01000000u) { ++skipped; continue; }      // an ARM address: not a host function
        reinterpret_cast<void (*)(void)>(static_cast<uintptr_t>(fn))();
        ++called;
    }
    static const bool trace = std::getenv("GAME_OVERLAY_TRACE") != nullptr;
    if (trace)
        std::fprintf(stderr, "overlay %d: %u pointers fixed, %u initializers run, %u left to the host's constructors\n", id,
                     fixed, called, skipped);
}
