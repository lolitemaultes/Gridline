// Gridline - "scribe" pack: the catalogue entry of Scribe (gl.scribe) and its factory presets.
#include <string>
#include <utility>
#include <vector>
#include "../Packs.h"
#include "scribe.h"
#include "../../core/HeldFeatures.h"

namespace gl::packs::scribe {

namespace {

using V = std::vector<std::pair<int, float>>;

ParamDesc lin(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc tog(const std::string& n, double d) { return ParamDesc{n, "", 0, 1, d, ParamKind::Toggle, ParamScale::Linear, {}}; }

}  // namespace

void appendInfos(std::vector<PluginInfo>& v) {
  if (!held::scribe()) return;  // held for 0.8.0 (core/HeldFeatures.h): in no list, a saved instance kept as is
  PluginInfo p{kType, "Scribe", "Pitch", PluginKind::Generator, {}, true, {}};
  p.params.resize(PCount);
  p.params[PBypass] = tog("Bypass edits", 0);
  p.params[PFollow] = tog("Follow song", 1);
  p.params[PLevel] = lin("Level", "dB", -24, 12, 0);
  p.params[PStartBeat] = lin("Start beat", "", 0, 16384, 0);
  p.params[POffset] = lin("Audio offset", "s", 0, 3600, 0);
  p.params[PEnd] = lin("Audio end", "s", 0, 3600, 0);  // (0: the file's end; old states load with 0)
  p.params[PFadeIn] = lin("Fade in", "ms", 0, 10000, 0);  // (a sent clip's fades; old states load with 0)
  p.params[PFadeOut] = lin("Fade out", "ms", 0, 10000, 0);
  p.presets = {
      {"Edited take", V{}},
      {"Original voice", V{{PBypass, 1.f}}},
      {"Played by notes", V{{PFollow, 0.f}}},
      {"Quiet guide", V{{PLevel, -5.f}}},
      // K-481 (2026-12-15): edges and level (target 8).
      {"Soft entry", V{{PFadeIn, 60.f}}},
      {"Soft exit", V{{PFadeOut, 250.f}}},
      {"Gentle edges", V{{PFadeIn, 30.f}, {PFadeOut, 120.f}}},
      {"Forward guide", V{{PLevel, 3.f}}},
  };
  p.editorWidth = 1100;  // K-84 phase 6: the note canvas
  p.editorMinWidth = 780;
  p.ownTitleBand = true;
  v.push_back(std::move(p));
}

}  // namespace gl::packs::scribe
