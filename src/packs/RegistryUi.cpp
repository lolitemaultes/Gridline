// Gridline — plugin pack registry (editor side).
#include "PacksUi.h"
#include "../app/ClipEditor.h"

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
void closeStandaloneWindows();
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
}  // namespace gl::packs::plasma

#define GL_PACK_LIST X(synths) X(samplers) X(spacefx) X(spectral) X(dynamics) X(modulation) X(models) X(utility) X(creative) X(edison) X(flexpack) X(tideline) X(seltmann) X(plasma) X(mini) X(platter) X(trackerpack) X(chater) X(terrace) X(autox) X(scribe)

namespace gl::packs {

bool drawEditor(App& a, const PluginTarget& t, float width) {
#define X(P) \
  if (P::drawEditor(a, t, width)) return true;
  GL_PACK_LIST
#undef X
  return false;
}

void drawWindows(App& a) {
  edison::drawWindows(a);
  platter::tick(a);  // J-150: decks (controller values, cues, takes, LEDs)
  synths::tickPictureLoads(a);  // J-184: Pixel Tone pictures decoded in the background
  seltmann::tick(a);  // J-218: recording into Seltmann (also while its editor is hidden)
  modulation::tickVoltage(a);  // K-170: voltage calibration and clock follow
  scribe::drawWindows(a);       // K-84: the Scribe service's tick and the clip windows
  modulation::drawNoteFxWindows(a);  // round 22: note processors in their own window
}

bool loadPicture(App& a, const PluginTarget& t, const std::string& path) { return synths::loadPicture(a, t, path); }

bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path, const std::string& title, int subTarget) {
  return seltmann::sui::loadAudioIntoPlugin(a, t, path, title) || platter::pv::loadAudioIntoPlugin(a, t, path, subTarget) ||
         edison::loadAudioIntoPlugin(a, t, path) || spacefx::loadAudioIntoPlugin(a, t, path) ||
         spectral::loadAudioIntoPlugin(a, t, path) || models::loadAudioIntoPlugin(a, t, path) ||
         samplers::loadAudioIntoPlugin(a, t, path, subTarget) || trackerpack::loadAudioIntoPlugin(a, t, path) ||
         plasma::loadAudioIntoPlugin(a, t, path, subTarget) || scribe::loadAudioIntoPlugin(a, t, path);
}

bool claimMidi(App& a, const std::string& device) { return platter::claimMidi(a, device); }

bool recordsWithTransport(App& a) { return platter::recordsWithTransport(a); }

bool openAudioEditor(App& a, const std::string& path, ObjectId channel, ObjectId clip) {
  clipeditor::paneShowsLoupe();  // asked for Loupe: the pane shows it, not the clip editor
  return edison::openAudioEditor(a, path, channel, clip);
}
void closeAudioEditorWindows(App& a) { edison::closeOwnWindows(a); }

bool openFileInLoupe(App& a, const std::string& path) {
  clipeditor::paneShowsLoupe();
  return edison::openFileInLoupe(a, path);
}

void closeAudioEditorSampleWindows() { edison::closeStandaloneWindows(); }

bool claimEffectEditor(App& a, const PluginTarget& t) { return edison::claimEffectEditor(a, t); }
void drawLoupeBody(App& a, float w, float h) { edison::drawPanelBody(a, ImVec2(w, h)); }
void loupePreferredWindowSize(App& a, float extraW, float extraH, float workW, float workH, float& outW, float& outH, bool& forceApply) {
  edison::preferredWindowSize(a, extraW, extraH, ImVec2(workW, workH), outW, outH, forceApply);
}
void rememberLoupeWindowSize(App& a, float w, float h) { edison::rememberWindowSize(a, w, h); }
void drawLoupeSizeMenu(App& a) { edison::drawSizeMenu(a); }
bool showInLoupePanel(App& a, const PluginTarget& t) { return edison::showInPanel(a, t); }

bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args) {
  return edison::dockDevCommand(a, cmd, args) || modulation::junctionDevCommand(a, cmd, args) || modulation::noteFxDevCommand(a, cmd, args) ||
         chater::devCommand(a, cmd, args) ||
         samplers::patchPlayerDevCommand(a, cmd, args) || terrace::devCommand(a, cmd, args) || scribe::devCommand(a, cmd, args) ||
         utility::notesDevCommand(a, cmd, args) ||  // c080: notes editor checks
         trackerpack::devCommand(a, cmd, args);     // K-467: the Tracker Sampler's plugin window
}

int armAudioEditorRecording(App& a, ObjectId track) { return edison::armTransportRecording(a, track); }

}  // namespace gl::packs
