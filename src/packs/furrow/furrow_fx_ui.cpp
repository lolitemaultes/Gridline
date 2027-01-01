// Gridline - K-541 Furrow: the page Effects - Filter, Drive, Span and EQ, in the order they run in. Each has its picture:
// drawn from the engine's own curves, with handles for what it shows.
#include <algorithm>
#include <array>
#include <complex>
#include <functional>
#include "../../engine/EqDesign.h"
#include "furrow_ui.h"

namespace gl::packs::furrow {

namespace {

namespace sz {
using namespace furrow::size;
constexpr float kGraph = 132;     // the picture's width beside the knobs
constexpr float kRow = 77;                                    // from one row of knobs to the next
constexpr float kBeside = 420;                                // a card this wide has its picture beside the knobs
}  // namespace sz

struct Knob {
  const char* id;
  const char* name;
  int param;
  bool bipolar;
};
struct Module {
  const char* id;
  const char* name;
  int on, type;  // type: 0 none
  Knob knobs[6];
};
const Module kModules[4] = {
    {"filter", "Filter", FwFiOn, FwFiType,
     {{"cutoff", "Cutoff", FwFiCutoff, false}, {"resonance", "Resonance", FwFiReso, false}, {"drive", "Drive", FwFiDrive, false},
      {"keyTrack", "Key track", FwFiTrack, false}, {"spread", "Spread", FwFiSpread, true}, {"mix", "Mix", FwFiMix, false}}},
    {"drive", "Drive", FwDrOn, FwDrType,
     {{"amount", "Drive", FwDrDrive, false}, {"tone", "Tone", FwDrTone, true}, {"bias", "Bias", FwDrBias, true},
      {"output", "Output", FwDrOut, false}, {"mix", "Mix", FwDrMix, false}, {"oversample", "Oversample", FwDrHq, false}}},
    {"span", "Span", FwSpOn, 0,
     {{"depth", "Depth", FwSpDepth, false}, {"lift", "Lift", FwSpLift, false}, {"tame", "Tame", FwSpTame, false},
      {"speed", "Speed", FwSpSpeed, false}, {"output", "Output", FwSpOut, false}, {"mix", "Mix", FwSpMix, false}}},
    {"eq", "EQ", FwEqOn, 0,
     {{"low", "Low", FwEqLoGain, true}, {"bell", "Bell", FwEqBellGain, true}, {"high", "High", FwEqHiGain, true},
      {"bellFreq", "Bell freq", FwEqBellFreq, false}, {"bellQ", "Bell Q", FwEqBellQ, false}, {"output", "Output", FwEqOut, false}}},
};
// (the words above, for the translations)
[[maybe_unused]] const char* const kWords[] = {
    i18n::N_("Cutoff"), i18n::N_("Resonance"), i18n::N_("Key track"), i18n::N_("Tone"), i18n::N_("Bias"), i18n::N_("Oversample"), i18n::N_("Depth"), i18n::N_("Lift"),
    i18n::N_("Tame"), i18n::N_("Speed"), i18n::N_("Bell"), i18n::N_("Bell freq"), i18n::N_("Bell Q"), i18n::N_("Low"), i18n::N_("High"), i18n::N_("Span"), i18n::N_("EQ"),
    i18n::N_("Filter"), i18n::N_("Drive")};

// ---- the pictures ----
struct Graph {
  const Page& p;
  gsf::Canvas& c;
  int module;
  float w, h;  // inside the margins
  static constexpr float kIn = 8;
  ImVec2 at(double x, double y) const { return c.toScreen({kIn + static_cast<float>(x) * w, kIn + static_cast<float>(y) * h}); }  // 0 .. 1, downwards
  ImU32 ink() const { return theme::pal().text; }
  void curve(const std::function<double(double)>& f) const {  // f: 0 .. 1 -> 0 .. 1 downwards
    constexpr int kN = 120;
    ImVec2 line[kN + 1];
    for (int i = 0; i <= kN; ++i) line[i] = at(static_cast<double>(i) / kN, std::clamp(f(static_cast<double>(i) / kN), 0.0, 1.0));
    c.drawList()->AddPolyline(line, kN + 1, ink(), 0, 1.8f);
  }
  void grid(double level = 0.5) const {  // `level`: where nothing is added or taken
    const ImU32 col = theme::withAlpha(ink(), 0.08f);
    for (const double x : {0.25, 0.5, 0.75}) c.drawList()->AddLine(at(x, 0), at(x, 1), col);
    c.drawList()->AddLine(at(0, level), at(1, level), col);
  }
  // A handle: true while it is held. The nearest wins (the first drawn, when two lie together).
  bool handle(int i, const char* id, double x, double y, const char* hint) const {
    const ImVec2 s = at(x, y), l = c.toLocal(s);
    const int me = 1 + 4 * module + i;
    int& held = p.v.held;
    const bool over = c.hit(id, ImVec2(l.x - 9, l.y - 9), ImVec2(l.x + 9, l.y + 9));
    if (over && c.pressed() && held == 0) held = me;
    const bool mine = held == me;
    if (over || mine) p.a.setHint(tr(hint));
    c.drawList()->AddCircleFilled(s, 4.4f, theme::pal().well);
    c.drawList()->AddCircle(s, over || mine ? 5.0f : 4.4f, ink(), 0, 1.7f);
    return mine && c.active() && c.dragging();
  }
  void set(int k, double v) const { p.a.doc.setParam(p.t.pid(k), p.info.params[static_cast<size_t>(k)].clamp(v), true); }
  void move(int k, double by) const {  // a share of the knob's way
    const ParamDesc& d = p.info.params[static_cast<size_t>(k)];
    set(k, d.fromNormalized(std::clamp(d.toNormalized(p.get(k)) + by, 0.0, 1.0)));
  }
  double mouseX() const { return std::clamp(static_cast<double>((c.mouse().x - kIn) / w), 0.0, 1.0); }
  double mouseY() const { return std::clamp(static_cast<double>((c.mouse().y - kIn) / h), 0.0, 1.0); }
};

void filterPicture(const Graph& g) {
  const Page& p = g.p;
  const int type = static_cast<int>(p.get(FwFiType));
  const double hz = p.get(FwFiCutoff), r = p.get(FwFiReso), mix = p.get(FwFiMix);
  const double damp = type == FiHowl ? std::max(0.03, 2 - 2.15 * r) : 2 * std::pow(0.05, r);  // (as FxFilterUnit; Howl past its edge finds a level of its own)
  auto y = [&](double x) {
    const double f = axisHz(x) / hz;
    const std::complex<double> low = 1.0 / std::complex<double>(1 - f * f, damp * f), band = std::complex<double>(0, damp * f) * low;
    const std::complex<double> h = type == FiBand ? band : type == FiHigh ? -f * f * low : type == FiNotch ? 1.0 - band : low;
    return (24 - 20 * std::log10(std::max(std::abs(1.0 + mix * (h - 1.0)), 1e-4))) / 60;
  };
  g.grid(0.4), g.curve(y);
  const double x = std::clamp(axisAt(hz), 0.0, 1.0);
  if (g.handle(0, "cutoff", x, std::clamp(y(x), 0.0, 1.0), i18n::N_("Drag left or right: Cutoff. Up or down: Resonance"))) {
    g.set(FwFiCutoff, axisHz(g.mouseX()));
    g.move(FwFiReso, -static_cast<double>(g.c.dragDelta().y / g.h));
  }
}

void drivePicture(const Graph& g) {
  const Page& p = g.p;
  const DriveCurve d = driveSetting(static_cast<int>(p.get(FwDrType)), p.get(FwDrDrive), p.get(FwDrBias));
  const double rest = driveCurve(d.type, d.bias, d.c), mix = p.get(FwDrMix);
  g.grid();
  for (int i = 0; i < 16; ++i) g.c.drawList()->AddLine(g.at((i + 0.2) / 16, 1 - (i + 0.2) / 16), g.at((i + 0.7) / 16, 1 - (i + 0.7) / 16), theme::withAlpha(g.ink(), 0.3f));
  g.curve([&](double x) {
    const double in = 2 * x - 1, out = (1 - mix) * in + mix * d.level * (driveCurve(d.type, d.gain * in + d.bias, d.c) - rest);
    return 0.5 - 0.5 * out;
  });
  if (g.c.hovered()) p.a.setHint(tr("What goes in (left to right) and what comes out. Drag up or down: Drive"));
  if (g.c.pressed()) p.v.held = 1 + 4 * FxDrive;
  if (p.v.held == 1 + 4 * FxDrive && g.c.active() && g.c.dragging()) g.move(FwDrDrive, -static_cast<double>(g.c.dragDelta().y / g.h));
}

void spanPicture(const Graph& g) {
  const Page& p = g.p;
  const auto& P = theme::pal();
  Live live;
  if (!look(p, live)) live = Live();
  const double edge[4] = {0, axisAt(p.get(FwSpLowX)), axisAt(p.get(FwSpHighX)), 1};
  auto y = [](double db) { return std::clamp(-db / 78, 0.0, 1.0); };  // 0 .. -78 dB
  ImDrawList* dl = g.c.drawList();
  for (int b = 0; b < 3; ++b) {  // how loud the band comes in (the bar) and goes out (the line)
    ImVec2 a = g.at(edge[b], y(live.spanDb[b])), c = g.at(edge[b + 1], 1);
    a.x += 4, c.x -= 4;
    if (a.y < c.y) dl->AddRectFilled(a, c, theme::withAlpha(P.text, 0.3f), 2);
    if (live.spanDb[b] > -78) {
      const float ly = g.at(0, y(live.spanDb[b] + live.spanGain[b])).y;
      dl->AddRectFilled(ImVec2(a.x, ly - 1), ImVec2(c.x, ly + 1), p.family);
    }
  }
  for (const double db : {kSpanLow, kSpanHigh}) dl->AddLine(g.at(0, y(db)), g.at(1, y(db)), theme::withAlpha(P.text, 0.35f));
  if (g.c.hovered()) p.a.setHint(tr("Each band: how loud it comes in (bar) and goes out (line). Below the lower line it is lifted, above the upper one tamed"));
  for (int i = 0; i < 2; ++i) {
    const double x = edge[i + 1];
    dl->AddLine(g.at(x, 0), g.at(x, 1), P.text, 1.5f);
    if (g.handle(i, i ? "highSplit" : "lowSplit", x, 0, i ? i18n::N_("Drag: where the middle band ends") : i18n::N_("Drag: where the low band ends"))) g.set(i ? FwSpHighX : FwSpLowX, axisHz(g.mouseX()));
  }
}

void eqPicture(const Graph& g) {
  const Page& p = g.p;
  const double fs = p.a.engine.sampleRate() > 0 ? p.a.engine.sampleRate() : 48000.0;
  dsp::Biquad b[3];
  auto one = [&](int i, eqref::Kind kind, int f, int gain, double q) { eqref::matched(b[i], kind, p.get(f), fs, q, std::pow(10.0, p.get(gain) / 40)); };
  one(0, eqref::LShelf, FwEqLoFreq, FwEqLoGain, 0.7071), one(1, eqref::Peak, FwEqBellFreq, FwEqBellGain, p.get(FwEqBellQ)), one(2, eqref::HShelf, FwEqHiFreq, FwEqHiGain, 0.7071);
  auto y = [&](double x) {
    const std::complex<double> z = std::polar(1.0, -2 * kPi * std::min(axisHz(x), 0.49 * fs) / fs);
    double db = 0;
    for (const auto& q : b) db += 20 * std::log10(std::max(std::abs((q.b0 + z * (q.b1 + z * q.b2)) / (1.0 + z * (q.a1 + z * q.a2))), 1e-4));
    return 0.5 - db / 40;  // +20 .. -20 dB
  };
  g.grid(), g.curve(y);
  static const struct {
    int f, gain;
    const char *id, *hint;
  } kBands[3] = {{FwEqLoFreq, FwEqLoGain, "low", i18n::N_("Drag: the low shelf, its frequency and its gain")}, {FwEqBellFreq, FwEqBellGain, "bell", i18n::N_("Drag: the bell, its frequency and its gain")}, {FwEqHiFreq, FwEqHiGain, "high", i18n::N_("Drag: the high shelf, its frequency and its gain")}};
  for (int i = 0; i < 3; ++i) {
    const double x = std::clamp(axisAt(p.get(kBands[i].f)), 0.0, 1.0);
    if (g.handle(i, kBands[i].id, x, std::clamp(y(x), 0.0, 1.0), kBands[i].hint)) {
      g.set(kBands[i].f, axisHz(g.mouseX()));
      g.move(kBands[i].gain, -static_cast<double>(g.c.dragDelta().y / g.h) * 40 / 36);
    }
  }
}

int orderOf(const std::array<int, 4>& units) {
  for (int i = 0; i < 24; ++i)
    if (fxOrder(i) == units) return i;
  return 0;
}
void moveTo(const Page& p, int module, int place) {
  std::array<int, 4> units = fxOrder(static_cast<int>(p.get(FwOrder)));
  const auto from = std::find(units.begin(), units.end(), module);
  place = std::clamp(place, 0, 3);
  if (from == units.end() || from - units.begin() == place) return;
  if (from - units.begin() < place) std::rotate(from, from + 1, units.begin() + place + 1);
  else std::rotate(units.begin() + place, from, from + 1);
  p.a.doc.setParam(p.t.pid(FwOrder), orderOf(units), false);
}

void moduleCard(const Page& p, const Box& b, int place, int m) {
  const auto& P = theme::pal();
  const Module& u = kModules[m];
  const bool on = p.on(u.on), beside = b.w >= sz::kBeside;
  const gsf::live::Scope scope(u.id);
  card(p, b, "");
  const float cy = b.y + sz::kTitleRow * 0.5f;
  if (p.v.carried >= 0 && p.v.over == place && p.v.carried != m) p.dl->AddRectFilled(ImVec2(p.o.x + b.x, p.o.y + b.y), ImVec2(p.o.x + b.r(), p.o.y + b.b()), theme::withAlpha(P.text, 0.06f), theme::radiusLg());
  ImGui::PushID(m);
  {  // the grip and its place in the row
    const float s = sz::kControl, x = b.x + sz::kPad - 4;
    ImGui::SetCursorScreenPos(ImVec2(p.o.x + x, p.o.y + cy - s * 0.5f));
    const bool click = ImGui::InvisibleButton("##grip", ImVec2(s, s), ImGuiButtonFlags_EnableNav);
    gsf::live::item("grip");
    a11ytree::node(a11y::Role::Button, std::string(tr(u.name)) + ": " + tr("Drag to another place in the row, or click for a menu"));
    const bool over = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    if (over || held) p.a.setHint(tr("Drag to another place in the row, or click for a menu")), ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    ui::FocusRing();
    const bool moved = held && ImGui::IsMouseDragging(ImGuiMouseButton_Left);
    if (moved) p.v.carried = m;
    if (click && p.v.carried < 0) ImGui::OpenPopup("##place");
    icons::draw(p.dl, "grip-dots", ImVec2(p.o.x + x + s * 0.5f, p.o.y + cy), 14, over || held ? P.text : P.textFaint);
    if (ImGui::BeginPopup("##place")) {
      if (ImGui::MenuItem(tr("Move earlier"), nullptr, false, place > 0)) moveTo(p, m, place - 1);
      if (ImGui::MenuItem(tr("Move later"), nullptr, false, place < 3)) moveTo(p, m, place + 1);
      ImGui::EndPopup();
    }
  }
  float x = b.x + sz::kPad + 18;
  words(p, x, cy, std::to_string(place + 1).c_str(), P.textFaint, 0, sz::kText, p.a.fontMono);
  x += 13;
  words(p, x, cy, tr(u.name), on ? P.text : P.textDim, 0, sz::kTitle, p.a.fontBold);
  float name = 0;  // the locks and the Off | On pairs of the four cards stand in one column
  for (const Module& other : kModules) name = std::max(name, std::ceil(textW(tr(other.name), sz::kTitle, p.a.fontBold)));
  x = lock(p, SecFilter + m, tr(u.name), x + name, cy) + sz::kGap;
  gsf::toggle("on", p.bind(u.on), p.rect({x, cy - sz::kControl * 0.5f, pairW(), sz::kControl}), {gsf::ToggleSpec::OnOff, u.name});
  x += pairW() + sz::kPad;
  if (u.type) {
    const auto& names = p.info.params[static_cast<size_t>(u.type)].choices;
    float widest = 0;
    for (const auto& n : names) widest = std::max(widest, textW(tr(n.c_str())));
    const float lw = std::min(b.r() - sz::kPad - x, std::max(sz::kGraph + 24, std::ceil(widest + textW(tr("Type"))) + 24 + 3 * sz::kGap));
    list(p, "type", {b.r() - sz::kPad - lw, cy - sz::kControl * 0.5f, lw, sz::kControl}, tr("Type"), tr(names[static_cast<size_t>(gl::clampSafe(static_cast<int>(p.get(u.type)), 0, static_cast<int>(names.size()) - 1))].c_str()),
         m == FxFilter ? i18n::N_("The kind of filter") : i18n::N_("The kind of drive"), [&] {
           for (size_t i = 0; i < names.size(); ++i) pickItem(p, names[i].c_str(), u.type, static_cast<int>(i));
         });
  }
  const float top = b.y + sz::kTitleRow - 2;
  const Box g = beside ? Box{b.x + sz::kPad, top, sz::kGraph, b.b() - sz::kPad - top} : Box{b.x + sz::kPad, top, b.w - 2 * sz::kPad, b.b() - top - sz::kGap - 2 - sz::kKnob * 0.5f - sz::kRow - sz::kValue - 5 - sz::kPad};
  {
    p.dl->AddRectFilled(ImVec2(p.o.x + g.x, p.o.y + g.y), ImVec2(p.o.x + g.r(), p.o.y + g.b()), P.well, theme::radius());
    if (!on) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.5f);
    gsf::Canvas c("picture", p.rect(g), "an effect's curve and its handles");
    a11ytree::node(a11y::Role::Image, tr(u.name));
    const Graph graph{p, c, m, g.w - 2 * Graph::kIn, g.h - 2 * Graph::kIn};
    (m == FxFilter ? filterPicture : m == FxDrive ? drivePicture : m == FxSpan ? spanPicture : eqPicture)(graph);
    c.gesture(p.a.doc, m == FxFilter ? "Move the filter" : m == FxDrive ? "Drive amount" : m == FxSpan ? "Move a split" : "Move an EQ band");
    if (p.v.held > 4 * m && p.v.held <= 4 * m + 4 && !c.active()) p.v.held = 0;
    if (!on) {
      ImGui::PopStyleVar();
      c.drawList()->AddRectFilled(c.toScreen({0, 0}), c.toScreen({g.w, g.h}), theme::withAlpha(P.surface800, 0.5f), theme::radius());
    }
  }
  const Box k = beside ? Box{g.r(), 0, b.r() - g.r(), 0} : Box{b.x, 0, b.w, 0};
  const float ky = beside ? top + sz::kKnob * 0.5f + 2 : g.b() + sz::kGap + sz::kKnob * 0.5f + 2;
  for (int i = 0; i < 6; ++i) {
    const Knob& n = u.knobs[i];
    const float kx = cell(k, i % 3, 3), y = ky + static_cast<float>(i / 3) * sz::kRow;
    if (n.param == FwDrHq) {
      gsf::toggle(n.id, p.bind(n.param), p.rect({std::round(kx - pairW() * 0.5f), y - sz::kControl * 0.5f, pairW(), sz::kControl}), {gsf::ToggleSpec::OnOff, n.name, 0, !on});
      words(p, kx, y + sz::kLabel, tr(n.name), theme::withAlpha(P.text, on ? 1.0f : 0.5f), 0.5f);
      // (what it really does: 4 times up to 80 kHz, 2 times above, none from 170 kHz)
      char times[16];
      std::snprintf(times, sizeof times, "%d\xC3\x97", p.on(FwDrHq) ? 1 << fxStages(p.a.engine.sampleRate()) : 1);
      words(p, kx, y + sz::kValue, times, theme::withAlpha(P.textDim, on ? 1.0f : 0.5f), 0.5f, sz::kText, p.a.fontMono);
    } else {
      knob(p, n.id, n.param, tr(n.name), kx, y, n.bipolar, !on);
    }
  }
  ImGui::PopID();
}

}  // namespace

float effectsPage(const Page& p, float w, float y, float end) {
  const gsf::live::Scope scope("effects");
  const auto& P = theme::pal();
  const float cw = std::floor((w - sz::kGap) * 0.5f), lw = std::min(280.0f, cw), mid = y + sz::kControl * 0.5f;
  list(p, "scope", {w - lw, y, lw, sz::kControl}, tr("Kept bands bypass"), tr(p.get(FwScope) < 0.5 ? "Notches only" : "Notches and effects"), i18n::N_("What the kept lows and highs skip"),
       [&] { pickItem(p, "Notches only", FwScope, 0), pickItem(p, "Notches and effects", FwScope, 1); });
  const char* line = "";
  for (const char* l : {i18n::N_("Effects run after the notches, in order from 1 to 4. Drag a card by its grip to reorder."),
                        i18n::N_("Order: 1 to 4. Drag a card by its grip to reorder."), i18n::N_("From 1 to 4. Drag a grip to reorder."), ""}) {
    line = *l ? tr(l) : l;
    if (textW(line) + sz::kPad + sz::kGap <= w - lw) break;  // (the longest that fits)
  }
  words(p, sz::kPad, mid, line, P.textDim);
  y += sz::kControl + sz::kGap;
  const float ch = std::floor((end - y - size::kGap) * 0.5f);
  const std::array<int, 4> units = fxOrder(static_cast<int>(p.get(FwOrder)));
  const ImVec2 m = ImGui::GetIO().MousePos;
  p.v.over = p.v.carried < 0 ? -1 : (m.x - p.o.x > cw + sz::kGap * 0.5f ? 1 : 0) + (m.y - p.o.y > y + ch + sz::kGap * 0.5f ? 2 : 0);
  for (int i = 0; i < 4; ++i) moduleCard(p, {static_cast<float>(i % 2) * (cw + sz::kGap), y + static_cast<float>(i / 2) * (ch + sz::kGap), i % 2 ? w - cw - sz::kGap : cw, ch}, i, units[static_cast<size_t>(i)]);
  if (p.v.carried >= 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    moveTo(p, p.v.carried, p.v.over);
    p.v.carried = -1;
  }
  return end;
}

}  // namespace gl::packs::furrow
