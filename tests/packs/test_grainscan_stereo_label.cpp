// Gridline tests: Grain Scanner's GsStereo knob is captioned "Stereo" (user decision 12-18: it sets how far the
// grains spread across the stereo field; "Pan" read as a pan position). The caption is marked for translation, and
// the parameter's help topic says the same. Runs from the source tree (pack tests' working directory).
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include "../Check.h"

namespace {

std::string slurp(const char* path) {
  std::ifstream f(path);
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}

}  // namespace

int main() {
  const std::string ui = slurp("src/packs/models/grainscan_ui.cpp");
  expect(!ui.empty(), "grainscan_ui.cpp is readable");
  // the knob call for GsStereo, whatever its spacing
  std::smatch m;
  const bool found = std::regex_search(ui, m, std::regex(R"(knob\(a, t, cv, GsStereo,[^;]*;)"));
  expect(found, "the GsStereo knob is drawn");
  if (found) {
    const std::string call = m.str();
    expect(call.find("\"Pan\"") == std::string::npos, "the GsStereo knob is not captioned \"Pan\"");
    expect(call.find("N_(\"Stereo\")") != std::string::npos, "the GsStereo knob is captioned N_(\"Stereo\") (marked for translation)");
  }
  const std::string help = slurp("help/plugins/grainscan.gsfhelp");
  const size_t at = help.find("id: plugin[gl.grainscan]/params/stereo");
  expect(at != std::string::npos, "the stereo parameter has a help topic");
  if (at != std::string::npos) {
    const size_t end = help.find("--- topic", at);
    const std::string topic = help.substr(at, end == std::string::npos ? std::string::npos : end - at);
    expect(topic.find("Shown as Pan") == std::string::npos, "the help topic no longer says the knob is shown as Pan");
  }
  return finish();
}
