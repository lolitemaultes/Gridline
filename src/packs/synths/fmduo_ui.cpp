// Gridline — "synths" pack, J-22: FM Duo editor (gl.fmduo), 760 × 414 design.
//   title band;
//   three columns of one width on one grid, each with four knob cells:
//     tone (waveform, octave, LFO rate, vibrato) over the carrier (its amplitude envelope drawn, attack,
//     decay, release and the modulators' thru level, which goes to the output beside the carrier);
//     modulator 1 and modulator 2 (coarse, fine, velocity and the frequency ratio read out; their index
//     envelope drawn; init, time, sustain, release);
//   the three rows of knobs and the graphs share their baselines across the columns;
//   the audition keyboard.
// Graphs follow the laws in fmduo_dsp.cpp (carrier rise e^(8a-8) s, fall e^(8d-5) s, held above 0.98,
// release e^(5r-5) s; modulator init to sustain over e^(7t-6) s, release e^(8r-5) s, index 12 level^2),
// over two seconds with the key let go at 1.2 s.
#include "app/GsfLive.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include "b16_ui.h"
#include "dco.h"

namespace gl::packs::synths {

using namespace dco;

namespace {

constexpr float kW = 760.0f, kH = 414.0f;
constexpr const char* kType = "gl.fmduo";
constexpr double kSpan = 2.0, kHeld = 1.2;

double pv(const PluginState& st, int k, double def) {
  audit::stateRead(k);
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? std::clamp(static_cast<double>(st.params[static_cast<size_t>(k)]), 0.0, 1.0) : def;
}

double ratioOf(double coarse, double fine) {
  double r = std::floor(40.1 * coarse * coarse);
  if (fine < 0.5) {
    r += 0.2 * fine * fine;
  } else {
    static const double steps[5] = {0.25, 1.0 / 3.0, 0.5, 2.0 / 3.0, 0.75};
    r += steps[std::clamp(static_cast<int>(fine * 8.9) - 4, 0, 4)];
  }
  return r;
}

// A curve over the two seconds shown, in a well, with the key-up line.
void envPlot(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, ImU32 col, const char* title, const std::function<double(double)>& f, double top) {
  const auto& C = cv.c;
  const float padX = cv.d(6.0f), padT = cv.d(18.0f), padB = cv.d(5.0f);
  const float x0 = p0.x + padX, x1 = p1.x - padX, y0 = p0.y + padT, y1 = p1.y - padB;
  dusk::dashedLine(cv.dl, ImVec2(x0, y1), ImVec2(x1, y1), C.gridLine, cv.d(2.0f), cv.d(3.0f));
  const float kx = x0 + (x1 - x0) * static_cast<float>(kHeld / kSpan);
  dusk::dashedLine(cv.dl, ImVec2(kx, y0), ImVec2(kx, y1), C.gridSub, cv.d(2.0f), cv.d(3.0f));
  constexpr int N = 120;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double t = kSpan * i / N;
    const double v = std::clamp(f(t) / top, 0.0, 1.0);
    pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / N, y1 - static_cast<float>(v) * (y1 - y0));
  }
  dusk::fillUnder(cv.dl, pts, N + 1, y1, col, 0.20f, 0.0f, y0);
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.6f), C.dark);
  duskx::tag(cv, (p0.x - cv.o.x) / cv.s + 7.0f, (p0.y - cv.o.y) / cv.s + 4.0f, title, C.textDim);
  duskx::tag(cv, (p1.x - cv.o.x) / cv.s - 7.0f, (p0.y - cv.o.y) / cv.s + 4.0f, "2 s, key up at 1.2 s", C.textFaint, true);
}

std::string fmtSec(double t) { return b16::secs(t); }

}  // namespace

void drawFmDuoEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID(kType);
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  const auto& C = cv.c;
  const ImU32 colCar = C.hot, colM[2] = {theme::litRole(theme::role::kGraph), theme::litRole(theme::role::kStamp)};
  duskx::titleBand(a, cv, kType, 0, 0, kW);

  // The grid: three columns 240 wide from x 12, 8 apart; four knob cells of 55 inside each (10 px in).
  constexpr float colW = 240, gap = 8, cell = 55, kd = 30;
  auto colX = [&](int c) { return 12.0f + (colW + gap) * static_cast<float>(c); };
  auto cellX = [&](int c, int k) { return colX(c) + 10.0f + cell * (static_cast<float>(k) + 0.5f); };
  constexpr float row1 = 72, graphY = 176, graphH = 70, row3 = 256;

  // ---- tone (column 0, y 44..140): five cells of 44 (K-481: Level is the fifth)
  auto toneX = [&](int k) { return colX(0) + 10.0f + 44.0f * (static_cast<float>(k) + 0.5f); };
  b16::block(cv, colX(0), 44, colW, 96, colCar, "TONE");
  duskx::knobCompact(a, t, cv, FdWaveform, toneX(0), row1, kd, "Wave", 40, 0, false, false, b16::pct0);
  duskx::knobCompact(a, t, cv, FdOctave, toneX(1), row1, kd, "Octave", 40, 0, false, false, [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%+d", static_cast<int>(std::lround(v)));
    return std::string(b);
  });
  duskx::knobCompact(a, t, cv, FdLfoRate, toneX(2), row1, kd, "LFO rate", 40, 0, false, false, [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.1f Hz", 25.0 * v * v);
    return std::string(b);
  });
  duskx::knobCompact(a, t, cv, FdVibrato, toneX(3), row1, kd, "Vibrato", 40, 0, false, false, [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.0f ct", 50.0 * v * v);
    return std::string(b);
  });
  duskx::knobCompact(a, t, cv, FdLevel, toneX(4), row1, kd, "Level", 40, 0, false, false, b16::pct0);

  // ---- carrier (column 0, y 148..322)
  b16::block(cv, colX(0), 148, colW, 174, colCar, "CARRIER", "amplitude");
  {
    auto [w0, w1] = dusk::well(cv, colX(0) + 10, graphY, colW - 20, graphH);
    const double ta = std::exp(8 * pv(st, FdAttack, 0) - 8), d = pv(st, FdDecay, 0.65), td = d > 0.98 ? 1e9 : std::exp(8 * d - 5);
    const double tr = std::exp(5 * pv(st, FdRelease, 0.441) - 5);
    envPlot(cv, w0, w1, colCar, "LEVEL", [&](double tt) {
      const double rise = 1 - std::exp(-tt / std::max(1e-4, ta));
      return rise * (tt < kHeld ? std::exp(-tt / td) : std::exp(-kHeld / td) * std::exp(-(tt - kHeld) / std::max(1e-4, tr)));
    }, 1.0);
  }
  duskx::knobCompact(a, t, cv, FdAttack, cellX(0, 0), row3, kd, "Attack", cell - 4, colCar, false, false,
                     [](double v) { return fmtSec(std::exp(8 * v - 8)); });
  duskx::knobCompact(a, t, cv, FdDecay, cellX(0, 1), row3, kd, "Decay", cell - 4, colCar, false, false,
                     [](double v) { return v > 0.98 ? std::string("hold") : fmtSec(std::exp(8 * v - 5)); });
  duskx::knobCompact(a, t, cv, FdRelease, cellX(0, 2), row3, kd, "Release", cell - 4, colCar, false, false,
                     [](double v) { return fmtSec(std::exp(5 * v - 5)); });
  duskx::knobCompact(a, t, cv, FdModThru, cellX(0, 3), row3, kd, "Mod thru", cell - 4, 0, false, false,
                     [](double v) { return b16::pct0(0.25 * v * v); });

  // ---- modulators (columns 1 and 2, y 44..322)
  for (int m = 0; m < 2; ++m) {
    ImGui::PushID(m);
    const int b = m == 0 ? FdM1Coarse : FdM2Coarse;
    const int c = m + 1;
    const ImU32 col = colM[m];
    char title[16], ratio[24];
    std::snprintf(title, sizeof title, "MODULATOR %d", m + 1);
    const double r = ratioOf(pv(st, b, 0.85), pv(st, b + 1, 0.329));
    std::snprintf(ratio, sizeof ratio, "x%.2f", r);
    b16::block(cv, colX(c), 44, colW, 278, col, title);
    duskx::knobCompact(a, t, cv, b, cellX(c, 0), row1, kd, "Coarse", cell - 4, col, false, false, [](double v) {
      char s[16];
      std::snprintf(s, sizeof s, "x%d", static_cast<int>(std::floor(40.1 * v * v)));
      return std::string(s);
    });
    duskx::knobCompact(a, t, cv, b + 1, cellX(c, 1), row1, kd, "Fine", cell - 4, col, false, false, [](double v) {
      char s[16];
      std::snprintf(s, sizeof s, "+%.2f", ratioOf(0.0, v));
      return std::string(s);
    });
    duskx::knobCompact(a, t, cv, b + 6, cellX(c, 2), row1, kd, "Velocity", cell - 4, col, false, false, b16::pct0);
    {  // the fourth cell: the ratio the two knobs make
      const float x = cellX(c, 3) - (cell - 6) * 0.5f;
      dusk::well(cv, x, row1 - 2, cell - 6, 56);
      duskx::tag(cv, x + 6, row1 + 4, "RATIO", C.textFaint, false, true);
      ImGui::PushFont(app().fontMonoBold, cv.font(12.0f));
      const ImVec2 ts = ui::TextSizeExact(ratio);
      cv.dl->AddText(ImVec2(cv.p(x + (cell - 6) * 0.5f, 0).x - ts.x * 0.5f, cv.p(0, row1 + 24).y), col, ratio);
      ImGui::PopFont();
    }
    // Index envelope, on the carrier graph's row.
    dusk::caption(cv, colX(c) + 10, 157, colW - 20, "INDEX ENVELOPE");
    {
      auto [w0, w1] = dusk::well(cv, colX(c) + 10, graphY, colW - 20, graphH);
      const double init = pv(st, b + 2, 0), tm = std::exp(7 * pv(st, b + 3, 0.8) - 6), sus = pv(st, b + 4, 0);
      const double tr = std::exp(8 * pv(st, b + 5, 0.8) - 5);
      envPlot(cv, w0, w1, col, "INDEX", [&](double tt) {
        const double lv = tt < kHeld ? sus + (init - sus) * std::exp(-tt / tm)
                                     : (sus + (init - sus) * std::exp(-kHeld / tm)) * std::exp(-(tt - kHeld) / std::max(1e-4, tr));
        return 12.0 * lv * lv;
      }, 12.0 * std::max({init, sus, 0.05}) * std::max({init, sus, 0.05}));  // scaled to the envelope's own peak
      dusk::graphDrag(a, t, "##modgraph", w0, w1, b + 3, b + 2, "Index envelope: drag sideways for time, up or down for init");
      gsf::live::item(("modulators/modulator[#modulator:" + std::to_string(m + 1) + "]/graph").c_str());
    }
    duskx::knobCompact(a, t, cv, b + 2, cellX(c, 0), row3, kd, "Init", cell - 4, col, false, false, b16::pct0);
    duskx::knobCompact(a, t, cv, b + 3, cellX(c, 1), row3, kd, "Time", cell - 4, col, false, false,
                       [](double v) { return fmtSec(std::exp(7 * v - 6)); });
    duskx::knobCompact(a, t, cv, b + 4, cellX(c, 2), row3, kd, "Sustain", cell - 4, col, false, false, b16::pct0);
    duskx::knobCompact(a, t, cv, b + 5, cellX(c, 3), row3, kd, "Release", cell - 4, col, false, false,
                       [](double v) { return fmtSec(std::exp(8 * v - 5)); });
    ImGui::PopID();
  }

  // ---- audition keyboard (y 330..402)
  dusk::card(cv, 12, 330, kW - 24, 72);
  duskx::auditionKeys(a, t, cv, 20, 336, kW - 40, 60, 36, 36);

  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::synths
