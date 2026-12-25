// Gridline — "seltmann" pack, K-505: a Kerf loop sent to Seltmann. Kerf's regions become
// Seltmann's regions (the same starts and ends in the file), Kerf's tempo (and its detected
// beats, or its warp markers) becomes Seltmann's beat grid, and the sequence plays every region
// once, in order, at its own length: the loop as Kerf plays it, ready to be rearranged.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include "../../core/Document.h"
#include "../../core/SampleWarp.h"
#include "seltmann.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::seltmann {

namespace {

constexpr int64_t kMinRegionFrames = 16;

// A frame of what Kerf shows (warped when its warp markers play) as a frame of the file.
double toFile(const KerfLoop& k, double rate, double shown) {
  if (k.warp.size() < 2 || rate <= 0) return shown;
  return sampleWarpSourceAt(k.warp, shown / rate) * rate;
}

// The step unit that every region's length fills with whole steps (within 1/50 beat), the largest
// of a beat .. a sixty-fourth note; 0 when none does (the steps then keep their own lengths).
double wholeUnit(const std::vector<double>& lens) {
  for (double u = 1.0; u >= 1.0 / 16 - 1e-9; u *= 0.5) {
    bool ok = true;
    for (double l : lens) {
      const double n = std::round(l / u);
      if (n < 1 || std::fabs(l - n * u) > 0.02) {
        ok = false;
        break;
      }
    }
    if (ok) return u;
  }
  return 0;
}

}  // namespace

bool modelFromKerf(const Sample& src, const KerfLoop& k, Model& out) {
  const double rate = src.sampleRate;
  const int64_t frames = static_cast<int64_t>(src.frames());
  if (k.cuts.empty() || frames <= 0 || rate <= 0) return false;
  const double shownEnd = k.warp.size() >= 2 ? sampleWarpLength(k.warp, static_cast<double>(frames) / rate) * rate : static_cast<double>(frames);
  const double end = k.end > 0 ? std::min(static_cast<double>(k.end), shownEnd) : shownEnd;

  Model m;
  m.srcFrames = frames;
  m.srcRate = rate;
  // ---- the beat grid, in the file's frames
  Analysis& g = m.grid;
  g.sampleRate = rate;
  g.frames = frames;
  g.beatsPerBar = std::clamp(k.beatsPerBar, 1, 16);
  if (k.beats && !k.beats->beats.empty()) {
    g.beatsPerBar = std::clamp(k.beats->beatsPerBar, 1, 16);
    g.compound = k.beats->compound;
    g.bar1 = k.beats->bar1;
    g.key = k.beats->key;
    g.minor = k.beats->minor;
    for (double b : k.beats->beats) g.beats.push_back(toFile(k, rate, b));
  } else {
    const double bpm = k.bpm > 1 ? k.bpm : 120.0;
    const double fpb = 60.0 * rate / bpm;
    for (double f = 0; f < shownEnd; f += fpb) g.beats.push_back(toFile(k, rate, f));
    if (g.beats.empty()) g.beats.push_back(0);
    g.bar1 = 0;
  }
  // the file's mean tempo along the grid (warp markers make the file's beats uneven)
  if (g.beats.size() >= 2) g.bpm = 60.0 * rate * static_cast<double>(g.beats.size() - 1) / std::max(1.0, g.beats.back() - g.beats.front());
  else g.bpm = k.bpm > 1 ? k.bpm : 120.0;
  g.confidence = 1;
  g.meterConfidence = 1;
  g.downbeatConfidence = 1;
  g.kind = KindLoop;
  g.loopFit = true;
  g.sections.push_back({0, static_cast<int>(g.beats.size()), 0});
  m.analysed = true;  // the grid is Kerf's, not a guess: Seltmann keeps it

  // ---- the regions: Kerf's, in order, each up to the next one's start
  std::vector<int64_t> at;
  for (int64_t c : k.cuts) {
    if (static_cast<double>(c) >= end) break;
    const int64_t f = gl::clampSafe<int64_t>(static_cast<int64_t>(std::llround(toFile(k, rate, static_cast<double>(std::max<int64_t>(0, c))))), 0, frames - 1);
    if (!at.empty() && f < at.back() + kMinRegionFrames) continue;  // a region too short to play joins the one before
    at.push_back(f);
    if (static_cast<int>(at.size()) >= kMaxSlices) break;
  }
  if (at.empty()) return false;
  const int64_t last = gl::clampSafe<int64_t>(static_cast<int64_t>(std::llround(toFile(k, rate, end))), at.back() + 1, frames);
  m.regionStart = at.front();
  m.regionEnd = last;
  m.chop = Chop{};
  m.chop.mode = ChopManual;
  for (size_t i = 0; i < at.size(); ++i) {
    Slice s;
    s.start = at[i];
    s.end = i + 1 < at.size() ? at[i + 1] : last;
    // the region's own settings, as Kerf plays them
    const size_t ki = i;
    if (ki < k.pitch.size()) s.pitch = std::clamp(k.pitch[ki], -kSlicePitchRange, kSlicePitchRange);
    if (ki < k.gain.size()) s.gain = k.gain[ki];
    if (ki < k.reverse.size()) s.reverse = k.reverse[ki];
    m.slices.push_back(s);
  }

  // ---- the sequence: every region once, in order, as long as the region
  Pattern& p = m.pattern;
  p.name = kEditedName;
  p.slots.assign(kSlotCount, -1);
  for (int s = 0; s < kSlotCount && s < static_cast<int>(m.slices.size()); ++s) p.slots[static_cast<size_t>(s)] = s;
  std::vector<double> lens;
  for (const Slice& s : m.slices) lens.push_back(beatAt(g, static_cast<double>(s.end)) - beatAt(g, static_cast<double>(s.start)));
  const double u = wholeUnit(lens);
  p.unitBeats = u > 0 ? u : 0.25;
  p.steps.clear();
  for (size_t i = 0; i < m.slices.size() && static_cast<int>(i) < kMaxSteps; ++i) {
    Step st;
    st.slot = false;
    st.src = static_cast<int>(i);
    if (u > 0) st.ties = std::max(1, static_cast<int>(std::lround(lens[i] / u))) - 1;
    else st.beats = std::clamp(std::round(lens[i] * 1e6) / 1e6, kMinStepBeats, kMaxStepBeats);
    p.steps.push_back(st);
  }
  m.preset.clear();
  out = std::move(m);
  return true;
}

ObjectId sendKerfLoop(Document& d, ObjectId kerf, ObjectId target, const std::string& path, const Model& m) {
  const Song& s = d.song();
  const Channel* kc = s.channel(kerf);
  if (!kc || path.empty() || m.slices.empty()) return kNoId;
  if (target != kNoId) {
    const Channel* tc = s.channel(target);
    if (!tc || tc->plugin.type != kType || target == kerf) return kNoId;
  }
  const ObjectId mixer = kc->mixerTrack;
  const std::string data = formatData(path, m);
  d.beginGroup("Send to Seltmann");
  ObjectId id = target;
  if (id == kNoId) {
    const int index = s.channelIndex(kerf);
    std::string name = std::filesystem::u8path(path).stem().u8string();
    if (name.empty()) name = "Seltmann";
    id = d.addChannel(name, kType, index >= 0 ? index + 1 : -1);
    d.editChannel(id, "", [&](Channel& c) {
      c.plugin.data = data;
      c.mixerTrack = mixer;
    });
  } else {
    d.editChannel(id, "", [&](Channel& c) { c.plugin.data = data; });
  }
  d.endGroup();
  return id;
}

}  // namespace gl::packs::seltmann
