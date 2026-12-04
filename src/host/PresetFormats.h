// Gridline — K-396: plugin preset file formats (.fxp, .fxb, .vstpreset, .aupreset,
// .clap-preset) for hosted third-party plugins and cross-format import/export.
//
// Pure byte-level readers & writers (zero host/UI dependencies; safe on malformed input).
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "../core/PluginInfo.h"

namespace gl::host::presets {

enum class Format { Unknown, Fxp, Fxb, VstPreset, AuPreset, ClapPreset };

const char* formatName(Format f);      // "VST2 (.fxp)", "VST2 bank (.fxb)", "VST3 (.vstpreset)", ...
const char* formatExtension(Format f); // ".fxp", ".fxb", ".vstpreset", ".aupreset", ".clap-preset"
Format formatFromExtension(const std::string& path);
bool isPluginPresetExtension(const std::string& path);

struct Decoded {
  Format format = Format::Unknown;
  std::string pluginType;          // "vst2:<8HEX>", "vst3:<32HEX>", "au:<t>/<s>/<m>", "clap:<id>" (may be empty if generic)
  std::string name;                // preset name from header/metadata (may be empty)
  std::string stateData;           // PluginState::data ("vst2c1:...", "vst2p1:...", "vst3s1:...", "au1:...", "clap1:...")
  std::vector<float> params;       // normalized parameter values when present (FxCk / FxBk)
  uint32_t vst2Id = 0;             // VST2 4CC id when present (.fxp / .fxb)
  int programCount = 0;            // >1 for multi-program .fxb banks
  std::string error;
};

// Decodes preset file bytes (format auto-detected by header, extension breaks ties).
// `programIndex`: for non-chunk .fxb banks (FxBk), selects which program to extract (default 0).
bool decodeBytes(const std::string& bytes, const std::string& fileName, Decoded& out, int programIndex = 0);
bool decodeFile(const std::string& path, Decoded& out, int programIndex = 0);

// Imports a preset file into a target hosted plugin state (`targetType` = e.g. "vst3:...", "au:...",
// "vst2:...", "clap:..."). Converts state across formats via StateConvert when formats differ.
// If `targetType` is empty, uses `Decoded::pluginType` (when known).
bool importForPlugin(const std::string& path, const std::string& targetType, PluginState& out, std::string* presetName = nullptr,
                     std::string* err = nullptr);
bool importBytesForPlugin(const std::string& bytes, const std::string& fileName, const std::string& targetType, PluginState& out,
                          std::string* presetName = nullptr, std::string* err = nullptr);

// Exports a hosted plugin's state to its native preset file format (or the format requested by `fmt` / `path` extension).
bool encodeBytes(const PluginState& st, Format fmt, const std::string& presetName, std::string& outBytes, std::string* err = nullptr);
bool exportToFile(const PluginState& st, const std::string& path, const std::string& presetName = "", std::string* err = nullptr);

// Default export format & file extension for a hosted plugin type ("vst3:..." -> VstPreset, etc.).
Format nativeFormatForType(const std::string& type);

}  // namespace gl::host::presets
