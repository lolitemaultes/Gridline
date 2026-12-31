// Gridline — Spline Scratch editor (gl.splinescratch, approved Option A): the title band with Load and URL;
// the sample with the play window (Start / End) and the part the shown patch plays; the Window card; Playback
// (volume, loop, speed, attack, release, spline mode); the two-octave patch keyboard (one patch per key: click a
// key to edit its patch); the patch's spline (position or volume, a view switch) with its 64-step mute bar.
// Spline points: click to add, drag to move, right-click to delete (one undo step per gesture); a mute step
// flips with a click. Every colour comes from the theme.
// Grid: cards 12 px from the edges and 8 px apart; every knob and switch of Playback on one baseline.
#include <filesystem>
#include "../../app/GsfLive.h"
#include "../../app/App.h"
#include "../../app/UrlImportUi.h"
#include "../../app/Widgets.h"
#include "../../core/I18n.h"
#include "../spacefx/hb2_row.h"
#include "../spacefx/k401fx_ui.h"
#include "metal_widgets.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::models::metal {

using namespace ui;
bool loadSplineScratchAudio(App& a, const PluginTarget& t, const std::string& path);  // the Load button and Import from URL

namespace {

constexpr float kW = 840, kH = 648;

struct SsUi {
  bool volume = false;  // editing the volume spline (view state, per person)
  int sel = -1, oct = 4;
};

void commit(App& a, const PluginTarget& t, const PluginState& st, const SsData& d, const char* label) {
  PluginState ns = st;
  ns.data = serializeScratchSpl(d);
  if (!(ns == st)) setPluginState(a, t, ns, label, (t.key() * 1099511628211ull) ^ 0x5353ull);
}

std::string noteName(int n) {
  static const char* const kN[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  n = std::clamp(n, 0, 127);
  return std::string(kN[n % 12]) + std::to_string(n / 12 - 1);
}

// Spline editor over x (time 0..1 across the patch) and y (0..1), points as SsPoint.
bool splineEdit(App& a, const dusk::Canvas& cv, ImVec2 q0, ImVec2 q1, std::vector<SsPoint>& pts, int& sel, ImU32 col, const char* what) {
  ImDrawList* dl = cv.dl;
  const auto& C = cv.c;
  const float W = q1.x - q0.x, H = q1.y - q0.y;
  for (int i = 1; i < 16; ++i)
    dl->AddLine(ImVec2(q0.x + W * i / 16, q0.y), ImVec2(q0.x + W * i / 16, q1.y), i % 4 ? C.gridSub : C.gridLine, 1.0f);
  for (int i = 1; i < 4; ++i) dl->AddLine(ImVec2(q0.x, q0.y + H * i / 4), ImVec2(q1.x, q0.y + H * i / 4), i == 2 ? C.gridLine : C.gridSub, 1.0f);
  auto sx = [&](float x) { return q0.x + x * W; };
  auto sy = [&](float y) { return q1.y - y * H; };
  ImGui::SetCursorScreenPos(q0);
  ImGui::InvisibleButton("##spl", ImVec2(std::max(1.0f, W), std::max(1.0f, H)), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Spline"));  // K-475 A8c: the patch's curve (drawn with the pointer)
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const ImVec2 m = ImGui::GetIO().MousePos;
  const float hitR = cv.d(6.0f);
  int hot = -1;
  for (size_t i = 0; i < pts.size(); ++i)
    if (std::fabs(m.x - sx(pts[i].x)) < hitR && std::fabs(m.y - sy(pts[i].y)) < hitR) hot = static_cast<int>(i);
  bool changed = false;
  if (hov && ImGui::IsMouseClicked(0)) {
    sel = hot;
    if (hot < 0) {  // a click on empty space adds a point
      SsPoint p;
      p.x = std::clamp((m.x - q0.x) / W, 0.0f, 1.0f), p.y = std::clamp((q1.y - m.y) / H, 0.0f, 1.0f);
      pts.push_back(p);
      std::stable_sort(pts.begin(), pts.end(), [](const SsPoint& u, const SsPoint& v) { return u.x < v.x; });
      for (size_t i = 0; i < pts.size(); ++i)
        if (pts[i].x == p.x && pts[i].y == p.y) sel = static_cast<int>(i);
      changed = true;
    }
  }
  if (hov && ImGui::IsMouseClicked(1) && hot > 0 && hot + 1 < static_cast<int>(pts.size())) {
    pts.erase(pts.begin() + hot);
    sel = -1;
    changed = true;
  }
  if (act && sel >= 0 && sel < static_cast<int>(pts.size()) && ImGui::IsMouseDragging(0, 0) && !pts[static_cast<size_t>(sel)].locked) {
    SsPoint& p = pts[static_cast<size_t>(sel)];
    const float lo = sel > 0 ? pts[static_cast<size_t>(sel) - 1].x : 0.0f;
    const float hi = sel + 1 < static_cast<int>(pts.size()) ? pts[static_cast<size_t>(sel) + 1].x : 1.0f;
    if (sel > 0 && sel + 1 < static_cast<int>(pts.size())) p.x = gl::clampSafe((m.x - q0.x) / W, lo, hi);
    p.y = std::clamp((q1.y - m.y) / H, 0.0f, 1.0f);
    changed = true;
  }
  std::vector<ImVec2> curve;
  for (int i = 0; i <= 240; ++i) {
    const float x = i / 240.0f;
    curve.push_back(ImVec2(sx(x), sy(ssEval(pts, x))));
  }
  k401fx::curve(cv, curve, q1.y, col, 1.8f, true);
  for (size_t i = 0; i < pts.size(); ++i) {
    const bool on = static_cast<int>(i) == sel || static_cast<int>(i) == hot;
    const ImVec2 c(sx(pts[i].x), sy(pts[i].y));
    if (on) dl->AddCircleFilled(c, cv.d(7.0f), theme::withAlpha(col, 0.25f), 16);
    dl->AddCircleFilled(c, cv.d(on ? 4.5f : 3.6f), on ? C.textHi : col, 16);
  }
  if (hov || act) {
    const float x = std::clamp((m.x - q0.x) / W, 0.0f, 1.0f), y = std::clamp((q1.y - m.y) / H, 0.0f, 1.0f);
    char b[160];
    std::snprintf(b, sizeof b, "%s %.0f%%  \xC2\xB7  %s %.0f%%   (%s)", i18n::tr("time"), x * 100.0, what, y * 100.0,
                  i18n::tr("click: add a point, drag: move it, right-click: delete it"));
    a.setHint(b);
  }
  return changed;
}

// B2: Load and URL on the plugin header row.
pui::HeaderParts splineScratchHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  hb2::Row()
      .button(i18n::N_("Load"), i18n::N_("Load a sample to scratch"),
              [](App& a, const PluginTarget& t) {
                const PluginTarget tt = t;
                openSampleDialog(a, i18n::tr("Load sample"), [&a, tt](const std::string& path) { loadSplineScratchAudio(a, tt, path); });
              })
      .button(i18n::N_("URL"), i18n::N_("Import from URL: a web link's audio to scratch"), [](App& a, const PluginTarget& t) { urlimportui::openForPlugin(a, t, 0); })
      .into(p);
  return p;
}
const pui::HeaderPartsReg kSplineScratchHeader("gl.splinescratch", splineScratchHeader);

}  // namespace

void drawSplineScratch(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  SsUi& u = stateFor<SsUi>(t);
  SsData d;
  parseScratchSpl(st.data, d);
  SamplePtr smp = sampleOf(d.path);
  SsPatch& cur = d.keys[static_cast<size_t>(d.current)];
  if (!cur.used) cur = ssDefaultPatch();
  ImGui::PushID("gl.splinescratch");
  // B2: under the plugin header Load and URL are on its row (splineScratchHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, "gl.splinescratch", !hdr);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  dusk::lg::traceCanvas(cv);
  const auto& C = cv.c;
  const auto& P = theme::pal();
  ImDrawList* dl = cv.dl;
  const ImU32 col = k401fx::familyColour("gl.splinescratch");
  const ImU32 volCol = theme::litRole(theme::role::kPaint);
  k401fx::titleBand(a, cv, "gl.splinescratch", kW, hdr ? 0 : 152);
  if (!hdr) {
    const PluginTarget tt = t;
    const bool loadHit = dusk::button(cv, "##load", kW - 12 - 144, 9, 68, 24, "Load", false, i18n::tr("Load a sample to scratch"), 11.0f);
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Load a sample to scratch"));  // K-475 A8c
    if (loadHit)
      openSampleDialog(a, i18n::tr("Load sample"), [&a, tt](const std::string& p) { loadSplineScratchAudio(a, tt, p); });
    const bool urlHit = dusk::button(cv, "##url", kW - 12 - 68, 9, 68, 24, "URL", false, i18n::tr("Import from URL: a web link's audio to scratch"), 11.0f);
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Import from URL"));  // K-475 A8c
    if (urlHit)
      urlimportui::openForPlugin(a, t, 0);
  }
  const std::string patchName = noteName(d.current) + (cur.name.empty() ? std::string() : "  \xC2\xB7  " + cur.name);

  // ---- the sample (y 44..172) with the window and the shown patch's part, and the Window card
  constexpr float kSampleW = 608;
  {
    const double dur = smp ? smp->seconds() : 0.0;
    const std::string nm = d.path.empty() ? std::string(i18n::tr("built-in phrase")) : std::filesystem::path(d.path).filename().string();
    char right[160];
    std::snprintf(right, sizeof right, "%s  \xC2\xB7  %.2f s", nm.c_str(), dur);
    const auto [w0, w1] = dusk::well(cv, 12, 44, kSampleW, 128);
    ImGui::PushFont(app().fontMono, cv.font(9.5f));
    const std::string fitR = theme::fitTextMiddle(right, cv.d(kSampleW - 110));
    ImGui::PopFont();
    k401fx::heading(cv, 22, 53, kSampleW - 20, "SAMPLE", fitR.c_str(), col);
    const ImVec2 q0(w0.x + cv.d(10.0f), w0.y + cv.d(26.0f)), q1(w1.x - cv.d(10.0f), w1.y - cv.d(8.0f));
    const float wa = std::clamp(prmf(st, SsStartWave, 0) / 10000.0f, 0.0f, 1.0f), wb = std::clamp(prmf(st, SsEndWave, 10000) / 10000.0f, 0.0f, 1.0f);
    const float pa = wa + (wb - wa) * cur.start, pb = wa + (wb - wa) * cur.end;  // the part the shown patch plays (the engine's law)
    auto xOf = [&](float f) { return q0.x + (q1.x - q0.x) * f; };
    dl->AddRectFilled(ImVec2(xOf(std::min(wa, wb)), q0.y), ImVec2(xOf(std::max(wa, wb)), q1.y), theme::withAlpha(col, C.dark ? 0.10f : 0.12f));
    dl->AddRectFilled(ImVec2(xOf(std::min(pa, pb)), q1.y - cv.d(3.0f)), ImVec2(xOf(std::max(pa, pb)), q1.y), volCol);
    waveform(dl, smp.get(), q0, q1, theme::withAlpha(col, 0.85f));
    for (float m : {wa, wb}) dl->AddLine(ImVec2(xOf(m), q0.y - cv.d(2.0f)), ImVec2(xOf(m), q1.y), C.hot, cv.d(1.6f));
    ImGui::SetCursorScreenPos(w0);
    ImGui::InvisibleButton("##sample", ImVec2(std::max(1.0f, w1.x - w0.x), std::max(1.0f, w1.y - w0.y)));
    if (ImGui::IsItemHovered()) {
      const float f = std::clamp((ImGui::GetIO().MousePos.x - q0.x) / std::max(1.0f, q1.x - q0.x), 0.0f, 1.0f);
      char h[200];
      std::snprintf(h, sizeof h, "%.2f s (%.0f%%)   %s", f * dur, f * 100.0,
                    i18n::tr("The shaded window is where the patches play (Start to End); the bar under it is the shown patch's part"));
      a.setHint(h);
    }
  }
  {
    const float x = 12 + kSampleW + 8, w = kW - 12 - x;
    k401fx::section(cv, x, 44, w, 128, "WINDOW", col);
    auto pctW = [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%.0f%%", v / 100.0);
      return std::string(b);
    };
    k401fx::knob(a, t, cv, SsStartWave, k401fx::cellX(x + 4, w - 8, 0, 2), 86, C_("start position", "Start"), col, 90, pctW, 36);
    k401fx::knob(a, t, cv, SsEndWave, k401fx::cellX(x + 4, w - 8, 1, 2), 86, "End", col, 90, pctW, 36);
  }

  // ---- Playback (y 180..272): seven cells on one baseline, the spline mode over the last two
  {
    k401fx::section(cv, 12, 180, kW - 24, 92, "PLAYBACK", col);
    const float x0 = 16, w = kW - 32, ky = 206;
    auto cx = [&](int i) { return k401fx::cellX(x0, w, i, 7); };
    auto msOf = [](double v) {
      char b[16];
      if (v < 1000.0) std::snprintf(b, sizeof b, "%.0f ms", v);
      else std::snprintf(b, sizeof b, "%.2f s", v / 1000.0);
      return std::string(b);
    };
    k401fx::knob(a, t, cv, SsVolume, cx(0), ky, "Volume", col, 100, k401fx::pct);
    k401fx::cellToggle(a, t, cv, SsContinuous, cx(1), ky, 88, "Loop", col);
    k401fx::knob(a, t, cv, SsSpeed, cx(2), ky, "Speed", col, 100, [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "x%.2f", v / 512.0);
      return std::string(b);
    });
    k401fx::knob(a, t, cv, SsAttack, cx(3), ky, "Attack", col, 100, msOf);
    k401fx::knob(a, t, cv, SsRelease, cx(4), ky, "Release", col, 100, msOf);
    static const char* const kModes[2] = {"Position", "Speed"};
    const float sx0 = cx(5) - 50, sx1 = cx(6) + 50;
    dusk::segSwitch(a, t, cv, SsSplineMode, sx0, ky + k401fx::kKnob * 0.5f - 11, sx1 - sx0, 22, kModes, 2, 10.5f);
    ImGui::PushFont(nullptr, cv.font(9.8f));
    const char* lbl = i18n::tr("The spline sets");
    const float lw = ::gl::ui::TextSizeExact(lbl).x;
    dl->AddText(ImVec2(cv.p((sx0 + sx1) * 0.5f, 0).x - lw * 0.5f, cv.p(0, ky + k401fx::kKnob + 3.0f).y), C.textDim, lbl);
    ImGui::PopFont();
  }

  // ---- Patches (y 280..380): octave buttons and two octaves of patch keys
  {
    char right[96];
    std::snprintf(right, sizeof right, "%s %s  \xC2\xB7  %s %s %s %s", i18n::tr("patch"), noteName(d.current).c_str(), i18n::tr("keys"),
                  noteName(u.oct * 12).c_str(), i18n::tr("to"), noteName(std::min(kSsKeys - 1, u.oct * 12 + 23)).c_str());
    k401fx::section(cv, 12, 280, kW - 24, 100, "PATCHES", col, right);
    const bool octDnHit = dusk::button(cv, "##octdn", 22, 306, 28, 64, "<", false, i18n::tr("Octave down"), 12.0f);
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Octave down"));  // K-475 A8c
    if (octDnHit) u.oct = std::max(0, u.oct - 1);
    const bool octUpHit = dusk::button(cv, "##octup", kW - 22 - 28, 306, 28, 64, ">", false, i18n::tr("Octave up"), 12.0f);
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, i18n::tr("Octave up"));
    if (octUpHit) u.oct = std::min(8, u.oct + 1);
    const ImVec2 k0 = cv.p(58, 306), k1 = cv.p(kW - 58, 370);
    const int first = u.oct * 12, whites = 14;
    const float kw = (k1.x - k0.x) / whites;
    static const int kWsemi[7] = {0, 2, 4, 5, 7, 9, 11};
    auto keyFace = [&](int key, bool black) {
      const bool edited = d.keys[static_cast<size_t>(key)].used;
      if (key == d.current) return col;
      if (edited) return theme::mix(black ? P.keyBlack : P.keyWhite, col, black ? 0.45f : 0.30f);
      return black ? P.keyBlack : P.keyWhite;
    };
    auto pick = [&](int key) {
      if (key == d.current) return;
      d.current = key;
      commit(a, t, st, d, "select patch");
    };
    // K-539: the keyboard is one control (the black keys lay over the white ones as separate buttons, and the white
    // key, laid out first, took a click on a black key): the pointer finds the black key first, then the white one
    auto whiteRect = [&](int w) { return std::pair<ImVec2, ImVec2>(ImVec2(k0.x + w * kw + 1, k0.y), ImVec2(k0.x + (w + 1) * kw - 1, k1.y)); };
    auto blackRect = [&](int w) { return std::pair<ImVec2, ImVec2>(ImVec2(k0.x + (w + 0.65f) * kw, k0.y), ImVec2(k0.x + (w + 1.35f) * kw, k0.y + (k1.y - k0.y) * 0.6f)); };
    auto blackKey = [&](int w) {  // the black key right of white key w, or -1
      const int semi = kWsemi[w % 7];
      if (semi == 4 || semi == 11) return -1;
      const int key = first + (w / 7) * 12 + semi + 1;
      return key < kSsKeys ? key : -1;
    };
    auto whiteKey = [&](int w) {
      const int key = first + (w / 7) * 12 + kWsemi[w % 7];
      return key < kSsKeys ? key : -1;
    };
    for (int w = 0; w < whites; ++w) {
      const int key = whiteKey(w);
      if (key < 0) break;
      const auto [a0, a1] = whiteRect(w);
      dl->AddRectFilled(a0, a1, keyFace(key, false), cv.d(2.0f));
      dl->AddRect(a0, a1, C.cardBorder, cv.d(2.0f));
      if (key % 12 == 0) k401fx::tag(cv, (a0.x - cv.o.x) / cv.s + 4, 370 - 14, noteName(key).c_str(), key == d.current ? P.ink : theme::mix(keyFace(key, false), P.keyBlack, 0.8f));
    }
    for (int w = 0; w < whites; ++w) {
      const int key = blackKey(w);
      if (key < 0) continue;
      const auto [a0, a1] = blackRect(w);
      dl->AddRectFilled(a0, a1, keyFace(key, true), cv.d(2.0f));
    }
    ImGui::SetCursorScreenPos(k0);
    const bool keysHit = ImGui::InvisibleButton("##keys", ImVec2(std::max(1.0f, k1.x - k0.x), std::max(1.0f, k1.y - k0.y)));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Keyboard"));  // K-475 A8c: the patch keys (played with the pointer)
    gsf::live::item("keys");
    const bool keysHover = ImGui::IsItemHovered();
    if (keysHit || keysHover) {
      const ImVec2 m = ImGui::GetIO().MousePos;
      auto inside = [&](const std::pair<ImVec2, ImVec2>& r) { return m.x >= r.first.x && m.x < r.second.x && m.y >= r.first.y && m.y < r.second.y; };
      int at = -1;
      for (int w = 0; w < whites && at < 0; ++w)
        if (blackKey(w) >= 0 && inside(blackRect(w))) at = blackKey(w);
      for (int w = 0; w < whites && at < 0; ++w)
        if (whiteKey(w) >= 0 && m.x >= k0.x + w * kw && m.x < k0.x + (w + 1) * kw) at = whiteKey(w);
      if (at >= 0) {
        if (keysHit) pick(at);
        if (keysHover) a.setHint(std::string(i18n::tr("Patch")) + " " + noteName(at) + "   (" + i18n::tr("click to edit its spline") + ")");
      }
    }
  }

  // ---- the patch's spline (y 388..636) and its mute steps
  {
    const auto [g0, g1] = dusk::well(cv, 12, 388, kW - 24, kH - 12 - 388);
    (void)g0;
    (void)g1;
    char left[96];
    std::snprintf(left, sizeof left, "%s %s  \xC2\xB7  %s", i18n::tr("PATCH"), patchName.c_str(), u.volume ? i18n::tr("VOLUME") : i18n::tr("POSITION"));
    k401fx::heading(cv, 22, 397, 400, left);
    static const char* const kViews[2] = {"Position", "Volume"};
    for (int i = 0; i < 2; ++i) {
      ImGui::PushID(i);
      const bool viewHit = dusk::button(cv, "##view", kW - 22 - 176 + 92 * static_cast<float>(i), 393, 84, 22, kViews[i], u.volume == (i == 1), i18n::tr("Which spline of the patch to edit (a view: the patch keeps both)"), 10.5f); gsf::live::item(("view[#option:" + std::to_string(i) + "]").c_str());
      if (a11ytree::collecting()) {  // K-475 A8c: which spline is edited
        a11ytree::node(a11y::Role::Radio, i18n::tr(kViews[i]));
        if (u.volume == (i == 1)) a11ytree::states(a11y::state::Selected);
      }
      if (viewHit && u.volume != (i == 1))
        u.volume = i == 1, u.sel = -1;
      ImGui::PopID();
    }
    const ImVec2 q0 = cv.p(22, 422), q1 = cv.p(kW - 22, kH - 12 - 34);
    std::vector<SsPoint>& pts = u.volume ? cur.vol : cur.pos;
    if (splineEdit(a, cv, q0, q1, pts, u.sel, u.volume ? volCol : col, u.volume ? i18n::tr("volume") : i18n::tr("position"))) {
      cur.used = true;
      commit(a, t, st, d, u.volume ? "edit volume spline" : "edit position spline");
    }
    const ImVec2 m0 = cv.p(22, kH - 12 - 26), m1 = cv.p(kW - 22, kH - 12 - 10);
    constexpr int kSteps = 64;
    const float sw = (m1.x - m0.x) / kSteps;
    for (int i = 0; i < kSteps; ++i) {
      const float x = (i + 0.5f) / kSteps;
      const bool on = ssSoundOn(cur, x);
      dl->AddRectFilled(ImVec2(m0.x + sw * i + 1, m0.y), ImVec2(m0.x + sw * (i + 1) - 1, m1.y), on ? theme::withAlpha(col, 0.85f) : C.fieldBg, cv.d(1.5f));
      if (!on) dl->AddRect(ImVec2(m0.x + sw * i + 1, m0.y), ImVec2(m0.x + sw * (i + 1) - 1, m1.y), C.fieldBorder, cv.d(1.5f));
    }
    ImGui::SetCursorScreenPos(m0);
    ImGui::InvisibleButton("##mute", ImVec2(std::max(1.0f, m1.x - m0.x), std::max(1.0f, m1.y - m0.y)));
    gsf::live::item("muteSteps");
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, i18n::tr("Mute steps"));  // K-475 A8c: the steps' sound on / off (clicked with the pointer)
    if (ImGui::IsItemClicked(0)) {  // flip the step under the pointer
      const float x = std::clamp((ImGui::GetIO().MousePos.x - m0.x) / (m1.x - m0.x), 0.0f, 1.0f);
      const int i = std::clamp(static_cast<int>(x * kSteps), 0, kSteps - 1);
      const float xa = static_cast<float>(i) / kSteps, xb = static_cast<float>(i + 1) / kSteps;
      const bool on = ssSoundOn(cur, (xa + xb) * 0.5f);
      const bool after = ssSoundOn(cur, std::min(1.0f, xb + 0.5f / kSteps));
      std::vector<std::pair<bool, float>> mt;
      for (const auto& mm : cur.mutes)
        if (mm.second < xa - 1e-6f || mm.second > xb + 1e-6f) mt.push_back(mm);
      mt.push_back({!on, xa});
      mt.push_back({after, xb});
      std::stable_sort(mt.begin(), mt.end(), [](const auto& p, const auto& q) { return p.second < q.second; });
      cur.mutes = mt;
      cur.used = true;
      commit(a, t, st, d, "toggle mute");
    }
    if (ImGui::IsItemHovered()) {
      const float x = std::clamp((ImGui::GetIO().MousePos.x - m0.x) / (m1.x - m0.x), 0.0f, 1.0f);
      const int i = std::clamp(static_cast<int>(x * kSteps), 0, kSteps - 1);
      char h[120];
      std::snprintf(h, sizeof h, "%s %d / %d: %s   (%s)", i18n::tr(C_("grid step", "Step")), i + 1, kSteps, ssSoundOn(cur, (i + 0.5f) / kSteps) ? i18n::tr("sound") : i18n::tr("muted"),
                    i18n::tr("click to mute or unmute this step of the patch"));
      a.setHint(h);
    }
  }
  dusk::end(cv);
  ImGui::PopID();
}

bool loadSplineScratchAudio(App& a, const PluginTarget& t, const std::string& path) {
  const PluginState* now = t.state(a.doc.song());
  if (!now) return false;
  SsData dd;
  parseScratchSpl(now->data, dd);
  dd.path = path;
  commit(a, t, *now, dd, "load sample");
  return true;
}

}  // namespace gl::packs::models::metal
