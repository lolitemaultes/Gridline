// Gridline — K-479: Capture what I just played (see PlayedCapture.h).
#include "PlayedCapture.h"
#include "PlayedTempo.h"
#include <algorithm>
#include <climits>
#include <functional>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <tuple>
#include "Automation.h"
#include "Meter.h"
#include "Midi2Ump.h"
#include "MidiRecord.h"
#include "MpeInput.h"
#include "Song.h"

namespace gl::played {

uint16_t tempoHash(const Song& s) {
  TempoMap m;
  m.build(s);
  const uint64_t g = m.signature() ^ (static_cast<uint64_t>(s.ppq) * 0x9E3779B97F4A7C15ull);
  const uint16_t h = static_cast<uint16_t>((g ^ (g >> 16) ^ (g >> 32) ^ (g >> 48)) & 0xFFFF);
  return h ? h : 1;
}

Snapshot snapshot(const PlayedLog& log, double now) {
  Snapshot s;
  s.now = now;
  s.events = log.events(0, now);
  s.marks.reserve(s.events.size());
  for (const PlayedEvent& e : s.events) {
    const PlayedMark* m = log.markOf(e.seq);
    s.marks.push_back(m ? *m : PlayedMark{});
  }
  s.mpe = log.mpeSetups();
  for (size_t i = 0; i < log.portCount(); ++i) s.ports.push_back(log.portName(static_cast<uint16_t>(i)));
  return s;
}

namespace {

bool isExpression(const PlayedEvent& e) {
  const int k = e.kind();
  return (e.flags & PlayedEvent::kPerNote) || k == 0xE0 || k == 0xD0 || k == 0xA0 || (k == 0xB0 && e.d1 == 74);
}
bool isPedal(const PlayedEvent& e) { return e.kind() == 0xB0 && e.d1 == 64 && !(e.flags & PlayedEvent::kPerNote); }

const PlayedLog::MpeSetup* setupAt(const std::vector<PlayedLog::MpeSetup>& v, double t) {
  const PlayedLog::MpeSetup* s = nullptr;
  for (const auto& m : v)
    if (m.t <= t) s = &m;
  return s;
}

}  // namespace

Prepared prepare(const Snapshot& snap, const CaptureContext& ctx, const CaptureOptions& opt) {
  Prepared p;
  p.now = snap.now;
  p.mpe = snap.mpe;
  std::vector<PlayedNote> all = notesOf(snap.events, snap.marks, ctx.fallbackChannel, snap.now);
  if (opt.onlyPort != 0) all.erase(std::remove_if(all.begin(), all.end(), [&](const PlayedNote& n) { return n.port != opt.onlyPort; }), all.end());
  std::vector<PlayedNote> take;
  if (opt.what == What::All) {
    for (const PlayedNote& n : all)
      if (takable(n, ctx)) take.push_back(n);
  } else {
    std::vector<PlayedNote> fresh;
    bool any = false;
    for (const PlayedNote& n : all) {
      if (!takable(n, ctx)) continue;
      any = true;
      if (newerThan(n.seqOn, ctx.capturedUpTo)) fresh.push_back(n);
    }
    if (fresh.empty()) {
      p.already = any && ctx.capturedUpTo != PlayedLog::kNoSeq;
      return p;
    }
    if (opt.what == What::Phrase) {
      take = lastPhrase(fresh, snap.now, opt.gapSeconds, true);  // (fresh holds only takable notes)
    } else {  // the last N bars (at the song's tempo: CaptureContext::now and the bar length are in seconds)
      take = fresh;
    }
  }
  if (take.empty()) return p;
  std::stable_sort(take.begin(), take.end(), [](const PlayedNote& a, const PlayedNote& b) { return a.on < b.on; });
  p.notes = take;
  // The events replayed: the notes' own, and the pedal and expression of the inputs that played them while they
  // sounded; the pedal's last move before the first note (R17: it may be held already).
  std::set<uint32_t> seqs;
  std::set<uint16_t> ports;
  double from = 1e300, to = -1e300;
  for (const PlayedNote& n : take) {
    seqs.insert(n.seqOn);
    if (!n.held) seqs.insert(n.seqOff);
    ports.insert(n.port);
    from = std::min(from, n.on);
    to = std::max(to, n.off);
    if (newerThan(n.seqOn, p.newestSeq) || p.newestSeq == PlayedLog::kNoSeq) p.newestSeq = n.seqOn;
  }
  p.inputs = static_cast<int>(ports.size());
  std::map<std::pair<uint16_t, int>, size_t> pedalBefore;  // (port, MIDI channel) -> the event index
  for (size_t i = 0; i < snap.events.size(); ++i) {
    const PlayedEvent& e = snap.events[i];
    if (!ports.count(e.port)) continue;
    if (isPedal(e) && e.t < from) pedalBefore[{e.port, e.channel()}] = i;
  }
  std::vector<size_t> pick;
  for (const auto& kv : pedalBefore) pick.push_back(kv.second);
  for (size_t i = 0; i < snap.events.size(); ++i) {
    const PlayedEvent& e = snap.events[i];
    const PlayedMark& mk = snap.marks[i];
    if (seqs.count(e.seq) && (e.noteOn() || e.noteOff()) && !(e.flags & PlayedEvent::kPerNote)) {
      pick.push_back(i);
    } else if (mk.seq != PlayedLog::kNoSeq && mk.link && e.t >= from && e.t <= to) {
      // P6: a linked control moved while the notes played (any input: a knob box beside the keys), as a recording
      // records it; one a recording in effect took stays its own
      if (!mk.recording || ctx.includeRecorded) {
        bool inEffect = false;
        for (const auto& w : ctx.recordings) inEffect = inEffect || (mk.recording && e.t >= w.first && e.t <= w.second);
        if (!inEffect) pick.push_back(i);
      }
    } else if (ports.count(e.port) && e.t >= from && e.t <= to && (isPedal(e) || isExpression(e))) {
      pick.push_back(i);
    }
  }
  std::sort(pick.begin(), pick.end());
  pick.erase(std::unique(pick.begin(), pick.end()), pick.end());
  for (size_t i : pick) {
    p.events.push_back(snap.events[i]);
    p.marks.push_back(snap.marks[i]);
  }
  return p;
}

void useTempo(Document& doc, double bpm) {
  if (bpm <= 0) return;
  const double v = std::round(bpm * 100.0) / 100.0;
  char label[48];
  std::snprintf(label, sizeof label, "Use %.0f BPM", v);
  doc.beginGroup(label);
  doc.setParam(songParam(SongParam::Tempo), v);
  doc.endGroup();
}

uint32_t capturedUpTo(const Document& doc, uint32_t base) {
  const UndoStack& h = doc.history();
  for (size_t i = h.position(); i-- > 0;)
    if (auto* n = dynamic_cast<const CaptureNote*>(doc.stepNote(i, NoteSlot::Capture))) return n->upTo;
  return base;
}

void noteRecording(Document& doc, size_t from, double t0, double t1) {
  const UndoStack& h = doc.history();
  const std::vector<std::string> labels = h.labels();
  for (size_t i = from; i < h.position() && i < labels.size(); ++i) {
    if (labels[i] != "record") continue;
    auto n = std::make_shared<RecordingNote>();
    n->from = t0, n->to = t1;
    if (auto* old = dynamic_cast<const RecordingNote*>(doc.stepNote(i, NoteSlot::Recording))) n->from = std::min(n->from, old->from);
    doc.setStepNote(i, NoteSlot::Recording, n);
  }
}

std::vector<std::pair<double, double>> recordingsInEffect(const Document& doc) {
  std::vector<std::pair<double, double>> v;
  for (size_t i = 0; i < doc.history().position(); ++i)
    if (auto* n = dynamic_cast<const RecordingNote*>(doc.stepNote(i, NoteSlot::Recording))) v.push_back({n->from, n->to});
  return v;
}

bool recordedInEffect(const PlayedNote& n, const CaptureContext& ctx) {
  if (!n.at.recording) return false;
  for (const auto& w : ctx.recordings)
    if (n.on >= w.first && n.on <= w.second) return true;
  return false;
}

CaptureResult apply(Document& doc, const Prepared& p, const CaptureContext& ctx, const CaptureOptions& opt) {
  CaptureResult out;
  if (p.already) {
    out.where = CaptureResult::Where::Already;
    return out;
  }
  if (p.notes.empty()) return out;
  const Song& s0 = doc.song();
  const double tps = s0.tempo > 0 ? s0.tempo / 60.0 * static_cast<double>(s0.ppq) : 0.0;  // ticks per second
  if (tps <= 0) return out;

  // ---- where it goes ----
  const PlayedNote& first = p.notes.front();
  const PlayedMark& m0 = first.at;
  bool heardPlaying = false;
  bool timed = true;
  for (const PlayedNote& n : p.notes) {
    heardPlaying = heardPlaying || (n.marked && n.at.mode != PlayedMark::Stopped);
    timed = timed && n.marked && n.at.mode != PlayedMark::Stopped && n.at.mode == m0.mode && n.at.tick >= 0 &&
            (n.at.tempoHash == 0 || n.at.tempoHash == ctx.tempoHash) && (m0.mode != PlayedMark::Pattern || n.at.pattern == m0.pattern);
  }
  if (timed && m0.mode == PlayedMark::Pattern && !s0.pattern(m0.pattern)) timed = false;  // R6: the pattern is gone
  if (timed && m0.mode == PlayedMark::Song && !s0.pattern(ctx.pattern)) timed = false;
  out.timed = timed;
  out.fellBack = heardPlaying && !timed;
  const bool song = timed && m0.mode == PlayedMark::Song;

  // ---- loop passes (timed): each note's pass, relative to the newest note's (0) ----
  Tick loopLen = 0, origin = 0;
  if (timed && !song) loopLen = s0.patternContentLength(*s0.pattern(m0.pattern));
  if (song && ctx.loopEnd > ctx.loopStart) loopLen = ctx.loopEnd - ctx.loopStart, origin = ctx.loopStart;
  const PlayedNote* newest = &p.notes.front();
  for (const PlayedNote& n : p.notes)
    if (n.on >= newest->on) newest = &n;
  auto unwrapped = [&](double t) { return newest->at.tick + (t - newest->on) * tps; };  // (timed)
  auto passOf = [&](const PlayedNote& n) -> long {
    if (!timed || loopLen <= 0) return 0;
    return std::lround((unwrapped(n.on) - n.at.tick) / static_cast<double>(loopLen));
  };
  std::vector<char> use(p.notes.size(), 1);
  if (timed && loopLen > 0 && opt.passes == Passes::Last) {
    const double L = static_cast<double>(loopLen);
    const long nowPass = static_cast<long>(std::floor((unwrapped(p.now) - origin) / L) - std::floor((newest->at.tick - origin) / L));
    const bool partial = nowPass == 0;  // the newest note's pass is still going
    for (size_t i = 0; i < p.notes.size(); ++i) {
      const long k = passOf(p.notes[i]);
      use[i] = k == 0 || (partial && k == -1) ? 1 : 0;
    }
  }
  int count = 0;
  double spanFrom = 1e300, spanTo = -1e300, t0 = 1e300;
  for (size_t i = 0; i < p.notes.size(); ++i) {
    if (!use[i]) continue;
    ++count;
    spanFrom = std::min(spanFrom, p.notes[i].on);
    spanTo = std::max(spanTo, p.notes[i].off);
    t0 = std::min(t0, p.notes[i].on);
  }
  if (count == 0) return out;
  if (opt.what == What::Bars && timed) {  // the last N bars as heard (unwrapped across loop passes)
    const Tick bar = song ? MeterMap(s0).segAt(static_cast<Tick>(std::max(0.0, newest->at.tick))).bar
                          : s0.patternBarTicks(*s0.pattern(m0.pattern));
    const double cut = unwrapped(p.now) - static_cast<double>(opt.bars) * static_cast<double>(std::max<Tick>(1, bar));
    for (size_t i = 0; i < p.notes.size(); ++i) {
      const PlayedNote& n = p.notes[i];
      const double u = n.at.tick + static_cast<double>(passOf(n)) * static_cast<double>(loopLen);
      if (use[i] && u < cut) use[i] = 0, --count;
    }
    if (count == 0) return out;
    spanFrom = 1e300, t0 = 1e300;
    for (size_t i = 0; i < p.notes.size(); ++i)
      if (use[i]) spanFrom = std::min(spanFrom, p.notes[i].on), t0 = std::min(t0, p.notes[i].on);
  }
  // P4: played while stopped: the tempo it was played at (no guess: the song's), and where its bar 1 is.
  TempoGuess guess;
  if (!timed && opt.guessTempo) {
    std::vector<PlayedNote> used;
    for (size_t i = 0; i < p.notes.size(); ++i)
      if (use[i]) used.push_back(p.notes[i]);
    guess = guessTempo(onsetsOf(used), s0.tempo);
  }
  out.guess = guess;
  if (opt.what == What::Bars && !timed) {  // (stopped: by time, at the tempo played, else the song's)
    const double barSec = static_cast<double>(s0.barTicks()) / (guess.ok ? guess.bpm / 60.0 * static_cast<double>(s0.ppq) * 4.0 /
                                                                               std::max(1, s0.timeSigDen) : tps);
    const double cut = p.now - opt.bars * barSec;
    for (size_t i = 0; i < p.notes.size(); ++i)
      if (use[i] && p.notes[i].on < cut) use[i] = 0, --count;
    if (count == 0) return out;
    spanFrom = 1e300, t0 = 1e300;
    for (size_t i = 0; i < p.notes.size(); ++i)
      if (use[i]) spanFrom = std::min(spanFrom, p.notes[i].on), t0 = std::min(t0, p.notes[i].on);
  }

  out.label = count == 1 ? std::string("Capture 1 note") : "Capture " + std::to_string(count) + " notes";  // count-ok: an undo label (English data), one/many already
  RecordOptions ro;
  ro.overdub = true;
  ro.takes = timed && opt.passes == Passes::Takes;
  ro.notes = true;
  ro.quantize = opt.quantize;
  ro.grid = std::max<Tick>(1, opt.grid);
  NoteRecorder r;
  r.setBatched(true);  // (a long performance at once: written per pass, not one edit per note)
  // P6: song mode, several channels: a take (pattern and clip) per channel, placed together (as one recording of
  // each would be); one recorder per channel. Otherwise one recorder (pattern mode: one pattern holds every channel).
  std::map<ObjectId, NoteRecorder> per;
  std::vector<ObjectId> order;  // the channels in the order they first played
  if (song)
    for (size_t i = 0; i < p.notes.size(); ++i)
      if (use[i] && std::find(order.begin(), order.end(), p.notes[i].channel) == order.end()) order.push_back(p.notes[i].channel);
  const bool split = song && order.size() > 1;
  auto rec = [&](ObjectId ch) -> NoteRecorder* {
    if (!split) return &r;
    const auto it = per.find(ch);
    return it == per.end() ? nullptr : &it->second;
  };
  auto each = [&](const std::function<void(NoteRecorder&)>& fn) {
    if (!split) return fn(r);
    for (ObjectId ch : order) fn(per[ch]);
  };
  RecordSetup st;
  const size_t before = doc.history().position();
  doc.beginGroup(out.label);
  Tick start = 0;  // not timed: the tick the first note goes to
  double originT = t0, placeTps = tps;  // not timed: the time at `start`, and ticks a second there (P4: the beat grid played)
  ObjectId target = kNoId;
  if (timed && !song) {
    const Pattern* pat = s0.pattern(m0.pattern);
    st.start = 0;
    st.pickup = std::max<Tick>(1, s0.patternBarTicks(*pat) / std::max(1, pat->meterNum > 0 ? pat->meterNum : s0.timeSigNum));
    target = m0.pattern;
    r.beginPattern(doc, target, ro, std::max<Tick>(1, loopLen), st);
    out.where = CaptureResult::Where::Pattern;
  } else if (song) {
    double lo = 1e300;
    for (size_t i = 0; i < p.notes.size(); ++i)
      if (use[i]) lo = std::min(lo, p.notes[i].at.tick);
    st.start = std::max<Tick>(0, static_cast<Tick>(std::floor(lo)));
    st.pickup = MeterMap(s0).segAt(st.start).beat;
    // Looping: a note in the beat before the loop's start (the count-in's last beat) goes to the start, as a
    // recording's pickup does.
    if (loopLen > 0 && lo < static_cast<double>(ctx.loopStart)) {
      st.start = ctx.loopStart;
      st.pickup = MeterMap(s0).segAt(ctx.loopStart).beat;
    }
    if (loopLen > 0) st.loopStart = ctx.loopStart, st.loopEnd = ctx.loopEnd;
    if (opt.punchOnly && ctx.punchOut > ctx.punchIn) st.punchIn = ctx.punchIn, st.punchOut = ctx.punchOut;
    if (split)
      for (ObjectId ch : order) {
        NoteRecorder& q = per[ch];
        q.setBatched(true);
        q.beginSong(doc, ctx.pattern, ro, st);
      }
    else
      r.beginSong(doc, ctx.pattern, ro, st);
    out.where = CaptureResult::Where::SongTake;
  } else {
    // Played while stopped (or no longer placeable where heard): from bar 1 (the Tracker: the cursor row).
    const Song& s = doc.song();
    const Pattern* cur = s.pattern(ctx.pattern);
    bool empty = cur != nullptr;
    if (cur)
      for (const auto& kv : cur->notes) empty = empty && kv.second.empty();
    if (ctx.tracker && cur) {
      target = ctx.pattern;
      start = static_cast<Tick>(std::max(0, ctx.trackerRow)) * std::max<Tick>(1, ctx.rowTicks);
      out.where = CaptureResult::Where::CurrentPattern;
    } else if (empty) {
      target = ctx.pattern;
      out.where = CaptureResult::Where::CurrentPattern;
    } else {
      int k = 1;
      std::set<std::string> names;
      for (const Pattern& pp : s.patterns) names.insert(pp.name);
      while (names.count("Captured " + std::to_string(k))) ++k;
      target = doc.addPattern("Captured " + std::to_string(k));
      out.where = CaptureResult::Where::NewPattern;
    }
    // P4: an empty project takes the tempo played (in this undo step); one with music keeps its own, and the notes
    // go on the beat grid played (their lengths in beats), bar 1 on the first note on a beat ("Starts on" moves it).
    if (guess.ok) {
      const Song& s = doc.song();
      bool emptyProject = true;
      for (const Pattern& pp : s.patterns)
        for (const auto& kv : pp.notes) emptyProject = emptyProject && kv.second.empty();
      for (const Clip& c : s.playlist) emptyProject = emptyProject && c.kind != ClipKind::Audio;
      if (emptyProject && !guess.songTempo && std::fabs(guess.bpm - s.tempo) > 0.005) {
        doc.setParam(songParam(SongParam::Tempo), std::round(guess.bpm * 100.0) / 100.0);
        out.tempoSet = true;
      }
      const double T = 60.0 / guess.bpm;
      const double beatTicks = static_cast<double>(doc.song().ppq) * 4.0 / std::max(1, doc.song().timeSigDen);
      originT = guess.downbeat - std::clamp(opt.startsOnBeat - 1, 0, 15) * T;
      placeTps = beatTicks / T;
      // a pickup (notes before bar 1): the phrase moves on by whole bars, so they fit
      double first = 1e300;
      for (size_t i = 0; i < p.notes.size(); ++i)
        if (use[i]) first = std::min(first, (p.notes[i].on - originT) * placeTps);
      const double bar = static_cast<double>(std::max<Tick>(1, doc.song().barTicks()));
      if (first < -0.5) originT -= std::ceil(-first / bar) * bar / placeTps;
    }
    // The pattern grows to hold the notes (it never grows during a take).
    double need = static_cast<double>(start);
    for (size_t i = 0; i < p.notes.size(); ++i)
      if (use[i]) need = std::max(need, static_cast<double>(start) + (p.notes[i].off - originT) * placeTps);
    const Pattern* tp = doc.song().pattern(target);
    if (tp) {
      const Tick bar = std::max<Tick>(1, doc.song().patternBarTicks(*tp));
      const int bars = static_cast<int>(std::max<Tick>(tp->bars, (static_cast<Tick>(std::ceil(need)) + bar) / bar));
      if (bars != tp->bars) doc.setPatternLength(target, bars, tp->stepsPerBar);
      tp = doc.song().pattern(target);
      st.start = 0;
      st.pickup = 0;
      r.beginPattern(doc, target, ro, std::max<Tick>(1, doc.song().patternContentLength(*tp)), st);
    }
  }
  bool anyActive = false;
  each([&](NoteRecorder& q) { anyActive = anyActive || q.active(); });
  if (!anyActive) {
    doc.endGroup();
    out.where = CaptureResult::Where::Nothing;
    return out;
  }

  // ---- the replay: every event in time order, at the tick it was heard (or played from the start) ----
  auto fold = [&](double u) {
    if (loopLen <= 0) return u;
    const double L = static_cast<double>(loopLen);
    return origin + std::fmod(std::fmod(u - origin, L) + L, L);
  };
  auto tickAt = [&](double t) { return timed ? fold(unwrapped(t)) : static_cast<double>(start) + (t - originT) * placeTps; };
  std::map<uint32_t, size_t> evBySeq;  // an event's seq -> its index in p.events
  for (size_t k = 0; k < p.events.size(); ++k) evBySeq[p.events[k].seq] = k;
  auto sentKey = [&](uint32_t seq, int fallback) {  // the key the input sent (before the scale snap)
    const auto it = evBySeq.find(seq);
    return it != evBySeq.end() ? static_cast<int>(p.events[it->second].d1) : fallback;
  };
  struct Ev {
    double t, tick;
    int kind;  // 0 note-on, 1 note-off, 2 pedal, 3 expression, 4 a linked control (P6)
    size_t i;  // note index (0, 1) or event index (2, 3)
  };
  std::vector<Ev> evs;
  for (size_t i = 0; i < p.notes.size(); ++i) {
    if (!use[i]) continue;
    const PlayedNote& n = p.notes[i];
    const double onTick = timed ? n.at.tick : tickAt(n.on);
    double offTick = timed ? onTick + std::max(1.0, (n.off - n.on) * tps) : tickAt(n.off);
    if (timed && !n.held) {  // the note-off's own mark, when it was heard the same way
      if (const auto it = evBySeq.find(n.seqOff); it != evBySeq.end()) {
        const PlayedMark& mo = p.marks[it->second];
        if (mo.seq != PlayedLog::kNoSeq && mo.mode == m0.mode && mo.tick >= 0 && (mo.tempoHash == 0 || mo.tempoHash == ctx.tempoHash)) offTick = mo.tick;
      }
    }
    evs.push_back({n.on, onTick, 0, i});
    evs.push_back({n.off, offTick, 1, i});
  }
  for (size_t k = 0; k < p.events.size(); ++k) {
    const PlayedEvent& e = p.events[k];
    if (p.marks[k].seq != PlayedLog::kNoSeq && p.marks[k].link) evs.push_back({e.t, tickAt(e.t), 4, k});  // P6: a linked control
    else if (isPedal(e)) evs.push_back({std::max(e.t, spanFrom), tickAt(std::max(e.t, spanFrom)), 2, k});
    else if (isExpression(e) && e.t >= spanFrom && e.t <= spanTo) evs.push_back({e.t, tickAt(e.t), 3, k});
  }
  std::stable_sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) {
    if (a.t != b.t) return a.t < b.t;
    return a.kind < b.kind;  // (a note-on before its own expression, the pedal after the note it holds)
  });
  // The notes held now, by (input, MIDI channel, key): their channel and the pitch they played.
  std::map<std::tuple<uint16_t, int, int>, std::pair<ObjectId, int>> held;
  MpeInput mpe;
  double lastTick = 0;
  // Looping: the recorder sees each pass end as it would have while playing (the events alone may never go back).
  long passNow = LONG_MIN;
  auto passAt = [&](double t) { return static_cast<long>(std::floor((unwrapped(t) - origin) / static_cast<double>(loopLen))); };
  for (const Ev& v : evs) {
    if (timed && loopLen > 0) {
      const long k = passAt(v.t);
      if (passNow != LONG_MIN)
        for (long j = passNow; j < k; ++j) {
          each([&](NoteRecorder& q) {
            q.position(doc, static_cast<double>(origin + loopLen) - 1.0);
            q.position(doc, static_cast<double>(origin));
          });
        }
      passNow = std::max(passNow, k);
    }
    if (v.kind == 0 || v.kind == 1) {
      const PlayedNote& n = p.notes[v.i];
      const int sent = sentKey(v.kind == 0 ? n.seqOn : n.seqOff, n.pitch);
      NoteRecorder* q = rec(n.channel);
      each([&](NoteRecorder& x) { x.position(doc, v.tick); });
      if (v.kind == 0) {
        if (q) q->noteOn(doc, n.channel, n.pitch, n.velocity, v.tick);
        held[std::make_tuple(n.port, n.midiChannel, sent)] = {n.channel, n.pitch};  // (its expression comes on the key sent)
      } else if (q) {
        q->noteOff(doc, n.channel, n.pitch, v.tick);
      }
      lastTick = std::max(lastTick, v.tick);
      // MPE: a member channel's note starts its values (the setup in force when it was played)
      const PlayedLog::MpeSetup* su = setupAt(p.mpe, v.t);
      if (su && su->zones.enabled && su->zones.isMember(n.midiChannel)) {
        mpe.bendRange = su->bendRange;
        MpeInput::Change ch[4];
        const int c = mpe.feed(static_cast<uint8_t>((v.kind == 0 ? 0x90 : 0x80) | n.midiChannel), static_cast<uint8_t>(sent),
                               static_cast<uint8_t>(v.kind == 0 ? n.velocity : 0), ch, 4);
        for (int j = 0; j < c; ++j)
          if (auto it = held.find({n.port, ch[j].midiChannel, ch[j].key}); it != held.end())
            if (NoteRecorder* e2 = rec(it->second.first)) e2->expression(it->second.first, it->second.second, ch[j].dim, ch[j].value, v.tick);
      }
      if (v.kind == 1) {
        for (auto it = held.begin(); it != held.end(); ++it)
          if (it->second.first == n.channel && it->second.second == n.pitch && std::get<0>(it->first) == n.port && std::get<1>(it->first) == n.midiChannel) {
            held.erase(it);
            break;
          }
      }
      continue;
    }
    const PlayedEvent& e = p.events[v.i];
    const PlayedMark& mk = p.marks[v.i];
    const ObjectId ch = mk.seq != PlayedLog::kNoSeq && mk.channel != kNoId ? mk.channel : ctx.fallbackChannel;
    if (v.kind == 4) {  // P6: the parameter the link moved, the value it set (the channel's own take in song mode)
      const ParamId pid{mk.channel, static_cast<uint32_t>(mk.pattern)};
      NoteRecorder* q = rec(pid.owner);
      if (!q) q = split ? &per[order.front()] : &r;
      each([&](NoteRecorder& x) { x.position(doc, v.tick); });
      q->controller(pid, std::clamp(static_cast<double>(mk.pitch) / kLinkScale, 0.0, 1.0), v.tick);
      ++out.controls;
      continue;
    }
    if (v.kind == 2) {
      if (e.t < spanFrom && e.d2 < 64) continue;  // (up before the phrase: nothing to say)
      if (NoteRecorder* e2 = rec(ch)) e2->pedal(ch, e.d2 >= 64, v.tick);
      continue;
    }
    if (e.flags & PlayedEvent::kPerNote) {  // MIDI 2.0 per-note data
      const auto it = held.find({e.port, e.channel(), static_cast<int>(e.d1)});
      const PlayedLog::MpeSetup* su = setupAt(p.mpe, e.t);
      const double range = su ? su->bendRange : 48.0;
      NoteRecorder* eq = it != held.end() ? rec(it->second.first) : nullptr;  // (the recorder of the note it belongs to)
      ExprDim dim = ExprDim::Pitch;
      float val = 0;
      if (perNoteExpression(e.umpKind, e.umpIndex, e.d1, e.hi, range, dim, val)) {  // (one reading with live recording, P6b)
        if (eq) eq->expression(it->second.first, it->second.second, dim, val, v.tick);
      } else {
        ++out.unusedPerNote;
      }
      continue;
    }
    // MPE: a member channel's bend, pressure and CC 74 belong to its note
    const PlayedLog::MpeSetup* su = setupAt(p.mpe, e.t);
    if (su && su->zones.enabled && su->zones.isMember(e.channel())) {
      mpe.bendRange = su->bendRange;
      MpeInput::Change chg[4];
      const int c = mpe.feed(e.status, e.d1, e.d2, chg, 4);
      for (int j = 0; j < c; ++j)
        if (auto it = held.find({e.port, chg[j].midiChannel, chg[j].key}); it != held.end())
          if (NoteRecorder* e2 = rec(it->second.first)) e2->expression(it->second.first, it->second.second, chg[j].dim, chg[j].value, v.tick);
    }
  }
  each([&](NoteRecorder& q) { q.end(doc, lastTick); });
  doc.endGroup();
  out.notes = 0;
  each([&](NoteRecorder& q) {
    out.notes += q.notesRecorded();
    if (q.takeClip() != kNoId) out.clips.push_back(q.takeClip());
  });
  NoteRecorder& lead = split ? per[order.front()] : r;  // (several channels: the first that played)
  out.pattern = lead.pattern() != kNoId ? lead.pattern() : target;
  out.clip = lead.takeClip();
  if (doc.history().position() > before || doc.groupDepth() > 0) {  // (inside a caller's group: the step it makes, P6b)
    auto note = std::make_shared<CaptureNote>();
    note->upTo = p.newestSeq;
    note->before = ctx.capturedUpTo;
    doc.setStepNoteOnCommit(NoteSlot::Capture, note);
  }
  if (out.notes == 0 && out.where != CaptureResult::Where::NewPattern) out.where = CaptureResult::Where::Nothing;
  return out;
}

}  // namespace gl::played
