
// Junction's editor (gl.patcher, gl.patcherfx): the stage and the dock.
// - The stage: the map full width (modules, cables, zoom, minimap: the editor's own drawMap) under a
//   glass bar with Map / Panel, the three cable filters and Add, Patches and View.
// - The dock under it: the selected module (Bypass, Mute, Presets or Open interface, Mix) and every
//   knob of it on one row with a pager; the Output card beside it; the effect's track outs below.
// - The Panel page: the eight macros and the parameters put on the Panel, with their cables and the
//   snapshots, on the stage.
// Every control is a real widget on the real state: module knobs write the module's parameters as one
// undo step per drag, the Panel knobs are the host's parameters, the menus are the editor's own.
// Included by modulation_patcher_ui.cpp (same translation unit: uses its file-local parts).

namespace stage {

// ------------------------------------------------------------------ type and the grid
constexpr float kCtl = 28;      // every control row is this tall
constexpr float kGap = 10;      // between cards
constexpr float kCP = 12;      // inside a card
constexpr float kInner = 6;     // between the controls of a group
constexpr float kFBody = 13.0f, kFTitle = 14.5f, kFCap = 10.5f, kFKnob = 12.0f, kFVal = 11.5f;
constexpr float kFKnobMin = 10.5f;  // a long knob name shrinks to fit its cell down to this size

dusk::Canvas canvas() {
  dusk::Canvas cv;
  cv.dl = ImGui::GetWindowDrawList();
  cv.o = ImVec2(0, 0);
  cv.s = 1.0f;
  cv.c = dusk::colors();
  return cv;
}

ImFont* fReg() { return app().fontRegular ? app().fontRegular : ImGui::GetFont(); }
ImFont* fBold() { return app().fontBold ? app().fontBold : fReg(); }
ImFont* fMono() { return app().fontMono ? app().fontMono : fReg(); }
ImFont* fMonoB() { return app().fontMonoBold ? app().fontMonoBold : fMono(); }

float tw(ImFont* f, float pt, const char* s) { return f->CalcTextSizeA(pt, 1e9f, 0, s).x; }
void text(ImDrawList* dl, ImFont* f, float pt, ImVec2 p, ImU32 col, const char* s) { dl->AddText(f, pt, ImVec2(std::round(p.x), std::round(p.y)), col, s); }
// text vertically centred in [y, y + h)
void textV(ImDrawList* dl, ImFont* f, float pt, float x, float y, float h, ImU32 col, const char* s) {
  text(dl, f, pt, ImVec2(x, theme::textTop(f, pt, y, h)), col, s);
}
void textEl(ImDrawList* dl, ImFont* f, float pt, float x, float y, float h, float w, ImU32 col, const char* s) {
  theme::textEllipsis(dl, f, pt, ImVec2(std::round(x), std::round(theme::textTop(f, pt, y, h))), w, col, s);
}
std::string caps(const char* s) {
  std::string up = i18n::tr(s);
  up = i18n::upper(up);
  return up;
}
float capW(const char* s) { return tw(fMonoB(), kFCap, caps(s).c_str()); }
// cleanup-079 round 2 (k457 Light contrast): the secondary ink on the editor's bare background (the status line,
// the Track outs row): the dim inks fall under 3:1 there in Light, so Light takes a darker one; Dark keeps its own.
ImU32 bareInk(bool faint) {
  const auto& C = dusk::colors();
  return C.dark ? (faint ? C.textFaint : C.textDim) : theme::mix(C.textDim, C.text, 0.55f);
}

void cap(ImDrawList* dl, float x, float y, float h, const char* s, ImU32 col = 0) {
  textV(dl, fMonoB(), kFCap, x, y, h, col ? col : dusk::colors().textFaint, caps(s).c_str());
}


// A card of the family, with an optional top stripe in a role colour.
void card(ImVec2 p0, ImVec2 p1, ImU32 stripe = 0) {
  const dusk::Canvas cv = canvas();
  dusk::card(cv, p0.x, p0.y, p1.x - p0.x, p1.y - p0.y);
  if (stripe) cv.dl->AddRectFilled(ImVec2(p0.x + 1, p0.y + 1), ImVec2(p1.x - 1, p0.y + 3), stripe, 5, ImDrawFlags_RoundCornersTop);
}
void cardTitle(ImDrawList* dl, float x, float y, const char* title, const char* sub = nullptr) {
  const auto& C = dusk::colors();
  textV(dl, fBold(), kFTitle, x, y, kCtl, C.textHi, i18n::tr(title));
  if (sub && *sub) textV(dl, fMono(), 11.5f, x + tw(fBold(), kFTitle, i18n::tr(title)) + 10, y, kCtl, C.textDim, sub);
}

// A raised button of the family (one height, centred label, optional icon; on = lit, primary = filled).
bool btn(const char* id, ImVec2 p0, ImVec2 sz, const char* label, bool on = false, const char* hint = nullptr, int icon = -1, bool primary = false,
         bool chevron = false) {
  const dusk::Canvas cv = canvas();
  const auto& C = cv.c;
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, sz);
  if (a11ytree::collecting()) {  // K-475 A8g
    a11ytree::node(a11y::Role::Button, a11y::buttonName(label ? i18n::tr(label) : "", hint ? i18n::tr(hint) : nullptr));
    a11ytree::states(on ? a11y::state::Pressed : 0);
    a11ytree::hint(hint);
  }
  const bool hv = ImGui::IsItemHovered();
  const ImVec2 p1(p0.x + sz.x, p0.y + sz.y);
  const float r = 4;
  ImU32 ink;
  if (primary) {
    const ImU32 f = hv ? theme::mix(C.hot, theme::pal().paper, 0.10f) : C.hot;
    dusk::vgradRect(cv.dl, p0, p1, f, theme::mix(f, theme::pal().ink, 0.12f), r);
    cv.dl->AddRect(p0, p1, theme::mix(C.hot, theme::pal().ink, 0.25f), r, 0, 1.0f);
    ink = theme::contrastText(C.hot);
  } else if (on) {  // K-542 (batch 5): the shared "on" face (the soft tint, label in the accent; it was a lit box with an underline)
    ink = ui::face::toggle(cv.dl, p0, p1, r, true, hv, ImGui::IsItemActive(), false, C.hot, "junction::btn").text;
  } else {
    dusk::vgradRect(cv.dl, p0, p1, hv ? theme::mix(C.raisedTop, C.text, 0.08f) : C.raisedTop, C.raisedBot, r);
    cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), C.cardSheen, 1.0f);
    cv.dl->AddRect(p0, p1, hv ? C.onBorder : C.raisedBorder, r, 0, 1.0f);
    ink = hv ? C.textHi : C.text;
  }
  const char* t = label && *label ? i18n::tr(label) : "";
  ImFont* f = (on || primary) ? fBold() : fReg();
  const float w = *t ? tw(f, kFBody, t) : 0.0f;
  const float iw = icon >= 0 ? 14.0f : 0.0f, sp = (icon >= 0 && *t) ? 6.0f : 0.0f, cw = chevron ? 16.0f : 0.0f;
  const float x = std::round((p0.x + p1.x - (iw + sp + w + cw)) * 0.5f);
  const float cy = (p0.y + p1.y) * 0.5f;
  if (icon >= 0) ui::drawIcon(cv.dl, static_cast<ui::Icon>(icon), ImVec2(x + 7, cy), 13, ink);
  if (*t) cv.dl->AddText(f, kFBody, ImVec2(x + iw + sp, std::round(theme::textTop(f, kFBody, p0.y, sz.y))), ink, t);
  if (chevron) dusk::chevronDown(cv.dl, ImVec2(x + iw + sp + w + 11, cy + 0.5f), 3.5f, C.textDim);
  if (hv && hint) app().setHint(i18n::tr(hint));
  return clicked;
}

// A segmented selector of the family over an int (equal cells, one height).
bool seg(const char* id, ImVec2 p0, float w, float h, const char* const* labels, int n, int& cur) {
  const dusk::Canvas cv = canvas();
  bool changed = false;
  ImGui::PushID(id);
  const float cw = w / static_cast<float>(n);
  for (int i = 0; i < n; ++i) {
    const ImVec2 q0(std::round(p0.x + cw * i), p0.y), q1(std::round(p0.x + cw * (i + 1)) - (i + 1 < n ? 1.0f : 0.0f), p0.y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(q0);
    if (ImGui::InvisibleButton("##seg", ImVec2(q1.x - q0.x, h)) && cur != i) cur = i, changed = true;
    a11ytree::node(a11y::Role::Radio, i18n::tr(labels[i]));  // K-475 A8g
    a11ytree::states(i == cur ? a11y::state::Selected : 0);
    dusk::segFace(cv, q0, q1, i == cur, ImGui::IsItemHovered(), i18n::tr(labels[i]), kFBody);
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

// A cable filter: an LED switch in the kind's colour, with the number of cables of that kind.
void filterSwitch(const char* id, ImVec2 p0, ImVec2 sz, const char* label, bool& on, ImU32 tone, size_t count, const char* hint) {
  const dusk::Canvas cv = canvas();
  {  // K-542 (user 2026-12-17): the kind and its cable count, then an [Off | On] pair in the kind's colour (no LED dot)
    char n[64];
    std::snprintf(n, sizeof n, "%s  %zu", i18n::tr(label), count);
    dusk::OnOffOpts o;
    o.accent = tone, o.fontPt = kFBody;
    const float x = (p0.x - cv.p(0, 0).x) / cv.s, y = (p0.y - cv.p(0, 0).y) / cv.s;
    const int pick = dusk::onOffDraw(cv, id, x, y, sz.x / cv.s, sz.y / cv.s, n, on, o, [&](int) {
      if (ImGui::IsItemHovered() && hint) app().setHint(i18n::tr(hint));
    });
    if (pick >= 0) on = pick == 1;
    return;
  }
  ImGui::SetCursorScreenPos(p0);
  if (ImGui::InvisibleButton(id, sz)) on = !on;
  const bool hv = ImGui::IsItemHovered();
  const ImVec2 p1(p0.x + sz.x, p0.y + sz.y);
  samplerui::switchFace(cv, p0, p1, on, hv, "", tone, true, kFBody);
  const auto& C = cv.c;
  textV(cv.dl, on ? fBold() : fReg(), kFBody, p0.x + 17, p0.y, sz.y - (on ? 2.0f : 0.0f), on ? C.textHi : hv ? C.text : C.textDim, i18n::tr(label));
  char n[16];
  std::snprintf(n, sizeof n, "%zu", count);
  textV(cv.dl, fMono(), 11.5f, p1.x - 9 - tw(fMono(), 11.5f, n), p0.y, sz.y - (on ? 2.0f : 0.0f), on ? tone : C.textFaint, n);
  if (hv && hint) app().setHint(i18n::tr(hint));
}

// ------------------------------------------------------------------ knobs
void knobFace(ImDrawList* dl, ImVec2 c, float diam, float norm, bool bip, ImU32 tone, bool hot, bool act, bool driven) {
  const dusk::Canvas cv = canvas();
  const auto& C = cv.c;
  const float r = diam * 0.5f;
  constexpr float kPi = 3.14159265f;
  const float a0 = kPi * 0.75f, a1 = kPi * 2.25f, an = a0 + std::clamp(norm, 0.0f, 1.0f) * (a1 - a0);
  const float from = bip ? (a0 + a1) * 0.5f : a0;
  const float th = diam >= 42 ? 3.2f : diam >= 30 ? 2.7f : 2.3f, rr = r - th * 0.5f;
  const ImU32 vc = tone ? tone : C.accent;
  dl->PathArcTo(ImVec2(c.x, c.y + 0.7f), rr, a0, a1, 32);
  dl->PathStroke(C.cardSheen, 0, th);
  dl->PathArcTo(c, rr, a0, a1, 32);
  dl->PathStroke(C.knobRail, 0, th);
  if (std::fabs(an - from) > 0.015f) {
    dl->PathArcTo(c, rr, std::min(from, an), std::max(from, an), 32);
    dl->PathStroke(vc, 0, th * 0.92f);
  } else if (bip) {
    dl->AddCircleFilled(ImVec2(c.x + std::cos(an) * rr, c.y + std::sin(an) * rr), th * 0.55f, vc, 12);
  }
  const float cr = r * 0.71f;
  dl->AddCircleFilled(ImVec2(c.x, c.y + 1.5f), cr + 0.5f, C.knobShadow, 28);
  dl->AddCircleFilled(c, cr, C.knobCapBot, 28);
  dl->AddCircleFilled(ImVec2(c.x, c.y - cr * 0.08f), cr * 0.92f, theme::mix(C.knobCapBot, C.knobCapTop, 0.65f), 28);
  dl->AddCircle(c, cr, (hot || act) ? vc : C.fieldBorder, 28, 1.0f);
  dl->AddLine(ImVec2(c.x + std::cos(an) * cr * 0.24f, c.y + std::sin(an) * cr * 0.24f), ImVec2(c.x + std::cos(an) * cr * 0.84f, c.y + std::sin(an) * cr * 0.84f),
              act ? vc : C.textHi, diam >= 42 ? 2.2f : 1.8f);
  if (driven) dl->AddCircleFilled(ImVec2(c.x + r * 0.80f, c.y - r * 0.80f), 3.0f, kindColor(JKind::Param), 12);
}
// The label and the value under a knob, in a cell `cellW` wide. The label takes `pt` (the row's size,
// see labelSize); a name that still does not fit ends in an ellipsis and shows whole in a tooltip.
void knobText(ImDrawList* dl, float cx, float y, float cellW, const char* label, const std::string& val, bool act, float pt = kFKnob, bool knobHov = false) {
  const auto& C = dusk::colors();
  const float room = cellW - 4;
  if (!*label) {  // no label (the Panel's knobs carry their name above): the value right under the knob
    const float vw = std::min(room, tw(fMono(), kFVal, val.c_str()));
    textEl(dl, fMono(), kFVal, cx - vw * 0.5f, y, 15, room, act ? C.textHi : C.text, val.c_str());
    return;
  }
  const float full = tw(fReg(), pt, label);
  const float lw = std::min(room, full);
  textEl(dl, fReg(), pt, cx - lw * 0.5f, y, 16, room, act ? C.hot : C.textDim, label);
  if (full > room && (knobHov || ImGui::IsMouseHoveringRect(ImVec2(cx - lw * 0.5f, y), ImVec2(cx + lw * 0.5f, y + 16))) && !ImGui::IsAnyItemActive())
    ImGui::SetTooltip("%s", label);
  const float vw = std::min(room, tw(fMono(), kFVal, val.c_str()));
  textEl(dl, fMono(), kFVal, cx - vw * 0.5f, y + 16, 15, room, act ? C.textHi : C.text, val.c_str());
}
// One label size for a row of knobs: the knob size, or smaller (down to kFKnobMin) so the longest
// name of the row fits its cell. Every label of the row shares it, so they stay on one baseline.
float labelSize(const std::vector<std::string>& names, float cellW) {
  float pt = kFKnob;
  for (const std::string& n : names) {
    const float w = tw(fReg(), kFKnob, n.c_str());
    if (w > cellW - 4) pt = std::min(pt, kFKnob * (cellW - 4) / w);
  }
  return std::max(kFKnobMin, std::floor(pt * 2.0f) / 2.0f);
}
constexpr float kKnobText = 33;  // label and value under a knob

// A knob over one of the host's own parameters (a macro, Output, Mix): the parameter's drag, menu and automation.
bool hostKnob(EditTarget& e, int param, float cx, float y, float diam, const char* label, float cellW, ImU32 tone = 0) {
  App& a = *e.a;
  const PluginTarget t{e.owner, e.slot};
  const ParamId pid = t.pid(param);
  auto desc = describeParam(a.doc.song(), pid);
  auto cur = getParam(a.doc.song(), pid);
  if (!desc || !cur) return false;
  double val = *cur;
  ImGui::PushID(param);
  ImGui::SetCursorScreenPos(ImVec2(cx - diam * 0.5f, y));
  ImGui::InvisibleButton("##hk", ImVec2(diam, diam));
  const bool hv = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const bool changed = pui::dragParamItem(a, pid, *desc, val, 150.0f, false);
  ImGui::PopID();
  knobFace(ImGui::GetWindowDrawList(), ImVec2(cx, y + diam * 0.5f), diam, static_cast<float>(desc->toNormalized(val)), desc->min < 0 && desc->max > 0,
           tone ? tone : dusk::colors().hot, hv, act, false);
  knobText(ImGui::GetWindowDrawList(), cx, y + diam + 3, cellW, label ? label : desc->name.c_str(), desc->format(val), act, kFKnob, hv);
  return changed;
}

// A knob over a module's parameter: drag (Shift fine), double click resets, wheel steps; one undo step per drag.
void nodeKnob(EditTarget& e, View& v, JNode& n, int k, float cx, float y, float diam, float cellW, float labelPt) {
  const PluginInfo* info = findPlugin(n.plugin.type);
  if (!info || k < 0 || static_cast<size_t>(k) >= info->params.size() || static_cast<size_t>(k) >= n.plugin.params.size()) return;
  const ParamDesc& d = info->params[static_cast<size_t>(k)];
  App& a = *e.a;
  ImGuiIO& io = ImGui::GetIO();
  ImGui::PushID(static_cast<int>(n.id * 1000 + static_cast<uint32_t>(k)));
  ImGui::SetCursorScreenPos(ImVec2(cx - diam * 0.5f, y));
  ImGui::InvisibleButton("##nk", ImVec2(diam, diam));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Slider, i18n::tr(d.name.c_str()), d.format(d.clamp(n.plugin.params[static_cast<size_t>(k)])));  // K-475
  const bool hv = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  static double dragNorm = 0;
  double val = d.clamp(n.plugin.params[static_cast<size_t>(k)]);
  if (ImGui::IsItemActivated()) dragNorm = d.toNormalized(val);
  double nv = val;
  if (hv && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) nv = d.def;
  else if (act && io.MouseDelta.y != 0) {
    dragNorm = std::clamp(dragNorm - static_cast<double>(io.MouseDelta.y) / 150.0 * (io.KeyShift ? 0.1 : 1.0), 0.0, 1.0);
    nv = d.fromNormalized(dragNorm);
  } else if (hv && io.MouseWheel != 0) {
    nv = d.fromNormalized(std::clamp(d.toNormalized(val) + (io.MouseWheel > 0 ? 0.01 : -0.01), 0.0, 1.0));
  }
  if (nv != val) {
    n.plugin.params[static_cast<size_t>(k)] = static_cast<float>(d.clamp(nv));
    edit(v, Pending::Node, "edit module parameter", e.key ^ 0x50484E50ull ^ (static_cast<uint64_t>(n.id) << 12) ^ static_cast<uint64_t>(k), n.id);
    val = nv;
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  bool driven = false;
  for (const JLink& l : v.g.links) driven = driven || (l.kind == JKind::Param && l.dst == n.id && l.dp == k);
  if (ImGui::BeginPopupContextItem("##nkm")) {  // as today: put it on the Panel, remove its cable
    if (ImGui::MenuItem(i18n::tr("Put on the Panel"))) {
      if (jExpose(v.g, n.id, k, d.name) >= 0) edit(v, Pending::Graph, "put parameter on the panel");
      else a.notify(i18n::tr("The Panel is full."), true);
    }
    if (driven && ImGui::MenuItem(i18n::tr("Remove its cable"))) {
      v.g.links.erase(std::remove_if(v.g.links.begin(), v.g.links.end(), [&](const JLink& l) { return l.kind == JKind::Param && l.dst == n.id && l.dp == k; }),
                      v.g.links.end());
      edit(v, Pending::Graph, "disconnect parameter");
    }
    ImGui::EndPopup();
  }
  if (hv) a.setHint(d.name + ": " + d.format(val) + i18n::tr("   (drag, Shift for fine, double click to reset, right click to put it on the Panel)"));
  v.devKnobs[k] = ImVec2(cx, y + diam * 0.5f);
  ImGui::PopID();
  knobFace(ImGui::GetWindowDrawList(), ImVec2(cx, y + diam * 0.5f), diam, static_cast<float>(d.toNormalized(val)), d.min < 0 && d.max > 0, nodeTint(n), hv, act,
           driven);
  knobText(ImGui::GetWindowDrawList(), cx, y + diam + 3, cellW, d.name.c_str(), d.format(val), act, labelPt, hv);
}

std::vector<int> knobParams(const JNode& n) {
  std::vector<int> out;
  const PluginInfo* info = findPlugin(n.plugin.type);
  if (!info) return out;
  const size_t count = std::min(info->params.size(), n.plugin.params.size());
  for (size_t k = 0; k < count && k < 160; ++k)
    if (!info->params[k].name.empty() && info->params[k].name.find("(ref.)") == std::string::npos) out.push_back(static_cast<int>(k));
  return out;
}

// A pager "1 / 3  < >" right-aligned at (x1, y); returns its width.
std::map<uint64_t, int> gPages;
float pager(const char* id, uint64_t key, int pages, float x1, float y, float h = kCtl) {
  int& pg = gPages[key];
  pg = gl::clampSafe(pg, 0, std::max(0, pages - 1));
  if (pages <= 1) return 0;
  ImGui::PushID(id);
  const float bw = 26;
  if (btn("##nx", ImVec2(x1 - bw, y), ImVec2(bw, h), "", false, nullptr, static_cast<int>(ui::Icon::Chevron))) pg = std::min(pages - 1, pg + 1);
  if (btn("##pv", ImVec2(x1 - 2 * bw - 8, y), ImVec2(bw, h), "", false, nullptr, static_cast<int>(ui::Icon::ChevronLeft))) pg = std::max(0, pg - 1);
  if (a11ytree::collecting()) {  // K-475
    a11ytree::nodeFor(ImGui::GetID("##nx"), a11y::Role::Button, i18n::tr("Next page"));
    a11ytree::nodeFor(ImGui::GetID("##pv"), a11y::Role::Button, i18n::tr("Previous page"));
  }
  ImGui::PopID();
  char t[32];
  std::snprintf(t, sizeof t, "%d / %d", pg + 1, pages);
  const float w = tw(fMono(), 11.5f, t);
  textV(ImGui::GetWindowDrawList(), fMono(), 11.5f, x1 - 2 * bw - 16 - w, y, h, dusk::colors().textDim, t);
  return 2 * bw + 20 + w;
}

// ------------------------------------------------------------------ the map's modules
void mapBackdrop(ImDrawList* dl, ImVec2 p0, ImVec2 p1) { dl->AddRectFilled(p0, p1, pal().well, 5); }

int kindIcon(const JNode* n, bool host) {
  if (host) return static_cast<int>(ui::Icon::InputJack);
  const PluginInfo* info = n ? findPlugin(n->plugin.type) : nullptr;
  if (!info) return static_cast<int>(ui::Icon::Question);
  if (!info->outputs.empty()) return static_cast<int>(ui::Icon::CatController);
  switch (info->kind) {
    case PluginKind::Generator: return static_cast<int>(ui::Icon::CatSynth);
    case PluginKind::NoteFx: return static_cast<int>(ui::Icon::CatMidi);
    default: return static_cast<int>(ui::Icon::CatFilter);
  }
}


// A module on the stage: a calm card (shadow, a solid fill under the gradient for Light's ink pass),
// a header washed in the module's tint with a tint line under it, the kind glyph in the tint and the
// title in the card's ink, the activity lamp, the Bypass / Mute badge, jack-ring ports and their names.
bool drawNode(EditTarget& e, View& v, const Xf& X, ImDrawList* dl, const Item& it, const Item& it0, bool selected, bool hov, const Port* hoverPort) {
  const auto& P = pal();
  const auto C = dusk::colors();
  const float z = v.zoom, tz = std::clamp(z, 0.82f, 1.3f);  // type keeps a readable floor when the map zooms out
  const JNode* jn = it.host ? nullptr : v.g.node(it.id);
  const bool dim = jn && jn->mode != JMode::On;
  const ImVec2 a = X.pt(it.x, it.y), b = X.pt(it.x + it.w, it.y + it.h);
  const float rnd = 6.0f * std::min(1.0f, z + 0.2f), hh = kHead * z;
  const ImU32 tint = dim ? theme::mix(it.tint, P.textFaint, 0.6f) : it.tint;
  // body
  if (C.dark) dl->AddRectFilled(ImVec2(a.x, a.y + 2 * z), ImVec2(b.x, b.y + 4 * z), theme::withAlpha(P.ink, 0.35f), rnd);
  else dl->AddRectFilled(ImVec2(a.x, a.y + 1.5f * z), ImVec2(b.x, b.y + 3 * z), theme::withAlpha(P.ink, 0.10f), rnd);
  // A solid fill first: Light's ink pass reads the solid shape under each glyph (a gradient is not
  // one), so without it a title over a cable was inked for the cable.
  dl->AddRectFilled(a, b, C.cardBot, rnd);
  dusk::vgradRect(dl, a, b, selected ? theme::mix(C.cardTop, tint, 0.08f) : hov ? theme::mix(C.cardTop, C.text, 0.05f) : C.cardTop, C.cardBot, rnd);
  // header: a solid wash of the tint (calm in both themes: many modules of one kind do not read as a
  // block of colour) and a tint line under it
  const ImU32 wash = theme::mix(C.cardTop, tint, C.dark ? (selected ? 0.26f : 0.18f) : (selected ? 0.20f : 0.13f));
  dl->AddRectFilled(a, ImVec2(b.x, a.y + hh), wash, rnd, ImDrawFlags_RoundCornersTop);
  dl->AddRectFilled(ImVec2(a.x + 1, a.y + hh - std::max(1.0f, 2.0f * z)), ImVec2(b.x - 1, a.y + hh), tint);
  if (z > 0.42f) {
    const float tp = 13.5f * tz;
    ui::drawIcon(dl, static_cast<ui::Icon>(kindIcon(jn, it.host)), ImVec2(a.x + 15 * z, a.y + hh * 0.5f - 1), 13 * tz, tint);
    theme::textEllipsis(dl, fBold(), tp, ImVec2(std::round(a.x + 28 * z), std::round(theme::textTop(fBold(), tp, a.y, hh - 2 * z))), (it.w - 52) * z,
                        dim ? C.textDim : C.textHi, it.title.c_str());
  }
  dl->AddRect(a, b, selected ? C.cardSelBorder : hov ? C.onBorder : C.cardBorder, rnd, 0, selected ? 1.6f : 1.0f);
  // activity lamp
  if (jn && v.activity) {
    float level = 0;
    if (auto f = v.levels.find(it.id); f != v.levels.end()) level = f->second;
    const float lv = std::clamp(std::sqrt(level), 0.0f, 1.0f);
    dl->AddCircleFilled(ImVec2(b.x - 13 * z, a.y + hh * 0.5f - 1), 3.4f * z, theme::mix(theme::withAlpha(C.textFaint, 0.6f), P.led, lv), 12);
  }
  if (jn && jn->mode != JMode::On && z > 0.42f) {  // BYPASS / MUTE badge
    const char* tag = jn->mode == JMode::Bypass ? "BYPASS" : "MUTE";
    const float fp = 10.0f * tz, w = tw(fMonoB(), fp, tag) + 10 * z;
    const ImVec2 q0(b.x - w - 8 * z, b.y - 20 * z), q1(b.x - 8 * z, b.y - 6 * z);
    dl->AddRectFilled(q0, q1, theme::mix(C.cardBot, P.hot, 0.16f), 3);
    dl->AddRect(q0, q1, theme::withAlpha(P.hot, 0.7f), 3);
    text(dl, fMonoB(), fp, ImVec2(q0.x + 5 * z, theme::textTop(fMonoB(), fp, q0.y, q1.y - q0.y)), P.hot, tag);
  }
  // ports: a jack ring sitting on the edge, filled when a cable is in it
  for (const Port& q : it.ports) {
    if (!visible(v, q.p.kind)) continue;
    const ImVec2 c = portAt(X, it, q);
    const ImU32 col = kindColor(q.p.kind);
    bool connected = false;
    for (const JLink& l : v.g.links) {
      if (l.kind != q.p.kind) continue;
      if (q.p.out ? (l.src == it.id && (q.p.index < 0 || l.sp == q.p.index)) : (l.dst == it.id && (q.p.index < 0 || l.dp == q.p.index))) connected = true;
    }
    const bool hit = hoverPort == &it0.ports[static_cast<size_t>(&q - it.ports.data())];
    const bool compatible = v.drag == Drag::Cable && q.p.kind == v.cablePort.kind && q.p.out != v.cablePort.out && it.id != v.cableNode;
    const float r = (hit ? kPortR + 1.6f : compatible ? kPortR + 1.0f : kPortR) * std::clamp(z, 0.55f, 1.3f);
    if (hit || compatible) dl->AddCircleFilled(c, r + 3.5f, theme::withAlpha(col, 0.25f), 16);
    dl->AddCircleFilled(c, r + 1.5f, C.cardBot, 18);
    dl->AddCircle(c, r + 1.5f, C.cardBorder, 18, 1.0f);
    dl->AddCircleFilled(c, r, C.wellBg, 16);
    if (connected || hit) dl->AddCircleFilled(c, r - 1.4f, col, 16);
    else dl->AddCircle(c, r - 0.8f, col, 16, 1.6f);
    if (v.labels && z > 0.5f) {
      const float fp = 12.0f * tz;
      const float w = tw(fReg(), fp, q.p.name.c_str());
      const float room = (it.w * 0.5f - 12) * z;
      const float tx = q.p.out ? c.x - std::min(w, room) - 10 * z : c.x + 10 * z;
      theme::textEllipsis(dl, fReg(), fp, ImVec2(std::round(tx), std::round(theme::textTop(fReg(), fp, c.y - 10, 20))), room, connected ? C.text : C.textDim,
                          q.p.name.c_str());
    }
  }
  // extra lines (latency, load)
  if (jn && (v.latency || v.perf) && z > 0.5f) {
    std::string line;
    if (v.latency) {
      const int lat = isHostedType(jn->plugin.type) ? 0 : gl::effectLatency(jn->plugin, e.a->builder.sampleRate());
      if (lat > 0) line += std::to_string(lat) + " smp ";
    }
    if (v.perf)
      if (auto f = v.loads.find(it.id); f != v.loads.end()) {
        char load[24];
        std::snprintf(load, sizeof load, "%.1f%%", static_cast<double>(f->second) * 100.0);
        line += load;
      }
    if (!line.empty()) text(dl, fMono(), 10.5f * tz, ImVec2(a.x + 10 * z, b.y - 16 * z), C.textDim, line.c_str());
  }
  return true;
}

// ------------------------------------------------------------------ shared parts
// The toolbar's popups (the editor's own menus).
void popups(EditTarget& e, View& v) {
  if (ImGui::BeginPopup("##jtopadd")) {
    addMenuBody(e, v);
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##jpatches")) {
    const bool fx = e.st->type == "gl.patcherfx";
    const auto& list = junctionPatches();
    for (size_t k = 0; k < list.size(); ++k)
      if ((fx ? list[k].forFx : list[k].forInstrument) && ImGui::MenuItem(i18n::tr(list[k].name))) {
        v.g = junctionPatch(k, fx);
        v.sel.clear();
        v.fitted = false;
        edit(v, Pending::Graph, "load patch");
      }
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##jviewmenu")) {
    ImGui::MenuItem(i18n::tr("Activity"), nullptr, &v.activity);
    ImGui::MenuItem(i18n::tr("Labels"), nullptr, &v.labels);
    ImGui::MenuItem(i18n::tr("Latency"), nullptr, &v.latency);
    ImGui::MenuItem(i18n::tr("Performance"), nullptr, &v.perf);
    ImGui::Separator();
    ImGui::MenuItem(i18n::tr("Minimap"), "M", &v.minimap);
    if (ImGui::BeginMenu(i18n::tr("Minimap size"))) {
      if (ImGui::MenuItem(i18n::tr("Small"), nullptr, v.miniSize == 0)) v.miniSize = 0;
      if (ImGui::MenuItem(i18n::tr("Medium"), nullptr, v.miniSize == 1)) v.miniSize = 1;
      if (ImGui::MenuItem(i18n::tr("Large"), nullptr, v.miniSize == 2)) v.miniSize = 2;
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(i18n::tr("Minimap corner"))) {
      const char* names[4] = {i18n::N_("Top left"), i18n::N_("Top right"), i18n::N_("Bottom right"), i18n::N_("Bottom left")};
      for (int k = 0; k < 4; ++k)
        if (ImGui::MenuItem(i18n::tr(names[k]), nullptr, v.miniCorner == k)) v.miniCorner = k;
      ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Arrange modules"))) {
      jAutoArrange(v.g);
      v.fitted = false;
      edit(v, Pending::Graph, "arrange modules");
    }
    if (ImGui::MenuItem(i18n::tr("Show everything"), "F")) v.fitted = false;
    ImGui::EndPopup();
  }
}
void openAdd(View& v, float mapW, float mapH) {
  v.addAt = ImVec2((mapW * 0.5f - v.panX) / v.zoom, (mapH * 0.5f - v.panY) / v.zoom);
  v.addConnects = false;
  ImGui::OpenPopup("##jtopadd");
}

struct Counts {
  size_t audio = 0, notes = 0, params = 0;
};
Counts counts(const View& v) {
  Counts c;
  for (const JLink& l : v.g.links) (l.kind == JKind::Audio ? c.audio : l.kind == JKind::Notes ? c.notes : c.params)++;
  return c;
}

// K-544 (batch 5): each cable filter as wide as its name and count beside the whole Off | On pair (onOffDraw's own fit
// rule), so the names stay whole ("Audi…", "Note…", "Para…" in 104 px cells), 8 px apart.
constexpr float kFilterGap = 8;
std::array<float, 3> filterWidths(const View& v) {
  const dusk::Canvas cv = canvas();
  const Counts n = counts(v);
  static const char* const names[3] = {i18n::N_("Audio"), C_("musical notes", "Notes"), i18n::N_("Params")};
  const size_t cnt[3] = {n.audio, n.notes, n.params};
  const float pair = dusk::onOffPairW(cv, kFBody);
  std::array<float, 3> w{};
  ImGui::PushFont(nullptr, cv.font(kFBody));
  for (int i = 0; i < 3; ++i) {
    char b[64];
    std::snprintf(b, sizeof b, "%s  %zu", i18n::tr(names[i]), cnt[i]);
    w[static_cast<size_t>(i)] = std::ceil(ui::TextSizeExact(b).x / std::max(0.01f, cv.d(1.0f)) + 8.0f + pair + 1.0f) * cv.s;
  }
  ImGui::PopFont();
  return w;
}
float filtersWidth(const View& v) {
  const std::array<float, 3> w = filterWidths(v);
  return w[0] + w[1] + w[2] + 2 * kFilterGap * canvas().s;
}
// The three cable filters in a row from x; returns the right edge.
float filters(View& v, float x, float y) {
  const Counts n = counts(v);
  const std::array<float, 3> w = filterWidths(v);
  const float g = kFilterGap * canvas().s;
  filterSwitch("##fa", ImVec2(x, y), ImVec2(w[0], kCtl), "Audio", v.showAudio, kindColor(JKind::Audio), n.audio, "Show audio cables");
  gsf::live::item("audioCables");
  filterSwitch("##fn", ImVec2(x + w[0] + g, y), ImVec2(w[1], kCtl), C_("musical notes", "Notes"), v.showNotes, kindColor(JKind::Notes), n.notes, "Show note cables");
  filterSwitch("##fp", ImVec2(x + w[0] + w[1] + 2 * g, y), ImVec2(w[2], kCtl), "Params", v.showParams, kindColor(JKind::Param), n.params, "Show parameter cables");
  gsf::live::item("paramCables");
  return x + w[0] + w[1] + w[2] + 2 * g;
}

// The status line: what is in the patch on the left, the map's keys on the right.
void statusLine(EditTarget& e, View& v, JRuntime* rt, float x0, float y, float x1) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const Counts n = counts(v);
  char buf[160];
  std::snprintf(buf, sizeof buf, "%s", i18n::pluralf(static_cast<long>(v.g.nodes.size()), "%zu module  \xC2\xB7  %zu audio, %zu note, %zu parameter cables", "%zu modules  \xC2\xB7  %zu audio, %zu note, %zu parameter cables", v.g.nodes.size(), n.audio, n.notes, n.params).c_str());
  std::string line = buf;
  if (v.latency && rt) line += "  \xC2\xB7  " + std::to_string(rt->latency(v.g, e.a->builder.sampleRate())) + " smp";
  textV(dl, fMono(), 11.5f, x0, y, 20, bareInk(false), line.c_str());
  const char* keys = i18n::tr("double click: add   F: fit   M: minimap   B: bypass   Del: remove");
  textV(dl, fMono(), 11.5f, x1 - tw(fMono(), 11.5f, keys), y, 20, bareInk(true), keys);
}

// The dock's head: tint, name and kind; Bypass and Mute; Presets (or Open interface); Mix for
// effects. Rows of kCtl, kInner apart, under a title row of kCtl.
void inspectorHead(EditTarget& e, View& v, JNode& n, float x0, float y, float x1) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const auto& C = dusk::colors();
  const PluginInfo* info = findPlugin(n.plugin.type);
  const std::string title = nodeTitle(n);
  const ImU32 tint = nodeTint(n);
  dl->AddCircleFilled(ImVec2(x0 + 5, y + kCtl * 0.5f), 4.5f, tint, 16);
  const float tmax = (x1 - x0 - 16) * 0.62f;
  textEl(dl, fBold(), 15.0f, x0 + 16, y, kCtl, tmax, C.textHi, title.c_str());
  std::string kind = info ? (n.name.empty() ? info->category : info->name) : std::string(i18n::tr("not available here"));
  if (kind == title) kind.clear();  // a slot named after its plugin: the name once ("Filter", not "Filter  Filter")
  const float tw1 = std::min(tmax, tw(fBold(), 15.0f, title.c_str()));
  textEl(dl, fMono(), 11.5f, x0 + 16 + tw1 + 10, y, kCtl, x1 - (x0 + 16 + tw1 + 10), C.textDim, kind.c_str());
  y += kCtl + 8;
  const float bw = (x1 - x0 - 8) / 2;  // K-544: the 8 px gap between two buttons
  if (btn("##byp", ImVec2(x0, y), ImVec2(bw, kCtl), "Bypass", n.mode == JMode::Bypass, "Bypass: the module's inputs pass through")) {
    n.mode = n.mode == JMode::Bypass ? JMode::On : JMode::Bypass;
    edit(v, Pending::Graph, "bypass module");
  }
  if (btn("##mut", ImVec2(x0 + bw + 8, y), ImVec2(bw, kCtl), "Mute", n.mode == JMode::Mute, "Mute: the module is silent")) {
    n.mode = n.mode == JMode::Mute ? JMode::On : JMode::Mute;
    edit(v, Pending::Graph, "mute module");
  }
  y += kCtl + kInner;
  const ImVec2 third(x0, y);
  if (info && isHostedType(n.plugin.type)) {
    if (btn("##open", third, ImVec2(x1 - x0, kCtl), "Open interface", false, "The plugin's own interface")) {
      PluginTarget t{e.owner, e.slot};
      t.node = n.id;
      openHostedEditor(*e.a, t);
    }
  } else if (info && !info->presets.empty()) {
    if (btn("##pre", third, ImVec2(x1 - x0, kCtl), "Presets", false, "The module's factory presets", -1, false, true)) ImGui::OpenPopup("##npre");
    ImGui::SetNextWindowPos(ImVec2(third.x, third.y + kCtl + 2));
    if (ImGui::BeginPopup("##npre")) {
      for (size_t k = 0; k < info->presets.size(); ++k) {
        ImGui::PushID(static_cast<int>(k));
        if (ImGui::Selectable(info->presets[k].name.c_str())) {
          const std::string data = n.plugin.data;
          n.plugin = presetState(*info, k);
          if (n.plugin.data.empty()) n.plugin.data = data;
          edit(v, Pending::Node, "module preset", 0, n.id);
        }
        ImGui::PopID();
      }
      ImGui::EndPopup();
    }
  } else if (!info) {
    textV(dl, fReg(), 12.0f, x0, y, kCtl, C.textFaint, i18n::tr("Not on this computer: its state stays in the project."));
  }
  y += kCtl + kInner;
  if (info && info->kind == PluginKind::Effect) {  // dry / wet of the module
    const dusk::Canvas cv = canvas();
    const ImVec2 p0(x0, y), p1(x1, y + kCtl);
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##mix", ImVec2(x1 - x0, kCtl));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Slider, i18n::tr("Mix"), std::to_string(static_cast<int>(std::lround(n.mix * 100))) + "%");  // K-475
    const bool hv = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    if (act && ImGui::GetIO().MouseDelta.x != 0) {
      n.mix = std::clamp(n.mix + ImGui::GetIO().MouseDelta.x / (x1 - x0), 0.0f, 1.0f);
      edit(v, Pending::Graph, "module mix", e.key ^ 0x4D495800ull ^ n.id);
    }
    if (ImGui::IsItemDeactivated()) e.a->doc.endGesture();
    cv.dl->AddRectFilled(p0, p1, C.fieldBg, 4);
    cv.dl->AddRectFilled(p0, ImVec2(p0.x + (x1 - x0) * n.mix, p1.y), theme::mix(C.fieldBg, tint, 0.30f), 4);
    cv.dl->AddRect(p0, p1, hv || act ? C.onBorder : C.fieldBorder, 4);
    textV(cv.dl, fReg(), kFBody, x0 + 9, y, kCtl, C.textDim, i18n::tr("Mix"));
    char t[16];
    std::snprintf(t, sizeof t, "%.0f%%", n.mix * 100);
    textV(cv.dl, fMono(), 12.0f, x1 - 9 - tw(fMono(), 12.0f, t), y, kCtl, C.text, t);
    if (hv) e.a->setHint(i18n::tr("Mix: the module's dry against wet (drag)"));
  }
}

// The module's knobs on one row inside [x0, x1] from y, paged; the pager on the row at pagerY.
void knobRow(EditTarget& e, View& v, JNode& n, float x0, float y, float x1, float diam, float pagerY) {
  const std::vector<int> ks = knobParams(n);
  if (ks.empty()) {
    textV(ImGui::GetWindowDrawList(), fReg(), 12.5f, x0, y, kCtl, dusk::colors().textFaint, i18n::tr("This module has no parameters."));
    return;
  }
  const int per = std::max(1, static_cast<int>((x1 - x0) / 80.0f));
  const int pages = (static_cast<int>(ks.size()) + per - 1) / per;
  pager("##kp", e.key ^ n.id, pages, x1, pagerY);
  const int pg = gl::clampSafe(gPages[e.key ^ n.id], 0, pages - 1);
  const float cell = (x1 - x0) / static_cast<float>(per);
  const PluginInfo* info = findPlugin(n.plugin.type);
  const int from = pg * per, to = std::min(static_cast<int>(ks.size()), (pg + 1) * per);
  std::vector<std::string> names;
  for (int i = from; i < to; ++i) names.push_back(info->params[static_cast<size_t>(ks[static_cast<size_t>(i)])].name);
  const float pt = labelSize(names, cell);
  for (int i = from; i < to; ++i) nodeKnob(e, v, n, ks[static_cast<size_t>(i)], x0 + cell * (static_cast<float>(i - from) + 0.5f), y, diam, cell, pt);
}

// The Panel controls: the eight macros and every parameter put on the Panel.
std::vector<int> panelParams(const View& v) {
  std::vector<int> ps;
  for (int m = 0; m < kMacros; ++m) ps.push_back(m);
  for (const JControl& c : v.g.controls)
    if (c.param >= PhMap0) ps.push_back(c.param);
  return ps;
}
int cablesOf(const View& v, int hp) {
  int n = 0;
  for (const JLink& l : v.g.links) n += l.kind == JKind::Param && l.src == kJInputs && l.sp == hp;
  return n;
}
// What a Panel control drives (today's popup body): each cable with its range and remove, drive a parameter, remove the control.
void drivesPopup(EditTarget& e, View& v, int hp, int& erased) {
  if (!ImGui::BeginPopup("##drives")) return;
  for (size_t k = 0; k < v.g.links.size(); ++k) {
    JLink& l = v.g.links[k];
    if (l.kind != JKind::Param || l.src != kJInputs || l.sp != hp) continue;
    ImGui::PushID(static_cast<int>(k));
    const JNode* n = v.g.node(l.dst);
    const PluginInfo* info = n ? findPlugin(n->plugin.type) : nullptr;
    std::string t = (n ? nodeTitle(*n) : std::string("?")) + " / " +
                    (info && l.dp >= 0 && static_cast<size_t>(l.dp) < info->params.size() ? info->params[static_cast<size_t>(l.dp)].name : std::string("?"));
    ImGui::TextUnformatted(t.c_str());
    if (l.fl < 0) {
      ImGui::SameLine(250);
      float r[2] = {l.lo * 100, l.hi * 100};
      ImGui::SetNextItemWidth(150);
      if (ImGui::DragFloat2("##r", r, 0.5f, 0, 100, "%.0f%%")) {
        l.lo = std::clamp(r[0] / 100, 0.0f, 1.0f), l.hi = std::clamp(r[1] / 100, 0.0f, 1.0f);
        edit(v, Pending::Graph, "parameter range", e.key ^ 0x4A524E00ull ^ k);
      }
      if (ImGui::IsItemDeactivated()) e.a->doc.endGesture();
      if (a11ytree::collecting()) {  // K-475: the pair's two fields
        ImGui::PushID("##r");
        for (int i = 0; i < 2; ++i) {
          ImGui::PushID(i);
          a11ytree::nodeFor(ImGui::GetID(""), a11y::Role::Slider, std::string(i == 0 ? i18n::tr("Range, low") : i18n::tr("Range, high")) + ", " + t);
          ImGui::PopID();
        }
        ImGui::PopID();
      }
    }
    ImGui::SameLine(0, 6);
    if (ui::IconButton("x", ui::Icon::Close, false, 20, i18n::tr("Remove this cable"))) {
      v.g.links.erase(v.g.links.begin() + static_cast<long>(k));
      edit(v, Pending::Graph, "disconnect parameter");
      ImGui::PopID();
      break;
    }
    ImGui::PopID();
  }
  ImGui::Separator();
  if (ImGui::BeginMenu(i18n::tr("Drive a parameter"))) {
    for (const JNode& n : v.g.nodes) {
      ImGui::PushID(static_cast<int>(n.id));
      if (ImGui::BeginMenu(nodeTitle(n).c_str())) {
        paramMenu(n, [&](int dp) {
          JLink l;
          l.kind = JKind::Param;
          l.src = kJInputs, l.sp = hp, l.dst = n.id, l.dp = dp;
          jConnect(v.g, l, e.st->type == "gl.patcherfx");
          edit(v, Pending::Graph, "connect parameter");
        });
        ImGui::EndMenu();
      }
      ImGui::PopID();
    }
    ImGui::EndMenu();
  }
  if (hp >= PhMap0 && ImGui::MenuItem(i18n::tr("Remove this control"))) erased = hp;
  ImGui::EndPopup();
}
// The name of a Panel control as an inline field (renames it on Enter / leaving it).
void nameField(EditTarget& e, View& v, int hp, float x, float y, float w, float h, bool centred) {
  const std::string name = jControlName(v.g, hp);
  char buf[32];
  std::snprintf(buf, sizeof buf, "%s", name.c_str());
  ImGui::SetCursorScreenPos(ImVec2(x, y));
  ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
  ImGui::PushStyleColor(ImGuiCol_Text, 0);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4, (h - 13.5f) * 0.5f));
  ImGui::PushFont(fBold(), 13.0f);
  ImGui::SetNextItemWidth(w);
  const bool done = ImGui::InputText("##nm", buf, sizeof buf, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll) || ImGui::IsItemDeactivatedAfterEdit();
  if (a11ytree::collecting()) a11ytree::nodeFor(ImGui::GetID("##nm"), a11y::Role::TextField, i18n::tr("Control name"), name);  // K-475
  const bool editing = ImGui::IsItemActive(), hv = ImGui::IsItemHovered();
  ImGui::PopFont();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(2);
  if (done && name != buf) {
    bool found = false;
    for (JControl& c : v.g.controls)
      if (c.param == hp) c.name = buf, found = true;
    if (!found) v.g.controls.push_back({hp, buf});
    edit(v, Pending::Graph, "rename control");
  }
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const auto& C = dusk::colors();
  if (editing) {  // ImGui draws the field's text: show it (the text colour was cleared for the resting face)
    dl->AddRect(ImVec2(x, y), ImVec2(x + w, y + h), C.onBorder, 3);
    textEl(dl, fBold(), 13.0f, x + 4, y, h, w - 8, C.textHi, buf);
  } else {
    if (hv) dl->AddRect(ImVec2(x, y), ImVec2(x + w, y + h), C.raisedBorder, 3);
    const float nw = std::min(w - 8, tw(fBold(), 13.0f, name.c_str()));
    textEl(dl, fBold(), 13.0f, centred ? x + (w - nw) * 0.5f : x + 4, y, h, w - 8, C.textHi, name.c_str());
    if (hv) e.a->setHint(i18n::tr("Click to rename this control"));
  }
}
// "2 cables" as a small text button that opens what the control drives.
void cablesButton(EditTarget& e, View& v, int hp, ImVec2 p0, float w, int& erased) {
  const int links = cablesOf(v, hp);
  char more[32];
  std::snprintf(more, sizeof more, "%s", links == 0 ? i18n::tr("no cables") : i18n::plural(links, "%d cable", "%d cables").c_str());
  if (btn("##cab", p0, ImVec2(w, 24), more, false, "What this control drives: ranges, add or remove cables", -1, false, true)) ImGui::OpenPopup("##drives");
  ImGui::SetNextWindowPos(ImVec2(p0.x, p0.y + 26));
  drivesPopup(e, v, hp, erased);
}

// A snapshot chip: a pill with a dot in the Panel's colour and the name. True on a click.
bool snapChip(const char* id, ImVec2 p0, float w, const char* name, const char* hint) {
  const dusk::Canvas cv = canvas();
  const auto& C = cv.c;
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(w, kCtl));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, std::string(i18n::tr("Snapshot")) + ": " + name);  // K-475
  const bool hv = ImGui::IsItemHovered();
  const ImVec2 p1(p0.x + w, p0.y + kCtl);
  const float r = kCtl * 0.5f;
  const ImU32 tone = kindColor(JKind::Param);
  cv.dl->AddRectFilled(p0, p1, hv ? theme::mix(C.fieldBg, tone, 0.14f) : theme::mix(C.fieldBg, tone, 0.06f), r);
  cv.dl->AddRect(p0, p1, theme::withAlpha(tone, hv ? 0.80f : 0.50f), r, 0, 1.0f);
  cv.dl->AddCircleFilled(ImVec2(p0.x + 13, p0.y + kCtl * 0.5f), 3.5f, tone, 12);
  textEl(cv.dl, fReg(), kFBody, p0.x + 24, p0.y, kCtl, w - 34, hv ? C.textHi : C.text, name);
  if (hv && hint) app().setHint(i18n::tr(hint));
  return clicked;
}
float snapChipW(const char* name) { return std::max(72.0f, tw(fReg(), kFBody, name) + 38); }

// Snapshots as chips from x (recall; right click to store or delete), + Store right-aligned at x1.
void snapshots(EditTarget& e, View& v, float x, float y, float x1, const std::vector<int>& params) {
  const float storeX = x1 - 92;
  if (v.g.snaps.empty())
    textV(ImGui::GetWindowDrawList(), fReg(), 12.5f, x, y, kCtl, dusk::colors().textFaint,
          i18n::tr("Store the Panel's values here to recall them in one click."));
  for (size_t k = 0; k < v.g.snaps.size(); ++k) {
    ImGui::PushID(static_cast<int>(k));
    const JSnapshot& s = v.g.snaps[k];
    const float w = snapChipW(s.name.c_str());
    if (x + w > storeX - kGap) {
      ImGui::PopID();
      break;
    }
    if (snapChip("##snap", ImVec2(x, y), w, s.name.c_str(), "Recall this snapshot; right click to store or delete")) {
      PluginState st = *e.st;
      for (const auto& [p, val] : s.values)
        if (p >= 0 && static_cast<size_t>(p) < st.params.size()) st.params[static_cast<size_t>(p)] = val;
      e.set(st, "recall snapshot", 0);
    }
    bool gone = false;
    if (ImGui::BeginPopupContextItem("##snapm")) {
      if (ImGui::MenuItem(i18n::tr("Store the current values"))) {
        JSnapshot& mut = v.g.snaps[k];
        mut.values.clear();
        for (int hp : params) mut.values.push_back({hp, e.p(hp)});
        edit(v, Pending::Graph, "store snapshot");
      }
      if (ImGui::MenuItem(i18n::tr("Delete"))) {
        v.g.snaps.erase(v.g.snaps.begin() + static_cast<long>(k));
        edit(v, Pending::Graph, "delete snapshot");
        gone = true;
      }
      ImGui::EndPopup();
    }
    ImGui::PopID();
    x += w + kInner;
    if (gone) break;
  }
  if (btn("##store", ImVec2(storeX, y), ImVec2(92, kCtl), "Store", false, "Store the Panel's values as a new snapshot", static_cast<int>(ui::Icon::Plus))) {
    JSnapshot s;
    s.name = std::string(i18n::tr("Snap ")) + std::to_string(v.g.snaps.size() + 1);
    for (int hp : params) s.values.push_back({hp, e.p(hp)});
    v.g.snaps.push_back(std::move(s));
    edit(v, Pending::Graph, "store snapshot");
  }
}

// The effect version's extra outputs: Out 2 to Out 5 to mixer tracks (four buttons from x).
void trackOuts(EditTarget& e, float x, float y, float w) {
  const Song& song = e.a->doc.song();
  for (int k = 0; k < 4; ++k) {
    ImGui::PushID(k);
    const int track = static_cast<int>(std::lround(e.p(PhSend0 + k)));
    const std::string now = track >= 0 && static_cast<size_t>(track) < song.mixer.size() ? mixerTrackName(song, static_cast<size_t>(track)) : std::string(i18n::tr("Off"));
    const std::string lab = "Out " + std::to_string(k + 2) + ": " + now;
    const ImVec2 p(x + (w + 8) * static_cast<float>(k), y);  // K-544 (batch 5): 8 px apart (kInner, 6)
    const bool trkHit = btn("##trk", p, ImVec2(w, kCtl), lab.c_str(), track >= 0, "Where this output goes in the mixer", -1, false, true); gsf::live::item(("outputs/output[#output:" + std::to_string(k + 2) + "]").c_str()); if (trkHit) ImGui::OpenPopup("##track");
    ImGui::SetNextWindowPos(ImVec2(p.x, p.y + kCtl + 2));
    if (ImGui::BeginPopup("##track")) {
      if (ImGui::MenuItem(i18n::tr("Off"), nullptr, track < 0)) e.a->doc.setParam(e.pid(PhSend0 + k), -1.0, false);
      for (size_t m = 0; m < song.mixer.size(); ++m) {
        ImGui::PushID(static_cast<int>(m));
        if (ImGui::MenuItem(mixerTrackName(song, m).c_str(), nullptr, static_cast<int>(m) == track)) e.a->doc.setParam(e.pid(PhSend0 + k), static_cast<double>(m), false);
        ImGui::PopID();
      }
      ImGui::EndPopup();
    }
    ImGui::PopID();
  }
}

constexpr float kHeadW = 236;  // the dock's head column (a module's or a Panel control's name and buttons)

// The Panel control the dock shows on the Panel page (a host parameter), per editor.
std::map<uint64_t, int> gPanelSel;

// The menu that puts a cable from Panel control hp onto a module's parameter.
void driveMenu(EditTarget& e, View& v, int hp) {
  if (v.g.nodes.empty()) ImGui::TextDisabled("%s", i18n::tr("No modules yet: add one on the map"));
  for (const JNode& n : v.g.nodes) {
    ImGui::PushID(static_cast<int>(n.id));
    if (ImGui::BeginMenu(nodeTitle(n).c_str())) {
      paramMenu(n, [&](int dp) {
        JLink l;
        l.kind = JKind::Param;
        l.src = kJInputs, l.sp = hp, l.dst = n.id, l.dp = dp;
        jConnect(v.g, l, e.st->type == "gl.patcherfx");
        edit(v, Pending::Graph, "connect parameter");
      });
      ImGui::EndMenu();
    }
    ImGui::PopID();
  }
}

// An empty Panel slot: a dashed outline the size of a control card. A click picks a module's
// parameter to put there; the first empty slot says so.
void emptySlot(EditTarget& e, View& v, int idx, float x, float y, float w, float h, bool first) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const auto& C = dusk::colors();
  ImGui::PushID(1000 + idx);
  ImGui::SetCursorScreenPos(ImVec2(x, y));
  if (ImGui::InvisibleButton("##slot", ImVec2(w, h))) ImGui::OpenPopup("##slotadd");
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, std::string(i18n::tr("Add a control")) + " " + std::to_string(idx + 1));  // K-475
  const bool hv = ImGui::IsItemHovered();
  if (hv) {
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), theme::withAlpha(C.text, 0.04f), 4);
    app().setHint(i18n::tr("Put a module's parameter on the Panel"));
  }
  const ImU32 col = hv ? C.onBorder : theme::withAlpha(C.textFaint, 0.60f);
  const float a = x + 0.5f, b = y + 0.5f, c = x + w - 0.5f, d = y + h - 0.5f;
  dusk::dashedLine(dl, ImVec2(a + 4, b), ImVec2(c - 4, b), col, 4, 4);
  dusk::dashedLine(dl, ImVec2(a + 4, d), ImVec2(c - 4, d), col, 4, 4);
  dusk::dashedLine(dl, ImVec2(a, b + 4), ImVec2(a, d - 4), col, 4, 4);
  dusk::dashedLine(dl, ImVec2(c, b + 4), ImVec2(c, d - 4), col, 4, 4);
  const ImVec2 mid(std::round(x + w * 0.5f), std::round(y + h * 0.5f));
  if (first) {
    const char* t = i18n::tr("Click to put a module's parameter here, or right click a knob in the Map's dock");
    const float ww = w - 20;
    const ImVec2 ts = fReg()->CalcTextSizeA(12.0f, 1e9f, ww, t);
    ui::drawIcon(dl, ui::Icon::Plus, ImVec2(mid.x, mid.y - ts.y * 0.5f - 12), 14, hv ? C.textHi : C.textDim);
    dl->AddText(fReg(), 12.0f, ImVec2(std::round(x + 10), std::round(mid.y - ts.y * 0.5f + 6)), hv ? C.text : C.textFaint, t, nullptr, ww);
  } else {
    ui::drawIcon(dl, ui::Icon::Plus, mid, 14, hv ? C.textHi : theme::withAlpha(C.textFaint, 0.70f));
  }
  ImGui::SetNextWindowPos(ImVec2(x, y + h * 0.5f));
  if (ImGui::BeginPopup("##slotadd")) {
    if (v.g.nodes.empty()) ImGui::TextDisabled("%s", i18n::tr("No modules yet: add one on the map"));
    for (const JNode& n : v.g.nodes) {
      ImGui::PushID(static_cast<int>(n.id));
      if (ImGui::BeginMenu(nodeTitle(n).c_str())) {
        const PluginInfo* info = findPlugin(n.plugin.type);
        paramMenu(n, [&](int dp) {
          const std::string nm = info && dp >= 0 && static_cast<size_t>(dp) < info->params.size() ? info->params[static_cast<size_t>(dp)].name : std::string();
          const int hp = jExpose(v.g, n.id, dp, nm);
          if (hp >= 0) {
            gPanelSel[e.key] = hp;
            edit(v, Pending::Graph, "put parameter on the panel");
          } else {
            e.a->notify(i18n::tr("The Panel is full."), true);
          }
        });
        ImGui::EndMenu();
      }
      ImGui::PopID();
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

// The Panel page, on the stage under its bar: two rows of control cards (a name you can edit, the
// knob, what it drives), the free places as dashed slots of the same size, then the snapshot chips.
// A click on a card shows that control in the dock.
constexpr float kSnapH = kCtl + 16;  // the snapshots strip
void panelPage(EditTarget& e, View& v, ImVec2 p0, ImVec2 p1, int cols, float knobD) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const auto& C = dusk::colors();
  const std::vector<int> ps = panelParams(v);
  const float x0 = p0.x + kCP, x1 = p1.x - kCP;
  cardTitle(dl, x0, p0.y + kCP, "Panel", i18n::tr("macros and the parameters put here"));
  const float y = p0.y + kCP + kCtl + kInner;
  const float sy = p1.y - kCP - kSnapH;  // the snapshots strip
  constexpr int rows = 2;
  const float cw = std::floor((x1 - x0 - kGap * static_cast<float>(cols - 1)) / static_cast<float>(cols));
  const float ch = std::floor((sy - kGap - y - kGap * static_cast<float>(rows - 1)) / static_cast<float>(rows));
  const float gx0 = x0 + std::floor((x1 - x0 - (cw * cols + kGap * (cols - 1))) * 0.5f);  // whole-pixel cells, centred
  const int per = rows * cols;
  const bool room = static_cast<int>(ps.size()) < kMacros + kPatchMaps;
  const int pages = std::max(1, (static_cast<int>(ps.size()) + (room ? 1 : 0) + per - 1) / per);
  pager("##pp", e.key ^ 0x50414E45ull, pages, x1, p0.y + kCP);
  const int pg = gl::clampSafe(gPages[e.key ^ 0x50414E45ull], 0, pages - 1);
  int& sel = gPanelSel[e.key];
  if (std::find(ps.begin(), ps.end(), sel) == ps.end()) sel = ps.empty() ? 0 : ps.front();
  int erased = -1;
  bool firstEmpty = true;
  for (int j = 0; j < per; ++j) {
    const int i = pg * per + j;
    const float cx0 = gx0 + (cw + kGap) * static_cast<float>(j % cols), cy0 = y + (ch + kGap) * static_cast<float>(j / cols);
    if (i >= static_cast<int>(ps.size())) {
      if (!room) break;
      emptySlot(e, v, j, cx0, cy0, cw, ch, firstEmpty);
      firstEmpty = false;
      continue;
    }
    const int hp = ps[static_cast<size_t>(i)];
    ImGui::PushID(hp);
    const dusk::Canvas cv = canvas();
    dusk::subCard(cv, cx0, cy0, cw, ch, cablesOf(v, hp) ? kindColor(JKind::Param) : 0);
    if (hp == sel) dl->AddRect(ImVec2(cx0, cy0), ImVec2(cx0 + cw, cy0 + ch), C.onBorder, 4, 0, 1.5f);
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
        ImGui::IsMouseHoveringRect(ImVec2(cx0, cy0), ImVec2(cx0 + cw, cy0 + ch)))
      sel = hp;
    nameField(e, v, hp, cx0 + 6, cy0 + 6, cw - 12, 24, true);
    const float top = cy0 + 6 + 24, bot = cy0 + ch - 8 - 24;  // the knob and its value centred between name and cables
    hostKnob(e, hp, cx0 + cw * 0.5f, std::round((top + bot - (knobD + 3 + 15)) * 0.5f), knobD, "", cw - 8, kindColor(JKind::Param));
    cablesButton(e, v, hp, ImVec2(cx0 + 8, bot), cw - 16, erased);
    ImGui::PopID();
  }
  if (erased >= 0) {
    jRemoveControl(v.g, erased);
    edit(v, Pending::Graph, "remove control");
  }
  // the snapshots strip
  dusk::subCard(canvas(), x0, sy, x1 - x0, kSnapH);
  const float cy = sy + (kSnapH - kCtl) * 0.5f;
  cap(dl, x0 + kCP, cy, kCtl, "Snapshots");
  snapshots(e, v, x0 + kCP + capW("Snapshots") + 14, cy, x1 - (kSnapH - kCtl) * 0.5f, ps);
}

// A percentage you drag sideways, on a dark field (a cable's range end). True while it changes.
bool pctDrag(const char* id, ImVec2 p0, float w, float& val, const char* name) {
  const auto& C = dusk::colors();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton(id, ImVec2(w, kCtl));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Slider, name, std::to_string(static_cast<int>(std::lround(val * 100))) + "%");  // K-475
  const bool hv = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  bool changed = false;
  const float d = ImGui::GetIO().MouseDelta.x - ImGui::GetIO().MouseDelta.y;
  if (act && d != 0) {
    const float nv = std::clamp(val + d / 200.0f * (ImGui::GetIO().KeyShift ? 0.1f : 1.0f), 0.0f, 1.0f);
    changed = nv != val;
    val = nv;
  }
  if (hv) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    app().setHint(i18n::tr("Drag sideways to set this end of the range (Shift for fine)"));
  }
  const ImVec2 p1(p0.x + w, p0.y + kCtl);
  dl->AddRectFilled(p0, p1, C.fieldBg, 4);
  dl->AddRect(p0, p1, hv || act ? C.onBorder : C.fieldBorder, 4);
  char t[16];
  std::snprintf(t, sizeof t, "%.0f%%", val * 100.0f);
  const float tw0 = tw(fMono(), kFVal, t);
  textV(dl, fMono(), kFVal, std::round(p0.x + (w - tw0) * 0.5f), p0.y, kCtl, act ? C.textHi : C.text, t);
  return changed;
}

// The dock on the Panel page: the selected control (left: its name, Drive a parameter, Disconnect
// all, Remove) and what it drives (right: one cell per cable with its range and remove).
void panelDock(EditTarget& e, View& v, ImVec2 d0, ImVec2 d1, float rowY) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const auto& C = dusk::colors();
  const int hp = gPanelSel[e.key];
  const ImU32 tone = kindColor(JKind::Param);
  const float x0 = d0.x + kCP, hx1 = x0 + kHeadW;
  ImGui::PushID("pdock");
  // the head
  dl->AddCircleFilled(ImVec2(x0 + 5, d0.y + kCP + kCtl * 0.5f), 4.5f, tone, 16);
  const std::string name = jControlName(v.g, hp);
  const float tmax = (kHeadW - 16) * 0.62f, tw1 = std::min(tmax, tw(fBold(), 15.0f, name.c_str()));
  textEl(dl, fBold(), 15.0f, x0 + 16, d0.y + kCP, kCtl, tmax, C.textHi, name.c_str());
  textEl(dl, fMono(), 11.5f, x0 + 16 + tw1 + 10, d0.y + kCP, kCtl, hx1 - (x0 + 16 + tw1 + 10), C.textDim,
         i18n::tr(hp < kMacros ? "Macro" : "Panel parameter"));
  float y = rowY;
  if (btn("##drive", ImVec2(x0, y), ImVec2(kHeadW, kCtl), "Drive a parameter", false, "Add a cable from this control to a module's parameter", -1, false, true))
    ImGui::OpenPopup("##drivem");
  ImGui::SetNextWindowPos(ImVec2(x0, y + kCtl + 2));
  if (ImGui::BeginPopup("##drivem")) {
    driveMenu(e, v, hp);
    ImGui::EndPopup();
  }
  y += kCtl + kInner;
  const int links = cablesOf(v, hp);
  const bool param = hp >= PhMap0;
  const float bw = param ? (kHeadW - kInner) * 0.5f : kHeadW;
  if (btn("##dall", ImVec2(x0, y), ImVec2(bw, kCtl), "Disconnect all", false, "Remove every cable of this control") && links > 0) {
    v.g.links.erase(std::remove_if(v.g.links.begin(), v.g.links.end(), [&](const JLink& l) { return l.kind == JKind::Param && l.src == kJInputs && l.sp == hp; }),
                    v.g.links.end());
    edit(v, Pending::Graph, "disconnect parameter");
  }
  if (param && btn("##rm", ImVec2(x0 + bw + kInner, y), ImVec2(bw, kCtl), "Remove", false, "Take this parameter off the Panel")) {
    jRemoveControl(v.g, hp);
    edit(v, Pending::Graph, "remove control");
    gPanelSel[e.key] = 0;
  }
  // what it drives
  const float kx0 = hx1 + 2 * kCP, kx1 = d1.x - kCP;
  dl->AddLine(ImVec2(kx0 - kCP, d0.y + kCP), ImVec2(kx0 - kCP, d1.y - kCP), C.cardBorder, 1.0f);
  cap(dl, kx0, d0.y + kCP, kCtl, "Drives");
  std::vector<size_t> ls;
  for (size_t k = 0; k < v.g.links.size(); ++k)
    if (v.g.links[k].kind == JKind::Param && v.g.links[k].src == kJInputs && v.g.links[k].sp == hp) ls.push_back(k);
  constexpr int kCols = 2, kRows = 3, kPer = kCols * kRows;
  const int pages = std::max(1, (static_cast<int>(ls.size()) + kPer - 1) / kPer);
  const uint64_t pk = e.key ^ 0x44525645ull ^ static_cast<uint64_t>(hp);
  pager("##dp", pk, pages, kx1, d0.y + kCP);
  const int pg = gl::clampSafe(gPages[pk], 0, pages - 1);
  if (ls.empty())
    textV(dl, fReg(), 12.5f, kx0, rowY, kCtl, C.textFaint, i18n::tr("Nothing yet: Drive a parameter adds a cable from this control to a module."));
  const float cw = std::floor((kx1 - kx0 - kGap * (kCols - 1)) / kCols);
  for (int j = 0; j < kPer; ++j) {
    const int i = pg * kPer + j;
    if (i >= static_cast<int>(ls.size())) break;
    const size_t k = ls[static_cast<size_t>(i)];
    JLink& l = v.g.links[k];
    const float cx = kx0 + (cw + kGap) * static_cast<float>(j % kCols), cy = rowY + (kCtl + kInner) * static_cast<float>(j / kCols);
    ImGui::PushID(static_cast<int>(k));
    const JNode* n = v.g.node(l.dst);
    const PluginInfo* info = n ? findPlugin(n->plugin.type) : nullptr;
    const std::string pn = info && l.dp >= 0 && static_cast<size_t>(l.dp) < info->params.size() ? info->params[static_cast<size_t>(l.dp)].name : std::string("?");
    const bool ranged = l.fl < 0;
    const float rw = 52, xw = kCtl;
    const float tx1 = cx + cw - xw - kInner - (ranged ? 2 * rw + kInner + 14 : 0);
    dl->AddCircleFilled(ImVec2(cx + 5, cy + kCtl * 0.5f), 3.5f, n ? nodeTint(*n) : C.textFaint, 12);
    const std::string who = n ? nodeTitle(*n) : std::string("?");
    const float ww = std::min((tx1 - cx - 16) * 0.5f, tw(fBold(), kFBody, who.c_str()));
    textEl(dl, fBold(), kFBody, cx + 14, cy, kCtl, ww, C.text, who.c_str());
    textEl(dl, fReg(), kFBody, cx + 14 + ww + 8, cy, kCtl, tx1 - (cx + 14 + ww + 8) - 6, C.textDim, pn.c_str());
    if (ranged) {
      float lo = l.lo, hi = l.hi;
      const float rx = tx1;
      const bool c1 = pctDrag("##lo", ImVec2(rx, cy), rw, lo, i18n::tr("Range, low"));
      const bool done1 = ImGui::IsItemDeactivated();
      textV(dl, fMono(), kFVal, rx + rw + 3, cy, kCtl, C.textFaint, "-");
      const bool c2 = pctDrag("##hi", ImVec2(rx + rw + 14, cy), rw, hi, i18n::tr("Range, high"));
      const bool done2 = ImGui::IsItemDeactivated();
      if (c1 || c2) {
        l.lo = lo, l.hi = hi;
        edit(v, Pending::Graph, "parameter range", e.key ^ 0x4A524E00ull ^ k);
      }
      if (done1 || done2) e.a->doc.endGesture();
    }
    if (btn("##x", ImVec2(cx + cw - xw, cy), ImVec2(xw, kCtl), "", false, "Remove this cable", static_cast<int>(ui::Icon::Close))) {
      v.g.links.erase(v.g.links.begin() + static_cast<long>(k));
      edit(v, Pending::Graph, "disconnect parameter");
      ImGui::PopID();
      break;
    }
    ImGui::PopID();
  }
  ImGui::PopID();
}

// ------------------------------------------------------------------ the editor
constexpr float kStageH = 520, kBarH = 48, kDockH = kCP + kCtl + 8 + 3 * kCtl + 2 * kInner + kCP, kOutW = 200;

void body(EditTarget& e, View& v, const skin::Skin& K, JRuntime* rt) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const auto& C = dusk::colors();
  const auto& P = pal();
  const ImVec2 o = ImGui::GetCursorScreenPos();
  const float W = e.width;
  const bool fx = e.st->type == "gl.patcherfx";
  // B2: under the plugin header Map / Panel are its pages (the header's strip), synced both ways with the view's
  // page (a dev command or the dock can change it too)
  const PluginTarget pt{e.owner, e.slot};
  const bool hdr = pui::headerDrawn(pt);
  if (hdr) {
    int& pg = pui::editorPage(pt);
    if (v.hdrPage < 0) pg = v.page;
    else if (pg != v.hdrPage) v.page = std::clamp(pg, 0, 1);
    else pg = v.page;
    v.hdrPage = pg;
  }
  // the stage: the map (or the Panel page) under the glass bar
  const ImVec2 s0 = o, s1(o.x + W, o.y + kStageH);
  card(s0, s1);
  const float mapW = W - 2, mapH = kStageH - kBarH - 1;
  if (v.page == 1) {
    panelPage(e, v, ImVec2(s0.x, s0.y + kBarH), s1, 8, 52);
  } else {
    if (!v.fitted) fitView(v, mapW, mapH), v.fitted = true;
    ImGui::SetCursorScreenPos(ImVec2(s0.x + 1, s0.y + kBarH));
    drawMap(e, v, K, mapW, mapH);
  }
  dl->AddRectFilled(ImVec2(s0.x + 1, s0.y + 1), ImVec2(s1.x - 1, s0.y + kBarH), theme::withAlpha(C.cardTop, 0.96f), 5, ImDrawFlags_RoundCornersTop);
  dl->AddLine(ImVec2(s0.x + 1, s0.y + kBarH - 0.5f), ImVec2(s1.x - 1, s0.y + kBarH - 0.5f), P.line, 1.0f);
  const float ty = o.y + (kBarH - kCtl) * 0.5f;
  if (!hdr) {
    hdr::noteOwnBand(e.st->type.c_str());
    seg("##page", ImVec2(o.x + kCP, ty), 160, kCtl, kJPages, 2, v.page);
  }
  if (v.page == 0) {
    const float fx0 = std::round(o.x + (W - filtersWidth(v)) * 0.5f);
    filters(v, fx0, ty);
  } else {
    const char* t = i18n::tr("Drag a knob; click its name to rename it; click a card to see what it drives in the dock below");
    textV(dl, fReg(), 12.5f, o.x + kCP + (hdr ? 0.0f : 160 + 24), ty, kCtl, C.textFaint, t);
  }
  float rx = s1.x - kCP - 40;
  const bool viewHit = btn("##view", ImVec2(rx, ty), ImVec2(40, kCtl), "", false, "View: what the map shows, the minimap, arrange", static_cast<int>(ui::Icon::More)); gsf::live::item("viewMenu"); if (viewHit)
    ImGui::OpenPopup("##jviewmenu");
  rx -= kFilterGap + 108;  // K-544 (batch 5): the toolbar's buttons 8 px apart (6)
  const bool patchesHit = btn("##patches", ImVec2(rx, ty), ImVec2(108, kCtl), "Patches", false, "Load a factory patch", -1, false, true); gsf::live::item("patches"); if (patchesHit) ImGui::OpenPopup("##jpatches");
  rx -= kFilterGap + 40;
  const bool addHit = btn("##add", ImVec2(rx, ty), ImVec2(40, kCtl), "", false, "Add a module: instrument, effect or note effect", static_cast<int>(ui::Icon::Plus), true); gsf::live::item("addModule"); if (addHit)
    openAdd(v, mapW, mapH);
  popups(e, v);
  // the dock: the selected module (left), its knobs on one row, the output (right)
  const float dy = s1.y + kGap;
  const ImVec2 d0(o.x, dy), d1(o.x + W - kOutW - kGap, dy + kDockH);
  JNode* n = v.page == 0 && v.sel.size() == 1 && *v.sel.begin() >= kJFirstId ? v.g.node(*v.sel.begin()) : nullptr;
  card(d0, d1, n ? nodeTint(*n) : v.page == 1 ? kindColor(JKind::Param) : 0);
  const float rowY = d0.y + kCP + kCtl + 8;  // the first control row under the title row
  if (n) {
    ImGui::PushID("insp");
    inspectorHead(e, v, *n, d0.x + kCP, d0.y + kCP, d0.x + kCP + kHeadW);
    const float kx0 = d0.x + kCP + kHeadW + 2 * kCP;
    dl->AddLine(ImVec2(kx0 - kCP, d0.y + kCP), ImVec2(kx0 - kCP, d1.y - kCP), C.cardBorder, 1.0f);
    cap(dl, kx0, d0.y + kCP, kCtl, "Parameters");
    knobRow(e, v, *n, kx0, rowY, d1.x - kCP, 44, d0.y + kCP);
    ImGui::PopID();
  } else if (v.page == 1) {
    panelDock(e, v, d0, d1, rowY);
  } else {
    const char* t1s = i18n::tr("No module selected");
    const char* t2s = i18n::tr("Click a module on the map to edit it here. Double click the map to add one.");
    textV(dl, fBold(), kFTitle, d0.x + kCP, d0.y + kCP, kCtl, C.textDim, t1s);
    textV(dl, fReg(), 12.5f, d0.x + kCP, rowY, kCtl, C.textFaint, t2s);
  }
  const ImVec2 q0(d1.x + kGap, dy), q1(o.x + W, dy + kDockH);
  card(q0, q1);
  cap(dl, q0.x + kCP, q0.y + kCP, kCtl, "Output");
  if (fx) {
    const float cw = (kOutW - 2 * kCP) * 0.5f;
    hostKnob(e, PhMix, q0.x + kCP + cw * 0.5f, rowY, 44, "Mix", cw);
    hostKnob(e, PhGain, q0.x + kCP + cw * 1.5f, rowY, 44, "Output", cw);
  } else {
    hostKnob(e, PhGain, q0.x + kOutW * 0.5f, rowY, 44, "Output", kOutW - 2 * kCP);
  }
  float y = dy + kDockH + kGap;
  if (fx) {  // the effect's extra outputs: Out 2 to Out 5 to mixer tracks
    cap(dl, o.x + kCP, y, kCtl, "Track outs", bareInk(true));
    const float x = o.x + kCP + capW("Track outs") + 10;
    trackOuts(e, x, y, std::min(170.0f, (o.x + W - kCP - x - 3 * 8) / 4));
    y += kCtl + 8;
  }
  statusLine(e, v, rt, o.x + kCP, y, o.x + W - kCP);
  ImGui::SetCursorScreenPos(ImVec2(o.x, y + 24));
  ImGui::Dummy(ImVec2(W, 1));
  v.devEditorA = o, v.devEditorB = ImVec2(o.x + W, y + 24);
}

}  // namespace stage
