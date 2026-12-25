// Gridline — hosted (VST3 / CLAP / VST2 / AU) plugins in the app.
#include "../core/I18n.h"
#include "HostedUi.h"
#include "../collab/Session.h"
#include "../core/Crash.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <set>
#include "../host/CrossFormat.h"
#include "../host/HostedPlugins.h"
#include "../host/PluginGroups.h"
#include "../host/PluginHealth.h"
#include "../host/PluginPrefs.h"
#include "../host/sandbox/NetBlock.h"
#include "../host/vst3/Vst3Editor.h"
#include "../packs/modulation/junction.h"
#include "../packs/modulation/modulation_ui.h"
#include "HostedUiPages.h"
#include "App.h"
#include "DevSignal.h"
#include "PluginSkin.h"
#include "Theme.h"
#include "Widgets.h"
#include "Windows.h"
#include "UndoUi.h"
#include "CollabUi.h"
#include "AraUi.h"
#include "../core/SlowCallGate.h"
#include "../core/StateFreshness.h"
#include "../../third_party/imgui/imgui_internal.h"
#include <chrono>

namespace gl {

using theme::pal;

host::HostedInstance* hostedInstanceFor(App& a, const PluginTarget& t) {
  const PluginState* st = t.state(a.doc);
  if (!st || !isHostedType(st->type)) return nullptr;
  if (t.node) {  // K-7: a module in a Junction
    if (t.isChannel()) {
      auto rt = a.builder.channelRuntime(t.owner);
      packs::modulation::JRuntime* j = rt && rt->gen ? packs::modulation::junctionRuntime(rt->gen.get()) : nullptr;
      if (!j) return nullptr;
      if (Generator* g = j->hostedGenerator(t.node)) return host::hostedInstance(g);
      Effect* f = j->hostedEffect(t.node);
      return f ? host::hostedInstance(f) : nullptr;
    }
    auto rt = a.builder.effectRuntime(t.owner, t.slot);
    packs::modulation::JRuntime* j = rt && rt->fx ? packs::modulation::junctionRuntime(rt->fx.get()) : nullptr;
    if (!j) return nullptr;
    if (Generator* g = j->hostedGenerator(t.node)) return host::hostedInstance(g);
    Effect* f = j->hostedEffect(t.node);
    return f ? host::hostedInstance(f) : nullptr;
  }
  if (t.isChannel()) {
    auto rt = a.builder.channelRuntime(t.owner);
    return rt && rt->gen && rt->type == st->type ? host::hostedInstance(rt->gen.get()) : nullptr;
  }
  auto rt = a.builder.effectRuntime(t.owner, t.slot);
  return rt && rt->fx && rt->type == st->type ? host::hostedInstance(rt->fx.get()) : nullptr;
}

namespace {

std::string targetName(App& a, const PluginTarget& t) {
  const Song& s = a.doc.song();
  if (t.node) {
    const PluginState* st = t.state(s);
    const PluginInfo* info = st ? findPlugin(st->type) : nullptr;
    return targetName(a, PluginTarget{t.owner, t.slot}) + " \xC2\xB7 " + (info ? info->name : std::string("Junction"));
  }
  if (t.isChannel()) {
    const Channel* c = s.channel(t.owner);
    return c ? c->name : "Channel";
  }
  int mi = s.mixerIndex(t.owner);
  return (mi >= 0 ? mixerTrackName(s, static_cast<size_t>(mi)) : std::string("Mixer")) + " \xC2\xB7 slot " + std::to_string(t.slot + 1);
}

// Every hosted plugin target in the song.
std::vector<PluginTarget> hostedTargets(const Song& s) {
  std::vector<PluginTarget> v;
  // K-7: installed plugins inside a Junction are targets of their own.
  const auto inside = [&v](const PluginState& st, ObjectId owner, int slot) {
    if (st.type != "gl.patcher" && st.type != "gl.patcherfx") return;
    // (Runs every frame: only a graph that names an installed plugin is worth reading.)
    bool any = false;
    for (const char* prefix : {"vst3:", "clap:", "vst2:", "au:", "lv2:"}) any = any || st.data.find(prefix) != std::string::npos;
    if (!any) return;
    for (const packs::modulation::JNode& n : packs::modulation::junctionOf(st).nodes)
      if (isHostedType(n.plugin.type)) v.push_back({owner, slot, n.id});
  };
  for (const auto& c : s.channels) {
    if (isHostedType(c.plugin.type)) v.push_back({c.id, -1});
    inside(c.plugin, c.id, -1);
  }
  for (const auto& m : s.mixer)
    for (size_t k = 0; k < m.slots.size(); ++k) {
      if (isHostedType(m.slots[k].plugin.type)) v.push_back({m.id, static_cast<int>(k)});
      inside(m.slots[k].plugin, m.id, static_cast<int>(k));
    }
  return v;
}

// Target key -> state serial of the history step the plugin's own latest edits made (its
// interface's parameter gestures, read-back values, captured state).
std::map<uint64_t, uint64_t> gOwnStep;
// K-112c: target key -> the parameter last changed in the plugin's own interface or a generic row.
std::map<uint64_t, int> gLastTouched;

// Takes a change the plugin reported (its state, its values read back) into the song:
//  - right after the plugin's own edits (nothing else edited, undone or redone since): into
//    that same undo step, so one gesture in its interface stays one undo step;
//  - while nothing was edited since an undo / redo, and only shortly after it (K-141): without a
//    step of its own (the plugin only follows what the undo / redo restored; a new step would
//    throw the redo history away). A change made in its window later is the user's: a step;
//  - otherwise as an undo step of its own.
void takeOver(App& a, const PluginTarget& t, const PluginState& ns, const char* label, uint64_t mergeKey) {
  const uint64_t serial = a.doc.history().stateSerial();
  auto own = gOwnStep.find(t.key());
  if (own != gOwnStep.end() && own->second == serial) {
    a.doc.amendStep(serial, [&] { setPluginState(a, t, ns, label); });
  } else if (a.doc.moveSerial() != 0 && a.doc.moveSerial() == serial && a.now - undoui::lastMoveAt() < undoui::kFollowSeconds) {
    a.doc.patchSong([&](Song& s) {
      if (t.isChannel()) {
        if (Channel* c = s.channel(t.owner)) {
          if (t.node) packs::modulation::junctionSetNodeState(c->plugin, t.node, ns);
          else c->plugin = ns;
        }
      } else if (MixerTrack* m = s.mixerTrack(t.owner); m && t.slot < static_cast<int>(m->slots.size())) {
        if (t.node) packs::modulation::junctionSetNodeState(m->slots[static_cast<size_t>(t.slot)].plugin, t.node, ns);
        else m->slots[static_cast<size_t>(t.slot)].plugin = ns;
      }
    });
    return;
  } else {
    setPluginState(a, t, ns, label, mergeKey);
  }
  gOwnStep[t.key()] = a.doc.history().stateSerial();
}

// Stores captured plugin state in the song (see takeOver).
void storeState(App& a, const PluginTarget& t, const std::string& data) {
  const PluginState* st = t.state(a.doc);
  if (!st || st->data == data) return;
  PluginState ns = *st;
  ns.data = data;
  takeOver(a, t, ns, "plugin state", t.key() ^ 0x7374617465ull);
}

std::map<uint64_t, double> gCaptureDue;  // target key → time of the pending state capture

// k078-collabplug: in a collaborative project a plugin's state is written to the project only from
// the computer where someone works in the plugin: a collaborator's parameter edits make the plugin
// "dirty" on every computer, and writing those captures back would overwrite a state someone else
// just wrote. A plugin is touched here by an edit in its interface, a program or preset chosen here,
// or the pointer over (or the keyboard in) its interface; for kTouchSec after the last touch its
// state is written as it changes, read every kIdleCheckSec while it is open (plugins that change
// their state without telling), once more when its interface closes and once when the touch ends.
struct CollabTouch {
  double at = -1;        // last touch
  double checked = -1;   // last idle read
  bool dirty = false;    // touched since the last write
  bool open = false;     // its interface was open last frame
};
std::map<uint64_t, CollabTouch> gTouch;
constexpr double kTouchSec = 3.0, kIdleCheckSec = 1.5;
void touchHere(App& a, const PluginTarget& t) {
  CollabTouch& c = gTouch[t.key()];
  c.at = a.now;
  c.dirty = true;
}
// K-688: plugins whose values an undo or redo made here has just changed: their state follows it once, without a step
// of its own (takeOver). Else the project would keep a state from before the undo, when a collaborator's computer
// had written that, and open with the undone values.
std::set<uint64_t> gFollowsUndo;
bool justUndoneHere(App& a) {
  return a.doc.moveSerial() != 0 && a.doc.moveSerial() == a.doc.history().stateSerial() && a.now - undoui::lastMoveAt() < undoui::kFollowSeconds;
}
// May this computer write the plugin's state into the project now?
bool mayStore(App& a, const PluginTarget& t) {
  if (!collabui::active(a)) return true;
  auto it = gTouch.find(t.key());
  return it != gTouch.end() && it->second.dirty;
}
// 0.7.8: a plugin whose state took longer than a frame to read is not read after each edit any more
// (it held the interface every time); saving, reloading and closing still read it.
SlowCallGate gSlowState;
// K-472 V3: since when each plugin's stored state is behind its last reported change (versions and the live copy's
// sidecar name them); its slow plugins' timed capture (StateFreshness: once per 60 s, idle only, <= 50 ms).
StateFreshness gFresh;
double gLastInput = 0;
int64_t unixNowHosted() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

}  // namespace

std::string hostedTargetName(App& a, const PluginTarget& t) { return targetName(a, t); }

namespace {
bool gRecordDraws = false;
std::vector<std::string> gDraws;
void recordDraw(const char* what) {
  if (gRecordDraws && gDraws.size() < 256) gDraws.push_back(std::to_string(ImGui::GetFrameCount()) + " " + what);
}
}  // namespace
void devRecordHostedDraws(bool on) {
  gRecordDraws = on;
  gDraws.clear();
}
std::vector<std::string> devTakeHostedDraws() {
  std::vector<std::string> v;
  v.swap(gDraws);
  return v;
}

bool hostedLoading(App& a, const PluginTarget& t) {
  const PluginState* st = t.state(a.doc);
  return st && isHostedType(st->type) && findPlugin(st->type) && a.enginePending() && !hostedInstanceFor(a, t);
}

bool hostedTargetOf(App& a, const void* backend, PluginTarget& out) {
  if (!backend) return false;
  for (const PluginTarget& t : hostedTargets(a.doc.song()))
    if (host::HostedInstance* hi = hostedInstanceFor(a, t); hi && hi->backend() == backend) {
      out = t;
      return true;
    }
  return false;
}

namespace {
void (*gRunLoopGlBracket)(bool) = nullptr;
}
void setRunLoopGlBracket(void (*bracket)(bool enter)) { gRunLoopGlBracket = bracket; }

// ---------------------------------------------------------------- per-frame sync

// ---------------------------------------------------------------- window policy (K-112)

namespace {
struct PolicyRun {
  PluginWindowPolicy p;
  bool fresh = false;  // set since the last pump
  bool managed = false;
  ObjectId channel = kNoId, mixer = kNoId;
  std::set<uint64_t> open;  // windows open at the last pump
};
PolicyRun& policyRun() {
  static PolicyRun r;
  return r;
}

// Installed plugins put on a track by an edit made here (Document::onPluginPlaced: never undo,
// redo or a collaborator's edit), waiting for their instance so their window can open.
struct Placed {
  PluginTarget t;
  std::string type;
  int frames = 0;
};
std::vector<Placed>& placedQueue() {
  static std::vector<Placed> q;
  return q;
}

void applyWindowPolicy(App& a) {
  PolicyRun& R = policyRun();
  const bool managed = R.fresh && R.p.managed;
  R.fresh = false;
  if (!managed) {
    if (R.managed)  // the layout that ran them went: every window it set aside comes back
      for (const PluginTarget& t : openHostedEditorTargets()) setHostedEditorHidden(t, false, kHideAny);
    R = PolicyRun{};
    placedQueue().clear();
    return;
  }
  const bool first = !R.managed;
  R.managed = true;
  // Open on load: an installed plugin put on a track here opens its window once its instance runs
  // (given up after about two seconds, or when the slot holds something else by then).
  auto& q = placedQueue();
  for (auto it = q.begin(); it != q.end();) {
    const PluginState* st = it->t.state(a.doc);
    if (!R.p.openOnLoad || !st || st->type != it->type || hostedEditorOpen(it->t) || ++it->frames > 120) {
      it = q.erase(it);
    } else if (hostedInstanceFor(a, it->t)) {
      openHostedEditor(a, it->t);
      it = q.erase(it);
    } else {
      ++it;
    }
  }
  // One window at a time: a window that opened closes the others.
  const std::vector<PluginTarget> open = openHostedEditorTargets();
  std::set<uint64_t> openKeys;
  const PluginTarget* newest = nullptr;
  for (const PluginTarget& t : open) {
    openKeys.insert(t.key());
    if (!R.open.count(t.key())) newest = &t;
  }
  if (!R.p.several && newest && open.size() > 1) {
    const PluginTarget keep = *newest;
    for (const PluginTarget& t : open)
      if (t.key() != keep.key()) closeHostedEditor(a, t, "another plugin window opened (one window at a time)");
    openKeys = {keep.key()};
  }
  R.open = std::move(openKeys);
  // Only the selected track's windows: when the selection changes, the others step aside and the
  // selected track's come back. A window opened meanwhile stays until the selection changes.
  if (R.p.selectedOnly) {
    if (first || R.p.channel != R.channel || R.p.mixer != R.mixer)
      for (const PluginTarget& t : openHostedEditorTargets()) {
        const bool mine = t.isChannel() ? t.owner == R.p.channel : t.owner == R.p.mixer;
        setHostedEditorHidden(t, !mine, kHideTrack);
      }
  } else {
    for (const PluginTarget& t : openHostedEditorTargets()) setHostedEditorHidden(t, false, kHideTrack);
  }
  R.channel = R.p.channel, R.mixer = R.p.mixer;
}
}  // namespace

bool pluginWindowPolicyManaged() { return policyRun().managed; }

namespace {
std::set<uint64_t> gNotResponding;  // targets whose plugin was said to be not responding
}  // namespace

void pumpPluginTimers(App& a) {
#if !defined(__APPLE__) && !defined(_WIN32)  // X11 (Linux, the BSDs)
  if (gRunLoopGlBracket) gRunLoopGlBracket(true);
  vst3::runLoop()->pump();
  if (gRunLoopGlBracket) gRunLoopGlBracket(false);
#endif
  hostedui::tickEditorTimers(a);
}

void pumpHostedPlugins(App& a) {
  if (!a.doc.onPluginPlaced)  // K-112: plugins put on a track here (the window policy's "open on load")
    a.doc.onPluginPlaced = [&a](ObjectId owner, int slot, const std::string& type) {
      if (!isHostedType(type) || !policyRun().managed) return;
      const bool opens = a.autoOpens(type, "");  // K-289: not when dropped on a mixer track
      if (std::getenv("GRIDLINE_DEV_PLUGIN_WINDOWS")) std::fprintf(stderr, "[plugin-window] placed | %s: %s\n", type.c_str(), opens ? "opens" : "stays closed");
      if (opens) placedQueue().push_back(Placed{PluginTarget{owner, slot}, type, 0});
    };
#if !defined(__APPLE__) && !defined(_WIN32)  // X11 (Linux, the BSDs)
  if (gRunLoopGlBracket) gRunLoopGlBracket(true);
  vst3::runLoop()->pump();
  if (gRunLoopGlBracket) gRunLoopGlBracket(false);
#endif
  hostedui::pluginWindowsIdle(a);
  applyWindowPolicy(a);
  // Hosted plugin slots, listed again only when the project changes (J-25:
  // projects with hundreds of mixer slots).
  static std::vector<PluginTarget> targetCache;
  static uint64_t targetRev = ~0ull;
  if (targetRev != a.doc.revision()) {
    targetRev = a.doc.revision();
    targetCache = hostedTargets(a.doc.song());
  }
  const std::vector<PluginTarget> targets = targetCache;  // copy: the loop may edit the song
  const bool collab = collabui::active(a);
  if (collab)
    if (auto* session = collabui::session(a))
      for (const ObjectId owner : session->takeUndonePlugins())
        for (const PluginTarget& t : targets)
          if (t.owner == owner) {
            gFollowsUndo.insert(t.key());
            gCaptureDue.emplace(t.key(), a.now + 0.4);
          }
  bool idleRead = false;
  for (const PluginTarget& t : targets) {
    host::HostedInstance* hi = hostedInstanceFor(a, t);
    if (!hi) continue;
    host::UiUpdate u;
    hi->pumpUi(u);
    if (u.crashed) {
      gNotResponding.erase(t.key());
      const host::HostedClass& cls = hi->hostedClass();
      std::fprintf(stderr, "[plugin] %s: crashed (%s)\n", cls.name.c_str(), hi->crashReason().c_str());
      closeHostedEditor(a, t);
      // K-473 S6: its own process ended (Gridline went on): recorded in its health history and counted
      // for this session. Nothing is turned off by itself: from the third time the notice offers it.
      if (hi->sandboxed()) host::health::noteSandboxCrash(cls.type, cls.name, cls.version, std::string());
      if (hi->sandboxed() && host::health::offerTurnOff(cls.type)) {
        char msg[400];
        std::snprintf(msg, sizeof msg, "%s",
                      i18n::pluralf(host::health::sessionCrashes(cls.type), "%s stopped again (%d time this session). It is silenced: reload it, or turn it off for now, from its plugin window.",
                                    "%s stopped again (%d times this session). It is silenced: reload it, or turn it off for now, from its plugin window.", cls.name.c_str(),
                                    host::health::sessionCrashes(cls.type)).c_str());
        a.notify(msg, true);
      } else {
        a.notify(cls.name + " crashed (" + hi->crashReason() + "). It is silenced; reload it from its plugin window.", true);
      }
      continue;
    }
    // A plugin in its own process that stops answering (its interface thread busy or stuck): said once,
    // and again when it answers. Gridline never waits for it meanwhile (Backend::notResponding).
    if (const bool stuck = hi->backend()->notResponding(); !hi->crashed() && stuck != (gNotResponding.count(t.key()) > 0)) {
      if (stuck) {
        gNotResponding.insert(t.key());
        a.notify(hi->hostedClass().name + ": " + i18n::tr("not responding. Gridline goes on without it; it is stopped if it does not answer soon."), true);
      } else {
        gNotResponding.erase(t.key());
        a.notify(hi->hostedClass().name + ": " + i18n::tr("responding again."));
      }
      std::fprintf(stderr, "[plugin] %s: %s\n", hi->hostedClass().name.c_str(), stuck ? "not responding" : "responding again");
      devsig::reach(stuck ? "plugin-not-responding" : "plugin-responding-again");  // dev checks (waitfor)
    }
    if (t.node) {  // K-7: a module's values live in the Junction's data
      if (const PluginState* st = !u.edits.empty() ? t.state(a.doc) : nullptr) {
        PluginState ns = *st;
        for (const auto& e : u.edits)
          if (e.index >= 0 && static_cast<size_t>(e.index) < ns.params.size()) ns.params[static_cast<size_t>(e.index)] = static_cast<float>(e.value);
        setPluginState(a, t, ns, "plugin parameters", t.key() ^ 0x706172616d73ull);
      }
    } else {
      for (const auto& e : u.edits) a.doc.setParam(t.pid(e.index), e.value, true);
    }
    if (!u.edits.empty()) {
      gOwnStep[t.key()] = a.doc.history().stateSerial();
      gLastTouched[t.key()] = u.edits.back().index;
    }
    if (collab) {  // k078-collabplug: who works in this plugin, and its state from here
      const bool open = hostedEditorOpen(t);
      if (!u.edits.empty() || (open && hostedEditorEngaged(t))) touchHere(a, t);
      auto it = gTouch.find(t.key());
      if (it != gTouch.end()) {
        CollabTouch& c = it->second;
        const bool closed = c.open && !open, stale = a.now - c.at >= kTouchSec;
        const bool idle = open && !stale && a.now - c.checked >= kIdleCheckSec && !idleRead;
        if (c.dirty && (closed || stale || idle) && !gSlowState.slow(t.key())) {
          std::string data;
          if (idle) idleRead = true;  // one plugin read per frame
          c.checked = a.now;
          if (hi->captureState(data)) storeState(a, t, data);
          if (stale || closed) c.dirty = false;
        }
        c.open = open;
        if (!c.dirty && stale && !open) gTouch.erase(it);
      }
    }
    if (u.gestureEnd) a.doc.endGesture();
    if (u.readback) {
      const PluginState* st = t.state(a.doc);
      if (st && st->params != u.values) {
        PluginState ns = *st;
        ns.params = u.values;
        normalizePluginState(ns);
        takeOver(a, t, ns, "plugin parameters", t.key() ^ 0x706172616d73ull);
      }
    }
    if (u.captureState && mayStore(a, t)) gFresh.changed(t.key(), unixNowHosted());  // K-472 V3: behind until read
    if (u.captureState && !gCaptureDue.count(t.key()) && mayStore(a, t)) gCaptureDue[t.key()] = a.now + 0.4;
  }
  for (auto it = gCaptureDue.begin(); it != gCaptureDue.end();) {
    if (a.now < it->second) {
      ++it;
      continue;
    }
    for (const PluginTarget& t : targets)
      if (t.key() == it->first)
        if (host::HostedInstance* hi = mayStore(a, t) || (gFollowsUndo.count(t.key()) && justUndoneHere(a)) ? hostedInstanceFor(a, t) : nullptr) {
          std::string data;
          bool got = false;
          double ms = 0;
          if (gSlowState.run(t.key(), [&] { got = hi->captureState(data); }, &ms) && gSlowState.slow(t.key())) {
            std::fprintf(stderr, "plugin state: %s took %.0f ms to give its state; it is read when saving from now on\n", hi->hostedClass().name.c_str(), ms);
            a.notify(hi->hostedClass().name + ": " + i18n::tr("slow to give its state, so Gridline reads it when saving, not after each edit."), false);
          }
          if (got) {
            storeState(a, t, data);
            gFresh.stored(t.key());
          }
        }
    gFollowsUndo.erase(it->first);
    it = gCaptureDue.erase(it);
  }
  // K-472 V3: a slow plugin (read only on Save) behind its last change: a timed read at most once a minute, only
  // while nothing goes on (no input for 2 s, transport stopped, its interface closed); over 50 ms: save-only again.
  if (ImGui::GetCurrentContext()) {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.MouseDelta.x != 0 || io.MouseDelta.y != 0 || ImGui::IsAnyMouseDown() || io.MouseWheel != 0) gLastInput = a.now;
    const double keyAgo = ImGui::GetTime() - GImGui->LastKeyboardKeyPressTime;
    const double idleFor = std::min(a.now - gLastInput, keyAgo >= 0 ? keyAgo : 1e9);
    for (const PluginTarget& t : targets) {
      if (!gSlowState.slow(t.key()) || !mayStore(a, t)) continue;
      if (!gFresh.idleCaptureDue(t.key(), a.now, idleFor, a.engine.playing(), hostedEditorOpen(t))) continue;
      host::HostedInstance* hi = hostedInstanceFor(a, t);
      if (!hi) continue;
      std::string data;
      const auto t0 = std::chrono::steady_clock::now();
      const bool got = hi->captureState(data);
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      gFresh.idleCaptured(t.key(), a.now, ms);
      if (got) {
        storeState(a, t, data);
        gFresh.stored(t.key());
      }
      std::fprintf(stderr, "plugin state: %s read while idle in %.0f ms%s\n", hi->hostedClass().name.c_str(), ms,
                   gFresh.saveOnly(t.key()) ? " (too slow: read on save only)" : "");
      break;  // one a frame
    }
  }
}

std::vector<StaleState> staleHostedStates(App& a) {
  std::vector<StaleState> v;
  const std::vector<PluginTarget> targets = hostedTargets(a.doc.song());
  for (const auto& [key, since] : gFresh.stale())
    for (const PluginTarget& t : targets)
      if (t.key() == key) {
        v.push_back({targetName(a, t), since});
        break;
      }
  return v;
}

void captureHostedStates(App& a) {
  crash::BusyScope busy("reading plugin states", 120);
  for (const PluginTarget& t : hostedTargets(a.doc.song()))
    if (host::HostedInstance* hi = mayStore(a, t) ? hostedInstanceFor(a, t) : nullptr) {  // (a collaborator's state stays theirs)
      std::string data;
      if (hi->captureState(data)) {
        storeState(a, t, data);
        gFresh.stored(t.key());
      }
    }
  gCaptureDue.clear();
  araui::captureArchives(a);  // K-91: ARA plug-ins' edits of audio clips
}

PluginState livePluginState(App& a, const PluginTarget& t) {
  const PluginState* st = t.state(a.doc);
  if (!st) return {};
  if (isHostedType(st->type))
    if (host::HostedInstance* hi = hostedInstanceFor(a, t); hi && !hi->crashed()) {
      crash::BusyScope busy("reading a plugin's state", 120);
      std::string data;
      if (hi->captureState(data) && !data.empty()) {
        touchHere(a, t);  // k078-collabplug: a preset saved here is work in the plugin here
        storeState(a, t, data);
        gFresh.stored(t.key());
        gCaptureDue.erase(t.key());
      }
    }
  st = t.state(a.doc);
  return st ? *st : PluginState{};
}

void hostedHeaderName(const PluginState& st, std::string& name, std::string& format) {
  std::string fmt, uid;
  host::splitType(st.type, fmt, uid);
  format = fmt == "vst3" ? "VST3" : fmt == "clap" ? "CLAP" : fmt == "vst2" ? "VST2" : fmt == "au" ? "AU" : fmt == "lv2" ? "LV2" : "";
  if (format.empty())
    if (const host::Format* f = host::findFormat(fmt)) format = f->label;
  if (const PluginInfo* info = findPlugin(st.type)) {
    name = info->name;
    return;
  }
  const host::ident::Identity id = host::xformat::savedIdentity(st);
  name = !id.name.empty() ? id.name : uid.empty() ? st.type : uid;
}

bool selectHostedProgram(App& a, const PluginTarget& t, int index) {
  host::HostedInstance* hi = hostedInstanceFor(a, t);
  if (!hi || index < 0 || index >= hi->programCount()) return false;
  touchHere(a, t);  // k078-collabplug: chosen here, so its new state is written from here
  return hi->selectProgram(index);
}

void hostedui::collabFlushStates(App& a) {
  for (const PluginTarget& t : hostedTargets(a.doc.song())) {
    if (!mayStore(a, t)) continue;
    if (host::HostedInstance* hi = hostedInstanceFor(a, t); hi && !gSlowState.slow(t.key())) {
      std::string data;
      if (hi->captureState(data)) {
        storeState(a, t, data);
        gFresh.stored(t.key());
      }
    }
    gCaptureDue.erase(t.key());
  }
}

void hostedui::collabTouch(App& a, const PluginTarget& t) { touchHere(a, t); }

void hostedui::flushDueStates(App& a) {
  if (gCaptureDue.empty()) return;
  for (const PluginTarget& t : hostedTargets(a.doc.song())) {
    if (!gCaptureDue.count(t.key())) continue;
    if (host::HostedInstance* hi = mayStore(a, t) ? hostedInstanceFor(a, t) : nullptr; hi && !gSlowState.slow(t.key())) {
      std::string data;
      if (hi->captureState(data)) storeState(a, t, data);
    }
    gCaptureDue.erase(t.key());
  }
}

void turnOffForNow(App& a, const std::string& type) {
  changeHostedPlacement(a, type, [&] { host::setPluginDisabled(type, true); });
  a.notify(i18n::tr("Turned off for now: Plugin Manager turns it back on. Your projects keep its settings."));
}

void reloadHostedPlugin(App& a, const PluginTarget& t) {
  host::HostedInstance* hi = hostedInstanceFor(a, t);
  if (!hi) return;
  gSlowState.reset(t.key());  // a fresh instance gets another chance
  closeHostedEditor(a, t);
  if (!hi->crashed() && mayStore(a, t)) {  // keep what it has now
    std::string data;
    if (hi->captureState(data)) storeState(a, t, data);
  }
  hi->requestReload();
  a.syncEngine();
}

void setHostedSandbox(App& a, const std::string& typeRef, bool on) {
  const std::string type = typeRef;  // the caller's string may belong to a window this closes
  if (!on && host::blocksNetwork(type)) return;  // K-437: a plugin kept off the internet stays in the sandbox
  if (host::runsInSandbox(type) == on) return;
  captureHostedStates(a);  // the new instance starts from the current state
  for (const PluginTarget& t : hostedTargets(a.doc.song())) {
    const PluginState* st = t.state(a.doc);
    if (st && st->type == type && hostedEditorOpen(t)) {
      const bool wasChain = hostedui::isChainEmbedded(t);
      closeHostedEditor(a, t);
      if (!wasChain) hostedui::reopenLater(t);  // standalone window reopens; chain-only embed settles into compact card or re-embeds inline
    }
  }
  host::setRunInSandbox(type, on);
  if (!on && host::pluginPrefs().autoSandbox.count(type)) {  // K-473: moved there after a crash: back inside, kept there
    host::setAutoSandbox(type, false);
    host::health::clearMoved(type);
  }
  a.syncEngine();
}

void changeHostedPlacement(App& a, const std::string& typeRef, const std::function<void()>& change) {
  const std::string type = typeRef;
  captureHostedStates(a);  // a new instance (or the placeholder) starts from the current state
  for (const PluginTarget& t : hostedTargets(a.doc.song())) {
    const PluginState* st = t.state(a.doc);
    if (st && st->type == type && hostedEditorOpen(t)) {
      const bool wasChain = hostedui::isChainEmbedded(t);
      closeHostedEditor(a, t);
      if (!wasChain) hostedui::reopenLater(t);
    }
  }
  change();
  a.syncEngine();
}

void setHostedNetAccess(App& a, const std::vector<std::string>& typesRef, host::NetAccess access) {
  const std::vector<std::string> types = typesRef;  // (the caller's list may belong to a window this closes)
  std::set<std::string> changing;
  for (const std::string& type : types)
    if (host::netAccess(type) != access) changing.insert(type);
  if (changing.empty()) return;
  captureHostedStates(a);  // the new instances start from the current state
  for (const PluginTarget& t : hostedTargets(a.doc.song())) {
    const PluginState* st = t.state(a.doc);
    if (st && changing.count(st->type) && hostedEditorOpen(t)) {
      closeHostedEditor(a, t);
      hostedui::reopenLater(t);  // the new instance shows its interface again
    }
  }
  host::setNetAccess(std::vector<std::string>(changing.begin(), changing.end()), access);
  a.syncEngine();
}

int hostedNetworkGuard(App& a, const std::vector<std::string>& types) {
  for (const PluginTarget& t : hostedTargets(a.doc.song())) {
    const PluginState* st = t.state(a.doc);
    if (!st || std::find(types.begin(), types.end(), st->type) == types.end()) continue;
    if (host::HostedInstance* hi = hostedInstanceFor(a, t); hi && hi->networkBlocked() && !hi->crashed()) return hi->backend()->networkGuard();
  }
  return 0;
}

std::vector<std::string> pluginFormatsOf(const std::string& type) {
  std::vector<std::string> out;
  const std::shared_ptr<const host::GroupSnapshot> s = host::pluginGroups();
  if (s)
    if (auto it = s->groupOf.find(type); it != s->groupOf.end() && it->second < s->groups.size())
      for (size_t m : s->groups[it->second].members) out.push_back(s->items[m].type);
  if (std::find(out.begin(), out.end(), type) == out.end()) out.push_back(type);
  return out;
}

const char* netBlockUnavailableReason() {
  if (host::networkBlockAvailable()) return nullptr;
#if defined(_WIN32)
  return i18n::N_("Not available on Windows yet: blocking one plugin needs administrator rights there.");
#else
  return i18n::N_("Not available on this system: blocking one plugin needs administrator rights here.");
#endif
}

const char* netGuardText(int guard) {
  switch (guard) {
    case host::kNetSeatbelt: return i18n::N_("The system's sandbox, applied to the plugin's own process.");
    case host::kNetNamespace: return i18n::N_("A private network space for the plugin's own process, with no way out.");
    case host::kNetSeccomp: return i18n::N_("A system filter that refuses internet connections to the plugin's own process.");
    default: return i18n::N_("Not blocked.");
  }
}

void hostedui::internetAccess(App& a, const std::vector<std::string>& types, const std::string& name, int guard, float width) {
  const auto& P = pal();
  if (types.empty()) return;
  const char* unavailable = netBlockUnavailableReason();
  const host::NetAccess access = host::netAccess(types.front());
  bool mixed = false;
  for (const std::string& t : types) mixed = mixed || host::netAccess(t) != access;
  auto wrapped = [&](ImU32 col, const char* text) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    ImGui::TextColored(theme::vec(col), "%s", text);
    ImGui::PopTextWrapPos();
  };
  char line[512];
  // The saved choice. Where blocking is not possible it can only be switched off.
  static const char* const kChoices[] = {i18n::N_("Allowed"), i18n::N_("Blocked")};
  static const char* const kHints[] = {i18n::N_("The plugin may connect to the internet"),
                                       i18n::N_("The plugin runs in a sandbox that cannot connect to the internet")};
  int choice = access == host::NetAccess::Allowed ? 0 : 1;
  ImGui::BeginDisabled(unavailable != nullptr && access == host::NetAccess::Allowed);
  if (ui::Segmented("##netaccess", kChoices, 2, &choice, 0, 0, kHints))
    setHostedNetAccess(a, types, choice == 0 ? host::NetAccess::Allowed : host::NetAccess::Blocked);
  ImGui::EndDisabled();
  if (mixed) {
    ImGui::SameLine(0, 8);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("(some formats differ)"));
  }
  ImGui::Dummy(ImVec2(0, 2));
  switch (access) {
    case host::NetAccess::Allowed:
      std::snprintf(line, sizeof line, i18n::tr("%s can connect to the internet."), name.c_str());
      wrapped(P.textDim, line);
      break;
    case host::NetAccess::Blocked:
      std::snprintf(line, sizeof line, i18n::tr("%s cannot connect to the internet. Gridline itself still can."), name.c_str());
      wrapped(P.text, line);
      if (guard != host::kNetOpen) wrapped(P.textDim, i18n::tr(netGuardText(guard)));
      wrapped(P.textFaint, i18n::tr("This system does not report the plugin's attempts to connect."));
      break;
    case host::NetAccess::AllowedUntilClose:
      std::snprintf(line, sizeof line, i18n::tr("%s may connect until Gridline closes, then it is blocked again."), name.c_str());
      wrapped(theme::lit(P.hot), line);
      break;
  }
  if (access == host::NetAccess::Blocked) {
    if (ui::TextButton("Allow until Gridline closes", false, 0,
                       "For signing in or activating a licence: the plugin may connect until Gridline closes, then it is blocked again"))
      setHostedNetAccess(a, types, host::NetAccess::AllowedUntilClose);
  } else if (access == host::NetAccess::AllowedUntilClose) {
    if (ui::TextButton("Block it again now", false, 0, "Blocks the plugin's internet access again without waiting for Gridline to close"))
      setHostedNetAccess(a, types, host::NetAccess::Blocked);
  }
  if (unavailable) wrapped(P.textDim, i18n::tr(unavailable));
  ImGui::Dummy(ImVec2(0, 2));
  ImGui::PushFont(a.fontRegular, theme::kFontLabel);
  wrapped(P.textFaint, i18n::tr("Plugins that sign in or check a licence online may not work while blocked: allow it until Gridline closes to activate it."));
  wrapped(P.textFaint, i18n::tr("Not covered: licence managers and other programs that run on their own. This is a privacy setting, not protection against harmful plugins."));
  ImGui::PopFont();
}

// ---------------------------------------------------------------- generic editor

namespace {

// One parameter row: name left, value bar with the plugin's own value text.
void paramRow(App& a, const PluginTarget& t, host::HostedInstance* hi, int k, const ParamDesc& d, float width) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  ParamId pid = t.pid(k);
  double val = getParam(s, pid).value_or(d.def);
  ImGui::PushID(k);
  const float h = 22, nameW = std::min(220.0f, width * 0.38f), barW = width - nameW - 8;
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  theme::textEllipsis(dl, a.fontRegular, 12.0f, ImVec2(p.x + 2, p.y + 4), nameW - 6, P.textDim, d.name.c_str());
  ImVec2 b0(p.x + nameW, p.y), b1(p.x + nameW + barW, p.y + h);
  ImGui::SetCursorScreenPos(b0);
  ImGui::InvisibleButton("##bar", ImVec2(barW, h));
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  const ImGuiID barId = ImGui::GetItemID();
  // K-446: the value automation, a link or an LFO moves (held, until the pointer moves it).
  if (double live = 0; ui::LiveParamValue(barId, pid, live)) val = d.clamp(live);
  const double n0 = d.toNormalized(val);
  if (ImGui::IsItemClicked() && (ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeySuper)) {
    a.doc.setParam(pid, d.def, false);
  } else if (d.kind == ParamKind::Toggle) {
    if (ImGui::IsItemClicked()) a.doc.setParam(pid, val >= 0.5 ? 0.0 : 1.0, false);
  } else if (d.kind == ParamKind::Choice) {
    if (ImGui::IsItemClicked()) ImGui::OpenPopup("##choices");
  } else if (act) {
    float fine = ImGui::GetIO().KeyShift ? 0.1f : 1.0f;
    float dx = ImGui::GetIO().MouseDelta.x;
    if (dx != 0) {
      a.doc.setParam(pid, d.fromNormalized(std::clamp(n0 + dx / barW * fine, 0.0, 1.0)), true);
      ui::NoteHeldEdit(barId);
    }
  }
  if (ImGui::IsItemDeactivated()) a.doc.endGesture();
  if (ImGui::IsItemActivated()) gLastTouched[t.key()] = k;
  if (ImGui::BeginPopupContextItem("##ctx")) {  // controller link, then reset, type a value, MIDI link, automation clip…
    knobContextMenu(a, pid);  // (0.7.8: with its Modulate submenu)
    ImGui::EndPopup();
  }
  if (hov && ImGui::GetIO().MouseWheel != 0 && d.kind == ParamKind::Continuous) {
    a.doc.setParam(pid, d.fromNormalized(std::clamp(n0 + ImGui::GetIO().MouseWheel * 0.01, 0.0, 1.0)), true);
    a.doc.endGesture();
  }
  if (ImGui::BeginPopup("##choices")) {
    for (size_t c = 0; c < d.choices.size(); ++c)
      if (ImGui::Selectable(d.choices[c].c_str(), static_cast<int>(std::lround(val)) == static_cast<int>(c)))
        a.doc.setParam(pid, static_cast<double>(c), false);
    ImGui::EndPopup();
  }
  dl->AddRectFilled(b0, b1, hov || act ? P.surface700 : theme::mix(P.surface800, P.surface700, 0.5f), 4);
  const float n = static_cast<float>(d.toNormalized(val));
  if (d.kind == ParamKind::Toggle) {
    ui::Led(dl, ImVec2(b0.x + 10, b0.y + h * 0.5f), 4, val >= 0.5);
  } else {
    float xv = b0.x + barW * n;
    dl->AddRectFilled(ImVec2(b0.x, b1.y - 3), ImVec2(std::max(b0.x + 1, xv), b1.y - 1), P.accent, 1);
    if (d.kind == ParamKind::Continuous) dl->AddLine(ImVec2(xv, b0.y + 3), ImVec2(xv, b1.y - 1), P.paper, 2);
  }
  std::string text = hi ? hi->paramText(k, static_cast<float>(val)) : std::string();
  if (text.empty()) text = d.format(val);
  if (!d.unit.empty() && d.kind == ParamKind::Continuous && text.find(d.unit) == std::string::npos) text += " " + d.unit;
  theme::textEllipsis(dl, a.fontMono, 10.5f, ImVec2(b0.x + (d.kind == ParamKind::Toggle ? 20 : 7), b0.y + 5), barW - 14, P.text,
                      text.c_str());
  ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h + 3));
  ImGui::Dummy(ImVec2(width, 0));
  ImGui::PopID();
}

// Mixer tracks no channel output and no effect uses yet.
bool trackFree(const Song& s, const MixerTrack& m) {
  if (m.id == s.masterId()) return false;
  for (const auto& c : s.channels) {
    if (c.mixerTrack == m.id) return false;
    for (ObjectId x : c.auxOuts)
      if (x == m.id) return false;
  }
  for (const auto& sl : m.slots)
    if (!sl.plugin.empty()) return false;
  return true;
}

// Extra outputs of a multi-output instrument → mixer tracks.
void outputsSection(App& a, const PluginTarget& t, const host::HostedClass& cls, float width) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  const Channel* ch = s.channel(t.owner);
  if (!ch) return;
  pui::beginSection("OUTPUTS", width);
  ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Output 1 plays through the channel. Send the other outputs to mixer tracks:"));
  const size_t n = cls.auxOutputs.size();
  for (size_t k = 0; k < n; ++k) {
    ImGui::PushID(static_cast<int>(k));
    ObjectId cur = k < ch->auxOuts.size() ? ch->auxOuts[k] : kNoId;
    const int mi = cur == kNoId ? -1 : s.mixerIndex(cur);
    std::string label = mi < 0 ? std::string("(not used)") : mixerTrackName(s, static_cast<size_t>(mi));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(theme::fitText(cls.auxOutputs[k].c_str(), 160));
    ImGui::SameLine(170);
    if (ui::BeginCombo("##out", label.c_str(), std::min(220.0f, width - 190))) {
      auto pick = [&](ObjectId id) {
        a.doc.editChannel(t.owner, "route plugin output", [k, id](Channel& c) {
          if (c.auxOuts.size() <= k) c.auxOuts.resize(k + 1, kNoId);
          c.auxOuts[k] = id;
          while (!c.auxOuts.empty() && c.auxOuts.back() == kNoId) c.auxOuts.pop_back();
        });
      };
      if (ImGui::Selectable(i18n::tr("(not used)"), cur == kNoId)) pick(kNoId);
      for (size_t m = 1; m < s.mixer.size(); ++m)
        if (ImGui::Selectable((mixerTrackName(s, m) + "##m" + std::to_string(m)).c_str(), s.mixer[m].id == cur)) pick(s.mixer[m].id);
      ImGui::EndCombo();
    }
    ImGui::PopID();
  }
  if (ui::TextButton("Send outputs to free mixer tracks", false, 0, "Routes every extra output to its own unused mixer track and names the track")) {
    a.doc.editSong("route plugin outputs", [&](Song& song) {
      Channel* c = song.channel(t.owner);
      if (!c) return;
      c->auxOuts.assign(n, kNoId);
      size_t next = 1;
      for (size_t k = 0; k < n; ++k) {
        while (next < song.mixer.size() && !trackFree(song, song.mixer[next])) ++next;
        if (next >= song.mixer.size()) break;
        MixerTrack& m = song.mixer[next];
        c->auxOuts[k] = m.id;
        m.name = c->name + " " + cls.auxOutputs[k];
        ++next;
      }
    });
  }
  pui::endSection();
}

}  // namespace

void hostedParamRow(App& a, const PluginTarget& t, int k, float width) {
  const PluginState* st = t.state(a.doc);
  const PluginInfo* info = st ? findPlugin(st->type) : nullptr;
  if (!info || k < 0 || static_cast<size_t>(k) >= info->params.size()) return;
  paramRow(a, t, hostedInstanceFor(a, t), k, info->params[static_cast<size_t>(k)], width);
}

int hostedLastTouched(const PluginTarget& t) {
  const auto it = gLastTouched.find(t.key());
  return it == gLastTouched.end() ? -1 : it->second;
}

// ---------------------------------------------------------------- plugin wrapper window
//
// The window body of a hosted plugin follows the layout of a DAW plugin
// wrapper: a header strip (plugin name, editor / generic / sandbox switches,
// preset browser, CPU and latency readouts) over three pages — the generic
// parameter list, the processing options and the wrapper settings (MIDI
// ports with detection, sidechain input, extra outputs, plugin facts).

namespace {

struct WrapperUi {
  int tab = 0;
  float cpuAvg = 0, cpuPeak = 0;
  double cpuAt = 0;
  int preset = -1;  // index into the combined program + library list
  uint64_t midiAtDetect = 0;
  double detectUntil = 0;
};
int gWrapperPage = 0;
std::map<uint64_t, WrapperUi>& wrapperUi() {
  static std::map<uint64_t, WrapperUi> m;
  return m;
}
// J-213: the picked preset belongs to the plugin it was picked on: another
// plugin in the same channel or slot (a replace, an undo) starts with none.
std::map<uint64_t, std::string>& wrapperTypes() {
  static std::map<uint64_t, std::string> m;
  return m;
}
WrapperUi& wrapperFor(const PluginTarget& t, host::HostedInstance* hi) {
  WrapperUi& w = wrapperUi()[t.key()];
  if (hi) {
    std::string& type = wrapperTypes()[t.key()];
    if (type != hi->hostedClass().type) {
      type = hi->hostedClass().type;
      w.preset = -1;
    }
  }
  return w;
}

// Slate wrapper palette (panel roles of a plugin wrapper; drawn by Gridline).
// K-177: from the theme's dark faces (the stock dark slate by default, in both modes), so the
// strip follows brightness down to pitch black, contrast and white text.
struct WrapLook {
  const theme::Palette& D = theme::darkFaces();
  ImU32 top = theme::mix(D.surface800, D.surface700, 0.4f), bottom = D.surface900;
  ImU32 text = D.whiteGlyphs ? D.text : theme::mix(D.text, D.paper, 0.35f), dim = D.textDim;
  ImU32 btn = theme::mix(D.surface900, D.surface950, 0.45f);
  ImU32 btnOn = theme::tweaks().accent != theme::Tweaks::kKeep ? D.accent : skin::hex(0x3D63DD);  // selection blue unless an accent is chosen
  ImU32 btnText = D.whiteGlyphs ? D.text : theme::mix(D.text, D.paper, 0.2f);
  ImU32 lcd = theme::mix(D.field, D.ink, 0.25f), lcdText = D.whiteGlyphs ? D.text : skin::hex(0x9FE0A8);  // LCD green (role)
  ImU32 warn = skin::hex(0xE5484D);
};

// cleanup-079: a header button. In Light the skin lays a dark face out as the light face (K-457); its caption
// then takes the theme's ink for that colour (a light caption on the light face was barely legible), and a face
// that keeps its colour (the lit selection blue) keeps the caption it was given.
static bool wrapButton(const skin::Form& F, const char* id, float x, float y, float w, float h, const char* txt, ImU32 bg, ImU32 ink,
                       const char* hint) {
  if (skin::lightFaces() && skin::light::surface(bg) != bg) ink = skin::light::ink(ink);
  return skin::button(F, id, x, y, w, h, txt, bg, ink, hint);
}

// Processing options changed: structural changes need a new instance (the
// current state is captured first, editors of that type close).
void applyOptions(App& a, const std::string& type, const host::HostOptions& o) {
  const host::HostOptions cur = host::hostOptions(type);
  if (cur == o) return;
  if (!cur.sameStructure(o)) {
    captureHostedStates(a);
    for (const PluginTarget& t : hostedTargets(a.doc.song())) {
      const PluginState* st = t.state(a.doc);
      if (st && st->type == type && hostedEditorOpen(t)) {
        const bool wasChain = hostedui::isChainEmbedded(t);
        closeHostedEditor(a, t);
        if (!o.genericEditor && !wasChain) hostedui::reopenLater(t);
      }
    }
  }
  host::setHostOptions(type, o);
  a.syncEngine();
}

// Programs first, then the plugin's library presets.
int presetCount(host::HostedInstance* hi) { return hi->programCount() + static_cast<int>(hi->libraryPresets().size()); }
std::string presetName(host::HostedInstance* hi, int i) {
  if (i < hi->programCount()) return hi->programName(i);
  const auto& lib = hi->libraryPresets();
  const size_t k = static_cast<size_t>(i - hi->programCount());
  return k < lib.size() ? lib[k].name : std::string();
}
bool selectPreset(App& a, const PluginTarget& t, host::HostedInstance* hi, int i) {
  if (i < 0 || i >= presetCount(hi)) return false;
  if (i < hi->programCount()) return selectHostedProgram(a, t, i);
  touchHere(a, t);
  return hi->loadLibraryPreset(static_cast<size_t>(i - hi->programCount()));
}

void header(App& a, const PluginTarget& t, host::HostedInstance* hi, const PluginInfo& info, WrapperUi& w, float width) {
  const WrapLook L;
  const host::HostedClass& cls = hi->hostedClass();
  const host::HostOptions opts = host::hostOptions(cls.type);  // as chosen now (the instance may predate it)
  ImDrawList* dl = ImGui::GetWindowDrawList();
  skin::Form F = skin::formAt(640, 94, width, 1.6f);
  skin::gradient(dl, F, 0, 0, 640, 94, L.top, L.bottom);
  char line[256];
  skin::label(dl, F, 10, 5, 330, 18, cls.name.c_str(), L.text, 0, 14.5f, 0, true, false);
  std::snprintf(line, sizeof line, "%s  \xC2\xB7  %s%s  \xC2\xB7  %s", cls.vendor.empty() ? "Unknown vendor" : cls.vendor.c_str(), cls.formatLabel(),
                hi->sandboxed() ? " (sandbox)" : "", cls.instrument ? "instrument" : "effect");
  skin::label(dl, F, 10, 23, 330, 14, line, L.dim, 0, 10.5f, 0, false, false);

  // Generic / sandbox. The plugin's own interface is its window: this
  // panel only shows for plugins without one, when the generic editor is
  // chosen, or when asked for from the plugin window's settings.
  const bool hasUi = hi->backend()->editorAvailable();
  if (wrapButton(F, "##gen", 10, 44, 82, 20, "GENERIC", opts.genericEditor || !hasUi ? L.btnOn : L.btn, L.btnText,
                   hasUi ? (opts.genericEditor ? "Switch back to the plugin's own interface"
                                               : "Use Gridline's parameter list as this plugin's editor instead of its own interface")
                         : "This plugin has no interface of its own: Gridline shows its parameters")) {
    if (hasUi) {
      hostedui::setGenericEditor(a, cls.type, !opts.genericEditor);
      w.tab = 0;
      return;
    }
  }
  if (wrapButton(F, "##sb", 96, 44, 76, 20, "SANDBOX", hi->sandboxed() ? L.btnOn : L.btn, L.btnText,
                   "Runs this plugin in its own process: if it crashes, Gridline keeps running and the plugin is silenced")) {
    setHostedSandbox(a, cls.type, !hi->sandboxed());
    return;  // the instance is being replaced
  }
  if (hasUi && !opts.genericEditor && !hostedEditorOpen(t) &&
      wrapButton(F, "##show", 176, 44, 96, 20, "INTERFACE", L.btn, L.btnText, "Shows the plugin's own interface")) {
    openHostedEditor(a, t);
  }

  // Presets: previous / next / browser.
  const int np = presetCount(hi);
  if (wrapButton(F, "##pp", 280, 44, 18, 20, GL_ICON_LABEL("chevron-left", "<"), L.btn, L.btnText, "Previous preset") && np > 0) {
    w.preset = w.preset <= 0 ? np - 1 : w.preset - 1;
    selectPreset(a, t, hi, w.preset);
  }
  std::string pname = w.preset >= 0 && w.preset < np ? presetName(hi, w.preset) : (np > 0 ? "Plugin presets" : "Presets");
  if (wrapButton(F, "##pn", 300, 44, 196, 20, theme::fitText(pname.c_str(), F.u(186)), L.lcd, L.lcdText,
                   "The plugin's own programs, preset library, and preset files"))
    ImGui::OpenPopup("##wrapperPresets");
  if (wrapButton(F, "##pnx", 498, 44, 18, 20, GL_ICON_LABEL("chevron-right", ">"), L.btn, L.btnText, "Next preset") && np > 0) {
    w.preset = (w.preset + 1) % np;
    selectPreset(a, t, hi, w.preset);
  }
  if (ImGui::BeginPopup("##wrapperPresets")) {
    if (hi->programCount() > 0) ImGui::TextDisabled("%s", i18n::tr("Programs"));
    for (int k = 0; k < hi->programCount(); ++k)
      if (ImGui::Selectable((hi->programName(k) + "##p" + std::to_string(k)).c_str(), k == w.preset) && selectPreset(a, t, hi, k)) w.preset = k;
    std::string cat = "\x01";
    const auto& lib = hi->libraryPresets();
    for (size_t k = 0; k < lib.size(); ++k) {
      if (lib[k].category != cat) {
        cat = lib[k].category;
        ImGui::TextDisabled("%s", cat.empty() ? "Library" : cat.c_str());
      }
      const int idx = hi->programCount() + static_cast<int>(k);
      if (ImGui::Selectable((lib[k].name + "##l" + std::to_string(k)).c_str(), idx == w.preset) && selectPreset(a, t, hi, idx)) w.preset = idx;
    }
    if (np > 0) ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Load preset from file..."))) loadPresetDialog(a, t.owner, t.slot);
    if (ImGui::MenuItem(i18n::tr("Save preset to file..."))) savePresetDialog(a, t.owner, t.slot);
    ImGui::EndPopup();
  }

  // CPU (refreshed four times a second) and latency.
  if (a.now - w.cpuAt > 0.25) {
    float avg = 0, pk = 0;
    hi->takeCpu(avg, pk);
    w.cpuAvg = avg;
    w.cpuPeak = pk;
    w.cpuAt = a.now;
  }
  ImVec2 b0 = F.p(530, 8), b1 = F.p(630, 18);
  dl->AddRectFilled(b0, b1, L.lcd, F.u(2));
  const float fillW = std::clamp(w.cpuAvg, 0.0f, 1.0f) * (b1.x - b0.x);
  dl->AddRectFilled(b0, ImVec2(b0.x + fillW, b1.y), w.cpuAvg > 0.5f ? L.warn : L.btnOn, F.u(2));
  const float pkX = b0.x + std::clamp(w.cpuPeak, 0.0f, 1.0f) * (b1.x - b0.x);
  dl->AddLine(ImVec2(pkX, b0.y), ImVec2(pkX, b1.y), L.text, 1.0f);
  std::snprintf(line, sizeof line, "CPU %.1f%%  peak %.0f%%", 100.0 * w.cpuAvg, 100.0 * w.cpuPeak);
  skin::label(dl, F, 520, 20, 112, 12, line, L.dim, 0, 9.5f, 2, false, false);
  const int lat = hi->totalLatency();
  const double sr = hi->backend()->sampleRate() > 0 ? hi->backend()->sampleRate() : 48000.0;
  std::snprintf(line, sizeof line, "LAT %d smp  %.1f ms", lat, 1000.0 * lat / sr);
  skin::label(dl, F, 520, 32, 112, 12, line, L.dim, 0, 9.5f, 2, false, false);
  std::snprintf(line, sizeof line, "%zu params", info.params.size());
  skin::label(dl, F, 520, 46, 112, 12, line, L.dim, 0, 9.5f, 2, false, false);

  // Pages.
  static const char* const kTabs[] = {"PARAMETERS", "PROCESSING", "SETTINGS", "INTERNET"};  // K-437: Internet: page 4
  skin::TabLook tl;
  skin::tabsUi(F, "##wtabs", 10, 70, 440, 20, kTabs, 4, w.tab, tl);
  skin::reserve(F);
}

void processingPage(App& a, host::HostedInstance* hi, float width) {
  const host::HostedClass& cls = hi->hostedClass();
  host::HostOptions o = hi->options();
  const host::HostOptions before = o;
  pui::beginSection("PROCESSING", width);
  auto row = [&](const char* label, bool& v, const char* hint) {
    if (ui::TextButton(label, v, 230, hint)) v = !v;
  };
  row(i18n::N_("Use fixed size buffers"), o.fixedBuffers, i18n::N_("The plugin always processes the same number of samples (adds that many samples of latency, compensated). For plugins that misbehave with "
      "varying buffer sizes."));
  if (o.fixedBuffers) {
    ImGui::SameLine(0, 8);
    char sz[32];
    std::snprintf(sz, sizeof sz, "%s", i18n::plural(o.fixedSize, "%d sample", "%d samples").c_str());
    if (ui::BeginCombo("##fixed", sz, 130)) {
      for (int n : {64, 128, 256, 512, 1024}) {
        char nm[32];
        std::snprintf(nm, sizeof nm, "%s", i18n::plural(n, "%d sample", "%d samples").c_str());
        if (ImGui::Selectable(nm, n == o.fixedSize)) o.fixedSize = n;
      }
      ImGui::EndCombo();
    }
  }
  row(i18n::N_("Process maximum size buffers"), o.maxBuffers, i18n::N_("One process call per audio block with every note placed inside it at its exact sample. Off: the block is cut at each note (smaller, "
      "varying buffers)."));
  row(i18n::N_("Notify about rendering mode"), o.notifyRender, i18n::N_("Tells the plugin when a song is exported (offline), so it can use its highest quality mode."));
  // K-477 H5 (R13): the song's chord lane in the plugin's process context (VST3), for a plugin that misreads it
  row(i18n::N_("Send song chords"), o.sendChords, i18n::N_("Tells the plugin the chord on the song's chord lane while the song plays (VST3 plugins that read it). Turn it off for a plugin that "
      "misreads it."));
  // GitHub #92: recorders, analysers and meters need every block, silence included.
  row(i18n::N_("Keep processing in silence"), o.keepRunning, i18n::N_("The plugin is called for every block, even while nothing comes in and the transport is stopped (recorders, analysers). Off: it rests "
      "after a few seconds of silence to save processor time."));
  {  // K-144: how slide notes, porta and bend lines reach the plugin
    static const char* const kPitch[] = {i18n::N_("Automatic"), i18n::N_("MPE (a channel per note)"), i18n::N_("Channel pitch bend"), i18n::N_("Off")};
    const char* const kPitchHint[] = {
        i18n::N_("Slide notes and bend lines tune each note where the plugin can, otherwise they bend the note's channel."),
        i18n::N_("Every note plays on its own MIDI channel with its own pitch bend, for plugins that understand MPE."),
        i18n::N_("Slide notes and bend lines move the pitch bend of the note's channel (one bend per channel)."),
        i18n::N_("Notes keep their pitch: slide notes and bend lines are not sent.")};
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(i18n::tr("Per-note pitch"));
    ImGui::SameLine(0, 8);
    const int cur = std::clamp(o.notePitch, 0, 3);
    if (ui::BeginCombo("##notepitch", i18n::tr(kPitch[cur]), 200)) {
      for (int k = 0; k < 4; ++k) {
        if (ImGui::Selectable(i18n::tr(kPitch[k]), k == cur)) o.notePitch = k;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", i18n::tr(kPitchHint[k]));
      }
      ImGui::EndCombo();
    }
    if (o.notePitch == host::HostOptions::PitchMpe) {
      ImGui::SameLine(0, 8);
      char rng[32];
      std::snprintf(rng, sizeof rng, i18n::tr("Bend range %d st"), o.mpeBendRange);
      if (ui::BeginCombo("##mperange", rng, 130)) {
        for (int n : {2, 12, 24, 48, 96}) {
          std::snprintf(rng, sizeof rng, "%s", i18n::plural(n, "%d semitone", "%d semitones").c_str());
          if (ImGui::Selectable(rng, n == o.mpeBendRange)) o.mpeBendRange = n;
        }
        ImGui::EndCombo();
      }
    }
  }
  if (cls.format == "clap")
    row(i18n::N_("Links modulate parameters"), o.modulation, i18n::N_("Controller links and automation move modulatable parameters as modulation: the plugin keeps the song's value and shows the movement "
        "on top."));
  if (cls.format == "clap")
    row(i18n::N_("Board sources modulate parameters"), o.boardModulation,
        i18n::N_("The Modulation board's LFOs, chaos, random and envelopes move modulatable parameters as modulation: the plugin keeps its "
                 "own value and shows the movement on top. Off: they move the value itself."));
  bool sandbox = hi->sandboxed();
  const bool netLocked = sandbox && host::blocksNetwork(cls.type);  // K-437: blocking needs the sandbox
  ImGui::BeginDisabled(netLocked);
  if (ui::TextButton("Make bridged (run in sandbox)", sandbox, 230,
                     "Runs this plugin in its own process: a crash silences it instead of closing Gridline (slightly more CPU)")) {
    setHostedSandbox(a, cls.type, !sandbox);
    ImGui::EndDisabled();
    pui::endSection();
    return;
  }
  ImGui::EndDisabled();
  if (netLocked) {  // its own line, wrapped: a narrow plugin window has no room beside the button
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width - 24);
    ImGui::TextColored(theme::vec(theme::pal().textFaint), "%s", i18n::tr("Needed while its internet access is blocked."));
    ImGui::PopTextWrapPos();
  }
  ImGui::Spacing();
  const double sr = hi->backend()->sampleRate() > 0 ? hi->backend()->sampleRate() : 48000.0;
  const int tail = hi->backend()->tailSamples();
  const std::string tailText = tail >= (1 << 28) ? std::string("infinite") : std::to_string(tail) + " samples";
  ImGui::TextColored(theme::vec(theme::pal().textDim), "%s",
                     i18n::pluralf(hi->totalLatency(), "Latency: plugin %d + buffer %d = %d sample (%.1f ms), compensated.", "Latency: plugin %d + buffer %d = %d samples (%.1f ms), compensated.",
                                   hi->backend()->latency(), hi->totalLatency() - hi->backend()->latency(), hi->totalLatency(), 1000.0 * hi->totalLatency() / sr).c_str());
  ImGui::TextColored(theme::vec(theme::pal().textDim), i18n::tr("Tail: %s."), tailText.c_str());
  pui::endSection();
  if (o != before) applyOptions(a, cls.type, o);
}

// K-437: the plugin's internet access (the plugin window's Internet page).
void internetPage(App& a, host::HostedInstance* hi, float width) {
  const host::HostedClass& cls = hi->hostedClass();
  pui::beginSection("INTERNET ACCESS", width);
  hostedui::internetAccess(a, pluginFormatsOf(cls.type), cls.name, hi->networkBlocked() ? hi->backend()->networkGuard() : 0, width - 24);
  pui::endSection();
}

void settingsPage(App& a, const PluginTarget& t, host::HostedInstance* hi, WrapperUi& w, float width) {
  const auto& P = theme::pal();
  const host::HostedClass& cls = hi->hostedClass();
  const Song& s = a.doc.song();
  // MIDI ports and detection.
  pui::beginSection("MIDI", width);
  const bool midiIn = hi->backend()->hasEventInput(), midiOut = hi->hasMidiOutput();
  ImGui::TextColored(theme::vec(P.textDim), i18n::tr("Input: %s  \xC2\xB7  Output: %s"), midiIn ? i18n::tr("notes / MIDI") : i18n::tr("none"), midiOut ? i18n::tr("notes / MIDI") : i18n::tr("none"));
  ImGui::SameLine(0, 12);
  if (ui::TextButton("Detect", a.now < w.detectUntil, 0, "Watches the plugin's MIDI output for a few seconds (play some notes)")) {
    w.midiAtDetect = hi->midiOutCount();
    w.detectUntil = a.now + 6.0;
  }
  if (a.now < w.detectUntil || w.detectUntil > 0) {
    const uint64_t sent = hi->midiOutCount() - w.midiAtDetect;
    ImGui::SameLine(0, 8);
    ImGui::TextColored(theme::vec(sent > 0 ? P.accent : P.textFaint), "%s",
                       sent > 0 ? ("sending MIDI (" + std::to_string(sent) + " messages)").c_str()
                                : (a.now < w.detectUntil ? "listening\xE2\x80\xA6" : "no MIDI output seen"));
  }
  if (const Channel* ch = t.isChannel() ? s.channel(t.owner) : nullptr) {
    auto portCombo = [&](const char* id, const char* label, int cur, bool out) {
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(label);
      ImGui::SameLine(150);
      std::string prev = cur < 0 ? std::string("(none)") : "Port " + std::to_string(cur);
      if (ui::BeginCombo(id, prev.c_str(), 140)) {
        for (int p = -1; p < 64; ++p) {
          std::string nm = p < 0 ? std::string("(none)") : "Port " + std::to_string(p);
          if (ImGui::Selectable(nm.c_str(), p == cur))
            a.doc.editChannel(t.owner, out ? "MIDI output port" : "MIDI input port", [p, out](Channel& c) { (out ? c.midiOutPort : c.midiInPort) = p; });
        }
        ImGui::EndCombo();
      }
    };
    portCombo("##min", "Input port", ch->midiInPort, false);
    ui::Hint("This channel also plays the notes plugins send on this port");
    portCombo("##mout", "Output port", ch->midiOutPort, true);
    ui::Hint("Notes this plugin sends (arpeggiators, chord tools) play every channel listening on this port");
    if (ch->midiOutPort >= 0) {
      int listeners = 0;
      for (const auto& c : s.channels) listeners += c.id != ch->id && c.midiInPort == ch->midiOutPort;
      ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::pluralf(listeners, "%d channel listening on port %d", "%d channels listening on port %d", listeners, ch->midiOutPort).c_str());
    }
  } else {
    ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("MIDI ports apply to plugins on channels."));
  }
  pui::endSection();

  // Sidechain input (effects): fed by sidechain sends of mixer tracks.
  if (!t.isChannel() && hi->backend()->sidechainChannels() > 0) {
    pui::beginSection("SIDECHAIN", width);
    std::vector<std::string> from;
    for (size_t m = 0; m < s.mixer.size(); ++m)
      for (const Send& snd : s.mixer[m].sends)
        if (snd.sidechain && snd.to == t.owner) from.push_back(mixerTrackName(s, m));
    std::string list;
    for (const auto& f : from) list += (list.empty() ? "" : ", ") + f;
    ImGui::TextColored(theme::vec(P.textDim), i18n::tr("%d-channel sidechain input. Fed by: %s"), hi->backend()->sidechainChannels(),
                       from.empty() ? "nothing yet" : list.c_str());
    if (ui::BeginCombo("##scadd", "Add sidechain from\xE2\x80\xA6", 220)) {
      for (size_t m = 0; m < s.mixer.size(); ++m) {
        if (s.mixer[m].id == t.owner || s.mixer[m].id == s.masterId()) continue;
        if (ImGui::Selectable((mixerTrackName(s, m) + "##sc" + std::to_string(m)).c_str())) {
          const ObjectId src = s.mixer[m].id, dst = t.owner;
          a.doc.editSong("sidechain send", [src, dst](Song& song) {
            MixerTrack* mt = song.mixerTrack(src);
            if (!mt) return;
            for (const Send& x : mt->sends)
              if (x.to == dst && x.sidechain) return;
            Send sc;
            sc.to = dst;
            sc.sidechain = true;
            mt->sends.push_back(sc);
          });
        }
      }
      ImGui::EndCombo();
    }
    ui::Hint("Sends that track's audio to this track's sidechain input (it is not mixed into the track)");
    pui::endSection();
  }

  if (t.isChannel() && !cls.auxOutputs.empty()) outputsSection(a, t, cls, width);

  pui::beginSection("PLUGIN", width);
  ImGui::PushFont(a.fontMono, 10.5f);
  ImGui::TextColored(theme::vec(P.textDim), "%s", theme::fitText(cls.type.c_str(), width - 24));
  ImGui::TextColored(theme::vec(P.textDim), "%s", theme::fitText(cls.bundle.c_str(), width - 24));
  ImGui::TextColored(theme::vec(P.textDim), i18n::tr("version %s  \xC2\xB7  %s"), cls.version.empty() ? "?" : cls.version.c_str(),
                     cls.subCategories.empty() ? "-" : cls.subCategories.c_str());
  ImGui::PopFont();
  pui::endSection();
}

// K-78: a plugin that is not installed in its saved format: the installed plugins that may be it, in
// other formats, best first. Nothing is replaced until one is picked (a low-confidence match never
// loads on its own when the project opens).
void otherFormatsSection(App& a, const PluginTarget& t, const PluginState& st, float width) {
  const auto& P = pal();
  const host::ident::Identity id = host::xformat::savedIdentity(st);
  static uint64_t gen = ~uint64_t(0);
  static std::string key;
  static std::vector<host::ident::Candidate> ranked;
  if (gen != host::hostedClassesGeneration() || key != st.type + "|" + st.ident) {  // ranked once per plugin and class set
    gen = host::hostedClassesGeneration();
    key = st.type + "|" + st.ident;
    ranked = host::xformat::candidatesFor(id);
  }
  pui::beginSection("OTHER FORMATS", width);
  if (!id.name.empty())
    ImGui::TextColored(theme::vec(P.textDim), i18n::tr("Saved as %s%s%s"), id.name.c_str(), id.vendor.empty() ? "" : " by ", id.vendor.c_str());
  if (ranked.empty()) {
    ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("No installed format of this plugin was found."));
    pui::endSection();
    return;
  }
  ImGui::TextWrapped("%s", i18n::tr("Installed plugins that may be the same plugin. Pick one to use it here: its settings are carried over where they can be."));
  ImGui::PushID("xformat");
  for (size_t i = 0; i < ranked.size() && i < 6; ++i) {
    const auto& c = ranked[i];
    ImGui::PushID(static_cast<int>(i));
    const char* conf = c.confidence >= host::ident::Confidence::High ? i18n::tr("sure match")
                       : c.confidence == host::ident::Confidence::Medium ? i18n::tr("likely match")
                                                                          : i18n::tr("possible match");
    std::string label = c.cls->name + " (" + c.cls->formatLabel() + ")";
    if (!c.cls->vendor.empty()) label += "  " + c.cls->vendor;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(theme::fitText(label.c_str(), std::max(60.0f, width - 190)));
    if (ImGui::IsItemHovered()) {
      std::string tip;
      for (const auto& r : c.reasons) tip += (tip.empty() ? "" : "\n") + r;
      if (c.paramsTotal > 0) tip += "\n" + i18n::pluralf(c.paramsTotal, "%d / %d parameter", "%d / %d parameters", c.paramsMatched, c.paramsTotal);
      ImGui::SetTooltip("%s", tip.c_str());
    }
    ImGui::SameLine();
    ImGui::TextColored(theme::vec(c.confidence >= host::ident::Confidence::Medium ? P.textDim : P.meterMid), "%s", conf);
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(), width - 60));
    if (ImGui::SmallButton(i18n::tr("Use"))) {
      host::xformat::Conversion cv;
      if (host::xformat::convert(st, id, *c.cls, c.confidence, cv)) {
        setPluginState(a, t, cv.state, std::string("Use ") + label);
        a.syncEngine();
        a.notify(host::xformat::describe(cv.note));
      }
    }
    ImGui::PopID();
  }
  ImGui::PopID();
  pui::endSection();
}

}  // namespace

void drawHostedEditor(App& a, const PluginTarget& t, float width) {
  const auto& P = pal();
  const PluginState* st = t.state(a.doc);
  const PluginInfo* info = st ? findPlugin(st->type) : nullptr;
  host::HostedInstance* hi = hostedInstanceFor(a, t);
  if (info && !hi && hostedLoading(a, t)) {  // 0.7.8: on its way, not failed (user report: "couldn't load" flashed first)
    pui::beginSection("HOSTED PLUGIN", width);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetTextLineHeight();
    ui::Spinner(ImGui::GetWindowDrawList(), ImVec2(p.x + h * 0.5f, p.y + h * 0.5f), h * 0.36f, P.textDim);
    ImGui::Dummy(ImVec2(h + theme::kS1, h));
    ImGui::SameLine(0, 0);
    ImGui::TextColored(theme::vec(P.textDim), i18n::tr("Loading %s..."), info->name.c_str());
    pui::endSection();
    recordDraw("loading");
    return;
  }
  collabui::pluginStrip(a, t, width);  // k078-collabplug: missing here, who lacks it, who is in it
  if (!info || !hi) {
    recordDraw("failed");
    pui::beginSection("HOSTED PLUGIN", width);
    const std::string ptype = st ? st->type : std::string();
    std::string fmt, uid;
    host::splitType(ptype, fmt, uid);
    const char* fmtLabel = "Plugin";
    if (const host::Format* f = host::findFormat(fmt)) fmtLabel = f->label;
    else if (fmt == "vst3") fmtLabel = "VST3";
    else if (fmt == "clap") fmtLabel = "CLAP";
    else if (fmt == "vst2") fmtLabel = "VST2";
    else if (fmt == "au") fmtLabel = "AU";
    else if (fmt == "lv2") fmtLabel = "LV2";
    const host::ident::Identity savedId = st ? host::xformat::savedIdentity(*st) : host::ident::Identity{};
    const std::string displayName = info ? info->name : (!savedId.name.empty() ? savedId.name : ptype);
    const host::MissingStatus ms = info ? host::MissingStatus::Installed : host::missingStatus(ptype);

    // Title + format chip + crisp status pill (strictly using Theme palette roles).
    const char* statusText = i18n::tr("Not installed");
    ImU32 statusRole = P.danger;
    if (info) {
      statusText = i18n::tr("Could not load");
      statusRole = P.danger;
    } else if (ms == host::MissingStatus::NotScannedYet) {
      statusText = i18n::tr("Not scanned yet");
      statusRole = P.accent;
    } else if (ms == host::MissingStatus::Scanning) {
      statusText = i18n::tr("Scanning...");
      statusRole = P.hot;
    } else if (ms == host::MissingStatus::FormatDisabled) {
      statusText = i18n::tr("Format disabled");
      statusRole = P.hot;
    } else if (ms == host::MissingStatus::Unsupported) {
      statusText = i18n::tr("Unsupported format");
      statusRole = P.danger;
    }

    auto drawPill = [&](const char* label, ImU32 role, bool monoFont) {
      if (monoFont) ImGui::PushFont(a.fontMono, theme::kFontLabel);
      else ImGui::PushFont(a.fontBold, theme::kFontLabel);
      const ImVec2 ts = ImGui::CalcTextSize(label);
      const float padX = 8.0f, h = std::max(20.0f, ts.y + 6.0f);
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const ImVec2 sz(ts.x + padX * 2.0f, h);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y), theme::withAlpha(role, P.dark ? 0.20f : 0.14f), 4.0f);
      dl->AddRect(p, ImVec2(p.x + sz.x, p.y + sz.y), theme::withAlpha(role, P.dark ? 0.55f : 0.45f), 4.0f, 0, 1.0f);
      const ImU32 fg = theme::mix(role, P.text, P.dark ? 0.22f : 0.30f);
      dl->AddText(ImVec2(p.x + padX, p.y + std::floor((h - ts.y) * 0.5f)), fg, label);
      ImGui::Dummy(sz);
      ImGui::PopFont();
    };

    const float pillReserve = ImGui::CalcTextSize(statusText).x + ImGui::CalcTextSize(fmtLabel).x + 60.0f;
    const float nameMaxW = std::max(120.0f, width - 28.0f - pillReserve);
    ImGui::PushFont(a.fontBold, 15.0f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.text), "%s", theme::fitText(displayName.c_str(), nameMaxW));
    ImGui::PopFont();
    ImGui::SameLine(0, 8.0f);
    drawPill(fmtLabel, P.textDim, true);
    ImGui::SameLine(0, 6.0f);
    drawPill(statusText, statusRole, false);
    if (!savedId.vendor.empty() && !info) {
      ImGui::TextColored(theme::vec(P.textDim), i18n::tr("Vendor: %s"), savedId.vendor.c_str());
    }

    ImGui::Dummy(ImVec2(0, theme::kS1));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(160.0f, width - 28.0f));
    if (info) {
      ImGui::TextColored(theme::vec(P.danger), "%s", i18n::tr("This plugin is installed but could not be loaded."));
      std::string err = host::lastError();
      if (!err.empty()) ImGui::TextColored(theme::vec(P.textDim), "%s", err.c_str());
    } else if (ms == host::MissingStatus::NotScannedYet) {
      ImGui::TextColored(theme::vec(P.text), "%s",
                         i18n::tr("Plugins have not been scanned yet. Scan now to check whether this plugin is installed on this computer."));
    } else if (ms == host::MissingStatus::Scanning) {
      const host::ScanStatus ss = host::scanStatus();
      const ImVec2 sp = ImGui::GetCursorScreenPos();
      const float lh = ImGui::GetTextLineHeight();
      ui::Spinner(ImGui::GetWindowDrawList(), ImVec2(sp.x + lh * 0.5f, sp.y + lh * 0.5f), lh * 0.36f, P.hot);
      ImGui::Dummy(ImVec2(lh + theme::kS1, lh));
      ImGui::SameLine(0, 0);
      if (ss.total > 0) ImGui::TextColored(theme::vec(P.text), i18n::tr("Scanning for plugins (%d / %d)..."), ss.done, ss.total);
      else ImGui::TextColored(theme::vec(P.text), "%s", i18n::tr("Scanning plugin folders..."));
      const std::string cur = host::scanCurrentLabel(ss);
      if (!cur.empty()) ImGui::TextColored(theme::vec(P.textDim), "%s", theme::fitText(cur.c_str(), std::max(140.0f, width - 32.0f)));
    } else if (ms == host::MissingStatus::FormatDisabled) {
      ImGui::TextColored(theme::vec(P.text), "%s",
                         i18n::tr("This plugin format is switched off in Plugin Manager. Enable it and scan to load this plugin."));
    } else if (ms == host::MissingStatus::Unsupported) {
      ImGui::TextColored(theme::vec(P.text), "%s", i18n::tr("This plugin format is not supported on this operating system."));
    } else {
      ImGui::TextColored(theme::vec(P.text), "%s",
                         i18n::tr("This plugin was not found in the last plugin scan. Install it and rescan to load it."));
    }
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Its saved parameters and plugin state remain untouched in the project."));
    ImGui::PopTextWrapPos();

    if (!ptype.empty()) {
      ImGui::PushFont(a.fontMono, theme::kFontLabel);
      ImGui::TextColored(theme::vec(P.textFaint), "%s", theme::fitText(ptype.c_str(), std::max(140.0f, width - 28.0f)));
      ImGui::PopFont();
    }

    ImGui::Dummy(ImVec2(0, theme::kS2));
    if (info) {
      if (ui::PrimaryButton("Try again", 112, "Loads the plugin again")) a.syncEngine();
      // K-437: a plugin that could not be kept off the internet is not loaded (fail closed).
      if (st && host::blocksNetwork(st->type)) {
        ImGui::SameLine(0, theme::kS2);
        if (ui::TextButton("Allow until Gridline closes", false, 0,
                           "Its internet access is blocked and this system could not block it: load it unblocked until Gridline closes"))
          setHostedNetAccess(a, pluginFormatsOf(st->type), host::NetAccess::AllowedUntilClose);
      }
    } else {
      if (ms == host::MissingStatus::NotScannedYet) {
        if (ui::PrimaryButton("Scan for plugins", 156, "Scan your plugin folders in the background and load found plugins automatically")) {
          a.scanByUser = true;
          host::startScan(host::selfExecutablePath());
        }
      } else if (ms == host::MissingStatus::Scanning) {
        ImGui::BeginDisabled();  // (a status in the scan button's place, not a lit button)
        ui::TextButton("Scanning...", false, 124, "Plugin scan is running in the background");
        ImGui::EndDisabled();
      } else if (ms != host::MissingStatus::Unsupported) {
        if (ui::PrimaryButton("Rescan plugins", 148, "Scan your plugin folders for newly installed plugins")) {
          a.scanByUser = true;
          host::startScan(host::selfExecutablePath());
        }
      }
      if (ms != host::MissingStatus::Unsupported) ImGui::SameLine(0, theme::kS2);
      if (ui::TextButton("Plugin manager...", false, 144, "Configure plugin formats and search folders")) a.showPluginManager = true;
    }
    pui::endSection();
    if (!info && st && collabui::pluginOffersOtherFormats(a)) otherFormatsSection(a, t, *st, width);
    return;
  }
  const host::HostedClass& cls = hi->hostedClass();
  if (hi->crashed()) {
    recordDraw("crashed");
    pui::beginSection("HOSTED PLUGIN", width);
    ImGui::TextColored(theme::vec(P.danger), i18n::tr("%s crashed and is silenced."), cls.name.c_str());
    ImGui::TextColored(theme::vec(P.textDim), "%s", hi->crashReason().c_str());
    // K-473 S6: from the third crash in its own process this session, it can be turned off for now (only
    // when asked: nothing is ever turned off by itself). Its place and settings stay in every project.
    const bool offerOff = hi->sandboxed() && host::health::offerTurnOff(cls.type);
    if (offerOff) {
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(120.0f, width - 2 * theme::kS3));
      ImGui::TextColored(theme::vec(P.textDim), "%s",
                         i18n::plural(host::health::sessionCrashes(cls.type), "It stopped %d time this session. Turned off, it keeps its place and settings in your projects; Plugin Manager turns it back on.",
                                      "It stopped %d times this session. Turned off, it keeps its place and settings in your projects; Plugin Manager turns it back on.").c_str());
      ImGui::PopTextWrapPos();
    }
    if (ui::TextButton("Reload plugin", false, 0, "Starts the plugin again with the state saved in the project")) reloadHostedPlugin(a, t);
    if (offerOff) {
      ImGui::SameLine(0, theme::kS2);
      if (ui::TextButton("Turn it off for now", false, 0, "Gridline stops loading it; Plugin Manager turns it back on")) turnOffForNow(a, std::string(cls.type));
    }
    pui::endSection();
    return;
  }
  if (hi->backend()->notResponding()) {  // its process is busy: said so; Gridline and this window go on
    recordDraw("not responding");
    pui::beginSection("HOSTED PLUGIN", width);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetTextLineHeight();
    ui::Spinner(ImGui::GetWindowDrawList(), ImVec2(p.x + h * 0.5f, p.y + h * 0.5f), h * 0.36f, P.danger);
    ImGui::Dummy(ImVec2(h + theme::kS1, h));
    ImGui::SameLine(0, 0);
    ImGui::TextColored(theme::vec(P.danger), i18n::tr("%s is not responding."), cls.name.c_str());
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Gridline goes on without it. It is stopped if it does not answer soon."));
    pui::endSection();
  } else {
    recordDraw("ready");
  }
  const bool fresh = wrapperUi().try_emplace(t.key()).second;
  WrapperUi& w = wrapperFor(t, hi);
  if (fresh) w.tab = gWrapperPage;
  header(a, t, hi, *info, w, width);
  hostedui::drawPage(a, t, w.tab == 3 ? 4 : w.tab, width);  // (page 3: the plugin bar's compact parameters)
}

void hostedui::drawPage(App& a, const PluginTarget& t, int page, float width) {
  const auto& P = pal();
  const PluginState* st = t.state(a.doc);
  const PluginInfo* info = st ? findPlugin(st->type) : nullptr;
  host::HostedInstance* hi = hostedInstanceFor(a, t);  // (a switch may have replaced it)
  if (!info || !hi || hi->crashed()) return;
  WrapperUi& w = wrapperFor(t, hi);
  if (page == 1) {
    processingPage(a, hi, width);
    return;
  }
  if (page == 2) {
    settingsPage(a, t, hi, w, width);
    return;
  }
  if (page == 4) {
    internetPage(a, hi, width);
    return;
  }

  static std::map<uint64_t, std::string> filters;
  std::string& filter = filters[t.key()];
  char buf[128];
  std::snprintf(buf, sizeof buf, "%s", filter.c_str());
  pui::beginSection("PARAMETERS", width);
  ImGui::SetNextItemWidth(std::min(260.0f, width - 24));
  if (ImGui::InputTextWithHint("##find", i18n::tr("Find parameter"), buf, sizeof buf)) filter = buf;
  std::string f = filter;
  for (char& c : f) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  std::vector<int> rows;
  for (size_t k = 0; k < info->params.size(); ++k) {
    if (!f.empty()) {
      std::string nm = info->params[k].name;
      for (char& c : nm) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      if (nm.find(f) == std::string::npos) continue;
    }
    rows.push_back(static_cast<int>(k));
  }
  const float rowH = 25.0f, listH = std::min(page == 3 ? 230.0f : host::hostOptions(hi->hostedClass().type).genericEditor ? 560.0f : 380.0f, std::max(rowH, rowH * static_cast<float>(rows.size())));
  ImGui::BeginChild("##params", ImVec2(width - 16, listH), ImGuiChildFlags_None);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
  ImGuiListClipper clip;
  clip.Begin(static_cast<int>(rows.size()), rowH);
  const float rw = ImGui::GetContentRegionAvail().x - 4;
  while (clip.Step())
    for (int r = clip.DisplayStart; r < clip.DisplayEnd; ++r)
      paramRow(a, t, hi, rows[static_cast<size_t>(r)], info->params[static_cast<size_t>(rows[static_cast<size_t>(r)])], rw);
  if (rows.empty()) ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("No parameter matches."));
  ImGui::PopStyleVar();
  ImGui::EndChild();
  pui::endSection();
}

}  // namespace gl

namespace gl {
void setHostedWrapperPage(int page) { gWrapperPage = std::clamp(page, 0, 3); }  // K-437: 3 the Internet tab

namespace hostedui {
int presetCount(host::HostedInstance* hi) { return gl::presetCount(hi); }
std::string presetName(host::HostedInstance* hi, int index) { return gl::presetName(hi, index); }
bool selectPreset(App& a, const PluginTarget& t, host::HostedInstance* hi, int index) {
  if (!gl::selectPreset(a, t, hi, index)) return false;
  wrapperFor(t, hi).preset = index;
  return true;
}
int& presetIndex(const PluginTarget& t, host::HostedInstance* hi) { return wrapperFor(t, hi).preset; }
void cpuLoad(App& a, const PluginTarget& t, host::HostedInstance* hi, float& average, float& peak) {
  WrapperUi& w = wrapperUi()[t.key()];
  if (a.now - w.cpuAt > 0.25) {
    float avg = 0, pk = 0;
    hi->takeCpu(avg, pk);
    w.cpuAvg = avg;
    w.cpuPeak = pk;
    w.cpuAt = a.now;
  }
  average = w.cpuAvg;
  peak = w.cpuPeak;
}
void setGenericEditor(App& a, std::string type, bool on) {
  host::HostOptions o = host::hostOptions(type);
  if (o.genericEditor == on) return;
  o.genericEditor = on;
  // Windows of this type switch over: the plugin's interface closes and
  // Gridline's parameter list opens, or the other way round.
  std::vector<PluginTarget> shown;
  for (const PluginTarget& t : hostedTargets(a.doc.song())) {
    const PluginState* st = t.state(a.doc);
    if (!st || st->type != type) continue;
    const bool panel = !t.node && (t.isChannel() ? a.settingsChannel == t.owner : a.fxEditor == std::make_pair(t.owner, t.slot));
    if ((hostedEditorOpen(t) && !hostedui::isChainEmbedded(t)) || panel) shown.push_back(t);
    closeHostedEditor(a, t);
    if (panel) {
      if (t.isChannel())
        a.settingsChannel = kNoId;
      else
        a.fxEditor = {kNoId, -1};
    }
  }
  applyOptions(a, type, o);
  for (const PluginTarget& t : shown) {
    if (t.node) continue;  // (a module in a Junction opens from the Junction)
    if (t.isChannel())
      a.settingsChannel = t.owner;  // routePluginWindows opens the right editor
    else
      a.fxEditor = {t.owner, t.slot};
  }
}
}  // namespace hostedui
}  // namespace gl
