// Gridline - K-541 Furrow: the page Trigger - the hits the effect hears, how it finds them, and what starts over on them.
#include <algorithm>
#include "../../core/Remote.h"
#include "furrow_ui.h"

namespace gl::packs::furrow {

bool hitsView(const Effect* fx, Hits& out);

namespace {

constexpr float kLane = 32;     // under the curve: a mark for every hit
const char* const kRestarts[] = {"Free", "Song", i18n::N_("On hits"), i18n::N_("MIDI notes")};

void picture(const Page& p, const Box& b) {
  const auto& P = theme::pal();
  p.dl->AddRectFilled(ImVec2(p.o.x + b.x, p.o.y + b.y), ImVec2(p.o.x + b.r(), p.o.y + b.b()), P.well, theme::radius());
  Hits h;
  const auto rt = p.a.builder.effectRuntime(p.t.owner, p.t.slot);
  if (rt && rt->fx) hitsView(rt->fx.get(), h);
  gsf::Canvas c("hits", p.rect(b), "the last three seconds of the trigger; its line sets Sensitivity");
  a11ytree::node(a11y::Role::Image, tr("Hits"));
  ImDrawList* dl = c.drawList();
  const float floor = b.h - kLane, top = 8, span = floor - top;
  const bool sound = p.get(FwTrSource) < 1.5;
  auto y = [&](double db) { return top + span * static_cast<float>(1 - std::clamp(db / Hits::kTop, 0.0, 1.0)); };
  auto x = [&](int i) { return b.w * static_cast<float>(i) / (Hits::kColumns - 1); };
  for (int s = 1; s < 3; ++s) dl->AddLine(c.toScreen({std::round(b.w * static_cast<float>(s) / 3), 0}), c.toScreen({std::round(b.w * static_cast<float>(s) / 3), b.h}), theme::withAlpha(P.text, 0.12f));
  dl->AddLine(c.toScreen({0, floor}), c.toScreen({b.w, floor}), theme::withAlpha(P.text, 0.12f));
  if (sound) {
    ImVec2 line[Hits::kColumns];
    for (int i = 0; i < Hits::kColumns; ++i) line[i] = c.toScreen({x(i), y(static_cast<double>(h.db[static_cast<size_t>(i)]))});
    under(dl, line, Hits::kColumns, c.toScreen({0, floor}).y, theme::withAlpha(P.text, 0.14f));
    for (int i = 1; i < Hits::kColumns; ++i) dl->AddLine(line[i - 1], line[i], P.text, 1.3f);  // no joins: a polyline's run past sharp turns
  } else {
    const char* s = tr("Listens to the notes that arrive, not to the sound");
    ImFont* f = ImGui::GetFont();
    const ImVec2 at = c.toScreen({b.w * 0.5f - textW(s) * 0.5f, 0});
    dl->AddText(f, size::kText, ImVec2(std::round(at.x), theme::textTop(f, size::kText, at.y, floor)), P.textDim, s);
  }
  for (int i = 0; i < Hits::kColumns; ++i)
    if (h.hit[static_cast<size_t>(i)]) {
      const float hx = gl::clampSafe(std::round(x(i)), 2.0f, b.w - 2);
      dl->AddRectFilled(c.toScreen({hx - 1, floor + 7}), c.toScreen({hx + 1, b.h - 7}), p.family);
    }
  if (sound) {  // the line a sound has to cross; dragging it is Sensitivity
    const float ty = std::round(y(hitThreshold(p.get(FwTrSens))));
    const bool over = c.hit("threshold", ImVec2(0, ty - 6), ImVec2(b.w, ty + 6)) && c.hovered();
    if (over && c.pressed()) p.v.held = -1;
    const bool held = p.v.held == -1 && c.active();
    if (over || held) p.a.setHint(tr("What stands above this line is a hit. Drag up or down: Sensitivity")), ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    dl->AddRectFilled(c.toScreen({0, ty}), c.toScreen({b.w, ty + (over || held ? 2.0f : 1.0f)}), P.hot);
    const char* s = tr("Threshold");
    ImFont* f = ImGui::GetFont();
    const ImVec2 at = c.toScreen({size::kGap, ty - (ty > 24 ? 18.0f : -2.0f)});
    dl->AddRectFilled(ImVec2(at.x - 3, at.y + 1), ImVec2(at.x + std::ceil(textW(s)) + 3, at.y + 15), P.well, 2);
    dl->AddText(f, size::kText, ImVec2(at.x, theme::textTop(f, size::kText, at.y, 16)), P.hot, s);
    if (held && c.dragging()) p.a.doc.setParam(p.t.pid(FwTrSens), std::clamp((18 - Hits::kTop * (1 - static_cast<double>((c.mouse().y - top) / span))) / 15, 0.0, 1.0), true);
  }
  if (p.v.held == -1 && !c.active()) p.v.held = 0;
  c.gesture(p.a.doc, "Trigger sensitivity");
}

void hits(const Page& p, const Box& b) {
  const auto& P = theme::pal();
  card(p, b, tr("Hits"));
  const float cy = b.y + size::kTitleRow * 0.5f, x1 = b.r() - size::kPad, sw = segments(p, FwTrSource), nw = std::ceil(textW(tr("Listen to"))) + 2 * size::kGap;
  const Box f{x1 - sw - nw, cy - size::kControl * 0.5f, sw + nw, size::kControl};
  {
    field(p, f, "sourceBox", tr("Listen to"));
    gsf::choice("source", p.bind(FwTrSource), p.rect({x1 - sw, f.y, sw, f.h}), choiceInField());
  }
  const float top = b.y + size::kTitleRow - 2, x0 = b.x + size::kPad, w = b.w - 2 * size::kPad;
  const Box g{x0, top, w, b.b() - size::kPad - size::kScale - 2 - top};
  picture(p, g);
  for (int s = 0; s < 4; ++s) {
    char t[16];
    std::snprintf(t, sizeof t, "-%d s", 3 - s);
    words(p, x0 + w * static_cast<float>(s) / 3, g.b() + size::kScale * 0.5f + 4, s == 3 ? tr("Now") : t, P.textDim, s == 0 ? 0 : s == 3 ? 1 : 0.5f, size::kText);  // (one face for the numbers and the word)
  }
}

// "Focus follows notes [Off | On]" and the last note, from x0 to x1.
void notes(const Page& p, float x0, float x1, float y) {
  const auto& P = theme::pal();
  words(p, x0, y + 7, tr(C_("musical notes", "Notes")), P.text, 0, size::kTitle, p.a.fontBold);
  const Box f{x0, y + 24, x1 - x0, size::kControl};
  {
    field(p, f, "followBox", tr("Focus follows notes"));
    gsf::toggle("follow", p.bind(FwTrFollow), p.rect({x1 - pairW(), f.y, pairW(), f.h}), switchInField());
  }
  Live live;
  char s[48] = "";
  if (look(p, live) && live.key >= 0) {
    const double hz = 440 * std::pow(2.0, (live.key - 69) / 12);
    std::snprintf(s, sizeof s, hz < 1000 ? "%s \xC2\xB7 %.1f Hz" : "%s \xC2\xB7 %.0f Hz", midiNoteName(static_cast<int>(live.key)).c_str(), hz);
  }
  const float cy = f.b() + size::kGap + 8;
  words(p, x0 + size::kGap, cy, tr("Last note"), P.textDim);
  words(p, x1 - size::kGap, cy, s[0] ? s : tr("None yet"), s[0] ? P.text : P.textDim, 1);
}

void detector(const Page& p, const Box& b, bool side) {
  card(p, b, tr("Detector"));
  const bool dim = p.get(FwTrSource) > 1.5;  // (notes need no finding)
  const float ky = b.y + size::kTitleRow + size::kKnob * 0.5f - 4;
  const Box k{b.x, 0, side ? b.w : std::floor(b.w * 0.6f), 0};
  const int n = side ? 2 : 4;
  auto put = [&](int i, const char* id, int param, const char* name) { knob(p, id, param, name, cell(k, i % n, n), ky + static_cast<float>(i / n) * 75, false, dim); };
  put(0, "sensitivity", FwTrSens, tr("Sensitivity")), put(1, "attack", FwTrAttack, tr("Attack")), put(2, "release", FwTrRelease, tr("Release")), put(3, "hold", FwTrHold, tr("Hold"));
  if (side) {
    const float line = std::floor(p.o.y + ky + 75 + size::kValue + 5 + size::kPad);
    p.dl->AddLine(ImVec2(p.o.x + b.x + size::kPad, line), ImVec2(p.o.x + b.r() - size::kPad, line), theme::pal().line);
    notes(p, b.x + size::kPad, b.r() - size::kPad, line - p.o.y + size::kPad);
  } else {
    const float line = std::floor(p.o.x + k.r());
    p.dl->AddLine(ImVec2(line, p.o.y + b.y + size::kPad), ImVec2(line, p.o.y + b.b() - size::kPad), theme::pal().line);
    notes(p, k.r() + size::kPad, b.r() - size::kPad, b.y + size::kTitleRow * 0.5f - 7);
  }
}

void resetLists(const Page& p, const Box& b, int columns) {
  const auto& P = theme::pal();
  card(p, b, tr("Restart"));
  const float w = std::floor((b.w - 2 * size::kPad - static_cast<float>(columns - 1) * size::kGap) / static_cast<float>(columns));
  float y = b.y + size::kTitleRow - 2;
  for (int i = 0; i <= kLfos; ++i) {
    const int k = i == 0 ? static_cast<int>(FwRestart) : lfoParam(i - 1, LfRestart), at = i % columns;
    if (i > 0 && at == 0) y += size::kControl + size::kGap;
    const Box f{b.x + size::kPad + static_cast<float>(at) * (w + size::kGap), y, at == columns - 1 ? b.w - 2 * size::kPad - static_cast<float>(at) * (w + size::kGap) : w, size::kControl};
    char id[16], name[32];
    std::snprintf(id, sizeof id, i ? "lfo%d" : "motion", i);
    if (i) std::snprintf(name, sizeof name, "      LFO %d", i);  // (room for its dot)
    else std::snprintf(name, sizeof name, "%s", tr("Motion"));
    list(p, id, f, name, tr(kRestarts[std::clamp(static_cast<int>(p.get(k)), 0, 3)]), i ? i18n::N_("When this LFO starts over") : i18n::N_("Restart: when the motion starts over"), [&] {
      for (int q = 0; q < 4; ++q) pickItem(p, kRestarts[q], k, q);
    });
    if (i) p.dl->AddCircleFilled(ImVec2(p.o.x + f.x + size::kGap + 5, p.o.y + f.y + f.h * 0.5f), 4, lfoColour(i - 1));
  }
  words(p, b.x + size::kPad, y + size::kControl + size::kGap + 7, tr("Free: keeps running. Song: follows the song position."), P.textDim);
  words(p, b.x + size::kPad, y + size::kControl + size::kGap + 25, tr("On hits: restarts on each detected hit. MIDI notes: restarts on each note."), P.textDim);
}

}  // namespace

float triggerPage(const Page& p, float w, float y, float end) {
  const gsf::live::Scope scope("trigger");
  const bool wide = w >= size::kWide;
  const int columns = wide ? 5 : 3, rows = (kLfos + columns) / columns;
  const float low = size::kTitleRow - 2 + static_cast<float>(rows) * (size::kControl + size::kGap) + 34 + size::kPad - 2;
  const Box r{0, end - low, w, low};
  if (wide) {
    const Box h{0, y, w - size::kGap - size::kSide, r.y - size::kGap - y};
    hits(p, h);
    detector(p, {h.r() + size::kGap, y, size::kSide, h.h}, true);
  } else {
    const float dh = size::kTitleRow - 4 + size::kKnob + size::kValue - size::kKnob * 0.5f + 5 + size::kPad;
    const Box d{0, r.y - size::kGap - dh, w, dh};
    hits(p, {0, y, w, d.y - size::kGap - y});
    detector(p, d, false);
  }
  resetLists(p, r, columns);
  return end;
}

}  // namespace gl::packs::furrow
