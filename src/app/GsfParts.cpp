// Gridline - GSF G5 (K-530): see GsfParts.h.
#include "GsfParts.h"
#include <algorithm>
#include <cstdio>
#include <map>
#include "../core/I18n.h"
#include "App.h"
#include "GsfCanvas.h"
#include "GsfLive.h"
#include "Theme.h"

namespace gl::gsf {

namespace {
std::map<std::string, layout::Size>& lastSize() {
  static std::map<std::string, layout::Size> m;
  return m;
}
}  // namespace

LayoutView::LayoutView(const char* id, ImVec2 origin, float availW, const std::vector<layout::PartSpec>& parts, float gap) : origin_(origin) {
  layout::Size& prev = lastSize()[id];
  size_ = layout::pick(availW, prev);
  prev = size_;
  height_ = layout::place(parts, size_, availW, gap, boxes_);
}

Rect LayoutView::rect(int i) const {
  if (i < 0 || i >= count()) return Rect{origin_, origin_, false};
  const layout::Box& b = boxes_[static_cast<size_t>(i)];
  return Rect::at(origin_.x + b.x, origin_.y + b.y, b.w, b.h);
}

Part::Part(const char* id, const char* title, Rect r) : r_(r) {
  const theme::Palette& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float rad = theme::radius();
  dl->AddRectFilled(r.p0, r.p1, theme::mix(P.surface900, P.surface800, 0.35f), rad);
  dl->AddRect(r.p0, r.p1, P.line, rad, 0, 1.0f);
  ImGui::PushID(id);
  live::item(id);  // the part itself (its help topic: <editor>/<id>.gsfhelp)
  scope_ = std::make_unique<live::Scope>(id);
  const char* t = i18n::tr(title);
  ImFont* f = ImGui::GetFont();
  const float fs = theme::kFontLabel;
  const float ty = theme::textTop(f, fs, r.p0.y, kTitleH);
  dl->AddText(f, fs, ImVec2(std::round(r.p0.x + kPad), ty), P.textDim, t);
  const float tw = f->CalcTextSizeA(fs, FLT_MAX, 0, t).x;
  titleRow_ = Rect::at(std::round(r.p0.x + kPad + tw + kPad), r.p0.y + 2, std::max(0.0f, r.w() - tw - 3 * kPad), kTitleH - 4);
  body_ = Rect::at(r.p0.x + kPad, r.p0.y + kTitleH, std::max(0.0f, r.w() - 2 * kPad), std::max(0.0f, r.h() - kTitleH - kPad));
  slotX_ = r.p1.x - kPad;
}

Part::~Part() {
  scope_.reset();
  ImGui::PopID();
  ImGui::SetCursorScreenPos(r_.p0);
}

Rect Part::titleSlot(float w) {
  const float h = 22.0f;
  const float right = slotX_;
  const float x0 = std::max(titleRow_.p0.x, right - w);
  const float y0 = std::round(r_.p0.y + (kTitleH - h) * 0.5f);
  slotX_ = x0 - kPad;
  return Rect::at(x0, y0, std::max(0.0f, right - x0), h);
}

pui::HeaderParts headerParts(App& a, const PluginTarget& t, const std::vector<HeaderSwitch>& switches) {
  (void)a;
  (void)t;
  pui::HeaderParts hp;
  hp.bodyFallback = true;  // K-543: no room on the row -> the editor's own section title row, never a second row
  float total = 0;
  std::vector<float> ws;
  for (const HeaderSwitch& s : switches) {
    float w = s.w;
    if (w <= 0) w = s.kind == HeaderSwitch::OnOff ? 96.0f : choiceSize(Binding::param(s.pid)).x;
    ws.push_back(w);
    total += w + (ws.size() > 1 ? 8.0f : 0.0f);
  }
  hp.switchesW = total;
  hp.switches = [switches, ws](App&, const PluginTarget&) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    for (size_t i = 0; i < switches.size(); ++i) {
      const HeaderSwitch& s = switches[i];
      const Rect r = Rect::at(p.x, p.y, ws[i], 22.0f);
      if (s.kind == HeaderSwitch::OnOff) {
        ToggleSpec ts;
        ts.who = "gsf::header";
        toggle(s.id, Binding::param(s.pid), r, ts);
      } else {
        ChoiceSpec cs;
        cs.fill = true;
        cs.who = "gsf::header";
        choice(s.id, Binding::param(s.pid), r, cs);
      }
      p.x += ws[i] + 8.0f;
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x - 8.0f, p.y));
    ImGui::Dummy(ImVec2(0, 22.0f));
  };
  return hp;
}

// ---- dev: the "GSF layout" window --------------------------------------------------------------------------------

namespace {
float gLayoutW = 0;
struct Rec {
  std::string name;
  ImVec2 p0, p1;
};
std::vector<Rec> gRecs;
layout::Size gSize = layout::Size::Narrow;
}  // namespace

void devLayoutCommand(App& a, const std::string& arg, int frame) {
  (void)a;
  if (!arg.empty()) {
    gLayoutW = std::max(0.0f, static_cast<float>(std::atof(arg.c_str())));
    return;
  }
  std::printf("gsflayout frame %d: width %.0f size %s rects %zu\n", frame, static_cast<double>(gLayoutW), layout::sizeName(gSize), gRecs.size());
  for (const Rec& r : gRecs)
    std::printf("gsflayout rect %s %.1f %.1f %.1f %.1f\n", r.name.c_str(), static_cast<double>(r.p0.x), static_cast<double>(r.p0.y),
                static_cast<double>(r.p1.x), static_cast<double>(r.p1.y));
  std::fflush(stdout);
}

void devLayoutDraw(App& a) {
  if (gLayoutW <= 0) return;
  gRecs.clear();
  ImGui::SetNextWindowPos(ImVec2(40, 60), ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(gLayoutW + 2 * ImGui::GetStyle().WindowPadding.x, 520), ImGuiCond_Always);
  live::pushWindow("gsfLayout");
  if (ImGui::Begin((std::string(i18n::tr("GSF layout")) + "###gsflayout").c_str(), nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar)) {
    const ObjectId m = a.doc.song().mixer[0].id, i1 = a.doc.song().mixer.size() > 1 ? a.doc.song().mixer[1].id : m;
    ParamId choiceP{};
    for (const Channel& c : a.doc.song().channels) {
      for (int k = 0; k < 256 && choiceP.owner == kNoId; ++k)
        if (const auto d = describeParam(a.doc.song(), channelPluginParam(c.id, k)); d && d->kind == ParamKind::Choice && d->choices.size() == 3)
          choiceP = channelPluginParam(c.id, k);
      if (choiceP.owner != kNoId) break;
    }
    const std::vector<layout::PartSpec> parts = {{"tone", 96, 0, 2.0f}, {"switches", 96, 1, 1.0f}, {"pad", 90, 0, 2.0f}};
    const LayoutView lv("gsfLayout", ImGui::GetCursorScreenPos(), gLayoutW, parts);
    gSize = lv.size();
    auto rec = [](const std::string& n, ImVec2 p0, ImVec2 p1) { gRecs.push_back({n, p0, p1}); };
    {
      Part p("tone", "Tone", lv.rect(0));
      rec("part tone", lv.rect(0).p0, lv.rect(0).p1);
      const Rect b = p.body();
      if (choiceP.owner != kNoId) {
        ChoiceSpec cs;
        cs.fill = true;
        cs.who = "gsf::layout";
        const Rect r = Rect::at(b.p0.x, b.p0.y + 4, b.w(), 24);
        choice("mode", Binding::param(choiceP), r, cs);
        rec("ctl tone/mode", r.p0, r.p1);
      }
    }
    {
      Part p("switches", "Switches", lv.rect(1));
      rec("part switches", lv.rect(1).p0, lv.rect(1).p1);
      ToggleSpec ts;
      ts.who = "gsf::layout";
      const Rect slot = p.titleSlot(96);
      toggle("master", Binding::param(mixerParam(m, MixerParam::Mute)), slot, ts);
      rec("ctl switches/master", slot.p0, slot.p1);
      const Rect b = p.body();
      const Rect r = Rect::at(b.p0.x, b.p0.y + 4, std::min(96.0f, b.w()), 24);
      toggle("insert", Binding::param(mixerParam(i1, MixerParam::Mute)), r, ts);
      rec("ctl switches/insert", r.p0, r.p1);
    }
    {
      Part p("pad", "Pad", lv.rect(2));
      rec("part pad", lv.rect(2).p0, lv.rect(2).p1);
      const Rect b = p.body();
      Canvas cv("area", Rect::at(b.p0.x, b.p0.y + 4, b.w(), std::max(8.0f, b.h() - 4)), "dev: the G5 layout demo's canvas");
      cv.drawList()->AddRectFilled(cv.rect().p0, cv.rect().p1, theme::pal().well, 3.0f);
      rec("ctl pad/area", cv.rect().p0, cv.rect().p1);
    }
    ImGui::SetCursorScreenPos(ImVec2(lv.rect(0).p0.x, lv.rect(0).p0.y + lv.height() + 4));
    ImGui::Dummy(ImVec2(1, 1));
  }
  ImGui::End();
  live::popWindow();
}

}  // namespace gl::gsf
