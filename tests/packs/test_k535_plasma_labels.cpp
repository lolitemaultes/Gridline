// Gridline - K-535: Plasma effect control labels (help sheet review): the multiband dynamics' band letters name the
// band, not a channel ("THRESH L" read "Left thresh"), abbreviations keep their capitals ("HPF" read "Hpf").
#include <string>
#include "../Check.h"
#include "../../src/packs/plasma/plasma_labels.h"

using gl::packs::plasma::niceLabel;

int main() {
  auto is = [](const char* in, const char* want) {
    const std::string got = niceLabel(in);
    expect(got == want, (std::string(in) + " -> " + want + " (got " + got + ")").c_str());
  };
  // bands of the multiband dynamics
  is("THRESH L", "Low thresh"), is("THRESH M", "Mid thresh"), is("THRESH H", "High thresh");
  is("RATIO L", "Low ratio"), is("RATIO M", "Mid ratio"), is("RATIO H", "High ratio");
  is("BELOW L", "Low below"), is("BELOW H", "High below");
  is("DEADBAND L", "Low deadband"), is("DEADBAND M", "Mid deadband");
  is("L", "Low"), is("M", "Mid"), is("H", "High");
  // a stereo control's channel
  is("TIME L", "Left time"), is("TIME R", "Right time"), is("INVERT L", "Left invert"), is("MULT R", "Right mult");
  // abbreviations
  is("HQ", "HQ"), is("HPF", "HPF"), is("LPF", "LPF"), is("IR GAIN", "IR gain");
  // K-539: the EQ's band controls keep Q a capital ("LOW Q" read "Low q")
  is("LOW Q", "Low Q"), is("HIGH Q", "High Q"), is("LOW FREQ", "Low freq"), is("HIGH GAIN", "High gain");
  // unchanged
  is("FILTER TYPE", "Filter type"), is("Q", "Q"), is("BPM", "Tempo sync"), is("FREQ", "Frequency"), is("MIX", "Mix"), is("X", "X"),
      is("PRE-DLY", "Pre-delay"), is("X-HIGH", "X-high"), is("DELAY 2", "Delay 2"), is("DIFF A", "Diff a");
  return finish();
}
