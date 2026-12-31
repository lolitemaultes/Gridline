// Gridline — K-358 R1: locations in the app. See LocationsUi.h.
#include "LocationsUi.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
#include "App.h"
#include "J31Ui.h"
#include "RecordLook.h"
#include "Theme.h"
#include "Widgets.h"
#include "../core/I18n.h"
#include "../core/Locations.h"
#include "../core/Meter.h"
#include "imgui.h"

namespace gl::locui {

namespace {
int gPending = 0;  // a recall that waits for the take to stop (0: none)
int gLast = 0;     // the location recalled last
std::vector<float> gRecallX;  // (dev) each row's Recall button left edge, last frame drawn

bool takeRunning(const App& a) { return a.audioRecSession && !a.audioRecFinishing; }

void apply(App& a, const locations::Recall& r) {
  if (a.engine.mode() != PlayMode::Song) a.engine.setMode(PlayMode::Song);
  j31::songJump(a, r.pos);  // as "Jump here" (quantized when that option is on)
  if (r.selEnd > r.selStart) a.playlist.selStart = r.selStart, a.playlist.selEnd = r.selEnd;
}

// "5.1": bar and beat, 1-based, in the song's meter map.
std::string barBeat(const Song& s, Tick t) {
  const MeterMap::Bbt b = MeterMap(s).toBbt(t);
  return std::to_string(b.bar + 1) + "." + std::to_string(b.beat + 1);
}
}  // namespace

void recall(App& a, int number) {
  const locations::Recall r = locations::recall(a.doc.song(), number);
  if (r.found) gLast = number;
  if (!r.found) {
    a.notify(i18n::plural(number, C_("one", "There is no location %d"), C_("many", "There is no location %d")));
    return;
  }
  if (takeRunning(a)) {  // it would move the punch under a running take
    gPending = number;
    a.notify(i18n::plural(number, C_("one", "Location %d is recalled when the take stops"), C_("many", "Location %d is recalled when the take stops")));
    return;
  }
  gPending = 0;
  apply(a, r);
}

void store(App& a) {
  const bool sel = a.playlist.selEnd > a.playlist.selStart;
  const Tick pos = sel ? a.playlist.selStart : std::max<Tick>(0, static_cast<Tick>(a.engine.position()));
  const int at = locations::store(a.doc, pos, sel ? a.playlist.selEnd : -1);
  if (at < 0) {
    a.notify(i18n::tr("All 99 location numbers are used: free one on the Record window's Locations page"));
    return;
  }
  const Marker& m = a.doc.song().markers[static_cast<size_t>(at)];
  if (sel)
    a.notify(i18n::plural(m.location, C_("one", "Range location %d stored"), C_("many", "Range location %d stored")));
  else
    a.notify(i18n::plural(m.location, C_("one", "Location %d stored"), C_("many", "Location %d stored")));
}

void tick(App& a) {
  if (!gPending || takeRunning(a)) return;
  const int n = gPending;
  gPending = 0;
  const locations::Recall r = locations::recall(a.doc.song(), n);
  if (r.found) apply(a, r);
}

void markerMenuItems(App& a, int index) {
  const Song& s = a.doc.song();
  if (index < 0 || index >= static_cast<int>(s.markers.size())) return;
  const Marker& m = s.markers[static_cast<size_t>(index)];
  const std::string head = m.location ? i18n::plural(m.location, C_("one", "Location %d"), C_("many", "Location %d")) : std::string(i18n::tr("Location number"));
  if (ImGui::BeginMenu((head + "###locnum").c_str())) {
    if (ImGui::MenuItem(i18n::tr("None"), nullptr, m.location == 0)) locations::setNumber(a.doc, index, 0);
    ui::Hint("The marker is no location (it stays a marker)");
    const int free = locations::firstFree(s);
    if (free && m.location == 0) {
      if (ImGui::MenuItem(i18n::plural(free, C_("one", "First free (%d)"), C_("many", "First free (%d)")).c_str())) locations::setNumber(a.doc, index, free);
      ui::Hint("The lowest number no other marker has");
    }
    ImGui::Separator();
    for (int k = 1; k <= 9; ++k) {
      const int other = locations::indexOf(s, k);
      std::string l = std::to_string(k);
      if (other >= 0 && other != index) {
        const Marker& o = s.markers[static_cast<size_t>(other)];
        l += " (" + (o.name.empty() ? std::string(i18n::tr("Marker")) : o.name) + ")";
      }
      if (ImGui::MenuItem((l + "##loc" + std::to_string(k)).c_str(), nullptr, m.location == k)) locations::setNumber(a.doc, index, k);
      if (other >= 0 && other != index) ui::Hint("Another marker has this number: it moves here");
    }
    if (ImGui::BeginMenu(i18n::tr("More"))) {
      for (int k = 10; k <= locations::kMaxLocation; ++k) {
        const int other = locations::indexOf(s, k);
        const std::string l = std::to_string(k) + (other >= 0 && other != index ? "  *" : "");
        if (ImGui::MenuItem((l + "##loc" + std::to_string(k)).c_str(), nullptr, m.location == k)) locations::setNumber(a.doc, index, k);
      }
      ImGui::EndMenu();
    }
    ImGui::EndMenu();
  }
  ui::Hint("A location number recalls this marker from the Record window's Locations page, the Tracker's Song page or a key");
  const bool hasNext = std::any_of(s.markers.begin(), s.markers.end(), [&](const Marker& o) { return o.pos > m.pos; });
  if (m.isRange()) {
    if (ImGui::MenuItem(i18n::tr("Make it a point again"))) locations::setRange(a.doc, index, m.pos);
    ui::Hint("The marker no longer reaches to an end");
  } else if (ImGui::MenuItem(i18n::tr("Make it a range to the next marker"), nullptr, false, hasNext)) {
    locations::rangeToNext(a.doc, index);
  }
  if (!m.isRange()) ui::Hint(hasNext ? "Recalling it also selects up to the next marker (the punch range)" : "There is no marker after this one");
}

void selectionMenuItem(App& a) {
  const bool sel = a.playlist.selEnd > a.playlist.selStart;
  if (ImGui::MenuItem(i18n::tr("New range location from the selection"), nullptr, false, sel && locations::firstFree(a.doc.song()) > 0)) store(a);
  ui::Hint("A marker at the selection's start with the first free location number, reaching to its end");
}

void drawPage(App& a, bool recording) {
  const Song& s = a.doc.song();
  const auto& P = theme::pal();
  reclook::rlSection("LOCATIONS");
  int shown = 0;
  int del = -1;
  // bars.beats range in the house format of K-321's receipt::rangeText (which formats seconds): en dash, no spaces, "5.1–7.1"
  auto whereText = [&s](const Marker& m) { return barBeat(s, m.pos) + (m.isRange() ? "\xE2\x80\x93" + barBeat(s, m.end()) : std::string()); };
  gRecallX.clear();
  float valueW = 0;  // one column for the positions, so every row's buttons line up
  for (const Marker& m : s.markers)
    if (m.location) valueW = std::max(valueW, ImGui::CalcTextSize(whereText(m).c_str()).x);
  for (size_t i = 0; i < s.markers.size(); ++i) {
    const Marker& m = s.markers[i];
    if (!m.location) continue;
    ++shown;
    ImGui::PushID(static_cast<int>(i));
    const std::string name = std::to_string(m.location) + " " + (m.name.empty() ? std::string(i18n::tr("Marker")) : m.name);
    reclook::rlLabel(name.c_str());
    const float x0 = ImGui::GetCursorPosX();
    reclook::rlValue(whereText(m).c_str());
    ImGui::SameLine(x0 + valueW + theme::kS2);
    if (reclook::rlButton(a, i18n::tr("Recall"), reclook::Kind::Normal, 0,
                          m.isRange() ? "Moves the song position here and selects the range (the punch range)" : "Moves the song position here"))
      recall(a, m.location);
    gRecallX.push_back(ImGui::GetItemRectMin().x);
    ImGui::SameLine(0, theme::kS2);  // the group gap between buttons (K-544 CrowdCheck)
    if (reclook::rlButton(a, i18n::tr("Remove"), reclook::Kind::Normal, 0, "Takes the number off (the marker stays)")) del = static_cast<int>(i);
    ImGui::PopID();
  }
  if (!shown) {
    reclook::rlLabel("");
    reclook::rlValue(i18n::tr("None yet: store one below, or give a marker a number (right-click it on the ruler)"), P.textFaint);
  }
  if (del >= 0) locations::setNumber(a.doc, del, 0);
  reclook::rlSection("STORE");
  const bool sel = a.playlist.selEnd > a.playlist.selStart;
  reclook::rlLabel("New location");
  ImGui::BeginDisabled(locations::firstFree(s) == 0);
  if (reclook::rlButton(a, sel ? i18n::tr("Store the selection") : i18n::tr("Store the song position"), reclook::Kind::Normal, 0,
                        sel ? "A range location over the time selection, with the first free number" : "A location at the song position, with the first free number"))
    store(a);
  ImGui::EndDisabled();
  if (recording) {
    reclook::rlLabel("");
    reclook::rlValue(i18n::tr("While a take records, a recall waits until it stops"), P.textDim);
  }
}

int lastRecalled(App& a) { return gLast > 0 && locations::indexOf(a.doc.song(), gLast) >= 0 ? gLast : 0; }

int stepFrom(App& a, int from, int dir) {
  int best = 0;
  for (const Marker& m : a.doc.song().markers) {
    if (!m.location) continue;
    if (dir > 0 && m.location > from && (!best || m.location < best)) best = m.location;
    if (dir < 0 && (from == 0 || m.location < from) && (!best || m.location > best)) best = m.location;
  }
  return best;
}

std::string devReport(App& a) {
  const Song& s = a.doc.song();
  std::string r = "pending " + std::to_string(gPending) + " take " + (takeRunning(a) ? "1" : "0") + " sel " + std::to_string(a.playlist.selStart) + "-" + std::to_string(a.playlist.selEnd) + " locations";
  for (const Marker& m : s.markers)
    if (m.location) r += " " + std::to_string(m.location) + "@" + std::to_string(m.pos) + (m.isRange() ? "-" + std::to_string(m.end()) : "");
  r += " recallx";
  for (float x : gRecallX) r += " " + std::to_string(static_cast<int>(std::lround(x)));
  return r;
}

}  // namespace gl::locui
