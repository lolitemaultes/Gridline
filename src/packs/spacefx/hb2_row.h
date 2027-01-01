// Gridline — B2 plugin header parts of the spacefx, spectral and models editors.
//
// Under the shared plugin header (pui::headerDrawn) an editor's title band is left out: the controls its band
// carried at the right (engine and model switches, Load / URL, value bars, read-outs) are drawn on the
// header's row instead, through pui::HeaderParts. A Row lists them left to right:
//   - choice(): a choice parameter as the header's own switch (pui::choiceSwitch);
//   - values(): a parameter as a segmented switch over chosen values (a toggle shown as two named sides);
//   - button(): a 22 px text button (an action: Load, URL);
//   - slot(): the band's own drawing code on a canvas scaled to the row (value bars, read-outs, Strike),
//     so the control looks and works as it did in the band.
// Drawn alone (a device chain card, a thumbnail) the editor keeps its band with the same controls.
// UI thread only.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <utility>
#include <vector>
#include "../../app/App.h"
#include "../../app/DuskGridUi.h"
#include "../../app/PluginUI.h"
#include "../../app/Theme.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../../core/ClampSafe.h"

namespace gl::hb2 {

inline constexpr float kCtl = 22.0f;  // the header's control height (logical px)
inline constexpr float kMaxCtl = 24.0f;  // the tallest control the header's row takes
inline constexpr float kGap = 6.0f;   // between the controls of the plugin's switch group

using DrawFn = std::function<void(App&, const PluginTarget&)>;
using SlotFn = std::function<void(App&, const PluginTarget&, const dusk::Canvas&)>;

// The height an editor's own control of design height `ctlH` takes on the header row: as designed up to 24 px (the
// B2 rule: controls 22 to 24 px tall), taller ones scaled down to 24.
inline float rowHeight(float ctlH) { return std::min(kMaxCtl, std::max(1.0f, ctlH)); }
inline float rowScale(float ctlH) { return rowHeight(ctlH) / std::max(1.0f, ctlH); }

// A canvas whose design point (x0, y0) sits at the cursor: a design control `ctlH` tall is drawn rowHeight(ctlH)
// tall, centred on the row's 22 px line.
inline dusk::Canvas rowCanvas(float x0, float y0, float ctlH) {
  dusk::Canvas cv;
  cv.dl = ImGui::GetWindowDrawList();
  cv.c = dusk::colors();
  cv.s = rowScale(ctlH);
  const ImVec2 at = ImGui::GetCursorScreenPos();
  cv.o = ImVec2(std::round(at.x - x0 * cv.s), std::round(at.y - (rowHeight(ctlH) - kCtl) * 0.5f - y0 * cv.s));
  cv.w = 4000.0f;
  cv.h = 200.0f;
  return cv;
}

inline float captionW(const char* caption) {
  return caption && *caption ? std::ceil(ImGui::CalcTextSize(i18n::tr(caption)).x + 8.0f) : 0.0f;
}

inline void caption(const char* text, ImVec2 at) {
  if (!text || !*text) return;
  ImGui::GetWindowDrawList()->AddText(ImVec2(at.x, theme::textTop(ImGui::GetFont(), ImGui::GetFontSize(), at.y, kCtl)), theme::pal().textDim,
                                      i18n::tr(text));
}

// The width the header's page tabs take (pui::pageTabs: 13 px text, 12 px padding each side, 8 px apart).
inline float tabsWidth(const std::vector<const char*>& labels) {
  ImGui::PushFont(nullptr, 13.0f);
  float w = 0;
  for (const char* l : labels) w += std::ceil(ui::TextSizeExact(i18n::tr(l)).x + 24.0f);
  ImGui::PopFont();
  return labels.empty() ? 0.0f : w + 8.0f * static_cast<float>(labels.size() - 1);
}
// The room the plugin's switches have beside the page tabs when they share the header's strip (the header's
// parts are asked for at the start of its row, so the room is what is left of the window's width).
inline float stripRoom(const std::vector<const char*>& pages) {
  return ImGui::GetContentRegionAvail().x - tabsWidth(pages) - 17.0f;
}

struct Row {
  struct Item {
    float w = 0;
    DrawFn draw;
  };
  std::vector<Item> items;

  Row& add(float w, DrawFn fn) {
    if (w > 0 && fn) items.push_back({std::ceil(w), std::move(fn)});
    return *this;
  }
  // A choice parameter as the header's switch: caption, then the segmented control (a list box past three).
  Row& choice(App& a, const PluginTarget& t, int param, const char* cap, const char* hint = nullptr) {
    const PluginInfo* info = t.info(a.doc.song());
    if (!info) return *this;
    return add(pui::choiceSwitchWidth(*info, param, cap),
               [param, cap, hint](App& a2, const PluginTarget& t2) { pui::choiceSwitch(a2, t2, param, cap, hint); });
  }
  // A parameter as a segmented switch over `values` (labels untranslated); the side whose value is nearest is lit,
  // or the one `pick` names for the parameter's value.
  Row& values(int param, const char* cap, std::vector<const char*> labels, std::vector<double> vals, const char* hint = nullptr,
              std::function<int(double)> pick = nullptr) {
    const float pad = ImGui::GetStyle().FramePadding.x;
    float seg = 0;
    for (const char* l : labels) seg = std::max(seg, std::ceil(ImGui::CalcTextSize(i18n::tr(l)).x + pad * 2 + 4));
    const float cw = captionW(cap), w = cw + seg * static_cast<float>(labels.size()) + 4;
    return add(w, [=](App& a, const PluginTarget& t) {
      const ImVec2 at = ImGui::GetCursorScreenPos();
      caption(cap, at);
      const double v = pui::paramValue(a, t, param);
      int idx = 0;
      if (pick) {
        idx = gl::clampSafe(pick(v), 0, std::max(0, static_cast<int>(vals.size()) - 1));
      } else {
        for (size_t i = 1; i < vals.size(); ++i)
          if (std::fabs(vals[i] - v) < std::fabs(vals[static_cast<size_t>(idx)] - v)) idx = static_cast<int>(i);
      }
      std::vector<const char*> tl;
      for (const char* l : labels) tl.push_back(l);
      ImGui::PushID(param);
      ImGui::SetCursorScreenPos(ImVec2(at.x + cw, at.y));
      if (ui::Segmented("##hb2v", tl.data(), static_cast<int>(tl.size()), &idx, seg, kCtl) && idx >= 0 && static_cast<size_t>(idx) < vals.size())
        pui::setParamValue(a, t, param, vals[static_cast<size_t>(idx)]);
      ImGui::PopID();
      const ImVec2 r1(at.x + w, at.y + kCtl);
      if (hint && ImGui::IsMouseHoveringRect(at, r1)) ui::Hint(i18n::tr(hint));
      pui::paramContextMenu(a, t.pid(param), ImVec2(at.x + cw, at.y), r1);
      // (dev points: found at its first segment, as dusk::segSwitch's and pui::choiceSwitch's)
      if (!tl.empty()) pui::devItemHere(t.pid(param), ImVec2(at.x + cw, at.y), ImVec2(at.x + cw + seg, at.y + kCtl));
    });
  }
  // A toggle parameter as a lit text button, 22 px tall.
  Row& toggle(int param, const char* label, const char* hint = nullptr) {
    return add(ui::TextButtonWidth(label), [param, label, hint](App& a, const PluginTarget& t) {
      const bool on = pui::paramValue(a, t, param) >= 0.5;
      const ImVec2 at = ImGui::GetCursorScreenPos();
      ImGui::PushID(param);
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, std::max(0.0f, (kCtl - ImGui::GetFontSize()) * 0.5f)));
      const bool hit = ui::TextButton(label, on, 0.0f, hint ? i18n::tr(hint) : nullptr);
      ImGui::PopStyleVar();
      ImGui::PopID();
      if (hit) pui::setParamValue(a, t, param, on ? 0.0 : 1.0);
      pui::paramContextMenu(a, t.pid(param), at, ImGui::GetItemRectMax());
    });
  }
  // A text button, 22 px tall.
  Row& button(const char* label, const char* hint, DrawFn onClick) {
    return add(ui::TextButtonWidth(label), [label, hint, onClick](App& a, const PluginTarget& t) {
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, std::max(0.0f, (kCtl - ImGui::GetFontSize()) * 0.5f)));
      const bool hit = ui::TextButton(label, false, 0.0f, hint ? i18n::tr(hint) : nullptr);
      ImGui::PopStyleVar();
      if (hit) onClick(a, t);
    });
  }
  // The band's own drawing for its design rect [x0, x1] whose controls start at y0 and are ctlH tall.
  Row& slot(float x0, float x1, float y0, float ctlH, SlotFn fn) {
    const float s = rowScale(ctlH);
    return add((x1 - x0) * s, [x0, y0, ctlH, fn](App& a, const PluginTarget& t) {
      const dusk::Canvas cv = rowCanvas(x0, y0, ctlH);
      fn(a, t, cv);
    });
  }
  float width() const {
    float w = 0;
    for (const Item& it : items) w += it.w;
    return items.empty() ? 0.0f : w + kGap * static_cast<float>(items.size() - 1);
  }
  // The row as the header's switch group.
  void into(pui::HeaderParts& p) const {
    if (items.empty()) return;
    // One spare px after the last control: a frame's anti-aliased edge never touches the window's edge when the
    // header packs the group against it.
    p.switchesW = width() + 1.0f;
    const std::vector<Item> its = items;
    const float w = p.switchesW;
    p.switches = [its, w](App& a, const PluginTarget& t) {
      const ImVec2 at = ImGui::GetCursorScreenPos();
      float x = at.x;
      for (size_t i = 0; i < its.size(); ++i) {
        ImGui::SetCursorScreenPos(ImVec2(x, at.y));
        ImGui::PushID(static_cast<int>(i));
        its[i].draw(a, t);
        ImGui::PopID();
        x += its[i].w + kGap;
      }
      ImGui::SetCursorScreenPos(at);
      ImGui::Dummy(ImVec2(w, kCtl));
    };
  }
};

// Dev check (GRIDLINE_HB2_TRACE set): one line per editor draw on stderr, read by tests/hb2_g3_app.cmake:
//   "hb2 <type> hdr <0|1> band <0|1> fold <n> strip <0|1> items <name x0 y0 x1 y1|...>"
// `band` is 1 when the editor drew its own title band's controls (it must not under the header).
inline void trace(const PluginTarget& t, const char* type, bool bandDrawn) {
  static const bool on = std::getenv("GRIDLINE_HB2_TRACE") != nullptr;
  if (!on) return;
  const pui::HeaderLayout* L = pui::headerLayout(t);
  const bool hdr = pui::headerDrawn(t);
  std::string items;
  if (L && hdr)
    for (const auto& [name, r] : L->items) {
      char b[128];
      std::snprintf(b, sizeof b, "%s %.1f %.1f %.1f %.1f|", name.c_str(), r.x, r.y, r.z, r.w);
      items += b;
    }
  std::fprintf(stderr, "hb2 %s hdr %d band %d fold %d strip %d items %s\n", type, hdr ? 1 : 0, bandDrawn ? 1 : 0, L && hdr ? L->fold : -1,
               L && hdr && L->strip ? 1 : 0, items.c_str());
}

}  // namespace gl::hb2
