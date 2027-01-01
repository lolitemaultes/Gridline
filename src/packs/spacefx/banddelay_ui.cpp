// Gridline — "spacefx" pack: Band Delay editor (gl.banddelay), 780 x 400 design.
//   title band (wordmark, tagline; the engine switch on the right);
//   the band graph: the edited curve as bars on a log frequency axis (draw across it; right-click a band resets it),
//     with the other bank and the morphed curve the engine plays (spectral engine) or the 16 fixed bands of the
//     bank being edited (band-delay engine), and the live output spectrum behind;
//   one controls card: what is drawn (target, bank, shapes), the knob row, and the switches row; the band-delay
//     engine swaps in its own knobs and switches.
// Row grid: the controls card holds three rows (switches at +12, knobs at +48, switches at +112), each spread over
// the same six or seven columns.
#include "banddelay_layout.h"
#include "app/GsfLive.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include "../../app/DrawSmoothUi.h"
#include "hb2_row.h"
#include "k401fx_ui.h"
#include "sfx_mbd.h"
#include "sfx_widgets.h"
#include "spacefx.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::spacefx {

void editorBandDelayK401(App& a, const PluginTarget& t, float width);

namespace {

using namespace k401fx;

constexpr float kW = 780.0f, kH = 400.0f;
constexpr const char* kType = "gl.banddelay";
constexpr double kPiD = 3.14159265358979323846;

struct BdView {
  int target = 0, bank = 0;  // spectral engine: target 0..3, bank A/B
  int rTarget = 0, rBank = -1;  // band-delay engine: target 0..2, bank 0..7 (-1: the bank the morph knob is at)
};
std::map<uint64_t, BdView>& views() {
  static std::map<uint64_t, BdView> m;
  return m;
}

void setCurves(App& a, const PluginTarget& t, const BandCurves& c, const char* label, uint64_t merge = 0) {
  PluginState ns = *t.state(a.doc.song());
  ns.data = formatBandCurves(c);
  setPluginState(a, t, ns, label, merge);
}

// Shapes for a row of band values (0..1): flat (level: full, others: middle), rise, fall, wave, random.
void shapeRow(float* v, int n, int shape, bool levelLike) {
  static uint32_t seed = 0x2468ACEu;
  for (int i = 0; i < n; ++i) {
    const double u = static_cast<double>(i) / (n - 1);
    double x = 0.5;
    switch (shape) {
      case 0: x = levelLike ? 1.0 : 0.5; break;
      case 1: x = 0.1 + 0.85 * u; break;
      case 2: x = 0.95 - 0.85 * u; break;
      case 3: x = 0.5 + 0.4 * std::sin(u * 6 * kPiD); break;
      default:
        seed = seed * 1664525u + 1013904223u;
        x = 0.1 + 0.85 * ((seed >> 8) & 0xFFFF) / 65535.0;
        break;
    }
    v[i] = static_cast<float>(std::clamp(x, 0.0, 1.0));
  }
}

// A view-state segment row (not a parameter): returns the clicked index or -1.
int viewSeg(App& a, const Canvas& cv, const char* id, const char* const* labels, int n, int cur, float x, float y, float w, float h,
            const char* hint) {
  int hit = -1;
  ImGui::PushID(id);
  // K-542: one track; the hit cells are whole, touching slices and the faces sit inset inside the track
  const ImVec2 ta = cv.p(x, y), tb = cv.p(x + w, y + h);
  dusk::segTrack(cv, ta, tb);
  for (int i = 0; i < n; ++i) {
    ImVec2 p0, p1;
    ui::face::segmentRect(ta, tb, n, i, 0.0f, &p0, &p1);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    const bool vsHit = ImGui::InvisibleButton("##vs", ImVec2(p1.x - p0.x, p1.y - p0.y)); gsf::live::autoItem(id, {}, "#option:" + std::to_string(i)); if (vsHit) hit = i;
    if (a11ytree::collecting()) {  // K-475 A8c: one of the choices (a bank reads its letter or number: named "Bank A")
      char bankName[64];
      std::snprintf(bankName, sizeof bankName, i18n::tr("Bank %s"), labels[i]);  // (a whole format: the word order is the language's)
      a11ytree::node(a11y::Role::Radio, std::strstr(id, "bank") ? std::string(bankName) : std::string(i18n::tr(labels[i])));
      if (i == cur) a11ytree::states(a11y::state::Checked);
    }
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    dusk::segInTrack(cv, ta, tb, n, i, i == cur, hov, held, false, 0, labels[i], 10.0f, "banddelay::viewSeg");
    if (hov) a.setHint(hint);
    ImGui::PopID();
  }
  ImGui::PopID();
  return hit;
}

// A plain action button (raised face); returns true when clicked.
bool action(App& a, const Canvas& cv, const char* id, const char* label, float x, float y, float w, float h, const char* hint) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  ImGui::SetCursorScreenPos(p0);
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(p1.x - p0.x, p1.y - p0.y));
  // K-475 A8c: named as it reads; one that reads an arrow ("→B") by what it does (its hint)
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Button, std::strncmp(label, "\xE2\x86", 2) == 0 ? i18n::tr(hint) : i18n::tr(label));
  const bool hov = ImGui::IsItemHovered();
  dusk::segFace(cv, p0, p1, false, hov, label, 10.0f);
  if (hov) a.setHint(hint);
  return clicked;
}

std::string bandHz(double hz) {
  char b[16];
  if (hz >= 1000) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
  else std::snprintf(b, sizeof b, "%.0f Hz", hz);
  return b;
}

// Bars on the log axis with a live spectrum behind; returns the hovered bar or -1. xs: each bar's centre (Hz).
int barGraph(App& a, const PluginTarget& t, const Canvas& cv, ImVec2 g0, ImVec2 g1, const float* vals, const double* hzs, int n, bool bipolar,
             ImU32 col) {
  {  // the output spectrum, faint, behind the bars
    float db[96];
    pui::spectrum(t.tap(a), t.key() ^ 0xBD, 96, db, a.engine.sampleRate());
    std::vector<ImVec2> sp;
    for (int i = 0; i < 96; ++i)
      sp.push_back(ImVec2(g0.x + (g1.x - g0.x) * static_cast<float>(i) / 95.0f, g1.y - std::clamp((db[i] + 90.0f) / 90.0f, 0.0f, 1.0f) * (g1.y - g0.y)));
    dusk::fillUnder(cv.dl, sp.data(), 96, g1.y, cv.c.text, 0.07f, 0.02f);
  }
  const ImVec2 m = ImGui::GetIO().MousePos;
  int hot = -1;
  const float bw = std::max(cv.d(2.0f), (g1.x - g0.x) / static_cast<float>(n) * 0.30f);
  if (ImGui::IsItemHovered() && m.x >= g0.x && m.x <= g1.x) {
    float best = 1e9f;
    for (int i = 0; i < n; ++i) {
      const float d = std::fabs(hzX(hzs[i], g0.x, g1.x) - m.x);
      if (d < best) best = d, hot = i;
    }
  }
  const float base = bipolar ? (g0.y + g1.y) * 0.5f : g1.y;
  for (int i = 0; i < n; ++i) {
    const float x = hzX(hzs[i], g0.x, g1.x), y = g1.y - vals[i] * (g1.y - g0.y);
    const bool h = i == hot;
    const ImU32 c = h ? cv.c.hot : col;
    dusk::vgradRect(cv.dl, ImVec2(x - bw, std::min(y, base)), ImVec2(x + bw, std::max(y, base) + 1.0f), theme::withAlpha(c, h ? 0.85f : 0.70f),
                    theme::withAlpha(c, h ? 0.45f : 0.28f), cv.d(1.5f));
    cv.dl->AddLine(ImVec2(x - bw, y), ImVec2(x + bw, y), c, cv.d(2.0f));
    if (h) cv.dl->AddRect(ImVec2(x - bw - cv.d(2.0f), g0.y), ImVec2(x + bw + cv.d(2.0f), g1.y), theme::withAlpha(cv.c.hot, 0.8f), cv.d(2.0f));
  }
  return hot;
}

// B2: the engine on the plugin header row.
pui::HeaderParts bandDelayHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  hb2::Row().choice(a, t, BdModel, i18n::N_("Engine"), i18n::N_("Engine: spectral (drawn curves over frequency) or band delays")).into(p);
  return p;
}
const pui::HeaderPartsReg kBandDelayHeader(kType, bandDelayHeader);

}  // namespace

void editorBandDelayK401(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  BdView& u = views()[t.key()];
  const bool bands = iv(st, BdModel) == 1;
  ImGui::PushID(kType);
  // B2: under the plugin header the engine switch is on its row (bandDelayHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, kType, !hdr);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? kBand : 0.0f);
  const auto& C = cv.c;
  const ImU32 col = theme::litRole(theme::role::kGraph), colB = theme::litRole(theme::role::kPaint);

  // ---- title band: the engine
  titleBand(a, cv, kType, kW, hdr ? 0 : 290);
  if (!hdr) {
    static const char* kEngines[2] = {"Spectral", "Band delays"};
    tag(cv, kW - kPad - 232, 15, "ENGINE", C.textDim, 1, true);
    dusk::segSwitch(a, t, cv, BdModel, kW - kPad - 224, 9, 224, kRowH, kEngines, 2);
  }

  // ---- band graph (y 44..232)
  constexpr float gy = 44, gh = 188;
  auto [w0, w1] = dusk::well(cv, kPad, gy, kW - 2 * kPad, gh);
  const BdGraphX gx = bdGraphX(w0.x, w1.x, cv.d(1.0f));  // K-544: the axis labels clear the first bar by 6 px
  const ImVec2 g0(gx.g0, w0.y + cv.d(26.0f)), g1(gx.g1, w1.y - cv.d(18.0f));
  // frequency grid
  for (double hz : {50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0})
    cv.dl->AddLine(ImVec2(hzX(hz, g0.x, g1.x), g0.y), ImVec2(hzX(hz, g0.x, g1.x), g1.y), hz == 100.0 || hz == 1000.0 || hz == 10000.0 ? C.gridLine : C.gridSub, 1.0f);
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (double hz : {100.0, 1000.0, 10000.0}) {
    const char* s = hz < 1000 ? "100" : hz < 10000 ? "1k" : "10k";
    cv.dl->AddText(ImVec2(hzX(hz, g0.x, g1.x) - ui::TextSizeExact(s).x * 0.5f, g1.y + cv.d(3.0f)), C.textDim, s);
  }
  ImGui::PopFont();
  ImGui::SetCursorScreenPos(g0);
  ImGui::InvisibleButton("##bands", ImVec2(g1.x - g0.x, g1.y - g0.y), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  gsf::live::item("bandGraph");
  const ImGuiID graphId = ImGui::GetItemID();
  const bool active = ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
  const ImGuiIO& io = ImGui::GetIO();
  auto yLabel = [&](float frac, const char* s) {
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    const float y = g1.y - frac * (g1.y - g0.y);
    cv.dl->AddLine(ImVec2(g0.x, y), ImVec2(g1.x, y), frac == 0.5f ? C.gridLine : C.gridSub, 1.0f);
    cv.dl->AddText(ImVec2(gx.labelRight - ui::TextSizeExact(s).x, y - cv.d(5.5f)), C.textDim, s);
    ImGui::PopFont();
  };
  char cap[96], right[96] = "";
  int hot = -1;

  if (!bands) {
    // Spectral engine: 32 points per target, two banks (A, B) morphed by Morph A/B.
    BandCurves c = parseBandCurves(st.data);
    const double tempo = std::max(1.0, a.doc.song().tempo);
    double maxT = pv(st, BdMaxTime, 0.8f);
    if (bv(st, BdSync)) maxT = kBdSyncBeats[std::clamp(iv(st, BdSyncTime), 0, 7)] * 60.0 / tempo;
    auto valText = [&](double v) -> std::string {
      char b[24];
      switch (u.target) {
        case BtDelay: std::snprintf(b, sizeof b, "%.0f ms", v * maxT * 1000); break;
        case BtPan:
          if (std::fabs(v - 0.5) < 0.01) return "C";
          std::snprintf(b, sizeof b, "%.0f%s", std::fabs(v - 0.5) * 200, v < 0.5 ? "L" : "R");
          break;
        default: std::snprintf(b, sizeof b, "%.0f%%", v * 100); break;
      }
      return b;
    };
    yLabel(0.0f, valText(0).c_str());
    yLabel(0.5f, valText(0.5).c_str());
    yLabel(1.0f, valText(1).c_str());
    double hzs[kBdPoints];
    for (int i = 0; i < kBdPoints; ++i) hzs[i] = bandPointHz(i);
    hot = barGraph(a, t, cv, g0, g1, c.v[u.bank][u.target], hzs, kBdPoints, u.target == BtPan, col);
    // The other bank (line) and the curve the engine plays (morphed, dashed accent).
    const double morph = pv(st, BdMorph);
    std::vector<ImVec2> other, mixed;
    for (int i = 0; i < kBdPoints; ++i) {
      const float x = hzX(hzs[i], g0.x, g1.x);
      other.push_back(ImVec2(x, g1.y - c.v[1 - u.bank][u.target][i] * (g1.y - g0.y)));
      const double mv = c.v[0][u.target][i] + (c.v[1][u.target][i] - c.v[0][u.target][i]) * morph;
      mixed.push_back(ImVec2(x, g1.y - static_cast<float>(mv) * (g1.y - g0.y)));
    }
    cv.dl->AddPolyline(other.data(), kBdPoints, theme::withAlpha(C.textDim, 0.75f), 0, cv.d(1.2f));
    for (int i = 0; i + 1 < kBdPoints; ++i) dusk::dashedLine(cv.dl, mixed[static_cast<size_t>(i)], mixed[static_cast<size_t>(i) + 1], colB, cv.d(4.0f), cv.d(3.0f), cv.d(1.6f));
    {  // legend
      ImGui::PushFont(nullptr, cv.font(9.5f));
      ImVec2 lp(w1.x - cv.d(300.0f), w0.y + cv.d(8.0f));
      lp.x = dusk::legendItem(cv, lp, theme::withAlpha(C.textDim, 0.75f), false, u.bank ? "bank A" : "bank B", C.textDim);
      dusk::legendItem(cv, lp, colB, true, "played (morph)", C.textDim);
      ImGui::PopFont();
    }
    static const char* kTn[BtCount] = {"DELAY", "FEEDBACK", "PAN", "LEVEL"};
    std::snprintf(cap, sizeof cap, "BANDS \xC2\xB7 %s, BANK %c \xC2\xB7 32 BANDS", kTn[u.target], u.bank ? 'B' : 'A');
    // Drawing: smooth strokes along the log axis (Alt: raw; Shift quantizes times).
    drawui::Spec spec;
    spec.surface = "banddelay";
    spec.p0 = g0;
    spec.p1 = g1;
    spec.raw = io.KeyShift && u.target == BtDelay;
    spec.axis.resize(kBdPoints);
    for (int i = 0; i < kBdPoints; ++i) spec.axis[static_cast<size_t>(i)] = (hzX(hzs[i], g0.x, g1.x) - g0.x) / (g1.x - g0.x);
    float v = std::clamp((g1.y - io.MousePos.y) / (g1.y - g0.y), 0.0f, 1.0f);
    if (spec.raw) v = std::round(v * 16) / 16;
    if (const std::vector<float>* res = drawui::stroke(a, graphId, active, (io.MousePos.x - g0.x) / (g1.x - g0.x), v, c.v[u.bank][u.target], kBdPoints, spec)) {
      for (int i = 0; i < kBdPoints; ++i) c.v[u.bank][u.target][i] = (*res)[static_cast<size_t>(i)];
      setCurves(a, t, c, "draw band curve", ui2::gestureKey(t, 0xBD00 + static_cast<uint64_t>(u.target)));
    }
    if (hot >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      c.v[u.bank][u.target][hot] = defaultBandCurves().v[u.bank][u.target][hot];
      setCurves(a, t, c, "reset band");
    }
    if (hot >= 0) {
      std::snprintf(right, sizeof right, "band %d \xC2\xB7 %s \xC2\xB7 %s", hot + 1, bandHz(hzs[hot]).c_str(), valText(c.v[u.bank][u.target][hot]).c_str());
      a.setHint(keycaps::fill(i18n::N_("Band %s: %s   (drag to draw, Alt: raw, Shift snaps times, right-click resets)"), {std::to_string(hot + 1), right}));
    }
  } else {
    // Band-delay engine: 16 fixed bands, 8 banks x (delay, volume, pan).
    float v[mbd::kVals];
    mbd::parseBanks(st.data, v);
    const int morphBank = std::clamp(static_cast<int>(std::lround(7.0 * pv(st, BdRMorph))), 0, 7);
    const int bank = u.rBank >= 0 ? std::clamp(u.rBank, 0, 7) : morphBank;
    const double scale = pv(st, BdRScale, 0.5f), maxS = std::fabs(2.0 * scale - 1.0) * (bv(st, BdRTenth) ? 0.1 : 1.0);
    const bool harmonic = bv(st, BdRHarmonic);
    auto bandSec = [&](double d) {  // the engine's delay law (sfx_mbd.h)
      if (harmonic) {
        const int k = static_cast<int>((2.0 * scale - 1.0) * 48.0);
        return std::min(1.0, 1.0 / (523.2512 * std::pow(2.0, k / 12.0) * std::pow(2.0, 4.0 * (d - 0.5))));
      }
      return (scale < 0.5 ? 1 - d : d) * maxS;
    };
    auto valText = [&](double x) -> std::string {
      char b[24];
      if (u.rTarget == 0) std::snprintf(b, sizeof b, "%.0f ms", bandSec(x) * 1000.0);
      else if (u.rTarget == 2) {
        if (std::fabs(x - 0.5) < 0.01) return "C";
        std::snprintf(b, sizeof b, "%.0f%s", std::fabs(x - 0.5) * 200, x < 0.5 ? "L" : "R");
      } else std::snprintf(b, sizeof b, "%.0f%%", x * 100);
      return b;
    };
    yLabel(0.0f, valText(0).c_str());
    yLabel(0.5f, valText(0.5).c_str());
    yLabel(1.0f, valText(1).c_str());
    double hzs[mbd::kBands];
    for (int b = 0; b < mbd::kBands; ++b) hzs[b] = b == 0 ? mbd::kEdge[0] * 0.75 : std::sqrt(static_cast<double>(mbd::kEdge[b - 1]) * mbd::kEdge[b]);
    float* row = &v[(bank * 3 + u.rTarget) * mbd::kBands];
    hot = barGraph(a, t, cv, g0, g1, row, hzs, mbd::kBands, u.rTarget == 2, col);
    static const char* kTn[3] = {"DELAY", "VOLUME", "PAN"};
    std::snprintf(cap, sizeof cap, "BANDS \xC2\xB7 %s, BANK %d%s \xC2\xB7 16 BANDS", kTn[u.rTarget], bank + 1, bank == morphBank ? " (MORPH)" : "");
    drawui::Spec spec;
    spec.surface = "banddelay";
    spec.p0 = g0;
    spec.p1 = g1;
    spec.axis.resize(mbd::kBands);
    for (int b = 0; b < mbd::kBands; ++b) spec.axis[static_cast<size_t>(b)] = (hzX(hzs[b], g0.x, g1.x) - g0.x) / (g1.x - g0.x);
    if (const std::vector<float>* res = drawui::stroke(a, graphId, active, (io.MousePos.x - g0.x) / (g1.x - g0.x),
                                                       std::clamp((g1.y - io.MousePos.y) / (g1.y - g0.y), 0.0f, 1.0f), row, mbd::kBands, spec)) {
      PluginState ns = st;
      for (int b = 0; b < mbd::kBands; ++b) row[b] = (*res)[static_cast<size_t>(b)];
      size_t at = ns.data.find("\nmbd8");
      if (at == std::string::npos) at = ns.data.find("mbd8");
      std::string d = at == std::string::npos ? ns.data : ns.data.substr(0, at);
      d += "\nmbd8";
      char buf[24];
      for (int i = 0; i < mbd::kVals; ++i) {
        std::snprintf(buf, sizeof buf, " %.9g", static_cast<double>(v[i]));
        d += buf;
      }
      ns.data = d;
      setPluginState(a, t, ns, "draw bands", t.key() ^ 0xB0D);
    }
    if (hot >= 0) {
      std::snprintf(right, sizeof right, "band %d \xC2\xB7 %s \xC2\xB7 %s", hot + 1, bandHz(hzs[hot]).c_str(), valText(row[hot]).c_str());
      a.setHint(keycaps::fill(i18n::N_("Band %s: %s   (drag to draw, Alt: raw)"), {std::to_string(hot + 1), right}));
    }
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  heading(cv, kPad + 10, gy + 8, kW - 2 * kPad - 20 - 30 - (bands ? 0.0f : 310.0f), cap, right, col);  // (30: the smoothing chip)
  // K-544: the smoothing chip sits in the caption row's right end, above the plot (it sat on the last bars)
  drawui::chip(a, "banddelay", ImVec2(g0.x, w0.y + cv.d(5.0f)), ImVec2(w1.x - cv.d(6.0f), g1.y));

  // ---- controls card (y 240..388): what is drawn, knobs, switches
  constexpr float cy = 240, ch = 148, r1 = cy + 12, r2 = cy + 48, r3 = cy + 114;
  dusk::card(cv, kPad, cy, kW - 2 * kPad, ch);
  constexpr float cx0 = 24, cw = kW - 48;
  const float slot = (cw - 5 * kGap) / 6.0f;  // six columns for the switch rows
  auto slotX = [&](int i) { return cx0 + (slot + kGap) * static_cast<float>(i); };
  static const char* kShapes[5] = {"Flat", "Rise", "Fall", "Wave", "Random"};
  static const char* kShapeHints[5] = {"Replace the curve: flat", "Replace the curve: rising with frequency", "Replace the curve: falling with frequency",
                                       "Replace the curve: a wave across the bands", "Replace the curve: random values"};
  const float shapeX = slotX(3), shapeW = cw - (shapeX - cx0), shapeCell = (shapeW - 4 * 8.0f) / 5.0f;  // K-544: separate actions a group gap apart
  if (!bands) {
    static const char* kTargets[BtCount] = {"Delay", "Feedback", "Pan", "Level"};
    const int ht = viewSeg(a, cv, "tgt", kTargets, BtCount, u.target, slotX(0), r1, slot * 2 + kGap, kRowH, "Which band curve the graph draws");
    if (ht >= 0) u.target = ht;
    static const char* kBanks[2] = {"A", "B"};
    const float bw = (slot - 6.0f) * 0.5f;
    const int hb = viewSeg(a, cv, "bank", kBanks, 2, u.bank, slotX(2), r1, bw * 2.0f - 30.0f, kRowH, "The bank being drawn (Morph A/B blends the two)");
    if (hb >= 0) u.bank = hb;
    const bool copyHit = action(a, cv, "##copy", u.bank ? "\xE2\x86\x92" "A" : "\xE2\x86\x92" "B", slotX(2) + bw * 2.0f - 22.0f, r1, slot - (bw * 2.0f - 22.0f), kRowH,  "Copy every curve of this bank to the other bank"); gsf::live::item("copyBank"); if (copyHit) {
      BandCurves c = parseBandCurves(st.data);
      std::copy(&c.v[u.bank][0][0], &c.v[u.bank][0][0] + BtCount * kBdPoints, &c.v[1 - u.bank][0][0]);
      setCurves(a, t, c, "copy band bank");
    }
    for (int i = 0; i < 5; ++i) {
      ImGui::PushID(300 + i);
      const bool shapeHit = action(a, cv, "##shape", kShapes[i], shapeX + (shapeCell + 8.0f) * static_cast<float>(i), r1, shapeCell, kRowH, kShapeHints[i]); gsf::live::item(("shapes/shape[#shape:" + std::to_string(i + 1) + "]").c_str()); if (shapeHit) {
        BandCurves c = parseBandCurves(st.data);
        shapeRow(c.v[u.bank][u.target], kBdPoints, i, u.target == BtLevel);
        setCurves(a, t, c, "band curve shape");
      }
      ImGui::PopID();
    }
    const bool sync = bv(st, BdSync);
    knobRow(a, t, cv,
            {{sync ? BdSyncTime : BdMaxTime, sync ? "Synced" : "Max time", sync ? std::function<std::string(double)>{} : [](double s) { return ms(s * 1000.0); }},
             {BdFeedback, "Feedback", pct},
             {BdSmooth, "Smoothing", [](double s) { return ms(s * 1000.0); }},
             {BdMorph, "Morph A/B", pct},
             {BdLowCut, "Low cut", hz},
             {BdDry, "Dry", pct},
             {BdWet, "Wet", pct}},
            cx0, r2, cw, col);
    dusk::togglePill(a, t, cv, BdSync, slotX(0), r3, slot, kRowH, "Tempo sync");
    dusk::togglePill(a, t, cv, BdKeepPitch, slotX(1), r3, slot, kRowH, "Keep pitch");
    tag(cv, slotX(3) - kGap, r3 + 6, "SATURATION", C.textDim, 1, true);
    dusk::segSwitch(a, t, cv, BdSat, slotX(3), r3, cw - (slotX(3) - cx0), kRowH);
  } else {
    static const char* kTargets[3] = {"Delay", "Volume", "Pan"};
    const int ht = viewSeg(a, cv, "rtgt", kTargets, 3, u.rTarget, slotX(0), r1, slot * 2 + kGap, kRowH, "Which band values the graph draws");
    if (ht >= 0) u.rTarget = ht;
    static const char* kBanks[8] = {"1", "2", "3", "4", "5", "6", "7", "8"};
    const int morphBank = std::clamp(static_cast<int>(std::lround(7.0 * pv(st, BdRMorph))), 0, 7);
    const int hb = viewSeg(a, cv, "rbank", kBanks, 8, u.rBank >= 0 ? u.rBank : morphBank, slotX(2), r1, slot, kRowH,
                           "The bank being drawn (Bank morph blends the eight)");
    if (hb >= 0) u.rBank = hb;
    for (int i = 0; i < 5; ++i) {
      ImGui::PushID(400 + i);
      if (action(a, cv, "##rshape", kShapes[i], shapeX + (shapeCell + 8.0f) * static_cast<float>(i), r1, shapeCell, kRowH, kShapeHints[i])) {
        float v[mbd::kVals];
        mbd::parseBanks(st.data, v);
        const int bank = u.rBank >= 0 ? u.rBank : morphBank;
        shapeRow(&v[(bank * 3 + u.rTarget) * mbd::kBands], mbd::kBands, i, u.rTarget == 1);
        PluginState ns = st;
        size_t at = ns.data.find("\nmbd8");
        if (at == std::string::npos) at = ns.data.find("mbd8");
        std::string d = at == std::string::npos ? ns.data : ns.data.substr(0, at);
        d += "\nmbd8";
        char buf[24];
        for (int k = 0; k < mbd::kVals; ++k) {
          std::snprintf(buf, sizeof buf, " %.9g", static_cast<double>(v[k]));
          d += buf;
        }
        ns.data = d;
        setPluginState(a, t, ns, "band shape");
      }
      ImGui::PopID();
    }
    knobRow(a, t, cv,
            {{BdRScale, "Time scale", [](double s) { char b[24]; std::snprintf(b, sizeof b, "%s%.0f ms", s < 0.5 ? "-" : "", std::fabs(2.0 * s - 1.0) * 1000.0); return std::string(b); }},
             {BdRFeedback, "Feedback", pct},
             {BdRSmooth, "Smoothing", [](double s) { return ms(s * 1000.0); }},
             {BdRMorph, "Bank morph", [](double m) { char b[16]; std::snprintf(b, sizeof b, "%.1f", 1.0 + 7.0 * m); return std::string(b); }},
             {BdRHp, "High pass", pct},
             {BdRMix, "Dry / wet", pct}},
            cx0, r2, cw, col);
    dusk::togglePill(a, t, cv, BdRTenth, slotX(0), r3, slot, kRowH, "Time x 0.1");
    dusk::togglePill(a, t, cv, BdRKeep, slotX(1), r3, slot, kRowH, "Keep pitch");
    dusk::togglePill(a, t, cv, BdRHarmonic, slotX(2), r3, slot, kRowH, "Harmonic");
    dusk::togglePill(a, t, cv, BdRWeight, slotX(3), r3, slot, kRowH, "Weighted fb");
    dusk::comboField(a, t, cv, BdRMode, slotX(4), r3, slot, kRowH, "Filters");
    dusk::comboField(a, t, cv, BdRSat, slotX(5), r3, slot, kRowH, "Sat");
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::spacefx
