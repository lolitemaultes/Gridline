// Gridline — K-259 (GitHub #58): interactive Sample-to-MIDI preview dialog. See SampleToMidiUi.h.
#include "SampleToMidiUi.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/I18n.h"
#include "../core/NoteTools.h"
#include "../core/ThreadName.h"
#include "../engine/AudioToMidi.h"
#include "../packs/edison/edison.h"
#include "../packs/edison/edison_specimage.h"
#include "App.h"
#include "DialogLayout.h"
#include "Theme.h"
#include "Widgets.h"
#include "../core/ClampSafe.h"

namespace gl::s2mui {

namespace ed = gl::packs::edison;

namespace {

constexpr float kDlgW = 640.0f;
constexpr float kPreviewH = 228.0f;
constexpr float kTopRulerH = 18.0f;
constexpr float kRulerW = 44.0f;
constexpr const char* kKeyNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

bool isBlackKey(int pitch) {
  const int n = ((pitch % 12) + 12) % 12;
  return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
}

// Theme-aware Loupe perceptual OkLab spectrogram ramps (floor fades smoothly so subtle
// musical grid lines breathe cleanly beneath the glowing frequency traces).
const ed::SpecRamp& s2mSpecRamp(bool dark) {
  static const ed::SpecRamp kDark = [] {
    const std::pair<double, uint32_t> stops[] = {
        {0.00, 0x1C2124}, {0.16, 0x1D3237}, {0.36, 0x1E5A4B}, {0.55, 0x3E9466},
        {0.71, 0x79C48C}, {0.85, 0xE8C46A}, {0.95, 0xFBE6B4}, {1.00, 0xFFFFFF},
    };
    return ed::makeSpecRamp(stops, std::size(stops), 0.28);
  }();
  static const ed::SpecRamp kLight = [] {
    const std::pair<double, uint32_t> stops[] = {
        {0.00, 0xE6EDEA}, {0.16, 0xD3E3DD}, {0.36, 0x9CCAB6}, {0.55, 0x4E9E7C},
        {0.71, 0x2A6E57}, {0.85, 0x8A4A14}, {0.95, 0x4A2008}, {1.00, 0x1A0A04},
    };
    return ed::makeSpecRamp(stops, std::size(stops), 0.28);
  }();
  return dark ? kDark : kLight;
}

ed::AudioPtr buildSpecAudio(const a2m::AudioInput& in) {
  auto au = std::make_shared<ed::Audio>();
  au->rate = in.sampleRate > 0.0 ? in.sampleRate : 44100.0;
  au->channels = 1;
  au->L.resize(in.mono.size());
  float peak = 0.0f;
  for (size_t i = 0; i < in.mono.size(); ++i) {
    const float v = std::isfinite(in.mono[i]) ? in.mono[i] : 0.0f;
    au->L[i] = v;
    peak = std::max(peak, std::fabs(v));
  }
  // Gently level-calibrate for display so quiet acoustic takes read as crisply as hot synths.
  if (peak > 1e-4f) {
    const float sc = 0.86f / peak;
    for (float& v : au->L) v *= sc;
  }
  return au;
}

struct DialogState {
  bool open = false;
  bool focus = false;
  ObjectId clipId = kNoId;
  ObjectId channelId = kNoId;

  // Source audio extracted on open (immutable while open; shared with worker threads).
  std::shared_ptr<const a2m::AudioInput> input;
  SamplePtr sourcePreviewSample;
  ed::AudioPtr specAudio;
  ed::SpecLayer specLayer;
  uint64_t specSerial = 0;
  std::string loadError;

  // Live detection parameters (persisted across dialog re-opens during session).
  a2m::Options opts;
  a2m::TargetChannel targetChannel = a2m::TargetChannel::NewInstrument;
  ObjectId existingChannel = kNoId;
  a2m::TargetPattern targetPattern = a2m::TargetPattern::CurrentPattern;
  bool openPianoRoll = true;

  // Background analysis job state.
  std::shared_ptr<std::atomic<bool>> cancelFlag;
  std::future<a2m::AnalysisResult> job;
  std::chrono::steady_clock::time_point jobStarted;
  bool dirty = false;
  bool analyzing = false;
  bool hasResult = false;
  a2m::AnalysisResult result;

  // Audition state (either synthesized MIDI preview or source audio preview).
  SamplePtr midiPreviewSample;
  int auditionKind = 0;  // 0 = none, 1 = MIDI, 2 = source
  double auditionStart = 0.0;
  double auditionDuration = 0.0;

  // Dev inspection state.
  std::string devLast;

  // K-432: never block static teardown waiting on an uncancelled background future.
  ~DialogState() {
    if (cancelFlag) cancelFlag->store(true, std::memory_order_relaxed);
    if (specLayer.cancel) specLayer.cancel->store(true, std::memory_order_relaxed);
  }
};

DialogState g;

void stopAudition(App& a) {
  if (g.auditionKind == 1) a.engine.stopPreviewOf(g.midiPreviewSample.get());
  else if (g.auditionKind == 2) a.engine.stopPreviewOf(g.sourcePreviewSample.get());
  g.auditionKind = 0;
}

void cancelJob() {
  if (g.cancelFlag) g.cancelFlag->store(true, std::memory_order_relaxed);
}

void cancelSpecJob() {
  if (g.specLayer.cancel) g.specLayer.cancel->store(true, std::memory_order_relaxed);
}

void closeDialog(App& a) {
  stopAudition(a);
  cancelJob();
  cancelSpecJob();
  g.open = false;
}

SamplePtr buildSourcePreview(const a2m::AudioInput& in) {
  auto smp = std::make_shared<Sample>();
  smp->sampleRate = in.sampleRate > 0.0 ? in.sampleRate : 44100.0;
  smp->left = in.mono;
  smp->setMono();
  return smp;
}

void launchAnalysis(const App& a) {
  if (!g.input || g.input->mono.empty()) return;
  cancelJob();
  if (g.job.valid() && g.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    (void)g.job.get();
  }
  g.opts.bpm = std::clamp(a.doc.song().tempo, 20.0, 400.0);
  g.opts.ppq = std::max(1, a.doc.song().ppq);
  g.opts.tempoScale = g.input->tempoScale;

  auto flag = std::make_shared<std::atomic<bool>>(false);
  g.cancelFlag = flag;
  const std::shared_ptr<const a2m::AudioInput> in = g.input;
  const a2m::Options opts = g.opts;
  g.analyzing = true;
  g.dirty = false;
  g.jobStarted = std::chrono::steady_clock::now();
  g.midiPreviewSample.reset();
  g.job = std::async(std::launch::async, [in, opts, flag]() {
    gl::threads::setName("gl-s2m");
    return a2m::analyze(*in, opts, flag.get());
  });
}

void pollAnalysis(App& a) {
  if (g.job.valid() && g.job.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    a2m::AnalysisResult r = g.job.get();
    g.analyzing = false;
    if (!r.cancelled) {
      g.result = std::move(r);
      g.hasResult = true;
    }
  }
  if (g.dirty && !g.analyzing) {
    launchAnalysis(a);
  }
}

void markDirty(App& a) {
  if (g.auditionKind == 1) stopAudition(a);
  g.midiPreviewSample.reset();
  g.dirty = true;
  cancelJob();
}

void initOpen(App& a, ObjectId clipId, ObjectId channelId) {
  stopAudition(a);
  cancelJob();
  cancelSpecJob();
  g.open = true;
  g.focus = true;
  g.clipId = clipId;
  g.channelId = channelId;
  g.loadError.clear();
  g.input.reset();
  g.sourcePreviewSample.reset();
  g.specAudio.reset();
  g.specLayer.img.db.clear();
  g.specLayer.imgSerial = ~0ull;
  g.specLayer.askedSerial = ~0ull;
  ++g.specSerial;
  g.midiPreviewSample.reset();
  g.result = a2m::AnalysisResult{};
  g.hasResult = false;
  g.devLast.clear();

  const Song& s = a.doc.song();
  a2m::AudioInput in;
  std::string err;
  const bool ok = (clipId != kNoId) ? a2m::extractFromClip(s, clipId, in, &err)
                                    : a2m::extractFromChannel(s, channelId, in, &err);
  if (!ok) {
    g.loadError = err.empty() ? std::string("The sample's audio could not be read") : err;
    return;
  }
  if (clipId != kNoId) {
    if (const Clip* c = s.clip(clipId)) g.channelId = c->source;
  }
  // Default existing channel target to a non-source instrument if one exists.
  if (!s.channel(g.existingChannel)) {
    g.existingChannel = kNoId;
    for (const Channel& ch : s.channels) {
      if (ch.id != g.channelId && !ch.audioClip) {
        g.existingChannel = ch.id;
        break;
      }
    }
    if (g.existingChannel == kNoId && !s.channels.empty()) g.existingChannel = s.channels.front().id;
  }

  g.sourcePreviewSample = buildSourcePreview(in);
  g.specAudio = buildSpecAudio(in);
  g.input = std::make_shared<const a2m::AudioInput>(std::move(in));
  g.dirty = true;
  launchAnalysis(a);
}

bool applyResult(App& a) {
  if (!g.hasResult || g.result.notes.empty() || !g.input) return false;
  stopAudition(a);

  a2m::ApplyOptions ao;
  ao.targetChannel = g.targetChannel;
  ao.targetPattern = g.targetPattern;
  ao.sourceChannel = g.channelId;
  ao.existingChannel = g.existingChannel;
  ao.currentPattern = a.curPattern;
  ao.sourceName = g.input->name;
  ao.mode = g.opts.mode;
  ao.rhythmThreeBand = g.opts.rhythmThreeBand;
  ao.replaceExisting = true;

  const a2m::ApplyResult ar = a2m::apply(a.doc, g.result.notes, ao);
  if (!ar.ok()) return false;

  a.selectPattern(ar.pattern);
  if (g.openPianoRoll) {
    a.openPianoRoll(ar.channel);
    a.piano.fitRequest = true;
  } else {
    a.selectChannel(ar.channel);
  }

  char msg[160];
  std::snprintf(msg, sizeof msg, "%s", i18n::plural(static_cast<long>(ar.noteCount), "Convert to MIDI: %d note written to the Piano roll", "Convert to MIDI: %d notes written to the Piano roll").c_str());
  a.setHint(msg);
  char devBuf[128];
  std::snprintf(devBuf, sizeof devBuf, "applied %zu ch %u pat %u", ar.noteCount, static_cast<unsigned>(ar.channel),
                static_cast<unsigned>(ar.pattern));
  g.devLast = devBuf;
  g.open = false;
  return true;
}

// Draws the interactive preview canvas:
//   - Melody & Chords: pitch-aligned Loupe frequency spectrogram + miniature piano keyboard + luminous MIDI pills.
//   - Rhythm: sculpted Peak + RMS + contour waveform + 3-Band / single-pitch drum lanes & onset pins.
void drawPreviewCanvas(App& a, float width) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImFont* mono = a.fontMono ? a.fontMono : ImGui::GetFont();
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const ImVec2 p1(p0.x + width, p0.y + kPreviewH);

  ImGui::InvisibleButton("##s2mcanvas", ImVec2(width, kPreviewH));
  const bool hovered = ImGui::IsItemHovered();
  const ImVec2 mouse = ImGui::GetIO().MousePos;

  const bool isRhythm = (g.opts.mode == a2m::Mode::Rhythm);
  const bool isRhythm3 = isRhythm && g.opts.rhythmThreeBand;
  const bool isSpectral = !isRhythm;

  const float rulerX = p0.x + kRulerW;
  const float topRulerY1 = p0.y + kTopRulerH;
  const float plotX0 = rulerX + 1.0f;
  const float plotX1 = p1.x - 1.0f;
  const float plotY0 = topRulerY1 + 1.0f;
  const float plotY1 = p1.y - 1.0f;
  const float plotW = std::max(1.0f, plotX1 - plotX0);
  const float plotH = std::max(1.0f, plotY1 - plotY0);

  // Mode-specific semantic pill accent colours (already Dark/Light calibrated in Theme.cpp;
  // avoids double-darkening P.accent / P.led in Studio Light so pills stay vibrant & luminous).
  const ImU32 colMelody = P.accent;
  const ImU32 colChords = theme::mix(P.accent, P.danger, 0.36f);
  const ImU32 colKick = P.accent;
  const ImU32 colSnare = theme::litRole(theme::role::kPaint);
  const ImU32 colHat = P.led;

  auto noteBaseColor = [&](const Note& nt) -> ImU32 {
    if (g.opts.mode == a2m::Mode::Chords) return colChords;
    if (isRhythm3) {
      if (nt.pitch == a2m::kRhythmKickPitch) return colKick;
      if (nt.pitch == a2m::kRhythmHatPitch) return colHat;
      return colSnare;
    }
    return colMelody;
  };
  const ImU32 modeAccent = (g.opts.mode == a2m::Mode::Chords) ? colChords : colMelody;

  // Recessed plot backdrop: calibrated to Loupe's dark slate floor / clean Studio Light floor.
  const ImU32 plotBg = isSpectral ? (P.dark ? theme::mix(P.field, P.ink, 0.22f) : theme::mix(P.field, P.well, 0.16f))
                                  : (P.dark ? theme::mix(P.field, P.well, 0.25f) : theme::mix(P.field, P.well, 0.18f));
  dl->AddRectFilled(p0, p1, plotBg, theme::radius());

  // Top Beat/Bar ruler chrome + top-left corner cap.
  dl->AddRectFilled(p0, ImVec2(p1.x, topRulerY1), P.surface800, theme::radius(), ImDrawFlags_RoundCornersTop);
  dl->AddLine(ImVec2(p0.x, topRulerY1), ImVec2(p1.x, topRulerY1), P.line);
  dl->AddLine(ImVec2(rulerX, p0.y), ImVec2(rulerX, p1.y), P.line);

  // Corner emblem: tiny piano-key motif for Melody/Chords, 3 drum pips for Rhythm.
  {
    const float cx = p0.x + kRulerW * 0.5f;
    const float cy = p0.y + kTopRulerH * 0.5f;
    if (isSpectral) {
      const float kw = 18.0f, kh = 8.0f;
      const float kx = std::round(cx - kw * 0.5f), ky = std::round(cy - kh * 0.5f);
      dl->AddRectFilled(ImVec2(kx, ky), ImVec2(kx + kw, ky + kh), theme::withAlpha(P.textDim, 0.45f), 1.5f);
      for (int k = 1; k < 4; ++k) {
        const float bx = kx + k * (kw * 0.25f) - 1.0f;
        dl->AddRectFilled(ImVec2(bx, ky), ImVec2(bx + 2.0f, ky + kh * 0.6f), P.surface800);
      }
    } else {
      const ImU32 cols[3] = {colHat, colSnare, colKick};
      for (int k = 0; k < 3; ++k) {
        dl->AddCircleFilled(ImVec2(std::round(cx + (k - 1) * 7.0f), std::round(cy)), 2.2f, cols[k]);
      }
    }
  }

  // Right-aligned subtle mode badge inside top ruler ("Spectrum" vs "Waveform").
  float tagLeftX = plotX1 - 4.0f;
  {
    const char* modeTag = isSpectral ? i18n::tr("Spectrum") : i18n::tr("Waveform");
    const float tagFs = 10.0f;
    const ImVec2 ts = mono->CalcTextSizeA(tagFs, 1e6f, 0.0f, modeTag);
    const float padX = 6.0f;
    const float dotR = 2.5f;
    const float pillW = ts.x + padX * 2.0f + dotR * 2.0f + 5.0f;
    const float pillH = 14.0f;
    const float rx1 = plotX1 - 4.0f;
    const float rx0 = rx1 - pillW;
    const float ry0 = std::round(p0.y + (kTopRulerH - pillH) * 0.5f);
    const float ry1 = ry0 + pillH;
    tagLeftX = rx0;
    dl->AddRectFilled(ImVec2(rx0, ry0), ImVec2(rx1, ry1), theme::withAlpha(P.surface900, 0.92f), 2.5f);
    dl->AddRect(ImVec2(rx0, ry0), ImVec2(rx1, ry1), theme::withAlpha(P.lineStrong, 0.55f), 2.5f);
    const ImU32 dotCol = isSpectral ? colHat : colSnare;
    dl->AddCircleFilled(ImVec2(std::round(rx0 + padX + dotR), std::round((ry0 + ry1) * 0.5f)), dotR, dotCol);
    dl->AddText(mono, tagFs, ImVec2(std::round(rx0 + padX + dotR * 2.0f + 4.0f), std::round((ry0 + ry1 - ts.y) * 0.5f)),
                P.textDim, modeTag);
  }

  // Timing coordinates for Beat/Bar ruler and musical grid.
  const double durTicks = std::max(1.0, static_cast<double>(g.result.durationTicks));
  const int ppq = std::max(1, a.doc.song().ppq);
  const int barTicks = std::max(ppq, static_cast<int>(a.doc.song().barTicks()));
  const int beatsPerBar = std::max(1, barTicks / ppq);

  // Draw Beat/Bar ticks, labels, and micro onset pins in top ruler.
  dl->PushClipRect(ImVec2(plotX0, p0.y), ImVec2(plotX1, topRulerY1), true);
  if (g.result.durationTicks > 0) {
    const double pxPerBeat = static_cast<double>(plotW) * static_cast<double>(ppq) / durTicks;
    const int totalBeats = static_cast<int>(std::ceil(durTicks / static_cast<double>(ppq)));
    int labelBeatStep = 1;
    if (pxPerBeat < 14.0) labelBeatStep = beatsPerBar * 2;
    else if (pxPerBeat < 26.0) labelBeatStep = beatsPerBar;
    else if (pxPerBeat < 42.0) labelBeatStep = std::max(1, beatsPerBar / 2);

    float lastLabelRight = -1e9f;
    for (int b = 0; b <= totalBeats; ++b) {
      const Tick t = static_cast<Tick>(b) * ppq;
      const float x = std::round(plotX0 + static_cast<float>(static_cast<double>(t) / durTicks) * plotW);
      if (x > plotX1) break;
      const bool isBar = (b % beatsPerBar) == 0;
      const bool showTick = isBar || (pxPerBeat >= 12.0);
      if (showTick && b > 0 && x < tagLeftX - 2.0f) {
        const float tickH = isBar ? 6.0f : 3.5f;
        dl->AddLine(ImVec2(x, topRulerY1 - tickH), ImVec2(x, topRulerY1),
                    isBar ? theme::withAlpha(P.textDim, 0.7f) : theme::withAlpha(P.textFaint, 0.55f));
      }
      if ((b % labelBeatStep) == 0) {
        const int barNum = b / beatsPerBar + 1;
        const int beatInBar = b % beatsPerBar + 1;
        char lbl[24];
        if (isBar) std::snprintf(lbl, sizeof lbl, "%d", barNum);
        else std::snprintf(lbl, sizeof lbl, "%d.%d", barNum, beatInBar);
        const float fs = 10.0f;
        const ImVec2 ts = mono->CalcTextSizeA(fs, 1e6f, 0.0f, lbl);
        const float tx = x + 3.0f;
        if (tx >= lastLabelRight + 6.0f && tx + ts.x <= tagLeftX - 6.0f) {
          dl->AddText(mono, fs, ImVec2(std::round(tx), std::round(p0.y + (kTopRulerH - ts.y) * 0.5f - 0.5f)),
                      isBar ? P.textDim : P.textFaint, lbl);
          lastLabelRight = tx + ts.x;
        }
      }
    }
    // Micro onset pins along bottom edge of top ruler.
    float lastPinX = -10.0f;
    for (const Note& nt : g.result.notes) {
      const float ox = std::round(plotX0 + static_cast<float>(static_cast<double>(nt.start) / durTicks) * plotW);
      if (ox < plotX0 || ox >= tagLeftX - 4.0f || std::fabs(ox - lastPinX) < 2.0f) continue;
      dl->AddLine(ImVec2(ox, topRulerY1 - 4.0f), ImVec2(ox, topRulerY1), theme::withAlpha(modeAccent, 0.85f), 1.5f);
      lastPinX = ox;
    }
  }
  dl->PopClipRect();

  // Compute smart vertical pitch framing for Melody & Chords (shows fundamentals + upper harmonic texture).
  int viewLo = 48;
  int viewHi = 72;
  if (isSpectral) {
    if (g.result.lowestPitch >= 0 && g.result.highestPitch >= 0) {
      viewLo = std::clamp(g.result.lowestPitch - 2, 24, 94);
      viewHi = gl::clampSafe(std::max(g.result.highestPitch + 4, viewLo + 14), viewLo + 14, 108);
      if (g.result.lowestPitch < viewLo) viewLo = std::max(0, g.result.lowestPitch - 1);
      if (g.result.highestPitch > viewHi) viewHi = std::min(127, g.result.highestPitch + 1);
    } else {
      const int mid = std::clamp((g.opts.minPitch + g.opts.maxPitch) / 2, 48, 72);
      viewLo = std::clamp(std::max(g.opts.minPitch, mid - 9), 24, 94);
      viewHi = gl::clampSafe(std::min(std::max(g.opts.maxPitch, viewLo + 14), viewLo + 20), viewLo + 14, 108);
    }
  }
  const int span = std::max(15, viewHi - viewLo + 1);
  const float rowH = plotH / static_cast<float>(span);
  auto pitchToY = [&](int pitch) -> float {
    const float frac = static_cast<float>(viewHi - pitch) / static_cast<float>(span);
    return plotY0 + frac * plotH;
  };

  // Equal 3-band vertical helper for Rhythm 3-Band mode (Hat = 0, Snare = 1, Kick = 2).
  const float bandH = plotH / 3.0f;
  auto rhythmBandIdx = [&](int pitch) -> int {
    if (pitch == a2m::kRhythmHatPitch) return 0;
    if (pitch == a2m::kRhythmKickPitch) return 2;
    return 1;
  };

  // Precompute active pitches (for mini piano keyboard highlights & hover coupling).
  bool activePitch[128] = {};
  for (const Note& nt : g.result.notes) {
    if (nt.pitch >= 0 && nt.pitch < 128) activePitch[nt.pitch] = true;
  }

  // ---- Main Plot Area ----
  dl->PushClipRect(ImVec2(plotX0, plotY0), ImVec2(plotX1, plotY1), true);

  if (isSpectral) {
    // 1. Subtle semitone row shading & musical pitch grid (drawn under spectrogram; fadeTo lets it show).
    const ImU32 blackRowTint = theme::withAlpha(P.ink, P.dark ? 0.18f : 0.045f);
    const ImU32 rowLine = theme::withAlpha(P.line, P.dark ? 0.26f : 0.30f);
    const ImU32 octLine = theme::withAlpha(P.lineStrong, P.dark ? 0.38f : 0.50f);
    for (int p = viewLo; p <= viewHi; ++p) {
      const float ry0 = pitchToY(p);
      const float ry1 = ry0 + rowH;
      if (isBlackKey(p)) dl->AddRectFilled(ImVec2(plotX0, ry0), ImVec2(plotX1, ry1), blackRowTint);
      const float by = std::round(ry1);
      dl->AddLine(ImVec2(plotX0, by), ImVec2(plotX1, by), (p % 12 == 0) ? octLine : rowLine);
    }

    // Beat & bar grid lines under the spectrogram.
    if (g.result.durationTicks > 0) {
      const int totalBeats = static_cast<int>(std::ceil(durTicks / static_cast<double>(ppq)));
      const int beatStep = totalBeats > 64 ? 4 : (totalBeats > 32 ? 2 : 1);
      for (int b = 1; b <= totalBeats; b += beatStep) {
        const Tick t = static_cast<Tick>(b) * ppq;
        const float x = std::round(plotX0 + static_cast<float>(static_cast<double>(t) / durTicks) * plotW);
        if (x <= plotX0 || x >= plotX1) continue;
        const bool isBar = (t % barTicks) == 0;
        dl->AddLine(ImVec2(x, plotY0), ImVec2(x, plotY1),
                    isBar ? theme::withAlpha(P.lineStrong, P.dark ? 0.32f : 0.45f)
                          : theme::withAlpha(P.line, P.dark ? 0.28f : 0.30f));
      }
    }

    // 2. Real Loupe pitch-aligned frequency spectrogram (NO waveform in Melody/Chords!).
    if (g.specAudio && g.specAudio->frames() >= 2 && g.specAudio->rate > 0.0) {
      const double sr = g.specAudio->rate;
      const double specMinHz = std::max(20.0, 440.0 * std::pow(2.0, ((static_cast<double>(viewLo) - 0.5) - 69.0) / 12.0));
      const double specMaxHz =
          std::max(specMinHz * 1.1, std::min(sr * 0.495, 440.0 * std::pow(2.0, ((static_cast<double>(viewHi) + 0.5) - 69.0) / 12.0)));

      ImGuiViewport* vp = ImGui::GetWindowViewport();
      const float fb = std::max({1.0f, ImGui::GetIO().DisplayFramebufferScale.y, vp ? vp->FramebufferScale.y : 1.0f});
      ed::SpecViewRequest want;
      want.from = 0;
      want.to = g.specAudio->frames();
      want.cols = std::clamp(static_cast<int>(std::lround(plotW * fb)), 64, 2048);
      want.rows = std::clamp(static_cast<int>(std::lround(plotH * fb)), 64, 1024);
      want.minHz = specMinHz;
      want.maxHz = specMaxHz;
      want.resolution = 2;  // sharper in frequency for razor-sharp pitch partials

      const ed::AudioPtr audio = g.specAudio;
      const ed::SpecMaker make = [audio](const ed::SpecViewRequest& rq, const std::atomic<bool>* cancel) {
        return ed::analyseSpecView(*audio, rq, cancel);
      };
      ed::specStep(g.specLayer, want, g.specSerial, g.hasResult, make, "gl-s2m-spec");
      const int specRng = std::clamp(ed::specRange(a), 60, 72);
      ed::specUpload(g.specLayer, specRng, s2mSpecRamp(P.dark), P.dark ? 1 : 2);

      if (g.specLayer.tex && !g.specLayer.img.empty() && g.specLayer.imgSerial == g.specSerial) {
        // Map the uploaded spectrogram's exact [minHz, maxHz] onto the current log-pitch axis
        // so frequencies remain sub-pixel aligned even during a pitch-framing transition frame.
        const double imgLo = std::max(1.0, g.specLayer.img.req.minHz);
        const double imgHi = g.specLayer.img.req.maxHz > imgLo ? g.specLayer.img.req.maxHz : sr * 0.5;
        const double logSpan = std::log(specMaxHz / specMinHz);
        auto hzToY = [&](double hz) -> float {
          const double t = std::log(specMaxHz / std::max(1.0, hz)) / std::max(1e-9, logSpan);
          return plotY0 + static_cast<float>(t) * plotH;
        };
        const float iy0 = hzToY(imgHi);
        const float iy1 = hzToY(imgLo);
        dl->AddImage(ImTextureRef(static_cast<ImTextureID>(g.specLayer.tex)), ImVec2(plotX0, iy0), ImVec2(plotX1, iy1),
                     ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f));
      }
    }

    // 3. Subtle foreground musical bar & C-octave reference hairlines over the spectrogram.
    if (g.result.durationTicks > 0) {
      const int totalBars = static_cast<int>(std::ceil(durTicks / static_cast<double>(barTicks)));
      for (int bar = 1; bar <= totalBars; ++bar) {
        const float x = std::round(plotX0 + static_cast<float>(static_cast<double>(bar * barTicks) / durTicks) * plotW);
        if (x > plotX0 && x < plotX1) {
          dl->AddLine(ImVec2(x, plotY0), ImVec2(x, plotY1), theme::withAlpha(P.paper, P.dark ? 0.08f : 0.14f));
        }
      }
    }
    for (int p = viewLo; p <= viewHi; ++p) {
      if (p % 12 == 0) {
        const float by = std::round(pitchToY(p) + rowH);
        dl->AddLine(ImVec2(plotX0, by), ImVec2(plotX1, by), theme::withAlpha(P.dark ? P.paper : P.ink, 0.11f));
      }
    }
  } else {
    // ---- Rhythm Mode: 3-Band drum lanes + Sculpted Peak/RMS/Contour Waveform ----
    if (isRhythm3) {
      const ImU32 laneTints[3] = {
          theme::withAlpha(colHat, P.dark ? 0.05f : 0.07f),
          theme::withAlpha(colSnare, P.dark ? 0.04f : 0.06f),
          theme::withAlpha(colKick, P.dark ? 0.05f : 0.07f),
      };
      for (int b = 0; b < 3; ++b) {
        const float by0 = plotY0 + static_cast<float>(b) * bandH;
        const float by1 = by0 + bandH;
        dl->AddRectFilled(ImVec2(plotX0, by0), ImVec2(plotX1, by1), laneTints[b]);
        if (b > 0) dl->AddLine(ImVec2(plotX0, std::round(by0)), ImVec2(plotX1, std::round(by0)), theme::withAlpha(P.lineStrong, 0.45f));
      }
    }

    // Beat & bar vertical grid lines.
    if (g.result.durationTicks > 0) {
      const int totalBeats = static_cast<int>(std::ceil(durTicks / static_cast<double>(ppq)));
      const int beatStep = totalBeats > 64 ? 4 : (totalBeats > 32 ? 2 : 1);
      for (int b = 1; b <= totalBeats; b += beatStep) {
        const Tick t = static_cast<Tick>(b) * ppq;
        const float x = std::round(plotX0 + static_cast<float>(static_cast<double>(t) / durTicks) * plotW);
        if (x <= plotX0 || x >= plotX1) continue;
        const bool isBar = (t % barTicks) == 0;
        dl->AddLine(ImVec2(x, plotY0), ImVec2(x, plotY1), isBar ? P.gridBar : P.gridBeat);
      }
    }

    // Sculpted Dusk Grid Waveform (Peak silhouette + RMS core + anti-aliased envelope contour).
    const float midY = plotY0 + plotH * 0.5f;
    const float halfH = plotH * 0.44f;
    dl->AddLine(ImVec2(plotX0, std::round(midY)), ImVec2(plotX1, std::round(midY)),
                theme::withAlpha(P.text, P.dark ? 0.14f : 0.18f));

    const size_t bins = g.result.waveMin.size();
    if (bins >= 2 && g.result.waveMax.size() == bins) {
      const bool hasRms = (g.result.waveRms.size() == bins);
      const ImU32 waveTint = P.dark ? theme::rgb(theme::role::kPaint) : theme::litRole(theme::role::kSlice);
      const ImU32 peakFill = theme::withAlpha(waveTint, P.dark ? 0.20f : 0.18f);
      const ImU32 rmsFill = theme::withAlpha(waveTint, P.dark ? 0.42f : 0.36f);
      const ImU32 contourCol = theme::withAlpha(waveTint, P.dark ? 0.78f : 0.74f);

      std::vector<ImVec2> topPts;
      std::vector<ImVec2> botPts;
      topPts.reserve(bins);
      botPts.reserve(bins);
      const float stepX = plotW / static_cast<float>(bins - 1);

      for (size_t i = 0; i < bins; ++i) {
        const float x = plotX0 + static_cast<float>(i) * stepX;
        const float yTop = midY - g.result.waveMax[i] * halfH;
        const float yBot = midY - g.result.waveMin[i] * halfH;
        topPts.emplace_back(x, yTop);
        botPts.emplace_back(x, yBot);
      }

      // Layer 1: Smooth translucent outer peak silhouette.
      for (size_t i = 0; i + 1 < bins; ++i) {
        if ((botPts[i].y - topPts[i].y) < 0.3f && (botPts[i + 1].y - topPts[i + 1].y) < 0.3f) continue;
        dl->AddQuadFilled(topPts[i], topPts[i + 1], botPts[i + 1], botPts[i], peakFill);
      }

      // Layer 2: Richer inner RMS core.
      if (hasRms) {
        for (size_t i = 0; i + 1 < bins; ++i) {
          const float r0 = g.result.waveRms[i] * halfH;
          const float r1 = g.result.waveRms[i + 1] * halfH;
          if (r0 < 0.25f && r1 < 0.25f) continue;
          const float x0 = topPts[i].x, x1 = topPts[i + 1].x;
          dl->AddQuadFilled(ImVec2(x0, midY - r0), ImVec2(x1, midY - r1), ImVec2(x1, midY + r1), ImVec2(x0, midY + r0), rmsFill);
        }
      }

      // Layer 3: Crisp anti-aliased top & bottom envelope contour polylines.
      dl->AddPolyline(topPts.data(), static_cast<int>(topPts.size()), contourCol, ImDrawFlags_None, 1.25f);
      dl->AddPolyline(botPts.data(), static_cast<int>(botPts.size()), contourCol, ImDrawFlags_None, 1.25f);
    }

    // Subtle vertical onset tick hairlines at each detected drum hit.
    for (const Note& nt : g.result.notes) {
      const float ox = std::round(plotX0 + static_cast<float>(static_cast<double>(nt.start) / durTicks) * plotW);
      if (ox < plotX0 || ox > plotX1) continue;
      dl->AddLine(ImVec2(ox, plotY0), ImVec2(ox, plotY1), theme::withAlpha(noteBaseColor(nt), P.dark ? 0.32f : 0.38f), 1.0f);
    }
  }

  // ---- Foreground Tactile Extracted MIDI Note Pills ----
  int hoveredIdx = -1;
  int hoveredPitch = -1;
  const float noteH = isRhythm ? (isRhythm3 ? std::clamp(bandH * 0.34f, 16.0f, 22.0f) : 20.0f)
                               : std::clamp(rowH * 0.94f, 10.5f, 18.0f);

  for (size_t i = 0; i < g.result.notes.size(); ++i) {
    const Note& nt = g.result.notes[i];
    const float x0 = plotX0 + static_cast<float>(static_cast<double>(nt.start) / durTicks) * plotW;
    const float rawW = static_cast<float>(static_cast<double>(std::max<Tick>(1, nt.length)) / durTicks) * plotW;
    const float x1 = std::min(plotX1 - 1.0f, std::max(x0 + (isRhythm ? 14.0f : 5.0f), x0 + rawW));

    float cy = plotY0 + plotH * 0.5f;
    if (isRhythm3) {
      const int bi = rhythmBandIdx(nt.pitch);
      cy = plotY0 + (static_cast<float>(bi) + 0.5f) * bandH;
    } else if (isSpectral) {
      cy = pitchToY(gl::clampSafe(nt.pitch, viewLo, viewHi)) + rowH * 0.5f;
    }
    const float y0 = gl::clampSafe(std::round(cy - noteH * 0.5f), plotY0 + 1.0f, plotY1 - noteH - 1.0f);
    const float y1 = y0 + noteH;

    const ImU32 baseCol = noteBaseColor(nt);
    const bool isHov = hovered && mouse.x >= x0 && mouse.x <= x1 && mouse.y >= y0 && mouse.y <= y1;
    if (isHov) {
      hoveredIdx = static_cast<int>(i);
      hoveredPitch = nt.pitch;
    }

    const float velFrac = std::clamp(static_cast<float>(nt.velocity) / 127.0f, 0.0f, 1.0f);
    const float bodyAlpha = isSpectral ? (0.72f + 0.16f * velFrac) : (0.80f + 0.16f * velFrac);
    const ImU32 fill = isHov ? theme::mix(baseCol, P.paper, 0.22f) : theme::withAlpha(baseCol, bodyAlpha);
    const ImU32 border = isHov ? P.text : theme::withAlpha(P.ink, P.dark ? 0.86f : 0.72f);

    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fill, 3.0f);
    // Subtle 1 px top specular highlight bevel for tactile depth.
    if (x1 - x0 >= 6.0f && noteH >= 8.0f) {
      dl->AddLine(ImVec2(x0 + 2.0f, y0 + 1.0f), ImVec2(x1 - 2.0f, y0 + 1.0f),
                  theme::withAlpha(P.paper, P.dark ? 0.36f : 0.28f), 1.0f);
    }
    dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), border, 3.0f, 0, 1.5f);

    // Fine-pitch / vibrato contour overlay when enabled in Melody mode.
    if (g.opts.mode == a2m::Mode::Melody && g.opts.captureFinePitch && (nt.fine != 0 || !nt.bend.empty())) {
      const ImU32 fineCol = theme::withAlpha(theme::contrastText(baseCol), 0.75f);
      if (nt.bend.size() >= 2 && nt.length > 0) {
        std::vector<ImVec2> bpts;
        bpts.reserve(nt.bend.size());
        for (const BendPoint& bp : nt.bend) {
          const float bx = gl::clampSafe(x0 + (bp.tick / static_cast<float>(nt.length)) * (x1 - x0), x0 + 2.0f, x1 - 2.0f);
          const float by = gl::clampSafe(cy - bp.semis * rowH, y0 + 1.5f, y1 - 1.5f);
          bpts.emplace_back(bx, by);
        }
        if (bpts.size() >= 2) dl->AddPolyline(bpts.data(), static_cast<int>(bpts.size()), fineCol, ImDrawFlags_None, 1.25f);
      } else if (nt.fine != 0) {
        const float fy = gl::clampSafe(cy - (static_cast<float>(nt.fine) / 100.0f) * rowH, y0 + 2.0f, y1 - 2.0f);
        dl->AddLine(ImVec2(x0 + 3.0f, fy), ImVec2(x1 - 3.0f, fy), fineCol, 1.0f);
      }
    }

    // Crisp inline pitch / drum label whenever pill fits comfortably.
    const float pillW = x1 - x0;
    if (pillW >= 22.0f && noteH >= 9.5f) {
      const float fs = std::clamp(noteH - 2.0f, 8.5f, theme::kFontLabel);
      std::string tag;
      if (isRhythm3) {
        if (nt.pitch == a2m::kRhythmKickPitch) {
          tag = i18n::tr("Kick");
        } else if (nt.pitch == a2m::kRhythmHatPitch) {
          tag = i18n::tr("Hat");
        } else {
          const char* fullSnare = i18n::tr("Snare");
          const ImVec2 fullSz = mono->CalcTextSizeA(fs, 1e6f, 0.0f, fullSnare);
          tag = (fullSz.x + 8.0f <= pillW) ? fullSnare : i18n::tr("Snr");
        }
      } else {
        tag = tools::pitchName(nt.pitch);
        if (g.opts.mode == a2m::Mode::Melody && g.opts.captureFinePitch && nt.fine != 0 && pillW >= 54.0f) {
          char cbuf[16];
          std::snprintf(cbuf, sizeof cbuf, " %+dc", nt.fine);
          tag += cbuf;
        }
      }
      const ImVec2 ts = mono->CalcTextSizeA(fs, 1e6f, 0.0f, tag.c_str());
      if (ts.x + 5.0f <= pillW) {
        dl->AddText(mono, fs, ImVec2(std::round(x0 + 4.0f), std::round((y0 + y1 - ts.y) * 0.5f)),
                    theme::contrastText(baseCol), tag.c_str());
      }
    }
  }

  // Live audition playhead line inside plot.
  float playheadX = -1.0f;
  if (g.auditionKind != 0 && g.auditionDuration > 0.0) {
    const double elapsed = a.now - g.auditionStart;
    if (elapsed >= 0.0 && elapsed <= g.auditionDuration) {
      playheadX = std::round(plotX0 + static_cast<float>(elapsed / g.auditionDuration) * plotW);
      dl->AddLine(ImVec2(playheadX, plotY0), ImVec2(playheadX, plotY1), theme::withAlpha(P.playhead, 0.22f), 4.0f);
      dl->AddLine(ImVec2(playheadX, plotY0), ImVec2(playheadX, plotY1), P.playhead, 2.0f);
    }
  }

  // Subtle status badge while background analysis is running (shown only past 60 ms).
  if (g.analyzing) {
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - g.jobStarted).count();
    if (ms >= 60.0) {
      const char* txt = i18n::tr("Analyzing...");
      const ImVec2 ts = ImGui::CalcTextSize(txt);
      const float bw = ts.x + 30.0f, bh = 22.0f;
      const ImVec2 ba(plotX1 - bw - 8.0f, plotY0 + 8.0f), bb(plotX1 - 8.0f, plotY0 + 8.0f + bh);
      dl->AddRectFilled(ba, bb, theme::withAlpha(P.surface800, 0.92f), theme::radius());
      dl->AddRect(ba, bb, P.line, theme::radius());
      ui::Spinner(dl, ImVec2(ba.x + 12.0f, (ba.y + bb.y) * 0.5f), 5.0f, P.accent);
      dl->AddText(ImVec2(ba.x + 22.0f, std::round((ba.y + bb.y - ts.y) * 0.5f)), P.text, txt);
    }
  } else if (g.hasResult && g.result.notes.empty()) {
    const char* msg = i18n::tr("No notes found; raise Sensitivity or try another Mode");
    const ImVec2 ts = ImGui::CalcTextSize(msg);
    dl->AddText(ImVec2(std::round(plotX0 + (plotW - ts.x) * 0.5f), std::round((plotY0 + plotY1 - ts.y) * 0.5f)),
                P.textDim, msg);
  }

  dl->PopClipRect();

  // Playhead triangle cap in the top ruler.
  if (playheadX >= plotX0 && playheadX <= plotX1) {
    dl->AddTriangleFilled(ImVec2(playheadX - 4.5f, topRulerY1 - 6.0f), ImVec2(playheadX + 4.5f, topRulerY1 - 6.0f),
                          ImVec2(playheadX, topRulerY1 + 1.0f), P.playhead);
  }

  // ---- Left Gutter: Miniature Piano Keyboard (Melody/Chords) or Drum Headers (Rhythm) ----
  dl->PushClipRect(ImVec2(p0.x + 1.0f, plotY0), ImVec2(rulerX, plotY1), true);
  if (isSpectral) {
    const float kx0 = p0.x + 1.0f;
    const float kx1 = rulerX;
    const float blackRight = std::round(kx0 + (kx1 - kx0) * 0.56f);
    const ImU32 whiteTip = theme::mix(P.keyWhite, P.ink, P.dark ? 0.11f : 0.05f);
    const ImU32 whiteEdge = theme::mix(P.keyWhite, P.ink, 0.28f);

    // Shaded white-key bed across entire keyboard gutter.
    dl->AddRectFilledMultiColor(ImVec2(kx0, plotY0), ImVec2(kx1, plotY1), whiteTip, P.keyWhite, P.keyWhite, whiteTip);

    // Highlight active & hovered white keys + right-edge indicator pips.
    for (int p = viewLo; p <= viewHi; ++p) {
      if (isBlackKey(p)) continue;
      const float y0 = pitchToY(p);
      const float y1 = y0 + rowH;
      const bool isHovP = (p == hoveredPitch);
      const bool isActP = (p >= 0 && p < 128 && activePitch[p]);
      if (isHovP || isActP) {
        const ImU32 keyFill = isHovP ? theme::mix(P.keyWhite, modeAccent, 0.45f)
                                     : theme::mix(P.keyWhite, modeAccent, P.dark ? 0.22f : 0.20f);
        dl->AddRectFilled(ImVec2(kx0, y0), ImVec2(kx1, y1), keyFill);
        dl->AddRectFilled(ImVec2(kx1 - 3.0f, y0 + 1.0f), ImVec2(kx1, y1 - 1.0f), modeAccent);
      }
      // Full seam between adjacent white keys (B|C and E|F).
      if (p % 12 == 0 || p % 12 == 5) {
        dl->AddLine(ImVec2(kx0, std::round(y1)), ImVec2(kx1, std::round(y1)), whiteEdge);
      }
    }

    // Black keys + mid-row white-key seams + active black-key pips.
    for (int p = viewLo; p <= viewHi; ++p) {
      if (!isBlackKey(p)) continue;
      const float y0 = pitchToY(p);
      const float y1 = y0 + rowH;
      const float mid = std::round((y0 + y1) * 0.5f);
      const bool isHovP = (p == hoveredPitch);
      const bool isActP = (p >= 0 && p < 128 && activePitch[p]);

      // White-key seam to the right of the black key.
      dl->AddLine(ImVec2(blackRight, mid), ImVec2(kx1, mid), whiteEdge);
      if (isActP || isHovP) {
        dl->AddRectFilled(ImVec2(kx1 - 3.0f, y0 + 1.0f), ImVec2(kx1, y1 - 1.0f), modeAccent);
      }

      const float by0 = std::round(y0) + 0.5f;
      const float by1 = std::max(by0 + 2.0f, std::round(y1) - 0.5f);
      const ImU32 blkFace = isHovP ? theme::mix(P.keyBlack, modeAccent, 0.60f)
                                   : (isActP ? theme::mix(P.keyBlack, modeAccent, 0.25f) : P.keyBlack);
      dl->AddRectFilled(ImVec2(kx0, by0), ImVec2(blackRight, by1), blkFace, 1.5f, ImDrawFlags_RoundCornersRight);
      if (by1 - by0 >= 5.0f) {
        dl->AddLine(ImVec2(kx0 + 1.0f, by0 + 1.0f), ImVec2(blackRight - 2.0f, by0 + 1.0f),
                    theme::withAlpha(P.paper, 0.14f), 1.0f);
      }
      if (isActP || isHovP) {
        dl->AddRectFilled(ImVec2(blackRight - 3.0f, by0 + 1.0f), ImVec2(blackRight - 0.5f, by1 - 1.0f), modeAccent, 1.0f);
      }
    }

    // Crisp octave labels (C4, C5, plus G4 when nicely spaced) right-aligned on white keys.
    float lastLabelY = -100.0f;
    const float lblFs = std::clamp(rowH - 1.5f, 8.5f, 10.5f);
    for (int p = viewHi; p >= viewLo; --p) {
      const bool isC = (p % 12 == 0);
      const bool isG = (span <= 20 && (p % 12 == 7));
      if (!isC && !isG) continue;
      const float cy = pitchToY(p) + rowH * 0.5f;
      if (cy - lastLabelY < 13.0f) continue;
      const std::string lbl = tools::pitchName(p);
      const ImVec2 ts = mono->CalcTextSizeA(lblFs, 1e6f, 0.0f, lbl.c_str());
      const ImU32 lblCol = isC ? theme::mix(P.keyWhite, P.ink, 0.78f) : theme::mix(P.keyWhite, P.ink, 0.52f);
      dl->AddText(mono, lblFs, ImVec2(std::round(kx1 - ts.x - 6.0f), std::round(cy - ts.y * 0.5f)), lblCol, lbl.c_str());
      lastLabelY = cy;
    }
  } else if (isRhythm3) {
    struct DrumLaneHdr {
      const char* label;
      ImU32 ledCol;
      int pitch;
    };
    const DrumLaneHdr lanes[3] = {
        {i18n::tr("Hat"), colHat, a2m::kRhythmHatPitch},
        {i18n::tr("Snr"), colSnare, a2m::kRhythmSnarePitch},
        {i18n::tr("Kck"), colKick, a2m::kRhythmKickPitch},
    };
    for (int b = 0; b < 3; ++b) {
      const float by0 = plotY0 + static_cast<float>(b) * bandH;
      const float by1 = by0 + bandH;
      const float cy = (by0 + by1) * 0.5f;
      const ImU32 hdrBg = (b % 2 == 0) ? P.surface800 : theme::mix(P.surface800, P.surface900, 0.45f);
      dl->AddRectFilled(ImVec2(p0.x + 1.0f, by0), ImVec2(rulerX, by1), hdrBg);
      if (b > 0) dl->AddLine(ImVec2(p0.x + 1.0f, std::round(by0)), ImVec2(rulerX, std::round(by0)), P.line);

      const bool hasHits = (lanes[b].pitch >= 0 && lanes[b].pitch < 128 && activePitch[lanes[b].pitch]);
      const ImU32 dotCol = hasHits ? lanes[b].ledCol : theme::withAlpha(lanes[b].ledCol, 0.35f);
      dl->AddCircleFilled(ImVec2(std::round(p0.x + 8.5f), std::round(cy)), 3.0f, dotCol);

      const ImVec2 ts = mono->CalcTextSizeA(theme::kFontLabel, 1e6f, 0.0f, lanes[b].label);
      dl->AddText(mono, theme::kFontLabel, ImVec2(std::round(rulerX - ts.x - 5.0f), std::round(cy - ts.y * 0.5f)),
                  hasHits ? P.text : P.textDim, lanes[b].label);
    }
  } else {
    dl->AddRectFilled(ImVec2(p0.x + 1.0f, plotY0), ImVec2(rulerX, plotY1), P.surface800);
    const float cy = (plotY0 + plotY1) * 0.5f;
    const bool hasHits = !g.result.notes.empty();
    dl->AddCircleFilled(ImVec2(std::round(p0.x + 8.5f), std::round(cy)), 3.0f,
                        hasHits ? colKick : theme::withAlpha(colKick, 0.35f));
    const std::string lbl = tools::pitchName(g.opts.rhythmPitch);
    const ImVec2 ts = mono->CalcTextSizeA(theme::kFontLabel, 1e6f, 0.0f, lbl.c_str());
    dl->AddText(mono, theme::kFontLabel, ImVec2(std::round(rulerX - ts.x - 5.0f), std::round(cy - ts.y * 0.5f)),
                hasHits ? P.text : P.textDim, lbl.c_str());
  }
  dl->PopClipRect();

  // Crisp divider between gutter & plot, and outer canvas frame.
  dl->AddLine(ImVec2(rulerX, p0.y), ImVec2(rulerX, p1.y), P.line);
  dl->AddRect(p0, p1, P.line, theme::radius());

  // Tooltip for hovered detected note.
  if (hoveredIdx >= 0 && static_cast<size_t>(hoveredIdx) < g.result.notes.size()) {
    const Note& nt = g.result.notes[static_cast<size_t>(hoveredIdx)];
    const double startBeat = static_cast<double>(nt.start) / static_cast<double>(ppq) + 1.0;
    const double lenBeats = static_cast<double>(nt.length) / static_cast<double>(ppq);
    char tip[192];
    if (isRhythm3) {
      const char* drumName = (nt.pitch == a2m::kRhythmKickPitch) ? i18n::tr("Kick")
                             : (nt.pitch == a2m::kRhythmHatPitch) ? i18n::tr("Hat")
                                                                  : i18n::tr("Snare");
      std::snprintf(tip, sizeof tip, "%s (%s)  |  %s %.2f  |  %s %d", drumName, tools::pitchName(nt.pitch).c_str(),
                    i18n::tr("Beat"), startBeat, i18n::tr("Vel"), nt.velocity);
    } else if (nt.fine != 0) {
      std::snprintf(tip, sizeof tip, "%s (%+d ct)  |  %s %.2f  |  %s %.2f  |  %s %d", tools::pitchName(nt.pitch).c_str(), nt.fine,
                    i18n::tr("Beat"), startBeat, i18n::tr("Len"), lenBeats, i18n::tr("Vel"), nt.velocity);
    } else {
      std::snprintf(tip, sizeof tip, "%s  |  %s %.2f  |  %s %.2f  |  %s %d", tools::pitchName(nt.pitch).c_str(), i18n::tr("Beat"),
                    startBeat, i18n::tr("Len"), lenBeats, i18n::tr("Vel"), nt.velocity);
    }
    ImGui::SetTooltip("%s", tip);
  }
}

void drawPitchCombo(const char* id, int* pitch, int lo, int hi, float width, bool& changed) {
  const std::string cur = tools::pitchName(*pitch);
  if (ui::BeginCombo(id, cur.c_str(), width)) {
    for (int p = lo; p <= hi; ++p) {
      const std::string lbl = tools::pitchName(p);
      if (ImGui::Selectable(lbl.c_str(), p == *pitch)) {
        *pitch = p;
        changed = true;
      }
    }
    ImGui::EndCombo();
  }
}

}  // namespace

void openForClip(App& a, ObjectId clipId) { initOpen(a, clipId, kNoId); }

void openForChannel(App& a, ObjectId channelId) { initOpen(a, kNoId, channelId); }

void draw(App& a) {
  if (!g.open) return;

  pollAnalysis(a);

  // Sync audition state if preview finished or was stopped externally.
  if (g.auditionKind == 1 && (!g.midiPreviewSample || !a.engine.previewingSample(g.midiPreviewSample.get()))) {
    g.auditionKind = 0;
  } else if (g.auditionKind == 2 && (!g.sourcePreviewSample || !a.engine.previewingSample(g.sourcePreviewSample.get()))) {
    g.auditionKind = 0;
  }

  // Close if the target source was deleted (undo, collaborator).
  const Song& s = a.doc.song();
  if ((g.clipId != kNoId && !s.clip(g.clipId)) || (g.clipId == kNoId && g.channelId != kNoId && !s.channel(g.channelId))) {
    closeDialog(a);
    return;
  }

  const auto& P = theme::pal();
  ui::PlaceNextDialog(ImVec2(kDlgW + 2 * ImGui::GetStyle().WindowPadding.x, 0));
  if (g.focus) {
    ImGui::SetNextWindowFocus();
    g.focus = false;
  }

  bool keepOpen = true;
  const std::string title = std::string(i18n::tr("Convert to MIDI")) + "###sampletomidi";
  const bool vis = ImGui::Begin(title.c_str(), &keepOpen,
                                ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking);
  ui::TrackWindowInViewport();

  if (vis) {
    ui::BeginDialogBody("##s2mbody");

    // ---- Header summary strip ----
    if (!g.loadError.empty()) {
      ImGui::TextColored(theme::vec(P.danger), "%s", i18n::tr(g.loadError.c_str()));
    } else if (g.input) {
      const float x0 = ImGui::GetCursorPosX();
      ImGui::PushFont(a.fontBold, 0.0f);
      ImGui::TextUnformatted(theme::fitText(g.input->name.c_str(), kDlgW * 0.42f));
      ImGui::PopFont();
      ImGui::SameLine(0, theme::kS2);
      char meta[96];
      std::snprintf(meta, sizeof meta, "%.2f s  ·  %.1f kHz  ·  %.0f BPM", g.result.durationSec, g.input->sampleRate / 1000.0,
                    s.tempo);
      ImGui::TextColored(theme::vec(P.textDim), "%s", meta);

      // Right-aligned live detection summary.
      char stats[96];
      if (!g.hasResult) {
        std::snprintf(stats, sizeof stats, "%s", i18n::tr("Analyzing..."));
      } else if (g.result.notes.empty()) {
        std::snprintf(stats, sizeof stats, "%s", i18n::tr("0 notes"));
      } else {
        std::snprintf(stats, sizeof stats, "%s", i18n::pluralf(static_cast<long>(g.result.notes.size()), "%zu note  ·  %s to %s", "%zu notes  ·  %s to %s", g.result.notes.size(),
                                                           tools::pitchName(g.result.lowestPitch).c_str(), tools::pitchName(g.result.highestPitch).c_str()).c_str());
      }
      const ImVec2 stSize = ImGui::CalcTextSize(stats);
      const float stX = x0 + kDlgW - stSize.x;
      if (stX > ImGui::GetCursorPosX() + 8.0f) {
        ImGui::SameLine();
        ImGui::SetCursorPosX(stX);
        ImGui::TextColored(theme::vec(g.result.notes.empty() ? P.textDim : theme::lit(P.accent)), "%s", stats);
      }

      ImGui::Dummy(ImVec2(0, theme::kS1));
      drawPreviewCanvas(a, kDlgW);
      ImGui::Dummy(ImVec2(0, theme::kS2));

      // ---- Detection settings section ----
      bool changed = false;
      const char* const kDetLabels[] = {
          i18n::tr("Mode"),        i18n::tr("Sensitivity"), i18n::tr("Min note"),
          i18n::tr("Quantize"),    i18n::tr("Pitch range"), i18n::tr("Scale snap"),
          i18n::tr("Mapping"),     i18n::tr("Drum pitch"),
      };
      const float col = ui::FormColumn(kDetLabels, 8, 96.0f, 136.0f);
      const float ctrlW = std::max(180.0f, kDlgW - col - 2 * theme::kS2);

      ui::BeginSection("DETECTION", kDlgW);

      // Mode: Melody | Chords | Rhythm
      ui::FormLabelFit(i18n::tr("Mode"), col, P.textDim);
      const char* modeLabels[3] = {i18n::tr("Melody"), i18n::tr("Chords"), i18n::tr("Rhythm")};
      const char* modeHints[3] = {
          i18n::tr("Monophonic pitch tracker for vocals, basslines and lead melodies"),
          i18n::tr("Polyphonic chord and harmony extractor with harmonic overtone suppression"),
          i18n::tr("Percussive transient detector for drum loops and rhythmic hits"),
      };
      int modeIdx = static_cast<int>(g.opts.mode);
      if (ui::Segmented("##s2mmode", modeLabels, 3, &modeIdx, std::floor((ctrlW - 4.0f) / 3.0f), 0.0f, modeHints)) {
        g.opts.mode = static_cast<a2m::Mode>(modeIdx);
        changed = true;
      }

      // Sensitivity: 0% .. 100%
      ui::FormLabelFit(i18n::tr("Sensitivity"), col, P.textDim);
      float sensPct = g.opts.sensitivity * 100.0f;
      ImGui::SetNextItemWidth(ctrlW);
      if (ImGui::SliderFloat("##s2msens", &sensPct, 0.0f, 100.0f, "%.0f%%")) {
        g.opts.sensitivity = std::clamp(sensPct / 100.0f, 0.0f, 1.0f);
        changed = true;
      }
      ui::Hint("Higher values capture quieter notes and subtler transients");

      // Minimum note length: Free | 1/32 | 1/16 | 1/8
      ui::FormLabelFit(i18n::tr("Min note"), col, P.textDim);
      const char* minLabels[4] = {i18n::tr("Free"), "1/32", "1/16", "1/8"};
      int minIdx = static_cast<int>(g.opts.minNoteLen);
      if (ui::Segmented("##s2mmin", minLabels, 4, &minIdx, std::floor((ctrlW - 6.0f) / 4.0f))) {
        g.opts.minNoteLen = static_cast<a2m::MinNoteLen>(minIdx);
        changed = true;
      }
      ui::Hint("Drops ghost notes shorter than this duration");

      // Quantize grid: Off | 1/16 | 1/8 | 1/4
      ui::FormLabelFit(i18n::tr("Quantize"), col, P.textDim);
      const char* qLabels[4] = {i18n::tr("Off"), "1/16", "1/8", "1/4"};
      int qIdx = static_cast<int>(g.opts.quantize);
      if (ui::Segmented("##s2mq", qLabels, 4, &qIdx, std::floor((ctrlW - 6.0f) / 4.0f))) {
        g.opts.quantize = static_cast<a2m::QuantizeGrid>(qIdx);
        changed = true;
      }
      ui::Hint("Snaps extracted note starts and lengths to the musical grid");

      if (g.opts.mode == a2m::Mode::Rhythm) {
        // Rhythm mapping: Single pitch vs 3-Band Kick / Snare / Hat
        ui::FormLabelFit(i18n::tr("Mapping"), col, P.textDim);
        const char* mapLabels[2] = {i18n::tr("Single pitch"), i18n::tr("3-Band (Kick / Snare / Hat)")};
        int mapIdx = g.opts.rhythmThreeBand ? 1 : 0;
        if (ui::Segmented("##s2mrmap", mapLabels, 2, &mapIdx, std::floor((ctrlW - 2.0f) / 2.0f))) {
          g.opts.rhythmThreeBand = (mapIdx == 1);
          changed = true;
        }
        ui::Hint("Map all hits to one note, or split by frequency into Kick (C2), Snare (D2) and Hi-Hat (F#2)");

        if (!g.opts.rhythmThreeBand) {
          ui::FormLabelFit(i18n::tr("Drum pitch"), col, P.textDim);
          drawPitchCombo("##s2mrpitch", &g.opts.rhythmPitch, 24, 96, 110.0f, changed);
          ui::Hint("MIDI note assigned to every detected percussive hit");
        }
      } else {
        // Pitch range (Min .. Max)
        ui::FormLabelFit(i18n::tr("Pitch range"), col, P.textDim);
        const float halfW = 104.0f;
        drawPitchCombo("##s2mpmin", &g.opts.minPitch, 24, 96, halfW, changed);
        if (g.opts.minPitch > g.opts.maxPitch - 12) g.opts.maxPitch = std::min(120, g.opts.minPitch + 12);
        ImGui::SameLine(0, theme::kS2);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("to"));
        ImGui::SameLine(0, theme::kS2);
        drawPitchCombo("##s2mpmax", &g.opts.maxPitch, 36, 120, halfW, changed);
        if (g.opts.maxPitch < g.opts.minPitch + 12) g.opts.minPitch = std::max(24, g.opts.maxPitch - 12);
        ui::Hint("Limit note detection to this pitch range");

        // Scale snap: Root + Scale
        ui::FormLabelFit(i18n::tr("Scale snap"), col, P.textDim);
        const auto& sc = tools::scales();
        const int curScale = gl::clampSafe(g.opts.scaleIndex, 0, static_cast<int>(sc.size()) - 1);
        const float keyW = 74.0f;
        const float scaleW = std::max(140.0f, ctrlW - keyW - theme::kS2);
        ImGui::BeginDisabled(curScale == 0);
        if (ui::BeginCombo("##s2mroot", kKeyNames[((g.opts.scaleRoot % 12) + 12) % 12], keyW)) {
          for (int k = 0; k < 12; ++k) {
            if (ImGui::Selectable(kKeyNames[k], k == g.opts.scaleRoot)) {
              g.opts.scaleRoot = k;
              changed = true;
            }
          }
          ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0, theme::kS2);
        if (ui::BeginCombo("##s2mscale", i18n::tr(sc[static_cast<size_t>(curScale)].name), scaleW)) {
          for (size_t i = 0; i < sc.size(); ++i) {
            if (ImGui::Selectable(i18n::tr(sc[i].name), static_cast<int>(i) == curScale)) {
              g.opts.scaleIndex = static_cast<int>(i);
              changed = true;
            }
          }
          ImGui::EndCombo();
        }
        ui::Hint("Snap detected pitches to a musical key and scale (Chromatic keeps every semitone)");

        if (g.opts.mode == a2m::Mode::Melody) {
          ImGui::SetCursorPosX(col);  // the fields' left edge
          if (ImGui::Checkbox(i18n::tr("Capture fine pitch and vibrato"), &g.opts.captureFinePitch)) changed = true;
          ui::Hint("Store sub-semitone tuning in note fine pitch and pitch-bend contours");
        }
      }

      ui::EndSection();

      if (changed) markDirty(a);

      ImGui::Dummy(ImVec2(0, theme::kS2));

      // ---- Output target section ----
      ui::BeginSection("OUTPUT", kDlgW);

      ui::FormLabelFit(i18n::tr("Channel"), col, P.textDim);
      std::string chPreview;
      if (g.targetChannel == a2m::TargetChannel::NewInstrument) {
        chPreview = i18n::tr("New instrument channel");
      } else if (g.targetChannel == a2m::TargetChannel::CurrentChannel) {
        const Channel* srcCh = s.channel(g.channelId);
        chPreview = std::string(i18n::tr("Current channel")) + (srcCh ? (" (" + srcCh->name + ")") : "");
      } else {
        const Channel* ex = s.channel(g.existingChannel);
        chPreview = ex ? ex->name : std::string(i18n::tr("Existing channel"));
      }
      if (ui::BeginCombo("##s2mtch", chPreview.c_str(), ctrlW)) {
        if (ImGui::Selectable(i18n::tr("New instrument channel"), g.targetChannel == a2m::TargetChannel::NewInstrument)) {
          g.targetChannel = a2m::TargetChannel::NewInstrument;
        }
        if (const Channel* srcCh = s.channel(g.channelId)) {
          const std::string curLbl = std::string(i18n::tr("Current channel")) + " (" + srcCh->name + ")";
          if (ImGui::Selectable(curLbl.c_str(), g.targetChannel == a2m::TargetChannel::CurrentChannel)) {
            g.targetChannel = a2m::TargetChannel::CurrentChannel;
          }
        }
        if (!s.channels.empty()) {
          ImGui::Separator();
          for (const Channel& ch : s.channels) {
            ImGui::PushID(static_cast<int>(ch.id));
            const bool sel = (g.targetChannel == a2m::TargetChannel::ExistingChannel && g.existingChannel == ch.id);
            if (ImGui::Selectable(ch.name.c_str(), sel)) {
              g.targetChannel = a2m::TargetChannel::ExistingChannel;
              g.existingChannel = ch.id;
            }
            ImGui::PopID();
          }
        }
        ImGui::EndCombo();
      }
      ui::Hint("Choose which instrument channel receives the extracted MIDI notes");

      ui::FormLabelFit(i18n::tr("Pattern"), col, P.textDim);
      const char* patLabels[2] = {i18n::tr("Current pattern"), i18n::tr("New pattern")};
      int patIdx = static_cast<int>(g.targetPattern);
      if (ui::Segmented("##s2mtpat", patLabels, 2, &patIdx, std::floor((ctrlW - 2.0f) / 2.0f))) {
        g.targetPattern = static_cast<a2m::TargetPattern>(patIdx);
      }
      ui::Hint("Write MIDI into the active pattern or create a new pattern sized to the sample");

      ImGui::SetCursorPosX(col);  // the fields' left edge
      ImGui::Checkbox(i18n::tr("Open in Piano Roll"), &g.openPianoRoll);
      ui::Hint("Open and focus the Piano Roll on the extracted MIDI notes right away");

      ui::EndSection();
    }

    ui::EndDialogBody();

    // ---- Footer: Audition + Play Source on left, Cancel + Send to Piano Roll on right ----
    const bool ready = g.hasResult && !g.result.notes.empty() && !g.analyzing && g.loadError.empty();
    const bool canSource = g.sourcePreviewSample != nullptr && g.loadError.empty();
    const float cancelW = 84.0f;
    const float sendW = std::max(156.0f, ui::TextButtonWidth("Send to Piano Roll"));
    const float audW = std::max(114.0f, ui::TextButtonWidth("Audition MIDI"));
    const float srcW = std::max(102.0f, ui::TextButtonWidth("Play source"));

    ui::DialogFooter(kDlgW);
    const float footerStartX = ImGui::GetCursorPosX();  // for the two at the right; these start at the panels' left edge
    ImGui::SetCursorPosX(ImGui::GetCursorStartPos().x);

    ImGui::BeginDisabled(!ready);
    const bool midiPlaying = (g.auditionKind == 1);
    if (ui::TextButton(midiPlaying ? "Stop MIDI" : "Audition MIDI", midiPlaying, audW,
                       "Play back the extracted MIDI notes to check accuracy before sending")) {
      if (midiPlaying) {
        stopAudition(a);
      } else {
        if (a.engine.playing()) a.engine.stop();
        if (!g.midiPreviewSample) {
          g.midiPreviewSample = a2m::synthesizePreview(g.result.notes, g.opts, a.engine.sampleRate());
        }
        if (g.midiPreviewSample && g.midiPreviewSample->frames() > 0) {
          a.engine.preview(g.midiPreviewSample, true);
          g.auditionKind = 1;
          g.auditionStart = a.now;
          g.auditionDuration = g.result.durationSec > 0.0 ? g.result.durationSec : g.midiPreviewSample->seconds();
        }
      }
    }
    ImGui::EndDisabled();

    ImGui::SameLine(0, theme::kS2);
    ImGui::BeginDisabled(!canSource);
    const bool srcPlaying = (g.auditionKind == 2);
    if (ui::TextButton(srcPlaying ? "Stop source" : "Play source", srcPlaying, srcW,
                       "Play the original sample to compare against the extracted MIDI")) {
      if (srcPlaying) {
        stopAudition(a);
      } else {
        if (a.engine.playing()) a.engine.stop();
        a.engine.preview(g.sourcePreviewSample, true);
        g.auditionKind = 2;
        g.auditionStart = a.now;
        g.auditionDuration = g.sourcePreviewSample->seconds();
      }
    }
    ImGui::EndDisabled();

    const float rightStart = footerStartX + kDlgW - (cancelW + theme::kS2 + sendW);
    ImGui::SameLine();
    if (rightStart > ImGui::GetCursorPosX()) ImGui::SetCursorPosX(rightStart);
    if (ui::TextButton("Cancel", false, cancelW)) closeDialog(a);
    ImGui::SameLine(0, theme::kS2);
    if (ui::PrimaryButton("Send to Piano Roll", sendW, "Write extracted MIDI notes in one undo step and open Piano Roll", ready)) {
      applyResult(a);
    }
  }
  ImGui::End();

  if (!keepOpen) closeDialog(a);
}

void shutdown() {
  cancelJob();
  cancelSpecJob();
  if (g.job.valid()) g.job.wait();
  if (g.specLayer.job.valid()) g.specLayer.job.wait();
  g.specLayer.img.db.clear();
  g.specAudio.reset();
  g.input.reset();
  g.sourcePreviewSample.reset();
  g.midiPreviewSample.reset();
}

bool devCommand(App& a, const std::vector<std::string>& args, int frame) {
  const std::string cmd = args.empty() ? "state" : args[0];
  if (cmd == "open" && args.size() >= 2) {
    openForClip(a, static_cast<ObjectId>(std::strtoul(args[1].c_str(), nullptr, 10)));
  } else if (cmd == "openchan" && args.size() >= 2) {
    openForChannel(a, static_cast<ObjectId>(std::strtoul(args[1].c_str(), nullptr, 10)));
  } else if (cmd == "mode" && args.size() >= 2) {
    if (args[1] == "chords") g.opts.mode = a2m::Mode::Chords;
    else if (args[1] == "rhythm") g.opts.mode = a2m::Mode::Rhythm;
    else g.opts.mode = a2m::Mode::Melody;
    markDirty(a);
  } else if (cmd == "sens" && args.size() >= 2) {
    g.opts.sensitivity = std::clamp(static_cast<float>(std::atof(args[1].c_str())), 0.0f, 1.0f);
    markDirty(a);
  } else if (cmd == "minnote" && args.size() >= 2) {
    if (args[1] == "free") g.opts.minNoteLen = a2m::MinNoteLen::Free;
    else if (args[1] == "32") g.opts.minNoteLen = a2m::MinNoteLen::ThirtySecond;
    else if (args[1] == "8") g.opts.minNoteLen = a2m::MinNoteLen::Eighth;
    else g.opts.minNoteLen = a2m::MinNoteLen::Sixteenth;
    markDirty(a);
  } else if (cmd == "quantize" && args.size() >= 2) {
    if (args[1] == "16") g.opts.quantize = a2m::QuantizeGrid::Sixteenth;
    else if (args[1] == "8") g.opts.quantize = a2m::QuantizeGrid::Eighth;
    else if (args[1] == "4") g.opts.quantize = a2m::QuantizeGrid::Quarter;
    else g.opts.quantize = a2m::QuantizeGrid::Off;
    markDirty(a);
  } else if (cmd == "threeband" && args.size() >= 2) {
    g.opts.rhythmThreeBand = (args[1] != "0");
    markDirty(a);
  } else if (cmd == "target" && args.size() >= 2) {
    g.targetChannel = (args[1] == "current") ? a2m::TargetChannel::CurrentChannel : a2m::TargetChannel::NewInstrument;
  } else if (cmd == "pattern" && args.size() >= 2) {
    g.targetPattern = (args[1] == "new") ? a2m::TargetPattern::NewPattern : a2m::TargetPattern::CurrentPattern;
  } else if (cmd == "wait") {
    if (g.job.valid()) g.job.wait();
    pollAnalysis(a);
    if (g.job.valid()) g.job.wait();
    pollAnalysis(a);
    if (g.specLayer.job.valid()) g.specLayer.job.wait();
  } else if (cmd == "waitspec") {
    if (g.specLayer.job.valid()) g.specLayer.job.wait();
  } else if (cmd == "apply") {
    if (g.job.valid()) g.job.wait();
    pollAnalysis(a);
    applyResult(a);
  } else if (cmd == "close") {
    closeDialog(a);
  } else {
    std::printf(
        "s2m state frame %d: open %d mode %s notes %zu lo %d hi %d analyzing %d specTex %u spec %dx%d uploads %d err \"%s\" last \"%s\"\n",
        frame, g.open ? 1 : 0, a2m::modeName(g.opts.mode), g.result.notes.size(), g.result.lowestPitch, g.result.highestPitch,
        g.analyzing ? 1 : 0, g.specLayer.tex, g.specLayer.texW, g.specLayer.texH, g.specLayer.uploads, g.loadError.c_str(),
        g.devLast.c_str());
    std::fflush(stdout);
  }
  return true;
}

}  // namespace gl::s2mui
