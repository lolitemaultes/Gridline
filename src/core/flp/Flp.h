// Gridline — FL Studio project (.flp) import: shared reader and import context.
//
// The importer is written from the documented container layout
// (format notes) and public format notes; no Image-Line
// code is used. Each area lives in its own file and fills the Gridline song:
//   FlpProject.cpp      project info, tempo, time signature, master pitch
//   FlpMixer.cpp        inserts, names, colours, levels, routing, slot mix
//   FlpChannels.cpp     channel rack: names, colours, routing, sampler settings
//   FlpPatterns.cpp     patterns, notes (+ per-note properties)
//   FlpArrangement.cpp  playlist clips, tracks, markers, audio / automation clips
//   FlpPlugins.cpp      plugin states → Gridline instruments / effects
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "../Params.h"
#include "../Song.h"

namespace gl::flp {

// FL Studio's effect slots per mixer insert (Gridline tracks can hold up to kMaxEffectSlots: K-525).
inline constexpr int kFlSlots = 10;

struct Event {
  uint8_t id = 0;
  uint32_t offset = 0;           // byte offset in the file (diagnostics)
  const uint8_t* data = nullptr;  // payload (points into File::bytes)
  uint32_t size = 0;

  // Integer value of BYTE / WORD / DWORD events (little endian).
  uint32_t value() const;
  int32_t ivalue() const { return static_cast<int32_t>(value()); }
  // Text payload: UTF-16LE (FL 11.5+) or ASCII, trailing NUL removed. UTF-8 out.
  std::string text() const;
  // Little-endian reads inside the payload (0 when out of range).
  uint8_t u8(size_t at) const { return at < size ? data[at] : 0; }
  uint16_t u16(size_t at) const;
  uint32_t u32(size_t at) const;
  int32_t i32(size_t at) const { return static_cast<int32_t>(u32(at)); }
  float f32(size_t at) const;
  double f64(size_t at) const;
};

struct File {
  std::vector<uint8_t> bytes;
  int format = 0, channelCount = 0, ppq = 96;
  std::string version;  // "25.2.3.5164"
  std::vector<Event> events;
};

// Reads and tokenises an .flp (or .fst) file. false + err on failure.
bool readFile(const std::string& path, File& out, std::string* err);
bool readBytes(std::vector<uint8_t> bytes, File& out, std::string* err);

// The event stream split by owner. FL writes patterns, channels, the
// arrangement (playlist, tracks, markers) and the mixer as runs of events;
// later runs can add to an earlier owner (e.g. pattern names after channels).
struct Sections {
  std::vector<Event> project;                           // global events
  std::map<int, std::vector<Event>> patterns;           // FL pattern index (1-based) → events
  std::map<int, std::vector<Event>> channels;           // FL channel (rack) index → events
  std::map<int, std::vector<Event>> arrangements;       // arrangement index → events (233, 148/205, 238/239…)
  bool legacyArrangement = false;  // saved before FL 12.9: one playlist, no Arrangement.New events
  struct Slot {
    std::vector<Event> events;  // plugin events (201 name, 212 wrapper, 213 state…) — empty slot: none
  };
  struct Insert {
    std::vector<Event> events;  // insert events (204 name, 149 colour, 236 flags, 235 routing, 147 output…)
    std::array<Slot, 10> slots;
  };
  std::vector<Insert> inserts;     // 0 = master, 1… = inserts, in file order
  std::vector<Event> mixerParams;  // 225 records (volume, pan, slot mix, route levels…)
};
Sections split(const File& f);

// Finds the first event with `id` in a list (nullptr if none).
const Event* find(const std::vector<Event>& evs, uint8_t id);

// J-168: playlist record (233) size. Each record starts u32 position, u16
// 0x5000, and FL grew it only at its end: 32 bytes up to FL 20.9, 60 in FL
// 20.99 to 24.1, 80 in FL 24.2 to 25.2, 88 in FL 2026 (26.1: 8 new bytes after
// FL 25's 80). The known sizes are tried first, then the smallest other size
// (a multiple of 4, at least 32) every record agrees on: a newer layout, read
// through its known leading fields. 0: no records, or no consistent layout.
inline constexpr uint32_t kPlaylistStrides[] = {88, 80, 60, 32};
uint32_t playlistStride(const Event& e);
bool playlistStrideKnown(uint32_t k);
// A playlist record stores its track counted up from the last track: track = base - stored.
// The playlist had 99 tracks up to FL 10, 199 from FL 11 to 12.8 and 500 from 12.9 on, so the
// base is 98, 198 or 499. Chosen from the saved version ("10.0.0", "12.3.0.71"; empty when the file
// has none), then raised when a stored value would not fit under it. Without a version the
// largest stored value picks the smallest playlist that holds every clip.
int playlistTrackBase(const std::string& version, int maxStored);

struct Report {
  std::vector<std::string> warnings;    // things that could not be imported exactly
  std::map<std::string, int> counts;    // "channels", "notes", "pattern clips", …
  std::map<std::string, int> unmapped;  // plugin internal name → instances without a Gridline equivalent
  // J-94: "FL plugin → Gridline plugin" (catalogue display names) → instances.
  std::map<std::string, int> mapped;
  void warn(const std::string& w) { warnings.push_back(w); }
};

// Result of decoding one FL plugin instance (a channel's generator or a mixer
// slot's effect) into a Gridline plugin.
struct PluginMapping {
  std::string flName;      // FL internal name, e.g. "Fruity Reeverb 2"
  std::string glType;      // Gridline type, e.g. "gl.reverb"; empty = no equivalent
  PluginState state;       // decoded parameters (+ data such as sample paths)
  bool exact = false;      // true when every used setting maps 1:1
  // FL parameter index (as used by automation clips / remote control) →
  // Gridline parameter index (-1 = not mapped), and FL normalized value
  // (0..1) → Gridline parameter value. Both optional.
  std::function<int(int flParam)> param;
  std::function<double(int flParam, double flNorm)> value;
  // Optional: a recorded control value (pattern events store the plugin's
  // own integer value, not 0..1) → FL normalized value 0..1, NaN if unknown.
  std::function<double(int flParam, int32_t raw)> rawNorm;
};

// A control's stored integer range (controls.md Min..Max, tag = FL parameter).
struct RawRange {
  int fl = 0;
  double lo = 0, hi = 1;
};
// Sets m.rawNorm: linear position of a raw value in its control's range
// (clamped to 0..1; NaN for parameters without a range).
void setRawRanges(PluginMapping& m, std::vector<RawRange> ranges);

// Decoder for one FL plugin: gets the plugin's events (201 name, 212 wrapper,
// 213 state, …) and fills the mapping. Return false to leave it unmapped.
using PluginDecoder = std::function<bool(struct Context&, const std::vector<Event>& events, PluginMapping& out)>;
// FL internal name → decoder. Filled by registerEffectDecoders() (FlpEffects.cpp)
// and registerGeneratorDecoders() (FlpGenerators.cpp).
std::map<std::string, PluginDecoder>& decoders();
// Decoder for an FL plugin name; falls back to a case-insensitive match (FL
// presets spell some names differently, e.g. "Fruity delay 2"). nullptr if none.
const PluginDecoder* findDecoder(const std::string& flName);
void registerEffectDecoders(std::map<std::string, PluginDecoder>& d);
void registerGeneratorDecoders(std::map<std::string, PluginDecoder>& d);
// Second wave (corpus-wide coverage): FlpEffects2.cpp / FlpGenerators2.cpp.
void registerEffectDecoders2(std::map<std::string, PluginDecoder>& d);
void registerGeneratorDecoders2(std::map<std::string, PluginDecoder>& d);
// Third wave (presets coverage: note effects, leftovers): FlpDecoders3.cpp.
void registerDecoders3(std::map<std::string, PluginDecoder>& d);
// Fourth wave (J-18 coverage sweep: the remaining stock plugins): FlpDec4.cpp.
void registerDecoders4(std::map<std::string, PluginDecoder>& d);
// Helpers for decoders: the raw state payload (event 213) and the wrapper (212).
const Event* pluginState(const std::vector<Event>& events);

// Shared state while importing one file.
struct Context {
  const File& file;
  Sections sec;
  Song& song;
  Report& report;
  std::string factoryData;  // folder that %FLStudioFactoryData% expands to
  std::string projectDir;   // folder of the .flp (relative sample paths)
  std::map<int, ObjectId> channelIds;  // FL channel index → Gridline channel
  std::map<int, ObjectId> patternIds;  // FL pattern index → Gridline pattern
  std::map<int, ObjectId> insertIds;   // FL insert index (0 = master) → Gridline mixer track
  std::map<int, int> channelTypes;     // FL channel index → FL channel type (0 sampler, 2 native, 3 layer, 4 audio clip, 5 automation)
  std::map<int, PluginMapping> channelPlugins;                  // FL channel index → decoded generator
  std::map<std::pair<int, int>, PluginMapping> slotPlugins;     // (FL insert, slot) → decoded effect
  // J-206: slot plugins moved to a channel (Fruity Scratcher → Turntable): (FL insert, slot) → that
  // channel; their automation targets the channel's plugin (the mapping stays in slotPlugins).
  std::map<std::pair<int, int>, ObjectId> slotChannels;
  std::map<int, ObjectId> automationIds;      // FL automation channel → AutomationClip
  std::map<int, uint32_t> automationTargets;  // FL automation channel → its first linked target (227)
  // FL origin capture (J-34, FlpOrigin.cpp): the playlist record each clip
  // came from, and each arrangement's Gridline index (FL arrangement → index).
  std::map<ObjectId, std::string> clipRecords;
  std::map<int, int> arrangementIndex;
  // J-45: the FL insert whose effect slot is being decoded (-1: a channel or a preset).
  int insert = -1;
  // J-51: the caller reads only the parameters (the FLP export's solver):
  // decoders may skip building PluginState::data (the parameters must not
  // depend on it).
  bool paramsOnly = false;
  // K-132: the FL export's solver: a parameter of a hosted plugin that is not installed here (no
  // description) still resolves, by its index and on its own 0..1 scale (a missing plugin opened
  // as a stand-in is written back as itself, its automation on its own parameters).
  bool missingHostedByIndex = false;
  Context(const File& f, Song& s, Report& r) : file(f), song(s), report(r) {}
  // FL tick → Gridline tick (the song keeps the FL PPQ, so this is identity
  // unless the PPQ had to change).
  Tick tick(int64_t flTicks) const { return static_cast<Tick>(flTicks); }
  // Expands %FLStudioFactoryData% and relative paths; normalises separators.
  std::string resolvePath(const std::string& flPath) const;
};

// J-45 FL route numbering (see flRouteOutputs in Song.h): true when an FL
// route index n on the insert being decoded (Context::insert) names the same
// track in the imported song as in FL's own route lists (event 235). Always
// true outside a project (presets resolve against the track they load on).
bool flRouteOutputKept(const Context& c, int n);
bool flRouteInputKept(const Context& c, int n);

// J-45: FL's control-panel plugin state (the "Dashboard"): header, the value
// list (N u32, value 0 = the panel's), the controller links (81-byte records:
// 48-byte name, 16-byte short name, target, type 0 MIDI CC / 4 internal, lo,
// hi, pad), then the panel block (artwork, size, grid, label font, control
// records: kind, artwork name, name, caption, x y w h, kind bytes).
struct DashLink {
  std::string name;
  uint32_t target = 0, type = 4, lo = 0, hi = 65536;
  size_t valueAt = 0;  // byte offset of the link's value in the state (0 = none)
};
struct DashPanel {
  bool ok = false;
  std::vector<DashLink> links;
  std::vector<int> kinds;  // controller-capable panel controls in order (kinds 0 digits, 1 slider, 2 wheel, 4 switch, 7 selector)
};
DashPanel parseDashboard(const uint8_t* p, size_t n);

// J-45: FL's step arpeggiator state ("VFX Sequencer"): u32 version 2, chunk
// {u32 1, u64 len}: u32 1, "bbnk" {tag, u32 len} with "fixp" (engine bytes,
// [8] = current program), "fpgp" (global program bytes), and 128 "prog"
// chunks ("prgp" program bytes: [1] steps, [2] gate %, [3] sync, [12]
// octave transpose; "pgnm" name; "stp0".."stp5" 64-step lanes: scale step,
// octave bits, step type, key bits, velocity, gate exponent).
struct SeqBank {
  bool ok = false;
  size_t fixp = 0, fpgp = 0;  // payload offsets
  size_t prgp = 0, lanes[6] = {};  // the current program's
  int program = 0;
};
SeqBank parseSeqBank(const uint8_t* p, size_t n);
// A complete state from controls (kind 1 slider, 2 wheel, 4 switch; name) and
// values 0..1, with the panel's default artwork laid out in rows.
std::vector<uint8_t> buildDashboard(const std::vector<std::pair<int, std::string>>& controls, const std::vector<double>& values);

// Area importers (called in this order by importFlp). Plugins are decoded
// before the arrangement so automation clips can target plugin parameters.
void importProject(Context& c);
void importMixer(Context& c);
void importChannels(Context& c);
void importPatterns(Context& c);
void importPlugins(Context& c);
void importArrangement(Context& c);

// A resolved FL parameter target (automation clips, pattern events): the
// Gridline parameter, the normalized range an FL value 0..1 maps to, and an
// optional conversion (FL value 0..1 → Gridline normalized value).
struct FlTarget {
  ParamId id;
  float min = 0, max = 1;
  std::function<double(double)> convert;
  std::string what;  // description for the report
  double toNormalized(double fl) const { return convert ? convert(fl) : min + fl * (max - min); }
};
inline constexpr uint32_t kFlTempoTarget = 0x40000005u;
// K-152: the main swing (global controller 1, 0..1 = 0..128). UNVERIFIED: taken from FL's public
// MIDI scripting constant (REC_MainShuffle = REC_Global + 1); none of the 164 projects FL ships
// automates swing (they only automate tempo, 0x40000005), so no real file confirms it yet.
inline constexpr uint32_t kFlSwingTarget = 0x40000001u;
// FL target id (event 227 / pattern events; see FlpArrangement.cpp) → parameter.
// Valid after importArrangement (needs the decoded plugins and audio channels).
bool resolveFlTarget(Context& c, uint32_t target, FlTarget& out);
// K-49: an automation clip's range. FL keeps it in the clip channel's levels
// (219: @0 the value at the clip's 0, @4 the value at its 1, both 0..12800 of the
// target's whole scale). The whole scale of the tempo is 10..522 BPM (a new tempo
// clip gets 1250..4250: 60..180 BPM) and of the channel pitch -8..+8 semitones (a
// new one gets 4800..8000: -2..+2); every other target's scale is what
// resolveFlTarget gives. A clip point x means lo + x * (hi - lo) on that scale.
struct FlClipRange {
  double lo = 0, hi = 1;
  double at(double x) const { return lo + x * (hi - lo); }
};
FlClipRange flClipRangeOf(uint32_t target, const Event* levels);
FlClipRange flClipDefaultRange(uint32_t target);
// resolveFlTarget with the target's whole scale, the one a clip's range is on.
bool resolveFlClipTarget(Context& c, uint32_t target, FlTarget& out);
// MIDI remote-control link (event 226, 20 bytes): u32 MIDI source
// ((port + 1) << 22 | channel << 16 | control: 0..127 CC, 253 channel
// aftertouch, 254 key aftertouch, 255 pitch bend, 256 + n note n; port 0 =
// any), i32 pickup state (runtime), u32 target (the 227 target id; a channel
// of 0xFFF / mixer base 0x3FC0 = "the focused channel / track"), u32 flags
// (4 MIDI source, 8 internal controller, 2 smoothing, bits 8..15 note mode:
// default, hold, latch, increment, stay), i32 smoothing time.
struct FlRemoteLink {
  int port = -1, channel = 0, control = 0;
  uint32_t target = 0, flags = 0;
  int noteMode = 0, smoothing = 0;
  bool midi() const { return (flags & 4) != 0; }
  bool focused() const { return (target < 0x10000000u && (target >> 16) == 0xFFF) || (target >> 22) == 0xFF; }
};
bool decodeRemoteLink(const Event& e, FlRemoteLink& out);
// The link as a Gridline ControllerLink (owner / index from `t`); false when
// the MIDI source has no Gridline equivalent.
bool remoteLinkToController(const FlRemoteLink& r, const FlTarget& t, ControllerLink& out);
// Pattern events (event 223) and notes on automation channels → pattern
// automation (FlpPatternEvents.cpp). After importArrangement.
void importPatternEvents(Context& c);
// J-43: after everything else: FL stores the crossfades it derives in the clip
// records; where Gridline derives the same length from the overlap the stored
// copy is dropped (the fade then follows the clips like in FL), elsewhere it
// stays stored so playback matches FL (FlpArrangement.cpp).
void settleImportedFades(Context& c);
// Automation channel points (event 234) → Gridline points: ticks at `ppq`
// from the first point, FL curve modes and tension sign converted
// (FlpAutomation.cpp). Reads both point layouts: 16-byte f32 records (header
// format 1, FL 4–8 presets) and 24-byte f64 records (format 2+).
bool decodeAutomationPoints(const Event& e, int ppq, std::vector<AutoPoint>& out);
// Plain text of an RTF document (project comments, event 198).
std::string rtfToText(const std::string& rtf);

// After importPlugins: channel settings that depend on the decoded instrument
// (FlpChannels.cpp; e.g. the channel volume envelope of native synths).
void finishChannels(Context& c);

// A channel's instrument page (events 218 ×5 and the filter in 219), decoded
// to times in seconds and normalized amounts. Envelope order in the file:
// pan, volume, mod X (cutoff), mod Y (resonance), pitch.
struct ChannelIns {
  enum Target { Pan = 0, Volume, ModX, ModY, Pitch };
  struct Env {
    bool enabled = false, tempoSync = false;
    double predelay = 0, attack = 0, hold = 0, decay = 0, sustain = 1, release = 0;  // seconds / 0..1
    double amount = 0;                                                             // -1..1
    double lfoDelay = 0, lfoAmount = 0, lfoRate = 1;                               // s, -1..1, Hz
    int lfoShape = 0;                                                              // 0 sine, 1 triangle, 2 pulse
  };
  Env env[5];
  int cutoff = 256, resonance = 0, filterType = 0;  // filter Mod X / Mod Y 0..256, FL filter type 0..7
  bool present = false;
};
ChannelIns decodeChannelIns(const std::vector<Event>& channelEvents);
// Seconds of an FL channel envelope time knob (100..65536), as the importer reads it.
double flEnvTime(int32_t v);
double flSamplerVolume(double channelVolume);  // K-63: the sampler volume giving FL's note level
// K-63: the build number a project written from Gridline's own song carries next to `version`: one
// under the version's build, which FL's own files never have (0 when the version has no build). FL
// writes its own number when it saves, so the mark says Gridline's levels are still what the file holds.
uint32_t flNativeExportBuild(const std::string& version);
// J-177: a channel's stretch "time" (channel parameters 215 @96, in 1/192
// beats): the beats its sample is stretched to, 0 when off or not in use.
inline constexpr double kFlFitTicksPerBeat = 192.0;
double channelFitBeats(const Event& params);
// K-85: the sample page of a sampler or audio clip channel (FX flags, precomputed
// effects, processing, start / end handles) into the sampler state.
void importSamplePage(const std::vector<Event>& evs, const Event* params, PluginState& sp);
// The time factor that stretches `regionFraction` of the sample at `path` to
// `beats` at the project tempo (2 = twice as long); 0 when the sample is not
// readable. FL resamples (pitch follows) or stretches by it like its multiplier.
double channelFitStretch(const Context& c, const std::string& path, double beats, double regionFraction);
// Maps the instrument page onto a "gl.sampler" state (filter, volume and
// cutoff envelopes, LFO).
void applyInsToSampler(const ChannelIns& ins, PluginState& sampler);

// Default location of FL Studio's factory data (samples used by demo
// projects), or "" when not found. Checked: $GRIDLINE_FL_DATA, the macOS
// application bundle, common Wine prefixes.
std::string defaultFactoryData();

}  // namespace gl::flp

namespace gl {

// Imports an FL Studio project into a new Gridline song.
bool importFlp(const std::string& path, Song& out, flp::Report& report, std::string* err,
               const std::string& factoryData = "");
// The same from the file's bytes (`projectDir`: folder relative sample paths
// resolve against). keepOrigin = false skips Song::flOrigin (the FL
// exporter's own decoding of single objects, FlpExport*.cpp).
bool importFlpBytes(std::vector<uint8_t> bytes, Song& out, flp::Report& report, std::string* err, const std::string& factoryData = "",
                    const std::string& projectDir = "", bool keepOrigin = true);

}  // namespace gl
