// Gridline - K-545b: a word with two senses gets a context per sense (C_("context", "text")): tr() takes the
// sense's own catalogue entry (msgctxt), else the plain word's translation, and English shows the word itself.
// Uses a throwaway catalogue folder (two small files).
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include "../src/core/I18n.h"
#include "../src/core/KeyCaps.h"
#include "Check.h"

namespace fs = std::filesystem;
using namespace gl;

int main() {
  const fs::path dir = fs::temp_directory_path() / "gridline_k545b_context";
  fs::remove_all(dir);
  fs::create_directories(dir);
  {
    std::ofstream pot(dir / "gridline.pot");
    pot << "msgid \"\"\nmsgstr \"\"\n\nmsgctxt \"checkbox\"\nmsgid \"Tick\"\nmsgstr \"\"\n\nmsgctxt \"tracker time\"\nmsgid \"Tick\"\nmsgstr \"\"\n\n"
           "msgid \"Save\"\nmsgstr \"\"\n";
    std::ofstream po(dir / "xx.po");
    po << "msgid \"\"\nmsgstr \"\"\n\"Language-Name: Test\\n\"\n\nmsgctxt \"checkbox\"\nmsgid \"Tick\"\nmsgstr \"Abhaken\"\n\n"
          "msgid \"Tick\"\nmsgstr \"Tick (plain)\"\n\nmsgid \"Save\"\nmsgstr \"Speichern\"\n\n"
          "msgid \"%s is already used by %s. Use it for %s?\"\nmsgstr \"[%s] -> %s; %s ?\"\n\n"
          "msgid \"Press the new shortcut for %s (%s cancels)\"\nmsgstr \"%s: <%s> bricht ab\"\n";
  }
  expect(std::strcmp(C_("checkbox", "Tick"), "\x04" "checkbox\x04Tick") == 0, "C_ is the context, then the text");
  expect(std::strcmp(i18n::contextFree(C_("checkbox", "Tick")), "Tick") == 0 && std::strcmp(i18n::contextFree("Tick"), "Tick") == 0,
         "contextFree: the English text");

  expect(i18n::setLanguage("en", dir.string()), "English");
  expect(std::strcmp(i18n::tr(C_("checkbox", "Tick")), "Tick") == 0, "English shows the word, not its context");
  expect(std::strcmp(i18n::tr(C_("checkbox", "Tick##row3")), "Tick##row3") == 0, "English keeps an ##id");
  expect(std::strcmp(i18n::source(i18n::tr(C_("checkbox", "Tick"))), "Tick") == 0, "source() in English: the word");

  std::string err;
  expect(i18n::setLanguage("xx", dir.string(), &err), ("a catalogue with a context entry loads " + err).c_str());
  expect(std::strcmp(i18n::tr(C_("checkbox", "Tick")), "Abhaken") == 0, "the sense's own entry");
  expect(std::strcmp(i18n::tr(C_("tracker time", "Tick")), "Tick (plain)") == 0, "no entry for this sense: the plain word's translation");
  expect(std::strcmp(i18n::tr("Tick"), "Tick (plain)") == 0, "the plain word is unaffected");
  expect(std::strcmp(i18n::tr(C_("checkbox", "Tick##row3")), "Abhaken##row3") == 0, "an ##id stays after the translation");
  expect(std::strcmp(i18n::tr(C_("nowhere", "Untranslated")), "Untranslated") == 0, "no entry at all: the English word");
  expect(std::strcmp(i18n::source(i18n::tr(C_("checkbox", "Tick"))), "Tick") == 0, "source(): the English word (a search name)");
  expect(i18n::interfaceText("Tick") && i18n::interfaceText(i18n::tr(C_("checkbox", "Tick"))), "interfaceText knows a sense's text");

  expect(i18n::setLanguage("pseudo", dir.string()), "pseudo");
  const char* p = i18n::tr(C_("checkbox", "Tick"));
  expect(std::strchr(p, '\x04') == nullptr && std::strstr(p, "checkbox") == nullptr, "pseudo text holds no context");

  // The Keys page's lines are whole sentences (SettingsKeysTheme.cpp put fragments side by side: "%s %s %s. %s %s?").
  i18n::setLanguage("en", dir.string());
  expect(keycaps::conflictQuestion("Ctrl+P", "Print", "Open") == "Ctrl+P is already used by Print. Use it for Open?", "conflict question, English");
  expect(keycaps::capturePrompt("Open") == "Press the new shortcut for Open (Esc cancels)", "capture prompt, English");
  i18n::setLanguage("xx", dir.string());
  expect(keycaps::conflictQuestion("Ctrl+P", "Print", "Open") == "[Ctrl+P] -> Print; Open ?", "conflict question: the language's whole sentence");
  expect(keycaps::capturePrompt("Open") == "Open: <Esc> bricht ab", "capture prompt: the language's whole sentence");
  {
    std::ifstream in("src/app/SettingsKeysTheme.cpp");
    const std::string src((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    expect(!src.empty(), "SettingsKeysTheme.cpp readable (run from the source folder)");
    expect(src.find("tr(\"is already used by\")") == std::string::npos && src.find("tr(\"Use it for\")") == std::string::npos &&
               src.find("tr(\"Press the new shortcut for\")") == std::string::npos,
           "the Keys page translates no sentence fragments");
  }
  i18n::setLanguage("en", dir.string());
  fs::remove_all(dir);
  // K-545c: the shipped catalogues (the per-language overlap crawls found the clipboard verb on Terrace's cutoff
  // lane and on the Pads choke field, and "1 bar" in English next to translated "2 bars").
  for (const char* lang : {"de", "es", "fr", "ja", "pt_BR"}) {
    const std::string L(lang);
    expect(i18n::setLanguage(lang, "assets/i18n"), ("shipped catalogue " + L).c_str());
    const std::string clip = i18n::tr(C_("clipboard", "Cut"));
    expect(clip != "Cut", (L + ": the clipboard Cut is translated").c_str());
    for (const char* ctx : {"cutoff", "render tail", "slice"}) {  // (the choke field keeps "Cut", next to "Cut By")
      const std::string key = std::string("\x04") + ctx + "\x04" "Cut";
      expect(std::string(i18n::tr(key.c_str())) != "Cut", (L + ": Cut (" + ctx + ") has its own entry").c_str());
    }
    expect(std::string(i18n::tr(C_("cutoff", "Cut"))) != clip, (L + ": the cutoff lane is not the clipboard verb").c_str());
    expect(std::string(i18n::tr(C_("choke group", "Cut"))) != clip, (L + ": the choke field is not the clipboard verb").c_str());
    expect(std::string(i18n::tr("1 bar")) != "1 bar", (L + ": 1 bar is translated").c_str());
    // K-545j: "and %d more selected" reads alike for one and many in English; each form has its own entry.
    for (const char* text : {"and %d more selected", "Changes this clip and the %d selected with it"}) {
      const std::string one = i18n::tr(("\x04" "one\x04" + std::string(text)).c_str()), many = i18n::tr(("\x04" "many\x04" + std::string(text)).c_str());
      expect(one != text && many != text, (L + ": '" + text + "' is translated for one and for many").c_str());
      expect(L == "ja" || one != many, (L + ": '" + text + "' words one apart from many").c_str());  // (Japanese has one form)
    }
  }
  i18n::setLanguage("en", "assets/i18n");
  // K-545: a heading's capitals in any language (a byte-wise toupper gave "CRêTE VRAIE", "SAíDA")
  expect(gl::i18n::upper("Crête vraie") == "CRÊTE VRAIE" && gl::i18n::upper("l'échantillon") == "L'ÉCHANTILLON", "a heading in capitals raises é and ê");
  expect(gl::i18n::upper("Saída ÷ ß 日本 dB") == "SAÍDA ÷ ß 日本 DB" && gl::i18n::upper("\xC3").size() == 1, "the capitals keep ÷, ß and Japanese, and stop at a cut character");
  return finish();
}
