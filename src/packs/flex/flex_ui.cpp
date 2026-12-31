// Gridline - "flex" pack (J-53): the preset stand-in editor (gl.flex), 1040 x 690 design (K-401 Option A).
//   title band (wordmark; "Convert to Gridline instrument" at its right);
//   the original preset (its name and pack, kept exactly for an export) and the stand-in: the category
//     grid (Auto plays the detected one), tone, level and octave;
//   the stand-in's live output and its amp envelope as the engine runs it (the template with the controls
//     applied, core/FlexStandin.cpp), or the decay and release factors for engines without an envelope;
//   the eight macros as faders with their stand-in roles; pitch, filter envelope, filter, volume envelope;
//     post filter, delay, reverb and limiter.
// Every control keeps the preset player's stored 0..1 value. The read-outs give what the stand-in does with it
// (envelope times x 1/8 to x 8, cutoff in octaves, pitch in semitones, the delay's beat, the reverb's decay and
// tone). Controls the current stand-in does not play (flex_reads.h, checked against the engines by
// test_k401_batch14) are greyed: they are kept for the original preset only.
#include "app/PluginUI.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <utility>
#include "../../app/A11yKeys.h"
#include "../../app/App.h"
#include "../../app/Keys.h"
#include "../../core/FlexStandin.h"
#include "../../core/I18n.h"
#include "../../core/PluginParams.h"
#include "../PacksUi.h"
#include "../dynamics/hb2_parts.h"
#include "../samplers/sampler_dusk_ui.h"
#include "../synths/synths.h"
#include "flex_reads.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::flexpack {

namespace {

using namespace gl::flex;
using i18n::tr;

constexpr float kW = 1040.0f, kH = 690.0f;

float val(const PluginState& st, int k, float d = 0.5f) {
  audit::stateRead(k);  // J-92 binding audit
  return k < static_cast<int>(st.params.size()) ? st.params[static_cast<size_t>(k)] : d;
}

double timeMul(double v) { return std::pow(8.0, (v - 0.5) * 2.0); }
std::string fmtOff(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%+d%%", static_cast<int>(std::lround((v - 0.5) * 200.0)));
  return b;
}
std::string fmtTimes(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "x%.2f", timeMul(v));
  return b;
}
std::string fmtPct(double v) { return std::to_string(static_cast<int>(std::lround(v * 100.0))) + "%"; }
std::string fmtOct(double o) {
  char b[16];
  std::snprintf(b, sizeof b, "%+.1f oct", o);
  return b;
}

// The engine state the stand-in plays (template with the controls applied), cached per state.
struct EngineView {
  std::vector<float> key;
  PluginState work;
  bool ok = false;
};
const EngineView& engineView(const PluginState& st, int cat) {
  static std::map<int, EngineView> cache;
  EngineView& v = cache[cat];
  std::vector<float> key(st.params.begin(), st.params.end());
  key.push_back(static_cast<float>(cat));
  if (v.key != key || v.work.type.empty()) {
    v.key = key;
    const Identity id = identity(st.data);
    const int piece = cat == Drums ? drumPiece(id.preset) : -1;
    v.work = templateState(cat, piece);
    normalizePluginState(v.work);
    const PluginInfo* info = findPlugin(v.work.type);
    v.ok = info != nullptr;
    if (info) {
      float p[PCount];
      for (int k = 0; k < PCount; ++k) p[k] = k < static_cast<int>(st.params.size()) ? st.params[static_cast<size_t>(k)] : 0.5f;
      applyControls(cat, p, *info, v.work);
    }
  }
  return v;
}

// The stand-in category as a grid of switches over the Stand-in parameter (0: automatic).
void categoryGrid(App& a, const PluginTarget& t, const dusk::Canvas& cv, float x, float y, float w, int detected) {
  static const char* kShort[CatCount] = {"Auto", "Bass", "Sub bass", "Lead", "Pad", "Keys", "E-piano", "Pluck", "Bell", "Strings",
                                         "Brass", "Choir", "Stab", "Arp", "Guitar", "Organ", "FX", "Drums", "Neutral"};
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(PTemplate);
  auto desc = describeParam(s, pid);
  if (!desc) return;
  const int cur = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, CatCount - 1);
  constexpr int cols = 5;
  const float gap = 4.0f, cw = (w - gap * (cols - 1)) / cols, ch = 24.0f;
  ImGui::PushID("catgrid");
  for (int i = 0; i < CatCount; ++i) {
    const float cx = x + (cw + gap) * static_cast<float>(i % cols), cy = y + (ch + gap) * static_cast<float>(i / cols);
    const ImVec2 p0 = cv.p(cx, cy), p1 = cv.p(cx + cw, cy + ch);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool catHit = ImGui::InvisibleButton((std::string(kShort[i]) + "##cat").c_str(), ImVec2(p1.x - p0.x, p1.y - p0.y)); pui::nameParamItem(pid, i); if (catHit && i != cur) a.doc.setParam(pid, static_cast<double>(i), false);
    const bool hov = ImGui::IsItemHovered();
    if (i == 0) {
      audit::bindControl(pid);
      pui::devItemHere(pid);
    }
    pui::paramMenuItem(a, pid, *desc);
    const bool on = i == cur;
    samplerui::switchFace(cv, p0, p1, on, hov, kShort[i], cv.c.hot, false, 9.8f);
    if (!on && cur == 0 && i == detected) cv.dl->AddRect(p0, p1, theme::withAlpha(cv.c.hot, 0.55f), cv.d(3.0f), 0, 1.0f);
    if (hov) {
      std::string h = i == 0 ? keycaps::fill(i18n::N_("Stand-in: automatic (plays %s, detected from the preset's names)   (click, right-click for the parameter menu)"), {catName(detected)})
                             : keycaps::fill(i18n::N_("Stand-in: %s on %s   (click, right-click for the parameter menu)"), {catName(i), engineName(engineOf(i))});
      a.setHint(h);
    }
    ImGui::PopID();
  }
  ImGui::PopID();
}

// A card in a control row: background, coloured top edge and title; returns nothing.
void rowCard(const dusk::Canvas& cv, float x, float y, float w, float h, ImU32 col, const char* title, bool withTitle = true) {
  dusk::card(cv, x, y, w, h);
  dusk::cardStripe(cv, x, y, w, col);
  if (withTitle) dusk::cardTitle(cv, x + 10, y + 12, title, true, false);
}

// B2: Convert on the plugin header row and in its menu; the editor opens its confirmation.
std::map<uint64_t, bool>& wantConvert() {
  static std::map<uint64_t, bool> m;
  return m;
}
constexpr const char* kConvertHint = i18n::N_("Make this channel a normal Gridline instrument (the original preset data is dropped)");
pui::HeaderParts flexHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  p.switchesW = hb2::total({hb2::buttonW(i18n::N_("Convert to Gridline instrument"))});
  p.switches = [](App&, const PluginTarget& t2) {
    hb2::Row r;
    if (hb2::button(r, i18n::N_("Convert to Gridline instrument"), kConvertHint)) wantConvert()[t2.key()] = true;
  };
  p.menuItems = [](App&, const PluginTarget& t2) {
    ImGui::Separator();
    if (ImGui::MenuItem(tr("Convert to Gridline instrument..."))) wantConvert()[t2.key()] = true;
  };
  return p;
}
const pui::HeaderPartsReg kFlexHeader(kType, flexHeader);

}  // namespace

bool drawEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* st0 = t.state(a.doc.song());
  if (!st0 || st0->type != kType) return false;
  const PluginState st = *st0;  // (edits below may replace the state)
  ImGui::PushID("gl.flex");
  // B2: under the plugin header the band is left out (its Convert button is on the header row).
  const bool hdr = pui::headerDrawn(t);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  const auto& C = cv.c;
  const ImU32 colStand = C.hot, colFlt = theme::litRole(theme::role::kGraph), colAmp = C.led, colMacro = theme::litRole(theme::role::kStamp),
              colPost = theme::litRole(theme::role::kPaint), colDly = C.hot, colRev = theme::litRole(theme::role::kStamp),
              colLim = theme::litRole(theme::role::kMute);

  const Identity id = identity(st.data);
  std::string why;
  const int detected = classify(id.pack, id.preset, &why);
  const int chosen = static_cast<int>(std::lround(val(st, PTemplate, 0)));
  const int cat = chosen > CatAuto && chosen < CatCount ? chosen : detected;
  const int engine = engineOf(cat);
  auto plays = [cat](int k) { return controlPlays(cat, k); };

  // ---- title band; Convert at its right (under the plugin header: on its row and in its menu, flexHeader)
  if (!hdr) {
    duskx::titleBand(a, cv, kType, 0, 0, kW, 232);
    if (samplerui::actionButton(a, cv, "##convert", kW - 12 - 232, 8, 232, 24, tr("Convert to Gridline instrument"),
                                "Make this channel a normal Gridline instrument (the original preset data is dropped)"))
      ImGui::OpenPopup("##flexconvert");
  }
  if (std::exchange(wantConvert()[t.key()], false)) ImGui::OpenPopup("##flexconvert");
  if (ImGui::BeginPopupModal("##flexconvert", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
    ImGui::Text(tr("Convert to a Gridline %s?"), engineName(engine));
    ImGui::TextUnformatted(tr("The channel keeps the stand-in sound and becomes a normal Gridline instrument."));
    ImGui::TextUnformatted(tr("The original preset data is dropped: an export no longer opens the original sound."));
    if (ImGui::Button(tr("Convert"))) {
      setPluginState(a, t, standInState(st), "Convert to Gridline instrument");
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    a11ykeys::startHere();
    if (ImGui::Button(tr("Cancel")) || ::gl::keys::escapePressed()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }

  // ---- original preset and stand-in (x 12..384, y 48..420)
  {
    const float x = 12, y = 48, w = 372;
    dusk::card(cv, x, y, w, 372);
    dusk::caption(cv, x + 10, y + 8, w - 20, "ORIGINAL PRESET", "kept for export");
    dusk::well(cv, x + 10, y + 26, w - 20, 48);
    samplerui::line(cv, x + 18, y + 31, w - 36, id.preset.empty() ? tr("No preset name") : id.preset.c_str(), C.textHi, 12.0f, false, true);
    const std::string pack = id.pack.empty() ? std::string(tr("Pack unknown")) : std::string(tr("Pack")) + " " + id.pack;
    samplerui::line(cv, x + 18, y + 52, w - 36, pack.c_str(), C.textDim, 10.0f);
    char right[64];
    std::snprintf(right, sizeof right, "on %s", engineName(engine));
    dusk::caption(cv, x + 10, y + 86, w - 20, "STAND-IN", right, colStand);
    categoryGrid(a, t, cv, x + 10, y + 104, w - 20, detected);
    char line[160];
    if (chosen > CatAuto && chosen < CatCount) std::snprintf(line, sizeof line, "Chosen: %s (the names suggest %s)", catName(chosen), catName(detected));
    else if (!why.empty()) std::snprintf(line, sizeof line, "Auto plays %s (from the word \"%s\")", catName(detected), why.c_str());
    else std::snprintf(line, sizeof line, "Auto plays %s (no category word in the names)", catName(detected));
    samplerui::line(cv, x + 10, y + 218, w - 20, line, C.text, 10.0f);
    const float ky = y + 244;
    duskx::knobCompact(a, t, cv, PTone, x + 66, ky, 34, "Tone", 96, colStand, true, false, [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%+d%%", static_cast<int>(std::lround(v * 100.0)));
      return std::string(b);
    });
    duskx::knobCompact(a, t, cv, PLevel, x + 186, ky, 34, "Level", 96, colStand, false, false, [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%+.1f dB", v);
      return std::string(b);
    });
    duskx::knobCompact(a, t, cv, POctave, x + 306, ky, 34, "Octave", 96, colStand, false, !plays(POctave), [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%+d oct", static_cast<int>(std::lround(v)));
      return std::string(b);
    });
    samplerui::line(cv, x + 10, y + 318, w - 20, tr("Tone, level and octave change the stand-in only."), C.textDim, 9.5f);
    samplerui::line(cv, x + 10, y + 334, w - 20, tr("Grey controls are kept for the original preset;"), C.textDim, 9.5f);
    samplerui::line(cv, x + 10, y + 350, w - 20, tr("this stand-in does not play them."), C.textDim, 9.5f);
  }

  // ---- output and amp envelope (x 392..1028, y 48..220)
  {
    const float x = 392, y = 48;
    dusk::card(cv, x, y, 636, 172);
    dusk::caption(cv, x + 10, y + 8, 300, "OUTPUT", "live");
    {
      auto [o0, o1] = dusk::well(cv, x + 10, y + 26, 300, 136);
      duskx::outputScope(a, t, cv, o0, o1, colStand);
    }
    dusk::caption(cv, x + 326, y + 8, 300, "AMP ENVELOPE", engineName(engine));
    auto [e0, e1] = dusk::well(cv, x + 326, y + 26, 300, 136);
    const EngineView& ev = engineView(st, cat);
    auto get = [&](int i) { return i >= 0 && static_cast<size_t>(i) < ev.work.params.size() ? static_cast<double>(ev.work.params[static_cast<size_t>(i)]) : 0.0; };
    double A = -1, D = 0, S = 0, R = 0;
    if (ev.ok && engine == EAnalog) {
      using namespace gl::packs::synths;
      A = get(AnAmpA), D = get(AnAmpD), S = get(AnAmpS), R = get(AnAmpR);
    } else if (ev.ok && engine == EFm) {
      using namespace gl::pp;
      A = get(fmParam(0, FmAttack)), D = get(fmParam(0, FmDecay)), S = get(fmParam(0, FmSustain)), R = get(fmParam(0, FmRelease));
    }
    if (A >= 0) {
      const double hold = std::max(0.1, (A + D) * 0.4), span = std::max(0.2, A + D * 1.25 + hold + R * 1.1);
      duskx::adsrRealCurve(cv, ImVec2(e0.x, e0.y + cv.d(14.0f)), e1, A, D, S, R, hold, span, colAmp);
      char b[96];
      std::snprintf(b, sizeof b, "A %s  D %s  S %d%%  R %s", duskx::fmtCompactSec(A).c_str(), duskx::fmtCompactSec(D).c_str(),
                    static_cast<int>(std::lround(S * 100.0)), duskx::fmtCompactSec(R).c_str());
      samplerui::line(cv, x + 334, y + 29, 284, b, C.textDim, 9.0f, true);
    } else {
      char b1[96], b2[96];
      std::snprintf(b1, sizeof b1, "%s shapes its own decay:", engineName(engine));
      std::snprintf(b2, sizeof b2, "decay %s%s", fmtTimes(val(st, VolD)).c_str(),
                    plays(VolR) ? (std::string(", release ") + fmtTimes(val(st, VolR))).c_str() : "");
      samplerui::line(cv, x + 340, y + 70, 272, b1, C.text, 10.0f);
      samplerui::line(cv, x + 340, y + 88, 272, b2, C.text, 10.0f, true);
    }
  }

  // ---- macros (x 392..1028, y 228..420)
  {
    const float x = 392, y = 228, w = 636;
    rowCard(cv, x, y, w, 192, colMacro, "Macros");
    duskx::tag(cv, x + w - 10, y + 15, "the stand-in's role of each macro", C.textDim, true);
    static const char* kRole[8] = {"1 Tone", "2 Character", "3 Attack", "4 Length", "5 Movement", "6 Width", "7 Drive", "8 Space"};
    const float cell = (w - 20.0f) / 8.0f;
    for (int k = 0; k < 8; ++k) {
      const bool on = plays(Macro1 + k);
      const ImU32 col = duskx::dimmedCol(cv, colMacro, !on);
      duskx::vFader(a, t, cv, Macro1 + k, x + 10.0f + cell * (static_cast<float>(k) + 0.5f), y + 40, 104, kRole[k], cell - 4.0f, col, false, fmtPct,
                    9.6f, 9.2f);
    }
  }

  // ---- pitch, filter envelope, filter, volume envelope (y 428..548)
  {
    const float y = 428, h = 120, ky = y + 40;
    rowCard(cv, 12, y, 96, h, colStand, "Pitch");
    duskx::knobCompact(a, t, cv, Pitch, 60, ky, 28, "Pitch", 80, colStand, true, false, [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%+.1f st", (v - 0.5) * 48.0);
      return std::string(b);
    });
    static const char* env[5] = {"Attack", "Hold", "Decay", "Sustain", "Release"};
    rowCard(cv, 116, y, 300, h, colFlt, "Filter envelope");
    for (int k = 0; k < 5; ++k)
      duskx::knobCompact(a, t, cv, FltA + k, 116 + 10 + 56 * (k + 0.5f), ky, 28, env[k], 54, colFlt, false, !plays(FltA + k), k == 3 || k == 1 ? fmtOff : fmtTimes);
    rowCard(cv, 424, y, 212, h, colFlt, "Filter");
    {
      // Brightness the stand-in gets (core/FlexStandin.cpp brightOct): cutoff, post filter when on, macro 1, tone.
      double o = (val(st, Cutoff) - 0.5) * 6.0;
      if (val(st, PostOn) >= 0.5f) o += std::min(0.0, (static_cast<double>(val(st, PostCut)) - 1.0) * 1.5);
      o += std::clamp(static_cast<double>(val(st, Macro1)), 0.0, 1.0) * 2.0 + std::clamp(static_cast<double>(val(st, PTone, 0)), -1.0, 1.0) * 2.0;
      duskx::tag(cv, 626, y + 15, ("bright " + fmtOct(o)).c_str(), C.textDim, true);
    }
    duskx::knobCompact(a, t, cv, EnvAmt, 424 + 10 + 64 * 0.5f, ky, 28, "Env amount", 62, colFlt, false, !plays(EnvAmt), fmtOff);
    duskx::knobCompact(a, t, cv, Cutoff, 424 + 10 + 64 * 1.5f, ky, 28, "Cutoff", 62, colFlt, true, false, [](double v) { return fmtOct((v - 0.5) * 6.0); });
    duskx::knobCompact(a, t, cv, Reso, 424 + 10 + 64 * 2.5f, ky, 28, "Resonance", 62, colFlt, false, !plays(Reso), fmtOff);
    rowCard(cv, 644, y, 384, h, colAmp, "Volume envelope");
    for (int k = 0; k < 5; ++k)
      duskx::knobCompact(a, t, cv, VolA + k, 644 + 12 + 72 * (k + 0.5f), ky, 28, env[k], 68, colAmp, false, !plays(VolA + k), k == 3 || k == 1 ? fmtOff : fmtTimes);
  }

  // ---- post filter, delay, reverb, limiter (y 556..676)
  {
    const float y = 556, h = 120, ky = y + 44, cell = 48;
    auto knobAt = [&](int param, float x0, int i, const char* label, ImU32 col, bool sel, bool dim, const std::function<std::string(double)>& f) {
      duskx::knobCompact(a, t, cv, param, x0 + 10 + cell * (static_cast<float>(i) + 0.5f), ky, 26, label, cell - 2, col, sel, dim, f);
    };
    // Post filter.
    {
      const float x = 12;
      const bool on = val(st, PostOn) >= 0.5f;
      rowCard(cv, x, y, 164, h, colPost, "", false);
      duskx::toggleTone(a, t, cv, PostOn, x + 10, y + 10, 120, 24, "Post filter", true, colPost, 10.0f);
      knobAt(PostType, x, 0, "Type", colPost, false, true, fmtPct);
      knobAt(PostCut, x, 1, "Cutoff", colPost, true, !on, [](double v) { return fmtOct(std::min(0.0, (v - 1.0) * 1.5)); });
      knobAt(PostReso, x, 2, "Reso", colPost, false, true, fmtOff);
    }
    // Delay.
    {
      const float x = 184;
      const bool on = val(st, DlyOn) >= 0.5f;
      rowCard(cv, x, y, 308, h, colDly, "", false);
      duskx::toggleTone(a, t, cv, DlyOn, x + 10, y + 10, 120, 24, "Delay", true, colDly, 10.0f);
      knobAt(DlyType, x, 0, "Type", colDly, false, true, fmtPct);
      knobAt(DlyMix, x, 1, "Mix", colDly, true, !on, [](double v) { return fmtPct(std::clamp(v * 0.5, 0.0, 1.0)); });
      knobAt(DlyTime, x, 2, "Time", colDly, false, !on, [](double v) {
        // The stand-in's delay plays the division nearest to (1 + 767 v) / 192 beats (core/FlexStandin.cpp fxSettings).
        static const double kBeats[16] = {0.125, 1.0 / 6, 0.375, 0.25, 1.0 / 3, 0.4375, 0.5, 2.0 / 3, 0.75, 1, 1.5, 2, 0.0625, 4.0 / 3, 3, 4};
        const double beats = (1.0 + std::clamp(v, 0.0, 1.0) * 767.0) / 192.0;
        double best = 1e9, pick = 1;
        for (double b : kBeats)
          if (const double d = std::fabs(std::log(b / beats)); d < best) best = d, pick = b;
        char s[16];
        std::snprintf(s, sizeof s, "%.3g beat", pick);
        return std::string(s);
      });
      knobAt(DlyFb, x, 3, "Feedback", colDly, false, !on, [](double v) { return fmtPct(std::clamp(v * 0.85, 0.0, 0.9)); });
      knobAt(DlyMod, x, 4, "Mod", colDly, false, !on, fmtPct);  // K-535: played by the stand-in's delay
      knobAt(DlyColor, x, 5, "Tone", colDly, false, !on, fmtOff);
    }
    // Reverb.
    {
      const float x = 500;
      const bool on = val(st, RevOn) >= 0.5f, m8 = val(st, Macro8) > 0.001f;
      rowCard(cv, x, y, 308, h, colRev, "", false);
      duskx::toggleTone(a, t, cv, RevOn, x + 10, y + 10, 120, 24, "Reverb", true, colRev, 10.0f);
      if (!on && m8) duskx::tag(cv, x + 298, y + 17, "macro 8 still sends", C.textDim, true);
      knobAt(RevMix, x, 0, "Mix", colRev, true, !on, [](double v) { return fmtPct(v * 0.6); });
      knobAt(RevSize, x, 1, "Size", colRev, false, !on && !m8, fmtPct);
      knobAt(RevDecay, x, 2, "Decay", colRev, false, !on && !m8, [](double v) {
        char s[16];
        std::snprintf(s, sizeof s, "%.2f s", 0.3 * std::pow(25.0, std::clamp(v, 0.0, 1.0)));
        return std::string(s);
      });
      knobAt(RevMod, x, 3, "Mod", colRev, false, !on && !m8, fmtPct);  // K-535: played by the stand-in's reverb
      knobAt(RevModSpeed, x, 4, "Rate", colRev, false, (!on && !m8) || val(st, RevMod) <= 0.f, [](double v) {
        char s[16];
        std::snprintf(s, sizeof s, "%.2g Hz", 0.05 * std::pow(100.0, std::clamp(v, 0.0, 1.0)));
        return std::string(s);
      });
      knobAt(RevColor, x, 5, "Tone", colRev, false, !on && !m8, [](double v) {
        const double hz = 1500.0 * std::pow(10.0, std::clamp(v, 0.0, 1.0));
        char s[16];
        std::snprintf(s, sizeof s, "%.1f kHz", hz / 1000.0);
        return std::string(s);
      });
    }
    // Limiter and output.
    {
      const float x = 816;
      rowCard(cv, x, y, 212, h, colLim, "", false);
      duskx::toggleTone(a, t, cv, LimOn, x + 10, y + 10, 120, 24, "Limiter", true, colLim, 10.0f);
      knobAt(LimType, x, 0, "Type", colLim, false, true, fmtPct);
      knobAt(LimPre, x, 1, "Input", colLim, false, false, fmtPct);
      knobAt(BandMix, x, 2, "Bands", colLim, false, true, fmtPct);
      knobAt(OutVol, x, 3, "Output", colLim, true, false, fmtPct);
    }
  }

  hb2::trace(t, kType, cv.p(0, hdr ? 40.0f : 0.0f).y, cv.p(0, kH).y);
  dusk::end(cv);
  ImGui::PopID();
  return true;
}

}  // namespace gl::packs::flexpack
