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
// K-482: true when `shown` is one of the interface's own texts (gridline.pot), in English or as the current
// language's translation of one; user text (names, paths) never is. A text's English source (source()) is
// then a name that stays the same in every language.
bool interfaceText(const char* shown);
// Messages built at run time (App::notify, J-61): the whole text when the
// catalogue has it, else its longest leading part that the catalogue has and
// that ends before ": " or a space ("Export failed: disk full", "Saved
// x.wav"); the rest is kept as is.
std::string trMessage(const std::string& text);
// Checkpoint 60 (N59-10): a sentence with a count, in the interface language: `one` when n is 1, else
// `other` (each a whole translatable sentence holding one %d, so a catalogue words both forms);
// translated, then the count put in. ("1 clip recorded", "3 clips recorded".) A signed count takes its form from
// |n| (K-535): -1 is singular, as 1 is.
std::string plural(long n, const char* one, const char* other);
// K-535: just the chosen form, translated, with its conversions left in: for a widget that formats the number
// itself (ImGui::DragInt's "Delay %+d ticks"). Same rule for n as plural().
const char* pluralForm(long n, const char* one, const char* other);
// K-535: the same with one %s filled too (a name, a folder): "Rendered %d tracks to %s".
std::string plural(long n, const char* one, const char* other, const std::string& s);
// K-535: a counted sentence with more in it ("add %d audio clips on tracks %d-%d at bar %d"): `one` when n is 1,
// else `other`, translated, then formatted printf-style with all the arguments (the count among them, where the
// sentence has it). Both forms take the same arguments in the same order.
#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 3, 4)))
#endif
std::string pluralf(long n, const char* one, const char* other, ...);

// K-545l: a plugin parameter's name as the interface shows it. A numbered one ("Tap 2 input pan") is put together
// from the translated part and setting ("Tap 2 \xC2\xB7 ..."), so the catalogue holds each once, not once per number;
// it stays English as a whole when either is not translated. The stored name never changes. UI thread, as tr().
const char* trParam(const std::string& name);

// Marks a literal for the extractor without translating it here (arrays of
// labels handed to widgets that translate, command tables, ...).
constexpr const char* N_(const char* english) { return english; }

// K-545b: one English word with two senses ("Tick": a tracker time unit, or ticking a checkbox) gets a context
// per sense, so each language words each sense. C_("tracker time", "Tick") is the literal "\x04tracker time\x04Tick":
// tr() looks up "tracker time\x04Tick" (the catalogue's msgctxt entry), else the plain "Tick", and in English shows
// "Tick". Hand it only to code that translates (tr, the widgets that call tr, N_ tables read through tr).
#define C_(context, english) ("\x04" context "\x04" english)
// The English text of a C_ literal (the text itself for any other).
const char* contextFree(const char* english);

// H10: a help topic's text (title, summary, actions, a keyword line, a body paragraph) in the interface language:
// the language's help catalogue (assets/i18n/help/<code>.po, msgctxt = the topic id, as help.pot) first, then the
// interface catalogue, else the English. The pointer stays valid for the whole run, as tr()'s.
const char* trHelp(const std::string& topicId, const char* english);
inline const char* trHelp(const std::string& topicId, const std::string& english) { return trHelp(topicId, english.c_str()); }

// Catalogue parsing (exposed for tests): msgid -> msgstr, empty msgstr dropped; an entry with a msgctxt is keyed
// "<msgctxt>\x04<msgid>" (gettext's own joining).
bool parsePo(const std::string& text, std::vector<std::pair<std::string, std::string>>& out, std::string* languageName = nullptr);

// K-545i: removes the last whole UTF-8 character of s. Shortening a label one byte at a time and then dropping the
// continuation bytes left the lead byte behind, so a cut Japanese text ended in an invalid character, drawn as "?".
inline void dropLastChar(std::string& s) {
  while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) s.pop_back();
  if (!s.empty()) s.pop_back();
}

// K-545: capitals for a heading in any interface language: a-z and the UTF-8 Latin-1 letters (é -> É); every other
// character is kept (a byte-wise toupper left "CRêTE", "L'éCHANTILLON").
inline std::string upper(std::string s) {
  for (size_t i = 0; i < s.size(); ++i) {
    const auto b = static_cast<unsigned char>(s[i]);
    if (b >= 'a' && b <= 'z') s[i] = static_cast<char>(b - 32);
    else if (b == 0xC3 && i + 1 < s.size()) {
      const auto d = static_cast<unsigned char>(s[++i]);
      if (d >= 0xA0 && d <= 0xBE && d != 0xB7) s[i] = static_cast<char>(d - 0x20);  // à..þ -> À..Þ (not ÷)
    }
  }
  return s;
}

}  // namespace gl::i18n
