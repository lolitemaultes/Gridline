// Gridline - "tracker" pack, K-467 (the user's pick, option B "entry rail and two pages"): the Tracker
// Sampler's plugin window in Studio, Smooth and Clips. Included by tracker_ui.cpp (it shares that
// file's helpers: the preview, the sample edits and their boxes, the drop target, the peaks).
//   * the page band: the instrument's name, the Strict .xm chip, the Sample and Instrument pages;
//   * the left rail: all 16 entries (marks L P B 8 !, the source mark, the picked one) and the picked
//     entry's card (name, Load, From URL, order, duplicate, remove, Save range as WAV);
//   * the right column: OUTPUT (the seven parameters), MIDI OUT, PRESET;
//   * the Sample page: the waveform (play, zoom, the readouts and loop steppers), SOUND, LOOP AND
//     FORMAT, and every tool as a button in three rows;
//   * the Instrument page: both envelopes at full width with their steppers, the 96-key map, FADE
//     AND VIBRATO with the release and vibrato curves drawn.
// Every edit is one of the session's ops (tracker_session.h): setPluginState, one undo step per
// gesture, shared in a collaboration session. The seven parameters use the knob helpers (their
// menus, automation, undo). Values that are not parameters get a right-click menu of their own
// (reset, type a value). Page, picked entry, view and range are view state, never saved.
namespace rail {

using dusk::Canvas;
namespace lg = dusk::lg;

constexpr float kDW = 1220.0f;                       // design width (PluginInfo::editorWidth)
constexpr float kM = 14.0f, kG = 10.0f, kP = 12.0f;  // outer margin, gutter, card padding
constexpr float kR = 26.0f, kT = 34.0f, kGap = 8.0f; // control row, card title row, gap between controls
constexpr float kRailW = 210.0f, kRightW = 226.0f;
constexpr float kMidX = kM + kRailW + kG;
constexpr float kRightX = kDW - kM - kRightW;
constexpr float kMidW = kRightX - kG - kMidX;
constexpr float kTop = kM + kR + kG;  // the cards start under the page band
constexpr float kRowH = 24.0f;        // one entry row of the rail
constexpr float kCapH = 16.0f;        // a caption over a row of controls
constexpr float kDH = 682.0f;         // design height
constexpr float kBottom = kDH - kM;

// ---- view state per editor (never saved) ----
struct Rail {
  int page = 0;               // 0 the Sample page, 1 the Instrument page
  int source = -1;            // the entry marked as the source (its number clicked)
  int envSel[2] = {0, 0};     // the selected point of each envelope
  int envFocus = 0;           // the envelope the keys edit (Tab)
  float envZoom[2] = {1, 1};  // the tick axis' zoom (the wheel over a graph)
  int loopGrab = 0;           // the whole loop's drag: the pointer's frame minus the loop start at the press
  bool rightPress = false, pencil = false;
  ImVec2 rightAt;
  std::vector<std::pair<int32_t, float>> stroke;  // the pencil's stroke (file frame, value)
  int menuEntry = -1;         // the entry a right-click menu is for
  int askRemove = -1;         // the entry Remove asks about
  int askReplace = -1;        // the used entry To entry asks to replace
  bool openEntryMenu = false, openToEntry = false;  // (opened where they are drawn: the same ID scope)
  char sname[96] = {};
  std::string snameData;
  int snameSlot = -1;
  int keyAud = -1;            // the key an Alt+click plays (the sample at its root)
};
std::map<uint64_t, Rail> gRail;

// ---- K-467 dev: what the editor offers (INVENTORY.md rows), and its last frame ----
std::bitset<128> gReach;
struct DevFrame {
  int frame = -100;
  uint64_t key = 0;
  ImVec2 well0, well1;
};
DevFrame gDev;
void reach(std::initializer_list<int> l) {
  for (int n : l)
    if (n > 0 && n < 128) gReach.set(static_cast<size_t>(n));
}

std::string hex2(int v) {
  char b[8];
  std::snprintf(b, sizeof b, "%02X", v & 0xFF);
  return b;
}
std::string grouped(long long v) {  // 22 050
  std::string s = std::to_string(v < 0 ? -v : v), out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (i > 0 && (s.size() - i) % 3 == 0) out += ' ';
    out += s[i];
  }
  return (v < 0 ? "-" : "") + out;
}

// The entry picked in the rail: an empty one picked stays itself (the next load goes there).
int entryOf(Memory& m, const Edit& e) {
  if (m.wantSlot >= 0 && m.wantSlot < trk::kMaxSamples) {
    if (!hasSample(e, m.wantSlot)) return m.wantSlot;
    m.sel = m.wantSlot;
    m.wantSlot = -1;
  }
  return std::clamp(m.sel, 0, trk::kMaxSamples - 1);
}
void pickEntry(Memory& m, const Edit& e, int k) {
  if (hasSample(e, k)) m.sel = k, m.wantSlot = -1;
  else m.wantSlot = k;
}

// ---- drawing helpers on the canvas (design px) ----
void dl_polyline(ImDrawList* dl, const ImVec2* pts, int n, ImU32 col) { dl->AddPolyline(pts, n, col, ImDrawFlags_None, 1.5f); }

ImU32 tint() { return pal().accent; }

void caption(const Canvas& cv, float x, float y, const char* s, const char* right = nullptr, float w = 0) {
  lg::text(cv, app().fontBold, lg::kFCap, x, y, cv.c.textDim, lg::upper(i18n::tr(s)).c_str());
  if (right && *right && w > 0) lg::textRight(cv, app().fontMono, lg::kFCap, x + w, y, cv.c.textFaint, right);
}

// A push button that is not a parameter; `enabled` false: drawn faint, takes no click.
bool rbutton(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool enabled = true, const char* hint = nullptr,
            bool on = false, float pt = lg::kFBody) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::PushID(id);
  const bool clicked = ImGui::InvisibleButton(label, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y))) && enabled;
  const bool hov = ImGui::IsItemHovered();
  ImGui::PopID();
  lg::face(cv, p0, p1, on, hov && enabled, 0);
  lg::faceLabel(cv, p0, p1, on, hov && enabled, 0, i18n::tr(label), pt);
  if (!enabled) cv.dl->AddRectFilled(p0, p1, withAlpha(cv.c.cardBot, 150), cv.d(4.0f));
  if (hov && hint) app().setHint(i18n::tr(hint));
  lg::geo("btn", label, x, y, w, h);
  return clicked;
}

// An icon button (zoom, order, duplicate, remove).
// K-475 A8c: a control's spoken name from its hint: the hint's first clause, translated ("Zoom out (Alt+Z)" -> "Zoom out").
std::string a11yHintName(const char* hint) {
  std::string n = hint ? i18n::tr(hint) : "";
  for (const char* cut : {" (", ": ", ". "})
    if (const size_t at = n.find(cut); at != std::string::npos && at > 0) n.resize(at);
  return n;
}

// K-475 A8c: describes the item just drawn for screen readers (when the tree is collected).
void a11yName(a11y::Role role, const std::string& name, uint16_t states = 0, const std::string& value = {}) {
  if (!a11ytree::collecting()) return;
  a11ytree::node(role, name, value);
  if (states) a11ytree::states(states);
}

bool iconButton(const Canvas& cv, const char* id, float x, float y, float w, float h, ui::Icon icon, bool enabled, const char* hint) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y))) && enabled;
  if (a11ytree::collecting()) a11yName(a11y::Role::Button, a11yHintName(hint), enabled ? 0 : a11y::state::Disabled);
  const bool hov = ImGui::IsItemHovered();
  lg::face(cv, p0, p1, false, hov && enabled, 0);
  ui::drawIconBox(cv.dl, icon, ImVec2((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f), cv.d(14.0f), enabled ? (hov ? cv.c.textHi : cv.c.text) : cv.c.textFaint);
  if (hov && hint) app().setHint(i18n::tr(hint));
  lg::geo("btn", id, x, y, w, h);
  return clicked;
}

// An on / off switch that is not a parameter (a lit LED when on).
// `pairW` > 0: the pair's width (design px), so the name's box ends where the caller's column edge is.
bool ledToggle(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* label, bool on, const char* hint, bool enabled = true,
               float pairW = 0.0f) {
  {  // K-542 (user 2026-12-17): an [Off | On] pair beside the name, no LED dot (true: the caller flips the state)
    dusk::OnOffOpts o;
    o.dimmed = !enabled, o.fontPt = lg::kFBody, o.pairW = pairW;
    ImGui::BeginDisabled(!enabled);
    const int pick = dusk::onOffDraw(cv, id, x, y, w, h, label, on, o, [&](int side) {
      if (side < 0) gsf::live::autoItem(id);
      if (ImGui::IsItemHovered() && hint) app().setHint(i18n::tr(hint));
    });
    ImGui::EndDisabled();
    return pick >= 0 && enabled;
  }
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  ImGui::PushID(id);
  const bool clicked = ImGui::InvisibleButton(label, ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y))) && enabled;
  const bool hov = ImGui::IsItemHovered() && enabled;
  ImGui::PopID();
  lg::face(cv, p0, p1, on, hov, 0);
  const ImVec2 lc(p0.x + cv.d(12.0f), (p0.y + p1.y) * 0.5f);
  if (on) {
    if (cv.c.dark) cv.dl->AddCircleFilled(lc, cv.d(6.0f), theme::withAlpha(cv.c.led, 0.25f), 14);
    cv.dl->AddCircleFilled(lc, cv.d(3.2f), cv.c.led, 14);
  } else {
    cv.dl->AddCircleFilled(lc, cv.d(3.2f), cv.c.fieldBg, 14);
    cv.dl->AddCircle(lc, cv.d(3.2f), cv.c.textFaint, 14, 1.0f);
  }
  ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(lg::kFBody));
  const float ty = theme::textTop(ImGui::GetFont(), cv.font(lg::kFBody), p0.y, p1.y - p0.y);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(20.0f), p0.y), ImVec2(p1.x - cv.d(4.0f), p1.y), true);
  cv.dl->AddText(ImVec2(p0.x + cv.d(22.0f), ty), on ? cv.c.textHi : hov ? cv.c.text : cv.c.textDim, i18n::tr(label));
  cv.dl->PopClipRect();
  ImGui::PopFont();
  if (!enabled) cv.dl->AddRectFilled(p0, p1, withAlpha(cv.c.cardBot, 150), cv.d(4.0f));
  if (hov && hint) app().setHint(i18n::tr(hint));
  lg::geo("btn", label, x, y, w, h);
  return clicked;
}

// A row of equal choices that is not a parameter: the index clicked, -1 none.
int choiceRow(const Canvas& cv, const char* id, float x, float y, float w, float h, const char* const* labels, int n, int cur,
              const char* const* hints = nullptr, bool enabled = true) {
  int chosen = -1;
  ImGui::PushID(id);
  const float cw = (w - kGap * static_cast<float>(n - 1)) / static_cast<float>(n);
  for (int i = 0; i < n; ++i) {
    const float sx = x + (cw + kGap) * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw, y + h);
    ImGui::SetCursorScreenPos(p0);
    ImGui::PushID(i);
    if (ImGui::InvisibleButton(labels[i], ImVec2(std::max(1.0f, p1.x - p0.x), std::max(1.0f, p1.y - p0.y))) && enabled && i != cur) chosen = i;
    const bool hov = ImGui::IsItemHovered() && enabled;
    ImGui::PopID();
    lg::face(cv, p0, p1, i == cur, hov, 0);
    lg::faceLabel(cv, p0, p1, i == cur, hov, 0, i18n::tr(labels[i]));
    if (!enabled) cv.dl->AddRectFilled(p0, p1, withAlpha(cv.c.cardBot, 150), cv.d(4.0f));
    if (hov && hints && hints[i]) app().setHint(i18n::tr(hints[i]));
    lg::geo("btn", labels[i], sx, y, cw, h);
  }
  ImGui::PopID();
  return chosen;
}

// The right-click menu of a value that is not a parameter: its name, reset (when it has a default) and
// a typed value. `set` gets the new value (clamped).
long long gTyped = 0;
constexpr long kNoDefault = -0x7FFFFFFF;
void valueMenu(const char* id, ImVec2 r0, ImVec2 r1, const char* name, long cur, long lo, long hi, long def, const std::function<void(long)>& set) {
  ImGui::PushID(id);
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseHoveringRect(r0, r1)) {
    gTyped = cur;
    ImGui::OpenPopup("##vmenu");
  }
  if (ImGui::BeginPopup("##vmenu")) {
    dimCaption(name);
    if (def != kNoDefault) {
      char b[96];
      std::snprintf(b, sizeof b, i18n::tr("Reset to %ld"), def);
      if (ImGui::MenuItem(b, nullptr, false, cur != def)) set(def);
    }
    ImGui::Separator();
    char rg[96];
    std::snprintf(rg, sizeof rg, i18n::tr("Type a value (%ld to %ld), then Enter"), lo, hi);
    dimCaption(rg);
    ImGui::SetNextItemWidth(160);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    if (ImGui::InputScalar("##typed", ImGuiDataType_S64, &gTyped, nullptr, nullptr, "%lld", ImGuiInputTextFlags_EnterReturnsTrue)) {
      set(static_cast<long>(gl::clampSafe<long long>(gTyped, lo, hi)));
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

// A knob over a value of the instrument text: drag (Shift: fine), wheel steps one, double-click resets,
// right-click opens its value menu. True when `v` changed (a whole number).
bool valueKnob(const Canvas& cv, const char* id, float cx, float y, float diam, float cellW, const char* label, const std::string& text, double& v, double lo,
               double hi, double def, const char* hint, bool enabled = true) {
  static ImGuiID active = 0;
  static double acc = 0;
  const double before = v;
  const float r = cv.d(diam * 0.5f);
  const ImVec2 c = cv.p(cx, y + diam * 0.5f);
  ImGui::SetCursorScreenPos(ImVec2(c.x - r, c.y - r));
  ImGui::PushID(id);
  ImGui::InvisibleButton(label, ImVec2(r * 2.0f, r * 2.0f));
  const ImGuiID iid = ImGui::GetItemID();
  const bool hov = ImGui::IsItemHovered() && enabled, act = ImGui::IsItemActive() && enabled;
  const ImGuiIO& io = ImGui::GetIO();
  if (enabled) {
    if (ImGui::IsItemActivated()) active = iid, acc = v;
    if (act && active == iid) {
      acc = gl::clampSafe(acc - io.MouseDelta.y * (hi - lo) / (io.KeyShift ? 900.0 : 180.0), lo, hi);
      v = std::round(acc);
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    }
    if (hov && io.MouseWheel != 0) {
      v = gl::clampSafe(v + (io.MouseWheel > 0 ? 1.0 : -1.0) * (io.KeyShift ? 10.0 : 1.0), lo, hi);
      ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    }
    if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) v = def;
  }
  ImGui::PopID();
  const double norm = std::clamp((v - lo) / std::max(1e-9, hi - lo), 0.0, 1.0);
  const bool bipolar = lo < 0 && hi > 0;
  constexpr float kPi = 3.14159265f;
  const float a0 = kPi * 0.75f, a1 = kPi * 2.25f, an = a0 + static_cast<float>(norm) * (a1 - a0);
  const float from = bipolar ? a0 + static_cast<float>((0 - lo) / (hi - lo)) * (a1 - a0) : a0;
  const float th = cv.d(diam >= 42.0f ? 3.2f : 2.6f), rr = r - th * 0.5f;
  const ImU32 vc = enabled ? cv.c.hot : cv.c.textFaint;
  cv.dl->PathArcTo(ImVec2(c.x, c.y + cv.d(0.7f)), rr, a0, a1, 40);
  cv.dl->PathStroke(cv.c.cardSheen, 0, th);
  cv.dl->PathArcTo(c, rr, a0, a1, 40);
  cv.dl->PathStroke(cv.c.knobRail, 0, th);
  if (std::fabs(an - from) > 0.015f) {
    cv.dl->PathArcTo(c, rr, std::min(from, an), std::max(from, an), 40);
    cv.dl->PathStroke(vc, 0, th * 0.92f);
  } else if (bipolar) {
    cv.dl->AddCircleFilled(ImVec2(c.x + std::cos(an) * rr, c.y + std::sin(an) * rr), th * 0.55f, vc, 12);
  }
  const float cr = r * 0.71f;
  cv.dl->AddCircleFilled(ImVec2(c.x, c.y + cv.d(1.5f)), cr + cv.d(0.5f), cv.c.knobShadow, 36);
  cv.dl->AddCircleFilled(c, cr, cv.c.knobCapBot, 36);
  cv.dl->AddCircleFilled(ImVec2(c.x, c.y - cr * 0.08f), cr * 0.92f, theme::mix(cv.c.knobCapBot, cv.c.knobCapTop, 0.65f), 36);
  cv.dl->PathArcTo(c, cr - cv.d(0.8f), kPi * 1.12f, kPi * 1.88f, 20);
  cv.dl->PathStroke(theme::withAlpha(theme::pal().paper, cv.c.dark ? 0.16f : 0.45f), 0, 1.0f);
  cv.dl->AddCircle(c, cr, (act || hov) ? vc : cv.c.fieldBorder, 36, 1.0f);
  cv.dl->AddLine(ImVec2(c.x + std::cos(an) * cr * 0.24f, c.y + std::sin(an) * cr * 0.24f), ImVec2(c.x + std::cos(an) * cr * 0.84f, c.y + std::sin(an) * cr * 0.84f),
                 act ? vc : (enabled ? cv.c.textHi : cv.c.textFaint), cv.d(2.0f));
  const float cw = cv.d(cellW), lx0 = c.x - cw * 0.5f;
  const ImVec2 lp = cv.p(cx - cellW * 0.5f, y + diam + 4.0f);
  cv.dl->PushClipRect(ImVec2(lx0 - 1.0f, lp.y - 1.0f), ImVec2(lx0 + cw + 1.0f, lp.y + cv.d(31.0f)), true);
  ImGui::PushFont(nullptr, cv.font(lg::kFLabel));
  const char* lbl = i18n::tr(label);
  const ImVec2 lsz = ui::TextSizeExact(lbl);
  cv.dl->AddText(ImVec2(std::round(lx0 + std::max(0.0f, (cw - lsz.x) * 0.5f)), lp.y), act ? vc : (enabled ? cv.c.textDim : cv.c.textFaint), lbl);
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(lg::kFValue));
  const ImVec2 vsz = ui::TextSizeExact(text.c_str());
  cv.dl->AddText(ImVec2(std::round(lx0 + std::max(0.0f, (cw - vsz.x) * 0.5f)), lp.y + cv.d(15.0f)), act ? cv.c.textHi : (enabled ? cv.c.text : cv.c.textFaint),
                 text.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  if (hov && hint) app().setHint(i18n::tr(hint));
  if (enabled)
    valueMenu(id, ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), i18n::tr(label), std::lround(v), std::lround(lo), std::lround(hi), std::lround(def),
              [&v](long x) { v = static_cast<double>(x); });
  lg::geo("knob", label, cx - diam * 0.5f, y, diam, diam);
  return v != before;
}

// A stepper: - value +, the value centred in the monospaced face; the wheel over it steps too. Returns
// -1 / +1 for a step asked for (Shift held: the caller's bigger step), 0 none.
int stepper(const Canvas& cv, const char* id, float x, float y, float w, float h, const std::string& text, bool canDown, bool canUp, const char* hint,
            bool enabled = true, bool lit = false, ParamId pid = {}) {  // pid (paramStepper): its - and + are named params/x/down, params/x/up
  int step = 0;
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float bw = cv.d(22.0f);
  ImGui::PushID(id);
  const float r = cv.d(4.0f);
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, r);
  gl::audit::track(p0, p1);  // K-544: -, the value and + are one box (crowd::joined)
  ImGui::SetCursorScreenPos(p0);
  if (ImGui::InvisibleButton("-", ImVec2(bw, p1.y - p0.y)) && enabled && canDown) step = -1;
  if (pid.owner != kNoId) pui::nameParamChild(pid, "down"); else gsf::live::autoItem(id, {}, "#part:down");  // K-482 H1: the - button
  const bool hd = ImGui::IsItemHovered() && enabled && canDown;
  ImGui::SetCursorScreenPos(ImVec2(p1.x - bw, p0.y));
  if (ImGui::InvisibleButton("+", ImVec2(bw, p1.y - p0.y)) && enabled && canUp) step = 1;
  if (pid.owner != kNoId) pui::nameParamChild(pid, "up"); else gsf::live::autoItem(id, {}, "#part:up");  // K-482 H1: the + button
  const bool hu = ImGui::IsItemHovered() && enabled && canUp;
  ImGui::SetCursorScreenPos(ImVec2(p0.x + bw, p0.y));
  ImGui::InvisibleButton("##mid", ImVec2(std::max(1.0f, p1.x - p0.x - 2 * bw), p1.y - p0.y));
  gsf::live::autoItem(id);  // GSF: the stepper's value by its id (tslstart -> loopStart, tslen -> loopLength; paramStepper names it by its parameter)
  if (a11ytree::collecting() && pid.owner == kNoId)  // K-475 A8c: a value with no parameter: its hint names it, its text is the value
    a11yName(a11y::Role::Slider, a11yHintName(hint), enabled ? 0 : a11y::state::Disabled, text);
  const bool hm = ImGui::IsItemHovered() && enabled;
  if (hm && ImGui::GetIO().MouseWheel != 0) {
    const int d = ImGui::GetIO().MouseWheel > 0 ? 1 : -1;
    if ((d > 0 && canUp) || (d < 0 && canDown)) step = d;
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
  }
  ImGui::PopID();
  if (hd) cv.dl->AddRectFilled(p0, ImVec2(p0.x + bw, p1.y), theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.5f), r, ImDrawFlags_RoundCornersLeft);
  if (hu) cv.dl->AddRectFilled(ImVec2(p1.x - bw, p0.y), p1, theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.5f), r, ImDrawFlags_RoundCornersRight);
  cv.dl->AddRect(p0, p1, lit ? cv.c.onBorder : (hd || hu || hm) ? cv.c.onBorder : cv.c.fieldBorder, r, 0, 1.0f);
  cv.dl->AddLine(ImVec2(p0.x + bw, p0.y + cv.d(5)), ImVec2(p0.x + bw, p1.y - cv.d(5)), cv.c.fieldBorder);
  cv.dl->AddLine(ImVec2(p1.x - bw, p0.y + cv.d(5)), ImVec2(p1.x - bw, p1.y - cv.d(5)), cv.c.fieldBorder);
  const ImU32 gl = enabled ? cv.c.text : cv.c.textFaint;
  const float my = (p0.y + p1.y) * 0.5f, gs = cv.d(4.0f);
  cv.dl->AddLine(ImVec2(p0.x + bw * 0.5f - gs, my), ImVec2(p0.x + bw * 0.5f + gs, my), canDown ? gl : cv.c.textFaint, cv.d(1.4f));
  cv.dl->AddLine(ImVec2(p1.x - bw * 0.5f - gs, my), ImVec2(p1.x - bw * 0.5f + gs, my), canUp ? gl : cv.c.textFaint, cv.d(1.4f));
  cv.dl->AddLine(ImVec2(p1.x - bw * 0.5f, my - gs), ImVec2(p1.x - bw * 0.5f, my + gs), canUp ? gl : cv.c.textFaint, cv.d(1.4f));
  ImGui::PushFont(app().fontMono, cv.font(lg::kFValue));
  theme::centreText(cv.dl, ImGui::GetFont(), cv.font(lg::kFValue), ImVec2(p0.x + bw, p0.y), ImVec2(p1.x - bw, p1.y), enabled ? cv.c.textHi : cv.c.textFaint,
                    text.c_str());
  ImGui::PopFont();
  if ((hd || hu || hm) && hint) app().setHint(i18n::tr(hint));
  lg::geo("btn", id, x, y, w, h);
  return step;
}

// A read-only field: the label at the left, the value at the right (mono).
void readField(const Canvas& cv, float x, float y, float w, float h, const char* label, const std::string& value) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, cv.d(4.0f));
  cv.dl->AddRect(p0, p1, cv.c.fieldBorder, cv.d(4.0f), 0, 1.0f);
  cv.dl->PushClipRect(p0, p1, true);
  ImGui::PushFont(nullptr, cv.font(lg::kFBody));
  cv.dl->AddText(ImVec2(p0.x + cv.d(9.0f), theme::textTop(ImGui::GetFont(), cv.font(lg::kFBody), p0.y, p1.y - p0.y)), cv.c.textDim, i18n::tr(label));
  ImGui::PopFont();
  ImGui::PushFont(app().fontMono, cv.font(lg::kFValue));
  const float vw = ui::TextSizeExact(value.c_str()).x;
  cv.dl->AddText(ImVec2(p1.x - cv.d(9.0f) - vw, theme::textTop(ImGui::GetFont(), cv.font(lg::kFValue), p0.y, p1.y - p0.y)), cv.c.textHi, value.c_str());
  ImGui::PopFont();
  cv.dl->PopClipRect();
  lg::geo("field", label, x, y, w, h);
}

// A text field drawn as the kit's field; true when an edit was committed (Enter or leaving it).
bool textField(const Canvas& cv, const char* id, float x, float y, float w, float h, char* buf, size_t size, const char* hintText, bool enabled = true) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  // a field with nothing to name keeps the greyed look of a disabled one (its face and border toward the card), while
  // its hint stays at full strength (see below)
  const ImU32 face = enabled ? cv.c.fieldBg : theme::mix(cv.c.fieldBg, cv.c.cardBot, 0.45f);
  ImGui::PushStyleColor(ImGuiCol_FrameBg, face);
  ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, enabled ? theme::mix(cv.c.fieldBg, cv.c.raisedTop, 0.25f) : face);
  ImGui::PushStyleColor(ImGuiCol_FrameBgActive, face);
  ImGui::PushStyleColor(ImGuiCol_Border, enabled ? cv.c.fieldBorder : theme::mix(cv.c.fieldBorder, cv.c.cardBot, 0.45f));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, cv.d(4.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
  ImGui::PushFont(nullptr, cv.font(lg::kFBody));
  const float fh = ImGui::GetFontSize();
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(cv.d(9.0f), std::max(0.0f, (p1.y - p0.y - fh) * 0.5f)));
  ImGui::SetNextItemWidth(p1.x - p0.x);
  // k457: a field with nothing to name is read-only, not disabled: its hint ("(empty entry)") says why and reads at
  // textFaint's AA (ImGui draws a disabled field's hint at 60 %, 2.7:1 in Light)
  ImGui::InputTextWithHint(id, i18n::tr(hintText), buf, size, enabled ? ImGuiInputTextFlags_None : ImGuiInputTextFlags_ReadOnly);
  const bool done = ImGui::IsItemDeactivatedAfterEdit();
  ImGui::PopStyleVar();
  ImGui::PopFont();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(4);
  lg::geo("field", id, x, y, w, h);
  return done && enabled;
}

// ---- the preview of a part of the sample (Wave, Range, View: the Tracker's plays) ----
void startPart(App& a, const PluginTarget& t, const InstrumentAux& inst, const Edit& e, int k, int32_t from, int32_t to, int note) {
  stopPreview(a);
  if (!t.isChannel() || k < 0 || k >= trk::kMaxSamples || !inst.data[static_cast<size_t>(k)]) return;
  const int32_t c0 = std::max(0, e.cuts.start[static_cast<size_t>(k)]);
  const int32_t len = inst.text.def.samples[static_cast<size_t>(k)].length;
  const int32_t f = gl::clampSafe(from - c0, 0, std::max(0, len - 1));
  const int32_t tt = to > 0 ? gl::clampSafe(to - c0, 0, len) : 0;
  if (to > 0 && tt <= f) return;
  const int pitch = std::clamp(note + trk::kPitchOffset, 0, 127);
  gPreview.serial = requestAudition(&inst, k, pitch, f, tt);
  gPreview.channel = t.owner;
  gPreview.pitch = pitch;
  gPreview.slot = k;
  gPreview.key = t.key();
  gPreview.started = ImGui::GetTime();
  ensureSweep(a);
  gHeld.hold(NoteGuard::kPreview, t.key(), t.owner, pitch, gPreview.serial, frameNow());
  a.engine.ownNoteOn(t.owner, pitch, 100.0f / 127.0f, AudioEngine::OwnPlay::EditorPreview);
}

// The nearest zero crossing to frame f (within 512 frames), else f.
int32_t zeroCrossing(const SamplePtr& sp, int32_t f) {
  if (!sp) return f;
  const auto n = static_cast<int32_t>(std::min<size_t>(sp->frames(), 0x3FFFFFFF));
  auto val = [&](int32_t i) { return sp->mono() ? sp->left[static_cast<size_t>(i)] : 0.5f * (sp->left[static_cast<size_t>(i)] + sp->right[static_cast<size_t>(i)]); };
  for (int32_t d = 0; d < 512; ++d)
    for (int s : {-1, 1}) {
      const int32_t i = f + s * d;
      if (i > 0 && i < n && (val(i - 1) <= 0.0f) != (val(i) <= 0.0f)) return i;
    }
  return f;
}

// ---- the page band ----
const char* const kRailPages[2] = {"Sample", "Instrument"};
const char* const kRailPageHints[2] = {"The selected entry's waveform, its sound, loop and format, and every sample tool",
                                      "Both envelopes, the key map, the fadeout and the auto vibrato"};

void pageBand(App& a, const PluginTarget& t, const Canvas& cv, Ed& ed, Rail& rl, Edit& e) {
  // The instrument's name (99).
  if (!ed.insNameSet || (!ImGui::IsAnyItemActive() && ed.insNameData != e.text.name)) {
    ed.insNameData = e.text.name;
    std::snprintf(ed.insName, sizeof ed.insName, "%s", ed.insNameData.c_str());
    ed.insNameSet = true;
  }
  if (textField(cv, "##tsinsname", kM, kM, kRailW, kR, ed.insName, sizeof ed.insName, "Instrument name")) {
    ed.insNameData = ed.insName;
    opRenameInstrument(a, t, ed.insName, &e);
  }
  if (ImGui::IsItemHovered()) a.setHint(i18n::tr("The instrument's name (a module keeps it)"));
  reach({99});
  // Page tabs at the right; the Strict .xm chip before them. B2: under the plugin header the pages are its page tabs
  // (railHeader, tracker_ui.cpp) and the chip moves to the band's right end.
  const bool hdr = pui::headerDrawn(t);
  const float tabW = 120.0f, tabsX = hdr ? kDW - kM + kGap : kDW - kM - 2 * tabW - kGap;
  if (!hdr) {
    const char* labels[] = {i18n::tr(kRailPages[0]), i18n::tr(kRailPages[1])};
    int page = rl.page;
    if (dusk::pageTabs(cv, "##tspages", labels, 2, &page, tint(), tabsX, kM, false, 2 * tabW + kGap, kRailPageHints)) rl.page = page;
    pui::devPointsSet("tsam.pages", pui::DevPoints{cv.p(tabsX, kM).x, cv.p(tabsX, kM).y, cv.p(tabsX + 2 * tabW + kGap, kM + kR).x,
                                                   cv.p(tabsX, kM + kR).y, 1.0, {{0.25, 0.5, 0}, {0.75, 0.5, 0}}, -1, -1, 0, {}});
  } else if (const pui::HeaderLayout* hl = pui::headerLayout(t)) {
    for (const auto& it : hl->items)  // (the header's tabs, for the dev checks)
      if (it.first == "tabs")
        pui::devPointsSet("tsam.pages", pui::DevPoints{it.second.x, it.second.y, it.second.z, it.second.w, 1.0, {{0.25, 0.5, 0}, {0.75, 0.5, 0}}, -1, -1, 0, {}});
  }
  reach({10, 24});
  // A short line beside the name: what this window is.
  {
    char b[160];
    std::snprintf(b, sizeof b, "%s", i18n::tr("16 entries, a Sample page and an Instrument page"));
    lg::text(cv, nullptr, lg::kFBody, kMidX, kM + 6.0f, cv.c.textFaint, b);
  }
  if (a.doc.song().strictXm) {
    const char* chip = i18n::tr("Strict .xm");
    const float cw = lg::textW(cv, app().fontBold, lg::kFBody, chip) + 28.0f, cx = tabsX - kGap - cw;
    const ImVec2 p0 = cv.p(cx, kM), p1 = cv.p(cx + cw, kM + kR);
    gl::ui::face::plate(cv.dl, p0, p1, cv.d(3.0f));  // K-536: read-only, no lit rim
    ImGui::PushFont(app().fontBold, cv.font(lg::kFBody));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(lg::kFBody), p0, p1, gl::dusk::plateInk(cv, cv.c.hot), chip);
    ImGui::PopFont();
    if (ImGui::IsMouseHoveringRect(p0, p1))
      a.setHint(i18n::tr("Strict .xm is on: the labels say what a module keeps; nothing in the editor is lost"));
  }
}

// ---- the rail: the 16 entries and the picked entry's card ----
void loadInto(App& a, ObjectId ch, int k) {
  menus::fileDialog(a, i18n::tr("Load a sample into the entry"), false, {".wav", ".wave", ".flac", ".mp3", ".ogg", ".wv", ".aif", ".aiff", ".aifc"}, "",
                    [&a, ch, k](const std::string& p) {
                      if (headerLoadSampleInto(a, ch, p, k) < 0) a.notify(i18n::tr("The file has no audio to load"));
                    });
}
void urlInto(App& a, ObjectId ch, int k) {
  urlimportui::openFor(a, urlimportui::Target{i18n::tr("Tracker Sampler"), [ch, k](App& app2, const std::string& p, const std::string&) {
                                                if (headerLoadSampleInto(app2, ch, p, k) < 0) app2.notify(i18n::tr("The file has no audio to load"));
                                              },
                                              false});
}

// Audio dropped on entry k: the first file into it, the rest into free entries (one undo step each).
void rowDrop(App& a, const PluginTarget& t, Ed& ed, int k, ImVec2 p0, ImVec2 p1, int sound) {
  const ImGuiPayload* pl = ImGui::GetDragDropPayload();
  if (!pl) return;
  const std::vector<std::string> files = droppedAudio(a, pl);
  if (files.empty()) return;
  ImGui::PushID(k);
  if (ImGui::BeginDragDropTargetCustom(ImRect(p0, p1), ImGui::GetID("##rowdrop"))) {
    if (const ImGuiPayload* x = ImGui::AcceptDragDropPayload(pl->DataType, ImGuiDragDropFlags_AcceptNoDrawDefaultRect | ImGuiDragDropFlags_AcceptBeforeDelivery)) {
      if (x->Delivery) {
        xdragui::markConsumed();
        headerLoadSampleInto(a, t.owner, files[0], k);
        if (files.size() > 1) addFiles(a, t, std::vector<std::string>(files.begin() + 1, files.end()), sound);
        ed.m->sel = k, ed.m->wantSlot = -1;
      } else {
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        fg->AddRectFilled(p0, p1, withAlpha(pal().accent, 40), 4);
        fg->AddRect(p0, p1, pal().accent, 4, 0, 2.0f);
        char tip[200];
        std::snprintf(tip, sizeof tip, i18n::tr("Load into entry %s"), hex2(k + 1).c_str());
        ImGui::SetTooltip("%s", tip);
      }
    }
    ImGui::EndDragDropTarget();
  }
  ImGui::PopID();
}

void entryMenu(App& a, const PluginTarget& t, Ed& ed, Rail& rl, Edit& e, int sound) {
  (void)sound;
  if (rl.openEntryMenu) ImGui::OpenPopup("##tsentry"), rl.openEntryMenu = false;
  if (!ImGui::BeginPopup("##tsentry")) return;
  const int k = std::clamp(rl.menuEntry, 0, trk::kMaxSamples - 1);
  const bool used = hasSample(e, k);
  const ObjectId ch = t.owner;
  {
    std::string title = std::string(i18n::tr("Entry")) + " " + hex2(k + 1) + (used ? "  " + editName(e, k) : std::string("  ") + i18n::tr("(empty)"));
    dimCaption(title.c_str());
  }
  reach({21, 22, 23, 24, 25, 13, 16, 17, 19, 11});
  if (ImGui::MenuItem(i18n::tr("Edit on the Sample page"), nullptr, false, used)) pickEntry(*ed.m, e, k), rl.page = 0;
  if (ImGui::MenuItem(i18n::tr("Load into the entry..."))) loadInto(a, ch, k);
  if (ImGui::MenuItem(i18n::tr("From URL into the entry..."))) urlInto(a, ch, k);
  if (ImGui::MenuItem(i18n::tr("Add a file to the next free entry..."), nullptr, false, firstFreeEntry(e) >= 0)) addFileDialog(a, t, sound);
  if (ImGui::MenuItem(i18n::tr("Rename..."), nullptr, false, used)) {
    menus::openPrompt(i18n::tr("Rename the sample"), editName(e, k), [&a, t, k](const std::string& n) { opRenameSample(a, t, k, n); });
  }
  ImGui::Separator();
  if (ImGui::BeginMenu(i18n::tr("Copy to entry"), used)) {
    for (int j = 0; j < trk::kMaxSamples; ++j) {
      if (j == k) continue;
      const std::string lb = std::string(i18n::tr("Entry")) + " " + hex2(j + 1) + (hasSample(e, j) ? "  " + editName(e, j) : std::string());
      ImGui::PushID(j);
      if (ImGui::MenuItem(lb.c_str())) headerEntryOp(a, ch, EntryOp::CopyTo, k, j);
      ImGui::PopID();
    }
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(i18n::tr("Exchange with entry"))) {
    for (int j = 0; j < trk::kMaxSamples; ++j) {
      if (j == k) continue;
      const std::string lb = std::string(i18n::tr("Entry")) + " " + hex2(j + 1) + (hasSample(e, j) ? "  " + editName(e, j) : std::string());
      ImGui::PushID(j);
      if (ImGui::MenuItem(lb.c_str(), nullptr, false, used || hasSample(e, j))) headerEntryOp(a, ch, EntryOp::Exchange, k, j);
      ImGui::PopID();
    }
    ImGui::EndMenu();
  }
  const bool src = rl.source >= 0 && rl.source != k;
  {
    const std::string lb = src ? std::string(i18n::tr("Exchange with the source entry")) + " (" + hex2(rl.source + 1) + ")"
                               : std::string(i18n::tr("Exchange with the source entry (click a number to mark one)"));
    if (ImGui::MenuItem(lb.c_str(), nullptr, false, src && (used || hasSample(e, rl.source)))) headerEntryOp(a, ch, EntryOp::Exchange, k, rl.source);
  }
  // Copy a sample from another Tracker Sampler of the song into this entry (the header's Copy sample).
  {
    bool any = false;
    for (const Channel& c : a.doc.song().channels) any = any || (c.id != ch && c.plugin.type == trk::kInstrumentType);
    if (ImGui::BeginMenu(i18n::tr("Copy from another instrument"), any)) {
      for (const Channel& c : a.doc.song().channels) {
        if (c.id == ch || c.plugin.type != trk::kInstrumentType) continue;
        ImGui::PushID(static_cast<int>(c.id));
        if (ImGui::BeginMenu(c.name.c_str())) {
          const Edit other = readEdit(c.plugin.data, soundOf(c.plugin));
          for (int j = 0; j < trk::kMaxSamples; ++j) {
            if (!hasSample(other, j)) continue;
            const std::string lb = std::string(i18n::tr("Entry")) + " " + hex2(j + 1) + "  " + editName(other, j);
            ImGui::PushID(j);
            if (ImGui::MenuItem(lb.c_str())) {
              const ObjectId from = c.id;
              pickEntry(*ed.m, e, k);
              if (!used) ed.m->sel = k;  // (the copy lands in the picked entry)
              headerCopySample(a, ch, from, j);
            }
            ImGui::PopID();
          }
          ImGui::EndMenu();
        }
        ImGui::PopID();
      }
      ImGui::EndMenu();
    }
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Every key plays this entry"), nullptr, false, used)) headerEntryOp(a, ch, EntryOp::MapAllKeys, k);
  if (ImGui::MenuItem(i18n::tr("Duplicate to the next free entry"), nullptr, false, used && firstFreeEntry(e) >= 0)) headerEntryOp(a, ch, EntryOp::Duplicate, k);
  if (ImGui::MenuItem(rl.source == k ? i18n::tr("Unmark as the source") : i18n::tr("Mark as the source entry"))) rl.source = rl.source == k ? -1 : k;
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Clear the entry..."), nullptr, false, used)) rl.askRemove = k;
  ImGui::EndPopup();
}

void railCards(App& a, const PluginTarget& t, const Canvas& cv, Ed& ed, Rail& rl, Edit& e, const InstrumentAux& inst, int sound, int entry) {
  const int n = sampleCount(e);
  const float entriesH = kT + kRowH * trk::kMaxSamples + kP - 4.0f;
  char note[32];
  std::snprintf(note, sizeof note, "%d of %d", n, trk::kMaxSamples);
  lg::card(cv, "entries", kM, kTop, kRailW, entriesH, "ENTRIES", 0, note);
  reach({8, 26});
  const float rx = kM + 6.0f, rw = kRailW - 12.0f, ry = kTop + kT - 4.0f;
  const bool builtinOnly = inst.builtin > 0 && n == 0;
  ImGui::PushID("##rail");
  for (int k = 0; k < trk::kMaxSamples; ++k) {
    const float y = ry + kRowH * static_cast<float>(k);
    const ImVec2 p0 = cv.p(rx, y), p1 = cv.p(rx + rw, y + kRowH - 2.0f);
    const bool used = hasSample(e, k);
    const bool builtinRow = builtinOnly && k == 0;
    ImGui::PushID(k);
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##row", ImVec2(p1.x - p0.x, p1.y - p0.y), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    gsf::live::item(("samples/sample[#sample:" + std::to_string(k + 1) + "]").c_str());
    const ImGuiID rowItem = ImGui::GetItemID();  // K-475 A8c: named below, once its sample's name is known
    const bool hov = ImGui::IsItemHovered();
    const bool onNumber = ImGui::GetIO().MousePos.x < cv.p(rx + 26.0f, 0).x;
    const bool playingRow = gPreview.serial && gPreview.key == t.key() && gPreview.slot == k;
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
      if (onNumber && !builtinRow) {
        rl.source = rl.source == k ? -1 : k;  // (11) the source of an exchange
      } else if (builtinRow) {
        if (playingRow) stopPreview(a);
        else startPreview(a, t, e, inst, 0);  // (74)
      } else {
        pickEntry(*ed.m, e, k);
        if (used) {  // (9) select and hear; click the one playing: stop
          if (playingRow) stopPreview(a);
          else startPreview(a, t, e, inst, k);
        }
      }
    }
    if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !onNumber) rl.page = 0;  // (10) the Sample page
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
      rl.menuEntry = k;
      rl.openEntryMenu = true;
    }
    rowDrop(a, t, ed, k, p0, p1, sound);
    // Face: the picked entry lit; a hovered one a shade lighter.
    const bool sel = k == entry;
    if (sel) lg::face(cv, p0, p1, true, false, 0);
    else if (hov) cv.dl->AddRectFilled(p0, p1, withAlpha(pal().text, 14), cv.d(4.0f));
    ImGui::PushFont(app().fontMono, cv.font(lg::kFValue));
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(lg::kFValue), p0.y, p1.y - p0.y);
    cv.dl->AddText(ImVec2(cv.p(rx + 6.0f, 0).x, ty), (hov && onNumber) ? cv.c.hot : sel ? cv.c.text : cv.c.textFaint, hex2(k + 1).c_str());
    ImGui::PopFont();
    if (rl.source == k) cv.dl->AddCircleFilled(cv.p(rx + 30.0f, y + (kRowH - 2.0f) * 0.5f), cv.d(2.6f), cv.c.hot, 12);
    if (used || builtinRow) cv.dl->AddRectFilled(cv.p(rx + 35.0f, y + 6.0f), cv.p(rx + 38.0f, y + kRowH - 8.0f), slotColour(k), cv.d(1.0f));
    // Marks at the right.
    const trk::SampleDef& sd = e.text.def.samples[static_cast<size_t>(k)];
    std::string marks;
    const bool missing = used && (!inst.files[static_cast<size_t>(k)] || inst.files[static_cast<size_t>(k)]->frames() == 0);
    if (used) {
      if (sd.loop != trk::kLoopOff && sd.loopLength > 0) marks += sd.loop == trk::kLoopPingPong ? "P" : "L";
      if (sd.reverse) marks += "B";
      if (e.eightBit[static_cast<size_t>(k)]) marks += "8";
      if (missing) marks += "!";
    }
    float mx = rx + rw - 6.0f;
    for (size_t i = marks.size(); i-- > 0;) {
      const char m[2] = {marks[i], 0};
      const ImVec2 b0 = cv.p(mx - 13.0f, y + 5.0f), b1 = cv.p(mx, y + kRowH - 7.0f);
      const bool bad = m[0] == '!';
      cv.dl->AddRectFilled(b0, b1, bad ? withAlpha(pal().danger, 70) : cv.c.fieldBg, cv.d(2.5f));
      cv.dl->AddRect(b0, b1, bad ? pal().danger : cv.c.fieldBorder, cv.d(2.5f), 0, 1.0f);
      ImGui::PushFont(app().fontMonoBold, cv.font(9.5f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.5f), b0, b1, bad ? pal().danger : cv.c.text, m);
      ImGui::PopFont();
      mx -= 16.0f;
    }
    // The name.
    std::string nm;
    ImU32 col = cv.c.text;
    if (builtinRow) {
      char b[96];
      std::snprintf(b, sizeof b, i18n::tr("Built-in: %s"), soundName(inst.builtin));
      nm = b;
    } else if (used) {
      nm = e.text.sampleNames[static_cast<size_t>(k)];
      if (nm.empty()) nm = editName(e, k);
      if (missing) col = pal().danger;
    } else {
      nm = i18n::tr("empty");
      col = cv.c.textFaint;
    }
    if (a11ytree::collecting()) {  // K-475 A8c: an entry of the sample list, its sample as the value
      a11ytree::nodeFor(rowItem, a11y::Role::ListItem, std::string(i18n::tr("Entry")) + " " + hex2(k + 1), nm);
      if (sel) a11ytree::statesFor(rowItem, a11y::state::Selected);
    }
    ImGui::PushFont(sel ? app().fontBold : nullptr, cv.font(lg::kFBody));
    const float nx = cv.p(rx + 44.0f, 0).x;
    cv.dl->PushClipRect(ImVec2(nx, p0.y), ImVec2(std::max(nx, cv.p(mx - 2.0f, 0).x), p1.y), true);
    cv.dl->AddText(ImVec2(nx, theme::textTop(ImGui::GetFont(), cv.font(lg::kFBody), p0.y, p1.y - p0.y)), sel && !missing ? cv.c.textHi : col, nm.c_str());
    cv.dl->PopClipRect();
    ImGui::PopFont();
    if (playingRow) ui::drawIconBox(cv.dl, ui::Icon::Play, cv.p(rx + rw - 6.0f - 16.0f * static_cast<float>(marks.size()) - 8.0f, y + (kRowH - 2.0f) * 0.5f),
                                     cv.d(9.0f), cv.c.hot);
    if (hov) {
      if (onNumber) a.setHint(i18n::tr("Click the number: mark the entry as the source of an exchange (right-click: the entry's menu)"));
      else if (builtinRow) a.setHint(i18n::tr("Click to hear the built-in sound; click again to stop"));
      else if (used) a.setHint(i18n::tr("Click: pick the entry and hear it (again: stop). Double-click: the Sample page. Right-click: copy, exchange, keys, clear"));
      else a.setHint(i18n::tr("An empty entry: pick it, then Load... or drop an audio file on it. Right-click: its menu"));
    }
    ImGui::PopID();
  }
  ImGui::PopID();
  pui::devPointsSet("tsam.rail", pui::DevPoints{cv.p(rx, ry).x, cv.p(rx, ry).y, cv.p(rx + rw, ry).x, cv.p(rx, ry + kRowH * 16).y, 1.0, [] {
                                                 std::vector<std::array<double, 3>> v;
                                                 for (int k = 0; k < trk::kMaxSamples; ++k) v.push_back({0.6, 1.0 - (k + 0.5) / 16.0, 0});
                                                 return v;
                                               }(),
                                                 -1, -1, 0, {}});
  reach({9, 10, 11, 20, 74, 117});
  entryMenu(a, t, ed, rl, e, sound);

  // ENTRY nn: the picked entry's card.
  const float cy = kTop + entriesH + kG, ch = kBottom - cy;
  const std::string title = std::string(i18n::tr("ENTRY")) + " " + hex2(entry + 1);
  lg::card(cv, "entry", kM, cy, kRailW, ch, title.c_str());
  const float x = kM + kP, w = kRailW - 2 * kP;
  float y = cy + kT;
  const bool have = hasSample(e, entry);
  if (rl.snameSlot != entry || (!ImGui::IsAnyItemActive() && rl.snameData != e.text.sampleNames[static_cast<size_t>(entry)])) {
    rl.snameSlot = entry;
    rl.snameData = e.text.sampleNames[static_cast<size_t>(entry)];
    std::snprintf(rl.sname, sizeof rl.sname, "%s", rl.snameData.c_str());
  }
  if (textField(cv, "##tssname", x, y, w, kR, rl.sname, sizeof rl.sname, have ? "Sample name" : "(empty entry)", have)) {
    rl.snameData = rl.sname;
    opRenameSample(a, t, entry, rl.sname, &e);
  }
  y += kR + kGap;
  const float hw = (w - kGap) * 0.5f;
  if (rbutton(cv, "##tsload", x, y, hw, kR, "Load...", true, "An audio file into this entry (it replaces what the entry holds)")) loadInto(a, t.owner, entry);
  if (rbutton(cv, "##tsurl", x + hw + kGap, y, hw, kR, "From URL...", true, "Import from URL: a web link's audio into this entry")) urlInto(a, t.owner, entry);
  y += kR + kGap;
  const float iw = (w - 3 * kGap) / 4.0f;
  if (iconButton(cv, "##tsup", x, y, iw, kR, ui::Icon::Up, entry > 0, "Move the entry up (it trades places with the one above)") && entry > 0) {
    opSwapSamples(a, t, entry, entry - 1, &e);
    pickEntry(*ed.m, e, entry - 1);
  }
  if (iconButton(cv, "##tsdown", x + iw + kGap, y, iw, kR, ui::Icon::Down, entry < trk::kMaxSamples - 1, "Move the entry down") &&
      entry < trk::kMaxSamples - 1) {
    opSwapSamples(a, t, entry, entry + 1, &e);
    pickEntry(*ed.m, e, entry + 1);
  }
  if (iconButton(cv, "##tsdup", x + 2 * (iw + kGap), y, iw, kR, ui::Icon::Clone, have && n < trk::kMaxSamples, "Copy the sample into the next free entry")) {
    const int to = opDuplicateSample(a, t, entry, &e);
    if (to >= 0) pickEntry(*ed.m, e, to);
  }
  if (iconButton(cv, "##tsdel", x + 3 * (iw + kGap), y, iw, kR, ui::Icon::Trash, have, "Remove the sample (asks first)")) rl.askRemove = entry;
  y += kR + kGap;
  const bool saveRangeHit = rbutton(cv, "##tssave", x, y, w, kR, "Save range as WAV...", have, "The range (or the whole sample) as a WAV file"); gsf::live::item("exportRange"); if (saveRangeHit) {
    Wave wv;
    if (waveOf(e, entry, inst, wv)) {
      const Span r = rangeOf(*ed.m, entry);
      const std::string name = editName(e, entry) + (r.empty() ? "" : "-range") + ".wav";
      menus::fileDialog(a, i18n::tr("Save the range as"), true, {".wav"}, name, [&a, wv, r](const std::string& p) {
        if (writeWaveFile(p, wv, r)) a.notify(std::string(i18n::tr("Saved: ")) + fs::u8path(p).filename().u8string());
        else a.notify(i18n::tr("The file could not be written"), true);
      });
    }
  }
  reach({13, 14, 15, 16, 17, 18, 19, 65});
}

// ---- the right column: OUTPUT, MIDI OUT, PRESET ----
std::string rowsText(double v) {
  static const char* r[] = {"1", "2", "4", "8", "16"};
  return r[std::clamp(static_cast<int>(std::lround(v)), 0, 4)];
}

// A parameter as a stepper (its menu on a right-click, its control for "atparam").
void paramStepper(App& a, const PluginTarget& t, const Canvas& cv, int param, float x, float y, float w, float h, const char* hint) {
  const ParamId pid = t.pid(param);
  const auto d = describeParam(a.doc.song(), pid);
  if (!d) return;
  const double v = getParam(a.doc.song(), pid).value_or(d->def);
  const std::string text = param == trk::PRowsPerBeat ? rowsText(v) : std::to_string(static_cast<int>(std::lround(v)));
  ImGui::PushID(param);
  const int s = stepper(cv, "##pst", x, y, w, h, text, v > d->min + 0.5, v < d->max - 0.5, hint, true, false, pid);
  pui::nameParamItem(pid);
  if (s != 0) a.doc.setParam(pid, gl::clampSafe(std::round(v) + s, d->min, d->max), false);
  pui::paramContextMenu(a, pid, cv.p(x, y), cv.p(x + w, y + h));
  ImGui::PopID();
}

void outputCard(App& a, const PluginTarget& t, const Canvas& cv, float y0, float h) {
  const bool strict = a.doc.song().strictXm;
  lg::card(cv, "output", kRightX, y0, kRightW, h, "OUTPUT", 0, strict ? i18n::tr("Gridline playback only") : nullptr);
  const float x = kRightX + kP, w = kRightW - 2 * kP, hw = (w - kGap) * 0.5f;
  float y = y0 + kT;
  lg::valueBar(a, t, cv, trk::PLevel, x, y, w, kR, "Level", 0, [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
    return std::string(b);
  });
  y += kR + kG;
  caption(cv, x, y, "Interpolation");
  static const char* interp[] = {"None", "Lin", "Cubic", "Sinc"};
  lg::seg(a, t, cv, trk::PInterp, x, y + kCapH, w, kR, interp, 4);
  y += kCapH + kR + kG;
  caption(cv, x, y, "Pitch table", strict ? i18n::tr("whole song in .xm") : nullptr, w);
  static const char* amiga[] = {"Linear", "Periods"};
  lg::seg(a, t, cv, trk::PAmiga, x, y + kCapH, w, kR, amiga, 2);
  y += kCapH + kR + kG;
  caption(cv, x, y, "Rows / beat");
  caption(cv, x + hw + kGap, y, "Ticks / row");
  paramStepper(a, t, cv, trk::PRowsPerBeat, x, y + kCapH, hw, kR, strict ? "Rows per beat (with Strict .xm: the song speed a module stores)" : "Rows per beat");
  paramStepper(a, t, cv, trk::PTicks, x + hw + kGap, y + kCapH, hw, kR, strict ? "Ticks per row (with Strict .xm: the song speed a module stores)" : "Ticks per row");
  y += kCapH + kR + kG;
  caption(cv, x, y, "Click removal");
  caption(cv, x + hw + kGap, y, "Built-in", strict ? i18n::tr("a sample") : nullptr, hw);
  lg::toggle(a, t, cv, trk::PRamp, x, y + kCapH, hw, kR, "On");
  lg::combo(a, t, cv, trk::PSound, x + hw + kGap, y + kCapH, hw, kR, nullptr);
  if (ImGui::IsItemHovered()) a.setHint(i18n::tr("The sound the instrument plays while it has no sample of its own"));
  reach({1, 2, 3, 4, 5, 6, 7});
}

void midiCard(App& a, const PluginTarget& t, const Canvas& cv, Edit& e, float y0, float h) {
  const bool strict = a.doc.song().strictXm;
  MidiSettings& m = e.midi;
  char note[48];
  if (strict) std::snprintf(note, sizeof note, "%s", i18n::tr("not in .xm"));
  else if (m.on) std::snprintf(note, sizeof note, "ch %d", m.channel + 1);
  else std::snprintf(note, sizeof note, "%s", i18n::tr("off"));
  lg::card(cv, "midi", kRightX, y0, kRightW, h, "MIDI OUT", 0, note);
  {
    const bool none = !a.midi || a.midi->output.empty();
    if (ImGui::IsMouseHoveringRect(cv.p(kRightX, y0), cv.p(kRightX + kRightW, y0 + kT)))
      a.setHint(none ? i18n::tr("No MIDI output device is set (Options > MIDI)") : std::string(i18n::tr("The MIDI output device: ")) + a.midi->output);
  }
  const float x = kRightX + kP, w = kRightW - 2 * kP;
  float y = y0 + kT;
  auto setMidi = [&](MidiSettings nm, const char* label, int merge, bool syncMute) { opSetMidi(a, t, nm, syncMute, label, merge, &e); };
  if (ledToggle(cv, "##tsmon", x, y, w, kR, "Send notes", m.on, "The notes this instrument plays also go to the MIDI output, on its channel and program")) {
    MidiSettings nm = m;
    nm.on = !nm.on;
    setMidi(nm, "MIDI output", 0, false);
  }
  y += kR + kG;
  const float cell = w / 3.0f, diam = 30.0f;
  char b[32];
  double v = m.channel + 1;
  std::snprintf(b, sizeof b, "%d", m.channel + 1);
  if (valueKnob(cv, "##tsmch", x + cell * 0.5f, y, diam, cell, "Channel", b, v, 1, 16, 1, "The MIDI channel the notes go out on (while Send notes is on)", m.on)) {
    MidiSettings nm = m;
    nm.channel = static_cast<int>(std::clamp(std::lround(v), 1L, 16L)) - 1;
    setMidi(nm, "MIDI channel", 40, false);
  }
  v = m.program + 1;
  std::snprintf(b, sizeof b, "%d", m.program + 1);
  if (valueKnob(cv, "##tsmprg", x + cell * 1.5f, y, diam, cell, "Program", b, v, 1, 128, 1, "A program change sent before the notes (while Send notes is on)",
                m.on)) {
    MidiSettings nm = m;
    nm.program = static_cast<int>(std::clamp(std::lround(v), 1L, 128L)) - 1;
    setMidi(nm, "MIDI program", 41, false);
  }
  v = m.bend;
  std::snprintf(b, sizeof b, "%d st", m.bend);
  if (valueKnob(cv, "##tsmbend", x + cell * 2.5f, y, diam, cell, "Bend", b, v, 0, 36, 2, "Semitones the pitch wheel bends played notes")) {
    MidiSettings nm = m;
    nm.bend = static_cast<int>(std::clamp(std::lround(v), 0L, 36L));
    setMidi(nm, "pitch wheel range", 42, false);
  }
  y += diam + 34.0f + kGap;
  const bool muteOwnHit = ledToggle(cv, "##tsmmute", x, y, w, kR, "Mute own sound", m.mute, "Silences the instrument's own sound; notes sent to MIDI still go out"); gsf::live::item("muteOwnSound"); if (muteOwnHit) {
    MidiSettings nm = m;
    nm.mute = !nm.mute;
    setMidi(nm, "mute instrument", 0, true);
  }
  reach({110, 111, 112, 113, 114, 115});
}

void presetCard(App& a, const PluginTarget& t, const Canvas& cv, float y0, float h) {
  lg::card(cv, "preset", kRightX, y0, kRightW, h, "PRESET");
  const float x = kRightX + kP, w = kRightW - 2 * kP, hw = (w - kGap) * 0.5f;
  float y = y0 + kT;
  const ObjectId ch = t.owner;
  { gsf::live::Scope presetScope("preset"); if (rbutton(cv, "##tsplib", x, y, hw, kR, "Load...", true, "A saved Tracker Sampler preset from your library")) ImGui::OpenPopup("##tspresetlib"); }  // GSF: preset/load (the sample rail's Load... is "load")
  { gsf::live::Scope presetScope("preset"); if (rbutton(cv, "##tspsave", x + hw + kGap, y, hw, kR, "Save...", true, "The instrument as a preset (its samples copied with it), or every instrument at once")) ImGui::OpenPopup("##tspresetsave"); }  // GSF: preset/save (the header's save is "save")
  y += kR + kGap;
  if (rbutton(cv, "##tspopen", x, y, hw, kR, "Open file...", true, "Load a preset file")) loadPresetDialog(a, t.owner, t.slot);
  const bool saveFileHit = rbutton(cv, "##tspfile", x + hw + kGap, y, hw, kR, "Save to file...", true, "Save the instrument as a preset file"); gsf::live::item("saveFile"); if (saveFileHit) savePresetDialog(a, t.owner, t.slot);
  y += kR + kGap;
  const bool exportSamplesHit = rbutton(cv, "##tspwav", x, y, w, kR, "Export samples as WAV...", true, "Each sample as a WAV file (several samples: one file each)"); gsf::live::item("exportSamples"); if (exportSamplesHit) {
    const Channel* c = a.doc.song().channel(ch);
    const std::string base = c && !c->name.empty() ? c->name : std::string("Instrument");
    menus::fileDialog(a, i18n::tr("Export the samples"), true, {".wav"}, base + ".wav", [&a, ch](const std::string& p) {
      trackerfiles::exportSamples(a, ch, fs::u8path(p).extension().empty() ? p + ".wav" : p);
    });
  }
  if (ImGui::BeginPopup("##tspresetlib")) {
    trackerfiles::menuItems(a, ch);
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("##tspresetsave")) {
    if (ImGui::MenuItem(i18n::tr("Save as preset..."))) {
      const Channel* c = a.doc.song().channel(ch);
      menus::openPrompt(i18n::tr("Save the instrument as a preset"), c && !c->name.empty() ? c->name : std::string("Instrument"),
                        [&a, ch](const std::string& nm) { trackerfiles::savePreset(a, ch, nm); });
    }
    if (ImGui::MenuItem(i18n::tr("Save every instrument as a preset"))) a.later([&a] { trackerfiles::saveAllPresets(a); });
    ImGui::EndPopup();
  }
  reach({119, 120, 121, 122});
}

// ---- the Sample page ----
struct WaveGeo {
  int32_t frames = 0, s0 = 0, s1 = 0;
  double rate = 44100;
};

// The waveform card: title, play buttons and zoom, the well, the scroll bar, the readouts and steppers.
void waveCard(App& a, const PluginTarget& t, const Canvas& cv, Ed& ed, Rail& rl, Edit& e, const InstrumentAux& inst, int sound, int entry, const char*& openPopup,
              float y0, float h) {
  const int k = hasSample(e, entry) ? entry : -1;
  const SamplePtr sp = k >= 0 ? inst.files[static_cast<size_t>(k)] : nullptr;
  const bool have = k >= 0 && sp && sp->frames() > 0;
  // Title: the entry, its name; the frames, rate and channels at the right (38).
  std::string title = hex2(entry + 1) + "  " + (k >= 0 ? editName(e, k) : std::string(i18n::tr("empty")));
  char note[96] = "";
  if (have) {
    std::snprintf(note, sizeof note, "%s %s  \xC2\xB7  %.1f kHz  \xC2\xB7  %s", grouped(static_cast<long long>(sp->frames())).c_str(), i18n::tr("frames"),
                  sp->sampleRate / 1000.0, sp->monoFile() ? i18n::tr("mono") : i18n::tr("stereo"));
  }
  lg::card(cv, "wave", kMidX, y0, kMidW, h, title.c_str(), slotColour(entry), note, k >= 0);
  reach({38});
  const float x = kMidX + kP, w = kMidW - 2 * kP;
  float y = y0 + kT;
  // Play, range, view, stop (68-71); zoom (42).
  const bool playing = gPreview.serial && gPreview.key == t.key();
  const Span sel = k >= 0 ? rangeOf(*ed.m, k) : Span{};
  const float pw = 72.0f;
  const int note49 = ed.m->playNote;
  const trk::SampleDef* sd = k >= 0 ? &e.text.def.samples[static_cast<size_t>(k)] : nullptr;
  WaveGeo g;
  if (have) {
    g.frames = static_cast<int32_t>(std::min<size_t>(sp->frames(), 0x3FFFFFFF));
    g.rate = sp->sampleRate > 0 ? sp->sampleRate : 44100.0;
    g.s0 = gl::clampSafe(e.cuts.start[static_cast<size_t>(k)], 0, g.frames - 1);
    g.s1 = e.cuts.end[static_cast<size_t>(k)] > 0 ? gl::clampSafe(e.cuts.end[static_cast<size_t>(k)], g.s0 + 1, g.frames) : g.frames;
    if (ed.m->viewSlot != k || ed.m->viewLen <= 0 || ed.m->viewLen > g.frames) {
      ed.m->viewSlot = k;
      ed.m->viewStart = 0;
      ed.m->viewLen = g.frames;
    }
    ed.m->viewStart = gl::clampSafe(ed.m->viewStart, 0.0, std::max(0.0, g.frames - ed.m->viewLen));
  }
  if (rbutton(cv, "##tswave", x, y, pw, kR, "Wave", have, "Play the whole sample at the play note (Alt+P)", playing))
    startPart(a, t, inst, e, k, g.s0, 0, note49);
  if (rbutton(cv, "##tsrange", x + (pw + kGap), y, pw, kR, "Range", have && !sel.empty(), "Play the range"))
    startPart(a, t, inst, e, k, sel.a, sel.b, note49);
  if (rbutton(cv, "##tsview", x + 2 * (pw + kGap), y, pw, kR, "View", have, "Play the part in view"))
    startPart(a, t, inst, e, k, static_cast<int32_t>(ed.m->viewStart), static_cast<int32_t>(ed.m->viewStart + ed.m->viewLen), note49);
  if (rbutton(cv, "##tsstop", x + 3 * (pw + kGap), y, pw, kR, "Stop", playing, "Stop the preview (Alt+Q)")) stopPreview(a);
  reach({68, 69, 70, 71, 72});
  auto zoom = [&](double f, double centre) {
    if (!have) return;
    const double len = gl::clampSafe(ed.m->viewLen * f, std::min<double>(g.frames, 64.0), static_cast<double>(g.frames));
    ed.m->viewStart = gl::clampSafe(centre - (centre - ed.m->viewStart) * len / ed.m->viewLen, 0.0, g.frames - len);
    ed.m->viewLen = len;
  };
  const float zx = x + w - 4 * kR - 3 * kGap;
  {
    char hint[160];
    if (have)
      std::snprintf(hint, sizeof hint, "%s %s-%s", i18n::tr("view"), grouped(static_cast<long long>(ed.m->viewStart)).c_str(),
                    grouped(static_cast<long long>(ed.m->viewStart + ed.m->viewLen)).c_str());
    else
      hint[0] = 0;
    const float hx = x + 4 * (pw + kGap) + 4.0f;
    ImGui::PushFont(nullptr, cv.font(lg::kFBody));
    cv.dl->PushClipRect(cv.p(hx, y), cv.p(zx - kGap, y + kR), true);
    cv.dl->AddText(ImVec2(cv.p(hx, 0).x, theme::textTop(ImGui::GetFont(), cv.font(lg::kFBody), cv.p(0, y).y, cv.d(kR))), cv.c.textFaint,
                   i18n::tr("Alt+P plays \xC2\xB7 keys play the note"));
    cv.dl->PopClipRect();
    ImGui::PopFont();
    if (*hint) lg::textRight(cv, app().fontMono, lg::kFCap, zx - kGap, y + 8.0f, cv.c.textFaint, hint);  // (44) the view
  }
  if (iconButton(cv, "##tszout", zx, y, kR, kR, ui::Icon::Minus, have, "Zoom out (Alt+Z)")) zoom(2.0, ed.m->viewStart + ed.m->viewLen * 0.5);
  if (iconButton(cv, "##tszin", zx + kR + kGap, y, kR, kR, ui::Icon::Plus, have, "Zoom in")) zoom(0.5, ed.m->viewStart + ed.m->viewLen * 0.5);
  if (iconButton(cv, "##tszall", zx + 2 * (kR + kGap), y, kR, kR, ui::Icon::Zoom, have, "Show the whole sample") && have)
    ed.m->viewStart = 0, ed.m->viewLen = g.frames;
  if (iconButton(cv, "##tszrange", zx + 3 * (kR + kGap), y, kR, kR, ui::Icon::LoopArrows, have && !sel.empty(), "Zoom to the range (Alt+S)") && !sel.empty()) {
    ed.m->viewLen = std::max<double>(std::min<double>(g.frames, 64.0), sel.b - sel.a);
    ed.m->viewStart = gl::clampSafe<double>(sel.a, 0.0, g.frames - ed.m->viewLen);
  }
  reach({41, 42, 44});
  y += kR + kGap;
  // The well.
  const float wellH = h - kT - kR - kGap - 8.0f - kGap - kR - kP - 6.0f;
  const auto [p0, p1] = dusk::well(cv, x, y, w, wellH);
  gDev.well0 = p0, gDev.well1 = p1;
  sampleDropTarget(a, t, ed, p0, p1, sound, sampleCount(e) >= trk::kMaxSamples);
  reach({20, 117});
  ImDrawList* dl = cv.dl;
  if (!have) {
    // Empty or missing entry (26): the drop area; a click picks a file.
    const ImVec2 c((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    std::string t1, t2;
    float pr = 0;
    const int fi = k >= 0 ? e.text.fileOf[static_cast<size_t>(k)] : -1;
    if (fi >= 0 && fi < static_cast<int>(e.text.files.size()) && collabui::fileLoading(a, e.text.files[static_cast<size_t>(fi)], &pr)) {
      t1 = std::string(i18n::tr("Receiving the sample...")) + " " + std::to_string(static_cast<int>(std::lround(std::clamp(pr, 0.0f, 1.0f) * 100.0f))) + " %";
      t2 = i18n::tr("A collaborator's file is on its way; the edits wait for it");
    } else if (k >= 0) {
      t1 = i18n::tr("The sample file is missing");
      t2 = i18n::tr("Load... or drop an audio file to put it back");
    } else {
      t1 = std::string(i18n::tr("Entry")) + " " + hex2(entry + 1) + " " + i18n::tr("is empty");
      t2 = sound > 0 && sampleCount(e) == 0 ? std::string(i18n::tr("Click to load a sample, or drop one here. Until then: ")) + soundName(sound)
                                             : std::string(i18n::tr("Click to load a sample, or drop audio files here (up to 16)"));
    }
    ui::drawIconBox(dl, ui::Icon::Audio, ImVec2(c.x, c.y - cv.d(30.0f)), cv.d(24.0f), cv.c.textDim);
    ImGui::PushFont(app().fontBold, cv.font(13.0f));
    theme::centreText(dl, ImGui::GetFont(), cv.font(13.0f), ImVec2(p0.x, c.y - cv.d(12.0f)), ImVec2(p1.x, c.y + cv.d(4.0f)), cv.c.text, t1.c_str());
    ImGui::PopFont();
    ImGui::PushFont(nullptr, cv.font(lg::kFBody));
    theme::centreText(dl, ImGui::GetFont(), cv.font(lg::kFBody), ImVec2(p0.x, c.y + cv.d(8.0f)), ImVec2(p1.x, c.y + cv.d(24.0f)), cv.c.textDim, t2.c_str());
    ImGui::PopFont();
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##tswellempty", ImVec2(p1.x - p0.x, p1.y - p0.y))) loadInto(a, t.owner, entry);
    a11yName(a11y::Role::Button, t1, 0, t2);  // K-475 A8c: the empty entry's well loads a sample (what it says, as shown)
    if (ImGui::IsItemHovered()) a.setHint(i18n::tr("Click to load a sample into this entry, or drop an audio file here"));
    reach({26, 39, 40, 45, 46, 33, 34, 35});
  } else {
    const float rulerH = cv.d(16.0f);
    const float W = p1.x - p0.x - 2.0f, X0 = p0.x + 1.0f;
    auto xOf = [&](double f) { return X0 + static_cast<float>((f - ed.m->viewStart) / ed.m->viewLen * W); };
    auto fOf = [&](float px) { return ed.m->viewStart + static_cast<double>(px - X0) / W * ed.m->viewLen; };
    const float wy0 = p0.y + rulerH, wy1 = p1.y - 2.0f;
    const float mid = (wy0 + wy1) * 0.5f, amp = (wy1 - wy0) * 0.5f - cv.d(4.0f);
    dl->PushClipRect(p0, p1, true);
    // Ruler: seconds.
    {
      const double secs = ed.m->viewLen / g.rate;
      double step = 0.001;
      for (double s : {0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 30.0, 60.0})
        if (secs / s <= 8) {
          step = s;
          break;
        }
      const double t0 = std::ceil(ed.m->viewStart / g.rate / step) * step;
      ImGui::PushFont(app().fontMono, cv.font(9.5f));
      for (double tt = t0; tt * g.rate <= ed.m->viewStart + ed.m->viewLen; tt += step) {
        const float px = std::round(xOf(tt * g.rate)) + 0.5f;
        dl->AddLine(ImVec2(px, p0.y + 2.0f), ImVec2(px, p0.y + rulerH - 4.0f), cv.c.gridLine);
        char lb[24];
        if (step >= 1) std::snprintf(lb, sizeof lb, "%.0f s", tt);
        else if (step >= 0.1) std::snprintf(lb, sizeof lb, "%.1f s", tt);
        else if (step >= 0.01) std::snprintf(lb, sizeof lb, "%.2f s", tt);
        else std::snprintf(lb, sizeof lb, "%.3f s", tt);
        dl->AddText(ImVec2(px + 3.0f, p0.y + 2.0f), cv.c.textFaint, lb);
      }
      ImGui::PopFont();
      dl->AddLine(ImVec2(p0.x, p0.y + rulerH), ImVec2(p1.x, p0.y + rulerH), cv.c.gridSub);
    }
    dl->AddLine(ImVec2(p0.x, mid), ImVec2(p1.x, mid), cv.c.gridSub);
    const bool looping = sd->loop != trk::kLoopOff && sd->loopLength > 0;
    const double lA = sd->loopStart, lB = static_cast<double>(sd->loopStart) + sd->loopLength;
    if (looping) dl->AddRectFilled(ImVec2(xOf(lA), p0.y), ImVec2(xOf(lB), wy1), withAlpha(cv.c.led, cv.c.dark ? 30 : 40));
    const Span selNow = rangeOf(*ed.m, k);
    if (!selNow.empty()) {
      const float sa = std::max(p0.x, xOf(selNow.a)), sb = std::min(p1.x, std::max(xOf(selNow.b), xOf(selNow.a) + 1));
      dl->AddRectFilled(ImVec2(sa, wy0), ImVec2(sb, wy1), withAlpha(cv.c.hot, cv.c.dark ? 38 : 46));
    } else if (ed.m->selSlot == k && ed.m->selA >= 0) {  // the paste place
      const float cx2 = std::round(xOf(ed.m->selA)) + 0.5f;
      for (float yy = wy0 + 2; yy < wy1 - 2; yy += 6) dl->AddLine(ImVec2(cx2, yy), ImVec2(cx2, std::min(yy + 3, wy1 - 2)), withAlpha(pal().text, 160));
    }
    // The wave (min / max per pixel).
    {
      const Peaks& pk = peaksOf(sp);
      const bool st = !sp->mono();
      const ImU32 wave = slotColour(k, 235);
      for (int px = 0; px < static_cast<int>(W); ++px) {
        const double fa = fOf(X0 + px), fb = fOf(X0 + px + 1);
        int64_t ia = std::max<int64_t>(0, static_cast<int64_t>(fa)), ib = std::min<int64_t>(g.frames, static_cast<int64_t>(std::ceil(fb)));
        if (ib <= ia) ib = std::min<int64_t>(g.frames, ia + 1);
        if (ia >= g.frames) break;
        float lo = 1e9f, hi = -1e9f;
        if (ib - ia > 2 * kPeakBlock) {
          for (int64_t b = ia / kPeakBlock; b <= (ib - 1) / kPeakBlock && b < static_cast<int64_t>(pk.mn.size()); ++b) {
            lo = std::min(lo, pk.mn[static_cast<size_t>(b)]);
            hi = std::max(hi, pk.mx[static_cast<size_t>(b)]);
          }
        } else {
          for (int64_t i = ia; i < ib; ++i) {
            const float v = st ? 0.5f * (sp->left[static_cast<size_t>(i)] + sp->right[static_cast<size_t>(i)]) : sp->left[static_cast<size_t>(i)];
            lo = std::min(lo, v);
            hi = std::max(hi, v);
          }
        }
        if (lo > hi) continue;
        const float xx = X0 + static_cast<float>(px) + 0.5f;
        dl->AddLine(ImVec2(xx, mid - std::clamp(hi, -1.0f, 1.0f) * amp), ImVec2(xx, mid - std::clamp(lo, -1.0f, 1.0f) * amp + 1), wave);
      }
    }
    const ImU32 shade = withAlpha(pal().surface950, 150);
    if (g.s0 > 0) dl->AddRectFilled(ImVec2(p0.x, wy0), ImVec2(std::max(p0.x, xOf(g.s0)), wy1), shade);
    if (g.s1 < g.frames) dl->AddRectFilled(ImVec2(std::min(p1.x, xOf(g.s1)), wy0), ImVec2(p1.x, wy1), shade);
    // The play lines of every voice playing this sample (45).
    {
      TapVoice v[kTapVoices];
      const int nv = readPlayTap(&inst, v, kTapVoices);
      for (int i = 0; i < nv; ++i) {
        if (v[i].slot != k) continue;
        const float px = std::round(xOf(g.s0 + v[i].pos)) + 0.5f;
        if (px >= p0.x && px <= p1.x) dl->AddLine(ImVec2(px, wy0), ImVec2(px, wy1), cv.c.textHi, 1.5f);
      }
    }
    // Markers: start and end (flags at the bottom), the loop's start and end (flags at the top).
    struct Mk {
      double f;
      bool top;
      ImU32 col;
    };
    const Mk mk[4] = {{static_cast<double>(g.s0), false, cv.c.text}, {static_cast<double>(g.s1), false, cv.c.text}, {lA, true, cv.c.led}, {lB, true, cv.c.hot}};
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    int hot = -1;
    const bool overWell = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && mouse.x >= p0.x && mouse.x <= p1.x && mouse.y >= p0.y && mouse.y <= p1.y;
    if (ed.marker < 0 && overWell) {
      float best = cv.d(7.0f);
      for (int m = 0; m < 4; ++m) {
        if (m >= 2 && !looping) continue;
        const float d = std::abs(mouse.x - xOf(mk[m].f));
        if (d < best || (d <= best && m >= 2 && (mouse.y < mid) == mk[m].top)) {
          best = d;
          hot = m;
        }
      }
    }
    const bool inStrip = overWell && mouse.y < p0.y + rulerH && looping && mouse.x > xOf(lA) + cv.d(7) && mouse.x < xOf(lB) - cv.d(7);
    for (int m = 0; m < 4; ++m) {
      if (m >= 2 && !looping) continue;
      const float px = std::round(xOf(mk[m].f)) + 0.5f;
      const bool on = hot == m || ed.marker == m || (ed.marker == 4 && m >= 2);
      dl->AddLine(ImVec2(px, mk[m].top ? p0.y : wy0), ImVec2(px, wy1), withAlpha(mk[m].col, on ? 255 : 210), on ? 2.0f : 1.0f);
      const float fy = mk[m].top ? p0.y : wy1;
      const float dir = mk[m].top ? 1.0f : -1.0f;
      const float fx = (m == 0 || m == 2) ? cv.d(8.0f) : -cv.d(8.0f);
      dl->AddTriangleFilled(ImVec2(px, fy), ImVec2(px + fx, fy), ImVec2(px, fy + dir * cv.d(9.0f)), withAlpha(mk[m].col, on ? 255 : 225));
    }
    dl->PopClipRect();
    pui::devPointsSet("tsam.wave", pui::DevPoints{X0, wy0, X0 + W, wy1, ed.m->viewLen,
                                                  {{g.s0 - ed.m->viewStart, 0.1, 0}, {g.s1 - ed.m->viewStart, 0.1, 0}, {lA - ed.m->viewStart, 0.95, 0},
                                                   {lB - ed.m->viewStart, 0.95, 0}},
                                                  ed.marker, hot, 0, {}});
    // The pointer.
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##tswell", ImVec2(p1.x - p0.x, p1.y - p0.y), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool hov = ImGui::IsItemHovered();
    const ImGuiIO& io = ImGui::GetIO();
    const auto frameAt = [&](float px) { return static_cast<int32_t>(std::lround(gl::clampSafe(fOf(px), 0.0, static_cast<double>(g.frames)))); };
    if (hot >= 0 || ed.marker >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    else if (inStrip || ed.marker == 4) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      if (hot >= 0) {
        ed.marker = hot;
      } else if (inStrip) {  // (34) the whole loop
        ed.marker = 4;
        rl.loopGrab = frameAt(mouse.x) - sd->loopStart;
      } else {
        ed.selecting = true;
        if (io.KeyShift && ed.m->selSlot == k && ed.m->selA >= 0) {  // (39) Shift extends
          ed.m->selB = frameAt(mouse.x);
        } else {
          ed.m->selSlot = k;
          ed.m->selA = ed.m->selB = frameAt(mouse.x);
        }
      }
    }
    if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && hot < 0) {  // (39) double-click: the loop, or all
      const int32_t f = frameAt(mouse.x);
      ed.selecting = false;
      ed.marker = -1;
      ed.m->selSlot = k;
      if (looping && f >= lA && f <= lB) ed.m->selA = static_cast<int32_t>(lA), ed.m->selB = static_cast<int32_t>(lB);
      else ed.m->selA = 0, ed.m->selB = g.frames;
    }
    if (ed.selecting) {
      if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) ed.m->selB = frameAt(mouse.x);
      else ed.selecting = false;
    }
    if (ImGui::IsItemActive() && ed.marker >= 0 && ed.marker < 4 && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      int32_t f = frameAt(mouse.x);
      if (io.KeyAlt && ed.marker >= 2) f = zeroCrossing(sp, f);  // (33) Alt: a zero crossing
      opSampleMarker(a, t, k, ed.marker, f, g.frames, &e);
    }
    if (ImGui::IsItemActive() && ed.marker == 4 && ImGui::IsMouseDown(ImGuiMouseButton_Left))
      opSampleMarker(a, t, k, 4, frameAt(mouse.x) - rl.loopGrab, g.frames, &e);
    if (!ImGui::IsItemActive()) ed.marker = -1;
    // Right: a click opens the edit menu; a drag draws the wave with a pencil (40), one undo step.
    if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) rl.rightPress = true, rl.pencil = false, rl.rightAt = mouse, rl.stroke.clear();
    if (rl.rightPress) {
      if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
        if (!rl.pencil && (std::fabs(mouse.x - rl.rightAt.x) > 3 || std::fabs(mouse.y - rl.rightAt.y) > 3)) rl.pencil = true;
        if (rl.pencil) rl.stroke.emplace_back(frameAt(mouse.x), std::clamp((mid - mouse.y) / std::max(1.0f, amp), -1.0f, 1.0f));
      } else {
        if (!rl.pencil) {
          ImGui::OpenPopup("##tswavemenu");
        } else if (rl.stroke.size() > 1) {
          std::vector<std::pair<int32_t, float>> s = rl.stroke;
          std::sort(s.begin(), s.end(), [](const auto& l, const auto& r) { return l.first < r.first; });
          const int32_t from = s.front().first, to = std::max(from + 1, s.back().first);
          std::vector<float> vals(static_cast<size_t>(to - from), 0.0f);
          size_t j = 0;
          for (int32_t f = from; f < to; ++f) {
            while (j + 1 < s.size() && s[j + 1].first <= f) ++j;
            const auto& l = s[j];
            const auto& r = s[std::min(j + 1, s.size() - 1)];
            const double u = r.first > l.first ? std::clamp(static_cast<double>(f - l.first) / (r.first - l.first), 0.0, 1.0) : 0.0;
            vals[static_cast<size_t>(f - from)] = static_cast<float>(l.second + (r.second - l.second) * u);
          }
          editWave(a, t, ed, e, inst, k, "draw sample", [&](Wave& x) { return waveDraw(x, from, vals); });
        }
        rl.rightPress = rl.pencil = false;
        rl.stroke.clear();
      }
      if (rl.pencil && rl.stroke.size() > 1) {
        ImDrawList* fg = ImGui::GetWindowDrawList();
        for (size_t i = 1; i < rl.stroke.size(); ++i)
          fg->AddLine(ImVec2(xOf(rl.stroke[i - 1].first), mid - rl.stroke[i - 1].second * amp), ImVec2(xOf(rl.stroke[i].first), mid - rl.stroke[i].second * amp),
                      cv.c.hot, 1.5f);
      }
    }
    if (ImGui::BeginPopup("##tswavemenu")) {
      editMenuItems(a, t, ed, e, inst, k, g.frames, openPopup);
      ImGui::EndPopup();
    }
    if (hov) {
      float wh = io.MouseWheel, wx = io.MouseWheelH;
      if (io.KeyShift && wx == 0) std::swap(wh, wx);
      if (wh != 0) {
        zoom(wh > 0 ? 0.8 : 1.25, fOf(mouse.x));
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
      }
      if (wx != 0) {
        ed.m->viewStart = gl::clampSafe(ed.m->viewStart - wx * ed.m->viewLen * 0.1, 0.0, g.frames - ed.m->viewLen);
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelX);
      }
      a.setHint(i18n::tr("Flags: sample start and end (below), loop start and end (above; Alt: a zero crossing). Drag the strip above the loop: the whole loop. "
                         "Drag: a range (Shift extends; double-click: all, or the loop). Right-drag: draw. Right-click: edit. Wheel: zoom"));
    }
    reach({33, 34, 35, 39, 40, 41, 43, 45, 47, 48, 49, 50, 51, 52, 53, 54, 56, 57, 62, 66});
  }
  y += wellH + 4.0f;
  // The scroll bar (44).
  {
    const ImVec2 b0 = cv.p(x, y), b1 = cv.p(x + w, y + 6.0f);
    cv.dl->AddRectFilled(b0, b1, cv.c.fieldBg, cv.d(3.0f));
    if (have) {
      const float BW = b1.x - b0.x;
      const float t0 = b0.x + static_cast<float>(ed.m->viewStart / g.frames) * BW, t1 = b0.x + static_cast<float>((ed.m->viewStart + ed.m->viewLen) / g.frames) * BW;
      ImGui::SetCursorScreenPos(ImVec2(b0.x, b0.y - cv.d(2.0f)));
      ImGui::InvisibleButton("##tsscroll", ImVec2(BW, b1.y - b0.y + cv.d(4.0f)));
      const bool sh = ImGui::IsItemHovered() || ImGui::IsItemActive();
      cv.dl->AddRectFilled(ImVec2(t0, b0.y), ImVec2(std::max(t0 + cv.d(8.0f), t1), b1.y), sh ? cv.c.textDim : cv.c.textFaint, cv.d(3.0f));
      if (ImGui::IsItemActivated()) ed.grab = ImGui::GetIO().MousePos.x < t0 || ImGui::GetIO().MousePos.x > t1 ? -1 : ImGui::GetIO().MousePos.x - t0;
      if (ImGui::IsItemActive()) {
        const double gg = ed.grab < 0 ? (t1 - t0) * 0.5 : ed.grab;
        ed.m->viewStart = gl::clampSafe((ImGui::GetIO().MousePos.x - gg - b0.x) / BW * g.frames, 0.0, g.frames - ed.m->viewLen);
      }
      if (sh) a.setHint(i18n::tr("Drag to scroll the view"));
    }
  }
  y += 6.0f + kGap;
  // Readouts and the loop steppers (33-35, 46).
  const float fw = (w - 4 * kGap) / 5.0f;
  readField(cv, x, y, fw, kR, C_("start position", "Start"), have ? grouped(g.s0) : "-");
  readField(cv, x + (fw + kGap), y, fw, kR, "End", have ? grouped(g.s1) : "-");
  readField(cv, x + 2 * (fw + kGap), y, fw, kR, "Range", have && !sel.empty() ? grouped(sel.a) + "-" + grouped(sel.b) : "-");
  if (have) {
    const ImVec2 r0 = cv.p(x, y), r1 = cv.p(x + 2 * fw + kGap, y + kR);
    valueMenu("##tsse", r0, cv.p(x + fw, y + kR), i18n::tr("Sample start"), g.s0, 0, g.s1 - 1, 0, [&](long v) {
      opSampleMarker(a, t, k, 0, static_cast<int32_t>(v), g.frames, &e);
    });
    valueMenu("##tsee", cv.p(x + fw + kGap, y), r1, i18n::tr("Sample end"), g.s1, g.s0 + 1, g.frames, g.frames, [&](long v) {
      opSampleMarker(a, t, k, 1, static_cast<int32_t>(v), g.frames, &e);
    });
  }
  const bool looping = have && sd->loop != trk::kLoopOff && sd->loopLength > 0;
  const int big = ImGui::GetIO().KeyShift ? 100 : 1;
  {
    const std::string ls = std::string(i18n::tr("start")) + " " + (looping ? grouped(sd->loopStart) : std::string("-"));
    const int s = stepper(cv, "##tslstart", x + 3 * (fw + kGap), y, fw, kR, ls, looping && sd->loopStart > g.s0, looping && sd->loopLength > 1,
                          "The loop's start (Shift: by 100). Right-click: type a value", looping);
    if (s != 0) opSampleMarker(a, t, k, 2, sd->loopStart + s * big, g.frames, &e);
    if (looping)
      valueMenu("##tslsm", cv.p(x + 3 * (fw + kGap), y), cv.p(x + 4 * fw + 3 * kGap, y + kR), i18n::tr("Loop start"), sd->loopStart, g.s0,
                sd->loopStart + sd->loopLength - 1, kNoDefault, [&](long v) { opSampleMarker(a, t, k, 2, static_cast<int32_t>(v), g.frames, &e); });
  }
  {
    const std::string ll = std::string(i18n::tr("length")) + " " + (looping ? grouped(sd->loopLength) : std::string("-"));
    const int s = stepper(cv, "##tslen", x + 4 * (fw + kGap), y, fw, kR, ll, looping && sd->loopLength > 1, looping && sd->loopStart + sd->loopLength < g.s1,
                          "The loop's length (Shift: by 100). Right-click: type a value", looping);
    if (s != 0) opSampleMarker(a, t, k, 3, sd->loopStart + sd->loopLength + s * big, g.frames, &e);
    if (looping)
      valueMenu("##tsllm", cv.p(x + 4 * (fw + kGap), y), cv.p(x + w, y + kR), i18n::tr("Loop length"), sd->loopLength, 1, g.s1 - sd->loopStart, kNoDefault,
                [&](long v) { opSampleMarker(a, t, k, 3, sd->loopStart + static_cast<int32_t>(v), g.frames, &e); });
  }
  reach({33, 34, 35, 46});
}

void soundCard(App& a, const PluginTarget& t, const Canvas& cv, Edit& e, const InstrumentAux& inst, int entry, float x0, float y0, float w0, float h) {
  lg::card(cv, "sound", x0, y0, w0, h, "SOUND");
  const int k = entry;
  const bool have = hasSample(e, k);
  trk::SampleDef& s = e.text.def.samples[static_cast<size_t>(k)];
  const SamplePtr sp = inst.files[static_cast<size_t>(k)];
  const double rate = sp && sp->sampleRate > 0 ? sp->sampleRate : 8363.0;
  const float cell = (w0 - 2 * kP) / 5.0f, diam = 34.0f, y = y0 + kT;
  float cx = x0 + kP + cell * 0.5f;
  char b[32];
  double v = s.volume;
  std::snprintf(b, sizeof b, "%d", s.volume);
  if (valueKnob(cv, "##tsvol", cx, y, diam, cell, "Volume", b, v, 0, 64, 64, "The sample's own volume (0 to 64)", have))
    opSampleField(a, t, k, SampleField::Volume, std::lround(v), &e);
  cx += cell;
  v = static_cast<int>(s.pan) - 128;
  if (s.pan == 128) std::snprintf(b, sizeof b, "C");
  else std::snprintf(b, sizeof b, "%s%d", s.pan < 128 ? "L" : "R", std::abs(static_cast<int>(s.pan) - 128));
  if (valueKnob(cv, "##tspan", cx, y, diam, cell, "Pan", b, v, -128, 127, 0, "The sample's place left to right", have))
    opSampleField(a, t, k, SampleField::Pan, std::lround(v), &e);
  cx += cell;
  v = s.finetune;
  std::snprintf(b, sizeof b, "%+d", s.finetune);
  if (valueKnob(cv, "##tsfine", cx, y, diam, cell, "Fine", b, v, -128, 127, 0, "Fine tune, in 128ths of a semitone", have))
    opSampleField(a, t, k, SampleField::Fine, std::lround(v), &e);
  cx += cell;
  v = s.relNote;
  std::snprintf(b, sizeof b, "%+d st", s.relNote);
  if (valueKnob(cv, "##tsrel", cx, y, diam, cell, "Transpose", b, v, -48, 71, 0, "Semitones the sample is moved (its relative note)", have))
    opSampleField(a, t, k, SampleField::RelNote, std::lround(v), &e);
  cx += cell;
  const int root = rootNote(s, rate);
  v = root;
  if (valueKnob(cv, "##tsroot", cx, y, diam, cell, "Root", keyName(root - 1), v, 1, 96, 49, "The key that plays the sample at its own rate (sets transpose and fine)",
                have))
    opSampleRoot(a, t, k, rate, static_cast<int>(std::lround(v)), &e);
  reach({27, 28, 29, 30, 31});
}

void loopFormatCard(App& a, const PluginTarget& t, const Canvas& cv, Edit& e, const InstrumentAux& inst, int entry, float x0, float y0, float w0, float h) {
  const int k = entry;
  const bool have = hasSample(e, k);
  trk::SampleDef& sd = e.text.def.samples[static_cast<size_t>(k)];
  const bool strict = a.doc.song().strictXm;
  lg::card(cv, "loopformat", x0, y0, w0, h, "LOOP AND FORMAT", 0, strict && have && sd.reverse ? i18n::tr("Backwards: reversed audio in .xm") : nullptr);
  const float x = x0 + kP, w = w0 - 2 * kP;
  float y = y0 + kT;
  int32_t s0 = 0, s1 = 0;
  if (have && inst.files[static_cast<size_t>(k)]) {
    const auto frames = static_cast<int32_t>(std::min<size_t>(inst.files[static_cast<size_t>(k)]->frames(), 0x3FFFFFFF));
    s0 = gl::clampSafe(e.cuts.start[static_cast<size_t>(k)], 0, std::max(0, frames - 1));
    s1 = e.cuts.end[static_cast<size_t>(k)] > 0 ? gl::clampSafe(e.cuts.end[static_cast<size_t>(k)], s0 + 1, frames) : frames;
  }
  static const char* modes[] = {"No loop", "Forward", "Ping-pong"};
  static const char* hints[] = {"The sample plays once", "The loop repeats forwards while the note holds",
                                "The loop runs forwards and back while the note holds"};
  const int m = choiceRow(cv, "##tsloop", x, y, w, kR, modes, 3, have ? sd.loop : -1, hints, have);
  if (m >= 0) opSampleLoopType(a, t, k, static_cast<uint8_t>(m), s0, s1, &e);
  y += kR + kGap;
  const float bitsW = (w - kGap) * 0.42f, backW = w - bitsW - kGap;
  // the name's box ends on the "No loop" face's right edge above it (the pair takes the rest, less the 4 px between
  // name and pair): the column has one right edge (k539 crawl, K-544 column edges)
  const float loopCw = (w - kGap * 2.0f) / 3.0f;
  if (ledToggle(cv, "##tsback", x, y, backW, kR, "Backwards", have && sd.reverse,
                strict ? "Plays the sample, or its loop, from end to start. A module stores the audio reversed (export writes it so)"
                       : "Plays the sample, or its loop, from end to start (the audio is not changed)",
                have, backW - loopCw - 4.0f))
    opSampleReverse(a, t, k, !sd.reverse, &e);
  static const char* bits[] = {"16-bit", "8-bit"};
  static const char* bitHints[] = {"The sample plays at full resolution", "The sample plays rounded to 256 steps, as an 8-bit sample"};
  const int bsel = choiceRow(cv, "##tsbits", x + backW + kGap, y, bitsW, kR, bits, 2, have ? (e.eightBit[static_cast<size_t>(k)] ? 1 : 0) : -1, bitHints, have);
  if (bsel >= 0) opSampleBits(a, t, k, bsel == 1, &e);
  reach({32, 36, 37});
}

void toolsCard(App& a, const PluginTarget& t, const Canvas& cv, Ed& ed, Rail& rl, Edit& e, const InstrumentAux& inst, int entry, const char*& openPopup,
               float y0, float h) {
  lg::card(cv, "tools", kMidX, y0, kMidW, h, "TOOLS", 0, i18n::tr("the range, or the whole sample"));
  const float x = kMidX + kP, w = kMidW - 2 * kP, bw = (w - 7 * kGap) / 8.0f;
  const int k = hasSample(e, entry) ? entry : -1;
  const ObjectId ch = t.owner;
  Wave probe;
  const bool have = k >= 0 && waveOf(e, k, inst, probe);
  const int32_t frames = have ? probe.frames() : 0;
  const Span r = have ? clampSpan(probe, rangeOf(*ed.m, k)) : Span{};
  const bool part = have && !r.empty() && r.b - r.a < frames;
  const bool clip = !clipboard().L.empty();
  const trk::SampleDef* sd = k >= 0 ? &e.text.def.samples[static_cast<size_t>(k)] : nullptr;
  const bool looped = sd && sd->loop != trk::kLoopOff && sd->loopLength > 0;
  const bool minimisable = have && looped && (sd->reverse ? sd->loopStart > 0 : sd->loopStart + sd->loopLength < frames);
  auto ed1 = [&](HeaderEdit what) { headerEdit(a, ch, what); };
  struct Tool {
    const char* label;
    bool enabled;
    const char* hint;
    std::function<void()> run;
  };
  const float pt = 11.0f;
  const std::vector<Tool> rows[3] = {
      {{"Cut", part, "Cut the range to the clipboard (Alt+X)", [&] { ed1(HeaderEdit::Cut); }},
       {"Copy", have, "Copy the range, or the whole sample (Alt+C)", [&] { ed1(HeaderEdit::Copy); }},
       {"Paste", have && clip, "Paste over the range, or at the cursor (Alt+V)", [&] { ed1(HeaderEdit::Paste); }},
       {"Crop", part, "Keep only the range (Alt+R)", [&] { ed1(HeaderEdit::Crop); }},
       {"Delete", part, "Delete the range (Del)", [&] { ed1(HeaderEdit::Delete); }},
       {"Silence", have && !r.empty(), "Silence the range", [&] { ed1(HeaderEdit::Silence); }},
       {"Select all", have, "Select the whole sample (Alt+A)", [&] { ed1(HeaderEdit::SelectAll); }},
       {"Clear range", have && ed.m->selA >= 0, "Clear the range", [&] { ed1(HeaderEdit::ClearRange); }}},
      {{"Fade in", have, "Fade in the range, or the whole sample", [&] { ed1(HeaderEdit::FadeIn); }},
       {"Fade out", have, "Fade out the range, or the whole sample", [&] { ed1(HeaderEdit::FadeOut); }},
       {"Volume...", have, "A volume ramp from start to end (Loudest without clipping)", [&] { openPopup = "##trkramp"; }},
       {"Normalise", have, "The loudest point to full scale", [&] { ed1(HeaderEdit::Normalise); }},
       {"Reverse", have, "Reverse the audio of the range, or the whole sample", [&] { ed1(HeaderEdit::Reverse); }},
       {"Fix DC", have, "Remove the DC offset", [&] { ed1(HeaderEdit::FixDc); }},
       {"Resample...", have, "More or fewer frames for the same pitch (the transpose follows)", [&] { openPopup = "##trkres"; }},
       {"Echo...", have, "Repeats of the sample, each quieter than the last", [&] { openPopup = "##trkecho"; }}},
      {{"Mix in...", have && sampleCountOf(e) > 1, "Another entry mixed in from the start", [&] { openPopup = "##trkmix"; }},
       {"Loop fade...", have && looped, "The loop's end fades into the sound before its start", [&] { openPopup = "##trkxfade"; }},
       {"Cut after loop", minimisable, "What follows the loop's end goes (backwards: what precedes its start)", [&] { ed1(HeaderEdit::TrimLoop); }},
       {"To entry...", have && !r.empty(), "The range as an entry of its own (the next free one, or one you pick)", [&] { rl.openToEntry = true; }},
       {"Duplicate", have && firstFreeEntry(e) >= 0, "Copy the sample into the next free entry",
        [&] {
          const int to = opDuplicateSample(a, t, k, &e);
          if (to >= 0) pickEntry(*ed.m, e, to);
        }},
       {"All keys", have, "Every key plays this entry", [&] { opMapKeys(a, t, 0, 95, k, &e); }},
       {"Effects...", have, "Gridline's effects over the range, or the whole sample (preview, then apply)", [&] { trackereditors::openEffectsFor(a, ch); }},
       {"Empty clipboard", clip, "Empty the sample clipboard", [&] { ed1(HeaderEdit::EmptyClipboard); }}}};
  static const char* caps[] = {"Edit", "Process", "Loop, entries and effects"};
  float y = y0 + kT;
  ImGui::PushID("##tstools");
  for (int row = 0; row < 3; ++row) {
    caption(cv, x, y, caps[row]);
    y += kCapH;
    for (size_t i = 0; i < rows[row].size(); ++i) {
      const Tool& tl = rows[row][i];
      ImGui::PushID(row * 16 + static_cast<int>(i));
      { gsf::live::Scope toolScope("tools"); const bool toolHit = rbutton(cv, "##tool", x + (bw + kGap) * static_cast<float>(i), y, bw, kR, tl.label, tl.enabled, tl.hint, false, pt); gsf::live::autoItem(tl.label); if (toolHit) tl.run(); }  // GSF: the tool grid's buttons: tools/volume, tools/duplicate…
      ImGui::PopID();
    }
    y += kR + kGap;
  }
  // To entry's list: the next free entry, then each entry (a used one asks before it is replaced).
  if (rl.openToEntry) ImGui::OpenPopup("##tstoentry"), rl.openToEntry = false;
  if (ImGui::BeginPopup("##tstoentry")) {
    const int free = firstFreeEntry(e);
    const std::string next = free >= 0 ? std::string(i18n::tr("Next free entry")) + " (" + hex2(free + 1) + ")" : std::string(i18n::tr("Next free entry (all 16 used)"));
    if (ImGui::MenuItem(next.c_str(), nullptr, false, free >= 0)) {
      const int s = headerRegionToEntry(a, ch, -1);
      if (s >= 0) pickEntry(*ed.m, e, s);
    }
    ImGui::Separator();
    for (int j = 0; j < trk::kMaxSamples; ++j) {
      if (j == k) continue;
      const bool used = hasSample(e, j);
      const std::string lb = std::string(i18n::tr("Entry")) + " " + hex2(j + 1) + (used ? "  " + editName(e, j) : std::string());
      ImGui::PushID(j);
      if (ImGui::MenuItem(lb.c_str())) {
        if (used) rl.askReplace = j;
        else if (headerRegionToEntry(a, ch, j) >= 0) pickEntry(*ed.m, e, j);
      }
      ImGui::PopID();
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  reach({15, 23, 43, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 66, 67});
}

// ---- the Instrument page ----
std::string envText(const trk::Envelope& env) {
  std::string s;
  for (int i = 0; i < env.count; ++i)
    s += (i ? ";" : "") + std::to_string(env.x[static_cast<size_t>(i)]) + "," + std::to_string(env.y[static_cast<size_t>(i)]);
  return s;
}

void envelopeCard(App& a, const PluginTarget& t, const Canvas& cv, Ed& ed, Rail& rl, Edit& e, const InstrumentAux& inst, bool pan, float y0, float h) {
  const int which = pan ? 1 : 0;
  trk::Envelope& env = pan ? e.text.def.pan : e.text.def.vol;
  char note[48];
  std::snprintf(note, sizeof note, "%s", i18n::pluralf(trk::kEnvPoints, "%d of %d point", "%d of %d points", static_cast<int>(env.count), trk::kEnvPoints).c_str());
  lg::card(cv, pan ? "panenv" : "volenv", kMidX, y0, kMidW, h, pan ? "PANNING ENVELOPE" : "VOLUME ENVELOPE", rl.envFocus == which ? cv.c.hot : 0, note, env.on());
  ImGui::PushID(which);
  const float x = kMidX + kP, w = kMidW - 2 * kP;
  float y = y0 + kT;
  // On, Sustain, Loop; the six preset slots.
  const float tw = 96.0f;
  auto flagButton = [&](const char* id, const char* label, uint8_t flag, float bx, const char* hint) {
    if (ledToggle(cv, id, bx, y, tw, kR, label, (env.flags & flag) != 0, hint)) opEnvFlag(a, t, pan, flag, &e), rl.envFocus = which;
  };
  flagButton("##on", "On", trk::kEnvOn, x,
             pan ? "The panning envelope moves the sound while the note plays" : "The volume envelope shapes every note; off: notes stop when let go");
  flagButton("##sus", "Sustain", trk::kEnvSustain, x + tw + kGap, "The envelope holds at the sustain point while the key is down");
  flagButton("##loop", "Loop", trk::kEnvLoop, x + 2 * (tw + kGap), "The envelope repeats between the loop points");
  {
    EnvSlots& slots = envSlots(a);
    const float sw = kR, sx = x + w - kEnvSlots * sw - (kEnvSlots - 1) * kGap;
    lg::textRight(cv, nullptr, lg::kFBody, sx - kGap, y + 6.0f, cv.c.textDim, i18n::tr("Presets"));
    for (int s = 0; s < kEnvSlots; ++s) {
      char lb[8], id[16];
      std::snprintf(lb, sizeof lb, "%d", s + 1);
      std::snprintf(id, sizeof id, "##slot%d", s);
      if (rbutton(cv, id, sx + (sw + kGap) * static_cast<float>(s), y, sw, kR, lb, true,
                 pan ? "Click: use this slot's panning envelope. Right-click: keep this one there, or give the slot its starting shape"
                     : "Click: use this slot's volume envelope, fadeout and vibrato. Right-click: keep these there, or give the slot its starting shape"))
        opEnvApplySlot(a, t, pan, pan ? slots.pan[static_cast<size_t>(s)] : slots.vol[static_cast<size_t>(s)], &e);
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, std::string(i18n::tr("Envelope preset")) + " " + lb);  // K-475
      if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        gSlotMenu = s;
        ImGui::OpenPopup("##envslot");
      }
    }
    if (ImGui::BeginPopup("##envslot")) {
      const int s = std::clamp(gSlotMenu, 0, kEnvSlots - 1);
      char it[96];
      std::snprintf(it, sizeof it, i18n::tr("Keep this envelope in slot %d"), s + 1);
      if (ImGui::MenuItem(it)) {
        (pan ? slots.pan : slots.vol)[static_cast<size_t>(s)] = takeEnvSlot(e.text.def, pan);
        if (!saveEnvSlots(envSlotsPath(a), slots)) a.notify(i18n::tr("The envelope slots could not be saved"), true);
      }
      std::snprintf(it, sizeof it, i18n::tr("Give slot %d its starting shape again"), s + 1);  // count-ok: a slot's number
      if (ImGui::MenuItem(it)) {
        const EnvSlots f = factoryEnvSlots();
        (pan ? slots.pan : slots.vol)[static_cast<size_t>(s)] = (pan ? f.pan : f.vol)[static_cast<size_t>(s)];
        if (!saveEnvSlots(envSlotsPath(a), slots)) a.notify(i18n::tr("The envelope slots could not be saved"), true);
      }
      ImGui::EndPopup();
    }
  }
  y += kR + kGap;
  // The graph.
  const float gh = h - kT - 2 * (kR + kGap) - kCapH - kP;
  const auto [p0, p1] = dusk::well(cv, x, y, w, gh);
  ImDrawList* dl = cv.dl;
  const bool on = env.on();
  int lastX = 0;
  for (int i = 0; i < env.count; ++i) lastX = std::max<int>(lastX, env.x[static_cast<size_t>(i)]);
  if (ed.envDrag[which] < 0 || ed.envSpan[which] <= 0)
    ed.envSpan[which] = static_cast<float>(std::max(48, static_cast<int>(std::ceil(lastX * 1.25 / 16.0)) * 16)) * rl.envZoom[which];
  const float span = ed.envSpan[which];
  // (K-539: the gutters keep a point's ring at tick 0 or level 64 off the axis labels: x from 26, ticks 7 under the axis)
  const float gx0 = p0.x + cv.d(26.0f), gx1 = p1.x - cv.d(10.0f), gy0 = p0.y + cv.d(8.0f), gy1 = p1.y - cv.d(21.0f);
  auto pt = [&](int i) {
    return ImVec2(gx0 + (gx1 - gx0) * static_cast<float>(env.x[static_cast<size_t>(i)]) / span, gy1 - (gy1 - gy0) * static_cast<float>(env.y[static_cast<size_t>(i)]) / 64.0f);
  };
  // Grid and axis labels.
  {
    int stepT = 16;
    while (span / static_cast<float>(stepT) > 10.0f) stepT *= 2;
    ImGui::PushFont(app().fontMono, cv.font(9.5f));
    for (int tk = 0; tk <= static_cast<int>(span); tk += stepT) {
      const float px = std::round(gx0 + (gx1 - gx0) * static_cast<float>(tk) / span) + 0.5f;
      dl->AddLine(ImVec2(px, gy0), ImVec2(px, gy1), tk == 0 ? cv.c.gridLine : cv.c.gridSub);
      const std::string lb = std::to_string(tk);
      dl->AddText(ImVec2(px - ui::TextSizeExact(lb.c_str()).x * 0.5f, gy1 + cv.d(7.0f)), cv.c.textFaint, lb.c_str());
    }
    dl->AddLine(ImVec2(gx0, gy1), ImVec2(gx1, gy1), cv.c.gridLine);
    if (pan) dl->AddLine(ImVec2(gx0, (gy0 + gy1) * 0.5f), ImVec2(gx1, (gy0 + gy1) * 0.5f), cv.c.gridSub);
    const char* top = pan ? "R" : "64";
    const char* bot = pan ? "L" : "0";
    dl->AddText(ImVec2(p0.x + cv.d(5.0f), gy0 - cv.d(4.0f)), cv.c.textFaint, top);
    dl->AddText(ImVec2(p0.x + cv.d(5.0f), gy1 - cv.d(10.0f)), cv.c.textFaint, bot);
    if (pan) dl->AddText(ImVec2(p0.x + cv.d(5.0f), (gy0 + gy1) * 0.5f - cv.d(6.0f)), cv.c.textFaint, "C");
    ImGui::PopFont();
  }
  const ImU32 line = on ? cv.c.hot : cv.c.textFaint;
  if ((env.flags & trk::kEnvLoop) && env.loopStart < env.count && env.loopEnd < env.count) {
    const ImVec2 la = pt(env.loopStart), lb = pt(env.loopEnd);
    dl->AddRectFilled(ImVec2(la.x, gy0), ImVec2(std::max(la.x + 2, lb.x), gy1), withAlpha(cv.c.led, on ? 34 : 16));
    dl->AddLine(ImVec2(la.x, gy0), ImVec2(la.x, gy1), withAlpha(cv.c.led, 170));
    dl->AddLine(ImVec2(lb.x, gy0), ImVec2(lb.x, gy1), withAlpha(cv.c.led, 170));
  }
  if ((env.flags & trk::kEnvSustain) && env.sustain < env.count) {
    const ImVec2 s = pt(env.sustain);
    dusk::dashedLine(dl, ImVec2(s.x, gy0), ImVec2(s.x, gy1), withAlpha(cv.c.text, 170));
  }
  if (env.count == 0) {
    ImGui::PushFont(nullptr, cv.font(lg::kFBody));
    theme::centreText(dl, ImGui::GetFont(), cv.font(lg::kFBody), ImVec2(gx0, gy0), ImVec2(gx1, gy1), cv.c.textDim, i18n::tr("Click to add the first points"));
    ImGui::PopFont();
  }
  if (env.count > 0) {
    std::vector<ImVec2> pts;
    for (int i = 0; i < env.count; ++i) pts.push_back(pt(i));
    if (on) dusk::fillUnder(dl, pts.data(), static_cast<int>(pts.size()), pan ? (gy0 + gy1) * 0.5f : gy1, line, 0.18f, 0.02f);
    dusk::glowPoly(dl, pts.data(), static_cast<int>(pts.size()), line, 1.75f, cv.c.dark);
    dl->AddLine(pts.back(), ImVec2(gx1, pts.back().y), withAlpha(line, 90), 1.0f);
  }
  // The play position of every voice (cp20's lines): the tick on this envelope's axis.
  {
    TapVoice v[kTapVoices];
    const int nv = readPlayTap(&inst, v, kTapVoices);
    for (int i = 0; i < nv; ++i) {
      const int tk = pan ? v[i].panTick : v[i].volTick;
      if (tk < 0) continue;
      const float px = std::round(gx0 + (gx1 - gx0) * static_cast<float>(tk) / span) + 0.5f;
      if (px >= gx0 && px <= gx1) dl->AddLine(ImVec2(px, gy0), ImVec2(px, gy1), cv.c.textHi, 1.25f);
    }
  }
  // Points and interaction.
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##envg", ImVec2(p1.x - p0.x, p1.y - p0.y), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, pan ? i18n::tr("Panning envelope") : i18n::tr("Volume envelope"));  // K-475
  const bool hov = ImGui::IsItemHovered();
  const ImVec2 m = ImGui::GetIO().MousePos;
  int hot = -1;
  if (hov && ed.envDrag[which] < 0) {
    float best = cv.d(8.0f);
    for (int i = 0; i < env.count; ++i) {
      const ImVec2 q = pt(i);
      const float d = std::hypot(q.x - m.x, q.y - m.y);
      if (d < best) best = d, hot = i;
    }
  }
  auto toTicks = [&](float px) { return static_cast<int>(std::lround((px - gx0) / (gx1 - gx0) * span)); };
  auto toLevel = [&](float py) { return std::clamp(static_cast<int>(std::lround((gy1 - py) / (gy1 - gy0) * 64.0f)), 0, 64); };
  if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    rl.envFocus = which;
    if (hot >= 0) {
      ed.envDrag[which] = hot;
      rl.envSel[which] = hot;
    } else {
      const int i = opEnvPointAdd(a, t, pan, toTicks(m.x), toLevel(m.y), &e);
      if (i >= 0) ed.envDrag[which] = i, rl.envSel[which] = i;
    }
  }
  if (ImGui::IsItemActive() && ed.envDrag[which] >= 0 && ed.envDrag[which] < env.count && ImGui::IsMouseDown(ImGuiMouseButton_Left))
    opEnvPointMove(a, t, pan, ed.envDrag[which], toTicks(m.x), toLevel(m.y), &e);
  if (!ImGui::IsItemActive()) ed.envDrag[which] = -1;
  if (hov && hot > 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && env.count > 2) {
    ed.envDrag[which] = -1;
    opEnvPointDelete(a, t, pan, hot, &e);
    rl.envSel[which] = std::max(0, hot - 1);
  }
  if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    ed.envMenu[which] = hot;
    if (hot >= 0) rl.envSel[which] = hot;
    ImGui::OpenPopup("##envpt");
  }
  if (hov && ImGui::GetIO().MouseWheel != 0) {  // (86) the tick axis' zoom
    rl.envZoom[which] = std::clamp(rl.envZoom[which] * (ImGui::GetIO().MouseWheel > 0 ? 0.8f : 1.25f), 0.25f, 8.0f);
    ed.envSpan[which] = 0;
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
  }
  if (ImGui::BeginPopup("##envpt")) {
    const int i = ed.envMenu[which];
    if (i >= 0 && i < env.count) {
      if (ImGui::MenuItem(i18n::tr("Sustain point"), nullptr, (env.flags & trk::kEnvSustain) && env.sustain == i)) opEnvSustain(a, t, pan, i, &e);
      if (ImGui::MenuItem(i18n::tr("Loop start"), nullptr, (env.flags & trk::kEnvLoop) && env.loopStart == i)) opEnvLoopStart(a, t, pan, i, &e);
      if (ImGui::MenuItem(i18n::tr("Loop end"), nullptr, (env.flags & trk::kEnvLoop) && env.loopEnd == i)) opEnvLoopEnd(a, t, pan, i, &e);
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Delete point"), nullptr, false, i > 0 && env.count > 2)) opEnvPointDelete(a, t, pan, i, &e);
    } else {
      if (ImGui::MenuItem(i18n::tr("Add a point here"), nullptr, false, env.count < trk::kEnvPoints)) {
        const int j = opEnvPointAdd(a, t, pan, toTicks(m.x), toLevel(m.y), &e);
        if (j >= 0) rl.envSel[which] = j;
      }
    }
    ImGui::EndPopup();
  }
  rl.envSel[which] = gl::clampSafe(rl.envSel[which], 0, std::max(0, env.count - 1));
  for (int i = 0; i < env.count; ++i) {
    const ImVec2 q = pt(i);
    const bool hi = i == hot || i == ed.envDrag[which];
    const bool sel = i == rl.envSel[which];
    if (sel) dl->AddCircle(q, cv.d(6.5f), cv.c.textHi, 0, 1.25f);
    dl->AddCircleFilled(q, hi ? cv.d(5.0f) : cv.d(3.5f), hi ? cv.c.textHi : line);
  }
  // Detail on point: the hovered or dragged point's values beside it.
  {
    const int i = ed.envDrag[which] >= 0 ? ed.envDrag[which] : hot;
    if (i >= 0 && i < env.count) {
      char b[96];
      std::snprintf(b, sizeof b, pan ? "point %d  tick %d  pan %d" : "point %d  tick %d  level %d", i + 1, static_cast<int>(env.x[static_cast<size_t>(i)]),
                    static_cast<int>(env.y[static_cast<size_t>(i)]) - (pan ? 32 : 0));
      ImGui::PushFont(app().fontMono, cv.font(lg::kFCap));
      const ImVec2 ts = ui::TextSizeExact(b);
      const ImVec2 q = pt(i);
      float bx = q.x + cv.d(10.0f);
      if (bx + ts.x + cv.d(10.0f) > p1.x) bx = q.x - cv.d(10.0f) - ts.x - cv.d(10.0f);
      const float by = gl::clampSafe(q.y - ts.y * 0.5f - cv.d(3.0f), p0.y + 2.0f, p1.y - ts.y - cv.d(8.0f));
      dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + ts.x + cv.d(10.0f), by + ts.y + cv.d(6.0f)), cv.c.fieldBg, cv.d(3.0f));
      dl->AddRect(ImVec2(bx, by), ImVec2(bx + ts.x + cv.d(10.0f), by + ts.y + cv.d(6.0f)), cv.c.onBorder, cv.d(3.0f));
      dl->AddText(ImVec2(bx + cv.d(5.0f), by + cv.d(3.0f)), cv.c.textHi, b);
      ImGui::PopFont();
    }
  }
  if (hov) {
    a.setHint(hot >= 0 ? i18n::tr("Drag to move, double-click to delete, right-click: sustain and loop. Wheel: zoom the ticks")
                       : i18n::tr("Click to add a point (12 at most). Right-click: add here. Wheel: zoom the ticks"));
  }
  {
    pui::DevPoints dp{gx0, gy0, gx1, gy1, span, {}, ed.envDrag[which], hot, 0, {}};
    for (int i = 0; i < env.count; ++i) dp.pts.push_back({static_cast<double>(env.x[static_cast<size_t>(i)]), env.y[static_cast<size_t>(i)] / 64.0, 0});
    pui::devPointsSet(pan ? "tsam.env.pan" : "tsam.env.vol", dp);
  }
  y += gh + kGap;
  // The steppers: point, tick, value, sustain, loop start, loop end; Add, Delete.
  const int sel = rl.envSel[which];
  const bool any = env.count > 0;
  const float sw = (w - 7 * kGap) / 8.0f;
  const int big = ImGui::GetIO().KeyShift ? 10 : 1;
  {
    static const char* caps[] = {"Point", C_("tracker time", "Tick"), "Level", "Sustain", "Loop from", "Loop to"};
    for (int i = 0; i < 6; ++i) caption(cv, x + (sw + kGap) * static_cast<float>(i), y, i == 2 && pan ? "Place" : caps[i]);
  }
  y += kCapH;
  float sx = x;
  char b[48];
  std::snprintf(b, sizeof b, "%d", any ? sel + 1 : 0);
  if (const int s = stepper(cv, "##pt", sx, y, sw, kR, b, any && sel > 0, any && sel + 1 < env.count, "The selected point (Tab: the other envelope)", any))
    rl.envSel[which] = sel + s, rl.envFocus = which;
  sx += sw + kGap;
  std::snprintf(b, sizeof b, "%d", any ? static_cast<int>(env.x[static_cast<size_t>(sel)]) : 0);
  if (const int s = stepper(cv, "##tick", sx, y, sw, kR, b, any && sel > 0, any && sel > 0, "The point's tick (Shift: by 10; the first point stays at 0)", any))
    opEnvPointMove(a, t, pan, sel, env.x[static_cast<size_t>(sel)] + s * big, env.y[static_cast<size_t>(sel)], &e);
  if (any && sel > 0)
    valueMenu("##tickm", cv.p(sx, y), cv.p(sx + sw, y + kR), i18n::tr("Point tick"), env.x[static_cast<size_t>(sel)], 0, 65535, kNoDefault,
              [&](long v) { opEnvPointMove(a, t, pan, sel, static_cast<int>(v), env.y[static_cast<size_t>(sel)], &e); });
  sx += sw + kGap;
  std::snprintf(b, sizeof b, "%d", any ? static_cast<int>(env.y[static_cast<size_t>(sel)]) - (pan ? 32 : 0) : 0);
  if (const int s = stepper(cv, "##lvl", sx, y, sw, kR, b, any && env.y[static_cast<size_t>(sel)] > 0, any && env.y[static_cast<size_t>(sel)] < (pan ? 63 : 64),
                            pan ? "The point's place (Shift: by 10)" : "The point's level (Shift: by 10)", any))
    opEnvPointMove(a, t, pan, sel, env.x[static_cast<size_t>(sel)], gl::clampSafe(env.y[static_cast<size_t>(sel)] + s * big, 0, pan ? 63 : 64), &e);
  if (any)
    valueMenu("##lvlm", cv.p(sx, y), cv.p(sx + sw, y + kR), pan ? i18n::tr("Point place (0 to 63)") : i18n::tr("Point level"), env.y[static_cast<size_t>(sel)], 0,
              pan ? 63 : 64, pan ? 32 : 64, [&](long v) { opEnvPointMove(a, t, pan, sel, env.x[static_cast<size_t>(sel)], static_cast<int>(v), &e); });
  sx += sw + kGap;
  const bool sus = (env.flags & trk::kEnvSustain) != 0, lp = (env.flags & trk::kEnvLoop) != 0;
  std::snprintf(b, sizeof b, "%s", sus ? std::to_string(env.sustain + 1).c_str() : "-");
  if (const int s = stepper(cv, "##sus", sx, y, sw, kR, b, any && (!sus || env.sustain > 0), any && (!sus || env.sustain + 1 < env.count),
                            "The sustain point (sets it and switches Sustain on)", any))
    opEnvSustain(a, t, pan, sus ? gl::clampSafe(env.sustain + s, 0, env.count - 1) : sel, &e);
  sx += sw + kGap;
  std::snprintf(b, sizeof b, "%s", lp ? std::to_string(env.loopStart + 1).c_str() : "-");
  if (const int s = stepper(cv, "##ls", sx, y, sw, kR, b, any && (!lp || env.loopStart > 0), any && (!lp || env.loopStart + 1 < env.count),
                            "The loop's first point (sets it and switches Loop on)", any))
    opEnvLoopStart(a, t, pan, lp ? gl::clampSafe(env.loopStart + s, 0, env.count - 1) : sel, &e);
  sx += sw + kGap;
  std::snprintf(b, sizeof b, "%s", lp ? std::to_string(env.loopEnd + 1).c_str() : "-");
  if (const int s = stepper(cv, "##le", sx, y, sw, kR, b, any && (!lp || env.loopEnd > 0), any && (!lp || env.loopEnd + 1 < env.count),
                            "The loop's last point (sets it and switches Loop on)", any))
    opEnvLoopEnd(a, t, pan, lp ? gl::clampSafe(env.loopEnd + s, 0, env.count - 1) : sel, &e);
  sx += sw + kGap;
  {
    int px = 0, py = 0;
    const bool room = env.count < trk::kEnvPoints && envPointAfter(env, pan, sel, &px, &py);
    if (rbutton(cv, "##add", sx, y, sw, kR, "Add point", room, "A point after the selected one (Insert)")) {
      const int j = opEnvPointAdd(a, t, pan, px, py, &e);
      if (j >= 0) rl.envSel[which] = j;
      rl.envFocus = which;
    }
  }
  sx += sw + kGap;
  if (rbutton(cv, "##del", sx, y, sw, kR, "Delete point", any && sel > 0 && env.count > 2, "Delete the selected point (Delete; never the first)")) {
    opEnvPointDelete(a, t, pan, sel, &e);
    rl.envSel[which] = std::max(0, sel - 1);
  }
  ImGui::PopID();
  if (pan) reach({87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98});
  else reach({75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86});
}

void keyMapCard(App& a, const PluginTarget& t, const Canvas& cv, Ed& ed, Rail& rl, Edit& e, const InstrumentAux& inst, int entry, float y0, float h) {
  lg::card(cv, "keymap", kMidX, y0, kMidW, h, "KEY MAP", 0, nullptr);
  const float x = kMidX + kP, w = kMidW - 2 * kP;
  const bool canMap = hasSample(e, entry);
  {
    const float bw = 150.0f, by = y0 + 4.0f;
    if (rbutton(cv, "##tshear", x + w - bw, by, bw, kR, "Hear the sample", canMap, "The entry at its root key (Alt+click a key: the sample that key plays)"))
      startPreview(a, t, e, inst, entry);
    if (rbutton(cv, "##tsevery", x + w - 2 * bw - kGap, by, bw, kR, "Every key: this one", canMap, "Every key plays the picked entry"))
      opMapKeys(a, t, 0, 95, entry, &e);
    lg::text(cv, app().fontMono, lg::kFCap, x + 80.0f, y0 + 12.0f, cv.c.textFaint, "C0 to B7");
  }
  const float ky = y0 + kT + 12.0f, kh = h - kT - 12.0f - kP;
  const ImVec2 p0 = cv.p(x, ky), p1 = cv.p(x + w, ky + kh);
  const float kw = (p1.x - p0.x) / 96.0f;
  ImDrawList* dl = cv.dl;
  // Octave names over the keys.
  ImGui::PushFont(app().fontMono, cv.font(9.5f));
  for (int o = 0; o < 8; ++o) dl->AddText(ImVec2(p0.x + kw * static_cast<float>(o * 12) + 1.0f, p0.y - cv.d(13.0f)), cv.c.textFaint, ("C" + std::to_string(o)).c_str());
  ImGui::PopFont();
  ImGui::SetCursorScreenPos(p0);
  ImGui::InvisibleButton("##tskeys", ImVec2(p1.x - p0.x, p1.y - p0.y));
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Sample of each key"));  // K-475
  const bool hov = ImGui::IsItemHovered();
  const ImVec2 m = ImGui::GetIO().MousePos;
  const int under = gl::toIntClamped((m.x - p0.x) / kw, 0, 95);
  const bool alt = ImGui::GetIO().KeyAlt;
  if (ImGui::IsItemActivated()) {
    if (alt) {  // (73) Alt+click: the sample this key plays, at its root
      const int slot = e.text.def.keymap[static_cast<size_t>(under)] & 15;
      if (hasSample(e, slot)) startPreview(a, t, e, inst, slot);
      rl.keyAud = under;
    } else if (canMap) {
      ed.keyFrom = ed.keyTo = under;
    }
  }
  const bool sounding = ImGui::IsItemActive() && !alt && rl.keyAud < 0 && ImGui::IsItemVisible() && editorFocused();
  keyglide::follow(a, t.isChannel() ? t.owner : kNoId, sounding, stripKeyPitch(under), ed.keyHeld, 100.0f / 127.0f);
  keyglide::devNoteStrip("tracker", p0, p1, stripKeyPitch(0), p0.x, kw, ed.keyHeld);  // (as the classic editor's strip: key_glide_app)
  if (ImGui::IsItemActive() && ed.keyFrom >= 0) ed.keyTo = under;
  if (ImGui::IsItemDeactivated()) {
    if (ed.keyFrom >= 0) opMapKeys(a, t, ed.keyFrom, ed.keyTo, entry, &e);
    ed.keyFrom = ed.keyTo = -1;
    rl.keyAud = -1;
  }
  if (!ImGui::IsItemActive() && ed.keyFrom >= 0) ed.keyFrom = ed.keyTo = -1;
  const int lo = std::min(ed.keyFrom, ed.keyTo), hi = std::max(ed.keyFrom, ed.keyTo);
  const bool builtin = inst.builtin > 0 && sampleCount(e) == 0;
  for (int n = 0; n < 96; ++n) {
    const int pc = n % 12;
    const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
    const ImVec2 a0(p0.x + kw * static_cast<float>(n), p0.y), a1(p0.x + kw * static_cast<float>(n + 1) - 1.0f, p1.y);
    const bool picking = ed.keyFrom >= 0 && n >= lo && n <= hi;
    const int slot = picking ? entry : builtin ? 0 : e.text.def.keymap[static_cast<size_t>(n)] & 15;
    const bool has = builtin || hasSample(e, slot);
    const ImU32 face = black ? (cv.c.dark ? pal().surface900 : theme::mix(pal().surface700, pal().ink, 0.55f))
                             : (cv.c.dark ? theme::mix(pal().surface600, pal().paper, 0.55f) : pal().paper);
    dl->AddRectFilled(a0, ImVec2(a1.x, a1.y - cv.d(7.0f)), face, cv.d(1.5f));
    if (has) dl->AddRectFilled(ImVec2(a0.x, a1.y - cv.d(6.0f)), a1, slotColour(slot, picking ? 255 : 230), cv.d(1.0f));
    else dl->AddRectFilled(ImVec2(a0.x, a1.y - cv.d(6.0f)), a1, cv.c.fieldBg, cv.d(1.0f));
    if (picking) dl->AddRect(a0, a1, cv.c.hot, 0, 0, 1.5f);
    const float lit = t.isChannel() ? keylight::key(a, t.owner, stripKeyPitch(n)) : 0.0f;
    if (lit > 0.001f) dl->AddRectFilled(ImVec2(a0.x, a0.y + (a1.y - a0.y) * 0.35f), ImVec2(a1.x, a1.y - cv.d(7.0f)), withAlpha(cv.c.hot, static_cast<int>(210 * lit)));
  }
  pui::devPointsSet("tsam.keys", pui::DevPoints{p0.x, p0.y, p1.x, p1.y, 96.0, {}, -1, under, 0, {}});
  if (hov) {
    char b[200];
    const int slot = builtin ? 0 : e.text.def.keymap[static_cast<size_t>(under)] & 15;
    if (builtin) std::snprintf(b, sizeof b, i18n::tr("%s plays the built-in sound"), keyName(under).c_str());
    else if (hasSample(e, slot))
      std::snprintf(b, sizeof b, i18n::tr("%s plays entry %s   Drag across keys: give them the picked entry. Alt+click: hear the sample"), keyName(under).c_str(),
                    hex2(slot + 1).c_str());
    else std::snprintf(b, sizeof b, i18n::tr("%s plays nothing   Drag across keys: give them the picked entry"), keyName(under).c_str());
    a.setHint(b);
    ImGui::SetTooltip("%s", keyName(under).c_str());
  }
  reach({73, 105, 106, 107, 108, 109});
}

void fadeVibratoCard(App& a, const PluginTarget& t, const Canvas& cv, Edit& e, float y0, float h) {
  trk::InstrumentDef& d = e.text.def;
  char note[96];
  if (d.fadeout > 0)
    std::snprintf(note, sizeof note, "%s",
                  i18n::pluralf(32768 / d.fadeout, "fadeout %d tick  \xC2\xB7  vibrato from tick %d", "fadeout %d ticks  \xC2\xB7  vibrato from tick %d", 32768 / d.fadeout, d.vibSweep).c_str());
  else
    std::snprintf(note, sizeof note, i18n::tr("no fadeout  \xC2\xB7  vibrato from tick %d"), d.vibSweep);
  lg::card(cv, "fadevib", kMidX, y0, kMidW, h, "FADE AND VIBRATO", 0, note);
  const float x = kMidX + kP, y = y0 + kT, cell = 64.0f, diam = 30.0f;
  char b[32];
  double v = d.fadeout;
  std::snprintf(b, sizeof b, "%d", d.fadeout);
  if (valueKnob(cv, "##tsfade", x + cell * 0.5f, y, diam, cell, "Fadeout", b, v, 0, 4095, 0, "How fast notes fade after the key is let go (with the volume envelope on)"))
    opInsFadeout(a, t, std::lround(v), &e);
  v = d.vibSweep;
  std::snprintf(b, sizeof b, "%d", d.vibSweep);
  if (valueKnob(cv, "##tssweep", x + cell * 1.5f, y, diam, cell, "Sweep", b, v, 0, 255, 0, "Ticks the vibrato takes to reach its depth"))
    opInsVibrato(a, t, VibField::Sweep, std::lround(v), &e);
  v = d.vibDepth;
  std::snprintf(b, sizeof b, "%d", d.vibDepth);
  if (valueKnob(cv, "##tsdepth", x + cell * 2.5f, y, diam, cell, "Depth", b, v, 0, 15, 0, "How far the auto vibrato bends the pitch"))
    opInsVibrato(a, t, VibField::Depth, std::lround(v), &e);
  v = d.vibRate;
  std::snprintf(b, sizeof b, "%d", d.vibRate);
  if (valueKnob(cv, "##tsrate", x + cell * 3.5f, y, diam, cell, "Rate", b, v, 0, 63, 0, "How fast the auto vibrato swings"))
    opInsVibrato(a, t, VibField::Rate, std::lround(v), &e);
  // The shape: four glyph buttons.
  const float sx = x + 4 * cell + kG, sbw = 34.0f;
  caption(cv, sx, y, "Shape");
  static const char* shapeHints[] = {"Sine", "Square", "Ramp up", "Ramp down"};
  for (int s = 0; s < 4; ++s) {
    const float bx = sx + (sbw + 4.0f) * static_cast<float>(s), by = y + kCapH;
    const ImVec2 q0 = cv.p(bx, by), q1 = cv.p(bx + sbw, by + kR);
    ImGui::SetCursorScreenPos(q0);
    ImGui::PushID(s);
    const bool clicked = ImGui::InvisibleButton(shapeHints[s], ImVec2(q1.x - q0.x, q1.y - q0.y));
    const bool hv = ImGui::IsItemHovered();
    ImGui::PopID();
    if (clicked && d.vibType != s) opInsVibShape(a, t, s, &e);
    const bool on = d.vibType == s;
    lg::face(cv, q0, q1, on, hv, 0);
    const ImU32 gc = on ? cv.c.hot : hv ? cv.c.text : cv.c.textDim;
    const float gx0 = q0.x + cv.d(8), gx1 = q1.x - cv.d(8), gyc = (q0.y + q1.y) * 0.5f - cv.d(1), ga = cv.d(5);
    if (s == 0) {
      ImVec2 pts[17];
      for (int i = 0; i <= 16; ++i) pts[i] = ImVec2(gx0 + (gx1 - gx0) * i / 16.0f, gyc - std::sin(i / 16.0f * 6.2831853f) * ga);
      dl_polyline(cv.dl, pts, 17, gc);
    } else if (s == 1) {
      const ImVec2 pts[6] = {ImVec2(gx0, gyc + ga), ImVec2(gx0, gyc - ga), ImVec2((gx0 + gx1) * 0.5f, gyc - ga), ImVec2((gx0 + gx1) * 0.5f, gyc + ga),
                             ImVec2(gx1, gyc + ga), ImVec2(gx1, gyc - ga)};
      dl_polyline(cv.dl, pts, 6, gc);
    } else if (s == 2) {
      const ImVec2 pts[4] = {ImVec2(gx0, gyc + ga), ImVec2((gx0 + gx1) * 0.5f, gyc - ga), ImVec2((gx0 + gx1) * 0.5f, gyc + ga), ImVec2(gx1, gyc - ga)};
      dl_polyline(cv.dl, pts, 4, gc);
    } else {
      const ImVec2 pts[4] = {ImVec2(gx0, gyc - ga), ImVec2((gx0 + gx1) * 0.5f, gyc + ga), ImVec2((gx0 + gx1) * 0.5f, gyc - ga), ImVec2(gx1, gyc + ga)};
      dl_polyline(cv.dl, pts, 4, gc);
    }
    if (hv) a.setHint(std::string(i18n::tr("Auto vibrato shape: ")) + i18n::tr(shapeHints[s]));
    lg::geo("btn", shapeHints[s], bx, by, sbw, kR);
  }
  // The release curve (fadeout after the key is let go) and the vibrato over time, from the engine's maths.
  const float gxA = sx + 4 * (sbw + 4.0f) + kG, gw = (x + kMidW - 2 * kP - gxA - kG) * 0.5f, gy = y, gh = h - kT - kP;
  {
    const auto [q0, q1] = dusk::well(cv, gxA, gy, gw, gh);
    const float rx = q0.x + (q1.x - q0.x) * 0.25f;
    const int ticks = d.fadeout > 0 ? std::max(1, 32768 / d.fadeout) : 0;
    const float span = static_cast<float>(std::max(64, ticks + 16));
    std::vector<ImVec2> pts;
    pts.push_back(ImVec2(q0.x + 4, q0.y + 8));
    pts.push_back(ImVec2(rx, q0.y + 8));
    if (ticks > 0) {
      const float ex = std::min(q1.x - 4, rx + (q1.x - 4 - rx) * static_cast<float>(ticks) / span);
      pts.push_back(ImVec2(ex, q1.y - 6));
      pts.push_back(ImVec2(q1.x - 4, q1.y - 6));
    } else {
      pts.push_back(ImVec2(q1.x - 4, q0.y + 8));
    }
    dusk::fillUnder(cv.dl, pts.data(), static_cast<int>(pts.size()), q1.y - 6, cv.c.hot, 0.20f, 0.02f);
    dusk::glowPoly(cv.dl, pts.data(), static_cast<int>(pts.size()), cv.c.hot, 1.5f, cv.c.dark);
    dusk::dashedLine(cv.dl, ImVec2(rx, q0.y + 4), ImVec2(rx, q1.y - 4), cv.c.textFaint);
    ImGui::PushFont(app().fontMono, cv.font(9.5f));
    cv.dl->AddText(ImVec2(rx + 4, q0.y + 12), cv.c.textFaint, i18n::tr("release"));
    ImGui::PopFont();
  }
  {
    const auto [q0, q1] = dusk::well(cv, gxA + gw + kG, gy, gw, gh);
    const float mid = (q0.y + q1.y) * 0.5f, amp = (q1.y - q0.y) * 0.5f - 6;
    const int ticksShown = 96;
    const float sweepX = q0.x + 4 + (q1.x - q0.x - 8) * std::min(1.0f, static_cast<float>(d.vibSweep) / ticksShown);
    std::vector<ImVec2> pts;
    for (int i = 0; i <= 192; ++i) {
      const float tk = ticksShown * i / 192.0f;
      const float ramp = d.vibSweep > 0 ? std::min(1.0f, tk / static_cast<float>(d.vibSweep)) : 1.0f;
      const float ph = std::fmod(tk * d.vibRate / 256.0f, 1.0f);
      float wv = 0;
      if (d.vibType == 0) wv = std::sin(ph * 6.2831853f);
      else if (d.vibType == 1) wv = ph < 0.5f ? 1.0f : -1.0f;
      else if (d.vibType == 2) wv = ph * 2 - 1;
      else wv = 1 - ph * 2;
      pts.push_back(ImVec2(q0.x + 4 + (q1.x - q0.x - 8) * i / 192.0f, mid - wv * ramp * amp * (d.vibDepth / 15.0f)));
    }
    dusk::glowPoly(cv.dl, pts.data(), static_cast<int>(pts.size()), cv.c.led, 1.4f, cv.c.dark);
    if (d.vibSweep > 0) dusk::dashedLine(cv.dl, ImVec2(sweepX, q0.y + 4), ImVec2(sweepX, q1.y - 4), cv.c.textFaint);
    ImGui::PushFont(app().fontMono, cv.font(9.5f));
    cv.dl->AddText(ImVec2(q0.x + 6, q0.y + 4), cv.c.textFaint, i18n::tr("vibrato"));
    ImGui::PopFont();
  }
  reach({100, 101, 102, 103, 104});
}

// ---- the keys (the editor focused, no text typed) ----
void keys(App& a, const PluginTarget& t, Ed& ed, Rail& rl, Edit& e, const InstrumentAux& inst, int entry) {
  reach({12, 83, 84, 85, 95, 96, 97, 98, 124, 125, 126, 123});
  if (!editorFocused() || ImGui::GetIO().WantTextInput) return;
  const ImGuiIO& io = ImGui::GetIO();
  const bool ctrl = io.KeyCtrl || io.KeySuper, alt = io.KeyAlt;
  auto pressed = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); };
  const ObjectId ch = t.owner;
  // Entries: Ctrl+Alt+Up / Down every entry; Alt+Up / Down only those with a sample.
  if (alt && (pressed(ImGuiKey_UpArrow) || pressed(ImGuiKey_DownArrow))) {
    const int d = pressed(ImGuiKey_UpArrow) ? -1 : 1;
    if (ctrl) pickEntry(*ed.m, e, std::clamp(entry + d, 0, trk::kMaxSamples - 1));
    else headerStepSample(a, ch, d);
    return;
  }
  const int k = hasSample(e, entry) ? entry : -1;
  if (rl.page == 0 && k >= 0 && alt && !ctrl) {
    if (pressed(ImGuiKey_P)) startPart(a, t, inst, e, k, std::max(0, e.cuts.start[static_cast<size_t>(k)]), 0, ed.m->playNote);
    else if (pressed(ImGuiKey_Q)) stopPreview(a);
    else if (pressed(ImGuiKey_A)) headerEdit(a, ch, HeaderEdit::SelectAll);
    else if (pressed(ImGuiKey_X)) headerEdit(a, ch, HeaderEdit::Cut);
    else if (pressed(ImGuiKey_C)) headerEdit(a, ch, HeaderEdit::Copy);
    else if (pressed(ImGuiKey_V)) headerEdit(a, ch, HeaderEdit::Paste);
    else if (pressed(ImGuiKey_R)) headerEdit(a, ch, HeaderEdit::Crop);
    else if (pressed(ImGuiKey_S)) {
      const Span r = rangeOf(*ed.m, k);
      if (!r.empty()) ed.m->viewStart = r.a, ed.m->viewLen = std::max(64, r.b - r.a);
    } else if (pressed(ImGuiKey_Z) && ed.m->viewLen > 0) {
      const auto frames = static_cast<double>(inst.files[static_cast<size_t>(k)] ? inst.files[static_cast<size_t>(k)]->frames() : 0);
      const double len = std::min(frames, ed.m->viewLen * 2.0);
      ed.m->viewStart = gl::clampSafe(ed.m->viewStart - (len - ed.m->viewLen) * 0.5, 0.0, std::max(0.0, frames - len));
      ed.m->viewLen = len;
    }
  }
  if (rl.page == 0 && k >= 0 && !alt && !ctrl && pressed(ImGuiKey_Delete)) headerEdit(a, ch, HeaderEdit::Delete);
  if (rl.page == 1 && !alt && !ctrl) {
    const bool pan = rl.envFocus == 1;
    trk::Envelope& env = pan ? e.text.def.pan : e.text.def.vol;
    int& sel = rl.envSel[rl.envFocus];
    if (pressed(ImGuiKey_Tab)) rl.envFocus = 1 - rl.envFocus;
    else if (pressed(ImGuiKey_Insert)) {
      int px = 0, py = 0;
      if (envPointAfter(env, pan, sel, &px, &py)) {
        const int j = opEnvPointAdd(a, t, pan, px, py, &e);
        if (j >= 0) sel = j;
      }
    } else if (pressed(ImGuiKey_Delete) && sel > 0 && env.count > 2) {
      opEnvPointDelete(a, t, pan, sel, &e);
      sel = std::max(0, sel - 1);
    } else if (env.count > 0 && sel < env.count) {
      const int step = io.KeyShift ? 8 : 1;
      int dx = 0, dy = 0;
      if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) dx = -step;
      if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) dx = step;
      if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) dy = step;
      if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) dy = -step;
      if (dx || dy)
        opEnvPointMove(a, t, pan, sel, env.x[static_cast<size_t>(sel)] + dx, gl::clampSafe(env.y[static_cast<size_t>(sel)] + dy, 0, pan ? 63 : 64), &e);
    }
  }
}

// The confirmations: Remove (16) and To entry over a used entry.
void confirms(App& a, const PluginTarget& t, Ed& ed, Rail& rl, Edit& e) {
  if (rl.askRemove >= 0 && !ImGui::IsPopupOpen("##tsaskremove")) ImGui::OpenPopup("##tsaskremove");
  if (ImGui::BeginPopupModal("##tsaskremove", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
    const int k = rl.askRemove;
    std::string q = std::string(i18n::tr("Remove entry")) + " " + hex2(k + 1) + (k >= 0 && hasSample(e, k) ? " (" + editName(e, k) + ")" : std::string()) + "?";
    ImGui::TextUnformatted(q.c_str());
    dimCaption(i18n::tr("The sample goes out of the instrument (Undo brings it back)"));
    ImGui::Dummy(ImVec2(0, 4));
    if (ui::PrimaryButton(i18n::tr("Remove"), 96) && k >= 0) {
      stopPreview(a);
      opRemoveSample(a, t, k, &e);
      if (ed.m->selSlot == k) ed.m->selA = ed.m->selB = -1;
      ed.m->wantSlot = k;
      rl.askRemove = -1;
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine(0, 6);
    a11ykeys::startHere();
    if (ui::TextButton(i18n::tr("Cancel"), false, 96) || ::gl::keys::escapePressed()) {
      rl.askRemove = -1;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  if (rl.askReplace >= 0 && !ImGui::IsPopupOpen("##tsaskreplace")) ImGui::OpenPopup("##tsaskreplace");
  if (ImGui::BeginPopupModal("##tsaskreplace", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
    const int j = rl.askReplace;
    std::string q = std::string(i18n::tr("Replace entry")) + " " + hex2(j + 1) + (j >= 0 && hasSample(e, j) ? " (" + editName(e, j) + ")" : std::string()) +
                    " " + i18n::tr("with the range?");
    ImGui::TextUnformatted(q.c_str());
    ImGui::Dummy(ImVec2(0, 4));
    if (ui::PrimaryButton(i18n::tr("Replace"), 96) && j >= 0) {
      if (headerRegionToEntry(a, t.owner, j) >= 0) pickEntry(*ed.m, e, j);
      rl.askReplace = -1;
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine(0, 6);
    a11ykeys::startHere();
    if (ui::TextButton(i18n::tr("Cancel"), false, 96) || ::gl::keys::escapePressed()) {
      rl.askReplace = -1;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

bool editor(App& a, const PluginTarget& t, float width) {
  const Snapshot& snap = snapshot(a, t);
  if (!snap.ok) return false;
  const std::shared_ptr<const InstrumentAux> inst = snap.inst;
  const int sound = snap.sound;
  Edit e = snap.e;
  Ed& ed = edFor(t.key());
  Rail& rl = gRail[t.key()];
  if (pui::headerDrawn(t)) rl.page = std::clamp(pui::editorPage(t), 0, 1);  // B2: the header's page tabs
  tendPreview(a, t);
  if (!hasSample(e, ed.m->sel))
    for (int k = 0; k < trk::kMaxSamples; ++k)
      if (hasSample(e, k)) {
        ed.m->sel = k;
        break;
      }
  const int entry = entryOf(*ed.m, e);
  if (gDev.key != t.key() || gDev.frame < ImGui::GetFrameCount() - 2) gReach.reset();
  gDev.key = t.key();
  gDev.frame = ImGui::GetFrameCount();

  const Canvas cv = dusk::begin(std::max(width, 900.0f), kDW, kDH);
  lg::traceCanvas(cv);
  const char* openPopup = nullptr;
  pageBand(a, t, cv, ed, rl, e);
  railCards(a, t, cv, ed, rl, e, *inst, sound, entry);
  // The right column.
  const float outH = kT + kR + kG + 3 * (kCapH + kR + kG) + kCapH + kR + kP;
  outputCard(a, t, cv, kTop, outH);
  const float midiY = kTop + outH + kG, midiH = kT + kR + kG + 30.0f + 34.0f + kGap + kR + kP;
  midiCard(a, t, cv, e, midiY, midiH);
  presetCard(a, t, cv, midiY + midiH + kG, kBottom - (midiY + midiH + kG));
  // The middle: one page.
  if (rl.page == 0) {
    const float waveH = 300.0f, cardsH = kT + 34.0f + 34.0f + kP;
    waveCard(a, t, cv, ed, rl, e, *inst, sound, entry, openPopup, kTop, waveH);
    const float rowY = kTop + waveH + kG, soundW = 396.0f;
    soundCard(a, t, cv, e, *inst, entry, kMidX, rowY, soundW, cardsH);
    loopFormatCard(a, t, cv, e, *inst, entry, kMidX + soundW + kG, rowY, kMidW - soundW - kG, cardsH);
    const float toolsY = rowY + cardsH + kG;
    toolsCard(a, t, cv, ed, rl, e, *inst, entry, openPopup, toolsY, kBottom - toolsY);
  } else {
    const float envH = 186.0f, keyH = 96.0f;
    envelopeCard(a, t, cv, ed, rl, e, *inst, false, kTop, envH);
    envelopeCard(a, t, cv, ed, rl, e, *inst, true, kTop + envH + kG, envH);
    const float keyY = kTop + 2 * (envH + kG);
    keyMapCard(a, t, cv, ed, rl, e, *inst, entry, keyY, keyH);
    const float fvY = keyY + keyH + kG;
    fadeVibratoCard(a, t, cv, e, fvY, kBottom - fvY);
  }
  keys(a, t, ed, rl, e, *inst, entry);
  confirms(a, t, ed, rl, e);
  pui::editorPage(t) = rl.page;  // (a page the keys or the rail chose shows on the header's tabs too)
  dusk::end(cv);
  // The valued edits' boxes (Volume, Resample, Echo, Mix in, Loop fade) and the Effects box.
  if (openPopup) ImGui::OpenPopup(openPopup);
  const int k = hasSample(e, entry) ? entry : -1;
  if (k >= 0) editPopups(a, t, ed, e, *inst, k);
  if (t.isChannel()) trackereditors::pluginWindowBoxes(a, t.owner);
  return true;
}

// ---- dev ----
bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args) {
  if (cmd != "tsam") return false;
  const std::string op = args.empty() ? "dump" : args[0];
  const int frame = ImGui::GetFrameCount();
  const PluginTarget t{a.settingsChannel, -1};
  if (op == "reach") {
    if (args.size() > 1 && args[1] == "reset") {
      gReach.reset();
      return true;
    }
    std::string s;
    for (size_t i = 1; i < gReach.size(); ++i)
      if (gReach.test(i)) s += " " + std::to_string(i);
    std::printf("tsam reach frame %d:%s\n", frame, s.c_str());
    std::fflush(stdout);
    return true;
  }
  const PluginState* st = t.state(a.doc.song());
  if (!st || st->type != trk::kInstrumentType) {
    std::printf("tsam frame %d: none\n", frame);
    std::fflush(stdout);
    return true;
  }
  const Edit e = readEdit(st->data, soundOf(*st));
  Memory& m = memory(t.key());
  Rail& rl = gRail[t.key()];
  if (op == "page" && args.size() > 1) {
    rl.page = args[1] == "instrument" ? 1 : 0;
    pui::editorPage(t) = rl.page;  // B2: under the plugin header the page comes from the header's tabs
    return true;
  }
  const int entry = std::clamp(m.wantSlot >= 0 && !hasSample(e, m.wantSlot) ? m.wantSlot : m.sel, 0, trk::kMaxSamples - 1);
  const trk::SampleDef& sd = e.text.def.samples[static_cast<size_t>(entry)];
  const trk::InstrumentDef& d = e.text.def;
  std::string map;
  for (int n = 0; n < 96; ++n) map += "0123456789ABCDEF"[d.keymap[static_cast<size_t>(n)] & 15];
  std::string taps;
  const auto inst = instrumentFor(*st);
  if (inst) {
    TapVoice v[kTapVoices];
    const int n = readPlayTap(inst.get(), v, kTapVoices);
    for (int i = 0; i < n; ++i)
      taps += " " + std::to_string(v[i].slot) + ":" + std::to_string(v[i].pos) + ":" + std::to_string(v[i].note) + ":" + std::to_string(v[i].volTick) + ":" +
              std::to_string(v[i].panTick);
  }
  const Span r = rangeOf(m, entry);
  std::printf("tsam frame %d tag %s: drawn %d page %d entry %d used %d loop %d %d %d start %d end %d range %d %d view %.0f %.0f vol [%s] volflags %d sus %d "
              "loopa %d loopb %d pan [%s] panflags %d map %s fade %d vib %d %d %d %d smp %d %d %d %d bits %d back %d midi %d %d %d %d %d taps%s pos %zu undo \"%s\"\n",
              frame, args.size() > 1 ? args[1].c_str() : "-", frame - gDev.frame <= 2 ? 1 : 0, rl.page, entry, hasSample(e, entry) ? 1 : 0, sd.loop, sd.loopStart, sd.loopLength,
              e.cuts.start[static_cast<size_t>(entry)], e.cuts.end[static_cast<size_t>(entry)], r.empty() ? -1 : r.a, r.empty() ? -1 : r.b, m.viewStart, m.viewLen,
              envText(d.vol).c_str(), d.vol.flags, d.vol.sustain, d.vol.loopStart, d.vol.loopEnd, envText(d.pan).c_str(), d.pan.flags, map.c_str(), d.fadeout,
              d.vibType, d.vibSweep, d.vibDepth, d.vibRate, sd.volume, static_cast<int>(sd.pan) - 128, sd.finetune, sd.relNote,
              e.eightBit[static_cast<size_t>(entry)] ? 8 : 16, sd.reverse ? 1 : 0, e.midi.on ? 1 : 0, e.midi.channel, e.midi.program, e.midi.bend, e.midi.mute ? 1 : 0,
              taps.c_str(), a.doc.history().position(), a.doc.history().canUndo() ? a.doc.history().undoLabel().c_str() : "");
  std::fflush(stdout);
  return true;
}

}  // namespace rail

bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args) { return rail::devCommand(a, cmd, args); }
