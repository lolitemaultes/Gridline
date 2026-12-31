// Gridline - Plasma: an effect control's label as shown ("FILTER TYPE" -> "Filter type"). Kept apart from the editor
// so it can be tested (tests/packs/test_k535_plasma_labels.cpp).
#pragma once
#include <cctype>
#include <cstring>
#include <string>

namespace gl::packs::plasma {

// Sentence case for an effect control label. Abbreviations keep their capitals (HQ, HPF, LPF, IR, Q); a trailing band
// letter of the multiband dynamics ("THRESH L" / "M" / "H") names the band ("Low thresh"), a trailing L / R of a
// stereo control the channel ("TIME L" -> "Left time"); the multiband band gains "L" / "M" / "H" read "Low" / "Mid" /
// "High".
inline std::string niceLabel(const char* s) {
  std::string o = s ? s : "";
  if (o == "Q") return o;
  if (o == "BPM") return "Tempo sync";
  if (o == "FREQ") return "Frequency";
  if (o == "MIX") return "Mix";
  if (o == "PRE-DLY") return "Pre-delay";  // K-539: read as a cut-off word
  if (o == "L") return "Low";
  if (o == "M") return "Mid";
  if (o == "H") return "High";
  auto isAbbrev = [](const std::string& w) { return w == "HQ" || w == "HPF" || w == "LPF" || w == "IR" || w == "Q"; };
  // words in sentence case: the first one capitalised, the rest lower case, abbreviations as they are
  auto sentence = [&](const std::string& in, bool first) {
    std::string out, w;
    auto flush = [&]() {
      if (w.empty()) return;
      if (!isAbbrev(w))
        for (size_t i = 0; i < w.size(); ++i)
          w[i] = static_cast<char>(i == 0 && first ? std::toupper(static_cast<unsigned char>(w[i])) : std::tolower(static_cast<unsigned char>(w[i])));
      out += w, w.clear(), first = false;
    };
    for (char ch : in) {
      if (ch == ' ') {
        flush();
        out += ' ';
      } else {
        w += ch;
      }
    }
    flush();
    return out;
  };
  if (o.size() > 2 && o[o.size() - 2] == ' ') {
    const char k = o.back();
    const std::string base = o.substr(0, o.size() - 2);
    static const char* const kBandBases[] = {"BELOW", "DEADBAND", "RATIO", "THRESH"};
    bool bandBase = false;
    for (const char* b : kBandBases) bandBase = bandBase || base == b;
    if (k == 'M' || k == 'H' || (k == 'L' && bandBase))  // a band of the multiband dynamics
      return std::string(k == 'L' ? "Low " : k == 'M' ? "Mid " : "High ") + sentence(base, false);
    if (k == 'L' || k == 'R')  // a channel's own control
      return std::string(k == 'L' ? "Left " : "Right ") + sentence(base, false);
  }
  return sentence(o, true);
}

}  // namespace gl::packs::plasma
