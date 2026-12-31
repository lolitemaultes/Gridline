// Gridline — K-560: the written page. See Engrave.h.
#include "Engrave.h"
#include "NoteSpelling.h"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <map>
#include <utility>

namespace gl::notation {

std::vector<int> signatureSteps(Clef c, int fifths) {
  static constexpr int kSharps[7] = {38, 35, 39, 36, 33, 37, 34}, kFlats[7] = {34, 37, 33, 36, 32, 35, 31};  // on the treble staff
  std::vector<int> out;
  if (c == Clef::Drums) return out;
  for (int i = 0; i < std::min(7, std::abs(fifths)); ++i) {
    int step = fifths > 0 ? kSharps[i] : kFlats[i];
    step -= c == Clef::Bass ? 14 : c == Clef::Treble ? 0 : 7;
    if (c == Clef::Tenor && fifths > 0 && step > 30) step -= 7;  // (the first and the third would stand over the staff)
    out.push_back(step);
  }
  return out;
}

std::vector<int> splitVoices(const Reading& r, const std::vector<size_t>& which) {
  std::vector<int> out(which.size(), 0);
  std::vector<size_t> order(which.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  auto span = [&](size_t i) -> const Reading::Span& { return r.spans[which[i]]; };
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    const auto &x = span(a), &y = span(b);
    return x.start != y.start ? x.start < y.start : x.end != y.end ? x.end < y.end : x.pitch < y.pitch;
  });
  // Passages: notes that sound into each other. A passage of chords that follow on is one voice.
  for (size_t i = 0; i < order.size();) {
    size_t j = i;
    Tick end = 0;
    bool together = true;
    while (j < order.size() && (j == i || span(order[j]).start < end)) {
      together = together && (j == i || (span(order[j]).start == span(order[i]).start && span(order[j]).end == span(order[i]).end));
      end = std::max(end, span(order[j]).end);
      ++j;
    }
    if (!together) {
      struct Voice {
        Tick end = -1;
        double pitch = 0;
        double sum = 0;
        int n = 0;
      };
      std::array<Voice, 2> v;
      for (size_t k = i; k < j;) {
        size_t e = k;  // a chord: same start and end
        double pitch = 0;
        while (e < j && span(order[e]).start == span(order[k]).start && span(order[e]).end == span(order[k]).end) pitch += span(order[e++]).pitch;
        pitch /= static_cast<double>(e - k);
        const Tick a = span(order[k]).start;
        const bool free0 = v[0].end <= a, free1 = v[1].end <= a;
        int to = 0;
        if (free0 != free1) to = free0 ? 0 : 1;
        else if (v[0].n > 0 && v[1].n > 0) to = std::abs(pitch - v[0].pitch) <= std::abs(pitch - v[1].pitch) ? 0 : 1;
        else if (v[0].n > 0) to = 0;
        for (size_t m = k; m < e; ++m) out[order[m]] = to;
        Voice& w = v[static_cast<size_t>(to)];
        w.end = std::max(w.end, span(order[k]).end);
        w.pitch = pitch;
        w.sum += pitch * static_cast<double>(e - k);
        w.n += static_cast<int>(e - k);
        k = e;
      }
      if (v[0].n > 0 && v[1].n > 0 && v[1].sum / v[1].n > v[0].sum / v[0].n)
        for (size_t k = i; k < j; ++k) out[order[k]] = 1 - out[order[k]];
    }
    i = j;
  }
  return out;
}

namespace {

// Heads a step apart stand on both sides of the stem: the one the stem ends at keeps its side.
void setAside(PageEvent& e) {
  const size_t n = e.heads.size();
  for (size_t k = 1; k < n; ++k) {
    PageHead& h = e.heads[e.stemUp ? k : n - 1 - k];
    const PageHead& before = e.heads[e.stemUp ? k - 1 : n - k];
    if (std::abs(h.written.step - before.written.step) < 2 && before.aside == 0) h.aside = e.stemUp ? 1 : -1;
  }
}

// Accidentals of heads at one place, top down, each in the first column where none is less than a sixth away.
void setColumns(std::vector<PageHead*> heads) {
  std::sort(heads.begin(), heads.end(), [](const PageHead* a, const PageHead* b) { return a->written.step > b->written.step; });
  std::vector<int> last;
  for (PageHead* h : heads) {
    if (h->accidental == kNoAccidental) continue;
    size_t c = 0;
    while (c < last.size() && last[c] - h->written.step < 6) ++c;
    if (c == last.size()) last.push_back(0);
    last[c] = h->written.step;
    h->accidentalColumn = static_cast<int>(c);
  }
}

// Heads this many steps from the middle line have more than three ledger lines.
constexpr int kFar = 12;

// Notes far off the staff are written one or two octaves nearer, under a line (8va, 15ma; below: 8vb, 15mb). It covers
// whole bars, so that nobody has to look for its ends among the notes: it begins with a bar that has a note beyond three
// ledger lines, and ends after the first whole bar without one (before it, when that bar is hardly off the staff). A bar
// that would be as far off on the other side then keeps its ledger lines.
void setOctaves(std::vector<PageBar>& bars, int mid) {
  int line = 0;  // the bar before: its line, while that has not ended
  for (PageBar& bar : bars) {
    int low = 999, high = -999;
    for (const PageEvent& e : bar.events)
      for (const PageHead& h : e.heads) low = std::min(low, h.written.step - mid), high = std::max(high, h.written.step - mid);
    const int was = std::exchange(line, 0);
    if (low == 999) continue;  // (a rest: it ends here)
    for (const int dir : {1, -1}) {
      const int inner = dir > 0 ? low : -high, outer = dir > 0 ? high : -low;
      const bool far = outer >= kFar;
      if (!far && (was * dir <= 0 || outer < 8)) continue;
      const int by = far ? (outer - 7 >= kFar && inner >= 14 ? 2 : 1) : std::abs(was);
      if (inner - 7 * by < -7) continue;
      bar.octave = dir * by;
      if (far) line = bar.octave;
      for (PageEvent& e : bar.events)
        for (PageHead& h : e.heads) h.written.step -= 7 * bar.octave;
      break;
    }
  }
}

void finishBar(PageBar& bar, Clef clef, int fifths) {
  const int mid = middleLine(clef);
  const bool drums = clef == Clef::Drums;

  // Stems: by voice, else away from the head furthest from the middle line, a beam's the same way.
  std::map<int, int> beam;  // beam -> its heads' weight against the middle line
  auto weight = [mid](const PageEvent& e) {
    const int lo = e.heads.front().written.step - mid, hi = e.heads.back().written.step - mid;
    return std::abs(lo) > std::abs(hi) ? lo : hi;
  };
  for (const PageEvent& e : bar.events)
    if (e.beam >= 0 && !e.heads.empty()) {
      int& w = beam[e.beam * 2 + e.voice];
      const int x = weight(e);
      if (std::abs(x) > std::abs(w) || (std::abs(x) == std::abs(w) && x > w)) w = x;
    }
  for (PageEvent& e : bar.events) {
    if (e.heads.empty()) continue;
    if (bar.twoVoices || drums) e.stemUp = e.voice == 0;
    else e.stemUp = (e.beam >= 0 ? beam[e.beam * 2 + e.voice] : weight(e)) < 0;
    setAside(e);
  }
  // Two voices that start together with heads touching: the lower one stands to the right.
  for (PageEvent& e : bar.events) {
    if (e.voice != 1 || e.heads.empty()) continue;
    for (const PageEvent& u : bar.events) {
      if (u.voice != 0 || u.start != e.start || u.heads.empty()) continue;
      for (const PageHead& x : e.heads)
        for (const PageHead& y : u.heads) {
          const int d = y.written.step - x.written.step;
          const bool shared = d == 0 && y.written == x.written && u.value == e.value && u.dots == e.dots;  // one head, two stems
          if (d < 2 && !shared) e.moved = true;
        }
    }
  }
  if (drums) return;  // (no accidentals)
  // Accidentals in the order they are read, over both voices.
  BarAccidentals acc(fifths);
  for (size_t i = 0; i < bar.events.size();) {
    size_t j = i;
    std::vector<PageHead*> at;
    for (; j < bar.events.size() && bar.events[j].start == bar.events[i].start; ++j)
      for (PageHead& h : bar.events[j].heads) {
        h.accidental = acc.draw(h.written, h.tieFrom);
        at.push_back(&h);
      }
    setColumns(std::move(at));
    i = j;
  }
}

// A drum hit has no length of its own: each is written up to its voice's next one, no further than the end of its beat.
// Hands are the first voice, feet the second.
void readDrums(Reading& r, const std::vector<Note>& notes, const DrumKit& kit, std::vector<int>& voice) {
  voice.assign(r.spans.size(), 0);
  const std::vector<Tick> beats = beamGroups(r.meter, r.ppq);
  Tick bar = 0;
  for (const Tick b : beats) bar += b;
  bar = std::max<Tick>(1, bar);
  std::array<std::vector<Tick>, 2> hits;
  for (size_t i = 0; i < r.spans.size(); ++i) {
    voice[i] = kit.place(notes[i].pitch).foot ? 1 : 0;
    hits[static_cast<size_t>(voice[i])].push_back(r.spans[i].start);
  }
  for (auto& h : hits) std::sort(h.begin(), h.end());
  for (size_t i = 0; i < r.spans.size(); ++i) {
    Reading::Span& s = r.spans[i];
    const auto& h = hits[static_cast<size_t>(voice[i])];
    const auto next = std::upper_bound(h.begin(), h.end(), s.start);
    Tick end = s.start - s.start % bar;
    for (const Tick b : beats)
      if (end += b; end > s.start) break;
    s.end = next == h.end() ? end : std::min(end, *next);
  }
}

}  // namespace

Page engrave(const std::vector<Note>& notes, const Meter& meter, int ppq, Tick length, const Layout& l) {
  Page page;
  Reading r = read(notes, meter, ppq, l.reading);
  page.meter = r.meter;
  length = std::max(length, r.end);  // every staff as long as the longest
  const size_t nStaves = std::max<size_t>(1, l.staves.size());
  const bool drums = nStaves == 1 && !l.staves.empty() && l.staves[0] == Clef::Drums;
  std::vector<int> limbs;
  if (drums) readDrums(r, notes, l.kit, limbs);
  for (size_t st = 0; st < nStaves; ++st) {
    PageStaff staff;
    staff.clef = st < l.staves.size() ? l.staves[st] : Clef::Treble;
    std::vector<size_t> mine;
    for (size_t i = 0; i < r.spans.size(); ++i)
      if (nStaves == 1 || (r.spans[i].pitch >= l.split ? 0u : 1u) == st) mine.push_back(i);
    const std::vector<int> voice = drums ? limbs : l.twoVoices ? splitVoices(r, mine) : std::vector<int>(mine.size(), 0);
    std::array<std::vector<size_t>, 2> of;
    for (size_t i = 0; i < mine.size(); ++i) of[static_cast<size_t>(voice[i])].push_back(mine[i]);
    std::array<Score, 2> sc;
    if (drums)  // one head a hit: what would be tied on is a rest
      for (const auto& hands : of)
        for (const Bar& b : writeVoice(r, hands, length).bars)
          for (const Event& e : b.events)
            for (const Head& h : e.heads)
              if (h.tieTo && !h.tieFrom) r.spans[h.note].end = e.start + e.length;
    sc[0] = writeVoice(r, of[0], length);
    if (!of[1].empty()) sc[1] = writeVoice(r, of[1], length);
    staff.bars.resize(sc[0].bars.size());
    const Tick last = sc[0].bars.back().start + sc[0].bars.back().length;
    auto sounds = [](const Bar& b) { return std::any_of(b.events.begin(), b.events.end(), [](const Event& e) { return !e.rest(); }); };
    for (size_t b = 0; b < staff.bars.size(); ++b) {
      PageBar& pb = staff.bars[b];
      pb.start = sc[0].bars[b].start;
      pb.length = sc[0].bars[b].length;
      const bool upper = sounds(sc[0].bars[b]), lower = b < sc[1].bars.size() && sounds(sc[1].bars[b]);
      pb.twoVoices = upper && lower;
      for (int v = 0; v < 2; ++v) {
        if (v == 0 ? !upper && lower : !lower) continue;  // a silent voice is not written beside the other
        for (const Event& e : sc[static_cast<size_t>(v)].bars[b].events) {
          PageEvent p;
          p.start = e.start, p.length = e.length, p.value = e.value, p.dots = e.dots, p.barRest = e.barRest;
          p.beam = e.beam, p.tuplet = e.tuplet, p.voice = v;
          for (const Head& h : e.heads) {
            PageHead ph;
            ph.note = h.note, ph.pitch = h.pitch, ph.tieFrom = h.tieFrom, ph.tieTo = h.tieTo;
            if (h.note < l.over.size()) {
              ph.tieFrom = ph.tieFrom || ((l.over[h.note] & 1) != 0 && e.start == 0);
              ph.tieTo = ph.tieTo || ((l.over[h.note] & 2) != 0 && e.start + e.length == last);
            }
            const ChordNames chord = l.chordAt ? l.chordAt(r.spans[h.note].start) : ChordNames{};
            const uint8_t own = h.note < notes.size() ? notes[h.note].writtenAs : uint8_t{0};  // K-657
            if (spelling::counts(own, h.pitch - l.by))
              ph.written = spellAs(h.pitch, spelling::name(own).letter, spelling::name(own).accidental, l.soundingFifths, l.by, l.fifths);
            else
              ph.written = l.by == 0 ? spell(h.pitch, l.fifths, chord) : spellTransposed(h.pitch, l.soundingFifths, chord, l.by, l.fifths);
            if (drums) {
              const DrumPlace at = l.kit.place(h.pitch);
              ph.written = {at.step, 0}, ph.shape = at.head;
            }
            p.heads.push_back(ph);
          }
          std::stable_sort(p.heads.begin(), p.heads.end(), [](const PageHead& x, const PageHead& y) { return x.written.step < y.written.step; });
          pb.events.push_back(std::move(p));
        }
      }
      std::stable_sort(pb.events.begin(), pb.events.end(), [](const PageEvent& x, const PageEvent& y) { return x.start < y.start; });
    }
    if (!drums) setOctaves(staff.bars, middleLine(staff.clef));
    for (PageBar& pb : staff.bars) finishBar(pb, staff.clef, l.fifths);
    for (size_t v = 0; v < 2; ++v) staff.tuplets[v] = std::move(sc[v].tuplets);
    page.staves.push_back(std::move(staff));
  }
  return page;
}

}  // namespace gl::notation
