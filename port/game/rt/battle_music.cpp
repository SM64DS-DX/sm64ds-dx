// VS Battle's music. Two new songs can play on every Battle course in place of its own (snd7's set_song_swap): the
// pack's Battle theme (music/battle_theme.sseq + .sbnk) and the Mario medley, put together from the player's own
// cartridge (battle_medley.cpp). Both play on instruments whose sounds are the cartridge's, read from the ROM image,
// so they work on any course, whatever it has loaded.
#include "battle_music.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "../snd7.h"
#include "battle_medley.h"
#include "sound_archive.h"

const std::vector<uint8_t> &card_rom_bytes();   // card_rom.cpp

namespace {
constexpr uint32_t kVsSong = 0x4D;   // NCS_BGM_VSATHRETIC, the DS's VS courses' song
// the songs the Battle courses play: the VS courses', Castle Grounds outside / Bob-omb Battlefield / Whomp's Fortress,
// the castle (its courtyard), Hazy Maze Cave, Bowser's arena
constexpr uint32_t kReplaced[] = {kVsSong, 0x3A, 0x39, 0x3E, 0x42};

struct Song {
    bool tried = false, ok = false;
    std::vector<uint8_t> seq, bank;
};
SoundArchive g_sounds;
uint32_t g_prints[std::size(kReplaced)];   // the replaced songs' fingerprints
int g_prints_n;

uint32_t address(uint32_t at) { return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_sounds.d + at)); }

bool open_sounds() {   // false until the cartridge is read (the rules come from the first frame)
    static bool ok;
    if (ok || card_rom_bytes().empty() || !g_sounds.open(card_rom_bytes())) return ok;
    for (uint32_t id : kReplaced)
        if (const uint32_t f = g_sounds.song(id)) g_prints[g_prints_n++] = snd7::song_fingerprint(address(f + g_sounds.r32(f + 0x18)));
    return ok = true;
}
// a bank's link to one of the cartridge's wave archives
bool link(std::vector<uint8_t> &bank, int slot, uint32_t waves) {
    const uint32_t f = g_sounds.waves(waves);
    if (!f) return false;
    const uint32_t a = address(f);
    std::memcpy(bank.data() + 0x18 + 8 * slot, &a, 4);
    return true;
}
bool read_file(const char *name, const char *magic, std::vector<uint8_t> &out) {
    const char *dir = std::getenv("SM64DS_PACK_MUSIC");
    FILE *f = dir ? std::fopen((std::string(dir) + "/" + name).c_str(), "rb") : nullptr;
    if (!f) return false;
    for (int ch; (ch = std::fgetc(f)) != EOF;) out.push_back(static_cast<uint8_t>(ch));
    std::fclose(f);
    return out.size() > 0x40 && !std::memcmp(out.data(), magic, 4);
}
bool load_theme(Song &s) {   // its bank's wave archive 1 is the VS songs' own
    if (!read_file("battle_theme.sseq", "SSEQ", s.seq) || !read_file("battle_theme.sbnk", "SBNK", s.bank)) return false;
    std::memset(s.bank.data() + 0x18, 0, 32);
    return link(s.bank, 1, g_sounds.bank_waves(g_sounds.song_bank(kVsSong), 1));
}
bool build_medley(Song &s) {
    BattleMedley m;
    if (!battle_medley_build(g_sounds, m)) return false;
    for (int i = 0; i < 4; ++i) if (m.waves[i] >= 0 && !link(m.bank, i, m.waves[i])) return false;
    s.seq = std::move(m.seq);
    s.bank = std::move(m.bank);
    return true;
}
}   // namespace

void battle_music_pick(BattleMusic which) {
    static Song theme, medley;
    Song *s = which == BattleMusic::Theme ? &theme : which == BattleMusic::Medley ? &medley : nullptr;
    if (s && !s->tried && open_sounds()) {
        s->tried = true;
        s->ok = s == &theme ? load_theme(*s) : build_medley(*s);
        std::fprintf(stderr, "battle music: %s%s\n", s == &theme ? "the pack's theme" : "the medley", s->ok ? "" : " can't be had (each course's own song)");
    }
    const bool on = s && s->ok;
    snd7::set_song_swap(g_prints, on ? g_prints_n : 0, on ? s->seq.data() : nullptr, on ? s->bank.data() : nullptr);
}
