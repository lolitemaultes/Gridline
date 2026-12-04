// Gridline - translation hook (I18N-01). UI code passes visible English text
// through tr("..."); the active language maps it. The shared widgets
// (ui::TextButton, ui::Hint, ui::BeginSection, ui::Label, ui::Tooltip,
// ui::TabStrip, ui::Segmented, icon-button hints, form labels) translate
// their text themselves, so callers hand them plain English.
//
// Built in: "en" (English) and "pseudo" (accented, bracketed, ~30% longer:
// shows untranslated and clipped text without a real translation). Further
// languages are catalogues in assets/i18n, either gettext
//   <code>.po    msgid "Backup" / msgstr "Sicherung"   ("Language-Name:" in the header names it)
// or JSON
//   <code>.json  { "name": "Deutsch", "strings": { "Backup": "Sicherung", ... } }
// The template with every translatable string is assets/i18n/gridline.pot,
// produced by tools/i18n_extract.py. Missing or empty translations fall back
// to English; "##id" suffixes and printf conversions are never changed.
#pragma once
#include <string>
#include <vector>

namespace gl::i18n {

struct Language {
  std::string code, name;
  int translated = 0;  // K-88: translated string count in this catalogue
  int total = 0;       // K-88: reference template string count (from gridline.pot)
  double coveragePercent() const {
    if (code == "en" || code == "pseudo") return 100.0;
    if (total <= 0) return translated > 0 ? 100.0 : 0.0;
    const double pct = 100.0 * static_cast<double>(translated) / static_cast<double>(total);
    return pct > 100.0 ? 100.0 : pct;
  }
};

std::vector<Language> available(const std::string& dir);
// K-88: a catalogue is offered in Settings once it covers this much of the interface (English,
// Pseudo always). Coverage counts the catalogue's texts that are in assets/i18n/gridline.pot.
inline constexpr double kOfferedCoverage = 90.0;
bool offered(const Language& l);
// The language to start in: GRIDLINE_LANG when set (any catalogue, for tests and translators),
// else the saved one if it is offered, else English.
std::string startupLanguage(const std::string& saved, const std::string& dir);
bool setLanguage(const std::string& code, const std::string& dir, std::string* err = nullptr);
const std::string& language();
// K-88: number of translated entries in the active catalogue (0 for "en" / "pseudo").
size_t activeCatalogueSize();
// Translated text. The pointer stays valid for the whole run (earlier
// languages' texts are kept), so a language change mid-frame is safe.
const char* tr(const char* english);
std::string pseudo(const std::string& english);
// K-93: the English text a pointer returned by tr() was made from (the text itself when it
// is not one: untranslated or built at run time). Lets a search match both names.
const char* source(const char* shown);
// Messages built at run time (App::notify, J-61): the whole text when the
// catalogue has it, else its longest leading part that the catalogue has and
// that ends before ": " or a space ("Export failed: disk full", "Saved
// x.wav"); the rest is kept as is.
std::string trMessage(const std::string& text);
// Checkpoint 60 (N59-10): a sentence with a count, in the interface language: `one` when n is 1, else
// `other` (each a whole translatable sentence holding one %d, so a catalogue words both forms);
// translated, then the count put in. ("1 clip recorded", "3 clips recorded".)
std::string plural(long n, const char* one, const char* other);

// Marks a literal for the extractor without translating it here (arrays of
// labels handed to widgets that translate, command tables, ...).
constexpr const char* N_(const char* english) { return english; }

// Catalogue parsing (exposed for tests): msgid -> msgstr, empty msgstr dropped.
bool parsePo(const std::string& text, std::vector<std::pair<std::string, std::string>>& out, std::string* languageName = nullptr);

}  // namespace gl::i18n
