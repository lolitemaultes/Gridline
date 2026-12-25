// Gridline — Step Bass editor (gl.stepbass), 920 x 696 design:
//   title band: wordmark; the selected program's sequence (number, name, length) and Program;
//   Voice (one knob row of nine cells: tuning, the classic pulse switch, saw / pulse, cutoff, resonance, env
//   mod, decay, accent, volume);
//   Tweaks (high pass, min decay, key follow, PWM depth and rate, pulse width, clicks) and Distortion (on,
//   high pass, drive, tone, volume) on one row of twelve cells;
//   Delay (on, amount, time, right tap; sync, feedback, tone, stereo) and Reverb (its twelve knobs, on in the
//   caption) on two knob rows of ten cells;
//   the sequencer: on, tempo source, own tempo, steps, key; the 16 steps of the selected program's sequence
//   (pitch, gate, slide, accent), edited in the bank text of the state's data as one undo step each, with
//   the step being played lit.
// Read-outs follow the engine's laws (stepbass_dsp.cpp, strings_laws.h).
#include "stepper_ui.h"
#include "../../app/LayoutAudit.h"
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>
#include "../../app/GsfLive.h"
#include "../../core/KeyCaps.h"
#include "../spacefx/hb2_row.h"
#include "b21_ui.h"
#include "strings.h"
#include "strings_laws.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::models {

void drawStepBass(App& a, const PluginTarget& t, float width);

using namespace strs;

namespace {

struct SeqView {
  int index = 0, length = 16;
  double bpm = 125;
  int note[kSbSteps];
  bool gate[kSbSteps], accent[kSbSteps], slide[kSbSteps];
  std::string name;
};

int programSequence(const std::string& data, int prog) {
  std::istringstream in(data);
  std::string line;
  while (std::getline(in, line)) {
    int k, patch, seq;
    if (std::sscanf(line.c_str(), "prog %d %d %d", &k, &patch, &seq) == 3 && k == prog) return std::clamp(seq, 0, kSbPrograms - 1);
  }
  return prog;
}

SeqView readSeq(const std::string& data, int seqIndex) {
  SeqView v;
  v.index = seqIndex;
  for (int i = 0; i < kSbSteps; ++i) v.note[i] = 60, v.gate[i] = true, v.accent[i] = v.slide[i] = false;
  std::istringstream in(data);
  std::string line;
  while (std::getline(in, line)) {
    std::istringstream ls(line);
    std::string kind;
    int k = -1, len = 16;
    double bpm = 125;
    if (!(ls >> kind) || kind != "seq" || !(ls >> k >> len >> bpm) || k != seqIndex) continue;
    v.length = std::clamp(len, 1, kSbSteps);
    v.bpm = bpm;
    bool bar = false;  // read: a file with fewer steps ends them with it
    for (int i = 0; i < kSbSteps && !bar; ++i) {
      std::string tok;
      if (!(ls >> tok)) break;
      if ((bar = tok == "|")) break;
      int nt = 60, g = 1, a = 0, s = 0;
      if (std::sscanf(tok.c_str(), "%d:%d:%d:%d", &nt, &g, &a, &s) == 4) v.note[i] = nt, v.gate[i] = g, v.accent[i] = a, v.slide[i] = s;
    }
    std::string rest;
    std::getline(ls, rest);
    // " | name" after all the steps, " name" after fewer: the bar is no part of the name. It was read as one before 0.8.0,
    // so each edit saved one more "| " before the name: those go, too
    if (!bar && rest.rfind(" |", 0) == 0) rest.erase(0, 2);
    if (!rest.empty()) rest.erase(0, 1);
    while (rest.rfind("| ", 0) == 0) rest.erase(0, 2);
    v.name = rest;
  }
  return v;
}

std::string writeSeq(const std::string& data, const SeqView& v) {
  std::ostringstream line;
  char buf[48];
  std::snprintf(buf, sizeof buf, "seq %d %d %.6g", v.index, v.length, v.bpm);
  line << buf;
  for (int i = 0; i < kSbSteps; ++i) line << ' ' << v.note[i] << ':' << (v.gate[i] ? 1 : 0) << ':' << (v.accent[i] ? 1 : 0) << ':' << (v.slide[i] ? 1 : 0);
  line << " | " << v.name;
  std::istringstream in(data.empty() ? std::string("stepbass 1\n") : data);
  std::ostringstream out;
  std::string l;
  bool done = false;
  while (std::getline(in, l)) {
    int k = -1;
    if (std::sscanf(l.c_str(), "seq %d", &k) == 1 && k == v.index) {
      out << line.str() << '\n';
      done = true;
    } else {
      out << l << '\n';
    }
  }
  if (!done) out << line.str() << '\n';
  return out.str();
}

constexpr float kSbW = 920.0f, kSbTy = 7, kSbProgW = 150, kSbProgX = kSbW - k401fx::kPad - kSbProgW;
// The band's right slot: the sequence read-out (right-aligned at kSbProgX - 12) and Program.
std::string seqReadout(const PluginState& st) {
  const int prog = std::clamp(static_cast<int>(std::lround(k401fx::pv(st, SbProgram, 0))), 0, kSbPrograms - 1);
  const SeqView sv = readSeq(st.data, programSequence(st.data, prog));
  char buf[96];
  std::snprintf(buf, sizeof buf, "Sequence %d \xC2\xB7 %s \xC2\xB7 %d steps", sv.index + 1, sv.name.empty() ? "unnamed" : sv.name.c_str(), sv.length);
  return buf;
}
void programSlot(App& a, const PluginTarget& t, const b21::Canvas& cv, const std::string& ro) {
  const ImU32 voiceCol = theme::litRole(theme::role::kSelect);
  const float rw = b21::lg::textW(cv, app().fontMono, b21::lg::kFValue, ro.c_str());
  b21::lg::textRight(cv, app().fontMono, b21::lg::kFValue, kSbProgX - 12, kSbTy + 6, cv.c.textDim, ro.c_str());
  b21::hintOver(a, cv, kSbProgX - 12 - rw, kSbTy, rw, b21::kCtl, "The sequence the selected program plays (its number, name and length)");
  b21::lg::valueBar(a, t, cv, SbProgram, kSbProgX, kSbTy, kSbProgW, b21::kCtl, "Program", voiceCol, [](double v) { return b21::fmt("%.0f", v + 1); });
}
// B2: the sequence read-out and Program on the plugin header row.
pui::HeaderParts stepBassHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return p;
  const std::string ro = seqReadout(*sp);
  const float rw = b21::lg::textW(hb2::rowCanvas(0, 0, b21::kCtl), app().fontMono, b21::lg::kFValue, ro.c_str());
  hb2::Row()
      .slot(kSbProgX - 12 - rw, kSbW - k401fx::kPad, kSbTy, b21::kCtl,
            [ro](App& a2, const PluginTarget& t2, const b21::Canvas& cv) { programSlot(a2, t2, cv, ro); })
      .into(p);
  return p;
}
const pui::HeaderPartsReg kStepBassHeader("gl.stepbass", stepBassHeader);

}  // namespace

void drawStepBass(App& a, const PluginTarget& t, float width) {
  using namespace b21;
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  constexpr float kW = kSbW, kH = 696.0f;
  constexpr const char* kType = "gl.stepbass";
  ImGui::PushID(kType);
  // B2: under the plugin header the read-out and Program are on its row (stepBassHeader) and the band is left out;
  // drawn alone (a device chain card) the editor keeps its band with them.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, kType, !hdr);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  lg::traceCanvas(cv);
  const ImU32 voiceCol = theme::litRole(theme::role::kSelect), tweakCol = theme::litRole(theme::role::kGraph);
  const ImU32 distCol = theme::litRole(theme::role::kLfo[1]), dlyCol = theme::litRole(theme::role::kLfo[2]), revCol = theme::litRole(theme::role::kLfo[0]);
  const ImU32 seqCol = theme::litRole(theme::role::kDraw);
  using Fmt = std::function<std::string(double)>;
  const Fmt pct = [](double v) { return pctText(v); };
  auto expHz = [](double lo, double hi) { return Fmt([lo, hi](double v) { return hzText(law::expMap(v, lo, hi)); }); };
  const int prog = std::clamp(static_cast<int>(std::lround(k401fx::pv(st, SbProgram, 0))), 0, kSbPrograms - 1);
  SeqView sv = readSeq(st.data, programSequence(st.data, prog));

  // ---- title band: Program, sequence read-out
  {
    const std::string ro = seqReadout(st);
    const float rw = lg::textW(cv, app().fontMono, lg::kFValue, ro.c_str());
    k401fx::titleBand(a, cv, kType, kW, hdr ? 0 : kSbProgW + rw + 40);
    if (!hdr) programSlot(a, t, cv, ro);
  }

  constexpr float pad = 10, rowK = 70;
  float cx0 = kPad, c = 0, y = 0, h = 0;
  auto next = [&](int n, const char* title, ImU32 col, const char* right = nullptr) {
    const float x0 = cx0, cw = n * c + 2 * pad;
    card(cv, x0, y, cw, h, title, col, right);
    cx0 += cw + kGap;
    return x0 + pad;
  };
  auto X = [&](float x0, int i) { return x0 + c * (i + 0.5f); };

  // ---- voice: nine cells
  {
    y = 44, h = kCapH + rowK + 8, c = (kW - 2 * kPad - 2 * pad) / 9.0f, cx0 = kPad;
    const float x0 = next(9, "VOICE", voiceCol), ky = y + kCapH + 2;
    knob(a, t, cv, SbTune, X(x0, 0), ky, "Tuning", c, voiceCol, [](double v) { return fmt("%+.2f st", 24.0 * (v - 0.5)); }, "transposes the bass, a full octave each way");
    toggleCell(a, t, cv, SbClassicPulse, X(x0, 1), ky, c, "Classic", voiceCol, "Pulse");
    hintOver(a, cv, X(x0, 1) - c * 0.5f, ky, c, kKnob, "Classic pulse: the older, plainer pulse wave   (click to switch \xC2\xB7 right-click for menu)");
    knob(a, t, cv, SbWave, X(x0, 2), ky, "Saw-pulse", c, voiceCol, [](double v) { return v < 0.02 ? std::string("saw") : v > 0.98 ? std::string("pulse") : pctText(v); },
         "blend from saw to pulse");
    knob(a, t, cv, SbCutoff, X(x0, 3), ky, "Cutoff", c, voiceCol, [](double v) { return hzText(law::sbCutoffHz(v)); }, "filter cutoff before the envelope");
    knob(a, t, cv, SbReso, X(x0, 4), ky, "Reso", c, voiceCol, pct, "filter resonance");
    knob(a, t, cv, SbEnvMod, X(x0, 5), ky, "Env mod", c, voiceCol, pct, "how far the envelope opens the filter");
    knob(a, t, cv, SbDecay, X(x0, 6), ky, "Decay", c, voiceCol, [](double v) { return secText(law::sbDecaySec(v)); }, "fall of the filter envelope");
    knob(a, t, cv, SbAccent, X(x0, 7), ky, "Accent", c, voiceCol, pct, "how much accented steps stand out");
    knob(a, t, cv, SbVolume, X(x0, 8), ky, "Volume", c, voiceCol, pct, "output level");
  }
  // ---- tweaks 7 | distortion 5
  {
    y = 160, h = kCapH + rowK + 8, c = (kW - 2 * kPad - kGap - 4 * pad) / 12.0f, cx0 = kPad;
    const float ky = y + kCapH + 2;
    float x0 = next(7, "TWEAKS", tweakCol);
    knob(a, t, cv, SbHighPass, X(x0, 0), ky, "High pass", c, tweakCol, [](double v) { return hzText(law::sbHighPassHz(v)); }, "removes the lowest lows");
    knob(a, t, cv, SbMinDecay, X(x0, 1), ky, "Min decay", c, tweakCol, [](double v) { return secText(law::sbDecaySec(v)); },
         "the shortest decay accented steps use");
    knob(a, t, cv, SbKeyFollow, X(x0, 2), ky, "Key follow", c, tweakCol, pct, "how far the cutoff follows the note");
    knob(a, t, cv, SbLfoPw, X(x0, 3), ky, "PWM depth", c, tweakCol, pct, "how far the LFO moves the pulse width");
    knob(a, t, cv, SbLfoRate, X(x0, 4), ky, "PWM rate", c, tweakCol, [](double v) { return hzText(law::sbLfoHz(v)); }, "rate of the pulse width LFO");
    knob(a, t, cv, SbPulseWidth, X(x0, 5), ky, "Width", c, tweakCol, pct, "pulse width");
    knob(a, t, cv, SbClicks, X(x0, 6), ky, "Clicks", c, tweakCol, pct, "click at the start of each note");
    x0 = next(5, "DISTORTION", distCol);
    toggleCell(a, t, cv, SbDistOn, X(x0, 0), ky, c, "On", distCol, "Distortion");
    knob(a, t, cv, SbDistHp, X(x0, 1), ky, "High pass", c, distCol, expHz(10.0, 2000.0), "high pass before the distortion");
    knob(a, t, cv, SbDistDrive, X(x0, 2), ky, "Drive", c, distCol, [](double v) { return fmt("x%.1f", law::expMap(v, 1.0, 60.0)); }, "gain into the distortion");
    knob(a, t, cv, SbDistTone, X(x0, 3), ky, "Tone", c, distCol, expHz(400.0, 20000.0), "low pass after the distortion");
    knob(a, t, cv, SbDistVolume, X(x0, 4), ky, "Volume", c, distCol, pct, "level after the distortion");
  }
  // ---- delay 4 | reverb 6 (two knob rows)
  {
    y = 276, h = kCapH + 2 * rowK + 8, c = (kW - 2 * kPad - kGap - 4 * pad) / 10.0f, cx0 = kPad;
    const float k0 = y + kCapH + 2, k1 = k0 + rowK;
    const bool sync = k401fx::bv(st, SbDlySync, true);
    float x0 = next(4, "DELAY", dlyCol);
    toggleCell(a, t, cv, SbDlyOn, X(x0, 0), k0, c, "On", dlyCol, "Delay");
    knob(a, t, cv, SbDlyAmount, X(x0, 1), k0, "Amount", c, dlyCol, pct, "delay level");
    knob(a, t, cv, SbDlyTime, X(x0, 2), k0, C_("duration", "Time"), c, dlyCol,
         [sync](double v) {
           static const char* div[kSbDelayDivs] = {"1/64", "1/32", "1/16T", "1/32D", "1/16", "1/8T", "1/16D", "1/8D"};
           return sync ? std::string(div[std::clamp(static_cast<int>(std::lround(v * (kSbDelayDivs - 1))), 0, kSbDelayDivs - 1)])
                       : secText(law::expMap(v, 0.01, 1.0));
         },
         sync ? "a note length (Sync is on)" : "delay time (Sync is off)");
    knob(a, t, cv, SbDlyRightTap, X(x0, 3), k0, "Right tap", c, dlyCol, pct, "the right channel's tap against the left");
    toggleCell(a, t, cv, SbDlySync, X(x0, 0), k1, c, "Sync", dlyCol, "Tempo");
    hintOver(a, cv, X(x0, 0) - c * 0.5f, k1, c, kKnob, "Delay sync: Time picks a note length   (click to switch \xC2\xB7 right-click for menu)");
    knob(a, t, cv, SbDlyFeedback, X(x0, 1), k1, "Feedback", c, dlyCol, pct, "delay feedback");
    knob(a, t, cv, SbDlyTone, X(x0, 2), k1, "Tone", c, dlyCol, expHz(300.0, 18000.0), "low pass in the repeats");
    knob(a, t, cv, SbDlyStereo, X(x0, 3), k1, "Stereo", c, dlyCol, pct, "stereo width of the repeats");
    x0 = next(6, "REVERB", revCol);
    {
      constexpr float tw = 76;
      const float tx = x0 + 6 * c + pad - 10 - tw;
      lg::toggle(a, t, cv, SbRevOn, tx, y + 6, tw, 20, "On", revCol);
      hintOver(a, cv, tx, y + 6, tw, 20, "Reverb on   (click to switch \xC2\xB7 right-click for menu)");
    }
    knob(a, t, cv, SbRevLowCut, X(x0, 0), k0, "Low cut", c, revCol, expHz(20.0, 1000.0), "high pass into the reverb");
    knob(a, t, cv, SbRevHiCut, X(x0, 1), k0, "High cut", c, revCol, expHz(1000.0, 20000.0), "low pass into the reverb");
    knob(a, t, cv, SbRevPredelay, X(x0, 2), k0, "Predelay", c, revCol, [](double v) { return secText(0.2 * v); }, "gap before the reverb");
    knob(a, t, cv, SbRevPreFb, X(x0, 3), k0, "Pre fdbk", c, revCol, pct, "feedback of the predelay");
    knob(a, t, cv, SbRevSize, X(x0, 4), k0, "Size", c, revCol, pct, "room size");
    knob(a, t, cv, SbRevDiffusion, X(x0, 5), k0, "Diffuse", c, revCol, pct, "how quickly the echoes blur");
    knob(a, t, cv, SbRevDecay, X(x0, 0), k1, "Decay", c, revCol, [](double v) { return secText(law::expMap(v, 0.2, 10.0)); }, "reverb time");
    knob(a, t, cv, SbRevHiDamp, X(x0, 1), k1, "Damp", c, revCol, pct, "darkens the tail");
    knob(a, t, cv, SbRevWidth, X(x0, 2), k1, "Width", c, revCol, pct, "stereo width");
    knob(a, t, cv, SbRevDry, X(x0, 3), k1, "Dry", c, revCol, pct, "level of the dry sound");
    knob(a, t, cv, SbRevEr, X(x0, 4), k1, "Early", c, revCol, pct, "level of the early reflections");
    knob(a, t, cv, SbRevWet, X(x0, 5), k1, "Wet", c, revCol, pct, "level of the tail");
  }
  // ---- sequencer
  {
    y = 462, h = 222;
    card(cv, kPad, y, kW - 2 * kPad, h, "SEQUENCER", seqCol, "of the selected program");
    const float x0 = kPad + pad, cy = y + kCapH;
    bool changed = false;
    float x = x0;
    // (2 px left: the name inside the switch then starts on the card's label column, as Pitch / Gate / Slide / Accent)
    lg::toggle(a, t, cv, SbSeqOn, x - 2, cy, 120, kCtl, "Sequencer", seqCol);
    hintOver(a, cv, x - 2, cy, 120, kCtl, "Sequencer: plays the program's sequence while the song runs   (click to switch \xC2\xB7 right-click for menu)");
    x += 120 + 16;
    static const char* tempo[2] = {"Song", "Own"};
    lg::text(cv, nullptr, lg::kFLabel, x, cy + 6, cv.c.textDim, i18n::tr("Tempo"));
    x += lg::textW(cv, nullptr, lg::kFLabel, i18n::tr("Tempo")) + 8;
    lg::seg(a, t, cv, SbTempoMode, x, cy, 120, kCtl, tempo, 2, false, seqCol, false, "tempo");
    x += 120 + 8;
    const bool own = k401fx::pv(st, SbTempoMode, 0) >= 0.5f;
    lg::valueBar(a, t, cv, SbBpm, x, cy, 150, kCtl, "Own tempo", seqCol, [](double v) { return fmt("%.0f", v); }, !own);
    x += 150 + 16;
    lg::text(cv, nullptr, lg::kFLabel, x, cy + 6, cv.c.textDim, i18n::tr("Steps"));
    x += lg::textW(cv, nullptr, lg::kFLabel, i18n::tr("Steps")) + 8;
    {  // K-544 (coordinator review): - steps + is one stepper control, drawn as one
      char nb[8];
      std::snprintf(nb, sizeof nb, "%d", sv.length);
      const int stp = stepper(cv, "##len", x, cy, kCtl, 44, kCtl, nb, "One step fewer", "One step more", "Steps the sequence plays (1 to 16)", "-", "+");
      gsf::live::item("length");
      if (stp < 0 && sv.length > 1) --sv.length, changed = true;
      if (stp > 0 && sv.length < 16) ++sv.length, changed = true;
    }
    {
      constexpr float kw = 120;
      const float kx = kW - kPad - pad - kw;
      lg::valueBar(a, t, cv, SbRoot, kx, cy, kw, kCtl, C_("note", "Key"), seqCol, [](double v) { return noteName(static_cast<int>(std::lround(v))); });
    }
    // Step grid: a label column, then 16 columns.
    constexpr float labW = 64, rowH = 26, rowGap = 6;
    const float gx = x0 + labW, colW = (kW - 2 * kPad - 2 * pad - labW) / 16.0f, cw = colW - 6;
    const float gy = cy + kCtl + 12;
    static const char* rowName[4] = {"Pitch", "Gate", "Slide", "Accent"};
    for (int r = 0; r < 4; ++r) lg::text(cv, nullptr, lg::kFLabel, x0, gy + (rowH + rowGap) * r + 6, cv.c.textDim, i18n::tr(rowName[r]));
    int playing = -1;
    if (t.isChannel())
      if (auto rt = a.builder.channelRuntime(t.owner); rt && rt->gen) playing = rt->gen->displayStep();
    if (playing >= 0 && playing < 16) {
      const float px = gx + colW * playing;
      const ImVec2 p0 = cv.p(px - 2, gy - 3), p1 = cv.p(px + cw + 2, gy + 4 * rowH + 3 * rowGap + 3);
      cv.dl->AddRectFilled(p0, p1, theme::withAlpha(seqCol, 0.16f), cv.d(4.0f));
      cv.dl->AddRect(p0, p1, theme::withAlpha(seqCol, 0.8f), cv.d(4.0f), 0, 1.2f);
    }
    for (int i = 0; i < 16; ++i) {
      const float sx = gx + colW * i;
      ImGui::PushID(i);
      const bool inLen = i < sv.length;
      const std::string nn = noteName(sv.note[i]);
      audit::nextGridCell();  // K-544: the step grid's cells are not a button row
      lg::field(cv, "##p", sx, gy, cw, rowH, nn.c_str(), false, inLen ? 0 : cv.c.textDim);
      const std::string stepPath = "steps/step[#step:" + std::to_string(i + 1) + "]/";  // K-482 H1
      gsf::live::item((stepPath + "pitch").c_str());
      if (a11ytree::collecting())  // K-475 A8f: a click raises it by a semitone; its note as the value
        a11ytree::node(a11y::Role::Button, keycaps::fill(i18n::N_("%s, step %s"), {i18n::tr("Pitch"), std::to_string(i + 1)}), nn);
      if (ImGui::IsItemHovered()) {
        const float wv = ImGui::GetIO().MouseWheel;
        if (wv != 0) sv.note[i] = std::clamp(sv.note[i] + (wv > 0 ? 1 : -1), 0, 127), changed = true;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) sv.note[i] = std::max(0, sv.note[i] - 1), changed = true;
        a.setHint(keycaps::fill(i18n::N_("Step %s pitch: %s   (wheel, or click / right-click to change by a semitone)"), {std::to_string(i + 1), nn}));
      }
      if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) sv.note[i] = std::min(127, sv.note[i] + 1), changed = true;
      bool* rows[3] = {sv.gate, sv.slide, sv.accent};
      static const char* ids[3] = {"##g", "##s", "##a"};
      static const char* hints[3] = {"Gate: the step plays", "Slide: the step glides into the next", "Accent: the step is louder and brighter"};
      static const char* names[3] = {"gate", "slide", "accent"};
      for (int r = 0; r < 3; ++r) {
        audit::nextGridCell();
        const bool hit = lg::button(cv, ids[r], sx, gy + (rowH + rowGap) * (r + 1), cw, rowH, "", rows[r][i], hints[r], seqCol);
        gsf::live::item((stepPath + names[r]).c_str());  // K-482 H1
        if (a11ytree::collecting()) {  // K-475 A8f: a cell of the step grid (it has no text of its own)
          a11ytree::node(a11y::Role::Toggle, keycaps::fill(i18n::N_("%s, step %s"), {i18n::tr(rowName[r + 1]), std::to_string(i + 1)}));
          if (rows[r][i]) a11ytree::states(a11y::state::Pressed);
        }
        if (hit) rows[r][i] = !rows[r][i], changed = true;
      }
      const ImVec2 led = cv.p(sx + cw * 0.5f, gy + 4 * rowH + 3 * rowGap + 14);
      cv.dl->AddCircleFilled(led, cv.d(3.5f), inLen ? (i == playing ? theme::litRole(theme::role::kSnap) : seqCol) : cv.c.fieldBorder, 12);
      ImGui::PopID();
    }
    if (changed) {
      PluginState ns = st;
      ns.data = writeSeq(st.data, sv);
      setPluginState(a, t, ns, "edit bass sequence");
    }
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::models
