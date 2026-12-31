// Gridline — K-560: a song as written music. See SheetSong.h.
#include "SheetSong.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include "Automation.h"
#include "ClipLoop.h"
#include "ClipPlayback.h"
#include "Lanes.h"
#include "Meter.h"
#include "ScorePart.h"
#include "SmoothScore.h"
#include "SongTools.h"
#include "StepNotes.h"

namespace gl::sheet {

namespace {

constexpr size_t kPartNotes = size_t{1} << 32;  // the heads' numbers of one part and the next

// Clips as they play, `s` without lanes of its own (lanes::burnSong).
std::vector<Note> arranged(const Song& s, ObjectId channel, Tick from) {
  std::vector<Note> out;
  const Tick stop = s.lengthTicks();
  for (const Clip& c : s.playlist) {
    if (c.kind != ClipKind::Pattern || c.muted || c.start < s.live.areaEnd) continue;
    if (c.track >= 0 && static_cast<size_t>(c.track) < s.tracks.size() && s.tracks[static_cast<size_t>(c.track)].muted) continue;
    if (!s.pattern(c.pattern)) continue;
    const std::vector<Note> notes = stepnotes::view(s, c.pattern, channel);
    if (notes.empty()) continue;
    const Tick clipEnd = std::min(c.start + s.clipLength(c), stop);
    for (const ClipPass& ps : clipPasses(s, c)) {
      const Tick at = c.start + ps.at, end = std::min(at + ps.len, clipEnd);
      for (const Note& n : notes) {
        const Tick on = at + n.start - ps.content;
        if (n.muted || n.start < ps.content || on >= end) continue;
        Note x = n;
        Tick a = on, b = std::min(on + n.length, clipEnd);
        float aFrac = 0, bFrac = 0, pitch = static_cast<float>(n.pitch), velocity = static_cast<float>(n.velocity) / 127.0f;
        if (clipplay::active(c)) clipplay::apply(c, c.start, a, b, aFrac, bFrac, pitch, velocity);
        b = std::min(b, clipEnd);
        if (b <= a) continue;
        x.start = a - from, x.length = b - a, x.pitch = static_cast<int>(std::lround(pitch));
        if (x.start < 0) continue;
        if (x.pitch != n.pitch) x.writtenAs = 0;
        out.push_back(std::move(x));
      }
    }
  }
  std::stable_sort(out.begin(), out.end(), [](const Note& x, const Note& y) { return x.start != y.start ? x.start < y.start : x.pitch < y.pitch; });
  return out;
}

std::vector<Note> heard(std::vector<Note> notes) {
  notes.erase(std::remove_if(notes.begin(), notes.end(), [](const Note& n) { return n.muted || n.length <= 0; }), notes.end());
  return notes;
}

// Metres and keys, each at a bar line. A bar cut short by the next metre is written in a metre of its own.
std::vector<Section> sectionsOf(const Song& s, const MeterMap& map, Tick from, Tick end, const Choice& c, Tick songAt) {
  std::vector<Section> out;
  auto put = [&](Tick start, Tick length, int num, int den) {
    Section x;
    x.start = start, x.length = length, x.meter = {num, den};
    out.push_back(x);
  };
  const auto& segs = map.segments();
  for (size_t i = map.segIndex(from); i < segs.size(); ++i) {
    const Tick a = std::max(segs[i].start, from) - from, bar = std::max<Tick>(1, segs[i].bar);
    const bool last = i + 1 == segs.size() || segs[i + 1].start - from >= end;
    if (a >= end && !out.empty()) break;
    const Tick b = last ? a + (std::max<Tick>(1, end - a) + bar - 1) / bar * bar : segs[i + 1].start - from;
    const Tick whole = (b - a) / bar * bar, rest = b - a - whole;
    if (whole > 0) put(a, whole, segs[i].num, segs[i].den);
    if (rest > 0) {
      int den = segs[i].den;
      const Tick wholeNote = static_cast<Tick>(s.ppq) * 4;
      while (den < 32 && rest * den % wholeNote != 0) den *= 2;
      put(a + whole, rest, std::max(1, static_cast<int>(rest * den / wholeNote)), den);
    }
    if (last) break;
  }
  auto keyed = [&](Section& x, Tick t) {
    const ops::KeyAt k = ops::keyAt(s, t);
    x.keyRoot = k.found() ? k.root : c.keyRoot, x.keyScale = k.found() ? k.scale : c.keyScale;
  };
  for (Section& x : out) keyed(x, from + songAt);
  std::vector<Tick> keys;
  for (const HarmonyKey& k : s.harmony.keys) keys.push_back(k.pos);
  for (const Marker& m : s.markers)
    if (m.isKey()) keys.push_back(m.pos);
  std::sort(keys.begin(), keys.end());
  for (const Tick key : keys) {
    const Tick pos = key - from - songAt;
    if (pos <= 0 || pos >= end) continue;
    size_t i = 0;
    while (i + 1 < out.size() && out[i + 1].start <= pos) ++i;
    const Tick bar = std::max<Tick>(1, static_cast<Tick>(s.ppq) * 4 * out[i].meter.num / out[i].meter.den);
    const Tick at = out[i].start + (pos - out[i].start + bar / 2) / bar * bar;  // the nearest bar line
    if (at > out[i].start && at < out[i].start + out[i].length) {
      Section rest = out[i];
      rest.start = at, rest.length = out[i].start + out[i].length - at;
      out[i].length = at - out[i].start;
      out.insert(out.begin() + static_cast<std::ptrdiff_t>(++i), rest);
    } else if (at > out[i].start) {
      ++i;
    }
    for (; i < out.size(); ++i) keyed(out[i], key);
  }
  for (size_t i = 1; i < out.size(); ++i) {
    out[i].newMeter = out[i].meter.num != out[i - 1].meter.num || out[i].meter.den != out[i - 1].meter.den;
    out[i].newKey = scorepart::soundingFifths(out[i].keyRoot, out[i].keyScale) != scorepart::soundingFifths(out[i - 1].keyRoot, out[i - 1].keyScale);
  }
  return out;
}

notation::Layout layoutOf(const Channel* c, int clef) {
  using smoothscore::ClefMode;
  using notation::Clef;
  notation::Layout l;
  switch (static_cast<ClefMode>(clef)) {
    case ClefMode::Treble: l.staves = {Clef::Treble}; break;
    case ClefMode::Bass: l.staves = {Clef::Bass}; break;
    case ClefMode::Grand: l.staves = {Clef::Treble, Clef::Bass}; break;
    case ClefMode::Alto: l.staves = {Clef::Alto}; break;
    case ClefMode::Tenor: l.staves = {Clef::Tenor}; break;
    case ClefMode::Drums:
      l.staves = {Clef::Drums};
      if (c) l.kit = scorepart::kitOf(*c);
      break;
  }
  return l;
}

std::atomic<int> burns{0};

// `song` without lanes of its own. Once for all its channels: it copies the song.
const Song& flat(const Song& song, Song& room) {
  if (!lanes::needsBurn(song)) return song;
  ++burns;
  room = song, lanes::burnSong(room);
  return room;
}

}  // namespace

int songsBurnt() { return burns; }

std::vector<Note> arrangedNotes(const Song& song, ObjectId channel, Tick from) {
  Song room;
  return arranged(flat(song, room), channel, from);
}

std::vector<ObjectId> channelsWithNotes(const Song& s, ObjectId pattern) {
  std::vector<ObjectId> all, only;
  const Tick from = std::max<Tick>(0, s.live.areaEnd);
  Song room;
  const Song& played = flat(s, room);
  for (const Channel& c : s.channels) {
    if (!arranged(played, c.id, from).empty()) all.push_back(c.id);
    if (s.pattern(pattern) && !heard(stepnotes::view(s, pattern, c.id)).empty()) only.push_back(c.id);
  }
  return all.empty() ? only : all;
}

size_t Sheet::sectionAt(Tick t) const {
  const auto after = std::upper_bound(sections.begin(), sections.end(), t, [](Tick x, const Section& s) { return x < s.start; });
  return after == sections.begin() ? 0 : static_cast<size_t>(after - sections.begin()) - 1;
}

Sheet write(const Song& song, const Choice& c) {
  Sheet k;
  Song room;
  const Song& s = flat(song, room);
  k.ppq = std::max(1, s.ppq);
  Tick from = std::max<Tick>(0, s.live.areaEnd), songAt = 0;
  std::vector<std::vector<Note>> notes;
  bool any = false;
  for (const Channel& ch : s.channels) notes.push_back(arranged(s, ch.id, from)), any = any || !notes.back().empty();
  const Pattern* const pattern = any ? nullptr : s.pattern(c.pattern);
  if (pattern) {
    from = 0, songAt = c.patternAt;
    for (size_t i = 0; i < s.channels.size(); ++i) notes[i] = heard(stepnotes::view(s, c.pattern, s.channels[i].id));
  }
  Tick end = 0;
  int finest = 2;
  for (size_t i = 0; i < s.channels.size(); ++i) {
    if (notes[i].empty()) continue;
    for (const Note& n : notes[i]) end = std::max(end, n.start + n.length);  // (a part has as many bars as the song)
    if (c.channel != kNoId && s.channels[i].id != c.channel) continue;
    const Channel& ch = s.channels[i];
    Part p;
    p.ch = ch.id, p.name = ch.name, p.notes = std::move(notes[i]);
    p.clef = scorepart::clefFor(&ch, p.notes);
    p.written = c.channel != kNoId && c.written != -1000 && p.clef != static_cast<int>(smoothscore::ClefMode::Drums) ? c.written : scorepart::writtenOf(&ch, p.clef);
    p.offset = kPartNotes * k.parts.size();
    finest = std::max(finest, scorepart::finestOf(p.notes, k.ppq));
    k.parts.push_back(std::move(p));
  }
  if (k.parts.empty()) return k;
  TempoMap tempo;
  tempo.build(s);
  k.bpm = tempo.bpmAt(static_cast<double>(from + songAt));
  const MeterMap map = pattern ? MeterMap::forPattern(s, pattern) : MeterMap(s);
  // A last note let go a little after a bar line does not open another bar.
  const Tick slack = std::min<Tick>(k.ppq / 8, end - 1);
  k.sections = sectionsOf(s, map, from, end - slack, c, songAt);
  k.length = k.sections.back().start + k.sections.back().length;
  for (Section& x : k.sections)
    for (const Part& p : k.parts)
      x.fifths.push_back(p.clef == static_cast<int>(smoothscore::ClefMode::Drums) ? 0 : scorepart::writtenFifths(x.keyRoot, x.keyScale, p.written));
  k.page.meter = k.sections.front().meter;

  // The chords, as they sound: the notes' names go by them. Written: as the staff they stand over, the first part's.
  struct Over {
    Tick start, end;
    notation::ChordNames names;
  };
  std::vector<Over> over;
  for (const harmony::Span& x : harmony::resolvedChords(s.harmony)) {
    if (!x.chord) continue;
    const Tick a = std::max<Tick>(0, x.start - songAt - from), b = std::min(x.end - songAt - from, k.length);
    if (b <= a) continue;
    over.push_back({a, b, scorepart::chordNames(x.chord->spell)});
    const Section& in = k.sections[k.sectionAt(a)];
    const int by = k.parts.front().clef == static_cast<int>(smoothscore::ClefMode::Drums) ? 0 : k.parts.front().written;
    k.chords.push_back({a, b, scorepart::writtenChord(x.chord->spell, by, scorepart::soundingFifths(in.keyRoot, in.keyScale), scorepart::writtenFifths(in.keyRoot, in.keyScale, by))});
  }

  const Tick unit = (static_cast<Tick>(k.ppq) >> finest) / 2;  // (rounded to the finest value a note is on that side of a section's end)
  for (size_t i = 0; i < k.parts.size(); ++i) {
    Part& p = k.parts[i];
    const Channel* const ch = s.channel(p.ch);
    notation::Layout l = layoutOf(ch, p.clef);
    p.first = k.page.staves.size(), p.count = l.staves.size();
    for (const notation::Clef clef : l.staves) {
      notation::PageStaff st;
      st.clef = clef;
      k.page.staves.push_back(std::move(st));
    }
    l.reading.finest = static_cast<notation::Value>(static_cast<int>(notation::Value::Quarter) + finest);
    l.by = p.written;
    struct Played {
      size_t note;
      Tick on, off;
    };
    std::vector<std::vector<Played>> in(k.sections.size());
    for (size_t n = 0; n < p.notes.size(); ++n) {
      const Tick start = p.notes[n].start, stop = start + p.notes[n].length;
      Tick on = start, off = stop;
      const size_t first = k.sectionAt(start);
      for (size_t y = first + 1; y < k.sections.size() && k.sections[y].start < stop; ++y) {  // what is played around a section's start is on it, not tied over it
        const Tick at = k.sections[y].start;
        if (on < at && at - on <= unit && off > at) on = at;
        if (off > at && off - at <= unit && on < at) off = at;
      }
      for (size_t y = first; y < k.sections.size() && k.sections[y].start < off; ++y)
        if (on < k.sections[y].start + k.sections[y].length) in[y].push_back({n, on, off});
    }
    for (size_t sec = 0; sec < k.sections.size(); ++sec) {
      const Section& x = k.sections[sec];
      const Tick a = x.start, b = x.start + x.length;
      l.fifths = x.fifths[i], l.soundingFifths = scorepart::soundingFifths(x.keyRoot, x.keyScale);
      l.chordAt = [&](Tick t) {
        const auto o = std::partition_point(over.begin(), over.end(), [&](const Over& v) { return v.end <= t + a; });
        return o != over.end() && o->start <= t + a ? o->names : notation::ChordNames();
      };
      l.over.clear();
      std::vector<Note> here;
      std::vector<size_t> which;
      for (const auto& [n, on, off] : in[sec]) {
        Note cut = p.notes[n];
        cut.start = std::max(on, a) - a, cut.length = std::min(off, b) - a - cut.start;
        cut.pitch = std::clamp(cut.pitch + p.written, 0, 127);
        l.over.push_back(static_cast<uint8_t>((on < a ? 1 : 0) | (off > b && b < k.length ? 2 : 0)));
        here.push_back(std::move(cut)), which.push_back(n);
      }
      notation::Page page = notation::engrave(here, x.meter, k.ppq, x.length, l);
      for (size_t st = 0; st < page.staves.size(); ++st) {
        notation::PageStaff& to = k.page.staves[p.first + st];
        const int had[2] = {static_cast<int>(to.tuplets[0].size()), static_cast<int>(to.tuplets[1].size())};
        for (notation::PageBar& bar : page.staves[st].bars) {
          if (bar.start >= x.length) break;
          bar.start += a;
          for (notation::PageEvent& e : bar.events) {
            e.start += a;
            if (e.tuplet >= 0) e.tuplet += had[e.voice];
            for (notation::PageHead& h : e.heads) h.note = p.offset + which[h.note];
          }
          to.bars.push_back(std::move(bar));
        }
        for (int v = 0; v < 2; ++v)
          for (notation::Tuplet t : page.staves[st].tuplets[v]) t.start += a, to.tuplets[v].push_back(t);
      }
    }
    p.places = notation::wordPlaces(k.page, p.first, p.count, p.notes, p.offset);
    p.marks = notation::wordMarks(p.places);
  }
  return k;
}

}  // namespace gl::sheet
