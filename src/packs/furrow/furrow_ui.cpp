// Gridline - K-541 Furrow (gl.furrow): its window, laid out from the width it is given. The spectrum picture and the
// notch map take the room; knobs, buttons and words keep their size. Sizes, gaps and what the pages share are in
// furrow_ui.h; this file has the frame and the page Notches.
#include <algorithm>
#include <map>
#include <memory>
#include <random>
#include "../../../third_party/imgui/imgui_internal.h"
#include "../PacksUi.h"
#include "furrow_ui.h"

namespace gl::packs::furrow {

namespace {

using Views = std::map<std::pair<ImGuiContext*, uint64_t>, std::unique_ptr<View>>;
Views& views() {
  static Views all;
  return all;
}

// The context goes (a plugin window closed): what its windows remembered goes with it, their pictures too (as in
// icons/IconTexture.cpp).
void contextGone(ImGuiContext* ctx, ImGuiContextHook*) {
  Views& all = views();
  for (auto it = all.begin(); it != all.end();) {
    if (it->first.first != ctx) {
      ++it;
      continue;
    }
    if (ImTextureData* picture = it->second->picture) {
      if (ctx->UserTextures.contains(picture)) ImGui::UnregisterUserTexture(picture);
      IM_DELETE(picture);
    }
    it = all.erase(it);
  }
}

View& viewOf(const PluginTarget& t) {
  ImGuiContext* ctx = ImGui::GetCurrentContext();
  Views& all = views();
  const auto first = all.lower_bound({ctx, 0});
  if (first == all.end() || first->first.first != ctx) {
    ImGuiContextHook gone;
    gone.Type = ImGuiContextHookType_Shutdown;
    gone.Callback = contextGone;
    ImGui::AddContextHook(ctx, &gone);
  }
  auto& v = all[{ctx, t.key()}];
  if (!v) v = std::make_unique<View>(), v->levels.assign(static_cast<size_t>(kColumns * kRows), 0);
  return *v;
}

// ---- the running picture ----
ImU32 shade(uint8_t level, ImU32 ground, ImU32 family, ImU32 ink) {
  const float v = static_cast<float>(level) / 255.0f;
  const ImU32 grey = theme::mix(ground, ink, 0.18f), warm = theme::mix(theme::mix(ground, ink, 0.42f), family, 0.45f), bright = theme::mix(ink, family, 0.25f);
  if (v < 0.4f) return theme::mix(ground, grey, v / 0.4f);
  return v < 0.75f ? theme::mix(grey, warm, (v - 0.4f) / 0.35f) : theme::mix(warm, bright, (v - 0.75f) / 0.25f);
}

void paint(const Page& p, int row) {
  View& v = p.v;
  auto* out = static_cast<uint32_t*>(v.picture->GetPixelsAt(0, row));
  const uint8_t* in = &v.levels[static_cast<size_t>(row * kColumns)];
  static ImU32 table[256];
  static ImU32 of[3] = {};
  if (of[0] != v.ground || of[1] != p.family || of[2] != v.ink) {
    of[0] = v.ground, of[1] = p.family, of[2] = v.ink;
    for (int i = 0; i < 256; ++i) table[i] = shade(static_cast<uint8_t>(i), v.ground, p.family, v.ink);
  }
  for (int c = 0; c < kColumns; ++c) out[c] = table[in[c]];
}

void changed(ImTextureData* t, int y, int h) {  // these lines go to the graphics card
  if (t->Status != ImTextureStatus_OK && t->Status != ImTextureStatus_WantUpdates) return;  // (all of it goes there anyway)
  const ImTextureRect r{0, static_cast<unsigned short>(y), static_cast<unsigned short>(t->Width), static_cast<unsigned short>(h)};
  t->Updates.push_back(r);
  t->UpdateRect = r;
  t->UsedRect = {0, 0, static_cast<unsigned short>(t->Width), static_cast<unsigned short>(t->Height)};
  t->SetStatus(ImTextureStatus_WantUpdates);
}

void listen(const Page& p) {
  View& v = p.v;
  const auto& P = theme::pal();
  const ScopeTap* tap = v.input >= 0.5 ? p.t.inputTap(p.a) : p.t.tap(p.a);
  const double fs = p.a.engine.sampleRate() > 0 ? p.a.engine.sampleRate() : 48000.0;
  const size_t step = static_cast<size_t>(fs / 32);  // 32 lines a second
  int fresh = 0;
  if (tap) {
    const size_t now = tap->written();
    if (now < v.heard || now - v.heard > step * kRows) v.heard = now - std::min(now, step);
    if (now - v.heard >= step) {
      fresh = static_cast<int>((now - v.heard) / step);
      v.heard += static_cast<size_t>(fresh) * step;
      fresh = std::min(fresh, 16);
      std::array<uint8_t, kColumns> line{};
      if (v.row.work(*tap, fs, line.data())) {
        // From the line before towards the new sound, over all lines that are due: hits read as swells, and a slow screen
        // shows no steps.
        std::array<uint8_t, kColumns> before;
        std::copy_n(&v.levels[static_cast<size_t>((v.head + kRows - 1) % kRows * kColumns)], kColumns, before.begin());
        for (int k = 0; k < fresh; ++k) {
          uint8_t* to = &v.levels[static_cast<size_t>((v.head + k) % kRows * kColumns)];
          for (size_t q = 0; q < kColumns; ++q) to[q] = static_cast<uint8_t>((before[q] * (fresh - k) + line[q] * (k + 1) + (fresh + 1) / 2) / (fresh + 1));
        }
      } else {
        fresh = 0;
      }
    }
  }
  const bool colours = v.ground != P.well || v.ink != P.paper || !v.picture;
  if (!v.picture) {
    v.picture = IM_NEW(ImTextureData)();
    v.picture->Create(ImTextureFormat_RGBA32, kColumns, kRows);
    v.picture->SetStatus(ImTextureStatus_WantCreate);
    ImGui::RegisterUserTexture(v.picture);
  }
  if (colours) {
    v.ground = P.well, v.ink = P.dark ? P.paper : P.ink;
    for (int r = 0; r < kRows; ++r) paint(p, r);
    changed(v.picture, 0, kRows);
  }
  for (int k = 0; k < fresh; ++k) {
    if (!colours) paint(p, v.head), changed(v.picture, v.head, 1);
    v.head = (v.head + 1) % kRows;
  }
}

void bandMenu(const Page& p) {
  ImGui::TextDisabled("%s", tr("Kept bands bypass"));
  pickItem(p, "Notches only", FwScope, 0);
  pickItem(p, "Notches and effects", FwScope, 1);
  ImGui::Separator();
  ImGui::TextDisabled("%s", tr("Edge slope"));
  pickItem(p, "12 dB/oct", FwSlope, 0);
  pickItem(p, "24 dB/oct", FwSlope, 1);
  ImGui::Separator();
  for (const int k : {FwLowFreq, FwHighFreq})
    if (k == FwLowFreq ? ImGui::MenuItem(tr("Low edge back to 120 Hz")) : ImGui::MenuItem(tr("High edge back to 8 kHz"))) p.a.doc.setParam(p.t.pid(k), p.info.params[static_cast<size_t>(k)].def, false);
}

// An edge's value, short: "120 Hz", "8.0 kHz", "12 kHz"; and the room for the longest of them.
std::string edgeText(double hz) {
  char s[24];
  std::snprintf(s, sizeof s, hz < 999.5 ? "%.0f Hz" : hz < 9950 ? "%.1f kHz" : "%.0f kHz", hz < 999.5 ? hz : hz / 1000);
  return s;
}
float hertzW(const Page& p) { return std::ceil(textW("8.0 kHz", size::kText, p.a.fontMono)); }

// "Keep lows 120 Hz [Off | On]" on the title row, ending at x1. Returns where it starts.
float band(const Page& p, const char* id, const char* name, int onK, int freqK, float x1, float cy, bool withValue) {
  const auto& P = theme::pal();
  const bool on = p.on(onK);
  const std::string v = edgeText(p.get(freqK));
  const float nameW = textW(name), valueW = withValue ? hertzW(p) + size::kGap : 0, pw = pairW();
  const Box b{std::floor(x1 - (size::kGap + nameW + size::kGap + valueW + pw)), cy - size::kControl * 0.5f, 0, size::kControl};
  Box whole = b;
  whole.w = x1 - b.x;
  field(p, whole, onK == FwLowOn ? "keepLowsBox" : "keepHighsBox", name);
  if (withValue) words(p, x1 - pw - size::kGap, cy, v.c_str(), on ? P.text : P.textFaint, 1, size::kText, p.a.fontMono);
  const std::string spoken = std::string(name) + ": " + v;  // (the value also where the row has no room for it)
  gsf::toggle(id, p.bind(onK), p.rect({x1 - pw, b.y, pw, size::kControl}), switchInField(spoken.c_str()));
  if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(ImVec2(p.o.x + b.x, p.o.y + b.y), ImVec2(p.o.x + x1, p.o.y + b.b())))
    p.a.setHint(spoken + ", " + tr(on ? "On" : "Off"));
  return b.x;
}

void spectrum(const Page& p, const Box& b, float pictureH) {
  const auto& P = theme::pal();
  View& v = p.v;
  const float cy = b.y + size::kTitleRow * 0.5f, x0 = b.x + size::kPad, w = b.w - 2 * size::kPad;
  float x = b.r() - size::kPad;
  ParamDesc d;  // Output | Input: which sound the picture shows (this window only)
  d.name = i18n::N_("Spectrum shows"), d.kind = ParamKind::Choice, d.min = 0, d.max = 1, d.choices = {"Output", "Input"};
  const gsf::Binding shows = gsf::Binding::ref(&v.input, d);
  const Box showsAt{x - std::ceil(gsf::choiceSize(shows).x), cy - size::kControl * 0.5f, std::ceil(gsf::choiceSize(shows).x), size::kControl};
  x = showsAt.x - size::kGap;
  {
    const float words2 = textW(tr("Keep lows")) + textW(tr("Keep highs")) + 2 * (pairW() + 2 * size::kGap), titleW = textW(tr("Spectrum"), size::kTitle, p.a.fontBold) + 4 + size::kControl;
    const bool values = x - words2 - 2 * (hertzW(p) + size::kGap) - size::kGap >= x0 + titleW + size::kGap;
    // The lock always has its room; in the narrowest wide form a long language leaves the title out (the picture says it).
    const bool title = x - words2 - size::kGap >= x0 + titleW;
    togglelog::noteFit("furrow", "Spectrum", title), togglelog::noteFit("furrow", "Keep lows and highs: Hz", values);
    card(p, b, title ? tr("Spectrum") : "");
    lock(p, SecBands, tr("Spectrum"), title ? titleEnd(p, b, tr("Spectrum")) : x0 - 8, cy);
    gsf::choice("shows", shows, p.rect(showsAt));
    x = band(p, "keepHighs", tr("Keep highs"), FwHighOn, FwHighFreq, x, cy, values) - size::kGap;
    band(p, "keepLows", tr("Keep lows"), FwLowOn, FwLowFreq, x, cy, values);
  }

  listen(p);
  const float top = b.y + size::kTitleRow - 2, mapTop = top + pictureH + size::kGap;
  auto at = [&](double hz) { return static_cast<float>(std::clamp(axisAt(hz), 0.0, 1.0)) * w; };
  {
  gsf::Canvas c("spectrum", p.rect({x0, top, w, pictureH + size::kGap + size::kMap}), "the running spectrum, the kept bands' edges and the notch map");
  a11ytree::node(a11y::Role::Image, tr("Spectrum"));
  ImDrawList* dl = c.drawList();
  const ImVec2 q = c.toScreen({0, 0});

  // The picture: the newest line at its foot. The ring is drawn in two pieces.
  const int lines = std::min(kRows, static_cast<int>(pictureH)), first = (v.head - lines + kRows) % kRows, one = std::min(lines, kRows - first);
  auto piece = [&](float y, int row, int n) {
    if (n > 0) dl->AddImage(v.picture->GetTexRef(), ImVec2(q.x, q.y + y), ImVec2(q.x + w, q.y + y + static_cast<float>(n)), ImVec2(0, static_cast<float>(row) / kRows), ImVec2(1, static_cast<float>(row + n) / kRows));
  };
  piece(0, first, one), piece(static_cast<float>(one), 0, lines - one);

  // The notch map: how closely the notches stand, and where each one is now.
  const float my = q.y + pictureH + size::kGap, mh = size::kMap;
  dl->AddRectFilled(ImVec2(q.x, my), ImVec2(q.x + w, my + mh), P.well, theme::radius());
  Live live;
  const LadderShape set{p.get(FwCount), p.get(FwFocus), p.get(FwPinch), p.get(FwSharp), p.get(FwSpacing), p.get(FwSkew)};
  if (!look(p, live)) {  // (nothing has run yet: as it is set)
    live = {set, p.get(FwPhase) / 360, 0, 0, 1 + p.get(FwLayers), p.get(FwSpread), 48000};
  }
  v.notches.work(live), v.notches.line(set, live.fs > 0 ? live.fs : 48000);
  auto lineY = [&](double place) { return v.notches.lineY(place, mh); };
  for (const double hz : {100.0, 1000.0, 10000.0}) {
    const float gx = std::floor(q.x + at(hz));
    dl->AddLine(ImVec2(gx, q.y), ImVec2(gx, q.y + pictureH), theme::withAlpha(P.text, 0.16f));
    dl->AddLine(ImVec2(gx, my), ImVec2(gx, my + mh), theme::withAlpha(P.text, 0.09f));
  }
  {
    constexpr int kN = NotchView::kPoints / 4 + 1;
    ImVec2 line[kN];
    for (int i = 0; i < kN; ++i) line[i] = ImVec2(q.x + static_cast<float>(i) / (kN - 1) * w, my + lineY(static_cast<double>(i) / (kN - 1)));
    for (int i = 1; i < kN; ++i) {
      const ImVec2 foot0(line[i - 1].x, my + mh), foot1(line[i].x, my + mh);
      dl->AddQuadFilled(foot0, line[i - 1], line[i], foot1, theme::withAlpha(p.family, 0.18f));
    }
    dl->AddPolyline(line, kN, theme::withAlpha(p.family, 0.8f), 0, 1.5f);
  }
  const float lowX = std::floor(at(p.get(FwLowFreq))), highX = std::floor(at(p.get(FwHighFreq)));
  const bool lowOn = p.on(FwLowOn), highOn = p.on(FwHighOn);
  for (int i = 0; i < v.notches.count; ++i) {
    const float nx = v.notches.at[i] * w, deep = v.notches.depth[i];
    if (nx < 2 || nx > w - 2) continue;
    const bool kept = (lowOn && nx < lowX) || (highOn && nx > highX);
    dl->AddLine(ImVec2(q.x + nx, my + 5 + (1 - deep) * 13), ImVec2(q.x + nx, my + mh - 5 - (1 - deep) * 13), theme::withAlpha(P.text, kept ? 0.35f : 1.0f), 1.6f);
  }
  // The kept bands: veiled, with their edge; the tabs between picture and map move the edges.
  auto veil = [&](float x2, float x3) {
    if (x3 <= x2) return;
    dl->AddRectFilled(ImVec2(q.x + x2, q.y), ImVec2(q.x + x3, q.y + pictureH), theme::withAlpha(P.well, 0.55f));
    dl->AddRectFilled(ImVec2(q.x + x2, my), ImVec2(q.x + x3, my + mh), theme::withAlpha(P.well, 0.55f));
  };
  if (lowOn) veil(0, lowX);
  if (highOn) veil(highX, w);
  const ImVec2 m = c.mouse();
  auto tab = [&](const char* id, float tx, bool on, int which) {
    const bool near = c.hit(id, ImVec2(tx - 12, pictureH - 4), ImVec2(tx + 12, pictureH + size::kGap + 4)) || v.grabbed == which;
    if (on) dl->AddLine(ImVec2(q.x + tx, q.y), ImVec2(q.x + tx, my + mh), theme::withAlpha(P.text, 0.8f));
    const float ty = q.y + pictureH, half = std::min(10.0f, std::min(tx, w - tx));
    const ImU32 edge = theme::withAlpha(near ? P.text : P.textDim, on || near ? 1.0f : 0.6f);
    dl->AddRectFilled(ImVec2(q.x + tx - half, ty), ImVec2(q.x + tx + half, ty + size::kGap), P.surface700, size::kGap * 0.5f);
    dl->AddRect(ImVec2(q.x + tx - half, ty), ImVec2(q.x + tx + half, ty + size::kGap), edge, size::kGap * 0.5f);
    for (const float e : {-3.0f, 0.0f, 3.0f}) dl->AddLine(ImVec2(q.x + tx + e, ty + 2.5f), ImVec2(q.x + tx + e, ty + 5.5f), edge);
    return near;
  };
  const bool overLow = tab("lowEdge", lowX, lowOn, 1), overHigh = tab("highEdge", highX, highOn, 2);
  // The ring sits on the line at Focus: left and right moves Focus, up and down Pinch, which lifts and lowers the line.
  const float fx = at(p.get(FwFocus)), fy = pictureH + size::kGap + lineY(static_cast<double>(fx / w));
  const bool overMap = c.hit("focus", ImVec2(0, pictureH + size::kGap + 4), ImVec2(w, pictureH + size::kGap + mh)) || v.grabbed == 3;
  dl->AddCircleFilled(ImVec2(q.x + fx, q.y + fy), 6, P.well);
  dl->AddCircle(ImVec2(q.x + fx, q.y + fy), overMap ? 6.5f : 6, p.family, 0, 2.4f);

  c.gesture(p.a.doc, v.grabbed == 3 || (!overLow && !overHigh) ? "Move the notches" : "Move a kept band's edge");
  if (c.pressed()) v.grabbed = overLow ? 1 : overHigh ? 2 : overMap ? 3 : 0, v.grabX = std::hypot(m.x - fx, m.y - fy) <= NotchView::kRing + 2 ? fx - m.x : 0, v.grabY = -1;
  if (v.grabbed && c.active() && (c.dragging() || v.grabbed == 3)) {
    auto to = [&](int k, double value) { p.a.doc.setParam(p.t.pid(k), p.info.params[static_cast<size_t>(k)].clamp(value), true); };
    const double hz = axisHz(std::clamp(static_cast<double>(m.x) / w, 0.0, 1.0));
    if (v.grabbed == 1) to(FwLowFreq, hz);
    if (v.grabbed == 2) to(FwHighFreq, hz);
    if (v.grabbed == 3) {
      // Taken by the ring, it keeps its place under the mouse; a press beside it brings it there.
      if (c.dragging() && v.grabY < 0) v.grabY = m.y, v.grabPinch = p.get(FwPinch), v.grabX = v.grabX != 0 ? fx - m.x : 0;
      if (v.grabX == 0 || c.dragging()) to(FwFocus, axisHz(std::clamp(static_cast<double>(m.x + v.grabX) / w, 0.0, 1.0)));
      if (c.dragging()) to(FwPinch, v.grabPinch + (v.grabY - m.y) / 50.0);  // (2 % a pixel: at a low Pinch the line hardly moves)
    }
  }
  if (v.grabbed == 1 || v.grabbed == 2) {  // where the edge is, over its line
    const std::string s = p.bind(v.grabbed == 1 ? FwLowFreq : FwHighFreq).text(p.a.doc.song());
    const float tw = std::ceil(textW(s.c_str(), size::kText, p.a.fontMono)) + 16, tx = gl::clampSafe((v.grabbed == 1 ? lowX : highX) - tw * 0.5f, 4.0f, w - tw - 4), ty = q.y + pictureH - 28;
    dl->AddRectFilled(ImVec2(q.x + tx, ty), ImVec2(q.x + tx + tw, ty + 22), P.surface700, theme::radius());
    words(p, x0 + tx + tw * 0.5f, top + pictureH - 17, s.c_str(), P.text, 0.5f, size::kText, p.a.fontMono);
  }
  if (c.released() || !c.active()) v.grabbed = 0;
  if (overLow || overHigh) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW), p.a.setHint(tr(overLow ? "Drag: up to where the lows stay untouched. Right-click: slope and more" : "Drag: from where on the highs stay untouched. Right-click: slope and more"));
  else if (overMap) p.a.setHint(tr("Drag left or right: Focus, where the notches gather. Up or down: Pinch, how closely"));
  if (c.beginMenu()) {
    bandMenu(p);
    c.endMenu();
  }
  }
  const float ly = mapTop + size::kMap + size::kScale * 0.5f - 1;  // (one baseline with the values of the Output card beside it)
  words(p, x0, ly, "20", P.textFaint, 0, size::kText, p.a.fontMono);
  words(p, x0 + at(100), ly, "100", P.textFaint, 0.5f, size::kText, p.a.fontMono);
  words(p, x0 + at(1000), ly, "1k", P.textFaint, 0.5f, size::kText, p.a.fontMono);
  words(p, x0 + at(10000), ly, "10k", P.textFaint, 0.5f, size::kText, p.a.fontMono);
  words(p, x0 + w, ly, "20k", P.textFaint, 1, size::kText, p.a.fontMono);
}

// ---- the cards ----
constexpr float kKnobY = size::kTitleRow + size::kKnob * 0.5f - 4;     // the first row's knobs in a card
constexpr float kFootY = kKnobY + size::kValue + 8 + size::kGap;       // fields under one row of knobs
constexpr float kCardH = kFootY + size::kControl + size::kPad;         // a card with both

void ladder(const Page& p, const Box& b, bool twoRows) {
  card(p, b, tr("Notches"), SecNotches);
  const int n = twoRows ? 3 : 6;
  auto put = [&](int i, const char* id, int k, const char* name, bool bipolar = false) { knob(p, id, k, name, cell(b, i % n, n), b.y + kKnobY + static_cast<float>(i / n) * 75, bipolar); };
  put(0, "notches", FwCount, tr("Notches")), put(1, "focus", FwFocus, tr("Focus")), put(2, "pinch", FwPinch, tr("Pinch"), true);
  put(3, "sharpness", FwSharp, tr("Sharpness")), put(4, "spacing", FwSpacing, tr("Spacing")), put(5, "skew", FwSkew, tr("Skew"), true);
}

void output(const Page& p, const Box& b) {  // cells only; its title is the caller's
  const float cy = b.y + kKnobY, w = pairW(), last = std::max(w, std::ceil(textW(tr("Auto level")))), x = std::min(cell(b, 3, 4), b.r() - size::kPad - last * 0.5f);
  // Four even places; when the words need more, the three knobs share what is left of the last place.
  const bool even = cell(b, 2, 4) + std::max(textW(tr("Output")), size::kKnob + 4) * 0.5f + size::kGap <= x - last * 0.5f;
  const Box k = even ? b : Box{b.x, b.y, x - last * 0.5f - b.x + size::kPad - size::kGap, b.h};
  const int n = even ? 4 : 3;
  knob(p, "wet", FwWet, tr("Wet"), cell(k, 0, n), cy);
  knob(p, "mix", FwMix, tr("Mix"), cell(k, 1, n), cy);
  knob(p, "output", FwOut, tr("Output"), cell(k, 2, n), cy);
  gsf::toggle("autoLevel", p.bind(FwAuto), p.rect({std::round(x - w * 0.5f), cy - size::kControl * 0.5f, w, size::kControl}));
  words(p, x, cy + size::kLabel, tr("Auto level"), theme::pal().text, 0.5f);
}

void motion(const Page& p, const Box& b) {
  card(p, b, tr("Motion"), SecMotion);
  const bool note = p.on(FwClock);
  const float cy = b.y + size::kTitleRow * 0.5f, ky = b.y + kKnobY, fy = b.y + kFootY;
  if (note) {
    const float w = segments(p, FwDirection);
    gsf::choice("direction", p.bind(FwDirection), p.rect({b.r() - size::kPad - w, cy - size::kControl * 0.5f, w, size::kControl}));
  }
  if (note) knob(p, "note", FwNote, tr("Note"), cell(b, 0, 3), ky);
  else knob(p, "rate", FwRate, tr("Rate"), cell(b, 0, 3), ky, true);
  knob(p, "phase", FwPhase, tr("Phase"), cell(b, 1, 3), ky);
  knob(p, "stereo", FwStereo, tr("Stereo"), cell(b, 2, 3), ky);
  static const char* const kFeels[] = {"Straight", "Dotted", i18n::N_("Triplet")};
  static const char* const kRestarts[] = {"Free", "Song", i18n::N_("On hits"), i18n::N_("MIDI notes")};
  // Two lists of one width; when the words of one need more, the other gives what it can spare.
  const float both = b.w - 2 * size::kPad - size::kGap, half = std::floor(both * 0.5f);
  const float need1 = listNeed(tr("Clock"), kFeels, 3), need2 = listNeed(tr("Restart"), kRestarts, 4);
  const float w1 = need1 > half ? std::min(need1, std::max(half, both - need2)) : need2 > half ? std::max(need1, both - need2) : half;
  const char* clock = note ? kFeels[std::clamp(static_cast<int>(p.get(FwFeel)), 0, 2)] : "Hz";
  list(p, "clock", {b.x + size::kPad, fy, w1, size::kControl}, tr("Clock"), tr(clock), i18n::N_("Clock: a free rate in Hz, or note lengths of the song"), [&] {
    if (ImGui::MenuItem(tr("Hz"), nullptr, !note)) p.a.doc.setParam(p.t.pid(FwClock), 0, false);
    ImGui::Separator();
    ImGui::TextDisabled("%s", tr("Note"));
    for (int i = 0; i < 3; ++i)
      if (ImGui::MenuItem(tr(kFeels[i]), nullptr, note && static_cast<int>(p.get(FwFeel)) == i)) {
        const gsf::UndoGroup one(p.a.doc, "Clock");
        p.a.doc.setParam(p.t.pid(FwClock), 1, false), p.a.doc.setParam(p.t.pid(FwFeel), i, false);
      }
  });
  const float w2 = both - w1;
  list(p, "restart", {b.r() - size::kPad - w2, fy, w2, size::kControl}, tr("Restart"), tr(kRestarts[std::clamp(static_cast<int>(p.get(FwRestart)), 0, 3)]),
       i18n::N_("Restart: when the motion starts over"), [&] {
         for (int i = 0; i < 4; ++i) pickItem(p, kRestarts[i], FwRestart, i);
       });
}

void comb(const Page& p, const Box& b) {
  card(p, b, tr("Comb"), SecComb);
  knob(p, "offset", FwOffset, tr("Offset"), cell(b, 0, 2), b.y + kKnobY, true);
  knob(p, "spread", FwSpread, tr("Spread"), cell(b, 1, 2), b.y + kKnobY, false, p.get(FwLayers) < 0.5);
  const Box f{b.x + size::kPad, b.y + kFootY, b.w - 2 * size::kPad, size::kControl};
  const float name = size::kGap + std::ceil(textW(tr("Layers"))) + size::kGap;
  field(p, f, "layersBox", tr("Layers"));
  gsf::choice("layers", p.bind(FwLayers), p.rect({f.x + name, f.y, f.w - name, f.h}), choiceInField(true));
}

void scopeItems(const Page& p) {
  pickItem(p, "Notches only", FwScope, 0), gsf::live::item("scope[#option:0]");
  pickItem(p, "Notches and effects", FwScope, 1), gsf::live::item("scope[#option:1]");
}

// The three dots at the end of a card's title row, and the menu behind them.
template <class Items>
void more(const Page& p, const Box& b, float cy, const char* id, const std::string& name, const char* hint, Items&& items) {
  const float s = size::kControl, x = b.r() - size::kPad - s + 4;
  ImGui::PushID(id);
  ImGui::SetCursorScreenPos(ImVec2(p.o.x + x, p.o.y + cy - s * 0.5f));
  if (ImGui::InvisibleButton("##more", ImVec2(s, s), ImGuiButtonFlags_EnableNav)) ImGui::OpenPopup("##menu");
  gsf::live::item(id);
  a11ytree::node(a11y::Role::Button, name);
  const bool over = ImGui::IsItemHovered();
  if (over) p.a.setHint(hint);
  ui::FocusRing();
  icons::draw(p.dl, "ellipsis", ImVec2(p.o.x + x + s * 0.5f, p.o.y + cy), 16, over ? theme::pal().text : theme::pal().textDim);
  if (ImGui::BeginPopup("##menu")) {
    items();
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

void feedback(const Page& p, const Box& b) {
  const float tx = card(p, b, tr("Feedback"), SecFeedback) + size::kGap + 2;  // (+ 2: clear of the column of the Time knob below)
  const float cy = b.y + size::kTitleRow * 0.5f, ky = b.y + kKnobY, fy = b.y + kFootY;
  const bool off = !p.on(FwFbOn);
  gsf::toggle("feedback", p.bind(FwFbOn), p.rect({tx, cy - size::kControl * 0.5f, pairW(), size::kControl}));
  more(p, b, cy, "feedbackMenu", tr("Feedback"), tr("More for the feedback"), [&] {
    if (ImGui::MenuItem(tr("DC filter"), nullptr, p.on(FwFbDc))) p.bind(FwFbDc).flip(p.a.doc);
  });
  knob(p, "amount", FwFbAmount, tr("Amount"), cell(b, 0, 4), ky, false, off);
  knob(p, "time", FwFbTime, tr(C_("duration", "Time")), cell(b, 1, 4), ky, false, off);
  knob(p, "damp", FwFbDamp, tr("Damp"), cell(b, 2, 4), ky, false, off);
  knob(p, "ceiling", FwFbCeiling, tr("Ceiling"), cell(b, 3, 4), ky, false, off || !p.on(FwFbClip));
  if (off) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.5f);
  const float x0 = b.x + size::kPad, x1 = b.r() - size::kPad, polarity = segments(p, FwFbPolarity);
  float name = std::ceil(textW(tr("Polarity"))) + 2 * size::kGap;
  const float clipName = std::ceil(textW(tr("Soft clip"))), pair = 2 * size::kGap + clipName + pairW();
  const bool roomy = name + polarity + size::kGap + pair <= x1 - x0;
  const float clipW = roomy ? pair : clipName + 2 * size::kGap;
  const bool named = name + polarity + size::kGap + clipW <= x1 - x0;  // (Normal and Invert say it without the name)
  if (!named) name = 0;
  togglelog::noteFit("furrow", "Polarity", named);
  const ImU32 said = off ? theme::disabledInk(theme::pal(), theme::trackFill(theme::pal())) : theme::pal().textDim;
  const Box f{x0, fy, name + polarity, size::kControl};
  {
    field(p, f, "polarityBox", named ? tr("Polarity") : "", said);
    gsf::choice("polarity", p.bind(FwFbPolarity), p.rect({f.x + name, fy, polarity, f.h}), choiceInField(false, off));
  }
  if (roomy) {
    field(p, {x1 - clipW, fy, clipW, size::kControl}, "softClipBox", tr("Soft clip"), said);
    gsf::toggle("softClip", p.bind(FwFbClip), p.rect({x1 - pairW(), fy, pairW(), size::kControl}), switchInField("Soft clip", off));
  } else {  // one button with its name, tinted while on
    const ImVec2 a(p.o.x + x1 - clipW, p.o.y + fy), c(p.o.x + x1, p.o.y + fy + size::kControl);
    ImGui::SetCursorScreenPos(a);
    const bool on = p.on(FwFbClip);
    if (ImGui::InvisibleButton("##clip", ImVec2(clipW, size::kControl), ImGuiButtonFlags_EnableNav)) p.bind(FwFbClip).flip(p.a.doc);
    gsf::live::item("softClip", p.t.pid(FwFbClip));
    a11ytree::node(a11y::Role::Toggle, tr("Soft clip"), tr(on ? "On" : "Off"));
    a11ytree::states(on ? a11y::state::Pressed : 0);
    const auto look = ui::face::segment(p.dl, a, c, theme::radius(), on, ImGui::IsItemHovered(), ImGui::IsItemActive(), off, 0, "furrow");
    if (ImGui::IsItemHovered()) p.a.setHint(std::string(tr("Soft clip")) + ": " + tr(on ? "On" : "Off"));
    ui::FocusRing();
    words(p, x1 - clipW * 0.5f, fy + size::kControl * 0.5f, tr("Soft clip"), look.text, 0.5f);
  }
  if (off) ImGui::PopStyleVar();
}

// Where the page Notches ends; the other pages end there too, so nothing below them jumps.
float notchesEnd(float w, float y) {
  if (w >= size::kWide) return y + size::kTitleRow - 2 + size::kPicture + size::kGap + size::kMap + size::kScale + 7 + size::kGap + kCardH;
  return y + size::kTitleRow - 2 + size::kPictureLow + size::kGap + size::kMap + size::kScale + 7 + kKnobY + size::kValue + 5 + size::kPad + 2 * kCardH + 3 * size::kGap;
}

float notchesPage(const Page& p, float w, float y) {
  Box end;
  if (w >= size::kWide) {
    const float topH = size::kTitleRow - 2 + size::kPicture + size::kGap + size::kMap + size::kScale + 7;
    const Box s{0, y, w - size::kGap - size::kSide, topH}, n{w - size::kSide, y, size::kSide, topH};
    spectrum(p, s, size::kPicture);
    ladder(p, n, true);
    const float ly = n.b() - size::kPad - (size::kKnob * 0.5f + size::kValue + 4) - kKnobY + size::kKnob * 0.5f;
    const float line = std::floor(p.o.y + ly + 2);
    p.dl->AddLine(ImVec2(p.o.x + n.x + size::kPad, line), ImVec2(p.o.x + n.r() - size::kPad, line), theme::pal().line);
    words(p, n.x + size::kPad, ly + size::kTitleRow * 0.5f, tr("Output"), theme::pal().text, 0, size::kTitle, p.a.fontBold);
    lock(p, SecOutput, tr("Output"), titleEnd(p, n, tr("Output")), std::floor(ly + size::kTitleRow * 0.5f));
    more(p, n, std::floor(ly + size::kTitleRow * 0.5f), "outputMenu", tr("Output"), tr("More for the output"), [&] {
      ImGui::TextDisabled("%s", tr("Kept bands bypass"));
      scopeItems(p);
    });
    output(p, {n.x, ly, n.w, 0});
    // The room left over goes to the three cards by their number of knobs.
    const float y2 = s.b() + size::kGap, least = size::kMotion + size::kComb + 368 + 2 * size::kGap, more = std::max(0.0f, w - least) / 9;
    const Box m{0, y2, std::floor(size::kMotion - (w < least ? least - w : 0) + 3 * more), kCardH}, c{m.r() + size::kGap, y2, std::floor(size::kComb + 2 * more), kCardH};
    motion(p, m), comb(p, c), feedback(p, {c.r() + size::kGap, y2, w - c.r() - size::kGap, kCardH});
    end = m;
  } else {
    const float topH = size::kTitleRow - 2 + size::kPictureLow + size::kGap + size::kMap + size::kScale + 7;
    const Box s{0, y, w, topH}, n{0, s.b() + size::kGap, w, kKnobY + size::kValue + 5 + size::kPad};
    spectrum(p, s, size::kPictureLow);
    ladder(p, n, false);
    const float half = std::floor((w - size::kGap) * 0.5f);
    const Box m{0, n.b() + size::kGap, half, kCardH}, c{half + size::kGap, m.y, w - half - size::kGap, kCardH};
    motion(p, m), comb(p, c);
    const Box f{0, m.b() + size::kGap, half, kCardH}, u{c.x, f.y, c.w, kCardH};
    feedback(p, f);
    card(p, u, tr("Output"), SecOutput), output(p, u);
    list(p, "scope", {u.x + size::kPad, u.y + kFootY, u.w - 2 * size::kPad, size::kControl}, tr("Kept bands bypass"), tr(p.get(FwScope) < 0.5 ? "Notches only" : "Notches and effects"),
         i18n::N_("What the kept lows and highs skip"), [&] { scopeItems(p); });
    end = f;
  }
  return end.b();
}

// The three pages: one joined row, the open page softly tinted in the plugin's colour.
constexpr const char* kPages[] = {"Notches", "Effects", "Trigger"};
constexpr const char* kPageHints[] = {i18n::N_("The notches and how they move"), i18n::N_("Filter, drive, dynamics and EQ behind the notches"), i18n::N_("The hits, and what starts over on them")};
float tabW(const char* page) { return std::ceil(textW(tr(page))) + 24; }
float tabsWidth() { return tabW(kPages[0]) + tabW(kPages[1]) + tabW(kPages[2]) + 8; }
bool tabs(const Page& p, float cy, int& page) {
  const float s = pixelgrid::frameScale(), y0 = pixelgrid::edge(p.o.y + cy - size::kControl * 0.5f, s), y1 = pixelgrid::edge(p.o.y + cy + size::kControl * 0.5f, s);
  ui::face::track(p.dl, ImVec2(p.o.x, y0), ImVec2(p.o.x + tabsWidth(), y1), theme::radius() + 1);
  bool changed = false;
  float x = p.o.x + 2;
  ImGui::PushID("pages");
  for (int i = 0; i < 3; ++i) {
    const float w = tabW(kPages[i]);
    const char* word = tr(kPages[i]);
    ImGui::PushID(i);
    const float before = i > 0 ? 1.0f : 0.0f, after = i < 2 ? 1.0f : 0.0f;  // (the 2 px between two pages belong half to each)
    ImGui::SetCursorScreenPos(ImVec2(x - before, y0));
    if (ImGui::InvisibleButton(word, ImVec2(w + before + after, y1 - y0), ImGuiButtonFlags_EnableNav) && page != i) page = i, changed = true;
    a11ytree::node(a11y::Role::Tab, word);
    a11ytree::states(page == i ? a11y::state::Selected : 0);
    gsf::live::item(("page[#option:" + std::to_string(i) + "]").c_str());
    if (ImGui::IsItemHovered()) p.a.setHint(tr(kPageHints[i]));
    const auto look = ui::face::segment(p.dl, ImVec2(x, y0 + 2), ImVec2(x + w, y1 - 2), theme::radius(), page == i, ImGui::IsItemHovered(), ImGui::IsItemActive(), false, p.family, "furrow");
    ui::FocusRing();
    words(p, x - p.o.x + w * 0.5f, cy, word, look.text, 0.5f);
    ImGui::PopID();
    x += w + 2;
  }
  ImGui::PopID();
  return changed;
}

// Random: new values for every section without a lock, in one step. `x`: where it ends; `room`: what it may take.
// Its word goes only when it does not fit; the symbol alone is a square of one control's height.
void randomButton(const Page& p, float x, float cy, float room) {
  const auto& P = theme::pal();
  const std::string word = tr("Random");
  const float full = std::ceil(textW(word.c_str())) + 2 * size::kGap + 20;
  const bool worded = full <= room;
  togglelog::noteFit("furrow", "Random", worded);
  const float bw = worded ? full : size::kControl;
  if (press(p, "random", {x - bw, cy - size::kControl * 0.5f, bw, size::kControl}, "", i18n::N_("Random: new values for every section that is not locked"))) {
    const PluginState* now = p.t.state(p.a.doc.song());
    PluginState st = now ? *now : PluginState{};
    if (now && randomise(st, std::random_device{}())) gl::setPluginState(p.a, p.t, st, "Random");
    else p.a.notify(tr("Every section is locked, so Random has nothing to change"));
  }
  a11ytree::node(a11y::Role::Button, word);
  if (!worded) ui::Tooltip(word.c_str());
  icons::draw(p.dl, "dice-two", ImVec2(p.o.x + (worded ? x - bw + size::kGap + 7 : x - bw * 0.5f), p.o.y + cy), 14, P.text);
  if (worded) words(p, x - size::kGap, cy, word.c_str(), P.text, 1);
}

}  // namespace

bool drawEditor(App& a, const PluginTarget& t, float width) {
  const PluginInfo* info = t.info(a.doc.song());
  if (!info || info->type != "gl.furrow") return false;
  const float w = std::floor(std::max(width, 560.0f));
  Page p{a, t, viewOf(t), *info, ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), theme::familyAccent(theme::Family::Tone)};
  p.o = ImVec2(std::round(p.o.x), std::round(p.o.y));
  const gsf::live::Scope scope("furrow");
  ImGui::PushFont(nullptr, size::kText);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(9, 4));
  // Glide | Shift: how the notches move. It belongs to every page, so it stands above them.
  const float sw = segments(p, FwMode), mid = size::kTabs * 0.5f;
  gsf::choice("motion", p.bind(FwMode), p.rect({w - sw, mid - size::kControl * 0.5f, sw, size::kControl}));
  words(p, w - sw - size::kGap, mid, tr("Motion"), theme::pal().textDim, 1);
  const float left = w - sw - size::kGap - std::ceil(textW(tr("Motion"))) - size::kPad;
  randomButton(p, left, mid, left - tabsWidth() - size::kPad);
  int& page = pui::editorPage(t);
  page = std::clamp(page, 0, 2);
  if (tabs(p, mid, page))
    viewOf(t).editing = false;
  const float y = size::kTabs + size::kGap, foot = notchesEnd(w, y);
  readLinks(p);
  const float strip = foot + size::kGap, all = strip + kStrip;
  if (p.v.editing) {
    lfoPage(p, w, y, all);
  } else {
    page == 2 ? triggerPage(p, w, y, foot) : page == 1 ? effectsPage(p, w, y, foot) : notchesPage(p, w, y);
    lfoStrip(p, w, strip);
  }
  ImGui::SetCursorScreenPos(ImVec2(p.o.x, p.o.y + all));
  ImGui::Dummy(ImVec2(w, 1));
  ImGui::PopStyleVar();
  ImGui::PopFont();
  return true;
}

}  // namespace gl::packs::furrow
