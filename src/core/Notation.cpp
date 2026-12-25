// Gridline — K-560: written music from a pattern's notes. See Notation.h.
#include "Notation.h"
#include <algorithm>
#include <map>
#include "Meter.h"

namespace gl::notation {

namespace {

constexpr int kFinest = static_cast<int>(Value::ThirtySecond);

Tick barTicks(const Meter& m, int ppq) { return static_cast<Tick>(ppq) * 4 * m.num / m.den; }
Tick beatTicks(const Meter& m, int ppq) { return static_cast<Tick>(ppq) * 4 / m.den; }

// The finest value `ppq` can hold, no finer than asked.
Value finestFor(int ppq, Value v) {
  int k = std::min(static_cast<int>(v), kFinest);
  while (k > static_cast<int>(Value::Quarter) && (static_cast<Tick>(ppq) * 4) % (Tick{1} << k) != 0) --k;
  return static_cast<Value>(k);
}

// The beats' groups where the meter is not counted beat by beat: threes (6/8, 9/8, 12/8, 3/8, 6/4), else a mixed
// meter's twos ending in a three (5/8, 7/8, 5/4 as 3 + 2). Empty: a simple meter (2, 3 or 4 beats, 1).
std::vector<int> groupsOf(const Meter& m) {
  std::vector<int> g;
  if (m.num % 3 == 0 && (m.num >= 6 || m.den >= 8)) {
    g.assign(static_cast<size_t>(m.num / 3), 3);
  } else if (m.num == 5) {
    g = {3, 2};
  } else if (m.num > 4 && m.num % 2 == 1) {
    g.assign(static_cast<size_t>((m.num - 3) / 2), 2);
    g.push_back(3);
  } else if (m.num > 4) {
    g.assign(static_cast<size_t>(m.num / 2), 2);
  }
  return g;
}

// How strong a place in the bar is: the bar line most, then the middle, the groups, the beats and their halves.
// A written value may hide a place one step stronger than its weaker end, no more (a quarter off the beat over
// beat 2 is read at once; over the middle of 4/4 it is not).
int strength(const Meter& m, int ppq, Tick at) {
  const Tick bar = barTicks(m, ppq), beat = beatTicks(m, ppq);
  if (at <= 0 || at >= bar) return 7;
  const std::vector<int> g = groupsOf(m);
  if (at % beat == 0) {
    if (!g.empty()) {
      Tick p = 0;
      for (int n : g) {
        p += n * beat;
        if (p == at) return m.num == 12 && at * 2 == bar ? 5 : 4;
      }
      return 2;
    }
    return m.num == 4 && at * 2 == bar ? 4 : 3;
  }
  int s = g.empty() ? 2 : 1;
  for (Tick d = beat / 2; d > 0 && at % d != 0; d /= 2) --s;
  return s;
}

// How a beat's played places are read.
enum class Feel : uint8_t { Straight, Swung, Three, Six };

// The feel of every beat of `beat` ticks from the played starts. A finer or rarer reading must be closer by more than
// its cost, so loose straight playing stays straight. Off-beats two thirds along with no thirds anywhere are swing.
std::vector<Feel> readFeel(const std::vector<Note>& notes, Tick beat, Tick unit, bool six) {
  std::vector<std::vector<Tick>> at;
  for (const Note& n : notes) {
    const Tick t = std::max<Tick>(0, n.start), b = (t + beat / 12) / beat;  // just before a beat: that beat's
    if (at.size() <= static_cast<size_t>(b)) at.resize(static_cast<size_t>(b) + 1);
    at[static_cast<size_t>(b)].push_back(std::max<Tick>(0, t - b * beat));
  }
  std::vector<Feel> feel(at.size(), Feel::Straight);
  auto off = [](Tick t, Tick step) {
    const Tick r = t % step;
    return static_cast<double>(std::min(r, step - r));
  };
  bool thirds = false;
  std::vector<bool> maybe(at.size(), false);  // two off-beats as near to thirds as to the first and last quarter
  for (size_t b = 0; b < at.size(); ++b) {
    std::vector<Tick>& v = at[b];
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    if (v.empty()) continue;
    double straight = 0, three = 0, sixth = 0;
    bool all = true;  // every start on the beat or a swung off-beat
    int offBeats = 0;
    for (Tick t : v) {
      straight += off(t, unit), three += off(t, beat / 3), sixth += off(t, beat / 6);
      if (t <= beat / 12) continue;
      ++offBeats;
      all = all && t * 12 >= beat * 7 && t * 12 <= beat * 17 / 2;  // 58 % .. 71 % of the beat
    }
    if (offBeats == 0) continue;
    if (all) {
      feel[b] = Feel::Swung;
      continue;
    }
    const double cost = static_cast<double>(beat) * 0.05;
    maybe[b] = offBeats == 2 && three < straight + cost;
    three += cost, sixth += cost * 1.8;
    if (three < straight && (!six || three <= sixth)) feel[b] = Feel::Three;
    else if (six && sixth < straight) feel[b] = Feel::Six;
    thirds = thirds || feel[b] == Feel::Three || feel[b] == Feel::Six;
  }
  // Such a beat beside a triplet is one too.
  auto three = [&](size_t b) { return b < feel.size() && feel[b] == Feel::Three; };
  for (size_t b = 1; b < feel.size(); ++b)
    if (maybe[b] && feel[b] == Feel::Straight && three(b - 1)) feel[b] = Feel::Three;
  for (size_t b = feel.size(); b-- > 0;)
    if (maybe[b] && feel[b] == Feel::Straight && three(b + 1)) feel[b] = Feel::Three;
  if (thirds)
    for (Feel& f : feel)
      if (f == Feel::Swung) f = Feel::Three;
  return feel;
}

}  // namespace

int flags(Value v) { return std::max(0, static_cast<int>(v) - static_cast<int>(Value::Quarter)); }

Tick ticksOf(Value v, int dots, int ppq) {
  const Tick t = (static_cast<Tick>(ppq) * 4) >> static_cast<int>(v);
  return dots > 0 ? t + t / 2 : t;
}

std::vector<Tick> beamGroups(const Meter& m, int ppq) {
  const Tick beat = beatTicks(m, ppq), bar = barTicks(m, ppq);
  std::vector<Tick> out;
  for (int n : groupsOf(m)) out.push_back(n * beat);
  if (!out.empty() && beat < ppq) return out;  // eighth meters: their groups
  out.clear();
  const Tick step = std::max<Tick>(beat, ppq);  // else by the quarter
  for (Tick t = 0; t < bar; t += step) out.push_back(std::min(step, bar - t));
  return out;
}

std::vector<Piece> writeSpan(const Meter& m, int ppq, Value finest, Tick from, Tick to, bool rest) {
  std::vector<Piece> out;
  const std::vector<int> groups = groupsOf(m);
  const Tick beat = beatTicks(m, ppq);
  finest = finestFor(ppq, finest);
  const Tick unit = ticksOf(finest, 0, ppq);
  auto fits = [&](Tick a, Tick len, int dots) {
    const Tick b = a + len;
    if (rest && dots > 0) {  // a dotted rest stands for a whole group of three only
      Tick p = 0;
      bool group = false;
      for (int n : groups) group = group || (p == a && n == 3 && len == 3 * beat), p += n * beat;
      if (!group) return false;
    }
    const int sa = strength(m, ppq, a), sb = strength(m, ppq, b);
    for (Tick p = a - a % unit + unit; p < b; p += unit) {
      const int s = strength(m, ppq, p);
      if (rest ? s >= sa : s >= std::min(sa, sb) + 2) return false;
    }
    return true;
  };
  Tick at = from;
  while (at < to) {
    Piece best;
    for (int v = 0; v <= static_cast<int>(finest) && best.length == 0; ++v)
      for (int dots = 1; dots >= 0; --dots) {
        if (dots > 0 && v == static_cast<int>(finest)) continue;  // its dot would be finer than what is shown
        const Tick len = ticksOf(static_cast<Value>(v), dots, ppq);
        if (len > to - at || !fits(at, len, dots)) continue;
        best = {at, len, static_cast<Value>(v), dots};
        break;
      }
    if (best.length == 0) best = {at, to - at, finest, 0};  // (a bar no shown value divides: its odd end)
    out.push_back(best);
    at += best.length;
  }
  return out;
}

Reading read(const std::vector<Note>& notes, const Meter& meter, int ppq, const Options& o) {
  Reading rd;
  rd.meter = meter;
  rd.meter.num = std::clamp(meter.num, 1, 32);
  if (meter.den <= 0 || (static_cast<Tick>(ppq) * 4) % meter.den != 0) rd.meter.den = 4;
  ppq = std::max(1, ppq);
  const Tick bar = barTicks(rd.meter, ppq), beat = std::max<Tick>(beatTicks(rd.meter, ppq), ppq);
  const Value finest = finestFor(ppq, o.finest);
  const Tick unit = ticksOf(finest, 0, ppq);
  const bool threes = o.triplets && rd.meter.den <= 4 && ppq % 6 == 0 && finest >= Value::Eighth;
  const std::vector<Feel> feel = threes ? readFeel(notes, ppq, unit, finest >= Value::Sixteenth) : std::vector<Feel>{};
  auto feelAt = [&](Tick t) {
    const size_t b = static_cast<size_t>(t / ppq);
    return b < feel.size() ? feel[b] : Feel::Straight;
  };
  auto near = [&](Tick t) -> Tick {
    t = std::max<Tick>(0, t);
    if (threes && t % ppq >= ppq - ppq / 12) return (t / ppq + 1) * ppq;
    const Tick b = t / ppq * ppq, in = t - b;
    switch (feelAt(t)) {
      case Feel::Swung: return b + (in * 3 < ppq ? 0 : in * 6 < ppq * 5 ? ppq / 2 : ppq);
      case Feel::Three: return b + (in + ppq / 6) / (ppq / 3) * (ppq / 3);
      case Feel::Six: return b + (in + ppq / 12) / (ppq / 6) * (ppq / 6);
      case Feel::Straight: break;
    }
    return (t + unit / 2) / unit * unit;
  };
  auto stepAt = [&](Tick t) -> Tick {
    switch (feelAt(t)) {
      case Feel::Swung: return ppq / 2;
      case Feel::Three: return ppq / 3;
      case Feel::Six: return ppq / 6;
      case Feel::Straight: break;
    }
    return unit;
  };

  std::vector<Reading::Span>& spans = rd.spans;
  spans.reserve(notes.size());
  std::vector<Tick> starts;
  for (const Note& n : notes) {
    const Tick a = near(n.start), b = std::max(a + stepAt(a), near(n.start + n.length));
    spans.push_back({a, b, n.pitch});
    starts.push_back(a);
  }
  std::sort(starts.begin(), starts.end());
  starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
  const std::vector<Tick> groups = beamGroups(rd.meter, ppq);
  auto groupEnd = [&](Tick t) {  // the end of the beat group a length stops in (the last note has no next one)
    Tick at = t / bar * bar;
    for (Tick g : groups) {
      if (at >= t) break;
      at += g;
    }
    return at;
  };
  if (!o.exactLengths)
    for (Reading::Span& s : spans) {
      const auto after = std::lower_bound(starts.begin(), starts.end(), s.end);  // the first start at or after its end
      const Tick next = after != starts.end() ? *after : groupEnd(s.end);
      if (next - s.end < beat && (next - s.end) * 4 <= next - s.start) {
        s.end = next;  // let go in the last quarter of the way to the next note: held to it
      } else if (after != starts.begin() && *(after - 1) > s.start) {
        const Tick over = s.end - *(after - 1);
        if (over * 2 < beat && over * 4 <= s.end - s.start) s.end = *(after - 1);  // a legato overlap
      }
    }

  for (const Reading::Span& s : spans) rd.end = std::max(rd.end, s.end);
  rd.ppq = ppq;
  rd.finest = finest;
  for (Feel f : feel) rd.feel.push_back(static_cast<uint8_t>(f));
  return rd;
}

Score writeVoice(const Reading& r, const std::vector<size_t>& which, Tick length) {
  Score sc;
  sc.meter = r.meter;
  const int ppq = r.ppq;
  const Value finest = r.finest;
  const Tick bar = barTicks(sc.meter, ppq);
  const std::vector<Tick> groups = beamGroups(sc.meter, ppq);
  auto feelAt = [&](Tick t) {
    const size_t b = static_cast<size_t>(t / ppq);
    return b < r.feel.size() ? static_cast<Feel>(r.feel[b]) : Feel::Straight;
  };
  struct Span {
    Tick a, b;
    size_t note;
    int pitch;
  };
  std::vector<Span> spans;
  spans.reserve(which.size());
  for (size_t i : which)
    if (i < r.spans.size()) spans.push_back({r.spans[i].start, r.spans[i].end, i, r.spans[i].pitch});

  Tick end = std::max<Tick>(length, bar);
  for (const Span& s : spans) end = std::max(end, s.b);
  const size_t nBars = static_cast<size_t>((end + bar - 1) / bar);

  // Where what sounds changes; bar lines too.
  std::vector<Tick> cuts;
  cuts.reserve(spans.size() * 2 + nBars + 1);
  for (const Span& s : spans) cuts.push_back(s.a), cuts.push_back(s.b);
  for (size_t k = 0; k <= nBars; ++k) cuts.push_back(static_cast<Tick>(k) * bar);
  std::sort(cuts.begin(), cuts.end());
  cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
  std::vector<size_t> order(spans.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) { return spans[x].a < spans[y].a; });

  // A span of a bar as pieces: in a beat of three that it does not fill, the beat's own values; else as writeSpan.
  std::map<Tick, int> tupletAt;  // beat's start -> its place in sc.tuplets
  auto pieces = [&](const Bar& br, Tick a, Tick b, bool rest, auto&& put) {
    auto plain = [&](Tick x, Tick y) {
      if (x >= y) return;
      for (const Piece& p : writeSpan(sc.meter, ppq, finest, x - br.start, y - br.start, rest))
        put(Event{br.start + p.start, p.length, p.value, p.dots, false, -1, -1, {}});
    };
    Tick from = a;
    for (Tick q = a / ppq * ppq; q < b; q += ppq) {
      const Feel f = feelAt(q);
      const Tick x = std::max(a, q), y = std::min(b, q + ppq);
      if ((f != Feel::Three && f != Feel::Six) || y - x == ppq) continue;
      plain(from, x);
      from = y;
      const auto [it, fresh] = tupletAt.emplace(q, static_cast<int>(sc.tuplets.size()));
      if (fresh) sc.tuplets.push_back({q, ppq, f == Feel::Six ? 6 : 3});
      const Tick sixth = ppq / 6;
      for (Tick t = x; t < y;) {
        const Tick left = (y - t) / sixth;
        const bool even = (t - q) / sixth % 2 == 0;
        Event e{t, sixth, Value::Sixteenth, 0, false, -1, it->second, {}};
        if (even && left >= 4) e.value = Value::Quarter, e.length = 4 * sixth;
        else if (even && left >= 2) e.value = Value::Eighth, e.length = 2 * sixth;
        t += e.length;
        put(std::move(e));
      }
    }
    plain(from, b);
  };

  sc.bars.resize(nBars);
  for (size_t k = 0; k < nBars; ++k) sc.bars[k].start = static_cast<Tick>(k) * bar, sc.bars[k].length = bar;
  std::vector<size_t> sounding;
  size_t next = 0;
  for (size_t c = 0; c + 1 < cuts.size(); ++c) {
    const Tick a = cuts[c], b = cuts[c + 1];
    sounding.erase(std::remove_if(sounding.begin(), sounding.end(), [&](size_t i) { return spans[i].b <= a; }), sounding.end());
    while (next < order.size() && spans[order[next]].a <= a) sounding.push_back(order[next++]);
    Bar& br = sc.bars[static_cast<size_t>(a / bar)];
    if (sounding.empty()) {  // rests are written once the bar's silences are known to their full length
      if (!br.events.empty() && br.events.back().rest()) br.events.back().length += b - a;
      else br.events.push_back({a, b - a, Value::Whole, 0, false, -1, -1, {}});
      continue;
    }
    std::vector<size_t> up = sounding;
    std::stable_sort(up.begin(), up.end(), [&](size_t x, size_t y) { return spans[x].pitch < spans[y].pitch; });
    pieces(br, a, b, false, [&](Event e) {
      for (size_t i : up) e.heads.push_back({spans[i].note, spans[i].pitch, spans[i].a < e.start, spans[i].b > e.start + e.length});
      br.events.push_back(std::move(e));
    });
  }

  int beams = 0;
  for (Bar& br : sc.bars) {
    std::vector<Event> done;
    for (Event& e : br.events) {
      if (!e.rest()) {
        done.push_back(std::move(e));
      } else if (e.length == bar) {
        done.push_back({br.start, bar, Value::Whole, 0, true, -1, -1, {}});
      } else {
        pieces(br, e.start, e.start + e.length, true, [&](Event rest) { done.push_back(std::move(rest)); });
      }
    }
    br.events = std::move(done);
    // Beams: neighbours with flags inside one group, no rest between.
    size_t g = 0;
    Tick gEnd = groups.empty() ? bar : groups[0];
    int cur = -1;
    size_t last = 0;
    for (size_t i = 0; i < br.events.size(); ++i) {
      Event& e = br.events[i];
      bool fresh = false;
      while (e.start - br.start >= gEnd && g + 1 < groups.size()) gEnd += groups[++g], fresh = true;
      if (fresh || e.rest() || flags(e.value) == 0) cur = -1;
      if (e.rest() || flags(e.value) == 0) continue;
      if (cur >= 0 && br.events[last].tuplet == e.tuplet) {
        br.events[last].beam = cur;
        e.beam = cur;
      } else {
        cur = beams++;
      }
      last = i;
    }
  }
  return sc;
}

Score write(const std::vector<Note>& notes, const Meter& meter, int ppq, Tick length, const Options& o) {
  std::vector<size_t> all(notes.size());
  for (size_t i = 0; i < all.size(); ++i) all[i] = i;
  return writeVoice(read(notes, meter, ppq, o), all, length);
}

}  // namespace gl::notation
