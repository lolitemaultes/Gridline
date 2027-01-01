// Gridline - K-560 S0: a note moved by staff steps in the key, and the names of keys in a mode.
#include <chrono>
#include <cstdio>
#include <map>
#include <random>
#include <string>
#include <vector>
#include "../src/core/I18n.h"
#include "../src/core/NoteTools.h"
#include "../src/core/SmoothScore.h"
#include "Check.h"

using namespace gl::smoothscore;

int main() {
  // D major (2 sharps): E5 F#5 G5 .. ; F natural goes to the key's own notes
  expect(movedBySteps(76, 0, 2) == 76 && movedBySteps(76, 1, 2) == 78 && movedBySteps(76, 2, 2) == 79 && movedBySteps(76, -2, 2) == 73, "steps: in D major from E5");
  expect(movedBySteps(76, 7, 2) == 88 && movedBySteps(76, -7, 2) == 64, "steps: seven are an octave");
  expect(movedBySteps(77, 0, 2) == 77, "steps: none leaves a note outside the key as it is");
  expect(movedBySteps(60, -1, -2) == 58, "steps: in B flat major down from C is B flat");
  // (6 sharps: the window still writes E sharp as F, fault 12 of the plan; it takes the new spelling with its new look)
  bool same = true;
  for (int fifths = -5; fifths <= 5; ++fifths)
    for (int p = 12; p < 116; ++p)
      for (int k = -5; k <= 5; ++k)
        if (k != 0) same = same && spellPitch(movedBySteps(p, k, fifths), fifths).diatonicStep - spellPitch(p, fifths).diatonicStep == k;
  expect(same, "steps: the head lands that many lines and spaces away, in every key up to 5 flats and 5 sharps");
  expect(clampSteps({60, 120}, 20, 0) == 4 && clampSteps({4, 60}, -20, 0) == -2, "steps: held so that every note stays a MIDI pitch");
  expect(movedBySteps(120, clampSteps({60, 120}, 20, 0), 0) == 127, "steps: the highest lands on the top note");

  expect(keySignatureLabel(2, 5) == "D Dorian" && keySignatureLabel(7, 8) == "G Mixolydian", "label: a mode by its name");
  expect(keySignatureLabel(0, 1) == "C maj" && keySignatureLabel(9, 2) == "A min" && keySignatureLabel(9, 3) == "A min" && keySignatureLabel(0, 0) == "C maj",
         "label: major and minor as before");
  // The key's name in the interface language, for every key and scale there is.
  const std::string po = std::string(__FILE__).substr(0, std::string(__FILE__).rfind("tests")) + "assets/i18n";
  const int scales = static_cast<int>(gl::tools::scales().size());
  bool english = true;
  for (int root = 0; root < 12; ++root)
    for (int scale = 0; scale < scales; ++scale) english = english && keySignatureName(root, scale) == keySignatureLabel(root, scale);
  expect(english, "name: in English as the label");
  const struct { const char *code, *d, *b, *flat, *dorian; } kNames[] = {{"de", "D-Dur", "h-Moll", "B-Dur", "D dorisch"},
                                                                         {"es", "Re mayor", "Si menor", "Sib mayor", "Re d\u00f3rico"},
                                                                         {"fr", "R\u00e9 majeur", "Si mineur", "Sib majeur", "R\u00e9 dorien"},
                                                                         {"ja", "D\u30e1\u30b8\u30e3\u30fc", "B\u30de\u30a4\u30ca\u30fc", "Bb\u30e1\u30b8\u30e3\u30fc", "D\u30c9\u30ea\u30a2\u30f3"},
                                                                         {"pt_BR", "R\u00e9 maior", "Si menor", "Sib maior", "R\u00e9 d\u00f3rico"}};
  for (const auto& n : kNames) {
    expect(gl::i18n::setLanguage(n.code, po), (std::string("name: the catalogue loads, ") + n.code).c_str());
    expect(keySignatureName(2, 1) == n.d && keySignatureName(11, 2) == n.b && keySignatureName(10, 1) == n.flat && keySignatureName(2, 5) == n.dorian,
           (std::string("name: D major, B minor, B flat major and D Dorian, ") + n.code).c_str());
    std::string left;
    for (int root = 0; root < 12; ++root)
      for (int scale = 1; scale < scales; ++scale)
        if (const std::string label = keySignatureLabel(root, scale); keySignatureName(root, scale) == label &&
                                                                      !(std::string(n.code) == "de" && label.size() > 6 && label.compare(label.size() - 6, 6, " Blues") == 0))  // ("C Blues" in German too)
          left += label + ", ";
    bool signs = true;  // with real signs: the root's only, and nothing else is changed
    for (int root = 0; root < 12; ++root)
      for (int scale = 1; scale < scales; ++scale) {
        const std::string name = keySignatureName(root, scale);
        std::string shown = keySigns(name);
        const size_t sharp = shown.find("\u266f"), flat = shown.find("\u266d");
        signs = signs && shown.find('#') == std::string::npos && !(sharp != std::string::npos && flat != std::string::npos);
        const std::string label = keySignatureLabel(root, scale);
        signs = signs && (std::string(n.code) == "de" ? shown == name : (label[1] == '#') == (sharp != std::string::npos) && (label[1] == 'b') == (flat != std::string::npos));
        if (sharp != std::string::npos) shown.replace(sharp, 3, "#");
        if (flat != std::string::npos) shown.replace(flat, 3, "b");
        signs = signs && shown == name;
      }
    expect(signs, (std::string("name: its root's sharp or flat as a sign, ") + n.code).c_str());
    expect(left.empty(), (std::string("name: none left in English, ") + n.code + ": " + left).c_str());
  }
  gl::i18n::setLanguage("en", po);

  // Accidentals are read bar by bar: whatever a note's played time, what is drawn gives its pitch back.
  gl::Song s;
  s.ppq = 96;
  gl::Pattern pat;
  const gl::Tick bar = s.patternBarTicks(pat);
  std::mt19937 rng(7);
  bool reads = true;
  for (int round = 0; round < 400; ++round) {
    std::vector<gl::Note> notes(24);
    for (gl::Note& n : notes) n.start = static_cast<gl::Tick>(rng() % static_cast<unsigned>(3 * bar)), n.length = 24, n.pitch = 60 + static_cast<int>(rng() % 12);
    const int fifths = static_cast<int>(rng() % 11) - 5;
    std::map<std::pair<gl::Tick, int>, int> now;  // (bar, step) -> the accidental in force
    for (const ScoreNote& sn : layoutScoreNotes(s, pat, notes, ClefMode::Treble, QuantGrid::Sixteenth, fifths)) {
      const auto at = std::make_pair(sn.qStart / bar, sn.diatonicStep);
      if (sn.drawnAccidental != -2) now[at] = sn.drawnAccidental;
      const int inKey = diatonicToMidi(sn.diatonicStep, fifths), natural = diatonicToMidi(sn.diatonicStep, 0);
      reads = reads && (now.count(at) ? natural + now[at] : inKey) == notes[sn.noteIndex].pitch;
    }
  }
  expect(reads, "accidentals: notes rounded over a bar line read as their pitch, in 400 random patterns");

  std::vector<gl::Note> many(5000);
  for (size_t i = 0; i < many.size(); ++i) many[i].start = static_cast<gl::Tick>(i) * 24, many[i].length = 24, many[i].pitch = 48 + static_cast<int>(i * 7 % 36);
  const auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < 20; ++i) layoutScoreNotes(s, pat, many, ClefMode::Grand, QuantGrid::Sixteenth, 2);
  std::printf("# 5000 notes laid out in %.2f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20);
  return finish();
}
