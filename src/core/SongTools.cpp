// Gridline — song and piano roll helpers (J-31). See SongTools.h.
#include "SongTools.h"
#include "StepNotes.h"
#include <algorithm>
#include <cmath>
#include "ChordTools.h"
#include "ClampSafe.h"
#include "I18n.h"
#include "MenuOps.h"
#include "NoteTools.h"
#include "ClampSafe.h"

namespace gl::ops {

// ---------------------------------------------------------------- key markers ----

KeyAt keyAt(const Song& s, Tick t) {
  KeyAt k;
  for (size_t i = 0; i < s.markers.size(); ++i) {
    const Marker& m = s.markers[i];
    if (!m.isKey() || m.pos > t) continue;
    if (k.marker < 0 || m.pos >= s.markers[static_cast<size_t>(k.marker)].pos) {
      k.root = m.keyRoot;
      k.scale = m.keyScale;
      k.marker = static_cast<int>(i);
    }
  }
  if (const HarmonyKey* hk = harmony::keyAt(s.harmony, t);
      hk && (k.marker < 0 || hk->pos >= s.markers[static_cast<size_t>(k.marker)].pos)) {
    k.root = hk->root;
    k.scale = hk->scale;
    k.marker = -1;
    k.key = hk->id;
  }
  return k;
}

std::string keyName(int root, int scale) {
  const auto& sc = tools::scales();
  const std::string name = scale > 0 && scale < static_cast<int>(sc.size()) ? sc[static_cast<size_t>(scale)].name : "Chromatic";
  return chord::noteName(root) + " " + name;
}

int addKeyMarker(Document& d, Tick pos, int root, int scale) {
  Marker m;
  m.pos = std::max<Tick>(0, pos);
  m.keyRoot = ((root % 12) + 12) % 12;
  m.keyScale = gl::clampSafe(scale, 0, static_cast<int>(tools::scales().size()) - 1);
  m.name = keyName(m.keyRoot, m.keyScale);
  return addMarker(d, m);
}

Tick patternSongPosition(const Song& s, ObjectId pattern) {
  Tick best = -1, inGrid = -1;
  for (const auto& c : s.playlist) {
    if (c.kind != ClipKind::Pattern || c.pattern != pattern) continue;
    Tick& b = c.start < s.live.areaEnd ? inGrid : best;  // K-489: the arrangement's clip first, not the grid's copy
    if (b < 0 || c.start < b) b = c.start;
  }
  return std::max<Tick>(0, best >= 0 ? best : inGrid);
}

KeyAt patternKey(const Song& s, ObjectId pattern) { return keyAt(s, patternSongPosition(s, pattern)); }

Tick patternSongPosition(const Song& s, ObjectId pattern, ObjectId fromClip, Tick playhead) {
  const Clip* under = nullptr;
  for (const auto& c : s.playlist) {
    if (c.kind != ClipKind::Pattern || c.pattern != pattern) continue;
    if (fromClip != kNoId && c.id == fromClip) return std::max<Tick>(0, c.start);
    if (playhead >= 0 && !under && playhead >= c.start && playhead < c.start + s.clipLength(c)) under = &c;
  }
  return under ? std::max<Tick>(0, under->start) : patternSongPosition(s, pattern);
}
KeyAt patternKey(const Song& s, ObjectId pattern, ObjectId fromClip, Tick playhead) {
  return keyAt(s, patternSongPosition(s, pattern, fromClip, playhead));
}

// ----------------------------------------------------------- harmony timeline ----

uint16_t keyMask(int root, int scale) {
  const auto& sc = tools::scales();
  if (scale <= 0 || scale >= static_cast<int>(sc.size()) || root < 0) return 0;
  uint16_t m = 0;
  for (int st : sc[static_cast<size_t>(scale)].steps) m = static_cast<uint16_t>(m | (1u << (((root + st) % 12 + 12) % 12)));
  return m;
}

std::vector<HarmonySpan> harmonyTimeline(const Song& s, Tick until) {
  std::vector<HarmonySpan> out;
  const std::vector<harmony::Span> chords = harmony::resolvedChords(s.harmony);
  // Every place the chord or the key may change.
  std::vector<Tick> cuts;
  for (const auto& c : chords) cuts.push_back(c.start), cuts.push_back(c.end);
  for (const auto& k : s.harmony.keys) cuts.push_back(k.pos);
  for (const auto& m : s.markers)
    if (m.isKey()) cuts.push_back(m.pos);
  if (cuts.empty()) return out;
  std::sort(cuts.begin(), cuts.end());
  cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
  const Tick last = std::max(cuts.back(), until);
  if (cuts.back() < last) cuts.push_back(last);
  size_t ci = 0;
  for (size_t i = 0; i + 1 < cuts.size(); ++i) {
    const Tick a = std::max<Tick>(0, cuts[i]), b = cuts[i + 1];
    if (b <= a) continue;
    HarmonySpan sp;
    sp.start = a, sp.end = b;
    while (ci < chords.size() && chords[ci].end <= a) ++ci;
    if (ci < chords.size() && chords[ci].start <= a && chords[ci].chord) {
      const harmony::ChordSpell& c = chords[ci].chord->spell;
      const auto pcs = harmony::pitchClasses(c);
      for (int k = 0; k < 12; ++k)
        if (pcs[static_cast<size_t>(k)]) sp.pcMask = static_cast<uint16_t>(sp.pcMask | (1u << k));
      sp.root = static_cast<int8_t>(((c.root % 12) + 12) % 12);
      sp.bass = static_cast<int8_t>(c.bass >= 0 ? c.bass % 12 : sp.root);
    }
    const KeyAt k = keyAt(s, a);
    if (k.found()) {
      sp.keyRoot = static_cast<int8_t>(k.root);
      sp.keyScale = static_cast<int8_t>(k.scale);
      sp.keyMask = keyMask(k.root, k.scale);
    }
    if (!sp.hasChord() && sp.keyRoot < 0) continue;
    // one span while nothing changes
    if (!out.empty() && out.back().end == sp.start && out.back().pcMask == sp.pcMask && out.back().root == sp.root &&
        out.back().bass == sp.bass && out.back().keyRoot == sp.keyRoot && out.back().keyScale == sp.keyScale) {
      out.back().end = sp.end;
      continue;
    }
    out.push_back(sp);
  }
  return out;
}

// ----------------------------------------------------------- fit to chords ----

FitResult fitToChords(std::vector<Note>& notes, const std::vector<bool>* sel, const std::vector<HarmonySpan>& spans, Tick songAt, FitMode mode,
                      Tick beat) {
  FitResult r;
  const bool all = !sel || sel->empty();
  auto chosen = [&](size_t i) { return all || (i < sel->size() && (*sel)[i]); };
  const HarmonySpan* v = spans.data();
  const int n = static_cast<int>(spans.size());
  auto spanOf = [&](const Note& x) { return harmonySpanAt(v, n, static_cast<double>(songAt + x.start)); };
  // Follow the chord's root: the first chord under the chosen notes is the reference.
  int refRoot = -1;
  if (mode == FitMode::FollowRoot) {
    Tick first = 0;
    for (size_t i = 0; i < notes.size(); ++i) {
      if (!chosen(i)) continue;
      const HarmonySpan* sp = spanOf(notes[i]);
      if (sp && sp->hasChord() && (refRoot < 0 || notes[i].start < first)) refRoot = sp->root, first = notes[i].start;
    }
  }
  const Tick b = std::max<Tick>(1, beat);
  for (size_t i = 0; i < notes.size(); ++i) {
    if (!chosen(i)) continue;
    ++r.total;
    Note& x = notes[i];
    const HarmonySpan* sp = spanOf(x);
    const bool chord = sp && sp->hasChord();
    const bool key = sp && sp->hasKey();
    int p = x.pitch;
    if (mode == FitMode::FollowRoot) {
      if (chord && refRoot >= 0) {
        int d = ((sp->root - refRoot) % 12 + 12) % 12;
        if (d >= 6) d -= 12;
        p = clampSafe(x.pitch + d, 0, 127);
      }
    } else if (chord) {
      const bool onBeat = x.start % b == 0;
      const bool tone = (sp->pcMask >> (((x.pitch % 12) + 12) % 12)) & 1u;
      if (mode == FitMode::Nearest || onBeat)
        p = snapToPcMask(x.pitch, sp->pcMask);
      else if (!tone && key)  // keep passing notes: an off-beat note only has to be in the key
        p = snapToPcMask(x.pitch, sp->keyMask);
    } else if (key) {
      p = snapToPcMask(x.pitch, sp->keyMask);
    }
    if (p != x.pitch) {
      x.pitch = p;
      ++r.moved;
    }
  }
  return r;
}

Tick patternOrigin(const Song& s, ObjectId pattern, ObjectId fromClip, Tick playhead) {
  const Tick at = patternSongPosition(s, pattern, fromClip, playhead);
  const Clip* best = nullptr;
  for (const Clip& c : s.playlist)
    if (c.kind == ClipKind::Pattern && c.pattern == pattern && std::max<Tick>(0, c.start) == at && (!best || c.id == fromClip)) best = &c;
  return best ? at - best->offset : at;
}

bool reusedUnderOtherChords(const Song& s, ObjectId pattern, ObjectId fromClip, Tick playhead, Tick* otherAt) {
  const Pattern* p = s.pattern(pattern);
  if (!p) return false;
  const Tick len = std::max<Tick>(1, s.patternLength(*p));
  const Tick here = patternOrigin(s, pattern, fromClip, playhead);
  const std::vector<HarmonySpan> spans = harmonyTimeline(s, 0);
  // What the pattern hears from `at`: the spans over [at, at + len), relative to `at`.
  auto heard = [&](Tick at) {
    std::vector<HarmonySpan> out;
    for (const HarmonySpan& sp : spans) {
      if (sp.end <= at || sp.start >= at + len) continue;
      HarmonySpan x = sp;
      x.start = std::max(sp.start, at) - at;
      x.end = std::min(sp.end, at + len) - at;
      out.push_back(x);
    }
    return out;
  };
  const std::vector<HarmonySpan> mine = heard(here);
  for (const Clip& c : s.playlist) {
    if (c.kind != ClipKind::Pattern || c.pattern != pattern || c.start - c.offset == here) continue;
    if (heard(c.start - c.offset) != mine) {
      if (otherAt) *otherAt = c.start;
      return true;
    }
  }
  return false;
}

FitResult fitPattern(Document& d, const FitRequest& rq, FitMode mode, ObjectId* copied) {
  FitResult total;
  const Song& s0 = d.song();
  if (!s0.pattern(rq.pattern)) return total;
  const Tick songAt = rq.songAt >= 0 ? rq.songAt : patternOrigin(s0, rq.pattern, rq.fromClip, rq.playhead);
  const std::vector<HarmonySpan> spans = harmonyTimeline(s0, 0);
  d.beginGroup("Fit to chords");
  ObjectId pat = rq.pattern;
  if (rq.makeCopy && rq.fromClip != kNoId) {
    const ObjectId np = makeClipUnique(d, rq.fromClip);
    if (np != kNoId) pat = np;
    if (copied) *copied = np;
  }
  const Pattern* p = d.song().pattern(pat);
  std::vector<ObjectId> chans = rq.channels;
  if (chans.empty() && p)
    for (const auto& [ch, ns] : p->notes)
      if (!ns.empty()) chans.push_back(ch);
  const Tick beat = p ? std::max<Tick>(1, d.song().patternBeatTicks(*p)) : 96;
  for (ObjectId ch : chans) {
    p = d.song().pattern(pat);
    if (!p || (!rq.shownList && !p->notes.count(ch))) continue;
    std::vector<Note> notes = rq.shownList ? stepnotes::view(d.song(), *p, ch) : p->notes.at(ch);
    const auto it = rq.sel.find(ch);
    const FitResult r = fitToChords(notes, it == rq.sel.end() ? nullptr : &it->second, spans, songAt, mode, beat);
    if (it != rq.sel.end())
      for (size_t i = 0; i < notes.size() && i < it->second.size(); ++i)
        if (it->second[i]) total.selected[ch].push_back(notes[i]);
    total.moved += r.moved;
    total.total += r.total;
    if (r.moved > 0 && rq.shownList) stepnotes::write(d, pat, ch, std::move(notes), "Fit to chords");
    else if (r.moved > 0) d.setNotes(pat, ch, std::move(notes), "Fit to chords");
  }
  d.endGroup(false);
  return total;
}

// --------------------------------------------------------- quantized jumps ----

Tick jumpGrid(const Song& s, int mode) {
  switch (mode) {
    case 1: return s.beatTicks();
    case 2: return s.barTicks();
    case 3: return s.barTicks() * 2;
    case 4: return s.barTicks() * 4;
    case 5: return s.barTicks() * 8;
    default: return 0;
  }
}

const char* jumpGridName(int mode) {
  static const char* const n[] = {i18n::N_("At once"), i18n::N_("Next beat"), i18n::N_("Next bar"), i18n::N_("Next 2 bars"), i18n::N_("Next 4 bars"), i18n::N_("Next 8 bars")};
  return mode >= 0 && mode < kJumpGridCount ? n[mode] : "";
}

// ------------------------------------------------------------- MIDI snapping ----

int snapIncoming(int pitch, int root, int scale, bool on) {
  if (!on || scale <= 0) return pitch;
  return tools::snapPitchToScale(pitch, root, scale);
}

// ------------------------------------------------------------- ghost notes ----

GhostHit ghostNoteAt(const Pattern& p, ObjectId exclude, const std::set<ObjectId>& only, Tick t, int pitch) {
  GhostHit hit;
  Tick bestLen = 0;
  for (const auto& [ch, notes] : p.notes) {
    if (ch == exclude || (!only.empty() && !only.count(ch))) continue;
    for (size_t i = 0; i < notes.size(); ++i) {
      const Note& n = notes[i];
      if (n.pitch != pitch || t < n.start || t >= n.start + n.length) continue;
      if (hit.channel == kNoId || n.length < bestLen) {
        hit = {ch, static_cast<int>(i)};
        bestLen = n.length;
      }
    }
  }
  return hit;
}

void retarget(std::set<ObjectId>& edit, ObjectId from, ObjectId to) {
  if (from == to) return;
  edit.erase(to);
  if (from != kNoId) edit.insert(from);
}

std::vector<ObjectId> channelsWithNotes(const Song& s, const Pattern& p, ObjectId exclude) {
  std::vector<ObjectId> out;
  for (const Channel& c : s.channels) {
    if (c.id == exclude) continue;
    auto it = p.notes.find(c.id);
    if (it != p.notes.end() && !it->second.empty()) out.push_back(c.id);
  }
  return out;
}

void quantizeStarts(std::vector<Note>& notes, Tick grid) {
  if (grid <= 1) return;
  for (Note& n : notes) n.start = std::max<Tick>(0, ((n.start + grid / 2) / grid) * grid);
}

// ---------------------------------------------------------- background waveform ----

std::vector<std::pair<float, float>> waveformColumns(const float* L, const float* R, size_t frames, double sampleRate,
                                                     double secPerTick, double offsetSec, double t0, double ticksPerCol,
                                                     int cols) {
  std::vector<std::pair<float, float>> out(static_cast<size_t>(std::max(0, cols)), {0.0f, 0.0f});
  if (!L || frames == 0 || sampleRate <= 0 || secPerTick <= 0 || ticksPerCol <= 0) return out;
  for (int k = 0; k < cols; ++k) {
    const double a = (offsetSec + (t0 + ticksPerCol * k) * secPerTick) * sampleRate;
    const double b = (offsetSec + (t0 + ticksPerCol * (k + 1)) * secPerTick) * sampleRate;
    if (b <= 0 || a >= static_cast<double>(frames)) continue;
    const size_t i0 = static_cast<size_t>(std::max(0.0, std::floor(a)));
    const size_t i1 = std::min(frames, static_cast<size_t>(std::max(std::ceil(b), std::floor(a) + 1)));
    // Long columns read a bounded number of frames (evenly spaced).
    const size_t span = i1 > i0 ? i1 - i0 : 0;
    const size_t step = std::max<size_t>(1, span / 256);
    float lo = 0, hi = 0;
    for (size_t i = i0; i < i1; i += step) {
      const float v = R ? 0.5f * (L[i] + R[i]) : L[i];
      lo = std::min(lo, v);
      hi = std::max(hi, v);
    }
    out[static_cast<size_t>(k)] = {lo, hi};
  }
  return out;
}

}  // namespace gl::ops

namespace gl::ops {
std::vector<ChordSuggestion> suggestNextChords(const Song& s, Tick* startOut, Tick* lengthOut) {
  std::vector<ChordSuggestion> out;
  const auto spans = harmony::resolvedChords(s.harmony);
  if (spans.empty()) return out;
  const harmony::Span& last = spans.back();
  const Tick end = last.end, len = std::max<Tick>(1, last.end - last.start);
  if (startOut) *startOut = end;
  if (lengthOut) *lengthOut = len;
  const KeyAt k = keyAt(s, std::max<Tick>(0, end - 1));
  const int key = k.found() ? ((k.root % 12) + 12) % 12 : 0, scale = k.found() && k.scale > 0 ? k.scale : 1;
  // The lane's chords as a progression, with the tonic after the last one: "Back home". The others are what
  // fits there (alternatives: shared notes, diatonic or borrowed) and what a bolder regeneration picks.
  chord::ChordProgression p = harmony::progressionOf(s.harmony, 0, end, key, scale);
  const chord::Chord home = chord::diatonicChord(key, scale, 1);
  const size_t i = chord::addChord(p, home, -1);
  const std::vector<chord::Chord> alts = chord::alternatives(p, i, 12);
  auto spellOf = [&](const chord::Chord& c) { return harmony::spellOf(c, key, scale); };
  auto same = [&](const chord::Chord& a, const chord::Chord& b) { return harmony::format(spellOf(a)) == harmony::format(spellOf(b)); };
  const chord::Chord lastChord = harmony::chordOf(last.chord->spell);
  ChordSuggestion h;
  h.spell = spellOf(home), h.line = i18n::N_("Back home");
  out.push_back(h);
  // lift: a IV or V that fits (the dominant first), else the key's V
  chord::Chord lift = chord::diatonicChord(key, scale, 5);
  bool found = false;
  for (int want : {5, 4})
    for (const chord::Chord& c : alts)
      if (!found && chord::degreeOf(key, scale, c.root) == want && spellOf(c).triad == harmony::Triad::Major && !same(c, lastChord)) lift = c, found = true;
  ChordSuggestion l;
  l.spell = spellOf(lift), l.line = i18n::N_("Lifts toward the chorus");
  out.push_back(l);
  // darker: a minor or borrowed chord that fits, else a bold regeneration's pick, else the key's vi (or VI)
  auto darker = [&](const chord::Chord& c) {
    const harmony::ChordSpell sp = spellOf(c);
    const bool borrowed = !((keyMask(key, scale) >> (((c.root % 12) + 12) % 12)) & 1u);
    return (sp.triad == harmony::Triad::Minor || sp.triad == harmony::Triad::Diminished || borrowed) && !same(c, home) && !same(c, lift) &&
           !same(c, lastChord);
  };
  chord::Chord dark = chord::diatonicChord(key, scale, 6);
  found = false;
  {
    chord::ChordProgression bold = p;
    chord::regenerate(bold, {i}, 1.0, 477u);
    if (i < bold.chords.size() && darker(bold.chords[i])) dark = bold.chords[i], found = true;
  }
  for (const chord::Chord& c : alts)
    if (!found && darker(c)) dark = c, found = true;
  ChordSuggestion d;
  d.spell = spellOf(dark), d.line = i18n::N_("Darker turn");
  out.push_back(d);
  return out;
}
}  // namespace gl::ops
