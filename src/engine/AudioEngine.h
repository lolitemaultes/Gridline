// Gridline — realtime engine (EN-03/EN-04): transport, sample-accurate event
// dispatch, generators, mixer graph, metering. process() runs on the audio
// thread; everything else is called from the UI thread. The same code renders
// offline, so exports match playback exactly.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>
#include "../core/Midi2Ump.h"
#include "../core/MidiSync.h"
#include "../core/Mpe.h"
#include "AudioLogger.h"
#include "Binaural.h"
#include "Program.h"
#include "TimeStretch.h"
#include "TransportClock.h"
#include "ParallelGate.h"
#include "WorkerPool.h"

namespace gl {

// Pattern: loops the selected pattern. Song: plays the arrangement. Live:
// the transport runs freely and plays only clips launched from the live area.
enum class PlayMode { Pattern, Song, Live };

// J-61: the audio load meter. Load is processing time over the audio time it
// produced, weighted by time (not by call: a burst of tiny blocks, e.g. the
// fixed-block grid split at barriers, must not count as much as a whole
// buffer), measured over windows of `kWindow` seconds of audio and smoothed
// across windows. One stalled block (a page fault in a cold binary, the
// thread descheduled on a busy machine) moves the meter by its share of the
// window only; the worst single block goes to the peak instead.
struct CpuMeter {
  static constexpr double kWindow = 0.1;  // seconds of audio per reading
  // Audio thread: one processed block. Returns the block's own load.
  float add(double busySeconds, double audioSeconds) {
    if (!(audioSeconds > 0) || !(busySeconds >= 0)) return 0.f;
    busy_ += busySeconds;
    audio_ += audioSeconds;
    if (audio_ >= kWindow) {
      const double w = busy_ / audio_;
      load_ = static_cast<float>(seeded_ ? load_ * 0.6 + w * 0.4 : w);
      seeded_ = true;
      busy_ = audio_ = 0;
    }
    return static_cast<float>(busySeconds / audioSeconds);
  }
  float load() const { return load_; }
  // c080-hype-bugs: true once a whole window of audio has been measured (before it, there is no reading).
  bool seeded() const { return seeded_; }
  // Percentage shown on meters: 0..100 (overloads read as a full meter).
  static int displayPercent(float load) {
    if (!std::isfinite(load) || load <= 0.f) return 0;
    return static_cast<int>(std::lround(std::min(load, 1.0f) * 100.0f));
  }

 private:
  double busy_ = 0, audio_ = 0;
  float load_ = 0;
  bool seeded_ = false;
};

// K-612: what the preview player plays: who started it, and the file or the channel it stands for.
struct PreviewInfo {
  std::string from;         // "browser", "playlist", ...
  std::string path;         // the file, as the caller names it (a patch of a bank: "<file>#patch=<bank>:<program>")
  ObjectId channel = kNoId;
  ObjectId clip = kNoId;    // the clip of the song it was started from, or whose sound it is
  bool inSong = false;      // rendered as the song plays it, not the file as it is
};

// K-627: the beats of a sound as a synced preview plays them: its own tempo, or half or double of it, whichever is nearer the
// song's; and how many of them it repeats after: the number its file states (`statedBeats`, in its own tempo), else the nearest
// whole one, so a file a little too long or short stays in time.
struct PreviewBeats {
  double beatFrames = 0;
  double loopBeats = 0;
};
PreviewBeats previewBeats(double frames, double sampleRate, double sampleBpm, double songBpm, double statedBeats = 0);
// The frame a jump asked for at `frame` lands on.
double previewSnap(const PreviewBeats& b, double frame, bool eighths, bool exact);

namespace tap {
class Pass;
}

class AudioEngine {
 public:
  static constexpr int kMaxBlock = kEngineMaxBlock;
  // Blocks shorter than this always run on the audio thread alone (the
  // hand-off would cost more than it saves).
  static constexpr int kParallelMinFrames = 32;

  explicit AudioEngine(double sampleRate = 44100.0);
  ~AudioEngine();

  // ---- UI thread ----
  void setSampleRate(double sr);  // only while the stream is stopped
  double sampleRate() const { return sr_; }
  void setProgram(std::shared_ptr<const Program> p);
  void collectGarbage();  // frees retired programs once the audio thread is done with them
  const std::shared_ptr<const Program>& program() const { return current_; }
  // K-471 P2: parameter values written into the playing Program (ProgramBuilder::patchParams) instead of
  // a new Program: the audio thread stores them at the start of its next block that plays `prog` (where a
  // new Program would arrive), all of one call in the same block. False (nothing queued) when `prog` is
  // not the one set last or the queue has no room for all of them: build instead.
  bool patchProgram(const Program* prog, const std::vector<ProgramBuilder::ParamWrite>& writes);
  // Calls of patchProgram whose values the audio thread has stored (tests).
  uint64_t programPatchesApplied() const { return patchesApplied_.load(std::memory_order_relaxed); }
  // Writes queued by patchProgram that the audio thread has not stored yet (or is storing now). While
  // there are, the interface thread must not read the patched values of the playing Program.
  bool programPatchesPending() const {
    return patchHead_.load(std::memory_order_relaxed) != patchTail_.load(std::memory_order_acquire);
  }

  void play();
  // J-49 transport position rules (FL-like song position marker):
  //  - setPosition / jumpTo with seek = true (ruler clicks, scrubbing, time
  //    selections, marker jumps, MIDI song position) also set the *seek
  //    position*: where Stop returns. Automatic moves pass seek = false.
  //  - stop(): stops and returns to the seek position (0 when none was set);
  //    with setReturnToSeek(false) it returns to the start of the time
  //    selection (song mode) or 0 instead. Repeated play / stop cycles keep
  //    returning to the same seek position until a new one is set.
  //  - pause(): stops where playback is (the seek position is kept).
  //  - stopToStart(): stops, returns to 0 and clears the seek position (new
  //    project, offline renders).
  //  - a mode change (pattern / song / live) clears the seek position (the
  //    transport starts over at 0 in the new mode).
  void stop();
  void stopToStart();
  void pause();
  void togglePlay();
  void setMode(PlayMode m);
  void setPattern(ObjectId pattern);
  void setPosition(Tick tick, bool seek = true);
  void setReturnToSeek(bool on) { returnToSeek_.store(on, std::memory_order_relaxed); }
  // K-529 (tests only): called on the audio thread right after a block has read its commands (null: nothing).
  // The test holds the block there to press Stop at the moment a block is under way.
  using AfterDrainHook = void (*)(void*);
  void setAfterDrainHookForTest(AfterDrainHook fn, void* ctx) {
    afterDrainCtx_.store(ctx, std::memory_order_release);
    afterDrainHook_.store(fn, std::memory_order_release);
  }
  bool returnToSeek() const { return returnToSeek_.load(std::memory_order_relaxed); }
  double seekPosition() const { return seekTick_.load(std::memory_order_relaxed); }
  // Where stop() lands now (UI thread).
  double stopTarget() const;
  void setLooping(bool loop);  // offline renders turn looping off
  // Offline render (export): hosted plugins are told (time info / process
  // mode). Set before processing starts.
  void setOffline(bool on) { offline_ = on; }
  // K-480: what the surround bed is heard on (Speakers by default). Any thread; the audio thread reads it
  // once per call of process / processInterleaved.
  void setListenOn(spatial::ListenOn m) { listen_.store(static_cast<int>(m), std::memory_order_relaxed); }
  spatial::ListenOn listenOn() const { return static_cast<spatial::ListenOn>(listen_.load(std::memory_order_relaxed)); }
  // The head Headphones is heard through: a measured one (spatial::measuredHeadFor, kept until the program ends), or null:
  // the calculated one. Any thread; a change while playing fades from one to the other.
  void setMeasuredHead(const spatial::MeasuredHead* h) { earHead_.store(h, std::memory_order_release); }
  // K-322: the Track Receipt pass this engine's reads go to (an offline render's; set before
  // processing starts). Every graph task binds it on the thread that runs it. The live
  // engine has none, so playing never marks into a receipt that is measuring.
  void setTapPass(const tap::Pass* p) { tapPass_ = fixedTap_ = p; }
  // K-321n: a live pass (a recording's trail, prov::Recorder) the playing engine marks into, set on
  // the interface thread (null: none). The audio thread takes it up at its next block; `keep`
  // holds the pass and is let go once the audio thread has passed it. Returns the engine block
  // after which the pass it replaced is no longer written (liveTapDone).
  uint64_t setLiveTapPass(const tap::Pass* p, std::shared_ptr<const void> keep);
  bool liveTapDone(uint64_t block) const { return blocks_.load(std::memory_order_acquire) >= block; }
  // K-277: Rest silent instruments (Options > Rest silent instruments; on by default). Realtime
  // playback leaves an instrument out of the blocks once it has been silent for a moment with
  // nothing playing it (ProgChannel::restSilent: instruments only, Channel::keepRunning opts one
  // out), and a muted one once its strip is at zero; a note, an event, a transport jump, its open
  // editor or the strip coming up wakes it for the block it arrives in. Offline renders run everything.
  void setRestInstruments(bool on) { restInstruments_.store(on, std::memory_order_relaxed); }
  bool restInstruments() const { return restInstruments_.load(std::memory_order_relaxed); }
  // K-277: below this peak (-120 dB) a block counts as silence; the hold times (seconds): an
  // instrument that reports its voices, one whose tail only its sound tells (hosted plugins), a
  // muted strip; and the silence after which sound with no cause marks one that plays by itself.
  static constexpr float kRestFloor = 1e-6f;
  static constexpr double kRestHoldKnown = 0.5, kRestHoldListened = 2.0, kRestHoldMuted = 0.5, kRestSelfAfter = 0.25;
  static constexpr double kRestHoldListenedPlaying = 4.0;  // K-546 (noteQuiet)
  // GitHub #66: a hosted plugin whose sound only its output tells (an instrument, or an effect
  // fed silence) never goes below kRestFloor when it has a noise floor of its own (a chip
  // emulation, an analogue model, a little DC). At or below kRestFaint (-90 dBFS peak, under the
  // noise of a 16-bit file) its output is inaudible: it rests once it stayed there kRestHoldFaint
  // seconds with nothing playing it. Sound above that after a moment's quiet with no cause still
  // marks one that plays by itself.
  static constexpr float kRestFaint = 3.1622776e-5f;
  static constexpr double kRestHoldFaint = 4.0;
  static constexpr double kCcTail = 5.0;  // applyChannelCc: a plugin silent this long after Stop has ended
  // Offline renders (J-30): the engine renders blocks of `frames` (<= kMaxBlock)
  // on its own absolute sample grid, buffered, whatever chunk sizes the caller
  // asks for — so the output is identical for any caller block size, hosted
  // plugins included. 0 = off: host blocks are processed as given (realtime).
  // Set before processing starts.
  void setFixedBlock(int frames);
  // Fixed-block mode: no internal block crosses absolute sample `sample`
  // (frames since construction), so a command sent when the caller reaches it
  // (e.g. stop at the end of an export's body) takes effect exactly there.
  void addBlockBarrier(int64_t sample);
  // K-603: a render plays its last pass up to this frame and stops: no note is announced for later, though the transport loops.
  void setNothingAfter(int64_t sample) { nothingAfter_ = sample; }
  // Offline render: sampler interpolation quality (RenderInterp, 0 = linear).
  // Builds the interpolation tables (call before processing starts).
  void setInterpolation(int quality);
  // Song-mode time selection: playback wraps from `end` back to `start`.
  // end <= start clears it (the song loops over its full length again).
  void setLoopRange(Tick start, Tick end);
  // K-112c checkpoint 56 (N55-02): the Clips layout's Arrangement runs from `start` (after the clip grid's
  // storage, which never plays as song) to `end` (its last clip's bar end). In song mode with no loop
  // range, a wrap never lands before `start`; an Arrangement with nothing in it (end <= start), or played
  // from past its end, plays on instead of wrapping; and with `stopAtEnd` the transport stops at `end`
  // (where Stop would leave it) instead of wrapping. (0, 0, false): as before, the other layouts. UI
  // thread, any frame (relaxed stores).
  void setArrangement(Tick start, Tick end, bool stopAtEnd) {
    arrStart_.store(static_cast<double>(std::max<Tick>(0, start)), std::memory_order_relaxed);
    arrEnd_.store(static_cast<double>(std::max<Tick>(0, end)), std::memory_order_relaxed);
    arrStop_.store(stopAtEnd, std::memory_order_relaxed);
  }
  // K-415: Song mode end-of-song behaviour (false = loop back to start, true = stop at end).
  // Ignored during offline renders, host transport follow, or when an explicit loop range is active.
  void setStopAtEnd(bool stop) { stopAtEnd_.store(stop, std::memory_order_relaxed); }
  bool stopAtEnd() const { return stopAtEnd_.load(std::memory_order_relaxed); }
  void noteOn(ObjectId channel, int pitch, float velocity);
  void noteOff(ObjectId channel, int pitch);
  // K-87: the channel the last live note (noteOn / ownNoteOn, any thread) went to and how many live
  // notes there were so far: the app wakes a frozen or hibernating channel that is played by hand.
  ObjectId lastLiveNoteChannel() const { return lastLiveChannel_.load(std::memory_order_relaxed); }
  uint64_t liveNoteCount() const { return liveNotes_.load(std::memory_order_relaxed); }
  // GitHub #88: how many noteOff() calls there were so far (the checks count a held key's note-ons and offs).
  uint64_t liveNoteOffCount() const { return liveNoteOffs_.load(std::memory_order_relaxed); }
  // J-112: a key an editor's own Play holds (Seltmann's pattern button, Kerf's
  // region play, the chord editor's progression preview): a live note like
  // noteOn(), released by noteOff() as usual, that also counts as plugin
  // playback (see pluginPlaybackActive()) while its channel sounds, and is
  // released by stopPluginPlayback(). `source`: OwnPlay::EditorKey or
  // OwnPlay::ChordPreview (what the hint names).
  enum class OwnPlay : uint8_t { None = 0, Instrument, Effect, EditorKey, ChordPreview, EditorPreview };
  void ownNoteOn(ObjectId channel, int pitch, float velocity, OwnPlay source = OwnPlay::EditorKey);
  // J-109: the Stop the user presses (transport button, Space, the stop
  // shortcut, a MIDI controller / remote stop). FL-style, in two stages:
  //  - first press (while playing, or after anything new started sounding):
  //    stop() plus releaseAllNotes() and the sample preview stopped;
  //  - pressed again with nothing new since (the transport already stopped):
  //    panic(). Returns true when it panicked.
  bool stopPressed();
  // Releases every sounding note on every channel with its normal release
  // (sequenced, live / preview keys, pads, MIDI input, note processors and the
  // notes they hold); hosted instruments get note-offs for every note they
  // were sent, sustain off and All Notes Off (CC 123) on all MIDI channels.
  void releaseAllNotes();
  // Releases only the notes played from Gridline's own interface (clicked /
  // typed keys, pads, auditions): the window lost focus, a key-up went
  // elsewhere. Notes held on a MIDI controller keep sounding.
  void releaseLiveNotes();
  // All sound off: the output fades out over a few milliseconds (no click),
  // then every voice is killed, every effect's state (delay / reverb tails)
  // is cleared on every mixer track, hosted plugins get All Sound Off
  // (CC 120) and the sample preview stops. declick = false: at once, with
  // the next block (a project being replaced).
  void panic(bool declick = true);
  bool panicking() const { return panicUi_.load(std::memory_order_relaxed); }
  // J-110: the stop epoch. Bumped by every silencing Stop: releaseAllNotes()
  // (so the first Stop), releaseLiveNotes() (a focus loss), panic() and a
  // host's Stop (plugin build). An editor with its own Play / preview / run
  // toggle keeps the value it saw when it started (RunLatch, app/RunLatch.h);
  // a different value now means its sound was stopped: it shows stopped.
  uint32_t stopEpoch() const { return stopEpoch_.load(std::memory_order_acquire); }
  // J-112: plugin playback = a plugin making sound through its own playback,
  // not the transport's: an instrument running its own sequence
  // (Generator::ownPlayback(): Seltmann's pattern), an effect playing on its
  // own (Effect::ownPlayback(): Loupe's Play in a mixer slot, Shuttle's
  // free-running bar repeat), a key held by an editor's own Play (ownNoteOn,
  // while its channel sounds: Kerf's region, the chord preview) or an editor's
  // own sample preview (preview(s, true): Loupe standalone). NOT: keys played
  // live (typed, clicked, pads, a MIDI keyboard), the browser's preview
  // (preview(s)), effect tails, the transport itself. The audio thread
  // publishes it after every block; lock-free, UI thread. False while a
  // stopPluginPlayback() is on its way to the audio thread.
  struct OwnPlayback {
    OwnPlay kind = OwnPlay::None;
    ObjectId id = kNoId;  // the channel (Instrument, EditorKey, ChordPreview) or the mixer track (Effect)
    int slot = -1;        // Effect: the mixer slot
  };
  bool pluginPlaybackActive() const { return pluginPlayback().kind != OwnPlay::None; }
  OwnPlayback pluginPlayback() const;
  // J-112 (UI thread): stops every plugin playback, with normal releases
  // and tails (the first Stop's way, nothing else): the editors' own keys and
  // the live keys on an instrument running its own sequence are released,
  // the instrument's sequence stops (Generator::stopOwnPlayback), an effect
  // playing on its own gets Effect::stopSound(), an editor's own preview
  // stops. The stop epoch moves, so every editor's Play button (RunLatch)
  // shows stopped. The transport, live keys elsewhere, the browser's preview
  // and the two-stage Stop (J-109) are left as they are.
  void stopPluginPlayback();
  // UI thread: the sample preview playing now is `s` (an editor's own preview,
  // not one started since by the browser or another editor).
  bool previewingSample(const Sample* s) const { return s && previewing_.load() && previewOwner_.get() == s; }
  // K-612 (UI thread): stops the preview only while it plays `s`: an editor stops its own sound, never another's.
  void stopPreviewOf(const Sample* s) {
    if (previewingSample(s)) preview(nullptr);
  }
  uint32_t panicsDone() const { return panicsDone_.load(std::memory_order_relaxed); }
  // Peak of the output since the last call (dev checks).
  float takeOutputPeak() { return outPeakRecent_.exchange(0.f, std::memory_order_relaxed); }
  // K-277: blocks so far whose output was audible (above -100 dB): the interface draws at full rate
  // while this moves (meters, scopes), and slows down once it stops (idle frame pacing).
  uint64_t audibleBlocks() const { return audibleBlocks_.load(std::memory_order_relaxed); }
  // Notes held from the interface (live notes) right now (audio thread count; tests / dev checks).
  int liveHeld() const { return liveHeldUi_.load(std::memory_order_relaxed); }
  // Live mode: launch / release (gate pads) a live-area clip, stop a track or
  // every track. Launches start on the track's launch grid; a launch while
  // stopped starts the transport.
  // grid-1118: `legato`: the clip takes over the playing clip's position on its track at once (no launch
  // grid), as a captured scene goes on without a break; with nothing playing there it launches as usual.
  void launchClip(ObjectId clip, bool legato = false);
  void releaseClip(ObjectId clip);
  void stopLiveTrack(int track);
  void stopAllLive();
  // grid2-1118: launches scene k of the Clips grid (Program::scenes) as one: each track's clip on its own
  // launch grid, its empty slots with a stop button stop their tracks (the others are left alone); the
  // scene's tempo and time signature apply at its launch point (the first of its clips' start, else the
  // next bar line) and its follow actions run from there.
  void launchScene(int scene);
  // grid2-1118: the global follow action switch (off: no clip or scene follow action runs). UI thread.
  void setFollowActions(bool on) { followOn_.store(on, std::memory_order_relaxed); }
  bool followActions() const { return followOn_.load(std::memory_order_relaxed); }
  // grid2-1118 (UI thread): the scene launched last (-1: none), and the tempo / time signature the last
  // launched scene set (bumped serial each time one applied; 0 BPM / 0 numerator: it left that alone).
  int liveScene() const { return liveSceneUi_.load(std::memory_order_relaxed); }
  uint32_t sceneChangeSerial() const { return sceneSerialUi_.load(std::memory_order_acquire); }
  double sceneTempoSet() const { return sceneBpmUi_.load(std::memory_order_relaxed); }
  int sceneSigNumSet() const { return sceneNumUi_.load(std::memory_order_relaxed); }
  int sceneSigDenSet() const { return sceneDenUi_.load(std::memory_order_relaxed); }
  // grid2-1118: the transport tick a scene's tempo change waits for (-1: none), and the tick of the follow
  // action of the scene launched last (-1: none). UI thread (tests).
  double scenePendingAt() const { return scenePendUi_.load(std::memory_order_relaxed); }
  // grid-1118 (Clips): the clip grid plays over the arrangement, as the reference's Session view. While on,
  // song mode launches clips too (on the song position's launch grid, the arrangement playing on), and a
  // track whose launched clip has started stops playing its arrangement clips until backToArrangement()
  // (a track stopped from the grid stays silent until then). A loop or seek of the song position keeps the
  // launched clips in their own phase. Off (the other layouts): song mode plays no launched clips.
  void setSessionOverArrangement(bool on) { sessionOver_.store(on, std::memory_order_relaxed); }
  // Stops every launched clip at once and gives every track back to the arrangement (`track` >= 0: that
  // track only).
  void backToArrangement(int track = -1);
  // The track's arrangement clips are silenced by the clip grid (UI thread).
  bool arrangementOverridden(int track) const {
    return track >= 0 && track < kMaxPlaylistTracks && arrOffUi_[track].load(std::memory_order_relaxed) != 0;
  }
  bool anyArrangementOverridden() const { return arrOffAny_.load(std::memory_order_relaxed); }
  // A stop of the track waits for its launch grid line (UI thread).
  bool liveStopping(int track) const {
    return track >= 0 && track < kMaxPlaylistTracks && liveStopUi_[track].load(std::memory_order_relaxed) != 0;
  }
  // Clip playing / waiting to start on a playlist track (kNoId = none).
  ObjectId liveActive(int track) const;
  ObjectId liveQueued(int track) const;
  // K-112c (checkpoint 48): the transport tick of the playing clip's content tick 0 (Session record
  // places the notes played at their place in the clip).
  Tick liveOrigin(int track) const;
  // K-407 / K-416 / K-417: browser preview launch quantisation and options.
  enum class PreviewQuant : int { Eighth = 0, Quarter, Half, Bar, Count };
  struct PreviewOptions {
    bool own = false;
    int64_t loopFrom = -1;
    bool synced = false;
    double sampleBpm = 0.0;
    double loopBeats = 0.0;  // the quarter notes its file says it lasts (0: it does not say): what a synced one repeats after
    PreviewQuant quant = PreviewQuant::Bar;
    double speedMult = 1.0;
    double pitchSemitones = 0.0;
    // Where it starts, 0..1 of the sound; below 0: at its beginning, or (synced, the song playing) where the song's place falls
    // in it. K-627: a synced sound started at a place starts there on the next line, `exact` or on its nearest beat.
    double startNorm = -1.0;
    bool exact = false;
    bool live = true;  // K-554: follows setPreviewPitch / Speed / Quant while it plays (the Browser's own preview)
  };
  // Plays a sample directly to the output (browser preview); nullptr stops it.
  // J-112: `own` = an editor's own Play (Loupe standalone), plugin playback.
  // `loopFrom` >= 0 (an editor's own loop): at the end the preview goes on from that frame,
  // with no gap, until it is stopped or replaced. It plays as it is: the Browser's live controls leave it alone (as any `own` one).
  // K-612: `info` says what it is, kept with the sound; left out, the player knows no file for it (an
  // editor's own rendering).
  void preview(SamplePtr sample, bool own = false, int64_t loopFrom = -1, const PreviewInfo& info = {});
  void preview(SamplePtr sample, const PreviewOptions& opt, const PreviewInfo& info = {});
  // K-612 (UI thread): what plays now; empty when nothing does.
  const PreviewInfo& previewInfo() const;
  // K-612 (UI thread): only the newest request may play. A sound that is not ready yet asks first and
  // plays only while its request is still the newest: every preview() and every Stop is a newer one.
  uint64_t askPreview() { return ++previewAsk_; }
  bool previewAsked(uint64_t ask) const { return ask == previewAsk_; }
  uint64_t previewSerial() const { return previewAsk_; }  // of the newest request
  // K-627 (K-416): goes on from `frame` of the sound that plays: at once, exactly there; or, a synced sound while the song
  // plays, on the next line of the preview's grid, at the nearest beat of the sound (its eighths with the 1/8 grid; `exact`: at
  // that frame). A newer one replaces a queued one.
  void jumpPreview(double frame, bool exact = false);
  void cancelPreviewJump();  // takes a queued one back
  void seekPreview(double normPos) { jumpPreview(previewOwner_ ? std::clamp(normPos, 0.0, 0.9999) * static_cast<double>(previewOwner_->frames()) : 0.0, true); }
  // K-627: the jump that is queued, as the audio thread has it.
  struct PreviewQueue {
    bool queued = false;
    double pos = 0;   // the frame it goes to
    double at = 0;    // the song tick it comes at
    double fill = 0;  // 0 (just queued) .. 1 (now)
    PreviewBeats beats;  // the playing sound's beats, as the jumps land on them (beatFrames 0: it plays out of time)
  };
  PreviewQueue previewQueue() const;
  // K-417 / K-407: live updates while a preview plays (allocation-free, atomic).
  void setPreviewPitch(double semitones);
  void setPreviewSpeed(double speedMult);
  void setPreviewQuant(PreviewQuant q);
  void setPreviewVolume(double gain);  // K-612: of every preview, 0..1 (1: as it is)
  bool previewing() const { return previewing_.load(); }
  bool previewPending() const { return pvPendingUi_.load(std::memory_order_relaxed); }
  float previewPosition() const { return pvNormPos_.load(std::memory_order_relaxed); }
  const Sample* previewSamplePtr() const { return previewOwner_.get(); }
  void setMetronome(bool on) { metronome_.store(on); }
  // MIDI input (called from the MIDI driver thread; single producer).
  void midiEvent(uint8_t status, uint8_t d1, uint8_t d2);
  // K-567 b (the caller of midiEvent, in order with its events): ends the MIDI notes of a key (-1: every key) on a
  // MIDI channel (0..15, -1: all). choke: silent within about 4 ms, notes let go before too; else let go as by
  // their note-offs.
  void endMidiNotes(int channel, int key, bool choke);
  // K-215: MIDI 2.0 UMP high-resolution input (lock-free, zero allocation; 16-bit velocity,
  // 32-bit CC / pitch bend / poly pressure / per-note pitch bend & controllers).
  void midi2Event(const midi2::UmpPacket& pkt);
  float lastMidi2Velocity() const { return m2LastVel_.load(std::memory_order_relaxed); }
  double lastMidi2CcValue() const { return m2LastCc_.load(std::memory_order_relaxed); }
  float lastMidi2PerNoteBend() const { return m2LastPnBend_.load(std::memory_order_relaxed); }
  // Channel that MIDI input plays (UI thread).
  void setMidiTarget(ObjectId channel) { midiTarget_.store(channel); }
  // K-438: recording an instrument's MIDI output (a hosted plugin's, or a built-in sequencer's).
  // While `channel` is set (UI thread; kNoId stops), the audio thread copies every message the
  // channel's instrument sends into a fixed ring with the transport tick it was sent at (pattern
  // ticks in pattern mode, song ticks in song mode); only while the transport plays. Nothing is
  // allocated or locked on the audio thread; a full ring drops messages (counted).
  struct CapturedMidi {
    double tick = 0;
    uint32_t pass = 0;  // transport passes: grows by one at every loop wrap and Play
    uint8_t s = 0, a = 0, b = 0;
  };
  void captureMidiOf(ObjectId channel) { capChannel_.store(channel, std::memory_order_release); }
  ObjectId midiCaptureChannel() const { return capChannel_.load(std::memory_order_acquire); }
  // UI thread: moves up to `max` captured messages into `out` (oldest first), no allocation.
  int drainCapturedMidi(CapturedMidi* out, int max) {
    size_t t = capTail_.load(std::memory_order_relaxed);
    const size_t h = capHead_.load(std::memory_order_acquire);
    int n = 0;
    while (t != h && n < max) {
      out[n++] = capRing_[t % kCapRing];
      ++t;
    }
    capTail_.store(t, std::memory_order_release);
    return n;
  }
  uint64_t capturedMidiDropped() const { return capDropped_.load(std::memory_order_relaxed); }
  // Notes on MIDI channel `midiCh` (0..15) play `channel`; kNoId = the
  // channel set by setMidiTarget (the selected one). UI thread.
  void setMidiChannelRoute(int midiCh, ObjectId channel) {
    if (midiCh >= 0 && midiCh < 16) midiRoute_[midiCh].store(channel);
  }
  ObjectId midiChannelRoute(int midiCh) const { return midiCh >= 0 && midiCh < 16 ? midiRoute_[midiCh].load() : kNoId; }
  // Pitch bend range (semitones) applied to built-in instruments for notes from
  // MIDI channel `midiCh` (hosted plugins get the raw pitch bend).
  void setBendRange(int midiCh, float semitones) {
    if (midiCh >= 0 && midiCh < 16) bendRange_[midiCh].store(semitones);
  }
  // K-144 / K-99: Full MPE configuration (Lower/Upper/Both zones, member pitch bend range,
  // raw passthrough for hosted plugins). Lock-free, UI thread -> audio thread.
  void setMpeConfig(const MpeZoneConfig& cfg) {
    MpeZoneConfig c = cfg;
    c.normalize();
    mpeZoneMode_.store(static_cast<int>(c.mode), std::memory_order_relaxed);
    mpeLowerMembers_.store(c.lowerMembers, std::memory_order_relaxed);
    mpeUpperMembers_.store(c.upperMembers, std::memory_order_relaxed);
    mpeBendRange_.store(c.mode == MpeZoneMode::Upper ? c.upperBendRange : c.lowerBendRange, std::memory_order_relaxed);
    mpeUpperBendRange_.store(c.upperBendRange, std::memory_order_relaxed);
    mpeMasterBendRange_.store(c.masterBendRange, std::memory_order_relaxed);
    mpeRawPassthrough_.store(c.rawPassthrough, std::memory_order_relaxed);
    mpeInput_.store(c.enabled, std::memory_order_relaxed);
    mpeConfigDirty_.store(true, std::memory_order_release);
  }
  void setMpeInput(bool on, float bendRange) {
    MpeZoneConfig c;
    c.enabled = on;
    c.mode = MpeZoneMode::Lower;
    c.lowerMembers = 15;
    c.upperMembers = 0;
    c.lowerBendRange = std::clamp(bendRange, 1.0f, 96.0f);
    c.upperBendRange = c.lowerBendRange;
    setMpeConfig(c);
  }
  // Pedals: CC 64 sustain, CC 66 sostenuto, CC 67 soft (velocity × factor).
  void setPedals(bool sostenuto, bool soft, float softFactor) {
    sostenutoOn_.store(sostenuto);
    softOn_.store(soft);
    softFactor_.store(softFactor);
  }
  // Sustain holds notes (Settings > MIDI > Pedals): while CC 64 is down Gridline holds the
  // note-offs itself (live input, a channel's Sustain parameter, CC 64 from a MIDI Out channel)
  // and also sends the pedal to the instrument. Off: note-offs go out when the keys lift and
  // only the instrument acts on the pedal (piano plugins that model their own pedal).
  void setSustainHolds(bool on) { sustainOn_.store(on); }
  bool sustainHolds() const { return sustainOn_.load(std::memory_order_relaxed); }
  // Starts playback after a count-in of `ticks` (metronome clicks while the
  // transport waits at its position).
  void playWithCountIn(double ticks);
  bool countingIn() const { return countingIn_.load(); }
  // MIDI sync output (clock / MTC) for the transport, sample-accurate.
  void setSyncOut(SyncOut mode) { syncMode_.store(static_cast<int>(mode)); }
  MidiEventRing& syncEvents() { return syncRing_; }
  // Absolute sample counter at the start of the last processed block, and the
  // steady-clock time (seconds) when that block was processed (MIDI out timing).
  int64_t blockSample() const { return blockSampleUi_.load(); }
  double blockTime() const { return blockTimeUi_.load(); }
  // K-226: the song tick (pattern tick in pattern mode) the performer heard at `wall` (steady-clock
  // seconds, the clock MIDI input is stamped with) when the output lags the rendering by `latency`
  // seconds. During a count-in: ticks before the start (negative distance to it). False when
  // nothing was played since the transport started.
  bool heardTick(double wall, double latency, double* tick) const {
    return heard_.tickAt(wall, latency, playSerial_.load(std::memory_order_relaxed), tick);
  }
  // Tests: the time blocks count as rendered at (< 0: the steady clock).
  void setTestWallClock(double seconds) { testWall_.store(seconds, std::memory_order_relaxed); }

  bool playing() const { return playing_.load(); }
  PlayMode mode() const { return mode_.load(); }
  ObjectId pattern() const { return pattern_.load(); }
  // The current tick. K-529: a position the UI set (Stop, a click) reads from the moment it is set, until the
  // audio thread has published a block that applied it (a block under way never shows the spot it left).
  double position() const {
    if (posSeqDone_.load(std::memory_order_acquire) != uiPosSeq_.load(std::memory_order_acquire)) return uiPosTick_.load(std::memory_order_relaxed);
    return posTick_.load();
  }
  // Time-weighted average (CpuMeter). c080-hype-bugs: negative until the first window of real blocks is
  // measured (no reading yet: readouts show a dash, not a number made of the engine's first blocks).
  // (K-534 dev: GRIDLINE_DEV_STILL pins the measured loads at 0, so test pictures repeat byte for byte)
  float cpuLoad() const { return devStillCpu() ? 0.0f : cpu_.load(); }
  // Worst block load (fraction of real time) since the UI last read it.
  float takeCpuPeak() {
    const float p = cpuPeak_.exchange(0.f, std::memory_order_relaxed);
    return devStillCpu() ? 0.0f : p;
  }
  static bool devStillCpu() {
    static const bool on = std::getenv("GRIDLINE_DEV_STILL") != nullptr;
    return on || stillCpu_.load(std::memory_order_relaxed);
  }
  // GSF A2: the same for a --fixed-dt --screenshot run (main.cpp): its picture shows no load measured in that run.
  static void setStillCpu(bool on) { stillCpu_.store(on, std::memory_order_relaxed); }

  // Processing threads for the mixer graph, including the audio thread
  // (1 = single-threaded). UI thread; starts pool threads as needed. The
  // output is bit-identical for any thread count.
  void setThreads(int n);
  int threads() const { return threads_.load(std::memory_order_relaxed); }
  // K-277 (tests): graph blocks run on the audio thread alone / shared out over the pool.
  uint64_t serialBlocks() const { return serialBlocks_.load(std::memory_order_relaxed); }
  // K-142 (0.7.8): mixer track blocks left out whole (a track at rest with nothing coming in; tests).
  uint64_t hushedTracks() const { return hushedTracks_.load(std::memory_order_relaxed); }
  // K-142 (0.7.8 follow-up, tests): blocks in which the whole graph stayed at rest and was left out in
  // one pass (sleepGraph), and stopped blocks made longer than one control block while it rested.
  uint64_t sleptBlocks() const { return sleptBlocks_.load(std::memory_order_relaxed); }
  uint64_t longRestBlocks() const { return longRestBlocks_.load(std::memory_order_relaxed); }
  // K-142e (0.7.9): blocks skipped in true O(1) whole-graph deep sleep (zero node traversal).
  uint64_t deepSleptBlocks() const { return deepSleptBlocks_.load(std::memory_order_relaxed); }
  bool graphDeepAsleep() const { return deepSleepProgUi_.load(std::memory_order_acquire) != nullptr; }
  // (tests) false: never sleep the whole graph nor lengthen a block (each node rests on its own, as before)
  void setGraphSleep(bool on) { graphSleep_.store(on, std::memory_order_relaxed); }
  uint64_t parallelBlocks() const { return parallelBlocks_.load(std::memory_order_relaxed); }
  uint64_t workerWakeups() const { return pool_.wakeups(); }
  // K-546 (tests, bench): threads park when they have nothing to do in a block (on by default; off: they
  // spin as before), and what the parking did (task waits and the audio thread's wait for the last task).
  void setWorkerParking(bool on) { parking_.store(on, std::memory_order_relaxed); }
  // How long a worker / the audio thread spins with nothing ready before it parks (ns).
  void setParkSpin(uint64_t workerNs, uint64_t audioNs) {
    parkSpinWorkerNs_.store(workerNs, std::memory_order_relaxed);
    parkSpinAudioNs_.store(audioNs, std::memory_order_relaxed);
  }
  const Parking& taskParking() const { return taskPark_; }
  const Parking& doneParking() const { return donePark_; }  // GitHub #66: pool threads woken for a block
  // Worker threads that run with real-time scheduling (the others can be
  // preempted mid-block and stall the audio thread waiting for their tasks).
  int realtimeWorkers() const { return pool_.realtimeThreads(); }
  int workerThreads() const { return pool_.threads(); }
  uint64_t workerPeriodNs() const { return pool_.periodNs(); }  // K-474 I-3: the device buffer the workers keep time with
  // K-474 (0.8.0): device callbacks timed against their deadline (DeadlineCounter): all of them, the
  // ones that took longer than their buffer lasts (a dropout) and the ones over 80 % of it. Counted
  // since the engine was made, by processInterleaved and by drivers that wrap their callback in a
  // CallbackClock; the counts mean something only with a real-time clock (App::audioClockRealtime).
  uint64_t deviceCallbacks() const { return callbacks_.load(std::memory_order_relaxed); }
  uint64_t deadlineMisses() const { return deadlineMisses_.load(std::memory_order_relaxed); }
  uint64_t deadlineNearMisses() const { return deadlineNear_.load(std::memory_order_relaxed); }
  // K-474 (bench): engine blocks rendered so far (a device buffer splits at barriers into several).
  uint64_t engineBlocks() const { return blocks_.load(std::memory_order_relaxed); }
  // Audio thread: one device callback of `frames` (0: no deadline, not counted), timed from here to
  // the end of the scope. Two clock reads and a relaxed add per callback.
  class CallbackClock {
   public:
    CallbackClock(AudioEngine& e, int frames) noexcept;
    ~CallbackClock();
    CallbackClock(const CallbackClock&) = delete;
    CallbackClock& operator=(const CallbackClock&) = delete;

   private:
    AudioEngine& e_;
    int frames_;
    std::chrono::steady_clock::time_point t0_;
  };
  // K-474 (tests and the paced benchmark): realtime playback shares every graph block out over every
  // thread, whatever the gate and the heavy-task estimate say (they depend on timing; forced, the
  // realtime path is deterministic and its output can be compared across thread counts).
  void setForceParallel(bool on) { forceParallel_.store(on, std::memory_order_relaxed); }
  // K-474 M9: instruments in their own process handed their block at the start of the graph (early
  // dispatch; on by default, real time only); and how many blocks were handed over so (tests, bench).
  void setEarlyDispatch(bool on) { earlyDispatch_.store(on, std::memory_order_relaxed); }
  // K-474 M9 (tests, bench A/B): 0 = the gate as it is (waiting is not working); 1 = as before M6; 2 = M6.
  void setGateMode(int mode) { gateMode_.store(mode, std::memory_order_relaxed); }
  uint64_t earlyBlocks() const { return earlyBlocks_.load(std::memory_order_relaxed); }
  // K-474 M9 (tests): what the parallel gate was given for the last realtime block: the tasks' CPU work,
  // the time they waited for sandboxed plugins, and how many of them waited (any thread).
  void lastGateInput(uint64_t& work, uint64_t& wait, int& waiters) const {
    work = gateWork_.load(std::memory_order_relaxed), wait = gateWait_.load(std::memory_order_relaxed);
    waiters = gateWaiters_.load(std::memory_order_relaxed);
  }
  // Per channel / insert / slot CPU time (CpuStat in the runtimes). Off by
  // default; costs two clock reads per object per block when on.
  void setProfiling(bool on) { profiling_.store(on, std::memory_order_relaxed); }
  bool profiling() const { return profiling_.load(std::memory_order_relaxed); }
  // K-142 (0.7.8): count the blocks each instrument and effect runs (ChannelRuntime::dspCalls,
  // EffectRuntime::dspCalls) and the blocks the engine makes (countedBlocks). For the CPU report
  // (app/CpuReport.h); off, it costs one branch per object per block and changes nothing heard.
  void setCallCounting(bool on) { countCalls_.store(on, std::memory_order_relaxed); }
  bool callCounting() const { return countCalls_.load(std::memory_order_relaxed); }
  uint64_t countedBlocks() const { return countedBlocks_.load(std::memory_order_relaxed); }
  // Samples between the transport and the master output (plugin delay
  // compensation) for the current program.
  int outputLatency() const;
  // J-143: peak of the master bus (post master effects and fader, the level
  // the mixer's master meter shows) since the UI last read it. A "take": each
  // read resets it, so it never sticks at the loudest moment ever played.
  float takeMasterPeakL() { return outPeakL_.exchange(0.f, std::memory_order_relaxed); }
  float takeMasterPeakR() { return outPeakR_.exchange(0.f, std::memory_order_relaxed); }

  // ---- audio input & recording (J-8, K-430) ----
  // Device input: the capture callback pushes interleaved frames (single
  // producer: the device thread); each processed block takes the same number
  // of frames from the queue (missing frames are silence). UI thread:
  // setInputChannels / setInputSampleRate while the stream is stopped.
  void setInputChannels(int channels);
  int inputChannels() const { return inChannels_.load(std::memory_order_relaxed); }
  // K-430: capture device sample rate (<= 0 = same as engine sampleRate()).
  // When different from sampleRate(), readDeviceInput() resamples smoothly in-place
  // with zero audio-thread allocations so e.g. a 48 kHz USB mic records cleanly at 44.1 kHz.
  void setInputSampleRate(double sr);
  double inputSampleRate() const { return inRate_.load(std::memory_order_relaxed); }
  void pushInput(const float* interleaved, int frames);
  // K-430: stride-aware push when the hardware stream has more channels than kMaxInputChannels
  // (or an explicit device stride); reads the first min(stride, inputChannels()) channels.
  void pushInput(const float* interleaved, int frames, int stride);
  void clearInput();  // drops queued input (UI thread, stream stopped)
  // Frames kept queued as a jitter buffer between the capture and playback
  // callbacks (adds to the input latency). 0 = synchronous mode (no adaptive jitter buffer).
  void setInputPrefill(int frames);
  int inputEffectivePrefill() const { return inEffPrefill_.load(std::memory_order_relaxed); }
  int inputObservedBurst() const { return inObservedBurst_.load(std::memory_order_relaxed); }
  uint64_t inputFramesPushed() const { return inFramesPushed_.load(std::memory_order_relaxed); }
  // Peak of a device input channel since the UI last read it.
  float takeInputPeak(int channel);
  // K-430: dedicated L/R status peak pair for Settings > Audio live meter (does not steal takeInputPeak).
  void takeInputStatusPeaks(float& l, float& r);
  // J-218: input tap. While on, every block's device input (channel `first`,
  // plus `first + 1` when stereo; a mono input feeds both sides) goes into one
  // capture ring, whatever the program and the transport do: an instrument
  // recording from its own editor. UI thread: inputTap() creates the ring on
  // first use (it lives as long as the engine) and the caller drains it.
  const packs::edison::CaptureRing& inputTap();
  void setInputTap(int first, bool stereo);  // first < 0: off
  bool inputTapOn() const { return tapFirst_.load(std::memory_order_relaxed) >= 0; }
  int inputUnderruns() const { return inUnderruns_.load(std::memory_order_relaxed); }
  // Disk recording: armed mixer tracks capture their input while recording is
  // on and the transport plays (not during a count-in). `latency` = samples by
  // which the input lags the music the performer hears (device input + output
  // latency + manual offset); captured frames are placed that much earlier.
  void setRecording(bool on) { recordOn_.store(on); }
  // K-123 monitoring, for every armed track (Settings: record.monitor.*). Input only: an armed
  // track in Auto hears its input all the time; otherwise (tape style) it hears it while stopped
  // and inside the punch range, and not before the punch in or after the punch out. Low latency:
  // while recording, armed tracks skip their effects that add latency.
  void setMonitorInputOnly(bool on) { monInputOnly_.store(on, std::memory_order_relaxed); }
  bool monitorInputOnly() const { return monInputOnly_.load(std::memory_order_relaxed); }
  // K-123 pre-roll and post-roll (song ticks), used while the record button is armed in song mode
  // with a punch range: Play starts `pre` before the punch in (the first pass only; a looping
  // selection wraps to its start as before), and with `post` > 0 the transport plays on past the
  // punch out instead of looping and stops `post` after it (rollStops() counts those stops).
  void setRecordRoll(bool armed, double pre, double post) {
    rollArmed_.store(armed, std::memory_order_relaxed);
    preRoll_.store(std::max(0.0, pre), std::memory_order_relaxed);
    postRoll_.store(std::max(0.0, post), std::memory_order_relaxed);
  }
  int rollStops() const { return rollStops_.load(std::memory_order_relaxed); }
  void setLowLatencyMonitoring(bool on) { lowLatMon_.store(on, std::memory_order_relaxed); }
  bool lowLatencyMonitoring() const { return lowLatMon_.load(std::memory_order_relaxed); }
  // K-123: does an armed (or any) track hear its input now (the graph's rule, for tests and the UI).
  bool hearsInput(uint8_t monitor, bool armed, bool playing, double tick) const;
  bool recordingOn() const { return recordOn_.load(); }
  void setRecordLatency(int samples);
  int recordLatency() const { return recLatency_.load(std::memory_order_relaxed); }
  // Punch range (song ticks): only frames inside it are captured. end <= start: none.
  void setPunch(double start, double end) {
    punchA_.store(start);
    punchB_.store(end);
  }
  // Take boundaries, in the order the audio thread produced them. A Start
  // event comes before the take's first frame enters the track's capture
  // ring; an End event after its last frame.
  struct RecEvent {
    enum Kind : uint8_t { Start, End } kind = Start;
    ObjectId mixer = kNoId;
    size_t ringPos = 0;  // absolute frame index in the track's capture ring
    double tick = 0;     // Start: song position of the take's first frame
    // K-123 (0.7.7): the same frame in the track's capture-while-armed ring (ArmedRing; 0 without
    // one), and whether the boundary is a punch: the transport played on across it (a quick punch,
    // a pre-roll or post-roll), or it lies on the punch range's in or out point.
    size_t armPos = 0;
    bool punch = false;
    // K-321n: the engine frame (a live receipt pass's output clock) the boundary's frame was played
    // at, the track's latency taken off.
    int64_t clock = -1;
  };
  bool popRecEvent(RecEvent& e);

  // ---- K-123 (0.7.7): start on the first sound, and the loopback latency check ----
  // Start on the first sound: while the transport is stopped, the first block in which an armed
  // track's input reaches `level` (linear peak) starts playback there (with the pre-roll, never a
  // count-in) and turns recording on, so the take starts with that block. level <= 0: off. Each
  // start counts in inputStarts(); the request ends with it (or with level 0).
  void armStartOnInput(float level);
  float startOnInputLevel() const { return startLevel_.load(std::memory_order_relaxed); }
  int inputStarts() const { return inputStarts_.load(std::memory_order_relaxed); }
  // Loopback latency check: plays `burst` (the whole output, nothing else plays meanwhile) from
  // the next block and records input channel `channel` from the same frame for `listen` frames.
  // UI thread; false while a check runs. latencyProbeDone(): the capture is ready to read.
  bool startLatencyProbe(int channel, const std::vector<float>& burst, size_t listen);
  bool latencyProbeRunning() const { int s = probeState_.load(std::memory_order_acquire); return s == 1 || s == 2; }
  bool latencyProbeDone() const { return probeState_.load(std::memory_order_acquire) == 3; }
  const std::vector<float>& latencyProbeCapture() const { return probeCap_; }
  void cancelLatencyProbe();

  // ---- J-31 ----
  // Song position jump that waits for the next multiple of `grid` ticks while
  // the transport plays (quantized jumps); grid <= 0 or stopped: at once.
  void jumpTo(Tick tick, Tick grid);
  bool jumpPending() const { return jumpPendingUi_.load(std::memory_order_relaxed); }
  // Incoming MIDI notes land on the scale: `mask` bit k = pitch class
  // (root + k) is in the scale; mask 0 = off. Ties snap down.
  void setMidiScaleSnap(int root, uint16_t mask) {
    midiSnap_.store(mask ? (static_cast<uint32_t>(mask & 0xFFF) | (static_cast<uint32_t>(((root % 12) + 12) % 12) << 12)) : 0u,
                    std::memory_order_relaxed);
  }
  static int snapToScaleMask(int pitch, int root, uint16_t mask);
  // K-477 H2: incoming MIDI notes land on the tones of the song's chord at the playhead (song mode, where
  // the song has a chord; elsewhere the scale snap above applies). A note-off releases the pitch its
  // note-on was snapped to, so a chord change while a key is held never strands a note.
  void setMidiChordSnap(bool on) { midiChordSnap_.store(on, std::memory_order_relaxed); }
  // Audio logger (nullptr = off). UI thread; the previous logger is freed once
  // the audio thread can no longer use it.
  void setLogger(std::shared_ptr<AudioLogger> logger);
  const std::shared_ptr<AudioLogger>& logger() const { return loggerOwner_; }

  // ---- PH-09: running as a plugin inside another application ----
  // Host transport for the next process() call (audio thread, right before
  // process()). While `follow` is set the transport follows the host: it
  // starts and stops with it, relocates when the host position differs from
  // its own (pattern mode: the position within the pattern; song mode: the
  // song position, wrapped at the song end, time selection ignored) and runs
  // at the host tempo. follow = false: the engine runs its own transport.
  struct HostTransport {
    bool follow = false;
    bool playing = false;
    bool hasPosition = false;
    double beats = 0;  // host position in quarter notes
    double bpm = 0;    // host tempo; 0 = keep the project tempo
  };
  void setHostTransport(const HostTransport& t) {
    hostIn_ = t;
    hostNew_ = true;
  }
  bool followingHost() const { return hostFollowUi_.load(std::memory_order_relaxed); }
  // Host macros: normalized value (0..1) of host parameter k, applied every
  // control block to the parameter it is linked to (ProgramBuilder::setHostMacros).
  // A negative value = not set yet (the parameter keeps its own value). Any thread.
  void setHostMacro(int k, float v) {
    if (k >= 0 && k < kHostMacros) macro_[k].store(v, std::memory_order_relaxed);
  }
  float hostMacro(int k) const { return k >= 0 && k < kHostMacros ? macro_[k].load(std::memory_order_relaxed) : -1.f; }
  // J-131: host parameter k of a single-plugin build (normalized 0..1; negative = not
  // set): applied to parameter k of the bank's plugin at the next control block when
  // it changes, and to every set parameter when a new Program starts. Any thread.
  void setHostParam(int k, float v) {
    if (k < 0 || k >= kMaxHostParams) return;
    hostParam_[k].store(v, std::memory_order_relaxed);
    hostDirty_[k >> 6].fetch_or(uint64_t{1} << (k & 63), std::memory_order_release);
  }
  float hostParam(int k) const { return k >= 0 && k < kMaxHostParams ? hostParam_[k].load(std::memory_order_relaxed) : -1.f; }
  // Extra outputs: copies of mixer tracks' output (post fader) for each frame
  // process() renders. mixer[k] = mixer track index (out of range: silence).
  struct OutputTaps {
    int count = 0;
    const int* mixer = nullptr;
    float* const* L = nullptr;
    float* const* R = nullptr;
  };

  // ---- audio thread ----
  // Writes n interleaved stereo frames.
  void processInterleaved(float* out, int frames);
  // K-101 follow-up: a device opened with more than two channels (the system audio on macOS and
  // Linux). Channels 1-2 are the main mix; channels 3-4, 5-6, ... are extra output pairs 0, 1, ...
  // that direct outputs (Hardware Insert sends, Voltage Out) write to; an odd last channel is
  // silent. `channels` <= 2 is processInterleaved above, unchanged.
  void processInterleaved(float* out, int frames, int channels);
  static constexpr int kMaxDevicePairs = 15;  // extra output pairs (as the ASIO extras)
  // Writes n frames to separate buffers (overwrites). `taps`: extra outputs
  // (direct mode only; with a fixed block they are silent).
  void process(float* L, float* R, int frames, const OutputTaps* taps = nullptr);
  // K-480: also the Master's surround bed into `bed` (spatial::kMaxBed planes of `frames`), in the
  // layout's channel order (engine/Spatial.h); the stereo output is then its fold-down. With no
  // surround layout, planes 0-1 are L and R and the others silence.
  // With Listen on: Headphones (setListenOn), a surround layout and no `bed` asked for, L and R are the
  // two ears of the Master's bed (spatial::BinauralRenderer).
  void process(float* L, float* R, int frames, const OutputTaps* taps, float* const* bed);
  // K-480: the live program's bed channels (6 for 5.1, 8 for 7.1; 2 with no surround layout).
  int bedChannels() const;
  static constexpr int kOfflineBlock = 512;  // fixed block of offline renders

 private:
  struct Cmd {
    enum Kind { Play, Stop, Pause, Mode, Pattern, Position, NoteOn, NoteOff, Panic, Loop, Preview, PreviewJump, LoopRange,
                Launch, Release, LiveStop, LiveStopAll, Jump, ReleaseAll, ReleaseLive, StopOwn, BackToArrangement, LaunchScene } kind;
    ObjectId id = kNoId;
    int pitch = 0;
    float value = 0;
    double tick = 0, tick2 = 0;
    uint32_t seq = 0;  // K-529: a position the UI set (sendPosition), 0: none
    const Sample* sample = nullptr;
    PreviewOptions pvOpt = {};
  };
  bool send(const Cmd& c);  // false: the queue was full, dropped
  void sendPosition(Cmd& c);  // K-529: a command that puts the playhead at c.tick, shown at once
  void publishPos() {  // (audio thread) the playhead and the UI's position requests it includes
    posTick_.store(curTick_);
    posSeqDone_.store(rtPosSeq_, std::memory_order_release);
  }
  void processDirect(float* L, float* R, int frames);  // host blocks as given
  void copyTaps(const Program* p, int offset, int n);   // extra outputs of one block
  void processBed(float* L, float* R, int frames, const OutputTaps* taps, float* const* bed);  // K-480: process, before the ears
  void writeBed(const Program* p, const float* L, const float* R, int n, bool silent);  // K-480: the Master's bed of one block
  void drain(const Program* p);
  void processBlock(const Program* p, float* L, float* R, int n);
  void dispatch(const Program* p, int from, int to);  // sequenced events for block samples [from, to)
  // J-170: sequenced notes due after [c0, c1), announced to the instruments that prepare them (Generator::noteAhead).
  void announceAhead(const Program* p, int from, int64_t c0, int64_t c1, const ProgPattern* pat);
  // Releases every sequenced note; `hard` (stop/pause) also clears latched note processors.
  void releaseAll(const Program* p, int offset, bool hard = false);
  // Note-on/off for a channel: straight to its instrument, or into its note processor chain.
  void sendOn(const ProgChannel& ch, uint32_t id, float pitch, float velocity, int offset, int color,
              const NoteProps* props = nullptr);
  void sendOff(const ProgChannel& ch, uint32_t id, int offset);
  float routedPitch(const ProgChannel& dst, float pitch, int offset, int mch);  // K-170
  void glideRouted(const ProgChannel& dst, uint32_t id, int key, int velocity, float pitch, float seconds, int offset, int mch);  // K-170
  // Hosted instruments' MIDI output → channels on the same MIDI port.
  void routePluginMidi(const Program* p, int n);
  // MIDI a channel sent (`ev`, this block's offsets) to the channels listening on its port.
  void deliverMidi(const Program* p, size_t src, const Generator::MidiOutEvent* ev, int count, int n);
  // MIDI Out channels with listeners run first, in Program::midiOrder, and reach them in the
  // same block (their note processors run after the delivery).
  void runMidiOut(const Program* p, int n);
  // Sustain pedal per channel: a note-off waits for the pedal (true) while it is down and
  // Sustain holds notes is on; the pedal from the channel's Sustain parameter or from CC 64
  // delivered to it; pedals of every channel up (stop, loop wrap).
  bool holdForPedal(const ProgChannel& ch, uint32_t id);
  void setChannelPedal(const ProgChannel& ch, bool fromParam, bool down, int offset);
  void applySustainParams(const Program* p);
  void applyChannelCc(const Program* p, int offset = 0, bool between = false);
  void ccForKey(ChannelRuntime& rt);
  void applyCcLanes(const Program* p, double tick, double blockTick);
  void evaluateCc(const Program* p, double tick, double blockTick);
  double ccTick(const Program* p, int gpos, double blockTick) const;
  void releasePedals(const Program* p, int offset, bool hard);
  // Live note on/off (keyboard, MIDI): also plays a layer channel's children.
  void liveOn(const Program* p, const ProgChannel& ch, uint32_t id, float pitch, float velocity, int color);
  void liveOff(const Program* p, const ProgChannel& ch, uint32_t id);
  // K-87: notes for an unloaded instrument (ProgChannel::unloaded) wait here until a Program with
  // it loaded arrives, then play on it (audio thread; fixed size, nothing allocated).
  struct HeldNote {
    ObjectId ch = kNoId;
    uint32_t id = 0;
    float pitch = 0, velocity = 0;
    int color = 0;
    bool live = false;      // played by hand / MIDI (else a song note, with its end in `pd`)
    bool released = false;  // its key came up before the instrument was there
    int64_t at = 0;         // engine clock when it came in
    ChannelRuntime::Pending pd{};
    NoteProps props;
    bool hasProps = false;
    int from = -1;          // K-674: its place in heldFrom_ (-1: its props point into no Program)
    // K-144: a slide that moved it while it waited: its pitch then, and the engine clock where the
    // slide ends (slideTo < 0: none).
    float slideTo = -1;
    int64_t slideEnd = 0;
    // GitHub #87: a 0% note started at a level a slide can raise (silenced at once), and a slide's
    // velocity glide that came while it waited (slideVel < 0: none) with the clock where it ends.
    bool silenced = false;
    float slideVel = -1;
    int64_t slideVelEnd = 0;
  };
  struct HeldOff {
    ObjectId ch = kNoId;
    uint32_t id = 0;
    int64_t due = 0;
  };
  static constexpr int kMaxHeld = 64;
  HeldNote held_[kMaxHeld];
  int heldCount_ = 0;
  // K-674: the Programs waiting notes came from, whose props point into them (a module note's tracker cells). They stay
  // (collectGarbage, UI thread) until those notes have played or are dropped. Only the audio thread writes them, inside a
  // block: a place is filled before that block counts as over and emptied at the end of the block that played or dropped
  // the last note using it. All notes of one block share a place (one Program), so there are never more in use than notes
  // wait, and one: the place of a note that a new one pushed out is free only after the block. Were it full all the same,
  // the note would wait without its properties: no note ever points into a Program that is not here.
  std::array<std::atomic<const Program*>, kMaxHeld + 1> heldFrom_{};
  bool heldFromUsed_ = false;
  void keepHeldFrom(const Program* p, HeldNote& n);
  void releaseHeldFrom();
  HeldOff heldOffs_[kMaxHeld];
  int heldOffCount_ = 0;
  const Program* heldProg_ = nullptr;
  std::atomic<uint64_t> heldDelivered_{0};
  void holdNote(const HeldNote& n);
  void releaseHeld(ObjectId ch, uint32_t id);
  void deliverHeld(const Program* p);
  // The channel pitch to each instrument, before a block's notes (held notes follow it).
  void syncChannelPitch(const Program* p);
  static constexpr double kChannelPitchGlide = 0.005;  // seconds: a held note's glide to a new channel pitch

 public:
  // K-87 (tests): notes that waited for an unloaded instrument and were played once it loaded.
  uint64_t heldNotesDelivered() const { return heldDelivered_.load(std::memory_order_relaxed); }
  int heldNotesWaiting() const { return heldCount_; }
  int heldFromCount() const {  // K-674: Programs kept for waiting notes
    int n = 0;
    for (const auto& h : heldFrom_) n += h.load() != nullptr;
    return n;
  }

 private:
  // Sequenced note start with the channel's note settings (cut groups, mono,
  // porta, polyphony) and slide notes. `at` = absolute start sample.
  // `shift`: ticks added to the event's times (live clips play content ticks from their origin).
  void startNote(const Program* p, const ProgChannel& ch, const NoteEv& e, int offset, int64_t at, double spt, Tick shift = 0);
  // K-25: every sounding note with a bend line follows it to the end of block samples [from, to).
  void applyBends(const Program* p, int from, int to);
  void cutPending(const ProgChannel& ch, int index, int offset);  // cuts and forgets pending note `index`
  // K-165: cut groups, mono and the voice limit for every kind of note (sequenced, live, let go).
  void liveStart(const Program* p, const ProgChannel& ch, uint32_t id, float pitch, float velocity, int color);
  void cutLive(const ProgChannel& ch, int index, int offset);  // cuts and forgets held live note `index`
  // Cuts the channel's notes that started before sample `before` and every note it let go.
  void chokeChannel(const ProgChannel& ch, int64_t before, int offset);
  void cutGroupsOf(const Program* p, const ProgChannel& ch, int64_t at, int offset);  // a note of `ch` starts at `at`
  void limitVoices(const ProgChannel& ch, int offset);  // room for one more note under the voice limit
  static void forgetGone(ChannelRuntime& rt, uint32_t id);
  static void addGone(ChannelRuntime& rt, uint32_t id);
  void runNoteFx(const Program* p, int n);  // note processor chains for this block
  void runNoteFxOf(const Program* p, size_t ci, int n);  // one channel's chain
  // Internal controller links + automation (`eventTick`: J-210, where lanes of
  // recorded events read, the block's first frame after a loop wrap at its start).
  void evaluateLinks(const Program* p, int n, double blockTick, double eventTick);
  // One internal controller link (the first pass, and K-247's late links). `vars`: the formula's.
  void evaluateLink(const Program* p, const ProgLink& l, int n, double* vars);
  // K-247: the LFO pass (Program::lfoOps) after the links and automation of the control block.
  void runLfoPass(const Program* p, int n, double blockTick, double* vars);
  void evaluateLfo(const Program* p, const ProgLfo& f, int n, double blockTick);
  void evaluateEnvelope(const Program* p, const ProgLfo& f, int n, uint32_t triggers);  // K-476 M2
  void applyLfoTarget(const Program* p, const ProgLfoTarget& t, int n);
  // K-247: a note of channel `ch` starts: the Each note LFOs that follow it restart.
  static void restartNoteLfos(const Program* p, const ProgChannel& ch);
  uint64_t ctlStamp_ = 1;  // K-247: counts control blocks (LinkRuntime::appliedStamp)
  // J-210: the automation lanes of the playing mode at `blockTick` (`eventsOnly`: only
  // lanes of recorded events, applied between control blocks on their steps).
  void applyAutomation(const Program* p, double blockTick, double eventTick, bool eventsOnly);
  void updateStripGains(const Program* p);
  // J-210: frames until the next step of a recorded-events lane or the loop end
  // (at most n), so that the block after it starts on that sample.
  int untilEventStep(const Program* p, int n) const;
  // R08-01: frames from here (on the control grid) that may render as one block although the
  // Program has automation: a multiple of kControlBlock when every arrangement lane holds one value
  // from the last control-grid evaluation to the block's end and nothing else needs the grid,
  // else kControlBlock. The output is the same: links would be evaluated to the same values.
  // K-317: lanes that move only strip gains (channel / mixer volume and pan) may move inside the
  // block: `stepped` is then set, and processBlock evaluates them at each control block's start
  // (stepGains), which the strips ramp through exactly as they would in 64-frame blocks.
  int settledGridBlock(const Program* p, int n, bool& stepped) const;
  // K-317: true when the lane's target is a strip gain only (nothing else in the graph reads it).
  static bool gainOnlyLane(const Program* p, const ProgAutoLane& a);
  // True when the lane moves a parameter of a plugin that takes values inside a block: it renders in
  // blocks of kStepBlock (exports too: a plugin that reads only a block's last value then sounds the
  // same in both), its value at each control block's start in paramSteps_.
  static bool stepLane(const Program* p, const ProgAutoLane& a);
  static constexpr int kStepBlock = 256, kMaxStepLanes = 128;
  void stepParams(const Program* p, double anchor, int64_t clock, int n);
  // A channel's MIDI controller moves inside such a block too: stepCc sends its value of each control block at that
  // block's frame, ahead of the notes there. Not with Program::manyCc.
  static bool ccLane(const Program* p, const ProgAutoLane& a);
  void stepCc(const Program* p, double anchor, int64_t clock, int n);
  void keepSteps(const Program* p);  // the block's last values stay: the next one may start off the control grid
  static std::vector<float>& stepTarget(const Program* p, int node, int slot);
  // The steps of one instrument (slot -1) or effect in this block, copied to `out`.
  static constexpr int kMaxSteps = kMaxStepLanes * (kStepBlock / kControlBlock - 1);
  int stepsOf(int node, int slot, ParamStep* out) const;
  // K-317: a stepped block's strip gains at the start of each of its control blocks after the
  // first (the first is the grid evaluation's): lanes evaluated at those control blocks' ticks.
  void stepGains(const Program* p, double anchor, int64_t clock, int n);
  // K-193: frames until the next meter change in song time or (K-203) the song loop's wrap (at most n), so that the block after it
  // starts on the change's first sample and hosted plugins see the new meter from there.
  int untilMeterChange(const Program* p, int n) const;
  // Live mode: clip launching, follow actions and the launched clips' notes for block samples [from, to).
  void dispatchLive(const Program* p, int from, int to);
  void liveCommand(const Program* p, const Cmd& c);
  void clearLive();
  // grid2-1118 (audio thread): a clip queued on its track (its own launch settings over the track's; `at`
  // >= 0: exactly then, as a follow action); a track's stop; a scene launched; the follow action tick of
  // a clip starting at `at`; one of a follow spec's actions picked by chance; the clip a follow action
  // goes to (-1: none, the track stops); what is due at the start of a block (a scene follow action, a
  // scene's tempo / time signature) and the samples to the next of them; the transport moved with the
  // Clips Arrangement (a scene inserted or deleted while it plays).
  Tick queueLaunch(const Program* p, const ProgLiveClip& lc, const ProgLiveTrack& lt, Tick now, bool legato, Tick at);
  void queueStopTrack(const Program* p, int track, Tick now, Tick at);
  void launchSceneNow(const Program* p, int k, Tick now, Tick at);
  Tick followTick(const Program* p, const ProgLiveClip& lc, Tick at) const;
  FollowAction pickFollow(const FollowSpec& f, int* jump);
  int followTarget(const Program* p, const ProgLiveTrack& lt, int li, FollowAction a, int jump);
  void sceneStep(const Program* p);
  int untilSceneEvent(const Program* p, int n) const;
  void shiftTransport(double d);
  void shiftLive(Tick d);
  Tick barAt(const Program* p, Tick t) const;
  // grid-1118: launched clips play in this block (live mode, or song mode under the clip grid).
  bool liveOn() const { return tMode_ == PlayMode::Live || (tMode_ == PlayMode::Song && sessionOver_.load(std::memory_order_relaxed)); }
  void publishArrangementOff();
  static float linkValue(const ProgLink& l, double normalized);  // in the parameter's own units
  void applyLinkValue(const Program* p, const ProgLink& l, double normalized);
  // Transport clock through the tempo map (song mode: tempo automation;
  // pattern mode: constant). `clk` samples after the tick `anchor`.
  // Following a host (PH-09): its tempo, constant.
  const TempoMap& clockMap(const Program* p) const {
    return hostTempo() ? hostMap_ : sceneTempo() ? sceneMap_ : modTempo(p) ? modTempoMap_ : tMode_ == PlayMode::Song ? p->tempoMap : p->flatMap;
  }
  bool hostTempo() const { return hostFollow_ && hostBpm_ > 0; }
  // grid2-1118: a launched scene's tempo is in force (song mode under the clip grid).
  bool sceneTempo() const { return sceneBpm_ > 0 && tMode_ == PlayMode::Song; }
  // 0.7.9: an internal controller / LFO drives SongParam::Tempo (zero-alloc constant map).
  bool modTempo(const Program* p) const { return p && p->tempoLinked && modTempoBpm_ > 0.0 && !hostTempo() && !sceneTempo(); }
  const TempoMap& songMap(const Program* p) const { return hostTempo() ? hostMap_ : sceneTempo() ? sceneMap_ : modTempo(p) ? modTempoMap_ : p->tempoMap; }
  const TempoMap& flatMap(const Program* p) const { return hostTempo() ? hostMap_ : sceneTempo() ? sceneMap_ : modTempo(p) ? modTempoMap_ : p->flatMap; }
  double flatBpm(const Program* p) const { return hostTempo() ? hostBpm_ : sceneTempo() ? sceneBpm_ : modTempo(p) ? modTempoBpm_ : p->tempo; }
  void followHost(const Program* p);  // applies hostIn_ (start of a process() call)
  double tickAt(const Program* p, double anchor, double clk) const { return clockMap(p).tickAfterSamples(anchor, clk, sr_); }
  // First sample (counted from the anchor) at or after `tick`. A position within a millionth of a
  // sample after a frame is that frame: the tempo map's sums over many tempo changes carry rounding
  // that size, and an event exactly on a frame (an imported song's rows) must not slip to the next.
  int64_t sampleAt(const Program* p, double anchor, double tick) const {
    return static_cast<int64_t>(std::ceil(clockMap(p).samplesBetween(anchor, tick, sr_) - 1e-6));
  }
  void drainMidi(const Program* p);
  // J-109 (audio thread): releaseAllNotes / releaseLiveNotes / the panic.
  void releaseEverything(const Program* p);
  void releaseLive(const Program* p);
  // J-112 (audio thread): Cmd::StopOwn, and what pluginPlayback() reads.
  void stopOwn(const Program* p);
  void publishOwn(const Program* p);
  void resetMidiState();
  void beginPanic();
  void applyPanicFade(const Program* p, float* L, float* R, int n);
  void killEverything(const Program* p);
  // Mixer graph of one block (AudioEngineGraph.cpp).
  void runGraph(const Program* p, int n);
  static void graphJob(void* self, int worker);
  void claimTasks(int worker);
  void runTask(int task, int worker);
  uint64_t runTaskFrom(int task, int worker, uint64_t t0);  // K-142: realtime, timed from t0; returns its end
  void runChannel(size_t channel, int worker);
  void noteQuiet(ChannelRuntime& rt, float peak, bool calm, bool muted, int n, bool jumpOnly = false);  // K-277, K-546
  // GitHub #66: after a block a hosted effect ran with `silentIn` (its input exact silence) and
  // `may` (it may rest now): counts its inaudible output, rests it.
  void noteEffectQuiet(EffectRuntime& rt, const float* L, const float* R, bool silentIn, bool may, int n);
  void runMixer(size_t mixer, int worker);
  // `early`: the Stage room track's reflections input (its room senders add their reflections there).
  void pullInput(const ProgInput& in, float* accL, float* accR, depth::RoomEarly* early = nullptr, SurroundState* bed = nullptr) const;
  void finishBed(const ProgMixer& m, float* bL, float* bR, float gain, int n) const;  // K-480
  // K-480 S6a: one effect slot of a bed track over its bed (BedFx Linked, Pairs or Bypassed); returns the
  // nanoseconds it took when profiling.
  uint64_t runSlotOnBed(const ProgMixer& m, const ProgSlot& slot, SurroundState& s, size_t idx, int n);
  void stripEqOnBed(const ProgMixer& m, SurroundState& s, int n);
  bool inputSilent(const ProgInput& in) const;                    // K-142: pullInput would add nothing, change nothing
  bool trackHushed(const ProgMixer& m, size_t idx, int n) const;  // K-142: the track stays at rest this block
  // K-142 (0.7.8 follow-up): the whole graph at rest. noteGraphRest (after a graph block): did every
  // instrument and track take a rest path? nodesStayAtRest: nothing outside the graph's own state
  // (an event, an open editor, a link, a note held) can wake one of them in a block of `n` frames;
  // graphSleeps: that, and nothing about the block itself either; sleepGraph: the block as runGraph
  // would make it then, every node's rest bookkeeping in one pass without its checks.
  void noteGraphRest(const Program* p);
  bool nodesStayAtRest(const Program* p, int n) const;
  bool graphSleeps(const Program* p, int n) const;
  void sleepGraph(const Program* p, int n);
  // K-142e (0.7.9): true O(1) whole-graph deep sleep (no node walk while quiescent; O(1) clock catch-up on wakeup).
  void tryEnterDeepSleep(const Program* p, int n);  // n: the block that just went by
  bool canStayDeepAsleep(const Program* p, int n) const;
  void leaveDeepSleep();
  bool longRestProgram(const Program* p);  // the Program allows long blocks at rest (no LFOs, formulas, ...)
  void readDeviceInput(int n);                        // input queue → inBuf_ (start of a block)
  // Armed tracks → capture rings: before the graph (inputs) or after it (post = tracks recording their output).
  void captureRecording(const Program* p, int n, bool post = false);
  void logAudio(const Program* p, const float* mL, const float* mR, int n);  // J-31 audio logger
  void pushRecEvent(const RecEvent& e);
  // Input block of a mixer track (mono tracks duplicate their channel).
  void trimInputs(const Program* p, int n);  // K-123
  const float* inputL(const ProgMixer& m) const;
  const float* inputR(const ProgMixer& m) const;
  double loopEnd(const Program* p) const;
  // Where a wrap lands: the time selection start, else the song loop marker
  // (J-85), else 0.
  double loopStart(const Program* p) const;
  // J-85: marker actions run (song mode, realtime, no time selection, not
  // following a host transport).
  bool markerActions(const Program* p) const;
  // The first marker event playback reaches after `tick` (nullptr: none).
  const ProgMarkerEvent* nextMarkerEvent(const Program* p, double tick) const;
  // Runs a marker event reached at block offset `at`; false when playback stopped.
  bool fireMarker(const Program* p, const ProgMarkerEvent& e, int at);
  // Where the transport wraps now: loopEnd, or the song end while pastLoop_.
  double transportEnd(const Program* p) const;
  bool addVideoSound(const Program* p, const ProgChannel& ch, int n, float* L, float* R);  // K-94
  // Moves the transport to `tick` (sample clock 0) and updates pastLoop_.
  void landAt(double tick);

  double sr_;
  // Programs: owned on the UI thread, published to the audio thread.
  std::shared_ptr<const Program> current_;
  std::vector<std::pair<std::shared_ptr<const Program>, uint64_t>> retired_;
  std::vector<const Program*> pinned_;  // K-288, K-674: retired Programs an instrument or a waiting note still holds (collectGarbage)
  SamplePtr previewOwner_;
  PreviewInfo previewInfo_;  // K-612 (UI thread): what previewOwner_ is
  uint64_t previewAsk_ = 0;  // K-612 (UI thread): the newest request
  std::vector<std::pair<SamplePtr, uint64_t>> retiredSamples_;
  const Sample* pvSample_ = nullptr;  // audio thread
  double pvPos_ = 0;
  double pvLoop_ = -1;  // frame the preview loops back to (-1 = plays once)
  // K-407 / K-416 / K-417: realtime-safe stretched & phase-locked browser preview state (audio thread).
  // K-627: two voices. One plays; the other gets the place the sound goes to next ready in the blocks before it: a voice's
  // start-up is several buffers' worth of work.
  struct PvVoice {
    stretch::Voice voice;
    const Sample* smp = nullptr;
    int64_t cursor = 0;      // the next frame its reader gives
    int64_t loopFrames = 0;  // 0: no loop; past the sound's end: silence
    int seam = 0;            // frames of the crossfade where a loop shorter than its sound is cut (the sound's next frames, fading out)
    int fadeOut = 0, fadeIn = 0;  // frames of the fades at the end of a sound shorter than its loop, and of a loud beginning after it
    double pos = 0.0, speed = 1.0, credit = 0.0;
    bool on = false;
  };
  PvVoice pvVoice_[2];
  int pvNow_ = 0;
  PvVoice& pvCur() { return pvVoice_[pvNow_]; }
  PvVoice& pvNextVoice() { return pvVoice_[pvNow_ ^ 1]; }
  std::vector<float> pvOutL_, pvOutR_;
  bool pvStretchActive_ = false;
  bool pvSynced_ = false;
  bool pvPendingLaunch_ = false;
  bool pvStopOnTransportStop_ = false;
  double pvLastSpeed_ = 1.0;
  // K-627: in time, the sound's beat = pvAt_ + (the song's beat - pvFrom_) x speed; both 0 until a jump.
  PreviewBeats pvBeats_;
  double pvFrom_ = 0.0, pvAt_ = 0.0;
  bool pvJump_ = false;       // a jump (or a start at a place) waits for its line ...
  double pvJumpFrame_ = 0.0;  // ... to go here
  bool pvJumpExact_ = false;
  double pvWaitAll_ = 0.0;    // ticks it waits in all
  int pvSoon_ = 0;            // frames to a restart of the voice that needs no line: a jump at once, a tempo step (0: none)
  double pvSoonFrame_ = -1.0; // the place it goes to (below 0: where the song's place falls)
  bool segsFree_ = false;     // the block's stretch is not the song's time (stopped, or counting in)
  // K-627: 5 ms of the sound that was cut, fading out under what comes after it (a jump, another sound, Stop).
  static constexpr double kPvSoon = 0.012;  // seconds pvSoon_ gives the other voice
  static constexpr int kPvTail = 1024;
  std::array<float, kPvTail> pvTailL_{}, pvTailR_{};
  int pvTailLeft_ = 0, pvTailPos_ = 0, pvTailFrom_ = 0;  // frames left, the next one, where in the block it goes on
  bool pvSounded_ = false;    // the sound has been heard
  int pvFadeIn_ = 0;          // frames of its fade in left, after a cut (-1: decided at its first frame)
  void pvReset();
  void pvCut(float* L, float* R, int at);
  void pvMixTail(float* L, float* R, int to);
  double pvVoicePitch() const;
  int pvNext(int count);  // the sound's next frames into pvOutL_ / R_; fewer: its end
  bool pvMix(float* L, float* R, int at, int count);  // the same, onto the output; false: it has ended
  // K-627: the grid's lines around a song tick.
  void pvLines(const Program* p, double tick, double& down, double& up) const;
  double pvFrameAt(double songBeat) const;
  // What the interface reads (previewQueue): written under a counter that is odd meanwhile.
  std::atomic<uint32_t> pvqSeq_{0};
  std::atomic<bool> pvqOn_{false};
  std::atomic<double> pvqPos_{0}, pvqAt_{0}, pvqFill_{0}, pvqBeat_{0}, pvqBeats_{0};
  double pvWaitAt_ = 0, pvWaitLeft_ = 0;
  void pvPublish();
  static void pvStretchReader(void* ctx, float* const* dst, int frames);
  void pvPrepare(PvVoice& v, double frame, double speed, bool loop);  // its place, no work yet
  bool pvReady(const PvVoice& v, double frame, double speed, bool loop) const;
  void pvStart(double frame, double speed, bool loop);  // the sound goes on from there, on the other voice
  void pvPlan(double frame, double speed, bool loop, double framesLeft, int n);  // it will, in framesLeft: ready by then
  void renderPreview(const Program* p, float* L, float* R, int n);
  void stopPreviewRt();
  std::atomic<bool> previewing_{false};
  std::atomic<bool> pvPendingUi_{false};
  std::atomic<float> pvNormPos_{-1.0f};
  std::atomic<float> pvVolume_{1.0f};
  float pvGain_ = 1.0f, pvGainStep_ = 0.0f;  // (audio thread) at the block's first frame, and what each frame adds
  std::atomic<float> pvPitchSt_{0.0f};
  std::atomic<float> pvSpeedMult_{1.0f};
  std::atomic<int> pvQuant_{static_cast<int>(PreviewQuant::Bar)};
  std::atomic<bool> metronome_{false};
  // MIDI queue (single producer: MIDI thread, single consumer: audio).
  static constexpr uint8_t kEndChoke = 0xF4, kEndLetGo = 0xF5;  // MidiMsg::s of endMidiNotes (key or 0xFF, channel or 0xFF)
  struct MidiMsg {
    uint8_t s, a, b;
  };
  static constexpr size_t kMidiQueue = 1024;
  std::vector<MidiMsg> mqueue_ = std::vector<MidiMsg>(kMidiQueue);
  std::atomic<size_t> mHead_{0}, mTail_{0};
  // K-215: MIDI 2.0 UMP SPSC queue (fixed-size UmpPacket, zero allocation).
  std::vector<midi2::UmpPacket> m2queue_ = std::vector<midi2::UmpPacket>(kMidiQueue);
  std::atomic<size_t> m2Head_{0}, m2Tail_{0};
  std::atomic<float> m2LastVel_{0.0f};
  std::atomic<double> m2LastCc_{0.0};
  std::atomic<float> m2LastPnBend_{0.0f};
  std::atomic<ObjectId> midiTarget_{kNoId};
  // K-438: MIDI output capture (captureMidiOf). The ring is written by the audio thread only and
  // read by the UI thread only. capSegs_ keep the previous block's transport (hosted output is read
  // one block late, its offsets are in that block).
  static constexpr size_t kCapRing = 8192;
  std::array<CapturedMidi, kCapRing> capRing_{};
  std::atomic<size_t> capHead_{0}, capTail_{0};
  std::atomic<uint64_t> capDropped_{0};
  std::atomic<ObjectId> capChannel_{kNoId};
  struct CapSeg {
    int from = 0, len = 0;
    double anchor = 0;
    int64_t clock = 0;
  };
  CapSeg capSegs_[72];
  int capSegCount_ = 0;
  bool capPlaying_ = false;   // the transport played in that block
  uint32_t capPass_ = 0;      // passes so far (see CapturedMidi::pass)
  double capLastTick_ = -1;
  void captureMidi(const Program* p, const Generator::MidiOutEvent* ev, int count, bool previousBlock);
  void keepCaptureBlock();
  ObjectId midiNoteCh_[128] = {};  // channel each sounding MIDI note was sent to
  bool sustain_ = false;
  bool ccAgain_ = false;  // applyChannelCc sends every controller
  const Program* ccProg_ = nullptr;  // the Program applyChannelCc last ran for
  bool sustained_[128] = {};
  std::atomic<ObjectId> midiRoute_[16] = {};
  std::atomic<float> bendRange_[16] = {};
  std::atomic<bool> sostenutoOn_{true}, softOn_{true}, sustainOn_{true};
  std::atomic<float> softFactor_{0.6f};
  bool sostenuto_ = false, soft_ = false;
  bool sostenutoHeld_[128] = {};  // notes caught by the sostenuto pedal
  bool sostenutoOff_[128] = {};   // their key was released while the pedal was down
  uint32_t midiNoteGen_[128] = {};  // K-567 b: raised by a choke of that key, so its next note has an id of its own
  uint8_t midiNoteSrc_[128] = {}; // MIDI channel each sounding MIDI note came from
  float bend_[16] = {};           // current pitch bend per MIDI channel (semitones)
  std::atomic<bool> mpeInput_{false};       // K-144 / K-99
  std::atomic<float> mpeBendRange_{48.0f};
  std::atomic<float> mpeUpperBendRange_{48.0f};
  std::atomic<float> mpeMasterBendRange_{2.0f};
  std::atomic<int> mpeZoneMode_{0};
  std::atomic<int> mpeLowerMembers_{15};
  std::atomic<int> mpeUpperMembers_{0};
  std::atomic<bool> mpeRawPassthrough_{true};
  std::atomic<bool> mpeConfigDirty_{true};
  MpeDecoder mpeDecoder_;
  ObjectId mpeNoteCh_[16] = {};
  uint32_t mpeNoteId_[16] = {};
  int8_t mpeNoteKey_[16] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
  bool mpeSustained_[16] = {};
  bool mpeSostenutoHeld_[16] = {};
  bool mpeSostenutoOff_[16] = {};
  // J-109: notes held from the interface (Cmd::NoteOn / NoteOff), by channel
  // id and key, so they can be released together (audio thread).
  struct LiveKey {
    ObjectId ch;
    int16_t pitch;
    OwnPlay own;  // J-112: held by an editor's own Play (None: a live key)
  };
  static constexpr int kMaxLiveKeys = 256;
  LiveKey liveKeys_[kMaxLiveKeys] = {};
  int liveKeyCount_ = 0;
  std::atomic<int> liveHeldUi_{0};
  // The panic's declick fade (audio thread) and its state for the UI.
  int panicLeft_ = 0, panicTotal_ = 0;
  std::atomic<bool> panicUi_{false};
  std::atomic<uint32_t> panicsDone_{0};
  std::atomic<uint32_t> stopEpoch_{0};  // J-110 (UI thread and the audio thread's host Stop)
  // J-112: plugin playback published by the audio thread (kind << 40 | slot << 32 | id),
  // the stops asked for (UI) and done (audio thread), the preview's owner.
  std::atomic<uint64_t> ownPlay_{0};
  std::atomic<uint32_t> ownStopReq_{0}, ownStopDone_{0};
  double previewSpeed() const;  // audio thread: the playing preview's speed (1 for an editor's own)
  bool previewLive_ = true;     // UI thread: the playing preview follows setPreviewPitch / Speed / Quant
  std::atomic<bool> previewOwn_{false};
  std::atomic<float> outPeakRecent_{0};
  std::atomic<uint64_t> audibleBlocks_{0};  // K-277
  // Two-stage Stop (UI thread): anything that may start sound bumps
  // activity_ (also from the MIDI thread); a Stop with no activity since the
  // previous one while stopped is the second press.
  std::atomic<uint32_t> activity_{0};
  std::atomic<ObjectId> lastLiveChannel_{kNoId};  // K-87
  std::atomic<uint64_t> liveNotes_{0};
  std::atomic<uint64_t> liveNoteOffs_{0};  // GitHub #88
  uint32_t stopActivity_ = 0;
  bool stopArmed_ = false;
  // Count-in and sync output.
  int64_t countInLeft_ = 0, countInTotal_ = 0, countInBeat_ = 1;
  int countInBeats_ = 4, countInGroup_ = 0;  // K-179: beats per bar and accent group of the count-in's meter
  std::atomic<bool> countingIn_{false};
  std::atomic<int> syncMode_{0};
  MidiClockOut clockOut_;
  MidiEventRing syncRing_;
  std::atomic<int64_t> blockSampleUi_{0};
  std::atomic<double> blockTimeUi_{0};
  // K-226: when each stretch of transport was rendered (see heardTick).
  TransportClock heard_;
  uint32_t heardRun_ = 0;      // the playback being rendered: its Play request's serial (audio thread)
  std::atomic<uint32_t> playSerial_{0};  // Play requests (UI thread; the newest one is what heardTick looks for)
  double blockWall_ = 0;       // steady-clock time of the block being rendered (audio thread)
  double countInTps_ = 0;      // ticks per second of the count-in
  std::atomic<double> testWall_{-1};
  double clickPhase_ = 0, clickFreq_ = 0;
  int clickLeft_ = 0, clickStart_ = -1;
  std::atomic<const Program*> live_{nullptr};
  std::atomic<const Program*> running_{nullptr};  // the Program of the block in progress (audio thread); nullptr between blocks
  std::atomic<uint64_t> blocks_{0};

  // Command queue (single producer: UI, single consumer: audio).
  static constexpr size_t kQueue = 4096;
  std::vector<Cmd> queue_;
  std::atomic<size_t> qHead_{0}, qTail_{0};

  // Transport (audio thread), published through atomics.
  bool tPlaying_ = false, tLoop_ = true;
  bool offline_ = false;         // offline render (see setOffline)
  const tap::Pass* tapPass_ = nullptr;  // K-322 (see setTapPass)
  const tap::Pass* fixedTap_ = nullptr;  // K-321n: setTapPass's (it wins over a live pass)
  std::atomic<const tap::Pass*> liveTap_{nullptr};  // K-321n (setLiveTapPass)
  std::shared_ptr<const void> liveTapKeep_;
  std::vector<std::pair<std::shared_ptr<const void>, uint64_t>> retiredTaps_;
  std::atomic<bool> restInstruments_{true};  // K-277
  // Fixed-block mode (setFixedBlock): rendered frames not handed out yet.
  int fixed_ = 0;
  std::vector<float> fifoL_, fifoR_;
  // K-480: the bed planes in fixed-block mode (kMaxBed * fixed_), and where process() puts the bed.
  std::vector<float> fifoBed_;
  float* const* bedDst_ = nullptr;
  int bedOff_ = 0;
  bool bedQuiet_ = true;  // the Master's bed is not this block's (at rest, or reset after a bad value)
  int fifoPos_ = 0, fifoLen_ = 0;
  static constexpr int kMaxBarriers = 16;
  int64_t barriers_[kMaxBarriers] = {};
  int barrierCount_ = 0;
  int64_t nothingAfter_ = std::numeric_limits<int64_t>::max();
  int interp_ = 0;               // offline render interpolation (see setInterpolation)
  bool ctxWasPlaying_ = false;   // transport state of the previous block (ProcessContext::jumped)
  int ctxTsNum_ = 0, ctxTsDen_ = 0;  // K-546: the previous block's time signature (BlockCtx::meterMoved)
  double ctxNextTick_ = 0;
  double loopA_ = 0, loopB_ = 0;  // song-mode time selection (audio thread)
  // J-40: the position was moved past the time selection (ruler click, marker
  // or quantized jump): playback plays on from there to the song end, and only
  // then wraps into the selection, instead of bouncing straight back.
  bool pastLoop_ = false;
  std::atomic<double> arrStart_{0.0}, arrEnd_{0.0};  // K-112c (N55-02): setArrangement
  std::atomic<bool> arrStop_{false};
  std::atomic<bool> stopAtEnd_{false};  // K-415: Song mode stops at end instead of looping
  bool stopsAtEnd() const;  // (audio thread) the transport stops at the song / Arrangement end now
  PlayMode tMode_ = PlayMode::Pattern;
  ObjectId tPattern_ = kNoId;
  double anchorTick_ = 0;   // tick at sample clock 0
  struct NodeStep {
    int node = -1, slot = -1;  // Program channel (slot -1), or mixer track and slot
    ParamStep step{};
  };
  std::array<NodeStep, kMaxSteps> paramSteps_{};
  int paramStepCount_ = 0;
  bool stepNext_ = false;     // K-317: the next processBlock is a stepped block (settledGridBlock)
  double lastGridTick_ = -1;  // R08-01: song tick of the last control-grid link evaluation (-1: none yet)
  int64_t clock_ = 0;       // samples since the anchor
  uint64_t lastMapSig_ = 0;  // tempo map of the last block (re-anchor when it changes)
  double curTick_ = 0;       // position at the end of the last block
  double startTick_ = 0;    // where Play started (Stop returns here)
  std::atomic<bool> playing_{false};
  std::atomic<PlayMode> mode_{PlayMode::Pattern};
  std::atomic<ObjectId> pattern_{kNoId};
  std::atomic<double> posTick_{0};
  std::atomic<double> uiPosTick_{0};     // K-529 (UI thread): the position it set last
  std::atomic<uint32_t> uiPosSeq_{0};    // K-529 (UI thread): its position requests sent
  uint32_t rtPosSeq_ = 0;                // K-529 (audio thread): the newest of them applied
  std::atomic<uint32_t> posSeqDone_{0};  // K-529: published with posTick_: the requests it includes
  std::atomic<AfterDrainHook> afterDrainHook_{nullptr};  // K-529 (tests only)
  std::atomic<void*> afterDrainCtx_{nullptr};
  std::atomic<double> seekTick_{0};        // J-49: the song position marker (where Stop returns)
  std::atomic<bool> returnToSeek_{true};
  double uiLoopA_ = 0, uiLoopB_ = 0;       // UI-thread copy of the time selection
  std::atomic<float> cpu_{-1.0f}, outPeakL_{0}, outPeakR_{0};

  // Note processor timing: transport segments of the current block.
  struct Segment {
    int from, len;
    double anchor;
    int64_t clock;
  };
  int pvLineIn(const Program* p, const Segment& seg, int off, double& line);  // K-627: its frame at which what waits comes (-1: not in it)
  static constexpr int kMaxSegments = 72;
  Segment segs_[kMaxSegments];
  double segT0_[kMaxSegments] = {}, segTA_[kMaxSegments] = {};  // K-64: ticks each segment's clips are looked for in
  int segCount_ = 0;
  int64_t absClock_ = 0;      // samples rendered since construction (control-block grid)
  // Note starts of the current block, in time order (dispatch).
  struct BlockStart {
    int64_t at;  // clock sample
    int ch;
    const NoteEv* ev;
  };
  static constexpr int kMaxBlockStarts = 4096;
  std::vector<BlockStart> starts_ = std::vector<BlockStart>(kMaxBlockStarts);
  NoteBuffer fxA_, fxB_;      // chain scratch

  // Live mode (audio thread): per playlist track, the clip playing and the
  // clip / stop waiting for its launch grid. Clips are kept by id so program
  // rebuilds do not disturb them.
  struct LiveTrack {
    Tick followAt = -1;  // grid2-1118: the active clip's follow action runs at this tick (-1: none)
    ObjectId active = kNoId;
    Tick origin = 0;  // transport tick of the active clip's content tick 0
    ObjectId queued = kNoId;
    Tick queuedAt = 0, queuedOrigin = 0;
    bool stopQueued = false;
    Tick stopAt = 0;
    ObjectId repeat = kNoId;  // grid-1118: a Repeat clip held down: it starts again on every launch grid line
  };
  LiveTrack liveTracks_[kMaxPlaylistTracks];
  // K-94: after tracks were inserted, deleted or moved, what is kept by track number (the launched clips' state, which
  // tracks the clip grid has taken from the arrangement) goes to where those tracks are now.
  void rehomeLive(const Program* p);
  bool rehomeTracks(const Program* p);
  uint32_t trackKeys_[kMaxPlaylistTracks] = {};  // Program::trackKeys of that program
  int trackKeyCount_ = 0;
  uint64_t liveSerial_ = 0;  // the program that was last done for
  LiveTrack liveScratch_[kMaxPlaylistTracks];
  // grid-1118: the clip grid over the arrangement (setSessionOverArrangement): per track, its arrangement
  // clips are silenced (a launched clip started there); the song tick the last live dispatch ended at
  // (a jump of the song position moves the launched clips' times by as much).
  std::atomic<bool> sessionOver_{false};
  uint8_t arrOff_[kMaxPlaylistTracks] = {};
  std::atomic<uint8_t> arrOffUi_[kMaxPlaylistTracks] = {};
  std::atomic<bool> arrOffAny_{false};
  std::atomic<uint8_t> liveStopUi_[kMaxPlaylistTracks] = {};
  double liveLastTick_ = -1.0;
  std::atomic<ObjectId> liveActiveUi_[kMaxPlaylistTracks] = {};
  std::atomic<ObjectId> liveQueuedUi_[kMaxPlaylistTracks] = {};
  std::atomic<Tick> liveOriginUi_[kMaxPlaylistTracks] = {};
  uint32_t liveRng_ = 0x9E3779B9u;
  // Audio of launched audio clips, rendered with the channels (this block).
  struct LivePiece {
    int clip, from, len;
    double anchor;  // content tick at the piece's clock 0
    int64_t clock;
  };
  static constexpr int kMaxLivePieces = 256;
  LivePiece livePieces_[kMaxLivePieces];
  int livePieceCount_ = 0;

  // Scratch buses (audio thread).
  std::vector<std::vector<float>> busL_, busR_;
  std::vector<std::vector<float>> scL_, scR_;    // per mixer track sidechain inputs
  std::vector<std::vector<float>> preL_, preR_;  // per mixer track pre-fader signal (tracks with pre-fader sends)
  // K-142 (0.7.8, audio thread): per bus, the frames from its start known to hold exact silence (in
  // busL_ / busR_), and whether its output this block is exact silence (pre-fader signal too).
  std::vector<int> busZeroLen_;
  std::vector<uint8_t> busSilentNow_;
  MidiPortBus ports_;  // notes MIDI Out channels hold per port (read by MIDI-input effects)
  NoteHitBus hits_;    // J-165: notes / clip starts / MIDI input notes of the current block (note triggers)
  std::vector<float> tmpL_, tmpR_;
  std::vector<float> devTapL_, devTapR_;  // kMaxDevicePairs * kMaxBlock: extra pairs of a multichannel device
  std::atomic<int> listen_{0};            // K-480: spatial::ListenOn
  std::atomic<const spatial::MeasuredHead*> earHead_{nullptr};
  spatial::BinauralRenderer ears_[2];     // K-480: Headphones (audio thread): ears_[earNow_], and the other fading out
  int earNow_ = 0, earFade_ = 0;          // frames of the fade left
  static constexpr int kEarFade = 2048, kEarWarm = 2048;  // the new ears run unheard first: their filters start from silence
  std::vector<float> earOut_;             // 2 * kMaxBlock: the ears fading out
  bool earsOn_ = false;                   // the last call rendered the ears (audio thread)
  std::vector<float> earBed_;             // K-480: spatial::kMaxBed * kMaxBlock: the bed the ears are made from
  std::vector<float> devBed_;            // K-480: spatial::kMaxBed * kMaxBlock: a multichannel device's bed
  // Per-thread scratch for tasks (index = worker; 0 = audio thread).
  struct Scratch {
    float chL[kEngineMaxBlock], chR[kEngineMaxBlock];
    float dryL[kEngineMaxBlock], dryR[kEngineMaxBlock];
    float auxL[kEngineMaxBlock], auxR[kEngineMaxBlock];
    float sideL[kEngineMaxBlock], sideR[kEngineMaxBlock];  // J-45 slot side inputs
  };
  std::vector<Scratch> scratch_;
  // The block the graph tasks render (set by processBlock before runGraph).
  struct BlockCtx {
    const Program* p = nullptr;
    int n = 0;
    bool grid = false;
    int gpos = 0;
    int steps = 1;  // K-317: control blocks of a stepped block (strip gains per control block), else 1
    size_t nb = 0;
    bool profile = false;
    bool count = false;  // K-142: dspCalls counted (setCallCounting)
    bool rest = false;  // K-64: realtime playback: idle channels and effects are left out
    bool restInstruments = true;  // K-277: Rest silent instruments (setRestInstruments)
    bool meterMoved = false;  // K-546: the time signature differs from the previous block's (wakes resting hosted plugins)
    int64_t outFrame = 0;  // K-321: the block's first frame since the engine was made (a receipt pass's output clock)
    ProcessContext ctx;
  } bc_;
  WorkerPool pool_;
  std::atomic<int> threads_{1};
  // K-277 (audio thread): heavy tasks of the last blocks (realtime playback shares a block out only
  // when it has several): a task heavier than kHeavyTaskShare of the block (at least kHeavyTaskMinSec);
  // the estimate holds its highest count for kHeavyHoldBlocks blocks. And only while the whole graph's
  // work keeps the gate open (ParallelGate: over a share of the block's time, with hysteresis): below
  // it one thread finishes in good time, and waking the others only costs what they spend waiting.
  static constexpr double kHeavyTaskShare = 0.02, kHeavyTaskMinSec = 40e-6;
  static constexpr int kHeavyHoldBlocks = 64;
  std::atomic<int> heavyNow_{0};
  std::atomic<uint64_t> workNow_{0};
  std::atomic<uint64_t> waitNow_{0};  // K-474 M9: time the tasks waited for sandboxed plugins (not in workNow_)
  std::atomic<int> waitersNow_{0};    // ... and how many of them waited
  std::atomic<uint64_t> gateWork_{0}, gateWait_{0};  // K-474 M9 (tests): what the gate was last given
  std::atomic<int> gateWaiters_{0};
  std::atomic<bool> earlyDispatch_{true};  // K-474 M9: see setEarlyDispatch
  std::atomic<int> gateMode_{0};           // K-474 M9: see setGateMode
  std::atomic<uint64_t> earlyBlocks_{0};
  uint64_t heavyNs_ = 0;
  int heavyEst_ = 0, heavyHold_ = 0;
  ParallelGate gate_;
  std::atomic<uint64_t> serialBlocks_{0}, parallelBlocks_{0};  // K-277: graph blocks run on one thread / shared out
  std::atomic<bool> forceParallel_{false};                      // K-474 (tests, bench): see setForceParallel
  std::atomic<uint64_t> callbacks_{0}, deadlineMisses_{0}, deadlineNear_{0};  // K-474: see CallbackClock
  std::atomic<uint64_t> hushedTracks_{0};                       // K-142
  // K-142 (0.7.8 follow-up, audio thread): the Program whose whole graph rested in the last block (none:
  // it did not), with what the rest depended on then: Rest silent instruments, low-latency monitoring
  // while recording, and the count of values links and automation changed (applyLinkValue).
  const Program* restProg_ = nullptr;
  bool restInstrPrev_ = true, lowLatPrev_ = false;
  // K-471 P2: parameter writes for the playing Program (patchProgram): a ring the interface thread fills
  // (patchHead_) and the audio thread empties at the start of a block (patchTail_, applyPatches).
  struct PatchOp {
    uint64_t serial = 0;  // Program::serial of the Program the write is for
    float* at = nullptr;
    float value = 0;
    int wake = -1;
    bool last = false;  // the last write of one patchProgram call
  };
  static constexpr size_t kPatchRing = 2048;
  PatchOp patchRing_[kPatchRing];
  std::atomic<size_t> patchHead_{0}, patchTail_{0};
  std::atomic<uint64_t> patchesApplied_{0};
  void applyPatches(const Program* p);
  uint64_t linkChanges_ = 0, linkChangesRest_ = 0;
  bool linksSettled_ = false;  // the last evaluateLinks changed no value
  // K-142 (0.7.8 close): the last evaluateLinks changed nothing at all (no value applied changed, no
  // link's smoothing moved), and what it read then: a stopped block reading the same leaves it out.
  bool linksStill_ = false, linkLinkMoved_ = false;
  const Program* linkSkipProg_ = nullptr;
  double linkSkipTick_ = -1;
  PlayMode linkSkipMode_ = PlayMode::Pattern;
  ObjectId linkSkipPattern_ = kNoId;
  uint64_t linkSkipHolds_ = 0;
  bool blockInput_ = true;  // this block took a command, a MIDI message, a held note or a host change
  const Program* longProg_ = nullptr;  // longRestProgram's answer for this Program
  bool longOk_ = false;
  std::atomic<bool> graphSleep_{true};
  std::atomic<uint64_t> sleptBlocks_{0}, longRestBlocks_{0}, deepSleptBlocks_{0};
  // K-142e (0.7.9): O(1) whole-graph deep sleep state.
  const Program* deepSleepProg_ = nullptr;
  std::atomic<const Program*> deepSleepProgUi_{nullptr};
  SleepLedger sleepLedger_;
  int64_t deepSleepFrames_ = 0;
  size_t deepSleepNb_ = 0;
  uint64_t deepSleepEditorEpoch_ = 0, deepSleepHoldEpoch_ = 0;
  bool deepSleepRestInstr_ = true, deepSleepLowLat_ = false;
  ProcessContext deepSleepCtx_;
  bool lastDirectSilent_ = false;
  int directFrames_ = 0;  // the frames of the processDirect call in progress (audio thread)
  std::atomic<bool> profiling_{false};
  std::atomic<bool> countCalls_{false};          // K-142
  std::atomic<uint64_t> countedBlocks_{0};        // K-142: blocks made while counting
  static inline std::atomic<bool> stillCpu_{false};  // setStillCpu
  std::atomic<float> cpuPeak_{0};
  CpuMeter cpuMeter_;  // audio thread only
  // Audio input (J-8, K-430).
  static constexpr size_t kInputQueueFrames = size_t{1} << 16;  // 65536 frames (~1.48 s @ 44.1 kHz)
  std::vector<float> inQueue_;  // interleaved, kInputQueueFrames * kMaxInputChannels
  std::atomic<size_t> inHead_{0}, inTail_{0};  // frames written / read
  std::atomic<int> inChannels_{2};
  std::atomic<double> inRate_{0.0};  // 0 = matches engine sr_
  std::atomic<int> inUnderruns_{0};
  std::atomic<int> inPrefill_{0};
  std::atomic<int> inEffPrefill_{0};
  std::atomic<int> inObservedBurst_{0};
  std::atomic<uint64_t> inFramesPushed_{0};
  std::atomic<uint32_t> inResetGen_{0};
  // Audio-thread private input jitter/resampler state (zero allocations, fixed-size).
  uint32_t inSeenResetGen_ = 0;
  bool inPrimed_ = false;
  bool inWasUnderrun_ = false;
  int inFadeIn_ = 0;
  size_t inLastHead_ = 0;
  size_t inWaveFrames_ = 0;
  size_t inGapFrames_ = 0;
  size_t inBurstEst_ = 0;
  size_t inMaxGap_ = 0;
  size_t inAdaptPrefill_ = 0;
  size_t inWinMinAvail_ = ~size_t{0};
  size_t inWinFrames_ = 0;
  double inSrcPhase_ = 0.0;
  float inHist_[kMaxInputChannels] = {};
  // Lightweight 2-pole Butterworth anti-aliasing prefilter when downsampling significantly (ratio > 1.15).
  size_t inLpPos_ = 0;
  double inLpRatio_ = 1.0;
  float inLpB0_ = 1.0f, inLpB1_ = 0.0f, inLpB2_ = 0.0f, inLpA1_ = 0.0f, inLpA2_ = 0.0f;
  float inLpZ1_[kMaxInputChannels] = {}, inLpZ2_[kMaxInputChannels] = {};
  std::vector<std::vector<float>> inBuf_;  // per input channel, this block
  const float* inPtrs_[kMaxInputChannels] = {};  // K-170: inBuf_ for ProcessContext::deviceIn
  bool inDirty_[kMaxInputChannels] = {};  // K-142: inBuf_ holds something other than silence
  std::vector<float> silence_;
  std::atomic<float> inPeak_[kMaxInputChannels] = {};
  std::atomic<float> inStatusPeakL_{0.f}, inStatusPeakR_{0.f};
  std::shared_ptr<packs::edison::CaptureRing> tapOwn_;  // J-218 input tap (the UI thread creates it)
  std::atomic<packs::edison::CaptureRing*> tap_{nullptr};
  std::atomic<int> tapFirst_{-1};
  std::atomic<bool> tapStereo_{true};
  std::atomic<bool> recordOn_{false};
  std::atomic<int> recLatency_{0};
  std::atomic<double> punchA_{0}, punchB_{0};
  std::atomic<bool> monInputOnly_{false}, lowLatMon_{false};  // K-123
  std::atomic<bool> rollArmed_{false};                       // K-123 pre / post-roll
  std::atomic<double> preRoll_{0}, postRoll_{0};
  std::atomic<int> rollStops_{0};
  bool rollPunch(double& pa, double& pb) const;  // audio thread: armed, song mode, a punch range
  static constexpr size_t kTickHistory = size_t{1} << 17;  // delayed timeline for latency compensation
  std::vector<double> tickHist_;
  size_t tickHistPos_ = 0;
  size_t tickHistLat_ = 0;  // latency the history was last read with (audio thread)
  std::vector<double> recTick_;  // delayed position of each frame of this block (-1 = not recording)
  // K-123 (0.7.7): the delayed position of every frame while the transport plays, recorded or not
  // (capture while armed), and whether recording was on for each history entry.
  std::vector<double> rawTick_;
  std::vector<uint8_t> recHist_;
  double lastRaw_ = -1;  // rawTick_ of the previous block's last frame
  size_t histStill_ = 0;  // K-142 (0.7.8 close): frames in a row written stopped and not recording (up to kTickHistory)
  const Program* recIdleProg_ = nullptr;  // K-142 (0.7.8 close): a Program with no armed track whose captures are all closed
  std::atomic<float> startLevel_{0};
  std::atomic<uint32_t> startSerial_{0};
  std::atomic<int> inputStarts_{0};
  void startOnInput(const Program* p, int n);
  std::vector<float> probeBurst_, probeCap_;
  std::atomic<int> probeState_{0};  // 0 idle, 1 requested, 2 running, 3 done
  int probeCh_ = 0;
  int64_t probeStart_ = 0;
  void latencyProbe(float* L, float* R, int n);
  static constexpr size_t kRecEvents = 1024;
  std::vector<RecEvent> recEvents_ = std::vector<RecEvent>(kRecEvents);
  std::atomic<size_t> reHead_{0}, reTail_{0};

  // J-31: quantized position jump (audio thread) and the audio logger.
  bool pendJump_ = false;
  double pendJumpAt_ = 0, pendJumpTo_ = 0;
  std::atomic<bool> jumpPendingUi_{false};
  std::atomic<uint32_t> midiSnap_{0};
  std::atomic<bool> midiChordSnap_{false};  // K-477 H2
  int8_t inSnap_[16][128];                  // K-477 H2: the pitch each held input key (per MIDI channel) sounded (-1: none)
  uint8_t heldKeys_[128] = {};              // K-477 H2: input keys holding each sounded pitch (shared input paths)
  // (audio thread) The pitch an input key sounds (on) or releases (off). `shared`: a path whose notes are keyed
  // by sounded pitch (midiNoteCh_): a note-off that leaves another key holding that pitch sets `keep`.
  int snapInput(const Program* p, int mch, int raw, bool on, bool shared, bool& keep);
  std::shared_ptr<AudioLogger> loggerOwner_;
  std::vector<std::pair<std::shared_ptr<AudioLogger>, uint64_t>> retiredLoggers_;
  std::atomic<AudioLogger*> logger_{nullptr};
  float logL_[kEngineMaxBlock] = {}, logR_[kEngineMaxBlock] = {};

  // Task hand-out (see claimTasks).
  std::atomic<int> head_{0}, readyTail_{0}, done_{0};
  // K-546: threads with nothing ready park here (after kParkSpin*Ns of spinning) instead of spinning on.
  Parking taskPark_, donePark_;
  std::atomic<bool> parking_{true};
  std::atomic<uint64_t> parkSpinWorkerNs_{10000}, parkSpinAudioNs_{100000};
  static constexpr uint64_t kParkTimeoutNs = 2000000;

  // PH-09: host transport, macros and extra outputs (audio thread).
  HostTransport hostIn_;
  bool hostNew_ = false, hostFollow_ = false;
  double hostBpm_ = 0;
  TempoMap hostMap_;
  // grid2-1118 (audio thread): the scene tempo in force (0: the song's; sceneMap_ is it as a tempo map) and
  // the scene time signature in force from meterOvAt_ (launch grids count its bars from there), a scene's
  // tempo / time signature waiting for its launch point, the scene follow action due, the last program's
  // live area end and project, and their copies for the interface.
  double sceneBpm_ = 0;
  TempoMap sceneMap_;
  // 0.7.9 (audio thread): live internal-controller modulated tempo (pre-allocated 1-seg map).
  double modTempoBpm_ = 0.0;
  // Live swing (dispatch, dispatchLive): the amount the last block placed notes with, the clock
  // sample it ended on and its anchor (a block that follows on takes no note twice, drops none).
  float swingSeen_ = 0, liveSwingSeen_ = 0;
  int64_t swingSeenEnd_ = -1, liveSwingSeenEnd_ = -1;
  double swingSeenAnchor_ = 0, liveSwingSeenAnchor_ = 0;
  TempoMap modTempoMap_;
  bool meterOv_ = false;
  Tick meterOvAt_ = 0, meterOvBar_ = 384, meterOvBeat_ = 96;
  Tick scenePendAt_ = -1;
  double pendBpm_ = 0;
  int pendNum_ = 0, pendDen_ = 0;
  Tick sceneFollowAt_ = -1;
  int sceneCur_ = -1;
  Tick originTick_ = 0;
  uint64_t originEpoch_ = 0;
  std::atomic<bool> followOn_{true};
  std::atomic<int> liveSceneUi_{-1};
  std::atomic<uint32_t> sceneSerialUi_{0};
  std::atomic<double> sceneBpmUi_{0};
  std::atomic<int> sceneNumUi_{0}, sceneDenUi_{0};
  std::atomic<double> scenePendUi_{-1};
  std::atomic<bool> hostFollowUi_{false};
  std::atomic<float> macro_[kHostMacros];
  // J-131: host parameter bank.
  std::atomic<float> hostParam_[kMaxHostParams];
  std::atomic<uint64_t> hostDirty_[kMaxHostParams / 64];
  const Program* bankProg_ = nullptr;
  void applyHostBank(const Program* p);
  const OutputTaps* taps_ = nullptr;
};

}  // namespace gl
