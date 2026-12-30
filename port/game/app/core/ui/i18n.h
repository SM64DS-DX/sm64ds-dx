// The port's own words in the game's language (the settings menu, the button hints, the VS and co-op boards, How to
// Play, prompts and dialogs): English in the code, the other four from one table (core/ui/i18n_strings.inc), keyed
// by the English. The language is the one the game runs in (core/settings language_start), English otherwise.
// Portable: plain C++, the table compiled in -- every platform's text goes through tr().
#pragma once

#include <string>

namespace i18n {
void set_language(const std::string &code);   // "en" "fr" "de" "it" "es"
int language();                               // 0 English, 1 French, 2 German, 3 Italian, 4 Spanish
// The English text in the language in use; the English itself when the table has none (SM64DS_I18N_MISSING=1 lists
// each such text once on stderr). Null stays null. The returned text lives as long as the program.
const char *tr(const char *english);
inline const char *tr(const std::string &english) { return tr(english.c_str()); }
}  // namespace i18n
