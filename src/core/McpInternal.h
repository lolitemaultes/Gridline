// Gridline - MCP tools: helpers shared by the tool files (McpTools.cpp, McpMore.cpp). Not an API.
#pragma once
#include <cmath>
#include <string>
#include <utility>
#include <vector>
#include "Mcp.h"
#include "Params.h"
#include "PluginInfo.h"

namespace gl::mcp::detail {

inline constexpr size_t kMaxNameLen = 256;
inline constexpr size_t kMaxChannels = 999, kMaxClips = 100000, kMaxAutomation = 10000, kMaxMarkers = 10000;

// Common argument descriptions.
inline constexpr const char* kChannelD = "Channel number in the channel rack (1 = first)";
inline constexpr const char* kPatternD = "Pattern number (1 = first)";
inline constexpr const char* kMixerD = "Mixer track: 0 = master, 1.. = inserts";
inline constexpr const char* kSlotD = "Effect slot of the mixer track (1..10)";
inline constexpr const char* kParamD =
    "Parameter: a name (\"volume\", \"pan\", \"mute\", \"pitch\" for channels; \"volume\", \"pan\", \"stereo\", \"mute\", "
    "\"eqLowGain\" ... for mixer tracks; \"slotMix\", \"slotEnabled\" for effect slots; \"tempo\", \"swing\", \"masterPitch\" for the song), "
    "a plugin parameter number (\"1\" = first, see get_parameters) or a plugin parameter's name (refused when several have it)";

// ---- schema
Json prop(const char* type, const std::string& desc);
Json intP(const std::string& desc, double lo, double hi);
Json numP(const std::string& desc, double lo = NAN, double hi = NAN);
Json strP(const std::string& desc, size_t maxLen = kMaxNameLen);
Json boolP(const std::string& desc);
Json enumP(const std::string& desc, std::vector<std::string> values);
Json intEnumP(const std::string& desc, std::vector<int> values);
Json arrP(const std::string& desc, Json items, size_t maxItems);
Json objSchema(std::vector<std::pair<std::string, Json>> props, std::vector<std::string> required = {});

// ---- arguments
bool has(const Json& a, const char* k);
long long argInt(const Json& a, const char* k, long long d = 0);
double argNum(const Json& a, const char* k, double d = 0);
std::string argStr(const Json& a, const char* k, const std::string& d = "");
bool argBool(const Json& a, const char* k, bool d = false);
ToolResult fail(const std::string& msg);
ToolResult ok(Json data, std::string summary);

// ---- conversions
Tick toTicks(const Song& s, double beats);
double toBeats(const Song& s, Tick t);
double round4(double v);
Json beatsJ(const Song& s, Tick t);
// K-489: song positions (clips on the playlist, markers, meter changes, the chord lane and keys, the transport,
// the time selection) count from the arrangement's start when the song keeps a clip grid apart
// (LiveSettings::gridOnly: the grid's storage before the arrangement is hidden in every layout); a position
// inside the grid reads as negative beats. Lengths and positions inside a clip or pattern keep beatsJ / toTicks.
Tick songOrigin(const Song& s);
Tick songTicks(const Song& s, double beats);
Json songBeatsJ(const Song& s, Tick t);
std::string hexColor(Rgb c);
bool parseColor(std::string s, Rgb& out);
std::string key(std::string s);  // case / separator-insensitive name
std::string clipName(std::string s);
const char* kindName(PluginKind k);
const char* clipKindName(ClipKind k);
std::string pluginName(const std::string& type);

// ---- lookups (numbers as the tools take them)
const Channel* channelAt(const Song& s, long long n, std::string& err);
const Pattern* patternAt(const Song& s, long long n, std::string& err);
const MixerTrack* mixerAt(const Song& s, long long n, std::string& err);
int channelNumber(const Song& s, ObjectId id);
int patternNumber(const Song& s, ObjectId id);
const PluginInfo* pluginOfKind(const std::string& type, PluginKind kind, std::string& err);
bool presetByName(const Environment& env, const std::string& type, const std::string& name, PluginState& out, std::string& err);

// ---- parameters
struct ParamTarget {
  enum Kind { Song, Channel, Mixer, Slot } kind = Song;
  ObjectId owner = kNoId;
  int slot = -1;
};
bool targetOf(const Song& s, const Json& a, ParamTarget& t, std::string& err);
const std::vector<std::pair<const char*, MixerParam>>& mixerParamNames();
std::vector<std::pair<std::string, ParamId>> paramsOf(const Song& s, const ParamTarget& t);
// A name that could mean two parameters is refused with both ways to write it; only a channel's own volume, pan, mute and pitch
// win over the instrument's, and `note` then says so (K-483).
bool resolveParam(const Song& s, const Json& a, ParamId& id, std::string& err, std::string* note = nullptr);
Json paramJson(const Song& s, const std::string& apiName, ParamId id);

// ---- read-outs
Json channelJson(const Song& s, size_t i);
Json patternJson(const Song& s, size_t i);
bool mixerUsed(const Song& s, size_t i);
Json mixerJson(const Song& s, size_t i);
Json markerJson(const Song& s, size_t i);
double songSeconds(const Song& s);
Json noteJson(const Song& s, const Note& n);

// ---- the tools of McpMore.cpp (generic object access, batches, discovery, the app's commands)
void addMoreTools(std::vector<Tool>& v);
// ---- K-483, McpSong.cpp: chord lane, notes, layout, library
void addSongTools(std::vector<Tool>& v);
// ---- K-479 P6b, McpCapture.cpp: Capture what I just played (through AppBridge::capture)
void addCaptureTools(std::vector<Tool>& v);
// ---- GSF G7 (K-530), McpGsfUi.cpp: the controls on screen by GSF path (through AppBridge::ui)
void addGsfUiTools(std::vector<Tool>& v);
// ---- K-476 M5, McpModulate.cpp: modulate / unmodulate (the modulation layer)
void addModulateTools(std::vector<Tool>& v);
// ---- K-483, McpRender.cpp: render_in_place
void addRenderTools(std::vector<Tool>& v);
// ---- K-483 / K-94, McpVideo.cpp: set_video, separate_video_audio
void addVideoTools(std::vector<Tool>& v);
void addReceiptTools(std::vector<Tool>& v);  // K-321o: McpReceipt.cpp
// At the Propose level nothing is written to the disk, a take's file included.
inline constexpr const char* kNoFilesProposed =
    "Files are not written while changes are proposed: ask the user to choose \"Allow changes\" in the AI assistant panel.";
// Nor does anything act at once, or later, that a proposal cannot hold back.
inline constexpr const char* kNotProposed = " Use the tools that change the project (they wait as proposals), or ask the user to choose \"Allow changes\" in the AI assistant panel.";
// A tool of a feature that is held back (HeldFeatures.h): in no list, and a call by its name says so.
bool heldTool(const std::string& name);
inline constexpr const char* kHeldTool = "this version of Gridline does not show a song's video yet, so assistants cannot change it either";
// A path on another computer (\\server\share or //server/share) that none of `roots` is on. Told from the text alone, and asked before
// anything looks at the path: on Windows a look alone signs in to that computer.
bool onOtherComputer(const std::string& path, const std::vector<std::string>& roots);
// An audio file an assistant may load (project folder, export folder, the browser's library folders).
bool readableAudio(const Environment& env, const std::string& requested, std::string& out, std::string& err);
// K-483: the files a patch gives the plugins of `after` (`patch`: the fields the assistant sent). A file or folder
// `before` does not use yet must lie inside the same folders; a name relative to the project's folder becomes its full path. false + err
// when one may not be used.
bool allowPluginFiles(const Environment& env, const Song& before, Song& after, const Json& patch, std::string& err);

}  // namespace gl::mcp::detail
