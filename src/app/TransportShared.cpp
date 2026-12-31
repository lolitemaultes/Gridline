// Gridline - the arrangement's origin, the clip grid's place in the song and the loop brace. See
// TransportShared.h (K-534: moved out of LiveLook.cpp unchanged).
#include "TransportShared.h"

#include <algorithm>
#include <utility>
#include <vector>
#include "../core/I18n.h"
#include "../core/Meter.h"
#include "App.h"
#include "CaptureUi.h"
#include "LayoutPresets.h"
#include "ClipGridView.h"
#include "ClipGridShared.h"
#include "PluginIcons.h"
#include "NameFit.h"
#include "SessionRecord.h"
#include "ClipGridShared.h"
#include "PadsView.h"
#include "AutomationEditor.h"
#include "LiveGrid.h"
#include "PixelGrid.h"
#include <cctype>
#include <cstdlib>
#include <map>
#include <set>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/EffectSlots.h"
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

namespace gl::arrangement {

bool gridHidden(const App& a) {
  const Song& s = a.doc.song();
  if (s.live.areaEnd <= 0) return false;
  const layout::Preset p = layoutui::active();
  return s.live.gridOnly || p == layout::Preset::Tracker;
}

Tick arrangementOrigin(const App& a) { return gridHidden(a) ? std::max<Tick>(0, a.doc.song().live.areaEnd) : 0; }

Tick songOrigin(const App& a) { return a.engine.mode() == PlayMode::Song ? arrangementOrigin(a) : 0; }

Tick songTickOf(const App& a, Tick t) {
  const Tick o = arrangementOrigin(a);
  return t >= o ? t - o : t;
}

bool arrangementClip(const App& a, const Clip& c) { return !gridHidden(a) || c.start >= a.doc.song().live.areaEnd; }

void withoutGridClips(const App& a, Song& s, const std::function<void(Song&)>& fn) {
  std::vector<std::pair<size_t, Clip>> grid;  // (index, clip), in order
  const Tick end = gridHidden(a) ? s.live.areaEnd : 0;
  if (end > 0)
    for (size_t i = 0; i < s.playlist.size(); ++i)
      if (s.playlist[i].start < end) grid.emplace_back(i, s.playlist[i]);
  if (!grid.empty())
    s.playlist.erase(std::remove_if(s.playlist.begin(), s.playlist.end(), [end](const Clip& c) { return c.start < end; }), s.playlist.end());
  fn(s);
  for (auto& [i, c] : grid) s.playlist.insert(s.playlist.begin() + static_cast<std::ptrdiff_t>(std::min(i, s.playlist.size())), std::move(c));
}

bool loopOn(const App& a) {
  const Song& s = a.doc.song();
  return s.cycleOn && s.cycleEnd > s.cycleStart;
}

bool recordRange(const App& a, Tick& from, Tick& to) {
  from = a.playlist.selStart, to = a.playlist.selEnd;
  return to > from;
}

void setLoopBrace(App& a, Tick from, Tick to, bool on) {
  from = std::max<Tick>(0, from);
  if (to <= from) return;
  const Song& s = a.doc.song();
  if (s.cycleStart == from && s.cycleEnd == to && s.cycleOn == on) return;
  // As Smooth's cycle (R04-10): transport state, no undo step; saved with the Set.
  a.doc.patchSong([from, to, on](Song& x) { x.cycleStart = from, x.cycleEnd = to, x.cycleOn = on; });
}

void toggleLoop(App& a) {
  const Song& s = a.doc.song();
  if (s.cycleEnd > s.cycleStart) {  // the brace stays where it is; Loop turns on or off
    a.doc.patchSong([](Song& x) { x.cycleOn = !x.cycleOn; });
    return;
  }
  // No brace yet: the time selection's, else four bars from the play position.
  const Tick org = arrangementOrigin(a);
  if (a.playlist.selEnd > a.playlist.selStart) {
    setLoopBrace(a, std::max(org, a.playlist.selStart), std::max(org, a.playlist.selEnd), true);
    return;
  }
  const MeterMap mm(s);
  const Tick from = mm.barStartAt(std::max(org, static_cast<Tick>(a.engine.position())));
  Tick to = from;
  for (int k = 0; k < 4; ++k) {
    to = mm.nextBar(to);
  }
  setLoopBrace(a, from, to, true);
}

void loopFromSelection(App& a) {
  const Tick org = arrangementOrigin(a);
  if (a.playlist.selEnd > a.playlist.selStart) {
    setLoopBrace(a, std::max(org, a.playlist.selStart), std::max(org, a.playlist.selEnd), true);
    return;
  }
  // No time selection: the selected clips' span, as the reference's Loop Selection.
  const Song& s = a.doc.song();
  Tick lo = -1, hi = -1;
  for (const Clip& c : s.playlist) {
    if (a.playlist.selected.count(c.id) && c.start >= org) {
      lo = lo < 0 ? c.start : std::min(lo, c.start);
      hi = std::max(hi, c.start + s.clipLength(c));
    }
  }
  if (lo >= 0 && hi > lo) {
    setLoopBrace(a, lo, hi, true);
  } else {
    a.setHint(i18n::tr("Select a time range or clips in the Arrangement first: the loop brace then frames it"));
  }
}

}  // namespace gl::arrangement

// ---- K-534 D4c: the control bar's Capture, Arrangement record, the per-frame transport and Consolidate (moved
// from LiveLook.cpp unchanged) ----
namespace gl::livelook {

int captureNow(App& a) { return capture::run(a); }  // K-479: the Launchpad's Capture is Capture what I just played

// ------------------------------------------------ arrangement record ----
// N48-11: with Arrangement record on, what the clip grid plays is written into the arrangement when
// the transport stops (or the record button goes off): each track's launched clip, one copy per
// pass, from its launch to the next launch or stop, as the reference records session launches.
namespace {
struct CapSeg {
  int track = 0;
  ObjectId clip = kNoId;
  Tick origin = 0, from = 0, to = 0;  // clip-launch clock ticks: the clip's content tick 0, the stretch it played
  Tick off = 0;                       // arrangement tick = clock tick + off
};
// The clip-launch mode runs its own clock (it starts again at 0 when the first launch leaves the
// arrangement's playback), so the capture keeps the arrangement's time itself: it goes on from where
// the arrangement played, frame by frame, and each stretch notes how its clock maps onto it.
struct Capture {
  bool on = false;
  double arrNow = 0;           // the arrangement tick now
  double lastPos = 0;          // the transport last frame
  PlayMode lastMode = PlayMode::Song;
  double liveStart = -1;       // the clip-launch clock when the capture first saw it run
  std::map<int, CapSeg> open;  // by track
  std::vector<CapSeg> done;
} gCap;

Tick capDest(const CapSeg& sg, Tick t) { return t + sg.off; }

// Checkpoint 60 (N59-03): one take is one undo step, as the reference's: the edits made while
// Arrangement record ran (the knob moves' own values), the launches written at the stop, the
// automation recorded with them and the audio takes become one step once all of them are in.
uint64_t gCapPushes0 = 0;
bool gCapSquash = false;
int gCapSquashTries = 0;
void squashCapture(App& a) {
  if (!gCapSquash || gCap.on || a.doc.groupDepth() > 0 || a.audioRecSession || a.audioRecFinishing) return;
  const uint64_t n = a.doc.history().pushCount() - gCapPushes0;
  if (n <= 1 || a.doc.squashSteps(static_cast<size_t>(n), "record into the arrangement") || ++gCapSquashTries > 10) {
    gCapSquash = false, gCapSquashTries = 0;
  }
}

void writeCapture(App& a) {
  std::vector<CapSeg> segs;
  for (const auto& sg : gCap.done)
    if (sg.to > sg.from) segs.push_back(sg);
  if (segs.empty()) return;
  int placed = 0;
  std::map<ObjectId, Clip> launched;  // the launched clips (grid clips: set aside during the edit)
  for (const CapSeg& sg : segs)
    if (const Clip* c = a.doc.song().clip(sg.clip)) launched.emplace(c->id, *c);
  a.doc.editSong("record clips into the arrangement", [&](Song& song) { withoutGridClips(a, song, [&](Song& s) {  // N53-02
    for (CapSeg sg : segs) {
      const auto src = launched.find(sg.clip);
      if (src == launched.end()) continue;
      const Clip& c = src->second;
      const Tick len = std::max<Tick>(1, s.clipLength(c));
      if (c.launchOnce) sg.to = std::min(sg.to, sg.origin + len);  // N53-02: a one-shot plays (and is written) once
      const Tick d0 = capDest(sg, sg.from), d1 = capDest(sg, sg.to);
      if (d1 <= d0) continue;
      const std::set<int> tr{sg.track};
      // The destination is cleared (clips across its edges are cut), then filled pass by pass.
      const std::set<ObjectId> under = chop::isolateRange(s, d0, d1, tr);
      s.playlist.erase(std::remove_if(s.playlist.begin(), s.playlist.end(), [&](const Clip& x) { return under.count(x.id) > 0; }),
                       s.playlist.end());
      std::set<ObjectId> before;
      for (const auto& x : s.playlist)
        if (x.track == sg.track) before.insert(x.id);
      Tick o = sg.origin;
      if (o + len <= sg.from) o += (sg.from - o) / len * len;
      // Checkpoint 59 (N58-13): a launch that played several passes is one looping clip (K-114's loop),
      // as the reference records a launch: not one clip per pass. A single pass stays a plain copy.
      const Tick passes = (sg.to - o + len - 1) / len;
      if (passes > 1 && !c.launchOnce) {
        Clip n = c;
        n.id = s.allocateId();
        n.start = capDest(sg, o);
        n.length = len;
        n.launched = false, n.launchOnce = false, n.launchSet = ClipLaunch{};
        n.takeGroup = kNoId, n.take = 0;
        n.group = kNoId;
        TempoMap tm;
        tm.build(s);
        n = withClipLoop(s, tm, n, true);
        n.length = passes * len;
        s.playlist.push_back(n);
        o = sg.to;  // (no passes left to copy)
      }
      for (int guard = 0; o < sg.to && guard < 4096; o += len, ++guard) {
        if (o + len <= sg.from) continue;
        Clip n = c;
        n.id = s.allocateId();
        n.start = capDest(sg, o);
        n.launched = false, n.launchOnce = false, n.launchSet = ClipLaunch{};  // (an arrangement clip plays where it lies)
        n.takeGroup = kNoId, n.take = 0;
        n.group = kNoId;
        s.playlist.push_back(n);
      }
      // Only the part played stays: the passes are cut at the stretch's edges, the rest goes.
      const std::set<ObjectId> inside = chop::isolateRange(s, d0, d1, tr);
      s.playlist.erase(std::remove_if(s.playlist.begin(), s.playlist.end(),
                                      [&](const Clip& x) { return x.track == sg.track && !before.count(x.id) && !inside.count(x.id); }),
                       s.playlist.end());
      placed += static_cast<int>(inside.size());
    }
  }); });
  const int launches = static_cast<int>(segs.size());
  std::printf("arrangement record: %d %s from %d %s\n", placed, placed == 1 ? "clip" : "clips", launches, launches == 1 ? "launch" : "launches");
  std::fflush(stdout);
  // Checkpoint 60 (N59-10): "1 clip", the i18n way (both forms translatable).
  if (placed > 0) a.notify(i18n::plural(placed, "%d clip recorded into the arrangement", "%d clips recorded into the arrangement"));
}

void captureFrame(App& a) {
  const bool want = a.recordArmed && a.engine.playing() && !a.engine.countingIn();
  const int nTracks = std::min<int>(static_cast<int>(a.doc.song().tracks.size()), kMaxPlaylistTracks);
  // K-100: the Pads view's Record set (Studio, Smooth, Tracker) writes after the live area too.
  const Tick o = padsview::sessionShown(a) ? std::max<Tick>(0, a.doc.song().live.areaEnd) : arrangementOrigin(a);
  static bool wasPlaying = false;  // the transport ran last frame
  const bool startedNow = !wasPlaying && a.engine.playing();
  wasPlaying = a.engine.playing();
  squashCapture(a);  // N59-03 (the take before)
  if (want && !gCap.on) {
    gCap = Capture{};
    gCap.on = true;
    gCapPushes0 = a.doc.history().pushCount(), gCapSquash = false;  // N59-03
    gCap.lastPos = a.engine.position();
    gCap.lastMode = a.engine.mode();
    // From the arrangement's play position (a capture begun while the grid plays: the arrangement's start).
    gCap.arrNow = gCap.lastMode == PlayMode::Live ? static_cast<double>(o) : std::max(gCap.lastPos, static_cast<double>(o));
    // N53-02: a transport started with the capture began its clip-launch clock at 0, a frame ago: the
    // launches it plays are recorded from their start (not from where the first frame saw the clock).
    if (startedNow && gCap.lastMode == PlayMode::Live) gCap.liveStart = 0;
  }
  if (!gCap.on) return;
  if (want) {
    const double pos = a.engine.position();
    const PlayMode mode = a.engine.mode();
    const bool sameClock = mode == gCap.lastMode && pos >= gCap.lastPos;
    // A clock that changed this frame: what ends ends where the old clock stood.
    const double endPos = sameClock ? pos : gCap.lastPos;
    if (sameClock) gCap.arrNow += pos - gCap.lastPos;
    const PlayMode wasMode = gCap.lastMode;
    const double prevPos = gCap.lastPos;  // N59-03: where the clock stood last frame
    gCap.lastPos = pos, gCap.lastMode = mode;
    // N53-02: the clip-launch clock starting (again) during the capture starts at 0: what it plays is
    // recorded from its start. A capture begun while it already ran records from that moment on.
    // grid-1118: under the arrangement (song mode) the launches run on the song position itself.
    if (gCap.liveStart < 0) gCap.liveStart = mode == PlayMode::Live && !sameClock && wasMode != PlayMode::Live ? 0.0 : pos;
    const Tick beat = std::max<Tick>(1, a.doc.song().beatTicks());
    for (int t = 0; t < nTracks; ++t) {
      const ObjectId act = mode == PlayMode::Live || mode == PlayMode::Song ? a.engine.liveActive(t) : kNoId;  // grid-1118
      const Tick org = a.engine.liveOrigin(t);
      auto it = gCap.open.find(t);
      // Checkpoint 59 (N58-13): a clip that loops on starts its next pass a whole number of its
      // lengths after its launch: the same launch, one stretch (written as one looping clip).
      bool nextPass = false;
      if (it != gCap.open.end() && act == it->second.clip && org > it->second.origin && sameClock) {
        if (const Clip* lc = a.doc.song().clip(act)) {
          const Tick len = std::max<Tick>(1, a.doc.song().clipLength(*lc));
          nextPass = (org - it->second.origin) % len == 0;
        }
      }
      if (it != gCap.open.end() && !nextPass && (act != it->second.clip || org != it->second.origin || !sameClock)) {
        Tick stopAt = static_cast<Tick>(endPos);
        if (act == kNoId && sameClock && t < static_cast<int>(a.doc.song().tracks.size())) {
          // Checkpoint 60 (N59-03): a clip stopped (by a scene, or its track's stop) stopped on its launch
          // grid, between last frame and this one: it ends there, not where this frame saw the clock
          // (a tick or more later: 385 ticks for a one-bar stretch).
          const Song& song = a.doc.song();
          const Clip* lc = song.clip(it->second.clip);
          const Tick g = launchGridTicks(song, song.tracks[static_cast<size_t>(t)].launch, lc ? song.clipLength(*lc) : 0);
          if (g > 0) {
            const Tick snap = static_cast<Tick>(std::floor(endPos / static_cast<double>(g))) * g;
            if (static_cast<double>(snap) >= std::floor(prevPos)) stopAt = snap;
          }
        }
        it->second.to = act != kNoId && sameClock ? std::max(it->second.from, org) : std::max(it->second.from, stopAt);
        gCap.done.push_back(it->second);
        gCap.open.erase(it);
      }
      if (act != kNoId && !gCap.open.count(t)) {
        CapSeg sg;
        sg.track = t, sg.clip = act, sg.origin = org;
        // This clock's tick 0 in the arrangement, on the beat grid (the clock restarts on a launch).
        const double off = gCap.arrNow - pos;
        sg.off = static_cast<Tick>(std::llround(off / static_cast<double>(beat))) * beat;
        // N53-02 (checkpoint 54): a clip already playing when the capture began is written from the
        // arrangement tick the capture began at (not from the first frame's clock, a few ticks late).
        const Tick here = static_cast<Tick>(std::llround(gCap.arrNow)) - sg.off;
        sg.from = std::max(org, std::min(static_cast<Tick>(gCap.liveStart), here));
        // Checkpoint 59: the rounding to the beat never puts the take before the Arrangement's start
        // (into the clip grid's storage): a beat later then.
        for (int guard = 0; capDest(sg, sg.from) < o && guard < 64; ++guard) sg.off += beat;
        gCap.open[t] = sg;
      }
    }
    return;
  }
  for (auto& [t, sg] : gCap.open) {  // the transport stopped (or recording went off): the open stretches end here
    sg.to = std::max(sg.from, static_cast<Tick>(gCap.lastPos));
    gCap.done.push_back(sg);
  }
  gCap.open.clear();
  gCap.on = false;
  writeCapture(a);
  gCap.done.clear();
  gCapSquash = true, gCapSquashTries = 0;  // N59-03: once the automation and audio takes are in
}
}  // namespace

void toggleArrangementRecord(App& a) {
  a.recordArmed = !a.recordArmed;
}

void consolidate(App& a) {
  const Song& s = a.doc.song();
  std::map<int, std::set<ObjectId>> byTrack;
  std::map<int, bool> audio;
  for (const Clip& c : s.playlist) {
    if (a.playlist.selected.count(c.id) && arrangementClip(a, c) && c.kind != ClipKind::Automation) {
      byTrack[c.track].insert(c.id);
      audio[c.track] = audio[c.track] || c.kind == ClipKind::Audio;
    }
  }
  bool any = false;
  for (const auto& [t, ids] : byTrack) {
    any = any || ids.size() >= 2 || audio[t];
  }
  if (!any) {
    a.notify(byTrack.empty() ? i18n::tr("Select clips in the Arrangement to consolidate them") : i18n::tr("Select two or more MIDI clips on a track, or audio clips, to consolidate them"),
             true);
    return;
  }
  const std::string dir = renderedDir(a);
  const double sr = a.engine.sampleRate();
  std::set<ObjectId> made;
  a.doc.beginGroup("consolidate clips");
  for (const auto& entry : byTrack) {
    const int t = entry.first;
    const std::set<ObjectId>& ids = entry.second;
    if (!audio[t]) {
      if (ids.size() >= 2) {
        if (const ObjectId nc = ops::mergeClips(a.doc, ids)) {
          made.insert(nc);
        }
      }
      continue;
    }
    ObjectId nid = kNoId;
    // Checkpoint 57 (N56-10): the rendered clip keeps the colour its clips had (an audio clip's sound's,
    // else the track's), as the reference keeps the track's colour; not the render's neutral grey.
    const Song& cur = a.doc.song();
    Rgb keep = t < static_cast<int>(cur.tracks.size()) ? cur.tracks[static_cast<size_t>(t)].color : Rgb{};
    for (const ObjectId id : ids) {
      const Clip* c = cur.clip(id);
      if (const Channel* src = c && c->kind == ClipKind::Audio ? cur.channel(c->source) : nullptr) {
        keep = src->color;
        break;
      }
    }
    const EditResult done = a.doc.editSong("consolidate clips", [&](Song& x) {
      nid = consolidateClips(x, ids, dir, sr, true);
      const Clip* nc = nid != kNoId ? x.clip(nid) : nullptr;
      if (Channel* ch = nc ? x.channel(nc->source) : nullptr) {
        ch->color = keep;
      }
    });
    if (done && nid != kNoId) {
      made.insert(nid);
    }
  }
  a.doc.endGroup();
  if (made.empty()) {
    a.notify(i18n::tr("Nothing to render: the selected clips are silent"), true);
    return;
  }
  a.playlist.selected = made;
}

void transportFrame(App& a) {
  padsview::frame(a);  // K-100: loop layer passes
  sessionRecordFrame(a);
  if (padsview::sessionShown(a)) captureFrame(a);  // K-100: the Pads view's Record set (Clips runs it in its view frame)
  const Song& s = a.doc.song();
  Tick la = 0, lb = 0;
  if (a.playlist.selEnd > a.playlist.selStart) {
    la = a.playlist.selStart, lb = a.playlist.selEnd;
  } else if (loopOn(a)) {  // K-314 (A-05): no time selection: the song's saved loop, in every layout (playLoop)
    la = s.cycleStart, lb = s.cycleEnd;
  }
  static Tick sentA = -1, sentB = -1;
  if (la != sentA || lb != sentB) {
    a.engine.setLoopRange(la, lb);
    sentA = la, sentB = lb;
  }
  {  // the Arrangement's end: its last clip's bar end (cached per edit)
    // The clip grid plays over the arrangement in Clips, and while the Pads view shows in Studio, Smooth or the
    // Tracker (K-100): then the arrangement runs from the live area's end (the grid's storage, which never plays
    // as song) to its last clip, as in Clips. Before, the Pads view in the other layouts left the transport
    // the whole song: at the arrangement's end it wrapped to bar 1, into the grid's storage, and the song
    // position ran on through it.
    const bool over = padsview::sessionShown(a);
    const Tick org = arrangementOrigin(a) > 0 ? arrangementOrigin(a) : over ? std::max<Tick>(0, s.live.areaEnd) : 0;  // K-489: wherever the grid is hidden
    static uint64_t serial = ~uint64_t{0}, epoch = ~uint64_t{0};
    static Tick end = 0, endOrg = -1;
    if (org > 0 && (serial != a.doc.saveSerial() || epoch != a.doc.projectEpoch() || endOrg != org)) {
      serial = a.doc.saveSerial(), epoch = a.doc.projectEpoch(), endOrg = org;
      Tick last = 0;
      for (const Clip& c : s.playlist) {
        if (c.start >= org && !c.muted) {
          last = std::max(last, c.start + s.clipLength(c));
        }
      }
      const MeterMap mm(s);
      const Tick target = s.projectEnd > org ? s.projectEnd : last;
      end = target > org ? (mm.barStartAt(target) == target ? target : mm.nextBar(target)) : 0;
    }
    // K-415: the Arrangement wraps at its end back to its start (or stops when transport.stopAtEnd is on),
    // never playing infinite silence and never wrapping into the clip grid.
    a.engine.setArrangement(org, org > 0 ? end : 0, a.settings.getBool("transport.stopAtEnd"));
    // grid-1118: the clip grid plays over the arrangement (K-100: also while the Pads view shows in
    // Studio, Smooth or the Tracker).
    a.engine.setSessionOverArrangement(over);
  }
  {  // grid2-1118: the person's follow action switch
    static bool followSet = false;
    if (!followSet) {
      followSet = true;
      a.engine.setFollowActions(a.settings.getBool("clips.followActions"));
    }
  }
  // N55-02: the Arrangement's song position never rests in the clip grid's storage before it (Space on an
  // empty Arrangement, "Record it first": both start at its bar 1).
  // K-94: only once the engine has this grid, and a moment later: it moves the position by itself when the grid grew
  // (moved here first, it went on by as much again, and a clip launched then waited for a place far ahead).
  static double restsFrom = -1;
  const Tick origin = arrangementOrigin(a);
  const auto prog = a.engine.program();
  if (origin > 0 && a.engine.mode() == PlayMode::Song && a.engine.position() < static_cast<double>(origin) - 0.5 && prog && prog->liveOrigin == origin) {
    if (restsFrom < 0) restsFrom = a.now;
    if (a.now - restsFrom > 0.15) {
      a.engine.setPosition(static_cast<double>(origin));
      restsFrom = a.now;
    }
  } else {
    restsFrom = -1;
  }
}

}  // namespace gl::livelook
