// Gridline - K-499: the control bar's chord readout. See BarChord.h.
#include "BarChord.h"
#include <algorithm>
#include <set>
#include "ChordSymbol.h"
#include "ChordTools.h"
#include "ClipLoop.h"
#include "Harmony.h"

namespace gl::barchord {

namespace {
void addSounding(const Pattern& p, Tick t, std::set<int>& out) {
  for (const auto& [channel, notes] : p.notes) {
    (void)channel;
    for (const Note& n : notes)
      if (!n.muted && n.start <= t && t < n.start + std::max<Tick>(1, n.length)) out.insert(n.pitch);
  }
}
}  // namespace

std::vector<int> songPitchesAt(const Song& s, Tick t) {
  std::set<int> got;
  for (const Clip& c : s.playlist) {
    if (c.kind != ClipKind::Pattern || c.muted || t < c.start || t >= c.start + s.clipLength(c)) continue;
    const Pattern* p = s.pattern(c.pattern);
    if (!p) continue;
    for (const ClipPass& pass : clipPasses(s, c))
      if (t >= c.start + pass.at && t < c.start + pass.at + pass.len) addSounding(*p, pass.content + (t - c.start - pass.at), got);
  }
  return std::vector<int>(got.begin(), got.end());
}

std::vector<int> patternPitchesAt(const Song& s, ObjectId pattern, Tick t) {
  std::set<int> got;
  if (const Pattern* p = s.pattern(pattern)) {
    const Tick len = std::max<Tick>(1, s.patternLength(*p));
    addSounding(*p, ((t % len) + len) % len, got);
  }
  return std::vector<int>(got.begin(), got.end());
}

std::string nameOf(const std::vector<int>& pitches) {
  std::set<int> classes;
  for (int p : pitches) classes.insert(((p % 12) + 12) % 12);
  if (classes.size() < 2) return "";
  std::vector<int> sorted = pitches;
  std::sort(sorted.begin(), sorted.end());
  sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
  chord::Chord c;
  if (!chord::detect(sorted, c)) return "";
  // An inversion reads with its bass ("C/E"), as the lane's chords write it.
  const int bass = ((sorted.front() % 12) + 12) % 12;
  if (c.fixedBass < 0 && bass != c.root) return chord::chordName(c) + "/" + chord::noteName(bass);
  return chord::chordName(c);
}

std::string readout(const Song& s, const Input& in) {
  if (const std::string held = nameOf(in.held); !held.empty()) return held;
  if (in.songTime)
    if (const HarmonyChord* c = harmony::chordAt(s.harmony, in.at)) return harmony::format(c->spell);
  if (in.playing) {
    const std::string sounding = nameOf(in.songTime ? songPitchesAt(s, in.at) : patternPitchesAt(s, in.pattern, in.at));
    if (!sounding.empty()) return sounding;
  }
  return "-";
}

}  // namespace gl::barchord
