// Gridline - the Track Receipt window: the uses inside a song card, what is entered for uses
// Gridline cannot measure (K-321f: "Not measured"), and the uses not counted (see TrackReceiptUiKit.h).
#include <cmath>
#include <cstdio>
#include "A11yTree.h"
#include "../core/ReceiptHeard.h"
#include "App.h"
#include "GsfLive.h"
#include "LayoutStyleUi.h"
#include "LiveTakes.h"
#include "TrackReceiptUiKit.h"
#include "Widgets.h"
#include "../engine/PeakSummary.h"
#include "../engine/Sample.h"
#include "../core/ReceiptDetail.h"
#include "../core/ReceiptEntered.h"

namespace gl::receiptui {

using theme::pal;
using namespace gl::receipt;

// ---- K-321m: the timeline drawn over its original's waveform --------------------------

namespace {

// How a part is known, as a pattern (never colour alone): read by Gridline solid, entered by you
// hatched, not measured striped in the warning colour with an outline.
void partShape(ImDrawList* dl, ImVec2 a, ImVec2 b, Use::Source src) {
  const auto& P = pal();
  if (b.x - a.x < 1.5f) b.x = a.x + 1.5f;
  if (src == Use::Source::Measured) {
    dl->AddRectFilled(a, b, theme::withAlpha(P.accent, 0.75f));
    return;
  }
  const bool nm = src == Use::Source::NotMeasured;
  const ImU32 c = nm ? P.danger : P.accent;
  dl->AddRectFilled(a, b, theme::withAlpha(c, 0.18f));
  dl->PushClipRect(a, b, true);
  const float h = b.y - a.y, step = nm ? 4.0f : 6.0f;
  for (float x = a.x - h; x < b.x; x += step) {
    if (nm) dl->AddLine(ImVec2(x, b.y), ImVec2(x + h, a.y), theme::withAlpha(c, 0.85f), 1.5f);   // stripes (up)
    else dl->AddLine(ImVec2(x, a.y), ImVec2(x + h, b.y), theme::withAlpha(c, 0.9f), 1.2f);       // hatching (down)
  }
  dl->PopClipRect();
  dl->AddRect(a, b, c, 0.0f, 0, 1.0f);
}

const char* sourceText(Use::Source s) {
  switch (s) {
    case Use::Source::NotMeasured: return i18n::tr("Not measured: the whole file counts");
    case Use::Source::EnteredRanges: return i18n::tr("Entered by you");
    case Use::Source::EnteredSeconds: return i18n::tr("Entered length");
    default: return i18n::tr("Read by Gridline");
  }
}

// The first timeline drawn this frame (K-321m dev geometry and the screenshots' hover are about it).
const Timeline* gFirstTl = nullptr;
int gFirstTlFrame = -1;
// A timeline part's tooltip, shown once its row in the list is laid out (timelineUses).
struct PendingTip {
  const Timeline* t = nullptr;
  int part = -1;
  Box partBox;
  std::string text;
};
PendingTip gPendingTip;

void showTip(const PendingTip& pt, const Box& row, bool first) {
  gsf::live::hintLast(pt.text.c_str());  // (the hint bar and screen readers, as ui::Tooltip does)
  a11ytree::hint(pt.text.c_str());
  const ImGuiStyle& st = ImGui::GetStyle();
  const float wrap = ImGui::GetFontSize() * 24.0f;
  const ImVec2 ts = ImGui::CalcTextSize(pt.text.c_str(), nullptr, false, wrap);
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const Box view{vp->WorkPos.x, vp->WorkPos.y, vp->WorkPos.x + vp->WorkSize.x, vp->WorkPos.y + vp->WorkSize.y};
  const Box hov = row.x1 > row.x0 ? unite(pt.partBox, row) : pt.partBox;
  const Box at = placeTip(hov, pt.partBox.x0, ts.x + 2 * st.WindowPadding.x + 2, ts.y + 2 * st.WindowPadding.y + 2, view);
  ImGui::SetNextWindowPos(ImVec2(at.x0, at.y0));
  if (!ImGui::BeginTooltip()) return;
  ImGui::PushTextWrapPos(wrap);
  ImGui::TextUnformatted(pt.text.c_str());
  ImGui::PopTextWrapPos();
  if (first) {
    const ImVec2 q = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
    S().geomNext.tip = true, S().geomNext.tipBox = {q.x, q.y, q.x + sz.x, q.y + sz.y};
  }
  ImGui::EndTooltip();
}

bool firstTimeline(const Timeline& t) {
  if (gFirstTlFrame != ImGui::GetFrameCount()) gFirstTlFrame = ImGui::GetFrameCount(), gFirstTl = &t;
  return gFirstTl == &t;
}

}  // namespace

// Goes to a use: its clip in the Playlist, its channel in the Channel rack (and the pattern it plays
// in, which the Tracker shows), or its mixer track.
void goToUse(App& a, ObjectId owner) {
  const Song& s = a.doc.song();
  if (const Clip* c = s.clip(owner)) {
    a.playlist.selected = {c->id};
    a.playlist.zoomSelRequest = true;
    a.showPlaylist = true;
    a.focusWindow = "Playlist";
    return;
  }
  if (const Channel* ch = s.channel(owner)) {
    a.selectChannel(ch->id);
    for (const Pattern& p : s.patterns)
      if (p.notes.count(ch->id) || p.steps.count(ch->id)) {
        a.selectPattern(p.id);
        break;
      }
    a.showRack = true;
    a.focusWindow = "Channel rack";
    return;
  }
  if (s.mixerTrack(owner)) {
    a.showMixer = true;
    a.focusWindow = "Mixer";
  }
}

// The used parts of one original over its waveform; hover says where each comes from, a click goes there.
void drawTimeline(App& a, const Timeline& t, float w) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float h = 26.0f;
  dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), P.well, 3.0f);
  const double len = std::max(t.length, 0.001);
  const bool first = firstTimeline(t);
  if (gPendingTip.t == &t) gPendingTip = PendingTip{};  // (one its rows did not show)
  State::Geom& G = S().geomNext;
  if (first) {
    const State::Geom before = G;  // (the window's and the list's, taken before)
    G = State::Geom{}, G.well = P.well, G.win = before.win, G.list = before.list, G.listScroll = before.listScroll, G.listMax = before.listMax;
  }
  // The waveform (decoded in the background; drawn once it is there).
  if (!t.wave.empty())
    if (SamplePtr smp = sampleCache().request(t.wave); smp && smp->frames() > 0) {
      const PeakSummary& pk = livetake::samplePeaks(smp);
      const double framesPerSec = static_cast<double>(smp->sampleRate);
      const float mid = p.y + h * 0.5f;
      for (int x = 0; x < static_cast<int>(w); ++x) {
        const double s0 = len * x / w, s1 = len * (x + 1) / w;
        const size_t b0 = static_cast<size_t>(s0 * framesPerSec / static_cast<double>(pk.binFrames()));
        const size_t b1 = std::max(b0 + 1, static_cast<size_t>(s1 * framesPerSec / static_cast<double>(pk.binFrames())));
        if (b0 >= pk.bins()) break;
        float lo = 0, hi = 0;
        pk.range(b0, b1, lo, hi);
        const float yl = mid - std::clamp(hi, -1.0f, 1.0f) * h * 0.46f, yh = mid - std::clamp(lo, -1.0f, 1.0f) * h * 0.46f;
        const ImU32 wc = timelineWave(P);  // (a theme role: 3:1 on the well in every theme)
        dl->AddLine(ImVec2(p.x + x + 0.5f, yl), ImVec2(p.x + x + 0.5f, std::max(yh, yl + 1.0f)), wc);
        if (first) ++G.waveCols, G.wave = wc;
      }
    }
  const bool demo = first && S().demoHover > 0 && static_cast<size_t>(S().demoHoverPart) < t.parts.size();  // (screenshots, tests: a part's tooltip)
  if (demo) --S().demoHover;
  int hot = -1;
  ImGui::InvisibleButton("##timeline", ImVec2(w, h));
  if (a11ytree::collecting())  // the picture of what is used: its name is the line over it, its value the parts
    a11ytree::node(a11y::Role::Image,
                   fieldName(t.part > 0 ? (i18n::tr("Part") + (" " + std::to_string(t.part))).c_str() : t.part < 0 ? i18n::tr("Derived files, part of the original unknown") : i18n::tr("Original")),
                   rangesText(t.used));
  const bool hovered = ImGui::IsItemHovered();
  const float mx = ImGui::GetIO().MousePos.x;
  for (size_t i = 0; i < t.parts.size(); ++i) {
    const RangeFrom& rf = t.parts[i];
    const float xa = p.x + w * static_cast<float>(std::clamp(rf.r.a / len, 0.0, 1.0));
    const float xb = p.x + w * static_cast<float>(std::clamp(rf.r.b / len, 0.0, 1.0));
    partShape(dl, ImVec2(xa, p.y + 3), ImVec2(xb, p.y + h - 3), rf.source);
    if (hovered && mx >= xa - 2 && mx <= std::max(xb, xa + 1.5f) + 2) hot = static_cast<int>(i);
  }
  // K-321h: what is heard in the mix, as a solid line under the parts (the pattern, never colour alone).
  if (t.heardKnown)
    for (const Range& r : t.heard) {
      const float xa = p.x + w * static_cast<float>(std::clamp(r.a / len, 0.0, 1.0));
      const float xb = std::max(xa + 1.5f, p.x + w * static_cast<float>(std::clamp(r.b / len, 0.0, 1.0)));
      dl->AddRectFilled(ImVec2(xa, p.y + h - 4), ImVec2(xb, p.y + h - 1), P.text);
    }
  if (demo && hot < 0) hot = S().demoHoverPart;
  if (hot >= 0) {
    const RangeFrom& rf = t.parts[static_cast<size_t>(hot)];
    const Box partBox{p.x + w * static_cast<float>(std::clamp(rf.r.a / len, 0.0, 1.0)), p.y,
                      p.x + w * static_cast<float>(std::clamp(rf.r.b / len, 0.0, 1.0)), p.y + h};
    if (first) G.part = hot, G.partBox = partBox;
    // The tooltip waits for the part's row in the list under the timeline (timelineUses): it goes
    // below the two of them, or above the timeline, never over either.
    if (demo || (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay) && !ImGui::IsItemActive())) {
      std::string tip = rangeText(rf.r.a, rf.r.b) + "  (" + secondsText(rf.r.b - rf.r.a) + " s)\n" + sourceText(rf.source);
      if (!rf.from.empty()) tip += "\n\n" + std::string(i18n::tr("Where:"));
      for (const std::string& f : rf.from) tip += "\n- " + f;
      if (!rf.owners.empty()) tip += "\n\n" + std::string(i18n::tr("Click to go to it"));
      gPendingTip = PendingTip{&t, hot, partBox, std::move(tip)};
    }
    if (!rf.owners.empty()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !rf.owners.empty()) goToUse(a, rf.owners.front());
  }
  ImGui::PushFont(nullptr, theme::kFontLabel);
  const float xl = ImGui::GetCursorPosX();
  ImGui::TextColored(theme::vec(P.textFaint), "0:00");
  const std::string end = timeText(t.length);
  ImGui::SameLine(xl + w - ImGui::CalcTextSize(end.c_str()).x);
  ImGui::TextColored(theme::vec(P.textFaint), "%s", end.c_str());
  ImGui::PopFont();
}

// The patterns of the timelines, in words, for the kinds the card shows.
void timelineLegend(const SongRow& sr) {
  const auto& P = pal();
  bool has[4] = {false, false, false, false};
  for (const Timeline& t : sr.timelines)
    for (const RangeFrom& rf : t.parts) has[static_cast<int>(rf.source)] = true;
  ImGui::PushFont(nullptr, theme::kFontLabel);
  bool first = true;
  const Use::Source order[3] = {Use::Source::Measured, Use::Source::EnteredRanges, Use::Source::NotMeasured};
  for (Use::Source src : order) {
    if (!has[static_cast<int>(src)]) continue;
    if (!first) ImGui::SameLine(0, theme::kS4);
    first = false;
    const ImVec2 q = ImGui::GetCursorScreenPos();
    const float sh = ImGui::GetTextLineHeight();
    partShape(ImGui::GetWindowDrawList(), ImVec2(q.x, q.y + 2), ImVec2(q.x + 22, q.y + sh - 2), src);
    ImGui::Dummy(ImVec2(22, sh));
    ImGui::SameLine(0, theme::kS2);
    const char* word = src == Use::Source::Measured ? i18n::tr("read by Gridline") : src == Use::Source::EnteredRanges ? i18n::tr("entered by you") : i18n::tr("not measured (whole file)");
    ImGui::TextColored(theme::vec(P.textDim), "%s", word);
  }
  bool heard = false;  // K-321h
  for (const Timeline& t : sr.timelines) heard = heard || t.heardKnown;
  if (heard) {
    if (!first) ImGui::SameLine(0, theme::kS4);
    const ImVec2 q = ImGui::GetCursorScreenPos();
    const float sh = ImGui::GetTextLineHeight();
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(q.x, q.y + sh - 5), ImVec2(q.x + 22, q.y + sh - 2), P.text);
    ImGui::Dummy(ImVec2(22, sh));
    ImGui::SameLine(0, theme::kS2);
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("heard in the mix (the line under a part)"));
  }
  ImGui::PopFont();
}

// The parts of one timeline, each with where it is used, and (K-321f) a length entered without a place.
void timelineUses(const Timeline& t, float x0) {
  const auto& P = pal();
  State::Geom& G = S().geomNext;
  const bool first = gFirstTl == &t && gFirstTlFrame == ImGui::GetFrameCount();
  Box tipRow;
  for (size_t i = 0; i < t.parts.size(); ++i) {
    const RangeFrom& rf = t.parts[i];
    const ImVec2 r0 = ImGui::GetCursorScreenPos();
    ImGui::TextColored(theme::vec(accentText()), "%s", rangeText(rf.r.a, rf.r.b).c_str());
    ImGui::SameLine(x0 + 130);
    ImGui::TextColored(theme::vec(P.textDim), "%s s", secondsText(rf.r.b - rf.r.a).c_str());
    ImGui::SameLine(x0 + 190);
    std::string from;
    for (const auto& fr : rf.from) from += (from.empty() ? "" : "; ") + fr;
    if (rf.source == Use::Source::NotMeasured)
      from += std::string("  ") + i18n::tr("(not measured: whole file, enter the parts below)");
    else if (rf.source == Use::Source::EnteredRanges)
      from += std::string("  ") + i18n::tr("(entered by you)");
    ImGui::PushTextWrapPos(x0 + kW - 16);
    ImGui::TextColored(theme::vec(rf.source == Use::Source::NotMeasured ? P.danger : P.textFaint), "%s", from.c_str());
    ImGui::PopTextWrapPos();
    const Box rowBox{r0.x, r0.y, ImGui::GetWindowPos().x - ImGui::GetScrollX() + x0 + kW - 16, ImGui::GetItemRectMax().y};
    if (first && G.part == static_cast<int>(i)) G.rowBox = rowBox;
    if (gPendingTip.t == &t && gPendingTip.part == static_cast<int>(i)) tipRow = rowBox;
  }
  if (t.enteredSeconds > 0) {
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Entered length"));
    ImGui::SameLine(x0 + 130);
    ImGui::TextColored(theme::vec(P.textDim), "%s s", secondsText(t.enteredSeconds).c_str());
    ImGui::SameLine(x0 + 190);
    ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("(entered by you, no place in the song: counts in the total)"));
  }
  if (gPendingTip.t == &t) {
    showTip(gPendingTip, tipRow, first);
    gPendingTip = PendingTip{};
  }
}

namespace {
// The hint of a use not measured: what its channel plays, and the plugin a stand-in plays for.
std::string hintText(const Use& u) {
  std::string h;
  if (u.hint.notes > 0) {
    h = i18n::plural(static_cast<long>(u.hint.notes), "%d note", "%d notes");
    h += ", " + secondsText(u.hint.noteSeconds) + " s";
    if (u.hint.upperBound > 0) {
      char b[96];
      std::snprintf(b, sizeof b, i18n::tr("at most %s s of the file at its own speed"), secondsText(u.hint.upperBound).c_str());
      h += std::string("; ") + b;
    }
  }
  if (!u.hint.standIn.empty()) {
    char b[160];
    std::snprintf(b, sizeof b, i18n::tr("stand-in for %s"), u.hint.standIn.c_str());
    h += (h.empty() ? "" : "; ") + std::string(b);
  }
  return h;
}
}  // namespace

// K-321f: the uses of the song's files Gridline cannot measure, each with its hints and a field for
// the parts or the length used. A part typed for the whole file before 0.8.0 keeps its field.
void drawUnmeasured(App& a, const SongRow& sr, float x0) {
  State& s = S();
  const auto& P = pal();
  bool any = false;
  bool changed = false;  // K-900: a commit makes s.report anew: once, after its rows
  for (const std::string& path : sr.files) {
    const FileRow* row = nullptr;
    for (const FileRow& fr : s.report.files)
      if (fr.path == path) row = &fr;
    if (!row || !row->estimated) continue;
    if (!any) {
      ImGui::Spacing();
      ImGui::PushFont(a.fontBold, 0.0f);
      ImGui::TextUnformatted(i18n::tr("Not measured"));
      ImGui::PopFont();
      ImGui::PushTextWrapPos(x0 + kW - 16);
      ImGui::TextColored(theme::vec(P.textFaint), "%s",
                         i18n::tr("Played inside a plugin Gridline cannot look into: the whole file counts until you enter the parts or the length used."));
      ImGui::PopTextWrapPos();
      any = true;
    }
    ImGui::PushID(path.c_str());
    FileFields& ff = fileFieldsFor(s.saved, path, row->hash);
    ImGui::TextColored(theme::vec(P.textDim), "%s", theme::fitTextMiddle(row->name.c_str(), kW - 16));
    for (const Use& u : row->uses) {
      if (!u.estimated) continue;
      const std::string key = useKey(u.owner, u.slot);
      ImGui::PushID(key.c_str());
      ImGui::Indent(12);
      ImGui::PushTextWrapPos(x0 + kW - 16);
      ImGui::TextColored(theme::vec(P.text), "%s", u.where.c_str());
      if (const std::string h = hintText(u); !h.empty()) ImGui::TextColored(theme::vec(P.textFaint), "%s", h.c_str());
      ImGui::PopTextWrapPos();
      label(i18n::tr("Used"), x0 + 122);
      if (a11ytree::collecting()) a11ytree::formLabel(fieldName(u.where.c_str()).c_str());  // (which use: "Used inside ... on ...")
      std::string& v = ff.uses[key];
      const bool ok = parseEntry(v).kind != Entry::Kind::Invalid;
      if (!ok) ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.danger));
      if (field("##use", v, kW - 16 - 122, i18n::tr("parts (0:01-0:03, 0:10-0:12) or seconds (4.5); empty: the whole file"))) {
        if (v.empty()) ff.uses.erase(key);
        changed = true;
      } else if (v.empty() && !ImGui::IsItemActive()) {
        ff.uses.erase(key);  // (an empty entry is no entry: nothing saved)
      }
      if (!ok) ImGui::PopStyleColor();
      ImGui::Unindent(12);
      ImGui::PopID();
    }
    if (showsFileParts(ff)) {  // typed for the whole file (before 0.8.0)
      label(i18n::tr("Parts used, every other use"), x0 + 200);
      Ranges tmp;
      const bool ok = ff.ranges.empty() || parseRanges(ff.ranges, tmp);
      if (!ok) ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.danger));
      if (field("##ranges", ff.ranges, kW - 16 - 200, i18n::tr("0:01.0-0:03.0, 0:10-0:12 (empty: the whole file)"))) changed = true;
      if (!ok) ImGui::PopStyleColor();
    }
    ImGui::PopID();
  }
  if (changed) commit(a);
}

namespace {
// An effect category as shown (an installed plugin's name as it is).
const char* effectText(const std::string& e) {
  static const std::pair<const char*, const char*> k[] = {
      {"eq", i18n::N_("EQ")},           {"filter", i18n::N_("filter")}, {"dynamics", i18n::N_("dynamics")}, {"distortion", i18n::N_("distortion")},
      {"modulation", i18n::N_("modulation")}, {"delay", i18n::N_("delay")}, {"reverb", i18n::N_("reverb")}, {"pitch", i18n::N_("pitch")},
      {"other", i18n::N_("other")},
  };
  for (const auto& [id, t] : k)
    if (e == id) return i18n::tr(t);
  return e.c_str();
}
const char* levelText(int r) {
  const std::string l = level(r);
  return l == "high" ? i18n::tr("high") : l == "medium" ? i18n::tr("medium") : l == "low" ? i18n::tr("low") : "";
}
// How one use (or a song) is played: pitch, speed, backwards, chops, effects.
std::string detailText(const Use::Detail& d) {
  std::vector<std::string> p;
  char b[160];
  if (d.pitched > 0 && (std::fabs(d.semisMin) >= 0.05 || std::fabs(d.semisMax) >= 0.05)) {
    if (std::fabs(d.semisMax - d.semisMin) < 0.05) std::snprintf(b, sizeof b, i18n::tr("pitch %+.1f st"), d.semisMin);
    else std::snprintf(b, sizeof b, i18n::tr("pitch %+.1f to %+.1f st"), d.semisMin, d.semisMax);
    p.push_back(b);
  }
  if (d.speedMax > 0 && (std::fabs(d.speedMin - 1) >= 0.005 || std::fabs(d.speedMax - 1) >= 0.005)) {
    if (d.speedMax - d.speedMin < 0.005) std::snprintf(b, sizeof b, i18n::tr("speed x%.2f"), d.speedMax);
    else std::snprintf(b, sizeof b, i18n::tr("speed x%.2f to x%.2f"), d.speedMin, d.speedMax);
    p.push_back(b);
  }
  const bool moved = !p.empty();
  if (d.reversed > 0.005) {
    std::snprintf(b, sizeof b, i18n::tr("%d%% backwards"), static_cast<int>(std::lround(d.reversed * 100)));
    p.push_back(b);
  }
  if (d.chops > 0) p.push_back(i18n::plural(static_cast<long>(d.chops), "%d chop", "%d chops"));
  if (d.avgRead > 0) {
    std::snprintf(b, sizeof b, i18n::tr("reads of %s s on average"), secondsText(d.avgRead).c_str());
    p.push_back(b);
  }
  if (!d.effects.empty()) {
    std::string e;
    for (const std::string& x : d.effects) e += (e.empty() ? "" : ", ") + std::string(effectText(x));
    std::snprintf(b, sizeof b, i18n::tr("effects: %s"), e.c_str());
    p.push_back(b);
  }
  if (!moved && (d.pitched > 0 || d.speedMax > 0)) p.insert(p.begin(), i18n::tr("at its own pitch and speed"));
  std::string out;
  for (const std::string& x : p) out += (out.empty() ? "" : " \xC2\xB7 ") + x;
  return out;
}
}  // namespace

// K-321g: the two figures, never one number with two meanings: what the licence counts (seconds of
// the original) and how long it sounds in the song (every play).
void usedAndPlays(const SongRow& sr, float x0) {
  const auto& P = pal();
  if (sr.playSeconds <= 0) return;
  ImGui::Spacing();
  ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Used from the original"));
  ImGui::SameLine(x0 + 170);
  ImGui::TextColored(theme::vec(P.text), "%s s", secondsText(sr.heardBasis ? sr.readSeconds : sr.seconds).c_str());
  ImGui::SameLine(x0 + 250);
  // K-321h: on a licence based on what is heard, the figure it counts is the heard one.
  ImGui::TextColored(theme::vec(P.textFaint), "%s", sr.heardBasis ? i18n::tr("(the licence counts what is heard, below)") : i18n::tr("(what the licence counts)"));
  ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Plays in your song"));
  ImGui::SameLine(x0 + 170);
  ImGui::TextColored(theme::vec(P.text), "%s s", secondsText(sr.playSeconds).c_str());
  std::string note;
  char b[160];
  if (sr.overlap >= 0.05) {
    std::snprintf(b, sizeof b, i18n::tr("%s s of it with two or more of its files at once"), secondsText(sr.overlap).c_str());
    note = b;
  }
  if (sr.playPartial) note += (note.empty() ? "" : "; ") + std::string(i18n::tr("measured uses only"));
  if (!note.empty()) {
    ImGui::SameLine(x0 + 250);
    ImGui::PushTextWrapPos(x0 + kW - 16);
    ImGui::TextColored(theme::vec(P.textFaint), "(%s)", note.c_str());
    ImGui::PopTextWrapPos();
  }
}

// K-321h: what of the song is heard in the mix, what its licence is counted on, and the floor.
void heardRow(App& a, const SongRow& sr, float x0) {
  State& s = S();
  const auto& P = pal();
  ImGui::PushID("heard");
  const bool known = sr.heardSeconds >= 0;
  if (!known) ui::AlignTextToButton();  // (a button stands beside it, else plain text)
  ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Heard in the mix"));
  ImGui::SameLine(x0 + 170);
  if (known) {
    ImGui::TextColored(theme::vec(P.text), "%s s", secondsText(sr.heardSeconds).c_str());
    std::string note;
    char b[200];
    if (sr.heardUnsure) {
      note = i18n::tr("its files could not be silenced: counts what is read");
    } else if (s.measured.heard.raised) {
      std::snprintf(b, sizeof b, i18n::tr("louder than %d dB; the mix does not repeat itself exactly, so the floor was raised"),
                    static_cast<int>(std::lround(s.measured.heard.floorDb)));
      note = b;
    } else {
      std::snprintf(b, sizeof b, i18n::tr("louder than %d dB, in 10 ms steps"), static_cast<int>(std::lround(s.measured.heard.floorDb)));
      note = b;
    }
    ImGui::SameLine(x0 + 250);
    ImGui::PushTextWrapPos(x0 + kW - 16);
    ImGui::TextColored(theme::vec(P.textFaint), "(%s)", note.c_str());
    ImGui::PopTextWrapPos();
  } else {
    if (ui::TextButton(i18n::tr("Measure what is heard"), false, 0,
                       i18n::tr("Plays the mix with and without each song's samples: what makes a difference is heard")))
      startHeard(a);
  }
  // The licence's basis.
  SongFields& f = s.saved.songs[sr.key];
  ui::AlignTextToButton();
  ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Licence based on"));
  ImGui::SameLine(x0 + 170);
  const bool onHeard = f.basis == "heard";
  {
    const char* labels[2] = {i18n::tr("what is read"), i18n::tr("what is heard")};
    const char* hints[2] = {i18n::tr("Every second of the original your song plays, heard or not"), i18n::tr("Only the seconds that make a difference in the mix")};
    int pick = onHeard ? 1 : 0;
    if (ui::Segmented("##basis", labels, 2, &pick, 0.0f, 0.0f, hints)) {
      f.basis = pick == 1 ? "heard" : "";
      commit(a);
      if (pick == 1 && !known) startHeard(a);
    }
  }
  // The floor (the project's), when Heard is in use.
  if (known || onHeard) {
    ImGui::SameLine(0, theme::kS4);
    ui::AlignTextToButton();
    ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("Floor"));
    constexpr int kFloors[3] = {-50, -60, -70};
    char t[3][24];
    const char* labels[3];
    int pick = -1;
    for (int i = 0; i < 3; ++i) {
      std::snprintf(t[i], sizeof t[i], i18n::tr("%d dB"), kFloors[i]), labels[i] = t[i];
      if (std::lround(heardFloorDb(s.saved)) == kFloors[i]) pick = i;
    }
    ImGui::SameLine(0, theme::kS3);
    if (ui::Segmented("##floor", labels, 3, &pick, 56.0f)) {
      s.saved.heardFloor = kFloors[pick] == -60 ? std::string() : std::to_string(kFloors[pick]);
      commit(a);
      if (known) startHeard(a);  // (measured again at the new floor)
    }
  }
  if (s.measured.mode == "patterns" && !known)
    ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("Heard needs an arrangement: a project of patterns counts what is read."));
  ImGui::PopID();
}

// K-321g: how the song's measured uses are played, and how recognisable it may still be (a rule of
// thumb with its reasons; it never changes what the licence needs).
void drawUseDetail(App& a, const SongRow& sr, float x0) {
  State& s = S();
  const auto& P = pal();
  if (sr.detail.recognisable < 0) return;
  ImGui::Spacing();
  ImGui::PushFont(a.fontBold, 0.0f);
  ImGui::TextUnformatted(i18n::tr("How it is played"));
  ImGui::PopFont();
  if (s.demoScrollDetail > 0) --s.demoScrollDetail, ImGui::SetScrollHereY(0.0f);  // (screenshots)
  char b[160];
  std::snprintf(b, sizeof b, i18n::tr("Recognisable: %d of 100 (%s)"), sr.detail.recognisable, levelText(sr.detail.recognisable));
  ImGui::TextColored(theme::vec(P.text), "%s", b);
  ImGui::PushTextWrapPos(x0 + kW - 16);
  for (size_t i = 0; i < sr.detail.reasons.size(); ++i) {
    const int pts = i < sr.detail.reasonPoints.size() ? sr.detail.reasonPoints[i] : 0;
    ImGui::TextColored(theme::vec(P.textDim), "  - %s (-%d)", i18n::tr(sr.detail.reasons[i].c_str()), pts);
  }
  ImGui::TextColored(theme::vec(P.textFaint), "%s",
                     i18n::tr("A rule of thumb from how the sample is played. This does not change what the licence needs."));
  constexpr int kShown = 8;
  int shown = 0, more = 0;
  for (const std::string& path : sr.files)
    for (const FileRow& fr : s.report.files) {
      if (fr.path != path) continue;
      for (const Use& u : fr.uses) {
        if (!u.measured || u.detail.recognisable < 0) continue;
        if (shown >= kShown) {
          ++more;
          continue;
        }
        ++shown;
        std::snprintf(b, sizeof b, i18n::tr("%s: plays %s s, recognisable %d"), u.where.c_str(), secondsText(u.playSeconds).c_str(), u.detail.recognisable);
        ImGui::TextColored(theme::vec(P.textDim), "%s", b);
        if (const std::string d = detailText(u.detail); !d.empty()) {
          ImGui::Indent(12);
          ImGui::TextColored(theme::vec(P.textFaint), "%s", d.c_str());
          ImGui::Unindent(12);
        }
      }
    }
  if (more > 0) ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::plural(static_cast<long>(more), "and %d more use", "and %d more uses").c_str());
  ImGui::PopTextWrapPos();
}

// Not counted (muted or silent).
void notCounted(App& a, const Report& r) {
  const auto& P = pal();
  bool anyMuted = false;
  for (const FileRow& f : r.files) anyMuted = anyMuted || !f.muted.empty();
  if (!anyMuted) return;
  ImGui::PushFont(a.fontBold, 0.0f);
  ImGui::TextUnformatted(i18n::tr("Not counted (muted or silent)"));
  ImGui::PopFont();
  for (const FileRow& f : r.files)
    for (const Use& u : f.muted) {
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + kW - 16);
      ImGui::TextColored(theme::vec(P.textFaint), "%s: %s, %s", f.name.c_str(), u.where.c_str(), u.note.c_str());
      ImGui::PopTextWrapPos();
    }
  ImGui::Spacing();
  ImGui::Separator();
}

}  // namespace gl::receiptui
