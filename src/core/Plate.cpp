// Gridline — K-560: places on the written page. See Plate.h.
#include "Plate.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace gl::notation {

namespace {

constexpr float kLead = 1.5f;        // bar line to the first head's left side, at least
constexpr float kTail = 0.7f;        // the last thing to the bar line, at least
constexpr float kApart = 0.45f;      // between the things of two moments, at least
constexpr float kBeforeSign = 0.95f;  // and before an accidental: clearly more than from it to its own head
constexpr float kEighth = 3.9f;      // an eighth's room; longer and shorter values by a power of their length
constexpr float kLeast = 1.9f;       // the shortest value's
constexpr float kStemLong = 3.5f, kBeamLong = 3.1f;
constexpr float kFlagClear = 0.4f;  // a stem down with a flag is longer: the flag hangs back beside the head
constexpr int kTwoOctaves = 14;  // two octaves between two heads of a chord: each side has its own stem
constexpr float kAccidentalOut = 1.45f, kAccidentalStep = 1.20f, kAccidentalHalf = 0.5f;
constexpr float kDotOut = 1.15f, kDotStep = 0.5f;
constexpr float kMovedOut = 1.32f;
constexpr float kLineClear = 1.1f;   // and before the accidental the pattern starts with
constexpr float kLineText = 0.6f, kLineBar = 0.5f;  // the play line before a bar's first text, and after the bar line
constexpr float kLineBefore = 1.35f;  // the play line before a head's middle, at least

float room(Tick t, int ppq) {
  const float e = static_cast<float>(t) * 2.0f / static_cast<float>(std::max(1, ppq));
  return std::max(kLeast, kEighth * std::pow(e, 0.55f));
}
float headHalf(Value v) { return v == Value::Whole ? kWholeHalf : kHeadHalf; }

// How far a rest reaches from its place (RestMark::y).
float restUp(Value v) { return v == Value::Quarter ? 1.5f : v >= Value::ThirtySecond ? 1.7f : 1.0f; }
float restDown(Value v) { return v == Value::Quarter ? 1.5f : v >= Value::Sixteenth ? 2.0f : v == Value::Eighth ? 1.0f : 0.5f; }

// A head's right side, from its moment's place.
float headRight(const PageEvent& e, const PageHead& h) { return (e.moved ? kMovedOut : 0.0f) + static_cast<float>(h.aside) * kAsideOut + headHalf(e.value); }

// What stands left and right of a moment's head place.
struct Reach {
  float left = 0, right = 0;
  bool sign = false;  // an accidental is what stands leftmost
};

Reach reachOf(const PageEvent& e) {
  Reach r;
  if (e.heads.empty()) {
    r.left = r.right = 0.65f;
    r.right += static_cast<float>(e.dots) * kDotStep + (e.dots ? 0.35f : 0.0f);
    return r;
  }
  const float by = e.moved ? kMovedOut : 0.0f, half = headHalf(e.value);
  float lo = -half + by, hi = half + by;
  for (const PageHead& h : e.heads) {
    lo = std::min(lo, by + static_cast<float>(h.aside) * kAsideOut - half);
    hi = std::max(hi, by + static_cast<float>(h.aside) * kAsideOut + half);
  }
  if (e.dots > 0) hi += 0.35f + static_cast<float>(e.dots) * kDotStep;
  if (flags(e.value) > 0 && e.beam < 0 && e.stemUp) hi = std::max(hi, by + kStemOut + 1.05f);
  r.left = -lo;
  r.right = hi;
  return r;
}

void extend(PlateStaff& s, float y0, float y1) {
  s.top = std::min(s.top, std::min(y0, y1));
  s.bottom = std::max(s.bottom, std::max(y0, y1));
}

// A bar's moments and its width.
void setPlaces(PlateBar& out, const Page& page, size_t b, int ppq) {
  std::map<Tick, Reach> at;
  for (const PageStaff& staff : page.staves) {
    if (b >= staff.bars.size()) continue;
    const auto& ev = staff.bars[b].events;
    for (size_t i = 0; i < ev.size();) {
      size_t j = i;
      Reach r;
      bool asideLeft = false;
      int columns = 0, dots = 0;
      float heads = 0;
      for (; j < ev.size() && ev[j].start == ev[i].start; ++j) {
        if (ev[j].barRest) continue;
        const Reach q = reachOf(ev[j]);
        r.left = std::max(r.left, q.left), r.right = std::max(r.right, q.right);
        for (const PageHead& h : ev[j].heads) {
          asideLeft = asideLeft || h.aside < 0;
          heads = std::max(heads, headRight(ev[j], h)), dots = std::max(dots, ev[j].dots);
          if (h.accidental != kNoAccidental) columns = std::max(columns, h.accidentalColumn + 1);
        }
      }
      if (dots > 0) r.right = std::max(r.right, heads + 0.35f + static_cast<float>(dots) * kDotStep);
      if (columns > 0)
        r.left = std::max(r.left, kAccidentalOut + static_cast<float>(columns - 1) * kAccidentalStep + kAccidentalHalf + (asideLeft ? kAsideOut : 0.0f)), r.sign = true;
      Reach& a = at[ev[i].start];
      a.left = std::max(a.left, r.left), a.right = std::max(a.right, r.right), a.sign = a.sign || r.sign;
      i = j;
    }
  }
  if (at.empty()) at[out.start] = {};
  float x = 0;
  const std::pair<const Tick, Reach>* before = nullptr;
  for (const auto& m : at) {
    if (!before) x = out.lead + kLead + std::max(kHeadHalf, m.second.left) + (m.second.left > 1.0f ? -0.5f : 0.0f);
    else x += std::max(room(m.first - before->first, ppq), before->second.right + m.second.left + (m.second.sign ? kBeforeSign : kApart));
    const bool opening = !before && b == 0 && m.second.sign;  // (nothing before it: the play line has room to stand clear)
    if (opening) x += kLineClear - 0.35f;
    out.places.emplace_back(m.first, x);
    out.lines.emplace_back(m.first, x - std::max(kLineBefore, m.second.left + (opening ? kLineClear : 0.35f)));
    before = &m;
  }
  out.width = std::max(x + std::max(room(out.start + out.length - before->first, ppq) * 0.92f, before->second.right + kTail), 8.0f);
}

// Room for the texts: what stands after two that would touch, or after one that would reach over a bar line, moves on.
// `next`: where the bar after it starts its music (a text after the last note stands on the way there).
void setTexts(PlateBar& bar, const std::vector<PageText>& texts, float next) {
  const Tick end = bar.start + bar.length;
  struct Stand {
    size_t gap = 0;  // it stands between this moment and the next one,
    float in = 0;    // so far on the way
  };
  auto standOf = [&](Tick t) {
    size_t k = 0;
    while (k + 1 < bar.places.size() && bar.places[k + 1].first <= t) ++k;
    const Tick t0 = bar.places[k].first, t1 = k + 1 < bar.places.size() ? bar.places[k + 1].first : end;
    return Stand{k, t <= t0 ? 0.0f : static_cast<float>(t - t0) / static_cast<float>(t1 - t0)};
  };
  auto xOf = [&](const Stand& s) {
    const float x0 = bar.places[s.gap].second, x1 = s.gap + 1 < bar.places.size() ? bar.places[s.gap + 1].second : bar.width + next;
    return x0 + s.in * (x1 - x0);
  };
  std::map<int, const PageText*> before;  // the last one on each line
  const auto from = std::lower_bound(texts.begin(), texts.end(), bar.start, [](const PageText& t, Tick v) { return t.at < v; });
  for (auto t = from; t != texts.end() && t->at < end; ++t) {
    const Stand s = standOf(t->at);
    const PageText* const p = std::exchange(before[t->line], &*t);
    const Stand ps = p ? standOf(p->at) : Stand{};
    const float x = xOf(s), want = (p ? xOf(ps) + p->right + kTextApart : (t->at == bar.places.front().first ? kLineBar + kLineText : kTextClear)) + t->left;
    if (want <= x) continue;
    // Everything from the next moment on moves (from its own, if it stands at one): so far that it gets there, less what the
    // one before moves along when it stands in the same gap.
    const size_t first = s.in > 0 ? s.gap + 1 : s.gap;
    const float along = p && ps.in > 0 && ps.gap + 1 == first ? ps.in : 0.0f, own = s.in > 0 ? s.in : 1.0f;
    if (own <= along) continue;  // (two at one moment)
    const float by = (want - x) / (own - along);
    for (size_t i = first; i < bar.places.size(); ++i) bar.places[i].second += by, bar.lines[i].second += by;
    bar.width += by;
  }
  // While stopped the play line rests at a bar's start: before the texts there, not through them.
  for (auto t = from; t != texts.end() && t->at <= bar.places.front().first; ++t)
    if (t->at == bar.places.front().first) bar.lines.front().second = std::min(bar.lines.front().second, bar.places.front().second - t->left - kLineText);
  for (auto t = from; t != texts.end() && t->at < end; ++t) {
    const Stand s = standOf(t->at);
    const bool tail = s.gap + 1 == bar.places.size();
    const float x0 = bar.places.back().second;
    bar.width = std::max(bar.width, tail ? x0 + (s.in * next + t->right + kTextClear) / (1.0f - s.in) : xOf(s) + t->right + kTextClear);
  }
}

float placeOf(const PlateBar& b, Tick t) {
  const auto it = std::lower_bound(b.places.begin(), b.places.end(), t, [](const std::pair<Tick, float>& p, Tick v) { return p.first < v; });
  return it != b.places.end() ? it->second : b.width;
}

// What stands around a tuplet's mark: around the middle of a beam and past it, or under a whole bracket: heads with their
// short lines, accidentals, dots, stems, flags, rests and other beams. (stem, stems: those of its own beam.)
std::vector<TupletMark::Box> besideMark(const PlateStaff& st, const TupletMark& t, size_t stem, size_t stems) {
  std::vector<TupletMark::Box> out;
  const float mid = (t.x0 + t.x1) * 0.5f, number = 2.0f * 0.93f + 0.4f, reach = t.bracket ? std::max(number, (t.x1 - t.x0) * 0.5f) : number;
  const float lean = t.bracket ? 1.0f : std::fabs(t.slope) * reach;
  auto add = [&](float x0, float y0, float x1, float y1) {
    if (x1 > mid - reach && x0 < mid + reach && (t.up ? y0 < t.edge + lean : y1 > t.edge - lean)) out.push_back({x0, y0, x1, y1});
  };
  for (const HeadMark& h : st.heads) {
    const float half = headHalf(h.value) + (h.y < -0.75f || h.y > 4.75f ? 0.42f : 0.0f);  // (off the staff on short lines)
    add(h.x - half, std::min(h.y - 0.5f, h.y > 4.75f ? 5.0f : h.y), h.x + half, std::max(h.y + 0.5f, h.y < -0.75f ? -1.0f : h.y));
    if (h.accidental != kNoAccidental) add(h.accidentalX - kAccidentalHalf, h.y - (h.accidental < 0 ? 1.75f : 1.4f), h.accidentalX + kAccidentalHalf, h.y + (h.accidental < 0 ? 0.7f : 1.4f));
    if (h.dots) add(h.dotX - 0.2f, h.dotY - 0.2f, h.dotX + kDotStep * static_cast<float>(h.dots - 1) + 0.2f, h.dotY + 0.2f);
  }
  for (size_t i = 0; i < st.stems.size(); ++i) {
    const StemMark& s = st.stems[i];
    if (!t.bracket && i >= stem && i < stem + stems) continue;
    add(s.x - 0.1f, std::min(s.y0, s.y1), s.x + 0.1f, std::max(s.y0, s.y1));
    if (s.flags > 0) s.up ? add(s.x, s.y1, s.x + 1.1f, s.y1 + 3.2f) : add(s.x, s.y1 - 3.2f, s.x + 1.2f, s.y1);
  }
  for (const RestMark& r : st.rests) add(r.x - 0.6f, r.y - restUp(r.value), r.x + 0.6f + kDotStep * static_cast<float>(r.dots), r.y + restDown(r.value));
  for (const BeamMark& b : st.beams) {
    if (!t.bracket && b.stem == stem) continue;
    const float x0 = std::max(b.x0, mid - reach), x1 = std::min(b.x1, mid + reach), slope = (b.y1 - b.y0) / std::max(0.01f, b.x1 - b.x0), thick = b.up ? kBeamThick : -kBeamThick;
    const float ya = b.y0 + slope * (x0 - b.x0), yb = b.y0 + slope * (x1 - b.x0);
    if (x0 < x1) add(x0, std::min({ya, yb, ya + thick, yb + thick}), x1, std::max({ya, yb, ya + thick, yb + thick}));
  }
  return out;
}

void setStaff(PlateStaff& out, const PlateBar& bar, const PageBar& pb, Clef clef, const std::vector<Tuplet>* tuplets) {
  const int top = middleLine(clef) + 4;
  out.octave = pb.octave;
  auto yOf = [top](int step) { return static_cast<float>(top - step) * 0.5f; };
  constexpr size_t kNone = static_cast<size_t>(-1);
  std::vector<size_t> stemOf(pb.events.size(), kNone);
  std::map<std::pair<int, int>, std::vector<size_t>> beams;  // voice, beam -> events
  std::map<std::pair<int, int>, std::vector<size_t>> groups;  // voice, tuplet -> events

  for (size_t i = 0; i < pb.events.size(); ++i) {
    const PageEvent& e = pb.events[i];
    const float x0 = placeOf(bar, e.start);
    if (e.tuplet >= 0) groups[{e.voice, e.tuplet}].push_back(i);
    if (e.heads.empty()) {
      RestMark r;
      r.start = e.start, r.value = e.barRest ? Value::Whole : e.value, r.dots = e.barRest ? 0 : e.dots, r.voice = e.voice;
      r.x = e.barRest ? (bar.lead + bar.width) * 0.5f : x0;
      if (pb.twoVoices) {  // out of the other voice's way, by whole spaces
        r.y = e.voice == 0 ? 0.0f : 4.0f;
        for (const PageEvent& o : pb.events) {
          if (o.start != e.start || o.heads.empty()) continue;
          if (e.voice == 0) r.y = std::min(r.y, std::floor(yOf(o.heads.back().written.step) - std::max(2.0f, restDown(r.value) + 0.8f)));
          else r.y = std::max(r.y, std::ceil(yOf(o.heads.front().written.step) + std::max(2.0f, restUp(r.value) + 0.8f)));
        }
      }
      extend(out, r.y - std::max(1.5f, restUp(r.value)), r.y + std::max(1.5f, restDown(r.value)));
      out.rests.push_back(r);
      continue;
    }
    // Accidentals stand left of every head of the moment and dots right of them, whichever voice.
    bool asideLeft = false;
    float right = x0;
    for (size_t j = 0; j < pb.events.size(); ++j)
      if (pb.events[j].start == e.start)
        for (const PageHead& h : pb.events[j].heads) {
          asideLeft = asideLeft || h.aside < 0;
          right = std::max(right, x0 + headRight(pb.events[j], h));
        }
    const float x = x0 + (e.moved ? kMovedOut : 0.0f);
    const float accX = x0 - kAccidentalOut - (asideLeft ? kAsideOut : 0.0f);
    const size_t first = out.heads.size();
    for (size_t k = 0; k < e.heads.size(); ++k) {
      const PageHead& h = e.heads[k];
      HeadMark m;
      m.note = h.note, m.step = h.written.step, m.start = e.start, m.value = e.value, m.voice = e.voice, m.dots = e.dots, m.shape = h.shape;
      m.x = x + static_cast<float>(h.aside) * kAsideOut;
      m.y = yOf(h.written.step);
      m.dotX = right + (kDotOut - kHeadHalf);
      const bool onLine = ((h.written.step - top) % 2) == 0;
      const bool spaceAboveTaken = k + 1 < e.heads.size() && e.heads[k + 1].written.step == h.written.step + 1;
      m.dotY = m.y + (!onLine ? 0.0f : spaceAboveTaken || (pb.twoVoices && e.voice == 1) ? 0.5f : -0.5f);
      m.accidental = h.accidental;
      m.accidentalX = accX - static_cast<float>(h.accidentalColumn) * kAccidentalStep;
      extend(out, m.y - (h.accidental != kNoAccidental ? 1.4f : 0.6f), m.y + (h.accidental != kNoAccidental ? 1.4f : 0.6f));
      out.heads.push_back(m);
    }
    if (e.value == Value::Whole) continue;
    auto addStem = [&](size_t from, size_t heads, bool up) {
      StemMark s;
      s.up = up;
      float beside = 0.0f;
      for (size_t k = from; k < from + heads; ++k) beside = std::max(beside, stemOut(e.heads[k].shape));
      s.x = x + (up ? beside : -beside);
      const float yLow = yOf(e.heads[from].written.step), yHigh = yOf(e.heads[from + heads - 1].written.step);
      s.y0 = (up ? yLow : yHigh) + stemFrom(e.heads[up ? from : from + heads - 1].shape, up);
      const float extra = static_cast<float>(std::max(0, flags(e.value) - 2)) * kBeamStep + (!up && e.beam < 0 && flags(e.value) > 0 ? kFlagClear : 0.0f);
      s.y1 = up ? std::min(2.0f, yHigh - kStemLong - extra) : std::max(2.0f, yLow + kStemLong + extra);
      s.flags = e.beam >= 0 ? 0 : flags(e.value);
      s.head = first + from, s.heads = heads;
      out.stems.push_back(s);
    };
    stemOf[i] = out.stems.size();
    size_t apart = 0;  // the first head past the widest gap, when that is wide enough
    bool seconds = false;
    for (size_t k = 1; k < e.heads.size(); ++k) {
      const int gap = e.heads[k].written.step - e.heads[k - 1].written.step;
      if (gap >= kTwoOctaves && (!apart || gap > e.heads[apart].written.step - e.heads[apart - 1].written.step)) apart = k;
      seconds = seconds || e.heads[k].aside != 0 || e.heads[k - 1].aside != 0;
    }
    if (apart && !pb.twoVoices && e.beam < 0 && !seconds) {  // one down and one up, as two voices have them
      addStem(0, apart, false);
      addStem(apart, e.heads.size() - apart, true);
    } else {
      addStem(0, e.heads.size(), e.stemUp);
    }
    if (e.beam >= 0) beams[{e.voice, e.beam}].push_back(i);
  }

  std::map<int, std::pair<size_t, size_t>> beamOfTuplet;  // (voice * 1e6 + tuplet) -> its beam's first and last event
  for (const auto& [key, ev] : beams) {
    if (ev.size() < 2) {
      for (size_t i : ev) out.stems[stemOf[i]].flags = flags(pb.events[i].value);
      continue;
    }
    const bool up = pb.events[ev.front()].stemUp;
    const float s = up ? 1.0f : -1.0f;  // from the beam to the heads
    auto near = [&](size_t i) { return yOf((up ? pb.events[i].heads.back() : pb.events[i].heads.front()).written.step); };
    int most = 1;
    for (size_t i : ev) most = std::max(most, flags(pb.events[i].value));
    const StemMark &a = out.stems[stemOf[ev.front()]], &b = out.stems[stemOf[ev.back()]];
    const float xa = a.x, dx = std::max(0.1f, b.x - a.x);
    const float rise = std::clamp(near(ev.back()) - near(ev.front()), -1.5f, 1.5f);
    const float slope = std::clamp(rise / dx, -0.22f, 0.22f);
    const float length = kBeamLong + static_cast<float>(std::max(0, most - 2)) * kBeamStep;
    float off = up ? 1e9f : -1e9f;
    for (size_t i : ev) {
      const float at = near(i) - s * length - slope * (out.stems[stemOf[i]].x - xa);
      off = up ? std::min(off, at) : std::max(off, at);
    }
    // Heads far from the staff: the beam comes as far as the middle line, as a stem does.
    const float mid = 2.0f - std::max(0.0f, slope * dx * s) * s;
    off = up ? std::min(off, mid) : std::max(off, mid);
    auto lineAt = [&](float x) { return off + slope * (x - xa); };
    const size_t firstStem = stemOf[ev.front()];
    for (size_t i : ev) {
      StemMark& st = out.stems[stemOf[i]];
      st.y1 = lineAt(st.x);
      extend(out, st.y1, st.y1);
    }
    for (int level = 1; level <= most; ++level) {
      const float by = s * static_cast<float>(level - 1) * kBeamStep;
      for (size_t k = 0; k < ev.size();) {
        if (flags(pb.events[ev[k]].value) < level) {
          ++k;
          continue;
        }
        size_t e = k;
        while (e + 1 < ev.size() && flags(pb.events[ev[e + 1]].value) >= level) ++e;
        float x0 = out.stems[stemOf[ev[k]]].x, x1 = out.stems[stemOf[ev[e]]].x;
        if (k == e) (k > 0 ? x0 : x1) += k > 0 ? -1.0f : 1.0f;  // on its own: half a beam towards its neighbour
        out.beams.push_back({x0, lineAt(x0) + by, x1, lineAt(x1) + by, up, firstStem, ev.size(), k == e, stemOf[ev[k]]});
        k = e + 1;
      }
    }
    if (const int t = pb.events[ev.front()].tuplet; t >= 0) beamOfTuplet[key.first * 1000000 + t] = {ev.front(), ev.back()};
  }
  for (const StemMark& s : out.stems) extend(out, s.y0, s.y1);

  for (const auto& [key, ev] : groups) {
    TupletMark t;
    const auto& list = tuplets[static_cast<size_t>(key.first)];
    if (static_cast<size_t>(key.second) < list.size()) t.number = list[static_cast<size_t>(key.second)].number;
    const auto beam = beamOfTuplet.find(key.first * 1000000 + key.second);
    const bool whole = beam != beamOfTuplet.end() && beam->second.first == ev.front() && beam->second.second == ev.back();
    t.bracket = !whole;
    t.up = whole ? pb.events[ev.front()].stemUp : !(pb.twoVoices && key.first == 1);
    t.x0 = placeOf(bar, pb.events[ev.front()].start) - kHeadHalf;
    t.x1 = placeOf(bar, pb.events[ev.back()].start) + kHeadHalf;
    float edge = t.up ? 0.0f : 4.0f;
    if (whole) {
      const StemMark &a = out.stems[stemOf[ev.front()]], &b = out.stems[stemOf[ev.back()]];
      t.x0 = a.x, t.x1 = b.x;
      t.edge = (a.y1 + b.y1) * 0.5f;
      t.slope = (b.y1 - a.y1) / std::max(0.1f, b.x - a.x);
      t.y = t.up ? std::min(t.edge - 0.95f, -0.8f) : std::max(t.edge + 0.95f, 4.8f);
    } else {
      // Past everything it stands over, the other voice's and rests too.
      auto over = [&](float x) { return x > t.x0 && x < t.x1; };
      for (const RestMark& r : out.rests)
        if (over(r.x)) edge = t.up ? std::min(edge, r.y - 1.0f) : std::max(edge, r.y + 1.0f);
      for (const HeadMark& h : out.heads)
        if (over(h.x)) edge = t.up ? std::min(edge, h.y - 0.5f) : std::max(edge, h.y + 0.5f);
      for (const StemMark& s : out.stems)
        if (over(s.x)) edge = t.up ? std::min(edge, s.y1) : std::max(edge, s.y1);
      for (size_t i : ev) {
        if (stemOf[i] != kNone) edge = t.up ? std::min(edge, out.stems[stemOf[i]].y1) : std::max(edge, out.stems[stemOf[i]].y1);
        for (const PageHead& h : pb.events[i].heads) edge = t.up ? std::min(edge, yOf(h.written.step) - 0.5f) : std::max(edge, yOf(h.written.step) + 0.5f);
      }
      t.edge = edge;
      t.y = edge + (t.up ? -1.1f : 1.1f);
    }
    extend(out, t.y - 1.1f, t.y + 1.1f);  // (zoomed out too)
    const MarkText large{0.93f, 1.09f, 1.0f, 0.65f};  // (the text zoomed out)
    const float at = tupletY(t, large);
    t.past = besideMark(out, t, whole ? stemOf[ev.front()] : 0, ev.size());
    if (const float moved = tupletY(t, large); moved != at) extend(out, moved - 1.1f, moved + 1.1f);
    out.tuplets.push_back(t);
  }
}

}  // namespace

float tupletY(const TupletMark& t, const MarkText& text) {
  const float wide = text.digit * (t.number > 9 ? 2.0f : 1.0f);
  const float off = std::fabs(t.slope) * wide + text.number + text.gap;
  const float out = text.number + text.gap;  // past the staff: none of its lines runs through the number
  float y = t.up ? std::min({t.y, t.edge - off, -out}) : std::max({t.y, t.edge + off, 4.0f + out});
  // On past everything in its place, until nothing is (each moves it once at most): the number, and a bracket's line and
  // ends, which reach `in` to the notes and `back` from them. (A bracket is past most things by its edge: less room.)
  const float mid = (t.x0 + t.x1) * 0.5f, room = t.bracket ? 0.15f : text.gap, side = wide + room * 0.5f, high = text.number + room;
  for (size_t i = 0; i < t.past.size();) {
    const TupletMark::Box& b = t.past[i++];
    float in = 0, back = 0;
    if (b.x1 > mid - side && b.x0 < mid + side) in = back = high;
    if (t.bracket && b.x1 > t.x0 && b.x0 < t.x1) in = std::max(in, b.x0 < t.x0 + 0.2f || b.x1 > t.x1 - 0.2f ? 0.6f + room : 0.1f + room), back = std::max(back, 0.1f + room);
    if (in <= 0 || (t.up ? b.y1 <= y - back || b.y0 >= y + in : b.y0 >= y + back || b.y1 <= y - in)) continue;
    y = t.up ? b.y0 - in - 0.001f : b.y1 + in + 0.001f;
    i = 0;
  }
  return y;
}

OctaveLine octaveLine(const Plate& p, size_t st, size_t bar, size_t from, size_t to, const MarkText& text) {
  auto of = [&](size_t b) -> const PlateStaff& { return p.bars[b].staves[st]; };
  OctaveLine o{bar, bar, of(bar).octave, 0.0f};
  while (o.first > from && of(o.first - 1).octave == o.octaves) --o.first;
  while (o.last + 1 < to && of(o.last + 1).octave == o.octaves) ++o.last;
  const bool up = o.octaves > 0;
  float past = up ? 0.0f : 4.0f;
  for (size_t b = o.first; b <= o.last; ++b) past = up ? std::min(past, of(b).top) : std::max(past, of(b).bottom);
  float y = past + (up ? -kOctaveOff : kOctaveOff);
  for (size_t b = o.first; b <= o.last; ++b)
    for (const TupletMark& t : of(b).tuplets) {
      if (t.up != up) continue;
      const float at = tupletY(t, text), off = text.number + text.gap + text.octave;
      y = up ? std::min(y, at - off) : std::max(y, at + off);
    }
  o.y = y;
  return o;
}

namespace {
// A bar spread to `to`: the room between its moments grows, each in proportion; what stands before the first stays.
void spread(PlateBar& bar, float to) {
  if (bar.places.empty() || to <= bar.width) return;
  const float x0 = bar.places.front().second, by = (to - x0) / std::max(0.01f, bar.width - x0);
  for (size_t i = 0; i < bar.places.size(); ++i) {
    const float before = bar.places[i].second - bar.lines[i].second;
    bar.places[i].second = x0 + (bar.places[i].second - x0) * by;
    bar.lines[i].second = bar.places[i].second - before;
  }
  bar.width = to;
}

// `widths`: how wide each bar is to be (empty: as it needs); `rows`: the first bar of each row.
Plate laid(const Page& page, int ppq, const std::vector<float>& widths, std::vector<size_t> rows) {
  Plate out;
  out.rows = std::move(rows);
  size_t n = 0;
  for (const PageStaff& s : page.staves) n = std::max(n, s.bars.size());
  out.bars.resize(n);
  for (size_t b = 0; b < n; ++b) {
    PlateBar& bar = out.bars[b];
    for (const PageStaff& s : page.staves)
      if (b < s.bars.size()) bar.start = s.bars[b].start, bar.length = s.bars[b].length;
    for (const PageRoom& r : page.rooms)
      if (r.at == bar.start) bar.lead = std::find(out.rows.begin(), out.rows.end(), b) != out.rows.end() ? r.atRow : r.room;
    setPlaces(bar, page, b, ppq);
  }
  for (size_t b = page.texts.empty() ? 0 : n; b-- > 0;) setTexts(out.bars[b], page.texts, b + 1 < n ? out.bars[b + 1].places.front().second : 0.0f);
  float x = 0;
  for (size_t b = 0; b < n; ++b) {
    PlateBar& bar = out.bars[b];
    if (b < widths.size()) spread(bar, widths[b]);
    bar.x = x;
    x += bar.width;
    bar.staves.resize(page.staves.size());
    for (size_t st = 0; st < page.staves.size(); ++st)
      if (b < page.staves[st].bars.size()) setStaff(bar.staves[st], bar, page.staves[st].bars[b], page.staves[st].clef, page.staves[st].tuplets);
  }
  // Ties, once every bar has its place: from each head tied on to the same note's next one.
  for (size_t st = 0; st < page.staves.size(); ++st) {
    std::map<size_t, std::pair<size_t, size_t>> open;  // note -> bar, tie waiting for its end
    for (size_t b = 0; b < page.staves[st].bars.size(); ++b) {
      const PageBar& pb = page.staves[st].bars[b];
      PlateStaff& ps = out.bars[b].staves[st];
      size_t at = 0;
      for (const PageEvent& e : pb.events) {
        for (size_t k = 0; k < e.heads.size(); ++k, ++at) {
          const PageHead& h = e.heads[k];
          const HeadMark& m = ps.heads[at];
          const float half = headHalf(e.value) + 0.12f;
          if (const auto it = open.find(h.note); h.tieFrom && it != open.end()) {
            TieMark& t = out.bars[it->second.first].staves[st].ties[it->second.second];
            t.over = it->second.first != b;
            t.x1 = m.x - half + out.bars[b].x - out.bars[it->second.first].x;
            if (t.over && out.rowOf(b) != out.rowOf(it->second.first)) {  // to the row's end, and on from the next one's start
              t.over = false, t.x1 = out.bars[it->second.first].width - 0.3f;
              TieMark on = t;
              on.x1 = m.x - half, on.x0 = std::min(0.3f, on.x1 - 1.0f), on.y = m.y;
              extend(ps, on.y - 1.4f, on.y + 1.4f);
              ps.ties.push_back(on);
            }
            open.erase(it);
          }
          if (!h.tieTo) continue;
          TieMark t;
          t.x0 = m.x + half, t.x1 = out.bars[b].width, t.y = m.y, t.note = h.note;
          const size_t count = e.heads.size();
          t.up = pb.twoVoices ? e.voice == 0 : count == 1 ? !e.stemUp : k * 2 >= count;
          extend(ps, t.y - 1.4f, t.y + 1.4f);
          open[h.note] = {b, ps.ties.size()};
          ps.ties.push_back(t);
        }
      }
    }
  }
  return out;
}

}  // namespace

Plate plate(const Page& page, int ppq) { return laid(page, ppq, {}, {0}); }

float widestBar(const Plate& p) {
  float w = 0;
  for (const PlateBar& b : p.bars) w = std::max(w, b.width);
  return w;
}

Rows rowsOf(const Plate& natural, float first, float width) {
  Rows out;
  std::vector<size_t>& rows = out.first;
  std::vector<float>& widths = out.widths;
  widths.assign(natural.bars.size(), 0.0f);
  float used = 0;
  auto close = [&](size_t end) {  // the row's bars grow alike
    const float room = rows.size() == 1 ? first : width;
    const float by = used > 0 && (end < natural.bars.size() || used > room * 0.7f) ? std::max(1.0f, room / used) : 1.0f;
    for (size_t b = rows.back(); b < end; ++b) widths[b] = natural.bars[b].width * by;
  };
  for (size_t b = 0; b < natural.bars.size(); ++b) {
    if (b > rows.back() && used + natural.bars[b].width > (rows.size() == 1 ? first : width) + 0.01f) close(b), rows.push_back(b), used = 0;
    used += natural.bars[b].width;
  }
  close(natural.bars.size());
  return out;
}

Plate plateRows(const Page& page, int ppq, const Rows& rows) { return laid(page, ppq, rows.widths, rows.first); }
Plate plateRows(const Page& page, int ppq, float first, float width) { return plateRows(page, ppq, rowsOf(plate(page, ppq), first, width)); }

size_t Plate::rowOf(size_t bar) const {
  const auto it = std::upper_bound(rows.begin(), rows.end(), bar);
  return it == rows.begin() ? 0 : static_cast<size_t>(it - rows.begin()) - 1;
}
float Plate::rowWidth(size_t row) const {
  const size_t end = rowEnd(row);
  return row < rows.size() && end > rows[row] ? bars[end - 1].x + bars[end - 1].width - bars[rows[row]].x : 0.0f;
}

size_t Plate::barAt(Tick t) const {
  const auto it = std::upper_bound(bars.begin(), bars.end(), t, [](Tick v, const PlateBar& b) { return v < b.start; });
  return it == bars.begin() ? 0 : static_cast<size_t>(it - bars.begin()) - 1;
}
size_t Plate::barAtX(float x) const {
  const auto it = std::upper_bound(bars.begin(), bars.end(), x, [](float v, const PlateBar& b) { return v < b.x; });
  return it == bars.begin() ? 0 : static_cast<size_t>(it - bars.begin()) - 1;
}

float Plate::xOf(double tick) const { return along(tick, &PlateBar::places); }
double Plate::tickAt(float x) const { return back(x, &PlateBar::places); }

float Plate::along(double tick, Places which) const {
  if (bars.empty()) return 0.0f;
  const PlateBar& b = bars[barAt(static_cast<Tick>(std::floor(std::max(0.0, tick))))];
  // To the next moment; from the bar's last one to where the next bar's first stands.
  const auto it = std::upper_bound((b.*which).begin(), (b.*which).end(), tick, [](double v, const std::pair<Tick, float>& p) { return v < static_cast<double>(p.first); });
  const size_t k = it == (b.*which).begin() ? 0 : static_cast<size_t>(it - (b.*which).begin()) - 1;
  const double t0 = static_cast<double>((b.*which)[k].first), x0 = (b.*which)[k].second;
  double t1 = static_cast<double>(b.start + b.length), x1 = b.width;
  if (k + 1 < (b.*which).size()) t1 = static_cast<double>((b.*which)[k + 1].first), x1 = (b.*which)[k + 1].second;
  else if (const size_t next = static_cast<size_t>(&b - bars.data()) + 1; next < bars.size()) x1 += (bars[next].*which).front().second;
  const double f = t1 > t0 ? std::clamp((tick - t0) / (t1 - t0), 0.0, 1.0) : 0.0;
  return b.x + static_cast<float>(x0 + f * (x1 - x0));
}

double Plate::back(float x, Places which) const {
  if (bars.empty()) return 0.0;
  size_t i = barAtX(x);
  // Left of a bar's first moment it is still the end of the bar before.
  if (i > 0 && x < bars[i].x + (bars[i].*which).front().second) --i;
  const PlateBar& b = bars[i];
  const float in = x - b.x;
  size_t k = (b.*which).size() - 1;
  while (k > 0 && (b.*which)[k].second > in) --k;
  const double t0 = static_cast<double>((b.*which)[k].first), x0 = (b.*which)[k].second;
  double t1 = static_cast<double>(b.start + b.length), x1 = b.width;
  if (k + 1 < (b.*which).size()) t1 = static_cast<double>((b.*which)[k + 1].first), x1 = (b.*which)[k + 1].second;
  else if (i + 1 < bars.size()) x1 += (bars[i + 1].*which).front().second;
  return t0 + std::clamp((static_cast<double>(in) - x0) / std::max(1e-6, x1 - x0), 0.0, 1.0) * (t1 - t0);
}

}  // namespace gl::notation
