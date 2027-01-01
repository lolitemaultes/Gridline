// Gridline — K-88: Bundled multi-language interface catalogs & format-specifier safety tests.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#include <set>
#include <chrono>
#include "core/Log.h"
#include "Check.h"
#include "../src/core/I18n.h"
#ifdef _WIN32
namespace {
[[maybe_unused]] int setenv(const char* n, const char* v, int) { return _putenv_s(n, v); }
[[maybe_unused]] int unsetenv(const char* n) { return _putenv_s(n, ""); }
}  // namespace
#endif

using namespace gl;
namespace fs = std::filesystem;

namespace {

std::string readFile(const fs::path& p) {
  std::ifstream is(p, std::ios::binary);
  std::stringstream ss;
  ss << is.rdbuf();
  return ss.str();
}

std::vector<std::string> extractPrintfSpecs(const std::string& s) {
  static const std::regex re(R"(%[-+ #0]*(\d+|\*)?(\.(\d+|\*))?[hlLzjt]*[diouxXeEfgGcspn%])");
  std::vector<std::string> out;
  for (std::sregex_iterator it(s.begin(), s.end(), re), end; it != end; ++it) out.push_back(it->str());
  return out;
}

bool validUtf8(const std::string& s) {
  const auto* p = reinterpret_cast<const unsigned char*>(s.data());
  const size_t n = s.size();
  size_t i = 0;
  while (i < n) {
    const unsigned char c = p[i];
    if (c < 0x80) {
      ++i;
    } else if ((c & 0xE0) == 0xC0) {
      if (i + 1 >= n || (p[i + 1] & 0xC0) != 0x80 || c < 0xC2) return false;
      i += 2;
    } else if ((c & 0xF0) == 0xE0) {
      if (i + 2 >= n || (p[i + 1] & 0xC0) != 0x80 || (p[i + 2] & 0xC0) != 0x80) return false;
      i += 3;
    } else if ((c & 0xF8) == 0xF0) {
      if (i + 3 >= n || (p[i + 1] & 0xC0) != 0x80 || (p[i + 2] & 0xC0) != 0x80 || (p[i + 3] & 0xC0) != 0x80 || c > 0xF4)
        return false;
      i += 4;
    } else {
      return false;
    }
  }
  return true;
}

}  // namespace

int main() {
  const fs::path dir = "assets/i18n";
  expect(fs::exists(dir / "gridline.pot"), "assets/i18n/gridline.pot exists (run from gridline source dir)");

  const auto langs = i18n::available(dir.string());
  struct ExpectedLang {
    const char* code;
    const char* nativeName;
  };
  const ExpectedLang expected[] = {
      {"es", "Espa\xC3\xB1ol"},
      {"fr", "Fran\xC3\xA7" "ais"},
      {"de", "Deutsch"},
      {"pt_BR", "Portugu\xC3\xAAs (Brasil)"},
      {"ja", "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E"},
  };

  for (const auto& ex : expected) {
    auto it = std::find_if(langs.begin(), langs.end(), [&](const i18n::Language& l) { return l.code == ex.code; });
    expect(it != langs.end(), (std::string("available() discovers bundled language: ") + ex.code).c_str());
    if (it != langs.end()) {
      expect(it->name == ex.nativeName, (std::string(ex.code) + " native display name matches").c_str());
      expect(it->translated >= 250, (std::string(ex.code) + " has >= 250 translated core UI strings").c_str());
      expect(it->total > 1000 && it->coveragePercent() > 0.0, (std::string(ex.code) + " reports positive coverage %").c_str());
    }

    // Parse raw .po and verify UTF-8 validity + exact printf format-specifier parity
    const fs::path poPath = dir / (std::string(ex.code) + ".po");
    std::vector<std::pair<std::string, std::string>> entries;
    std::string langName;
    expect(i18n::parsePo(readFile(poPath), entries, &langName), (std::string(ex.code) + ".po parses without error").c_str());
    expect(langName == ex.nativeName, (std::string(ex.code) + ".po header Language-Name matches").c_str());
    expect(entries.size() >= 250, (std::string(ex.code) + ".po contains >= 250 entries").c_str());

    int specMismatches = 0;
    int badUtf8 = 0;
    for (const auto& [id, str] : entries) {
      if (!validUtf8(id) || !validUtf8(str)) ++badUtf8;
      if (extractPrintfSpecs(id) != extractPrintfSpecs(str)) {
        std::printf("# printf specifier mismatch in %s: \"%s\" -> \"%s\"\n", ex.code, id.c_str(), str.c_str());
        ++specMismatches;
      }
    }
    expect(badUtf8 == 0, (std::string(ex.code) + ".po has 100% valid UTF-8").c_str());
    expect(specMismatches == 0, (std::string(ex.code) + ".po has exact printf format-specifier parity").c_str());

    // Live switch & verify core menu / transport / settings / visualiser translations resolve to non-English UTF-8
    std::string err;
    expect(i18n::setLanguage(ex.code, dir.string(), &err) && i18n::language() == ex.code,
           (std::string("setLanguage(") + ex.code + ") succeeds").c_str());
    expect(i18n::activeCatalogueSize() >= 250, (std::string(ex.code) + " active catalogue loaded").c_str());

    for (const char* key : {"File", "Save", "Settings", "Display language", "Undo history", "Keyboard shortcuts"}) {
      const char* translated = i18n::tr(key);
      expect(translated != nullptr && std::strcmp(translated, key) != 0 && validUtf8(translated),
             (std::string(ex.code) + ": translates \"" + key + "\" to non-English UTF-8").c_str());
    }
    // Untranslated key falls back cleanly to English
    const char* unknown = "SomeCompletelyUntranslatedSentinelString_K88";
    expect(std::strcmp(i18n::tr(unknown), unknown) == 0, (std::string(ex.code) + ": untranslated string falls back to English").c_str());
  }

  // The gate: a catalogue under 90% of the interface is not offered in Settings, a saved one
  // starts in English, and GRIDLINE_LANG still opens it for testing.
  for (const auto& l : langs) {
    if (l.code == "en" || l.code == "pseudo") {
      expect(i18n::offered(l), (l.code + " is always offered").c_str());
      continue;
    }
    const bool full = l.coveragePercent() >= i18n::kOfferedCoverage;
    expect(i18n::offered(l) == full, (l.code + ": offered only at 90% coverage or more").c_str());
    if (!full) {
      unsetenv("GRIDLINE_LANG");
      expect(i18n::startupLanguage(l.code, dir.string()) == "en", (l.code + ": saved choice under 90% starts in English").c_str());
      setenv("GRIDLINE_LANG", l.code.c_str(), 1);
      expect(i18n::startupLanguage("en", dir.string()) == l.code, (l.code + ": GRIDLINE_LANG still selects it").c_str());
      unsetenv("GRIDLINE_LANG");
    }
  }
  {
    const i18n::Language half{"xx", "Test", 500, 1000}, most{"yy", "Test", 900, 1000};
    expect(!i18n::offered(half), "50% catalogue is not offered");
    expect(i18n::offered(most), "90% catalogue is offered");
  }
  unsetenv("GRIDLINE_LANG");
  expect(i18n::startupLanguage("pseudo", dir.string()) == "pseudo" && i18n::startupLanguage("zz_missing", dir.string()) == "en",
         "pseudo starts as saved; a missing catalogue starts in English");

  // Return cleanly to English
  expect(i18n::setLanguage("en", dir.string()) && i18n::language() == "en", "switch back to English succeeds");
  // K-535: a counted sentence with a name too (the count and the name each in their place, either form)
  expect(i18n::plural(1, "Rendered %d track to %s", "Rendered %d tracks to %s", "/out") == "Rendered 1 track to /out" &&
             i18n::plural(3, "Rendered %d track to %s", "Rendered %d tracks to %s", "/out") == "Rendered 3 tracks to /out",
         "plural with a name: the count and the name in their places");
  expect(i18n::plural(2, "Collapsed group %s: %d track", "Collapsed group %s: %d tracks", "Drums %d") == "Collapsed group Drums %d: 2 tracks",
         "plural with a name: a name holding %d is left as it is");
  // K-535: a signed count (a drag of -1 tick) takes its form from |n|, so -1 is singular as 1 is.
  expect(i18n::plural(-1, "%d tick", "%d ticks") == "-1 tick" && i18n::plural(-2, "%d tick", "%d ticks") == "-2 ticks" &&
             i18n::pluralf(-1, "Delay %+d tick", "Delay %+d ticks", -1) == "Delay -1 tick" &&
             i18n::pluralf(1, "Delay %+d tick", "Delay %+d ticks", 1) == "Delay +1 tick" &&
             i18n::pluralf(0, "Delay %+d tick", "Delay %+d ticks", 0) == "Delay +0 ticks" &&
             std::string(i18n::pluralForm(-1, "Delay %+d tick", "Delay %+d ticks")) == "Delay %+d tick",
         "a signed count: -1 and +1 are singular, 0 and -2 plural");
  // K-535 (pluralf hardening): a catalogue loaded at run time (a user's or a community .po) whose translation has other
  // printf conversions than its English (another type, one too many, another order) would be undefined behaviour in a
  // format call; such entries are dropped as the catalogue loads (the English is used, a log line names each), and
  // matching entries, plain texts holding a %, and every shipped entry are kept.
  {
    const fs::path tmp = fs::temp_directory_path() / ("k88_badpo_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(tmp);
    {
      std::ofstream po(tmp / "zz.po", std::ios::binary);
      po << "msgid \"\"\nmsgstr \"\"\n\"Language-Name: Test\\n\"\n\n"
         << "msgid \"Exported %d file\"\nmsgstr \"Exportiert %s Datei\"\n\n"            // another type
         << "msgid \"Exported %d files\"\nmsgstr \"Exportiert %d %d Dateien\"\n\n"      // one too many
         << "msgid \"%d file: %s\"\nmsgstr \"%s: %d Datei\"\n\n"                       // another order
         << "msgid \"Rendered %d tracks to %s\"\nmsgstr \"%d Spuren nach %s gerendert\"\n\n"  // matching
         << "msgid \"Plain 50% text\"\nmsgstr \"Texte 50 % simple\"\n\n"                // no conversion: kept
         << "msgid \"Stop\"\nmsgstr \"Halt\"\n";
    }
    expect(i18n::setLanguage("zz", tmp.string()), "a run-time catalogue loads");
    const bool typeDropped = std::string(i18n::tr("Exported %d file")) == "Exported %d file";
    const bool extraDropped = std::string(i18n::tr("Exported %d files")) == "Exported %d files";
    const bool orderDropped = std::string(i18n::tr("%d file: %s")) == "%d file: %s";
    expect(typeDropped, "a translation with another conversion type is dropped (the English is used)");
    expect(extraDropped, "a translation with one conversion too many is dropped");
    expect(orderDropped, "a translation with its conversions in another order is dropped");
    if (typeDropped && extraDropped)  // (only then is the format safe to use)
      expect(i18n::pluralf(1, "Exported %d file", "Exported %d files", 1) == "Exported 1 file" &&
                 i18n::pluralf(3, "Exported %d file", "Exported %d files", 3) == "Exported 3 files",
             "pluralf formats a dropped entry safely, in English");
    expect(std::string(i18n::tr("Rendered %d tracks to %s")) == "%d Spuren nach %s gerendert", "a matching translation is kept");
    expect(std::string(i18n::tr("Plain 50% text")) == "Texte 50 % simple", "a plain text holding a % is kept");
    expect(std::string(i18n::tr("Stop")) == "Halt", "a text with no conversions is kept");
    expect(i18n::activeCatalogueSize() == 3, ("three of six entries stay (" + std::to_string(i18n::activeCatalogueSize()) + ")").c_str());
    bool logged = false;
    for (const auto& e : gl::logging::entries()) logged = logged || e.text.find("Exportiert %s Datei") != std::string::npos;
    expect(logged, "the dropped entry is named in the log");
    std::error_code ec;
    fs::remove_all(tmp, ec);
  }
  // The shipped catalogues lose no entry.
  for (const auto& ex : expected) {
    std::vector<std::pair<std::string, std::string>> entries;
    i18n::parsePo(readFile(dir / (std::string(ex.code) + ".po")), entries);
    std::set<std::string> keys;
    for (const auto& kv : entries) keys.insert(kv.first);
    const bool loaded = i18n::setLanguage(ex.code, dir.string());
    const size_t kept = i18n::activeCatalogueSize();
    expect(loaded && kept == keys.size(),
           (std::string(ex.code) + ": every shipped entry kept (" + std::to_string(kept) + " of " + std::to_string(keys.size()) + ")").c_str());
  }
  {  // nor any help entry (help catalogues load through the same guard): no entry of a shipped language is left out
    size_t leftOut = 0;
    for (const auto& e : gl::logging::entries())
      for (const auto& ex : expected)
        if (e.text.rfind(std::string(ex.code) + ": translation left out", 0) == 0) ++leftOut;
    expect(leftOut == 0, ("no shipped interface or help entry left out (" + std::to_string(leftOut) + ")").c_str());
  }
  expect(i18n::setLanguage("en", dir.string()), "back to English");
  // K-535: a counted sentence with more numbers and a name (printf-style, both forms the same arguments)
  expect(i18n::pluralf(1, "add %d audio clip on tracks %d-%d at bar %d", "add %d audio clips on tracks %d-%d at bar %d", 1, 2, 2, 5) ==
                 "add 1 audio clip on tracks 2-2 at bar 5" &&
             i18n::pluralf(4, "add %d audio clip on tracks %d-%d at bar %d", "add %d audio clips on tracks %d-%d at bar %d", 4, 2, 5, 9) ==
                 "add 4 audio clips on tracks 2-5 at bar 9",
         "pluralf: the form by the count, every argument in its place");
  expect(i18n::pluralf(2, "%d file: %s", "%d files: %s", 2, "100% take.wav") == "2 files: 100% take.wav", "pluralf: a name holding % is kept as it is");
  const std::string longName(900, 'x');
  expect(i18n::pluralf(3, "%d file: %s", "%d files: %s", 3, longName.c_str()).size() == 9 + longName.size(), "pluralf: a long result is whole");
  expect(std::strcmp(i18n::tr("File"), "File") == 0, "English returns original string");
  return finish();
}
