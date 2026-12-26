// Gridline — audio input & recording UI (J-8). See AudioRecordUi.h.
#include "GsfLive.h"
#include "ClipLockUi.h"
#include "ClipEditor.h"
#include "../engine/TimeStretch.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/ClampSafe.h"
#include "../core/MixerOps.h"  // K-358 R2: record groups
#include "../core/ClipWindow.h"
#include "../core/I18n.h"
#include "J31Ui.h"
#include "ClipGridView.h"
#include "SessionRecord.h"
#include "PadsView.h"
#include "DialogLayout.h"
#include "LiveTakes.h"
#include "AudioRecordUi.h"
#include "CompVersionsUi.h"
#include "../engine/CompVersions.h"
#include "RecordSpillUi.h"
#include "ClipRenderUi.h"
#include "SilenceUi.h"
#include "ClipToolsUi.h"
#include "../engine/TakeLanes.h"
#include "RecordRowsUi.h"
#include "AsioUi.h"
#include "JackUi.h"
#include "../host/audio/JackCore.h"
#include "ChopUi.h"
#include "ContextMenus.h"
#include "FreezeUi.h"
#include "Keys.h"
#include "Windows.h"
#include "../core/KeyCaps.h"
#include "../core/MenuParity.h"
#include "ClipMultiUi.h"
#include "StemsUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include "../core/Automation.h"
#include "../core/Log.h"
#include "../core/Meter.h"
#include "../core/PluginParams.h"
#include "../engine/ClipOps.h"
#include "../packs/PacksUi.h"
#include "Theme.h"
#include "UrlImportUi.h"
#include "Widgets.h"
#include "RecordMoreUi.h"
#include "RecordSetupUi.h"
#include "AraUi.h"
#include "../packs/scribe/scribe_ui.h"
#include "../engine/Loopback.h"
#include "../engine/ProvenanceRender.h"

namespace fs = std::filesystem;

namespace gl {

using theme::pal;

namespace {

std::string projectSubdir(const App& a, const char* name) {
  if (!a.projectPath.empty()) return (fs::path(a.projectPath).parent_path() / name).string();
  return (fs::path(a.configDir()) / name).string();
}

bool anyArmed(const Song& s) {
  for (const auto& m : s.mixer)
    if (m.records()) return true;  // J-31: output taps record without an input
  return false;
}

int deviceInputs(const App& a) { return a.audioInputDevice.empty() ? 0 : a.engine.inputChannels(); }

// Development / screenshots: GRIDLINE_J8_DEMO=1 arms two inserts and commits
// synthetic recordings (a vocal-like line and three loop takes of a plucked
// part, comped) as if they had been recorded; =props also opens the clip
// properties of the first recording.
void devDemo(App& a) {
  static int frames = 0;
  const char* env = std::getenv("GRIDLINE_J8_DEMO");
  if (!env || !*env || ++frames != 3) return;
  const double sr = a.engine.sampleRate();
  const std::string mode = env;
  const std::string dir = recordedDir(a);
  ObjectId propsClip = kNoId;
  a.doc.editSong("J-8 demo", [&](Song& s) {
    s.tempo = 120;
    if (s.mixer.size() < 3) return;
    s.mixer[1].name = "Vocal";
    s.mixer[1].color = 0xC8724E;
    s.mixer[1].input = 0;
    s.mixer[1].inputStereo = false;
    s.mixer[1].armed = true;
    s.mixer[2].name = "Guitar";
    s.mixer[2].color = 0x6E9F4B;
    s.mixer[2].input = 0;
    s.mixer[2].armed = true;
    s.mixer[2].monitor = static_cast<uint8_t>(InputMonitor::On);
    const double spb = 60.0 / s.tempo;
    std::vector<RecordedTake> takes;
    RecordedTake v;  // vocal-like: harmonics through two formants on a slow line
    v.mixer = s.mixer[1].id;
    v.startTick = 0;
    const auto vn = static_cast<size_t>(16 * spb * sr);
    v.L.resize(vn);
    double ph = 0;
    for (size_t i = 0; i < vn; ++i) {
      const double t = static_cast<double>(i) / sr, beat = t / spb;
      const int note = (static_cast<int>(beat / 2) % 4 == 3) ? 64 : 60 + 2 * (static_cast<int>(beat / 2) % 3);
      const double f = 440.0 * std::pow(2.0, (note - 69) / 12.0) * (1 + 0.004 * std::sin(2 * M_PI * 5.5 * t));
      ph += f / sr;
      const double phrase = std::fmod(beat, 4.0);
      const double env2 = phrase < 3.2 ? std::min(1.0, phrase * 6) * std::min(1.0, (3.2 - phrase) * 4) : 0.0;
      double x = 0;
      for (int h = 1; h < 12; ++h)
        x += std::sin(2 * M_PI * ph * h) / h *
             (1.0 / (1 + std::pow((f * h - 700) / 300, 2)) + 0.4 / (1 + std::pow((f * h - 1200) / 400, 2)));
      v.L[i] = static_cast<float>(0.45 * env2 * x);
    }
    v.R = v.L;
    takes.push_back(std::move(v));
    for (int pass = 0; pass < 3; ++pass) {  // plucks: three loop takes over bars 3-4
      RecordedTake g;
      g.mixer = s.mixer[2].id;
      g.pass = pass;
      g.startTick = static_cast<double>(MeterMap(s).barStart(2));  // K-193: bar 3 of the song's meters
      const auto gn = static_cast<size_t>(8 * spb * sr * (pass == 2 ? 0.75 : 1.0));
      g.L.resize(gn);
      g.R.resize(gn);
      for (size_t i = 0; i < gn; ++i) {
        const double t = static_cast<double>(i) / sr, step = t / (spb / 2);
        const int k = static_cast<int>(step);
        const double u = (step - k) * spb / 2;
        const double f = 110.0 * std::pow(2.0, ((k * 5 + pass * 3) % 12) / 12.0);
        const double x = std::exp(-u * (6 + pass)) * (std::sin(2 * M_PI * f * u) + 0.4 * std::sin(4 * M_PI * f * u));
        g.L[i] = static_cast<float>(0.5 * x);
        g.R[i] = static_cast<float>(0.45 * x);
      }
      takes.push_back(std::move(g));
    }
    TakeCommitOptions o;
    o.dir = dir;
    o.sampleRate = sr;
    TakeCommitResult r = commitTakes(s, takes, o);
    if (r.clips.size() == 4) {
      Clip* vc = s.clip(r.clips[0]);
      vc->fadeIn = 0.25, vc->fadeInManual = true;
      vc->fadeOut = 0.6, vc->fadeOutManual = true;
      const ObjectId g = s.clip(r.clips[1])->takeGroup;
      const MeterMap mm(s);  // K-193: beats 3-4 of bar 3 in the meter in force there
      const Tick b3 = mm.barStart(2), beat = mm.beatLenAt(b3);
      compTakes(s, g, b3 + beat * 2, b3 + beat * 4, 0);
      if (mode == "props") propsClip = r.clips[0];
    }
  });
  if (propsClip != kNoId) clipeditor::open(a, propsClip);  // K-249: the audio clip editor
  const Song& s = a.doc.song();
  if (s.mixer.size() > 2) a.selMixer = s.mixer[2].id;
  const MeterMap mm(s);  // K-193: bars 3-4 of the song's meters
  a.playlist.selStart = mm.barStart(2);
  a.playlist.selEnd = mm.barStart(4);
  a.recordArmed = true;
  a.engine.setMode(PlayMode::Song);
}

}  // namespace

std::string recordedDir(const App& a) { return projectSubdir(a, "Recorded"); }
std::string renderedDir(const App& a) { return projectSubdir(a, "Rendered"); }
std::string editedDir(const App& a) { return projectSubdir(a, "Edited audio"); }
std::string seltmannLoopsDir(const App& a) { return projectSubdir(a, "Seltmann loops"); }

std::string inputName(int first, bool stereo) {
  if (first < 0) return "(none)";
  if (stereo) return "In " + std::to_string(first + 1) + " - In " + std::to_string(first + 2);
  return "In " + std::to_string(first + 1);
}

std::vector<InputChoice> inputChoices(const App& a, bool padToStereo) {
  std::vector<InputChoice> out;
  const bool jackOn = a.jack.active;
  const int devCh = jackOn ? a.jack.inputs : deviceInputs(a);
  const int listCh = padToStereo && !jackOn ? std::max(devCh, 2) : devCh;
  auto peersFor = [&](int first, bool stereo) -> std::string {
    if (!jackOn) return {};
    std::vector<std::string> peers;
    auto collect = [&](int ch) {
      if (ch >= 0 && static_cast<size_t>(ch) < a.jack.inPorts.size()) {
        for (const auto& p : a.jack.inPorts[static_cast<size_t>(ch)].connected) peers.push_back(p);
      }
    };
    collect(first);
    if (stereo) collect(first + 1);
    return jack::formatConnectedPeers(peers);
  };
  for (int c = 0; c + 1 < listCh; c += 2) {
    out.push_back({c, true, inputName(c, true), peersFor(c, true), jackOn});
  }
  for (int c = 0; c < listCh; ++c) {
    out.push_back({c, false, inputName(c, false), peersFor(c, false), jackOn});
  }
  return out;
}

std::string inputChoiceMenuLabel(const InputChoice& c) {
  if (!c.jackPort) return c.label;
  if (!c.peers.empty()) return c.label + "  (" + c.peers + ")";
  return c.label + "  (" + i18n::tr("not connected") + ")";
}

// ------------------------------------------------------------------ recording session

namespace {
// K-321n: the live pass of the recording session (the takes' trail): bound to the engine when the
// session starts, let go before the takes are committed; read only after the audio thread has left it.
struct LiveTrail {
  std::shared_ptr<prov::Recorder> rec;
  uint64_t doneAt = 0;
  bool detached = false;
};
LiveTrail& liveTrail() {
  static LiveTrail t;
  return t;
}
}  // namespace

void App::processAudioRecording() {
  devDemo(*this);
  recspillui::frame(*this);  // K-472 V7: a "Recover recording" read that finished is placed
  recmore::frame(*this);  // K-123 (0.7.7): quick punch, capture while armed, start on the first note, the latency check
  recsetupui::frame(*this);  // K-524: nothing ready to record audio: ask (before anything starts recording)
  const Song& s = doc.song();
  // K-430: keep automatic latency compensation aligned with any adaptive jitter buffer growth
  // while idle (never shift mid-take), and log once if a live capture device stalls at 0 frames.
  if (audioInputLiveDevice && engine.inputChannels() > 0) {
    if (!audioRecSession) {
      const double sr = std::max(1.0, engine.sampleRate());
      const double capRate = std::max(1.0, static_cast<double>(audioInputRate > 0 ? audioInputRate : static_cast<int>(sr)));
      const int capOut = static_cast<int>(std::llround(static_cast<double>(audioInputBuffer) * sr / capRate));
      const int eff = std::max(capOut, engine.inputEffectivePrefill());
      audioInputLatency = capOut + eff + audioInputOutFrames;
    }
    static double warnedOpenAt = -1.0;
    if (now - audioInputOpenedAt > 2.5 && engine.inputFramesPushed() == 0 && warnedOpenAt != audioInputOpenedAt) {
      warnedOpenAt = audioInputOpenedAt;
      logging::warning("audio", "capture device '" + audioInputDevice + "' delivered 0 frames in 2.5 s (check system audio routing/permissions)");
    }
  }
  // Latency compensation: device buffers (K-123: the measured round trip when one applies) + delay
  // compensation + manual offset.
  const double offMs = settings.getNumber("audio.inputOffsetMs");
  const int offset = static_cast<int>(std::lround(offMs * engine.sampleRate() / 1000.0));
  engine.setRecordLatency(loopback::recordLatency(audioInputLatency, recmore::measuredRoundTrip(*this), engine.outputLatency(), offset));

  const bool armedTracks = anyArmed(s);
  // Record filter "into the audio editor": arm the editors of the armed tracks
  // when the record button is armed (they start with playback).
  if (recordArmed && !audioRecArmedPrev && recAudioEditor) {
    doc.beginGroup("Record into Loupe");
    std::vector<ObjectId> ids;
    for (const auto& m : s.mixer)
      if (m.armed && m.input >= 0) ids.push_back(m.id);
    for (ObjectId id : ids)
      if (packs::armAudioEditorRecording(*this, id) < 0) notify("No free effect slot for Loupe", true);
    doc.endGroup();
  }
  audioRecArmedPrev = recordArmed;

  // K-112c (checkpoint 48, N47-01): Clips' Session record of an armed audio track records in the clip
  // launch mode, into a grid slot (livelook::audioTakesCommitted moves the take there).
  const bool sessAudio = livelook::sessionRecordAudio(*this) || padsview::audioLayerRecording(*this);  // K-100: an audio loop layer too
  const bool rolling = engine.playing() && (engine.mode() != PlayMode::Live || sessAudio);
  // K-123 (0.7.7) quick punch: once recording, the session stays open while the transport plays, so
  // Record punches out and in again inside one take (one undo step).
  const bool qpOpen = recmore::quickPunch(*this) && audioRecSession && !audioRecFinishing && recAudio && !sessAudio;
  const bool want = ((recordArmed && recAudio) || sessAudio || qpOpen) && rolling && armedTracks;
  const bool song = engine.mode() == PlayMode::Song;
  // Checkpoint 56 (N55-04): loops (and punches) at the time selection, as before.
  Tick punchA = 0, punchB = 0;
  const bool punchRange = livelook::recordRange(*this, punchA, punchB);
  const bool sel = punchRange;
  // J-175: what records besides armed tracks: a deck setup's performance passes (Platter)
  const bool packRecords = recordArmed && packs::recordsWithTransport(*this);
  // Song mode without a time selection: keep recording past the song end. Set while the record
  // button is armed and something records, before the transport rolls, so the song never wraps
  // under a recording (J-175: a wrap ends a deck pass there and starts another one); looping
  // comes back once nothing records any more (stopped, disarmed, another mode).
  // K-415: normal Song mode playback wraps (or stops if transport.stopAtEnd is on) at song end in every
  // layout; only an armed recording without a loop selection runs freely past the song end.
  const bool pastEnd = song && !sel && recordArmed && ((armedTracks && recAudio) || packRecords);
  if (pastEnd && audioRecLoopRestore < 0) {
    engine.setLooping(false);
    audioRecLoopRestore = 1;
  } else if (audioRecLoopRestore >= 0 && !pastEnd && !(song && rolling && (recordArmed || audioRecSession))) {
    engine.setLooping(audioRecLoopRestore > 0);
    audioRecLoopRestore = -1;
  }
  // Punch in / out at the time selection (song mode), for everything that records: set as
  // recording starts (J-175: deck passes too, not only audio sessions).
  auto setPunch = [&] {
    double layerA = 0, layerB = 0;
    if (padsview::audioLayerPunch(*this, layerA, layerB))  // K-100: an audio loop layer starts at the clip's next pass
      engine.setPunch(layerA, layerB);
    else if (recPunch && punchRange && song)
      engine.setPunch(static_cast<double>(punchA), static_cast<double>(punchB));
    else
      engine.setPunch(0, 0);
  };
  const bool recRolling = recordArmed && rolling;
  // K-123: the punch range is known before Play (pre-roll starts ahead of it), and the pre / post-roll.
  if (recordArmed && !rolling) setPunch();
  {
    const double beat = static_cast<double>(doc.song().ppq);
    const double pre = settings.getBool("record.preRoll") ? beat * std::max(0.0, settings.getNumber("record.preRollBeats")) : 0.0;
    const double post = settings.getBool("record.postRoll") ? beat * std::max(0.0, settings.getNumber("record.postRollBeats")) : 0.0;
    engine.setRecordRoll(recordArmed && recPunch && punchRange && song, pre, post);
  }
  if (recRolling && !recRollingPrev) setPunch();
  recRollingPrev = recRolling;
  if (want && !audioRecSession) {
    audioRec.begin();
    {  // K-321n
      LiveTrail& lt = liveTrail();
      lt.rec = std::make_shared<prov::Recorder>(doc.song(), prov::liveRecordingOptions());
      lt.detached = false;
      engine.setLiveTapPass(lt.rec->pass(), lt.rec);
    }
    audioRecSession = true;
    audioRecFinishing = false;
    setPunch();
    recspillui::begin(*this);  // K-472 V7: the takes spill to the disk while they record
  }
  // Hosted plugins see "recording" whenever the record button is armed and the
  // transport rolls; armed tracks capture while it is set.
  if (!recmore::waiting()) engine.setRecording((recordArmed || sessAudio) && rolling && !audioRecFinishing);  // (K-123: waiting, the engine may start it)
  if (!audioRecSession) {
    livetake::reset();  // J-217
    return;
  }
  if (const auto& p = engine.program()) audioRec.pump(engine, ringsOf(*p));
  recspillui::update(*this);  // K-472 V7
  livetake::update(*this);  // J-217: the takes drawn live on the playlist
  if (!want && !audioRecFinishing) {
    engine.setRecording(false);
    audioRecFinishing = true;
    audioRecStopTime = now;
  }
  // Commit once the engine has closed every take (the latency tail) and the
  // playlist has shown them complete for a frame (J-217: the committed clips
  // look exactly like the last live frame), or after a second.
  if (audioRecFinishing && ((!audioRec.open() && livetake::settled()) || now - audioRecStopTime > 1.0)) {
    LiveTrail& lt = liveTrail();  // K-321n: the pass is read once the audio thread has let it go
    if (lt.rec && !lt.detached) {
      lt.doneAt = engine.setLiveTapPass(nullptr, nullptr);
      lt.detached = true;
    }
    if (lt.rec && !engine.liveTapDone(lt.doneAt) && now - audioRecStopTime < 2.0) return;
    if (const auto& p = engine.program()) audioRec.pump(engine, ringsOf(*p));
    std::vector<RecordedTake> takes = audioRec.release();
    takes.erase(std::remove_if(takes.begin(), takes.end(), [](const RecordedTake& t) { return t.frames() < 64; }), takes.end());
    // J-31: cancelled sessions keep nothing; silent takes can be dropped.
    if (j31::takeCancelRequested()) takes.clear();
    recmore::beforeCommit(*this, takes);  // K-123 (0.7.7): punched takes reach into the crossfades
    if (settings.getBool("record.ignoreSilent"))
      if (const int n = dropSilentTakes(takes, -60.0f); n > 0) notify(i18n::plural(n, "%d silent take dropped", "%d silent takes dropped"));
    if (takes.empty()) recspillui::end(*this, {}, false);  // K-472 V7: nothing kept: nor is its spill
    if (!takes.empty()) {
      TakeCommitOptions o;
      o.dir = recordedDir(*this);
      const int rb = static_cast<int>(settings.getNumber("audio.recordBits"));
      o.bits = rb == 24 || rb == 16 ? rb : 32;  // J-27: 16-bit too
      o.sampleRate = engine.sampleRate();
      o.naming = settings.getNumber("record.naming") > 0.5 ? TakeCommitOptions::Naming::Input : TakeCommitOptions::Naming::Insert;
      o.nameTracks = settings.getBool("record.nameTracks");
      o.lanes = settings.getBool("record.takeLanes");
      o.punchFade = recmore::punchFadeSeconds(*this);  // (only takes still marked as punches crossfade)
      if (lt.rec && engine.liveTapDone(lt.doneAt)) o.trail = lt.rec.get();  // K-321n
      o.homes = livetake::homes(*this);  // K-94: takes whose track was deleted while they recorded
      TakeCommitResult r;
      // checkpoint 49: the take and its move into the slot are one undo step (K-100: and into a clip's loop layers)
      const bool clipsTake = livelook::audioTakePending(*this) || padsview::audioLayerTakePending(*this);
      if (clipsTake) doc.beginGroup("Record audio");
      const Document::PastLocks recorded(doc);  // K-581
      doc.editSong("Record audio", [&](Song& x) { r = commitTakes(x, takes, o); });
      livetake::handoff(takes, r);  // J-217: the clips draw from the live summaries
      const std::vector<ObjectId> committed = r.clips;  // 0.8.0: Scribe's takes (below, after the grid moves)
      if (!r.error.empty()) notify("Recording: " + r.error, true);
      recspillui::end(*this, r.files, !r.error.empty());  // K-472 V7: the takes are in the project's folder: the spill goes (a failed write keeps it)
      // K-581: a take for a locked track goes to the slot of the free track it went to.
      std::vector<ObjectId> grid, elsewhere;
      std::vector<std::pair<ObjectId, int>> redirected;
      for (size_t k = 0; k < r.clips.size(); ++k) {
        (r.lockedFrom[k] >= 0 ? elsewhere : grid).push_back(r.clips[k]);
        if (r.lockedFrom[k] >= 0) redirected.emplace_back(r.clips[k], r.lockedFrom[k]);
      }
      const std::vector<ObjectId> placed = r.clips;
      const int layerLock = padsview::lockedLayerTrack(*this);
      if (layerLock >= 0) std::fill(r.lockedFrom.begin(), r.lockedFrom.end(), layerLock);
      if (livelook::audioTakesCommitted(*this, grid, redirected)) r.clips = elsewhere;  // Clips: into the grid slot (it said so)
      else if (padsview::audioTakesCommitted(*this, r.clips)) r.clips.clear();  // K-100: into the clip's loop layers
      if (clipsTake) doc.endGroup();
      packs::scribe::afterRecord(*this, committed);  // 0.8.0: into an armed Scribe, or each take's notes opened
      const std::string b = i18n::pluralf(static_cast<long>(r.clips.size()), "Recorded %d audio clip into the playlist (%s)", "Recorded %d audio clips into the playlist (%s)",
                                          static_cast<int>(r.clips.size()), fs::path(o.dir).filename().string().c_str());
      if (!r.clips.empty()) {
        if (!cliplockui::placedElsewhere(*this, placed, r.lockedFrom, layerLock >= 0)) notify(b);
        if (!r.newTracks.empty()) livelook::notifyTakeOnNewTrack(*this, r.newTracks.front());
        playlist.selected.clear();
        playlist.selected.insert(r.clips.begin(), r.clips.end());
      }
    }
    if (settings.getBool("record.autoUnarm") && !j31::takeCancelRequested() && anyArmed(doc.song()))  // J-31
      doc.editSong("disarm tracks after recording", [](Song& x) {
        for (auto& m : x.mixer) m.armed = false;
      });
    livetake::reset();
    liveTrail().rec.reset();  // K-321n (the engine let go of it before the commit)
    audioRecSession = audioRecFinishing = false;  // (looping comes back on the next frame, above)
  }
}

// ------------------------------------------------------------------ record filter menu

void audioEditorRecordItem(App& a) { ImGui::MenuItem(i18n::tr("Audio, into Loupe (armed tracks)"), nullptr, &a.recAudioEditor); }

void audioRecordFilterMenu(App& a) {
  ImGui::SeparatorText(i18n::tr("What to record"));  // K-123: quiet group headings
  ImGui::MenuItem(i18n::tr("Audio, into the playlist as audio clips"), nullptr, &a.recAudio);
  audioEditorRecordItem(a);  // N49-12: Studio's editor
  packs::scribe::recordFilterItem(a);  // 0.8.0: Audio, then edit notes
  ImGui::MenuItem(i18n::tr(C_("musical notes", "Notes")), nullptr, &a.recOptions.notes);
  ImGui::MenuItem(i18n::tr("Automation (controller moves)"), nullptr, &a.recOptions.automation);
  recordrows::filterMenuItems(a);  // K-123 (4.1): pitch bend, pressure, program changes
  if (ImGui::MenuItem(i18n::tr("Everything"))) {
    a.recAudio = a.recOptions.notes = a.recOptions.automation = a.recOptions.bend = a.recOptions.pressure = a.recOptions.program = true;
  }
  const Song& s = a.doc.song();
  int armed = 0;
  for (const auto& m : s.mixer) armed += m.armed && m.input >= 0;
  // K-325: a note on the rows' label column (it was loose text at the menu's left edge); not a row.
  const std::string note = armed == 0 ? std::string(i18n::tr("No mixer track is armed for audio"))
                                      : i18n::plural(armed, "%d mixer track armed for audio", "%d mixer tracks armed for audio");
  if (const ImGuiWindow* w = ImGui::GetCurrentWindow()) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + w->DC.MenuColumns.OffsetLabel);
  ImGui::TextDisabled("%s", note.c_str());
}

// K-123: the audio file format submenu (Recording options > Audio takes).
void audioFormatMenu(App& a) {
  if (ImGui::BeginMenu(i18n::tr("Audio file format"))) {
    const int bits = static_cast<int>(a.settings.getNumber("audio.recordBits"));
    if (ImGui::MenuItem(i18n::tr("32-bit float WAV"), nullptr, bits != 24 && bits != 16)) a.settings.set("audio.recordBits", 32);
    if (ImGui::MenuItem(i18n::tr("24-bit WAV"), nullptr, bits == 24)) a.settings.set("audio.recordBits", 24);
    if (ImGui::MenuItem(i18n::tr("16-bit WAV"), nullptr, bits == 16)) a.settings.set("audio.recordBits", 16);
    ImGui::EndMenu();
  }
}

// ------------------------------------------------------------------ mixer

// K-123: record safe on a mixer track (it disarms the track); one undo step.
void setRecordSafe(App& a, ObjectId track, bool on) {
  const MixerTrack* t = a.doc.song().mixerTrack(track);
  if (!t || track == a.doc.song().masterId() || t->recordSafe == on) return;
  a.doc.editMixerTrack(track, on ? "record safe on" : "record safe off", [on](MixerTrack& m) {
    m.recordSafe = on;
    if (on) m.armed = false;
  });
}

// K-358 R2: the record-safe tracks an arming left off, by name.
static void saySkipped(App& a, const mixops::ArmResult& r) {
  if (r.skipped.empty()) return;
  std::string names;
  for (ObjectId id : r.skipped)
    if (const MixerTrack* m = a.doc.song().mixerTrack(id)) names += (names.empty() ? "" : ", ") + m->name;
  a.notify(i18n::plural(static_cast<long>(r.skipped.size()), C_("one", "Record safe, not armed: %s"), C_("many", "Record safe, not armed: %s"), names));
}

void toggleArm(App& a, ObjectId track) {
  const Song& s = a.doc.song();
  const MixerTrack* t = s.mixerTrack(track);
  if (!t || track == s.masterId()) return;
  const bool on = !t->armed;
  const bool together = t->groupArm && !t->group.empty();  // K-358 R2: a record group arms as one
  if (on && t->recordSafe && !together) {  // K-123
    a.notify(i18n::tr("This track is record safe: turn Record safe off (right-click its record button) to arm it."));
    return;
  }
  // K-358 R2: one undo step for the track, or for its whole group with "Arm together"; record-safe members stay off
  saySkipped(a, mixops::armTracks(a.doc, track, on, deviceInputs(a) != 1));
  // (GitHub #89: with no input device chosen yet, armInputCheck opens the default one this frame.)
}

bool groupArmButton(App& a, const std::string& group, ImVec2 pos) {  // K-358 R2
  const auto& P = pal();
  const Song& s = a.doc.song();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(pos);
  const bool clicked = ImGui::InvisibleButton("garm", ImVec2(16, 14));
  devNoteRectAt("grparm", pos.x, pos.y, pos.x + 16, pos.y + 14);  // (dev: the group arm button drawn last, "sdlat grparm")
  const bool hov = ImGui::IsItemHovered();
  const mixops::ArmState st = mixops::groupArmState(s, group);
  ui::Hint(st == mixops::ArmState::All ? "Every track of the group is armed: click to disarm them"
           : st == mixops::ArmState::Some ? "Some tracks of the group are armed: click to arm them all"
                                          : "Click to arm every track of the group for recording (record-safe tracks stay off)");
  ui::Tooltip(st == mixops::ArmState::All ? "Disarm the group" : "Arm the group");
  const ImVec2 c(pos.x + 8, pos.y + 7);
  const bool rolling = a.engine.recordingOn() && st != mixops::ArmState::None;
  const float pulse = rolling ? 0.55f + 0.45f * static_cast<float>(std::fabs(std::sin(a.now * 4))) : 0.85f;
  ui::drawIconFitC(dl, ui::Icon::Record, c, ImVec2(10, 10),
                   st == mixops::ArmState::All ? theme::withAlpha(P.danger, pulse) : st == mixops::ArmState::Some ? theme::withAlpha(P.danger, 0.4f * pulse) : P.field);
  ui::drawIconFitC(dl, ui::Icon::Ring, c, ImVec2(11.2f, 11.2f), st != mixops::ArmState::None ? P.danger : hov ? P.text : P.textFaint);
  if (clicked) {
    saySkipped(a, mixops::toggleGroupArm(a.doc, group, deviceInputs(a) != 1));
  }
  return clicked;
}

void armInputCheck(App& a) {
  static uint64_t epoch = ~0ull;
  static std::set<ObjectId> was;  // the tracks armed with an input at the last look
  const Song& s = a.doc.song();
  std::set<ObjectId> now;
  for (const auto& m : s.mixer)
    if (m.armed && m.input >= 0) now.insert(m.id);
  const bool opened = epoch != a.doc.projectEpoch();  // another project: its arms are not this person's click
  epoch = a.doc.projectEpoch();
  bool newly = false;
  if (!opened)
    for (ObjectId id : now) newly = newly || !was.count(id);
  was = std::move(now);
  if (!newly || !a.audioInputDevice.empty() || asioui::inputsFromDriver(a)) return;
  // A track was just armed and nothing could record it: the computer's default input, as Settings >
  // Audio > Input device > System default picks it (the devices reopen with it).
  a.audioInputDevice = "*";
  a.settings.set("audio.inputDevice", "*");
  a.audioReopen = true;
  a.notify(i18n::tr("Armed. Recording from the computer's default input: Settings > Audio > Input device picks another."));
}

bool stripArmButton(App& a, const MixerTrack& t, ImVec2 pos) {
  const auto& P = pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImGui::SetCursorScreenPos(pos);
  const bool clicked = ImGui::InvisibleButton("arm", ImVec2(16, 14));
  const bool hov = ImGui::IsItemHovered();
  ui::Hint(t.recordSafe ? "Record safe: this track can't be armed (right-click to change)"
           : t.armed    ? "Disk record: armed (click to disarm, right-click for record safe)"
                        : "Disk record: click to arm this track for audio recording (right-click for record safe)");
  ui::Tooltip(t.recordSafe ? "Record safe" : t.armed ? "Disarm" : "Arm for recording");
  const ImVec2 c(pos.x + 8, pos.y + 7);
  if (ImGui::BeginPopupContextItem("armctx")) {  // K-123: record safe
    if (ImGui::MenuItem(i18n::tr("Record safe"), nullptr, t.recordSafe)) setRecordSafe(a, t.id, !t.recordSafe);
    ImGui::EndPopup();
  }
  if (t.recordSafe) {
    ui::drawIcon(dl, ui::Icon::Lock, c, 11, hov ? P.text : P.textDim);
    if (clicked) toggleArm(a, t.id);
    return clicked;
  }
  const bool rolling = a.engine.recordingOn() && t.armed;
  const ImU32 ring = t.armed ? P.danger : hov ? P.text : P.textFaint;
  ui::drawIconFitC(dl, ui::Icon::Record, c, ImVec2(10, 10),
                   t.armed ? theme::withAlpha(P.danger, rolling ? 0.55f + 0.45f * static_cast<float>(std::fabs(std::sin(a.now * 4))) : 0.85f) : P.field);
  ui::drawIconFitC(dl, ui::Icon::Ring, c, ImVec2(11.2f, 11.2f), ring);
  if (clicked) toggleArm(a, t.id);
  return clicked;
}

void inputPeaks(App& a, ObjectId track, float& l, float& r) {
  // K-123: read once a frame (the engine's peaks reset on read), so the input panel and the
  // Recording card both see them.
  struct Read {
    int frame = -1;
    float l = 0, r = 0;
  };
  static std::map<ObjectId, Read> cache;
  Read& c = cache[track];
  if (c.frame != ImGui::GetFrameCount()) {
    c.frame = ImGui::GetFrameCount();
    c.l = c.r = 0;
    if (auto rt = a.builder.mixerRuntime(track)) c.l = rt->inPeakL.exchange(0), c.r = rt->inPeakR.exchange(0);
  }
  l = c.l, r = c.r;
}

void mixerInputPanel(App& a, const MixerTrack& t, float width, float labelCol, bool recordForm) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  if (t.id == s.masterId()) return;
  ImGui::PushID("input");
  // K-544 (Record window, coordinator 12-18): the Record window's form: "Input", "Monitor" and "Trim" in one fixed label
  // column, every control starting at it and every row (dropdown | Arm, Trim | polarity, meter | clip) ending at the
  // panel's right edge. GL_RECORD_FORM reports each track's starts and ends (k544_record_crowd_app).
  const bool form = recordForm && labelCol > 0;
  // (in screen space: inside a group, as on the Record page, SameLine(x) already counts from the group's start)
  const float rowSX = ImGui::GetCursorScreenPos().x;
  auto toCol = [&] { ImGui::SameLine(0, std::max(0.0f, rowSX + labelCol - ImGui::GetItemRectMax().x)); };
  float formStart[3] = {0, 0, 0}, formEnd[3] = {0, 0, 0};
  if (form) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Input"));
    toCol();
  } else {
    ui::Label("INPUT");
  }
  const int devCh = a.jack.active ? a.jack.inputs : deviceInputs(a);
  // K-544: the source dropdown and Arm, and the Trim field and the polarity button, are separate controls: the group gap
  // (8) between them, every row ends at the
  // panel's right edge
  const float comboW = form ? std::max(80.0f, width - labelCol - theme::kS2 - 56) : std::max(80.0f, width - theme::kS2 - 56);
  formStart[0] = ImGui::GetCursorScreenPos().x;
  if (ui::BeginCombo("##source", inputName(t.input, t.inputStereo).c_str(), comboW)) {  // (K-482 H1: path …/input/source)
    auto pick = [&](int first, bool stereo) {
      a.doc.editMixerTrack(t.id, "mixer track input", [&](MixerTrack& m) {
        m.input = first;
        m.inputStereo = stereo;
        if (first < 0) m.armed = false;
      });
    };
    if (ImGui::Selectable(i18n::tr("(none)"), t.input < 0)) pick(-1, true);
    const std::vector<InputChoice> choices = inputChoices(a, true);
    if (choices.empty() && a.jack.active) {
      ImGui::BeginDisabled();
      ImGui::Selectable(i18n::tr("No input ports (Settings, Audio, JACK / PipeWire ports)"), false);
      ImGui::EndDisabled();
    }
    for (size_t i = 0; i < choices.size(); ++i) {
      const InputChoice& c = choices[i];
      ImGui::PushID(static_cast<int>(i));
      const std::string item = inputChoiceMenuLabel(c);
      if (ImGui::Selectable(item.c_str(), t.input == c.first && t.inputStereo == c.stereo)) pick(c.first, c.stereo);
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  ui::Hint(devCh > 0 ? "Device input feeding this track (stereo pairs or single inputs)"
                     : "Device input feeding this track \xC2\xB7 no input device open: Settings \xE2\x86\x92 Audio");
  ImGui::SameLine(0, theme::kS2);
  if (t.recordSafe) {  // K-123
    const bool safeHit = ui::TextButton("Safe", t.recordSafe, 56, "Record safe: this track can't be armed. Click to allow recording again");
    gsf::live::item("arm");  // K-482 H1: one path whatever its label (Arm, Armed, Safe)
    if (safeHit) setRecordSafe(a, t.id, false);
  } else {
    const bool armHit = ui::TextButton(t.armed ? "Armed" : "Arm", t.armed, 56, "Disk record: arm this track (the record button then records its input). Right-click: record safe");
    formEnd[0] = ImGui::GetItemRectMax().x;
    gsf::live::item("arm");
    if (armHit) toggleArm(a, t.id);
  }
  if (!t.recordSafe && ImGui::BeginPopupContextItem("armsafe")) {
    if (ImGui::MenuItem(i18n::tr("Record safe"))) setRecordSafe(a, t.id, true);
    ImGui::EndPopup();
  }
  // Monitoring + input meter.
  const char* mon[] = {"Auto", "On", "Off"};
  const char* monHints[] = {"Hear the input while the track is armed (around a punch range only inside it, unless Input only monitoring is on), and whenever the transport is stopped",
                            "Always hear the input through the track", "Never hear the input (it is still recorded)"};
  int m = std::clamp(static_cast<int>(t.monitor), 0, 2);
  // GitHub #93: in the mixer's inspector the labels share one column (labelCol from the row's start), so
  // the fields line up and never touch their label, also in a 200 px inspector.
  const float rowX = ImGui::GetCursorPosX();
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr("Monitor"));
  devNoteRect("insp.monlabel");
  if (form) toCol();
  else if (labelCol > 0) ImGui::SameLine(rowX + labelCol);
  else ImGui::SameLine(0, theme::kS1);
  formStart[1] = ImGui::GetCursorScreenPos().x;
  ui::SetNextSegmentedNames("monitor");  // K-482 H1: monitor[#option:k] (##mon names other things elsewhere)
  // (in a narrow inspector the strip ends at the panel's right edge, like the rows around it)
  if (labelCol > 0 && width - labelCol < 3 * 40.0f + 4) ui::SetNextSegmentedWidth(width - labelCol);
  if (ui::Segmented("##mon", mon, 3, &m, 40.0f, 0, monHints))
    a.doc.editMixerTrack(t.id, "input monitoring", [m](MixerTrack& x) { x.monitor = static_cast<uint8_t>(m); });
  devNoteRect("insp.monfield");
  // K-123: input trim and polarity (before the meter, the monitoring and the recording).
  {
    float trim = t.inputTrim;
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::tr(C_("input gain", "Trim")));
    devNoteRect("insp.trimlabel");
    if (form) toCol();
    else if (labelCol > 0) ImGui::SameLine(rowX + labelCol);
    else ImGui::SameLine(0, theme::kS1);
    // in a narrow inspector the polarity button gives way (30 to 22 px) before the number does
    const float trimRoom = width - labelCol - theme::kS2, trimNeed = std::ceil(ImGui::CalcTextSize("+00.0 dB").x + 2 * ImGui::GetStyle().FramePadding.x);
    const float polW = labelCol > 0 ? gl::clampSafe(trimRoom - trimNeed, 22.0f, 30.0f) : 30.0f;
    ImGui::SetNextItemWidth(labelCol > 0 ? std::max(40.0f, trimRoom - polW) : std::max(60.0f, width - 114));
    formStart[2] = ImGui::GetCursorScreenPos().x;
    const bool trimCh = ImGui::DragFloat("##trim", &trim, 0.1f, kInputTrimMin, kInputTrimMax, "%+.1f dB", ImGuiSliderFlags_AlwaysClamp);
    gsf::live::item("trim");  // K-482 H1
    if (trimCh)
      a.doc.editMixerTrack(t.id, "input trim", [trim](MixerTrack& x) { x.inputTrim = trim; }, (static_cast<uint64_t>(t.id) << 8) ^ 0x123A);
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && t.inputTrim != 0.0f)
      a.doc.editMixerTrack(t.id, "input trim", [](MixerTrack& x) { x.inputTrim = 0.0f; });
    devNoteRect("insp.trimfield");
    ui::Hint("Input gain before the track's effects, -24 to +24 dB (double-click: 0 dB)");
    ImGui::SameLine(0, theme::kS2);
    const bool invHit = ui::TextButton("\xC3\x98", t.inputInvert, polW, "Invert the input's polarity (before the effects and the recording)");
    formEnd[1] = ImGui::GetItemRectMax().x;
    gsf::live::item("polarity");
    if (invHit)
      a.doc.editMixerTrack(t.id, t.inputInvert ? "input polarity normal" : "invert input polarity", [](MixerTrack& x) { x.inputInvert = !x.inputInvert; });
  }
  float pl = 0, pr = 0;
  inputPeaks(a, t.id, pl, pr);
  if (t.input < 0) pl = pr = 0.f;
  // Input level (horizontal meter on its own row), with K-123's peak hold and clip lamp.
  const float lampW = 12.0f;
  const float meterX = form ? labelCol : 0.0f;  // in the form, the meter starts on the controls' column too
  const float mw = width - meterX - lampW - 4;
  if (form) ImGui::SetCursorScreenPos(ImVec2(rowSX + meterX, ImGui::GetCursorScreenPos().y));
  const ImVec2 mp = ImGui::GetCursorScreenPos();
  ui::Meter(ImGui::GetID("inmeter"), pl, pr, ImVec2(mw, 8), false, i18n::tr("Input level"));
  gsf::live::item("level");  // K-482 H1 (the input meter)
  ui::Hint("Input level (after the trim, before the track's effects)");
  {
    struct Hold {
      float peak = 0;
      double at = 0;
      bool clip = false;
    };
    static std::map<ObjectId, Hold> holds;
    Hold& h = holds[t.id];
    const float lvl = std::max(pl, pr);
    if (lvl >= h.peak || a.now - h.at > 1.5) h.peak = lvl, h.at = a.now;
    if (lvl >= 1.0f) h.clip = true;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (h.peak > 0.001f) {  // the held peak: a tick on a -60..0 dB scale
      const float db = 20.0f * std::log10(h.peak);
      const float x = mp.x + mw * std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
      dl->AddLine(ImVec2(x, mp.y), ImVec2(x, mp.y + 8), h.peak >= 1.0f ? P.danger : P.text, 1.5f);
    }
    const ImVec2 l0(mp.x + mw + 4, mp.y), l1(mp.x + mw + 4 + lampW, mp.y + 8);
    formEnd[2] = l1.x;
    // K-538 (K-358): unlit, an off lamp of the LED family (a dark lens with a rim); it was the field colour, a
    // white square at the end of the meter in Light
    if (h.clip) dl->AddRectFilled(l0, l1, P.danger, 2.0f);
    else {
      dl->AddRectFilled(l0, l1, ui::UnlitLampFill(P.danger), 2.0f);
      dl->AddRect(l0, l1, ui::LampRim(), 2.0f);
    }
    const ImVec2 back = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(l0);
    const bool clipHit = ImGui::InvisibleButton("##clip", ImVec2(lampW, 8));
    gsf::live::item("clip");
    if (clipHit) h.clip = false;
    ui::Hint(h.clip ? "The input clipped (it reached 0 dBFS): click to clear" : "Lights when the input reaches 0 dBFS");
    ImGui::SetCursorScreenPos(back);
  }
  if (recordForm && std::getenv("GL_RECORD_FORM"))
    std::fprintf(stderr, "record form: track %u starts %.1f %.1f %.1f ends %.1f %.1f %.1f\n", static_cast<unsigned>(t.id), static_cast<double>(formStart[0]),
                 static_cast<double>(formStart[1]), static_cast<double>(formStart[2]), static_cast<double>(formEnd[0]),
                 static_cast<double>(formEnd[1]), static_cast<double>(formEnd[2]));
  ImGui::Dummy(ImVec2(0, theme::kS1));
  ImGui::PopID();
}

// ------------------------------------------------------------------ audio clips

namespace {

void editSongClip(App& a, const char* label, const std::function<void(Song&)>& fn) { a.doc.editSong(label, fn); }

void compMenu(App& a, const Clip& c) {
  const Song& s = a.doc.song();
  if (c.takeGroup == kNoId) return;
  if (!ImGui::BeginMenu(i18n::tr("Takes"))) return;
  const bool sel = a.playlist.selEnd > a.playlist.selStart;
  const bool locked = comps::locked(s, c.takeGroup);  // K-574: on a locked track the takes stay as they are
  const Tick a0 = sel ? a.playlist.selStart : c.start, b0 = sel ? a.playlist.selEnd : c.start + s.clipLength(c);
  ImGui::TextDisabled(sel ? "Play in the time selection" : "Play in this clip's range");
  for (int k : takesInGroup(s, c.takeGroup)) {
    const std::string n = keycaps::fill(i18n::N_("Take %s"), {std::to_string(k + 1)});
    if (ImGui::MenuItem(n.c_str(), nullptr, k == c.take && !c.muted, !locked)) {
      ObjectId g = c.takeGroup;
      a.doc.editSong("comp take", [&](Song& x) { compTakes(x, g, a0, b0, k); });
    }
    compui::lockedHint(a, locked);
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Select all takes"))) {
    a.playlist.selected.clear();
    for (const auto& k : s.playlist)
      if (k.takeGroup == c.takeGroup) a.playlist.selected.insert(k.id);
  }
  // K-123: take lanes.
  const ObjectId g = c.takeGroup;
  if (takes::spreadOverTracks(s, g)) {
    if (ImGui::MenuItem(i18n::tr("Move the takes into lanes"), nullptr, false, !locked)) a.doc.editSong("move takes into lanes", [&](Song& x) { takes::gatherIntoLanes(x, g); });
    ui::Hint("Puts every take on the first take's track as lanes to comp from");
    compui::lockedHint(a, locked);
  } else {
    const int tr = c.track;
    const bool shown = tr >= 0 && static_cast<size_t>(tr) < s.tracks.size() && s.tracks[static_cast<size_t>(tr)].takeLanes;
    if (ImGui::MenuItem(i18n::tr("Show take lanes"), nullptr, shown))
      a.doc.editPlaylistTrack(tr, shown ? "hide take lanes" : "show take lanes", [shown](PlaylistTrack& t) { t.takeLanes = !shown; });
  }
  if (!takes::spreadOverTracks(s, g) && ImGui::BeginMenu(i18n::tr("Comp versions"))) {  // K-358 R4
    compui::menuItems(a, c.track);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Flatten the comp"), nullptr, false, !locked)) compui::flatten(a, {g}, recordedDir(a));  // K-358 R4: asks first with other versions
  compui::lockedHint(a, locked);
  const bool remove = ImGui::MenuItem(i18n::tr("Remove unused takes"), nullptr, false, !locked);
  compui::lockedHint(a, locked);
  if (remove) {
    int n = 0;
    a.doc.editSong("remove unused takes", [&](Song& x) { n = takes::removeUnused(x, g); });
    if (n == 0) a.notify("Every take plays somewhere: nothing removed");
  }
  ImGui::EndMenu();
}

}  // namespace

void audioClipTempoItems(App& a, ObjectId id) {
  const Clip* c = a.doc.song().clip(id);
  if (!c || c->kind != ClipKind::Audio) return;
  if (ImGui::MenuItem(i18n::tr("Fit to tempo"))) {
    int beats = 0;
    editSongClip(a, "fit clip to tempo", [&](Song& x) { beats = fitClipToTempo(x, id); });
    if (beats > 0) a.notify(i18n::plural(beats, "Fitted to %d beat; the clip now follows the tempo", "Fitted to %d beats; the clip now follows the tempo"));
    return;
  }
  if (ImGui::MenuItem(i18n::tr("Normalize"))) editSongClip(a, "normalize clip", [&](Song& x) { normalizeClip(x, id, 0.0); });
}

void audioClipMenu(App& a, ObjectId id, bool withEdit) {
  const Song& s = a.doc.song();
  const Clip* c = s.clip(id);
  if (!c || c->kind != ClipKind::Audio) return;
  const Clip clip = *c;
  if (withEdit) {
    if (ImGui::MenuItem(i18n::tr("Edit clip..."))) clipeditor::open(a, id, clipwin::entryTab(clipwin::Entry::EditClip));  // the Audio clip window
    ui::Hint("The Audio clip window: every setting of the clip and its sample, its waveform, warp markers and audio edits (also a double-click)");
  }
  compMenu(a, clip);
  {
  const cliplockui::Rows lock(a, id);  // K-581
  if (ImGui::BeginMenu(i18n::tr("Time stretch"), !lock.locked())) {
    const Channel* ch = s.channel(clip.source);
    const bool keep = ch && ch->plugin.params.size() > static_cast<size_t>(pp::SmpStretchMode) && ch->plugin.params[pp::SmpStretchMode] >= 0.5f;
    const stretch::Mode cur = ch && ch->plugin.params.size() > static_cast<size_t>(pp::SmpStretchMode)
                                  ? stretch::choiceOf(stretch::modeOf(ch->plugin.params[pp::SmpStretchMode]))
                                  : stretch::Mode::Resample;
    // J-87 / J-153 / J-157: Stretch (pitch kept), Rubber Band or Resample, the current one checked.
    for (const stretch::Mode m : stretch::kChoices) {
      if (ImGui::MenuItem(i18n::tr(stretch::modeName(m)), nullptr, m == cur))
        editSongClip(a, "stretch mode", [&](Song& x) { setClipStretchMode(x, id, clip.stretch, static_cast<int>(m)); });
      ui::Tooltip(stretch::modeHint(m));
    }
    ImGui::Separator();
    if (ImGui::MenuItem(i18n::tr("Half as long"))) editSongClip(a, "stretch clip", [&](Song& x) { setClipStretch(x, id, clip.stretch * 0.5, keep); });
    if (ImGui::MenuItem(i18n::tr("Twice as long"))) editSongClip(a, "stretch clip", [&](Song& x) { setClipStretch(x, id, clip.stretch * 2.0, keep); });
    if (ImGui::MenuItem(i18n::tr("Original length"), nullptr, false, clip.stretch != 1.0 || clip.tempoLock))
      editSongClip(a, "stretch clip", [&](Song& x) { resetClipStretch(x, id); });  // J-193: unstretched: fixed seconds again
    ImGui::EndMenu();
  }
  stemsui::clipMenuItem(a, id);  // J-191: vocals / drums / bass / other onto new tracks
  }
  chopui::clipMenu(a, id);  // PL-13: slice at the grid / into parts / at transients, stutter presets
  if (ImGui::BeginMenu(i18n::tr("Silence"))) {  // K-253: trim the ends / remove every silence, side by side
    const bool done = silenceui::clipItems(a, id);
    ImGui::EndMenu();
    if (done) return;
  }
  cliptoolsui::clipMenu(a, id);  // Loupe's tools on the clip (each clip a new file, one undo step)
  ImGui::Separator();
  if (araui::clipMenuItems(a, id)) return;  // K-91: Edit in <ARA plug-in>, its window, its state
  ImGui::Separator();
  std::set<ObjectId> sel = a.playlist.selected;
  if (!sel.count(id)) sel = {id};
  if (cliprenderui::menuItems(a, id)) return;  // K-250 / K-251: to audio in place, to a file (each clip its own)
  const cliplockui::Rows lock(a, id);  // K-581
  if (sel.size() > 1 && ImGui::MenuItem(i18n::tr("Consolidate selected clips to audio"))) {  // several clips into one
    if (!cliplock::pick(a.doc, sel)) return;
    const std::string dir = renderedDir(a);
    const double sr = a.engine.sampleRate();
    ObjectId nid = kNoId;
    editSongClip(a, "consolidate clips", [&](Song& x) { nid = consolidateClips(x, sel, dir, sr, true); });
    if (nid != kNoId) a.playlist.selected = {nid};
    else a.notify("Nothing to render", true);
    return;
  }
  if (ImGui::MenuItem(i18n::tr("Bounce this track to audio"))) {
    if (!cliplock::pick(a.doc, id)) return;
    const std::string dir = renderedDir(a);
    const double sr = a.engine.sampleRate();
    const int tr = clip.track;
    ObjectId nid = kNoId;
    editSongClip(a, "bounce track", [&](Song& x) { nid = bounceTrack(x, tr, dir, sr); });
    if (nid != kNoId) a.notify("Track bounced to audio: the original clips are muted");
  }
}

// ------------------------------------------------------------------ settings

void audioInputSettings(App& a, float fieldW) {
  const auto& P = pal();
  auto label = [](const char* t) { ui::FormLabelFit(i18n::tr(t), 168.0f, pal().textDim); };
  Settings& st = a.settings;
  // J-54: drawn inside the settings section "INPUT & RECORDING" (no second caption).
  if (asioui::inputsFromDriver(a)) {  // K-6: the ASIO driver's inputs feed the mixer
    label("Input device");
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::pluralf(a.asio.inputs, "%s, %d input (ASIO CHANNELS above)", "%s, %d inputs (ASIO CHANNELS above)", a.asio.driver.c_str(), a.asio.inputs).c_str());
  } else if (jackui::inputsFromDriver(a)) {  // K-357: JACK / PipeWire named input ports
    label("Input device");
    ImGui::TextColored(theme::vec(P.textDim), "%s", i18n::plural(a.jack.inputs, "JACK / PipeWire, %d input (ports above)", "JACK / PipeWire, %d inputs (ports above)").c_str());
  } else {
    label("Input device");
    const char* cur = a.audioInputDevice.empty() ? i18n::tr("None") : a.audioInputDevice == "*" ? i18n::tr("System default") : a.audioInputDevice.c_str();
    if (ui::BeginCombo("##indev", cur, fieldW)) {
      auto pick = [&](const std::string& d) {
        a.audioInputDevice = d;
        st.set("audio.inputDevice", d);
        a.audioReopen = true;
      };
      if (ImGui::Selectable(i18n::tr("None"), a.audioInputDevice.empty())) pick("");
      if (ImGui::Selectable(i18n::tr("System default"), a.audioInputDevice == "*")) pick("*");
      for (const auto& d : a.audioInputDevices)
        if (ImGui::Selectable(d.c_str(), d == a.audioInputDevice)) pick(d);
      ImGui::EndCombo();
    }
    ui::Hint("Device that mixer track inputs record from (the mixer's INPUT selector picks the channels)");
    label("Input channels");
    const int chans[] = {1, 2, 4, 8};
    const int curCh = static_cast<int>(st.getNumber("audio.inputChannels"));
    {  // K-112b checkpoint 35: an option row (a pop-up menu in the Smooth layout)
      const char* labels[] = {"1", "2", "4", "8"};
      int idx = -1;
      for (int i = 0; i < 4; ++i)
        if (curCh == chans[i]) idx = i;
      if (ui::OptionRow("inch", labels, 4, &idx, 160.0f)) {
        st.set("audio.inputChannels", chans[idx]);
        a.audioReopen = true;
      }
    }
  }
  const double sr = std::max(1.0, a.engine.sampleRate());
  label("Recording offset");
  {
    // K-123 (0.7.7): a measured round trip (the latency check) replaces the estimate from the buffers.
    const int measured = recmore::measuredRoundTrip(a);
    const int autoLat = (measured > 0 ? measured : a.audioInputLatency) + a.engine.outputLatency();
    ImGui::PushFont(theme::numFont(a), theme::kFontNumber + 1);
    ImGui::Text(measured > 0 ? i18n::tr("%d smp (%.1f ms) measured") : i18n::tr("%d smp (%.1f ms) auto"), autoLat, 1000.0 * autoLat / sr);
    ImGui::PopFont();
    ui::Hint(measured > 0 ? "The round trip measured with a loopback cable + plugin delay compensation: recorded audio is moved this much earlier"
                          : "Input + output buffers and plugin delay compensation: recorded audio is moved this much earlier");
    recmore::latencySettingsRow(a);
    ImGui::SameLine(0, theme::kS2);
    float ms = static_cast<float>(st.getNumber("audio.inputOffsetMs"));
    ImGui::SetNextItemWidth(110);
    if (ImGui::DragFloat("##offms", &ms, 0.1f, -200.0f, 200.0f, "%+.1f ms")) st.set("audio.inputOffsetMs", static_cast<double>(ms));
    ui::Hint("Manual offset on top of the automatic one (positive = recordings land later)");
  }
  // K-123: monitoring of the armed tracks.
  label("Monitoring");
  {
    bool b = st.getBool("record.monitor.inputOnly");
    if (ImGui::Checkbox(i18n::tr("Input only"), &b)) st.set("record.monitor.inputOnly", b);
    ui::Hint("On: armed tracks in Auto always hear their input. Off: they hear it inside the punch range only, and the playback around it");
    ImGui::SameLine(0, theme::kS3);
    b = st.getBool("record.monitor.lowLatency");
    if (ImGui::Checkbox(i18n::tr("Low latency"), &b)) st.set("record.monitor.lowLatency", b);
    ui::Hint("While recording, armed tracks skip their effects that add latency, so the performer hears the input sooner");
  }
  label("Nothing armed");  // K-524
  recsetupui::settingsRow(a);
  label("Record format");
  const int bits = static_cast<int>(st.getNumber("audio.recordBits"));
  {
    const char* labels[] = {i18n::tr("32-bit float"), i18n::tr("24-bit"), i18n::tr("16-bit")};
    const int values[] = {32, 24, 16};
    int idx = bits == 24 ? 1 : bits == 16 ? 2 : 0;
    if (ui::OptionRow("bits", labels, 3, &idx, 160.0f)) st.set("audio.recordBits", values[idx]);
  }
  label("Recorded files");
  ImGui::PushFont(theme::numFont(a), theme::kFontLabel + 1);
  ImGui::TextColored(theme::vec(P.textDim), "%s", recordedDir(a).c_str());
  ImGui::PopFont();
  if (!a.audioInputDevice.empty() && a.engine.inputChannels() > 0) {
    // K-430: live input signal meter right in Settings > Audio so users can immediately confirm
    // microphone signal before arming a mixer track. Strictly theme::pal() tokens.
    label("Input level");
    struct StatusMeter {
      int frame = -1;
      float l = 0.f, r = 0.f;
      float hold = 0.f;
      double holdAt = 0.0;
    };
    static StatusMeter sm;
    if (sm.frame != ImGui::GetFrameCount()) {
      sm.frame = ImGui::GetFrameCount();
      a.engine.takeInputStatusPeaks(sm.l, sm.r);
      const float pk = std::max(sm.l, sm.r);
      if (pk >= sm.hold || a.now - sm.holdAt > 1.2) sm.hold = pk, sm.holdAt = a.now;
    }
    const float meterW = std::min(fieldW, std::max(140.0f, ImGui::GetContentRegionAvail().x - 110.0f));
    const float rowH = ImGui::GetFrameHeight();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(p0.x, p0.y + std::floor((rowH - 10.0f) * 0.5f)));
    ui::Meter(ImGui::GetID("settings_inmeter"), sm.l, sm.r, ImVec2(meterW, 10.0f), false, i18n::tr("Input level"));
    ui::Hint("Live peak level from the selected input device");
    ImGui::SameLine(0, theme::kS2);
    ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, p0.y));
    ImGui::AlignTextToFramePadding();
    if (sm.hold > 1e-4f) {
      const float db = 20.0f * std::log10(sm.hold);
      ImGui::PushFont(theme::numFont(a), theme::kFontNumber + 1);
      ImGui::TextColored(theme::vec(sm.hold >= 1.0f ? P.danger : theme::lit(P.led)), "%+.1f dB", db);
      ImGui::PopFont();
    } else {
      ImGui::TextColored(theme::vec(P.textFaint), "%s", i18n::tr("Silent"));
    }
  }
  if (!a.audioInputStatus.empty()) {
    label("Input status");
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(180.0f, ImGui::GetContentRegionAvail().x));
    ImGui::TextColored(theme::vec(P.textDim), "%s", a.audioInputStatus.c_str());
    if (a.audioInputLiveDevice && a.audioInputHwChannels == 1 && a.audioInputReqChannels > 1) {
      ImGui::TextColored(theme::vec(P.textFaint), "%s",
                         i18n::tr("Hardware input is mono (1 channel): stereo track inputs mirror In 1."));
    }
    if (a.audioInputLiveDevice && a.engine.inputChannels() > 0) {
      const int ur = a.engine.inputUnderruns();
      const int eff = a.engine.inputEffectivePrefill();
      if (a.now - a.audioInputOpenedAt > 1.5 && a.engine.inputFramesPushed() == 0) {
        ImGui::TextColored(theme::vec(P.danger), "%s",
                           i18n::tr("No audio frames received yet. Check system audio permissions, routing, or buffer size."));
      } else if (ur > 0 && eff > std::max(a.audioInputBuffer, a.audioInputOutFrames)) {
        ImGui::TextColored(theme::vec(P.accent), "%s", i18n::pluralf(eff, "Adaptive jitter buffer expanded to %d frame (%d recovered).", "Adaptive jitter buffer expanded to %d frames (%d recovered).", eff, ur).c_str());
      }
    }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
  }
}

}  // namespace gl
