// The port's own words in the game's language (i18n.h).
#include "core/ui/i18n.h"

#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <set>
#include <unordered_map>

namespace i18n {
namespace {
struct Row { const char *en, *fr, *de, *it, *es; };
const Row kRows[] = {
#include "core/ui/i18n_strings.inc"
};
int g_lang = 0;

const std::unordered_map<std::string, const Row *> &table() {
    static const std::unordered_map<std::string, const Row *> t = [] {
        std::unordered_map<std::string, const Row *> m;
        for (const Row &r : kRows) m.emplace(r.en, &r);
        return m;
    }();
    return t;
}
}  // namespace

void set_language(const std::string &code) {
    static const char *const codes[] = {"en", "fr", "de", "it", "es"};
    g_lang = 0;
    for (int i = 0; i < 5; ++i)
        if (code.rfind(codes[i], 0) == 0) g_lang = i;
}
int language() { return g_lang; }

const char *tr(const char *en) {
    if (!en || !g_lang || !*en) return en;
    const auto &t = table();
    const auto it = t.find(en);
    if (it == t.end()) {
        static const bool report = std::getenv("SM64DS_I18N_MISSING") != nullptr;
        if (report) {   // (drawn text with no translation: worth adding to the table)
            static std::mutex mu;
            static std::set<std::string> said;
            std::lock_guard<std::mutex> lock(mu);
            if (said.insert(en).second) std::fprintf(stderr, "i18n: no translation for \"%s\"\n", en);
        }
        return en;
    }
    const Row &r = *it->second;
    const char *s = g_lang == 1 ? r.fr : g_lang == 2 ? r.de : g_lang == 3 ? r.it : r.es;
    return s && *s ? s : en;
}
}  // namespace i18n
