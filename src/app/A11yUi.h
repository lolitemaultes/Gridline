// Gridline - K-475: accessibility in the interface (notices; later the keyboard model and the tree).
#pragma once

namespace gl {
class App;
}

namespace gl::a11yui {

// K-475 A3: when the desktop asks for high contrast and the theme is not high contrast yet, offer it
// once in a notice ("Use high contrast" / "Not now"). Never switches on its own; never in automated
// runs (`automated`); never again once shown (a11y.highContrastOffered).
void offerHighContrast(App& a, bool automated);

}  // namespace gl::a11yui
