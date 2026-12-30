// The cartridge's sound archive (data/sound_data.sdat), read from the ROM image: its songs, their instrument banks and
// the banks' wave archives. Nothing is copied; an offset past the image reads as 0.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

struct SoundArchive {
    // the archive in a whole ROM image; false where there is none
    bool open(const std::vector<uint8_t> &rom) {
        d = rom.data();
        size = rom.size();
        const uint32_t fat = r32(0x48);
        uint32_t dir, id;
        if (!r32(0x40) || !find(0xF000, "data", true, dir) || !find(dir, "sound_data.sdat", false, id)) return false;
        return open_at(r32(fat + id * 8));
    }
    // ... in a file of its own (port/tests/battle_medley_test.cpp)
    bool open_file(const std::vector<uint8_t> &sdat) {
        d = sdat.data();
        size = sdat.size();
        return open_at(0);
    }

    uint32_t r8(size_t a) const { return a < size ? d[a] : 0; }
    uint32_t r16(size_t a) const { return r8(a) | r8(a + 1) << 8; }
    uint32_t r32(size_t a) const { return r16(a) | r16(a + 2) << 16; }

    // where song i's file is, a bank's, a wave archive's (0: none)
    uint32_t song(uint32_t i) const { return file(entry(0, i), "SSEQ"); }
    uint32_t bank(uint32_t i) const { return file(entry(2, i), "SBNK"); }
    uint32_t waves(uint32_t i) const { return file(entry(3, i), "SWAR"); }
    // song i's bank, and bank i's wave archive in slot 0-3 (numbers; 0xFFFF none)
    uint32_t song_bank(uint32_t i) const { const uint32_t e = entry(0, i); return e ? r16(e + 4) : 0xFFFF; }
    uint32_t bank_waves(uint32_t i, uint32_t slot) const { const uint32_t e = entry(2, i); return e && slot < 4 ? r16(e + 4 + 2 * slot) : 0xFFFF; }

    const uint8_t *d = nullptr;
    size_t size = 0;

private:
    bool open_at(uint32_t at) {
        sdat = at;
        if (sdat + size_t{0x40} > size || std::memcmp(d + sdat, "SDAT", 4)) return false;
        info = sdat + r32(sdat + 0x18);
        files = sdat + r32(sdat + 0x20);
        return true;
    }
    bool find(uint32_t dir_id, const char *name, bool want_dir, uint32_t &out) const {   // a name in one of the ROM's folders
        const uint32_t fnt = r32(0x40), dir = fnt + (dir_id & 0xFFF) * 8;
        uint32_t id = r16(dir + 4);
        for (size_t at = fnt + r32(dir); r8(at);) {
            const size_t len = r8(at) & 0x7F;
            const bool is_dir = r8(at) & 0x80;
            const bool same = std::strlen(name) == len && at + 1 + len <= size && !std::memcmp(d + at + 1, name, len);
            if (same && is_dir == want_dir) { out = is_dir ? r16(at + 1 + len) : id; return true; }
            at += 1 + len + (is_dir ? 2 : 0);
            if (!is_dir) ++id;
        }
        return false;
    }
    uint32_t entry(int kind, uint32_t i) const {   // an INFO record's entry i (0: none)
        const uint32_t tab = info + r32(info + 8 + kind * 4);
        const uint32_t off = i < r32(tab) ? r32(tab + 4 + i * 4) : 0;
        return off ? info + off : 0;
    }
    uint32_t file(uint32_t e, const char *magic) const {
        if (!e) return 0;
        const uint32_t at = sdat + r32(files + 12 + r16(e) * 16);
        return at + size_t{0x40} <= size && !std::memcmp(d + at, magic, 4) ? at : 0;
    }
    uint32_t sdat = 0, info = 0, files = 0;
};
