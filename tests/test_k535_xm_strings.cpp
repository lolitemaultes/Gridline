// K-535 (A3): the strict .xm refusals ("Strict .xm mode: ...") are shown in the interface language.
// Before, XmCompat built them in plain English and the Tracker and mixer showed them as they were.
// Checked with the built-in "pseudo" language, which brackets and accents every translated text.
#include <string>
#include "Check.h"
#include "../src/core/Document.h"
#include "../src/core/I18n.h"
#include "../src/core/XmCompat.h"

using namespace gl;

static bool pseudoText(const std::string& s) { return !s.empty() && s.front() == '[' && s.find("Strict .xm mode") == std::string::npos; }

int main() {
  expect(i18n::setLanguage("pseudo", "assets/i18n"), "pseudo language set");

  Song song;
  song.strictXm = true;

  std::string why;
  expect(!xm::canUseNotePitch(song, 200, &why), "note out of range refused");
  expect(pseudoText(why), ("note range refusal translated: " + why).c_str());

  why.clear();
  expect(!xm::canAddMixerEffect(song, &why), "mixer effect refused");
  expect(pseudoText(why), ("mixer effect refusal translated: " + why).c_str());

  why.clear();
  expect(!xm::canUseInstrument(song, "gl.plasma", &why), "non-.xm instrument refused");
  expect(pseudoText(why), ("instrument refusal translated: " + why).c_str());

  // The counted sentence the rack and mixer use for hidden channels (A5): one translatable form with its count.
  const std::string hidden = i18n::plural(3, "%d hidden", "%d hidden");
  expect(hidden.front() == '[' && hidden.find('3') != std::string::npos, ("hidden count is one translated sentence: " + hidden).c_str());

  expect(i18n::setLanguage("en", "assets/i18n"), "back to English");
  why.clear();
  xm::canUseNotePitch(song, 200, &why);
  expect(why == "Strict .xm mode: valid .xm note range is C-0 to B-7", ("English unchanged: " + why).c_str());
  return finish();
}
