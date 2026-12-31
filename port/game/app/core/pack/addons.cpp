// Add-ons: texture packs beside the app (addons.h). Portable since: the folders, the saved choice and the file
// operations are the platform's (plat::), pack.json is read with core/util/json, and the ROM's fingerprint is
// core/util/sha256 (it was CommonCrypto).
#include "core/pack/addons.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include "core/util/json.h"
#include "core/util/sha256.h"
#include "platform/platform.h"

namespace {
bool read_json(const std::string &path, json::Value &out) { return json::parse_file(path, out) && out.is_object(); }
std::string str(const json::Value &d, const char *k) { return d[k].is_string() ? d[k].str : std::string(); }
bool safe_id(const std::string &id) {
    if (id.empty() || id.size() > 64 || id == "none" || id[0] == '.') return false;
    for (char c : id)
        if (!(isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.')) return false;
    return true;
}
std::string packs_dir() { return addon_root() + "/packs"; }
}  // namespace

std::string addon_root() { return plat::app_data_dir(); }

// The packs' GameBanana pages ("links to the game banana texture pack and voice pack in the game");
// if one is empty, a search that finds them
static const char *const kTexturePackPage = "https://gamebanana.com/mods/766992";
static const char *const kVoicePackPage = "https://gamebanana.com/sounds/97629";
std::string addon_page(AddonKind kind) {
    const char *p = kind == AddonKind::voices ? kVoicePackPage : kTexturePackPage;
    return *p ? p : "https://gamebanana.com/search?_sSearchString=SM64DS%20DX";
}

static AddonKind kind_of(const json::Value &j) { return str(j, "kind") == "voices" ? AddonKind::voices : AddonKind::textures; }
std::vector<AddonPack> addon_packs(AddonKind kind) {
    std::vector<AddonPack> out;
    const std::string dir = packs_dir();
    for (const std::string &e : plat::list_dir(dir)) {
        if (e[0] == '.') continue;
        const std::string p = dir + "/" + e;
        json::Value j;
        if (!read_json(p + "/pack.json", j) || kind_of(j) != kind) continue;
        AddonPack k{e, str(j, "name"), str(j, "version"), str(j, "author"), p, kind == AddonKind::voices ? "voices" : "textures"};
        if (k.name.empty()) k.name = k.id;
        out.push_back(k);
    }
    std::sort(out.begin(), out.end(), [](const AddonPack &a, const AddonPack &b) { return a.name < b.name; });
    return out;
}

static const char *pref_key(AddonKind k) { return k == AddonKind::voices ? "SM64DS.voice_pack" : "SM64DS.pack"; }
std::string addon_active_id(AddonKind k) { return plat::pref(pref_key(k)); }
void addon_set_active(const std::string &id, AddonKind k) { plat::set_pref(pref_key(k), id); }

std::string addon_voices_dir() {
    if (const char *e = std::getenv("SM64DS_VOICE_DIR")) return e;
    const std::string want = addon_active_id(AddonKind::voices);
    if (want == "none") return "";
    const auto packs = addon_packs(AddonKind::voices);
    for (const auto &p : packs)
        if (p.id == want) return p.dir;
    if (!packs.empty()) return packs[0].dir;   // (none chosen yet: the one there is)
    return addon_project_voices_dir();
}
std::string addon_project_voices_dir() {
    const std::string project = std::string(SM64DS_REPO_ROOT) + "/../voices";
    return !std::string(SM64DS_REPO_ROOT).empty() && plat::is_dir(project + "/voices") ? project : "";
}

static std::string g_label, g_dir;
static bool g_dir_known = false;
void addon_refresh() { g_dir_known = false; }
std::string addon_textures_dir() {
    if (g_dir_known) return g_dir;
    g_dir_known = true;
    return g_dir = [] {
        if (const char *e = std::getenv("SM64DS_PACK_DIR")) { g_label = "SM64DS_PACK_DIR"; return std::string(e); }
        const std::string want = addon_active_id();
        const auto packs = addon_packs();
        if (want == "none") { g_label = "None"; return addon_root() + "/packs/.none"; }
        for (const auto &p : packs)
            if (p.id == want) { g_label = p.name; return p.dir; }
        if (!packs.empty()) { g_label = packs[0].name; return packs[0].dir; }   // (none chosen yet: the one there is)
        const std::string project = std::string(SM64DS_REPO_ROOT) + "/../textures";
        if (plat::is_dir(project + "/upscaled_4x")) { g_label = "Project textures"; return project; }   // a build run from the project
        g_label = "None";
        return addon_root() + "/packs/.none";
    }();
}
std::string addon_textures_label() { addon_textures_dir(); return g_label; }

std::string app_sounds_dir() {
    const std::string res = plat::resources_dir();
    if (!res.empty() && plat::is_dir(res + "/sounds")) return res + "/sounds";
    return std::string(SM64DS_REPO_ROOT) + "/../sounds";
}

std::string addon_install(const std::string &path, std::string *id_out, AddonKind *kind_out) {
    plat::make_dirs(packs_dir());
    const std::string tmp = packs_dir() + "/.install-" + std::to_string(plat::process_id());
    plat::remove_path(tmp);
    if (plat::is_dir(path)) {
        if (!plat::copy_path(path, tmp)) return "The folder could not be copied.";
    } else {
        const plat::Unzip u = plat::unzip(path, tmp);
        if (u == plat::Unzip::cannot_run) return "The archive could not be opened.";
        if (u == plat::Unzip::failed) { plat::remove_path(tmp); return "This is not a zip archive the app can read."; }
    }
    // pack.json at the top, or in the one folder at the top (as zips made by Finder are)
    std::string root = tmp;
    json::Value j;
    if (!read_json(root + "/pack.json", j)) {
        std::vector<std::string> top;
        for (const std::string &e : plat::list_dir(tmp))
            if (e[0] != '.' && e != "__MACOSX") top.push_back(e);
        if (top.size() == 1 && plat::is_dir(tmp + "/" + top[0])) root = tmp + "/" + top[0];
    }
    if (!read_json(root + "/pack.json", j)) { plat::remove_path(tmp); return "This archive has no pack.json: it is not a pack for this app."; }
    const std::string id = str(j, "id");
    if (!safe_id(id)) { plat::remove_path(tmp); return "The pack's id is missing or not usable as a folder name."; }
    const std::string dest = packs_dir() + "/" + id;
    plat::remove_path(dest);   // (an update replaces the old copy)
    if (!plat::move_path(root, dest)) { plat::remove_path(tmp); return "The pack could not be put in place."; }
    plat::remove_path(tmp);
    if (id_out) *id_out = id;
    if (kind_out) *kind_out = kind_of(j);
    return "";
}

bool addon_remove(const std::string &id) {
    if (!safe_id(id)) return false;
    // to the Trash, not deleted outright: recoverable
    return plat::trash_path(packs_dir() + "/" + id);
}

// Oldest first. The version is that of the pack's own download (package.sh gives a pack the release's), which must be
// on GameBanana before the app that names it is released
static const PackNews kPackNews[] = {
    {AddonKind::textures, "2026.12.31.2", false,
     "Seamless minigames: the toy room in Mario's Slides as one picture, and sharper pipes, reels and score pages in the pinball games."},
};

int version_compare(const std::string &a, const std::string &b) {
    const char *p = a.c_str(), *q = b.c_str();
    while (*p || *q) {
        char *e, *f;
        const long x = std::strtol(p, &e, 10), y = std::strtol(q, &f, 10);
        if (x != y) return x < y ? -1 : 1;
        p = *e == '.' && e != p ? e + 1 : "";   // (to the end, or to what is no number: "-test")
        q = *f == '.' && f != q ? f + 1 : "";
    }
    return 0;
}

PackUpdate addon_news(AddonKind kind) {
    PackUpdate u;
    const bool voices = kind == AddonKind::voices;
    const std::string dir = voices ? addon_voices_dir() : addon_textures_dir();
    for (const AddonPack &p : addon_packs(kind)) {
        if (p.dir != dir || p.id != (voices ? "sm64ds-hd-voices" : "sm64ds-hd")) continue;
        for (const PackNews &n : kPackNews) {
            if (n.kind != kind || version_compare(p.version, n.version) >= 0) continue;
            u.have = p.version, u.want = n.version;
            u.needed |= n.needed;
            u.what.push_back(n.what);
        }
    }
    return u;
}
static const char *news_key(AddonKind k) { return k == AddonKind::voices ? "SM64DS.voicesNewsTold" : "SM64DS.packNewsTold"; }
bool addon_news_due(AddonKind kind, const PackUpdate &u) {
    return !u.want.empty() && (u.needed || version_compare(plat::pref(news_key(kind)), u.want) < 0);
}
void addon_news_told(AddonKind kind, const PackUpdate &u) { plat::set_pref(news_key(kind), u.want); }

std::string rom_check(const std::string &path) {
    static const char *kEuSha256 = "ce5829aaa79f06c67140ed1f45cbca738b0a9d0180538c8c1498472d859db032";
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return "The file could not be opened.";
    char code[5] = {0};
    std::fseek(f, 0x0C, SEEK_SET);
    const bool head = std::fread(code, 1, 4, f) == 4;
    std::fseek(f, 0, SEEK_SET);
    sha256::Ctx c;
    std::vector<unsigned char> buf(1 << 20);
    size_t n;
    while ((n = std::fread(buf.data(), 1, buf.size(), f)) > 0) c.update(buf.data(), n);
    std::fclose(f);
    unsigned char md[32];
    c.final(md);
    if (sha256::hex(md) == kEuSha256) return "";
    if (!head || std::string(code, 4).rfind("ASM", 0) != 0) return "This is not a Super Mario 64 DS cartridge dump.";
    if (std::string(code, 4) != "ASMP") return "This is a Super Mario 64 DS dump from another region: the app needs the European one (game code ASMP).";
    return "This European Super Mario 64 DS dump is not the one the app was made for (it may be a different revision, or damaged).";
}
