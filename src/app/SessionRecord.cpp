// Gridline - Session record in the clip grid (MIDI and audio takes into slots) and the MIDI track arms (moved from
// LiveLook.cpp, K-534 D4c). See SessionRecord.h.
#include "SessionRecord.h"
#include "../core/ClipLock.h"
#include "ClipGridView.h"
#include "PluginIcons.h"
#include "NameFit.h"
#include "PadsView.h"
#include "AutomationEditor.h"
#include "LiveGrid.h"
#include "PixelGrid.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <set>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/EffectSlots.h"
#include "../core/I18n.h"
#include "../core/LayoutHomes.h"
#include "../core/LayoutShell.h"
#include "../core/MenuOps.h"
#include "../core/MenuParity.h"
#include "../core/Params.h"
#include "../core/PluginInfo.h"
#include "../core/RemoteFs.h"
#include "../core/Arrangements.h"
#include "../core/ClipsMeter.h"
#include "../core/ClipLoop.h"
#include "../core/ClipWindow.h"
#include "../core/TrackModes.h"
#include "../core/MixerHide.h"
#include "../core/TrackOrder.h"
#include "../engine/Chop.h"
#include "../engine/ClipOps.h"
#include "../engine/Dsp.h"
#include "MenuParityUi.h"
#include "../packs/PacksUi.h"
#include "App.h"
#include "AudioRecordUi.h"
#include "BrowserUi.h"
#include "ClipEditor.h"
#include "CollabUi.h"
#include "ContextMenus.h"
#include "CursorAnchor.h"
#include "DeviceViews.h"
#include "HostedUi.h"
#include "Keys.h"
#include "HostedBodies.h"
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "MixerMeters.h"
#include "PluginUI.h"
#include "Theme.h"
#include "TrackModeUi.h"
#include "MixerHideUi.h"
#include "Widgets.h"
#include "Windows.h"
#include "RenderSheetUi.h"
#include "HarmonyUi.h"
#include "SystemMenu.h"
#include "../core/Harmony.h"
#include "ClipGridShared.h"
#include "../core/ClampSafe.h"

namespace gl::livelook {

SessionRec gRec;
AudioSessionRec gARec;
// N47-10: MIDI tracks armed with their arm buttons (this session; the reference also arms the selected
// MIDI track by itself). Audio tracks keep their mixer track's arm, as before.
std::set<int> gMidiArmed;
ColMap colMap(const Song& s, int nCols) {
  ColMap m;
  m.col.assign(static_cast<size_t>(std::max(0, nCols)), 0);
  m.hidden.assign(m.col.size(), 0);
  m.group.assign(m.col.size(), 0);
  int hideTo = -1;
  const std::vector<char> lanes = trackmodes::automationLanes(s, nCols);
  const std::vector<char> gaps = trackmodes::gapTracks(s, nCols);
  for (int t = 0; t < nCols; ++t) {
    if (t <= hideTo || (t < static_cast<int>(lanes.size()) && lanes[static_cast<size_t>(t)]) ||  // N52-10: an automation lane is the Arrangement's only
        (t < static_cast<int>(gaps.size()) && gaps[static_cast<size_t>(t)])) {                    // N53-04: no column for a gap track
      m.hidden[static_cast<size_t>(t)] = 1;
      m.col[static_cast<size_t>(t)] = std::max(0, m.n - 1);
      continue;
    }
    m.col[static_cast<size_t>(t)] = m.n++;
    if (trackmodes::isGroupTrack(s, t)) {
      m.group[static_cast<size_t>(t)] = 1;
      if (s.tracks[static_cast<size_t>(t)].gridFolded) hideTo = std::max(hideTo, t + s.tracks[static_cast<size_t>(t)].groupSize);  // (a group inside an open group: checkpoint 52)
    }
  }
  return m;
}

namespace {
// N48-04: the history's push count when a Session record began: once every part is done, the steps
// since (the scene, the new clip, its notes and length, the takes) become one undo step.
uint64_t gRecPushes0 = 0;
bool gRecSquash = false;
int gRecSquashTries = 0;  // frames left to retry while an edit group is still open (the audio takes' commit)
void squashRecording(App& a) {
  if (!gRecSquash || gRec.on || gARec.on || gARec.pending || a.doc.groupDepth() > 0) return;  // (the takes' group lands first)
  const uint64_t n = a.doc.history().pushCount() - gRecPushes0;
  if (n <= 1 || a.doc.squashSteps(static_cast<size_t>(n), "record clip") || ++gRecSquashTries > 10) gRecSquash = false, gRecSquashTries = 0;
}
bool midiTrack(const Song& s, int t) {
  return t >= 0 && t < static_cast<int>(s.tracks.size()) && trackmodes::clipAllowed(s, ClipKind::Pattern, t) &&
         trackmodes::modeOf(s, t) != TrackMode::Audio;
}
// The clip's content tick heard now (the transport tick less where the clip's content began).
double recContentTick(const App& a) { return a.engine.position() - static_cast<double>(a.engine.liveOrigin(gRec.heard)); }
// The track the engine plays the recorded clip on, -1 when it doesn't.
int recPlaysOn(const App& a) {
  if (gRec.clip == kNoId) return -1;
  if (gRec.heard >= 0 && a.engine.liveActive(gRec.heard) == gRec.clip) return gRec.heard;
  for (int t = 0; t < kMaxPlaylistTracks; ++t)
    if (a.engine.liveActive(t) == gRec.clip) return t;
  return -1;
}
bool recQueued(const App& a) {
  for (int t = 0; t < kMaxPlaylistTracks; ++t)
    if (a.engine.liveQueued(t) == gRec.clip) return true;
  return false;
}
// Clip and pattern to `bars` bars (in the recording's undo step while it records).
void recSetBars(App& a, int bars) {
  const Clip* c = a.doc.song().clip(gRec.clip);
  const Pattern* p = c ? a.doc.song().pattern(c->pattern) : nullptr;
  if (!p || bars < 1) return;
  const ObjectId pid = p->id, cid = c->id;
  const int spb = p->stepsPerBar;
  const Tick len = static_cast<Tick>(bars) * std::max<Tick>(1, a.doc.song().barTicks());
  auto fn = [&a, pid, cid, spb, bars, len] {
    a.doc.setPatternLength(pid, bars, spb);
    a.doc.editClip(cid, "record clip length", [len](Clip& x) { x.length = len; });
  };
  a.doc.amendStep(a.doc.history().stateSerial(), fn);  // K-670: in the newest step, so an undo while it records takes back the user's last edit
}
int sessionRecordSlotFor(App& a, int t, int k);
int audioRecordSlotFor(App& a, int t, int k);
// Checkpoint 59 (N58-08): a recorded or captured MIDI clip takes its track's name, as the reference names
// its takes (an empty clip made by hand stays unnamed until given one, N47-14).
void nameAfterTrack(App& a, ObjectId clip, int t) {
  const Song& s = a.doc.song();
  const Clip* c = s.clip(clip);
  if (!c || c->kind != ClipKind::Pattern || t < 0 || t >= static_cast<int>(s.tracks.size())) return;
  const std::string name = playlistTrackName(s, static_cast<size_t>(t));
  if (const Pattern* p = s.pattern(c->pattern); p && p->name.empty() && !name.empty())
    a.doc.editPattern(p->id, "clip name", [name](Pattern& x) { x.name = name; });
}
// Checkpoint 48: the slot Session record or Capture makes its clip in on track t: slot k when it is
// empty, else (k < 0) the selected slot of the track when empty, else the track's first empty slot
// at or after it. -1 when the track takes no MIDI clip.
int sessionRecordSlotFor(App& a, int t, int k) {
  const Song& s = a.doc.song();
  if (!midiTrack(s, t) || s.tracks[static_cast<size_t>(t)].locked) return -1;
  if (k >= 0) return slotClips(s, t, k).empty() ? k : -1;
  k = gSel.t == t && gSel.k >= 0 ? gSel.k : 0;
  while (!slotClips(s, t, k).empty()) ++k;
  return k;
}
// N47-01: an audio track's slot to record into: k when empty, else the selected (or first) empty one.
int audioRecordSlotFor(App& a, int t, int k) {
  const Song& s = a.doc.song();
  if (k < 0) k = gSel.t == t && gSel.k >= 0 ? gSel.k : 0;
  while (!slotClips(s, t, k).empty()) ++k;
  return k;
}
}  // namespace

bool sessionRecordTarget(const App& a, ObjectId& pattern, Tick& loopLength, double& origin) {
  if (!gRec.on || !gRec.started || !a.engine.playing()) return false;
  const int on = recPlaysOn(a);
  if (on < 0) return false;
  const Clip* c = a.doc.song().clip(gRec.clip);
  if (!c || c->kind != ClipKind::Pattern || !a.doc.song().pattern(c->pattern)) return false;
  pattern = c->pattern;
  loopLength = std::max<Tick>(1, a.doc.song().clipLength(*c));
  origin = static_cast<double>(a.engine.liveOrigin(on));
  return true;
}

double sessionRecordBars(const App& a) {
  const int on = gRec.on && gRec.started && a.engine.playing() ? recPlaysOn(a) : -1;
  if (on < 0) return -1;
  return (a.engine.position() - static_cast<double>(a.engine.liveOrigin(on))) / static_cast<double>(std::max<Tick>(1, a.doc.song().barTicks()));
}

namespace {
// N49-04: the notes the first armed MIDI track recorded go to every other armed MIDI track's new clip
// (on that track's own instrument), with the same length.
void copyToExtras(App& a) {
  if (gRec.extras.empty()) return;
  const Song& s = a.doc.song();
  const Clip* mc = s.clip(gRec.clip);
  const Pattern* mp = mc ? s.pattern(mc->pattern) : nullptr;
  if (!mp) return;
  std::vector<Note> notes;
  for (const auto& [ch, ns] : mp->notes) notes.insert(notes.end(), ns.begin(), ns.end());
  const int bars = mp->bars;
  const Tick len = s.clipLength(*mc);
  for (const auto& [xt, xc] : gRec.extras) {
    const Clip* c = a.doc.song().clip(xc);
    const Pattern* p = c ? a.doc.song().pattern(c->pattern) : nullptr;
    const Channel* ch = trackmodes::linkedChannel(a.doc.song(), xt);
    if (!ch)  // K-670: a track that plays a channel without being linked to it
      if (const std::vector<ObjectId> chs = playedChannels(a.doc.song(), xt); !chs.empty()) ch = a.doc.song().channel(chs.front());
    if (!p || !ch) continue;
    const ObjectId pid = p->id, chId = ch->id, clipId = xc;
    const int spb = p->stepsPerBar;
    a.doc.setPatternLength(pid, bars, spb);
    a.doc.editSong("record clip", [&notes, pid, chId, clipId, len](Song& x) {
      if (Pattern* xp = x.pattern(pid)) xp->notes[chId] = notes;
      if (Clip* cc = x.clip(clipId)) cc->length = len;
    });
  }
  gRec.extras.clear();
}
}  // namespace

void stopSessionRecord(App& a) {
  if (gARec.on) {  // the takes are written over the next frames, then placed in their slots
    gARec.on = false;
    gARec.pending = true;
  }
  if (!gRec.on) return;
  // A new clip keeps the whole bars it recorded (at least one), as the reference cuts it at the launch grid.
  if (gRec.grow && gRec.started && a.doc.song().clip(gRec.clip)) {
    const Tick bar = std::max<Tick>(1, a.doc.song().barTicks());
    const double at = a.engine.playing() && recPlaysOn(a) == gRec.heard ? recContentTick(a) : gRec.lastAt;  // (stopped, or another clip plays there now)
    const int bars = static_cast<int>(std::clamp<double>(std::ceil(std::max(1.0, at) / static_cast<double>(bar)), 1.0, kSceneBars));
    const Clip* c = a.doc.song().clip(gRec.clip);
    if (c && bars < static_cast<int>(a.doc.song().clipLength(*c) / bar)) recSetBars(a, bars);
  }
  copyToExtras(a);
  gRec.on = false;
  gRec.launchTries = 0;
  squashRecording(a);
}

void startSessionRecord(App& a, int t, int k) {
  const Song& s = a.doc.song();
  gRecPushes0 = a.doc.history().pushCount();
  gRecSquash = true;
  // N48-01: the reference records into the selected scene in all armed tracks: every armed audio track
  // of the grid, and the armed MIDI track (the selected one, else the first armed).
  int audioT = -1;
  if (t >= 0 && t < static_cast<int>(s.tracks.size()) && trackmodes::modeOf(s, t) == TrackMode::Audio && trackArmed(a, t)) audioT = t;
  for (int i = 0; i < gridColumns(s) && audioT < 0; ++i)
    if (trackmodes::modeOf(s, i) == TrackMode::Audio && trackArmed(a, i)) audioT = i;
  int midiT = t >= 0 ? t : selectedTrack(a);
  if (!midiTrack(s, midiT) || !trackArmed(a, midiT)) {
    midiT = -1;
    for (int i = 0; i < gridColumns(s) && midiT < 0; ++i)
      if (midiTrack(s, i) && trackArmed(a, i)) midiT = i;
  }
  if (padsview::layerRecording()) padsview::toggleLayerRecord(a, padsview::layerRecordClip());  // K-670: one of the two records at a time
  if (audioT < 0 && midiT < 0) {
    gRecSquash = false;
    a.notify(i18n::tr("Arm a track to record into, or select a MIDI track"), true);
    return;
  }
  const int scene = k >= 0 ? k : selectedScene();  // the selected scene
  if (!a.engine.playing()) {  // N48-03: from a stopped transport the count-in plays first, as the reference's
    if (a.engine.mode() != PlayMode::Song) a.engine.setMode(PlayMode::Song);  // grid-1118: over the arrangement
    if (a.countInBars > 0) a.engine.playWithCountIn(static_cast<double>(a.countInBars * std::max<Tick>(1, s.barTicks())));
    else if (audioT >= 0 && midiT < 0) a.engine.play();
    // N49-02: with a MIDI part the new clip's launch starts the transport, so the audio takes and the
    // notes begin on the same tick (a play first made the launch wait for the next bar).
  }
  if (audioT >= 0) {
    // N47-01: the armed audio tracks record their inputs in the clip launch mode; the takes land in
    // their slots of the scene when the recording stops.
    gARec = {};
    gARec.track = audioT, gARec.slot = audioRecordSlotFor(a, audioT, scene), gARec.on = true;
    gARec.waitUntil = a.now + 1.0;
    ensureScene(a, gARec.slot);
  }
  if (midiT < 0) return;
  gRec = {};
  gRec.track = midiT;
  // The clip the track plays (no slot named): the new notes join it.
  if (const Clip* c = a.doc.song().clip(a.engine.liveActive(midiT)); k < 0 && c && c->kind == ClipKind::Pattern && a.engine.playing()) {
    gRec.clip = c->id;
    gRec.on = true;
    return;
  }
  int mk = k >= 0 ? sessionRecordSlotFor(a, midiT, k) : -1;
  if (k < 0 &&!a.doc.song().tracks[static_cast<size_t>(midiT)].locked) {  // the selected scene's slot, or the next empty one below
    mk = std::max(0, scene);
    while (!slotClips(a.doc.song(), midiT, mk).empty()) ++mk;
  }
  ObjectId clip = kNoId;
  if (mk < 0 || !newMidiClipIn(a, midiT, mk, &clip)) {
    if (a.doc.song().tracks[static_cast<size_t>(midiT)].locked) a.warn("This track is locked: " + playlistTrackName(a.doc.song(), static_cast<size_t>(midiT)));  // K-581
    else a.notify(i18n::tr("No empty slot to record into"), true);
    if (audioT >= 0 && !a.engine.playing() && a.countInBars <= 0) a.engine.play();
    squashRecording(a);
    return;
  }
  nameAfterTrack(a, clip, midiT);  // checkpoint 59 (N58-08): a recorded clip is named after its track
  gRec.clip = clip;
  gRec.grow = true;
  gRec.on = true;
  gRec.launchTries = 30, gRec.waitUntil = a.now + 10.0;
  // N49-04: every other armed MIDI track records too: a new clip in its slot of the same scene, which
  // plays beside the first and takes the same notes when the recording stops (the same input reaches
  // every armed track, as the reference's).
  gRec.extras.clear();
  for (int i = 0; i < gridColumns(a.doc.song()); ++i) {
    if (i == midiT || !midiTrack(a.doc.song(), i) || !trackArmed(a, i) || a.doc.song().tracks[static_cast<size_t>(i)].locked) continue;
    if (!slotClips(a.doc.song(), i, mk).empty()) continue;
    ObjectId xc = kNoId;
    if (newMidiClipIn(a, i, mk, &xc)) {
      nameAfterTrack(a, xc, i);
      gRec.extras.push_back({i, xc});
    }
  }
}

namespace {
// K-94: a deletion waiting for the take of a track it deletes.
struct Waiting {
  std::vector<int> tracks;
  std::function<void(const std::vector<int>&)> run;
  int frames = 0;  // left until it no longer waits
} gWaiting;
bool recordingInto(const App& a, int t) {
  if (t < 0) return false;
  if (gRec.on && (t == gRec.track || std::any_of(gRec.extras.begin(), gRec.extras.end(), [t](const auto& e) { return e.first == t; }))) return true;
  return (gARec.on || gARec.pending) && trackmodes::modeOf(a.doc.song(), t) == TrackMode::Audio && trackArmed(a, t);
}
}  // namespace

void afterRecording(App& a, const std::vector<int>& tracks, std::function<void(const std::vector<int>&)> run) {
  if (std::none_of(tracks.begin(), tracks.end(), [&a](int t) { return recordingInto(a, t); })) return run(tracks);
  stopSessionRecord(a);
  gWaiting = {tracks, std::move(run), 600};
}

void recordTracksPlaced(const std::vector<int>& to) {
  const auto at = [&to](int t) { return trackorder::movedTrack(to, t); };
  gRec.track = at(gRec.track), gARec.track = at(gARec.track);
  for (auto& e : gRec.extras) e.first = at(e.first);
  std::vector<int> left;
  for (int t : gWaiting.tracks)
    if (const int n = at(t); n >= 0) left.push_back(n);
  gWaiting.tracks = std::move(left);
}

void sessionRecordFrame(App& a) {
  if (!gRec.on && gRec.launchTries <= 0 && !gARec.on && !gARec.pending && !gRecSquash && !gWaiting.run) return;  // nothing records
  squashRecording(a);  // (a squash the audio commit's open edit group put off)
  if (gWaiting.run && ((!gRec.on && !gARec.on && !gARec.pending && !gRecSquash && !a.recorder.active()) || --gWaiting.frames <= 0)) {
    const Waiting w = std::exchange(gWaiting, {});
    if (!w.tracks.empty()) w.run(w.tracks);
  }
  const Song& s = a.doc.song();
  const bool rolls = a.engine.playing();  // (in the count-in too)
  if (gARec.pending && !a.audioRecSession) gARec.pending = false;  // stopped before there was a take: none will come
  if ((gRec.on || gARec.on) && !padsview::sessionShown(a)) stopSessionRecord(a);  // the Pads window was closed: the grid plays no more
  if (gRec.on && gRec.rolled && !rolls) {  // stopped (in the count-in too: its launch must not start the transport again)
    gRec.launchTries = 0;
    stopSessionRecord(a);
  }
  gRec.rolled = gRec.rolled || rolls;
  if (gRec.launchTries > 0) {  // the new clips play once the engine has them all (the program is rebuilt after the edit)
    const auto p = a.engine.program();
    bool there = p && p->liveClipIndex(gRec.clip) >= 0;
    for (const auto& e : gRec.extras) there = there && (e.first < 0 || !s.clip(e.second) || p->liveClipIndex(e.second) >= 0);
    if (gRec.track < 0 || !s.clip(gRec.clip)) {
      gRec.launchTries = 0;
    } else if (!there) {
      if (a.now > gRec.waitUntil) gRec.launchTries = 0;
    } else {
      if (recPlaysOn(a) >= 0 || recQueued(a)) gRec.launchTries = 0;
      else --gRec.launchTries, launch(a, gRec.clip);
      for (const auto& [xt, xc] : gRec.extras)  // N49-04: the other armed tracks' clips start with it
        if (xt >= 0 && s.clip(xc) && a.engine.liveActive(xt) != xc && a.engine.liveQueued(xt) != xc) launch(a, xc);
    }
  }
  if (gARec.on && gARec.track < 0) gRecSquash = false, stopSessionRecord(a);  // K-94: its track was deleted elsewhere (a partner, an undo)
  if (gARec.on && rolls) gARec.waitUntil = 0;
  else if (gARec.on && gRec.on && !gRec.rolled) gARec.waitUntil = a.now + 1.0;  // N49-02: the MIDI clip's launch has not started it yet
  else if (gARec.on && a.now > gARec.waitUntil) gARec.on = false, gARec.pending = true;  // the transport stopping ends the audio part (the takes then land)
  if (!gRec.on) return;
  const Clip* c = s.clip(gRec.clip);
  if (!c || gRec.track < 0) {  // the clip was deleted (or undone), or its track was
    gRec.on = false;
    gRecSquash = false;  // (that deletion stays a step of its own: undone, the notes are back)
    return;
  }
  const int on = recPlaysOn(a);
  if (on >= 0) gRec.heard = on;
  if (!gRec.started) {
    if (on >= 0 && a.engine.playing() && !a.engine.countingIn()) gRec.started = true;
    else if (a.engine.countingIn()) gRec.launchTries = std::max(gRec.launchTries, 2);  // N49-01: it records once the count-in is done
    else if (gRec.launchTries == 0 && !recQueued(a)) gRec.on = false;  // it never played
    return;
  }
  if (!a.engine.playing() || on < 0) {  // the transport stopped, or the track plays another clip or none
    stopSessionRecord(a);
    return;
  }
  const double at = recContentTick(a);
  const Tick bar = std::max<Tick>(1, s.barTicks());
  if (at < gRec.lastAt - static_cast<double>(bar / 2)) gRec.grow = false;  // it looped: its length stays
  gRec.lastAt = at;
  if (gRec.grow) {  // half a bar before its end, a new clip grows by a bar (up to a scene's length)
    const Tick len = s.clipLength(*c);
    const int bars = static_cast<int>(len / bar);
    if (bars >= kSceneBars) gRec.grow = false;
    else if (at > static_cast<double>(len - bar / 2)) recSetBars(a, bars + 1);
  }
}

bool sessionRecordAudio(const App& a) { return gARec.on && a.engine.playing(); }

bool audioTakePending(const App&) { return gARec.pending || gARec.on; }

void notifyTakeOnNewTrack(App& a, int track) {
  char text[256];
  std::snprintf(text, sizeof text, i18n::tr("The track was deleted: its recording is on a new track, %s"), playlistTrackName(a.doc.song(), static_cast<size_t>(track)).c_str());
  a.notify(text);
}

bool audioTakesCommitted(App& a, const std::vector<ObjectId>& clips, const std::vector<std::pair<ObjectId, int>>& redirected) {
  if (!gARec.pending && !gARec.on) return false;
  const int t = gARec.track, k = gARec.slot;
  gARec.on = gARec.pending = false;
  const Song& s = a.doc.song();
  const Tick st = sceneTicks(s), bar = std::max<Tick>(1, s.barTicks());
  // Each armed grid track's take goes into its own slot of the scene (when empty), whole bars up to a
  // scene; a take anywhere else (a new take track, a track out of the grid) is dropped.
  ObjectId mine = kNoId;
  int mineTrack = t;
  a.doc.beginGroup("record clip");
  int own = -1;  // K-94: the new track of a take whose track is gone
  // K-581: a take for a locked track (clip, that track): the scene's slot on the free track it went to, or on the
  // nearest free one when that slot has a clip.
  for (const std::pair<ObjectId, int>& moved : redirected) {
    const ObjectId id = moved.first;
    const int from = moved.second;
    const Clip* c = a.doc.song().clip(id);
    if (!c) continue;
    int to = c->track;
    const Tick at = static_cast<Tick>(k) * st, len = gl::clampSafe<Tick>((a.doc.song().clipLength(*c) + bar - 1) / bar * bar, bar, st);
    for (const int i : slotClips(a.doc.song(), to, k))
      if (a.doc.song().playlist[static_cast<size_t>(i)].id != id) {
        to = cliplock::freeTrack(a.doc.song(), from, at, at + st, {}, id);
        break;
      }
    if (to < 0) continue;
    a.doc.editSong("record clip", [&](Song& x) {
      if (static_cast<int>(x.tracks.size()) <= to) x.tracks.resize(static_cast<size_t>(to) + 1);
      if (Clip* m = x.clip(id)) m->track = to, m->start = at, m->length = len, m->muted = false;
    });
    if (from == t) mine = id, mineTrack = to;
  }
  for (ObjectId id : clips) {
    const Clip* c = a.doc.song().clip(id);
    if (!c) continue;
    int ct = c->track;
    const Channel* tc = a.doc.song().channel(c->source);
    const ObjectId tm = tc ? tc->mixerTrack : kNoId;
    if (t < 0 && tm != kNoId && tm != a.doc.song().masterId() && trackmodes::recordTrack(a.doc.song(), tm) < 0) {
      // K-94: its track was deleted while it recorded (by a partner, an undo): the take gets a track of its own
      int nt = -1;
      a.doc.editSong("record clip", [&](Song& x) {
        if (nt = addTrackForTake(x, tm); nt < 0) return;
        if (MixerTrack* m = x.mixerTrack(tm)) m->armed = true;  // (as it was; below asks for it)
        if (Clip* cc = x.clip(id)) cc->track = nt;
      });
      c = a.doc.song().clip(id);
      if (nt >= 0) own = ct = nt;
    }
    bool taken = false;  // another clip (not this take, which may sit in the slot already) holds the slot
    for (const int i : slotClips(a.doc.song(), ct, k)) taken = taken || a.doc.song().playlist[static_cast<size_t>(i)].id != id;
    const MixerTrack* mx = ct >= 0 ? trackmodes::linkedMixer(a.doc.song(), ct) : nullptr;
    if (ct < 0 || ct >= gridColumns(a.doc.song()) || trackmodes::modeOf(a.doc.song(), ct) != TrackMode::Audio || taken || !mx || !mx->armed ||
        (a.doc.song().channel(c->source) && a.doc.song().channel(c->source)->mixerTrack != mx->id)) {  // (K-94: its own track is gone, this is a neighbour)
      a.doc.removeClip(id);
      continue;
    }
    const Tick len = gl::clampSafe<Tick>((a.doc.song().clipLength(*c) + bar - 1) / bar * bar, bar, st);
    const Rgb col = a.doc.song().tracks[static_cast<size_t>(ct)].color;
    a.doc.editClip(id, "record clip", [k, st, len](Clip& x) { x.start = static_cast<Tick>(k) * st, x.length = len, x.muted = false; });
    a.doc.editSong("record clip", [&](Song& x) {  // N47-14: the track's colour
      if (const Clip* cc = x.clip(id))
        if (Channel* ch = x.channel(cc->source)) ch->color = col;
    });
    if (ct == t) mine = id, mineTrack = t;
  }
  a.doc.endGroup();
  if (own >= 0) notifyTakeOnNewTrack(a, own);
  if (mine != kNoId) {
    if (!gRec.on) {  // (a MIDI part still recording keeps its own clip to launch)
      selectSlot(a, mineTrack, k);
      gRec = {};
      gRec.clip = mine, gRec.track = mineTrack;
      if (a.engine.playing()) gRec.launchTries = 30, gRec.waitUntil = a.now + 10.0;  // (not after a Stop) it plays (as the reference's recorded clip goes on looping)
    } else {
      launch(a, mine);
    }
    if (mineTrack == t) a.notify(i18n::tr("Recorded into the clip slot"));  // (else the caller names both tracks)
  }
  squashRecording(a);
  return true;
}

bool trackArmed(const App& a, int t) {
  const Song& s = a.doc.song();
  if (t < 0 || t >= static_cast<int>(s.tracks.size())) return false;
  if (trackmodes::modeOf(s, t) == TrackMode::Audio) {
    const MixerTrack* m = trackmodes::linkedMixer(s, t);
    return m && m->armed;
  }
  return midiTrack(s, t) && (gMidiArmed.count(t) > 0 || t == selectedTrack(const_cast<App&>(a)));
}

bool midiArmedByHand(int t) { return gMidiArmed.count(t) > 0; }

void toggleMidiArm(App& a, int t, bool exclusive) {
  if (!midiTrack(a.doc.song(), t)) return;
  const bool on = !gMidiArmed.count(t);
  if (exclusive) gMidiArmed.clear();  // as the reference: one arm at a time unless Cmd is held
  if (on) gMidiArmed.insert(t);
  else gMidiArmed.erase(t);
}

}  // namespace gl::livelook
