// Gridline — K-91: ARA 2 in the interface (see AraUi.h).
#include "AraUi.h"
#include "ClipLockUi.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include "../core/I18n.h"
#include "../core/MenuOps.h"
#include "DevSignal.h"
#include "../core/Undo.h"
#include "../engine/ClipRender.h"
#include "../host/HostedPlugins.h"
#include "../host/ara/AraSession.h"
#include "../host/ui/NativeView.h"
#include "App.h"
#include "AudioRecordUi.h"
#include "Widgets.h"
#include "../../third_party/imgui/imgui.h"

namespace gl::araui {

namespace ara = host::ara;

namespace {

// The plug-in's archive into the song: one undo step (undo gives the document its older archive back,
// and the session rebuilds it from that).
class ArchiveCommand final : public Command {
 public:
  ArchiveCommand(std::string type, std::string before, std::string after, std::string label)
      : type_(std::move(type)), before_(std::move(before)), after_(std::move(after)), label_(std::move(label)) {}
  void apply(Song& s) override { set(s, after_); }
  void revert(Song& s) override { set(s, before_); }
  std::string label() const override { return label_; }
  bool mayMoveTempo() const override { return false; }
  size_t approxBytes() const override { return before_.size() + after_.size() + 256; }
  uint64_t mergeKey() const override { return 0x4152410000000000ull ^ std::hash<std::string>()(type_); }
  bool mergeWith(const Command& next) override {
    const auto* n = dynamic_cast<const ArchiveCommand*>(&next);
    if (!n || n->type_ != type_) return false;
    after_ = n->after_;
    return true;
  }

 private:
  void set(Song& s, const std::string& v) const {
    for (auto& d : s.ara)
      if (d.type == type_) d.archive = v;
  }
  std::string type_, before_, after_, label_;
};

void applyArchives(App& a, const std::vector<ara::Session::ArchiveUpdate>& ups) {
  for (const auto& u : ups) {
    const Song& s = a.doc.song();
    const AraDoc* d = nullptr;
    for (const auto& x : s.ara)
      if (x.type == u.type) d = &x;
    if (!d || d->archive == u.archive) continue;
    auto cmd = std::make_unique<ArchiveCommand>(u.type, d->archive, u.archive, (d->name.empty() ? std::string("ARA") : d->name) + " edits");
    if (u.settling) {  // K-465: the plug-in's analysis, not an edit: part of the newest step (Edit in, a reload's restore)
      if (a.doc.history().canAmend()) {
        a.doc.amendStep(a.doc.history().stateSerial(), [&] { a.doc.execute(std::move(cmd)); });
        continue;
      }
      continue;  // after an undo / redo: the song keeps what it has (the analysis is made again on load)
    }
    a.doc.execute(std::move(cmd));  // the plug-in's edits: an undo step of their own
  }
}

// ---- the plug-in's own window ----
struct AraWindow {
  std::string type;
  void* win = nullptr;  // the program's window (WindowHooks)
  void* container = nullptr;
  host::native::Window nw;
  std::unique_ptr<host::Editor> editor;
  int w = 0, h = 0;
};
std::map<std::string, std::unique_ptr<AraWindow>>& windows() {
  static auto* m = new std::map<std::string, std::unique_ptr<AraWindow>>;
  return *m;
}

WindowHooks& hooks() {
  static WindowHooks h;
  return h;
}

void closeWindow(AraWindow& w) {
  w.editor.reset();  // the interface goes before its view
  if (w.container && w.nw.valid()) host::native::destroyContainer(w.nw, w.container);
  w.container = nullptr;
  if (w.win && hooks().destroy) hooks().destroy(w.win);
  w.win = nullptr;
}

void closeAll() {
  for (auto& [t, w] : windows()) closeWindow(*w);
  windows().clear();
}

std::string stateText(const ara::DocInfo& i) {
  switch (i.state) {
    case ara::DocState::Ready:
      if (i.analysing) return i18n::tr("analysing") + std::string(" ") + std::to_string(static_cast<int>(i.progress * 100)) + "%";
      return i18n::tr("edits play");
    case ara::DocState::Off: return i18n::tr("starting");
    case ara::DocState::Missing: return i18n::tr("not installed: plays unedited");
    case ara::DocState::Sandboxed: return i18n::tr("sandboxed: plays unedited");
    case ara::DocState::NotAra: return i18n::tr("no ARA: plays unedited");
    case ara::DocState::Failed: return i18n::tr("not playing its edits");
    case ara::DocState::Waiting: return i18n::tr("edits arriving: plays unedited");
  }
  return {};
}

uint64_t gLastGen = 0, gLastEpoch = ~0ull;
ObjectId gOpenWhenReady = kNoId;
bool gSeqRunning = false;  // dev checks: an "ara seq" is playing (its end signals ara-seq-done)
int gOpenFrames = 0;

// The clip menu's actions (also the dev checks' "ara print" / "ara remove").
ObjectId printEdits(App& a, ObjectId clip) {
  if (!cliplock::pick(a.doc, clip)) return kNoId;
  captureArchives(a);
  const std::string dir = renderedDir(a);
  const int sr = static_cast<int>(a.engine.sampleRate());
  ObjectId nid = kNoId;
  if (!a.doc.editSong("print ARA edits", [&](Song& x) {
    nid = renderClipInPlace(x, clip, dir, sr);  // through the plug-in: its edits become the new clip's audio
    if (nid != kNoId) ara::unlinkClip(x, clip);
  })) return kNoId;
  if (nid != kNoId) a.playlist.selected = {nid};
  else a.notify("Nothing to render", true);
  return nid;
}
void removeEdits(App& a, ObjectId clip) {
  a.doc.editSong("remove ARA edits", [&](Song& x) { ara::unlinkClip(x, clip); });
}

}  // namespace

void frame(App& a, double now) {
  ara::Session& se = ara::Session::instance();
  se.install();
  static const bool hooked = (se.setEditorCloseHook([](const std::string& type) {  // its window goes before the plug-in instance behind it
    auto it = windows().find(type);
    if (it == windows().end()) return;
    closeWindow(*it->second);
    windows().erase(it);
  }), true);
  (void)hooked;
  if (a.doc.projectEpoch() != gLastEpoch) {  // another project: none of the old documents apply
    gLastEpoch = a.doc.projectEpoch();
    const bool had = gLastGen != se.generation() || !se.infos().empty();
    closeAll();
    se.reset();
    // K-471 P2: with no document to drop, the reset changes nothing the program plays: no second build
    // of every project opened (the swap built it already).
    if (!had) gLastGen = se.generation();
  }
  if (!a.doc.song().ara.empty() || !se.infos().empty()) applyArchives(a, se.update(a.doc.song(), now));
  if (se.generation() != gLastGen) {
    gLastGen = se.generation();
    a.forceRebuild();
  }
  if (gOpenWhenReady != kNoId) {  // a clip just linked: its plug-in's window once the document is up
    const ara::DocInfo i = se.clipInfo(a.doc.song(), gOpenWhenReady);
    if (i.state == ara::DocState::Ready) {
      openEditor(a, gOpenWhenReady);
      gOpenWhenReady = kNoId;
    } else if (i.state != ara::DocState::Off || ++gOpenFrames > 600) {
      if (!i.message.empty()) a.notify(i.message, true);  // why the plug-in is not editing the clip
      gOpenWhenReady = kNoId;
    }
  }
  for (auto it = windows().begin(); it != windows().end();) {
    AraWindow& w = *it->second;
    const ara::DocInfo i = se.info(w.type);
    bool hasClips = false;  // K-465: its last clip deleted, the window has nothing left to show (undo opens it again)
    for (const AraDoc& d : a.doc.song().ara)
      if (d.type == w.type)
        for (const AraLink& l : d.links) hasClips = hasClips || a.doc.song().clip(l.clip) != nullptr;
    if (i.state != ara::DocState::Ready || !w.editor || !hasClips) {  // its document went (undo, the clip unlinked, another project)
      closeWindow(w);
      it = windows().erase(it);
      continue;
    }
    w.editor->idle();
    ++it;
  }
  // K-465 (dev checks): what a script waits for.
  for (const AraDoc& d : a.doc.song().ara)
    for (const AraLink& l : d.links)
      if (se.rendersClip(a.doc.song(), l.clip)) devsig::reach("ara-ready:" + std::to_string(l.clip));
  if (windows().empty()) devsig::forget("ara-window"), devsig::reach("ara-nowindow");
  else devsig::forget("ara-nowindow"), devsig::reach("ara-window");
  if (gSeqRunning && hooks().sequenceBusy && !hooks().sequenceBusy()) gSeqRunning = false, devsig::reach("ara-seq-done");
}

void captureArchives(App& a) {
  if (a.doc.song().ara.empty()) return;
  applyArchives(a, ara::Session::instance().flush());
}

void shutdown() {
  closeAll();                          // the plug-ins' editors and their windows, while the windowing still runs
  ara::Session::instance().reset();    // the documents and their renderers, before static teardown
}

void setWindowHooks(const WindowHooks& h) { hooks() = h; }

bool ownsWindow(void* win) {
  if (!win) return false;
  for (const auto& kv : windows())
    if (kv.second->win == win) return true;
  return false;
}

bool closeWindowOf(void* win) {
  if (!win) return false;
  for (auto it = windows().begin(); it != windows().end(); ++it) {
    if (it->second->win != win) continue;
    closeWindow(*it->second);
    windows().erase(it);
    return true;
  }
  return false;
}

bool openEditor(App& a, ObjectId clip) {
  const Song& s = a.doc.song();
  const AraDoc* d = s.araDocOf(clip);
  if (!d) return false;
  ara::Session& se = ara::Session::instance();
  std::string err;
  host::Backend* b = se.editorFor(d->type, {clip}, &err);
  const std::string name = d->name.empty() ? std::string("The plug-in") : d->name;
  if (!b) {
    a.notify(name + ": " + (err.empty() ? i18n::tr("its window cannot be opened") : err), true);
    return false;
  }
  if (auto it = windows().find(d->type); it != windows().end() && it->second->win) {
    if (hooks().raise) hooks().raise(it->second->win);
    return true;
  }
  if (!hooks().create) {  // a plugin build: no windows of its own
    a.notify(name + ": " + i18n::tr("its window cannot be shown on this system"), true);
    return false;
  }
  if (!b->hasEditor()) {
    a.notify(name + ": " + i18n::tr("this plug-in has no window of its own (its edits still play)"));
    return false;
  }
  auto w = std::make_unique<AraWindow>();
  w->type = d->type;
  w->editor = b->createEditor();
  if (!w->editor) {
    a.notify(name + ": " + i18n::tr("its window cannot be shown on this system"), true);
    return false;
  }
  int ew = 900, eh = 560;
  w->editor->size(ew, eh);
  ew = std::max(ew, 200), eh = std::max(eh, 120);
  const std::string title = name + "  \xC2\xB7  ARA";
  std::string werr;
  w->win = hooks().create(title, ew, eh, w->editor->canResize(), &w->nw, &werr);
  if (!w->win) {
    a.notify(std::string("Cannot open a window: ") + werr, true);
    return false;
  }
  host::layout::Rect r;
  r.x = 0, r.y = 0, r.w = ew, r.h = eh;
  w->container = w->nw.valid() ? host::native::createContainer(w->nw, r) : nullptr;
  if (!w->container || !w->editor->attach(w->container)) {
    closeWindow(*w);
    a.notify(name + ": " + i18n::tr("its window cannot be shown on this system"), true);
    return false;
  }
  w->w = ew, w->h = eh;
  windows()[d->type] = std::move(w);
  return true;
}

bool clipMenuItems(App& a, ObjectId clip) {
  const Song& s = a.doc.song();
  const Clip* c = s.clip(clip);
  if (!c || c->kind != ClipKind::Audio) return false;
  ara::Session& se = ara::Session::instance();
  if (const AraDoc* d = s.araDocOf(clip)) {
    const ara::DocInfo i = se.clipInfo(s, clip);
    const std::string name = !i.name.empty() ? i.name : !d->name.empty() ? d->name : std::string("ARA");
    const bool ready = i.state == ara::DocState::Ready;
    // The state, as it really is (a row that does nothing; its reason on hover).
    ImGui::MenuItem((name + ": " + stateText(i)).c_str(), nullptr, false, false);
    if (!i.message.empty()) ui::Tooltip(i.message.c_str());
    if (ImGui::MenuItem((i18n::tr("Open") + std::string(" ") + name).c_str(), nullptr, false, ready)) openEditor(a, clip);
    ui::Hint("The plug-in's own window, with this clip selected");
    const cliplockui::Rows lock(a, clip);  // K-581
    if (ImGui::MenuItem(i18n::tr("Print edits to audio"), nullptr, false, ready)) {
      printEdits(a, clip);
      return true;
    }
    ui::Hint("The clip becomes an audio clip of what the plug-in plays (its edits), in its place");
    if (ImGui::MenuItem((i18n::tr("Remove") + std::string(" ") + name + " " + i18n::tr("edits")).c_str())) {
      removeEdits(a, clip);
      return true;
    }
    ui::Hint("The clip plays its own audio again (Undo brings the edits back)");
    return false;
  }
  const cliplockui::Rows lock(a, clip);  // K-581
  if (ImGui::BeginMenu(i18n::tr("Edit in ARA plug-in"), !lock.locked())) {
    const auto classes = ara::araClasses();
    const std::string clipWhy = ara::clipBlocker(s, clip);
    if (classes.empty()) ImGui::MenuItem(i18n::tr("No ARA plug-ins installed"), nullptr, false, false);
    bool edited = false;
    for (const auto& cls : classes) {
      std::string why = ara::classBlocker(cls->type);
      if (why.empty()) why = clipWhy;
      const std::string label = std::string(i18n::tr("Edit in")) + " " + cls->name + "##" + cls->type;
      if (ImGui::MenuItem(label.c_str(), cls->formatLabel(), false, why.empty())) {
        a.doc.editSong("edit in ARA plug-in", [&](Song& x) { ara::linkClip(x, clip, *cls); });
        gOpenWhenReady = clip, gOpenFrames = 0;
        edited = true;
      }
      if (!why.empty()) ui::Tooltip((cls->name + ": " + why).c_str());
      else ui::Hint("The plug-in edits this clip (ARA 2): it reads the clip's audio and plays it with its edits");
    }
    ImGui::EndMenu();
    if (edited) return true;
  }
  return false;
}

// ---- K-465: dev checks ----

namespace {
std::string hashText(const std::string& s) {
  uint64_t h = 1469598103934665603ull;
  for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
  char b[20];
  std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(h));
  return b;
}
}  // namespace

bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args) {
  if (cmd != "ara") return false;
  const std::string what = args.empty() ? std::string("state") : args[0];
  ara::Session& se = ara::Session::instance();
  const ObjectId clip = args.size() > 1 ? static_cast<ObjectId>(std::strtoul(args[1].c_str(), nullptr, 10)) : kNoId;
  if (what == "open") {
    std::printf("ara open %u: %d\n", clip, openEditor(a, clip) ? 1 : 0);
  } else if (what == "close") {
    closeAll();
    std::printf("ara close\n");
  } else if (what == "link") {  // as the menu's "Edit in <plug-in>" (the first ARA class, or the named type)
    std::shared_ptr<const host::HostedClass> pick;
    for (const auto& c : ara::araClasses())
      if (!pick && (args.size() < 3 || c->type == args[2])) pick = c;
    const std::string why = pick ? ara::classBlocker(pick->type) + ara::clipBlocker(a.doc.song(), clip) : std::string("no ARA plug-in");
    if (pick && why.empty()) {
      a.doc.editSong("edit in ARA plug-in", [&](Song& x) { ara::linkClip(x, clip, *pick); });
      gOpenWhenReady = clip, gOpenFrames = 0;
    }
    std::printf("ara link %u: %s\n", clip, why.empty() ? "linked" : why.c_str());
  } else if (what == "delete") {  // the clip deleted (as the Delete key deletes selected clips)
    std::printf("ara delete %u: %d\n", clip, ops::removeClips(a.doc, {clip}) ? 1 : 0);
  } else if (what == "remove") {
    removeEdits(a, clip);
    std::printf("ara remove %u\n", clip);
  } else if (what == "print") {
    const ObjectId nid = printEdits(a, clip);
    std::printf("ara print %u: clip %u\n", clip, nid);
  } else if (what == "shot") {  // ara shot <file.ppm>: the first plug-in window's own pixels
    bool ok = false;
    for (const auto& kv : windows())
      if (!ok && kv.second->win && hooks().shot && args.size() > 1) ok = hooks().shot(kv.second->win, args[1]);
    std::printf("ara shot: %d\n", ok ? 1 : 0);
  } else if ((what == "click" && args.size() > 2) || (what == "drag" && args.size() > 4) || (what == "rclick" && args.size() > 2) ||
             (what == "move" && args.size() > 2) || (what == "press" && args.size() > 2) || (what == "key" && args.size() > 1) || (what == "wheel" && args.size() > 3)) {
    // ara click <x> <y> [mods] [clicks] | drag <x0> <y0> <x1> <y1> [mods] | rclick <x> <y> [mods] | move <x> <y> |
    // key <name> [mods] | wheel <x> <y> <lines> [mods]: a whole gesture, queued at once for the first plug-in
    // window (x, y: pixels of its shot)
    void* win = nullptr;
    for (const auto& kv : windows())
      if (!win && kv.second->win) win = kv.second->win;
    auto modsOf = [](const std::string& m) {
      unsigned r = 0;
      if (m.find("shift") != std::string::npos) r |= 1;
      if (m.find("ctrl") != std::string::npos) r |= 2;
      if (m.find("alt") != std::string::npos) r |= 4;
      if (m.find("cmd") != std::string::npos) r |= 8;
      return r;
    };
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    bool ok = win && (hooks().input || (hooks().mouse && (what == "click" || what == "drag") && args.size() <= 5));
    if (ok && !hooks().input) {  // (the plain left gesture through the older hook)
      const double x0 = std::atof(args[1].c_str()), y0 = std::atof(args[2].c_str());
      const double x1 = what == "drag" ? std::atof(args[3].c_str()) : x0, y1 = what == "drag" ? std::atof(args[4].c_str()) : y0;
      ok = hooks().mouse(win, 0, x0, y0);
      constexpr int kSteps = 12;
      for (int k = 1; what == "drag" && k <= kSteps; ++k) ok = hooks().mouse(win, 1, x0 + (x1 - x0) * k / kSteps, y0 + (y1 - y0) * k / kSteps) && ok;
      ok = hooks().mouse(win, 2, x1, y1) && ok;
    } else if (ok) {
      WindowHooks::Input e;
      auto send = [&](int kind, double x, double y) {
        e.kind = kind, e.x = x, e.y = y;
        return hooks().input(win, e);
      };
      if (what == "key") {
        // a letter, digit or named key: its macOS key code and text
        static const std::pair<const char*, int> kNamed[] = {{"return", 36}, {"tab", 48}, {"space", 49}, {"delete", 51}, {"escape", 53}, {"forwarddelete", 117},
                                                             {"left", 123}, {"right", 124}, {"down", 125}, {"up", 126}, {"home", 115}, {"end", 119},
                                                             {"f1", 122}, {"f2", 120}, {"f3", 99}, {"f4", 118}, {"f5", 96}, {"f6", 97}, {"f7", 98}, {"f8", 100},
                                                             {"f9", 101}, {"f10", 109}, {"f11", 103}, {"f12", 111}, {"plus", 24}, {"minus", 27}};
        static const int kLetter[26] = {0, 11, 8, 2, 14, 3, 5, 4, 34, 38, 40, 37, 46, 45, 31, 35, 12, 15, 1, 17, 32, 9, 13, 7, 16, 6};
        static const int kDigit[10] = {29, 18, 19, 20, 21, 23, 22, 26, 28, 25};
        const std::string k = args[1];
        e.keyCode = -1;
        for (const auto& [nm, code] : kNamed)
          if (k == nm) e.keyCode = code;
        if (e.keyCode == 53) e.chars = "\x1b";
        else if (e.keyCode == 36) e.chars = "\r";
        else if (e.keyCode == 48) e.chars = "\t";
        else if (e.keyCode == 49) e.chars = " ";
        else if (e.keyCode == 51) e.chars = "\x7f";
        else if (e.keyCode == 24) e.chars = "+";
        else if (e.keyCode == 27) e.chars = "-";
        if (e.keyCode < 0 && k.size() == 1 && k[0] >= 'a' && k[0] <= 'z') e.keyCode = kLetter[k[0] - 'a'], e.chars = k;
        if (e.keyCode < 0 && k.size() == 1 && k[0] >= '0' && k[0] <= '9') e.keyCode = kDigit[k[0] - '0'], e.chars = k;
        e.mods = modsOf(arg(2));
        ok = e.keyCode >= 0 && send(6, 0, 0);
      } else {
        const double x0 = std::atof(args[1].c_str()), y0 = std::atof(args[2].c_str());
        if (what == "move") {
          ok = send(5, x0, y0);
        } else if (what == "press") {  // a press held (a press-and-hold popup); "ara watch" releases it
          e.mods = modsOf(arg(3));
          ok = send(8, x0, y0);
        } else if (what == "wheel") {
          e.wheel = std::atof(args[3].c_str());
          e.mods = modsOf(arg(4));
          ok = send(7, x0, y0);
        } else if (what == "rclick") {
          e.mods = modsOf(arg(3));
          ok = send(3, x0, y0) && send(4, x0, y0);
        } else if (what == "click") {
          e.mods = modsOf(arg(3));
          const int clicks = std::max(1, std::atoi(arg(4).c_str()));
          for (int c = 1; c <= clicks && ok; ++c) {
            e.clicks = c;
            ok = send(0, x0, y0) && send(2, x0, y0);
          }
        } else {  // drag
          const double x1 = std::atof(args[3].c_str()), y1 = std::atof(args[4].c_str());
          e.mods = modsOf(arg(5));
          ok = send(0, x0, y0);
          constexpr int kSteps = 12;
          for (int k = 1; k <= kSteps; ++k) ok = send(1, x0 + (x1 - x0) * k / kSteps, y0 + (y1 - y0) * k / kSteps) && ok;
          ok = send(2, x1, y1) && ok;
        }
      }
    }
    std::printf("ara %s: %d\n", what.c_str(), ok ? 1 : 0);
  } else if (what == "watch" && args.size() > 1) {  // ara watch <base> [ms]: pictures of every window, then Escape
    if (hooks().popupWatch) hooks().popupWatch(args[1], args.size() > 2 ? std::atoi(args[2].c_str()) : 600);
    std::printf("ara watch: %d\n", hooks().popupWatch ? 1 : 0);
  } else if (what == "seq" && args.size() > 2) {  // ara seq <script> <base>: a timed gesture (see WindowHooks::sequence)
    void* win = nullptr;
    for (const auto& kv : windows())
      if (!win && kv.second->win) win = kv.second->win;
    const bool ok = win && hooks().sequence && hooks().sequence(win, args[1], args[2]);
    if (ok) devsig::forget("ara-seq-done"), gSeqRunning = true;
    std::printf("ara seq: %d\n", ok ? 1 : 0);
  } else if (what == "menudump") {  // ara menudump <file>: the menus a plug-in pops up, written there and closed
    if (hooks().menuDump) hooks().menuDump(args.size() > 1 ? args[1] : std::string());
    std::printf("ara menudump: %d\n", hooks().menuDump ? 1 : 0);
  } else if (what == "content") {
    // ara content [tag]: what the plug-in reports through its content readers for the first document (notes of
    // the source and of the modification, tempo, key, chords), for the dev checks
    std::printf("ara content %s\n", args.size() > 1 ? args[1].c_str() : "");
    for (const AraDoc& d : a.doc.song().ara) {
      ara::Document* doc = se.document(d.type);
      if (!doc) continue;
      using Sc = ara::Document::Scope;
      const auto& md = doc->model();
      auto dumpNotes = [&](const char* what2, Sc sc, const std::string& id) {
        const auto c = doc->content(sc, id, 10);
        std::printf("ara notes %s available %d grade %d count %zu\n", what2, c.available ? 1 : 0, c.grade, c.notes.size());
        for (const auto& n : c.notes)
          std::printf("ara note %s %.4f %.4f pitch %d freq %.3f vol %.4f attack %.4f signal %.4f\n", what2, n.start, n.duration, n.pitch,
                      static_cast<double>(n.frequency), static_cast<double>(n.volume), n.attack, n.signal);
      };
      if (!md.sources.empty()) dumpNotes("source", Sc::Source, md.sources[0].id);
      if (!md.modifications.empty()) dumpNotes("mod", Sc::Modification, md.modifications[0].id);
      if (!md.regions.empty()) dumpNotes("region", Sc::Region, md.regions[0].id);
      if (!md.sources.empty()) {
        for (int ty : {20, 21, 42, 45, 31}) {
          const auto c = doc->content(Sc::Source, md.sources[0].id, ty);
          if (!c.available) continue;
          std::printf("ara type %d grade %d tempo %zu bars %zu keys %zu chords %zu concertA %.3f\n", ty, c.grade, c.tempo.size(), c.bars.size(), c.keys.size(),
                      c.chords.size(), static_cast<double>(c.concertA));
          for (const auto& t : c.tempo) std::printf("ara tempo %.4f s %.4f q\n", t.seconds, t.quarters);
          for (const auto& k : c.keys) std::printf("ara key %s root %d\n", k.name.c_str(), k.root);
          for (const auto& ch : c.chords) std::printf("ara chord %s root %d bass %d\n", ch.name.c_str(), ch.root, ch.bass);
        }
      }
    }
    std::printf("ara content end\n");
  } else if (what == "capture") {
    captureArchives(a);
    std::printf("ara capture\n");
  } else {
    const Song& s = a.doc.song();
    std::printf("ara state %s\n", args.size() > 1 ? args[1].c_str() : "");
    for (const AraDoc& d : s.ara) {
      const ara::DocInfo i = se.info(d.type);
      std::printf("ara doc %s name %s state %s clips %d analysing %d archive %zu hash %s\n", d.type.c_str(), d.name.c_str(), ara::docStateName(i.state),
                  i.clips, i.analysing ? 1 : 0, d.archive.size(), hashText(d.archive).c_str());
      for (const AraLink& l : d.links) {
        const ara::DocInfo ci = se.clipInfo(s, l.clip);
        std::printf("ara clip %u plays-ara %d state %s message %s\n", l.clip, se.rendersClip(s, l.clip) ? 1 : 0, ara::docStateName(ci.state),
                    ci.message.c_str());
      }
    }
    for (const auto& [type, w] : windows())
      std::printf("ara window %s editor %d shown %d id %ld size %dx%d\n", type.c_str(), w->editor ? 1 : 0,
                  hooks().shown && w->win ? hooks().shown(w->win) : -1, hooks().systemId && w->win ? hooks().systemId(w->win) : -1L, w->w, w->h);
    std::printf("ara session docs %zu live %d made %d offline %d undo %zu\n", se.infos().size(), se.liveInstances(), se.instancesMade(),
                se.offlineInstancesMade(), a.doc.history().position());
    for (const Clip& c : s.playlist)
      if (c.kind == ClipKind::Audio) std::printf("ara audio clip %u linked %d\n", c.id, s.araDocOf(c.id) ? 1 : 0);
    std::printf("ara end\n");
  }
  return true;
}

}  // namespace gl::araui
