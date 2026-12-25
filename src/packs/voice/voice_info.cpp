// Gridline - "voice" pack: the catalogue entry of Voice (gl.voice) and its singers.
#include <utility>
#include <vector>
#include "../../core/HeldFeatures.h"
#include "../Packs.h"
#include "voice.h"

namespace gl::packs::voice {

namespace {

ParamDesc lin(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}

}  // namespace

void appendInfos(std::vector<PluginInfo>& v) {
  if (!held::voice()) return;  // in no list; a saved instance is kept as it is
  PluginInfo p{kType, "Voice", "Speech", PluginKind::Generator, {}, false, {}};
  p.params.resize(PCount);
  p.params[PStyle] = ParamDesc{"Style", "", 0, StyleCount - 1, static_cast<double>(kStartStyle), ParamKind::Choice, ParamScale::Linear, {"Alive", "Straight", "Machine"}};
  p.params[PSize] = lin("Size", "", 0.7, 1.4, 1);
  p.params[PBreath] = lin("Breath", "", 0, 1, 0.12);
  p.params[PStrength] = lin("Strength", "", -1, 1, 0);
  p.params[PRough] = lin("Roughness", "", 0, 1, 0);
  p.params[PSlide] = lin("Slide", "ms", 5, 400, 120);
  p.params[PVibrato] = lin("Vibrato", "st", 0, 1.5, 0.4);
  p.params[PVibratoRate] = lin("Vibrato rate", "Hz", 3, 8, 5.8);
  p.params[PVibratoAfter] = lin("Vibrato after", "s", 0, 2, 0.28);
  p.params[PNatural] = lin("Natural", "", 0, 1, 0.5);
  p.params[PBreaths] = lin("Breaths", "", 0, 1, 0.4);
  p.params[PStart] = ParamDesc{"Start", "", 0, 3, 0, ParamKind::Choice, ParamScale::Linear, {"Soft", "Hard", "Breathy", "From below"}};
  p.params[PRing] = lin("Ring", "", 0, 1, 0.6);
  p.params[PPhrase] = lin("Phrase", "", 0, 1, 0.5);
  p.params[PVoices] = ParamDesc{"Voices", "", 0, kMaxVoices - 1, kMaxVoices - 1, ParamKind::Choice, ParamScale::Linear, {"1", "2", "3", "4", "5", "6", "7", "8"}};
  p.params[PLevel] = lin("Level", "dB", -36, 12, 0);
  p.presets = {
      {"Wren", {{PSize, 1.14f}, {PBreath, 0.16f}, {PVibrato, 0.35f}}, {}, "Vocal"},
      {"Alder", {{PSize, 0.88f}, {PBreath, 0.08f}, {PVibrato, 0.42f}, {PVibratoRate, 5.4f}, {PRing, 0.75f}}, {}, "Vocal"},
      {"Hush", {{PSize, 1.05f}, {PBreath, 0.55f}, {PStrength, -0.6f}, {PVibrato, 0.15f}, {PBreaths, 0.7f}, {PStart, 2.f}, {PRing, 0.3f}}, {}, "Vocal"},
      {"Ember", {{PSize, 0.97f}, {PBreath, 0.05f}, {PStrength, 0.6f}, {PRough, 0.22f}, {PVibrato, 0.55f}, {PStart, 3.f}, {PRing, 0.8f}}, {}, "Vocal"},
      {"Tin choirboy", {{PStyle, 2.f}, {PSize, 1.2f}, {PSlide, 8.f}}, {}, "Vocal"},
  };
  v.push_back(std::move(p));
}

}  // namespace gl::packs::voice
