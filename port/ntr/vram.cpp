// VRAM banks and their mapping (VRAMCNT_A..I, 0x04000240..0x04000249).
//
// The DS has nine physical VRAM banks. VRAMCNT maps each into a CPU-visible
// window -- LCDC, or an engine's BG/OBJ area at an offset -- or into a role
// the CPU cannot address at all: texture slots, texture-palette slots,
// extended palettes. Games upload through one window and draw through
// another (textures: written via LCDC, then the bank becomes a texture slot;
// 2D: written via LCDC or the engine window, read by the engine).
//
// The host's VRAM is flat memory, so a bank's bytes live at ONE address --
// its storage. When VRAMCNT moves a bank to a different CPU window, its bytes
// are copied there and that becomes its storage; a non-CPU role leaves them
// where they are. The 3D engine reaches texture and palette slots through
// whichever bank is mapped to them (vram_tex / vram_pltt). Remapping happens
// at scene setup, so the copies cost nothing that matters.
//
// Mapping table: GBATEK, "DS Memory Control - VRAM".
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ntr/mmio.h"

namespace ntr {
namespace {

enum Role { NONE, CPU, TEX, PLTT, BG_EXT_A, OBJ_EXT_A, BG_EXT_B, OBJ_EXT_B };

struct Bank {
    uint32_t size, lcdc;
    uint32_t storage;          // where its bytes are
    Role role = NONE;
    uint32_t slot = 0;         // TEX: slot 0-3; PLTT: first 16K palette slot
};

Bank g_bank[9] = {
    {0x20000, 0x06800000, 0x06800000}, {0x20000, 0x06820000, 0x06820000},
    {0x20000, 0x06840000, 0x06840000}, {0x20000, 0x06860000, 0x06860000},
    {0x10000, 0x06880000, 0x06880000}, {0x04000, 0x06890000, 0x06890000},
    {0x04000, 0x06894000, 0x06894000}, {0x08000, 0x06898000, 0x06898000},
    {0x04000, 0x068A0000, 0x068A0000},
};

// VRAMCNT register byte -> bank index (0x247 is WRAMCNT, not VRAM)
int bank_of(uint32_t reg) {
    static const int map[10] = {0, 1, 2, 3, 4, 5, 6, -1, 7, 8};
    return reg < 10 ? map[reg] : -1;
}

void map_bank(int b, uint8_t v) {
    Bank &k = g_bank[b];
    static const bool trace = std::getenv("NTR_VRAM_TRACE") != nullptr;   // debugging
    if (trace) std::fprintf(stderr, "vramcnt %c = %02x (storage %08x)\n", "ABCDEFGHI"[b], v, k.storage);
    const unsigned mst = v & 7, ofs = (v >> 3) & 3;
    uint32_t cpu = 0;
    k.role = NONE;
    if (v & 0x80) {
        switch (b) {
        case 0: case 1:                                    // A, B
            if (mst == 0) cpu = k.lcdc;
            else if (mst == 1) cpu = 0x06000000 + 0x20000 * ofs;
            else if (mst == 2) cpu = 0x06400000 + 0x20000 * (ofs & 1);
            else if (mst == 3) { k.role = TEX; k.slot = ofs; }
            break;
        case 2: case 3:                                    // C, D
            if (mst == 0) cpu = k.lcdc;
            else if (mst == 1) cpu = 0x06000000 + 0x20000 * ofs;
            else if (mst == 3) { k.role = TEX; k.slot = ofs; }
            else if (mst == 4) cpu = b == 2 ? 0x06200000 : 0x06600000;
            break;                                         // mst 2: ARM7 WRAM
        case 4:                                            // E
            if (mst == 0) cpu = k.lcdc;
            else if (mst == 1) cpu = 0x06000000;
            else if (mst == 2) cpu = 0x06400000;
            else if (mst == 3) { k.role = PLTT; k.slot = 0; }
            else if (mst == 4) k.role = BG_EXT_A;
            break;
        case 5: case 6: {                                  // F, G
            const uint32_t off = 0x4000 * (ofs & 1) + 0x10000 * (ofs >> 1);
            if (mst == 0) cpu = k.lcdc;
            else if (mst == 1) cpu = 0x06000000 + off;
            else if (mst == 2) cpu = 0x06400000 + off;
            else if (mst == 3) { k.role = PLTT; k.slot = off / 0x4000; }
            else if (mst == 4) { k.role = BG_EXT_A; k.slot = (ofs & 1) * 2; }
            else if (mst == 5) k.role = OBJ_EXT_A;
            break;
        }
        case 7:                                            // H
            if (mst == 0) cpu = k.lcdc;
            else if (mst == 1) cpu = 0x06200000;
            else if (mst == 2) k.role = BG_EXT_B;
            break;
        case 8:                                            // I
            if (mst == 0) cpu = k.lcdc;
            else if (mst == 1) cpu = 0x06208000;
            else if (mst == 2) cpu = 0x06600000;
            else if (mst == 3) k.role = OBJ_EXT_B;
            break;
        }
    }
    if (cpu) {
        k.role = CPU;
        if (cpu != k.storage) {
            std::memmove(reinterpret_cast<void *>(static_cast<uintptr_t>(cpu)),
                         reinterpret_cast<const void *>(static_cast<uintptr_t>(k.storage)), k.size);
            k.storage = cpu;
        }
    }
}

}  // namespace

void vram_cnt_write(uint32_t addr, uint64_t value, unsigned width) {
    for (unsigned i = 0; i < width; ++i) {
        const int b = bank_of(addr - 0x04000240u + i);
        if (b >= 0) map_bank(b, static_cast<uint8_t>(value >> (8 * i)));
    }
}

// Texture slot space (4 x 128K): the bytes at `off`, and how many follow
// contiguously (adjacent slots whose banks happen to be adjacent count).
const uint8_t *vram_tex(uint32_t off, int32_t *len) {
    const uint32_t slot = off >> 17, within = off & 0x1FFFF;
    const Bank *k = nullptr;
    for (const Bank &b : g_bank)
        if (b.role == TEX && b.slot == slot) k = &b;
    if (!k) { *len = 0; return nullptr; }
    uint32_t n = k->size - within;
    for (uint32_t s = slot + 1, at = k->storage + k->size; s < 4; ++s, at += 0x20000) {
        const Bank *nk = nullptr;
        for (const Bank &b : g_bank)
            if (b.role == TEX && b.slot == s) nk = &b;
        if (!nk || nk->storage != at) break;
        n += nk->size;
    }
    *len = static_cast<int32_t>(n);
    return reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(k->storage + within));
}

// Texture palette space (6 x 16K slots): the bytes at `off`, and how many
// follow contiguously. The slots are one address space on the hardware, so a
// palette may run from bank E into F (slot 4) and G (slot 5): the game's
// allocator hands out palettes from the top of a 96K window, and Bowser's
// 0xF00-byte one straddles E/F. Adjacent slots whose banks are adjacent in
// storage (E, F, G are, at their LCDC addresses) count, as for vram_tex.
const uint8_t *vram_pltt(uint32_t off, int32_t *len) {
    const uint32_t slot = off >> 14;
    for (const Bank &b : g_bank) {
        if (b.role != PLTT) continue;
        const uint32_t first = b.slot, count = b.size / 0x4000;
        if (slot >= first && slot < first + count) {
            const uint32_t within = off - first * 0x4000;
            uint32_t n = b.size - within;
            for (uint32_t s = first + count, at = b.storage + b.size; s < 6;) {
                const Bank *nk = nullptr;
                for (const Bank &c : g_bank)
                    if (c.role == PLTT && c.slot == s) nk = &c;
                if (!nk || nk->storage != at) break;
                n += nk->size;
                s += nk->size / 0x4000;
                at += nk->size;
            }
            *len = static_cast<int32_t>(n);
            return reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(b.storage + within));
        }
    }
    *len = 0;
    return nullptr;
}

// Extended palettes (8 KB slots of 16 x 256 colours). Engine A's BG slots
// 0-3 live in bank E (all four) or F/G (two each, from the bank's slot);
// engine B's in bank H. OBJ extended palettes: F/G for A, I for B.
const uint8_t *vram_bg_ext_pltt(int engine, int slot) {
    for (const Bank &b : g_bank) {
        const bool a_role = b.role == BG_EXT_A, b_role = b.role == BG_EXT_B;
        if ((engine == 0 && !a_role) || (engine == 1 && !b_role)) continue;
        const uint32_t first = &b == &g_bank[4] || &b == &g_bank[7] ? 0 : b.slot;
        const uint32_t count = b.size / 0x2000;
        if (static_cast<uint32_t>(slot) >= first && static_cast<uint32_t>(slot) < first + count)
            return reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(b.storage + (slot - first) * 0x2000));
    }
    return nullptr;
}

const uint8_t *vram_obj_ext_pltt(int engine) {
    for (const Bank &b : g_bank)
        if ((engine == 0 && b.role == OBJ_EXT_A) || (engine == 1 && b.role == OBJ_EXT_B))
            return reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(b.storage));
    return nullptr;
}

// A bank's bytes, for the VRAM display mode and display capture (banks A-D).
const uint8_t *vram_bank(int index) {
    return index >= 0 && index < 9 ? reinterpret_cast<const uint8_t *>(static_cast<uintptr_t>(g_bank[index].storage))
                                    : nullptr;
}

// Where display capture may write bank A-D: only a bank mapped to LCDC
// receives it (GBATEK: the destination "must be allocated to LCDC"); mapped
// anywhere else -- a texture slot, say -- the capture goes nowhere.
uint8_t *vram_capture_target(int bank) {
    if (bank < 0 || bank > 3) return nullptr;
    const Bank &b = g_bank[bank];
    if (b.role != CPU || b.storage != b.lcdc) return nullptr;
    return reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(b.storage));
}

void vram_dump() {
    static const char *roles[] = {"-", "CPU", "TEX", "PLTT", "BGEXT_A", "OBJEXT_A", "BGEXT_B", "OBJEXT_B"};
    for (int b = 0; b < 9; ++b)
        std::fprintf(stderr, "vram %c: %s slot %u storage %08x\n", "ABCDEFGHI"[b], roles[g_bank[b].role],
                     g_bank[b].slot, g_bank[b].storage);
}

}  // namespace ntr
