// The game's ROM data, filled in from the player's own cartridge dump at start.
//
// port/tools/rom_layout.py lays out the data the game's code references -- each module's
// data region in the ROM's own layout -- as wasm assembly. Built with --no-rom-bytes (the
// build to share), the ROM's own bytes there are zeros: only the pointers the link resolves
// are kept, and a map marks them. Here, once card_rom_init() has read the player's dump, the
// main ARM9 code and its ITCM/DTCM sections and every overlay are read out of it --
// decompressed as the DS's loader does (ndspy's codeCompression.decompress, mirrored) -- and
// every word the map leaves to the ROM is copied into place. A checksum of those bytes per
// region, taken from the dump the build was made from, tells a wrong or damaged dump apart.
//
// Runs before overlay_init(), which snapshots the overlays' data for FS_StartOverlay.
// SM64DS_ROMFILL_VERIFY=1 (a build WITH the ROM bytes): zero those words first, refill them,
// and compare with what the build had -- the proof the fill is exact.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <utility>
#include <vector>

extern "C" int32_t __romlayout_fill[];   // {module, d0, d1, DS lo, pointer map, checksum}..., module -2 ends
const std::vector<uint8_t> &card_rom_bytes();   // card_rom.cpp

namespace {
uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24; }

// Code compression (backwards LZ), as ndspy's codeCompression.decompress reads it
bool code_decompress(const std::vector<uint8_t> &in, std::vector<uint8_t> &out) {
    const size_t n = in.size();
    int appended = -1;
    for (int amt = 0; amt < 0x20; amt += 4) {
        if (n < static_cast<size_t>(amt) + 8) break;
        const uint32_t cl = rd32(&in[n - amt - 8]);
        if ((cl >> 24) < 8 || (cl & 0xFFFFFF) > n) continue;
        appended = amt;
        break;
    }
    if (appended < 0) { out = in; return true; }   // not compressed
    std::vector<uint8_t> data(in.begin(), in.end() - appended);
    const size_t L = data.size();
    if (L >= 4 && rd32(&data[L - 4]) == 0) { out = data; return true; }   // (ndspy: extra size 0, stored as is)
    const uint32_t cl = rd32(&data[L - 8]), extra = rd32(&data[L - 4]);
    const uint32_t header_len = cl >> 24;
    size_t comp_len = cl & 0xFFFFFF;
    if (comp_len >= L) comp_len = L;
    if (header_len > comp_len) return false;
    const size_t pass = L - comp_len;
    const uint8_t *comp = data.data() + pass;
    const size_t comp_size = comp_len - header_len;
    std::vector<uint8_t> dec(L + extra - pass);
    const size_t dec_len = dec.size();
    size_t cur = 0, rb = 0;
    uint8_t flags = 0, mask = 1;
    auto C = [&](size_t i) -> int { return i < comp_size ? comp[comp_size - 1 - i] : -1; };
    while (cur < dec_len) {
        if (mask == 1) {
            const int f = C(rb++);
            if (f < 0) return false;
            flags = static_cast<uint8_t>(f);
            mask = 0x80;
        } else {
            mask >>= 1;
        }
        if (flags & mask) {
            const int b1 = C(rb++), b2 = C(rb++);
            if (b1 < 0 || b2 < 0) return false;
            const size_t len = (b1 >> 4) + 3;
            size_t disp = (((b1 & 0xF) << 8) | b2) + 3;
            if (disp > cur) {
                if (cur < 2) return false;
                disp = 2;
            }
            size_t bi = cur - disp;
            for (size_t k = 0; k < len && cur < dec_len; ++k) {
                const uint8_t v = dec[dec_len - 1 - bi++];
                dec[dec_len - 1 - cur++] = v;
            }
        } else {
            const int v = C(rb++);
            if (v < 0) return false;
            dec[dec_len - 1 - cur++] = static_cast<uint8_t>(v);
        }
    }
    out.assign(data.begin(), data.begin() + pass);
    out.insert(out.end(), dec.begin(), dec.end());
    out.insert(out.end(), in.end() - appended, in.end());
    return true;
}

struct Image { uint32_t base = 0; std::vector<uint8_t> bytes; };

// The modules as rom_layout.py's ndspy reads them: the ARM9 (its first, implicit section; ITCM
// at 0x01FF8000 and DTCM from its copy table) and each ARM9 overlay
bool load_images(const std::vector<uint8_t> &rom, std::unordered_map<int32_t, Image> &img) {
    if (rom.size() < 0x200) return false;
    const uint8_t *h = rom.data();
    const uint32_t a9_off = rd32(h + 0x20), a9_ram = rd32(h + 0x28), a9_len = rd32(h + 0x2C);
    const uint32_t fat_off = rd32(h + 0x48), fat_len = rd32(h + 0x4C), ovt_off = rd32(h + 0x50), ovt_len = rd32(h + 0x54);
    const uint32_t settings_ptr = rd32(h + 0x70);
    if (static_cast<uint64_t>(a9_off) + a9_len > rom.size() || static_cast<uint64_t>(fat_off) + fat_len > rom.size() ||
        static_cast<uint64_t>(ovt_off) + ovt_len > rom.size())
        return false;
    std::vector<uint8_t> a9;
    if (!code_decompress(std::vector<uint8_t>(h + a9_off, h + a9_off + a9_len), a9)) return false;
    // the code settings: {copy table begin, end, data begin}
    if (!settings_ptr || settings_ptr - a9_ram - 4 + 4 > a9.size()) return false;
    const uint32_t settings = rd32(&a9[settings_ptr - a9_ram - 4]) - a9_ram;
    if (settings + 12 > a9.size()) return false;
    const uint32_t ct_begin = rd32(&a9[settings]) - a9_ram, ct_end = rd32(&a9[settings + 4]) - a9_ram;
    uint32_t data_begin = rd32(&a9[settings + 8]) - a9_ram;
    if (data_begin > a9.size() || ct_end > a9.size() || ct_begin > ct_end) return false;
    img[-1] = Image{a9_ram, std::vector<uint8_t>(a9.begin(), a9.begin() + data_begin)};
    for (uint32_t p = ct_begin; p + 12 <= ct_end; p += 12) {
        const uint32_t ram = rd32(&a9[p]), size = rd32(&a9[p + 4]);
        if (static_cast<uint64_t>(data_begin) + size > a9.size()) return false;
        const int32_t code = ram == 0x01FF8000u ? -3 : (ram == 0x027E0000u || ram == 0x023C0000u) ? -4 : 0;
        if (code && !img.count(code)) img[code] = Image{ram, std::vector<uint8_t>(a9.begin() + data_begin, a9.begin() + data_begin + size)};
        data_begin += size;
    }
    for (uint32_t e = 0; e + 32 <= ovt_len; e += 32) {
        const uint8_t *o = h + ovt_off + e;
        const uint32_t id = rd32(o), ram = rd32(o + 4), file = rd32(o + 24), flags = rd32(o + 28);
        if (static_cast<uint64_t>(file) * 8 + 8 > fat_len) return false;
        const uint32_t s = rd32(h + fat_off + file * 8), t = rd32(h + fat_off + file * 8 + 4);
        if (t < s || t > rom.size()) return false;
        std::vector<uint8_t> d(h + s, h + t);
        Image im{ram, {}};
        if ((flags >> 24) & 1) {
            if (!code_decompress(d, im.bytes)) return false;
        } else {
            im.bytes = std::move(d);
        }
        img[static_cast<int32_t>(id)] = std::move(im);
    }
    return true;
}
}  // namespace

// Each pointer word the link resolved (its map bit set), by its address here, with the ROM's own word there: the
// DS address it held on the DS. Kept by rom_fill for sm64ds_ds_word, sorted by address (made once, at start).
static std::vector<std::pair<uint32_t, uint32_t>> g_ds_pointer_words;

// Fill the ROM's own bytes into the laid-out data. False: the dump is not the one the game
// was built for (a message says which region disagrees).
bool rom_fill() {
    const std::vector<uint8_t> &rom = card_rom_bytes();
    std::unordered_map<int32_t, Image> img;
    if (!load_images(rom, img)) {
        std::fprintf(stderr, "rom_fill: this dump's code could not be read (not a Super Mario 64 DS cartridge?)\n");
        return false;
    }
    static const bool verify = std::getenv("SM64DS_ROMFILL_VERIFY") != nullptr;
    size_t regions = 0, words = 0, bad_regions = 0, mismatched = 0;
    for (int32_t *e = __romlayout_fill; e[0] != -2; e += 6) {
        uint8_t *d0 = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(e[1]));
        uint8_t *d1 = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(e[2]));
        const uint32_t lo = static_cast<uint32_t>(e[3]);
        const uint8_t *pm = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(e[4]));
        const uint32_t want = static_cast<uint32_t>(e[5]);
        const size_t span = static_cast<size_t>(d1 - d0);
        auto it = img.find(e[0]);
        if (it == img.end()) {
            std::fprintf(stderr, "rom_fill: module %d is not in this dump\n", e[0]);
            ++bad_regions;
            continue;
        }
        const Image &im = it->second;
        std::vector<uint8_t> had;
        if (verify) {
            had.assign(d0, d1);
            for (size_t wi = 0; wi * 4 < span; ++wi)
                if (!(pm[wi >> 3] >> (wi & 7) & 1)) std::memset(d0 + wi * 4, 0, std::min<size_t>(4, span - wi * 4));
        }
        uint32_t hsh = 0x811C9DC5u;
        for (size_t wi = 0; wi * 4 < span; ++wi) {
            if (pm[wi >> 3] >> (wi & 7) & 1) {
                const uint64_t src = static_cast<uint64_t>(lo) + wi * 4 - im.base;
                if (src + 4 <= im.bytes.size())
                    g_ds_pointer_words.emplace_back(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(d0 + wi * 4)), rd32(&im.bytes[src]));
                continue;
            }
            const size_t n = std::min<size_t>(4, span - wi * 4);
            const uint64_t src = static_cast<uint64_t>(lo) + wi * 4 - im.base;
            for (size_t k = 0; k < n; ++k) {
                const uint8_t b = src + k < im.bytes.size() ? im.bytes[src + k] : 0;
                d0[wi * 4 + k] = b;
                hsh = (hsh ^ b) * 0x01000193u;
            }
            ++words;
        }
        ++regions;
        if (hsh != want) {
            std::fprintf(stderr, "rom_fill: module %d's data differs from the game this was built for\n", e[0]);
            ++bad_regions;
        }
        if (verify)
            for (size_t i = 0; i < span; ++i) mismatched += had[i] != d0[i];
    }
    std::sort(g_ds_pointer_words.begin(), g_ds_pointer_words.end());
    std::fprintf(stderr, "rom_fill: %zu regions, %zu words from the dump%s\n", regions, words, bad_regions ? " -- WRONG DUMP" : "");
    if (verify) std::fprintf(stderr, "rom_fill verify: %zu bytes differ from the built-in data\n", mismatched);
    return bad_regions == 0;
}

// The word the DS holds at p, for game code that reads past the end of a table into whatever lies
// next to it (an out-of-range index the DS shrugs off). A word the fill copied is the ROM's own and
// reads as it stands. A pointer the link resolved holds this build's address instead of the DS's,
// which moves whenever any static data does: read there, it made the game's result depend on the
// build's memory layout. It reads as the ROM's own word (the DS address), as on the DS. p outside
// the laid-out data: its own word. SM64DS_DS_WORD_TRACE=1: each pointer word read so, on stderr.
extern "C" uint32_t sm64ds_ds_word(const void *p) {
    const uint32_t a = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p)) & ~3u;
    const uint32_t own = *reinterpret_cast<const uint32_t *>(static_cast<uintptr_t>(a));
    const auto it = std::lower_bound(g_ds_pointer_words.begin(), g_ds_pointer_words.end(), std::make_pair(a, 0u));
    if (it == g_ds_pointer_words.end() || it->first != a) return own;
    static const bool trace = std::getenv("SM64DS_DS_WORD_TRACE") != nullptr;
    if (trace) std::fprintf(stderr, "ds_word: %08x here, %08x on the DS\n", own, it->second);
    return it->second;
}

// SM64DS_REGION_HASH=frame (debugging): at that frame, a checksum of each laid-out data region as
// it stands -- a build with the ROM's bytes and one filled from the dump compared
void rom_fill_hash_regions(unsigned frame) {
    static const long at = std::getenv("SM64DS_REGION_HASH") ? std::atol(std::getenv("SM64DS_REGION_HASH")) : -1;
    if (at < 0 || static_cast<long>(frame) != at) return;
    for (int32_t *e = __romlayout_fill; e[0] != -2; e += 6) {
        const uint8_t *d0 = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(e[1]));
        const uint8_t *d1 = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(e[2]));
        const uint8_t *pm = reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(e[4]));
        uint32_t h = 0x811C9DC5u;   // the ROM's words only (the pointers differ between builds' layouts)
        for (size_t wi = 0; wi * 4 < static_cast<size_t>(d1 - d0); ++wi) {
            if (pm[wi >> 3] >> (wi & 7) & 1) continue;
            for (size_t k = 0; k < 4 && wi * 4 + k < static_cast<size_t>(d1 - d0); ++k) h = (h ^ d0[wi * 4 + k]) * 0x01000193u;
        }
        std::fprintf(stderr, "regionhash %u module %d: %08x\n", frame, e[0], h);
    }
}
