#include "UndoUi.h"
#include "ClipGridShared.h"
#include "../core/TrackOrder.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <cstdio>
#include <ctime>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../collab/Session.h"
#include "LiveTakes.h"
#include "../core/I18n.h"
#include "../core/LayoutHomes.h"
#include "../core/StepNotes.h"
#include "App.h"
#include "CollabUi.h"
#include "Keys.h"
#include "LayoutPresets.h"
#include "VersionsUi.h"
#include "Theme.h"
#include "Widgets.h"
#include "../core/ClampSafe.h"

namespace gl::undoui {
namespace {

using theme::pal;

// What was selected around a step: the piano roll's notes (by value, so they are found again
// after the step is undone or redone) and the playlist's clips.
struct Selection {
  ObjectId pattern = kNoId, channel = kNoId;
  std::vector<Note> notes;
  std::map<ObjectId, std::vector<Note>> beside;  // K-571: those of the channels edited beside it
  std::set<ObjectId> clips;
  bool operator==(const Selection& o) const {
    auto same = [](const std::vector<Note>& x, const std::vector<Note>& y) { return std::equal(x.begin(), x.end(), y.begin(), y.end(), stepnotes::sameNote); };
    return pattern == o.pattern && channel == o.channel && clips == o.clips && same(notes, o.notes) &&
           std::equal(beside.begin(), beside.end(), o.beside.begin(), o.beside.end(),
                      [&](const auto& x, const auto& y) { return x.first == y.first && same(x.second, y.second); });
  }
};

struct SelectionNote final : StepNote {
  Selection before, after;
  size_t approxBytes() const override {
    size_t n = before.notes.size() + after.notes.size();
    for (const Selection* s : {&before, &after})
      for (const auto& [ch, ns] : s->beside) n += ns.size();
    return 64 + n * sizeof(Note) + (before.clips.size() + after.clips.size()) * 40;
  }
};

std::vector<Note> notesAt(const std::vector<Note>& list, const std::set<size_t>& places) {
  std::vector<Note> out;
  for (size_t i : places)
    if (i < list.size()) out.push_back(list[i]);
  return out;
}

Selection capture(const App& a) {
  Selection sel;
  sel.pattern = a.piano.selPattern;
  sel.channel = a.piano.selChannel;
  if (!a.piano.selected.empty()) sel.notes = notesAt(stepnotes::view(a.doc.song(), sel.pattern, sel.channel), a.piano.selected);  // K-560: the piano roll's list
  for (const auto& [ch, places] : a.piano.editSel)
    if (std::vector<Note> ns = notesAt(stepnotes::view(a.doc.song(), sel.pattern, ch), places); !ns.empty()) sel.beside[ch] = std::move(ns);
  sel.clips = a.playlist.selected;
  return sel;
}

void restore(App& a, const Selection& sel) {
  // The piano roll: only while it still shows the same notes list.
  if (sel.pattern == a.piano.selPattern && sel.channel == a.piano.selChannel) {
    a.piano.selected = stepnotes::places(stepnotes::view(a.doc.song(), sel.pattern, sel.channel), sel.notes);
    a.piano.editSel.clear();
    for (const auto& [ch, ns] : sel.beside)
      if (a.piano.editChannels.count(ch))
        if (std::set<size_t> at = stepnotes::places(stepnotes::view(a.doc.song(), sel.pattern, ch), ns); !at.empty()) a.piano.editSel[ch] = std::move(at);
  }
  a.playlist.selected.clear();
  for (ObjectId id : sel.clips)
    if (a.doc.song().clip(id)) a.playlist.selected.insert(id);
}

// Per frame: the selection when the frame started, and what the history looked like.
struct Tracker {
  bool init = false;
  Selection last;
  multinote::Selection places;         // K-571: where the selected notes were in the piano roll's lists, per channel
  std::map<ObjectId, size_t> listSize;  // how long those lists were
  uint64_t listEdits = 0;   // stepnotes::edits() then
  std::optional<Selection> again;  // K-571: in a session the history moves before the song does: put back once it has
  uint64_t pushes = 0, serial = 0;
  size_t size = 0;
  int queued = 0;        // an Undo / Redo pressed while an edit was still open
  int queuedFrames = 0;
  int claimedFrame = -1, claimedDir = 0;
  double movedAt = -1e9;
};
Tracker& tr() {
  static Tracker t;
  return t;
}

// K-571: the piano roll's selection is places in its list. When the list changed under it from elsewhere (a rack
// step, a collaborator, a script or an assistant), the selection follows its notes; a removed one leaves it.
multinote::Selection placesNow(const App& a) {
  multinote::Selection m = a.piano.editSel;
  if (!a.piano.selected.empty()) m[a.piano.selChannel] = a.piano.selected;
  return m;
}

void followNotes(App& a) {
  Tracker& t = tr();
  auto& p = a.piano;
  if (!t.init || t.places.empty() || stepnotes::edits() != t.listEdits || p.selPattern != t.last.pattern || p.selChannel != t.last.channel ||
      placesNow(a) != t.places)
    return;
  for (const auto& [ch, was] : t.places) {
    const bool target = ch == p.selChannel;
    const auto it = t.last.beside.find(ch);
    const std::vector<Note> none;
    const std::vector<Note>& notes = target ? t.last.notes : it != t.last.beside.end() ? it->second : none;
    const std::vector<Note> list = stepnotes::view(a.doc.song(), p.selPattern, ch);
    const std::vector<Note> at = notesAt(list, was);
    if (at.size() == was.size() && std::equal(at.begin(), at.end(), notes.begin(), notes.end(), stepnotes::sameNote)) continue;
    std::set<size_t> now = stepnotes::places(list, notes);
    // As many notes as before and some not found: those were changed where they stand (transposed by an assistant).
    if (list.size() == t.listSize[ch] && now.size() < notes.size()) continue;
    if (target) p.selected = std::move(now);
    else if (now.empty()) p.editSel.erase(ch);
    else p.editSel[ch] = std::move(now);
  }
}

void remember(App& a, const Selection& now) {
  Tracker& t = tr();
  t.last = now;
  t.places = placesNow(a);
  t.listSize.clear();
  for (const auto& [ch, places] : t.places) t.listSize[ch] = stepnotes::view(a.doc.song(), now.pattern, ch).size();
  t.listEdits = stepnotes::edits();
}

// Steps made since the last frame get the selection from before them and after them.
void noteSteps(App& a) {
  Tracker& t = tr();
  const UndoStack& h = a.doc.history();
  if (const auto sel = std::exchange(t.again, std::nullopt); sel && placesNow(a) == t.places && a.playlist.selected == t.last.clips) {
    restore(a, *sel);
    remember(a, capture(a));
  }
  followNotes(a);
  const Selection now = capture(a);
  if (t.init && h.position() > 0 && h.position() == h.size()) {
    const size_t top = h.position() - 1;
    const bool newStep = a.doc.pushCount() != t.pushes || h.size() != t.size;
    const bool changed = h.stateSerial() != t.serial;
    auto* n = dynamic_cast<SelectionNote*>(a.doc.stepNote(top, NoteSlot::Ui));
    if (newStep && !n) {
      auto note = std::make_shared<SelectionNote>();
      note->before = t.last;
      note->after = now;
      a.doc.setStepNote(top, NoteSlot::Ui, note);
    } else if (n && (changed || newStep) && !(n->after == now)) {
      n->after = now;  // a step still growing (a drag, merged edits)
      a.doc.touchStepNote(top);
    }
  }
  t.init = true;
  remember(a, now);
  t.pushes = a.doc.pushCount();
  t.serial = h.stateSerial();
  t.size = h.size();
}

bool anyPopup() { return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel); }

bool step(App& a, int dir) {
  const bool moved = dir < 0 ? a.doc.undo() : a.doc.redo();
  if (!moved && !collabui::session(a)) {
    const UndoStack& h = a.doc.history();
    if (dir < 0 ? !h.canUndo() : !h.canRedo()) a.setHint(dir < 0 ? i18n::tr("Nothing to undo") : i18n::tr("Nothing to redo"));
  }
  return moved;
}

}  // namespace

unsigned long long gHistoryMoves = 0;

void install(App& a) {
  App* ap = &a;
  a.doc.tracksMoved = [ap](const std::vector<int>& to) {  // K-94: the chosen tracks stay chosen when one is inserted above them
    PlaylistState& pl = ap->playlist;
    for (std::set<int>* sel : {&pl.trackSel, &pl.selTracks}) {
      std::set<int> now;
      for (int t : *sel)
        if (const int n = trackorder::movedTrack(to, t); n >= 0) now.insert(n);
      *sel = std::move(now);
    }
    pl.trackMoves.push_back(to);
  };
  a.doc.tracksPlaced = [](const std::vector<int>& to) { livelook::tracksPlaced(to), livetake::tracksPlaced(to); };
  a.doc.onHistoryMove = [ap](int dir, size_t index) {
    ++gHistoryMoves;
    Tracker& t = tr();  // what undo / redo did is not a new step
    if (auto* n = dynamic_cast<SelectionNote*>(ap->doc.stepNote(index, NoteSlot::Ui))) {
      const Selection& sel = dir < 0 ? n->before : n->after;
      restore(*ap, sel);
      t.again = sel;
    }
    t.movedAt = ap->now;
    remember(*ap, capture(*ap));
    t.pushes = ap->doc.pushCount();
    t.serial = ap->doc.history().stateSerial();
    t.size = ap->doc.history().size();
  };
}

bool editorPressed(int dir) {
  if (anyPopup()) return false;
  Tracker& t = tr();
  const int frame = ImGui::GetFrameCount();
  if (t.claimedFrame == frame) return t.claimedDir == dir;
  if (!keys::pressed(dir < 0 ? "edit.undo" : "edit.redo")) return false;
  t.claimedFrame = frame;
  t.claimedDir = dir;
  return true;
}

double lastMoveAt() { return tr().movedAt; }

bool undo(App& a) { return step(a, -1); }
bool redo(App& a) { return step(a, 1); }

void frame(App& a) {
  Tracker& t = tr();
  noteSteps(a);
  if (auto* s = collabui::session(a)) s->setSkipEmptyUndo(a.settings.getBool("undo.skipEmpty"));
  // A press that waited for an open edit (a drag, a recording pass) to close.
  if (t.queued != 0) {
    if (a.doc.groupDepth() == 0) {
      const int dir = t.queued;
      t.queued = 0;
      step(a, dir);
    } else if (++t.queuedFrames > 120) {
      t.queued = 0;
    }
  }
  if (t.claimedFrame == ImGui::GetFrameCount() || anyPopup()) return;
  int dir = 0;
  if (keys::pressed("edit.undo")) dir = -1;
  else if (keys::pressed("edit.redo")) dir = 1;
  if (dir == 0) return;
  if (a.doc.groupDepth() > 0) {
    t.queued = dir;
    t.queuedFrames = 0;
    return;
  }
  step(a, dir);
}

namespace {
struct BeforeCrash {
  std::vector<CrashStep> steps;
  int undoPos = 0;
  int64_t crashedAt = 0;
};
BeforeCrash gBefore;

std::string clockOf(int64_t utc) {
  const std::time_t t = static_cast<std::time_t>(utc);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char buf[16];
  std::strftime(buf, sizeof buf, "%H:%M:%S", &tm);
  return buf;
}

// The crashed session's steps, greyed, above this session's history; a step a version covers can be restored.
void beforeCrashRows(App& a) {
  if (gBefore.steps.empty()) return;
  ImGui::TextDisabled("%s", i18n::tr("Before the crash"));
  ui::Hint("The steps of the session that ended in the crash. They cannot be undone one by one; a step kept as a version can be restored.");
  for (size_t i = 0; i < gBefore.steps.size(); ++i) {
    const CrashStep& s = gBefore.steps[i];
    const bool undone = static_cast<int>(i) >= gBefore.undoPos;
    ImGui::PushID(static_cast<int>(i));
    ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(pal().textFaint));
    std::string row = std::string(i18n::tr(s.label.c_str())) + "  " + clockOf(s.time);
    if (undone) row += std::string("  (") + i18n::tr("undone") + ")";
    ImGui::Indent(theme::kS3);
    const float rowEnd = ImGui::GetCursorPosX() + ImGui::CalcTextSize(row.c_str()).x;
    ImGui::TextUnformatted(row.c_str());
    ImGui::PopStyleColor();
    if (!s.version.empty()) {
      // Beside the step where both fit, else on a line of its own under it (never over the step's text).
      const char* restore = i18n::tr("Restore this point");
      const ImGuiStyle& st = ImGui::GetStyle();
      const float w = ImGui::CalcTextSize(restore).x + st.FramePadding.x * 2, right = ImGui::GetContentRegionMax().x - w;
      if (right >= rowEnd + st.ItemSpacing.x * 2) ImGui::SameLine(right);
      if (ImGui::SmallButton(restore)) {
        std::string err;
        // (K-472 V8: a damaged version shows its own card, err empty)
        if (!versionsui::restore(a, s.version, &err) && !err.empty()) a.notify(err, true);
      }
      ui::Hint("Replaces the project with its state after this step, as one step you can undo (the state now is kept as a version first).");
    }
    ImGui::Unindent(theme::kS3);
    ImGui::PopID();
  }
  ImGui::Separator();
}
}  // namespace

void setBeforeCrash(std::vector<CrashStep> steps, int undoPos, int64_t crashedAt) {
  gBefore.steps = std::move(steps);
  gBefore.undoPos = gl::clampSafe(undoPos, 0, static_cast<int>(gBefore.steps.size()));
  gBefore.crashedAt = crashedAt;
}
void clearBeforeCrash() { gBefore = BeforeCrash{}; }

void devPrint(App& a, int frame) {
  const UndoStack& h = a.doc.history();
  std::string labels;
  for (size_t i = 0; i < h.size(); ++i) labels += (i ? "|" : "") + h.labelAt(i);
  int covered = 0;
  for (const CrashStep& s : gBefore.steps) covered += s.version.empty() ? 0 : 1;
  std::printf("history frame %d: %zu steps pos %zu [%s] before-crash %zu pos %d covered %d\n", frame, h.size(), h.position(), labels.c_str(),
              gBefore.steps.size(), gBefore.undoPos, covered);
  std::fflush(stdout);
}

void historyWindow(App& a) {
  static bool wasShown = false;
  if (!a.showHistory) {
    wasShown = false;
    return;
  }
  // J-40: opening it (menu, Alt+Z, --show history) brings it to the front,
  // also when it is docked behind another tab (the browser by default).
  const bool opened = !wasShown;
  wasShown = true;
  if (opened) ImGui::SetNextWindowFocus();
  ImGui::SetNextWindowSize(ImVec2(300, 420), ImGuiCond_FirstUseEver);
  // K-314 (C-03): where it floats (Smooth), it opens centred as the other dialogs do, not at the corner.
  if (layoutui::active() != layout::Preset::Studio && layout::windowHome("Undo history", layoutui::active()).kind == layout::HomeKind::Float) {
    ui::PlaceNextDialog(ImVec2(0, 0), ImGuiCond_Appearing);
  }
  // K-538: shown as "History" (the id stays "Undo history"): in the default layout its tab shares the Browser's
  // narrow pane, where "Undo history" was cut to "Undo hist...".
  if (!ImGui::Begin(ui::windowTitle("History###Undo history").c_str(), &a.showHistory, ImGuiWindowFlags_NoCollapse)) {  // K-537
    ImGui::End();
    return;
  }
  const collab::Session* session = collabui::session(a);
  bool showPeers = a.settings.getBool("undo.showCollaborators");
  if (session) {
    if (ImGui::Checkbox(i18n::tr("Show collaborators' edits"), &showPeers)) a.settings.set("undo.showCollaborators", showPeers);
    ui::Hint("Lists what others changed between your steps, greyed. Undo only ever goes back through your own steps.");
    ImGui::Separator();
  }
  const UndoStack& h = a.doc.history();
  const size_t n = h.size();
  ImGui::BeginChild("##steps", ImVec2(0, 0));
  beforeCrashRows(a);  // K-472 V3
  // A shared project's history starts when you shared or joined it (unless older steps were dropped).
  const char* startRow = session && n < h.maxLevels() ? i18n::tr("Start of shared history") : i18n::tr("Start of history");
  if (ImGui::Selectable(startRow, h.position() == 0)) a.doc.jumpTo(0);
  const std::deque<collab::PeerEdit>* peers = session && showPeers ? &session->peerEdits() : nullptr;
  size_t pi = 0;
  auto peerRow = [&](const collab::PeerEdit& e) {
    std::string objs;
    for (const auto& o : e.objects) objs += (objs.empty() ? "" : ", ") + session->describeObject(o);
    if (objs.empty()) objs = i18n::tr("the project");
    char buf[512];
    std::snprintf(buf, sizeof buf, i18n::tr("%s changed %s"), e.name.empty() ? session->nameOf(e.site).c_str() : e.name.c_str(), objs.c_str());
    ImGui::Indent(theme::kS3);
    ImGui::TextDisabled("%s", buf);
    ImGui::Unindent(theme::kS3);
  };
  for (size_t i = 0; i < n; ++i) {
    const auto* cs = dynamic_cast<const collab::CollabStep*>(a.doc.stepNote(i, NoteSlot::Collab));
    if (peers && cs && cs->madeAtMs)
      while (pi < peers->size() && (*peers)[pi].atMs < cs->madeAtMs) peerRow((*peers)[pi++]);
    const bool applied = i < h.position();
    std::string l = i18n::tr(h.labelAt(i).c_str());
    std::string mark;
    if (cs) {
      using S = collab::CollabStep::State;
      switch (cs->state) {
        case S::NothingUndone: mark = i18n::tr("nothing left to undo"); break;
        case S::PartlyUndone: mark = i18n::tr("partly undone"); break;
        case S::NothingRedone: mark = i18n::tr("nothing left to redo"); break;
        case S::PartlyRedone: mark = i18n::tr("partly redone"); break;
        default: break;
      }
      if (mark.empty() && !cs->changedBy.empty()) {
        std::string who;
        for (collab::SiteId s : cs->changedBy) who += (who.empty() ? "" : ", ") + session->nameOf(s);
        char buf[256];
        std::snprintf(buf, sizeof buf, i18n::tr("changed by %s"), who.c_str());
        mark = buf;
      }
    }
    std::string row = mark.empty() ? l : l + "  (" + mark + ")";
    ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(applied ? pal().text : pal().textFaint));
    row += "##" + std::to_string(i);
    if (ImGui::Selectable(row.c_str(), i + 1 == h.position())) a.doc.jumpTo(i + 1);
    ImGui::PopStyleColor();
    if (opened && i + 1 == h.position()) ImGui::SetScrollHereY(0.5f);  // show the current step
  }
  if (peers)
    while (pi < peers->size()) peerRow((*peers)[pi++]);
  if (!opened && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4) ImGui::SetScrollHereY(1.0f);
  ImGui::EndChild();
  ImGui::End();
}

}  // namespace gl::undoui
