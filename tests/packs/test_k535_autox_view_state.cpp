// Gridline - K-535 A10: Autox's View (Graph or Needle) is the editor's own view, saved with the instance. A preset
// loaded onto the instance (factory or a preset file) keeps it, and generic editors and parameter lists leave it out
// (ParamDesc::viewState); its help stays. No other plugin has a view-state parameter yet.
#include <string>
#include "../../src/core/PluginInfo.h"
#include "../../src/packs/autox/autox.h"
#include "../Check.h"

using namespace gl;
namespace ax = gl::packs::autox;

int main() {
  const PluginInfo* info = findPlugin(ax::kType);
  expect(info != nullptr, "Autox exists");
  if (!info) return finish();
  const ParamDesc& v = info->params[ax::AxView];
  expect(v.viewState && !v.listed() && !v.hidden, "View is the editor's view: out of generic lists, not a hidden slot");
  int others = 0;
  for (const PluginInfo& p : pluginCatalog())
    for (size_t k = 0; k < p.params.size(); ++k) others += p.params[k].viewState && !(p.type == ax::kType && k == ax::AxView) ? 1 : 0;
  expect(others == 0, ("no other view-state parameter (" + std::to_string(others) + ")").c_str());
  // Factory presets onto an instance showing Needle: Needle stays, everything else is the preset's.
  PluginState cur = defaultPluginState(ax::kType);
  cur.params[ax::AxView] = static_cast<float>(ax::AvNeedle);
  bool keeps = !info->presets.empty(), rest = true;
  for (size_t i = 0; i < info->presets.size(); ++i) {
    PluginState next = presetStateKeepingData(*info, i, cur.data);
    keepViewState(*info, cur, next);
    keeps = keeps && next.params[ax::AxView] == static_cast<float>(ax::AvNeedle);
    const PluginState want = presetState(*info, i);
    for (size_t k = 0; k < want.params.size(); ++k)
      if (k != static_cast<size_t>(ax::AxView) && next.params[k] != want.params[k]) rest = false;
  }
  expect(keeps, "every factory preset keeps the Needle view");
  expect(rest, "and sets everything else as the preset says");
  // A preset file saved while showing Graph, loaded onto an instance showing Needle: Needle stays.
  PluginState file = presetState(*info, 0);
  file.params[ax::AxView] = static_cast<float>(ax::AvGraph);
  keepViewState(*info, cur, file);
  expect(file.params[ax::AxView] == static_cast<float>(ax::AvNeedle), "a preset file keeps the view too");
  // A short state (older than the View slot) is left as it is.
  PluginState shortSt;
  shortSt.type = ax::kType;
  shortSt.params.assign(static_cast<size_t>(ax::AxView), 0.0f);
  PluginState into = cur;
  keepViewState(*info, shortSt, into);
  expect(into.params[ax::AxView] == static_cast<float>(ax::AvNeedle), "a state without the View slot changes nothing");
  return finish();
}
