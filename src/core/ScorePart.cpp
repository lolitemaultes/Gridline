// Gridline — K-560: how a channel is written. See ScorePart.h.
#include "ScorePart.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include "../engine/Slicing.h"
#include "../packs/models/models.h"
#include "PluginParams.h"
#include "SmoothScore.h"

namespace gl::scorepart {

using namespace smoothscore;

bool ownKit(const Channel& c) { return c.plugin.type == "gl.pads" || c.plugin.type == "gl.drumkit"; }
notation::DrumKit kitOf(const Channel& c) {
  const PluginState& st = c.plugin;
  auto param = [&](int i, int def) { return i < static_cast<int>(st.params.size()) ? static_cast<int>(std::lround(st.params[static_cast<size_t>(i)])) : def; };
  std::vector<std::pair<int, std::string>> pads;
  if (st.type == "gl.pads") {
    for (int k = 0; k < pp::kPadsAll; ++k) {
      std::string name = padDataGet(st.data, "N" + std::to_string(k + 1));
      if (name.empty()) {
        const std::string path = padSamplePath(st.data, k, 0);
        if (path.empty()) name = static_cast<size_t>(k) < builtinKit().size() ? builtinKit()[static_cast<size_t>(k)] : std::string();
        else if (path != "none") name = std::filesystem::u8path(path).stem().u8string();
      }
      const int key = param(pp::padE(k, pp::PadNote), -1);
      pads.emplace_back(key >= 0 ? key : param(pp::PadsBaseNote, 60) + k, name);
    }
  } else if (st.type == "gl.drumkit") {
    for (int k = 0; k < packs::models::kDrumPads; ++k) pads.emplace_back(param(packs::models::DmBaseNote, 60) + k, packs::models::drumPadName(k));
  }
  return pads.empty() ? notation::DrumKit() : notation::DrumKit(pads);
}

int writtenOf(const Channel* c, int clef) { return c && clef != static_cast<int>(ClefMode::Drums) ? c->scoreWritten : 0; }

int clefFor(const Channel* c, const std::vector<Note>& notes) {
  if (c && c->scoreClef >= 0) return c->scoreClef;
  return static_cast<int>(c && ownKit(*c) ? ClefMode::Drums : autoClefForNotes(notes));
}

std::pair<int, int> writtenKey(int root, int scale, int by) { return by % 12 == 0 ? std::make_pair(root, scale) : scale <= 0 ? std::make_pair(by, 1) : std::make_pair(root + by, scale); }
int writtenFifths(int root, int scale, int by) {
  const auto [r, sc] = writtenKey(root, scale, by);
  return keySignatureFifths(r, sc);
}
std::string writtenKeyLabel(int root, int scale, int by) {
  const auto [r, sc] = writtenKey(root, scale, by);
  return keySignatureLabel(r, sc);
}
std::string writtenKeyName(int root, int scale, int by) {
  const auto [r, sc] = writtenKey(root, scale, by);
  return keySignatureName(r, sc);
}

notation::ChordNames chordNames(const harmony::ChordSpell& c) {
  notation::ChordNames names;
  names.root = c.root, names.flat = c.flat;
  const auto tones = harmony::pitchClasses(c);
  for (size_t n = 0; n < tones.size(); ++n)
    if (tones[n]) names.tones = static_cast<uint16_t>(names.tones | (1u << n));
  return names;
}
harmony::ChordSpell writtenChord(harmony::ChordSpell c, int by, int from, int to) {
  if (by % 12 == 0) return c;
  const bool wasFlat = c.flat;
  const notation::ChordNames at = notation::transposed(chordNames(c), from, by, to);
  c.root = at.root, c.flat = at.flat;
  if (c.bass >= 0) {
    const notation::ChordNames bass = notation::transposed({c.bass, wasFlat, 0}, from, by, to);
    c.bass = bass.root;
    if (const int pc = at.root; pc == 0 || pc == 2 || pc == 4 || pc == 5 || pc == 7 || pc == 9 || pc == 11) c.flat = bass.flat;  // (one sign for both: the root's, if it has one)
  }
  return c;
}

std::string withSigns(const std::string& chord) {
  std::string out;
  for (const char c : chord) out += c == '#' ? "\xE2\x99\xAF" : c == 'b' ? "\xE2\x99\xAD" : std::string(1, c);
  return out;
}

int finestOf(const std::vector<Note>& notes, int ppq) {
  const Tick fine = ppq / 8, sixteenth = ppq / 4, third = ppq / 6;
  if (fine <= 0 || ppq % 24 != 0) return 2;
  bool some = false;
  for (const Note& n : notes) {
    if (n.start % fine != 0 && n.start % third != 0) return 2;
    some = some || (n.start % sixteenth != 0 && n.start % third != 0);
  }
  return some ? 3 : 2;
}

}  // namespace gl::scorepart
