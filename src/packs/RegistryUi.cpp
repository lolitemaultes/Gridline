// Gridline — plugin pack registry (editor side).
//
// K-484: compiled once for the programs (every group) and once per single-plugin file with only
// that plugin's groups (RegistryGroups.h, Registry.cpp): every call into a pack below is behind
// its group, so a single-plugin file never links another plugin's editor.
#include "PacksUi.h"
#include "../app/ClipEditor.h"
#include "../app/PluginEditorsK3.h"
#include "RegistryGroups.h"
#include "plasma/plasma.h"
#include "../app/ExportUi.h"
#include "../app/HeaderPartsTable.h"
#include "../app/StemsUi.h"

GL_DECLARE_PACK_UI(synths)
GL_DECLARE_PACK_UI(samplers)
GL_DECLARE_PACK_UI(spacefx)
GL_DECLARE_PACK_UI(spectral)
GL_DECLARE_PACK_UI(dynamics)
GL_DECLARE_PACK_UI(modulation)
GL_DECLARE_PACK_UI(models)
GL_DECLARE_PACK_UI(utility)
GL_DECLARE_PACK_UI(creative)
GL_DECLARE_PACK_UI(edison)
GL_DECLARE_PACK_UI(flexpack)
GL_DECLARE_PACK_UI(tideline)
GL_DECLARE_PACK_UI(seltmann)
GL_DECLARE_PACK_UI(plasma)
GL_DECLARE_PACK_UI(mini)
GL_DECLARE_PACK_UI(platter)
GL_DECLARE_PACK_UI(trackerpack)
GL_DECLARE_PACK_UI(chater)
GL_DECLARE_PACK_UI(terrace)
GL_DECLARE_PACK_UI(autox)
GL_DECLARE_PACK_UI(scribe)
GL_DECLARE_PACK_UI(furrow)
GL_DECLARE_PACK_UI(voice)
#include "scribe/scribe_ui.h"
namespace gl::packs::utility {
bool notesDevCommand(App& a, const std::string& cmd, const std::vector<std::string>& args);  // c080: "notesed ..."
}  // namespace gl::packs::utility
namespace gl::packs::terrace {
bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args);  // "terrace": bands, solo, lanes, undo
}  // namespace gl::packs::terrace
namespace gl::packs::edison {
void drawWindows(App& a);
bool openAudioEditor(App& a, const std::string& path, ObjectId channel, ObjectId clip = kNoId);
void closeOwnWindows(App& a);
bool openFileInLoupe(App& a, const std::string& path);
int armTransportRecording(App& a, ObjectId track);
bool claimEffectEditor(App& a, const PluginTarget& t);  // K-15
bool showInPanel(App& a, const PluginTarget& t);         // K-112
void drawPanelBody(App& a, ImVec2 avail);                 // K-112
void preferredWindowSize(App& a, float extraW, float extraH, ImVec2 workSize, float& outW, float& outH, bool& forceApply);
void rememberWindowSize(App& a, float w, float h);
void drawSizeMenu(App& a);
bool dockDevCommand(App& a, const std::string& cmd, const std::vector<std::string>& args);
}  // namespace gl::packs::edison
namespace gl::packs::modulation {
bool junctionDevCommand(App& a, const std::string& cmd, const std::vector<std::string>& args);  // K-7
void tickVoltage(App& a);  // K-170: voltage calibration window, clock follow
void drawNoteFxWindows(App& a);  // round 22: note processors popped out into their own window
bool noteFxDevCommand(App& a, const std::string& cmd, const std::vector<std::string>& args);  // "notefxpop"
}  // namespace gl::packs::modulation
namespace gl::packs::synths {
void tickPictureLoads(App& a);                                              // J-184
bool loadPicture(App& a, const PluginTarget& t, const std::string& path);  // J-184
}  // namespace gl::packs::synths
namespace gl::packs::seltmann {
void tick(App& a);  // J-218: the start screen recorder drains the input tap
}  // namespace gl::packs::seltmann
namespace gl::packs::chater {
bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args);  // "chater state|click x y|menu"
}  // namespace gl::packs::chater
namespace gl::packs::samplers {
bool patchPlayerDevCommand(App& a, const std::string& cmd, const std::vector<std::string>& args);  // "patchplayer tab|find|pick|..."
}  // namespace gl::packs::samplers
namespace gl::packs::platter {
void tick(App& a);
bool claimMidi(App& a, const std::string& device);
bool recordsWithTransport(App& a);
namespace pv {
bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path, int deck);
}  // namespace pv
}  // namespace gl::packs::platter
namespace gl::packs::seltmann::sui {
bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path, const std::string& title);
}  // namespace gl::packs::seltmann::sui
namespace gl::packs::edison {
bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path);
}  // namespace gl::packs::edison
namespace gl::packs::spacefx {
bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path);
}  // namespace gl::packs::spacefx
namespace gl::packs::spectral {
bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path);
}  // namespace gl::packs::spectral
namespace gl::packs::models {
bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path);
}  // namespace gl::packs::models
namespace gl::packs::samplers {
bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path, int subTarget);
}  // namespace gl::packs::samplers
namespace gl::packs::trackerpack {
bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path);
bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args);  // K-467: "tsam dump|reach ..."
}  // namespace gl::packs::trackerpack
namespace gl::packs::plasma {
bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path, int subTarget);
bool importDroppedPresets(App& a, const PluginTarget& t, const std::vector<std::string>& paths);  // plasma_drop_ui.cpp
}  // namespace gl::packs::plasma

namespace gl {
bool drawCustomEditor3(App& a, const PluginTarget& t, float width);       // PluginEditorsEq.cpp (0.5 editors)
bool drawInstrumentEditorJ2(App& a, const PluginTarget& t, float width);  // PluginEditorsInstr.cpp (J-2 instruments)
bool drawFlEditor(App& a, const PluginTarget& t, float width);            // PluginEditorsFl.cpp (J-19 effects)
bool drawFlSynthEditor(App& a, const PluginTarget& t, float width);       // PluginEditorsFlSynth.cpp (J-19 instruments)
// What the built-in editors put on the plugin header, one table per editor file.
pui::HeaderPartsFn flSynthHeaderParts(const std::string& type);
pui::HeaderPartsFn padsHeaderParts(const std::string& type);
pui::HeaderPartsFn dynFlHeaderParts(const std::string& type);
pui::HeaderPartsFn flSynth2HeaderParts(const std::string& type);
pui::HeaderPartsFn delayHeaderParts(const std::string& type);
pui::HeaderPartsFn flHeaderParts(const std::string& type);
pui::HeaderPartsFn dynHeaderParts(const std::string& type);
pui::HeaderPartsFn instrHeaderParts(const std::string& type);
pui::HeaderPartsFn k3HeaderParts(const std::string& type);
}  // namespace gl

namespace gl::packs {

pui::HeaderPartsFn builtinHeaderParts(const std::string& type) {
#if GL_GROUP_builtin
  for (const auto of : {&flSynthHeaderParts, &padsHeaderParts, &dynFlHeaderParts, &flSynth2HeaderParts, &delayHeaderParts, &flHeaderParts, &dynHeaderParts, &instrHeaderParts, &k3HeaderParts})
    if (const pui::HeaderPartsFn fn = of(type)) return fn;
#endif
  (void)type;
  return nullptr;
}

void drawPluginDialogs(App& a) {
#if GL_GROUP_edison
  stemsui::draw(a);
#endif
#if GL_GROUP_samplers
  exportui::drawMissingSamples(a);
#endif
  (void)a;
}

bool importDroppedPresets(App& a, const PluginTarget& t, const std::vector<std::string>& paths) {
#if GL_GROUP_plasma
  return plasma::importDroppedPresets(a, t, paths);
#else
  (void)a, (void)t, (void)paths;
  return false;
#endif
}

bool drawPluginEditor(App& a, const PluginTarget& t, float width) {
#if GL_GROUP_builtin
  if (drawInstrumentEditorJ2(a, t, width)) return true;
  if (drawFlEditor(a, t, width)) return true;
  if (drawFlSynthEditor(a, t, width)) return true;
  if (drawK3Editor(a, t, width)) return true;
  if (drawCustomEditor3(a, t, width)) return true;
#endif
  return drawEditor(a, t, width);
}

bool drawEditor(App& a, const PluginTarget& t, float width) {
  (void)a, (void)t, (void)width;  // (a single-plugin file may hold no pack)
#define X(P) \
  if (P::drawEditor(a, t, width)) return true;
  GL_PACK_LIST
#undef X
  return false;
}

void drawWindows(App& a) {
#if GL_GROUP_edison
  edison::drawWindows(a);
#endif
#if GL_GROUP_platter
  platter::tick(a);  // J-150: decks (controller values, cues, takes, LEDs)
#endif
#if GL_GROUP_synths
  synths::tickPictureLoads(a);  // J-184: Pixel Tone pictures decoded in the background
#endif
#if GL_GROUP_seltmann
  seltmann::tick(a);  // J-218: recording into Seltmann (also while its editor is hidden)
#endif
#if GL_GROUP_modulation
  modulation::tickVoltage(a);  // K-170: voltage calibration and clock follow
#endif
#if GL_GROUP_scribe
  scribe::drawWindows(a);  // K-84: the Scribe service's tick and the clip windows
#endif
#if GL_GROUP_modulation
  modulation::drawNoteFxWindows(a);  // round 22: note processors in their own window
#endif
  (void)a;
}

bool loadPicture(App& a, const PluginTarget& t, const std::string& path) {
#if GL_GROUP_synths
  return synths::loadPicture(a, t, path);
#else
  (void)a, (void)t, (void)path;
  return false;
#endif
}

bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path, const std::string& title, int subTarget) {
  (void)a, (void)t, (void)path, (void)title, (void)subTarget;
  return false
#if GL_GROUP_seltmann
         || seltmann::sui::loadAudioIntoPlugin(a, t, path, title)
#endif
#if GL_GROUP_platter
         || platter::pv::loadAudioIntoPlugin(a, t, path, subTarget)
#endif
#if GL_GROUP_edison
         || edison::loadAudioIntoPlugin(a, t, path)
#endif
#if GL_GROUP_spacefx
         || spacefx::loadAudioIntoPlugin(a, t, path)
#endif
#if GL_GROUP_spectral
         || spectral::loadAudioIntoPlugin(a, t, path)
#endif
#if GL_GROUP_models
         || models::loadAudioIntoPlugin(a, t, path)
#endif
#if GL_GROUP_samplers
         || samplers::loadAudioIntoPlugin(a, t, path, subTarget)
#endif
#if GL_GROUP_trackerpack
         || trackerpack::loadAudioIntoPlugin(a, t, path)
#endif
#if GL_GROUP_plasma
         || plasma::loadAudioIntoPlugin(a, t, path, subTarget)
#endif
#if GL_GROUP_scribe
         || scribe::loadAudioIntoPlugin(a, t, path)
#endif
      ;
}

#if GL_GROUP_platter
bool claimMidi(App& a, const std::string& device) { return platter::claimMidi(a, device); }
bool recordsWithTransport(App& a) { return platter::recordsWithTransport(a); }
#else
bool claimMidi(App&, const std::string&) { return false; }
bool recordsWithTransport(App&) { return false; }
#endif

#if GL_GROUP_edison
bool openAudioEditor(App& a, const std::string& path, ObjectId channel, ObjectId clip) {
  clipeditor::paneShowsLoupe();  // asked for Loupe: the pane shows it, not the clip editor
  return edison::openAudioEditor(a, path, channel, clip);
}
void closeAudioEditorWindows(App& a) { edison::closeOwnWindows(a); }

bool openFileInLoupe(App& a, const std::string& path) {
  clipeditor::paneShowsLoupe();
  return edison::openFileInLoupe(a, path);
}

bool claimEffectEditor(App& a, const PluginTarget& t) { return edison::claimEffectEditor(a, t); }
void drawLoupeBody(App& a, float w, float h) { edison::drawPanelBody(a, ImVec2(w, h)); }
void loupePreferredWindowSize(App& a, float extraW, float extraH, float workW, float workH, float& outW, float& outH, bool& forceApply) {
  edison::preferredWindowSize(a, extraW, extraH, ImVec2(workW, workH), outW, outH, forceApply);
}
void rememberLoupeWindowSize(App& a, float w, float h) { edison::rememberWindowSize(a, w, h); }
void drawLoupeSizeMenu(App& a) { edison::drawSizeMenu(a); }
bool showInLoupePanel(App& a, const PluginTarget& t) { return edison::showInPanel(a, t); }
int armAudioEditorRecording(App& a, ObjectId track) { return edison::armTransportRecording(a, track); }
#else
bool openAudioEditor(App&, const std::string&, ObjectId, ObjectId) { return false; }
void closeAudioEditorWindows(App&) {}
bool openFileInLoupe(App&, const std::string&) { return false; }
bool claimEffectEditor(App&, const PluginTarget&) { return false; }
void drawLoupeBody(App&, float, float) {}
void loupePreferredWindowSize(App&, float, float, float, float, float&, float&, bool&) {}
void rememberLoupeWindowSize(App&, float, float) {}
void drawLoupeSizeMenu(App&) {}
bool showInLoupePanel(App&, const PluginTarget&) { return false; }
int armAudioEditorRecording(App&, ObjectId) { return 0; }
#endif

bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args) {
  (void)a, (void)cmd, (void)args;
  return false
#if GL_GROUP_edison
         || edison::dockDevCommand(a, cmd, args)
#endif
#if GL_GROUP_modulation
         || modulation::junctionDevCommand(a, cmd, args) || modulation::noteFxDevCommand(a, cmd, args)
#endif
#if GL_GROUP_chater
         || chater::devCommand(a, cmd, args)
#endif
#if GL_GROUP_samplers
         || samplers::patchPlayerDevCommand(a, cmd, args)
#endif
#if GL_GROUP_terrace
         || terrace::devCommand(a, cmd, args)
#endif
#if GL_GROUP_scribe
         || scribe::devCommand(a, cmd, args)
#endif
#if GL_GROUP_utility
         || utility::notesDevCommand(a, cmd, args)  // c080: notes editor checks
#endif
#if GL_GROUP_trackerpack
         || trackerpack::devCommand(a, cmd, args)  // K-467: the Tracker Sampler's plugin window
#endif
      ;
}

}  // namespace gl::packs
