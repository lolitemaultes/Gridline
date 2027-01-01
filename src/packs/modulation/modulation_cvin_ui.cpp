// Gridline — "modulation" pack: Voltage In's editor, Voltage Out's interface section, the
// voltage calibration window and clock follow (K-170). See cv.h.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include "../../core/I18n.h"
#include "../../core/Params.h"
#include "../edison/edison.h"
#include "../models/b21_ui.h"
#include "../synths/hdr_parts.h"
#include "cv.h"
#include "modulation.h"
#include "modulation_dsp.h"
#include "modulation_editors.h"
#include "modulation_skin.h"
#include "modulation_ui.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::modulation {

using dusk::Canvas;
namespace lg = dusk::lg;
namespace b21 = models::b21;

namespace {

double nowSec() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

const CvInMonitor* monitorOf(const App& a, ObjectId ch) {
  auto rt = a.builder.channelRuntime(ch);
  return rt && rt->gen ? dynamic_cast<const CvInMonitor*>(rt->gen.get()) : nullptr;
}
CvOutTester* testerOf(const App& a, ObjectId ch) {
  auto rt = a.builder.channelRuntime(ch);
  return rt && rt->gen ? dynamic_cast<CvOutTester*>(rt->gen.get()) : nullptr;
}

std::string noteText(double pitch) {
  if (pitch < 0) return "--";
  const int k = std::clamp(static_cast<int>(std::lround(pitch)), 0, 127);
  const int cents = static_cast<int>(std::lround((pitch - k) * 100.0));
  char buf[32];
  if (cents == 0) std::snprintf(buf, sizeof buf, "%s", w::noteName(k).c_str());
  else std::snprintf(buf, sizeof buf, "%s %+dc", w::noteName(k).c_str(), cents);
  return buf;
}

// Device names the calibration is stored under (this computer only).
std::string outputDeviceName(const App& a) {
  if (a.asio.active) return "asio:" + a.asio.driver;
  return a.audioDevice.empty() ? "default" : a.audioDevice;
}
std::string inputDeviceName(const App& a) {
  if (a.asio.active) return "asio:" + a.asio.driver;
  return a.audioInputDevice.empty() || a.audioInputDevice == "*" ? "default" : a.audioInputDevice;
}

// ------------------------------------------------------------------ calibration state
enum class CalMode { Coupling, RoundTrip, Tuner };
struct CalRun {
  bool open = false;
  ObjectId outCh = kNoId;  // Voltage Out channel
  int outSide = 0;
  ObjectId inCh = kNoId;   // Voltage In channel (reads the device inputs)
  int input = 0;           // device input, 0-based
  bool confirmed = false;  // the user says the output is not patched to speakers
  int tab = 0;
  // running
  bool running = false;
  CalMode mode = CalMode::Coupling;
  double t0 = 0;
  int step = -1;
  std::vector<double> steps;   // volts sent, per step
  std::vector<double> meas;    // measured per step (volts or Hz)
  std::vector<double> ts, vs;  // coupling samples
  double acc = 0;
  int accN = 0;
  size_t tapFrom = 0;
  std::string status;
  // results
  CouplingResult coupling;
  bool haveCoupling = false;
  LineFit round;
  bool haveRound = false;
  TunerFit tuner;
  bool haveTuner = false;
  CvCal oldOut;
};
CalRun& cal() {
  static CalRun r;
  return r;
}
bool storeLoaded = false;
std::string storePath(const App& a) { return a.configDir() + "/cv_calibration.json"; }

void saveStore(App& a, const CalStore& s) {
  setCalStore(s);
  if (!s.save(storePath(a))) a.notify(i18n::tr("Could not save the voltage calibration"), true);
  a.syncEngine();  // the plugins pick up the new numbers
}

void stopRun(App& a) {
  CalRun& r = cal();
  if (CvOutTester* t = testerOf(a, r.outCh)) t->clearTest();
  if (r.mode == CalMode::Tuner) a.engine.setInputTap(-1, false);
  r.running = false;
}

constexpr double kStepSec = 0.6;  // each round-trip / tuner step: settle, then measure the second half

void startRun(App& a, CalMode m) {
  CalRun& r = cal();
  r.running = true;
  r.mode = m;
  r.t0 = nowSec();
  r.step = -1;
  r.meas.clear();
  r.ts.clear();
  r.vs.clear();
  r.acc = 0;
  r.accN = 0;
  r.oldOut = CvCal{};
  const Channel* oc = a.doc.song().channel(r.outCh);
  const int range = oc ? static_cast<int>(std::lround(oc->plugin.params.size() > CvRange ? oc->plugin.params[CvRange] : 0)) : 0;
  const double lo = rangeMin(range), hi = rangeMax(range);
  r.steps.clear();
  if (m == CalMode::RoundTrip) {
    for (double v : {-2.0, -1.0, 0.0, 1.0, 2.0, 3.0, 4.0, 5.0})
      if (v >= lo && v <= hi) r.steps.push_back(v);
  } else if (m == CalMode::Tuner) {
    const double vpo = oc && oc->plugin.params.size() > CvPitchScale && oc->plugin.params[CvPitchScale] >= 0.5f ? 1.2 : 1.0;
    for (int k = 0; k < 4; ++k)
      if (k * vpo <= hi) r.steps.push_back(k * vpo);
    r.oldOut = calStoreCopy().get(calKey(false, calOutputDevice(), cvOutputChannel(false, 0, r.outSide)));
    a.engine.setInputTap(r.input, false);
    r.tapFrom = a.engine.inputTap().written();
  } else {
    r.steps.assign(1, std::min(5.0, hi));
  }
  r.status = i18n::tr("Running...");
}

// One frame of a running check (UI thread).
void tickRun(App& a) {
  CalRun& r = cal();
  if (!r.running) return;
  CvOutTester* out = testerOf(a, r.outCh);
  const CvInMonitor* in = monitorOf(a, r.inCh);
  if (!out || (r.mode != CalMode::Tuner && !in)) {
    stopRun(a);
    r.status = i18n::tr("Stopped: the Voltage Out or Voltage In channel is gone.");
    return;
  }
  const double t = nowSec() - r.t0;
  if (r.mode == CalMode::Coupling) {
    out->setTest(r.outSide, r.steps[0]);
    if (t > 0.25) {  // the step starts after a quarter second at 0 V
      r.ts.push_back(t - 0.25);
      r.vs.push_back(in->deviceVolts(r.input));
    } else {
      out->setTest(r.outSide, 0.0);
    }
    if (t > 2.75) {
      r.coupling = analyseCoupling(r.ts, r.vs);
      r.haveCoupling = true;
      stopRun(a);
      r.status = !r.coupling.ok ? i18n::tr("Nothing arrived at the input: check the cable and the input choice.")
                 : r.coupling.dcCoupled ? i18n::tr("Steady voltages pass: this path is DC-coupled.")
                                        : i18n::tr("The voltage fades away: this path blocks steady voltages (AC-coupled).");
    }
    return;
  }
  const int step = static_cast<int>(t / kStepSec);
  if (step != r.step) {  // close the previous step
    if (r.step >= 0 && r.step < static_cast<int>(r.steps.size())) {
      if (r.mode == CalMode::RoundTrip) {
        r.meas.push_back(r.accN > 0 ? r.acc / r.accN : 0.0);
      } else {
        // Tuner: the second half of the step's input audio, through the pitch detector.
        const auto& ring = a.engine.inputTap();
        const size_t end = ring.written();
        const size_t half = static_cast<size_t>(kStepSec * 0.5 * a.engine.sampleRate());
        size_t from = end > half ? end - half : 0;
        from = std::max(from, r.tapFrom);
        edison::Audio au = edison::makeAudio(a.engine.sampleRate(), 1, static_cast<int64_t>(end - from));
        std::vector<uint8_t> play(au.L.size());
        size_t got = ring.read(from, au.L.size(), au.L.data(), au.R.data(), play.data());
        au.resize(static_cast<int64_t>(got));
        const edison::PitchInfo pi = edison::detectPitch(au, edison::Range{0, au.frames()});
        r.meas.push_back(pi.confidence > 0.5 ? pi.hz : 0.0);
      }
    }
    r.step = step;
    r.acc = 0;
    r.accN = 0;
    if (step >= static_cast<int>(r.steps.size())) {
      std::vector<double> x(r.steps.begin(), r.steps.begin() + static_cast<long>(std::min(r.steps.size(), r.meas.size())));
      if (r.mode == CalMode::RoundTrip) {
        r.round = fitLine(x, r.meas);
        r.haveRound = r.round.ok;
        r.status = r.round.ok ? i18n::tr("Round trip measured. Apply stores it for this input.") : i18n::tr("No usable readings: check the cable.");
      } else {
        const Channel* oc = a.doc.song().channel(r.outCh);
        const double vpo = oc && oc->plugin.params.size() > CvPitchScale && oc->plugin.params[CvPitchScale] >= 0.5f ? 1.2 : 1.0;
        r.tuner = fitTuner(x, r.meas, vpo);
        r.haveTuner = r.tuner.ok;
        r.status = r.tuner.ok ? i18n::tr("Tuning measured. Apply stores it for this output.")
                              : i18n::tr("No clear pitch: route the oscillator's audio to the chosen input.");
      }
      stopRun(a);
      return;
    }
  }
  out->setTest(r.outSide, r.steps[static_cast<size_t>(step)]);
  if (r.mode == CalMode::RoundTrip && t - step * kStepSec > kStepSec * 0.5) {
    r.acc += in->deviceVolts(r.input);
    ++r.accN;
  }
}

// ------------------------------------------------------------------ calibration window
void channelCombo(App& a, const char* id, const char* type, ObjectId& sel, float width) {
  const Song& s = a.doc.song();
  const Channel* cur = s.channel(sel);
  if (cur && cur->plugin.type != type) cur = nullptr, sel = kNoId;
  if (!cur)
    for (const auto& c : s.channels)
      if (c.plugin.type == type) {
        sel = c.id;
        cur = &c;
        break;
      }
  if (ui::BeginCombo(id, cur ? cur->name.c_str() : i18n::tr("None in this project"), width)) {
    for (const auto& c : s.channels)
      if (c.plugin.type == type && ImGui::Selectable((c.name + "##" + std::to_string(c.id)).c_str(), c.id == sel)) sel = c.id;
    ImGui::EndCombo();
  }
}

void drawCalibration(App& a) {
  CalRun& r = cal();
  if (!r.open) {
    if (r.running) stopRun(a);
    return;
  }
  ImGui::SetNextWindowSize(ImVec2(560, 0), ImGuiCond_Always);
  const std::string title = ui::windowTitle("Voltage calibration");
  if (!ImGui::Begin(title.c_str(), &r.open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
    ImGui::End();
    return;
  }
  ui::KeepWindowInViewport();
  const theme::Palette& P = theme::pal();
  ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
  ImGui::TextColored(theme::vec(P.textDim), "%s",
                     i18n::tr("Calibration needs a DC-coupled audio interface. It is stored on this computer for this "
                              "audio device, never in the project."));
  ImGui::PopTextWrapPos();
  ImGui::Spacing();
  ui::BeginSection(i18n::tr("Patch"));
  const float colW = 220;
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(i18n::tr("Voltage Out"));
  ImGui::SameLine(120);
  channelCombo(a, "##calout", "gl.cvctl", r.outCh, colW);
  ImGui::SameLine();
  {
    const char* sides[2] = {i18n::tr("Left"), i18n::tr("Right")};
    ui::Segmented("##calside", sides, 2, &r.outSide, 70);
  }
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(i18n::tr("Voltage In"));
  ImGui::SameLine(120);
  channelCombo(a, "##calin", "gl.cvin", r.inCh, colW);
  ImGui::SameLine();
  {
    char prev[16];
    std::snprintf(prev, sizeof prev, "In %d", r.input + 1);
    if (ui::BeginCombo("##calinput", prev, 140)) {
      for (int k = 0; k < kCvDeviceIns; ++k) {
        char nm[16];
        std::snprintf(nm, sizeof nm, "In %d", k + 1);
        if (ImGui::Selectable(nm, k == r.input)) r.input = k;
      }
      ImGui::EndCombo();
    }
  }
  ImGui::Checkbox(i18n::tr("The output goes to CV gear or back into an input, never to speakers"), &r.confirmed);
  ui::EndSection();

  const char* tabs[3] = {i18n::tr("Coupling check"), i18n::tr("Round trip"), i18n::tr("Tuner (V/oct)")};
  if (!r.running) ui::TabStrip("##caltabs", tabs, 3, &r.tab);
  else ImGui::TextUnformatted(tabs[r.tab]);
  ImGui::Spacing();
  const bool haveOut = a.doc.song().channel(r.outCh) != nullptr, haveIn = a.doc.song().channel(r.inCh) != nullptr;
  const Channel* oc = a.doc.song().channel(r.outCh);
  const bool outOn = oc && oc->plugin.params.size() > CvEnable && oc->plugin.params[CvEnable] >= 0.5f;
  ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
  if (r.tab == 0)
    ImGui::TextUnformatted(i18n::tr("Patch the output into the input. The output holds 5 V for 2.5 s while Gridline watches the input: "
                                    "a voltage that fades means the output or the input blocks steady voltages."));
  else if (r.tab == 1)
    ImGui::TextUnformatted(i18n::tr("Patch the output into the input. Gridline steps from -2 V to +5 V and fits what comes back, so "
                                    "the input reads what Voltage Out sends."));
  else
    ImGui::TextUnformatted(i18n::tr("Patch the output into an oscillator's pitch input and the oscillator's audio into the chosen "
                                    "input. Gridline sends 0 to 3 octaves and tunes the output's volts per octave."));
  ImGui::PopTextWrapPos();
  const bool needIn = r.tab != 2;
  const bool can = haveOut && outOn && (haveIn || !needIn) && r.confirmed && !r.running;
  ImGui::BeginDisabled(!can);
  if (ui::TextButton(i18n::tr("Run"), false, 90)) startRun(a, r.tab == 0 ? CalMode::Coupling : r.tab == 1 ? CalMode::RoundTrip : CalMode::Tuner);
  ImGui::EndDisabled();
  if (r.running) {
    ImGui::SameLine();
    if (ui::TextButton(i18n::tr("Stop"), false, 90)) {
      stopRun(a);
      r.status = i18n::tr("Stopped.");
    }
  }
  if (!haveOut) ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Add a Voltage Out channel first."));
  else if (!outOn) ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Turn the Voltage Out on first."));
  if (needIn && !haveIn) ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Add a Voltage In channel first."));
  if (!r.status.empty()) ImGui::TextUnformatted(r.status.c_str());

  CalStore store = calStoreCopy();
  const std::string inKey = calKey(true, calInputDevice(), r.input);
  const std::string outKey = calKey(false, calOutputDevice(), cvOutputChannel(false, 0, r.outSide));
  if (r.tab == 0 && r.haveCoupling && r.coupling.ok) {
    ImGui::Text(i18n::tr("Start %.3f V, end %.3f V (%.0f %% held), noise %.1f mV"), r.coupling.startVolts, r.coupling.endVolts,
                r.coupling.held * 100.0, r.coupling.noise * 1000.0);
    if (!r.coupling.dcCoupled)
      ImGui::TextColored(theme::vec(P.danger), "%s", i18n::tr("Gates and held pitches will not work on this path."));
  }
  if (r.tab == 1 && r.haveRound) {
    ImGui::Text(i18n::tr("Gain %.4f, offset %+.1f mV, error %.2f mV"), r.round.gain, r.round.offset * 1000.0, r.round.rmsError * 1000.0);
    if (ui::TextButton(i18n::tr("Apply to this input"), false, 0)) {
      store.set(inKey, CvCal{r.round.gain, r.round.offset, true});
      saveStore(a, store);
      r.haveRound = false;
      r.status = i18n::tr("Input calibration stored.");
    }
  }
  if (r.tab == 2 && r.haveTuner) {
    ImGui::Text(i18n::tr("Measured %.4f octaves per volt"), r.tuner.octavesPerVolt);
    for (size_t k = 0; k < r.tuner.centsBefore.size(); ++k)
      ImGui::Text(i18n::tr("Step %d: %+.1f cents now, %+.1f cents after"), static_cast<int>(k), r.tuner.centsBefore[k], r.tuner.centsAfter[k]);
    if (ui::TextButton(i18n::tr("Apply to this output"), false, 0)) {
      CvCal c = r.oldOut.valid ? r.oldOut : CvCal{};
      c.gain *= r.tuner.gain;
      c.valid = true;
      store.set(outKey, c);
      saveStore(a, store);
      r.haveTuner = false;
      r.status = i18n::tr("Output calibration stored.");
    }
  }
  ImGui::Spacing();
  ui::BeginSection(i18n::tr("Stored on this computer"));
  int shown = 0;
  for (const auto& [k, c] : store.all()) {
    ImGui::PushID(k.c_str());
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%s   %.4f  %+.1f mV", k.c_str(), c.gain, c.offset * 1000.0);
    ImGui::SameLine();
    if (ui::TextButton(i18n::tr("Forget"), false, 0)) {
      CalStore s2 = store;
      s2.erase(k);
      saveStore(a, s2);
      ImGui::PopID();
      break;
    }
    ImGui::PopID();
    ++shown;
  }
  if (shown == 0 && store.all().empty()) ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Nothing calibrated yet."));
  ui::EndSection();
  ImGui::End();
}

// ------------------------------------------------------------------ Play into
// Channels a Voltage In plays (listening on its MIDI output port).
std::vector<const Channel*> listeners(const Song& s, const Channel& me) {
  std::vector<const Channel*> v;
  if (me.midiOutPort < 0) return v;
  for (const auto& c : s.channels)
    if (c.id != me.id && c.midiInPort == me.midiOutPort) v.push_back(&c);
  return v;
}

void playInto(App& a, ObjectId me, ObjectId target) {
  a.doc.editSong(target == kNoId ? "stop playing Voltage In into a channel" : "play Voltage In into a channel", [&](Song& s) {
    Channel* c = s.channel(me);
    if (!c) return;
    if (c->midiOutPort < 0) {  // the lowest port nobody uses
      for (int p = 0; p < 256 && c->midiOutPort < 0; ++p) {
        bool used = false;
        for (const auto& o : s.channels) used = used || o.midiOutPort == p || o.midiInPort == p;
        if (!used) c->midiOutPort = p;
      }
      if (c->midiOutPort < 0) return;
    }
    for (auto& o : s.channels)
      if (o.id != me && o.midiInPort == c->midiOutPort) o.midiInPort = -1;
    if (Channel* t = s.channel(target)) t->midiInPort = c->midiOutPort;
  });
}

}  // namespace

void openCalibration(App& a, ObjectId channel, bool input) {
  (void)a;
  CalRun& r = cal();
  r.open = true;
  if (input) r.inCh = channel;
  else r.outCh = channel;
}
void closeCalibration() { cal().open = false; }  // (drawCalibration stops a run on the next frame)

// ------------------------------------------------------------- Voltage In (round 22, option B)
namespace {
// B2: On and the input's status on the plugin header row; drawn alone (a device chain card) they stay in its
// title band.
bool cvInputOpen(App& a) { return a.engine.inputChannels() > 0 && !(a.audioInputDevice.empty() && !a.asio.active); }
// `brief`: the header's short form (the full sentence is its hint)
const char* cvInStatus(App& a, bool on, bool brief = false) {
  if (!on) return i18n::tr("Input off");
  if (!cvInputOpen(a)) return brief ? i18n::tr("No audio input") : i18n::tr("No audio input: choose one in Settings > Audio");
  return i18n::tr("DC-coupled interface only");
}
pui::HeaderParts cvInHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  const float sw = hdr::textW(cvInStatus(a, pui::paramValue(a, t, CiEnable) >= 0.5, true));
  p.switchesW = hdr::width(sw + hdr::kGap + hdr::toggleW("On"));
  p.switches = [sw](App& a2, const PluginTarget& t2) {
    const bool on = pui::paramValue(a2, t2, CiEnable) >= 0.5, open = cvInputOpen(a2);
    hdr::text(cvInStatus(a2, on, true), sw, on && open, on && !open ? "No audio input: choose one in Settings > Audio" : nullptr);
    hdr::toggle(a2, t2, CiEnable, "On", "Input enabled");
    hdr::end();
  };
  return p;
}
const pui::HeaderPartsReg kCvInHeader("gl.cvin", cvInHeader);
}  // namespace

// 940 x 796 design: the title band (wordmark, tagline, status, On); a header card (Play into, Full scale, Use
// calibration, Calibrate...); Inputs, one row per input (input, range, trim, fine, the live level and volts); Notes
// with the pitch law (volts to the snapped note, cv.h quantisePitch) and the gate with its hysteresis (GateDetector)
// drawn, then gate, pitch, snap, glide and velocity settings; Clock. All 45 parameters have a control.
void cvInEditorB(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  EditTarget e = targetFor(a, t, width);
  constexpr float kW = 940.0f, kH = 796.0f, kM = 14.0f, kG = 10.0f, kIn = 14.0f;
  constexpr const char* kType = "gl.cvin";
  ImGui::PushID(kType);
  // B2: under the plugin header the title band is left out (On and the status are on the header row).
  const bool hdr = pui::headerDrawn(t);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  lg::traceCanvas(cv);
  const auto& C = cv.c;
  const ImU32 fam = k401fx::familyColour(kType);
  const ImU32 inCol = theme::litRole(theme::role::kPlay), noteCol = fam, gateCol = theme::litRole(theme::role::kSnap),
              clkCol = theme::litRole(theme::role::kDraw);
  const CvInMonitor* mon = monitorOf(a, t.owner);
  auto prm = [&](int k, float d) { return static_cast<size_t>(k) < sp->params.size() ? sp->params[static_cast<size_t>(k)] : d; };
  const bool on = prm(CiEnable, 1) >= 0.5f;
  const bool inputOpen = a.engine.inputChannels() > 0 && !(a.audioInputDevice.empty() && !a.asio.active);
  if (!hdr) {
    hdr::noteOwnBand(kType);
    k401fx::titleBand(a, cv, kType, kW, 330);
    const float tw = 70;
    lg::toggle(a, t, cv, CiEnable, kW - kM - tw, 8, tw, 24, "On", C.led, false, "enabled");
    lg::textRight(cv, nullptr, 10.5f, kW - kM - tw - 10, 13, on && inputOpen ? C.textDim : C.textFaint, cvInStatus(a, on));
  }
  const float W = kW - 2 * kM;
  auto caption = [&](float x, float y, const char* s) { lg::text(cv, app().fontBold, lg::kFCap, x, y, C.textDim, lg::upper(i18n::tr(s)).c_str()); };
  // ---- Header: play into, full scale, calibration
  float y = 54;
  {
    lg::card(cv, "header", kM, y, W, 70);
    const float q = (W - 2 * kIn - 3 * kG) / 4.0f, ix = kM + kIn, cy = y + 12, ry = cy + 18;
    caption(ix, cy, "Play into");
    {
      const Song& s = a.doc.song();
      const Channel* me = s.channel(t.owner);
      std::string cur = i18n::tr("Nothing");
      std::vector<const Channel*> ls;
      if (me) {
        ls = listeners(s, *me);
        cur = ls.empty() ? i18n::tr("Nothing") : ls.size() == 1 ? ls[0]->name : i18n::plural(static_cast<long>(ls.size()), "%d channel", "%d channels");
      }
      if (lg::field(cv, "##playinto", ix, ry, q, lg::kCtl, cur.c_str(), true, 0, "The channel Voltage In's notes play on (pitch and gate inputs)") && me)
        ImGui::OpenPopup("##pip");
      if (me && ImGui::BeginPopup("##pip")) {
        if (ImGui::MenuItem(i18n::tr("Nothing"), nullptr, ls.empty())) playInto(a, me->id, kNoId);
        ImGui::Separator();
        for (const auto& c : s.channels) {
          if (c.id == me->id || c.plugin.type == "gl.cvin") continue;
          const bool lit = std::find(ls.begin(), ls.end(), &c) != ls.end();
          if (ImGui::MenuItem((c.name + "##" + std::to_string(c.id)).c_str(), nullptr, lit)) playInto(a, me->id, c.id);
        }
        ImGui::EndPopup();
      }
    }
    caption(ix + q + kG, cy, "Full scale");
    lg::valueBar(a, t, cv, CiFullScale, ix + q + kG, ry, q, lg::kCtl, "", fam, [](double v) { return b21::fmt("%.2f V", v); });
    lg::toggle(a, t, cv, CiUseCal, ix + 2 * (q + kG), ry, q, lg::kCtl, "Use calibration", C.led, false, "use cal");
    if (lg::button(cv, "##cal", ix + 3 * (q + kG), ry, q, lg::kCtl, "Calibrate...", false,
                   "Open the voltage calibration window (coupling check, round trip, tuner)"))
      openCalibration(a, t.owner, true);
    y += 70 + kG;
  }
  // ---- Inputs: one row each
  {
    const float rh = 32, h = 40 + 18 + 6 * rh;
    lg::card(cv, "inputs", kM, y, W, h, "Inputs", inCol);
    const float nameW = 72, wIn = 120, wRg = 120, wTr = 110, wFi = 90, wNow = 90;
    const float x0 = kM + kIn + nameW + kG, x1 = x0 + wIn + kG, x2 = x1 + wRg + kG, x3 = x2 + wTr + kG, x4 = x3 + wFi + kG;
    const float x5 = kM + W - kIn - wNow, wLv = x5 - kG - x4;
    const float cy = y + 34;
    caption(x0, cy, "Input");
    caption(x1, cy, "Range");
    caption(x2, cy, C_("input gain", "Trim"));
    caption(x3, cy, "Fine");
    caption(x4, cy, "Level");
    caption(x5, cy, "Now");
    static const char* const kSlot[kCvInputs] = {"Pitch", "Gate", "CV A", "CV B", "CV C", "CV D"};
    for (int s = 0; s < kCvInputs; ++s) {
      ImGui::PushID(s);
      const float ry = y + 52 + static_cast<float>(s) * rh;
      const bool used = static_cast<int>(prm(cvInParam(s, CfSource), 0) + 0.5f) > 0;
      lg::textInRow(cv, app().fontBold, lg::kFBody, kM + kIn, ry, lg::kCtl, used ? C.text : C.textDim, i18n::tr(kSlot[s]));  // level with its fields
      lg::combo(a, t, cv, cvInParam(s, CfSource), x0, ry, wIn, lg::kCtl, "");
      lg::combo(a, t, cv, cvInParam(s, CfRange), x1, ry, wRg, lg::kCtl, "");
      lg::valueBar(a, t, cv, cvInParam(s, CfOffset), x2, ry, wTr, lg::kCtl, "", inCol, [](double v) { return b21::fmt("%+.2f mV", v); });
      lg::valueBar(a, t, cv, cvInParam(s, CfScale), x3, ry, wFi, lg::kCtl, "", inCol, [](double v) { return b21::fmt("%+.1f%%", v); });
      const int range = std::clamp(static_cast<int>(prm(cvInParam(s, CfRange), 0) + 0.5f), 0, 2);
      const double v = mon && used ? mon->slotVolts(s) : 0.0, lo = rangeMin(range), hi = rangeMax(range);
      {
        const ImVec2 p0 = cv.p(x4, ry + 8), p1 = cv.p(x4 + wLv, ry + 18);
        cv.dl->AddRectFilled(p0, p1, C.fieldBg, cv.d(3));
        cv.dl->AddRect(p0, p1, C.fieldBorder, cv.d(3), 0, 1.0f);
        auto X = [&](double q) { return p0.x + cv.d(2) + static_cast<float>((gl::clampSafe(q, lo, hi) - lo) / (hi - lo)) * (p1.x - p0.x - cv.d(4)); };
        const float z = X(gl::clampSafe(0.0, lo, hi)), xv = X(v);
        cv.dl->AddLine(ImVec2(z, p0.y + 2), ImVec2(z, p1.y - 2), C.gridLine, 1.0f);
        if (used) cv.dl->AddRectFilled(ImVec2(std::min(z, xv), p0.y + cv.d(2)), ImVec2(std::max(z, xv) + cv.d(1.5f), p1.y - cv.d(2)), theme::withAlpha(inCol, 0.8f), cv.d(2));
      }
      const std::string nowS = used ? b21::fmt("%+.2f V", v) : std::string("--");
      dusk::readout(cv, x5, ry, wNow, lg::kCtl, "", nowS.c_str(), 0, 0, false, used ? inCol : C.textFaint);
      ImGui::PopID();
    }
    y += h + kG;
  }
  // ---- Notes (with the pitch law and the gate drawn) and Clock
  const float nw = 600, h = kH - kM - y;
  {
    lg::card(cv, "notes", kM, y, nw, h, C_("musical notes", "Notes"), noteCol, i18n::tr("one audio block after the input"));
    const float ix = kM + kIn, iw = nw - 2 * kIn, gw = (iw - kG) / 2.0f, gy = y + 34, gh = 90;
    // Pitch law: the note for -1 .. +1 V around 0 V, snapped as set.
    {
      const auto pw = dusk::well(cv, ix, gy, gw, gh);
      const ImVec2 p0 = pw.first, p1 = pw.second;
      const double vpo = prm(CiPitchScale, 0) >= 0.5f ? 1.2 : 1.0, zero = prm(CiZeroNote, 60);
      const int mode = static_cast<int>(prm(CiQuantise, 1) + 0.5f), root = static_cast<int>(prm(CiRoot, 0) + 0.5f);
      const auto& sc = scales();
      const int si = gl::clampSafe(static_cast<int>(prm(CiScale, 1) + 0.5f), 0, static_cast<int>(sc.size()) - 1);
      const unsigned mask = sc.empty() ? 0u : sc[static_cast<size_t>(si)].mask;
      const double n0 = voltsToPitch(-1.0, vpo, zero), n1 = voltsToPitch(1.0, vpo, zero);
      const float ix0 = p0.x + cv.d(4), ix1 = p1.x - cv.d(4), iy0 = p0.y + cv.d(16), iy1 = p1.y - cv.d(16);
      auto X = [&](double v) { return ix0 + static_cast<float>((v + 1.0) / 2.0) * (ix1 - ix0); };
      auto Y = [&](double n) { return iy1 - static_cast<float>((n - (n0 - 1)) / (n1 - n0 + 2)) * (iy1 - iy0); };
      for (int k = 1; k < 4; ++k) {
        const float yy = p0.y + (p1.y - p0.y) * static_cast<float>(k) / 4.0f, xx = p0.x + (p1.x - p0.x) * static_cast<float>(k) / 4.0f;
        cv.dl->AddLine(ImVec2(p0.x + 1, yy), ImVec2(p1.x - 1, yy), C.gridSub, 1.0f);
        cv.dl->AddLine(ImVec2(xx, p0.y + 1), ImVec2(xx, p1.y - 1), C.gridSub, 1.0f);
      }
      cv.dl->AddLine(ImVec2(X(-1), Y(n0)), ImVec2(X(1), Y(n1)), theme::withAlpha(C.textDim, 0.6f), 1.0f);
      constexpr int kN = 240;
      ImVec2 pts[kN + 1];
      for (int i = 0; i <= kN; ++i) {
        const double v = -1.0 + 2.0 * i / kN;
        pts[i] = ImVec2(X(v), Y(quantisePitch(voltsToPitch(v, vpo, zero), mode, mask, root)));
      }
      dusk::glowPoly(cv.dl, pts, kN + 1, noteCol, cv.d(1.6f), C.dark);
      if (mon && mon->gate() && mon->note() >= 0) {
        const double n = mon->note(), v = pitchToVolts(n, vpo, zero);
        if (v >= -1.0 && v <= 1.0) dusk::glowDot(cv.dl, ImVec2(X(v), Y(n)), cv.d(3.4f), C.textHi, C.dark);
      }
      b21::axisText(cv, ImVec2(p0.x + cv.d(6), p0.y + cv.d(3)), i18n::tr("note"), -1);
      b21::axisText(cv, ImVec2(p1.x - cv.d(6), p1.y - cv.d(15)), i18n::tr("-1 V to +1 V"), 1);
      b21::hintOver(a, cv, ix, gy, gw, gh, "The note each pitch voltage plays, snapped as set (Note at 0 V, pitch scale, snap, scale, root)");
    }
    // Gate: a test input and the gate it opens, with the threshold and hysteresis; the pad sets them.
    {
      const float gx = ix + gw + kG;
      const auto pw = dusk::well(cv, gx, gy, gw, gh);
      const ImVec2 p0 = pw.first, p1 = pw.second;
      const double th = prm(CiThreshold, 1.5f), hy = prm(CiHysteresis, 0.25f);
      const double top = std::max(5.0, std::ceil(th + hy + 1.0));
      const float ix0 = p0.x + cv.d(3), ix1 = p1.x - cv.d(3), iy0 = p0.y + cv.d(16), iy1 = p1.y - cv.d(4);
      auto Y = [&](double v) { return iy1 - static_cast<float>(std::clamp(v / top, 0.0, 1.0)) * (iy1 - iy0); };
      constexpr int kN = 300;
      ImVec2 vin[kN], gate[kN];
      GateDetector g;
      for (int i = 0; i < kN; ++i) {
        const double tt = static_cast<double>(i) / kN;
        const double v = th + (top * 0.48) * std::sin(2.0 * 3.14159265358979 * 2.0 * tt) + top * 0.07 * std::sin(2.0 * 3.14159265358979 * 23.0 * tt);
        g.step(v, th, hy);
        const float x = ix0 + (ix1 - ix0) * static_cast<float>(tt);
        vin[i] = ImVec2(x, Y(v));
        gate[i] = ImVec2(x, Y(g.high ? top * 0.92 : top * 0.04));
      }
      cv.dl->PushClipRect(p0, p1, true);
      cv.dl->AddPolyline(vin, kN, theme::withAlpha(gateCol, 0.8f), 0, cv.d(1.2f));
      for (double lv : {th + hy * 0.5, th - hy * 0.5})
        dusk::dashedLine(cv.dl, ImVec2(ix0, Y(lv)), ImVec2(ix1, Y(lv)), theme::withAlpha(noteCol, 0.6f), cv.d(3), cv.d(3), 1.0f);
      dusk::glowPoly(cv.dl, gate, kN, noteCol, cv.d(1.4f), C.dark);
      cv.dl->PopClipRect();
      b21::axisText(cv, ImVec2(p0.x + cv.d(6), p0.y + cv.d(3)), i18n::tr("gate over a test input"), -1);
      dusk::graphPad(a, t, "##cvin gate", p0, p1, -1, CiThreshold, CiHysteresis, false,
                     [&]() { return b21::fmt("Threshold %.2f V", th) + "   " + b21::fmt("Hysteresis %.2f V", hy); }, "cvin gate", true);
    }
    // Settings: four rows of three.
    const float q = (iw - 2 * kG) / 3.0f, sy = gy + gh + 12;
    float xs[3];
    for (int i = 0; i < 3; ++i) xs[i] = ix + static_cast<float>(i) * (q + kG);
    auto row = [&](int r) { return sy + static_cast<float>(r) * 52.0f; };
    static const char* gm[2] = {"Gate", "Trigger"};
    static const char* psc[2] = {"1 V/oct", "1.2 V/oct"};
    static const char* snap[3] = {"Off", "Semi", "Scale"};
    caption(xs[0], row(0), "Gate");
    lg::seg(a, t, cv, CiGateMode, xs[0], row(0) + 18, q, lg::kCtl, gm, 2, false, noteCol, false, "gate mode");
    caption(xs[1], row(0), "Threshold");
    lg::valueBar(a, t, cv, CiThreshold, xs[1], row(0) + 18, q, lg::kCtl, "", gateCol, [](double v) { return b21::fmt("%.2f V", v); });
    caption(xs[2], row(0), "Hysteresis");
    lg::valueBar(a, t, cv, CiHysteresis, xs[2], row(0) + 18, q, lg::kCtl, "", gateCol, [](double v) { return b21::fmt("%.2f V", v); });
    caption(xs[0], row(1), "Trigger length");
    const bool trig = prm(CiGateMode, 0) >= 0.5f;
    lg::valueBar(a, t, cv, CiTrigLen, xs[0], row(1) + 18, q, lg::kCtl, "", noteCol,
                 [](double v) { return v < 1.0 ? b21::fmt("%.0f ms", v * 1000.0) : b21::fmt("%.2f s", v); }, !trig);
    caption(xs[1], row(1), "Pitch scale");
    lg::seg(a, t, cv, CiPitchScale, xs[1], row(1) + 18, q, lg::kCtl, psc, 2, false, noteCol, false, "pitch scale");
    caption(xs[2], row(1), "Note at 0 V");
    lg::combo(a, t, cv, CiZeroNote, xs[2], row(1) + 18, q, lg::kCtl, "");
    caption(xs[0], row(2), "Snap");
    lg::seg(a, t, cv, CiQuantise, xs[0], row(2) + 18, q, lg::kCtl, snap, 3, false, noteCol, false, "snap");
    const bool byScale = static_cast<int>(prm(CiQuantise, 1) + 0.5f) == CqScale;
    caption(xs[1], row(2), "Scale");
    lg::combo(a, t, cv, CiScale, xs[1], row(2) + 18, q, lg::kCtl, "");
    caption(xs[2], row(2), "Root");
    lg::combo(a, t, cv, CiRoot, xs[2], row(2) + 18, q, lg::kCtl, "");
    if (!byScale) {
      lg::dimCover(cv, xs[1], row(2) + 18, 2 * q + kG, lg::kCtl);
      b21::hintOver(a, cv, xs[1], row(2) + 18, 2 * q + kG, lg::kCtl, "Scale and root apply when Snap is Scale");
    }
    caption(xs[0], row(3), "Glide");
    lg::valueBar(a, t, cv, CiGlide, xs[0], row(3) + 18, q, lg::kCtl, "", noteCol, [](double v) { return b21::fmt("%.0f ms", v * 1000.0); });
    caption(xs[1], row(3), "Velocity from");
    lg::combo(a, t, cv, CiVelSource, xs[1], row(3) + 18, q, lg::kCtl, "");
    caption(xs[2], row(3), "Velocity");
    const bool fixedVel = static_cast<int>(prm(CiVelSource, 0) + 0.5f) == 0;
    lg::valueBar(a, t, cv, CiVelocity, xs[2], row(3) + 18, q, lg::kCtl, "", noteCol, [](double v) { return b21::fmt("%.0f", v); }, !fixedVel);
    const float ly = row(4) + 4;
    lg::toggle(a, t, cv, CiRetrigger, xs[0], ly, 2 * q + kG, lg::kCtl, "New note on pitch change", noteCol, false, "retrigger");
    const std::string nt = noteText(mon && mon->gate() ? mon->note() : -1.0);
    dusk::readout(cv, xs[2], ly, q, lg::kCtl, i18n::tr("Note"), nt.c_str(), 0, 0, false, mon && mon->gate() ? noteCol : C.textFaint);
  }
  {
    const float cx = kM + nw + kG, cw = W - nw - kG, ix = cx + kIn, iw = cw - 2 * kIn, hw = (iw - kG) / 2.0f;
    lg::card(cv, "clock", cx, y, cw, h, "Clock", clkCol);
    const float r0 = y + 34;
    caption(ix, r0, "Clock in");
    lg::combo(a, t, cv, CiClockIn, ix, r0 + 18, hw, lg::kCtl, "");
    caption(ix + hw + kG, r0, "Rate");
    lg::combo(a, t, cv, CiClockPpq, ix + hw + kG, r0 + 18, hw, lg::kCtl, "");
    caption(ix, r0 + 52, "Run in");
    lg::combo(a, t, cv, CiRunIn, ix, r0 + 70, hw, lg::kCtl, "");
    caption(ix + hw + kG, r0 + 52, "CV smoothing");
    lg::valueBar(a, t, cv, CiSmooth, ix + hw + kG, r0 + 70, hw, lg::kCtl, "", clkCol, [](double v) { return b21::fmt("%.1f ms", v * 1000.0); });
    caption(ix, r0 + 104, "Follow");
    static const char* fw[3] = {"Off", "Tempo", "Tempo and run"};
    lg::seg(a, t, cv, CiFollow, ix, r0 + 122, iw, lg::kCtl, fw, 3, false, clkCol, false, "follow");
    const double bpm = mon ? mon->clockBpm() : 0.0;
    const std::string bs = bpm > 0 ? b21::fmt("%.2f BPM", bpm) : std::string(i18n::tr("none"));
    dusk::readout(cv, ix, r0 + 160, hw, lg::kCtl, i18n::tr("Clock"), bs.c_str(), 0, 0, false, bpm > 0 ? clkCol : C.textDim);
    const int run = mon ? mon->run() : -1;
    {
      const ImVec2 p0 = cv.p(ix + hw + kG, r0 + 160), p1 = cv.p(ix + iw, r0 + 160 + lg::kCtl);
      cv.dl->AddRectFilled(p0, p1, C.fieldBg, cv.d(3));
      cv.dl->AddRect(p0, p1, C.fieldBorder, cv.d(3), 0, 1.0f);
      const ImVec2 lc(p0.x + cv.d(12), (p0.y + p1.y) * 0.5f);
      if (run == 1) cv.dl->AddCircleFilled(lc, cv.d(3.2f), C.led, 14);
      else cv.dl->AddCircle(lc, cv.d(3.2f), C.textFaint, 14, 1.0f);
      lg::text(cv, nullptr, lg::kFBody, ix + hw + kG + 22, r0 + 166, run == 1 ? C.text : C.textDim,
               run == 1 ? i18n::tr("Running") : run == 0 ? i18n::tr("Stopped") : i18n::tr("No run signal"));
    }
    lg::text(cv, nullptr, lg::kFCap + 0.5f, ix, r0 + 160 + lg::kCtl + 12, C.textFaint, i18n::tr("CV to parameters: right-click a knob"));
  }
  (void)e;
  dusk::end(cv);
  ImGui::PopID();
}

// ------------------------------------------------------------------ per frame
void tickVoltage(App& a) {
  if (!storeLoaded) {
    storeLoaded = true;
    CalStore s;
    s.load(storePath(a));
    setCalStore(s);
    if (std::getenv("GRIDLINE_CV_CALIBRATION")) cal().open = true;  // screenshots / app tests
  }
  const std::string inDev = inputDeviceName(a), outDev = outputDeviceName(a);
  if (inDev != calInputDevice() || outDev != calOutputDevice()) {
    setCalDevices(inDev, outDev);
    a.syncEngine();
  }
  tickRun(a);
  drawCalibration(a);
  // Clock follow: the first Voltage In with follow on drives the tempo (and run / stop).
  static std::map<ObjectId, int> lastRun;
  static double lastTempoSet = -1;
  for (const auto& c : a.doc.song().channels) {
    if (c.plugin.type != "gl.cvin") continue;
    const auto& p = c.plugin.params;
    const int follow = p.size() > CiFollow ? static_cast<int>(std::lround(p[CiFollow])) : 0;
    if (follow == CfwOff || (p.size() > CiEnable && p[CiEnable] < 0.5f)) continue;
    const CvInMonitor* m = monitorOf(a, c.id);
    if (!m) continue;
    const double bpm = m->clockBpm(), now = nowSec();
    if (bpm >= 10 && bpm <= 522 && std::fabs(bpm - a.doc.song().tempo) > 0.05 && now - lastTempoSet > 0.25) {
      a.doc.setParam(songParam(SongParam::Tempo), std::round(bpm * 100) / 100, true);
      lastTempoSet = now;
    }
    if (follow == CfwTempoRun) {
      const int run = m->run();
      auto it = lastRun.find(c.id);
      const int was = it == lastRun.end() ? run : it->second;
      if (run == 1 && was == 0) {
        a.engine.setPosition(0);
        a.engine.play();
      } else if (run == 0 && was == 1) {
        a.engine.pause();
      }
      lastRun[c.id] = run;
    }
    break;
  }
}

}  // namespace gl::packs::modulation
