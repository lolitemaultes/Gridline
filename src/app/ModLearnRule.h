// Gridline - K-476 M3: touch to link's keyboard rule, as a pure function (no SDL, no ImGui; unit tested).
#pragma once

namespace gl::modlearn {

// Which window has the keyboard (hostedui::keyboardWindow).
enum KeyWindow : int { kKeysOther = 0, kKeysMain = 1, kKeysPlugin = 2 };

// Each frame while touch to link is armed: `keys` is which window has the keyboard now; `pluginHad`
// remembers whether a plugin's own window had it since arming (updated here). True: it ends now.
inline bool focusEnds(int keys, bool& pluginHad) {
  if (keys == kKeysPlugin) {
    pluginHad = true;
    return false;
  }
  return keys == kKeysMain && pluginHad;  // another program, a detached panel or nothing: keep it
}

}  // namespace gl::modlearn
