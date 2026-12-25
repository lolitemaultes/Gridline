// Gridline — K-479: everything played, kept for a while (see PlayedLog.h).
#include "PlayedLog.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include "Midi2Ump.h"
#include "Settings.h"

namespace gl {

// A thinned stream (one input, MIDI channel and kind; poly pressure and MIDI 2.0 per-note data per key).
struct PlayedLog::Stream {
  uint32_t key = 0;  // 0 = free
  double lastT = -1;  // the last value written
  bool hasPending = false;
  PlayedEvent pending;  // the newest value since then, not written yet
};

namespace {
size_t roundCapacity(size_t n) {
  size_t c = PlayedLog::kMinCapacity;
  while (c < n && c < (size_t{1} << 30)) c <<= 1;
  return c;
}
// The stream an event thins in (0: never thinned). Codes: 1 bend, 2 channel pressure, 3 poly pressure,
// 4 CC 74, 5 a MIDI 2.0 per-note controller, 6 per-note pitch bend.
uint32_t streamKey(uint16_t port, int channel, int code, int a, int b) {
  return 0x80000000u | (static_cast<uint32_t>(port & 0x3F) << 24) | (static_cast<uint32_t>(channel & 0x0F) << 20) |
         (static_cast<uint32_t>(code & 0x0F) << 16) | (static_cast<uint32_t>(a & 0xFF) << 8) | static_cast<uint32_t>(b & 0xFF);
}
}  // namespace

PlayedLog::PlayedLog(size_t capacity)
    : cap_(roundCapacity(capacity)),
      mask_(cap_ - 1),
      ring_(new PlayedEvent[cap_]),
      marks_(new PlayedMark[cap_]),
      streams_(new Stream[kStreams]) {}

PlayedLog::~PlayedLog() = default;

uint16_t PlayedLog::port(const char* name) {
  if (!name || !*name) return 0;
  for (size_t i = 1; i < portCount_; ++i)
    if (std::strncmp(ports_[i], name, sizeof ports_[i] - 1) == 0) return static_cast<uint16_t>(i);
  if (portCount_ >= kMaxPorts) return static_cast<uint16_t>(kMaxPorts - 1);  // (a full table: the last name)
  std::strncpy(ports_[portCount_], name, sizeof ports_[portCount_] - 1);
  return static_cast<uint16_t>(portCount_++);
}

std::string PlayedLog::portName(uint16_t port) const { return port > 0 && port < portCount_ ? std::string(ports_[port]) : std::string(); }

PlayedLog::Stream* PlayedLog::stream(uint32_t key, bool create) {
  size_t i = (key * 2654435761u) & (kStreams - 1);
  for (size_t n = 0; n < kStreams; ++n, i = (i + 1) & (kStreams - 1)) {
    Stream& s = streams_[i];
    if (s.key == key) return &s;
    if (s.key == 0) {
      if (!create) return nullptr;
      s.key = key;
      return &s;
    }
  }
  return nullptr;  // (every stream in use: no thinning)
}

uint32_t PlayedLog::store(const PlayedEvent& e) {
  if (e.noteOn() && !(e.flags & PlayedEvent::kPerNote)) newestNote_ = e.seq;
  ring_[written_ & mask_] = e;
  ++written_;
  return e.seq;
}

void PlayedLog::flushChannel(uint16_t port, int channel) {
  const uint32_t want = (static_cast<uint32_t>(port & 0x3F) << 24) | (static_cast<uint32_t>(channel & 0x0F) << 20);
  for (size_t i = 0; i < kStreams; ++i) {
    Stream& s = streams_[i];
    if (s.key != 0 && s.hasPending && (s.key & 0x7FF00000u) == want) {
      store(s.pending);
      s.lastT = s.pending.t;
      s.hasPending = false;
    }
  }
}

uint32_t PlayedLog::append(double t, uint16_t port, uint8_t status, uint8_t d1, uint8_t d2, uint8_t flags) {
  if (!enabled || status < 0x80 || status >= 0xF0) return kNoSeq;
  PlayedEvent e;
  e.t = t;
  e.port = port;
  e.status = status;
  e.d1 = d1 & 0x7F;
  e.d2 = d2 & 0x7F;
  e.flags = flags;
  const int kind = status & 0xF0, ch = status & 0x0F;
  uint32_t key = 0;
  if (kind == 0x80 || kind == 0x90) {
    if (e.noteOff()) flushChannel(port, ch);  // the last value before a note-off is kept
  } else if (kind == 0xB0) {
    if (e.d1 != 64 && !keepExpression) return kNoSeq;
    if (e.d1 == 74) key = streamKey(port, ch, 4, 0, 0);
  } else if (kind == 0xE0 || kind == 0xD0 || kind == 0xA0) {
    if (!keepExpression) return kNoSeq;
    key = streamKey(port, ch, kind == 0xE0 ? 1 : kind == 0xD0 ? 2 : 3, kind == 0xA0 ? e.d1 : 0, 0);
  }
  e.seq = seq_++;
  return key == 0 ? store(e) : thinned(e, key);
}

uint32_t PlayedLog::thinned(PlayedEvent e, uint32_t key) {
  Stream* s = stream(key, true);
  if (!s) return store(e);
  if (s->lastT >= 0 && e.t - s->lastT < kThinSeconds && e.t >= s->lastT) {  // within 4 ms of the last value: held back
    s->pending = e;
    s->pending.flags |= PlayedEvent::kHeldBack;
    s->hasPending = true;
    return e.seq;
  }
  if (s->hasPending && e.t - s->pending.t >= kThinSeconds) {  // the value held before a pause
    PlayedEvent p = s->pending;
    p.flags &= static_cast<uint8_t>(~PlayedEvent::kHeldBack);
    store(p);
  }
  s->hasPending = false;
  s->lastT = e.t;
  return store(e);
}

uint32_t PlayedLog::appendUmp(double t, uint16_t port, uint8_t umpKind, uint8_t channel, uint8_t status, uint8_t d1, uint8_t d2, uint32_t hi,
                              uint8_t index, bool perNote) {
  if (!enabled) return kNoSeq;
  if (!perNote) {
    // a MIDI 1.0 equivalent: kept (and thinned) as that message, with the full value beside it
    const uint64_t before = written_;
    const uint32_t seq = append(t, port, status, d1, d2, PlayedEvent::kUmp);
    if (seq == kNoSeq) return kNoSeq;
    PlayedEvent* e = nullptr;  // the newest event in the ring, or the value the thinning holds back
    if (written_ != before && ring_[(written_ - 1) & mask_].seq == seq) e = &ring_[(written_ - 1) & mask_];
    for (size_t i = 0; i < kStreams && !e; ++i)
      if (streams_[i].key != 0 && streams_[i].hasPending && streams_[i].pending.seq == seq) e = &streams_[i].pending;
    if (e) {
      e->hi = hi;
      e->umpKind = umpKind;
      e->umpIndex = index;
    }
    return seq;
  }
  if (!keepExpression) return kNoSeq;
  PlayedEvent e;
  e.t = t;
  e.port = port;
  e.status = static_cast<uint8_t>(channel & 0x0F);  // (no MIDI 1.0 equivalent: kind 0, the channel kept)
  e.d1 = d1 & 0x7F;  // the note
  e.d2 = d2 & 0x7F;
  e.flags = PlayedEvent::kUmp | PlayedEvent::kPerNote;
  e.hi = hi;
  e.umpKind = umpKind;
  e.umpIndex = index;
  e.seq = seq_++;
  const bool bend = umpKind == static_cast<uint8_t>(midi2::HighResMidiEvent::Kind::PerNotePitchBend);
  return thinned(e, streamKey(port, channel, bend ? 6 : 5, e.d1, bend ? 0 : index));
}

void PlayedLog::mpeSetup(double t, const MpeZoneConfig& zones, float bendRange) {
  if (mpeCount_ > 0) {
    const MpeSetup& last = mpe_[(mpeCount_ - 1) % kMpeSetups];
    const MpeZoneConfig& z = last.zones;
    if (z.enabled == zones.enabled && z.mode == zones.mode && z.lowerMembers == zones.lowerMembers && z.upperMembers == zones.upperMembers &&
        z.lowerBendRange == zones.lowerBendRange && z.upperBendRange == zones.upperBendRange && last.bendRange == bendRange)
      return;
  }
  mpe_[mpeCount_ % kMpeSetups] = MpeSetup{t, zones, bendRange};
  ++mpeCount_;
}

std::vector<PlayedLog::MpeSetup> PlayedLog::mpeSetups() const {
  std::vector<MpeSetup> out;
  const size_t n = std::min(mpeCount_, kMpeSetups);
  for (size_t k = 0; k < n; ++k) out.push_back(mpe_[(mpeCount_ - n + k) % kMpeSetups]);
  return out;
}

void PlayedLog::clear() {
  newestNote_ = kNoSeq;
  written_ = 0;
  for (size_t i = 0; i < kStreams; ++i) streams_[i] = Stream{};
}

void PlayedLog::mark(uint32_t seq, const PlayedMark& m) {
  if (seq == kNoSeq) return;
  PlayedMark& slot = marks_[seq & mask_];
  slot = m;
  slot.seq = seq;
}

uint32_t PlayedLog::interfaceNote(double t, uint32_t driverSeq, int pitch, int velocity, const PlayedMark& m) {
  uint32_t seq = driverSeq;
  if (seq == kNoSeq) {
    const uint8_t key = static_cast<uint8_t>(std::clamp(pitch, 0, 127));
    seq = velocity > 0 ? append(t, 0, 0x90, key, static_cast<uint8_t>(std::clamp(velocity, 1, 127)), PlayedEvent::kInternal)
                       : append(t, 0, 0x80, key, 0, PlayedEvent::kInternal);
  }
  mark(seq, m);
  return seq;
}

const PlayedMark* PlayedLog::markOf(uint32_t seq) const {
  if (seq == kNoSeq) return nullptr;
  const PlayedMark& m = marks_[seq & mask_];
  return m.seq == seq ? &m : nullptr;
}

std::vector<PlayedEvent> PlayedLog::events(double from, double now) const {
  std::vector<PlayedEvent> out;
  from = std::max(from, now - keepSeconds);
  const size_t n = static_cast<size_t>(std::min<uint64_t>(written_, cap_));
  for (size_t k = 0; k < n; ++k) {
    const PlayedEvent& e = ring_[(written_ - n + k) & mask_];
    if (e.t >= from && e.t <= now) out.push_back(e);
  }
  for (size_t i = 0; i < kStreams; ++i) {
    const Stream& s = streams_[i];
    if (s.key != 0 && s.hasPending && s.pending.t >= from && s.pending.t <= now) out.push_back(s.pending);
  }
  std::stable_sort(out.begin(), out.end(), [](const PlayedEvent& a, const PlayedEvent& b) { return a.t != b.t ? a.t < b.t : a.seq < b.seq; });
  return out;
}

size_t PlayedLog::noteOns(double from, double now) const {
  from = std::max(from, now - keepSeconds);
  const size_t n = static_cast<size_t>(std::min<uint64_t>(written_, cap_));
  size_t c = 0;
  for (size_t k = 0; k < n; ++k) {
    const PlayedEvent& e = ring_[(written_ - n + k) & mask_];
    if (e.t >= from && e.t <= now && e.noteOn() && !(e.flags & PlayedEvent::kPerNote)) ++c;
  }
  return c;
}

size_t PlayedLog::freshNotes(uint32_t after, double now) const {
  const double from = now - keepSeconds;
  const size_t n = static_cast<size_t>(std::min<uint64_t>(written_, cap_));
  size_t c = 0;
  for (size_t k = 0; k < n; ++k) {
    const PlayedEvent& e = ring_[(written_ - n + k) & mask_];
    if (e.t < from || e.t > now || !e.noteOn() || (e.flags & PlayedEvent::kPerNote)) continue;
    if (after != kNoSeq && e.seq <= after) continue;
    const PlayedMark* m = markOf(e.seq);
    if (m && (m->recording || m->consumed)) continue;
    ++c;
  }
  return c;
}

bool PlayedLog::anyFresh(uint32_t after, double now) const {
  const double from = now - keepSeconds;
  const size_t n = static_cast<size_t>(std::min<uint64_t>(written_, cap_));
  for (size_t k = 1; k <= n; ++k) {
    const PlayedEvent& e = ring_[(written_ - k) & mask_];
    if (!e.noteOn() || (e.flags & PlayedEvent::kPerNote)) continue;
    if (after != kNoSeq && e.seq <= after) return false;  // (notes are kept in their order of arrival)
    if (e.t < from || e.t > now) continue;
    const PlayedMark* m = markOf(e.seq);
    if (!m || (!m->recording && !m->consumed)) return true;
  }
  return false;
}

double PlayedLog::oldest() const {
  if (written_ == 0) return -1;
  const size_t n = static_cast<size_t>(std::min<uint64_t>(written_, cap_));
  return ring_[(written_ - n) & mask_].t;
}

bool PlayedLog::shorterThanKeep(double now) const { return written_ > cap_ && oldest() > now - keepSeconds; }

namespace played {

int keepMinutesOf(const Settings& s) {
  const int m = static_cast<int>(std::lround(s.getNumber("capture.keepMinutes")));
  for (int k : kKeepChoices)
    if (k == m) return m;
  return 10;
}

size_t capacityFor(int keepMinutes) {
  if (keepMinutes <= 2) return PlayedLog::kDefaultCapacity / 4;
  if (keepMinutes <= 5) return PlayedLog::kDefaultCapacity / 2;
  return PlayedLog::kDefaultCapacity;
}

void applySettings(PlayedLog& log, const Settings& s) {
  log.enabled = s.getBool("capture.enabled");
  log.keepSeconds = keepMinutesOf(s) * 60.0;
  log.keepExpression = s.getBool("capture.keepExpression");
}

namespace {
template <class MarkOf>
std::vector<PlayedNote> notesWith(const std::vector<PlayedEvent>& events, MarkOf markOf, ObjectId fallback, double now) {
  std::vector<PlayedNote> out;
  struct Open {
    size_t note;  // index into out, or SIZE_MAX: a note used as a control (its note-off is dropped too)
  };
  std::map<uint64_t, std::vector<Open>> open;
  auto keyOf = [&](const PlayedEvent& e, const PlayedMark* m) {
    const uint64_t who = (e.flags & PlayedEvent::kInternal) ? (static_cast<uint64_t>(m ? m->channel : fallback) << 4) : static_cast<uint64_t>(e.channel());
    return (static_cast<uint64_t>(e.port) << 48) | (static_cast<uint64_t>(e.flags & PlayedEvent::kInternal ? 1 : 0) << 47) | (who << 8) | e.d1;
  };
  for (size_t i = 0; i < events.size(); ++i) {
    const PlayedEvent& e = events[i];
    if (e.flags & PlayedEvent::kPerNote) continue;
    if (!e.noteOn() && !e.noteOff()) continue;
    const PlayedMark* m = markOf(i, e);
    const uint64_t key = keyOf(e, m);
    if (e.noteOn()) {
      if (m && m->consumed) {
        open[key].push_back(Open{SIZE_MAX});
        continue;
      }
      PlayedNote n;
      n.channel = m && m->channel != kNoId ? m->channel : fallback;
      n.pitch = m && m->pitch >= 0 ? m->pitch : e.d1;
      n.velocity = std::clamp<int>(e.d2, 1, 127);
      n.on = e.t;
      n.off = -1;
      n.port = e.port;
      n.midiChannel = e.channel();
      n.marked = m != nullptr;
      if (m) n.at = *m;
      n.seqOn = e.seq;
      open[key].push_back(Open{out.size()});
      out.push_back(n);
    } else {
      auto it = open.find(key);
      if (it == open.end() || it->second.empty()) continue;  // (its note-on is older than the log)
      const Open o = it->second.front();
      it->second.erase(it->second.begin());
      if (o.note == SIZE_MAX) continue;
      out[o.note].off = std::max(e.t, out[o.note].on);
      out[o.note].seqOff = e.seq;
    }
  }
  for (PlayedNote& n : out) {
    if (n.off < 0) {
      n.off = std::max(now, n.on);
      n.held = true;
    }
  }
  return out;
}
}  // namespace

std::vector<PlayedNote> notesOf(const PlayedLog& log, const std::vector<PlayedEvent>& events, ObjectId fallback, double now) {
  return notesWith(events, [&](size_t, const PlayedEvent& e) { return log.markOf(e.seq); }, fallback, now);
}

std::vector<PlayedNote> notesOf(const std::vector<PlayedEvent>& events, const std::vector<PlayedMark>& marks, ObjectId fallback, double now) {
  return notesWith(
      events, [&](size_t i, const PlayedEvent&) -> const PlayedMark* { return i < marks.size() && marks[i].seq != PlayedLog::kNoSeq ? &marks[i] : nullptr; },
      fallback, now);
}

std::vector<PlayedNote> lastPhrase(const std::vector<PlayedNote>& notes, double now, double gapSeconds, bool keepRecorded) {
  std::vector<PlayedNote> mine;
  for (const PlayedNote& n : notes)
    if (keepRecorded || !n.at.recording) mine.push_back(n);  // (K-479 P6: a capture has chosen its notes already)
  if (mine.empty()) return mine;
  std::stable_sort(mine.begin(), mine.end(), [](const PlayedNote& a, const PlayedNote& b) { return a.on < b.on; });
  auto offOf = [&](const PlayedNote& n) { return n.held ? std::max(now, n.on) : n.off; };
  // Back from the last note while the pause before the phrase so far is short (as Recover's phrase was, across
  // every channel and input).
  size_t first = mine.size() - 1;
  double reach = mine[first].on;
  for (size_t k = mine.size() - 1; k-- > 0;) {
    if (reach - offOf(mine[k]) > gapSeconds) break;
    first = k;
    reach = std::min(reach, mine[k].on);
  }
  return std::vector<PlayedNote>(mine.begin() + static_cast<std::ptrdiff_t>(first), mine.end());
}

}  // namespace played

}  // namespace gl
