// Gridline — "plasma" pack: clean-room Vital (.vital, .vitalbank, .vitaltable,
// .vitallfo) parser, wavetable synthesizer, and default folder discovery (K-427).
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "../../core/Json.h"
#include "plasma.h"

namespace gl::packs::plasma::vital {

// True when a parsed JSON document is a Vital preset (has "settings" object and
// either "synth_version" string or "settings.wavetables" array).
bool isVitalPresetJson(const Json& root);

// Compiles a single Vital wavetable JSON object ("groups" of Source + Modifiers)
// into Plasma wavetable frames (2048 samples/frame, 1..256 frames).
bool compileWavetable(const Json& wtObj, std::vector<std::vector<float>>& outFrames, std::string& outName);

// Decodes a Vital LineGenerator JSON object into a Plasma Curve + optional exact
// Vital per-segment powers and smooth flag (inverting Vital's y=0 top / y=1 bottom).
bool decodeLineGenerator(const Json& lg, Curve& outCurve, std::vector<float>* outPowers = nullptr, bool* outSmooth = nullptr);

// Evaluates a Vital LineGenerator curve at x in [0, 1] using exact powerScale + smooth.
double evalLineGenerator(const Curve& pts, const std::vector<float>& powers, bool smooth, double x);

// Imports a parsed Vital JSON preset document into a Plasma PluginState.
bool importVitalJson(const Json& root, const std::string& fallbackName, PluginState& out, ImportReport& rep);

// Quickly extracts metadata (preset_name, preset_style, author) from a .vital file
// without compiling wavetables (for fast Library indexing).
bool peekVitalMetadata(const std::string& path, std::string& name, std::string& style, std::string& author);
bool peekVitalMetadataBytes(const uint8_t* data, size_t len, std::string& name, std::string& style, std::string& author);

// True if a directory looks like a Vital content root (contains Factory/User/Presets
// or .vital/.vitalbank files, or matches Vital naming).
bool isVitalRootPath(const std::string& root);

// Discovers Vital Wavetables/ folders under discovered Vital roots.
std::vector<std::string> vitalTableDirs(const std::vector<std::string>& roots);

}  // namespace gl::packs::plasma::vital
