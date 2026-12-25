// Gridline — plugin packs. Each pack lives in src/packs/<pack>/ and adds
// plugins without touching the built-in catalogue, engine or editors:
//   <pack>_info.cpp  catalogue entries          (core)
//   <pack>_dsp.cpp   generator / effect runtime (engine)
//   <pack>_ui.cpp    custom editors             (app)
// The registry calls every pack in turn; a pack returns nullptr / false for
// types it does not own.
#pragma once
#include <memory>
#include <string>
#include <vector>
#include "../core/Json.h"
#include "../core/PluginStandIn.h"
#include "../core/PluginInfo.h"
#include "../engine/Effects.h"
#include "../engine/Generators.h"

namespace gl::packs::plasma {
struct DataPreset;  // plasma/plasma.h
}  // namespace gl::packs::plasma

namespace gl::packs {

// Appends every pack's catalogue entries.
void appendInfos(std::vector<PluginInfo>& v);
// Runtime instance for a pack type; nullptr for unknown types.
std::unique_ptr<Generator> createGenerator(const std::string& type);
std::unique_ptr<Effect> createEffect(const std::string& type);
// Prepares data a pack plugin needs besides its parameters (samples, impulse
// responses, zone maps…) on the UI thread when a program is built. Returns
// true when a pack owns the type (aux is then left as the pack filled it).
bool prepareAux(const PluginState& state, ChannelAux& aux);
// K-484: the same for the built-in instruments (engine/Slicing.h prepareBuiltinAux); false in a file without them.
bool prepareBuiltin(const PluginState& state, ChannelAux& aux);
// K-484: the data a plugin loads for a preset when it makes it itself (Plasma: the whole sound, keeping what the
// current one owns). False: the preset's own data is used as it is.
bool presetData(const std::string& type, const std::string& preset, const std::string& current, std::string& out);

// K-484: the factory presets a plugin keeps apart from its catalogue entry (Plasma's, which carry data); nullptr: none.
const std::vector<plasma::DataPreset>* dataPresets(const std::string& type);

// K-484: the registry groups (RegistryGroups.h). appendCatalog: the catalogue of this link unit
// (the built-in plugins when it holds them, then every pack's; core/PluginInfo.cpp pluginCatalog).
void appendCatalog(std::vector<PluginInfo>& v);
// Every group name in registry order: "builtin", "hosted", then the packs (also groups this link
// unit leaves out).
const std::vector<std::string>& groupNames();
// The group whose code makes a catalogue type ("" when none of this link unit's groups lists it).
std::string groupOfType(const std::string& type);
// The plugin as one group alone makes it (nullptr when that group does not make the type, or the
// link unit leaves the group out).
std::unique_ptr<Generator> createGeneratorIn(const std::string& group, const std::string& type);
std::unique_ptr<Effect> createEffectIn(const std::string& group, const std::string& type);
// What one group alone prepares for the plugin (true: it claims the state; it can also add to `aux` and return false).
bool prepareAuxIn(const std::string& group, const PluginState& state, ChannelAux& aux);
// A preset file in a plugin's foreign format (Plasma: Serum and Vital presets; a third-party
// plugin: its own preset files), read into `out` (core/Presets.cpp loadPreset). `handled` is false
// when the file is not one of those (loadPreset then reads it as a Gridline preset).
bool loadForeignPreset(const std::string& file, const std::string& ext, const std::string& type, PluginState& out, bool& handled);
// K-484: stand-ins (core/PluginStandIn.h: a missing Serum / Kickstart opens as Plasma / Tideline) and
// third-party plugins across formats (host/CrossFormat.h), through the registry: a single-plugin file
// holds them only with the plugins that use them (stand-ins: Plasma, Tideline; cross-format: hosting).
// Without them: no stand-in, nothing resolved, an empty identity.
bool standInsLinked();
std::string standInDescribe(const PluginState& s);
bool standInOriginal(const std::string& text, standin::Original& o);
bool resolveSerumPreset(const std::string& path, PluginState& out, std::string* notice);
void resolveProjectPlugins(Json& project);  // cross-format, then stand-ins (unless a stand-in resolve runs)
Json hostedIdentityForSave(const PluginState& st);

}  // namespace gl::packs

// Declares one pack's entry points (used by the registry and the packs).
#define GL_DECLARE_PACK(P)                                                     \
  namespace gl::packs::P {                                                     \
  void appendInfos(std::vector<PluginInfo>& v);                                \
  std::unique_ptr<Generator> createGenerator(const std::string& type);         \
  std::unique_ptr<Effect> createEffect(const std::string& type);               \
  bool prepareAux(const PluginState& state, ChannelAux& aux);                  \
  }
