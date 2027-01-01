#include "ToggleLog.h"
#include "../../third_party/imgui/imgui_internal.h"
#include <algorithm>
#include <cstdio>
#include <map>
#include <vector>

namespace gl::togglelog {
namespace {
struct Log {
  bool armed = false;
  std::string label;
  int faces = 0, on = 0, underlines = 0, litEdges = 0, untinted = 0;
  std::map<std::string, int> byWho, badWho;
  std::vector<std::string> fits, names, pairs, boxes;
  int cut = 0, focus = 0, slivers = 0, segCrowd = 0;
  std::vector<std::string> bases, sliverAt, crowdAt, fields, pairHeights;
  std::map<unsigned long long, std::pair<std::string, std::vector<ImVec4>>> switches;
};
Log& log() {
  static Log l;
  return l;
}
bool gCollect = false;  // (the crawl: every frame's switches)
int gFrame = -1;
}  // namespace

bool armed() { return log().armed; }

void note(const char* who, bool on, bool underline, bool litEdge, bool tinted) {
  Log& l = log();
  if (!l.armed) return;
  ++l.faces;
  ++l.byWho[who ? who : "?"];
  if (on) ++l.on;
  if (underline) ++l.underlines;
  if (litEdge) ++l.litEdges;
  if (on && !tinted) ++l.untinted;
  if (underline || litEdge || (on && !tinted)) ++l.badWho[who ? who : "?"];
}

void noteFit(const char* who, const char* label, bool fits, const char* form) {
  Log& l = log();
  if (!l.armed) return;
  if (!fits) ++l.cut;
  l.fits.push_back(std::string(who ? who : "?") + " \"" + (label ? label : "") + "\" " + (fits ? "ok" : "cut") + (form ? std::string(" ") + form : ""));
}

void noteName(const char* who, const char* name) {
  Log& l = log();
  if (!l.armed) return;
  l.names.push_back(std::string(who ? who : "?") + " \"" + (name ? name : "") + "\"");
}

void noteFocus() {
  Log& l = log();
  if (l.armed) ++l.focus;
}

void noteSpan(const char* who, float x0, float x1) {
  Log& l = log();
  if (!l.armed) return;
  if (x1 - x0 >= 0.5f) return;
  ++l.slivers;
  char b[160];
  std::snprintf(b, sizeof b, "%s %.1f %.1f", who ? who : "?", static_cast<double>(x0), static_cast<double>(x1));
  l.sliverAt.push_back(b);
}

void noteBase(const char* who, float y0, float y1, float baseline) {
  Log& l = log();
  if (!l.armed) return;
  char b[160];
  std::snprintf(b, sizeof b, "%s %.1f %.1f %.1f", who ? who : "?", static_cast<double>(y0), static_cast<double>(y1), static_cast<double>(baseline));
  l.bases.push_back(b);
}

void noteSegLabel(const char* who, const char* label, float pad) {
  Log& l = log();
  if (!l.armed || pad >= 3.0f) return;
  ++l.segCrowd;
  char b[200];
  std::snprintf(b, sizeof b, "%s \"%.80s\" %.1f", who ? who : "?", label ? label : "", static_cast<double>(pad));
  l.crowdAt.push_back(b);
}

void noteField(const char* who, const char* label, float nameGap, float arrowGap) {
  Log& l = log();
  if (!l.armed) return;
  char b[200];
  std::snprintf(b, sizeof b, "%s \"%.80s\" %.1f %.1f", who ? who : "?", label ? label : "", static_cast<double>(nameGap), static_cast<double>(arrowGap));
  l.fields.push_back(b);
}
void notePairHeight(const char* who, float h) {
  Log& l = log();
  if (!l.armed) return;
  char b[120];
  std::snprintf(b, sizeof b, "%s %.1f", who ? who : "?", static_cast<double>(h));
  l.pairHeights.push_back(b);
}

void notePair(const char* name, ImVec2 card0, ImVec2 card1, bool tight) {
  Log& l = log();
  if (!l.armed) return;
  char b[240];
  std::snprintf(b, sizeof b, "\"%.80s\" card %.0f %.0f %.0f %.0f %s", name ? name : "", static_cast<double>(card0.x), static_cast<double>(card0.y),
                static_cast<double>(card1.x), static_cast<double>(card1.y), tight ? "tight" : "full");
  l.pairs.push_back(b);
}

void noteBox(const char* who, const char* label, ImVec2 p0, ImVec2 p1) {
  Log& l = log();
  if (!l.armed) return;
  char b[240];
  std::snprintf(b, sizeof b, "%.60s \"%.80s\" %.1f %.1f %.1f %.1f", who ? who : "?", label ? label : "", static_cast<double>(p0.x),
                static_cast<double>(p0.y), static_cast<double>(p1.x), static_cast<double>(p1.y));
  l.boxes.push_back(b);
}

void noteSwitch(unsigned long long key, const char* name, ImVec2 p0, ImVec2 p1) {
  if (!wantsSwitches()) return;
  Log& l = log();
  if (gCollect && gFrame != ImGui::GetFrameCount()) gFrame = ImGui::GetFrameCount(), l.switches.clear();
  // One view is one window: the same editor open in two windows (a note processor's own) shows its switch in each.
  if (const ImGuiWindow* w = GImGui->CurrentWindow) key ^= static_cast<unsigned long long>(w->RootWindow->ID) << 32;
  auto& s = l.switches[key];
  s.first = name ? name : "";
  constexpr float kTouch = 12.0f;  // (a name and its pair keep at most this gap)
  for (ImVec4& q : s.second) {
    const bool row = p0.y < q.w && p1.y > q.y;
    if (!row || p0.x > q.z + kTouch || p1.x < q.x - kTouch) continue;
    q = ImVec4(std::min(q.x, p0.x), std::min(q.y, p0.y), std::max(q.z, p1.x), std::max(q.w, p1.y));  // the same control
    return;
  }
  s.second.emplace_back(p0.x, p0.y, p1.x, p1.y);
}

void collectSwitches(bool on) { gCollect = on; }
bool wantsSwitches() { return gCollect || log().armed; }
std::vector<Twice> twice() {
  std::vector<Twice> out;
  if (gCollect && gFrame < ImGui::GetFrameCount() - 1) return out;
  for (const auto& [key, s] : log().switches)
    if (s.second.size() > 1) out.push_back({s.first, s.second});
  return out;
}

void request(const std::string& label) {
  Log& l = log();
  l = Log{};
  l.armed = true;
  l.label = label.empty() ? "frame" : label;
}

void afterRender() {
  Log& l = log();
  if (!l.armed) return;
  std::printf("togglelog %s: faces %d on %d underlines %d litedges %d untinted %d cut %d focus %d slivers %d segcrowd %d", l.label.c_str(), l.faces,
              l.on, l.underlines, l.litEdges, l.untinted, l.cut, l.focus, l.slivers, l.segCrowd);
  for (const auto& [who, n] : l.byWho) std::printf(" [%s:%d%s]", who.c_str(), n, l.badWho.count(who) ? " old" : "");
  std::printf("\n");
  for (const auto& f : l.fits) std::printf("  fit %s\n", f.c_str());
  for (const auto& p : l.pairs) std::printf("  pair %s\n", p.c_str());
  for (const auto& b : l.boxes) std::printf("  box %s\n", b.c_str());
  for (const auto& n : l.names) std::printf("  name %s\n", n.c_str());
  for (const auto& b : l.pairHeights) std::printf("  pairheight %s\n", b.c_str());
  for (const auto& b : l.bases) std::printf("  base %s\n", b.c_str());
  for (const auto& b : l.sliverAt) std::printf("  sliver %s\n", b.c_str());
  for (const auto& b : l.crowdAt) std::printf("  segcrowd %s\n", b.c_str());
  for (const auto& b : l.fields) std::printf("  field %s\n", b.c_str());
  for (const Twice& t : twice()) {
    std::printf("  twice \"%s\"", t.name.c_str());
    for (size_t i = 0; i < t.at.size(); ++i) std::printf("%s %.0f %.0f", i ? " |" : "", static_cast<double>(t.at[i].x), static_cast<double>(t.at[i].y));
    std::printf("\n");
  }
  std::fflush(stdout);
  l.armed = false;
}

}  // namespace gl::togglelog
