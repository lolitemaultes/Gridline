// Gridline - K-405 Braid: the Device chain's graph view (option B, "Board").
//
// Braid is a view, not a new format. A channel's Device chain is its instrument (Channel::plugin)
// followed by its mixer track's effect slots (MixerTrack::slots). Braid draws that same data as one
// board of cards and cables:
//   - a straight run of effects stays ordinary mixer slots (Row view writes the same);
//   - each branched part of the mixer track (parallel paths, bands, a modulator, a feedback cable)
//     is one Junction FX (gl.patcherfx) in one slot: an "island" holding its devices and cables;
//   - layered instruments, or effects before the seam (this channel only), make the channel's
//     instrument one Junction (gl.patcher).
// The only data Braid adds is a small board record per channel and per mixer track (Channel::braid,
// MixerTrack::braid): the Front panel knobs, snapshots of their values and card positions.
//
// Every structural edit goes through one routine: the parts of the zone it touches are read into
// one working graph, the edit is made on that graph, and the graph is written back as parts again:
// a straight run becomes plain slots, a branched region one island. So "a straight graph is a plain
// row" holds by construction, and a wrap followed by an unwrap gives the slots back as they were.
// Each edit is one undo step (Document groups) and reaches collaborators as ordinary slot and
// plugin-state edits.
#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "../../core/Document.h"
#include "junction.h"

namespace gl::braid {

namespace md = packs::modulation;

inline constexpr int kFrontShown = 6;   // Front panel knobs shown at once (user pick 2026-11-30)
inline constexpr int kFrontMax = 16;    // Front panel knobs in all

// ------------------------------------------------------------------ board record
// One Front panel knob: a parameter of a device in the chain. `dev` is the device's place: "ch" the
// channel's instrument (or its Junction's host), "s<k>" mixer slot k (a plain effect or an island's
// host). Knobs on devices inside a Junction point at the host parameter jExpose made for them, so
// every Front panel knob is an ordinary, automatable parameter.
struct FrontKnob {
  std::string dev;
  std::string type;  // the plugin at that place when the knob was added (found again after moves)
  int param = 0;
  std::string name;
  bool operator==(const FrontKnob& o) const { return dev == o.dev && type == o.type && param == o.param && name == o.name; }
};
// A named set of Front panel values (one per knob of the record it belongs to).
struct Snapshot {
  std::string name;
  std::vector<float> values;
  bool operator==(const Snapshot& o) const { return name == o.name && values == o.values; }
};
struct Record {
  std::vector<FrontKnob> front;
  std::vector<Snapshot> snaps;
  std::map<std::string, std::pair<int, int>> pos;  // card key -> board cell (column, row) placed by hand
  bool empty() const { return front.empty() && snaps.empty() && pos.empty(); }
  bool operator==(const Record& o) const { return front == o.front && snaps == o.snaps && pos == o.pos; }
};
bool parseRecord(const std::string& text, Record& out);  // empty text: an empty record (true)
std::string serializeRecord(const Record& r);              // an empty record: ""
// K-631: a track's record once its effects changed places (`moved`: old slot -> new slot): the Front panel
// knobs and the cards placed by hand go with their devices.
std::string recordAfterMove(const MixerTrack& before, const std::function<int(int)>& moved);
// K-641: the records of two tracks for an effect about to go from one to the other (called before the slots
// change; `shift`: the effects from `toSlot` on make room). Its Front panel knobs go with it, with their
// snapshot values; its card stands in the row again. A copy takes nothing with it.
void recordsAcrossTracks(MixerTrack& from, int fromSlot, MixerTrack& to, int toSlot, bool shift, bool copy);
// K-641: `after` is `before` with other effects in some slots: what the record holds for an effect that is gone
// or gave way to another kind (knobs with their snapshot values, placed cards) goes from `after`'s record.
void dropReplaced(const MixerTrack& before, MixerTrack& after);

// ------------------------------------------------------------------ the board
enum class DevKind : uint8_t { Notes, Out, Instrument, Effect, NoteFx, Modulator };
struct Dev {
  std::string key;  // "notes", "out", "ch", "ch/<node>", "s<k>", "s<k>/<node>"
  DevKind kind = DevKind::Effect;
  bool track = false;   // in the mixer track zone (shared with the track's other channels)
  int slot = -1;        // track zone: the mixer slot (the island's slot for its devices)
  uint32_t node = 0;    // a device inside the channel's or the slot's Junction (0: the plugin itself)
  std::string type, name;
  md::JMode mode = md::JMode::On;
  float mix = 1;
  int col = 0, row = 0;     // board cell
  bool placed = false;      // the cell was placed by hand (board record)
  bool island() const { return node != 0; }
};
struct Cable {
  int from = -1, to = -1;        // device indices
  int fromPort = 0, toPort = 0;  // audio: output / input port (input 1: sidechain); param: output, parameter
  md::JKind kind = md::JKind::Audio;
  bool feedback = false;
  float gain = 1, lo = 0, hi = 1;
  int graph = -2;  // where the cable is stored: -2 between parts (implicit), -1 the channel's Junction, k slot k's island
  int link = -1;   // its index in that graph's links
};
struct Board {
  ObjectId channel = kNoId, track = kNoId;
  std::vector<Dev> devs;
  std::vector<Cable> cables;
  std::vector<ObjectId> alsoFedBy;   // other channels feeding the track (the track is shared)
  std::vector<std::string> sidechainFrom;  // names of tracks feeding the track's sidechain
  int seamCol = 1;                   // first board column of the mixer track zone
  int cols = 1, rows = 1;
  int find(const std::string& key) const;
  int islands = 0, plain = 0;        // track zone parts: islands and plain slots ("In Row view")
};
// The board of a channel and its mixer track (either may be kNoId: a bus or the master shows only
// its track zone). Cards are laid out by signal order, then the record's hand placements apply.
Board derive(const Song& s, ObjectId channel, ObjectId track);
// Tidy: forget the hand placements (the board lays out by signal order again).
void layout(Board& b, const Record* channelRec, const Record* trackRec);

// Records of a chain (empty records when the field is empty or unreadable).
Record channelRecord(const Song& s, ObjectId channel);
Record trackRecord(const Song& s, ObjectId track);

// ------------------------------------------------------------------ edits
// All edits run on the Document as one undo step and return false (with `why`) when refused.
// Device keys are Board keys (Dev::key).
struct Result {
  bool ok = false;
  std::string why;
  std::string key;  // the device the edit made or moved (its new key), when there is one
};

// Adds a device (`type`). `after`: insert after that device (its zone), "" = at the end of the
// track zone (an instrument goes in as a layer). On a cable (`cable` >= 0): inserted on that cable.
Result addDevice(Document& d, const Board& b, const std::string& type, const std::string& after, int cable = -1);
Result removeDevice(Document& d, const Board& b, const std::string& key);
// K-491: what removing `key` leaves in the song that the user made elsewhere and the removal does not
// take with it: automation clips, pattern automation and MIDI controller links on the device's
// parameters (its internal controller links and Smart Controls go with it). Empty: nothing; else the
// message to ask with (English, translated by the caller).
std::string removeLeaves(const Song& s, const Board& b, const std::string& key);
Result setMode(Document& d, const Board& b, const std::string& key, md::JMode mode);
Result setMix(Document& d, const Board& b, const std::string& key, float mix, uint64_t mergeKey = 0);
// Wires an output to an input. Audio: ports as Cable. Param: `toPort` is the target's parameter.
// A cable that would cross the seam (channel <-> shared track) is refused; a modulator in the channel
// zone driving a track device is refused with Result::why = kWhyMoveModulator (offer moveToTrack).
Result connect(Document& d, const Board& b, const std::string& from, int fromPort, const std::string& to, int toPort, md::JKind kind,
               float lo = 0, float hi = 1);
Result disconnect(Document& d, const Board& b, int cable);
enum class Split { Copy, Bands2, Bands3, Layers };
// Copy: a parallel path with a dry lane. Bands: a Band Splitter before the device, the device on
// the middle (3) or upper (2) band. Layers: `type` (an instrument) layered with the channel's.
Result split(Document& d, const Board& b, const std::string& key, Split how, const std::string& type = "");
// A modulator in the channel zone moves into the track zone, then drives `to`'s parameter.
Result moveModulatorToTrack(Document& d, const Board& b, const std::string& modulator, const std::string& to, int toParam,
                            float lo = 0, float hi = 1);
// Card positions (board record; skips nothing else). `key` "" with tidy: every hand placement goes.
bool placeCard(Document& d, const Board& b, const std::string& key, int col, int row, uint64_t mergeKey = 0);
bool tidy(Document& d, const Board& b);
// K-509: a card dropped at board cell (col, row). Inside its own zone it is a hand placement
// (placeCard). Dropped across the seam (channel <-> mixer track) the device MOVES to that zone, at
// the place the column says, keeping its state and Front panel knobs, as one undo step; where it
// can't move the edit is refused with `why` and nothing changes (the card snaps back). K-631: so is a
// drop on a place another card of its zone has.
Result dropCard(Document& d, const Board& b, const std::string& key, int col, int row, uint64_t mergeKey = 0);
// Whether a drop at `col` lands in the other zone than the card's own.
bool crossesSeam(const Board& b, const std::string& key, int col);
// Whether another card has the place `key` would get inside its own zone (false across the seam).
bool placeTaken(const Board& b, const std::string& key, int col, int row);
// Why `key` can't cross the seam into the other zone ("" when it can).
std::string seamRefusal(const Song& s, const Board& b, const std::string& key);

// Front panel. Adding a knob on a device inside a Junction exposes it (jExpose) with the host
// parameter set to the knob's value, so the sound does not move.
Result addFrontKnob(Document& d, const Board& b, const std::string& key, int param, const std::string& name = "");
Result removeFrontKnob(Document& d, const Board& b, int index);  // index into frontKnobs()
struct ShownKnob {
  ParamId pid;
  std::string name;
  bool track = false;  // in the track record
  int index = 0;       // in its record's list
};
std::vector<ShownKnob> frontKnobs(const Song& s, ObjectId channel, ObjectId track);
Result storeSnapshot(Document& d, ObjectId channel, ObjectId track, const std::string& name);
Result recallSnapshot(Document& d, ObjectId channel, ObjectId track, int index);
// Snapshot names (channel record first; one entry per name).
std::vector<std::string> snapshotNames(const Song& s, ObjectId channel, ObjectId track);

// Wrap / unwrap a range of the track's slots (also the board's own edits use them).
Result wrapSlots(Document& d, ObjectId track, int from, int to);
Result unwrapIsland(Document& d, ObjectId track, int slot);
// A Junction graph that is a straight chain host -> n1 -> ... -> host out (fx host), in order.
bool straightChain(const md::JGraph& g, std::vector<uint32_t>* order = nullptr);

// Whether a slot's parameters are automated or linked (an edit that would move them is refused).
bool slotAutomated(const Song& s, ObjectId track, int slot);
bool channelAutomated(const Song& s, ObjectId channel);
// Channels routed to `track` (its users).
std::vector<ObjectId> trackUsers(const Song& s, ObjectId track);

inline constexpr const char* kWhyMoveModulator = "move-modulator";
inline constexpr const char* kWhyPlaceTaken = "That place is taken.";

// ------------------------------------------------------------------ Braid presets (.glbraid)
// The whole chain: the channel part (instrument and its record) and the track part (slots and
// record). Saved under "<config>/presets/braids/".
struct Preset {
  PluginState instrument;
  std::vector<EffectSlot> slots;
  std::string channelRecord, trackRecord;
};
Preset capture(const Song& s, ObjectId channel, ObjectId track);
std::string presetToText(const Preset& p);
bool presetFromText(const std::string& text, Preset& out);
// Applies a preset to the chain (one undo step). The caller asks first on a shared track.
Result applyPreset(Document& d, ObjectId channel, ObjectId track, const Preset& p);
// Gives the channel a mixer track of its own (a new track after the shared one, with a copy of its
// effects), routes it there and returns the new track's id (kNoId when refused). One undo step.
ObjectId ownTrack(Document& d, ObjectId channel);

}  // namespace gl::braid
