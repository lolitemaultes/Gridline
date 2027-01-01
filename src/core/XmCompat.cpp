// Gridline - K-433 (GitHub #81): Strict FastTracker II (.xm) compatibility validator,
// guards, and FT2 cell authoring helpers. See XmCompat.h.
#include "XmCompat.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include "Document.h"
#include "I18n.h"
#include "PluginInfo.h"
#include "TrackerData.h"
#include "TrackerStream.h"
#include "XmExport.h"
#include "../packs/tracker/tracker.h"

namespace gl::xm {

namespace {

int soundParamOf(const PluginState& st) {
  if (st.params.size() > static_cast<size_t>(tracker::PSound))
    return std::clamp(static_cast<int>(std::lround(st.params[tracker::PSound])), 0, packs::trackerpack::kSoundCount);
  return 0;
}

int countDeclaredSamplesInData(const std::string& data) {
  int maxSlot = -1;
  std::istringstream in(data);
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind("smp ", 0) == 0) {
      std::istringstream ls(line.substr(4));
      int slot = -1;
      if (ls >> slot) maxSlot = std::max(maxSlot, slot);
    }
  }
  return maxSlot >= 0 ? maxSlot + 1 : 0;
}

int countEnvPointsInData(const std::string& data, char which) {
  std::istringstream in(data);
  std::string line;
  const std::string prefix = std::string("env ") + which + " ";
  while (std::getline(in, line)) {
    if (line.rfind(prefix, 0) == 0) {
      std::istringstream ls(line.substr(prefix.size()));
      int flags = 0, count = 0;
      if (ls >> flags >> count) return count;
    }
  }
  return 0;
}

[[maybe_unused]] int firstNonEmptyPatternRow(const Pattern& p, ObjectId ch, const trk::Grid& g) {
  auto it = p.notes.find(ch);
  if (it != p.notes.end() && !it->second.empty() && g.rowTicks > 0)
    return static_cast<int>(it->second.front().start / g.rowTicks);
  return 0;
}

constexpr const char* kLeftOut = "left out of the .xm";

// Indexed by Code (checked by rule()).
constexpr Rule kRules[] = {
    {Code::TooManyChannels, Severity::Error, nullptr},
    {Code::TooManyInstruments, Severity::Error, nullptr},
    {Code::HostedPlugin, Severity::Error, nullptr},
    {Code::UnsupportedPlugin, Severity::Error, nullptr},
    {Code::SamplerConvertible, Severity::Warning, nullptr},
    {Code::TooManySamples, Severity::Error, nullptr},
    {Code::EnvelopePoints, Severity::Error, nullptr},
    {Code::SampleReverse, Severity::Warning, nullptr},
    {Code::PatternTooLong, Severity::Warning, nullptr},
    {Code::TooManyPatterns, Severity::Error, nullptr},
    {Code::TooManyOrders, Severity::Error, nullptr},
    {Code::LayeredOrder, Severity::Warning, nullptr},
    {Code::AudioClips, Severity::Error, kLeftOut},
    {Code::NoteOutOfRange, Severity::Error, nullptr},
    {Code::InvalidXmEffect, Severity::Error, kLeftOut},
    {Code::InvalidXmVolCol, Severity::Error, kLeftOut},
    {Code::UnsupportedNoteProps, Severity::Warning, "left out of the .xm: the notes play without them"},
    {Code::OffGridNotes, Severity::Warning, nullptr},
    {Code::MixerEffects, Severity::Error, kLeftOut},
    {Code::MixerRouting, Severity::Warning, kLeftOut},
    {Code::MixerStripEq, Severity::Warning, kLeftOut},
    {Code::AutomationClips, Severity::Error, kLeftOut},
    {Code::SongLfos, Severity::Error, kLeftOut},
    {Code::ModLinks, Severity::Warning, kLeftOut},
    {Code::TempoRange, Severity::Warning, nullptr},
    {Code::SwingGroove, Severity::Warning, kLeftOut},
    {Code::ChordTrack, Severity::Warning, kLeftOut},
    {Code::NoteFx, Severity::Error, kLeftOut},
    {Code::LayerChannel, Severity::Warning, kLeftOut},
    {Code::ChannelEcho, Severity::Warning, kLeftOut},
    {Code::ChannelPitch, Severity::Warning, nullptr},
    {Code::PlaylistTiming, Severity::Warning, nullptr},
};
static_assert(sizeof kRules / sizeof kRules[0] == static_cast<size_t>(Code::Count), "one rule per code");
constexpr bool rulesInOrder() {
  for (size_t i = 0; i < sizeof kRules / sizeof kRules[0]; ++i)
    if (static_cast<size_t>(kRules[i].code) != i) return false;
  return true;
}
static_assert(rulesInOrder(), "kRules is indexed by Code");

bool importedNote(const Note& n) { return n.tracker.size() >= 4 && (n.tracker[1] & tracker::kHasState); }

void addIssue(ValidationReport& rep, Issue iss) {
  iss.severity = rule(iss.code).severity;
  if (iss.severity == Severity::Error) ++rep.errors;
  else ++rep.warnings;
  rep.issues.push_back(std::move(iss));
}

// Ensures a Gridline note sounding across `row` carries a tracker stream covering its rows so FT2
// volume-column / effect cells can be authored and played back directly.
int ensureAuthoredStream(std::vector<Note>& notes, const trk::Track& t, const trk::Grid& g, int row, int column, int lane, int* outK) {
  int k = -1;
  const int existing = trk::moduleNoteAt(notes, t, g, row, column, &k);
  if (existing >= 0) {
    if (outK) *outK = k;
    return existing;
  }
  if (g.rowTicks <= 0 || row < 0 || row >= g.rows) return -1;
  const Tick tick = g.tickOf(row);
  // Find note starting at `row` or sounding across `row` in `column`.
  int idx = -1;
  for (size_t i = 0; i < notes.size() && i < t.col.size(); ++i) {
    if (t.col[i] != column) continue;
    const Note& n = notes[i];
    if (n.start <= tick && n.start + n.length > tick) {
      idx = static_cast<int>(i);
      break;
    }
  }
  if (idx < 0) return -1;
  Note& n = notes[static_cast<size_t>(idx)];
  const int startRow = static_cast<int>(n.start / g.rowTicks);
  const int rowCount = std::clamp(static_cast<int>((n.length + g.rowTicks - 1) / g.rowTicks), 1, kMaxRows);
  const int rel = row - startRow;
  if (rel < 0 || rel >= rowCount) return -1;
  tracker::StreamHeader h;
  h.flags = 0;  // authored stream: no pre-baked channel State
  h.lane = static_cast<uint8_t>(std::clamp(lane, 0, kMaxChannels - 1));
  h.startTick = 0;
  tracker::StreamWriter w(h);
  tracker::StreamRow r0;
  r0.cell.note = static_cast<uint8_t>(std::clamp(n.pitch - tracker::kPitchOffset, 1, 96));
  r0.cell.instr = 1;
  if (n.velocity != 100) {
    const int v = std::clamp(static_cast<int>(std::lround(n.velocity * 64.0 / 100.0)), 0, 64);
    r0.cell.vol = static_cast<uint8_t>(0x10 + v);
  }
  if (n.pan != 0) {
    r0.cell.efx = 0x08;
    r0.cell.param = static_cast<uint8_t>(std::clamp((n.pan + 64) * 2, 0, 255));
  }
  r0.speed = 6;
  r0.passes = 1;
  w.row(r0);
  for (int r = 1; r < rowCount; ++r) {
    tracker::StreamRow empty;
    empty.speed = 6;
    empty.passes = 1;
    w.row(empty);
  }
  n.tracker = w.finish();
  if (outK) *outK = rel;
  return idx;
}

}  // namespace

const Rule& rule(Code c) {
  const size_t i = static_cast<size_t>(c);
  return kRules[i < static_cast<size_t>(Code::Count) ? i : 0];
}

ChannelColumns channelColumns(const Song& song, const Pattern& p, ObjectId channel) {
  ChannelColumns out;
  const auto nit = p.notes.find(channel);
  const std::vector<Note>* notes = nit == p.notes.end() ? nullptr : &nit->second;
  size_t imported = 0;
  if (notes)
    for (const Note& n : *notes) imported += importedNote(n) ? 1u : 0u;
  bool hasSteps = false;
  if (const auto sit = p.steps.find(channel); sit != p.steps.end())
    for (uint8_t v : sit->second) hasSteps = hasSteps || v > 0;
  out.imported = imported > 0;
  if (notes) out.note.assign(notes->size(), -1);
  if (imported == 0) {
    if ((!notes || notes->empty()) && !hasSteps) return out;
    // As the Tracker lays the channel out: notes and steps share its columns.
    const trk::Grid g = trk::gridOf(song, p);
    const trk::Track t = trk::buildTrack(song, p, channel, g);
    for (size_t i = 0; i < out.note.size() && i < t.col.size(); ++i) out.note[i] = t.col[i];
    for (int r = 0; r < t.rows; ++r)
      for (int c = 0; c < t.columns; ++c) {
        const trk::Cell& ce = t.at(r, c);
        if (ce.kind == trk::Cell::Step) out.steps.push_back({ce.step, c});
      }
    out.count = std::max(t.voices, hasSteps ? 1 : 0);
    return out;
  }
  // Imported voices keep their own channels; the channel's drawn notes get columns of their own.
  std::vector<Note> drawn;
  std::vector<size_t> at;
  for (size_t i = 0; i < notes->size(); ++i)
    if (!importedNote((*notes)[i])) drawn.push_back((*notes)[i]), at.push_back(i);
  int cols = 0;
  if (!drawn.empty()) {
    const std::vector<int> c = trk::assignColumns(drawn, &cols);
    for (size_t k = 0; k < at.size(); ++k) out.note[at[k]] = c[k];
  }
  if (hasSteps) {
    const auto& st = p.steps.find(channel)->second;
    for (size_t i = 0; i < st.size(); ++i)
      if (st[i] > 0) out.steps.push_back({static_cast<int>(i), cols});
    ++cols;
  }
  out.count = cols;
  return out;
}

LaneLayout laneLayout(const Song& song) {
  LaneLayout L;
  for (const Pattern& p : song.patterns)
    for (const auto& [ch, ns] : p.notes)
      for (const Note& n : ns)
        if (importedNote(n)) L.importedLanes = std::max(L.importedLanes, static_cast<int>(n.tracker[2]) + 1);
  int next = L.importedLanes;
  for (const Channel& ch : song.channels) {
    int span = 0;
    for (const Pattern& p : song.patterns) span = std::max(span, channelColumns(song, p, ch.id).count);
    // Without imported voices every channel is a track of its own, as the Tracker shows it.
    if (span == 0 && L.importedLanes > 0) continue;
    span = std::max(1, span);
    L.base[ch.id] = next;
    L.span[ch.id] = span;
    next += span;
  }
  L.total = next;
  return L;
}

int clampChannelLimit(int channels) {
  if (channels <= kMinChannels) return kMinChannels;
  if (channels >= kMaxChannels) return kMaxChannels;
  if (channels & 1) ++channels;
  return std::clamp(channels, kMinChannels, kMaxChannels);
}

bool hasImportedLanes(const Song& song) {
  for (const Pattern& p : song.patterns) {
    for (const auto& [ch, ns] : p.notes) {
      for (const Note& n : ns) {
        if (n.tracker.size() >= 4 && (n.tracker[1] & tracker::kHasState)) return true;
      }
    }
  }
  return false;
}

int channelLimit(const Song& song) {
  if (song.xmChannels >= kMinChannels && song.xmChannels <= kMaxChannels)
    return clampChannelLimit(song.xmChannels);
  if (hasImportedLanes(song)) {
    return clampChannelLimit(std::max(kDefaultChannels, usedChannels(song)));
  }
  return clampChannelLimit(std::max(kDefaultChannels, static_cast<int>(song.channels.size())));
}

int usedChannels(const Song& song) { return laneLayout(song).total; }

bool isXmInstrumentType(const std::string& pluginType) { return pluginType == tracker::kInstrumentType; }

bool isConvertibleSamplerType(const std::string& pluginType) { return pluginType == "gl.sampler"; }

bool isValidXmEffect(uint8_t efx, uint8_t param) {
  if (efx == 0 && param == 0) return true;
  // Any parameter of 0..F is a legal .xm cell: the player clamps Cxx and Gxx above 40 to 40, reads
  // Dxx's digits as they are, and ignores F00 (modules saved by the classic tracker hold all of these).
  if (efx <= 0x0F) {
    if (efx == 0x0E) {
      const uint8_t sub = param >> 4;
      // FT2 extended effects: E1, E2, E3, E4, E5, E6, E7, E9, EA, EB, EC, ED, EE
      return (sub >= 0x1 && sub <= 0x7) || (sub >= 0x9 && sub <= 0xE);
    }
    return true;
  }
  switch (efx) {
    case 0x10: return true;           // Gxx: global volume
    case 0x11: return true;           // Hxy: global volume slide
    case 0x14: return true;           // Kxx: key off
    case 0x15: return true;           // Lxx: set envelope position
    case 0x19: return true;           // Pxy: panning slide
    case 0x1B: return true;           // Rxy: multi retrig
    case 0x1D: return true;           // Txy: tremor
    case 0x21: {                      // X1x / X2x: extra fine porta up/down
      const uint8_t sub = param >> 4;
      return sub == 1 || sub == 2;
    }
    default: return false;
  }
}

bool isValidXmVolCol(uint8_t vol) {
  if (vol == 0) return true;
  if (vol >= 0x10 && vol <= 0x50) return true;  // set volume 0..64
  if (vol >= 0x60) return true;                 // 0x60..0xFF: slides, vibrato, pan, pan slides, tone porta
  return false;
}

bool parseXmEffectLetter(int ch, uint8_t& efx) {
  const int up = (ch >= 'a' && ch <= 'z') ? (ch - 'a' + 'A') : ch;
  if (up >= '0' && up <= '9') {
    efx = static_cast<uint8_t>(up - '0');
    return true;
  }
  if (up >= 'A' && up <= 'F') {
    efx = static_cast<uint8_t>(10 + (up - 'A'));
    return true;
  }
  switch (up) {
    case 'G': efx = 0x10; return true;
    case 'H': efx = 0x11; return true;
    case 'K': efx = 0x14; return true;
    case 'L': efx = 0x15; return true;
    case 'P': efx = 0x19; return true;
    case 'R': efx = 0x1B; return true;
    case 'T': efx = 0x1D; return true;
    case 'X': efx = 0x21; return true;
    default: return false;
  }
}

std::string effectHelp(uint8_t efx, uint8_t param) {
  char buf[96];
  switch (efx) {
    case 0x00:
      if (param == 0) return "No effect";
      std::snprintf(buf, sizeof buf, "0%02X: Arpeggio (+%d, +%d semitones)", param, param >> 4, param & 0xF);
      return buf;
    case 0x01: std::snprintf(buf, sizeof buf, "1%02X: Portamento up", param); return buf;
    case 0x02: std::snprintf(buf, sizeof buf, "2%02X: Portamento down", param); return buf;
    case 0x03: std::snprintf(buf, sizeof buf, "3%02X: Tone portamento", param); return buf;
    case 0x04: std::snprintf(buf, sizeof buf, "4%02X: Vibrato (speed %X, depth %X)", param, param >> 4, param & 0xF); return buf;
    case 0x05: std::snprintf(buf, sizeof buf, "5%02X: Tone portamento + volume slide", param); return buf;
    case 0x06: std::snprintf(buf, sizeof buf, "6%02X: Vibrato + volume slide", param); return buf;
    case 0x07: std::snprintf(buf, sizeof buf, "7%02X: Tremolo (speed %X, depth %X)", param, param >> 4, param & 0xF); return buf;
    case 0x08: std::snprintf(buf, sizeof buf, "8%02X: Set panning (%02X)", param, param); return buf;
    case 0x09: std::snprintf(buf, sizeof buf, "9%02X: Sample offset (%d samples)", param, static_cast<int>(param) * 256); return buf;
    case 0x0A: std::snprintf(buf, sizeof buf, "A%02X: Volume slide", param); return buf;
    case 0x0B: std::snprintf(buf, sizeof buf, "B%02X: Position jump to order %02X", param, param); return buf;
    case 0x0C: std::snprintf(buf, sizeof buf, "C%02X: Set volume (%d / 64)", param, std::min<int>(param, 64)); return buf;
    case 0x0D: std::snprintf(buf, sizeof buf, "D%02X: Pattern break to row %d", param, (param >> 4) * 10 + (param & 0xF)); return buf;
    case 0x0E: {
      const uint8_t sub = param >> 4, v = param & 0xF;
      switch (sub) {
        case 0x1: std::snprintf(buf, sizeof buf, "E1%X: Fine portamento up", v); return buf;
        case 0x2: std::snprintf(buf, sizeof buf, "E2%X: Fine portamento down", v); return buf;
        case 0x3: std::snprintf(buf, sizeof buf, "E3%X: Glissando control", v); return buf;
        case 0x4: std::snprintf(buf, sizeof buf, "E4%X: Vibrato waveform", v); return buf;
        case 0x5: std::snprintf(buf, sizeof buf, "E5%X: Set finetune", v); return buf;
        case 0x6: std::snprintf(buf, sizeof buf, "E6%X: Pattern loop", v); return buf;
        case 0x7: std::snprintf(buf, sizeof buf, "E7%X: Tremolo waveform", v); return buf;
        case 0x9: std::snprintf(buf, sizeof buf, "E9%X: Retrigger note every %d ticks", v, v); return buf;
        case 0xA: std::snprintf(buf, sizeof buf, "EA%X: Fine volume slide up", v); return buf;
        case 0xB: std::snprintf(buf, sizeof buf, "EB%X: Fine volume slide down", v); return buf;
        case 0xC: std::snprintf(buf, sizeof buf, "EC%X: Note cut at tick %d", v, v); return buf;
        case 0xD: std::snprintf(buf, sizeof buf, "ED%X: Note delay by %d ticks", v, v); return buf;
        case 0xE: std::snprintf(buf, sizeof buf, "EE%X: Pattern delay (%d rows)", v, v); return buf;
        default: std::snprintf(buf, sizeof buf, "E%02X: Unsupported .xm extended effect", param); return buf;
      }
    }
    case 0x0F:
      if (param >= 32) std::snprintf(buf, sizeof buf, "F%02X: Set tempo (%d BPM)", param, param);
      else std::snprintf(buf, sizeof buf, "F%02X: Set speed (%d ticks/row)", param, param);
      return buf;
    case 0x10: std::snprintf(buf, sizeof buf, "G%02X: Set global volume (%d / 64)", param, std::min<int>(param, 64)); return buf;
    case 0x11: std::snprintf(buf, sizeof buf, "H%02X: Global volume slide", param); return buf;
    case 0x14: std::snprintf(buf, sizeof buf, "K%02X: Key off at tick %d", param, param); return buf;
    case 0x15: std::snprintf(buf, sizeof buf, "L%02X: Set envelope position (%d)", param, param); return buf;
    case 0x19: std::snprintf(buf, sizeof buf, "P%02X: Panning slide", param); return buf;
    case 0x1B: std::snprintf(buf, sizeof buf, "R%02X: Multi retrig note", param); return buf;
    case 0x1D: std::snprintf(buf, sizeof buf, "T%02X: Tremor", param); return buf;
    case 0x21: std::snprintf(buf, sizeof buf, "X%02X: Extra fine portamento", param); return buf;
    default: std::snprintf(buf, sizeof buf, "Unsupported .xm effect (%u %02X)", efx, param); return buf;
  }
}

void deriveSongTiming(const Song& song, int& speed, int& bpm, int& rowsPerBeat) {
  rowsPerBeat = 4;
  if (!song.patterns.empty()) {
    const trk::Grid g = trk::gridOf(song, song.patterns.front());
    if (g.rowsPerBeat > 0) rowsPerBeat = g.rowsPerBeat;
  }
  speed = 6;
  // Prefer PTicks from the first gl.tracker instrument if present.
  for (const Channel& c : song.channels) {
    if (c.plugin.type == tracker::kInstrumentType && c.plugin.params.size() > static_cast<size_t>(tracker::PTicks)) {
      speed = std::clamp(static_cast<int>(std::lround(c.plugin.params[tracker::PTicks])), kMinSpeed, kMaxSpeed);
      if (c.plugin.params.size() > static_cast<size_t>(tracker::PRowsPerBeat))
        rowsPerBeat = tracker::rowsPerBeatOf(c.plugin.params[tracker::PRowsPerBeat]);
      break;
    }
  }
  // FT2 row duration = speed * (2.5 / bpm) seconds.
  // Gridline row duration = 60.0 / (song.tempo * rowsPerBeat) seconds.
  // Equating them: bpm = song.tempo * rowsPerBeat * speed / 24.0.
  const double rawBpm = song.tempo * static_cast<double>(rowsPerBeat) * static_cast<double>(speed) / 24.0;
  if (rawBpm >= kMinBpm && rawBpm <= kMaxBpm) {
    bpm = static_cast<int>(std::lround(rawBpm));
    return;
  }
  // Try adjusting speed in 1..31 to keep BPM inside FT2's 32..255 range.
  int bestSpeed = speed;
  int bestBpm = std::clamp(static_cast<int>(std::lround(rawBpm)), kMinBpm, kMaxBpm);
  double bestErr = 1e9;
  for (int cand = kMinSpeed; cand <= kMaxSpeed; ++cand) {
    const double b = song.tempo * static_cast<double>(rowsPerBeat) * static_cast<double>(cand) / 24.0;
    const int bi = std::clamp(static_cast<int>(std::lround(b)), kMinBpm, kMaxBpm);
    const double rowSecTarget = 60.0 / (std::max(1.0, song.tempo) * std::max(1, rowsPerBeat));
    const double rowSecGot = static_cast<double>(cand) * 2.5 / static_cast<double>(bi);
    const double err = std::abs(rowSecGot - rowSecTarget) / rowSecTarget;
    if (err < bestErr - 1e-9 || (std::abs(err - bestErr) < 1e-9 && std::abs(cand - 6) < std::abs(bestSpeed - 6))) {
      bestErr = err;
      bestSpeed = cand;
      bestBpm = bi;
    }
  }
  speed = bestSpeed;
  bpm = bestBpm;
}

void setStrictXm(Document& doc, bool enabled, int channels) {
  const Song& cur = doc.song();
  const int wantCh = enabled ? (channels > 0 ? clampChannelLimit(channels) : channelLimit(cur)) : 0;
  if (cur.strictXm == enabled && cur.xmChannels == wantCh) return;
  doc.editSong(enabled ? "enable Strict .xm mode" : "disable Strict .xm mode", [enabled, wantCh](Song& s) {
    s.strictXm = enabled;
    s.xmChannels = wantCh;
  });
}

void setStrictXmChannels(Document& doc, int channels) {
  const int clamped = clampChannelLimit(channels);
  const Song& cur = doc.song();
  if (cur.xmChannels == clamped && cur.strictXm) return;
  doc.editSong("set Strict .xm channels", [clamped](Song& s) {
    s.xmChannels = clamped;
  });
}

bool canAddChannel(const Song& song, std::string* reason) {
  if (!song.strictXm) return true;
  if (static_cast<int>(song.channels.size()) >= kMaxInstruments) {
    if (reason) *reason = i18n::tr("Strict .xm mode: maximum 128 instruments reached");
    return false;
  }
  if (!hasImportedLanes(song)) {
    const int lim = channelLimit(song);
    if (static_cast<int>(song.channels.size()) >= lim) {
      if (reason) {
        char buf[160];
        if (lim >= kMaxChannels)
          std::snprintf(buf, sizeof buf, "%s", i18n::plural(kMaxChannels, "Strict .xm mode: maximum %d channel reached", "Strict .xm mode: maximum %d channels reached").c_str());
        else
          std::snprintf(buf, sizeof buf, "%s",  // (a channel count against the limit: the limit's form)
                        i18n::pluralf(lim, "Strict .xm mode: channel limit reached (%d / %d ch); raise limit up to 32 or turn off Strict .xm",
                                      "Strict .xm mode: channel limit reached (%d / %d ch); raise limit up to 32 or turn off Strict .xm",
                                      static_cast<int>(song.channels.size()), lim).c_str());
        *reason = buf;
      }
      return false;
    }
  }
  return true;
}

bool canUseInstrument(const Song& song, const std::string& pluginType, std::string* reason) {
  if (!song.strictXm) return true;
  if (isXmInstrumentType(pluginType)) return true;
  if (reason) {
    if (isHostedType(pluginType))
      *reason = i18n::tr("Strict .xm mode: third-party VST/CLAP/AU plugins are not supported in .xm modules");
    else if (isConvertibleSamplerType(pluginType))
      *reason = i18n::tr("Strict .xm mode: use Tracker Sampler for native .xm samples (or turn off Strict .xm)");
    else
      *reason = i18n::tr("Strict .xm mode: only Tracker Sampler instruments are allowed in .xm");
  }
  return false;
}

bool canAddMixerEffect(const Song& song, std::string* reason) {
  if (!song.strictXm) return true;
  if (reason) *reason = i18n::tr("Strict .xm mode: mixer effects are not supported in .xm modules");
  return false;
}

bool canCreateAutomation(const Song& song, std::string* reason) {
  if (!song.strictXm) return true;
  if (reason) *reason = i18n::tr("Strict .xm mode: DAW automation clips are not supported in .xm modules; use pattern effects instead");
  return false;
}

bool canAddOrderEntry(const Song& song, int currentOrderCount, std::string* reason) {
  if (!song.strictXm) return true;
  if (currentOrderCount >= kMaxOrders) {
    if (reason) *reason = i18n::tr("Strict .xm mode: maximum 256 order positions reached");
    return false;
  }
  return true;
}

bool canAddPattern(const Song& song, std::string* reason) {
  if (!song.strictXm) return true;
  if (static_cast<int>(song.patterns.size()) >= kMaxPatterns) {
    if (reason) *reason = i18n::tr("Strict .xm mode: maximum 256 patterns reached");
    return false;
  }
  return true;
}

bool canSetPatternRows(const Song& song, int rows, std::string* reason) {
  if (!song.strictXm) return true;
  if (rows > kMaxRows) {
    if (reason) *reason = i18n::tr("Strict .xm mode: patterns are limited to 256 rows");
    return false;
  }
  return true;
}

bool canUseNotePitch(const Song& song, int midiPitch, std::string* reason) {
  if (!song.strictXm) return true;
  if (midiPitch < kMinMidiPitch || midiPitch > kMaxMidiPitch) {
    if (reason) *reason = i18n::tr("Strict .xm mode: valid .xm note range is C-0 to B-7");
    return false;
  }
  return true;
}

ValidationReport validateSong(const Song& song, int overrideChannelLimit) {
  ValidationReport rep;
  const int lim = overrideChannelLimit > 0 ? clampChannelLimit(overrideChannelLimit)
                                           : (song.strictXm ? channelLimit(song) : kMaxChannels);
  rep.channelLimit = lim;
  rep.usedChannels = usedChannels(song);
  rep.instruments = static_cast<int>(song.channels.size());
  // What the export writes: its patterns and order positions, and where overlapping clips collide.
  const Arrangement arr = arrange(song, kMaxChannels);
  rep.patterns = arr.uniquePatterns;
  rep.orders = arr.positions;

  // 1. Channel count check
  if (rep.usedChannels > lim) {
    Issue iss;
    iss.code = Code::TooManyChannels;
    char buf[160];
    std::snprintf(buf, sizeof buf, "Channel limit exceeded (%d / %d ch)", rep.usedChannels, lim);
    iss.title = buf;
    if (rep.usedChannels <= kMaxChannels) {
      iss.detail = "Song uses more channels/voices than the current Strict .xm channel limit.";
      iss.fix = FixKind::RaiseChannelLimit;
      iss.targetValue = clampChannelLimit(rep.usedChannels);
    } else {
      iss.detail = ".xm supports at most 32 channels. Remove tracks or play fewer notes at once.";
      iss.fix = FixKind::JumpSong;
    }
    addIssue(rep, std::move(iss));
  }

  // 2. Instrument count check
  if (rep.instruments > kMaxInstruments) {
    Issue iss;
    iss.code = Code::TooManyInstruments;
    iss.title = "Too many instruments (" + std::to_string(rep.instruments) + " / 128)";
    iss.detail = ".xm supports at most 128 instruments.";
    iss.fix = FixKind::JumpSong;
    addIssue(rep, std::move(iss));
  }

  // 3. Per-channel / instrument checks
  for (const Channel& ch : song.channels) {
    if (isHostedType(ch.plugin.type)) {
      Issue iss;
      iss.code = Code::HostedPlugin;
      iss.title = "Third-party plugin on \"" + ch.name + "\"";
      iss.detail = "VST/CLAP/AU plugins cannot be stored natively in .xm. Replace with Tracker Sampler or bounce during export.";
      iss.fix = FixKind::JumpChannel;
      iss.channelId = ch.id;
      addIssue(rep, std::move(iss));
    } else if (isConvertibleSamplerType(ch.plugin.type)) {
      Issue iss;
      iss.code = Code::SamplerConvertible;
      iss.title = "Sampler channel \"" + ch.name + "\"";
      iss.detail = "Plain Sampler can be converted to Tracker Sampler (or auto-converted on .xm export).";
      iss.fix = FixKind::ConvertSampler;
      iss.channelId = ch.id;
      addIssue(rep, std::move(iss));
    } else if (!isXmInstrumentType(ch.plugin.type)) {
      const PluginInfo* pi = findPlugin(ch.plugin.type);
      Issue iss;
      iss.code = Code::UnsupportedPlugin;
      iss.title = "Non-XM instrument \"" + ch.name + "\" (" + (pi ? pi->name : ch.plugin.type) + ")";
      iss.detail = "Only Tracker Sampler instruments export natively to .xm. Replace or enable bounce on export.";
      iss.fix = FixKind::JumpChannel;
      iss.channelId = ch.id;
      addIssue(rep, std::move(iss));
    } else {
      // gl.tracker checks
      const int declaredSamples = countDeclaredSamplesInData(ch.plugin.data);
      if (declaredSamples > kMaxSamplesPerInstrument) {
        Issue iss;
        iss.code = Code::TooManySamples;
        iss.title = "Too many samples on \"" + ch.name + "\" (" + std::to_string(declaredSamples) + " / 16)";
        iss.detail = ".xm instruments hold at most 16 samples.";
        iss.fix = FixKind::JumpChannel;
        iss.channelId = ch.id;
        addIssue(rep, std::move(iss));
      }
      const int volPts = countEnvPointsInData(ch.plugin.data, 'v');
      const int panPts = countEnvPointsInData(ch.plugin.data, 'p');
      if (volPts > kMaxEnvPoints || panPts > kMaxEnvPoints) {
        Issue iss;
        iss.code = Code::EnvelopePoints;
        iss.title = "Envelope exceeds 12 points on \"" + ch.name + "\"";
        iss.detail = ".xm volume and panning envelopes support at most 12 points.";
        iss.fix = FixKind::JumpChannel;
        iss.channelId = ch.id;
        addIssue(rep, std::move(iss));
      }
      const packs::trackerpack::Edit ed = packs::trackerpack::readEdit(ch.plugin.data, soundParamOf(ch.plugin));
      bool anyRev = false;
      for (const auto& sd : ed.text.def.samples) anyRev = anyRev || (sd.present() && sd.reverse);
      if (anyRev) {
        Issue iss;
        iss.code = Code::SampleReverse;
        iss.title = "Reversed sample flag on \"" + ch.name + "\"";
        iss.detail = ".xm has no reverse flag; the sample audio will be baked reversed on .xm export.";
        iss.fix = FixKind::JumpChannel;
        iss.channelId = ch.id;
        addIssue(rep, std::move(iss));
      }
    }
    if (!ch.noteFx.empty()) {
      Issue iss;
      iss.code = Code::NoteFx;
      iss.title = "Note effects on \"" + ch.name + "\"";
      iss.detail = "Channel note effects are not part of the .xm format.";
      iss.fix = FixKind::JumpChannel;
      iss.channelId = ch.id;
      addIssue(rep, std::move(iss));
    }
    if (ch.isLayer()) {
      Issue iss;
      iss.code = Code::LayerChannel;
      iss.title = "Layer channel \"" + ch.name + "\"";
      iss.detail = "Layer child routing is not supported in .xm modules.";
      iss.fix = FixKind::JumpChannel;
      iss.channelId = ch.id;
      addIssue(rep, std::move(iss));
    }
    const double semis = ch.transpose + (ch.pitchCents + static_cast<double>(ch.fine)) / 100.0 + song.masterPitch;
    if (std::fabs(semis - std::round(semis)) > 0.005) {
      Issue iss;
      iss.code = Code::ChannelPitch;
      iss.title = "Channel pitch between semitones on \"" + ch.name + "\"";
      iss.detail = "The .xm moves the notes by whole semitones; the cents are left out.";
      iss.fix = FixKind::JumpChannel;
      iss.channelId = ch.id;
      addIssue(rep, std::move(iss));
    }
    if (ch.echo.active()) {
      Issue iss;
      iss.code = Code::ChannelEcho;
      iss.title = "Channel echo on \"" + ch.name + "\"";
      iss.detail = "Channel echo/delay is not supported natively in .xm.";
      iss.fix = FixKind::JumpChannel;
      iss.channelId = ch.id;
      addIssue(rep, std::move(iss));
    }
  }

  // 4. Pattern checks
  if (rep.patterns > kMaxPatterns) {
    Issue iss;
    iss.code = Code::TooManyPatterns;
    iss.title = "Too many patterns (" + std::to_string(rep.patterns) + " / 256)";
    iss.detail = "The playlist needs more than 256 different .xm patterns; the export stops where they run out.";
    iss.fix = FixKind::JumpSong;
    addIssue(rep, std::move(iss));
  }

  for (const Pattern& pat : song.patterns) {
    const trk::Grid g = trk::gridOf(song, pat);
    const int rows = trk::playedRows(song, pat, g);
    if (rows > kMaxRows) {
      Issue iss;
      iss.code = Code::PatternTooLong;
      iss.title = "Pattern \"" + pat.name + "\" exceeds 256 rows (" + std::to_string(rows) + ")";
      iss.detail = ".xm patterns hold at most 256 rows; the export splits it into patterns of 256 rows.";
      iss.fix = FixKind::ClampPatternRows;
      iss.patternId = pat.id;
      iss.targetValue = kMaxRows;
      addIssue(rep, std::move(iss));
    }
    if (!pat.automation.empty()) {
      Issue iss;
      iss.code = Code::AutomationClips;
      iss.title = "Pattern automation in \"" + pat.name + "\"";
      iss.detail = "DAW automation curves are not supported in .xm modules.";
      iss.fix = FixKind::ClearAutomations;
      iss.patternId = pat.id;
      addIssue(rep, std::move(iss));
    }
    int rangeCount = 0, badEfxCount = 0, badVolCount = 0, propCount = 0, offGridCount = 0;
    ObjectId rangeCh = kNoId, badEfxCh = kNoId, badVolCh = kNoId, propCh = kNoId, offGridCh = kNoId;
    int rangeRow = -1, badEfxRow = -1, badVolRow = -1, propRow = -1, offGridRow = -1;
    std::string badEfxSample;
    for (const auto& [chId, ns] : pat.notes) {
      for (const Note& n : ns) {
        const int r = g.rowTicks > 0 ? static_cast<int>(n.start / g.rowTicks) : 0;
        if (n.pitch < kMinMidiPitch || n.pitch > kMaxMidiPitch) {
          ++rangeCount;
          if (rangeRow < 0) rangeCh = chId, rangeRow = r;
        }
        if (!n.tracker.empty()) {
          tracker::StreamHeader h;
          tracker::StreamReader rd;
          if (rd.open(n.tracker.data(), n.tracker.size(), h)) {
            int k = 0;
            for (int guard = 0; guard < kMaxRows && !rd.done(); ++guard, ++k) {
              const tracker::StreamRow sr = rd.next();
              if (rd.done()) break;
              const tracker::Cell& c = sr.cell;
              if (c.note > tracker::kNoteOff) {
                ++rangeCount;
                if (rangeRow < 0) rangeCh = chId, rangeRow = r + k;
              }
              if (c.vol != 0 && !isValidXmVolCol(c.vol)) {
                ++badVolCount;
                if (badVolRow < 0) badVolCh = chId, badVolRow = r + k;
              }
              if ((c.efx != 0 || c.param != 0) && !isValidXmEffect(c.efx, c.param)) {
                ++badEfxCount;
                if (badEfxRow < 0) {
                  badEfxCh = chId;
                  badEfxRow = r + k;
                  badEfxSample = trk::moduleEffectText(c.efx, c.param);
                }
              }
            }
          }
        } else {
          if (n.slide || n.porta || n.program >= 0 || n.fine != 0 || n.modX != kNoteModCentre || n.modY != kNoteModCentre ||
              n.release != kNoteReleaseDefault || !n.bend.empty() || n.vib.active()) {
            ++propCount;
            if (propRow < 0) propCh = chId, propRow = r;
          }
          if (g.rowTicks > 0 && (n.start % g.rowTicks != 0 || std::fabs(n.frac) > 1e-4f)) {
            ++offGridCount;
            if (offGridRow < 0) offGridCh = chId, offGridRow = r;
          }
        }
      }
    }
    if (rangeCount > 0) {
      Issue iss;
      iss.code = Code::NoteOutOfRange;
      iss.title = i18n::plural(rangeCount, "%d note outside C-0..B-7 in \"%s\"", "%d notes outside C-0..B-7 in \"%s\"", pat.name);
      iss.detail = ".xm notes must stay in C-0..B-7 (MIDI 12..107).";
      iss.fix = FixKind::JumpPatternRow;
      iss.patternId = pat.id;
      iss.channelId = rangeCh;
      iss.row = rangeRow;
      addIssue(rep, std::move(iss));
    }
    if (badEfxCount > 0) {
      Issue iss;
      iss.code = Code::InvalidXmEffect;
      iss.title = i18n::plural(badEfxCount, "%d non-.xm effect in \"%s\"", "%d non-.xm effects in \"%s\"", pat.name) +
                  (badEfxSample.empty() ? "" : " (e.g. " + badEfxSample + ")");
      iss.detail = "Valid .xm effects are 0..F and G/H/K/L/P/R/T/X.";
      iss.fix = FixKind::JumpPatternRow;
      iss.patternId = pat.id;
      iss.channelId = badEfxCh;
      iss.row = badEfxRow;
      addIssue(rep, std::move(iss));
    }
    if (badVolCount > 0) {
      Issue iss;
      iss.code = Code::InvalidXmVolCol;
      iss.title = i18n::plural(badVolCount, "%d invalid volume-column value in \"%s\"", "%d invalid volume-column values in \"%s\"", pat.name);
      iss.detail = ".xm volume column accepts 0x10..0x50 (volume 0..64) and 0x60..0xFF (column effects).";
      iss.fix = FixKind::JumpPatternRow;
      iss.patternId = pat.id;
      iss.channelId = badVolCh;
      iss.row = badVolRow;
      addIssue(rep, std::move(iss));
    }
    if (propCount > 0) {
      Issue iss;
      iss.code = Code::UnsupportedNoteProps;
      iss.title = i18n::plural(propCount, "%d note uses DAW-only properties in \"%s\"", "%d notes use DAW-only properties in \"%s\"", pat.name);
      iss.detail = "Note slide/modX/modY/fine/bend/vibrato are not in .xm; use .xm effects (1/2/3/4/E5) instead.";
      iss.fix = FixKind::JumpPatternRow;
      iss.patternId = pat.id;
      iss.channelId = propCh;
      iss.row = propRow;
      addIssue(rep, std::move(iss));
    }
    if (offGridCount > 0) {
      Issue iss;
      iss.code = Code::OffGridNotes;
      iss.title = i18n::plural(offGridCount, "%d off-grid note in \"%s\"", "%d off-grid notes in \"%s\"", pat.name);
      iss.detail = "The .xm starts them on their row with a note delay (EDx), as close as the row's ticks allow.";
      iss.fix = FixKind::JumpPatternRow;
      iss.patternId = pat.id;
      iss.channelId = offGridCh;
      iss.row = offGridRow;
      addIssue(rep, std::move(iss));
    }
  }

  // 5. Order list & clips
  if (rep.orders > kMaxOrders) {
    Issue iss;
    iss.code = Code::TooManyOrders;
    iss.title = "Order list exceeds 256 positions (" + std::to_string(rep.orders) + ")";
    iss.detail = ".xm song order table holds at most 256 entries; the export stops there.";
    iss.fix = FixKind::JumpSong;
    addIssue(rep, std::move(iss));
  }
  if (arr.layerConflicts > 0) {
    Issue iss;
    iss.code = Code::LayeredOrder;
    iss.title = i18n::plural(static_cast<long>(arr.layerConflicts), "%d cell collides in overlapping playlist clips", "%d cells collide in overlapping playlist clips");
    iss.detail = ".xm plays one pattern per order position, so overlapping clips are merged into one pattern; where two "
                 "fill the same channel on the same row, the top track's cell is kept.";
    iss.fix = FixKind::JumpSong;
    addIssue(rep, std::move(iss));
  }
  if (arr.timingSlices > 0) {
    Issue iss;
    iss.code = Code::PlaylistTiming;
    iss.title = i18n::plural(static_cast<long>(arr.timingSlices), "%d clip or gap ends between pattern rows", "%d clips or gaps end between pattern rows");
    iss.detail = "The .xm rounds them to whole rows, which moves what follows slightly.";
    iss.fix = FixKind::JumpSong;
    addIssue(rep, std::move(iss));
  }
  int audioClips = 0;
  for (const Clip& c : song.playlist)
    if (c.kind == ClipKind::Audio) ++audioClips;
  if (audioClips > 0) {
    Issue iss;
    iss.code = Code::AudioClips;
    iss.title = i18n::plural(audioClips, "%d playlist audio clip", "%d playlist audio clips");
    iss.detail = "Audio clips are not part of .xm; load audio as Tracker Sampler samples instead.";
    iss.fix = FixKind::JumpSong;
    addIssue(rep, std::move(iss));
  }

  // 6. Mixer checks
  const ObjectId masterId = song.masterId();
  for (size_t mi = 0; mi < song.mixer.size(); ++mi) {
    const MixerTrack& mt = song.mixer[mi];
    const std::string tname = mixerTrackName(song, mi);
    int fxCount = 0;
    int firstSlot = -1;
    for (int k = 0; k < static_cast<int>(mt.slots.size()); ++k) {
      if (!mt.slots[static_cast<size_t>(k)].plugin.empty()) {
        ++fxCount;
        if (firstSlot < 0) firstSlot = k;
      }
    }
    if (fxCount > 0) {
      Issue iss;
      iss.code = Code::MixerEffects;
      iss.title = i18n::plural(fxCount, "%d mixer effect on %s", "%d mixer effects on %s", tname);
      iss.detail = ".xm has no insert or master effect plugins.";
      iss.fix = FixKind::ClearMixerFx;
      iss.mixerId = mt.id;
      iss.slot = firstSlot;
      addIssue(rep, std::move(iss));
    }
    if (mt.eqActive()) {
      Issue iss;
      iss.code = Code::MixerStripEq;
      iss.title = "Strip EQ active on " + tname;
      iss.detail = "Mixer strip EQ is ignored when exporting to .xm.";
      iss.fix = FixKind::JumpMixer;
      iss.mixerId = mt.id;
      addIssue(rep, std::move(iss));
    }
    bool nonDefaultRouting = false;
    for (const Send& sd : mt.sends) {
      if (sd.sidechain || sd.preFader || sd.stageRoom) nonDefaultRouting = true;
      if (mt.id == masterId || sd.to != masterId) nonDefaultRouting = true;
    }
    if (nonDefaultRouting) {
      Issue iss;
      iss.code = Code::MixerRouting;
      iss.title = "Custom mixer routing on " + tname;
      iss.detail = "Bus sends, sidechains, and pre-fader routing are not represented in .xm.";
      iss.fix = FixKind::JumpMixer;
      iss.mixerId = mt.id;
      addIssue(rep, std::move(iss));
    }
  }

  // 7. Automation, LFOs, ModLinks, Swing, Tempo
  // An imported module's tempo changes go back into the .xm as Fxx on its voices' rows.
  const bool importedVoices = hasImportedLanes(song);
  size_t automations = 0;
  for (const AutomationClip& ac : song.automations)
    if (!(importedVoices && ac.owner == kSongId && ac.index == static_cast<uint32_t>(SongParam::Tempo))) ++automations;
  if (automations > 0) {
    Issue iss;
    iss.code = Code::AutomationClips;
    iss.title = i18n::plural(static_cast<long>(automations), "%d DAW automation clip", "%d DAW automation clips");
    iss.detail = "Automation clips are not supported in .xm modules; use pattern effects instead.";
    iss.fix = FixKind::ClearAutomations;
    addIssue(rep, std::move(iss));
  }
  if (!song.lfos.empty()) {
    Issue iss;
    iss.code = Code::SongLfos;
    iss.title = i18n::plural(static_cast<long>(song.lfos.size()), "%d LFO board source", "%d LFO board sources");
    iss.detail = "LFO board modulation is not supported in .xm modules.";
    iss.fix = FixKind::JumpSong;
    addIssue(rep, std::move(iss));
  }
  if (!song.modLinks.empty()) {
    Issue iss;
    iss.code = Code::ModLinks;
    iss.title = i18n::plural(static_cast<long>(song.modLinks.size()), "%d internal modulation link", "%d internal modulation links");
    iss.detail = "Internal controller links are not exported to .xm.";
    iss.fix = FixKind::JumpSong;
    addIssue(rep, std::move(iss));
  }
  if (song.swing > 1e-4f) {
    Issue iss;
    iss.code = Code::SwingGroove;
    iss.title = "Song swing active (" + std::to_string(static_cast<int>(std::lround(song.swing * 100))) + "%)";
    iss.detail = ".xm has no global swing parameter; use EDx note delay or alternating Fxx speeds.";
    iss.fix = FixKind::ResetSwing;
    addIssue(rep, std::move(iss));
  }
  if (!song.harmony.chords.empty() || !song.harmony.keys.empty()) {  // K-102
    Issue iss;
    iss.code = Code::ChordTrack;
    iss.title = i18n::plural(static_cast<long>(song.harmony.chords.size()), "%d chord and %s", "%d chords and %s",
                             i18n::plural(static_cast<long>(song.harmony.keys.size()), "%d key change", "%d key changes"));
    iss.detail = ".xm has no chord track: the chords and keys stay in the Gridline project and are left out of the .xm.";
    iss.fix = FixKind::JumpSong;
    addIssue(rep, std::move(iss));
  }
  if (song.tempo < kMinBpm || song.tempo > kMaxBpm) {
    Issue iss;
    iss.code = Code::TempoRange;
    char buf[96];
    std::snprintf(buf, sizeof buf, "Tempo %.1f BPM outside .xm 32..255 BPM", song.tempo);
    iss.title = buf;
    iss.detail = ".xm BPM range is 32..255; export will scale speed/BPM to approximate timing.";
    iss.fix = FixKind::JumpSong;
    addIssue(rep, std::move(iss));
  }

  return rep;
}

trk::Result setXmEffect(std::vector<Note>& notes, const trk::Track& t, const trk::Grid& g, int row, int column, int lane, int efx, int param) {
  trk::Result r;
  if (efx >= 0) {
    const uint8_t e = static_cast<uint8_t>(std::clamp(efx, 0, 35));
    const uint8_t p = static_cast<uint8_t>(std::clamp(param, 0, 255));
    if (!isValidXmEffect(e, p)) {
      r.refused = i18n::tr("Strict .xm mode: valid .xm effects are 0..F and G/H/K/L/P/R/T/X");
      return r;
    }
  }
  int k = -1;
  const int idx = ensureAuthoredStream(notes, t, g, row, column, lane, &k);
  if (idx < 0 || k < 0) {
    r.refused = "No note sounding at this row to attach an .xm effect";
    return r;
  }
  Note& n = notes[static_cast<size_t>(idx)];
  const std::vector<tracker::Cell> cells = trk::moduleRows(n, k + 1);
  if (k >= static_cast<int>(cells.size())) {
    r.refused = "Row outside note stream";
    return r;
  }
  tracker::Cell c = cells[static_cast<size_t>(k)];
  const tracker::Cell was = c;
  if (efx < 0) {
    c.efx = 0;
    c.param = 0;
  } else {
    c.efx = static_cast<uint8_t>(efx);
    c.param = static_cast<uint8_t>(std::clamp(param, 0, 255));
  }
  if (c == was && !n.tracker.empty()) return r;
  std::vector<uint8_t> s = n.tracker;
  if (!trk::setStreamCell(s, k, c)) {
    r.refused = "Tracker cell stream is full";
    return r;
  }
  n.tracker = std::move(s);
  r.changed = true;
  return r;
}

trk::Result setXmVolume(std::vector<Note>& notes, const trk::Track& t, const trk::Grid& g, int row, int column, int lane, int volByte) {
  trk::Result r;
  if (volByte >= 0 && !isValidXmVolCol(static_cast<uint8_t>(std::clamp(volByte, 0, 255)))) {
    r.refused = i18n::tr("Strict .xm mode: invalid .xm volume column value");
    return r;
  }
  int k = -1;
  const int idx = ensureAuthoredStream(notes, t, g, row, column, lane, &k);
  if (idx < 0 || k < 0) {
    r.refused = "No note sounding at this row for .xm volume column";
    return r;
  }
  Note& n = notes[static_cast<size_t>(idx)];
  const std::vector<tracker::Cell> cells = trk::moduleRows(n, k + 1);
  if (k >= static_cast<int>(cells.size())) {
    r.refused = "Row outside note stream";
    return r;
  }
  tracker::Cell c = cells[static_cast<size_t>(k)];
  const tracker::Cell was = c;
  c.vol = volByte < 0 ? 0 : static_cast<uint8_t>(std::clamp(volByte, 0, 255));
  if (c == was && !n.tracker.empty()) return r;
  std::vector<uint8_t> s = n.tracker;
  if (!trk::setStreamCell(s, k, c)) {
    r.refused = "Tracker cell stream is full";
    return r;
  }
  n.tracker = std::move(s);
  r.changed = true;
  return r;
}

}  // namespace gl::xm
