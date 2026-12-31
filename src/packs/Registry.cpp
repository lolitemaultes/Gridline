// Gridline — plugin pack registry (engine side). Add a pack here, in RegistryUi.cpp and in
// RegistryGroups.h.
//
// K-484: this file is the only place that names every plugin's code: the catalogue, the
// generator and effect factories of the built-in plugins (src/engine) and of every pack. It is
// compiled once for the programs (every group) and once per single-plugin file with only that
// plugin's groups (RegistryGroups.h), so a single-plugin file never links another plugin's code.
#include "Packs.h"
#include <algorithm>
#include <map>
#include "../engine/EffectsK3.h"
#include "../engine/Slicing.h"
#include "../host/HostedPlugins.h"
#include "../host/PresetFormats.h"
#include "../host/CrossFormat.h"
#include "plasma/plasma.h"
#include "RegistryGroups.h"

GL_DECLARE_PACK(synths)
GL_DECLARE_PACK(samplers)
GL_DECLARE_PACK(spacefx)
GL_DECLARE_PACK(spectral)
GL_DECLARE_PACK(dynamics)
GL_DECLARE_PACK(modulation)
GL_DECLARE_PACK(models)
GL_DECLARE_PACK(utility)
GL_DECLARE_PACK(creative)
GL_DECLARE_PACK(edison)
GL_DECLARE_PACK(flexpack)
GL_DECLARE_PACK(tideline)
GL_DECLARE_PACK(seltmann)
GL_DECLARE_PACK(plasma)
GL_DECLARE_PACK(mini)
GL_DECLARE_PACK(platter)
GL_DECLARE_PACK(trackerpack)
GL_DECLARE_PACK(chater)
GL_DECLARE_PACK(terrace)
GL_DECLARE_PACK(autox)
GL_DECLARE_PACK(scribe)
GL_DECLARE_PACK(furrow)
GL_DECLARE_PACK(voice)

namespace gl {

// The built-in plugins' factories, one per source file (src/engine).
std::unique_ptr<Generator> createGeneratorW1(const std::string& type);  // Generators.cpp
std::unique_ptr<Generator> createGeneratorW2(const std::string& type);  // Generators2.cpp
std::unique_ptr<Effect> createEffectW1(const std::string& type);        // Effects.cpp (EQ, analyzer)
std::unique_ptr<Effect> createEffectW2(const std::string& type);        // Effects2.cpp
std::unique_ptr<Effect> createEffectW3(const std::string& type);        // Effects3.cpp (dynamics)
std::unique_ptr<Effect> createEffectW4(const std::string& type);        // Effects4.cpp
std::unique_ptr<Effect> createEffectW5(const std::string& type);        // Effects5.cpp (delay, reverb, modulation, filter)
std::unique_ptr<Effect> createEffectHw(const std::string& type);        // EffectsHw.cpp (K-101 Hardware Insert)

namespace {

#if GL_GROUP_builtin
std::unique_ptr<Generator> builtinGenerator(const std::string& type, bool late) {
  if (!late) return createGeneratorW2(type);
  return createGeneratorW1(type);
}
std::unique_ptr<Effect> builtinEffect(const std::string& type, bool late) {
  if (late) return createEffectW1(type);
  if (auto fx = createEffectK3(type)) return fx;
  if (auto fx = createEffectHw(type)) return fx;
  if (auto fx = createEffectW3(type)) return fx;
  if (auto fx = createEffectW4(type)) return fx;
  if (auto fx = createEffectW5(type)) return fx;
  return createEffectW2(type);
}
#endif

}  // namespace

std::unique_ptr<Generator> createGenerator(const std::string& type) {
#if GL_GROUP_hosted
  if (isHostedType(type)) return host::createHostedGenerator(type);
#endif
#if GL_GROUP_builtin
  if (auto g = builtinGenerator(type, false)) return g;
#endif
  if (auto g = packs::createGenerator(type)) return g;
#if GL_GROUP_builtin
  if (auto g = builtinGenerator(type, true)) return g;
#endif
  return nullptr;
}

std::unique_ptr<Effect> createEffect(const std::string& type) {
  if (EffectFactory f = testEffectFactory())
    if (auto fx = f(type)) return fx;
#if GL_GROUP_hosted
  if (isHostedType(type)) return host::createHostedEffect(type);
#endif
#if GL_GROUP_builtin
  if (auto fx = builtinEffect(type, false)) return fx;
#endif
  if (auto fx = packs::createEffect(type)) return fx;
#if GL_GROUP_builtin
  if (auto fx = builtinEffect(type, true)) return fx;
#endif
  return nullptr;
}

}  // namespace gl

namespace gl::packs {

void appendInfos(std::vector<PluginInfo>& v) {
  (void)v;  // (a single-plugin file may hold no pack)
#define X(P) P::appendInfos(v);
  GL_PACK_LIST
#undef X
}

void appendCatalog(std::vector<PluginInfo>& v) {
#if GL_GROUP_builtin
  appendBuiltinInfos(v);
#endif
  appendInfos(v);
}

std::unique_ptr<Generator> createGenerator(const std::string& type) {
  (void)type;
#define X(P) \
  if (auto g = P::createGenerator(type)) return g;
  GL_PACK_LIST
#undef X
  return nullptr;
}

std::unique_ptr<Effect> createEffect(const std::string& type) {
  (void)type;
#define X(P) \
  if (auto fx = P::createEffect(type)) return fx;
  GL_PACK_LIST
#undef X
  return nullptr;
}

bool prepareAux(const PluginState& state, ChannelAux& aux) {
  (void)state, (void)aux;
#define X(P) \
  if (P::prepareAux(state, aux)) return true;
  GL_PACK_LIST
#undef X
  return false;
}

bool prepareBuiltin(const PluginState& state, ChannelAux& aux) {
#if GL_GROUP_builtin
  return prepareBuiltinAux(state, aux);
#else
  (void)state, (void)aux;
  return false;
#endif
}

bool presetData(const std::string& type, const std::string& preset, const std::string& current, std::string& out) {
#if GL_GROUP_plasma
  if (type == plasma::kType) {
    out = plasma::dataForPreset(preset, current);
    return true;
  }
#endif
  (void)type, (void)preset, (void)current, (void)out;
  return false;
}

const std::vector<plasma::DataPreset>* dataPresets(const std::string& type) {
#if GL_GROUP_plasma
  if (type == plasma::kType) return &plasma::factoryDataPresets();
#endif
  (void)type;
  return nullptr;
}

bool loadForeignPreset(const std::string& file, const std::string& ext, const std::string& type, PluginState& out, bool& handled) {
  handled = false;
  (void)file, (void)ext, (void)type, (void)out;
#if GL_GROUP_plasma
  if (type == plasma::kType && (ext == ".serumpreset" || ext == ".fxp" || ext == ".vital" || ext == ".vitalbank")) {
    handled = true;
    plasma::ImportReport rep;
    return plasma::openPresetFile(file, out, rep);
  }
#endif
#if GL_GROUP_hosted
  if (isHostedType(type) && host::presets::isPluginPresetExtension(file)) {
    handled = true;
    return host::presets::importForPlugin(file, type, out);
  }
#endif
  return false;
}

bool standInsLinked() { return GL_GROUP_plasma || GL_GROUP_tideline; }

std::string standInDescribe(const PluginState& s) {
#if GL_GROUP_plasma || GL_GROUP_tideline
  return standin::describe(s);
#else
  (void)s;
  return {};
#endif
}

bool standInOriginal(const std::string& text, standin::Original& o) {
#if GL_GROUP_plasma || GL_GROUP_tideline
  return standin::fromText(text, o);
#else
  (void)text, (void)o;
  return false;
#endif
}

bool resolveSerumPreset(const std::string& path, PluginState& out, std::string* notice) {
#if GL_GROUP_plasma || GL_GROUP_tideline
  return standin::resolveSerumPreset(path, out, notice);
#else
  (void)path, (void)out, (void)notice;
  return false;
#endif
}

void resolveProjectPlugins(Json& project) {
#if GL_GROUP_plasma || GL_GROUP_tideline
  if (standin::resolving()) return;
#endif
#if GL_GROUP_hosted
  host::xformat::resolveProjectJson(project);  // K-78: a plugin missing here in its saved format opens in another
#endif
#if GL_GROUP_plasma || GL_GROUP_tideline
  standin::resolveProjectJson(project);  // missing Serum / Kickstart <-> stand-ins
#endif
  (void)project;
}

Json hostedIdentityForSave(const PluginState& st) {
#if GL_GROUP_hosted
  return host::xformat::identityForSave(st);
#else
  (void)st;
  return Json();
#endif
}

const std::vector<std::string>& groupNames() {
  static const std::vector<std::string> names = {GL_ALL_GROUP_NAMES};
  return names;
}

std::string groupOfType(const std::string& type) {
  static const std::map<std::string, std::string> byType = [] {
    std::map<std::string, std::string> m;
    std::vector<PluginInfo> v;
#if GL_GROUP_builtin
    appendBuiltinInfos(v);
    for (const auto& p : v) m.emplace(p.type, "builtin");
#endif
#define X(P)                                       \
  v.clear();                                       \
  P::appendInfos(v);                               \
  for (const auto& p : v) m.emplace(p.type, #P);
    GL_PACK_LIST
#undef X
    return m;
  }();
  auto it = byType.find(type);
  return it == byType.end() ? std::string() : it->second;
}

std::unique_ptr<Generator> createGeneratorIn(const std::string& group, const std::string& type) {
  (void)group, (void)type;
#if GL_GROUP_builtin
  if (group == "builtin") {
    if (auto g = builtinGenerator(type, false)) return g;
    return builtinGenerator(type, true);
  }
#endif
#define X(P) \
  if (group == #P) return P::createGenerator(type);
  GL_PACK_LIST
#undef X
  return nullptr;
}

std::unique_ptr<Effect> createEffectIn(const std::string& group, const std::string& type) {
  (void)group, (void)type;
#if GL_GROUP_builtin
  if (group == "builtin") {
    if (auto fx = builtinEffect(type, false)) return fx;
    return builtinEffect(type, true);
  }
#endif
#define X(P) \
  if (group == #P) return P::createEffect(type);
  GL_PACK_LIST
#undef X
  return nullptr;
}

bool prepareAuxIn(const std::string& group, const PluginState& state, ChannelAux& aux) {
  (void)group, (void)state, (void)aux;
  if (group == "builtin") return prepareBuiltin(state, aux);
#define X(P) \
  if (group == #P) return P::prepareAux(state, aux);
  GL_PACK_LIST
#undef X
  return false;
}

}  // namespace gl::packs
