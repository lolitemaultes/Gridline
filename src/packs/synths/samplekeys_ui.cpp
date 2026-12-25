// Gridline — "synths" pack, J-33 group "samplekeys": Sample Keys editor (gl.samplekeys), 640 × 332 design.
//   title band;
//   the sound set (picked from the sets installed with the reference content) with what the set holds,
//   then the fifteen knobs on one eight-column grid, in the reference's order (row 1: decay, release,
//   hardness, velocity to hardness, muffle, velocity to muffle, velocity sensitivity, stereo; row 2: tune,
//   detune, stretch, treble, pan / tremolo, LFO rate, overdrive), the eighth cell of row 2 reading out the
//   set's key groups and layers;
//   the audition keyboard.
// The knobs keep the reference's raw control values; the read-outs follow the laws in samplekeys_dsp.cpp.
#include "app/GsfLive.h"
#include <cmath>
#include <cstdio>
#include <string>
#include "b16_ui.h"
#include "samplekeys.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::synths {

using namespace skeys;

namespace {

constexpr float kW = 640.0f, kH = 332.0f;
constexpr const char* kType = "gl.samplekeys";

// Knob position 0..1 of raw control value v of knob i (as samplekeys_dsp.cpp reads it).
double pos(int i, double v) {
  return (gl::clampSafe(v, static_cast<double>(kSkMin[i]), static_cast<double>(kSkMax[i])) - kSkMin[i]) / (kSkMax[i] - kSkMin[i]);
}

std::string readout(int i, double v) {
  const double p = pos(i, v);
  char b[32];
  switch (i) {
    case SkHardness: std::snprintf(b, sizeof b, "%+d", static_cast<int>(std::round(12.0 * p - 6.0))); break;
    case SkTune: std::snprintf(b, sizeof b, "%+d ct", static_cast<int>(std::lround((2.0 * p - 1.0) * 100.0))); break;
    case SkStretch: std::snprintf(b, sizeof b, "%+d%%", static_cast<int>(std::lround((2.0 * p - 1.0) * 100.0))); break;
    case SkTreble: std::snprintf(b, sizeof b, "%+d%%", static_cast<int>(std::lround((4.0 * p * p - 1.0) * 100.0 / 3.0))); break;
    case SkPanTrem: {
      const double m = 2.0 * p - 1.0;
      if (std::fabs(m) < 0.005) std::snprintf(b, sizeof b, "off");
      else std::snprintf(b, sizeof b, "%s %d%%", m < 0 ? "pan" : "trem", static_cast<int>(std::lround(std::fabs(m) * 100.0)));
      break;
    }
    case SkLfoRate: {
      const double hz = std::exp(9.22 * p - 4.61);
      if (hz < 10.0) std::snprintf(b, sizeof b, "%.2f Hz", hz);
      else std::snprintf(b, sizeof b, "%.1f Hz", hz);
      break;
    }
    default: std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(p * 100.0))); break;
  }
  return b;
}

}  // namespace

void drawSampleKeysEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID(kType);
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  const auto& C = cv.c;
  const ImU32 fam = duskx::familyColour(kType);
  duskx::titleBand(a, cv, kType, 0, 0, kW);

  // ---- sound set and knobs (y 44..240)
  const float cx0 = 12, cw = 616;
  b16::block(cv, cx0, 44, cw, 196, fam, "SOUND SET");
  const auto& names = keySetNames();
  const bool installed = keySetInstalled(st.data);
  std::string shown = st.data.empty() ? (names.empty() ? std::string("No sound sets found") : names[0]) : st.data;
  if (!st.data.empty() && !installed) shown += names.empty() ? " (not installed)" : " (plays " + names[0] + ")";
  {
    const ImVec2 p0 = cv.p(22, 64), p1 = cv.p(22 + 260, 64 + 24);
    ImGui::SetCursorScreenPos(p0);
    const bool setHit = ImGui::InvisibleButton("##set", ImVec2(p1.x - p0.x, p1.y - p0.y)); gsf::live::item("sampleSet");
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::ComboBox, i18n::tr("Sound set"), shown);  // K-475 A8c: the set it plays as the value
    if (setHit && !names.empty()) ImGui::OpenPopup("##setpop");
    const bool hov = ImGui::IsItemHovered();
    if (hov) a.setHint(names.empty() ? "Sound sets come with the reference content; none is installed on this computer"
                                     : "Sound set: click to pick one");
    cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(C.fieldBg, C.raisedTop, 0.25f) : C.fieldBg, cv.d(3.5f));
    cv.dl->AddRect(p0, p1, hov ? C.onBorder : C.fieldBorder, cv.d(3.5f), 0, 1.0f);
    dusk::chevronDown(cv.dl, ImVec2(p1.x - cv.d(8.5f), (p0.y + p1.y) * 0.5f), cv.d(2.8f), C.textDim);
    const float fs = cv.font(11.0f);
    ImGui::PushFont(nullptr, fs);
    theme::textEllipsis(cv.dl, ImGui::GetFont(), fs, ImVec2(p0.x + cv.d(8.0f), theme::textTop(ImGui::GetFont(), fs, p0.y, p1.y - p0.y)),
                        p1.x - p0.x - cv.d(26.0f), names.empty() ? C.textDim : C.text, shown.c_str());
    ImGui::PopFont();
    if (ImGui::BeginPopup("##setpop")) {
      for (const auto& n : names)
        if (ImGui::Selectable(n.c_str(), n == st.data)) {
          PluginState ns = st;
          ns.data = n;
          setPluginState(a, t, ns, "sound set");
        }
      ImGui::EndPopup();
    }
  }
  // K-518 (user approved 2026-12-11): with no set installed, say what that means for the knobs (they stayed live with no hint)
  duskx::tag(cv, 618, 71, names.empty() ? "no sound set installed: the knobs have nothing to play yet" : "the set picks the samples; the knobs shape how they play",
             C.textDim, true);

  // One eight-column grid for both knob rows.
  static const char* labels[SkCount] = {"Decay",  "Release", "Hardness", "Vel > hard", "Muffle",   "Vel > muffle", "Vel sense", "Stereo",
                                        "Tune",   "Detune",  "Stretch",  "Treble",     "Pan / trem", "LFO rate",   "Overdrive"};
  const float gx0 = 22, cell = (cw - 20) / 8.0f;
  for (int i = 0; i < SkCount; ++i) {
    const int col = i % 8, row = i / 8;
    const float cx = gx0 + cell * (static_cast<float>(col) + 0.5f), y = 100.0f + 70.0f * static_cast<float>(row);
    duskx::knobCompact(a, t, cv, i, cx, y, 34, labels[i], cell - 6, 0, false, false,
                       [i](double v) { return readout(i, v); }, 9.8f, 9.4f);
  }
  {  // the eighth cell of row 2: what the set holds
    const float x = gx0 + cell * 7 + 4, y = 172, w = cell - 8, h = 56;
    auto [w0, w1] = dusk::well(cv, x, y, w, h);
    (void)w1;
    const auto set = keySet(st.data);
    char l1[32], l2[32];
    if (set && set->layers > 0) {
      std::snprintf(l1, sizeof l1, "%d keys", static_cast<int>(set->samples.size()) / set->layers);
      std::snprintf(l2, sizeof l2, "%d layer%s", set->layers, set->layers == 1 ? "" : "s");
    } else {
      std::snprintf(l1, sizeof l1, "no set");
      std::snprintf(l2, sizeof l2, "installed");
    }
    const float tx = (w0.x - cv.o.x) / cv.s + 7.0f;
    duskx::tag(cv, tx, y + 6, "SET", C.textFaint, false, true);
    duskx::tag(cv, tx, y + 20, l1, C.text);
    duskx::tag(cv, tx, y + 34, l2, C.text);
  }

  // ---- audition keyboard (y 248..320)
  dusk::card(cv, 12, 248, cw, 72);
  duskx::auditionKeys(a, t, cv, 20, 254, cw - 16, 60, 36, 29);

  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::synths
