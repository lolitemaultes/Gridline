// Gridline — J-128 panel alignment audit, see AlignAudit.h.
#include "AlignAudit.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>
#include "../../third_party/imgui/imgui_internal.h"
#include "AlignCheck.h"
#include "CrowdCheck.h"
#include "LayoutAudit.h"
#include "imgui_hooks/ImGuiItemHook.h"

namespace gl::alignaudit {

namespace {
struct Item {
  ImGuiWindow* root = nullptr;
  ImGuiWindow* win = nullptr;
  align::Box r, clip;
  float edge = 0;  // K-94: where its panel's content ends (8 px inside a section's right edge)
  uint8_t kind = align::kButton;
  bool gridCell = false;
  bool joined = false;
  bool field = false;
};
std::vector<Item> items;
struct Track {  // K-544 (track)
  ImGuiWindow* root = nullptr;
  align::Box r;
};
std::vector<Track> tracks;
struct Slider {  // K-570 g
  ImGuiWindow* root = nullptr;
  std::string label;
  align::Box frame;
  float track = 0, travel = 0;
};
std::vector<Slider> sliders;
void onSlider(const char* label, const ImRect& f, const ImRect& t, float travel) {
  const ImGuiContext* g = ImGui::GetCurrentContext();
  const ImGuiWindow* w = g ? g->CurrentWindow : nullptr;
  if (w) sliders.push_back(Slider{w->RootWindow, label, align::Box{f.Min.x, f.Min.y, f.Max.x, f.Max.y}, t.GetWidth(), travel});
}
bool collecting = false;
uint8_t pending = align::kButton;
bool pendingCell = false;
bool pendingJoined = false;
bool pendingField = false;

void onItem(ImGuiID id, ImVec2 a, ImVec2 b) {
  ImGuiContext* g = ImGui::GetCurrentContext();
  ImGuiWindow* w = g ? g->CurrentWindow : nullptr;
  const uint8_t kind = pending;
  const bool cell = pendingCell, joined = pendingJoined, field = pendingField;
  pending = align::kButton;
  pendingCell = pendingJoined = pendingField = false;
  if (!w || !w->RootWindow || id == w->ID || id == w->MoveId) return;
  if (b.x - a.x < 2 || b.y - a.y < 2) return;
  Item it;
  it.kind = kind;
  it.gridCell = cell;
  it.joined = joined;
  it.field = field;
  it.root = w->RootWindow, it.win = w;
  it.r = align::Box{a.x, a.y, b.x, b.y};
  it.edge = w->WorkRect.Max.x;
  // An item can be submitted while its draw list has no clip rect pushed (between frames, or before the window's
  // first push): the window's own clip rect stands in, as GetClipRectMin would read past an empty stack.
  const ImDrawList* dl = w->DrawList;
  const bool hasClip = dl && dl->_ClipRectStack.Size > 0;
  const ImVec2 c0 = hasClip ? dl->GetClipRectMin() : w->ClipRect.Min, c1 = hasClip ? dl->GetClipRectMax() : w->ClipRect.Max;
  it.clip = align::Box{c0.x, c0.y, c1.x, c1.y};
  items.push_back(it);
}
}  // namespace

namespace {
const ImTextureData* atlasTexture() {
  const ImFontAtlas* f = ImGui::GetCurrentContext() ? ImGui::GetIO().Fonts : nullptr;
  return f ? f->TexData : nullptr;
}
const ImTextureData* textureAtBegin = nullptr;
}  // namespace

bool textureReplaced() { return atlasTexture() != textureAtBegin; }

void begin() {
  textureAtBegin = atlasTexture();
  items.clear();
  tracks.clear();
  sliders.clear();
  collecting = true;
  GImGuiGridlineSliderSeen = &onSlider;
  imhook::setItemHook(&onItem);
}

void nextKind(uint8_t kind) {
  if (collecting) pending = kind;
}

void nextGridCell() {
  if (collecting) pendingCell = true;
}

void nextJoined() {
  if (collecting) pendingJoined = true;
}

void nextField() {
  if (collecting) pendingField = true;
}

void track(ImVec2 p0, ImVec2 p1) {
  if (!collecting) return;
  const ImGuiContext* g = ImGui::GetCurrentContext();
  const ImGuiWindow* w = g ? g->CurrentWindow : nullptr;
  if (!w) return;
  tracks.push_back(Track{w->RootWindow, align::Box{std::min(p0.x, p1.x), std::min(p0.y, p1.y), std::max(p0.x, p1.x), std::max(p0.y, p1.y)}});
}

int finish(const std::string& path) {
  imhook::setItemHook(nullptr);
  GImGuiGridlineSliderSeen = nullptr;
  collecting = false;
  ImGuiContext* g = ImGui::GetCurrentContext();
  if (!g) return 0;
  std::string out = "window\trule\toff_px\tat\tdetail\n";
  // K-525: every text run too (<path>.texts.tsv): window, box (x y w h, screen px), font size, clipped, alpha,
  // text. Tests read it for a text size floor and text cut or overlapping in a region.
  std::string texts = "window\tx\ty\tw\th\tsize\tclipped\talpha\ttext\n";
  // K-544: buttons crowded on one row or off their neighbour's centre line (CrowdCheck.h), per window
  // (<path>.crowd.tsv: window, rule, px, at, neighbour; window-relative px). Not counted in the findings.
  std::string crowdOut = "window\trule\toff_px\tat\tneighbour\n";
  // K-94: every item (<path>.items.tsv: window, box x y w h, where its panel's content ends; screen px).
  std::string itemsOut = "window\tx\ty\tw\th\tedge\n";
  int count = 0;
  for (ImGuiWindow* root : g->Windows) {
    if (root->RootWindow != root || root->LastFrameActive != g->FrameCount || root->Hidden || (root->Flags & ImGuiWindowFlags_Tooltip)) continue;
    align::Scene sc;
    for (ImGuiWindow* w : g->Windows)
      if (w->RootWindow == root && w->LastFrameActive == g->FrameCount && !w->Hidden)
        sc.frames.push_back(align::Frame{align::Box{w->Pos.x, w->Pos.y, w->Pos.x + w->Size.x, w->Pos.y + w->Size.y}, w->Name});
    for (const Item& it : items) {
      if (it.root != root) continue;
      align::Ctl c;
      c.r = it.r;
      // Items in a scrolling region are cut by it on purpose: only the window's own edge counts.
      c.clip = (it.win->ScrollMax.x > 0 || it.win->ScrollMax.y > 0) ? align::Box{} : it.clip;
      c.what = it.kind == align::kKnob ? "knob" : "item";
      c.kind = it.kind;
      sc.ctls.push_back(c);
      char b[120];
      std::snprintf(b, sizeof b, "\t%.1f\t%.1f\t%.1f\t%.1f\t%.1f\n", static_cast<double>(it.r.x0), static_cast<double>(it.r.y0),
                    static_cast<double>(it.r.w()), static_cast<double>(it.r.h()), static_cast<double>(it.edge));
      std::string wn = root->Name;
      for (char& ch : wn)
        if (ch == '\t' || ch == '\n') ch = ' ';
      itemsOut += wn + b;
    }
    sc.texts = audit::textRuns(root);
    for (const align::Text& t : sc.texts) {
      char b[160];
      std::snprintf(b, sizeof b, "\t%.1f\t%.1f\t%.1f\t%.1f\t%.1f\t%d\t%.2f\t", static_cast<double>(t.r.x0), static_cast<double>(t.r.y0),
                    static_cast<double>(t.r.w()), static_cast<double>(t.r.h()), static_cast<double>(t.size), t.clipped ? 1 : 0, static_cast<double>(t.alpha));
      std::string str = t.str;
      for (char& ch : str)
        if (ch == '\t' || ch == '\n') ch = ' ';
      std::string wn = root->Name;
      for (char& ch : wn)
        if (ch == '\t' || ch == '\n') ch = ' ';
      texts += wn + b + str + "\n";
    }
    // K-plasma-fit (GL_AUDIT_COVERED=1): text a later opaque fill paints over (a field over its label).
    static const bool coveredRule = std::getenv("GL_AUDIT_COVERED") != nullptr;
    if (coveredRule)
      for (const align::Text& t : sc.texts) {
        align::Box by;
        bool crowded = false;
        if (t.str == "?" || !audit::coveredBy(t, &by, &crowded)) continue;
        char at[96];
        std::snprintf(at, sizeof at, "%.1f,%.1f %.1fx%.1f", static_cast<double>(t.ink.x0 - root->Pos.x), static_cast<double>(t.ink.y0 - root->Pos.y),
                      static_cast<double>(t.ink.w()), static_cast<double>(t.ink.h()));
        std::string name = root->Name;
        for (char& ch : name)
          if (ch == '\t' || ch == '\n') ch = ' ';
        out += name + (crowded ? "\tcrowded\t0\t" : "\tcovered\t0\t") + at + "\ttext '" + t.str +
               (crowded ? "' has a box closer than 3 px beside it" : "' is covered by a fill drawn after it") +
               " (box " + std::to_string(static_cast<int>(by.x0 - root->Pos.x)) + "," + std::to_string(static_cast<int>(by.y0 - root->Pos.y)) + " " +
               std::to_string(static_cast<int>(by.w())) + "x" + std::to_string(static_cast<int>(by.h())) + ")\n";
        ++count;
      }
    {
      std::string name = root->Name;
      for (char& ch : name)
        if (ch == '\t' || ch == '\n') ch = ' ';
      std::vector<align::Box> cells, joinedLeft, fields;
      for (const Item& it : items) {
        if (it.root == root && it.gridCell) cells.push_back(it.r);
        if (it.root == root && it.joined) joinedLeft.push_back(it.r);
        if (it.root == root && it.field) fields.push_back(it.r);
      }
      std::vector<align::Box> rootTracks;
      for (const Track& t : tracks)
        if (t.root == root) rootTracks.push_back(t.r);
      std::vector<crowd::Finding> crowdFs = crowd::check(sc.ctls, cells, joinedLeft, fields);
      for (const crowd::Finding& f : crowd::joined(sc.ctls, rootTracks, cells, joinedLeft)) crowdFs.push_back(f);
      for (const crowd::Finding& f : crowdFs) {
        char off[24];
        std::snprintf(off, sizeof off, "%.1f", static_cast<double>(f.off));
        crowdOut += name + "\t" + f.rule + "\t" + off + "\t" + crowd::at(f.a, root->Pos.x, root->Pos.y) + "\t" + crowd::at(f.b, root->Pos.x, root->Pos.y) + "\n";
      }
    }
    align::Options o;
    o.gaps = false, o.columns = false, o.ctlOverlaps = false, o.ctlClip = false;
    for (const align::Finding& f : align::check(sc, o)) {
      char at[96], off[24];
      std::snprintf(at, sizeof at, "%.1f,%.1f %.1fx%.1f", static_cast<double>(f.a.x0 - root->Pos.x), static_cast<double>(f.a.y0 - root->Pos.y),
                    static_cast<double>(f.a.w()), static_cast<double>(f.a.h()));
      std::snprintf(off, sizeof off, "%.2f", static_cast<double>(f.off));
      std::string name = root->Name;
      for (char& ch : name)
        if (ch == '\t' || ch == '\n') ch = ' ';
      out += name + "\t" + f.rule + "\t" + off + "\t" + at + "\t" + f.detail + "\n";
      ++count;
    }
  }
  // K-578: every item's box (<path>.items.tsv: window, x y w h, screen px): a pixel test reads a control's corners there.
  if (FILE* f = std::fopen((path + ".items.tsv").c_str(), "wb")) {
    std::fputs("window\tx\ty\tw\th\n", f);
    for (const Item& it : items)
      std::fprintf(f, "%s\t%.1f\t%.1f\t%.1f\t%.1f\n", it.root->Name, static_cast<double>(it.r.x0), static_cast<double>(it.r.y0), static_cast<double>(it.r.w()),
                   static_cast<double>(it.r.h()));
    std::fclose(f);
  }
  items.clear();
  if (FILE* f = std::fopen(path.c_str(), "wb")) {
    std::fwrite(out.data(), 1, out.size(), f);
    std::fclose(f);
  }
  if (FILE* f = std::fopen((path + ".crowd.tsv").c_str(), "wb")) {
    std::fwrite(crowdOut.data(), 1, crowdOut.size(), f);
    std::fclose(f);
  }
  if (FILE* f = std::fopen((path + ".items.tsv").c_str(), "wb")) {
    std::fwrite(itemsOut.data(), 1, itemsOut.size(), f);
    std::fclose(f);
  }
  if (FILE* f = std::fopen((path + ".texts.tsv").c_str(), "wb")) {
    std::fwrite(texts.data(), 1, texts.size(), f);
    std::fclose(f);
  }
  // K-544: every joined strip (<path>.tracks.tsv): window and its box (x y w h, screen px).
  if (FILE* f = std::fopen((path + ".tracks.tsv").c_str(), "wb")) {
    std::fputs("window\tx\ty\tw\th\n", f);
    for (const Track& t : tracks)
      std::fprintf(f, "%s\t%.2f\t%.2f\t%.2f\t%.2f\n", t.root ? t.root->Name : "", static_cast<double>(t.r.x0), static_cast<double>(t.r.y0), static_cast<double>(t.r.w()),
                   static_cast<double>(t.r.h()));
    std::fclose(f);
  }
  // K-570 g: every slider (<path>.sliders.tsv): window, its box (x y w h, screen px), its track's width and how far the
  // handle travels, name. A test reads the travel against the values the slider must reach.
  if (FILE* f = std::fopen((path + ".sliders.tsv").c_str(), "wb")) {
    std::fputs("window\tx\ty\tw\th\ttrack\ttravel\tname\n", f);
    for (const Slider& s : sliders)
      std::fprintf(f, "%s\t%.1f\t%.1f\t%.1f\t%.1f\t%.1f\t%.1f\t%s\n", s.root ? s.root->Name : "", static_cast<double>(s.frame.x0), static_cast<double>(s.frame.y0),
                   static_cast<double>(s.frame.w()), static_cast<double>(s.frame.h()), static_cast<double>(s.track), static_cast<double>(s.travel), s.label.c_str());
    std::fclose(f);
  }
  sliders.clear();
  std::fprintf(stderr, "align audit: %d findings\n", count);
  return count;
}

}  // namespace gl::alignaudit
