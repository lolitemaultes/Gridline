// Gridline — K-504 (GitHub #49): Shuttle follows Kerf (see ShuttleKerf.h).
#include "ShuttleKerf.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include "../core/Document.h"
#include "../core/EffectSlots.h"
#include "../core/PluginInfo.h"
#include "../core/PluginParams.h"
#include "../core/SampleWarp.h"
#include "KerfGrid.h"
#include "KerfMarks.h"
#include "LoopFile.h"
#include "Sample.h"
#include "SampleWarpRender.h"
#include "SlicexEngine.h"
#include "Slicing.h"
#include "../core/ClampSafe.h"

namespace gl::shuttlekerf {

namespace {

float val(const PluginState& s, int i, float dflt) {
  return i >= 0 && static_cast<size_t>(i) < s.params.size() ? s.params[static_cast<size_t>(i)] : dflt;
}
int ival(const PluginState& s, int i, int dflt) { return static_cast<int>(std::lround(val(s, i, static_cast<float>(dflt)))); }
bool bval(const PluginState& s, int i) { return val(s, i, 0) >= 0.5f; }

// A slot name: no separators of the slot text, at most 31 bytes (cut on a character boundary).
std::string slotName(const std::string& kerfName) {
  std::string n = "Kerf: " + (kerfName.empty() ? std::string("Kerf") : kerfName);
  for (char& c : n)
    if (c == '|' || c == '\n' || c == '\r' || c == '@') c = ' ';
  if (n.size() > 31) {
    size_t e = 31;
    while (e > 0 && (static_cast<unsigned char>(n[e]) & 0xC0) == 0x80) --e;  // not inside a UTF-8 sequence
    n.resize(e);
  }
  return n;
}

const MixerTrack* trackOf(const Song& s, ObjectId id) {
  if (id == kNoId) return s.mixer.empty() ? nullptr : &s.mixer.front();  // kNoId: the master
  return s.mixerTrack(id);
}

}  // namespace

namespace {
KerfLoop kerfLoopNow(const PluginState& st, double tempo, int ppq, bool wait);
}  // namespace

// Memoised (interface thread): the editor and the follow service ask every frame; a loop is
// worked out again only when Kerf's state, the tempo, the ppq, the read samples or how the song reads them change.
KerfLoop kerfLoop(const PluginState& st, double tempo, int ppq, bool wait) {
  if (st.type != "gl.slicer") return {};
  std::string key;
  key.reserve(st.data.size() + st.warp.size() + st.params.size() * sizeof(float) + 64);
  char head[96];
  std::snprintf(head, sizeof head, "%.17g|%d|%llu|", tempo, ppq,
                static_cast<unsigned long long>(sampleCache().generation() + kerfgrid::analysisGeneration()));
  key += head;
  key.append(reinterpret_cast<const char*>(st.params.data()), st.params.size() * sizeof(float));
  key += '|' + st.data + '|' + st.warp + sampleCache().foldKey();  // (K-480: a song that folds the file hears another loop)
  static std::map<std::string, KerfLoop> memo;
  if (auto it = memo.find(key); it != memo.end()) return it->second;
  KerfLoop k = kerfLoopNow(st, tempo, ppq, wait);
  if (!k.pending) {
    if (memo.size() >= 32) memo.clear();
    memo[key] = k;
  }
  return k;
}

namespace {
KerfLoop kerfLoopNow(const PluginState& st, double tempo, int ppq, bool wait) {
  using namespace pp;
  KerfLoop out;
  out.ppq = std::max(1, ppq);
  if (st.type != "gl.slicer") return out;
  std::optional<SampleCache::NonBlocking> nb;
  if (!wait) nb.emplace();
  // As Kerf's editor: the region model (loops brought in from project files) plays the file as
  // stored; the classic engine shows (and slices) the warped sample while its warp markers play.
  slicex::Model md;
  const bool regionModel = ival(st, SlEngine, 0) >= 1 && ival(st, SlEngine, 0) < SlEngineProcessed && slicex::modelOf(st.data, md);
  const std::string file = regionModel ? slicex::sampleOf(st.data) : kerfmarks::pathOf(st.data);
  if (file.empty()) return out;
  const SamplePtr loaded = sampleCache().get(file);
  if (!loaded || loaded->frames() == 0) {
    out.pending = !wait;
    return out;
  }
  const SampleWarp sw = sampleWarpOf(st);
  const SamplePtr smp = regionModel || !sw.active() ? loaded : warpedSample(loaded, sw);
  if (!smp || smp->frames() == 0) return out;
  const double frames = static_cast<double>(smp->frames());
  const double rate = smp->sampleRate > 0 ? smp->sampleRate : 44100.0;
  // ---- the region starts (frames of the shown sample)
  std::vector<int64_t> starts;
  const int mode = ival(st, SlMode, 0);
  int beatsPerBar = kerfmarks::kBeatsPerBar;
  if (regionModel) {
    for (const auto& r : md.decks[0].regions) starts.push_back(r.start);
  } else if (mode == SlModeManual) {
    for (int k = 0; k < kMaxSlices; ++k) {
      const float m = val(st, slMarker(k), -1);
      if (m >= 0) starts.push_back(std::llround(static_cast<double>(m) * frames));  // as the voice: the nearest frame
    }
  } else if (mode == SlModeWarp) {
    starts = warpSlices(st, *smp);
  } else if (mode == SlModeGrid) {
    const kerfgrid::ResultPtr g = kerfgrid::resultFor(st, smp, wait);
    if (!g || g->analysing) {
      out.pending = !wait;
      if (!g) return out;
    }
    starts = g->cuts;
    beatsPerBar = std::max(1, g->timeGrid().beatsPerBar);
  } else {
    starts = computeSlices(*smp, mode, val(st, SlSensitivity, 0.5f), val(st, SlMinGap, 0.06f));
    if (starts.size() > static_cast<size_t>(kMaxSlices)) starts.resize(kMaxSlices);
  }
  // ---- the loop: its beats (Fit tempo: as set; else the power of two between 80 and 160 BPM)
  const bool fit = !regionModel && bval(st, SlFitTempo);
  const double loopFrames = static_cast<double>(loopfile::loopFramesOf(smp->path, static_cast<int64_t>(smp->frames())));
  const double loopBeats = kerfmarks::loopBeats(loopFrames / rate, fit, val(st, SlLoopBeats, 4));
  out.beatsPerBar = beatsPerBar;
  out.bars = gl::clampSafe(static_cast<int>(std::lround(loopBeats / beatsPerBar)), 1,
                        std::max(1, static_cast<int>(kMaxPatternBeats) / beatsPerBar));
  out.lengthTicks = static_cast<Tick>(out.bars) * beatsPerBar * out.ppq;
  // ---- each region's tick in the loop, as "Write the regions to the piano roll" places it
  const double beatsPerFrame = fit ? val(st, SlLoopBeats, 4) / frames : std::max(1.0, tempo) / 60.0 / rate;
  for (int64_t f : starts) {
    const Tick t = static_cast<Tick>(std::llround(static_cast<double>(f) * beatsPerFrame * out.ppq));
    if (t >= 0 && t < out.lengthTicks) out.starts.push_back(t);
  }
  std::sort(out.starts.begin(), out.starts.end());
  out.starts.erase(std::unique(out.starts.begin(), out.starts.end()), out.starts.end());
  // Four points per region: keep within the slot's points.
  const size_t maxRegions = static_cast<size_t>((tg::kMaxPts - 2) / 4);
  if (out.starts.size() > maxRegions) out.starts.resize(maxRegions);
  out.ok = !out.starts.empty();
  return out;
}
}  // namespace

tg::Slot followPattern(const KerfLoop& k, double open, const std::string& name) {
  tg::Slot s;
  s.len = static_cast<float>(static_cast<double>(k.lengthTicks) / k.ppq);
  s.setName(name.c_str());
  s.trig = 0;            // a new pattern starts at once
  s.pos = tg::PosSlot;   // locked to its own length: bar 1 of the song is the loop's start
  s.env.clear();
  open = std::clamp(open, 0.05, 1.0);
  const double ppq = static_cast<double>(k.ppq);
  s.env.add(0, 0.f, 0, menv::Hold);
  for (size_t i = 0; i < k.starts.size(); ++i) {
    const Tick a = k.starts[i], b = i + 1 < k.starts.size() ? k.starts[i + 1] : k.lengthTicks;
    // Closes after `open` of the region (on a whole tick, at least one tick open).
    const Tick c = gl::clampSafe<Tick>(a + static_cast<Tick>(std::llround(static_cast<double>(b - a) * open)), a + 1, b);
    if (a > 0) s.env.add(static_cast<double>(a) / ppq, 0.f, 0, menv::Hold);
    s.env.add(static_cast<double>(a) / ppq, 1.f, 0, menv::Hold);
    s.env.add(static_cast<double>(c) / ppq, 1.f, 0, menv::Hold);
    if (c < k.lengthTicks || i + 1 < k.starts.size()) s.env.add(static_cast<double>(c) / ppq, 0.f, 0, menv::Hold);
  }
  s.env.add(static_cast<double>(s.len), s.env.y[s.env.n - 1], 0, menv::Hold);
  s.prepare();
  return s;
}


ObjectId kerfOf(const PluginState& shuttle) {
  const float v = val(shuttle, pp::TgKerfChannel, 0);
  return v >= 1 ? static_cast<ObjectId>(std::lround(v)) : kNoId;
}

bool applyFollow(const PluginState& shuttle, const KerfLoop& k, const std::string& kerfName, PluginState& out, bool select) {
  out = shuttle;
  if (k.ok) {
    const tg::Slot pat = followPattern(k, val(shuttle, pp::TgKerfOpen, 0.5f), slotName(kerfName));
    out.data = tg::replaceSlot(shuttle.data, 'V', kFollowSlot - 1, pat);
  }
  if (select && static_cast<size_t>(pp::TgVolSlot) < out.params.size()) out.params[pp::TgVolSlot] = static_cast<float>(kFollowSlot);
  return !(out == shuttle);
}

RefreshResult refreshAll(Document& d, bool wait) {
  RefreshResult r;
  const Song& s = d.song();
  struct Edit {
    ObjectId track;
    size_t slot;
    PluginState st;
  };
  std::vector<Edit> edits;
  for (const MixerTrack& m : s.mixer)
    for (size_t k = 0; k < m.slots.size(); ++k) {
      const PluginState& st = m.slots[k].plugin;
      if (st.type != "gl.timegate" || !bval(st, pp::TgFollowKerf)) continue;
      const Channel* kc = s.channel(kerfOf(st));
      if (!kc || kc->plugin.type != "gl.slicer") continue;  // no Kerf to follow: the pattern stays
      const KerfLoop kl = kerfLoop(kc->plugin, s.tempo, s.ppq, wait);
      r.pending = r.pending || kl.pending;
      PluginState ns;
      if (kl.ok && applyFollow(st, kl, kc->name, ns, false)) edits.push_back({m.id, k, std::move(ns)});
    }
  for (Edit& e : edits)
    if (d.editMixerTrack(e.track, "Shuttle follows Kerf", [&](MixerTrack& m) {
          if (e.slot < m.slots.size()) m.slots[e.slot].plugin = e.st;
        }))
      ++r.changed;
  return r;
}

int sendToShuttle(Document& d, ObjectId kerf, ObjectId track, int slot, bool wait, std::string* why) {
  auto fail = [&](const char* w) {
    if (why) *why = w;
    return -1;
  };
  const Song& s = d.song();
  const Channel* kc = s.channel(kerf);
  if (!kc || kc->plugin.type != "gl.slicer") return fail("Not a Kerf channel");
  const KerfLoop kl = kerfLoop(kc->plugin, s.tempo, s.ppq, wait);
  if (!kl.ok) return fail(kl.pending ? "The loop is still loading: try again in a moment" : "Nothing to send: the loop has no regions");
  ObjectId tid = track;
  if (slot < 0) {  // a new Shuttle on the Kerf channel's mixer track
    const MixerTrack* m = trackOf(s, kc->mixerTrack);
    if (!m) return fail("The channel's mixer track is missing");
    tid = m->id;
    slot = fxslots::firstFree(*m, true);  // K-525: a full track of ten grows (up to 50)
    if (slot < 0) return fail("The mixer track has no free effect slot");
  } else {
    const MixerTrack* m = s.mixerTrack(tid);
    if (!m || slot >= static_cast<int>(m->slots.size()) || m->slots[static_cast<size_t>(slot)].plugin.type != "gl.timegate")
      return fail("That Shuttle is gone");
  }
  const MixerTrack* m = s.mixerTrack(tid);
  PluginState base = static_cast<size_t>(slot) < m->slots.size() ? m->slots[static_cast<size_t>(slot)].plugin : PluginState{};  // (a grown slot is new)
  if (base.type != "gl.timegate") base = defaultPluginState("gl.timegate");
  normalizePluginState(base);
  base.params[pp::TgFollowKerf] = 1;
  base.params[pp::TgKerfChannel] = static_cast<float>(kerf);
  PluginState ns;
  applyFollow(base, kl, kc->name, ns, true);
  const bool ok = d.editMixerTrack(tid, "Send to Shuttle", [&](MixerTrack& mt) {
    if (!fxslots::reach(mt, slot)) return;
    EffectSlot& es = mt.slots[static_cast<size_t>(slot)];
    es.plugin = ns;
    es.enabled = true;
  });
  if (!ok && !(static_cast<size_t>(slot) < m->slots.size() && m->slots[static_cast<size_t>(slot)].plugin == ns)) return fail("Nothing changed");
  return slot;
}

std::vector<ShuttleRef> shuttles(const Song& s) {
  std::vector<ShuttleRef> out;
  for (size_t i = 0; i < s.mixer.size(); ++i) {
    const MixerTrack& m = s.mixer[i];
    for (size_t k = 0; k < m.slots.size(); ++k)
      if (m.slots[k].plugin.type == "gl.timegate") {
        ShuttleRef r;
        r.track = m.id;
        r.slot = static_cast<int>(k);
        r.label = mixerTrackName(s, i) + ", slot " + std::to_string(k + 1);
        out.push_back(r);
      }
  }
  return out;
}

}  // namespace gl::shuttlekerf
