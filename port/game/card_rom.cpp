// The cartridge's ROM, read from the player's dump.
//
// On a DS the boot firmware copies the ROM header to main RAM (0x027FFE00)
// before the game starts -- the SDK's file system finds the file-name and
// allocation tables through it -- and the game reads the cartridge through
// the card controller (commands at 0x040001A8, data at 0x04100010, often by
// DMA). The host does the firmware's copy at boot and serves reads at the
// SDK's own seam: CARDi_ReadRom (src/) still claims the card and records the
// transfer; its two hardware halves are here --
//   CARDi_TryReadCardDma   "start a card DMA now": never, on the host
//   CARDi_ReadRomSyncCore  the read itself: a copy out of the image, then
//                          CARDi_ReadEnd (src/), the original completion
//                          (release the card, wake waiters, the callback).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

extern "C" {
void CARDi_ReadEnd(void);
}

namespace {
std::vector<uint8_t> g_rom;

struct CardCommonView {          // include/nitro/card/card_common.h CARDiCommon, its head
    void *cmd;
    int32_t command;
    int32_t lock_owner, lock_ref;
    uint16_t lock_queue, pad12;
    int32_t lock_target;
    uint32_t src, dst, len;
};
}  // namespace

const std::vector<uint8_t> &card_rom_bytes() { return g_rom; }   // (rom_fill.cpp)

// Boot: load the dump named by SM64DS_ROM and do the firmware's header copy.
bool card_rom_init() {
    const char *path = std::getenv("SM64DS_ROM");
    if (!path) {
        std::fprintf(stderr, "card_rom: SM64DS_ROM is not set -- the game cannot read its cartridge\n");
        return false;
    }
    FILE *f = std::fopen(path, "rb");
    if (!f) {
        std::fprintf(stderr, "card_rom: cannot open %s\n", path);
        return false;
    }
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    g_rom.resize(static_cast<size_t>(size));
    const size_t got = std::fread(g_rom.data(), 1, g_rom.size(), f);
    std::fclose(f);
    if (got != g_rom.size() || g_rom.size() < 0x200) {
        std::fprintf(stderr, "card_rom: short read of %s\n", path);
        return false;
    }
    std::memcpy(reinterpret_cast<void *>(0x027FFE00u), g_rom.data(), 0x160);   // HW_ROM_HEADER_BUF
    std::fprintf(stderr, "card_rom: %s, %zu bytes\n", path, g_rom.size());
    return true;
}

// The fixes to the game's own data files (rom_patch.cpp). Only once rom_fill() is done: they use the C library, and
// some of it is the game's own (vsnprintf, cstd4.cpp), which has no data to work from in the build to share before then.
void card_rom_patch() {
    void rom_patch(std::vector<uint8_t> &rom);
    rom_patch(g_rom);
}

extern "C" {
int CARDi_TryReadCardDma(void *) { return 0; }

void CARDi_ReadRomSyncCore(void *common) {
    auto *c = static_cast<CardCommonView *>(common);
    const uint32_t src = c->src, len = c->len;
    uint8_t *dst = reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(c->dst));
    if (src < g_rom.size()) {
        const uint32_t n = static_cast<uint32_t>(std::min<size_t>(len, g_rom.size() - src));
        std::memcpy(dst, g_rom.data() + src, n);
        if (n < len) std::memset(dst + n, 0xFF, len - n);    // past the end: open bus
    } else {
        std::memset(dst, 0xFF, len);
    }
    CARDi_ReadEnd();
}
}
