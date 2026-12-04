// Gridline — K-401 Batch 3 Option A: Sampler (gl.sampler) Hero Waveform Stage & Live Envelope Overlay.
// Shared Dusk Grid renderer used by BOTH PluginEditorsFlSynth2.cpp (standalone / Device Chain /
// thumbnails / Gridline Suite plugins) and ClipEditor.cpp (Studio Audio clip window Main view).
// Preserves 100% of all 62 real gl.sampler parameters with 100% theme::pal() / theme::litRole()
// compliance (zero hard-coded light/neutral colour literals).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "../core/I18n.h"
#include "../core/Params.h"
#include "../core/Platform.h"
#include "../core/PluginParams.h"
#include "../core/SampleWarp.h"
#include "../engine/ClipSource.h"
#include "../engine/Dsp.h"
#include "../engine/Sample.h"
#include "../engine/TimeStretch.h"
#include "../packs/PacksUi.h"
#include "DuskGridUi.h"
#include "InstrumentSkin.h"
#include "PluginEditorsCommon.h"
#include "WarpWave.h"

namespace gl::samplerdusk {

struct CardMetric {
  std::string id;
  ImVec2 a{0, 0}, b{0, 0};
  float headY = 0.0f;
};

struct LayoutMetrics {
  ImVec2 waveA{0, 0}, waveB{0, 0};
  float pageL = 0.0f, pageR = 0.0f;
  std::vector<std::vector<CardMetric>> rows;
};

struct DrawOpts {
  bool inClipEditor = false;          // hosted inside ClipEditor::mainPage (Header already drawn above)
  ImVec2 availSize{0.0f, 0.0f};       // ClipEditor available body size (fills edge-to-edge cleanly)
  std::function<void()> onReplace;    // Load / Replace sample action
  std::function<void()> onOpenLoupe;  // Edit / Open in Loupe action
  std::function<void(const std::string&)> onDropFile;
  std::function<void(int)> onSetStretchMode;  // custom stretch-mode setter (syncs audio clip when present)
  LayoutMetrics* metrics = nullptr;
};

namespace detail {

using namespace pp;

inline std::string fmtHz(double hz) {
  char b[24];
  if (hz >= 995.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
  else std::snprintf(b, sizeof b, "%.0f Hz", hz);
  return b;
}

inline std::string fmtTime(double sec) {
  char b[24];
  if (sec < 0.0005) std::snprintf(b, sizeof b, "0 ms");
  else if (sec < 0.995) std::snprintf(b, sizeof b, "%.0f ms", sec * 1000.0);
  else if (sec < 9.95) std::snprintf(b, sizeof b, "%.2f s", sec);
  else std::snprintf(b, sizeof b, "%.1f s", sec);
  return b;
}

inline std::string fmtPct(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
  return b;
}

inline std::string fmtSignedPct(double v) {
  const int p = static_cast<int>(std::lround(v * 100.0));
  char b[16];
  if (p == 0) std::snprintf(b, sizeof b, "0%%");
  else std::snprintf(b, sizeof b, "%+d%%", p);
  return b;
}

inline std::string fmtCents(double v) {
  const int c = static_cast<int>(std::lround(v));
  char b[16];
  if (c == 0) std::snprintf(b, sizeof b, "0 ct");
  else std::snprintf(b, sizeof b, "%+d ct", c);
  return b;
}

inline std::string fmtPan(double v) {
  const int p = static_cast<int>(std::lround(v * 100.0));
  char b[16];
  if (std::abs(p) < 2) return "Center";
  std::snprintf(b, sizeof b, "%d%c", std::abs(p), p < 0 ? 'L' : 'R');
  return b;
}

inline std::string fmtRate(double hz) {
  char b[24];
  if (hz < 9.95) std::snprintf(b, sizeof b, "%.2f Hz", hz);
  else std::snprintf(b, sizeof b, "%.1f Hz", hz);
  return b;
}

inline std::string fmtTimes(double x) {
  char b[20];
  std::snprintf(b, sizeof b, "%.2f x", x);
  return b;
}

inline std::string fmtDelayMs(double ms) {
  char b[24];
  if (std::fabs(ms) < 0.05) std::snprintf(b, sizeof b, "0.0 ms");
  else std::snprintf(b, sizeof b, "%+.1f ms", ms);
  return b;
}

inline std::string fmtRoot(double v) { return ed::noteName(std::clamp(static_cast<int>(std::lround(v)), 0, 127)); }

inline void topAccent(const dusk::Canvas& cv, float x, float y, float w, ImU32 col, float alpha = 0.82f) {
  cv.dl->AddRectFilled(cv.p(x + 1.0f, y + 1.0f), cv.p(x + w - 1.0f, y + 4.0f), theme::withAlpha(col, alpha), cv.d(3.5f),
                       ImDrawFlags_RoundCornersTop);
}

inline void rule(const dusk::Canvas& cv, float x, float y, float w) {
  const ImU32 rc = theme::withAlpha(theme::pal().text, cv.c.dark ? 0.09f : 0.13f);
  cv.dl->AddLine(cv.p(x, y), cv.p(x + w, y), rc, 1.0f);
}

inline void vrule(const dusk::Canvas& cv, float x, float y, float h) {
  const ImU32 rc = theme::withAlpha(theme::pal().text, cv.c.dark ? 0.09f : 0.13f);
  cv.dl->AddLine(cv.p(x, y), cv.p(x, y + h), rc, 1.0f);
}

inline bool actionButton(App& a, const dusk::Canvas& cv, const char* id, float x, float y, float w, float h, const char* lbl,
                         const char* hint = nullptr, bool accent = false) {
  const auto& C = cv.c;
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered();
  const float r = cv.d(3.0f);
  if (accent) {
    dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.onTop, C.text, 0.08f) : C.onTop, C.onBot, r);
    cv.dl->AddRect(p0, p1, C.onBorder, r, 0, 1.0f);
  } else {
    dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
    cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), C.cardSheen, 1.0f);
    cv.dl->AddRect(p0, p1, hov ? C.onBorder : C.raisedBorder, r, 0, 1.0f);
  }
  ImGui::PushFont(nullptr, cv.font(9.6f));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.6f), p0, p1, accent ? C.hot : (hov ? C.textHi : C.text), lbl);
  ImGui::PopFont();
  if (hov && hint) a.setHint(hint);
  return clicked;
}

inline bool pidValueBar(App& a, const dusk::Canvas& cv, ParamId pid, int idSeed, float x, float y, float w, float h, const char* label,
                        ImU32 accentCol, const std::function<std::string(double)>& fmt = {}) {
  const Song& s = a.doc.song();
  auto desc = describeParam(s, pid);
  auto cur = getParam(s, pid);
  if (!desc || !cur) return false;
  double val = *cur;
  const double shown = pui::shownValue(a, pid, val);
  ImGui::PushID(idSeed);
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##smp_pvb", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamTrack(a, pid, *desc, val, p0.x, p1.x - p0.x, true);
  const double disp = changed ? val : shown;
  const float norm = static_cast<float>(std::clamp(desc->toNormalized(disp), 0.0, 1.0));
  const auto& C = cv.c;
  const float r = cv.d(3.0f);
  const ImU32 fillCol = accentCol ? accentCol : C.hot;

  cv.dl->AddRectFilled(p0, p1, hov || act ? theme::mix(C.fieldBg, C.raisedTop, 0.25f) : C.fieldBg, r);
  cv.dl->AddRect(p0, p1, act ? C.onBorder : C.fieldBorder, r, 0, 1.0f);
  const bool bip = desc->min < 0.0 && desc->max > 0.0;
  const float bx0 = p0.x + cv.d(2.0f), bx1 = p1.x - cv.d(2.0f), bw = std::max(1.0f, bx1 - bx0);
  const float by0 = p1.y - cv.d(2.8f), by1 = p1.y - cv.d(0.8f);
  if (bip) {
    const float z = bx0 + bw * static_cast<float>(desc->toNormalized(0.0));
    const float vx = bx0 + bw * norm;
    cv.dl->AddRectFilled(ImVec2(std::min(z, vx), by0), ImVec2(std::max(z, vx) + 1.0f, by1), theme::withAlpha(fillCol, 0.88f), 1.0f);
  } else if (norm > 0.002f) {
    cv.dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + bw * norm, by1), theme::withAlpha(fillCol, 0.88f), 1.0f);
  }
  const std::string vs = fmt ? fmt(disp) : desc->format(disp);
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(p1.x - 2.0f, p1.y), true);
  ImGui::PushFont(nullptr, cv.font(9.8f));
  const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.8f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), ly), C.textDim, label);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(9.6f));
  const ImVec2 vsz = ui::TextSizeExact(vs.c_str());
  const float vy = theme::textTop(ImGui::GetFont(), cv.font(9.6f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p1.x - cv.d(6.0f) - vsz.x, vy), act ? C.textHi : fillCol, vs.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  ImGui::PopID();
  return changed;
}

inline void statusField(const dusk::Canvas& cv, float x, float y, float w, float h, const char* label, const char* valText,
                        float fill01, ImU32 accentCol) {
  const auto& C = cv.c;
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(3.0f);
  cv.dl->AddRectFilled(p0, p1, C.fieldBg, r);
  cv.dl->AddRect(p0, p1, C.fieldBorder, r, 0, 1.0f);
  const float bx0 = p0.x + cv.d(2.0f), bx1 = p1.x - cv.d(2.0f), bw = std::max(1.0f, bx1 - bx0);
  const float by0 = p1.y - cv.d(2.8f), by1 = p1.y - cv.d(0.8f);
  const float f = std::clamp(fill01, 0.0f, 1.0f);
  if (f > 0.002f) {
    cv.dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + bw * f, by1), theme::withAlpha(accentCol, 0.85f), 1.0f);
  }
  cv.dl->PushClipRect(ImVec2(p0.x + 2.0f, p0.y), ImVec2(p1.x - 2.0f, p1.y), true);
  ImGui::PushFont(nullptr, cv.font(9.6f));
  const float ly = theme::textTop(ImGui::GetFont(), cv.font(9.6f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), ly), C.textDim, label);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(9.4f));
  const ImVec2 vsz = ui::TextSizeExact(valText);
  const float vy = theme::textTop(ImGui::GetFont(), cv.font(9.4f), p0.y, p1.y - p0.y - cv.d(2.0f));
  cv.dl->AddText(ImVec2(p1.x - cv.d(6.0f) - vsz.x, vy), accentCol, valText);
  ImGui::PopFont();
  cv.dl->PopClipRect();
}

// Coloured segmented pill selector matching Dusk Grid accent per card (amber / cyan / lime / violet).
inline bool accentSegSwitch(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h,
                            const char* const* labels, int count, ImU32 col, float fontPt = 9.4f) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return false;
  const int n = count > 0 ? std::min(count, static_cast<int>(desc->choices.size())) : static_cast<int>(desc->choices.size());
  const int cur = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  const auto& C = cv.c;
  bool changed = false;
  ImGui::PushID(param);
  const float cw = w / static_cast<float>(n);
  const float r = cv.d(3.0f);
  for (int i = 0; i < n; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.5f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##sseg", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur) {
      a.doc.setParam(pid, static_cast<double>(i), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = (i == cur);
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
    if (on) {
      const ImU32 ot = theme::mix(C.cardTop, col, C.dark ? 0.24f : 0.16f);
      const ImU32 ob = theme::mix(C.fieldBg, col, C.dark ? 0.14f : 0.10f);
      dusk::vgradRect(cv.dl, p0, p1, ot, ob, r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(col, C.dark ? 0.70f : 0.80f), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(3.5f), p1.y - cv.d(2.8f)), ImVec2(p1.x - cv.d(3.5f), p1.y - cv.d(0.8f)), col, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), C.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, C.raisedBorder, r, 0, 1.0f);
    }
    const char* lbl = labels ? labels[i] : desc->choices[static_cast<size_t>(i)].c_str();
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(fontPt));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fontPt), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                      on ? col : hov ? C.text : C.textDim, lbl);
    ImGui::PopFont();
    if (hov) a.setHint(desc->name + ": " + desc->choices[static_cast<size_t>(i)]);
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

// 3-choice Time Mode segmented switch mapping UI index (0 Stretch, 1 Rubber Band, 2 Resample)
// to real SmpStretchMode enum values (stretch::kChoices = {1, 7, 0}).
inline void stretchModeSeg(App& a, const PluginTarget& t, const dusk::Canvas& cv, float x, float y, float w, float h, ImU32 col,
                           const std::function<void(int)>& onSet) {
  const ParamId pid = t.pid(SmpStretchMode);
  const double raw = getParam(a.doc.song(), pid).value_or(0.0);
  const stretch::Mode cur = stretch::choiceOf(stretch::modeOf(raw));
  int curI = 0;
  for (int i = 0; i < 3; ++i)
    if (stretch::kChoices[i] == cur) curI = i;
  const auto& C = cv.c;
  const float cw = w / 3.0f;
  const float r = cv.d(3.0f);
  ImGui::PushID(SmpStretchMode);
  for (int i = 0; i < 3; ++i) {
    const stretch::Mode m = stretch::kChoices[i];
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i < 2 ? 1.5f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##stm", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != curI) {
      const int pick = static_cast<int>(m);
      if (onSet) onSet(pick);
      else a.doc.setParam(pid, static_cast<double>(pick), false);
    }
    const bool hov = ImGui::IsItemHovered(), on = (i == curI);
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
    if (on) {
      const ImU32 ot = theme::mix(C.cardTop, col, C.dark ? 0.24f : 0.16f);
      const ImU32 ob = theme::mix(C.fieldBg, col, C.dark ? 0.14f : 0.10f);
      dusk::vgradRect(cv.dl, p0, p1, ot, ob, r);
      cv.dl->AddRect(p0, p1, theme::withAlpha(col, C.dark ? 0.72f : 0.82f), r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(3.5f), p1.y - cv.d(2.8f)), ImVec2(p1.x - cv.d(3.5f), p1.y - cv.d(0.8f)), col, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), C.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, C.raisedBorder, r, 0, 1.0f);
    }
    const char* lbl = i18n::tr(stretch::modeName(m));
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(9.2f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.2f), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                      on ? col : hov ? C.text : C.textDim, lbl);
    ImGui::PopFont();
    if (hov) a.setHint(std::string("Time mode: ") + stretch::modeHint(m));
    ImGui::PopID();
  }
  ImGui::PopID();
}

// Glowing TIME FOLLOWS TEMPO (SmpFitTempo) interactive pill.
inline void fitTempoPill(App& a, const PluginTarget& t, const dusk::Canvas& cv, float x, float y, float w, float h, ImU32 colHot, ImU32 colLed) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(SmpFitTempo);
  auto desc = describeParam(s, pid);
  if (!desc) return;
  double val = getParam(s, pid).value_or(0.0);
  const auto& C = cv.c;
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::PushID(SmpFitTempo);
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##smp_fit", cv.sz(w, h));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  pui::devItemHere(pid);
  pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
  const ImGuiIO& io = ImGui::GetIO();
  if (act && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) {
    const double next = std::clamp(val + static_cast<double>(io.MouseDelta.x) * 0.5, 0.0, 1000.0);
    a.doc.setParam(pid, next, true);
    val = next;
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    a.doc.setParam(pid, 0.0, false);
    val = 0.0;
  } else if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    const double next = val > 0.01 ? 0.0 : std::clamp(s.tempo, 20.0, 400.0);
    a.doc.setParam(pid, next, false);
    val = next;
  } else if (hov && io.MouseWheel != 0.0f) {
    const double next = std::clamp(val + static_cast<double>(io.MouseWheel) * 1.0, 0.0, 1000.0);
    a.doc.setParam(pid, next, false);
    val = next;
  }

  const bool on = val > 0.01;
  const float r = cv.d(3.5f);
  if (on) {
    dusk::vgradRect(cv.dl, p0, p1, C.onTop, C.onBot, r);
    cv.dl->AddRect(p0, p1, C.onBorder, r, 0, 1.0f);
    cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(2.8f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(0.8f)), colHot, 1.0f);
  } else {
    cv.dl->AddRectFilled(p0, p1, hov ? theme::mix(C.fieldBg, C.raisedTop, 0.25f) : C.fieldBg, r);
    cv.dl->AddRect(p0, p1, hov ? C.onBorder : C.fieldBorder, r, 0, 1.0f);
  }

  const ImVec2 lc(p0.x + cv.d(12.0f), (p0.y + p1.y) * 0.5f);
  const float lr = cv.d(3.2f);
  if (on) {
    if (C.dark) cv.dl->AddCircleFilled(lc, lr * 2.1f, theme::withAlpha(colLed, 0.26f), 14);
    cv.dl->AddCircleFilled(lc, lr, colLed, 14);
  } else {
    cv.dl->AddCircleFilled(lc, lr, C.wellBg, 14);
    cv.dl->AddCircle(lc, lr, C.textFaint, 14, 1.0f);
  }

  const float tx = p0.x + cv.d(22.0f);
  cv.dl->PushClipRect(ImVec2(tx, p0.y), ImVec2(p1.x - cv.d(5.0f), p1.y), true);
  ImGui::PushFont(app().fontMonoBold, cv.font(7.6f));
  cv.dl->AddText(ImVec2(tx, p0.y + cv.d(3.5f)), C.textDim, "TIME FOLLOWS TEMPO");
  ImGui::PopFont();
  char vbuf[48];
  if (on) std::snprintf(vbuf, sizeof vbuf, "follows from %.1f BPM", val);
  else std::snprintf(vbuf, sizeof vbuf, "fixed tempo (double-click to set)");
  ImGui::PushFont(on ? app().fontMonoBold : app().fontMono, cv.font(9.4f));
  cv.dl->AddText(ImVec2(tx, p0.y + cv.d(15.0f)), on ? colHot : C.textDim, vbuf);
  ImGui::PopFont();
  cv.dl->PopClipRect();

  if (hov) a.setHint("Time follows tempo: drag or scroll to set source BPM, double-click to toggle song BPM, right-click for fixed");
  ImGui::PopID();
}

// Compute normalised DAHDSR points inside [x0..x1] x [yTop..yBot].
inline void computeDahdsr(float x0, float x1, float yTop, float yBot, double del, double att, double hold, double dec, double sus, double rel,
                          ImVec2 pts[7]) {
  auto tN = [](double sec, double scale) { return static_cast<float>(std::log10(1.0 + std::max(0.0, sec) * scale) / std::log10(1.0 + 10.0 * scale)); };
  const float w = std::max(1.0f, x1 - x0);
  const float fDel = del > 0.0005 ? std::max(0.03f, tN(del, 6.0) * 0.14f) : 0.0f;
  const float fAtt = std::max(0.03f, tN(att, 25.0) * 0.20f);
  const float fHold = hold > 0.0005 ? std::max(0.03f, tN(hold, 8.0) * 0.14f) : 0.0f;
  const float fDec = std::max(0.05f, tN(dec, 6.0) * 0.24f);
  const float fSus = 0.18f;
  const float fRel = std::max(0.05f, tN(rel, 6.0) * 0.20f);
  const float total = std::max(0.01f, fDel + fAtt + fHold + fDec + fSus + fRel);
  const float xs0 = x0;
  const float xs1 = xs0 + w * (fDel / total);
  const float xs2 = xs1 + w * (fAtt / total);
  const float xs3 = xs2 + w * (fHold / total);
  const float xs4 = xs3 + w * (fDec / total);
  const float xs5 = xs4 + w * (fSus / total);
  const float xs6 = std::min(x1, xs5 + w * (fRel / total));
  const float ys = yBot - (yBot - yTop) * static_cast<float>(std::clamp(sus, 0.0, 1.0));
  pts[0] = ImVec2(xs0, yBot);
  pts[1] = ImVec2(xs1, yBot);
  pts[2] = ImVec2(xs2, yTop);
  pts[3] = ImVec2(xs3, yTop);
  pts[4] = ImVec2(xs4, ys);
  pts[5] = ImVec2(xs5, ys);
  pts[6] = ImVec2(xs6, yBot);
}

inline void drawHeroWaveform(App& a, const PluginTarget& t, const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, const PluginState& st,
                             const SamplePtr& smp, ImU32 colHot, ImU32 colMod, ImU32 colLed,
                             const std::function<void(const std::string&)>& onDrop) {
  static std::map<uint64_t, int> dragHandle;
  int& drag = dragHandle[t.key()];
  const auto& C = cv.c;
  const auto& P = theme::pal();
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float padL = cv.d(6.0f), padR = cv.d(6.0f), padT = cv.d(17.0f), padB = cv.d(15.0f);
  const float pw = std::max(1.0f, w - padL - padR), ph = std::max(1.0f, h - padT - padB);
  const float cyL = p0.y + padT + ph * 0.28f, cyR = p0.y + padT + ph * 0.72f;
  const float ampH = ph * 0.21f;

  // Interactive button beneath waveform (Warp button takes priority over it via SetNextItemAllowOverlap)
  ImGui::SetCursorScreenPos(p0);
  ImGui::SetNextItemAllowOverlap();
  ImGui::InvisibleButton("##smp_herowave", ImVec2(w, h));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();

  // Drag & drop audio file
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_FILE")) {
      const std::string path(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize));
      if (isAudioFile(path)) {
        if (onDrop) onDrop(path);
        else if (t.isChannel()) a.doc.editChannel(t.owner, "load sample", [&](Channel& c) { c.plugin.data = path; });
      }
    }
    ImGui::EndDragDropTarget();
  }

  // Beat / time grid along top
  ImGui::PushFont(app().fontMono, cv.font(7.6f));
  for (int b = 0; b <= 8; ++b) {
    const float gx = p0.x + padL + (static_cast<float>(b) / 8.0f) * pw;
    cv.dl->AddLine(ImVec2(gx, p0.y + padT), ImVec2(gx, p0.y + padT + ph), b % 4 == 0 ? C.gridLine : C.gridSub, 1.0f);
    if (b < 8) {
      char tick[12];
      std::snprintf(tick, sizeof tick, "%d.%d", (b / 4) + 1, (b % 4) + 1);
      cv.dl->AddText(ImVec2(gx + cv.d(3.0f), p0.y + cv.d(4.0f)), b % 4 == 0 ? C.textDim : C.textFaint, tick);
    }
  }
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, cyL), ImVec2(p1.x - padR, cyL), C.gridSub, cv.d(2.0f), cv.d(4.0f));
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, cyR), ImVec2(p1.x - padR, cyR), C.gridSub, cv.d(2.0f), cv.d(4.0f));
  cv.dl->AddText(ImVec2(p0.x + padL + cv.d(3.0f), cyL - ampH + cv.d(1.0f)), C.textFaint, "L");
  cv.dl->AddText(ImVec2(p0.x + padL + cv.d(3.0f), cyR - ampH + cv.d(1.0f)), C.textFaint, "R");
  ImGui::PopFont();

  const float startP = std::clamp(ed::val(st, SmpStart), 0.0f, 1.0f);
  const float endP = std::clamp(ed::val(st, SmpEnd, 1.0f), std::min(1.0f, startP + 0.001f), 1.0f);
  const bool loopOn = ed::bval(st, SmpLoop);
  const float loopS = std::clamp(ed::val(st, SmpLoopStart), 0.0f, 1.0f);
  const float loopE = std::clamp(ed::val(st, SmpLoopEnd, 1.0f), std::min(1.0f, loopS + 0.001f), 1.0f);
  const float fadeIn = std::clamp(ed::val(st, SmpFadeIn), 0.0f, 0.5f);
  const float fadeOut = std::clamp(ed::val(st, SmpFadeOut), 0.0f, 0.5f);
  const float loopXf = std::clamp(ed::val(st, SmpLoopXfade), 0.0f, 0.5f);
  const bool reverse = ed::bval(st, SmpReverse);
  const bool swapSt = ed::bval(st, SmpSwapStereo);

  // Stereo L/R waveform rendering from actual loaded sample (or clean empty prompt)
  const SampleWarp sw8 = sampleWarpOf(st);
  const SamplePtr shownPtr = t.isChannel() ? warpwave::shownSample(sw8, smp) : smp;
  const Sample* shown = shownPtr.get();
  if (shown && shown->frames() >= 2) {
    const size_t nf = shown->frames();
    const int cols = std::clamp(static_cast<int>(pw * 0.55f), 64, 320);
    static std::vector<float> hiL, loL, hiR, loR;
    hiL.resize(static_cast<size_t>(cols));
    loL.resize(static_cast<size_t>(cols));
    hiR.resize(static_cast<size_t>(cols));
    loR.resize(static_cast<size_t>(cols));
    float pk = 1e-4f;
    for (int i = 0; i < cols; ++i) {
      const int idx = reverse ? (cols - 1 - i) : i;
      const size_t a0 = nf * static_cast<size_t>(idx) / static_cast<size_t>(cols);
      const size_t a1 = std::max(a0 + 1, nf * static_cast<size_t>(idx + 1) / static_cast<size_t>(cols));
      const size_t step = std::max<size_t>(1, (a1 - a0) / 36);
      float mxL = 0, mnL = 0, mxR = 0, mnR = 0;
      for (size_t k = a0; k < a1 && k < nf; k += step) {
        const float vl = swapSt ? shown->right[k] : shown->left[k];
        const float vr = swapSt ? shown->left[k] : shown->right[k];
        mxL = std::max(mxL, vl), mnL = std::min(mnL, vl);
        mxR = std::max(mxR, vr), mnR = std::min(mnR, vr);
      }
      hiL[static_cast<size_t>(i)] = mxL, loL[static_cast<size_t>(i)] = mnL;
      hiR[static_cast<size_t>(i)] = mxR, loR[static_cast<size_t>(i)] = mnR;
      pk = std::max({pk, mxL, -mnL, mxR, -mnR});
    }
    const float normK = std::min(6.0f, 0.94f / pk);
    const ImU32 waveColL = theme::mix(colMod, C.text, C.dark ? 0.42f : 0.25f);
    const ImU32 waveColR = theme::mix(colMod, C.textDim, C.dark ? 0.22f : 0.14f);
    const ImU32 fillL = theme::withAlpha(waveColL, C.dark ? 0.48f : 0.42f);
    const ImU32 fillR = theme::withAlpha(waveColR, C.dark ? 0.44f : 0.38f);
    const ImU32 rimL = theme::withAlpha(waveColL, 0.88f);
    const ImU32 rimR = theme::withAlpha(waveColR, 0.82f);

    static std::vector<ImVec2> topL, botL, topR, botR;
    topL.resize(static_cast<size_t>(cols));
    botL.resize(static_cast<size_t>(cols));
    topR.resize(static_cast<size_t>(cols));
    botR.resize(static_cast<size_t>(cols));
    const float regSpan = std::max(0.001f, endP - startP);
    for (int i = 0; i < cols; ++i) {
      const float u = static_cast<float>(i) / static_cast<float>(cols - 1);
      float fg = 1.0f;
      if (u >= startP && u <= endP) {
        const float rel = (u - startP) / regSpan;
        if (fadeIn > 0.001f && rel < fadeIn) fg *= std::clamp(rel / fadeIn, 0.05f, 1.0f);
        if (fadeOut > 0.001f && rel > 1.0f - fadeOut) fg *= std::clamp((1.0f - rel) / fadeOut, 0.05f, 1.0f);
      }
      const float x = p0.x + padL + u * pw;
      const float hLt = std::max(cv.d(0.8f), std::fabs(hiL[static_cast<size_t>(i)]) * normK * fg * ampH);
      const float hLb = std::max(cv.d(0.8f), std::fabs(loL[static_cast<size_t>(i)]) * normK * fg * ampH);
      const float hRt = std::max(cv.d(0.8f), std::fabs(hiR[static_cast<size_t>(i)]) * normK * fg * ampH);
      const float hRb = std::max(cv.d(0.8f), std::fabs(loR[static_cast<size_t>(i)]) * normK * fg * ampH);
      topL[static_cast<size_t>(i)] = ImVec2(x, cyL - hLt);
      botL[static_cast<size_t>(i)] = ImVec2(x, cyL + hLb);
      topR[static_cast<size_t>(i)] = ImVec2(x, cyR - hRt);
      botR[static_cast<size_t>(i)] = ImVec2(x, cyR + hRb);
      // Fast vertical bar fill (handles non-convex waveform cleanly)
      const float bw = std::max(1.0f, pw / static_cast<float>(cols) + 0.5f);
      cv.dl->AddRectFilled(ImVec2(x - bw * 0.5f, cyL - hLt), ImVec2(x + bw * 0.5f, cyL + hLb), fillL);
      cv.dl->AddRectFilled(ImVec2(x - bw * 0.5f, cyR - hRt), ImVec2(x + bw * 0.5f, cyR + hRb), fillR);
    }
    cv.dl->AddPolyline(topL.data(), cols, rimL, 0, cv.d(1.0f));
    cv.dl->AddPolyline(botL.data(), cols, rimL, 0, cv.d(1.0f));
    cv.dl->AddPolyline(topR.data(), cols, rimR, 0, cv.d(1.0f));
    cv.dl->AddPolyline(botR.data(), cols, rimR, 0, cv.d(1.0f));
  } else {
    ImGui::PushFont(nullptr, cv.font(10.5f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(10.5f), ImVec2(p0.x + padL, p0.y + padT), ImVec2(p1.x - padR, p0.y + padT + ph),
                      C.textFaint, st.data.empty() ? "Drop an audio file here, or click Replace sample..." : "Decoding sample...");
    ImGui::PopFont();
  }

  const float xStart = p0.x + padL + startP * pw;
  const float xEnd = p0.x + padL + endP * pw;
  const float xLoop0 = p0.x + padL + loopS * pw;
  const float xLoop1 = p0.x + padL + loopE * pw;
  const float yTop = p0.y + padT, yBot = p0.y + padT + ph;

  // Start / End shaded trim curtains
  const ImU32 curtainCol = theme::withAlpha(P.dark ? P.surface950 : P.surface700, C.dark ? 0.72f : 0.44f);
  if (xStart > p0.x + padL + 0.5f) cv.dl->AddRectFilled(ImVec2(p0.x + padL, yTop), ImVec2(xStart, yBot), curtainCol);
  if (xEnd < p0.x + padL + pw - 0.5f) cv.dl->AddRectFilled(ImVec2(xEnd, yTop), ImVec2(p0.x + padL + pw, yBot), curtainCol);

  // Loop region + Crossfade wedges + top amber bar
  if (loopOn && xLoop1 > xLoop0 + 1.0f) {
    cv.dl->AddRectFilled(ImVec2(xLoop0, yTop), ImVec2(xLoop1, yBot), theme::withAlpha(colHot, C.dark ? 0.08f : 0.11f));
    const float xXf = (xLoop1 - xLoop0) * loopXf;
    if (xXf > 1.0f) {
      const float wH = std::min(ph * 0.35f, cv.d(24.0f));
      cv.dl->AddTriangleFilled(ImVec2(xLoop1 - xXf, yBot), ImVec2(xLoop1, yBot - wH), ImVec2(xLoop1, yBot), theme::withAlpha(colHot, 0.30f));
      cv.dl->AddTriangleFilled(ImVec2(xLoop0, yBot - wH), ImVec2(xLoop0 + xXf, yBot), ImVec2(xLoop0, yBot), theme::withAlpha(colHot, 0.24f));
    }
    cv.dl->AddRectFilled(ImVec2(xLoop0, yTop), ImVec2(xLoop1, yTop + cv.d(3.8f)), theme::withAlpha(colHot, 0.85f), cv.d(1.0f));
  }

  // Fade In / Fade Out dashed lime curves + glowing handles
  const float spanW = std::max(1.0f, xEnd - xStart);
  if (fadeIn > 0.002f) {
    const float xFi = xStart + fadeIn * spanW;
    constexpr int kFN = 14;
    ImVec2 fp[kFN + 1];
    for (int i = 0; i <= kFN; ++i) {
      const float u = static_cast<float>(i) / static_cast<float>(kFN);
      const float cu = 1.0f - (1.0f - u) * (1.0f - u);
      fp[i] = ImVec2(xStart + u * (xFi - xStart), yBot - cu * (ph - cv.d(2.0f)));
    }
    for (int i = 0; i < kFN; i += 2) cv.dl->AddLine(fp[i], fp[i + 1], colLed, cv.d(1.4f));
    dusk::glowDot(cv.dl, ImVec2(xFi, yTop + cv.d(3.5f)), cv.d(2.6f), colLed, C.dark);
  }
  if (fadeOut > 0.002f) {
    const float xFo = xEnd - fadeOut * spanW;
    constexpr int kFN = 14;
    ImVec2 fp[kFN + 1];
    for (int i = 0; i <= kFN; ++i) {
      const float u = static_cast<float>(i) / static_cast<float>(kFN);
      const float cu = 1.0f - u * u;
      fp[i] = ImVec2(xFo + u * (xEnd - xFo), yBot - cu * (ph - cv.d(2.0f)));
    }
    for (int i = 0; i < kFN; i += 2) cv.dl->AddLine(fp[i], fp[i + 1], colLed, cv.d(1.4f));
    dusk::glowDot(cv.dl, ImVec2(xFo, yTop + cv.d(3.5f)), cv.d(2.6f), colLed, C.dark);
  }

  // Live superimposed translucent Volume DAHDSR (amber) + Filter Env (dashed cyan) curves
  {
    const float eTop = yTop + cv.d(8.0f), eBot = yBot - cv.d(3.0f);
    ImVec2 vPts[7];
    computeDahdsr(xStart, xEnd, eTop, eBot, ed::val(st, SmpEnvDelay), ed::val(st, SmpAttack, 0.0005f), ed::val(st, SmpEnvHold),
                  ed::val(st, SmpDecay, 10.0f), ed::val(st, SmpSustain, 1.0f), ed::val(st, SmpRelease, 0.02f), vPts);
    cv.dl->AddPolyline(vPts, 7, theme::withAlpha(colHot, 0.90f), 0, cv.d(1.65f));
    for (int idx : {2, 4, 5}) dusk::glowDot(cv.dl, vPts[idx], cv.d(2.5f), colHot, C.dark);

    if (ed::ival(st, SmpFilterType) > 0 || std::fabs(ed::val(st, SmpFiltEnv)) > 0.01f) {
      ImVec2 fPts[7];
      computeDahdsr(xStart, xEnd, eTop + cv.d(10.0f), eBot, 0.0, ed::val(st, SmpFiltAttack, 0.001f), 0.0,
                    ed::val(st, SmpFiltDecay, 0.3f), ed::val(st, SmpFiltSustain), ed::val(st, SmpFiltRelease, 0.3f), fPts);
      for (int i = 0; i < 6; ++i) dusk::dashedLine(cv.dl, fPts[i], fPts[i + 1], theme::withAlpha(colMod, 0.85f), cv.d(4.0f), cv.d(2.5f), cv.d(1.3f));
    }
  }

  // Draggable Start / End / Loop In / Loop Out handles
  const bool warping = t.isChannel() && sw8.on;
  const int mkParams[4] = {SmpStart, SmpEnd, SmpLoopStart, SmpLoopEnd};
  const float mkX[4] = {xStart, xEnd, xLoop0, xLoop1};
  const ImU32 mkCol[4] = {C.textHi, C.textHi, colHot, colHot};
  const ImGuiIO& io = ImGui::GetIO();
  int nearMk = -1;
  if (!warping && (hov || act)) {
    float best = cv.d(10.0f);
    for (int k = 0; k < 4; ++k) {
      if (k >= 2 && !loopOn) continue;
      const float dist = std::fabs(io.MousePos.x - mkX[k]);
      if (dist < best) best = dist, nearMk = k;
    }
  }
  if (ImGui::IsItemActivated()) drag = nearMk;
  if (act && drag >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.5f)) {
    const int k = drag, other = k ^ 1;
    const double otherVal = ed::val(st, mkParams[other], other % 2 ? 1.0f : 0.0f);
    const double v = clampTrimHandle(k % 2 == 1, static_cast<double>((io.MousePos.x - (p0.x + padL)) / pw), otherVal,
                                     smp ? smp->seconds() : 0.0);
    a.doc.setParam(t.pid(mkParams[k]), v, true);
  }
  if (ImGui::IsItemDeactivated()) {
    if (drag >= 0) a.doc.endGesture();
    drag = -1;
  }
  if (nearMk >= 0 || (act && drag >= 0)) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);

  for (int k = 0; k < 4; ++k) {
    if (k >= 2 && !loopOn) continue;
    const bool lit = nearMk == k || (act && drag == k);
    cv.dl->AddLine(ImVec2(mkX[k], yTop), ImVec2(mkX[k], yBot), mkCol[k], lit ? cv.d(2.4f) : cv.d(1.5f));
    const float tw = cv.d(6.0f), th = cv.d(7.5f);
    if (k % 2 == 0) cv.dl->AddTriangleFilled(ImVec2(mkX[k], yTop), ImVec2(mkX[k] + tw, yTop), ImVec2(mkX[k], yTop + th), mkCol[k]);
    else cv.dl->AddTriangleFilled(ImVec2(mkX[k], yTop), ImVec2(mkX[k] - tw, yTop), ImVec2(mkX[k], yTop + th), mkCol[k]);
  }

  // Bottom handle readouts (clamped inside well with zero overlap)
  ImGui::PushFont(app().fontMonoBold, cv.font(7.5f));
  const float ly = p1.y - cv.d(12.0f);
  char sBuf[24], eBuf[24], liBuf[28], loBuf[40];
  std::snprintf(sBuf, sizeof sBuf, "START %d%%", static_cast<int>(std::lround(startP * 100.0f)));
  std::snprintf(eBuf, sizeof eBuf, "END %d%%", static_cast<int>(std::lround(endP * 100.0f)));
  const ImVec2 sSz = ui::TextSizeExact(sBuf), eSz = ui::TextSizeExact(eBuf);
  const float sxLbl = std::clamp(xStart + cv.d(4.0f), p0.x + padL, p1.x - padR - sSz.x);
  const float exLbl = std::clamp(xEnd - cv.d(4.0f) - eSz.x, sxLbl + sSz.x + cv.d(8.0f), p1.x - padR - eSz.x);
  cv.dl->AddText(ImVec2(sxLbl, ly), C.textHi, sBuf);
  cv.dl->AddText(ImVec2(exLbl, ly), C.textHi, eBuf);
  if (loopOn) {
    std::snprintf(liBuf, sizeof liBuf, "LOOP IN %d%%", static_cast<int>(std::lround(loopS * 100.0f)));
    std::snprintf(loBuf, sizeof loBuf, "LOOP OUT %d%% \xC2\xB7 XF %d%%", static_cast<int>(std::lround(loopE * 100.0f)),
                  static_cast<int>(std::lround(loopXf * 100.0f)));
    const ImVec2 liSz = ui::TextSizeExact(liBuf), loSz = ui::TextSizeExact(loBuf);
    const float liX = std::max(sxLbl + sSz.x + cv.d(10.0f), xLoop0 + cv.d(4.0f));
    const float loX = std::min(exLbl - cv.d(10.0f) - loSz.x, xLoop1 - cv.d(4.0f) - loSz.x);
    if (liX + liSz.x + cv.d(8.0f) < loX) {
      cv.dl->AddText(ImVec2(liX, ly), colHot, liBuf);
      cv.dl->AddText(ImVec2(loX, ly), colHot, loBuf);
    }
  }
  ImGui::PopFont();

  if (hov)
    a.setHint(warping ? "Warp mode: click to add a warp marker, drag to stretch, double-click removes it"
                      : "Interactive stereo waveform · drag Start/End/Loop handles or drop an audio file");
  if (t.isChannel()) warpwave::sampleWell(a, t.owner, "##smpwarp", p0, p1, smp, C.text);
}

inline void drawDualEnvScope(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, const PluginState& st, ImU32 colHot, ImU32 colMod) {
  const auto& C = cv.c;
  const float padL = cv.d(6.0f), padR = cv.d(6.0f), padT = cv.d(16.0f), padB = cv.d(8.0f);
  const float yTop = p0.y + padT + cv.d(2.0f), yBot = p1.y - padB;
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, yBot), ImVec2(p1.x - padR, yBot), C.gridLine, cv.d(2.5f), cv.d(3.5f));
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, (yTop + yBot) * 0.5f), ImVec2(p1.x - padR, (yTop + yBot) * 0.5f), C.gridSub, cv.d(2.0f), cv.d(4.0f));

  ImVec2 vPts[7], fPts[7];
  computeDahdsr(p0.x + padL, p1.x - padR, yTop, yBot, ed::val(st, SmpEnvDelay), ed::val(st, SmpAttack, 0.0005f), ed::val(st, SmpEnvHold),
                ed::val(st, SmpDecay, 10.0f), ed::val(st, SmpSustain, 1.0f), ed::val(st, SmpRelease, 0.02f), vPts);
  computeDahdsr(p0.x + padL, p1.x - padR, yTop + cv.d(6.0f), yBot, 0.0, ed::val(st, SmpFiltAttack, 0.001f), 0.0,
                ed::val(st, SmpFiltDecay, 0.3f), ed::val(st, SmpFiltSustain), ed::val(st, SmpFiltRelease, 0.3f), fPts);
  dusk::glowPoly(cv.dl, fPts, 7, theme::withAlpha(colMod, ed::ival(st, SmpFilterType) > 0 ? 0.90f : 0.45f), cv.d(1.35f), C.dark);
  dusk::fillUnder(cv.dl, vPts, 7, yBot, colHot, C.dark ? 0.24f : 0.16f, 0.0f, yTop);
  dusk::glowPoly(cv.dl, vPts, 7, colHot, cv.d(1.65f), C.dark);
  dusk::glowDot(cv.dl, vPts[2], cv.d(2.4f), colHot, C.dark);
  dusk::glowDot(cv.dl, vPts[4], cv.d(2.4f), colHot, C.dark);

  ImGui::PushFont(app().fontMonoBold, cv.font(7.6f));
  cv.dl->AddText(ImVec2(p0.x + padL, p0.y + cv.d(3.5f)), C.textFaint, "VOLUME & FILTER ENVELOPES");
  ImGui::PopFont();
  char susBuf[20];
  std::snprintf(susBuf, sizeof susBuf, "SUS %d%%", static_cast<int>(std::lround(ed::val(st, SmpSustain, 1.0f) * 100.0f)));
  ImGui::PushFont(app().fontMono, cv.font(7.6f));
  const ImVec2 ss = ui::TextSizeExact(susBuf);
  cv.dl->AddText(ImVec2(p1.x - padR - ss.x, p0.y + cv.d(3.5f)), colHot, susBuf);
  ImGui::PopFont();
}

inline void drawFilterBodeScope(App& a, const PluginTarget& t, const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, const PluginState& st,
                                ImU32 colHot, ImU32 colMod) {
  const auto& C = cv.c;
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float padL = cv.d(6.0f), padR = cv.d(6.0f), padT = cv.d(16.0f), padB = cv.d(13.0f);
  const float pw = std::max(1.0f, w - padL - padR), ph = std::max(1.0f, h - padT - padB);
  const double sr = a.engine.sampleRate();
  constexpr double kFMin = 20.0, kFMax = 20000.0;
  const double logSpan = std::log10(kFMax) - std::log10(kFMin);
  auto fToX = [&](double f) {
    const double u = std::clamp((std::log10(std::clamp(f, kFMin, kFMax)) - std::log10(kFMin)) / logSpan, 0.0, 1.0);
    return p0.x + padL + static_cast<float>(u) * pw;
  };
  const float y0 = p0.y + padT + ph * 0.42f;
  auto dbToY = [&](double db) {
    return std::clamp(y0 - static_cast<float>(std::clamp(db, -24.0, 14.0)) * (ph * 0.50f / 22.0f), p0.y + padT + cv.d(2.0f), p0.y + padT + ph - cv.d(2.0f));
  };

  dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, y0), ImVec2(p1.x - padR, y0), C.gridLine, cv.d(2.5f), cv.d(3.5f));
  ImGui::PushFont(app().fontMono, cv.font(7.2f));
  static constexpr double kFT[3] = {100.0, 1000.0, 10000.0};
  static const char* const kFL[3] = {"100", "1k", "10k"};
  for (int i = 0; i < 3; ++i) {
    const float fx = fToX(kFT[i]);
    dusk::dashedLine(cv.dl, ImVec2(fx, p0.y + padT), ImVec2(fx, p0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(4.0f));
    const ImVec2 ts = ui::TextSizeExact(kFL[i]);
    cv.dl->AddText(ImVec2(fx - ts.x * 0.5f, p1.y - cv.d(11.0f)), C.textFaint, kFL[i]);
  }
  ImGui::PopFont();

  const int ftype = std::clamp(ed::ival(st, SmpFilterType), 0, 5);
  const double cutoff = std::clamp(static_cast<double>(ed::val(st, SmpCutoff, 20000.0f)), 20.0, 20000.0);
  const double reso = std::clamp(static_cast<double>(ed::val(st, SmpReso)), 0.0, 1.0);
  const double fenv = std::clamp(static_cast<double>(ed::val(st, SmpFiltEnv)), -1.0, 1.0);
  const bool active = ftype > 0;
  const int svfMode = ftype <= 2 ? 0 : ftype - 2;  // 1=LP12, 2=LP24, 3=BP, 4=HP, 5=Notch
  const double slope = ftype == 2 ? 2.0 : 1.0;

  constexpr int N = 72;
  ImVec2 pts[N + 1];
  if (active && std::fabs(fenv) > 0.02) {
    const double envCut = std::clamp(cutoff * std::pow(2.0, fenv * 5.0), 20.0, 20000.0);
    for (int i = 0; i <= N; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(N);
      const double f = kFMin * std::pow(kFMax / kFMin, u);
      const double db = ed::svfResponseDb(svfMode, envCut, reso, f, sr) * slope;
      pts[i] = ImVec2(p0.x + padL + static_cast<float>(u) * pw, dbToY(db));
    }
    for (int i = 0; i < N; i += 2) cv.dl->AddLine(pts[i], pts[i + 1], theme::withAlpha(colHot, 0.72f), cv.d(1.2f));
  }
  for (int i = 0; i <= N; ++i) {
    const double u = static_cast<double>(i) / static_cast<double>(N);
    const double f = kFMin * std::pow(kFMax / kFMin, u);
    const double db = active ? ed::svfResponseDb(svfMode, cutoff, reso, f, sr) * slope : 0.0;
    pts[i] = ImVec2(p0.x + padL + static_cast<float>(u) * pw, dbToY(db));
  }
  const ImU32 curveCol = active ? colMod : theme::withAlpha(colMod, 0.45f);
  dusk::fillUnder(cv.dl, pts, N + 1, p0.y + padT + ph, curveCol, C.dark ? 0.24f : 0.16f, 0.0f, p0.y + padT);
  dusk::glowPoly(cv.dl, pts, N + 1, curveCol, cv.d(1.65f), C.dark);
  if (active) {
    const ImVec2 node(fToX(cutoff), dbToY(ed::svfResponseDb(svfMode, cutoff, reso, cutoff, sr) * slope));
    cv.dl->AddCircleFilled(node, cv.d(3.2f), C.wellBg, 14);
    cv.dl->AddCircle(node, cv.d(3.2f), colMod, 14, cv.d(1.6f));
  }

  static const char* const kFNames[6] = {"OFF", "LP12", "LP24", "BP", "HP", "NOTCH"};
  char leftCap[32], rightCap[32];
  std::snprintf(leftCap, sizeof leftCap, "FILTER BODE \xC2\xB7 %s", kFNames[ftype]);
  std::snprintf(rightCap, sizeof rightCap, "%s \xC2\xB7 Q %d%%", fmtHz(cutoff).c_str(), static_cast<int>(std::lround(reso * 100.0)));
  ImGui::PushFont(app().fontMonoBold, cv.font(7.5f));
  cv.dl->AddText(ImVec2(p0.x + padL, p0.y + cv.d(3.5f)), C.textFaint, leftCap);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(7.5f));
  const ImVec2 rs = ui::TextSizeExact(rightCap);
  cv.dl->AddText(ImVec2(p1.x - padR - rs.x, p0.y + cv.d(3.5f)), active ? colMod : C.textDim, rightCap);
  ImGui::PopFont();

  dusk::graphDrag(a, t, "##smp_fbode", p0, p1, SmpCutoff, SmpReso, "Filter: drag sideways for the cutoff, up and down for the resonance");
}

inline void drawLfoScope(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, const PluginState& st, ImU32 colLed) {
  const auto& C = cv.c;
  const float padL = cv.d(5.0f), padR = cv.d(5.0f), padT = cv.d(14.0f), padB = cv.d(5.0f);
  const float pw = std::max(1.0f, (p1.x - p0.x) - padL - padR), ph = std::max(1.0f, (p1.y - p0.y) - padT - padB);
  const float cy = p0.y + padT + ph * 0.54f;
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, cy), ImVec2(p1.x - padR, cy), C.gridSub, cv.d(2.0f), cv.d(3.5f));

  const int tgt = std::clamp(ed::ival(st, SmpLfoTarget), 0, 4);
  const int shp = std::clamp(ed::ival(st, SmpLfoShape), 0, 2);
  const float rate = std::clamp(ed::val(st, SmpLfoRate, 2.0f), 0.01f, 20.0f);
  const float amt = std::clamp(ed::val(st, SmpLfoAmount), -1.0f, 1.0f);
  const float del = std::clamp(ed::val(st, SmpLfoDelay), 0.0f, 5.0f);
  const float delFrac = std::clamp(del / 1.5f, 0.0f, 0.42f);
  if (delFrac > 0.01f) {
    cv.dl->AddRectFilled(ImVec2(p0.x + padL, p0.y + padT), ImVec2(p0.x + padL + pw * delFrac, p0.y + padT + ph),
                         theme::withAlpha(colLed, C.dark ? 0.07f : 0.10f));
  }

  const float cycles = std::clamp(1.2f + std::log2(1.0f + rate) * 0.75f, 1.5f, 4.5f);
  const float depth = 0.25f + 0.75f * std::fabs(amt);
  const float sign = amt < 0.0f ? -1.0f : 1.0f;
  constexpr int N = 64;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const float u = static_cast<float>(i) / static_cast<float>(N);
    const float ramp = delFrac <= 0.005f ? 1.0f : (u < delFrac ? 0.0f : std::min(1.0f, (u - delFrac) / 0.18f));
    const float phU = std::fmod(u * cycles, 1.0f);
    float wv = 0.0f;
    if (shp == 1) wv = phU < 0.25f ? phU * 4.0f : phU < 0.75f ? 2.0f - phU * 4.0f : phU * 4.0f - 4.0f;
    else if (shp == 2) wv = phU < 0.5f ? 0.90f : -0.90f;
    else wv = std::sin(phU * 6.2831853f);
    pts[i] = ImVec2(p0.x + padL + u * pw, cy - sign * wv * ramp * depth * (ph * 0.39f));
  }
  const ImU32 lcol = tgt != 0 ? colLed : theme::withAlpha(colLed, 0.45f);
  dusk::fillUnder(cv.dl, pts, N + 1, cy, lcol, C.dark ? 0.18f : 0.12f, 0.0f, p0.y + padT);
  dusk::glowPoly(cv.dl, pts, N + 1, lcol, cv.d(1.5f), C.dark);

  char lBuf[24], dBuf[16];
  std::snprintf(lBuf, sizeof lBuf, "LFO \xC2\xB7 %s", fmtRate(rate).c_str());
  std::snprintf(dBuf, sizeof dBuf, "%s", fmtTime(del).c_str());
  ImGui::PushFont(app().fontMonoBold, cv.font(7.2f));
  cv.dl->AddText(ImVec2(p0.x + padL, p0.y + cv.d(2.8f)), C.textFaint, lBuf);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(7.2f));
  const ImVec2 ds = ui::TextSizeExact(dBuf);
  cv.dl->AddText(ImVec2(p1.x - padR - ds.x, p0.y + cv.d(2.8f)), tgt != 0 ? colLed : C.textDim, dBuf);
  ImGui::PopFont();
}

}  // namespace detail

inline void drawEditor(App& a, const PluginTarget& t, float width, const DrawOpts& opts = {}) {
  using namespace pp;
  using namespace detail;
  const PluginState* stPtr = t.state(a.doc.song());
  if (!stPtr) return;
  const PluginState st = *stPtr;

  constexpr float kBaseW = 1060.0f;
  constexpr float kDesignH = 742.0f;
  float designW = kBaseW;
  float drawW = width;
  if (opts.inClipEditor && opts.availSize.x > 1.0f && opts.availSize.y > 1.0f) {
    const float sc = std::min(1.0f, std::min(opts.availSize.x / kBaseW, opts.availSize.y / kDesignH));
    designW = std::max(kBaseW, opts.availSize.x / std::max(0.25f, sc));
    drawW = opts.availSize.x;
  }

  const dusk::Canvas cv = dusk::begin(drawW, designW, kDesignH);
  const auto& C = cv.c;
  const auto& P = theme::pal();
  const ImU32 colHot = C.hot;
  const ImU32 colMod = C.mod;
  const ImU32 colLed = C.led;
  const ImU32 colViolet = theme::litRole(theme::role::kStamp);
  const ImU32 colRose = theme::litRole(theme::role::kMute);

  const float mx = 12.0f;
  const float fullW = designW - 2.0f * mx;
  const float extra = fullW - (kBaseW - 2.0f * mx);  // >= 0

  if (opts.metrics) {
    opts.metrics->rows.clear();
    opts.metrics->pageL = cv.p(mx, 0).x;
    opts.metrics->pageR = cv.p(mx + fullW, 0).x;
  }
  auto recRow = [&](std::initializer_list<CardMetric> cards) {
    if (!opts.metrics) return;
    opts.metrics->rows.emplace_back(cards.begin(), cards.end());
  };
  auto cm = [&](const char* id, float x, float y, float w, float h, float headOff = 10.0f) {
    return CardMetric{id, cv.p(x, y), cv.p(x + w, y + h), cv.p(0, y + headOff).y};
  };

  const std::string rawPath = st.data.substr(0, st.data.find('\n'));
  const SamplePtr smp = rawPath.empty() ? nullptr : sampleCache().request(rawPath);

  // ---- Row 0: Sample File / Actions / Channel Strip Bar (y=6..36, h=30)
  dusk::card(cv, mx, 6, fullW, 30);
  {
    const std::string fileName = rawPath.empty() ? std::string("No sample loaded") : std::filesystem::path(rawPath).filename().string();
    char metaBuf[128] = "";
    if (smp) {
      std::snprintf(metaBuf, sizeof metaBuf, "%.1f kHz \xC2\xB7 %s \xC2\xB7 %.2f s", smp->sampleRate / 1000.0,
                    smp->mono() ? "MONO" : "STEREO", smp->seconds());
    }
    const float fileW = opts.inClipEditor ? std::clamp(220.0f + extra * 0.35f, 200.0f, 380.0f) : 320.0f;
    const ImVec2 fp0 = cv.p(mx + 8.0f, 10.0f), fp1 = cv.p(mx + 8.0f + fileW, 32.0f);
    cv.dl->AddRectFilled(fp0, fp1, C.fieldBg, cv.d(3.0f));
    cv.dl->AddRect(fp0, fp1, C.fieldBorder, cv.d(3.0f), 0, 1.0f);
    ImGui::PushFont(app().fontMono, cv.font(9.6f));
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(9.6f), fp0.y, fp1.y - fp0.y);
    theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(9.6f), ImVec2(fp0.x + cv.d(7.0f), ty), (fp1.x - fp0.x) - cv.d(14.0f),
                        rawPath.empty() ? C.textFaint : C.textHi, fileName.c_str());
    ImGui::PopFont();

    float bx = mx + 8.0f + fileW + 8.0f;
    auto doLoad = [&]() {
      if (opts.onReplace) {
        opts.onReplace();
      } else if (t.isChannel()) {
        a.fileDialog = {};
        a.fileDialog.open = true;
        a.fileDialog.title = "Load sample";
        const char* home = gl::platform::homeEnv();
        a.fileDialog.dir = rawPath.empty() ? (home ? home : ".") : std::filesystem::path(rawPath).parent_path().string();
        a.fileDialog.exts = audioFileExtensions();
        a.fileDialog.onOk = [&a, owner = t.owner](const std::string& p) {
          a.doc.editChannel(owner, "load sample", [&](Channel& c) { c.plugin.data = p; });
          if (!sampleCache().get(p)) a.notify("Cannot decode " + p, true);
        };
      }
    };
    auto doLoupe = [&]() {
      if (opts.onOpenLoupe) opts.onOpenLoupe();
      else if (t.isChannel() && !rawPath.empty()) packs::openAudioEditor(a, rawPath, t.owner);
    };

    const char* loadLbl = opts.inClipEditor ? "Replace sample..." : "Load";
    const float loadW = opts.inClipEditor ? 116.0f : 62.0f;
    if (actionButton(a, cv, "##smp_load", bx, 10, loadW, 22, loadLbl, "Choose an audio file for this sampler channel")) doLoad();
    bx += loadW + 6.0f;

    const float loupeW = 98.0f;
    if (actionButton(a, cv, "##smp_loupe", bx, 10, loupeW, 22, "Edit in Loupe", "Edit this sample in Loupe: every edit comes back to this channel"))
      doLoupe();
    bx += loupeW + 10.0f;

    if (opts.inClipEditor && t.isChannel()) {
      // Compact Channel strip (Volume / Pan / Pitch) right-aligned on the top bar so ClipEditor Main view exposes all channel controls cleanly
      const float chBarW = 104.0f;
      const float chGap = 6.0f;
      const float chRight = mx + fullW - 26.0f;
      const float chStart = chRight - 3.0f * chBarW - 2.0f * chGap;
      if (chStart - bx > 90.0f && metaBuf[0]) {
        ImGui::PushFont(app().fontMono, cv.font(8.8f));
        const float my = theme::textTop(ImGui::GetFont(), cv.font(8.8f), cv.p(0, 10).y, cv.d(22.0f));
        theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(8.8f), ImVec2(cv.p(bx, 0).x, my), cv.d(chStart - bx - 8.0f), C.textDim, metaBuf);
        ImGui::PopFont();
      }
      pidValueBar(a, cv, channelParam(t.owner, ChannelParam::Volume), 9101, chStart, 10, chBarW, 22, "Ch Vol", colLed, fmtPct);
      pidValueBar(a, cv, channelParam(t.owner, ChannelParam::Pan), 9102, chStart + chBarW + chGap, 10, chBarW, 22, "Ch Pan", colMod, fmtPan);
      pidValueBar(a, cv, channelParam(t.owner, ChannelParam::Pitch), 9103, chStart + 2.0f * (chBarW + chGap), 10, chBarW, 22, "Ch Pitch", colHot,
                  [](double v) {
                    const int c = static_cast<int>(std::lround(v));
                    char b[16];
                    if (c == 0) std::snprintf(b, sizeof b, "0 ct");
                    else std::snprintf(b, sizeof b, "%+d ct", c);
                    return std::string(b);
                  });
    } else if (metaBuf[0]) {
      ImGui::PushFont(app().fontMono, cv.font(9.0f));
      const ImVec2 ms = ui::TextSizeExact(metaBuf);
      const float my = theme::textTop(ImGui::GetFont(), cv.font(9.0f), cv.p(0, 10).y, cv.d(22.0f));
      cv.dl->AddText(ImVec2(cv.p(mx + fullW - 30.0f, 0).x - ms.x, my), C.textDim, metaBuf);
      ImGui::PopFont();
    }
    const float outDb = dusk::tapPeakDb(t.tap(a));
    dusk::meterBar(cv, mx + fullW - 22.0f, 11, 10, 20, outDb, false, 48.0f);  // the instrument's output (the tap is mono)
  }
  recRow({cm("topbar", mx, 6, fullW, 30)});

  // ---- Row 1: Hero Interactive Stereo Waveform + Live Envelope Overlay (y=44..188, h=144)
  dusk::card(cv, mx, 44, fullW, 144, true);
  {
    char wCap[96];
    if (smp) std::snprintf(wCap, sizeof wCap, "INTERACTIVE SAMPLE WAVEFORM \xC2\xB7 %.2f s", smp->seconds());
    else std::snprintf(wCap, sizeof wCap, "SAMPLE");
    dusk::caption(cv, mx + 12.0f, 51, fullW - 24.0f, wCap, "VOLUME ENVELOPE \xC2\xB7 FILTER ENVELOPE \xC2\xB7 FADES", C.textDim);
    auto [wp0, wp1] = dusk::well(cv, mx + 10.0f, 66, fullW - 20.0f, 114);
    if (opts.metrics) opts.metrics->waveA = wp0, opts.metrics->waveB = wp1;
    drawHeroWaveform(a, t, cv, wp0, wp1, st, smp, colHot, colMod, colLed, opts.onDropFile);
  }
  recRow({cm("waveform", mx, 44, fullW, 144, 7.0f)});

  // ---- Row 2: Dedicated Glowing Time Stretch & Fit-to-Tempo Bar (y=196..252, h=56)
  dusk::card(cv, mx, 196, fullW, 56);
  topAccent(cv, mx, 196, fullW, colHot, 0.84f);
  dusk::caption(cv, mx + 12.0f, 204, 240.0f, "TIME STRETCH & FIT-TO-TEMPO", nullptr, colHot);
  {
    const float sx = mx + 12.0f;
    const float segW = 244.0f + extra * 0.14f;
    const float fitW = 208.0f + extra * 0.22f;
    const float remW = fullW - 24.0f - segW - fitW - 5.0f * 8.0f;
    const float vfW = std::floor(remW * 0.25f);
    stretchModeSeg(a, t, cv, sx, 220, segW, 22, colHot, opts.onSetStretchMode);
    fitTempoPill(a, t, cv, sx + segW + 8.0f, 210, fitW, 32, colHot, colLed);
    const float vx0 = sx + segW + 8.0f + fitW + 8.0f;
    dusk::valueBar(a, t, cv, SmpTimeStretch, vx0, 215, vfW, 24, "Time Stretch", colHot, fmtTimes);
    dusk::valueBar(a, t, cv, SmpPitchShift, vx0 + vfW + 8.0f, 215, vfW, 24, "Pitch Shift", colMod, fmtCents);
    char regBuf[28], loopBuf[28];
    const float sp = ed::val(st, SmpStart), ep = ed::val(st, SmpEnd, 1.0f);
    std::snprintf(regBuf, sizeof regBuf, "%d%% - %d%%", static_cast<int>(std::lround(sp * 100.0f)), static_cast<int>(std::lround(ep * 100.0f)));
    statusField(cv, vx0 + 2.0f * (vfW + 8.0f), 215, vfW, 24, "Region", regBuf, std::max(0.0f, ep - sp), C.textHi);
    const bool lpOn = ed::bval(st, SmpLoop);
    const float ls = ed::val(st, SmpLoopStart), le = ed::val(st, SmpLoopEnd, 1.0f);
    if (lpOn) std::snprintf(loopBuf, sizeof loopBuf, "%d%% - %d%%", static_cast<int>(std::lround(ls * 100.0f)), static_cast<int>(std::lround(le * 100.0f)));
    else std::snprintf(loopBuf, sizeof loopBuf, "Off");
    const float lastX = vx0 + 3.0f * (vfW + 8.0f);
    statusField(cv, lastX, 215, (mx + fullW - 12.0f) - lastX, 24, "Loop", loopBuf, lpOn ? std::max(0.0f, le - ls) : 0.0f, lpOn ? colHot : C.textDim);
  }
  recRow({cm("stretch", mx, 196, fullW, 56, 8.0f)});

  // ---- Row 3: Unified Articulation Row (y=260..602, h=342)
  const float r3Y = 260.0f, r3H = 342.0f;
  const float wA = std::floor(282.0f + extra * 0.27f);
  const float wB = std::floor(452.0f + extra * 0.46f);
  const float xA = mx;
  const float xB = xA + wA + 8.0f;
  const float xC = xB + wB + 8.0f;
  const float wC = (mx + fullW) - xC;

  // Card A: PLAYBACK & REGION + SAMPLE PROCESSING
  dusk::card(cv, xA, r3Y, wA, r3H);
  topAccent(cv, xA, r3Y, wA, C.textHi, 0.55f);
  dusk::caption(cv, xA + 12.0f, r3Y + 10.0f, wA - 24.0f, "PLAYBACK & REGION", ed::bval(st, SmpLoop) ? "LOOP ON" : "ONE-PASS",
                ed::bval(st, SmpLoop) ? colHot : C.textDim);
  {
    const float ix = xA + 12.0f, iw = wA - 24.0f;
    const float loopBtnW = 74.0f;
    dusk::togglePill(a, t, cv, SmpLoop, ix, r3Y + 28.0f, loopBtnW, 22, "Loop", true, colLed);
    static const char* const kLoopModes[2] = {"Forward", "Ping-pong"};
    accentSegSwitch(a, t, cv, SmpLoopMode, ix + loopBtnW + 6.0f, r3Y + 28.0f, iw - loopBtnW - 6.0f, 22, kLoopModes, 2, colHot, 9.2f);
    const float halfW = std::floor((iw - 6.0f) * 0.5f);
    dusk::togglePill(a, t, cv, SmpReverse, ix, r3Y + 56.0f, halfW, 21, "Reverse", true, colHot);
    dusk::togglePill(a, t, cv, SmpOneShot, ix + halfW + 6.0f, r3Y + 56.0f, iw - halfW - 6.0f, 21, "One Shot", true, colHot);
    dusk::comboField(a, t, cv, SmpDeclick, ix, r3Y + 84.0f, iw, 21, "Declick", C.textHi);

    const float c4 = iw / 4.0f;
    dusk::knob(a, t, cv, SmpStart, ix + c4 * 0.5f, r3Y + 116.0f, 26, "Start", c4, C.textHi, false, fmtPct);
    dusk::knob(a, t, cv, SmpEnd, ix + c4 * 1.5f, r3Y + 116.0f, 26, "End", c4, C.textHi, false, fmtPct);
    dusk::knob(a, t, cv, SmpLoopStart, ix + c4 * 2.5f, r3Y + 116.0f, 26, "Loop In", c4, colHot, false, fmtPct);
    dusk::knob(a, t, cv, SmpLoopEnd, ix + c4 * 3.5f, r3Y + 116.0f, 26, "Loop Out", c4, colHot, false, fmtPct);

    const float c3 = iw / 3.0f;
    dusk::knob(a, t, cv, SmpFadeIn, ix + c3 * 0.5f, r3Y + 182.0f, 26, "Fade In", c3, colLed, false, fmtPct);
    dusk::knob(a, t, cv, SmpFadeOut, ix + c3 * 1.5f, r3Y + 182.0f, 26, "Fade Out", c3, colLed, false, fmtPct);
    dusk::knob(a, t, cv, SmpLoopXfade, ix + c3 * 2.5f, r3Y + 182.0f, 26, "Loop XF", c3, colHot, false, fmtPct);

    detail::rule(cv, ix, r3Y + 248.0f, iw);
    const int activeProc = (ed::bval(st, SmpNormalize) ? 1 : 0) + (ed::bval(st, SmpRemoveDc) ? 1 : 0) +
                           (ed::bval(st, SmpPolarity) ? 1 : 0) + (ed::bval(st, SmpSwapStereo) ? 1 : 0);
    char procTag[20];
    if (activeProc == 0) std::snprintf(procTag, sizeof procTag, "CLEAN");
    else if (ed::bval(st, SmpNormalize)) std::snprintf(procTag, sizeof procTag, "PRE-NORM");
    else std::snprintf(procTag, sizeof procTag, "%d ACTIVE", activeProc);
    dusk::caption(cv, ix, r3Y + 258.0f, iw, "SAMPLE PROCESSING", procTag, activeProc > 0 ? colLed : C.textDim);
    dusk::togglePill(a, t, cv, SmpNormalize, ix, r3Y + 277.0f, halfW, 22, "Normalize", true, colLed);
    dusk::togglePill(a, t, cv, SmpRemoveDc, ix + halfW + 6.0f, r3Y + 277.0f, iw - halfW - 6.0f, 22, "Remove DC", true, colLed);
    dusk::togglePill(a, t, cv, SmpPolarity, ix, r3Y + 306.0f, halfW, 22, "Rev Polarity", true, colHot);
    dusk::togglePill(a, t, cv, SmpSwapStereo, ix + halfW + 6.0f, r3Y + 306.0f, iw - halfW - 6.0f, 22, "Swap Stereo", true, colHot);
  }

  // Card B: ENVELOPES & MULTIMODE FILTER
  dusk::card(cv, xB, r3Y, wB, r3H);
  topAccent(cv, xB, r3Y, wB, colMod, 0.84f);
  {
    static const char* const kFShort[6] = {"OFF", "LP12", "LP24", "BP", "HP", "NOTCH"};
    const int ft = std::clamp(ed::ival(st, SmpFilterType), 0, 5);
    char fb[36];
    if (ft == 0) std::snprintf(fb, sizeof fb, "FILTER OFF");
    else std::snprintf(fb, sizeof fb, "%s \xC2\xB7 %s", kFShort[ft], fmtHz(ed::val(st, SmpCutoff, 20000.0f)).c_str());
    dusk::caption(cv, xB + 12.0f, r3Y + 10.0f, wB - 24.0f, "ENVELOPES & MULTIMODE FILTER", fb, ft > 0 ? colMod : C.textDim);

    const float ix = xB + 12.0f, iw = wB - 24.0f;
    const float scopeW = std::floor((iw - 8.0f) * 0.5f);
    auto [ev0, ev1] = dusk::well(cv, ix, r3Y + 28.0f, scopeW, 82);
    drawDualEnvScope(cv, ev0, ev1, st, colHot, colMod);
    auto [bv0, bv1] = dusk::well(cv, ix + scopeW + 8.0f, r3Y + 28.0f, iw - scopeW - 8.0f, 82);
    drawFilterBodeScope(a, t, cv, bv0, bv1, st, colHot, colMod);

    ImGui::PushFont(app().fontMonoBold, cv.font(8.2f));
    cv.dl->AddText(cv.p(ix, r3Y + 117.0f), colHot, "VOLUME DAHDSR");
    ImGui::PopFont();
    const float c7 = iw / 7.0f;
    dusk::knob(a, t, cv, SmpEnvDelay, ix + c7 * 0.5f, r3Y + 133.0f, 24, "Delay", c7, colHot, false, fmtTime);
    dusk::knob(a, t, cv, SmpAttack, ix + c7 * 1.5f, r3Y + 133.0f, 24, "Attack", c7, colHot, false, fmtTime);
    dusk::knob(a, t, cv, SmpEnvHold, ix + c7 * 2.5f, r3Y + 133.0f, 24, "Hold", c7, colHot, false, fmtTime);
    dusk::knob(a, t, cv, SmpDecay, ix + c7 * 3.5f, r3Y + 133.0f, 24, "Decay", c7, colHot, false, fmtTime);
    dusk::knob(a, t, cv, SmpSustain, ix + c7 * 4.5f, r3Y + 133.0f, 24, "Sustain", c7, colHot, false, fmtPct);
    dusk::knob(a, t, cv, SmpRelease, ix + c7 * 5.5f, r3Y + 133.0f, 24, "Release", c7, colHot, false, fmtTime);
    dusk::knob(a, t, cv, SmpVelVolume, ix + c7 * 6.5f, r3Y + 133.0f, 24, "Vel\xE2\x86\x92""Vol", c7, 0, false, fmtPct);

    detail::rule(cv, ix, r3Y + 194.0f, iw);
    static const char* const kFltLabels[6] = {"Off", "LP", "LP24", "BP", "HP", "Notch"};
    accentSegSwitch(a, t, cv, SmpFilterType, ix, r3Y + 202.0f, iw, 21, kFltLabels, 6, colMod, 9.1f);

    const float c5 = iw / 5.0f;
    dusk::knob(a, t, cv, SmpCutoff, ix + c5 * 0.5f, r3Y + 230.0f, 24, "Cutoff", c5, colMod, ft > 0, fmtHz);
    dusk::knob(a, t, cv, SmpReso, ix + c5 * 1.5f, r3Y + 230.0f, 24, "Reso", c5, colMod, false, fmtPct);
    dusk::knob(a, t, cv, SmpFiltEnv, ix + c5 * 2.5f, r3Y + 230.0f, 24, "Filt Env", c5, colHot, false, fmtSignedPct);
    dusk::knob(a, t, cv, SmpVelCutoff, ix + c5 * 3.5f, r3Y + 230.0f, 24, "Vel\xE2\x86\x92""Cut", c5, 0, false, fmtSignedPct);
    dusk::knob(a, t, cv, SmpKeyCutoff, ix + c5 * 4.5f, r3Y + 230.0f, 24, "Key\xE2\x86\x92""Cut", c5, 0, false, fmtSignedPct);

    const float c4 = iw / 4.0f;
    dusk::knob(a, t, cv, SmpFiltAttack, ix + c4 * 0.5f, r3Y + 286.0f, 22, "Filt Att", c4, colMod, false, fmtTime);
    dusk::knob(a, t, cv, SmpFiltDecay, ix + c4 * 1.5f, r3Y + 286.0f, 22, "Filt Dec", c4, colMod, false, fmtTime);
    dusk::knob(a, t, cv, SmpFiltSustain, ix + c4 * 2.5f, r3Y + 286.0f, 22, "Filt Sus", c4, colMod, false, fmtPct);
    dusk::knob(a, t, cv, SmpFiltRelease, ix + c4 * 3.5f, r3Y + 286.0f, 22, "Filt Rel", c4, colMod, false, fmtTime);
  }

  // Card C: MODULATION LFO + VOICE, ROOT & MASTER + 3-OCTAVE AUDITION KEYBOARD
  dusk::card(cv, xC, r3Y, wC, r3H);
  topAccent(cv, xC, r3Y, wC, colLed, 0.84f);
  {
    const float ix = xC + 12.0f, iw = wC - 24.0f;
    static const char* const kLfoTgts[5] = {"OFF", "VOL", "PAN", "CUTOFF", "PITCH"};
    const int lt = std::clamp(ed::ival(st, SmpLfoTarget), 0, 4);
    char lCap[32];
    if (lt == 0) std::snprintf(lCap, sizeof lCap, "OFF");
    else std::snprintf(lCap, sizeof lCap, "%s %s", kLfoTgts[lt], fmtSignedPct(ed::val(st, SmpLfoAmount)).c_str());
    dusk::caption(cv, ix, r3Y + 10.0f, iw, "MODULATION LFO", lCap, lt > 0 ? colLed : C.textDim);

    static const char* const kLfoBtn[5] = {"Off", "Vol", "Pan", "Cutoff", "Pitch"};
    accentSegSwitch(a, t, cv, SmpLfoTarget, ix, r3Y + 27.0f, iw, 20, kLfoBtn, 5, colLed, 8.9f);
    const float shpW = std::min(126.0f, iw * 0.46f);
    static const char* const kShpBtn[3] = {"Sine", "Tri", "Pulse"};
    accentSegSwitch(a, t, cv, SmpLfoShape, ix, r3Y + 52.0f, shpW, 20, kShpBtn, 3, colLed, 8.6f);
    auto [lv0, lv1] = dusk::well(cv, ix + shpW + 6.0f, r3Y + 52.0f, iw - shpW - 6.0f, 46);
    drawLfoScope(cv, lv0, lv1, st, colLed);

    const float c3 = iw / 3.0f;
    dusk::knob(a, t, cv, SmpLfoRate, ix + c3 * 0.5f, r3Y + 104.0f, 24, "Rate", c3, colLed, false, fmtRate);
    dusk::knob(a, t, cv, SmpLfoAmount, ix + c3 * 1.5f, r3Y + 104.0f, 24, "Amount", c3, colLed, false, fmtSignedPct);
    dusk::knob(a, t, cv, SmpLfoDelay, ix + c3 * 2.5f, r3Y + 104.0f, 24, "Delay", c3, colLed, false, fmtTime);

    detail::rule(cv, ix, r3Y + 162.0f, iw);
    const int rootNote = std::clamp(ed::ival(st, SmpRoot, 60), 0, 127);
    char rCap[24];
    std::snprintf(rCap, sizeof rCap, "ROOT %s", ed::noteName(rootNote).c_str());
    dusk::caption(cv, ix, r3Y + 172.0f, iw, "VOICE, ROOT & MASTER", rCap, colHot);

    const float c4 = iw / 4.0f;
    dusk::knob(a, t, cv, SmpRoot, ix + c4 * 0.5f, r3Y + 192.0f, 24, "Root", c4, colHot, true, fmtRoot);
    dusk::knob(a, t, cv, SmpFine, ix + c4 * 1.5f, r3Y + 192.0f, 24, "Fine", c4, 0, false, fmtCents);
    dusk::knob(a, t, cv, SmpPan, ix + c4 * 2.5f, r3Y + 192.0f, 24, "Pan", c4, colMod, false, fmtPan);
    dusk::knob(a, t, cv, SmpVolume, ix + c4 * 3.5f, r3Y + 192.0f, 24, "Volume", c4, colLed, true, fmtPct);

    const float halfW = std::floor((iw - 8.0f) * 0.5f);
    dusk::valueBar(a, t, cv, SmpVoices, ix, r3Y + 252.0f, halfW, 21, "Voices", colHot,
                   [](double v) { return std::to_string(static_cast<int>(std::lround(v))); });
    dusk::valueBar(a, t, cv, SmpGlide, ix + halfW + 8.0f, r3Y + 252.0f, iw - halfW - 8.0f, 21, "Glide", colMod, fmtTime);

    // Compact 3-octave interactive audition & root-note keyboard (C3..B5, MIDI 48..83, C4=60 highlighted)
    auto [kp0, kp1] = dusk::well(cv, ix, r3Y + 281.0f, iw, 50);
    (void)kp0;
    (void)kp1;
    iskin::Skin ik;
    ik.o = cv.o;
    ik.s = cv.s;
    iskin::KeyColors kc;
    kc.white = C.dark ? theme::mix(C.cardTop, C.raisedTop, 0.45f) : P.keyWhite;
    kc.black = C.dark ? P.surface950 : P.keyBlack;
    kc.pressed = colLed;
    kc.mark = colHot;
    kc.sep = C.stageBorder;
    const bool pickRoot = ImGui::GetIO().KeyAlt;
    const int kNote = iskin::keyboard(a, t, ik, ix + 1.0f, r3Y + 282.0f, iw - 2.0f, 48.0f, 48, 21, kc, rootNote, nullptr, pickRoot);
    if (pickRoot && kNote >= 0) a.doc.setParam(t.pid(SmpRoot), static_cast<double>(kNote), false);
    if (C.dark) {
      // Crisp octave tags on dark-slate keys
      const float ww = cv.d(iw - 2.0f) / 21.0f;
      const float fs = std::min(8.5f, ww * 0.78f);
      const ImVec2 pK = cv.p(ix + 1.0f, r3Y + 282.0f), qK = cv.p(ix + iw - 1.0f, r3Y + 330.0f);
      for (int oi = 0; oi < 3; ++oi) {
        char nm[8];
        std::snprintf(nm, sizeof nm, "C%d", 3 + oi);
        cv.dl->AddText(app().fontMono, fs, ImVec2(pK.x + static_cast<float>(oi * 7) * ww + 2.0f, qK.y - fs - 2.5f), C.textDim, nm);
      }
    }
    if (ImGui::IsItemHovered()) a.setHint("Click a key to audition · Alt+click sets Root Note");
  }
  recRow({cm("playback", xA, r3Y, wA, r3H), cm("envfilter", xB, r3Y, wB, r3H), cm("lfovoice", xC, r3Y, wC, r3H)});

  // ---- Row 4: Bottom Precomputed Sample FX Dock (14 params, y=610..734, h=124)
  const float r4Y = 610.0f, r4H = 124.0f;
  dusk::card(cv, mx, r4Y, fullW, r4H);
  topAccent(cv, mx, r4Y, fullW, colViolet, 0.80f);
  dusk::caption(cv, mx + 12.0f, r4Y + 10.0f, fullW - 24.0f, "SAMPLE FX", "SHAPE \xC2\xB7 TONE \xC2\xB7 SPACE",
                colViolet);
  {
    const float ix = mx + 12.0f;
    const float rightPanelW = 182.0f;
    const float knobsAreaW = fullW - 24.0f - rightPanelW - 22.0f;
    const float stepK = knobsAreaW / 11.0f;
    const float ky = r4Y + 36.0f;
    const float cw = std::min(74.0f, stepK);
    dusk::knob(a, t, cv, SmpPreRampIn, ix + stepK * 0.5f, ky, 27, "Ramp In", cw, colViolet, false, fmtTimes);
    dusk::knob(a, t, cv, SmpPreRampOut, ix + stepK * 1.5f, ky, 27, "Ramp Out", cw, colViolet, false, fmtTimes);
    dusk::knob(a, t, cv, SmpPreWarp, ix + stepK * 2.5f, ky, 27, "Warp", cw, colViolet, false, fmtSignedPct);
    dusk::knob(a, t, cv, SmpPreBoost, ix + stepK * 3.5f, ky, 27, "Boost", cw, colHot, false, fmtPct);
    dusk::knob(a, t, cv, SmpPreStereoDelay, ix + stepK * 4.5f, ky, 27, "St Delay", cw, colMod, false, fmtDelayMs);
    dusk::knob(a, t, cv, SmpPreCutoff, ix + stepK * 5.5f, ky, 27, "Pre Cut", cw, colMod, false, fmtPct);
    dusk::knob(a, t, cv, SmpPreReso, ix + stepK * 6.5f, ky, 27, "Pre Reso", cw, colMod, false, fmtPct);
    dusk::knob(a, t, cv, SmpPreTilt, ix + stepK * 7.5f, ky, 27, "Tilt", cw, colHot, false, fmtSignedPct);
    dusk::knob(a, t, cv, SmpPreRingMix, ix + stepK * 8.5f, ky, 27, "Ring Mix", cw, colRose, false, fmtPct);
    dusk::knob(a, t, cv, SmpPreRingFreq, ix + stepK * 9.5f, ky, 27, "Ring Freq", cw, colRose, false, fmtHz);
    dusk::knob(a, t, cv, SmpPreReverbMix, ix + stepK * 10.5f, ky, 27, "Pre Rev", cw, colLed, false, fmtPct);

    const float rx = mx + fullW - 12.0f - rightPanelW;
    detail::vrule(cv, rx - 11.0f, r4Y + 30.0f, 82.0f);
    static const char* const kRooms[2] = {"Room", "Hall"};
    accentSegSwitch(a, t, cv, SmpPreReverbType, rx, r4Y + 34.0f, rightPanelW, 22, kRooms, 2, colViolet, 9.2f);
    dusk::togglePill(a, t, cv, SmpPreClip, rx, r4Y + 64.0f, rightPanelW, 21, "Boost Clip", true, colRose);
    dusk::togglePill(a, t, cv, SmpPreFadeStereo, rx, r4Y + 92.0f, rightPanelW, 21, "Stereo Fade", true, colViolet);
  }
  recRow({cm("prefx", mx, r4Y, fullW, r4H)});

  dusk::end(cv);
}

}  // namespace gl::samplerdusk
