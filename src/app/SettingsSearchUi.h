// Gridline - GitHub #117: Search settings: the Settings window's field over its tabs, and the results in the page's place.
#pragma once
#include <string>
#include <vector>

namespace gl {
class App;
}

namespace gl::settingssearch {

// Before the window begins: reads the pages' rows once something is typed.
void prepare(App& a);
// The field. True while something is typed: the results take the page's place and no tab is lit.
bool drawField(App& a, int page);
void drawResults(App& a);
// Back to the pages, with an empty field.
void reset(App& a);
// Dev checks (--dev-input "settingssearch ..."): focus, state.
void devCommand(App& a, const std::vector<std::string>& args, int frame);

}  // namespace gl::settingssearch
