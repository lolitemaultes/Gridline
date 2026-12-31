// Gridline - K-476 M1: the modulation layer, one API over every kind of modulation link.
//
// Sources: the board's LFO, Chaos and Random sources (Song::lfos), the macros (a channel's or mixer
// track's layer macros, the song's performance macros), controller plugins' outputs, MIDI controller
// links (Song::links, read only here) and a plugin's own internal sources ("Local", e.g. Furrow's LFOs:
// kept in the plugin's state, so its presets carry them). Envelopes join in M2 (ModKind::Envelope).
//
// Where links live: song links are Song::modLinks / Song::links, exactly as before (old projects
// unchanged). Local links live in the plugin's state and are reached through a LocalProvider that the
// plugin's pack registers (registerLocal). The UI (GSF's mod-ring knob, the LFO board, the Links list)
// sees one shape: a ModSourceRef, a LinkId, and LinkView rows.
//
// Link ids are derived from what identifies a link (its source and its target), so they need no storage
// and are the same on every computer, after undo and after a reload. One source has at most one link to
// a target.
//
// UI thread only. The queries that run every frame (linksOn, targetsOf) use an index built once per
// change of the song's links (revision) and fill caller arrays: no allocation.
#pragma once
#include <cstdint>
#include <string>
#include "Params.h"
#include "Song.h"

namespace gl {
class Document;
}

namespace gl::mod {

// --- sources -------------------------------------------------------------------------------------------
enum class ModKind : uint8_t { None = 0, Lfo, Chaos, Random, Envelope, Macro, Controller, Midi, Local, Count };
const char* kindName(ModKind k);  // "LFO", "Chaos", "Random", "Envelope", "Macro", "Controller", "MIDI", "Local"

// What a link is driven by. owner/slot/output follow ModLink's source fields:
//   Lfo/Chaos/Random/Envelope: owner = the board source's id;
//   Macro: owner = the channel, mixer track or kSongId (performance), output = the macro (0..7);
//   Controller: owner = the channel (slot -1, its instrument) or mixer track (slot 0..), output index;
//   Midi: owner = the position in Song::links (read only: links there have no id), slot = -1;
//   Local: owner = the plugin's channel or mixer track, slot = -1 (instrument) or the mixer slot,
//          output = the plugin's own source id.
struct ModSourceRef {
  ModKind kind = ModKind::None;
  ObjectId owner = kNoId;
  int slot = -1;
  int output = 0;
  bool valid() const { return kind != ModKind::None; }
  bool operator==(const ModSourceRef& o) const { return kind == o.kind && owner == o.owner && slot == o.slot && output == o.output; }
  bool operator!=(const ModSourceRef& o) const { return !(*this == o); }
};
// The source of a song link.
ModSourceRef sourceOf(const Song& s, const ModLink& l);
// Board sources and macros by id.
ModSourceRef boardSource(const Song& s, ObjectId lfo);  // Lfo, Chaos or Random by the source's kind
ModSourceRef macroSource(ObjectId owner, int k);
ModSourceRef controllerSource(ObjectId owner, int slot, int output);
ModSourceRef localSource(ObjectId owner, int slot, int output);
// True when the source exists in the song.
bool exists(const Song& s, const ModSourceRef& src);
// "LFO 2 Drift", "Lead · Macro 3", "Mixer 3 · Peak follower · Out 1", "CC 74", "Furrow · LFO 1".
std::string sourceName(const Song& s, const ModSourceRef& src);

// The colour a source draws in: a role family and an index into it (the theme maps it, Dark or Light:
// theme::modColour in the app). Board sources keep their board colour (SongLfo::colour).
enum class ColourFamily : uint8_t { Lfo = 0, Macro, Controller, Midi, Envelope, Local, Count };
struct ColourRole {
  ColourFamily family = ColourFamily::Lfo;
  uint8_t index = 0;
  bool operator==(const ColourRole& o) const { return family == o.family && index == o.index; }
};
ColourRole colourOf(const Song& s, const ModSourceRef& src);

// --- links ---------------------------------------------------------------------------------------------
using LinkId = uint64_t;  // 0: none
LinkId linkId(const ModSourceRef& src, ParamId target);

// One link of a parameter, as a knob draws it.
//   depth: -1..1 of the parameter's normalised range. A board link around the knob: its amount (signed);
//          a link between two values (board "Between", macro, controller, MIDI): max - min.
//   lo, hi: the normalised range the link can move the parameter through at the knob's present value
//          (base): base +/- the swing for a link around the knob (by direction), min..max otherwise.
struct LinkView {
  LinkId id = 0;
  ModSourceRef src;
  ParamId target;
  float depth = 0, lo = 0, hi = 0;
  bool enabled = true, invert = false, around = false;
  uint8_t direction = kModBothWays;
  ColourRole colour;
};
inline constexpr int kMaxLinksPerParam = 40;  // 32 board sources + one other song link + local + MIDI

// A change counter of everything the index reads (song links, board sources, MIDI links, local links of
// registered providers): equal values, equal answers. Cheap: it checks a fingerprint only when the
// document's revision moved.
uint64_t revision(const Document& d);

// The links on `target` (song order: board links, then the other song link, then MIDI, then local), at
// most `max` into `out`; returns how many there are (may exceed max). No allocation after the first call
// for a revision.
int linksOn(const Document& d, ParamId target, LinkView* out, int max);
// The reverse: the parameters `src` drives.
int targetsOf(const Document& d, const ModSourceRef& src, ParamId* out, int max);
// K-476 M4: every parameter something moves (board, song, MIDI and local links), once each, in the order
// linksOn lists their first links (the board's Links list).
std::vector<ParamId> allTargets(const Document& d);
// One link by id (false: gone).
bool find(const Document& d, LinkId id, LinkView& out);
// Uncached forms on a bare song (tests, tools; they allocate).
int linksOn(const Song& s, ParamId target, LinkView* out, int max);
int targetsOf(const Song& s, const ModSourceRef& src, ParamId* out, int max);

// Can `src` drive `target`? False with a sentence in *why: not a parameter, a song-wide setting, a
// source moving its own settings, a loop, a MIDI source (made with Link to controller, not by dragging),
// a Local source on another plugin's parameter. A stepped or choice target is allowed with a warning in
// *warn ("Filter type has 4 steps: it jumps between them").
bool canLink(const Song& s, const ModSourceRef& src, ParamId target, std::string* why = nullptr, std::string* warn = nullptr);

// A link's depth in the parameter's own units at its present value: "+3.5 st", "-20 %", "+1.2 kHz"; in
// percent of the range for unitless, stepped and log-scaled parameters.
std::string depthText(const Song& s, ParamId target, float depth);

// --- edits (one undo step each; setDepth with the same non-zero mergeKey folds into one step) -------------
// A board source: around the knob by `depth`; a macro or controller: from the present value to
// present + depth. Returns the new link's id (0: refused; see canLink). An existing link of the same
// source to the target is kept and only its depth set.
LinkId add(Document& d, const ModSourceRef& src, ParamId target, float depth);
bool setDepth(Document& d, LinkId id, float depth, uint64_t mergeKey = 0);
bool remove(Document& d, LinkId id);
bool setEnabled(Document& d, LinkId id, bool on);
bool setInvert(Document& d, LinkId id, bool on);

// --- paths (help, MCP, crash logs; GSF grammar) ----------------------------------------------------------
// "param[#obj:12/param:1100]/mods/lfo[#lfo:5]"; source keys: lfo[#lfo:id] (every board kind),
// macro[#obj:id/macro:k], ctl[#obj:id/slot:s/out:o], midi[#link:n], local[#obj:id/slot:s/src:o].
std::string paramPath(ParamId target);
std::string sourceKey(const ModSourceRef& src);
std::string linkPath(const Song& s, LinkId id);
// The link a path names (0: none, or the path is not a link's).
LinkId linkFromPath(const Document& d, const std::string& path);
// Commands on a link: "<link path>/remove", "/invert", "/enable", "/disable", "/depth" (arg: -1..1).
// The command names a link's menu shows (GSF builds it from these; MCP runs them).
inline constexpr const char* kCommands[] = {"remove", "invert", "enable", "disable", "depth"};
bool runCommand(Document& d, const std::string& path, double arg = 0, std::string* err = nullptr);

// --- a plugin's own sources (Local) ----------------------------------------------------------------------
struct LocalSourceInfo {
  int id = 0;           // the plugin's own source id (ModSourceRef::output)
  std::string name;     // "LFO 1"
  int colour = 0;       // index into ColourFamily::Local
};
struct LocalLinkInfo {
  int source = 0;       // LocalSourceInfo::id
  int param = 0;        // the plugin's parameter index
  float depth = 0;      // -1..1 of the parameter's range
  bool enabled = true, invert = false;
};
// Implemented by a pack for its plugin type; reads and edits links in the plugin's own state.
class LocalProvider {
 public:
  virtual ~LocalProvider() = default;
  virtual int sources(const PluginState& st, LocalSourceInfo* out, int max) const = 0;
  virtual int links(const PluginState& st, LocalLinkInfo* out, int max) const = 0;
  // Edits change `st` (the layer wraps them in one undo step of the channel or mixer track).
  virtual bool setLink(PluginState& st, const LocalLinkInfo& link) = 0;  // add, or replace the same source/param
  virtual bool removeLink(PluginState& st, int source, int param) = 0;
};
// Registers the provider for a plugin type (nullptr removes it). The provider must outlive its use.
void registerLocal(const std::string& pluginType, LocalProvider* p);
LocalProvider* localProvider(const std::string& pluginType);

}  // namespace gl::mod
