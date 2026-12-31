// Terrace's editor (gl.terrace), "Columns": everything on one two-column grid, nothing behind a tab.
// - Top bar: the preset, Bands, Smooth, Output, Undo and Mix.
// - Left column: the Crossover, one card per band (name and range, S / M / Gain, the lane picker,
//   the lane, Steps and Size, Swing / Depth / Curve), and a footer card with Patterns and the Chain,
//   then Draw, Length and Slope.
// - Right column: Modulation (LFO 1, LFO 2, the Follower: each a draggable source chip), Routes
//   and the Sidechain.
// Every control is a real widget on the real state: the knobs are the parameters (drag, drop a source
// on them for a route), the lanes draw and right-click with the same undo steps, the popups are the
// editor's own (presets, steps, sizes, step menu, sources, targets, sidechain source).
// Included by terrace_ui.cpp inside its anonymous namespace (uses its file-local parts).

namespace cols {

// The look from theme roles only (dark and light alike): family surfaces, the band and source
// colours from the role table (litRole deepens them on light faces).
Look look() {
  Look L;
  const theme::Palette& P = theme::pal();
  const dusk::Palette D = dusk::colors();
  L.dark = P.dark;
  L.top = P.chrome, L.win = P.surface900, L.panel = D.cardTop, L.well = P.well, L.field = P.field, L.line = P.line, L.line2 = P.lineStrong;
  L.btn = P.surface700, L.seg = P.surface900, L.text = P.text, L.dim = P.textDim, L.faint = P.textFaint;
  L.knob = D.knobCapTop, L.knobTrack = D.knobRail, L.pointer = D.textHi;
  L.acc = P.hot, L.accInk = theme::contrastText(P.hot), L.led = P.led;
  const uint32_t bc[kBands] = {theme::role::kLfo[1], theme::role::kLfo[3], theme::role::kLfo[2], theme::role::kLfo[7]};
  for (int b = 0; b < kBands; ++b) L.band[b] = theme::litRole(bc[b]);
  L.lfo[0] = theme::litRole(theme::role::kLfo[0]), L.lfo[1] = theme::litRole(theme::role::kLfo[4]);
  L.fol = theme::litRole(theme::role::kLfo[6]), L.sc = theme::litRole(theme::role::kLfo[5]);
  return L;
}

constexpr float kCtl = 28, kGap = 10, kM = 12, kIn = 6;  // control height, card gap, margin, inner gap
constexpr float kFB = 12.0f, kFT = 13.5f, kFC = 10.0f, kFK = 11.0f, kFV = 10.8f;  // body, title, caption, knob label, knob value (x 1.06)
constexpr float kH = 812;  // the editor's design height (form units)

dusk::Canvas cvOf(const Ctx& c) {
  dusk::Canvas cv;
  cv.dl = c.dl;
  cv.o = c.F.o;
  cv.s = c.F.s;
  cv.c = dusk::colors();
  return cv;
}

void card(Ctx& c, const char* n, float x, float y, float w, float h, ImU32 stripe = 0, bool sel = false) {
  const dusk::Canvas cv = cvOf(c);
  dusk::card(cv, x, y, w, h, sel);
  if (stripe) c.dl->AddRectFilled(c.p(x + 1, y + 1), c.p(x + w - 1, y + 3.5f), stripe, c.s(5), ImDrawFlags_RoundCornersTop);
  (void)n;
}
std::string caps(const char* s) {
  std::string up = tr(s);
  up = i18n::upper(up);
  return up;
}
// K-545: a band's and a route target's name in the interface language (terrace_info.cpp keeps the English ones).
const char* bandText(int band, int bands) {
  static const char* const four[kBands] = {C_("frequency band", "Low"), C_("frequency band", "Low mid"), C_("frequency band", "High mid"), C_("frequency band", "High")};
  if (bands == 3 && band == 1) return tr(C_("frequency band", "Mid"));
  if (bands == 3 && band == 2) band = 3;
  return tr(four[std::clamp(band, 0, kBands - 1)]);
}
std::string bandCapsText(int band, int bands) { return i18n::upper(bandText(band, bands)); }
std::string targetBand(int target, int bands) {
  const int b = (target - TgBand0) / TbCount;
  char four[32];
  std::snprintf(four, sizeof four, tr("Band %d"), 4);
  return bands == 3 && b == 3 ? std::string(four) : std::string(bandText(b, bands));
}
const char* targetWords(int k) {
  static const char* const w[TbCount] = {i18n::N_("%s depth"), i18n::N_("%s cutoff depth"), i18n::N_("%s pan depth"), i18n::N_("%s step size"),
                                         i18n::N_("%s swing"), i18n::N_("%s gain"),         i18n::N_("%s cutoff"),    i18n::N_("%s pan")};
  return w[k];
}
std::string targetText(int target, int bands) {
  if (target <= TgNone || target >= TgCount || target >= TgSplit1) return tr(targetName(target, bands).c_str());
  return keycaps::fill(targetWords((target - TgBand0) % TbCount), {targetBand(target, bands)});
}
// What the route moves, without its band ("cutoff depth"): the band stands on a line of its own.
std::string targetPart(int target) {
  std::string s = keycaps::fill(targetWords((target - TgBand0) % TbCount), {std::string()});
  s.erase(0, s.find_first_not_of(" :\xC2\xA0"));
  return s;
}
// A caps caption vertically centred in [y, y + h); returns its width.
float cap(Ctx& c, float x, float y, float h, const char* s, ImU32 col = 0) {
  const std::string u = caps(s);
  textV(c, fMonoBold(), kFC, x, y, h, col ? col : c.L.faint, u.c_str(), 0.4f, kFB);
  return textSize(c, fMonoBold(), kFC, u.c_str(), 0.4f).x;
}
float capW(const Ctx& c, const char* s) { return textSize(c, fMonoBold(), kFC, caps(s).c_str(), 0.4f).x; }
void title(Ctx& c, float x, float y, const char* t, const char* note = nullptr, float right = 0) {
  textV(c, fBold(), kFT, x, y, kCtl, dusk::colors().textHi, tr(t), 0, kFB);
  if (note && *note && right > 0) textV(c, fMono(), 10.5f, right - textSize(c, fMono(), 10.5f, note).x, y, kCtl, c.L.faint, note, 0, kFB);
}

// A switch face of the family (lit: tinted, bottom bar in `tone`).
bool sw(Ctx& c, const char* id, float x, float y, float w, float h, const char* label, bool on, ImU32 tone = 0, const char* hint = nullptr, bool led = false,
        float pt = kFB, ParamId pid = {}) {
  if (led) {  // K-542 (user 2026-12-17): an [Off | On] pair beside the name, no LED dot (true: the caller flips the state)
    dusk::OnOffOpts o;
    o.accent = tone ? tone : c.L.acc, o.fontPt = pt * kTextScale;
    o.textTop = &rowTopPx;  // the name and the words on the row's baseline (textV's rule)
    const bool hasPid = pid.owner != kNoId;
    const int pick = dusk::onOffDraw(cvOf(c), id, x, y, w, h, label, on, o, [&](int side) {
      // every item of the pair keeps a path: the name the parameter's own, each side its option (as dusk::onOff)
      if (hasPid) side < 0 ? pui::nameParamItem(pid) : pui::nameParamItem(pid, side);
      else if (side < 0) gsf::live::autoItem(id);
      if (ImGui::IsItemHovered() && hint) app().setHint(i18n::tr(hint));
    });
    return pick >= 0;
  }
  bool hov = false;
  const bool clicked = hit(c, id, x, y, w, h, &hov);
  if (pid.owner != kNoId) pui::nameParamItem(pid);  // (k482: a parameter's face keeps the parameter's path)
  const dusk::Canvas cv = cvOf(c);
  const ImU32 tn = tone ? tone : c.L.acc;
  const ImVec2 p0 = c.p(x, y), p1 = c.p(x + w, y + h);
  samplerui::switchFace(cv, p0, p1, on, hov, "", tn, led, pt * kTextScale);
  if (label && *label) {  // the label on the row's one baseline, lit or not (the face would lift a lit one over its bar)
    ImFont* f = on ? fBold() : fReg();
    const ImU32 tc = on ? (led ? cv.c.textHi : tn) : hov ? cv.c.text : cv.c.textDim;
    const float tw0 = textSize(c, f, pt, label).x;
    const float tx = led ? x + 15 : std::max(x + 3, x + (w - tw0) * 0.5f);
    textV(c, f, pt, tx, y, h, tc, label, 0, kFB);
  }
  if (hov && hint) c.a.setHint(hint);
  return clicked;
}
// A segmented choice; returns the clicked index or -1.
int segs(Ctx& c, const char* id, float x, float y, float w, float h, const char* const* labels, int n, int cur, ImU32 tone = 0, const char* hint = nullptr,
         bool fit = false) {
  int out = -1;
  ImGui::PushID(id);
  // `fit` (K-544, Q-16): each cell as wide as its own word (bold) and 8 px each side, the room left shared equally;
  // otherwise equal cells
  float cws[16], left = w - 2.0f * static_cast<float>(n - 1);
  for (int i = 0; i < n && i < 16; ++i) cws[i] = fit ? textSize(c, fBold(), kFB, labels[i]).x + 16.0f : 0.0f, left -= cws[i];
  float cx = x;
  for (int i = 0; i < n; ++i) {
    const float cw = (i < 16 ? cws[i] : 0.0f) + std::max(0.0f, left) / static_cast<float>(n);
    ImGui::PushID(i);
    const bool segHit = sw(c, "##s", cx, y, cw, h, labels[i], i == cur, tone, hint);
    cx += cw + 2;
    gsf::live::autoItem(id, {}, "#option:" + std::to_string(i));  // K-482 H1: <id>[#option:k]
    a11yName(a11y::Role::Radio, labels[i], {}, i == cur ? a11y::state::Selected : 0);
    if (segHit && i != cur) out = i;
    ImGui::PopID();
  }
  ImGui::PopID();
  return out;
}
void segP(Ctx& c, int k, float x, float y, float w, float h, const char* const* labels, int n, ImU32 tone = 0, bool fit = false) {
  char id[16];
  std::snprintf(id, sizeof id, "sp%d", k);
  const int p = segs(c, id, x, y, w, h, labels, n, ival(c, k), tone, nullptr, fit);
  if (p >= 0) setParam(c, k, p);
}
// A field face (dark field, text, chevron), optional caps caption inside on the left. True on a click.
bool field(Ctx& c, const char* id, float x, float y, float w, float h, const char* value, const char* inCap = nullptr, bool mono = true, ImU32 dot = 0) {
  bool hov = false;
  const bool clicked = hit(c, id, x, y, w, h, &hov);
  if (inCap) a11yName(a11y::Role::ComboBox, tr(inCap), value ? value : "");  // K-475 A8f: a list, its choice as the value
  const dusk::Palette D = dusk::colors();
  rect(c, x, y, w, h, hov ? theme::mix(D.fieldBg, D.text, 0.05f) : D.fieldBg, 4);
  rectLine(c, x, y, w, h, hov ? D.onBorder : D.fieldBorder, 4);
  float tx = x + 8;
  if (dot) c.dl->AddCircleFilled(c.p(x + 11, y + h * 0.5f), c.s(3.5f), dot, 12), tx = x + 20;
  if (inCap) tx += cap(c, tx, y, h, inCap) + 7;
  // K-539: a value wider than the field ends in an ellipsis (it was cut off mid-letter)
  ImFont* vf = mono ? fMono() : fReg();
  const float vs = mono ? 11.5f : kFB, room = x + w - 20 - tx;
  std::string shown = value ? value : "";
  if (textSize(c, vf, vs, shown.c_str()).x > room) {
    const char* ell = "\xE2\x80\xA6";
    while (!shown.empty() && textSize(c, vf, vs, (shown + ell).c_str()).x > room) {
      shown.pop_back();
      while (!shown.empty() && (static_cast<unsigned char>(shown.back()) & 0xC0) == 0x80) shown.pop_back();  // (whole UTF-8 letters)
      if (!shown.empty() && (static_cast<unsigned char>(shown.back()) & 0xC0) == 0xC0) shown.pop_back();
    }
    while (!shown.empty() && shown.back() == ' ') shown.pop_back();
    shown += ell;
  }
  c.dl->PushClipRect(c.p(x, y), c.p(x + w - 18, y + h), true);
  textV(c, vf, vs, tx, y, h, D.textHi, shown.c_str(), 0, kFB);
  c.dl->PopClipRect();
  dusk::chevronDown(c.dl, c.p(x + w - 10, y + h * 0.5f + 0.5f), c.s(3.2f), D.textDim);
  return clicked;
}
// A source chip (pill, dot, name); drag it onto a control for a route.
bool chip2(Ctx& c, const char* id, float x, float y, float w, float h, const char* label, ImU32 dot, int src) {
  bool hov = false;
  const bool clicked = hit(c, id, x, y, w, h, &hov);
  a11yName(a11y::Role::Button, label);  // K-475 A8f: a modulation source (dragged onto a knob)
  dragSource(c, src, label);
  if (hov) c.a.setHint(tr("Drag onto a knob, the size box, the gain or a split to route this source there"));
  const dusk::Palette D = dusk::colors();
  rect(c, x, y, w, h, hov ? theme::mix(D.fieldBg, dot, 0.12f) : theme::mix(D.fieldBg, dot, 0.06f), h * 0.5f);
  rectLine(c, x, y, w, h, theme::withAlpha(dot, 0.55f), h * 0.5f);
  c.dl->AddCircleFilled(c.p(x + 12, y + h * 0.5f), c.s(4), dot, 14);
  textV(c, fBold(), kFB, x + 22, y, h, D.textHi, label, 0, kFB);
  return clicked;
}
float chipW(const Ctx& c, const char* label) { return textSize(c, fBold(), kFB, label).x + 34; }

// A knob of the family on a parameter (the drag, the drop of a source, the route's reach), label
// and value under it. (cx, y): the centre's x and the knob's top.
void knob2(Ctx& c, int k, float cx, float y, float diam, ImU32 tone, const char* label, int laneShown = 0, float cellW = 64) {
  const PluginInfo* in = info();
  if (!in) return;
  const ParamDesc& d = in->params[static_cast<size_t>(k)];
  double v = val(c, k);
  const dusk::Palette D = dusk::colors();
  const ImVec2 C = c.p(cx, y + diam * 0.5f);
  const float R = c.s(diam * 0.5f);
  ImGui::PushID(k);
  ImGui::SetCursorScreenPos(ImVec2(C.x - R, C.y - R));
  ImGui::InvisibleButton("##k2", ImVec2(R * 2, R * 2));
  pui::dragParamItem(c.a, c.t.pid(k), d, v, 160.0f, false);
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const int target = targetOf(k, laneShown);
  dropTarget(c, target);
  ImGui::PopID();
  const bool bip = d.min < 0 && d.max > 0;
  const float a0 = kPi * 0.75f, a1 = kPi * 2.25f;
  const float n = std::clamp(static_cast<float>(d.toNormalized(v)), 0.0f, 1.0f), an = a0 + (a1 - a0) * n, from = bip ? kPi * 1.5f : a0;
  const float th = c.s(diam >= 34 ? 3.0f : 2.6f), rr = R - th * 0.5f;
  c.dl->PathArcTo(ImVec2(C.x, C.y + c.s(0.7f)), rr, a0, a1, 32);
  c.dl->PathStroke(D.cardSheen, 0, th);
  c.dl->PathArcTo(C, rr, a0, a1, 32);
  c.dl->PathStroke(D.knobRail, 0, th);
  if (std::fabs(an - from) > 0.015f) {
    c.dl->PathArcTo(C, rr, std::min(from, an), std::max(from, an), 32);
    c.dl->PathStroke(tone, 0, th * 0.92f);
  } else if (bip) {
    c.dl->AddCircleFilled(ImVec2(C.x + std::cos(an) * rr, C.y + std::sin(an) * rr), th * 0.55f, tone, 12);
  }
  const int route = routeOnto(c, target);
  if (route >= 0) {  // the route's reach, just outside the rail
    const double amt = val(c, routeParam(route, RtAmount));
    const float ae = a0 + (a1 - a0) * std::clamp(n + static_cast<float>(amt) * 0.5f, 0.0f, 1.0f);
    c.dl->PathArcTo(C, R + c.s(3), std::min(an, ae), std::max(an, ae), 24);
    c.dl->PathStroke(sourceColour(c.L, ival(c, routeParam(route, RtSource))), 0, std::max(1.0f, c.s(2.0f)));
  }
  const float cr = R * 0.70f;
  c.dl->AddCircleFilled(ImVec2(C.x, C.y + c.s(1.4f)), cr + c.s(0.5f), D.knobShadow, 28);
  c.dl->AddCircleFilled(C, cr, D.knobCapBot, 28);
  c.dl->AddCircleFilled(ImVec2(C.x, C.y - cr * 0.08f), cr * 0.92f, theme::mix(D.knobCapBot, D.knobCapTop, 0.65f), 28);
  c.dl->AddCircle(C, cr, hov || act ? tone : D.fieldBorder, 28, 1.0f);
  c.dl->AddLine(ImVec2(C.x + std::cos(an) * cr * 0.24f, C.y + std::sin(an) * cr * 0.24f), ImVec2(C.x + std::cos(an) * cr * 0.84f, C.y + std::sin(an) * cr * 0.84f),
                act ? tone : D.textHi, c.s(1.8f));
  if (label) {
    const std::string vs = display(c, k, v);
    const float lb = y + diam + 4 + ascent(c, fReg(), kFK);
    c.dl->PushClipRect(c.p(cx - cellW * 0.5f, y + diam), c.p(cx + cellW * 0.5f, y + diam + 36), true);
    // K-545: a name or value longer than its cell in the interface language is set a little smaller (pt "Quantidade")
    const auto fit = [&](ImFont* f, float fs, const char* t) { return fs * std::clamp((cellW - 3.0f) / std::max(1.0f, textSize(c, f, fs, t).x), 0.85f, 1.0f); };
    const float fk = fit(fReg(), kFK, label), fv = fit(fMono(), kFV, vs.c_str());
    textB(c, fReg(), fk, cx - textSize(c, fReg(), fk, label).x * 0.5f, lb, act ? c.L.acc : D.textDim, label);
    textB(c, fMono(), fv, cx - textSize(c, fMono(), fv, vs.c_str()).x * 0.5f, lb + 14, act ? D.textHi : D.text, vs.c_str());
    c.dl->PopClipRect();
  }
}
constexpr float kKT = 34;  // the label and the value under a knob

// ------------------------------------------------------------------ the top bar
void presetPopup(Ctx& c, float px, float py) {
  const PluginInfo* in = info();
  const int np = in ? static_cast<int>(in->presets.size()) : 1;
  const std::string name = c.u.presetName.empty() ? std::string(tr("Init")) : c.u.presetName;
  ImGui::SetNextWindowPos(c.p(px, py));
  if (!ImGui::BeginPopup("##presets")) return;
  ImGui::TextDisabled("%s", tr("Factory"));
  static const char* const kHeadings[] = {i18n::N_("Chops and stutters"), i18n::N_("Pumping and ducking"), i18n::N_("Triplets and odd grids"), i18n::N_("Pan and width")};
  if (ImGui::BeginTable("##ptable", 2, ImGuiTableFlags_SizingFixedFit)) {
    ImGui::TableNextColumn();
    std::string last;
    bool second = false;
    for (int i = 0; i < np; ++i) {
      const std::string g = presetGroup(in->presets[static_cast<size_t>(i)].name);
      if (!second && g == kHeadings[3]) ImGui::TableNextColumn(), second = true, last.clear();
      if (g != last && !g.empty() && g != "Start") {
        if (!last.empty()) ImGui::Spacing();
        ImGui::TextDisabled("%s", tr(g.c_str()));
      }
      last = g;
      ImGui::PushID(i);
      if (ImGui::Selectable(in->presets[static_cast<size_t>(i)].name.c_str(), c.u.lastPreset == i)) loadFactory(c, i);
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  const std::string root = presetRoot(c.a.configDir());
  const auto users = listPresets(root, kType);
  ImGui::Separator();
  ImGui::TextDisabled("%s", tr("Yours"));
  if (users.empty()) ImGui::TextDisabled("%s", tr("(none saved yet)"));
  for (const auto& e : users) {
    const std::string l = (e.folder.empty() ? e.name : e.folder + "/" + e.name) + "##u" + e.file;
    if (ImGui::Selectable(l.c_str(), c.u.lastPreset < 0 && c.u.presetName == e.name)) {
      PluginState ns;
      if (loadPreset(e.file, kType, ns)) {
        if (ns.data.empty()) ns.data = c.st.data;
        setPluginState(c.a, c.t, ns, tr("Load preset"));
        c.u.lastPreset = -1, c.u.presetName = e.name;
        pui::presetLoaded(c.t, kType, e.name);
      }
    }
  }
  ImGui::Separator();
  ImGui::SetNextItemWidth(170);
  if (c.u.saveName[0] == 0) std::snprintf(c.u.saveName, sizeof c.u.saveName, "%s", name.c_str());
  const bool enter = ImGui::InputText("##tsave", c.u.saveName, sizeof c.u.saveName, ImGuiInputTextFlags_EnterReturnsTrue);
  if (a11ytree::collecting()) a11ytree::nodeFor(ImGui::GetID("##tsave"), a11y::Role::TextField, i18n::tr("Preset name"), c.u.saveName);  // K-475
  ImGui::SameLine();
  if (ImGui::Button(tr("Save preset")) || enter) {
    const std::string clean = safePresetName(c.u.saveName);
    if (!clean.empty() && savePreset(root, c.st, clean, "Terrace")) {
      c.u.presetName = clean, c.u.lastPreset = -1;
      pui::presetLoaded(c.t, kType, clean);
      ImGui::CloseCurrentPopup();
    }
  }
  ImGui::EndPopup();
}

// The Mix field (drag it, click it for a list); Output and Smooth fields too (drag; no list).
void dragField(Ctx& c, int k, float x, float y, float w, float h, const char* inCap, bool list) {
  double v = val(c, k);
  ImGui::PushID(k);
  ImGui::SetCursorScreenPos(c.p(x, y));
  ImGui::InvisibleButton("##df", ImVec2(c.s(w), c.s(h)));
  const bool hov = ImGui::IsItemHovered() || ImGui::IsItemActive();
  const ImVec2 press = ImGui::GetIO().MouseClickedPos[0];
  pui::dragParamItem(c.a, c.t.pid(k), info()->params[static_cast<size_t>(k)], v, 200.0f, k == TrMix);
  dropTarget(c, targetOf(k, 0));
  if (list && ImGui::IsItemDeactivated()) {
    const ImVec2 m = ImGui::GetIO().MousePos;
    if (std::fabs(m.x - press.x) < 3 && std::fabs(m.y - press.y) < 3) ImGui::OpenPopup("##dfl");
  }
  const dusk::Palette D = dusk::colors();
  rect(c, x, y, w, h, hov ? theme::mix(D.fieldBg, D.text, 0.05f) : D.fieldBg, 4);
  const int route = routeOnto(c, targetOf(k, 0));
  rectLine(c, x, y, w, h, route >= 0 ? sourceColour(c.L, ival(c, routeParam(route, RtSource))) : hov ? D.onBorder : D.fieldBorder, 4);
  float tx = x + 8;
  if (inCap) tx += cap(c, tx, y, h, inCap) + 7;
  const std::string vs = display(c, k, v);
  textV(c, fMonoBold(), 11.5f, x + w - (list ? 20 : 9) - textSize(c, fMonoBold(), 11.5f, vs.c_str()).x, y, h, D.textHi, vs.c_str(), 0, kFB);
  (void)tx;
  if (list) dusk::chevronDown(c.dl, c.p(x + w - 10, y + h * 0.5f + 0.5f), c.s(3.2f), D.textDim);
  ImGui::SetNextWindowPos(c.p(x, y + h + 2));
  if (ImGui::BeginPopup("##dfl")) {
    for (int p : {100, 75, 50, 25, 0}) {
      char b[8];
      std::snprintf(b, sizeof b, "%d%%", p);
      if (ImGui::Selectable(b, std::lround(v * 100) == p)) setParam(c, TrMix, p / 100.0);
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

// B2: the bar's preset box (kPresetW from x0) and Terrace's own switches (Bands, Smooth, Output, Undo, Mix:
// kSwitchesW from x0), on the bar's row (y 12, kCtl tall). The plugin header draws them on its row; the bar
// (an editor drawn alone) at their places.
constexpr float kPresetW = 320;
float switchesW(Ctx& c) { return capW(c, "Bands") + 8 + 80 + 18 + 132 + kIn + 132 + 18 + 76 + kIn + 116; }
void presetBox(Ctx& c, float x0) {
  const dusk::Palette D = dusk::colors();
  const PluginInfo* in = info();
  const int np = in ? static_cast<int>(in->presets.size()) : 1;
  const float px = x0, pw = kPresetW, py = 12;
  rect(c, px, py, pw, kCtl, D.fieldBg, 4);
  rectLine(c, px, py, pw, kCtl, D.fieldBorder, 4);
  gl::audit::track(c.p(px, py), c.p(px + pw, py + kCtl));  // K-544: <, the name and > are one box (crowd::joined)
  bool hl = false, hr = false, hm = false;
  const bool pprevHit = hit(c, "##pprev", px, py, 28, kCtl, &hl); gsf::live::item("previousPreset"); a11yName(a11y::Role::Button, tr("Previous preset")); if (pprevHit) loadFactory(c, ((c.u.lastPreset < 0 ? 0 : c.u.lastPreset) - 1 + np) % np);
  const bool pnextHit = hit(c, "##pnext", px + pw - 28, py, 28, kCtl, &hr); gsf::live::item("nextPreset"); a11yName(a11y::Role::Button, tr("Next preset")); if (pnextHit) loadFactory(c, (c.u.lastPreset + 1) % np);
  const bool pnameHit = hit(c, "##pname", px + 28, py, pw - 56, kCtl, &hm); gsf::live::item("presetName"); a11yName(a11y::Role::ComboBox, tr("Preset"), c.u.presetName.empty() ? std::string(tr("Init")) : c.u.presetName); if (pnameHit || gDev.presetList) ImGui::OpenPopup("##presets"), gDev.presetList = false;
  ui::drawIcon(c.dl, ui::Icon::ChevronLeft, c.p(px + 14, py + kCtl * 0.5f), c.s(12), hl ? D.textHi : D.textDim);
  ui::drawIcon(c.dl, ui::Icon::Chevron, c.p(px + pw - 14, py + kCtl * 0.5f), c.s(12), hr ? D.textHi : D.textDim);
  c.dl->AddLine(c.p(px + 28, py + 5), c.p(px + 28, py + kCtl - 5), D.fieldBorder, 1.0f);
  c.dl->AddLine(c.p(px + pw - 28, py + 5), c.p(px + pw - 28, py + kCtl - 5), D.fieldBorder, 1.0f);
  const std::string name = c.u.presetName.empty() ? std::string(tr("Init")) : c.u.presetName;
  const char* origin = c.u.lastPreset >= 0 ? tr("FACTORY") : tr("YOURS");
  const float ow = textSize(c, fMono(), 10.0f, origin, 0.5f).x;
  c.dl->PushClipRect(c.p(px + 36, py), c.p(px + pw - 40 - ow, py + kCtl), true);
  textV(c, fBold(), 12.5f, px + 38, py, kCtl, hm ? D.textHi : D.text, name.c_str(), 0, kFB);
  c.dl->PopClipRect();
  textV(c, fMono(), 10.0f, px + pw - 36 - ow, py, kCtl, D.textFaint, origin, 0.5f, kFB);
  presetPopup(c, px, py + kCtl + 2);
}

void ownSwitches(Ctx& c, float x0) {
  const float py = 12;
  // right: Bands, Undo, Mix
  float x = x0 + switchesW(c) - 116;
  dragField(c, TrMix, x, py, 116, kCtl, "Mix", true);
  x -= kIn + 76;
  const bool undoHit = sw(c, "##undo", x, py, 76, kCtl, tr("Undo"), false, 0, tr("Undo the last edit")); gsf::live::item("undo"); a11yName(a11y::Role::Button, tr("Undo")); if (undoHit) c.a.doc.undo();
  {  // Smooth and Output live in the bar, beside Mix
    x -= 18 + 132;
    dragField(c, TrOutput, x, py, 132, kCtl, "Output", false);
    x -= kIn + 132;
    dragField(c, TrSmooth, x, py, 132, kCtl, C_("smoothing", "Smooth"), false);
  }
  x -= 18 + 80;
  static const char* const bl[2] = {"3", "4"};
  segP(c, TrBands, x, py, 80, kCtl, bl, 2);
  x -= 8 + capW(c, "Bands");
  cap(c, x, py, kCtl, i18n::N_("Bands"));
}

void topBar(Ctx& c) {
  const dusk::Palette D = dusk::colors();
  rect(c, 0, 0, kW, 52, theme::pal().chrome, 0);
  c.dl->AddLine(c.p(0, 51.5f), c.p(kW, 51.5f), D.cardBorder, std::max(1.0f, c.s(1)));
  const float wm = pui::wordmarkAt(c.dl, kType, c.p(kM + 2, 13), c.s(26), D.textHi) / c.F.s;
  presetBox(c, kM + 2 + std::max(wm, 120.0f) + 16);
  ownSwitches(c, kW - kM - switchesW(c));
}

// ------------------------------------------------------------------ the crossover
// The bands' edges as the sound has them (terrace_dsp.cpp): a split stands at least a third of an octave above the one
// before it, whatever automation or a preset sets.
void bandEdges(const Ctx& c, double edge[5]) {
  edge[0] = 20;
  for (int k = 0; k < 3; ++k) edge[k + 1] = std::min(20000.0, std::max(val(c, TrSplit1 + k), k > 0 ? edge[k] * 1.26 : 20.0));
  for (int b = c.bands; b < 5; ++b) edge[b] = 20000;
}
void xover(Ctx& c, float px, float py, float pw, float ph) {
  const Look& L = c.L;
  const dusk::Palette D = dusk::colors();
  card(c, "crossover", px, py, pw, ph);
  title(c, px + kM, py + 6, "Crossover", tr("drag a split to move it, click a band to select it"), px + pw - kM);
  const float wx = px + kM, wy = py + 6 + kCtl + 4, ww = pw - 2 * kM, wh = ph - (6 + kCtl + 4) - kM;
  dusk::well(cvOf(c), wx, wy, ww, wh);
  const float x0 = wx + 1, w = ww - 2, y0 = wy + 1, h = wh - 2;
  c.dl->PushClipRect(c.p(wx, wy), c.p(wx + ww, wy + wh), true);
  for (double f : {50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0})
    c.dl->AddLine(c.p(freqX(f, x0, w), y0), c.p(freqX(f, x0, w), y0 + h), D.gridSub, std::max(1.0f, c.s(1)));
  {
    constexpr int N = 128;
    float db[N];
    pui::spectrum(c.t.tap(c.a), c.t.key() ^ 0x5452ull, N, db, c.a.engine.sampleRate());
    ImVec2 pts[N];
    for (int i = 0; i < N; ++i) {
      const float yy = gl::clampSafe(h * (-std::max(-120.0f, db[i]) / 60.0f), 4.0f, h);
      pts[i] = c.p(x0 + w * static_cast<float>(i) / (N - 1), y0 + yy);
    }
    for (int i = 0; i + 1 < N; ++i) {
      const ImVec2 q[4] = {pts[i], pts[i + 1], c.p(x0 + w * static_cast<float>(i + 1) / (N - 1), y0 + h), c.p(x0 + w * static_cast<float>(i) / (N - 1), y0 + h)};
      c.dl->AddConvexPolyFilled(q, 4, theme::withAlpha(L.text, 0.08f));
    }
    c.dl->AddPolyline(pts, N, theme::withAlpha(L.text, 0.40f), 0, std::max(1.0f, c.s(1)));
  }
  const int bands = c.bands;
  double edge[5];
  bandEdges(c, edge);
  for (int b = 0; b < bands; ++b) {
    const float bx0 = freqX(edge[b], x0, w), bx1 = freqX(edge[b + 1], x0, w);
    rect(c, bx0, y0, bx1 - bx0, h, theme::withAlpha(L.band[b], b == c.u.sel ? (L.dark ? 0.17f : 0.20f) : (L.dark ? 0.06f : 0.08f)));
    rect(c, bx0 + 1, y0 + h - 4, bx1 - bx0 - 2, 4, L.band[b]);
    // (a band too narrow for its name shows none: it ran over the split lines and out of the graph)
    if (textSize(c, fBold(), 11.0f, bandCapsText(b, bands).c_str(), 1.0f).x + 8 <= bx1 - bx0)
      textC(c, fBold(), 11.0f, (bx0 + bx1) * 0.5f, y0 + 8, b == c.u.sel ? D.textHi : L.band[b], bandCapsText(b, bands).c_str(), 1.0f);
  }
  c.dl->PopClipRect();
  // The tags stay whole inside the graph and never lie on each other: near an end the line stands off its tag's middle.
  float tagX[3] = {}, tagW[3] = {};
  for (int k = 0; k < bands - 1; ++k) {
    tagW[k] = std::max(36.0f, textSize(c, fMonoBold(), 10.5f, fmtHz(edge[k + 1]).c_str()).x + 12);
    tagX[k] = std::max(freqX(edge[k + 1], x0, w) - tagW[k] * 0.5f, k == 0 ? x0 + 4 : tagX[k - 1] + tagW[k - 1] + 2);
  }
  for (int k = bands - 2; k >= 0; --k) tagX[k] = std::min(tagX[k], (k == bands - 2 ? x0 + w - 4 : tagX[k + 1] - 2) - tagW[k]);
  auto range = [&](int k, double* lo, double* hi) {  // where split k can go between its neighbours; false: it cannot move
    *lo = k == 0 ? 20.0 : edge[k] * 1.26, *hi = k == bands - 2 ? 20000.0 : edge[k + 2] / 1.26;
    return *lo < *hi;
  };
  // Each tag takes its own split, down to the graph's edge; the line's area ends above the tags, a band's beside them, so no
  // two areas lie on each other. Round a line, the nearest split; of lines on one place, the first that can move.
  const float tagY = y0 + h - 26;
  bool tagHov[3] = {}, tagAct[3] = {}, tagEnd[3] = {};
  for (int k = 0; k < bands - 1; ++k) {
    const int pk = TrSplit1 + k;
    const float sx = freqX(edge[k + 1], x0, w);
    double lo = 0, hi = 0;
    const bool free = range(k, &lo, &hi);
    float zone0 = sx - 16, zone1 = sx + 16;
    for (int o = 0; o < bands - 1; ++o) {
      const float ox = freqX(edge[o + 1], x0, w);
      if (o == k || std::fabs(ox - sx) >= 32) continue;
      double l2 = 0, h2 = 0;
      const bool oFree = range(o, &l2, &h2);
      if (std::fabs(ox - sx) < 1) {
        if ((oFree && !free) || (oFree == free && o < k)) zone1 = zone0;  // the other one has the line
      } else if (ox > sx) {
        zone1 = std::min(zone1, (sx + ox) * 0.5f);
      } else {
        zone0 = std::max(zone0, (sx + ox) * 0.5f);
      }
    }
    const bool line = zone1 > zone0 + 1;
    ImGui::PushID(pk);
    if (line) {
      ImGui::SetCursorScreenPos(c.p(tagX[k], tagY));
      ImGui::InvisibleButton("##tag", ImVec2(c.s(tagW[k]), c.s(26)));
      gsf::live::item(("splits/split[#split:" + std::to_string(k + 1) + "]/tag").c_str());  // K-482: each split's own tag
      a11ytree::mouseOnly();  // the split's own area below is the control: one name, one Tab stop
      tagHov[k] = ImGui::IsItemHovered(), tagAct[k] = ImGui::IsItemActive(), tagEnd[k] = ImGui::IsItemDeactivated();
      dropTarget(c, TgSplit1 + k);
    }
    bool overTag = false;
    for (int o = 0; o < bands - 1; ++o) overTag = overTag || (tagX[o] < zone1 && tagX[o] + tagW[o] > zone0);
    ImGui::SetCursorScreenPos(line ? c.p(zone0, y0) : c.p(tagX[k], tagY));
    ImGui::InvisibleButton("##split", line ? ImVec2(c.s(zone1 - zone0), c.s(overTag ? h - 26 : h)) : ImVec2(c.s(tagW[k]), c.s(26)));
    gsf::live::item(("splits/split[#split:" + std::to_string(k + 1) + "]").c_str());
    a11yName(a11y::Role::Slider, keycaps::fill(i18n::N_("Split %s"), {std::to_string(k + 1)}), display(c, pk, edge[k + 1]));  // K-475 A8f
    const bool act = ImGui::IsItemActive() || tagAct[k], hov = ImGui::IsItemHovered() || tagHov[k];
    if (act && free && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) {
      const float mx = (ImGui::GetIO().MousePos.x - c.F.o.x) / c.F.s;
      setParam(c, pk, gl::clampSafe(xFreq(mx, x0, w), lo, hi), true);
    }
    if (ImGui::IsItemDeactivated() || tagEnd[k]) c.a.doc.endGesture();
    if (hov || act) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
      c.a.setHint(keycaps::fill(edge[k + 1] < 1000 ? i18n::N_("Split %s: %s Hz") : i18n::N_("Split %s: %sHz"), {std::to_string(k + 1), fmtHz(edge[k + 1])}));
    }
    dropTarget(c, TgSplit1 + k);
    ImGui::PopID();
    c.dl->AddLine(c.p(sx, y0), c.p(sx, y0 + h), theme::withAlpha(D.textHi, hov || act ? 1.0f : 0.7f), std::max(1.0f, c.s(1.3f)));
    const std::string lab = fmtHz(edge[k + 1]);
    const float lx = tagX[k], lw = tagW[k], ly = y0 + h - 26, lh = 18;
    rect(c, lx, ly, lw, lh, hov || act ? L.acc : D.cardTop, 4);
    rectLine(c, lx, ly, lw, lh, hov || act ? L.acc : D.cardBorder, 4);
    // the digits' own height in the middle, not the line's
    const ImFontGlyph* g0 = fMonoBold()->GetFontBaked(c.s(10.5f * kTextScale))->FindGlyph('0');
    const float inkM = g0 ? (g0->Y0 + g0->Y1) * 0.5f / c.F.s : 0.0f;
    const float ty = g0 ? ly + lh * 0.5f - inkM : y0 + h - 25.5f;
    textC(c, fMonoBold(), 10.5f, lx + lw * 0.5f, ty, hov || act ? L.accInk : D.textHi, lab.c_str());
    if (dusk::lg::tracing()) {
      const ImVec2 t0 = c.p(lx, ly), t1 = c.p(lx + lw, ly + lh), g1 = c.p(wx, wy), g2 = c.p(wx + ww, wy + wh);
      const float iy = std::round(c.p(0, ty).y) + inkM * c.F.s;
      std::fprintf(stderr, "terracetag %d %.1f %.1f %.1f %.1f graph %.1f %.1f line %.1f ink %.2f scale %.3f hot %d\n", k, t0.x, t0.y, t1.x, t1.y, g1.x, g2.x,
                   c.p(sx, 0).x, iy, c.F.s, hov || act ? 1 : 0);
    }
  }
  for (int b = 0; b < bands; ++b) {
    const float bx0 = freqX(edge[b], x0, w), bx1 = freqX(edge[b + 1], x0, w);
    char id[16];
    std::snprintf(id, sizeof id, "##xb%d", b);
    float hx0 = b > 0 ? bx0 + 16 : bx0, hx1 = b < bands - 1 ? bx1 - 16 : bx1, hh = h;
    float in0 = hx0, in1 = hx1;
    for (int k = 0; k < bands - 1; ++k) {
      if (tagX[k] >= hx1 || tagX[k] + tagW[k] <= hx0) continue;
      if (tagX[k] + tagW[k] * 0.5f < (hx0 + hx1) * 0.5f) in0 = std::max(in0, tagX[k] + tagW[k]);
      else in1 = std::min(in1, tagX[k]);
    }
    if (in1 - in0 >= (hx1 - hx0) * 0.75f) hx0 = in0, hx1 = in1;
    else hh = h - 26;  // (tags over most of a narrow band: its area ends above them)
    const bool xbHit = hx1 > hx0 + 1 && hit(c, id, hx0, y0, hx1 - hx0, hh); if (hx1 > hx0 + 1) gsf::live::item(("bands/band[#band:" + std::to_string(b + 1) + "]/select").c_str()), a11yName(a11y::Role::Radio, bandText(b, bands), {}, b == c.u.sel ? a11y::state::Selected : 0); if (xbHit) c.u.sel = b;
    if (hx1 > hx0 + 1 && ImGui::IsItemHovered()) c.a.setHint(bandText(b, bands));  // (a narrow band shows no name in the graph)
  }
}

// ------------------------------------------------------------------ the lanes
// Band b's lane li at (x, y, w, h): today's drawing, right-click menu, Alt + wheel and undo steps,
// drawn larger: a ruler with bar numbers and the loop length, beats shaded in turn, each step a
// rounded bar with a lit cap, the step under the pointer outlined with its value.
void lane2(Ctx& c, int b, int li, float x, float y, float w, float h, int pat, bool ruler = true) {
  const Look& L = c.L;
  const dusk::Palette D = dusk::colors();
  const int mode = c.u.mode;
  const int steps = std::clamp(ival(c, laneParam(b, li, LpSteps)) + 1, 1, kSteps);
  const int cols = laneCols(c, b, li, steps);
  const double stepBeats = laneStepBeats(c, b, li);
  const bool bipolar = li == LnPan && mode == 0;
  const ImU32 col = L.band[b];
  dusk::well(cvOf(c), x, y, w, h);
  const float rh = ruler ? 17.0f : 0.0f;
  const float ix = x + 1, iw = w - 2, iy = y + 1 + rh, ih = h - 2 - rh;
  const float cw = iw / static_cast<float>(cols);
  const float mid = bipolar ? iy + ih * 0.5f : iy + ih;
  const Bank& bank = c.bank;
  auto shown = [&](int k) -> float {
    if (mode == 1) return bank.chance[pat][b][li][k] / 100.f;
    if (mode == 2) return (bank.hits[pat][b][li][k] - 1) / 3.f;
    return bank.val[pat][b][li][k];
  };
  ImGui::PushID(b * 16 + li * 4 + mode + 4000);
  ImGui::SetCursorScreenPos(c.p(x, y));
  ImGui::InvisibleButton("##steps", ImVec2(c.s(w), c.s(h)));
  gsf::live::item(("bands/band[#band:" + std::to_string(b + 1) + "]/lanes/lane[#lane:" + std::to_string(li + 1) + "]/steps").c_str());
  a11yName(a11y::Role::Image, tr("Steps"), std::string(bandText(b, c.bands)) + ", " + i18n::plural(steps, "%d step", "%d steps"));  // K-475 A8f: pointer edits
  const ImGuiID id = ImGui::GetItemID();
  const bool active = ImGui::IsItemActive(), hovered = ImGui::IsItemHovered();
  {
    pui::DevPoints d;
    const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
    d.x0 = r0.x, d.y0 = r0.y, d.x1 = r1.x, d.y1 = r1.y;
    char nm[32];
    std::snprintf(nm, sizeof nm, "terrace.lane.%d", b);
    if (li == c.u.lane[b]) pui::devPointsSet(nm, d);
  }
  const ImGuiIO& io = ImGui::GetIO();
  const ImVec2 q0 = c.p(ix, iy), q1 = c.p(ix + iw, iy + ih);
  const int under = gl::clampSafe(static_cast<int>((io.MousePos.x - q0.x) / std::max(1.0f, q1.x - q0.x) * static_cast<float>(cols)), 0, std::max(0, steps - 1));
  const bool overSteps = hovered && io.MousePos.y >= q0.y;
  c.dl->PushClipRect(c.p(x, y), c.p(x + w, y + h), true);
  const double spanBeats = cols * stepBeats;
  auto beatX = [&](double beat) { return ix + iw * static_cast<float>(beat / spanBeats); };
  for (int bt = 0; bt < spanBeats - 1e-6; ++bt)  // every other beat a shade lighter
    if (bt % 2 == 1) rect(c, beatX(bt), iy, beatX(bt + 1) - beatX(bt), ih, theme::withAlpha(D.text, L.dark ? 0.035f : 0.045f));
  if (bipolar) c.dl->AddLine(c.p(ix, mid), c.p(ix + iw, mid), D.gridLine, std::max(1.0f, c.s(1)));
  const bool menuHere = c.u.mBand == b && c.u.mLane == li && (c.u.rDrag || ImGui::IsPopupOpen("##stepmenu"));
  const int mLo = std::min(c.u.mK0, c.u.mK1), mHi = std::max(c.u.mK0, c.u.mK1);
  if (menuHere) rect(c, ix + mLo * cw, iy, (mHi - mLo + 1) * cw, ih, theme::withAlpha(L.text, 0.10f), 2);
  if (overSteps && !active) rect(c, ix + under * cw, iy, cw, ih, theme::withAlpha(col, 0.10f), 2);
  for (int k = 0; k < std::min(cols, steps); ++k) {
    const float x0 = ix + k * cw;
    const float v = shown(k);
    const int chance = bank.chance[pat][b][li][k], hits = bank.hits[pat][b][li][k];
    float yy = bipolar ? iy + ih * 0.5f - v * (ih * 0.5f - 4) : iy + ih - v * (ih - 6);
    if (mode == 2) yy = std::min(yy, iy + ih - 5);
    float op = (L.dark ? 0.30f : 0.40f) + 0.45f * std::fabs(v);
    if (mode == 0 && chance < 100) op *= 0.55f;
    const float pad = cw > 10 ? 2.0f : cw > 6 ? 1.0f : 0.6f;
    const float y0 = std::min(yy, mid), y1 = std::max(std::max(yy, mid), std::min(yy, mid) + 1);
    const ImU32 fill = theme::withAlpha(col, mode == 0 ? op : 0.75f);
    if (mode == 0 && hits > 1) {
      const float sub = (cw - 2 * pad) / static_cast<float>(hits);
      const float gap = std::max(1.5f, std::min(sub * 0.4f, 4.0f));
      for (int j = 0; j < hits; ++j) {
        rect(c, x0 + pad + sub * j, y0, std::max(1.0f, sub - gap), y1 - y0, fill, 2.0f);
        rect(c, x0 + pad + sub * j, bipolar && v < 0 ? y1 - 2 : y0, std::max(1.0f, sub - gap), 2, col, 1.0f);
      }
      if (cw >= 18 && y0 - iy >= 14) {
        char t[8];
        std::snprintf(t, sizeof t, "x%d", hits);
        textC(c, fMonoBold(), 9.5f, x0 + cw * 0.5f, y0 - 13, L.dim, t);
      }
    } else {
      rect(c, x0 + pad, y0, cw - 2 * pad, y1 - y0, fill, 2.5f);
      if (std::fabs(v) > 0.001f) rect(c, x0 + pad, bipolar && v < 0 ? y1 - 2.5f : y0, cw - 2 * pad, 2.5f, col, 1.5f);  // the lit cap
    }
    if (mode == 0 && chance < 100) c.dl->AddCircleFilled(c.p(x0 + cw * 0.5f, iy + 6), c.s(std::min(2.4f, cw * 0.25f)), L.acc, 10);
    if (mode != 0 && cw >= 14 && (mode == 1 ? chance < 100 : hits > 1)) {
      char t[8];
      std::snprintf(t, sizeof t, "%d", mode == 1 ? chance : hits);
      textC(c, fMono(), 9.5f, x0 + cw * 0.5f, std::max(iy + 2, y0 - 14), L.dim, t);
    }
  }
  if (steps < cols) {
    const float xe = ix + steps * cw;
    rect(c, xe, iy, ix + iw - xe, ih, theme::withAlpha(D.wellBg, 0.78f));
    for (float hx = xe + 6; hx < ix + iw + ih; hx += 9)  // hatched: these steps do not play
      c.dl->AddLine(c.p(hx, iy), c.p(hx - std::min(ih, hx - xe), iy + std::min(ih, hx - xe)), theme::withAlpha(D.text, 0.06f), 1.0f);
    c.dl->AddLine(c.p(xe, iy), c.p(xe, iy + ih), L.acc, std::max(1.0f, c.s(1.5f)));
  }
  for (int bt = 1; bt < spanBeats - 1e-6; ++bt)
    if (bt % 4 == 0) c.dl->AddLine(c.p(beatX(bt), iy), c.p(beatX(bt), iy + ih), D.gridLine, std::max(1.0f, c.s(1)));
  if (rh > 0) {
    const float ry = y + 1;
    rect(c, ix, ry, iw, rh, theme::withAlpha(D.cardBot, 0.85f), 3, ImDrawFlags_RoundCornersTop);
    c.dl->AddLine(c.p(ix, ry + rh), c.p(ix + iw, ry + rh), D.wellBorder, 1.0f);
    std::string rd = laneReadout(c, b, li);
    if (overSteps) {  // the step under the pointer and its value
      char t[64];
      const float sv = shown(under);
      if (mode == 1) std::snprintf(t, sizeof t, tr("step %d  %d%%"), under + 1, static_cast<int>(std::lround(sv * 100)));
      else if (mode == 2) std::snprintf(t, sizeof t, tr("step %d  x%d"), under + 1, bank.hits[pat][b][li][under]);
      else if (li == LnPan) std::snprintf(t, sizeof t, tr("step %d  %+.0f"), under + 1, sv * 100);
      else std::snprintf(t, sizeof t, tr("step %d  %.0f%%"), under + 1, sv * 100);
      rd = t;
    }
    const float tw0 = textSize(c, fMono(), 9.5f, rd.c_str()).x;
    // K-539: a bar number reaching under the readout's tag is left out (bar-long steps number every step)
    const float tagX = ix + iw - tw0 - 14;
    for (int bt = 0; bt < spanBeats - 1e-6; ++bt) {
      const float bx = beatX(bt);
      if (bt % 4 == 0) {
        char t[16];
        std::snprintf(t, sizeof t, "%d", bt / 4 + 1);
        c.dl->AddLine(c.p(bx, ry + 3), c.p(bx, ry + rh), theme::withAlpha(L.text, 0.35f), std::max(1.0f, c.s(1)));
        if (bx + 4 + textSize(c, fMonoBold(), 9.5f, t).x <= tagX - 3) textV(c, fMonoBold(), 9.5f, bx + 4, ry, rh, D.textDim, t, 0, 9.5f);
      } else {
        c.dl->AddLine(c.p(bx, ry + rh - 5), c.p(bx, ry + rh), theme::withAlpha(L.text, 0.25f), std::max(1.0f, c.s(1)));
      }
    }
    rect(c, tagX, ry, tw0 + 14, rh, theme::withAlpha(D.cardBot, 0.95f), 3, ImDrawFlags_RoundCornersTopRight);
    textV(c, fMono(), 9.5f, ix + iw - tw0 - 7, ry, rh, overSteps ? col : D.textDim, rd.c_str(), 0, 9.5f);
    ++c.readouts;
  }
  if (menuHere) rectLine(c, ix + mLo * cw, iy, (mHi - mLo + 1) * cw, ih, L.acc, 2, 1.5f);
  if (overSteps && !active) rectLine(c, ix + under * cw + 0.5f, iy + 0.5f, cw - 1, ih - 1, theme::withAlpha(col, 0.8f), 2, 1.0f);
  const double curve = val(c, laneParam(b, li, LpCurve));
  if (mode == 0 && std::fabs(curve) > 1e-4) {
    constexpr int np = 240;
    ImVec2 pts[np + 1];
    const float* vals = bank.val[pat][b][li];
    for (int i = 0; i <= np; ++i) {
      double f = static_cast<double>(i) / np * cols;
      if (f >= steps) f = std::fmod(f, static_cast<double>(steps));
      const int k = std::min(steps - 1, static_cast<int>(f));
      const double a0 = vals[k], b0 = vals[(k + 1) % steps], fr = f - k;
      const double v = a0 + (b0 - a0) * std::pow(fr, std::pow(2.0, -curve * 3.0));
      pts[i] = c.p(ix + iw * i / np, bipolar ? iy + ih * 0.5f - static_cast<float>(v) * (ih * 0.5f - 4) : iy + ih - static_cast<float>(v) * (ih - 6));
    }
    c.dl->AddPolyline(pts, np + 1, theme::withAlpha(D.textHi, 0.75f), 0, std::max(1.0f, c.s(1.4f)));
  }
  if (c.hasLive && c.live.playing && c.live.play[b][li] >= 0) {
    const float px = ix + iw * std::clamp(c.live.play[b][li] / static_cast<float>(cols), 0.0f, 1.0f);
    c.dl->AddLine(c.p(px, iy), c.p(px, iy + ih), L.acc, std::max(1.0f, c.s(1.5f)));
  }
  c.dl->PopClipRect();
  {
    const ImVec2 m = io.MousePos;
    const float fy = (m.y - q0.y) / std::max(1.0f, q1.y - q0.y);
    const float v = bipolar ? std::clamp(1 - fy * 2, -1.0f, 1.0f) : std::clamp(1 - fy, 0.0f, 1.0f);
    float cur[kSteps];
    for (int k = 0; k < cols; ++k) cur[k] = shown(k);
    drawui::Spec spec;
    spec.surface = "steps";
    spec.raw = true;
    spec.lo = bipolar ? -1.0f : 0.0f;
    if (const std::vector<float>* res = drawui::stroke(c.a, id, active, (m.x - q0.x) / std::max(1.0f, q1.x - q0.x), v, cur, cols, spec)) {
      auto e = std::make_unique<Bank>(bank);
      for (int k = 0; k < cols; ++k) {
        const float r = (*res)[static_cast<size_t>(k)];
        if (mode == 1) e->chance[pat][b][li][k] = static_cast<uint8_t>(std::clamp(std::lround(r * 100.0), 0L, 100L));
        else if (mode == 2) e->hits[pat][b][li][k] = static_cast<uint8_t>(std::clamp(1L + std::lround(r * 3.0), 1L, 4L));
        else e->val[pat][b][li][k] = r;
      }
      finish(*e);
      static const char* what[3] = {i18n::N_("Draw steps"), i18n::N_("Draw step chance"), i18n::N_("Draw step repeats")};
      commitBank(c, *e, tr(what[mode]), 0x5452000000000000ull ^ c.t.key() ^ static_cast<uint64_t>(b * 97 + li * 13 + mode * 1000 + pat * 7));
      c.u.sel = b;
    }
  }
  if (ImGui::IsItemDeactivated()) c.a.doc.endGesture();
  if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) c.u.rDrag = true, c.u.mBand = b, c.u.mLane = li, c.u.mPat = pat, c.u.mK0 = c.u.mK1 = under;
  if (c.u.rDrag && c.u.mBand == b && c.u.mLane == li) {
    if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) c.u.mK1 = under;
    else c.u.rDrag = false, ImGui::OpenPopup("##stepmenu");
  }
  if (hovered && io.KeyAlt) {
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    if (io.MouseWheel != 0) {
      const int now = bank.hits[pat][b][li][under];
      const int next = (now - 1 + (io.MouseWheel > 0 ? 1 : 3)) % 4 + 1;
      auto e = std::make_unique<Bank>(bank);
      e->hits[pat][b][li][under] = static_cast<uint8_t>(next);
      finish(*e);
      commitBank(c, *e, tr("Step repeats"));
      c.u.sel = b;
    }
  }
  if (ImGui::BeginPopup("##stepmenu")) {
    if (c.u.mBand == b && c.u.mLane == li) stepMenu(c, b, li, c.u.mPat, std::min(c.u.mK0, c.u.mK1), std::max(c.u.mK0, c.u.mK1));
    ImGui::EndPopup();
  }
  if (hovered)
    c.a.setHint(mode == 1 ? tr("Draw each step's chance to play: drag across the steps. Right-click a step for its menu")
                : mode == 2 ? tr("Draw each step's repeats (1 to 4 hits): drag across the steps. Right-click a step for its menu")
                            : tr("Drag to draw. Right-click a step to split it into repeats, set its chance or the lane's grid. Alt + wheel: repeats"));
  ImGui::PopID();
}

// ---- a band's controls: Steps and Size fields, the gain, Swing / Depth / Curve knobs
void stepsSize(Ctx& c, int b, int li, float x, float y, float w, float h) {
  const float fw = (w - kIn) * 0.5f;
  {
    const int k = laneParam(b, li, LpSteps);
    char t[16];
    std::snprintf(t, sizeof t, "%d", ival(c, k) + 1);
    ImGui::PushID(k);
    const bool stepsOpen = field(c, "##steps", x, y, fw, h, t, "Steps"); pui::nameParamItem(c.t.pid(k)); if (stepsOpen) ImGui::OpenPopup("##stepsp");  // GSF: the lane's Steps field by its parameter, as the Size field beside it
    if (ImGui::IsItemHovered()) {
      const std::string tip = std::string(tr("Steps in this lane before it loops")) + ": " + laneReadout(c, b, li);
      ui::Tooltip(tip.c_str());
    }
    ImGui::SetNextWindowPos(c.p(x, y + h + 2));
    stepsPopup(c, k);
    ImGui::PopID();
  }
  {
    const int k = laneParam(b, li, LpSize);
    const ParamDesc& d = info()->params[static_cast<size_t>(k)];
    const int sz = ival(c, k);
    ImGui::PushID(k);
    const bool open = field(c, "##size", x + fw + kIn, y, fw, h, d.choices[static_cast<size_t>(sz)].c_str(), C_("step length", "Size"));
    pui::nameParamItem(c.t.pid(k));
    if (ImGui::IsItemHovered()) {
      char tip[160];
      const std::string per = perBarText(sz);
      std::snprintf(tip, sizeof tip, tr("Step length: %s%s%s. %s"), d.choices[static_cast<size_t>(sz)].c_str(), per.empty() ? "" : ", ", per.c_str(), laneReadout(c, b, li).c_str());
      ui::Tooltip(tip);
    }
    dropTarget(c, bandTarget(b, TbSize));
    if (open) ImGui::OpenPopup("##sizep");
    ImGui::SetNextWindowPos(c.p(x + fw + kIn, y + h + 2));
    sizePopup(c, k);
    ImGui::PopID();
  }
}
void laneKnobs(Ctx& c, int b, int li, float x, float y, float w, float diam) {
  const float cell = w / 3.0f;
  knob2(c, laneParam(b, li, LpSwing), x + cell * 0.5f, y, diam, c.L.band[b], tr("Swing"), li, cell);
  knob2(c, laneParam(b, li, LpDepth), x + cell * 1.5f, y, diam, c.L.band[b], tr("Depth"), li, cell);
  knob2(c, laneParam(b, li, LpCurve), x + cell * 2.5f, y, diam, c.L.band[b], tr("Curve"), li, cell);
}
void gain2(Ctx& c, int b, float x, float y, float w, float h) {
  const int k = bandParam(b, BpGain);
  double v = val(c, k);
  ImGui::PushID(k);
  ImGui::SetCursorScreenPos(c.p(x, y));
  ImGui::InvisibleButton("##gain", ImVec2(c.s(w), c.s(h)));
  pui::dragParamItem(c.a, c.t.pid(k), info()->params[static_cast<size_t>(k)], v, 160.0f, false);
  const bool hov = ImGui::IsItemHovered() || ImGui::IsItemActive();
  dropTarget(c, bandTarget(b, TbGain));
  ImGui::PopID();
  const bool zero = std::fabs(v) < 0.05;
  char t[24];
  if (zero) std::snprintf(t, sizeof t, "%s", tr("Gain"));
  else std::snprintf(t, sizeof t, "%+.1f dB", v);
  samplerui::switchFace(cvOf(c), c.p(x, y), c.p(x + w, y + h), false, hov, "", c.L.acc, false, kFB * kTextScale);
  const int r = routeOnto(c, bandTarget(b, TbGain));
  if (r >= 0) rectLine(c, x, y, w, h, sourceColour(c.L, ival(c, routeParam(r, RtSource))), 3);
  const ImVec2 ts = textSize(c, zero ? fReg() : fMonoBold(), zero ? kFB : 11.5f, t);
  textV(c, zero ? fReg() : fMonoBold(), zero ? kFB : 11.5f, x + (w - ts.x) * 0.5f, y, h, zero ? c.L.dim : c.L.acc, t, 0, kFB);
  if (hov) c.a.setHint(tr("Band gain: drag up or down"));
}
void soloMute(Ctx& c, int b, float x, float y, float h) {
  const bool solo = ival(c, bandParam(b, BpSolo)) != 0, mute = ival(c, bandParam(b, BpMute)) != 0;
  const bool soloHit = sw(c, "##solo", x, y, 30, h, "S", solo, theme::pal().solo, tr("Solo this band")); pui::nameParamItem(c.t.pid(bandParam(b, BpSolo))); if (soloHit) setParam(c, bandParam(b, BpSolo), solo ? 0 : 1);
  {
    pui::DevPoints d;
    const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
    d.x0 = r0.x, d.y0 = r0.y, d.x1 = r1.x, d.y1 = r1.y;
    d.pts.push_back({0.5, 0.5, solo ? 1.0 : 0.0});
    char nm[32];
    std::snprintf(nm, sizeof nm, "terrace.solo.%d", b);
    pui::devPointsSet(nm, d);
  }
  const bool muteHit = sw(c, "##mute", x + 30 + kIn, y, 30, h, "M", mute, theme::pal().led, tr("Mute this band")); pui::nameParamItem(c.t.pid(bandParam(b, BpMute))); if (muteHit) setParam(c, bandParam(b, BpMute), mute ? 0 : 1);
}
void laneTabs(Ctx& c, int b, float x, float y, float w, float h) {
  static const char* const ln[kLanes] = {i18n::N_("Vol"), C_("cutoff", "Cut"), i18n::N_("Pan")};
  const char* l3[3] = {tr(ln[0]), tr(ln[1]), tr(ln[2])};
  char id[16];
  std::snprintf(id, sizeof id, "lt%d", b);
  const int p = segs(c, id, x, y, w, h, l3, 3, c.u.lane[b], c.L.band[b], tr("Which lane this band shows: volume, cutoff or pan"));
  if (p >= 0) c.u.lane[b] = p, c.u.sel = b;
}
// The band's name and its range on one line.
void bandLabel(Ctx& c, int b, float x, float y, float h, float maxW) {
  const int bands = c.bands;
  textV(c, fBold(), 12.5f, x, y, h, c.L.band[b], bandCapsText(b, bands).c_str(), 1.0f, kFB);
  const float nw = textSize(c, fBold(), 12.5f, bandCapsText(b, bands).c_str(), 1.0f).x;
  double edge[5];
  bandEdges(c, edge);
  // K-545: where one band's name leaves too little room, every band's "900 Hz - 5 k" is "900-5k", then two digits.
  auto range = [&](int k, int form) {
    const double lo = edge[k], hi = k == bands - 1 ? 20000.0 : edge[k + 1];
    return form == 0 ? rangeText(lo, hi) : rangeShort(lo, hi, form == 1 ? 3 : 2);
  };
  int form = 0;
  for (int k = 0; k < bands; ++k) {
    const float room = maxW - 10 - textSize(c, fBold(), 12.5f, bandCapsText(k, bands).c_str(), 1.0f).x;
    while (form < 2 && textSize(c, fMono(), 10.5f, range(k, form).c_str()).x > room) ++form;
  }
  const std::string rng = range(b, form);
  c.dl->PushClipRect(c.p(x, y), c.p(x + maxW, y + h), true);
  textV(c, fMono(), 10.5f, x + nw + 10, y, h, c.L.faint, rng.c_str(), 0, kFB);
  c.dl->PopClipRect();
}

// ------------------------------------------------------------------ modulation
void lfoWave(Ctx& c, int i, float x, float y, float w, float h) {
  dusk::well(cvOf(c), x, y, w, h);
  c.dl->AddLine(c.p(x + 1, y + h * 0.5f), c.p(x + w - 1, y + h * 0.5f), dusk::colors().gridLine, std::max(1.0f, c.s(1)));
  const int shape = ival(c, lfoParam(i, LfShape));
  const double phase = val(c, lfoParam(i, LfPhase)) / 360.0;
  constexpr int np = 160;
  // Two cycles: the shape at x (0 .. 2 cycles) is read at x + Phase.
  auto valueAt = [&](double u) {
    const double cyc = u + phase;
    const double fl = std::floor(cyc), p = cyc - fl;
    switch (shape) {
      case ShSine: return std::sin(2 * kPi * p);
      case ShTriangle: return p < 0.25 ? 4 * p : p < 0.75 ? 2 - 4 * p : 4 * p - 4;
      case ShSawUp: return 2 * p - 1;
      case ShSawDown: return 1 - 2 * p;
      case ShSquare: return p < 0.5 ? 1.0 : -1.0;
      default: {
        static const double r[4] = {0.6, -0.5, 0.15, -0.85};
        const double a = r[static_cast<int>(fl) & 3], bb = r[(static_cast<int>(fl) + 1) & 3];
        return shape == ShRandom ? a : a + (bb - a) * (0.5 - 0.5 * std::cos(kPi * p));
      }
    }
  };
  auto at = [&](double u) { return c.p(x + 1 + (w - 2) * static_cast<float>(u * 0.5), y + h * 0.5f - static_cast<float>(valueAt(u)) * (h * 0.5f - 5)); };
  ImVec2 pts[np + 1];
  for (int k = 0; k <= np; ++k) pts[k] = at(2.0 * k / np);
  dusk::fillUnder(c.dl, pts, np + 1, c.p(0, y + h * 0.5f).y, c.L.lfo[i], 0.18f, 0.02f, c.p(0, y).y);
  c.dl->AddPolyline(pts, np + 1, c.L.lfo[i], 0, std::max(1.0f, c.s(1.8f)));
  if (c.hasLive && c.live.playing) {
    // K-538: the dot rides the drawn wave at the cycle the engine reads (it sat at the right edge as a level meter).
    const ImVec2 d = at(std::clamp(static_cast<double>(c.live.lfoAt[i]), 0.0, 2.0));
    c.dl->AddCircleFilled(d, c.s(3.5f), c.L.lfo[i], 12);
    pui::devDotSet("terrace.lfo" + std::to_string(i), d, pts, np + 1, true);
  }
}
// The head row of an LFO: chip (a source), Restart, Sync / Hz.
void lfoHead(Ctx& c, int i, float x, float y, float w) {
  char nm[24], id[24];  // (room for any int)
  std::snprintf(nm, sizeof nm, "LFO %d", i + 1);
  std::snprintf(id, sizeof id, "##lfo%d", i);
  const float cw = chipW(c, nm);
  chip2(c, id, x, y + 2, cw, kCtl - 4, nm, c.L.lfo[i], SrcLfo1 + i);
  gsf::live::item(("lfos/lfo[#lfo:" + std::to_string(i + 1) + "]/source").c_str());
  const bool rs = ival(c, lfoParam(i, LfRetrig)) == 1;
  std::snprintf(id, sizeof id, "##rst%d", i);
  // K-542 (coordinator 12-17): a worded switch face; beside an Off | On pair its name was cut to "Re…"
  const bool rstHit = sw(c, id, x + cw + kIn, y, 88, kCtl, tr("Restart"), rs, c.L.lfo[i], tr("Restart: the LFO starts again with each pattern (and each note that restarts the lanes)"), false, kFB, c.t.pid(lfoParam(i, LfRetrig))); if (rstHit)
    setParam(c, lfoParam(i, LfRetrig), rs ? 0 : 1);
  static const char* const sh[2] = {i18n::N_("Sync"), i18n::N_("Hz")};
  const char* sl[2] = {tr(sh[0]), tr(sh[1])};
  std::snprintf(id, sizeof id, "sync%d", i);
  const int p = segs(c, id, x + w - 96, y, 96, kCtl, sl, 2, ival(c, lfoParam(i, LfSync)) ? 0 : 1, c.L.lfo[i], nullptr,
                     textSize(c, fBold(), kFB, sl[0]).x + 12.0f > 47.0f);  // K-545: a longer word than its half of the pair takes the room it needs
  if (p >= 0) setParam(c, lfoParam(i, LfSync), p == 0 ? 1 : 0);
}
void lfoKnobs(Ctx& c, int i, float x, float y, float w, float diam) {
  const bool sync = ival(c, lfoParam(i, LfSync)) != 0;
  const float cell = w / 4.0f;
  knob2(c, lfoParam(i, sync ? LfRate : LfHz), x + cell * 0.5f, y, diam, c.L.lfo[i], tr("Rate"), 0, cell);
  knob2(c, lfoParam(i, LfShape), x + cell * 1.5f, y, diam, c.L.lfo[i], tr("Shape"), 0, cell);
  knob2(c, lfoParam(i, LfPhase), x + cell * 2.5f, y, diam, c.L.lfo[i], tr("Phase"), 0, cell);
  knob2(c, lfoParam(i, LfAmount), x + cell * 3.5f, y, diam, c.L.lfo[i], tr("Amount"), 0, cell);
}
void folHead(Ctx& c, float x, float y, float w) {
  const char* fn = tr("Follower");
  chip2(c, "##fol", x, y + 2, chipW(c, fn), kCtl - 4, fn, c.L.fol, SrcFollower);
  static const char* const srcN[1] = {i18n::N_("Input")};
  const int fs = ival(c, TrFolSource);
  const std::string cur = fs == 0 ? std::string(tr(srcN[0])) : std::string(bandText(std::min(fs, c.bands) - 1, c.bands));  // K-535: Band 4 of 3 hears the top band
  const float fw = 124;
  const bool folsrcHit = field(c, "##folsrc", x + w - fw, y, fw, kCtl, cur.c_str(), i18n::N_("Hears"), false); pui::nameParamItem(c.t.pid(TrFolSource)); if (folsrcHit) ImGui::OpenPopup("##folsrcp");
  if (ImGui::IsItemHovered()) c.a.setHint(tr("What the follower listens to: the input or one band"));
  ImGui::SetNextWindowPos(c.p(x + w - fw, y + kCtl + 2));
  if (ImGui::BeginPopup("##folsrcp")) {
    if (ImGui::Selectable(tr("Input"), fs == 0)) setParam(c, TrFolSource, 0);
    for (int b = 0; b < c.bands; ++b)
      if (ImGui::Selectable(bandText(b, c.bands), std::min(fs, c.bands) == b + 1)) setParam(c, TrFolSource, b + 1);
    ImGui::EndPopup();
  }
  if (c.hasLive && c.live.follower > 0.01f) {
    const float lv = std::clamp(c.live.follower, 0.0f, 1.0f);
    const float mx = x + chipW(c, fn) + 10;
    rect(c, mx, y + kCtl * 0.5f - 2, 60, 4, theme::withAlpha(c.L.fol, 0.18f), 2);
    rect(c, mx, y + kCtl * 0.5f - 2, 60 * lv, 4, c.L.fol, 2);
  }
}
void folKnobs(Ctx& c, float x, float y, float w, float diam) {
  const float cell = w / 4.0f;
  knob2(c, TrFolAttack, x + cell * 0.5f, y, diam, c.L.fol, tr("Attack"), 0, cell);
  knob2(c, TrFolRelease, x + cell * 1.5f, y, diam, c.L.fol, tr("Release"), 0, cell);
  knob2(c, TrFolGain, x + cell * 2.5f, y, diam, c.L.fol, tr("Gain"), 0, cell);
  knob2(c, TrFolAmount, x + cell * 3.5f, y, diam, c.L.fol, tr("Amount"), 0, cell);
}

// The route list in [x, x + w] from y, `rows` rows of rh; scrolls with the wheel.
void routeRows(Ctx& c, float x, float y, float w, int rows, float rh, float barX = -1, int offset = 0) {
  const Look& L = c.L;
  const dusk::Palette D = dusk::colors();
  int used[kRoutes], n = 0;
  for (int r = 0; r < kRoutes; ++r)
    if (ival(c, routeParam(r, RtSource)) != SrcOff) used[n++] = r;
  const int all = n + (n < kRoutes ? 1 : 0);
  const int span = offset ? rows * 2 : rows;  // (two columns: the first one's call clamps for both)
  if (!offset) c.u.routeTop = gl::clampSafe(c.u.routeTop, 0, std::max(0, all - span));
  if (!offset && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseHoveringRect(c.p(x, y), c.p(x + w, y + rh * rows)) && ImGui::GetIO().MouseWheel != 0)
    c.u.routeTop = gl::clampSafe(c.u.routeTop - static_cast<int>(ImGui::GetIO().MouseWheel), 0, std::max(0, all - span));
  const int first = c.u.routeTop + offset;
  // K-545: the source column is as wide as its widest name, the rest is the target's. A target whose name does not fit
  // on one line stands on two in every row (the band over what is moved), so no name is cut and the rows stay alike.
  const float amW = 62;
  float sw0 = 0;
  bool twoLines = false;
  for (int row = 0; row < n; ++row) sw0 = std::max(sw0, 21 + textSize(c, fBold(), kFB, tr(sourceName(ival(c, routeParam(used[row], RtSource))))).x + 6);
  const float tW = w - sw0 - 12 - amW - 8;
  for (int row = 0; row < n; ++row)
    twoLines |= textSize(c, fReg(), kFB, targetText(ival(c, routeParam(used[row], RtTarget)), c.bands).c_str()).x > tW;
  for (int row = first; row < std::min(all, first + rows); ++row) {
    const float ry = y + rh * static_cast<float>(row - first);
    const float h = rh - 4;
    ImGui::PushID(row);
    if (row == n) {
      const char* al = tr("Add route");
      const bool addHit = sw(c, "##add", x, ry, textSize(c, fReg(), kFB, al).x + 40, h, "", false, 0,  tr("Add a route from LFO 1 to the selected band's depth (then pick the source, the target and the amount)")); gsf::live::item("addRoute"); a11yName(a11y::Role::Button, al); if (addHit)
        addRoute(c, SrcLfo1, bandTarget(c.u.sel, TbVolDepth), 0.5);
      ui::drawIcon(c.dl, ui::Icon::Plus, c.p(x + 14, ry + h * 0.5f), c.s(11), D.textDim);
      textV(c, fReg(), kFB, x + 26, ry, h, D.text, al, 0, kFB);
      if (n == 0) {  // K-545: a longer sentence is set a little smaller, to end inside the card's margin (pt)
        const char* how = tr("or drag a source onto a knob");
        const float hx = x + textSize(c, fReg(), kFB, al).x + 52, room = x + w - hx;
        textV(c, fReg(), 11.0f * std::clamp(room / std::max(1.0f, textSize(c, fReg(), 11.0f, how).x), 0.82f, 1.0f), hx, ry, h, L.faint, how, 0, kFB);
      }
      ImGui::PopID();
      continue;
    }
    const int r = used[row];
    const int src = ival(c, routeParam(r, RtSource)), tgt = ival(c, routeParam(r, RtTarget));
    const ImU32 sc = sourceColour(L, src);
    rect(c, x, ry, w, h, theme::mix(D.fieldBg, sc, 0.05f), 4);
    rectLine(c, x, ry, w, h, D.fieldBorder, 4);
    bool hs = false;
    const bool srcHit = hit(c, "##src", x, ry, sw0, h, &hs); gsf::live::item(("routes/route[~route:" + std::to_string(row + 1) + "]/source").c_str()); a11yName(a11y::Role::ComboBox, tr("Source"), tr(sourceName(src))); if (srcHit) ImGui::OpenPopup("##srcp");
    c.dl->AddCircleFilled(c.p(x + 11, ry + h * 0.5f), c.s(4), sc, 12);
    textV(c, fBold(), kFB, x + 21, ry, h, hs ? D.textHi : D.text, tr(sourceName(src)), 0, kFB);
    ImGui::SetNextWindowPos(c.p(x, ry + h + 2));
    if (ImGui::BeginPopup("##srcp")) {
      for (int s = SrcLfo1; s < SrcCount; ++s)
        if (ImGui::Selectable(tr(sourceName(s)), s == src)) setParam(c, routeParam(r, RtSource), s);
      ImGui::Separator();
      if (ImGui::Selectable(tr("Remove route"))) setParams(c, {{routeParam(r, RtSource), SrcOff}, {routeParam(r, RtTarget), TgNone}, {routeParam(r, RtAmount), 0}}, tr("Remove route"));
      ImGui::EndPopup();
    }
    ui::drawIcon(c.dl, ui::Icon::Chevron, c.p(x + sw0 + 2, ry + h * 0.5f), c.s(10), L.faint);
    const float tx = x + sw0 + 12;
    bool ht = false;
    const std::string tn = targetText(tgt, c.bands);
    const bool tgtHit = hit(c, "##tgt", tx, ry, tW - 4, h, &ht);  // (the amount starts 4 px earlier than tW: 8 px between the two)
    a11yName(a11y::Role::ComboBox, tr("Target"), tn); if (tgtHit) ImGui::OpenPopup("##tgtp");
    c.dl->PushClipRect(c.p(tx - 2, ry), c.p(tx + tW + 2, ry + h), true);
    if (twoLines && tgt >= TgBand0 && tgt < TgSplit1) {
      const std::string what = targetPart(tgt);
      const float pt = 11.0f * std::clamp(tW / std::max(1.0f, textSize(c, fReg(), 11.0f, what.c_str()).x), 0.86f, 1.0f);
      textV(c, fReg(), 9.5f, tx, ry + 0.5f, h * 0.5f, D.textDim, targetBand(tgt, c.bands).c_str(), 0, 9.5f);
      textV(c, fReg(), pt, tx, ry + h * 0.5f - 2.5f, h * 0.5f, ht ? L.acc : D.text, what.c_str(), 0, 11.0f);
    } else {
      textV(c, fReg(), kFB, tx, ry, h, ht ? L.acc : D.text, tn.c_str(), 0, kFB);
    }
    c.dl->PopClipRect();
    if (ht) c.a.setHint(std::string(tr("Target")) + ": " + tn);
    ImGui::SetNextWindowPos(c.p(tx, ry + h + 2));
    if (ImGui::BeginPopup("##tgtp")) {
      for (int b = 0; b < c.bands; ++b)
        if (ImGui::BeginMenu(bandText(b, c.bands))) {
          for (int k = 0; k < TbCount; ++k) {
            const int tt = bandTarget(b, k);
            if (ImGui::MenuItem(targetText(tt, c.bands).c_str(), nullptr, tt == tgt)) setParam(c, routeParam(r, RtTarget), tt);
          }
          ImGui::EndMenu();
        }
      for (int tt = TgSplit1; tt < TgCount; ++tt) {
        if (c.bands == 3 && tt == TgSplit3) continue;
        if (ImGui::MenuItem(targetText(tt, c.bands).c_str(), nullptr, tt == tgt)) setParam(c, routeParam(r, RtTarget), tt);
      }
      ImGui::EndPopup();
    }
    {  // the amount: a centred bar you drag
      const int k = routeParam(r, RtAmount);
      double v = val(c, k);
      const float ax = x + w - amW - 4;
      ImGui::SetCursorScreenPos(c.p(ax, ry));
      ImGui::InvisibleButton("##amt", ImVec2(c.s(amW), c.s(h)));
      pui::dragParamItem(c.a, c.t.pid(k), info()->params[static_cast<size_t>(k)], v, 200.0f, false);
      const bool hov = ImGui::IsItemHovered() || ImGui::IsItemActive();
      const float bm = ax + amW * 0.5f, bw = amW * 0.5f * static_cast<float>(std::clamp(v, -1.0, 1.0));
      rect(c, std::min(bm, bm + bw), ry + h - 5, std::fabs(bw), 3, sc, 1.5f);
      char t[16];
      const bool sizeT = tgt >= TgBand0 && tgt < TgSplit1 && (tgt - TgBand0) % TbCount == TbSize;
      if (sizeT) std::snprintf(t, sizeof t, "%+ld", std::lround(v * 4));
      else std::snprintf(t, sizeof t, "%+.0f%%", v * 100);
      textV(c, fMonoBold(), 11.0f, ax + amW - textSize(c, fMonoBold(), 11.0f, t).x - 4, ry - 1.5f, h, hov ? L.acc : D.textHi, t, 0, kFB);
    }
    ImGui::PopID();
  }
  if (all > rows && barX >= 0) {
    const float th = rh * rows * rows / all, ty = y + (rh * rows - th) * c.u.routeTop / std::max(1, all - rows);
    rect(c, barX, ty, 3, th, theme::withAlpha(L.text, 0.3f), 1.5f);
  }
}
int routeCount(const Ctx& c) {
  int n = 0;
  for (int r = 0; r < kRoutes; ++r) n += ival(c, routeParam(r, RtSource)) != SrcOff;
  return n;
}

// Sidechain: the source box (today's list), Listen, Retrig, Threshold / Release / Amount.
std::string scPreview(Ctx& c) {
  const Song& s = c.a.doc.song();
  const int listen = ival(c, TrScListen), scIn = ival(c, TrScIn), nsrc = ival(c, TrNoteSrc);
  std::string level, notes;
  if (!c.t.isChannel()) {
    const std::vector<ObjectId> keys = tideline::sidechainKeys(s, c.t.owner);
    if (scIn > 0) {
      const ObjectId src = tideline::routeSourceTrack(s, c.t.owner, scIn);
      level = src != kNoId ? trackName(s, src) : std::string(tr("(missing input route)"));
    } else if (scIn < 0) {
      for (size_t k = 0; k < keys.size(); ++k) level += (k ? " + " : "") + trackName(s, keys[k]);
    }
  }
  if (nsrc == NsChannel) {
    const Channel* ch = s.channel(noteChannel(c.st.data));
    notes = ch ? ch->name : std::string();
  } else if (nsrc == NsInput) {
    notes = tr("MIDI input");
  } else {
    const int port = ival(c, TrNotePort);
    notes = port < 0 ? std::string(tr("any MIDI Out port")) : std::string(tr("MIDI Out port")) + " " + std::to_string(port);
  }
  if (listen == LsLevel) return level.empty() ? std::string(tr(C_("short label", "Pick a track"))) : level + " " + tr("(track level)");
  if (listen == LsNotes) return notes.empty() ? std::string(tr(C_("short label", "Pick a channel"))) : notes + " " + tr("(notes)");
  return (level.empty() ? std::string(tr("no track")) : level) + " + " + (notes.empty() ? std::string(tr("no notes")) : notes);
}
ImVec2 gSourceListSize(0, 0);  // the open list's size, measured in its first (hidden) frame
void scSourceList(Ctx& c) {
  const Song& s = c.a.doc.song();
  const int listen = ival(c, TrScListen), scIn = ival(c, TrScIn), nsrc = ival(c, TrNoteSrc);
  if (!ImGui::BeginPopup("##srcl")) return;
  if (!c.t.isChannel()) {
    if (listen != LsNotes) {
      ImGui::TextDisabled("%s", tr("Track level"));
      const std::vector<ObjectId> keys = tideline::sidechainKeys(s, c.t.owner);
      for (size_t i = 1; i < s.mixer.size(); ++i) {
        const MixerTrack& m = s.mixer[i];
        if (m.id == c.t.owner || ops::mixerTrackIsFree(s, m.id)) continue;
        const bool keyed = std::find(keys.begin(), keys.end(), m.id) != keys.end();
        const bool selt = (scIn < 0 && keyed) || (scIn > 0 && tideline::routeSourceTrack(s, c.t.owner, scIn) == m.id);
        const std::string l = mixerTrackName(s, i) + "##mt" + std::to_string(m.id);
        if (ImGui::Selectable(l.c_str(), selt)) linkLevelTrack(c.a.doc, c.t.owner, c.t.slot, m.id);
      }
      if (ImGui::Selectable(tr("None"), scIn == 0)) clearLevelSource(c.a.doc, c.t.owner, c.t.slot);
      ImGui::Separator();
    }
    if (!s.channels.empty()) {
      ImGui::TextDisabled("%s", listen == LsLevel ? tr("Channel level") : listen == LsNotes ? tr("Channel notes") : tr("Channel level and notes"));
      for (const Channel& ch : s.channels) {
        const std::string l = ch.name + "##ch" + std::to_string(ch.id);
        if (ImGui::Selectable(l.c_str(), nsrc == NsChannel && noteChannel(c.st.data) == ch.id && listen != LsLevel)) linkChannel(c.a.doc, c.t.owner, c.t.slot, ch.id);
      }
      ImGui::Separator();
    }
    ImGui::TextDisabled("%s", tr(C_("musical notes", "Notes")));
    if (ImGui::Selectable(tr("Any MIDI Out port"), nsrc == NsPorts && ival(c, TrNotePort) < 0 && listen != LsLevel)) setNoteSource(c.a.doc, c.t.owner, c.t.slot, NsPorts, -1);
    if (ImGui::Selectable(tr("MIDI input (controllers)"), nsrc == NsInput && listen != LsLevel)) setNoteSource(c.a.doc, c.t.owner, c.t.slot, NsInput);
    ImGui::Separator();
    bool np = ival(c, TrNotePatterns) != 0;
    const std::string base = info()->params[TrNoteBase].format(val(c, TrNoteBase));
    const std::string npl = std::string(tr("Notes pick patterns")) + " (" + base + " " + tr("and up") + ")";
    if (ImGui::MenuItem(npl.c_str(), nullptr, np)) setParam(c, TrNotePatterns, np ? 0 : 1);
    int nb = ival(c, TrNoteBase);
    ImGui::SetNextItemWidth(218);  // K-570 g: the track keeps its old length beside the number
    if (ImGui::SliderInt(tr("First pattern note"), &nb, 0, 120, base.c_str())) setParam(c, TrNoteBase, nb, true);
    if (ImGui::IsItemDeactivatedAfterEdit()) c.a.doc.endGesture();
  }
  gSourceListSize = ImGui::GetWindowSize();
  ImGui::EndPopup();
}
void scSource(Ctx& c, float x, float y, float w);
void scHead(Ctx& c, float x, float y, float w, bool withSource = true) {
  const char* sn = tr("Sidechain");
  chip2(c, "##scsrc", x, y + 2, chipW(c, sn), kCtl - 4, sn, c.L.sc, SrcSidechain);
  // K-542 (coordinator 12-17): Retrig a worded switch face as wide as its word ("Ret…" beside a pair), the source box
  // takes the room it gave up ("Pick a tra…")
  const float rw = std::max(56.0f, std::ceil(textSize(c, fBold(), kFB, tr(C_("short label", "Retrig"))).x) + 20.0f);
  if (withSource) scSource(c, x + chipW(c, sn) + kIn, y, w - chipW(c, sn) - kIn - rw - kIn);
  const bool on = ival(c, TrScRetrig) != 0;
  const bool retrigHit = sw(c, "##retrig", x + w - rw, y, rw, kCtl, tr(C_("short label", "Retrig")), on, c.L.sc, tr("Retrig: each note restarts the lanes"), false, kFB, c.t.pid(TrScRetrig)); if (retrigHit) setParam(c, TrScRetrig, on ? 0 : 1);
  if (!withSource && c.hasLive && c.live.sidechain > 0.01f) {
    const float lv = std::clamp(c.live.sidechain, 0.0f, 1.0f), mx = x + chipW(c, sn) + 10;
    rect(c, mx, y + kCtl * 0.5f - 2, 60, 4, theme::withAlpha(c.L.sc, 0.18f), 2);
    rect(c, mx, y + kCtl * 0.5f - 2, 60 * lv, 4, c.L.sc, 2);
  }
}
void scSource(Ctx& c, float x, float y, float w) {
  const std::string preview = scPreview(c);
  ImGui::PushID("scsrcbox");
  const bool srcOpen = field(c, "##src", x, y, w, kCtl, preview.c_str(), w > 200 ? "Source" : nullptr, false); gsf::live::item("sidechainInput"); a11yName(a11y::Role::ComboBox, tr("Sidechain"), preview); if (srcOpen) ImGui::OpenPopup("##srcl");  // GSF: what the sidechain listens to (the drag chip is sidechainSource)
  if (ImGui::IsItemHovered()) c.a.setHint(tr("What the sidechain listens to: a mixer track or a channel's level (routed here as a sidechain), or a channel's notes"));
  {
    pui::DevPoints d;
    const ImVec2 r0 = ImGui::GetItemRectMin(), r1 = ImGui::GetItemRectMax();
    d.x0 = r0.x, d.y0 = r0.y, d.x1 = r1.x, d.y1 = r1.y;
    d.pts.push_back({static_cast<double>(ival(c, TrScListen)), static_cast<double>(ival(c, TrScIn)), static_cast<double>(noteChannel(c.st.data))});
    pui::devPointsSet("terrace.source", d);
  }
  {  // under its field, but whole on the window: moved left or up where it would run past the edge, scrolling when taller
    const ImGuiViewport* vp = ImGui::GetWindowViewport();
    const float m = 8.0f;
    const ImVec2 hi(vp->WorkPos.x + vp->WorkSize.x - m, vp->WorkPos.y + vp->WorkSize.y - m);
    ImVec2 at = c.p(x, y + kCtl + 2);
    at.x = std::max(vp->WorkPos.x + m, std::min(at.x, hi.x - gSourceListSize.x));
    at.y = std::max(vp->WorkPos.y + m, std::min(at.y, hi.y - gSourceListSize.y));
    ImGui::SetNextWindowPos(at);
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(vp->WorkSize.x - 2 * m, vp->WorkSize.y - 2 * m));
  }
  scSourceList(c);
  ImGui::PopID();
}
void scListen(Ctx& c, float x, float y, float w) {
  static const char* const ll[3] = {i18n::N_("Level"), C_("musical notes", "Notes"), i18n::N_("Both")};
  const char* l3[3] = {tr(ll[0]), tr(ll[1]), tr(ll[2])};
  const float cw = cap(c, x, y, kCtl, C_("what it listens to", "Listen")) + 10;
  segP(c, TrScListen, x + cw, y, w - cw, kCtl, l3, 3, c.L.sc);
}
void scKnobs(Ctx& c, float x, float y, float w, float diam) {
  const float cell = w / 3.0f;
  knob2(c, TrScThreshold, x + cell * 0.5f, y, diam, c.L.sc, tr("Threshold"), 0, cell);
  knob2(c, TrScRelease, x + cell * 1.5f, y, diam, c.L.sc, tr("Release"), 0, cell);
  knob2(c, TrScAmount, x + cell * 2.5f, y, diam, c.L.sc, tr("Amount"), 0, cell);
}

// ------------------------------------------------------------------ patterns, chain, global
void patternKey(Ctx& c, int k, int pat, float x, float y, float w, float h) {
  char b[12], id[24];  // (room for any int)
  std::snprintf(b, sizeof b, "%d", k + 1);
  std::snprintf(id, sizeof id, "##pat%d", k);
  const int playing = c.hasLive && c.live.playing ? c.live.pattern : -1;
  const bool patHit = sw(c, id, x, y, w, h, b, k == pat, 0, tr("Pattern: click to show and play it; right-click to copy, paste or clear it")); pui::nameParamItem(c.t.pid(TrPattern), k); if (patHit) setParam(c, TrPattern, k);
  if (k == playing && k != pat) rectLine(c, x - 1.5f, y - 1.5f, w + 3, h + 3, c.L.acc, 5, 1.5f);
  ImGui::PushID(k);
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##patm");
  if (ImGui::BeginPopup("##patm")) {
    if (ImGui::MenuItem(tr("Copy pattern"))) copyPattern(c, k);
    if (ImGui::MenuItem(tr("Paste pattern"), nullptr, false, c.u.haveClip)) pastePattern(c, k, false);
    if (ImGui::MenuItem(tr("Clear pattern"))) pastePattern(c, k, true);
    ImGui::EndPopup();
  }
  ImGui::PopID();
}
void chainSlot(Ctx& c, int k, float x, float y, float w, float h) {
  const dusk::Palette D = dusk::colors();
  const bool chainOn = ival(c, TrChain) != 0;
  const int v = c.bank.chain[k];
  char b[4], id[16];
  std::snprintf(b, sizeof b, v >= 0 ? "%d" : "\xC2\xB7", v + 1);
  std::snprintf(id, sizeof id, "##ch%d", k);
  bool hov = false;
  const bool clicked = hit(c, id, x, y, w, h, &hov);
  gsf::live::item(("chain/slot[#slot:" + std::to_string(k + 1) + "]").c_str());
  a11yName(a11y::Role::Button, keycaps::fill(i18n::N_("Chain slot %s"), {std::to_string(k + 1)}),  // K-475 A8f: a click picks the next pattern
           v >= 0 ? keycaps::fill(i18n::N_("Pattern %s"), {std::to_string(v + 1)}) : std::string(tr("Empty")));
  const bool now = c.hasLive && c.live.playing && chainOn && c.live.chainSlot == k;
  rect(c, x, y, w, h, now ? theme::withAlpha(c.L.acc, 0.3f) : hov ? theme::mix(D.fieldBg, D.text, 0.06f) : D.fieldBg, 4);
  rectLine(c, x, y, w, h, v >= 0 ? theme::withAlpha(c.L.acc, chainOn ? 0.85f : 0.45f) : D.fieldBorder, 4);
  textV(c, v >= 0 ? fMonoBold() : fMono(), 11.5f, x + w * 0.5f - textSize(c, fMono(), 11.5f, b).x * 0.5f, y, h, v >= 0 ? D.textHi : D.textFaint, b, 0, kFB);
  int nv = v;
  if (clicked) nv = v + 1 >= kPatterns ? -1 : v + 1;
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) nv = -1;
  if (hov && ImGui::GetIO().MouseWheel != 0) nv = std::clamp(v + (ImGui::GetIO().MouseWheel > 0 ? 1 : -1), -1, kPatterns - 1);
  if (hov) c.a.setHint(tr("Chain slot: click for the next pattern, right-click to empty it, or roll the wheel"));
  if (nv != v) {
    auto e = std::make_unique<Bank>(c.bank);
    e->chain[k] = static_cast<int8_t>(nv);
    finish(*e);
    commitBank(c, *e, tr("Chain slot"), 0x5443000000000000ull ^ c.t.key() ^ static_cast<uint64_t>(k));
  }
}
bool chainSwitch(Ctx& c, float x, float y, float w) {
  const bool chainOn = ival(c, TrChain) != 0;
  // K-542 (coordinator 12-17): a worded switch face; beside an Off | On pair its name was cut to "C…"
  const bool chainHit = sw(c, "##chain", x, y, w, kCtl, tr("Chain"), chainOn, 0, tr("Chain: play the slots in turn, one Length each"), false, kFB, c.t.pid(TrChain)); if (chainHit) setParam(c, TrChain, chainOn ? 0 : 1);
  return chainOn;
}
// K-544 (Q-16 pt_BR "1 compasso / 2 / 4 compassos"): the width a row of segments needs for its words, in bold (the
// chosen one), each with 8 px inside it each side, the 2 px gaps between them (segs' fit cells).
float segNeed(const Ctx& c, const char* const* labels, int n) {
  float need = 2.0f * static_cast<float>(n - 1);
  for (int i = 0; i < n; ++i) need += textSize(c, fBold(), kFB, labels[i]).x + 16.0f;
  return need;
}
const char* const kLengthUi[4] = {i18n::N_("1/2"), i18n::N_("1 bar"), i18n::N_("2 bars"), i18n::N_("4 bars")};
const char* const kDrawUi[3] = {i18n::N_("Level"), i18n::N_("Chance"), i18n::N_("Repeats")};
float lengthNeed(const Ctx& c) {
  const char* l4[4] = {tr(kLengthUi[0]), tr(kLengthUi[1]), tr(kLengthUi[2]), tr(kLengthUi[3])};
  return segNeed(c, l4, 4);
}
float drawNeed(const Ctx& c) {
  const char* m3[3] = {tr(kDrawUi[0]), tr(kDrawUi[1]), tr(kDrawUi[2])};
  return segNeed(c, m3, 3);
}
void drawMode(Ctx& c, float x, float y, float w) {
  const char* m3[3] = {tr(kDrawUi[0]), tr(kDrawUi[1]), tr(kDrawUi[2])};
  const int p = segs(c, "drawmode", x, y, w, kCtl, m3, 3, c.u.mode, 0,
                     tr("What dragging across a lane draws: each step's level, its chance to play, or its repeats (one step split into 2 to 4 hits)"),
                     true);
  if (p >= 0) c.u.mode = p;
}
void lengthSeg(Ctx& c, float x, float y, float w) {
  const char* l4[4] = {tr(kLengthUi[0]), tr(kLengthUi[1]), tr(kLengthUi[2]), tr(kLengthUi[3])};
  segP(c, TrLength, x, y, w, kCtl, l4, 4, 0, true);  // (fit cells: "1/2" short, the bar lengths long in some languages)
}
void slopeSeg(Ctx& c, float x, float y, float w) {
  static const char* const sl[3] = {"12 dB", "24 dB", "48 dB"};
  segP(c, TrSlope, x, y, w, kCtl, sl, 3);
}
// A labelled control: the caption, then the control's box (x .. x + w); returns the box's left.
float labelled(Ctx& c, float x, float y, const char* caption) { return x + cap(c, x, y, kCtl, caption) + 10; }

// ------------------------------------------------------------------ the columns
void columns(Ctx& c, int pat) {
  const float lx = kM, lw = 908, rx = lx + lw + kGap, rw = kW - kM - rx;
  // the crossover
  xover(c, lx, 62, lw, 132);
  // the band cards
  const float top = 204, bh = 114, bg = 10;
  for (int b = 0; b < c.bands; ++b) {
    const float y = top + (c.bands == 3 ? (bh + bg) * 4.0f / 3.0f : bh + bg) * b;
    const float h = c.bands == 3 ? (bh + bg) * 4.0f / 3.0f - bg : bh;
    const bool sel = b == c.u.sel;
    ImGui::PushID(b);
    card(c, "band", lx, y, lw, h, 0, sel);
    rect(c, lx + 1, y + 1, 3.5f, h - 2, c.L.band[b], 5, ImDrawFlags_RoundCornersLeft);
    // One grid in every band card: a 9 px inset top and bottom; the name row on top, the lane picker
    // on the bottom and S / M / Gain one inner gap above it; the lane spans the rows; Steps and Size
    // share the name row and the knobs start on the S / M row.
    const float pad = 9, rowBot = y + h - pad - kCtl, rowMid = rowBot - kIn - kCtl;
    const bool selrowHit = hit(c, "##selrow", lx + 4, y, 176, pad + kCtl); gsf::live::item(("bands/band[#band:" + std::to_string(b + 1) + "]/name").c_str()); a11yName(a11y::Role::Radio, bandText(b, c.bands), {}, b == c.u.sel ? a11y::state::Selected : 0); if (selrowHit) c.u.sel = b;
    const float hx = lx + 16, hw = 172;
    bandLabel(c, b, hx, y + pad, kCtl, hw);
    soloMute(c, b, hx, rowMid, kCtl);
    gain2(c, b, hx + 66 + kIn, rowMid, hw - 66 - kIn, kCtl);
    laneTabs(c, b, hx, rowBot, hw, kCtl);
    const int li = c.u.lane[b];
    const float wx = hx + hw + 14, wwid = lw - (wx - lx) - 220;  // the right-hand controls: 192 wide (Steps and Size fit their captions)
    lane2(c, b, li, wx, y + pad, wwid, h - 2 * pad, pat);
    const float cx = wx + wwid + 14, cwid = lx + lw - 14 - cx;
    stepsSize(c, b, li, cx, y + pad, cwid, kCtl);
    laneKnobs(c, b, li, cx, rowMid, cwid, 30);
    ImGui::PopID();
  }
  // the right column: modulation, routes, sidechain
  {
    const float y0 = 62, h = 372;
    card(c, "modulation", rx, y0, rw, h);
    title(c, rx + kM, y0 + 6, "Modulation", tr("drag a source onto a knob"), rx + rw - kM);
    float y = y0 + 6 + kCtl + 6;
    for (int i = 0; i < kLfos; ++i) {
      lfoHead(c, i, rx + kM, y, rw - 2 * kM);
      y += kCtl + 6;
      lfoWave(c, i, rx + kM, y, 68, 28 + kKT - 6);
      lfoKnobs(c, i, rx + kM + 72, y, rw - 2 * kM - 72, 28);
      y += 28 + kKT + 6;
      c.dl->AddLine(c.p(rx + kM, y), c.p(rx + rw - kM, y), dusk::colors().cardBorder, 1.0f);
      y += 8;
    }
    folHead(c, rx + kM, y, rw - 2 * kM);
    y += kCtl + 6;
    folKnobs(c, rx + kM + 72, y, rw - 2 * kM - 72, 28);
    textV(c, fReg(), 10.5f, rx + kM, y + 4, 20, c.L.faint, tr("level of"), 0, kFB);
    textV(c, fReg(), 10.5f, rx + kM, y + 20, 20, c.L.faint, tr("the input"), 0, kFB);
  }
  {
    const float y0 = 62 + 372 + kGap, h = 800 - 156 - kGap - y0;
    card(c, "routes", rx, y0, rw, h);
    char note[24];
    std::snprintf(note, sizeof note, tr("%d of %d"), routeCount(c), kRoutes);
    title(c, rx + kM, y0 + 6, "Routes", note, rx + rw - kM);
    routeRows(c, rx + kM, y0 + 6 + kCtl + 6, rw - 2 * kM - 6, 4, 34, rx + rw - kM - 2);
  }
  {
    const float y0 = 800 - 156, h = 156;
    card(c, "sidechain", rx, y0, rw, h);
    scHead(c, rx + kM, y0 + 10, rw - 2 * kM);
    scListen(c, rx + kM, y0 + 10 + kCtl + 8, rw - 2 * kM);
    scKnobs(c, rx + kM, y0 + 10 + 2 * (kCtl + 8), rw - 2 * kM, 28);
  }
  // patterns and global along the bottom, one card
  {
    const float y0 = 700, h = 100;
    card(c, "bottom", lx, y0, lw, h);
    // the two rows share one caption column, so the keys and the Draw choice start on one edge
    const float capCol = lx + kM + std::max(capW(c, "Patterns"), capW(c, "Draw")) + 10;
    float y = y0 + 14, x = capCol;
    cap(c, lx + kM, y, kCtl, i18n::N_("Patterns"));
    const float pw = 34;
    for (int k = 0; k < kPatterns; ++k) patternKey(c, k, pat, x + (pw + 4) * k, y, pw, kCtl);
    x += (pw + 4) * kPatterns + 14;
    chainSwitch(c, x, y, 84);
    x += 84 + kIn;
    const float sw0 = (lx + lw - kM - x - 15 * 4) / 16;
    for (int k = 0; k < kChain; ++k) chainSlot(c, k, x + (sw0 + 4) * k, y, sw0, kCtl);
    y += kCtl + 16;
    cap(c, lx + kM, y, kCtl, i18n::N_("Draw"));
    x = capCol;
    // K-544 (Q-16): each choice as wide as its words need in the language shown (at least the English 252 px); the
    // slope takes the rest
    const float dw = std::max(252.0f, std::ceil(drawNeed(c))), lw4 = std::max(252.0f, std::ceil(lengthNeed(c)));
    drawMode(c, x, y, dw);
    x += dw + 28;
    x = labelled(c, x, y, i18n::N_("Length"));
    lengthSeg(c, x, y, lw4);
    x += lw4 + 28;
    x = labelled(c, x, y, i18n::N_("Slope"));
    slopeSeg(c, x, y, lx + lw - kM - x);
  }
}

// ------------------------------------------------------------------ entry
void draw(Ctx& c, int pat, bool bar) {
  rect(c, 0, bar ? 0 : 52, kW, bar ? kH : kH - 52, theme::pal().surface900, 0);
  if (bar) topBar(c);  // (B2: under the plugin header, the bar's parts are on the header)
  columns(c, pat);
}

}  // namespace cols
