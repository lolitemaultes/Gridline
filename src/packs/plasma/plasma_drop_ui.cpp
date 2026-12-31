// Gridline — Plasma: preset files and folders dropped on Plasma's window (K-397) are imported into
// Plasma's user preset folder and the first one loaded. Reached through the registry
// (packs::importDroppedPresets, K-484), so only builds that hold Plasma link its preset readers.
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>
#include "../../app/App.h"
#include "../../app/PluginUI.h"
#include "../../core/I18n.h"
#include "plasma.h"

namespace gl::packs::plasma {

bool importDroppedPresets(App& a, const PluginTarget& t, const std::vector<std::string>& paths) {
  const auto res = importIntoUserPresets(a.configDir(), paths);
  if (res.imported <= 0 || res.firstFile.empty()) {
    a.notify(res.errors.empty() ? std::string(i18n::tr("No Plasma-compatible presets found in drop")) : res.errors.front(), true);
    return false;
  }
  PluginState ns;
  ImportReport rep;
  if (openPresetFile(res.firstFile, ns, rep)) {
    setPluginState(a, t, ns, "Import preset");
    const std::string pname = rep.presetName.empty() ? std::filesystem::u8path(res.firstFile).stem().u8string() : rep.presetName;
    pui::presetLoaded(t, kType, pname);
  }
  char msg[160];
  if (res.imported == 1) std::snprintf(msg, sizeof msg, "%s", i18n::tr("Imported 1 preset into Plasma's preset folder"));
  else std::snprintf(msg, sizeof msg, "%s", i18n::plural(res.imported, "Imported %d preset into Plasma's preset folder", "Imported %d presets into Plasma's preset folder").c_str());
  a.notify(msg);
  return true;
}

}  // namespace gl::packs::plasma
