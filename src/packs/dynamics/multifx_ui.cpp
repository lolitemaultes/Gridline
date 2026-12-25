// Gridline — "dynamics" pack: the Multi FX editor (gl.effector), Dusk Grid layout: the X / Y pad with the
// modulation path and the live position, the output spectrum, the modulation section (shape, rate, amounts and
// the cycle it makes at the song tempo), the effect bank and the levels. The engine switch picks the set shown:
// the reference engine reads its twelve stored values, the legacy engine its own eleven.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../../core/I18n.h"
#include "dyn_dusk_ui.h"
#include "effector_ref.h"
#include "hb2_parts.h"

namespace gl::packs::dynamics {

using i18n::tr;

namespace {

constexpr float kW = 860.0f, kH = 512.0f;
constexpr const char* kType = "gl.effector";

const char* const kRefNames[12] = {"Distort", "Crusher", "Flanger", "Phaser", "Filter", "Echo", "Reverb", "Panner", "Trance", "Stutter", "Vowel", "Ring"};
// Axis names of the reference effects; nullptr: the effect does not read that axis.
const char* const kRefAxes[12][2] = {{"Drive", "Band"},   {"Hold", "Bits"},      {"Depth", "Feedback"}, {"Frequency", "Feedback"},
                                     {"Cutoff", "Resonance"}, {"Feedback", "Tone"}, {"Size", "Damping"},  {"Pan", "Width"},
                                     {"Curve", "Floor"},  {nullptr, nullptr},    {"Vowel", "Formant"},  {"Frequency", nullptr}};

struct Tones {
  ImU32 pad, mod, fx, io, live;
};
Tones tones(const dk::Canvas& cv) { return {cv.c.hot, theme::litRole(theme::role::kStamp), cv.c.led, cv.c.mod, theme::litRole(theme::role::kMute)}; }

std::string pct(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%.0f%%", v * 100.0);
  return b;
}
std::string pctSigned(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%+.0f%%", v * 100.0);
  return b;
}
std::string dbText(double db) {
  char b[16];
  if (db <= -99.0) std::snprintf(b, sizeof b, "-inf dB");
  else std::snprintf(b, sizeof b, "%+.1f dB", db);
  return b;
}

// Shape value (-1..1) at phase ph of the reference LFO.
double refShape(int shape, double ph) {
  if (shape == 0) return std::sin(2 * 3.14159265358979 * ph);
  if (shape == 1) return 1 - 2 * ph;
  return ph <= 0.5 ? 1.0 : -1.0;
}

// The pad: grid, axis names, the modulation path, the set point and the live point; dragging moves X and Y.
void padWell(App& a, const PluginTarget& t, const dk::Canvas& cv, const PluginState& st, bool ref, int kind, const Tones& K, float x, float y, float w,
             float h, float liveX, float liveY) {
  auto [p0, p1] = dusk::well(cv, x, y, w, h);
  const int px = ref ? EfRawX : EfX, py = ref ? EfRawY : EfY;
  const char* ax = ref ? kRefAxes[kind][0] : effectorAxisLabel(kind, 0);
  const char* ay = ref ? kRefAxes[kind][1] : effectorAxisLabel(kind, 1);
  const float in = cv.d(10.0f);
  const ImVec2 q0(p0.x + in, p0.y + in), q1(p1.x - in, p1.y - in);
  auto at = [&](double u, double v) { return ImVec2(q0.x + static_cast<float>(u) * (q1.x - q0.x), q1.y - static_cast<float>(v) * (q1.y - q0.y)); };
  for (int k = 1; k < 4; ++k) {
    const float f = static_cast<float>(k) / 4.0f;
    cv.dl->AddLine(at(f, 0), at(f, 1), k == 2 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
    cv.dl->AddLine(at(0, f), at(1, f), k == 2 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
  }
  if (ref && kind == 4) {  // the filter turns from low-pass to high-pass where 0.8 x + 0.1 passes 0.5
    const ImVec2 s0 = at(0.5, 0), s1 = at(0.5, 1);
    dusk::dashedLine(cv.dl, s0, s1, theme::withAlpha(K.io, 0.8f), cv.d(4.0f), cv.d(3.0f), cv.d(1.2f));
  }
  const double X = ui::val(st, px), Y = ui::val(st, py);
  // Where the set point and the moving dot can stand: the pad's words keep clear of it.
  ImVec2 taken[128];
  int nTaken = 0;
  ImVec2 fill0, fill1;  // the area the random shapes move in: an even fill, a word may stand on it
  const ImU32 well = cv.c.wellBg | IM_COL32_A_MASK, filled = theme::mix(well, K.mod, 0.14f);
  taken[nTaken++] = at(X, Y);
  if (ref) {
    const double aX = efref::modAmount(ui::val(st, EfRawModX)), aY = efref::modAmount(ui::val(st, EfRawModY));
    if (aX != 0 || aY != 0) {  // one LFO moves both axes: the path is a line through the set point
      ImVec2 path[2] = {at(std::clamp(X - aX, 0.0, 1.0), std::clamp(Y - aY, 0.0, 1.0)), at(std::clamp(X + aX, 0.0, 1.0), std::clamp(Y + aY, 0.0, 1.0))};
      dusk::glowPoly(cv.dl, path, 2, theme::withAlpha(K.mod, 0.9f), cv.d(1.6f), cv.c.dark);
      for (const ImVec2& e : path) cv.dl->AddCircle(e, cv.d(3.0f), K.mod, 12, cv.d(1.2f));
      for (int i = 0; i <= 96; ++i) taken[nTaken++] = ImVec2(path[0].x + (path[1].x - path[0].x) * i / 96.0f, path[0].y + (path[1].y - path[0].y) * i / 96.0f);
    }
  } else {
    const double mx = ui::val(st, EfModX), my = ui::val(st, EfModY);
    const int shape = std::clamp(ui::ival(st, EfModShape), 0, 5);
    if (mx != 0 || my != 0) {
      if (shape >= 4) {  // random shapes: the area they move in
        const ImVec2 a0 = at(std::clamp(X - std::fabs(mx) * 0.5, 0.0, 1.0), std::clamp(Y - std::fabs(my) * 0.5, 0.0, 1.0));
        const ImVec2 a1 = at(std::clamp(X + std::fabs(mx) * 0.5, 0.0, 1.0), std::clamp(Y + std::fabs(my) * 0.5, 0.0, 1.0));
        cv.dl->AddRectFilled(ImVec2(a0.x, a1.y), ImVec2(a1.x, a0.y), theme::withAlpha(K.mod, 0.14f));
        fill0 = ImVec2(a0.x, a1.y), fill1 = ImVec2(a1.x, a0.y);
        cv.dl->AddRect(ImVec2(a0.x, a1.y), ImVec2(a1.x, a0.y), theme::withAlpha(K.mod, 0.7f), 0, 0, 1.0f);
        for (int i = 0; i < 121; ++i) taken[nTaken++] = ImVec2(a0.x + (a1.x - a0.x) * (i % 11) / 10.0f, a0.y + (a1.y - a0.y) * (i / 11) / 10.0f);
      } else {  // X follows the shape, Y the same shape a quarter cycle later
        ImVec2 path[97];
        for (int i = 0; i <= 96; ++i) {
          const double ph = i / 96.0;
          double q = ph + 0.25;
          q -= std::floor(q);
          path[i] = at(std::clamp(X + mx * 0.5 * effectorShape(shape, ph, 0, 0), 0.0, 1.0), std::clamp(Y + my * 0.5 * effectorShape(shape, q, 0, 0), 0.0, 1.0));
        }
        for (const ImVec2& p : path) taken[nTaken++] = p;
        dusk::glowPoly(cv.dl, path, 97, theme::withAlpha(K.mod, 0.9f), cv.d(1.4f), cv.c.dark);
      }
    }
  }
  // K-660: the pad's words stand at the edge that the set point, the path and the moving dot leave free, or beside a path that
  // takes both edges. Their ground is the colour they stand on, the pad's or the area's: it shows only where a line of the grid,
  // the path or the area's border would run through a word.
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const auto wide = [&](const char* s) { return ::gl::ui::TextSizeExact(s).x / cv.s; };
  const float yTop = y + 14, yBottom = y + h - 22;
  ImVec4 words[4];  // the words already placed (x, y, width)
  int nWords = 0;
  const auto free = [&](float wx, float ww, float wy, bool pointOnly = false, float more = 0) {
    for (int i = 0; i < nWords; ++i)
      if (words[i].y == wy && wx < words[i].x + words[i].z + 8 && wx + ww + 8 > words[i].x) return false;
    const ImVec2 a0 = cv.p(wx - 10 - more, wy - 9 - more), a1 = cv.p(wx + ww + 10 + more, wy + 20 + more);
    return std::none_of(taken, taken + (pointOnly ? 1 : nTaken), [&](const ImVec2& q) { return q.x > a0.x && q.x < a1.x && q.y > a0.y && q.y < a1.y; });
  };
  // One word: at its place, at the other edge, or slid along the edges as far as `last`.
  const auto place = [&](float& wx, float ww, float& wy, float first, float other, float step, float last) {
    for (float sx = wx; step > 0 ? sx <= last : sx >= last; sx += step)
      for (const float sy : {first, other})
        if (free(sx, ww, sy)) {
          wx = sx;
          wy = sy;
          return;
        }
    if (!free(wx, ww, first, true)) wy = other;  // (never over the set point)
  };
  const auto label = [&](float wx, float wy, float ww, ImU32 col, const char* s) {  // (4.8: thin letters do not reach their full ink)
    const ImVec2 a0 = cv.p(wx, wy), a1 = cv.p(wx + ww, wy + 11);  // (its letters)
    const bool on = a0.x - 3 > fill0.x && a0.y - 1 > fill0.y && a1.x + 3 < fill1.x && a1.y < fill1.y;  // (whole on the area)
    dusk::plotLabel(cv.dl, a0, theme::readableOnEach(col, {well, filled}, 4.8f), s, on ? filled : well);
  };
  const auto pair = [&](float x1, const char* s1, ImU32 c1, float x2, const char* s2, ImU32 c2, float first, float other, bool outward = false) {
    const float w1 = wide(s1), w2 = wide(s2), own1 = x1, own2 = x2;
    float y1 = first, y2 = first;
    // A pair stays where it stands while that place is free, and goes back to its own place only once that is free by 6 px
    // more: dragging the set point along the border does not make the words flip. (kept as the offsets from its own place)
    ImGuiStorage* mem = ImGui::GetStateStorage();
    const ImGuiID id = ImGui::GetID(outward ? "##efwordsF" : "##efwordsA");
    // (by value: a pointer into the storage is stale as soon as another entry is added, tests/imgui_storage_lint.py)
    const float dx1 = mem->GetFloat(id, 0), dx2 = mem->GetFloat(id + 1, 0);
    const int side = mem->GetInt(id + 2, 0);  // bit 0, 1: the word stands at the other edge
    const bool moved = side || dx1 != 0 || dx2 != 0;
    if (!free(x1, w1, first, false, moved ? 6.0f : 0.0f) || !free(x2, w2, first, false, moved ? 6.0f : 0.0f)) {
      const float ox1 = x1 + dx1, ox2 = x2 + dx2, oy1 = side & 1 ? other : first, oy2 = side & 2 ? other : first;
      if (moved && free(ox1, w1, oy1) && free(ox2, w2, oy2)) x1 = ox1, y1 = oy1, x2 = ox2, y2 = oy2;
      else if (free(x1, w1, other) && free(x2, w2, other)) y1 = y2 = other;  // both together where they can
      else {
        place(x1, w1, y1, first, other, outward ? -4.0f : 4.0f, outward ? x + 14 : x + w * 0.5f - w1 - 8);
        place(x2, w2, y2, first, other, outward ? 4.0f : -4.0f, outward ? x + w - 14 - w2 : x + w * 0.5f + 8);
      }
    }
    mem->SetFloat(id, x1 - own1);
    mem->SetFloat(id + 1, x2 - own2);
    mem->SetInt(id + 2, (y1 == other ? 1 : 0) | (y2 == other ? 2 : 0));
    words[nWords++] = ImVec4(x1, y1, w1, 0);
    words[nWords++] = ImVec4(x2, y2, w2, 0);
    label(x1, y1, w1, c1, s1);
    label(x2, y2, w2, c2, s2);
  };
  if (ref && kind == 4) {
    const float mid = (at(0.5, 0).x - cv.o.x) / cv.s;
    pair(mid - 8 - wide(tr("LOW-PASS")), tr("LOW-PASS"), cv.c.textDim, mid + 8, tr("HIGH-PASS"), cv.c.textDim, yTop, yBottom, true);
  }
  // Axis names at the edges, "not used" for an axis the effect does not read.
  char lx[48], ly[48];
  std::snprintf(lx, sizeof lx, "X  %s", ax ? ax : tr("not used by this effect"));
  std::snprintf(ly, sizeof ly, "Y  %s", ay ? ay : tr("not used by this effect"));
  pair(x + 14, lx, ax ? K.pad : cv.c.textDim, x + w - 14 - wide(ly), ly, ay ? K.mod : cv.c.textDim, yBottom, yTop);
  ImGui::PopFont();
  // The set point and the moving dot are above the words: over an area that fills the pad the dot passes them.
  const ImVec2 sp = at(X, Y);
  cv.dl->AddCircleFilled(sp, cv.d(6.0f), cv.c.wellBg, 18);
  cv.dl->AddCircle(sp, cv.d(6.0f), K.pad, 18, cv.d(2.0f));
  dusk::glowDot(cv.dl, at(liveX, liveY), cv.d(4.0f), K.live, cv.c.dark);
  const std::string hint = std::string("X / Y pad: drag to move ") + (ax ? ax : "X") + " across and " + (ay ? ay : "Y") + " up";
  // K-538: the values travel over the inset square the set point is drawn in (the whole well stays the hit area)
  dusk::graphDrag(a, t, "##efpad", p0, p1, ax ? px : -1, ay ? py : -1, hint, &q0, &q1);
  pui::DevPoints dp;  // (--dev-input "ptat ef.pad 0")
  dp.x0 = q0.x, dp.y0 = q0.y, dp.x1 = q1.x, dp.y1 = q1.y;
  dp.pts.assign(1, {X, Y, 0.0});
  dp.at.assign(1, sp);
  dp.drag = ImGui::IsItemActive() ? 0 : -1;
  pui::devPointsSet("ef.pad", dp);
  dp.pts.clear(), dp.at.clear(), dp.span = 1;  // ("pts ef.words": where the pad's words stand and how wide they are, design px)
  for (int i = 0; i < nWords; ++i) dp.pts.push_back({words[i].x, words[i].y, words[i].z}), dp.at.push_back(cv.p(words[i].x, words[i].y));
  dp.pts.push_back({(at(liveX, liveY).x - cv.o.x) / cv.s, (at(liveX, liveY).y - cv.o.y) / cv.s, 0.0}), dp.at.push_back(at(liveX, liveY));  // the last one: the dot
  pui::devPointsSet("ef.words", dp);
}

// Live output spectrum of the effect (its tap), on a log frequency axis.
void spectrumWell(App& a, const PluginTarget& t, const dk::Canvas& cv, const Tones& K, float x, float y, float w, float h) {
  auto [p0, p1] = dusk::well(cv, x, y, w, h);
  constexpr int N = 120;
  float db[N];
  pui::spectrum(t.tap(a), t.key() ^ 0x4546ull, N, db, a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0);
  const float top = p0.y + cv.d(6.0f), bot = p1.y - cv.d(16.0f);
  for (double hz : {50.0, 200.0, 1000.0, 5000.0, 15000.0}) {
    const float gx = pui::freqToX(hz, p0.x, p1.x - p0.x);
    cv.dl->AddLine(ImVec2(gx, top), ImVec2(gx, bot), cv.c.gridSub, 1.0f);
    char b[12];
    if (hz >= 1000) std::snprintf(b, sizeof b, "%.0fk", hz / 1000.0);
    else std::snprintf(b, sizeof b, "%.0f", hz);
    dk::tag(cv, (gx - cv.o.x) / cv.s + 3, y + h - 14, b, cv.c.textDim);
  }
  ImVec2 pts[N];
  bool any = false;
  for (int i = 0; i < N; ++i) {
    const float v = std::clamp((db[i] + 90.0f) / 90.0f, 0.0f, 1.0f);
    any = any || v > 0.01f;
    pts[i] = ImVec2(p0.x + (p1.x - p0.x) * (static_cast<float>(i) + 0.5f) / N, bot - v * (bot - top));
  }
  if (any) {
    dusk::fillUnder(cv.dl, pts, N, bot, K.io, 0.22f, 0.0f, top);
    dusk::glowPoly(cv.dl, pts, N, K.io, cv.d(1.4f), cv.c.dark);
  } else {
    dk::tag(cv, x + 10, y + 8, tr("NO SIGNAL"), cv.c.textDim);
  }
}

// One LFO cycle of the shape, with the set amounts as the two traces' heights.
void lfoWell(const dk::Canvas& cv, const PluginState& st, bool ref, const Tones& K, float x, float y, float w, float h) {
  auto [p0, p1] = dusk::well(cv, x, y, w, h);
  const float mid = std::round((p0.y + p1.y) * 0.5f) + 0.5f, amp = (p1.y - p0.y) * 0.5f - cv.d(8.0f);
  cv.dl->AddLine(ImVec2(p0.x + cv.d(4.0f), mid), ImVec2(p1.x - cv.d(4.0f), mid), cv.c.gridLine, 1.0f);
  constexpr int N = 97;
  ImVec2 px[N], py[N], pu[N];
  const int shape = ref ? efref::shapeOf(ui::val(st, EfRawShape)) : std::clamp(ui::ival(st, EfModShape), 0, 5);
  const double aX = ref ? efref::modAmount(ui::val(st, EfRawModX)) : ui::val(st, EfModX);
  const double aY = ref ? efref::modAmount(ui::val(st, EfRawModY)) : ui::val(st, EfModY);
  static const double rnd[6] = {0.6, -0.4, 0.9, -0.7, 0.2, 0.6};
  for (int i = 0; i < N; ++i) {
    const double ph = i / static_cast<double>(N - 1);
    double v;
    if (ref) v = refShape(shape, ph);
    else if (shape < 4) v = effectorShape(shape, ph, 0, 0);
    else {
      const int seg = std::min(4, static_cast<int>(ph * 5));
      v = effectorShape(shape, ph * 5 - seg, rnd[seg], rnd[seg + 1]);
    }
    const float xx = p0.x + cv.d(4.0f) + (p1.x - p0.x - cv.d(8.0f)) * static_cast<float>(ph);
    pu[i] = ImVec2(xx, mid - static_cast<float>(v) * amp);
    px[i] = ImVec2(xx, mid - static_cast<float>(v * aX) * amp);
    double vy = v;
    if (!ref && shape < 4) {
      double q = ph + 0.25;
      vy = effectorShape(shape, q - std::floor(q), 0, 0);
    }
    py[i] = ImVec2(xx, mid - static_cast<float>(vy * aY) * amp);
  }
  cv.dl->AddPolyline(pu, N, cv.c.gridLine, 0, cv.d(1.0f));  // the shape at full depth; the traces are X and Y at their amounts
  dusk::glowPoly(cv.dl, py, N, theme::withAlpha(K.io, 0.85f), cv.d(1.3f), cv.c.dark);
  dusk::glowPoly(cv.dl, px, N, K.pad, cv.d(1.6f), cv.c.dark);
  dk::tag(cv, x + 6, y + 4, ref ? tr("ONE CYCLE") : (shape >= 4 ? tr("RANDOM STEPS, EXAMPLE") : tr("ONE CYCLE")), cv.c.textDim);
}

// B2: the engine and the effect switch on the plugin header row (the band's right slot). The effect's name stays
// on the output spectrum card.
pui::HeaderParts effectorHeader(App& a, const PluginTarget& t) {
  static const char* eng[2] = {i18n::N_("Legacy"), i18n::N_("Reference")};
  pui::HeaderParts p;
  const PluginState* sp = t.state(a.doc.song());
  const bool bypass = sp && ui::val(*sp, ui::val(*sp, EfModel) >= 0.5f ? EfRawBypass : EfBypass) >= 0.5f;
  p.switchesW = hb2::total({hb2::segW(i18n::N_("Engine"), eng, 2), hb2::togW(bypass ? i18n::N_("Effect bypassed") : i18n::N_("Effect on"))});
  p.switches = [](App& a2, const PluginTarget& t2) {
    const PluginState* s2 = t2.state(a2.doc.song());
    if (!s2) return;
    const int bp = ui::val(*s2, EfModel) >= 0.5f ? EfRawBypass : EfBypass;
    const bool off = ui::val(*s2, bp) >= 0.5f;
    hb2::Row r;
    hb2::seg(a2, t2, r, EfModel, i18n::N_("Engine"), eng, 2);
    hb2::tog(a2, t2, r, bp, off ? i18n::N_("Effect bypassed") : i18n::N_("Effect on"), i18n::N_("The effect: on, or bypassed (click to switch)"), false, true);
  };
  return p;
}
const pui::HeaderPartsReg kEffectorHeader(kType, effectorHeader);

}  // namespace

void editorEffector(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const bool ref = ui::val(st, EfModel) >= 0.5f;
  ImGui::PushID(kType);
  // B2: under the plugin header the band's switches are on its row (effectorHeader) and the band is left out; an
  // editor drawn alone (a device chain card) keeps its band.
  const bool hdr = pui::headerDrawn(t);
  const dk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  const Tones K = tones(cv);
  auto rt = ui::runtime(a, t);
  const int kind = ref ? efref::kindOf(ui::val(st, EfRawKind)) : std::clamp(ui::ival(st, EfKind), 0, kEfKinds - 1);
  float liveX = ui::val(st, ref ? EfRawX : EfX), liveY = ui::val(st, ref ? EfRawY : EfY);
  if (rt) liveX = rt->bands[0].load(), liveY = rt->bands[1].load();
  const float in = rt ? rt->input.load() : -120.f;
  const float out = ui::toDb(ui::tapPeak(t.tap(a), 800));
  const char* kindName = ref ? kRefNames[kind] : effectorKindName(kind);
  const bool bypass = ui::val(st, ref ? EfRawBypass : EfBypass) >= 0.5f;

  // ---- title band: engine, the effect, the effect switch
  if (!hdr) {
    dk::titleBand(a, cv, kType, 0, 0, kW, 520);
    static const char* eng[2] = {"Legacy", "Reference"};
    dk::tag(cv, 362, 15, tr("ENGINE"), cv.c.textDim, true);
    dk::segTone(a, t, cv, EfModel, 370, 8, 180, 24, eng, 2, cv.c.hot);
    char b[48];
    std::snprintf(b, sizeof b, "%s", kindName);
    dk::badge(cv, 560, 8, 130, 24, b, K.pad, !bypass);
    dk::toggleTone(a, t, cv, ref ? EfRawBypass : EfBypass, 700, 8, 148, 24, bypass ? tr("Effect bypassed") : tr("Effect on"), true, K.fx, false, true);
  }

  // ---- row 1: pad | spectrum and modulation
  {
    char cap[64];
    const char* ax = ref ? kRefAxes[kind][0] : effectorAxisLabel(kind, 0);
    const char* ay = ref ? kRefAxes[kind][1] : effectorAxisLabel(kind, 1);
    std::snprintf(cap, sizeof cap, "%s  x  %s", ax ? ax : "-", ay ? ay : "-");
    dk::cardHead(cv, 12, 44, 410, 290, tr("X / Y pad"), K.pad, cap);
    padWell(a, t, cv, st, ref, kind, K, 22, 70, 390, 214, liveX, liveY);
    char xl[40], yl[40];
    std::snprintf(xl, sizeof xl, "X  %s", ax ? ax : tr("not used"));
    std::snprintf(yl, sizeof yl, "Y  %s", ay ? ay : tr("not used"));
    dusk::valueBar(a, t, cv, ref ? EfRawX : EfX, 22, 294, 190, 28, xl, ax ? K.pad : cv.c.textDim, pct, !ax);
    dusk::valueBar(a, t, cv, ref ? EfRawY : EfY, 222, 294, 190, 28, yl, ay ? K.mod : cv.c.textDim, pct, !ay);
  }
  {
    dk::cardHead(cv, 430, 44, 418, 112, tr("Output spectrum"), K.io, kindName);
    spectrumWell(a, t, cv, K, 440, 70, 398, 78);
  }
  {
    const double tempo = a.doc.song().tempo > 0 ? a.doc.song().tempo : 120.0;
    double beats;
    if (ref) beats = efref::lengthBeats(ui::val(st, EfRawRate), ui::val(st, EfRawTempoRed));
    else beats = effectorRateBeats(std::clamp(ui::ival(st, EfModRate), 0, 7));
    char cap[48];
    std::snprintf(cap, sizeof cap, "%.3g beat  %.0f ms", beats, beats * 60000.0 / tempo);
    dk::cardHead(cv, 430, 164, 418, 170, tr("Modulation"), K.mod, cap);
    // K-544 (batch 4): the shape rows share the rate grid's row lines (same height, same bottom), the well above 8 px clear
    lfoWell(cv, st, ref, K, 440, 190, 150, ref ? 60 : 56);
    if (ref) {
      static const char* shp[3] = {"Sine", "Saw", "Square"};
      const int cur = efref::shapeOf(ui::val(st, EfRawShape));
      dk::segCells(a, t, cv, EfRawShape, 440, 258, 150, 34, shp, 3, cur, [](int i) { return i / 2.0; }, K.mod);
      static const char* rates[9] = {"1/8", "1/4", "3/8", "1/2", "3/4", "1", "2", "4", "8"};
      static const char* rateHints[9] = {"1/8 beat", "1/4 beat", "3/8 beat", "1/2 beat", "3/4 beat", "1 beat", "2 beats", "4 beats", "8 beats"};
      const int rc = efref::rateOf(ui::val(st, EfRawRate));
      dk::segCells(a, t, cv, EfRawRate, 600, 190, 108, 102, rates, 9, rc, [](int i) { return i / 8.0; }, K.mod, 9.4f, 3, false, rateHints);
      auto amt = [](double v) { return pctSigned(efref::modAmount(v)); };
      const bool useX = kRefAxes[kind][0] != nullptr, useY = kRefAxes[kind][1] != nullptr;
      dusk::tintKnob(a, t, cv, EfRawModX, 740, 190, 32, useX ? tr("Mod X") : tr("Mod X, unused"), 70, useX ? K.pad : cv.c.textDim, false, amt);
      dusk::tintKnob(a, t, cv, EfRawModY, 808, 190, 32, useY ? tr("Mod Y") : tr("Mod Y, unused"), 70, useY ? K.io : cv.c.textDim, false, amt);
      dusk::tintKnob(a, t, cv, EfRawTempoRed, 774, 260, 32, tr("Shorten"), 70, K.mod, false, pct);
      dk::tag(cv, 600, 302, tr("RATE IN BEATS"), cv.c.textDim);
      dk::tag(cv, 440, 302, tr("SHAPE"), cv.c.textDim);
    } else {
      static const char* shp[6] = {"Sine", "Tri", "Ramp", "Square", "Random", "Smooth"};
      dk::segTone(a, t, cv, EfModShape, 440, 254, 150, 64, shp, 6, K.mod, 9.2f, 2);
      static const char* rates[8] = {"1/16", "1/8", "1/4", "1/2", "1 bar", "2 bars", "4 bars", "8 bars"};
      dk::segTone(a, t, cv, EfModRate, 600, 190, 120, 128, rates, 8, K.mod, 9.2f, 4);
      dusk::tintKnob(a, t, cv, EfModX, 768, 190, 32, tr("Mod X"), 76, K.pad, false, pctSigned);
      dusk::tintKnob(a, t, cv, EfModY, 768, 260, 32, tr("Mod Y"), 76, K.io, false, pctSigned);
    }
  }

  // ---- row 2: effect bank | levels
  {
    dk::cardHead(cv, 12, 342, 560, 158, tr("Effect"), K.fx, ref ? tr("TAILS FADE OUT ON A CHANGE") : nullptr);
    if (ref) {
      dk::segCells(a, t, cv, EfRawKind, 22, 368, 540, 122, kRefNames, 12, kind, [](int i) { return i / 11.0; }, K.fx, 10.0f, 2);
    } else {
      static const char* names[kEfKinds];
      for (int k = 0; k < kEfKinds; ++k) names[k] = effectorKindName(k);
      dk::segTone(a, t, cv, EfKind, 22, 368, 540, 122, names, kEfKinds, K.fx, 10.0f, 2);
    }
  }
  {
    dk::cardHead(cv, 580, 342, 268, 158, tr("Levels"), K.io, nullptr);
    if (ref) {
      auto inDb = [](double v) { return dbText(v > 1e-6 ? 40.0 * std::log10(v) : -120.0); };
      auto outDb = [](double v) { return dbText(48.0 * v - 24.0); };
      dusk::tintKnob(a, t, cv, EfRawIn, 626, 372, 40, tr("Input"), 80, K.io, false, inDb);
      dusk::tintKnob(a, t, cv, EfRawMix, 714, 372, 40, tr("Wet"), 80, K.pad, false, pct);
      dusk::tintKnob(a, t, cv, EfRawOut, 802, 372, 40, tr("Output"), 80, K.io, false, outDb);
    } else {
      dusk::tintKnob(a, t, cv, EfInput, 626, 372, 40, tr("Input"), 80, K.io);
      dusk::tintKnob(a, t, cv, EfMix, 714, 372, 40, tr("Wet"), 80, K.pad, false, pct);
      dusk::tintKnob(a, t, cv, EfOutput, 802, 372, 40, tr("Output"), 80, K.io);
    }
    dk::levelField(cv, 590, 448, 120, 24, tr("In"), in, K.io);
    dk::levelField(cv, 718, 448, 120, 24, tr("Out"), out, K.fx);
  }
  hb2::trace(t, kType, cv.p(0, hdr ? 40.0f : 0.0f).y, cv.p(0, kH).y);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::dynamics
