// The ARM7's half of the PXI link, high-level.
//
// On a DS the second CPU runs its own program (arm7.bin, not part of this
// decomp): sound, the touch screen, the RTC, power management, the card and
// Wi-Fi. The ARM9 talks to it through the PXI FIFO -- 32-bit words of
// {tag:5, err:1, data:26} -- and a shared work area in main RAM. The host has
// no ARM7, so this answers the ARM9 the way arm7.bin does, one PXI tag (one
// subsystem) at a time, as the game exercises them.
//
// The SPI-attached devices (touch panel, power management, NVRAM, mic) share
// one command format: a command is one or more words, the first with the
// START bit (25), the last with the END bit (24), the command number in bits
// 8-14; the ARM7 answers END | command << 8 | result (0 = success) once the
// last word is in.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "ntr/mmio.h"
#include "types.h"
#include "nitro/card/card_common.h"
#include "snd7.h"

namespace {
enum : unsigned {
    TAG_NVRAM = 4, TAG_RTC = 5, TAG_TOUCH = 6, TAG_SOUND = 7, TAG_PM = 8, TAG_MIC = 9, TAG_FS = 11,
};
constexpr uint32_t SPI_START = 1u << 25, SPI_END = 1u << 24;

// OS system work (main RAM 0x027ffc00): +0x388 the ARM9's listening tags,
// +0x38c the ARM7's. PXI_IsCallbackReady(tag, ARM7) tests the latter.
inline volatile uint32_t &arm7_ready() { return *reinterpret_cast<volatile uint32_t *>(0x027ffc00u + 0x38c); }
inline volatile uint16_t &shared16(uint32_t a) { return *reinterpret_cast<volatile uint16_t *>(a); }

const char *tag_name(unsigned tag) {
    static const char *names[] = {"EX", "USER0", "USER1", "SYSTEM", "NVRAM", "RTC", "TOUCH", "SOUND",
                                  "PM", "MIC", "WM", "FS", "OS", "CTRDG", "CARD", "WVR", "CTRDG_Ex"};
    return tag < sizeof names / sizeof *names ? names[tag] : "?";
}

void reply(unsigned tag, uint32_t data) { ntr::pxi_reply(tag | (data << 6)); }

// ---- the touch screen ----------------------------------------------------------
// A sample is x:12 | y:12 | touch:1 | validity:2, as two halfwords at
// 0x027fffaa / 0x027fffac. Until the host feeds real input: not touched.
struct Touch { uint16_t x = 0, y = 0; bool down = false; } g_touch;

// The panel's raw scale: 16 ADC steps per screen dot, the calibration below.
constexpr unsigned TP_RAW_PER_DOT = 16;

void write_touch_sample() {
    const uint32_t rx = g_touch.x * TP_RAW_PER_DOT + TP_RAW_PER_DOT / 2, ry = g_touch.y * TP_RAW_PER_DOT + TP_RAW_PER_DOT / 2;
    const uint32_t v = (rx & 0xFFFu) | ((ry & 0xFFFu) << 12) | ((g_touch.down ? 1u : 0u) << 24);
    shared16(0x027fffaa) = static_cast<uint16_t>(v);
    shared16(0x027fffac) = static_cast<uint16_t>(v >> 16);
}

// Auto-sampling (TP_RequestAutoSamplingStartAsync): command 1 starts it at
// `frequency` samples per frame, command 2 stops it. Each sample is written to
// the shared halfwords and announced with an AUTO_SAMPLING notice (0x10 in the
// command field), which TPi_TpCallback files into the game's sample ring.
unsigned g_touch_auto;      // samples per frame, 0 = off

// The power chip's control register: the amplifier (bit 0) and the two backlights (2 the bottom screen's, 3 the top's),
// on as a DS starts. The game asks for it once, at its start (func_020196cc): the pause menu's BACKLIGHT comes from it.
// Unanswered, the word it reads is whatever lay there, and the page showed OFF or ON by luck.
unsigned g_pm_control = 0x0D;

void spi_command(unsigned tag, const std::vector<uint32_t> &words) {
    const unsigned cmd = (words.front() >> 8) & 0x7f;
    if (tag == TAG_PM && cmd == 0x65) {                         // a register read: answered as 0x70 + which, its value
        const unsigned which = words.front() & 0xff;
        if (which < 4) { reply(tag, SPI_END | ((0x70 + which) << 8) | (which ? 0 : g_pm_control)); return; }
    }
    if (tag == TAG_PM && cmd == 0x63 && words.size() > 1) {     // a backlight on or off (PM_SetBackLightAsync's numbers)
        static constexpr unsigned bits[] = {4, 8, 0xC};
        const unsigned n = words[1] & 0xffff;
        if (n >= 4 && n <= 9) {
            if (n & 1) g_pm_control &= ~bits[(n - 4) / 2]; else g_pm_control |= bits[(n - 4) / 2];
        }
    }
    if (tag == TAG_TOUCH && cmd == 0) write_touch_sample();     // one sample, now
    if (tag == TAG_TOUCH && cmd == 1) g_touch_auto = words.front() & 0xff;
    if (tag == TAG_TOUCH && cmd == 2) g_touch_auto = 0;
    static const bool trace = std::getenv("GAME_TOUCH_TRACE") != nullptr;
    if (trace && tag == TAG_TOUCH)
        std::fprintf(stderr, "arm7: touch cmd %u (%zu words, first %#x) pen %d at %u,%u\n", cmd, words.size(),
                     words.front(), g_touch.down, g_touch.x, g_touch.y);
    reply(tag, SPI_END | (cmd << 8) | 0);
}

// ---- the cartridge's save chip (PXI tag FS) ----------------------------------------
// SM64DS carries a 64-Kbit EEPROM (func_0201a054 declares type 0xd01). The
// ARM9 puts a request's arguments in cardi_common.cmd (a CARDiCommandArg),
// sends the request type, and sleeps until the ARM7 answers on the FS tag
// with the err bit set. The chip is an 8 KB image in a host file, blank as a
// fresh cartridge's (0xFF), written back whenever the game writes it.
// The PXI word that carries the command block's address has 26 data bits,
// too few for a host pointer, so the block is read through cardi_common --
// the same object the ARM9 side uses.
enum : int {
    REQ_INIT = 0, REQ_ACK = 1, REQ_IDENTIFY = 2, REQ_READ_ID = 3, REQ_READ_BACKUP = 6,
    REQ_WRITE_BACKUP = 7, REQ_PROGRAM_BACKUP = 8, REQ_VERIFY_BACKUP = 9, REQ_ERASE_PAGE = 10,
    REQ_ERASE_SECTOR = 11, REQ_ERASE_CHIP = 12, REQ_READ_STATUS = 13, REQ_WRITE_STATUS = 14,
};
constexpr size_t EEPROM_SIZE = 8192;
uint8_t g_eeprom[EEPROM_SIZE];
std::string g_save_path;
bool g_save_loaded;
uint8_t g_eeprom_status;

void save_load() {
    if (g_save_loaded) return;
    g_save_loaded = true;
    std::memset(g_eeprom, 0xFF, sizeof g_eeprom);
    const char *env = std::getenv("SM64DS_SAVE");
    g_save_path = env ? env : std::string(PORT_REPO_ROOT) + "/build/sm64ds.sav";
    if (FILE *f = std::fopen(g_save_path.c_str(), "rb")) {
        const size_t n = std::fread(g_eeprom, 1, sizeof g_eeprom, f);
        std::fclose(f);
        std::fprintf(stderr, "arm7: save %s (%zu bytes)\n", g_save_path.c_str(), n);
    } else {
        std::fprintf(stderr, "arm7: no save at %s; a blank EEPROM\n", g_save_path.c_str());
    }
}

void save_store() {
    if (FILE *f = std::fopen(g_save_path.c_str(), "wb")) {
        std::fwrite(g_eeprom, 1, sizeof g_eeprom, f);
        std::fclose(f);
    } else {
        std::fprintf(stderr, "arm7: cannot write %s\n", g_save_path.c_str());
    }
}

int card_request(int req) {
    save_load();
    CARDiCommandArg *cmd = cardi_common.cmd;
    if (!cmd) return 0;
    auto in_range = [](uint32_t off, uint32_t len) { return off <= EEPROM_SIZE && len <= EEPROM_SIZE - off; };
    int result = CARD_RESULT_SUCCESS;
    switch (req) {
    case REQ_INIT: case REQ_ACK: case REQ_IDENTIFY:
        break;
    case REQ_READ_ID:
        cmd->id = 0;                                    // an EEPROM has no ID
        break;
    case REQ_READ_BACKUP:                               // chip src -> memory dest
        if (!in_range(cmd->src, cmd->len)) { result = 1; break; }
        std::memcpy(reinterpret_cast<void *>(static_cast<uintptr_t>(cmd->dest)), g_eeprom + cmd->src, cmd->len);
        break;
    case REQ_WRITE_BACKUP: case REQ_PROGRAM_BACKUP:     // memory src -> chip dest
        if (!in_range(cmd->dest, cmd->len)) { result = 1; break; }
        std::memcpy(g_eeprom + cmd->dest, reinterpret_cast<const void *>(static_cast<uintptr_t>(cmd->src)), cmd->len);
        save_store();
        break;
    case REQ_VERIFY_BACKUP:                             // chip dest == memory src?
        if (!in_range(cmd->dest, cmd->len)) { result = 1; break; }
        if (std::memcmp(g_eeprom + cmd->dest, reinterpret_cast<const void *>(static_cast<uintptr_t>(cmd->src)), cmd->len))
            result = 1;                                 // CARD_RESULT_FAILURE
        break;
    case REQ_ERASE_PAGE: case REQ_ERASE_SECTOR:
        if (in_range(cmd->dest, cmd->len)) { std::memset(g_eeprom + cmd->dest, 0xFF, cmd->len); save_store(); }
        break;
    case REQ_ERASE_CHIP:
        std::memset(g_eeprom, 0xFF, sizeof g_eeprom);
        save_store();
        break;
    case REQ_READ_STATUS:
        *reinterpret_cast<uint8_t *>(static_cast<uintptr_t>(cmd->dest)) = g_eeprom_status;
        break;
    case REQ_WRITE_STATUS:
        g_eeprom_status = static_cast<uint8_t>(cmd->src);
        break;
    default:
        std::fprintf(stderr, "arm7: card request %d not handled\n", req);
        result = 1;
    }
    cmd->result = result;
    return 1;
}

// ---- sound (PXI tag SOUND) -----------------------------------------------------------
// SND_FlushCommand sends the address of a linked list of SNDCommands; the ARM7
// executes it and counts it done in the shared work block (SNDi_SharedWork,
// finishCommandTag at +0), which is how SND_RecvCommandReply recycles the
// commands -- without it the pool drains and SND_AllocCommand waits forever.
// A word of 0 asks the ARM7 to process now. Each command goes to the
// high-level sound driver (snd7.cpp), which plays the sequences.
extern "C" uint32_t *data_020a7fc0;   // SNDi_SharedWork (SNDSharedWork *)

struct SndCommandView { uint32_t next; int32_t id; uint32_t arg[4]; };   // include/nitro/snd/command.h
extern "C" SndCommandView data_020a6760[256];   // the ARM9's command pool (SND_Command.cpp)

// The FIFO carries 26 bits: enough for main RAM on the DS, not for the
// host's guest addresses (the pool sits above 64 MB). Every list starts in
// the pool, so its high bits come back from the pool's own address.
uint32_t sound_list_address(uint32_t data) {
    const uint32_t pool = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(data_020a6760));
    const uint32_t full = (pool & ~0x3FFFFFFu) | (data & 0x3FFFFFFu);
    return full >= pool && full < pool + sizeof data_020a6760 ? full : data;
}

unsigned g_snd_lists, g_snd_commands;

void sound_word(uint32_t data) {
    if (data == 0) return;                                  // "process now": nothing is pending
    data = sound_list_address(data);
    unsigned n = 0;
    static const bool ids = std::getenv("GAME_SOUND_IDS") != nullptr;   // debugging: each command
    for (uint32_t at = data; at && n < 256; ++n) {           // the list, bounded
        const auto *cmd = reinterpret_cast<const SndCommandView *>(static_cast<uintptr_t>(at));
        if (ids) std::fprintf(stderr, "sndcmd %d %08x %08x %08x %08x\n", cmd->id, cmd->arg[0], cmd->arg[1], cmd->arg[2], cmd->arg[3]);
        snd7::command(cmd->id, cmd->arg);
        at = cmd->next;
    }
    ++g_snd_lists;
    g_snd_commands += n;
    if (data_020a7fc0) ++data_020a7fc0[0];                   // finishCommandTag
    static const bool trace = std::getenv("GAME_SOUND_TRACE") != nullptr;
    if (trace) std::fprintf(stderr, "arm7: sound list %#x: %u commands (%u lists)\n", data, n, g_snd_lists);
}

bool g_fs_expect_block;     // INIT's second word is the command block's address

std::vector<uint32_t> g_pending[32];
unsigned g_unhandled_logged;

void on_word(uint32_t w) {
    const unsigned tag = w & 0x1f;
    const uint32_t data = w >> 6;
    switch (tag) {
    case TAG_TOUCH:
    case TAG_PM:
    case TAG_NVRAM:
    case TAG_MIC: {
        auto &q = g_pending[tag];
        if (data & SPI_START) q.clear();
        q.push_back(data);
        if (data & SPI_END) {
            spi_command(tag, q);
            q.clear();
        }
        return;
    }
    case TAG_SOUND:
        sound_word(data);
        return;
    case TAG_FS:
        if (g_fs_expect_block) {          // the block's (truncated) address: use cardi_common
            g_fs_expect_block = false;
            card_request(REQ_INIT);
            reply(TAG_FS | 0x20, 0);      // err set: CARDi_OnFifoRecv's "request done"
            return;
        }
        if (data == REQ_INIT) { g_fs_expect_block = true; return; }
        card_request(static_cast<int>(data));
        reply(TAG_FS | 0x20, 0);
        return;
    default:
        if (g_unhandled_logged < 64) {
            ++g_unhandled_logged;
            std::fprintf(stderr, "arm7: unhandled %s word %#x\n", tag_name(tag), data);
        }
    }
}
}  // namespace

// The firmware's touch calibration (NVRAM user settings, copied to
// 0x027ffc80 at boot; +0x58 is NVRAMConfigTpCalibData): two raw samples and the
// screen dots they were taken at. The game applies whatever is there
// (func_0203bbc0), zeros included, so the stand-in writes a consistent pair.
void write_calibration() {
    struct { uint16_t raw_x1, raw_y1; uint8_t dx1, dy1; uint16_t raw_x2, raw_y2; uint8_t dx2, dy2; } c = {
        32 * TP_RAW_PER_DOT, 32 * TP_RAW_PER_DOT, 32, 32, 224 * TP_RAW_PER_DOT, 160 * TP_RAW_PER_DOT, 224, 160};
    static_assert(sizeof c == 12, "NVRAMConfigTpCalibData");
    std::memcpy(reinterpret_cast<void *>(static_cast<uintptr_t>(0x027ffc80u + 0x58)), &c, sizeof c);
}

// The firmware's language (NVRAMConfigData +0x64, its low 3 bits: 1 English, 2 French, 3 German, 4 Italian,
// 5 Spanish -- 0 is Japanese, which the EUR cartridge treats as English), from SM64DS_LANG (en|fr|de|it|es;
// the host sets it from the Language setting, app/core/settings language_start). OS_GetOwnerInfo reads it once
// at boot (func_0203db64 -> data_020a0f00, GetOwnerLanguage), and the text archives load then: a change
// needs a restart.
void write_language() {
    uint16_t lang = 1;   // English unless told otherwise
    if (const char *e = std::getenv("SM64DS_LANG")) {
        static const char *const codes[] = {"en", "fr", "de", "it", "es"};
        for (int i = 0; i < 5; ++i)
            if (!std::strncmp(e, codes[i], 2)) lang = static_cast<uint16_t>(i + 1);
    }
    uint16_t *opt = reinterpret_cast<uint16_t *>(static_cast<uintptr_t>(0x027ffc80u + 0x64));
    *opt = static_cast<uint16_t>((*opt & ~7u) | lang);
}

// The host's stylus, in screen dots.
void arm7_set_touch(int x, int y, bool down) {
    g_touch.x = static_cast<uint16_t>(x < 0 ? 0 : x > 255 ? 255 : x);
    g_touch.y = static_cast<uint16_t>(y < 0 ? 0 : y > 191 ? 191 : y);
    g_touch.down = down;
}

// Once per frame, at VBlank: the ARM7's periodic work.
void arm7_frame() {
    snd7::render_frame();
    for (unsigned i = 0; i < g_touch_auto; ++i) {
        write_touch_sample();
        reply(TAG_TOUCH, 0x10u << 8);
    }
}

void arm7_init() {
    write_calibration();
    write_language();
    snd7::set_alarm_sink([](uint32_t w) { reply(TAG_SOUND, w); });   // SNDi_CallAlarmHandler's word
    arm7_ready() = 0xFFFFFFFFu;        // every subsystem's handler is "registered"
    ntr::pxi_set_handler(on_word);
}
