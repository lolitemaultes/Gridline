// Gridline — browser content model: file kinds, smart search, cheap tempo /
// key detection, a background content indexer with an on-disk cache
// (<config>/browser-index.json), user tags, preset trees and the drag & drop
// target table. Pure logic (no UI); the browser window, plugin picker and drop
// targets in app/ use it.
#pragma once
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <vector>
#include "BrowserHidden.h"
#include "PluginInfo.h"
#include "LibraryFit.h"
#include "Presets.h"
#include "SoundFacts.h"

namespace gl::browse {

// ---------------------------------------------------------------- file kinds
// J-184: Image (Pixel Tone pictures); K-144: Instrument (.sfz / .sf2 multisample maps); K-169: Layer (.gllayer);
// K-162: DrumKit (.h2drumkit, drumkit.xml)
enum class Kind { Other, Audio, Midi, Project, Flp, Fst, Preset, Chain, Shape, Score, Folder, Image, Instrument, Layer, DrumKit };

// By extension (".gridline" / ".gridlinez" are projects; for .json, by name / location: "*.gridline.json" is a
// project, files under a "chains" / "automation" folder of the preset library
// are chains / shapes, other .json files there are plugin presets).
Kind kindOf(const std::string& path);
// K-333: SF2 files open like folders in the browser; one patch of one is the item
// "<file>#patch=<bank>:<program>" (an Instrument). playsOnPatchPlayer: an .sf2 / .sf3 file or such an item.
std::string patchItemPath(const std::string& file, int bank, int program);
bool splitPatchItem(const std::string& item, std::string& file, int& bank, int& program);
bool playsOnPatchPlayer(const std::string& path);
const char* kindName(Kind k);  // "audio", "midi", "project", …
// Kind named in a search filter ("audio", "sample", "wav", "midi", "preset",
// "fst", …); false when unknown.
bool kindFromName(const std::string& name, Kind& out);
// Files the browser lists (everything but Kind::Other / Folder).
inline bool listable(Kind k) { return k != Kind::Other && k != Kind::Folder; }
// K-486 (coordinator 12-18): whether folder `dir` (or one inside it) holds a file the browser lists as audio, not
// hidden (a name starting with '.'). Analysis files beside the audio (Scribe's .glpitch, shared with collaborators)
// do not count. Stops at the first audio file found; false for a missing folder. Local folders only.
bool hasListedAudio(const std::string& dir);

// ------------------------------------------------------------- file metadata
struct FileMeta {
  std::string path;
  Kind kind = Kind::Other;
  uint64_t size = 0;
  int64_t mtime = 0;      // seconds since the epoch
  bool analysed = false;  // audio: decoded once (length, rate, peaks)
  double seconds = 0;
  double rate = 0;
  int channels = 0;
  double bpm = 0;         // 0 = unknown
  int key = -1;           // pitch class 0..11 (C = 0), -1 = unknown
  bool minor = false;
  std::string peaks;      // waveform overview, see encodePeaks
  std::vector<std::string> tags;  // user tags (lower case)
  // K-161: what the file says about itself as a loop (engine/LoopFile.h): its own tags
  // (format, loop or one-shot, category, genre, descriptors), its slices.
  std::vector<std::string> fileTags;
  int slices = 0;
  // K-218: what the audio itself sounds like ("kick", "snare", "hat", "bass", "vocal", "drums",
  // "tonal", ...; sound::analyse), and whether the tempo / key came from the audio.
  std::string sound;
  bool bpmHeard = false, keyHeard = false;
  // K-478: the library's facts (core/SoundFacts.h), filled by the indexer's second stage. factsVersion
  // 0 = not yet analysed for them (an entry from before K-478, or not decodable yet). `type` is the
  // finer kind (K-218's `sound` stays as it was heard); typeConf under sound::kUnsure shows a "?".
  int factsVersion = 0;
  std::string type;
  float typeConf = 0;
  sound::Shot shot = sound::Shot::Unknown;
  int root = -1;            // MIDI note of a pitched one-shot
  uint16_t pcMask = 0;      // pitch classes it uses
  float beat0 = -1;         // a loop's first beat, seconds
  float tone = -1;          // brightness 0..1
  float lufs = -144, peakDb = -144;
  float attackMs = -1, decayMs = -1;
  bool hasLike = false;     // like: kept in <config>/browser-likeness.bin, not in the JSON cache
  sound::LikeVector like{};
  // Length in beats at its tempo; 0 when either is unknown.
  double beats() const { return bpm > 0 && seconds > 0 ? seconds * bpm / 60.0 : 0.0; }
};

// Tempo from a file name: "120bpm", "120 BPM", "loop_128_", "bpm95"; 0 if none.
double bpmFromName(const std::string& name);
// K-112c checkpoint 55 (N54-02): the tempo a dropped file is warped at in Clips. In order: a tempo the
// name states (bpmFromName, or a bare 60..200 number in the name whose beats at that tempo come out
// whole: "Long 120" of 20 s is 40 beats), then a length of whole bars at the Set's tempo (that tempo;
// checkpoint 59, N58-02: 1, 2, 4, 8 or 16 bars only, and only when the kicks, if heard, agree),
// then the detector's reading (`detected`, its half or double) nearest the Set's tempo, then the
// whole-bar reading (1, 2, 4, 8 or 16 bars of 4/4) nearest the Set's tempo. Checkpoint 56 (N55-03): that
// last reading, from the length alone, counts only within kLengthOnlyStretch (6 %) of the Set's tempo.
// Checkpoint 57 (N56-03): or when its tempo is a plausible one (kLengthOnlyMin..kLengthOnlyMax) that
// comes out whole (within kWholeTempoSlack bpm): 4 bars at 90 in a 120 Set read 90.
// 0: none (a one-shot: no tempo said and no whole bars at a likely tempo).
constexpr double kLengthOnlyStretch = 0.06;
constexpr double kLengthOnlyMin = 70.0, kLengthOnlyMax = 180.0;
constexpr double kWholeTempoSlack = 0.05;
// Checkpoint 58 (N57-02): the half / double choice (between the detector's reading, its half and its
// double, or between the whole-bar readings of the length) follows the audio: `beat` is the tempo the
// kicks keep (sound::kickTempo, 0 = none heard), and a reading within kBeatAgree of it wins (a 70 loop
// with offbeat hats reads 70, not 140; 2 bars at 174 read 174, not 87). Without one, a reading within
// kLengthOnlyStretch of the Set's, then one in kAmbiguousLo..kAmbiguousHi, then the nearest the Set's.
// The result is tidied as Clip::syncBpm stores it: whole within kWholeTempoSlack, else to 0.01.
constexpr double kBeatAgree = 0.12;
constexpr double kAmbiguousLo = 80.0, kAmbiguousHi = 160.0;
double warpTempo(const std::string& name, double seconds, double setTempo, double detected = 0, double beat = 0);
// Key from a file name: "Am", "C#min", "F major", "Bb_minor", "key of D"… Tokens
// are delimited by non-letters, so "Amen" or "Cmaj7chord" are not keys.
bool keyFromName(const std::string& name, int& pitchClass, bool& minor);
std::string keyName(int pitchClass, bool minor);  // "A minor", "C# major"
// Parses a key filter ("Am", "c#", "F#m", "Ebmaj", "a minor"); minor = -1
// when the mode is not given.
bool parseKey(const std::string& text, int& pitchClass, int& minor);
// Tempo of a loop from its length: 1, 2, 4, 8 or 16 bars of 4/4 at a tempo in
// [70, 180] BPM that is a whole or half number. 0 when nothing fits (one-shots).
double bpmFromLength(double seconds);
// Tempo stored in a WAV file's "acid" chunk (loop metadata written by many
// sample editors), folded by octaves into [70, 180]; 0 when there is none.
// Reads chunk headers only.
double wavAcidTempo(const std::string& path);
// K-161: a loop file's own tempo, key, tags and slice count (engine/LoopFile.h) into `m`;
// false when the file says nothing about itself as a loop.
bool applyLoopFacts(const std::string& path, FileMeta& m);
// Playback speed ratio for tempo-synced preview: songBpm / sampleBpm, folded
// by octaves into [1/sqrt2, sqrt2] (a 70 BPM loop previews against 140 at 1x).
double syncRatio(double sampleBpm, double songBpm);
// Automatic tags from a path's file name and its two parent folders
// (kick, snare, hat, clap, bass, vocal, fx, loop, perc, pad, lead, …).
std::vector<std::string> autoTags(const std::string& path);

// Waveform overview: per-bucket peak (0..1) quantised into one character each
// ('0'..'9', 'a'..'z' = 36 levels). decodePeaks returns values 0..1.
std::string encodePeaks(const std::vector<float>& peaks);
std::vector<float> decodePeaks(const std::string& s);
// Peaks of interleaved-free channels (max |l|,|r| per bucket).
std::vector<float> computePeaks(const std::vector<float>& left, const std::vector<float>& right, int buckets);

// ---------------------------------------------------------------- smart search
// "kick tag:808 type:audio bpm:120-130 key:Am len:<2"
//   words     every word must appear in the name, folder or tags
//   type:K    file kind (or plugin / instrument / effect for plugin lists); repeatable (OR)
//   tag:T     user or automatic tag; repeatable (AND)
//   bpm:N     N±1, bpm:A-B range, bpm:>N / bpm:<N
//   key:K     pitch class (+ mode when given)
//   len:<S / len:>S / len:A-B   length in seconds (audio)
//   sound:S   K-218: the sound kind heard in the audio (kick, snare, hat, bass, vocal, drums, ...)
//   scale:major|minor   the mode, any key
//   beats:N / beats:A-B   length in beats at the file's tempo (N±0.5)
//   like:"<file>"   K-478: ranked by likeness to that file, by path or name ("more like this"), nearest first; the
//             other filters still apply. likeAnyType / likeSamePack widen / narrow it, likeOwnType keeps to its type (set by the UI).
// K-478 L3: the tone words (brightness, SoundFacts' tone 0..1): dark below kToneWarm, warm (or mid)
// below kToneBright, bright from there.
inline constexpr float kToneWarm = 1.0f / 3.0f, kToneBright = 2.0f / 3.0f;
// A note name ("c4", "F#2", "eb-1"; C4 = 60) as a MIDI note; a name without an octave gives -1 and its
// pitch class in `pc`. False if it is not a note name.
bool parseNoteName(const std::string& text, int& midi, int& pc);

struct Query {
  std::vector<std::string> words;
  std::set<Kind> kinds;
  std::vector<std::string> pluginKinds;  // "plugin", "instrument", "effect", "notefx"
  std::vector<std::string> tags;
  double bpmLo = 0, bpmHi = 0;  // 0/0 = any
  int key = -1, minor = -1;
  double lenLo = 0, lenHi = 0;  // 0/0 = any
  std::vector<std::string> sounds;  // any of them
  double beatsLo = 0, beatsHi = 0;  // 0/0 = any
  std::string like;                 // K-478
  bool likeAnyType = false, likeSamePack = false, likeOwnType = false;
  // K-478 L3: tone:dark..mid (or 0.2..0.5), shot:oneshot|loop|long, root:c2..c3 (C4 = 60; a bare
  // note name = any octave), loud:-14..-8 (LUFS), fits:song (score >= fit::kKeep) or fits:>0.8.
  float toneLo = -1, toneHi = -1;   // -1/-1 = any
  std::vector<sound::Shot> shots;   // any of them
  int rootLo = -1, rootHi = -1;     // MIDI notes; -1/-1 = any
  int rootPc = -1;                  // a note name without an octave
  float loudLo = 0, loudHi = 0;     // 0/0 = any
  bool loudSet = false;
  float fitsMin = -1;               // -1 = no fit filter (Index::search scores against setSongContext)
  bool fileFilters() const {
    return !kinds.empty() || !tags.empty() || bpmHi > 0 || key >= 0 || minor >= 0 || lenHi > 0 || !sounds.empty() || beatsHi > 0 ||
           !like.empty() || toneHi >= 0 || !shots.empty() || rootHi >= 0 || rootPc >= 0 || loudSet || fitsMin >= 0;
  }
  bool empty() const { return words.empty() && pluginKinds.empty() && !fileFilters(); }
};
Query parseQuery(const std::string& text);
// A file against the query (name/folders/tags/metadata). Files without
// detected tempo/key fail bpm:/key: filters.
bool matches(const FileMeta& m, const Query& q);
// A plugin (built-in or hosted) against the query: words in name / category,
// type:plugin|instrument|effect|notefx, tag:<category word>. File-only
// filters (bpm, key, len, file types) exclude plugins.
bool matchesPlugin(const PluginInfo& p, const Query& q, bool favourite = false);
// Lower-case copy.
std::string lower(std::string s);

// ---------------------------------------------------------------- preset tree
// Presets of one plugin type (PresetEntry::folder "a/b") as a folder tree.
struct PresetNode {
  std::string name;                // folder name ("" for the root)
  std::vector<PresetNode> folders;  // sorted by name
  std::vector<size_t> presets;     // indices into the entry list, sorted by name
  size_t count() const;            // presets in this node and below
};
PresetNode buildPresetTree(const std::vector<PresetEntry>& entries);
// Plugin types that have a folder in the preset library (excludes chains /
// automation), sorted.
std::vector<std::string> libraryTypes(const std::string& presetRoot);

// ---------------------------------------------------------------- drag & drop
enum class DropTarget {
  Rack,          // channel rack (empty area or a channel row)
  Playlist,      // playlist lanes
  PianoRoll,     // piano roll grid
  MixerTrack,    // a mixer strip
  MixerSlot,     // an effect slot of a strip
  PluginWindow,  // a plugin window (header / body)
  Workspace,     // anywhere else (file dropped onto the app window)
  Browser,       // the browser window (J-75: folders from other apps)
};
enum class DropAction {
  None,
  NewSamplerChannel,   // audio → new sampler channel with the sample
  AudioClip,           // audio → sampler channel + audio clip at the drop position
  LoadSample,          // audio → the target plugin's sample (sample-based plugins)
  ConvolverIR,         // audio → convolver with the file as impulse response
  ApplyPreset,         // plugin preset → the open plugin (same type)
  NewChannelFromPreset,  // generator preset → new channel
  InsertEffectPreset,  // effect preset → mixer slot / first free slot
  ApplyChain,          // effect chain → the mixer track
  ImportMidiChannels,  // MIDI file → new pattern with one channel per track
  ImportMidiNotes,     // MIDI file → notes of the open pattern / channel
  OpenProject,         // Gridline / FL Studio / zipped project → open (J-52)
  ReplaceSample,       // audio → the sample of the channel row under the pointer (J-75)
  MidiPatternClip,     // MIDI file → new pattern + its clip at the playlist drop position (J-75)
  AddBrowserFolder,    // folder → a browser folder (J-75)
  ReplaceInstrument,   // audio → the channel row of another instrument becomes a sampler with it (J-97)
  ReplaceFromPreset,   // instrument preset → the channel row's instrument (J-97, FL "Replace")
  LoadPicture,         // picture → the picture of a Pixel Tone window / channel row (J-184)
  NewInstrumentChannel,   // .sfz / .sf2 → new Multisampler channel playing it (K-144)
  LoadInstrumentMap,      // .sfz / .sf2 → the open Multisampler / its channel row (K-144)
  ReplaceWithInstrument,  // .sfz / .sf2 → another instrument's row becomes a Multisampler with it (K-144)
  NewLayer,            // layer preset → a new layer with its children (K-169)
  LoadDrumKit,         // drum kit (.h2drumkit, drumkit.xml, its folder) → drum pad channels (K-162)
  NewPatchChannel,         // .sf2 / .sf3 or one of its patches → new Patch Player channel playing it (K-333)
  LoadPatch,               // ... → the Patch Player window / channel row plays it (K-333)
  ReplaceWithPatchPlayer,  // ... → another instrument's row becomes a Patch Player playing it (K-333)
  NewScribeChannel,        // 0.8.0: audio → a new Scribe right below the Scribe dropped on (its further files)
};
// What a dragged item is. FL presets (.fst) are decoded first and described
// by what they contain (plugin preset or chain).
struct DropItem {
  Kind kind = Kind::Other;
  std::string pluginType;  // Preset: its plugin type
  PluginKind pluginKind = PluginKind::Generator;
};
// K-333: an Instrument item whose pluginType is this is an SF2 file or one of its patches, played
// by the Patch Player (an empty type: an .sfz / .sf2 map the Multisampler plays).
constexpr const char* kPatchPlayerItem = "gl.patchplayer";
// `targetType` = the plugin type shown by a PluginWindow target / of the
// MixerSlot's current effect / of the Rack channel row under the pointer
// (empty: the rack's free area); `targetUsesSample` = that plugin loads samples.
// J-97: on a channel row (FL drop-to-replace) audio replaces the row's sample
// (sample instruments) or turns it into a sampler with the file, an instrument
// preset replaces its instrument and a MIDI file fills its notes; routing,
// volume, pan, steps and notes stay.
DropAction dropAction(const DropItem& item, DropTarget target, const std::string& targetType = "", bool targetUsesSample = false);
const char* dropActionLabel(DropAction a);  // "New sampler channel", …

// ---------------------------------------------------------------- the indexer
// Background content index. Roots are walked on a worker thread; audio files
// are decoded once for length / rate / peaks (tempo from the name or the loop
// length, key from the name). Results are cached by path + size + mtime in
// the index file; user tags live there too. Refresh re-walks the roots and
// only analyses new or changed files. All members are thread-safe.
class Index {
 public:
  Index() = default;
  ~Index();
  Index(const Index&) = delete;
  Index& operator=(const Index&) = delete;

  // Cache file (loaded at once, saved after each pass and on tag changes).
  void setCacheFile(const std::string& file);
  // Roots to walk (recursively; hidden entries skipped). `analyse` = decode audio.
  void setRoots(const std::vector<std::pair<std::string, bool>>& roots);
  void start();           // starts / restarts a pass on the worker thread
  void stop();            // cancels and joins the worker
  // K-W: also stop when this module's static destructors run (the process exits or a host
  // unloads the plugin), ahead of every static that exists by now. A Gridline plugin has no
  // main() to stop the worker from, and the host may never close the instance. One index per
  // module; call it before start().
  void stopAtExit();
  void waitIdle();        // blocks until the current pass ends (tests)
  // GitHub #66: how gently a pass runs. The worker always runs as a background thread; with a pace
  // it also rests between pieces of work: after each analysed file (at most `filesPerSec` a second)
  // and after every 64 walked entries (at most `walkPerSec`), and at least long enough that it uses
  // no more than `share` of one core. The default (no pace) runs flat out (tests); the app sets one.
  struct Pace {
    double filesPerSec = 0, walkPerSec = 0, share = 1;
  };
  void setPace(const Pace& p);
  // GitHub #66: the worker waits (between files) until `seconds` from now: the app holds it while
  // the song plays or the user drags something, each frame, so a hold left unrenewed ends by itself.
  void holdFor(double seconds);
  // K-478 B5/B6: whether and where a pass also listens to the sounds it lists (tempo, key, kind, likeness). Listing the
  // files never waits for it. `mayUsePower` is asked on the worker, every few seconds at most: false (the computer runs
  // on its battery) ends the pass's listening; the next pass goes on where it was. Taken over by the next start().
  struct Listening {
    bool on = true;
    HiddenFolders quiet;  // the sounds in these folders are only listed
    std::function<bool()> mayUsePower;
  };
  void setListening(const Listening& l);
  // Forgets what was heard and found (tags and stars stay) and starts a pass.
  void rebuild();
  bool lowPriority() const { return lowPriority_.load(); }  // the last pass's thread ran as a background job
  uint64_t rests() const { return rests_.load(); }          // pauses the pace and holds made (tests)
  bool busy() const { return busy_.load(); }
  size_t done() const { return done_.load(); }
  size_t pending() const { return pending_.load(); }
  uint64_t generation() const { return gen_.load(); }  // bumps when entries change

  // K-478 L5: what the library knows so far (MCP library_status, the browser's status line).
  static constexpr size_t kMaxFiles = 80000;  // a pass walks at most this many files
  struct Status {
    size_t files = 0, audio = 0;
    size_t analysed = 0;  // audio files with today's facts (or that will not decode)
    size_t waiting = 0;   // audio files still to analyse
    size_t quiet = 0;     // audio files in folders that are only listed, never listened to (Listening)
    bool off = false;        // listening is off
    bool onBattery = false;  // the last pass stopped listening because the computer runs on its battery
    bool busy = false;    // a pass is running
    bool held = false;    // the app holds it (the song plays or something is dragged)
    bool capReached = false;  // the last pass stopped at kMaxFiles
  };
  Status status() const;
  bool lookup(const std::string& path, FileMeta& out) const;
  // Entries matching the query, sorted by name, at most `limit`. K-478: like: sorts nearest first;
  // fits: keeps the entries whose fit against the song context scores at least q.fitsMin, best first.
  std::vector<FileMeta> search(const Query& q, size_t limit = 400) const;
  // K-478 L3: the song where the playhead is, for fits: (fit::contextAt; the app sets it when the key,
  // chord, tempo or section changes). Until set, everything fits.
  void setSongContext(const fit::SongContext& c);
  fit::SongContext songContext() const;
  size_t size() const;
  // Adds / replaces one entry (also used for files outside the roots, e.g. on preview).
  void put(const FileMeta& m);
  // Analyses one file now on the calling thread (and stores it). False if not audio.
  bool analyseNow(const std::string& path, FileMeta* out = nullptr);
  // K-478 B2: the same on a thread of the index's own (a long file takes many seconds); returns at once. It waits for
  // no pass, no pause and no power: the user asked for this one sound. A newer request takes the place of one waiting.
  void analyseSoon(const std::string& path);
  bool analysing(const std::string& path) const;  // asked for with analyseSoon and not there yet

  // User tags (lower case, unique). Saved immediately.
  void setTags(const std::string& path, std::vector<std::string> tags);
  std::vector<std::string> tagsOf(const std::string& path) const;
  std::vector<std::string> allTags() const;  // user tags in use, sorted
  // K-112c: the tag index behind the browser's filter rows: every tag a file carries (the user's,
  // the file's own, the automatic ones from its name and folders) with how many files carry it,
  // the most used first (then by name), at most `limit`. "starred" is left out (a place of its own).
  std::vector<std::pair<std::string, int>> tagCounts(size_t limit = 24) const;
  // K-478 L3: how many files are of each type (the finer kind, else the K-218 sound), most first: the
  // Type chip's list.
  std::vector<std::pair<std::string, int>> typeCounts() const;
  // K-18: a file or folder was renamed / moved: its entries (and every entry inside the
  // folder) and their tags follow it; `to` empty forgets them (moved to the trash). Saved.
  void movePath(const std::string& from, const std::string& to);

  bool save() const;
  bool load();

  // Fills metadata of one file (stat + optional decode). Exposed for tests.
  static FileMeta describe(const std::string& path, bool analyse);
  // K-478: the facts of a decoded file into `m` (its tempo, key and name stay as they are; the name
  // decides the type when the audio is unsure). Sets factsVersion. Exposed for tests.
  static void applyFacts(FileMeta& m, const std::vector<float>& left, const std::vector<float>& right, double rate);

  // K-478: a read-only copy of every audio entry for readers that must not take the index's lock
  // (the "more like this" ranking on the UI thread). Rebuilt when the entries changed and the last copy
  // is at least `maxAgeSec` old (or the index is idle); cheap to hold.
  struct SnapshotEntry {
    std::string path;
    std::string type;
    float typeConf = 0;
    sound::Shot shot = sound::Shot::Unknown;
    int root = -1;
    uint16_t pcMask = 0;
    float tone = -1;
    double seconds = 0, bpm = 0;
    bool hasLike = false;
    sound::LikeVector like{};
  };
  struct LibrarySnapshot {
    uint64_t generation = 0;
    std::vector<SnapshotEntry> files;  // sorted by path
    // Flat copies for ranking (prepare() builds them from `files`): the vectors, a number per type, the
    // one-shot / loop, whether a vector is there.
    std::vector<sound::LikeVector> likes;
    std::vector<uint16_t> typeIds;
    std::vector<uint8_t> shots, hasLike;
    void prepare();
  };
  std::shared_ptr<const LibrarySnapshot> snapshot(double maxAgeSec = 1.0) const;
  // Where the likeness vectors live: next to the cache file. "" without a cache file.
  std::string likenessFile() const;
  size_t factsPending() const { return factsPending_.load(); }  // stage B's queue (tests, status)

 private:
  void run(std::vector<std::pair<std::string, bool>> roots);
  // Between pieces of work: rests as the pace asks for work that started at `t0` (and `minGap`
  // seconds a piece), then waits out a hold. False once the pass is cancelled.
  bool rest(std::chrono::steady_clock::time_point t0, double minGap);
  bool sleepFor(double seconds);  // false when cancelled meanwhile
  // The file like: names (mu_ held): a path, or a sound's file name with or without its ending (the first of that name
  // that has been listened to).
  std::string likeTarget(const std::string& like) const;
  void endAsker();  // drops what waits and joins the thread of analyseSoon
  mutable std::mutex mu_;
  std::mutex sleepMu_;
  std::condition_variable wake_;
  Pace pace_;     // (mu_)
  Pace runPace_;  // the running pass's (copied at start)
  Listening listen_, runListen_;  // K-478 B5/B6: as the two above
  std::atomic<bool> onBattery_{false};
  std::atomic<int64_t> holdUntil_{0};  // steady clock, ns
  std::atomic<bool> capReached_{false};  // K-478 L5
  std::atomic<bool> lowPriority_{false};
  std::atomic<uint64_t> rests_{0};
  std::map<std::string, FileMeta> entries_;
  fit::SongContext song_;  // K-478 L3 (under mu_)
  std::map<std::string, std::vector<std::string>> tags_;
  std::vector<std::pair<std::string, bool>> roots_;
  std::string cacheFile_;
  std::thread worker_;
  // analyseSoon: the path being analysed, the one after it, whether the thread runs (askMu_)
  mutable std::mutex askMu_;
  std::string askNow_, askNext_;
  bool asking_ = false;
  std::thread asker_;
  std::atomic<bool> cancel_{false}, busy_{false};
  std::atomic<size_t> done_{0}, pending_{0};
  std::atomic<uint64_t> gen_{0};
  std::atomic<size_t> factsPending_{0};
  mutable std::mutex snapMu_;
  mutable std::shared_ptr<const LibrarySnapshot> snap_;
  mutable std::chrono::steady_clock::time_point snapAt_{};
  std::string likenessBytes() const;              // browser-likeness.bin's contents (mu_ held)
  void applyLikeness(const std::string& data);    // (mu_ held; a damaged file is ignored)
};

// ------------------------------------------------------------ more like this (K-478)
// The pack a file belongs to: the folder above its own ("Pack/Kicks/a.wav" -> "Pack"); a file directly in
// a folder whose parent is a root counts its own folder's parent all the same.
std::string packOf(const std::string& path);
struct LikeOptions {
  bool anyType = false;   // off: sounds of the file's own type first (others after them)
  bool samePack = false;  // only sounds from the file's pack
  size_t limit = 50;
};
// Ranks the snapshot's sounds by likeness to `path` (sound::likeDistance on the vectors; a different
// type, then a different one-shot / loop, counts against a sound). Returns indices into snap.files,
// nearest first, never `path` itself; empty when `path` has no likeness vector. Lock-free on the
// snapshot: the UI thread may call it.
std::vector<size_t> similar(const Index::LibrarySnapshot& snap, const std::string& path, const LikeOptions& opt = {});
// K-478 L3: what "Fits this song" reads from an entry (core/LibraryFit.h): its pitch classes (K-478's,
// else a pitched one-shot's root, else K-218's key as a scale; none for drums), loop and tempo, and
// whether its key and tempo were only heard in the audio.
fit::Sound fitSound(const FileMeta& m);

}  // namespace gl::browse
