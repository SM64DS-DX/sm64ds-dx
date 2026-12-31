// Add-ons: texture packs and voice packs installed beside the app, not inside it (core/pack/addons.cpp; what it asks
// of the machine: platform/platform.h).
//
// A pack is a folder in ~/Library/Application Support/SM64DS/packs/<id>/ laid out as the project's
// textures/ folder is (upscaled_4x/, ui_tiles_4x_slim/, ui_tiles_4x_pal/, ui_font_4x/,
// sprite_overrides/, music/ (battle_theme.sseq + .sbnk, optional: the released pack has none), ui_pad_prompts.json, ui_scoped.json, texture_materials.json, CREDITS.md) with a
// pack.json naming it:
//   {"format": 1, "id": "sm64ds-hd", "name": "...", "version": "...", "author": "...",
//    "game": "Super Mario 64 DS (Europe)", "credits": "CREDITS.md"}
// A voice pack ("kind": "voices" in its pack.json; a texture pack has none, or "textures") holds voices.json --
//   {"format": 1, "voices": [{"hash": "<FNV-1a 64 of the wave's bytes in the ROM, hex>", "file": "voices/x.wav",
//                             "rate": <the DS wave's rate>, "samples": <its length>}, ...]}
// -- and the WAVs: each a voice clip of the game's, to play in its place (core/pack/voices.cpp).
// It arrives as a .zip (pack.json at its top, or in one folder at its top). One pack of each kind is
// active (the Add-ons menu, saved as SM64DS.pack / SM64DS.voice_pack); a texture pack chosen applies when
// the app starts again, a voice pack at once.
#pragma once

#include <string>
#include <vector>

struct AddonPack {
    std::string id, name, version, author, dir, kind;   // kind: "textures" or "voices"
};
enum class AddonKind { textures, voices };

std::string addon_root();                      // ~/Library/Application Support/SM64DS
std::vector<AddonPack> addon_packs(AddonKind k = AddonKind::textures);   // the installed packs of a kind, by name
std::string addon_active_id(AddonKind k = AddonKind::textures);          // the pack chosen ("none": none; "": not chosen yet)
void addon_set_active(const std::string &id, AddonKind k = AddonKind::textures);
// The active voice pack's folder: SM64DS_VOICE_DIR, else the chosen pack, else the only or first installed one,
// else -- in a build run from the project -- its voices/ folder; "" for none
std::string addon_voices_dir();
std::string addon_project_voices_dir();       // (the project's voices/ folder, in a build run from the project; else "")
// The active pack's folder (read once, at the first call): SM64DS_PACK_DIR, else the chosen pack,
// else the only or first installed one, else -- in a build run from the project -- its textures/
// folder; else a folder that does not exist (no pack: the game's own art)
std::string addon_textures_dir();
std::string addon_textures_label();            // what addon_textures_dir() is, for the menu
void addon_refresh();                          // look again (a pack just installed, before the textures load)
std::string app_sounds_dir();                  // the app's sounds: in its bundle, else the project's sounds/
// Install a pack (either kind) from a .zip or a folder: "" on success (its id in *id, its kind in *kind), else why not
std::string addon_install(const std::string &path, std::string *id, AddonKind *kind = nullptr);
// Where the packs are downloaded (GameBanana): each pack's own page once it is published (set in addons.cpp), else
// a GameBanana search for "SM64DS DX" -- the first-start prompt and Add-ons -> Get packs open these
std::string addon_page(AddonKind kind);
bool addon_remove(const std::string &id);

// What the HD packs have gained that this version of the app shows better (or, needed, cannot do without): the table in
// addons.cpp, a line added there whenever a release goes with a newer pack. addon_news: the lines newer than the pack
// of ours in use, oldest first; none when it is up to date, another maker's, or there is none
struct PackNews {
    AddonKind kind;
    const char *version;   // the first pack that has it
    bool needed;           // this version of the app does not look right without it
    const char *what;      // in the player's words (translated: core/ui/i18n_strings.inc)
};
struct PackUpdate {
    std::string have, want;            // the versions in use and wanted; want "": nothing to say
    bool needed = false;
    std::vector<const char *> what;
};
PackUpdate addon_news(AddonKind kind);
// ... as the start's message, told once for each new version -- a needed one at every start
bool addon_news_due(AddonKind kind, const PackUpdate &u);
void addon_news_told(AddonKind kind, const PackUpdate &u);
int version_compare(const std::string &a, const std::string &b);   // "2026.12.31.2" by its numbers: < 0, 0, > 0

// The player's cartridge dump: the European Super Mario 64 DS the app was made for ("" if it is),
// else why not (it is checked by its SHA-256 -- a fingerprint, nothing of the game's)
std::string rom_check(const std::string &path);
