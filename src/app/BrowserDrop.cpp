// Gridline — browser content in the app: content index, drag & drop of
// browser files, double-click actions and tempo-synced preview (BrowserUi.h).
#include <algorithm>
#include "../core/PowerSource.h"
#include "../core/MixerOps.h"
#include "../core/EffectSlots.h"
#include "../core/ClipLock.h"
#include "../core/ThreadName.h"
#include <iterator>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <map>
#include <thread>
#include <mutex>
#include <set>
#include <sstream>
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/Json.h"
#include "../core/LayerRack.h"
#include "../core/TrackModes.h"
#include "../core/I18n.h"
#include "../core/Meter.h"
#include "../core/MidiFile.h"
#include "../core/MidiImport.h"
#include "../core/MenuParity.h"
#include "../core/PluginParams.h"
#include "../core/PluginStandIn.h"
#include "../core/Presets.h"
#include "../core/Platform.h"
#include "../host/HostedPlugins.h"
#include "../host/PresetFormats.h"
#include "../packs/plasma/plasma.h"
#include "../core/SoundAnalysis.h"
#include "../core/SoundLibraries.h"
#include "../core/flp/Flp.h"
#include "../core/flp/FlpPresets.h"
#include "../engine/LoopFile.h"
#include "../engine/LoopImport.h"
#include "../engine/ClipToSampler.h"
#include "CacheUi.h"
#include "../engine/pitch/Kernel.h"
#include "../packs/Packs.h"
#include "../packs/PacksUi.h"
#include "../packs/samplers/patchplayer.h"
#include "../packs/samplers/samplers.h"
#include "../packs/scribe/scribe.h"
#include "../packs/scribe/scribe_ui.h"
#include "../core/HeldFeatures.h"
#include "App.h"
#include "BrowserUi.h"
#include "ExportUi.h"
#include "LayoutPresets.h"
#include "TrackerPages.h"
#include "../packs/tracker/tracker.h"
#include "../core/TrackerGrid.h"
#include "SystemMenu.h"
#include "../core/RemoteFs.h"
#include "../core/ProjectFiles.h"
#include "../core/HydrogenKit.h"
#include "../core/BrowserTabs.h"
#include "CollabUi.h"
#include "DrumKitUi.h"
#include "ExternalDragUi.h"
#include "PluginUI.h"
#include "Theme.h"
#include "Widgets.h"
#include "PreviewPlayer.h"
#include "../core/SafeFs.h"
#include "../core/ClampSafe.h"
#include "../packs/modulation/modulation_ui.h"

namespace gl::browserui {

namespace fs = std::filesystem;
using browse::DropAction;
using browse::DropItem;
using browse::DropTarget;
using browse::Kind;

// ------------------------------------------------------------------ index

browse::Index& index() {
  static browse::Index ix;
  return ix;
}

std::string flDataDir() {
  static std::string dir = [] {
    std::string base = flp::defaultFactoryData();
    std::error_code ec;
    if (!base.empty() && fs::is_directory(fs::path(base) / "Data" / "Patches", ec)) return (fs::path(base) / "Data").string();
    return std::string();
  }();
  return dir;
}

std::string contentDir(App& a, const char* name) { return (fs::path(a.configDir()) / name).string(); }

namespace {
bool indexStarted = false;

// K-333: the patch an SF2 file (its first patch) or one of its patch rows ("<file>#patch=<bank>:<program>")
// stands for, with the patch's name. False for anything else, or a file that cannot be read.
bool patchRefFor(const std::string& item, packs::samplers::PatchRef& out) {
  namespace sm = packs::samplers;
  std::string file;
  int bank = 0, program = 0;
  const bool one = browse::splitPatchItem(item, file, bank, program);
  if (!one) file = item;
  if (!sm::isSoundFontPath(file)) return false;
  auto f = sm::loadSf2(file);
  if (!f || f->presets.empty()) return false;
  const int i = one ? sm::sf2NearestPreset(*f, bank, program) : 0;
  const auto& p = f->presets[static_cast<size_t>(std::max(0, i))];
  out = sm::PatchRef{file, p.bank, p.program, p.name};
  return true;
}

// K-144: a browser click on an .sfz / .sf2 plays a note of it. The map loads and renders on a
// worker (big maps take a while); the frame loop hands the result to the preview player.
struct InstrumentPreview {
  std::mutex mu;
  std::string want;   // the latest click
  uint64_t wantAsk = 0;  // K-612: its request (AudioEngine::askPreview)
  SamplePtr ready;    // rendered, not yet played
  std::string done;   // the click `ready` is for (null `ready`: no note came of it); empty: nothing to hand over
  uint64_t doneAsk = 0;
  std::string from;  // where the latest click was
  bool busy = false;
};
InstrumentPreview& instrumentPreview() {
  static InstrumentPreview p;
  return p;
}
SamplePtr renderInstrumentNote(const std::string& path) {
  // K-333: an SF2 file or one of its patches plays on a Patch Player (the file's first patch).
  packs::samplers::PatchRef pr;
  const bool patch = patchRefFor(path, pr);
  const std::string type = patch ? packs::samplers::kPatchPlayerType : "gl.multisampler";
  PluginState st = defaultPluginState(type);
  if (patch) packs::samplers::setPatch(st, pr.path, pr.bank, pr.program, pr.name);
  else st.data = path;
  ChannelAux aux;
  packs::prepareAux(st, aux);
  std::unique_ptr<Generator> g = packs::createGenerator(type);
  if (!g) return nullptr;
  ProcessContext ctx;
  ctx.sampleRate = 44100;
  ctx.tempo = 120;
  const size_t total = 44100 * 2, held = 44100 * 6 / 5;
  auto s = std::make_shared<Sample>();
  s->path = path;
  s->sampleRate = 44100;
  s->left.assign(total, 0.0f);
  s->right.assign(total, 0.0f);
  g->noteOn(1, patch && pr.bank >= 120 ? 38 : 60, 0.8f, 0);  // a drum kit: a snare
  for (size_t p = 0; p < total; p += 512) {
    if (p >= held && p < held + 512) g->noteOff(1, 0);
    const int n = static_cast<int>(std::min<size_t>(512, total - p));
    g->process(st, aux, ctx, s->left.data() + p, s->right.data() + p, n);
  }
  float peak = 0;
  for (size_t i = 0; i < total; ++i) peak = std::max({peak, std::fabs(s->left[i]), std::fabs(s->right[i])});
  return peak > 1e-5f ? s : nullptr;
}
}  // namespace
void previewInstrument(const std::string& path, uint64_t ask, const std::string& from) {
  InstrumentPreview& p = instrumentPreview();
  std::lock_guard<std::mutex> lk(p.mu);
  p.from = from;
  p.want = path;
  p.wantAsk = ask;
  if (p.busy) return;  // the worker picks the latest click up when it is done
  p.busy = true;
  std::thread([] { gl::threads::setName("gl-inst-preview");
    InstrumentPreview& q = instrumentPreview();
    for (;;) {
      std::string path;
      uint64_t ask = 0;
      {
        std::lock_guard<std::mutex> lk(q.mu);
        path = q.want;
        ask = q.wantAsk;
        q.want.clear();
        if (path.empty()) {
          q.busy = false;
          return;
        }
      }
      SamplePtr s = renderInstrumentNote(path);
      std::lock_guard<std::mutex> lk(q.mu);
      q.ready = s;
      q.done = path;
      q.doneAsk = ask;
    }
  }).detach();
}
namespace {
void tickInstrumentPreview(App& a) {
  InstrumentPreview& p = instrumentPreview();
  SamplePtr s;
  std::string done, from;
  uint64_t ask = 0;
  {
    std::lock_guard<std::mutex> lk(p.mu);
    from = p.from;
    s = std::move(p.ready);
    p.ready.reset();
    done.swap(p.done);
    ask = p.doneAsk;
  }
  if (done.empty() || !a.engine.previewAsked(ask)) return;  // K-612: something newer was started, or Stop pressed
  if (s) return a.engine.preview(s, AudioEngine::PreviewOptions{}, PreviewInfo{from, done, kNoId});  // (Pitch and Speed reach it)
  preview::failed(a, ask);
  a.notify(std::string(i18n::tr("No note to preview in ")) + fs::path(done).filename().string(), true);
}

}  // namespace

// GitHub #66: what the index walks: Gridline's own content (presets and the folders it fills) and the
// folders the user added (browser folders, folder tabs). Another program's shipped content is listed
// in the browser's tree as it is opened, but it is walked and analysed only once the user adds it.
std::vector<std::pair<std::string, bool>> indexRoots(App& a) {
  std::vector<std::pair<std::string, bool>> roots;
  roots.push_back({presetRoot(a.configDir()), false});
  for (const char* d : {"Recorded", "Rendered", "Sliced audio", "Edited audio", "Seltmann loops", "Clipboard files"}) roots.push_back({contentDir(a, d), true});
  // User folders: only those added in the browser (never the default guesses).
  std::ifstream in(fs::path(a.configDir()) / "browser-folders.txt");
  for (std::string l; std::getline(in, l);)
    if (!l.empty()) roots.push_back({l, true});
  // GitHub #74: the folders the user keeps as browser tabs (or Clips / Smooth places).
  std::ifstream tin(fs::path(a.configDir()) / "browser-tabs.txt", std::ios::binary);
  if (tin) {
    const std::string text((std::istreambuf_iterator<char>(tin)), std::istreambuf_iterator<char>());
    for (const std::string& f : browse::folderTabPaths(browse::tabsFromText(text)))
      if (std::none_of(roots.begin(), roots.end(), [&](const std::pair<std::string, bool>& r) { return r.first == f; })) roots.push_back({f, true});
  }
  return roots;
}

namespace {
browse::HiddenFolders quietDirs;  // (the same list of folders, for another purpose)
fs::path quietFile(App& a) { return fs::path(a.configDir()) / "browser-quiet.txt"; }
browse::HiddenFolders& quietFolders(App& a) {
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    std::ifstream in(quietFile(a), std::ios::binary);
    if (in) quietDirs = browse::HiddenFolders::fromText(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
  }
  return quietDirs;
}
void saveQuiet(App& a) {
  std::error_code ec;
  fs::create_directories(a.configDir(), ec);
  std::ofstream(quietFile(a), std::ios::binary | std::ios::trunc) << quietDirs.toText();
}
void applyListening(App& a) {
  browse::Index::Listening l;
  l.on = a.settings.getBool("browser.listen");
  l.quiet = quietFolders(a);
  l.mayUsePower = [] { return !platform::onBattery(); };
  index().setListening(l);
}
}  // namespace

void setListening(App& a, bool on) {
  a.settings.set("browser.listen", on);
  refreshIndex(a);
}
bool listensTo(App& a, const std::string& folder) { return !quietFolders(a).covers(folder); }
void setListensTo(App& a, const std::string& folder, bool on) {
  if (on ? quietFolders(a).show(folder) : quietFolders(a).hide(folder)) {
    saveQuiet(a);
    refreshIndex(a);
  }
}
void quietFolderMoved(App& a, const std::string& from, const std::string& to) {
  if (quietFolders(a).moved(from, to)) saveQuiet(a);
}

void listenMenuItem(App& a, const std::string& folder) {
  static bool heard = false, inside = false;
  if (ImGui::IsWindowAppearing()) {  // (the folders are read from their files: once per opening)
    heard = false;
    for (const auto& [root, listen] : indexRoots(a)) heard = heard || (listen && (root == folder || folder.rfind((fs::path(root) / "").string(), 0) == 0));
    const std::string by = quietFolders(a).coveringFolder(folder);
    inside = !by.empty() && by != browse::HiddenFolders::normalise(folder);
  }
  if (!heard || remotefs::isRemote(folder)) return;
  const bool on = listensTo(a, folder);
  if (ImGui::MenuItem(i18n::tr("Analyse this folder"), nullptr, on, !inside)) setListensTo(a, folder, !on);
  ui::Hint(inside ? "Off for a folder around this one"
                  : "Gridline analyses the sounds in the background to find their kind, tempo, key and what they are like. Off: they are only listed");
}

namespace {
std::string digits(size_t n) {  // 12,345
  std::string s = std::to_string(n);
  for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
  return s;
}
}  // namespace

std::string libraryText(const browse::Index::Status& st) {
  char b[160];
  std::snprintf(b, sizeof b, i18n::tr("%s of %s sounds analysed"), digits(st.analysed).c_str(), digits(st.audio - st.quiet).c_str());
  std::string line = b;
  if (st.waiting && !st.off) {
    const char* why = st.onBattery ? i18n::tr("waits for mains power") : st.held ? i18n::tr("paused while you play") : st.busy ? i18n::tr("analysing now") : "";
    if (*why) line += std::string("  \xC2\xB7  ") + why;
  }
  return line;
}

void librarySettings(App& a) {
  const auto& P = theme::pal();
  static browse::Index::Status st;
  static double at = -10;
  if (a.now - at > 0.5) at = a.now, st = index().status();
  const auto label = [&](const char* text) { ui::FormLabelFit(i18n::tr(text), 168.0f, P.textDim); };
  ui::BeginSection(i18n::tr("SAMPLE LIBRARY"));
  label("Library");
  {
    ImGui::PushTextWrapPos(0);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::vec(P.text), "%s", libraryText(st).c_str());
    if (st.capReached) {
      char b[160];
      std::snprintf(b, sizeof b, i18n::tr("The library is full: the first %s files are in it."), digits(browse::Index::kMaxFiles).c_str());
      label("");
      ImGui::TextColored(theme::vec(P.textDim), "%s", b);
    }
    ImGui::PopTextWrapPos();
  }
  label("Analysis");
  bool on = a.settings.getBool("browser.listen");
  if (ImGui::Checkbox(i18n::tr("Analyse the sample folders"), &on)) setListening(a, on), at = -10;
  ui::Hint("Gridline analyses the sounds in the background to find their kind, tempo, key and what they are like. Off: they are only listed");
  label("");
  if (ui::TextButton(i18n::tr("Rebuild library..."), false, 0, "Lists and analyses every sound again")) {
    a.confirm.open = true;
    a.confirm.title = i18n::tr("Rebuild the sample library?");
    a.confirm.subtitle = i18n::tr("Gridline lists your sample folders and analyses every sound again, in the background. Your tags and stars stay, and nothing in the folders changes.");
    a.confirm.okLabel = i18n::N_("Rebuild");
    a.confirm.action = [&a] {
      ensureIndex(a);
      applyListening(a);
      index().setRoots(indexRoots(a));
      index().rebuild();
      at = -10;
    };
  }
  ui::EndSection();
}

void ensureIndex(App& a) {
  if (indexStarted || thumbMode()) return;
  indexStarted = true;
  browse::Index& ix = index();
  ix.setCacheFile((fs::path(a.configDir()) / "browser-index.json").string());
  ix.load();
  ix.setRoots(indexRoots(a));
  ix.setPace(indexPace());  // GitHub #66: gently, in the background
  applyListening(a);
  ix.stopAtExit();  // K-W: inside a plugin nothing calls shutdownIndex()
  ix.start();
}

void fitToSong(App& a) {
  const Tick at = a.engine.mode() == PlayMode::Song ? static_cast<Tick>(std::max(0.0, a.engine.position())) : 0;
  index().setSongContext(fit::contextAt(a.doc.song(), at));
}

namespace {
double lastPass = 0;
}

namespace {
bool librariesChecked = false;

// K-218: once, the sound libraries already on this computer are offered for the browser. Only
// known folders are checked for existence; nothing is listed or read before the user says yes.
void offerLibraries(App& a) {
  if (librariesChecked || a.confirm.open || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) return;
  librariesChecked = true;
  if (sysmenu::hiddenRun()) return;  // test and capture runs never ask
  const std::vector<soundlib::Library> libs = soundlib::toOffer(a.configDir(), platform::homeDir());
  if (libs.empty()) return;
  soundlib::answer(a.configDir(), libs, false);  // asked once, whatever the answer
  std::string names;
  for (const auto& l : libs) {
    if (names.find(l.name) != std::string::npos) continue;
    names += (names.empty() ? "" : ", ") + l.name;
  }
  a.confirm.title = i18n::tr("Add the sound libraries on this computer?");
  a.confirm.subtitle = std::string(i18n::tr("Found: ")) + names + ". " +
                       i18n::tr("The browser lists them and finds their tempo, key and sound kind in the background. You can remove them from the browser later.");
  a.confirm.okLabel = i18n::tr("Add");
  const std::string cfg = a.configDir();
  a.confirm.action = [&a, libs, cfg] {
    for (const auto& l : libs) addBrowserFolder(a, l.path);
    soundlib::answer(cfg, libs, true);
    refreshIndex(a);
  };
  a.confirm.open = true;
}
}  // namespace

browse::Index::Pace indexPace() {
  browse::Index::Pace p;
  p.filesPerSec = 12;  // analysed files a second at most
  p.walkPerSec = 4000;  // folder entries a second at most
  p.share = 0.25;       // a quarter of one core at most, at background priority
  return p;
}

void holdIndexWhileBusy(App& a) {
  if (!indexStarted) return;
  // GitHub #66: the song playing or recording, or a mouse button held (a drag, a knob turned): the
  // index waits for a moment after it, renewed each frame.
  if (a.engine.playing() || ImGui::IsAnyMouseDown()) index().holdFor(1.0);
  // K-478 B5: also while the sound engine has been over 60 % busy for two seconds (an instrument played live, say).
  static double busySince = -1;
  if (a.engine.cpuLoad() <= 0.6f) busySince = -1;
  else if (busySince < 0) busySince = a.now;
  else if (a.now - busySince > 2.0) index().holdFor(3.0);
}

void tickIndex(App& a) {
  tickInstrumentPreview(a);
  if (indexStarted) offerLibraries(a);
  if (!indexStarted || index().busy()) return;
  if (lastPass <= 0) lastPass = a.now;
  if (a.now - lastPass > 240.0) {
    lastPass = a.now;
    refreshIndex(a);
  }
}

void shutdownIndex() {
  if (indexStarted) index().stop();
}

void refreshIndex(App& a) {
  if (!indexStarted) return ensureIndex(a);
  index().setRoots(indexRoots(a));
  applyListening(a);
  index().start();
}

// ------------------------------------------------------------- drop items

namespace {

struct Decoded {
  DropItem item;
  PluginState state;
  ChainPreset chain;
  Json layer;  // K-169: a layer preset
  std::string name;
  std::string notice;  // K-399: user notice (e.g. loaded installed Serum 2 / Plasma stand-in)
  bool ok = false;
  std::string error;
};

// Library preset (.json): its plugin type; FL preset (.fst): decoded; hosted preset formats decoded.
const Decoded& decodeItem(const std::string& path) {
  static std::map<std::string, Decoded> cache;
  static uint64_t cachedGen = ~uint64_t(0);
  const uint64_t curGen = host::hostedClassesGeneration();
  if (curGen != cachedGen) {
    cache.clear();
    cachedGen = curGen;
  }
  auto it = cache.find(path);
  if (it != cache.end()) return it->second;
  if (cache.size() > 96) cache.clear();
  Decoded d;
  d.item.kind = browse::kindOf(path);
  d.name = fs::path(path).stem().string();
  if (d.item.kind == Kind::Preset && isForeignPresetFile(path)) {
    std::string ext = fs::u8path(path).extension().string();
    for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (ext == ".plasmapreset") {
      d.item.pluginType = packs::plasma::kType;
      if (const PluginInfo* info = findPlugin(d.item.pluginType)) {
        d.item.pluginKind = info->kind;
        d.ok = loadPreset(path, d.item.pluginType, d.state);
      }
      if (!d.ok) d.item.kind = Kind::Other, d.error = "Cannot read this Plasma preset";
    } else if (ext == ".vital" || ext == ".vitalbank") {  // K-427: Vital presets and banks open in Plasma
      d.item.pluginType = packs::plasma::kType;
      if (const PluginInfo* info = findPlugin(d.item.pluginType)) {
        d.item.pluginKind = info->kind;
        d.ok = loadPreset(path, d.item.pluginType, d.state);
      }
      if (!d.ok) d.item.kind = Kind::Other, d.error = "Not a preset Plasma can open";
    } else if (packs::resolveSerumPreset(path, d.state, &d.notice)) {  // K-484: through the registry
      // K-399: Serum / Serum 2 preset prefers installed Serum / Serum 2, falling back to Plasma only when absent.
      d.item.pluginType = d.state.type;
      if (const PluginInfo* info = findPlugin(d.item.pluginType)) {
        d.item.pluginKind = info->kind;
        d.ok = true;
      }
    } else if (ext == ".fxp") {
      // K-396: non-Serum .fxp preset for an installed hosted plugin.
      host::presets::Decoded dec;
      if (host::presets::decodeFile(path, dec) && !dec.pluginType.empty() && findPlugin(dec.pluginType)) {
        std::string pname;
        if (host::presets::importForPlugin(path, dec.pluginType, d.state, &pname)) {
          d.item.pluginType = d.state.type;
          d.item.pluginKind = findPlugin(d.state.type)->kind;
          if (!pname.empty()) d.name = pname;
          d.ok = true;
        }
      }
      if (!d.ok) d.item.kind = Kind::Other, d.error = "No installed plugin matches this preset";
    } else {
      d.item.kind = Kind::Other, d.error = "Not a preset Gridline can open";
    }
  } else if (d.item.kind == Kind::Preset && host::presets::isPluginPresetExtension(path)) {
    // K-396: .fxb, .vstpreset, .aupreset, .clap-preset / .clappreset
    host::presets::Decoded dec;
    if (host::presets::decodeFile(path, dec)) {
      std::string matchType = dec.pluginType;
      if (!matchType.empty() && findPlugin(matchType)) {
        std::string pname;
        if (host::presets::importForPlugin(path, matchType, d.state, &pname)) {
          d.item.pluginType = d.state.type;
          d.item.pluginKind = findPlugin(d.state.type)->kind;
          if (!pname.empty()) d.name = pname;
          d.ok = true;
        }
      }
      if (!d.ok) d.item.kind = Kind::Other, d.error = dec.error.empty() ? "Drop onto the matching hosted plugin window" : dec.error;
    } else {
      d.item.kind = Kind::Other, d.error = dec.error.empty() ? "Cannot read plugin preset" : dec.error;
    }
  } else if (d.item.kind == Kind::Preset) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    Json j;
    if (jsonParse(ss.str(), j)) {
      d.item.pluginType = j.text("type");
      if (const PluginInfo* info = findPlugin(d.item.pluginType)) {
        d.item.pluginKind = info->kind;
        d.ok = loadPreset(path, d.item.pluginType, d.state);
      }
    }
    if (!d.ok) d.item.kind = Kind::Other, d.error = "Unknown preset";
  } else if (d.item.kind == Kind::Layer) {  // K-169
    d.ok = layer::readPreset(path, d.layer, &d.error);
    if (!d.ok) d.item.kind = Kind::Other;
  } else if (d.item.kind == Kind::Chain) {
    d.ok = loadChain(path, d.chain);
    if (!d.ok) d.item.kind = Kind::Other;
  } else if (d.item.kind == Kind::Fst) {
    flp::PresetResult r;
    if (flp::importFlPreset(path, r, flp::defaultFactoryData())) {
      if (r.kind == flp::PresetResult::Plugin && findPlugin(r.state.type)) {
        d.item.kind = Kind::Preset;
        d.item.pluginType = r.state.type;
        d.item.pluginKind = findPlugin(r.state.type)->kind;
        d.state = r.state;
        d.ok = true;
      } else if (r.kind == flp::PresetResult::Chain) {
        d.item.kind = Kind::Chain;
        d.chain = r.chain;
        d.ok = true;
      } else {
        d.item.kind = Kind::Other;
        d.error = "No Gridline equivalent for this preset";
      }
    } else {
      d.item.kind = Kind::Other;
      d.error = r.error.empty() ? "Cannot read this FL Studio preset" : r.error;
      if (!r.unmapped.empty()) d.error = "No Gridline equivalent for " + r.unmapped.front();
    }
  } else if (d.item.kind == Kind::Other && hydrogen::isKitFolder(path)) {  // K-162: a drum kit's folder
    d.item.kind = Kind::DrumKit;
    d.name = fs::path(path).filename().string();
    d.ok = true;
  } else if (d.item.kind == Kind::Instrument && browse::playsOnPatchPlayer(path)) {  // K-333: an SF2 file or one of its patches
    d.item.pluginType = browse::kPatchPlayerItem;
    std::string file;
    int bank = 0, program = 0;
    if (browse::splitPatchItem(path, file, bank, program)) d.name = fs::path(file).stem().string();
    d.ok = true;
  } else {
    d.ok = browse::listable(d.item.kind);
  }
  return cache.emplace(path, std::move(d)).first->second;
}

// Plugin shown by a plugin window / in a mixer slot.
const PluginInfo* targetInfo(App& a, DropTarget target, const DropPlace& place) {
  const Song& s = a.doc.song();
  if (target == DropTarget::PluginWindow) return PluginTarget{place.owner, place.pluginSlot}.info(s);
  if (target == DropTarget::Rack && place.channel != kNoId) return PluginTarget{place.channel, -1}.info(s);  // J-75: a channel row
  if (target == DropTarget::MixerSlot)
    if (const MixerTrack* m = s.mixerTrack(place.mixer); m && place.slot >= 0 && place.slot < static_cast<int>(m->slots.size()))
      return findPlugin(m->slots[static_cast<size_t>(place.slot)].plugin.type);
  return nullptr;
}

// Whether the target plugin takes a dropped sample (J-97): channel rows only
// for the sample players, plugin windows for every plugin holding a sample.
bool takesSample(DropTarget target, const PluginInfo* ti) {
  if (!ti) return false;
  if (target == DropTarget::Rack) return xdrop::rowTakesSample(ti->type);
  if (target == DropTarget::PluginWindow) return xdrop::sampleSlot(ti->type) != xdrop::SampleSlot::None;
  return ti->usesSample;
}

// Convolver: the impulse source is the "File" choice (the default is a generated space).
void useFileSource(PluginState& st) {
  if (st.type != "gl.convolver") return;
  if (const PluginInfo* ci = findPlugin(st.type))
    for (size_t i = 0; i < ci->params.size() && i < st.params.size(); ++i)
      if (ci->params[i].kind == ParamKind::Choice)
        for (size_t c = 0; c < ci->params[i].choices.size(); ++c)
          if (ci->params[i].choices[c] == "File") st.params[i] = static_cast<float>(c);
}

int freeSlot(const MixerTrack& m) { return fxslots::firstFree(m, true); }  // K-525: a full track grows (up to 50)

ObjectId mixerOf(App& a, const DropPlace& place) {
  if (place.mixer != kNoId) return place.mixer;
  if (a.selMixer != kNoId) return a.selMixer;
  return a.doc.song().mixer.empty() ? kNoId : a.doc.song().mixer.front().id;
}

std::string payloadPath(const ImGuiPayload* pl) {
  return pl && pl->Data ? std::string(static_cast<const char*>(pl->Data), static_cast<size_t>(pl->DataSize)) : std::string();
}

// J-97: replaces channel `ch`'s content in one undo step: its instrument
// (`type`; FL "Replace"), optionally with a preset's state and / or a sample.
// Routing, volume, pan, colour, steps and notes stay (they belong to the
// channel, not its instrument). The channel takes `newName` only when its old
// name was automatic (channelNameIsAutomatic).
bool replaceChannel(App& a, ObjectId ch, const std::string& type, const PluginState* preset, const std::string& sample, const std::string& newName,
                    const std::string& label) {
  const Channel* c = a.doc.song().channel(ch);
  if (!c || !findPlugin(type)) return false;
  const bool rename = !newName.empty() && newName != c->name && channelNameIsAutomatic(*c);  // J-213: the rule the core replace uses
  const bool newType = c->plugin.type != type;
  a.doc.beginGroup(label);
  bool ok = !newType || a.doc.setChannelPlugin(ch, type);
  if (ok && (preset || !sample.empty() || rename))
    ok = a.doc.editChannel(ch, label, [&](Channel& x) {
      if (preset) {
        const std::string keep = x.plugin.data;
        x.plugin = *preset;
        if (x.plugin.data.empty()) x.plugin.data = keep;  // presets without their own data keep the sample
      }
      if (!sample.empty()) {
        const std::string before = x.plugin.data;
        x.plugin.data = xdrop::withSample(x.plugin.type, x.plugin.data, sample);
        if (x.plugin.type == packs::scribe::kType && x.plugin.data != before) x.plugin.model.clear();  // 0.8.0: new audio, its notes found afresh
      }
      if (rename) x.name = newName;
    });
  a.doc.endGroup();
  return ok;
}

// Adds a channel (instrument `type`, optional sample) at channel index `at`
// (< 0: after the selected channel, as the add-channel button does).
ObjectId addChannelAt(App& a, const std::string& type, const std::string& sample, int at) {
  a.doc.beginGroup("add channel");
  const ObjectId id = a.addInstrument(type, sample);
  if (id != kNoId && at >= 0) a.doc.moveChannel(id, std::min(at, static_cast<int>(a.doc.song().channels.size()) - 1));
  a.doc.endGroup();
  return id;
}

}  // namespace

bool loadChannelSample(App& a, ObjectId channel, const std::string& path, const char* label, bool keepSampleInstrument) {
  const Channel* c = a.doc.song().channel(channel);
  if (!c || path.empty()) return false;
  const bool keep = keepSampleInstrument ? xdrop::sampleSlot(c->plugin.type) != xdrop::SampleSlot::None : xdrop::rowTakesSample(c->plugin.type);
  const std::string type = keep ? c->plugin.type : std::string("gl.sampler");
  return replaceChannel(a, channel, type, nullptr, path, fs::path(path).stem().string(), label ? label : "replace sample");
}

void fileDragSource(const std::string& path, const char* label) {
  if (!ImGui::BeginDragDropSource()) return;
  const bool audio = browse::kindOf(path) == Kind::Audio;
  ImGui::SetDragDropPayload(audio ? "GL_FILE" : "GL_ITEM", path.data(), path.size());
  const std::string name = label ? std::string(label) : fs::path(path).filename().string();
  const Kind k = browse::kindOf(path);
  const ui::Icon icon = audio ? ui::Icon::Wave
                        : k == Kind::Midi || k == Kind::Score ? ui::Icon::Piano
                        : k == Kind::Chain ? ui::Icon::Mixer
                        : k == Kind::Layer ? ui::Icon::Rack  // K-169
                        : k == Kind::DrumKit ? ui::Icon::CatDrums  // K-162
                        : k == Kind::Project || k == Kind::Flp ? ui::Icon::Song
                        : k == Kind::Image                     ? ui::Icon::Paint  // J-184
                        : k == Kind::Instrument                ? ui::Icon::CatSampler  // K-144
                                                               : ui::Icon::Settings;
  ui::DragPreview(icon, name.c_str(), audio ? theme::rgb(theme::role::kPaint) : 0);
  ImGui::EndDragDropSource();
}

const char* revealText() {
#if defined(__APPLE__)
  return i18n::N_("Show in Finder");
#elif defined(_WIN32)
  return i18n::N_("Show in Explorer");
#else
  return i18n::N_("Show in Files");
#endif
}

bool revealInFileManager(App& a, const std::string& path) {
  if (path.empty() || remotefs::isRemote(path)) return false;
  std::error_code ec;
  fs::path dir = fs::u8path(path);
  if (fs::is_regular_file(dir, ec)) dir = dir.parent_path();  // a file: the folder holding it
  if (!fs::exists(dir, ec)) fs::create_directories(dir, ec);  // one of Gridline's folders, not filled yet
  const fs::path abs = fs::absolute(dir, ec);
  const std::string shown = (ec ? dir : abs).u8string();
  if (sysmenu::hiddenRun()) {  // tests and captures never open a window of another program
    std::printf("reveal: %s\n", shown.c_str());
    std::fflush(stdout);
    return true;
  }
  std::string url = "file://";
  for (unsigned char ch : (ec ? dir : abs).generic_u8string()) {
    if (std::isalnum(ch) || ch == '/' || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
      url += static_cast<char>(ch);
    } else {
      char b[4];
      std::snprintf(b, sizeof b, "%%%02X", ch);
      url += b;
    }
  }
#if defined(_WIN32)
  if (url.size() > 7 && url[7] != '/') url.insert(7, "/");  // file:///C:/...
#endif
  if (collabui::openUrl(url)) return true;
  a.notify(std::string(i18n::tr("The file manager could not be opened. The folder is")) + " " + shown, true);
  return false;
}

bool addFileToPlaylist(App& a, const std::string& path) {
  if (path.empty()) return false;
  const Song& s = a.doc.song();
  const Tick bar = std::max<Tick>(1, static_cast<Tick>(s.ppq) * 4 * std::max(1, s.timeSigNum) / std::max(1, s.timeSigDen));
  const Tick at = std::max<Tick>(0, static_cast<Tick>(a.engine.position()) / bar * bar);
  DropPlace pl;
  pl.tick = at;
  a.doc.beginGroup(i18n::tr("Add to the playlist"));
  {
    int track = 0;
    for (const Clip& c : s.playlist) track = std::max(track, c.track + 1);
    pl.track = std::min(track, std::max(0, static_cast<int>(s.tracks.size()) - 1));
    if (cliplock::locked(s, pl.track)) pl.track = cliplock::freeTrack(s, -1, at, std::numeric_limits<Tick>::max());  // K-581
  }
  const bool ok = pl.track >= 0 && dropFiles(a, {path}, DropTarget::Playlist, pl);
  a.doc.endGroup();
  if (!ok) {
    a.notify(std::string(i18n::tr("Could not add it to the playlist:")) + " " + fs::u8path(path).filename().u8string(), true);
    return false;
  }
  a.showPlaylist = true;
  char b[96];
  std::snprintf(b, sizeof b, "%s %d",
                trackerpages::active(a) ? i18n::tr("Added to the song on track")
                                        : i18n::tr("Added to the playlist on track"),
                pl.track + 1);
  a.notify(b);
  return true;
}

bool addFileToRack(App& a, const std::string& path) {
  if (path.empty()) return false;
  const bool ok = dropFiles(a, {path}, DropTarget::Rack, DropPlace{});
  if (ok) a.notify(trackerpages::active(a) ? i18n::tr("Added to the steps")
                                           : i18n::tr("Added to the channel rack"));
  else a.notify(std::string(i18n::tr("Could not add it to the channel rack:")) + " " + fs::u8path(path).filename().u8string(), true);
  return ok;
}

const char* playlistAddText(const App& /*a*/) {
  return i18n::tr("Add to the playlist");  // the Tracker's menus say "song" themselves
}

const char* rackAddText(const App& /*a*/) {
  return i18n::tr("Add to the channel rack");  // the Tracker's menus say "steps" themselves
}

DropAction dropActionFor(App& a, const std::string& path, DropTarget target, const DropPlace& place) {
  const Decoded& d = decodeItem(path);
  if (!d.ok) return DropAction::None;
  const PluginInfo* ti = targetInfo(a, target, place);
  return browse::dropAction(d.item, target, ti ? ti->type : "", takesSample(target, ti));
}

// ------------------------------------------------- several files (J-75)

browse::DropItem dropItemFor(const xdrop::Item& it) {
  browse::DropItem d;
  if (it.dir) {
    d.kind = xdrop::kindOf(it);  // a folder, or a drum kit's folder (K-162)
  } else if (it.pending || it.path.empty()) {
    d.kind = xdrop::kindOf(it);
  } else {
    const Decoded& dec = decodeItem(it.path);
    d = dec.item;
    if (!dec.ok && d.kind != Kind::Other) d.kind = Kind::Other;
  }
  return d;
}

namespace {

struct HoverState {
  HoverPlan plan;
  int frame = -1;
} gHover;

// Seconds of audio files, from their headers (hover runs every frame).
double cachedSeconds(const std::string& path) {
  static std::map<std::string, double> cache;
  auto it = cache.find(path);
  if (it != cache.end()) return it->second;
  if (cache.size() > 256) cache.clear();
  double s = xdrop::audioHeaderSeconds(path);
  if (s < 0) {
    browse::FileMeta meta;
    if (index().lookup(path, meta) && meta.seconds > 0) s = meta.seconds;
  }
  return cache[path] = s;
}

std::string targetName(App& a, DropTarget target, const DropPlace& place) {
  const Song& s = a.doc.song();
  if (target == DropTarget::Rack && place.channel != kNoId)
    if (const Channel* c = s.channel(place.channel)) return c->name;
  if (target == DropTarget::PluginWindow) {
    if (place.pluginSlot < 0) {
      if (const Channel* c = s.channel(place.owner)) return c->name;
    } else if (const PluginInfo* i = PluginTarget{place.owner, place.pluginSlot}.info(s)) {
      return i->name;
    }
  }
  return "";
}

std::vector<xdrop::Item> payloadItems(const ImGuiPayload* pl) {
  if (pl->IsDataType("GL_FILES") || xdragui::ownsPayload(pl)) return xdragui::items();
  xdrop::Item it;
  it.path = payloadPath(pl);
  it.name = fs::path(it.path).filename().string();
  return {it};
}

// J-110: the file of an audio clip source dragged from the playlist picker.
// Empty (with `why`) when it is not audio or its file is not complete on disk
// yet (a take still being written: the recorder writes it when it stops).
// The file of an audio clip source channel, complete on disk (not a take still being written).
bool sourceFileItem(App& a, ObjectId channel, xdrop::Item& it, std::string& why) {
  const Channel* ch = a.doc.song().channel(channel);
  if (!ch || ch->plugin.data.empty()) return false;
  std::string path = ch->plugin.data;
  if (const size_t nl = path.find('\n'); nl != std::string::npos) path.resize(nl);
  std::error_code ec;
  const bool written = fs::is_regular_file(path, ec) && fs::file_size(path, ec) > 44 && !ec;
  if (!written || (a.audioRecSession && a.audioRecFinishing)) {
    why = i18n::tr("This recording is still being written: drop it again in a moment");
    return false;
  }
  it = xdrop::Item{};
  it.path = path;
  it.name = fs::path(path).filename().string();
  return true;
}

std::vector<xdrop::Item> clipSourceItems(App& a, const ImGuiPayload* pl, std::string& why) {
  if (!pl || !pl->Data || pl->DataSize != static_cast<int>(sizeof(ClipSrcPayload))) return {};
  ClipSrcPayload ps{};
  std::memcpy(&ps, pl->Data, sizeof ps);
  if (ps.kind != static_cast<int>(ClipKind::Audio)) return {};
  xdrop::Item it;
  if (!sourceFileItem(a, ps.id, it, why)) return {};
  return {it};
}

// The clip source a "GL_CLIPSRC" payload carries (kNoId: none, or not audio).
ObjectId clipSourceOf(const ImGuiPayload* pl) {
  if (!pl || !pl->Data || pl->DataSize != static_cast<int>(sizeof(ClipSrcPayload))) return kNoId;
  ClipSrcPayload ps{};
  std::memcpy(&ps, pl->Data, sizeof ps);
  return ps.kind == static_cast<int>(ClipKind::Audio) ? ps.id : kNoId;
}

// What a carried drop item is: an arrangement clip (its sound) or a whole clip source (the
// playlist picker's audio source: its channel's sampler as it is).
struct CarryItem {
  ObjectId clip = kNoId;
  ObjectId source = kNoId;
};

// A drop of carried items (`carry` beside `items`), as performItems.
bool performItemsCarry(App& a, const std::vector<xdrop::Item>& items, const std::vector<CarryItem>& carry, DropTarget target, const DropPlace& place,
                       const xdrop::Mods& mods);

// The carried arrangement clips as drop items (their files), with what each one is.
std::vector<xdrop::Item> carriedItems(App& a, std::vector<CarryItem>& carry, std::string& why) {
  std::vector<xdrop::Item> out;
  carry.clear();
  for (ObjectId id : carriedClips()) {
    const Clip* c = a.doc.song().clip(id);
    if (!c || c->kind != ClipKind::Audio) continue;
    const ObjectId src = c->source;
    xdrop::Item it;
    if (!sourceFileItem(a, src, it, why)) continue;
    it.name = cliptosampler::channelName(a.doc.song(), *c) + fs::path(it.path).extension().string();  // (the hint names the clip)
    out.push_back(it);
    carry.push_back(CarryItem{id, src});
  }
  return out;
}

void drawTargetHighlight(const ImRect& r) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  ImRect b = r;
  b.Expand(-1.5f);
  dl->AddRectFilled(b.Min, b.Max, theme::withAlpha(P.hot, 0.08f), theme::radiusSm());
  dl->AddRect(b.Min, b.Max, theme::withAlpha(P.hot, 0.85f), theme::radiusSm(), 0, 2.0f);
}

// 0.8.0: the Scribe a drop goes onto (its window, or its channel row's middle), else kNoId.
ObjectId scribeTarget(const App& a, DropTarget target, const DropPlace& place) {
  const ObjectId id = target == DropTarget::PluginWindow && place.pluginSlot < 0 ? place.owner : target == DropTarget::Rack ? place.channel : kNoId;
  const Channel* c = id != kNoId ? a.doc.song().channel(id) : nullptr;
  return c && c->plugin.type == packs::scribe::kType && held::scribe() ? id : kNoId;
}

// 0.8.0: the two sides of a drop on a Scribe with note edits (BrowserDrop: acceptFileDrop): "Replace the audio"
// on the left, "New Scribe with this audio" on the right; the one under the pointer lit.
// Phase B: `files` dropped (each further one a new Scribe below); a Scribe without edits (`sides` false) shows one
// zone, the whole window, with what the drop does.
void drawScribeZones(const ImRect& r, bool newSide, int files, bool sides) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  ImFont* font = ImGui::GetFont();
  const float pad = std::round(ImGui::GetFontSize() * 0.9f), gap = pad;  // (scales with the interface)
  const float fs = ImGui::GetFontSize() * 1.15f;
  const float half = sides ? std::floor((r.GetWidth() - 2 * pad - gap) * 0.5f) : std::floor(r.GetWidth() - 2 * pad);
  for (int k = 0; k < (sides ? 2 : 1); ++k) {
    const bool on = !sides || (k == 1) == newSide;
    const ImVec2 a0(std::round(r.Min.x + pad + k * (half + gap)), std::round(r.Min.y + pad));
    const ImVec2 a1(a0.x + half, std::round(r.Max.y - pad));
    dl->AddRectFilled(a0, a1, theme::withAlpha(P.hot, on ? 0.16f : 0.05f), theme::radiusSm());
    dl->AddRect(a0, a1, theme::withAlpha(P.hot, on ? 0.95f : 0.35f), theme::radiusSm(), 0, on ? 2.0f : 1.0f);
    const std::string zt = packs::scribe::dropZoneText(k == 1, files, sides);
    const char* text = zt.c_str();
    const ImVec2 ts = font->CalcTextSizeA(fs, 1e9f, 0, text);
    // the side's name on a pill in its middle (lit: the side the drop takes), readable over any editor
    const float px = std::round(fs * 0.7f), py = std::round(fs * 0.3f);
    const ImVec2 tp(std::round((a0.x + a1.x - ts.x) * 0.5f), std::round((a0.y + a1.y - ts.y) * 0.5f));
    const ImVec2 p0(tp.x - px, tp.y - py), p1(tp.x + ts.x + px, tp.y + ts.y + py);
    dl->AddRectFilled(p0, p1, on ? P.hot : theme::withAlpha(P.surface900, 0.92f), (p1.y - p0.y) * 0.5f);
    if (!on) dl->AddRect(p0, p1, theme::withAlpha(P.hot, 0.5f), (p1.y - p0.y) * 0.5f);
    dl->AddText(font, fs, tp, on ? theme::contrastText(P.hot) : P.text, text);
  }
}

}  // namespace

namespace {

bool clipStep(const xdrop::Step& st) { return st.action == DropAction::AudioClip || st.action == DropAction::MidiPatternClip; }

// K-112c (round 43): the clip grid's places for a playlist drop. On a slot the clips go down that
// track's column, one per scene; in the free column each one makes a new track, side by side.
// The hint names the scene, not the bar.
void slotPlan(App& a, const std::vector<xdrop::Item>& items, const DropPlace& place, xdrop::Plan& p) {
  int n = 0;
  bool onlyClips = true;
  for (xdrop::Step& st : p.steps) {
    if (!clipStep(st)) {
      onlyClips = false;
      continue;
    }
    st.track = place.newTracks ? place.track + n : place.track;
    st.tick = place.newTracks ? place.tick : place.tick + static_cast<Tick>(n) * place.slotTicks;
    ++n;
  }
  if (n == 0 || !onlyClips) return;
  const int scene = static_cast<int>(place.tick / place.slotTicks) + 1;
  char buf[256];
  if (place.newTracks && n == 1)
    std::snprintf(buf, sizeof buf, i18n::tr("Drop to make a new track with %s"), xdrop::displayName(items[p.steps[0].item]).c_str());
  else if (place.newTracks)
    std::snprintf(buf, sizeof buf, "%s", i18n::plural(n, "Drop to make %d new track", "Drop to make %d new tracks, one for each file").c_str());
  else if (n == 1)
    std::snprintf(buf, sizeof buf, i18n::tr("Drop to put %s in scene %d of %s"), xdrop::displayName(items[p.steps[0].item]).c_str(), scene,
                  playlistTrackName(a.doc.song(), static_cast<size_t>(std::max(place.track, 0))).c_str());
  else
    std::snprintf(buf, sizeof buf, "%s",
                  i18n::pluralf(n, "Drop to put %d clip in scenes %d to %d of %s", "Drop to put %d clips in scenes %d to %d of %s", n, scene, scene + n - 1,
                                playlistTrackName(a.doc.song(), static_cast<size_t>(std::max(place.track, 0))).c_str())
                      .c_str());
  p.label = buf;
}

}  // namespace

namespace {
struct CarryState {
  std::vector<ObjectId> clips;
  int gone = 0;
} gCarry;
struct RackArea {
  ImVec2 a, b;
  const void* win = nullptr;
  int frame = -10;
} gRackArea;
}  // namespace

void carryClips(App& a, const std::vector<ObjectId>& clips) {
  const Song& s = a.doc.song();
  std::vector<ObjectId> v;
  std::set<ObjectId> seen;
  for (ObjectId id : clips)
    if (const Clip* c = s.clip(id); c && c->kind == ClipKind::Audio && seen.insert(id).second) v.push_back(id);
  std::sort(v.begin(), v.end(), [&s](ObjectId x, ObjectId y) {  // in song order: track, then time
    const Clip *cx = s.clip(x), *cy = s.clip(y);
    return cx->track != cy->track ? cx->track < cy->track : cx->start < cy->start;
  });
  gCarry.clips = std::move(v);
  gCarry.gone = 0;
}

const std::vector<ObjectId>& carriedClips() { return gCarry.clips; }

void carryFrame(App& a) {
  if (gCarry.clips.empty()) return;
  if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    if (++gCarry.gone > 2) gCarry.clips.clear();  // (the rack takes it on the release frame)
    return;
  }
  if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceExtern)) {
    const int n = static_cast<int>(gCarry.clips.size());
    ImGui::SetDragDropPayload(kAudioClipPayload, &n, sizeof n);
    std::string label;
    if (n == 1) {
      if (const Clip* c = a.doc.song().clip(gCarry.clips.front())) label = cliptosampler::channelName(a.doc.song(), *c);
    } else {
      char buf[64];
      std::snprintf(buf, sizeof buf, "%s", i18n::plural(n, "%d audio clip", "%d audio clips").c_str());
      label = buf;
    }
    ui::DragPreview(ui::Icon::Wave, label.c_str());
    ImGui::EndDragDropSource();
  }
}

void noteRackArea(ImVec2 min, ImVec2 max, const void* rootWindow) {
  gRackArea.a = min, gRackArea.b = max, gRackArea.win = rootWindow;
  gRackArea.frame = ImGui::GetFrameCount();
}

bool overRackArea(ImVec2 m) {
  if (gRackArea.frame < ImGui::GetFrameCount() - 1) return false;
  if (m.x < gRackArea.a.x || m.x >= gRackArea.b.x || m.y < gRackArea.a.y || m.y >= gRackArea.b.y) return false;
  const ImGuiWindow* h = GImGui->HoveredWindow;  // (a rack behind another window is not under the pointer)
  return !h || h->RootWindow == gRackArea.win || h == gRackArea.win;
}

xdrop::Mods currentMods() {
  const ImGuiIO& io = ImGui::GetIO();
  xdrop::Mods m;
  m.shift = io.KeyShift;
  m.alt = io.KeyAlt;
  m.ctrl = io.KeyCtrl;
  return m;
}

xdrop::Plan planFor(App& a, const std::vector<xdrop::Item>& items, DropTarget target, const DropPlace& place, const xdrop::Mods& mods) {
  const Song& s = a.doc.song();
  xdrop::Context ctx;
  ctx.target = target;
  if (const PluginInfo* ti = targetInfo(a, target, place)) {
    ctx.targetType = ti->type;
    ctx.targetUsesSample = takesSample(target, ti);
  }
  ctx.onChannel = target == DropTarget::Rack && place.channel != kNoId;
  ctx.insertHere = target == DropTarget::Rack && place.channel == kNoId && place.insertAt >= 0;
  ctx.targetName = targetName(a, target, place);
  ctx.track = place.track;
  ctx.tick = place.tick;
  ctx.barTicks = std::max<Tick>(1, s.barTicks());
  ctx.bar = MeterMap(s).barIndex(std::max<Tick>(0, place.tick));  // K-193: bars of the meter in force
  ctx.trackCount = std::max(1, static_cast<int>(s.tracks.size()));
  ctx.fallbackLength = ctx.barTicks;
  std::vector<browse::DropItem> kinds;
  for (const xdrop::Item& it : items) {
    kinds.push_back(dropItemFor(it));
    Tick len = 0;
    if (target == DropTarget::Playlist && !it.pending && kinds.back().kind == Kind::Audio) {
      const double sec = cachedSeconds(it.path);
      browse::FileMeta meta;
      const double bpm = previewSync() ? (index().lookup(it.path, meta) && meta.bpm > 0 ? meta.bpm : browse::bpmFromName(it.name)) : 0;
      if (sec > 0) len = std::max<Tick>(1, static_cast<Tick>(std::llround(sec * (bpm > 0 ? bpm : s.tempo) / 60.0 * s.ppq)));
    }
    ctx.lengths.push_back(len);
  }
  xdrop::Plan p = xdrop::plan(items, kinds, ctx, mods);
  if (target == DropTarget::Playlist && place.slotTicks > 0) slotPlan(a, items, place, p);
  // 0.8.0: files onto a Scribe: what happens to its notes (replaced, or a new Scribe beside it), and the new
  // Scribes the further files make; refused files say why.
  const ObjectId scribeCh = scribeTarget(a, target, place);
  if (scribeCh != kNoId && p.unsupported.empty() && p.skipped.empty() && !p.steps.empty() &&
      (p.steps[0].action == DropAction::LoadSample || p.steps[0].action == DropAction::ReplaceSample) &&
      std::all_of(p.steps.begin() + 1, p.steps.end(), [](const xdrop::Step& st) { return st.action == DropAction::NewScribeChannel; }))
    p.label = packs::scribe::dropLabel(a, scribeCh, xdrop::displayName(items[p.steps[0].item]), place.newScribe && packs::scribe::dropOffersNew(a, scribeCh),
                                       static_cast<int>(p.steps.size()) - 1);
  if (scribeCh != kNoId && !p.accepted() && !items.empty()) {
    const xdrop::Item& it = items[!p.skipped.empty() ? p.skipped.front() : !p.unsupported.empty() ? p.unsupported.front() : 0];
    if (!it.pending) p.label = packs::scribe::refusedLabel(xdrop::displayName(it), it.dir || xdrop::kindOf(it) == Kind::Folder);
  }
  return p;
}

const HoverPlan* hoverPlan(DropTarget target) {
  if (gHover.frame != ImGui::GetFrameCount() || gHover.plan.target != target) return nullptr;
  return &gHover.plan;
}

bool acceptFileDrop(App& a, DropTarget target, const DropPlace& place) { return acceptFileDrop(a, target, place, nullptr); }

bool dropFiles(App& a, const std::vector<std::string>& paths, DropTarget target, const DropPlace& place) {
  std::vector<xdrop::Item> items;
  for (const std::string& p : paths) {
    xdrop::Item it;
    it.path = p;
    it.name = fs::path(p).filename().string();
    items.push_back(it);
  }
  return !items.empty() && performItems(a, items, target, place, xdrop::Mods{});
}

bool acceptFileDrop(App& a, DropTarget target, const DropPlace& place, DropFeedback* fb) {
  const ImGuiPayload* cur = ImGui::GetDragDropPayload();
  if (!cur) return false;
  // J-110: the playlist picker's audio clip sources (recordings, renders, loops)
  // load into a plugin window or onto a channel row like browser audio files.
  // A whole clip source becomes a channel anywhere on the rack too (a copy of its sampler).
  // (Only the rack's own places: the playlist picker, a Rack target too, does not take its own rows back.)
  const bool rackPlace = target == DropTarget::Rack && (place.channel != kNoId || place.insertAt >= 0 || place.append);
  const bool clipSrc = cur->IsDataType("GL_CLIPSRC") && (target == DropTarget::PluginWindow || rackPlace);
  // Arrangement audio clips carried onto the rack (carryClips).
  // 0.8.0 (Scribe phase C): and onto a Scribe's window (the clip's audio with its trims goes into that Scribe)
  const bool carried = cur->IsDataType(kAudioClipPayload) && (rackPlace || (target == DropTarget::PluginWindow && scribeTarget(a, target, place) != kNoId));
  // 0.8.0: a channel rack row dragged onto a Scribe's window: the sample that channel plays.
  const bool chanSrc = cur->IsDataType("GL_CHANNEL") && target == DropTarget::PluginWindow && scribeTarget(a, target, place) != kNoId;
  const char* type = cur->IsDataType("GL_FILE")    ? "GL_FILE"
                     : cur->IsDataType("GL_ITEM")  ? "GL_ITEM"
                     : cur->IsDataType("GL_FILES") ? "GL_FILES"
                     : clipSrc                     ? "GL_CLIPSRC"
                     : carried                     ? kAudioClipPayload
                     : chanSrc                     ? "GL_CHANNEL"
                                                   : nullptr;
  if (!type) return false;
  std::vector<xdrop::Item> items;
  std::vector<CarryItem> carry;  // (clip sources and carried clips: what each item is)
  DropPlace at = place;
  if (chanSrc) {
    ObjectId from = kNoId;
    if (cur->Data && cur->DataSize == static_cast<int>(sizeof(ObjectId))) std::memcpy(&from, cur->Data, sizeof from);
    std::string why;
    const std::string file = from != place.owner ? draggedAudioFile(a, cur, &why) : std::string();
    if (file.empty()) {
      if (from != place.owner) {  // (its own row: nothing to say)
        const std::string tip = why.empty() ? std::string(i18n::tr("This channel plays no audio file Scribe could take")) : why;
        ImGui::SetTooltip("%s", tip.c_str());
        a.setHint(tip);
        ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
      }
      return false;
    }
    xdrop::Item it;
    it.path = file;
    it.name = fs::path(file).filename().string();
    items.push_back(it);
  } else if (carried || (clipSrc && target == DropTarget::Rack)) {
    std::string why;
    if (carried) {
      items = carriedItems(a, carry, why);
    } else {
      items = clipSourceItems(a, cur, why);
      if (!items.empty()) carry.push_back(CarryItem{kNoId, clipSourceOf(cur)});
    }
    if (items.empty()) {
      if (!why.empty()) {
        ImGui::SetTooltip("%s", why.c_str());
        a.setHint(why);
        ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
      }
      return false;
    }
    // On its own source channel's row: a new channel below it (replacing that channel's sample would
    // change every clip it plays).
    for (const CarryItem& ci : carry)
      if (at.channel != kNoId && ci.source == at.channel) {
        at.insertAt = a.doc.song().channelIndex(at.channel) + 1;
        at.channel = kNoId;
        break;
      }
  } else if (clipSrc) {
    std::string why;
    items = clipSourceItems(a, cur, why);
    if (items.empty()) {
      if (!why.empty()) {
        ImGui::SetTooltip("%s", why.c_str());
        a.setHint(why);
        ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
      }
      return false;
    }
  } else {
    items = payloadItems(cur);
  }
  if (items.empty()) return false;
  // K-397: dropping preset files (.plasmapreset/.json/.serumpreset/.fxp) or preset folders onto
  // an open Plasma window imports them into Plasma's user preset folder and loads the first one.
  if (target == DropTarget::PluginWindow) {
    const PluginInfo* ti = targetInfo(a, target, place);
    if (ti && ti->type == packs::plasma::kType) {
      bool hasPlasmaDrop = false;
      bool allPlasmaFriendly = true;
      for (const xdrop::Item& it : items) {
        if (it.pending || it.path.empty()) {
          allPlasmaFriendly = false;
          continue;
        }
        if (it.dir) {
          hasPlasmaDrop = true;
          continue;
        }
        if (packs::plasma::isOpenableName(it.path)) {
          hasPlasmaDrop = true;
          continue;
        }
        allPlasmaFriendly = false;
      }
      if (hasPlasmaDrop && allPlasmaFriendly) {
        const ImRect rect = GImGui->DragDropTargetRect;
        const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(type, ImGuiDragDropFlags_AcceptNoDrawDefaultRect | ImGuiDragDropFlags_AcceptBeforeDelivery);
        if (!pl) return false;
        const char* tip = i18n::tr("Drop to import preset(s) into Plasma's preset folder and load");
        if (!pl->Delivery) {
          if (pl->Preview && (!fb || fb->highlight)) drawTargetHighlight(rect);
          if (fb) fb->hovering = true;
          ImGui::SetTooltip("%s", tip);
          a.setHint(tip);
          ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
          return false;
        }
        xdragui::markConsumed();
        std::vector<std::string> paths;
        for (const xdrop::Item& it : items)
          if (!it.path.empty()) paths.push_back(it.path);
        return packs::importDroppedPresets(a, PluginTarget{place.owner, place.pluginSlot}, paths);  // K-484: the pack's own (RegistryUi.cpp)
      }
    }
    // K-396: dropping any hosted preset format (.fxp/.fxb/.vstpreset/.aupreset/.clap-preset) onto
    // an open hosted plugin window imports it with cross-format state conversion when needed.
    if (ti && isHostedType(ti->type) && items.size() == 1 && !items[0].dir && !items[0].pending && !items[0].path.empty() &&
        host::presets::isPluginPresetExtension(items[0].path)) {
      const ImRect rect = GImGui->DragDropTargetRect;
      const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(type, ImGuiDragDropFlags_AcceptNoDrawDefaultRect | ImGuiDragDropFlags_AcceptBeforeDelivery);
      if (!pl) return false;
      const std::string tip = std::string(i18n::tr("Drop to load preset into ")) + ti->name;
      if (!pl->Delivery) {
        if (pl->Preview && (!fb || fb->highlight)) drawTargetHighlight(rect);
        if (fb) fb->hovering = true;
        ImGui::SetTooltip("%s", tip.c_str());
        a.setHint(tip);
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        return false;
      }
      xdragui::markConsumed();
      PluginState ns;
      std::string pname, err;
      if (!host::presets::importForPlugin(items[0].path, ti->type, ns, &pname, &err)) {
        a.notify(err.empty() ? std::string(i18n::tr("Could not load preset into ")) + ti->name : err, true);
        return false;
      }
      PluginTarget pt{place.owner, place.pluginSlot};
      setPluginState(a, pt, ns, "load preset");
      const std::string labelName = pname.empty() ? fs::u8path(items[0].path).stem().u8string() : pname;
      pui::presetLoaded(pt, ti->type, labelName);
      a.notify(std::string(i18n::tr("Loaded preset ")) + labelName);
      return true;
    }
  }
  const xdrop::Mods mods = currentMods();
  // 0.8.0: audio over the window of a Scribe with note edits: its left half replaces the audio, its right half
  // makes a new Scribe with it (the channel row decides its own zones, ChannelRack.cpp).
  const bool scribeWin = target == DropTarget::PluginWindow && scribeTarget(a, target, place) != kNoId;
  const bool scribeZones = scribeWin && packs::scribe::dropOffersNew(a, place.owner);
  if (scribeZones) {
    const ImRect r = GImGui->DragDropTargetRect;
    at.newScribe = ImGui::GetIO().MousePos.x >= (r.Min.x + r.Max.x) * 0.5f;
  }
  const xdrop::Plan p = planFor(a, items, target, at, mods);
  std::string label = p.label;
  if (!p.accepted()) {
    if (!label.empty()) {
      ImGui::SetTooltip("%s", label.c_str());
      a.setHint(label);
      ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
    }
    return false;
  }
  const ImRect rect = GImGui->DragDropTargetRect;
  const ImGuiPayload* pl = ImGui::AcceptDragDropPayload(type, ImGuiDragDropFlags_AcceptNoDrawDefaultRect | ImGuiDragDropFlags_AcceptBeforeDelivery);
  if (!pl) return false;
  if (!pl->Delivery) {
    // J-160: only the target that takes the drop lights up (a smaller target inside this one,
    // such as a Platter deck inside its plugin window, wins and draws its own)
    const bool zones = scribeWin && p.steps[0].action == DropAction::LoadSample;
    if (pl->Preview && (!fb || fb->highlight)) {
      if (zones) drawScribeZones(rect, at.newScribe, static_cast<int>(p.steps.size()), scribeZones);
      else drawTargetHighlight(rect);
    }
    if (fb) fb->hovering = true;
    // (a Scribe's window names what the drop does on its zones; the whole sentence goes to the hint line only,
    // so no long tooltip runs over the zones or past the window's edge)
    if (!zones) ImGui::SetTooltip("%s", label.c_str());
    a.setHint(label);
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    gHover.plan = HoverPlan{target, p, items};
    gHover.frame = ImGui::GetFrameCount();
    return false;
  }
  xdragui::markConsumed();
  if (!carry.empty()) {
    const bool done = performItemsCarry(a, items, carry, target, at, mods);
    if (carried) gCarry.clips.clear();
    return done;
  }
  return performItems(a, items, target, at, mods);
}

void pluginWindowDropTarget(App& a, const PluginTarget& t) {
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  if (!w || !ImGui::GetDragDropPayload()) return;
  const ImGuiPayload* pl = ImGui::GetDragDropPayload();
  // 0.8.0: a Scribe's window also takes a channel row (the sample that channel plays)
  const bool scribeWin = t.slot < 0 && t.state(a.doc.song()) && t.state(a.doc.song())->type == packs::scribe::kType;
  const bool scribeChan = scribeWin && (pl->IsDataType("GL_CHANNEL") || pl->IsDataType(kAudioClipPayload));  // (phase C: placed clips too)
  if (!pl->IsDataType("GL_FILE") && !pl->IsDataType("GL_ITEM") && !pl->IsDataType("GL_FILES") && !pl->IsDataType("GL_PLUGIN") &&
      !pl->IsDataType("GL_CLIPSRC") && !scribeChan)  // J-110: audio clip sources from the playlist picker
    return;
  if (ImGui::BeginDragDropTargetCustom(w->Rect(), w->ID)) {
    DropPlace place;
    place.owner = t.owner;
    place.pluginSlot = t.slot;
    acceptFileDrop(a, DropTarget::PluginWindow, place);
    acceptPluginDrop(a, DropTarget::PluginWindow, place);  // J-97: replace the shown instrument / effect
    ImGui::EndDragDropTarget();
  }
}

std::string draggedAudioFile(App& a, const ImGuiPayload* pl, std::string* why) {
  if (!pl) return "";
  auto audio = [](const std::string& p) { return !p.empty() && browse::kindOf(p) == Kind::Audio; };
  if (pl->IsDataType("GL_CLIPSRC")) {
    std::string w;
    const std::vector<xdrop::Item> it = clipSourceItems(a, pl, w);
    if (why) *why = w;
    return !it.empty() && audio(it.front().path) ? it.front().path : std::string();
  }
  if (pl->IsDataType("GL_CHANNEL")) {  // a channel rack row: the sample it plays
    if (!pl->Data || pl->DataSize != static_cast<int>(sizeof(ObjectId))) return "";
    ObjectId id = kNoId;
    std::memcpy(&id, pl->Data, sizeof id);
    const Channel* c = a.doc.song().channel(id);
    if (!c || c->plugin.type == "gl.platter" || xdrop::sampleSlot(c->plugin.type) == xdrop::SampleSlot::None) return "";
    const std::string p = c->plugin.data.substr(0, c->plugin.data.find('\n'));
    std::error_code ec;
    return audio(p) && fs::is_regular_file(p, ec) ? p : std::string();
  }
  if (!pl->IsDataType("GL_FILE") && !pl->IsDataType("GL_ITEM") && !pl->IsDataType("GL_FILES")) return "";
  bool waiting = false;
  for (const xdrop::Item& it : payloadItems(pl)) {
    if (it.dir) continue;
    if (it.pending || it.path.empty()) {
      waiting = waiting || xdrop::kindOf(it) == Kind::Audio;
      continue;
    }
    if (audio(it.path)) return it.path;
  }
  if (waiting && why) *why = i18n::tr("This file is still on its way: drop it again in a moment");
  return "";
}

namespace {

// K-161: Ctrl held while dropping a sliced loop on the playlist: a plain audio clip instead of
// a slicer channel and its pattern. Set by performItems for the steps of one drop.
bool gPlainLoopClip = false;

// K-161: what a dropped file says about itself as a loop (sliced, tagged, AIFF and WAV loops).
bool loopFacts(const std::string& path, loopfile::Info& li) { return !remotefs::isRemote(path) && loopfile::read(path, li); }
bool slicedLoop(const loopfile::Info& li) { return li.format == loopfile::Format::Sliced && !li.slices.empty(); }

// K-161: a sliced loop as a slicer channel playing its pattern (and a pattern clip on the playlist
// when `track` >= 0). One undo step with the rest of the drop.
bool addSlicedLoop(App& a, const std::string& path, const loopfile::Info& li, int track, Tick start, int insertAt, ObjectId* made) {
  loopimport::Result r;
  if (!a.doc.editSong("add sliced loop", [&](Song& sg) { r = loopimport::addSlicedLoop(sg, path, li, track, start); })) return false;
  if (r.channel == kNoId) {
    a.notify(i18n::tr("This loop has no slices"), true);
    return false;
  }
  if (insertAt >= 0) a.doc.moveChannel(r.channel, std::min(insertAt, static_cast<int>(a.doc.song().channels.size()) - 1));
  a.selectChannel(r.channel);
  a.selectPattern(r.pattern);
  if (made && r.clip != kNoId) *made = r.clip;
  char msg[160];
  if (r.joined > 0)
    std::snprintf(msg, sizeof msg, "%s",
                  i18n::pluralf(r.slices, "%d slice on a new slicer channel (%s)", "%d slices on a new slicer channel (%s)", r.slices,
                                i18n::plural(r.joined, "%d short one joined to fit the keys", "%d short ones joined to fit the keys").c_str())
                      .c_str());
  else
    std::snprintf(msg, sizeof msg, "%s", i18n::plural(r.slices, "%d slice on a new slicer channel, playing in time with the song",
                                                      "%d slices on a new slicer channel, playing in time with the song").c_str());
  a.notify(msg);
  return true;
}

// K-161: the notice for a loop set to follow the song tempo.
void notifyFollows(App& a, double bpm) {
  char msg[160];
  std::snprintf(msg, sizeof msg, i18n::tr("Follows the song tempo from its own %.1f BPM (undo to keep it as it is)"), bpm);
  a.notify(msg);
}

// Where a new sampler channel of a rack drop goes: the place's insertion point, right below a row
// (an instrument kept as it is), after the last channel (the free space), else after the selected one.
int rackInsertAt(const App& a, DropTarget target, const DropPlace& place) {
  if (target != DropTarget::Rack) return -1;
  if (place.insertAt >= 0) return place.insertAt;
  if (place.channel != kNoId) {
    const int row = a.doc.song().channelIndex(place.channel);
    if (row >= 0) return row + 1;
  }
  return place.append ? static_cast<int>(a.doc.song().channels.size()) : -1;
}

// One step of a drop. `made`: the clip an AudioClip / MidiPatternClip step added.
bool runAction(App& a, const std::string& path, DropAction act, DropTarget target, const DropPlace& place, bool direct, ObjectId* made) {
  const Decoded& d = decodeItem(path);
  const std::string fname = fs::path(path).filename().string();
  switch (act) {
    case DropAction::None:
      return false;
    case DropAction::NewSamplerChannel:
    {
      loopfile::Info li;
      const bool facts = loopFacts(path, li);
      if (facts && slicedLoop(li)) {  // K-161: a sliced loop: slicer channel + its pattern
        if (!addSlicedLoop(a, path, li, -1, 0, rackInsertAt(a, target, place), nullptr)) return false;
        a.showNewInstrument(a.selChannel);
        return true;
      }
      const ObjectId id = addChannelAt(a, "gl.sampler", path, rackInsertAt(a, target, place));
      if (id != kNoId && facts && li.loop && li.bpm > 0) {  // K-161: a loop that states its tempo follows the song's
        a.doc.editChannel(id, "follow the song tempo", [&](Channel& c) { loopimport::followTempo(c.plugin, li.bpm); });
        notifyFollows(a, li.bpm);
      }
      if (id != kNoId && previewCarryPitch() && std::fabs(previewPitchSt()) > 1e-4f) {  // K-417: carry preview transpose
        const float cents = std::clamp(previewPitchSt() * 100.0f, -1200.0f, 1200.0f);
        a.doc.editChannel(id, "apply preview pitch", [cents](Channel& c) {
          if (c.plugin.params.size() > static_cast<size_t>(pp::SmpStretchMode)) c.plugin.params[pp::SmpStretchMode] = 1.0f;
          if (c.plugin.params.size() > static_cast<size_t>(pp::SmpPitchShift)) c.plugin.params[pp::SmpPitchShift] = cents;
        });
      }
      a.showNewInstrument(id);
      return id != kNoId;
    }
    case DropAction::ReplaceInstrument:  // J-97: another instrument's row becomes a sampler with the file
      if (!replaceChannel(a, place.channel, "gl.sampler", nullptr, path, fs::path(path).stem().string(), "replace with sampler")) return false;
      if (previewCarryPitch() && std::fabs(previewPitchSt()) > 1e-4f) {
        const float cents = std::clamp(previewPitchSt() * 100.0f, -1200.0f, 1200.0f);
        a.doc.editChannel(place.channel, "apply preview pitch", [cents](Channel& c) {
          if (c.plugin.params.size() > static_cast<size_t>(pp::SmpStretchMode)) c.plugin.params[pp::SmpStretchMode] = 1.0f;
          if (c.plugin.params.size() > static_cast<size_t>(pp::SmpPitchShift)) c.plugin.params[pp::SmpPitchShift] = cents;
        });
      }
      a.showNewInstrument(place.channel);  // K-125
      return true;
    case DropAction::ReplaceFromPreset: {  // J-97: the row's instrument from a preset (FL "Replace")
      if (d.item.pluginType.empty() || !replaceChannel(a, place.channel, d.item.pluginType, &d.state, "", d.name, "replace instrument")) return false;
      pui::presetLoaded(PluginTarget{place.channel, -1}, d.item.pluginType, d.name);  // J-213: the plugin view shows that preset
      if (!d.notice.empty()) a.notify(d.notice);
      a.showNewInstrument(place.channel);  // K-125
      return true;
    }
    case DropAction::AudioClip: {
      loopfile::Info li;
      const bool facts = loopFacts(path, li);
      // K-161: a sliced loop: slicer channel + pattern clip (Ctrl: the audio as one clip).
      if (facts && slicedLoop(li) && !gPlainLoopClip)
        return addSlicedLoop(a, path, li, std::clamp(place.track, 0, kMaxPlaylistTracks - 1), std::max<Tick>(0, place.tick), -1, made);
      SamplePtr s = sampleCache().get(path);
      if (!s || s->frames() == 0) {
        a.notify("Cannot decode " + fname, true);
        return false;
      }
      browse::FileMeta meta;
      const bool ownTempo = facts && li.loop && li.bpm > 0;  // K-161: the file states its tempo
      double bpm = ownTempo ? li.bpm : index().lookup(path, meta) && meta.bpm > 0 ? meta.bpm : browse::bpmFromName(fname);
      a.doc.beginGroup("add audio clip");
      ObjectId ch = a.addInstrument("gl.sampler", path);
      const int track = std::clamp(place.track, 0, kMaxPlaylistTracks - 1);
      const Tick start = std::max<Tick>(0, place.tick);
      const bool sync = ownTempo || (previewSync() && bpm > 0);
      const bool carryPitch = previewCarryPitch() && std::fabs(previewPitchSt()) > 1e-4f;
      if (ownTempo || carryPitch)  // K-161 / K-417: stretched to the song tempo / carried preview pitch
        a.doc.editChannel(ch, "", [bpm, sync, carryPitch](Channel& c) {
          if (c.plugin.params.size() > static_cast<size_t>(pp::SmpStretchMode)) c.plugin.params[pp::SmpStretchMode] = 1.0f;
          if (sync && bpm > 0 && c.plugin.params.size() > static_cast<size_t>(pp::SmpFitTempo))
            c.plugin.params[pp::SmpFitTempo] = static_cast<float>(std::clamp(bpm, 1e-3, 1000.0));
          if (carryPitch && c.plugin.params.size() > static_cast<size_t>(pp::SmpPitchShift))
            c.plugin.params[pp::SmpPitchShift] = std::clamp(previewPitchSt() * 100.0f, -1200.0f, 1200.0f);
        });
      ObjectId added = kNoId;
      const EditResult done = a.doc.editSong("add audio clip", [&](Song& sg) {
        Clip c;
        c.id = sg.allocateId();
        c.kind = ClipKind::Audio;
        c.source = ch;
        c.track = track;
        c.start = start;
        double seconds = s->seconds();
        // K-161: a sliced loop as one clip: its loop region, as long as its beats.
        if (facts && li.format == loopfile::Format::Sliced && li.loopEnd > li.loopStart && s->sampleRate > 0) {
          c.audioStart = static_cast<double>(li.loopStart) / s->sampleRate;
          c.audioEnd = static_cast<double>(li.loopEnd) / s->sampleRate;
          seconds = c.audioEnd - c.audioStart;
        }
        const double beats = seconds * (sync ? bpm : sg.tempo) / 60.0;
        c.length = std::max<Tick>(1, static_cast<Tick>(std::llround(beats * sg.ppq)));
        if (sync) c.syncBpm = bpm;
        if (!sg.tracks.empty()) c.track = std::min(track, static_cast<int>(sg.tracks.size()) - 1);
        c.track = trackmodes::placeAudioClip(sg, c.track, ch);  // PL-08: audio tracks route it, instrument tracks pass it on
        sg.playlist.push_back(c);
        added = c.id;
      });
      a.doc.endGroup();
      if (!done) return false;
      a.playlist.selected = {added};
      if (made) *made = added;
      if (ownTempo) notifyFollows(a, bpm);
      return true;
    }
    case DropAction::ReplaceSample:
    case DropAction::LoadSample: {
      PluginTarget t = act == DropAction::ReplaceSample ? PluginTarget{place.channel, -1} : PluginTarget{place.owner, place.pluginSlot};
      if (t.isChannel() && place.newScribe && packs::scribe::dropOffersNew(a, t.owner))  // 0.8.0: the hover's "New Scribe" side
        return (place.insertAt >= 0 ? packs::scribe::newScribeAt(a, t.owner, path, place.insertAt, false) : packs::scribe::newScribeBelow(a, t.owner, path)) != kNoId;
      if (t.isChannel()) {  // J-97: the channel keeps a name the user gave it
        if (!loadChannelSample(a, t.owner, path, act == DropAction::ReplaceSample ? "replace sample" : "load sample", act == DropAction::LoadSample)) return false;
        if (act == DropAction::ReplaceSample) a.selectChannel(t.owner);
        if (previewCarryPitch() && std::fabs(previewPitchSt()) > 1e-4f) {  // K-417: carry preview pitch onto sampler
          const Channel* curCh = a.doc.song().channel(t.owner);
          if (curCh && curCh->plugin.type == "gl.sampler") {
            const float cents = std::clamp(previewPitchSt() * 100.0f, -1200.0f, 1200.0f);
            a.doc.editChannel(t.owner, "apply preview pitch", [cents](Channel& x) {
              if (x.plugin.params.size() > static_cast<size_t>(pp::SmpStretchMode)) x.plugin.params[pp::SmpStretchMode] = 1.0f;
              if (x.plugin.params.size() > static_cast<size_t>(pp::SmpPitchShift)) x.plugin.params[pp::SmpPitchShift] = cents;
            });
          }
        }
        // K-161: a slicer takes a loop file's own slices (sliced loops, tagged loops' beat markers).
        loopfile::Info li;
        const Channel* c = a.doc.song().channel(t.owner);
        loopimport::Sliced sl;
        if (c && c->plugin.type == "gl.slicer" && loopFacts(path, li) && loopimport::slicerFor(path, li, sl)) {
          a.doc.editChannel(t.owner, "", [&](Channel& x) { x.plugin = sl.state; });
          char msg[120];
          std::snprintf(msg, sizeof msg, "%s", i18n::plural(static_cast<long>(sl.slices.size()), "Cut at the file's own %d slice", "Cut at the file's own %d slices").c_str());
          a.notify(msg);
        }
        return true;
      }
      if (const PluginState* st = t.state(a.doc.song())) {
        PluginState ns = *st;
        ns.data = xdrop::withSample(ns.type, ns.data, path);  // J-97: the plugin's own settings after the path stay
        useFileSource(ns);
        setPluginState(a, t, ns, "load sample");
        return true;
      }
      return false;
    }
    case DropAction::ConvolverIR: {
      ObjectId mid = mixerOf(a, place);
      const MixerTrack* m = a.doc.song().mixerTrack(mid);
      if (!m) return false;
      int k = target == DropTarget::MixerSlot && place.slot >= 0 ? place.slot : freeSlot(*m);
      if (k < 0) {
        a.notify("No free effect slot on this track", true);
        return false;
      }
      PluginState ir = defaultPluginState("gl.convolver");
      if (ir.empty()) return false;
      ir.data = path;
      useFileSource(ir);
      a.doc.editMixerTrack(mid, "load impulse response", [&](MixerTrack& t) {
        t.slots[static_cast<size_t>(k)].plugin = ir;
        t.slots[static_cast<size_t>(k)].enabled = true;
      });
      if (a.autoOpens(ir.type, "")) a.fxEditor = {mid, k};  // K-289: never on a drop onto the mixer
      a.selMixer = mid;
      return true;
    }
    case DropAction::ApplyPreset: {
      PluginTarget t{place.owner, place.pluginSlot};
      const PluginState* st = t.state(a.doc.song());
      if (!st) return false;
      PluginState ns = d.state;
      if (const PluginInfo* pi = findPlugin(ns.type)) ns.data = loadedPresetData(*pi, ns.data, st->data);  // presets without their own data keep the sample
      setPluginState(a, t, ns, "load preset");
      pui::presetLoaded(t, ns.type, d.name);  // J-213: the header shows the dropped preset
      a.notify(i18n::tr("Loaded preset ") + d.name);
      return true;
    }
    case DropAction::NewChannelFromPreset: {
      a.doc.beginGroup("add channel from preset");
      ObjectId id = addChannelAt(a, d.item.pluginType, "", target == DropTarget::Rack ? place.insertAt : -1);
      if (id != kNoId) {
        PluginState ns = d.state;
        a.doc.editChannel(id, "", [&](Channel& c) {
          c.plugin = ns;
          c.name = d.name;
        });
        pui::presetLoaded(PluginTarget{id, -1}, ns.type, d.name);
        if (!d.notice.empty()) a.notify(d.notice);
      }
      a.doc.endGroup();
      a.showNewInstrument(id);
      return id != kNoId;
    }
    case DropAction::InsertEffectPreset: {
      ObjectId mid = mixerOf(a, place);
      const MixerTrack* m = a.doc.song().mixerTrack(mid);
      if (!m) return false;
      int k = target == DropTarget::MixerSlot && place.slot >= 0 ? place.slot : freeSlot(*m);
      if (k < 0) {
        a.notify("No free effect slot on this track", true);
        return false;
      }
      PluginState ns = d.state;
      a.doc.editMixerTrack(mid, "insert effect preset", [&](MixerTrack& t) {
        t.slots[static_cast<size_t>(k)].plugin = ns;
        t.slots[static_cast<size_t>(k)].enabled = true;
      });
      if (a.autoOpens(ns.type, "")) a.fxEditor = {mid, k};  // K-289: never on a drop onto the mixer
      a.selMixer = mid;
      return true;
    }
    case DropAction::ApplyChain: {
      ObjectId mid = mixerOf(a, place);
      if (!a.doc.song().mixerTrack(mid)) return false;
      const ChainPreset c = d.chain;
      mixops::replaceChain(a.doc, mid, "load effect chain", [&c](MixerTrack& m) {
        m.slots.assign(std::clamp(c.slots.size(), static_cast<size_t>(kDefaultEffectSlots), static_cast<size_t>(kMaxEffectSlots)), EffectSlot{});  // K-525
        for (size_t k = 0; k < c.slots.size() && k < m.slots.size(); ++k) {
          m.slots[k].plugin = c.slots[k];
          if (k < c.mix.size()) m.slots[k].mix = c.mix[k];
        }
      });
      a.selMixer = mid;
      a.notify(i18n::tr("Loaded effect chain ") + d.name);
      return true;
    }
    case DropAction::ImportMidiChannels:
    case DropAction::MidiPatternClip: {
      if (act == DropAction::ImportMidiChannels && !direct) {  // one file: the import options dialog
        a.importMidi(path);
        return true;
      }
      MidiFileData m;
      std::string err;
      if (!readMidiFile(path, m, &err)) {
        a.notify("MIDI import failed: " + err, true);
        return false;
      }
      if (m.format == 0 || m.tracks.size() == 1) splitTracksByChannel(m);
      MidiImportOptions o;
      o.placeInPlaylist = act == DropAction::ImportMidiChannels;
      o.tempo = o.timeSignature = o.markers = false;  // a dropped file adds a pattern; the song keeps its tempo and meter
      MidiImportResult r;
      if (!a.doc.editSong("import MIDI", [&](Song& s) { r = importMidiIntoSong(s, m, fs::path(path).stem().string(), o); })) return false;
      if (!r.error.empty() || r.pattern == kNoId) {
        a.notify("MIDI import: " + (r.error.empty() ? std::string("no notes") : r.error), true);
        return false;
      }
      if (act == DropAction::MidiPatternClip) {
        const int tracks = std::max(1, static_cast<int>(a.doc.song().tracks.size()));
        const ObjectId id = a.doc.addClip(r.pattern, gl::clampSafe(place.track, 0, tracks - 1), std::max<Tick>(0, place.tick));
        if (made) *made = id;
      }
      a.selectPattern(r.pattern);
      a.syncEngine();
      if (r.skippedControllers) a.notify(exportui::midiImportNotice(r));
      return true;
    }
    case DropAction::ImportMidiNotes: {
      MidiFileData m;
      std::string err;
      if (!readMidiFile(path, m, &err)) {
        a.notify("MIDI import failed: " + err, true);
        return false;
      }
      const Song& s = a.doc.song();
      const ObjectId pat = a.curPattern;
      const ObjectId ch = target == DropTarget::Rack && place.channel != kNoId ? place.channel : a.selChannel;  // J-97: a rack row
      const Pattern* p = s.pattern(pat);
      if (!p || !s.channel(ch)) {
        a.importMidi(path);
        return true;
      }
      std::vector<Note> notes;
      if (auto it = p->notes.find(ch); it != p->notes.end()) notes = it->second;
      size_t added = 0;
      for (const auto& tr : m.tracks)
        for (const auto& mn : tr.notes) {
          Note x;
          x.start = static_cast<Tick>(std::llround(static_cast<double>(mn.start) * s.ppq / std::max(1, m.division)));
          x.length = std::max<Tick>(1, static_cast<Tick>(std::llround(static_cast<double>(mn.length) * s.ppq / std::max(1, m.division))));
          x.pitch = mn.pitch;
          x.velocity = mn.velocity;
          notes.push_back(x);
          ++added;
        }
      std::stable_sort(notes.begin(), notes.end(), [](const Note& x, const Note& y) { return x.start < y.start; });
      a.doc.setNotes(pat, ch, notes, "import MIDI notes");
      a.notify(i18n::plural(static_cast<long>(added), "Imported %d note from %s", "Imported %d notes from %s", fname));
      return added > 0;
    }
    case DropAction::OpenProject:
      a.guardUnsaved([&a, path]() { a.openProject(path); });
      return true;
    case DropAction::AddBrowserFolder:
      addBrowserFolder(a, path);
      return true;
    case DropAction::LoadDrumKit: {  // K-162: read on a worker; a plugin window or a channel row takes the kit
      const ObjectId replace = target == DropTarget::PluginWindow && place.pluginSlot < 0 ? place.owner
                               : target == DropTarget::Rack                               ? place.channel
                                                                                          : kNoId;
      drumkitui::load(a, path, replace, target == DropTarget::Rack ? place.insertAt : -1);
      return true;
    }
    case DropAction::NewInstrumentChannel: {  // K-144: a Multisampler channel playing the map
      const ObjectId id = addChannelAt(a, "gl.multisampler", path, target == DropTarget::Rack ? place.insertAt : -1);
      a.showNewInstrument(id);
      return id != kNoId;
    }
    case DropAction::ReplaceWithInstrument:
      if (!replaceChannel(a, place.channel, "gl.multisampler", nullptr, path, fs::path(path).stem().string(), "replace with Multisampler")) return false;
      a.showNewInstrument(place.channel);
      return true;
    case DropAction::LoadInstrumentMap: {
      const PluginTarget t = target == DropTarget::Rack ? PluginTarget{place.channel, -1} : PluginTarget{place.owner, place.pluginSlot};
      const PluginState* cur = t.state(a.doc.song());
      if (!cur) return false;
      PluginState ns = *cur;
      ns.data = path;
      std::string file;
      int bank = 0, program = 0;
      if (browse::splitPatchItem(path, file, bank, program)) {  // K-333: one patch of an SF2 file, as zones
        auto f = packs::samplers::loadSf2(file);
        const int i = f ? packs::samplers::sf2FindPreset(*f, bank, program) : -1;
        if (i < 0) return false;
        ns.data = packs::samplers::serializeZoneMap(packs::samplers::sf2PresetMap(file, static_cast<size_t>(i)));
      }
      setPluginState(a, t, ns, "load multisample instrument");
      if (target == DropTarget::Rack) a.selectChannel(place.channel);
      return true;
    }
    case DropAction::NewPatchChannel:  // K-333: a Patch Player channel playing the patch (one undo step)
    case DropAction::ReplaceWithPatchPlayer: {
      packs::samplers::PatchRef pr;
      if (!patchRefFor(path, pr)) {
        a.notify(std::string(i18n::tr("Cannot read ")) + fs::path(path.substr(0, path.find("#patch="))).filename().string(), true);
        return false;
      }
      ObjectId id = place.channel;
      a.doc.beginGroup(act == DropAction::NewPatchChannel ? "add channel" : "replace with Patch Player");
      if (act == DropAction::NewPatchChannel) id = addChannelAt(a, packs::samplers::kPatchPlayerType, "", target == DropTarget::Rack ? place.insertAt : -1);
      else if (!replaceChannel(a, id, packs::samplers::kPatchPlayerType, nullptr, "", "", "replace with Patch Player")) id = kNoId;
      if (id != kNoId)
        a.doc.editChannel(id, "choose patch", [&](Channel& c) {
          packs::samplers::setPatch(c.plugin, pr.path, pr.bank, pr.program, pr.name);
          if (act == DropAction::NewPatchChannel || channelNameIsAutomatic(c)) c.name = pr.name;
        });
      a.doc.endGroup();
      if (id != kNoId) a.showNewInstrument(id);
      return id != kNoId;
    }
    case DropAction::LoadPatch: {  // K-333: the Patch Player under the drop plays this patch
      packs::samplers::PatchRef pr;
      const PluginTarget t = target == DropTarget::Rack ? PluginTarget{place.channel, -1} : PluginTarget{place.owner, place.pluginSlot};
      const PluginState* cur = t.state(a.doc.song());
      if (!cur || !patchRefFor(path, pr)) return false;
      PluginState ns = *cur;
      packs::samplers::setPatch(ns, pr.path, pr.bank, pr.program, pr.name);
      setPluginState(a, t, ns, "change patch");
      if (target == DropTarget::Rack) a.selectChannel(place.channel);
      return true;
    }
    case DropAction::NewLayer: {  // K-169: the layer and its children, as one undo step
      std::string err;
      const ObjectId l = layer::loadPreset(a.doc, d.layer, target == DropTarget::Rack ? place.insertAt : -1, &err);
      if (l == kNoId) {
        a.notify(err.empty() ? std::string(i18n::tr("Cannot load this layer preset")) : err, true);
        return false;
      }
      a.selectChannel(l);
      a.settingsChannel = l;
      a.notify(std::string(i18n::tr("Added the layer ")) + d.name);
      return true;
    }
    case DropAction::LoadPicture: {  // J-184: decoded on a worker, applied as one undo step ("load picture")
      const PluginTarget t = target == DropTarget::Rack ? PluginTarget{place.channel, -1} : PluginTarget{place.owner, place.pluginSlot};
      if (!packs::loadPicture(a, t, path)) return false;
      if (target == DropTarget::Rack) a.selectChannel(place.channel);
      return true;
    }
    case DropAction::NewScribeChannel: {  // 0.8.0: a further file dropped on a Scribe: a new Scribe below it
      const ObjectId beside = target == DropTarget::Rack ? place.channel : place.owner;
      return packs::scribe::newScribeAt(a, beside, path, place.insertAt, false) != kNoId;
    }
  }
  return false;
}

// K-289: what is dropped on a mixer track or slot opens no window (App::autoOpens).
App::AddRoute mixerRoute(const App& a, DropTarget target) {
  return target == DropTarget::MixerTrack || target == DropTarget::MixerSlot ? App::AddRoute::MixerDrop : a.addRoute;
}

}  // namespace

bool performDrop(App& a, const std::string& path, DropTarget target, const DropPlace& place) {
  const Decoded& d = decodeItem(path);
  if (!d.ok) {
    a.notify(d.error.empty() ? "Cannot use " + fs::path(path).filename().string() : d.error, true);
    return false;
  }
  const PluginInfo* ti = targetInfo(a, target, place);
  const DropAction act = browse::dropAction(d.item, target, ti ? ti->type : "", takesSample(target, ti));
  const App::AddRouteScope route(a, mixerRoute(a, target));  // K-289
  a.doc.beginGroup("drop from the browser");  // K-141: one undo step, also from the keyboard or a script
  const bool done = runAction(a, path, act, target, place, false, nullptr);
  a.doc.endGroup();
  return done;
}

namespace {

// One step of a carried drop: an arrangement clip or a whole clip source onto the rack.
bool runCarry(App& a, const CarryItem& ci, DropAction act, DropTarget target, const DropPlace& place) {
  const Song& s = a.doc.song();
  const Clip* c = ci.clip != kNoId ? s.clip(ci.clip) : nullptr;
  const Channel* src = s.channel(c ? c->source : ci.source);
  if (!src) return false;
  cliptosampler::Window w;
  const bool window = c && cliptosampler::clipWindowOf(s, *c, w);
  if (c && !window) {
    a.notify(i18n::tr("This clip plays no audio: nothing to put in a sampler"), true);
    return false;
  }
  const PluginState st = c ? cliptosampler::samplerFor(*c, *src, w) : cliptosampler::samplerForSource(*src);
  const std::string name = c ? cliptosampler::channelName(s, *c) : src->name;
  if (const ObjectId sc = scribeTarget(a, target, place); sc != kNoId) {  // 0.8.0: onto a Scribe (its row or its window)
    const bool makeNew = act == DropAction::NewScribeChannel ||
                         ((act == DropAction::ReplaceSample || act == DropAction::LoadSample) && place.newScribe && packs::scribe::dropOffersNew(a, sc));
    if (!makeNew && act != DropAction::ReplaceSample && act != DropAction::LoadSample) return false;
    if (c) {  // phase C: a placed clip: its audio with the clip's trims, fades, gain, place and notes
      const int at = place.insertAt >= 0 ? place.insertAt : a.doc.song().channelIndex(sc) + 1;
      const ObjectId made = packs::scribe::clipIntoScribe(a, c->id, makeNew ? kNoId : sc, makeNew ? at : -1);
      if (made == kNoId) return false;
      if (makeNew)  // (beside the Scribe it was dropped on: its mixer track and display group)
        if (const Channel* b = a.doc.song().channel(sc)) {
          const ObjectId mixer = b->mixerTrack;
          const int group = b->group;
          a.doc.editChannel(made, "new Scribe", [&](Channel& x) { x.mixerTrack = mixer, x.group = group; });
        }
      a.selectChannel(sc);
      return true;
    }
    const std::string file = st.data.substr(0, st.data.find('\n'));
    if (makeNew) return (place.insertAt >= 0 ? packs::scribe::newScribeAt(a, sc, file, place.insertAt, false) : packs::scribe::newScribeBelow(a, sc, file)) != kNoId;
    if (!packs::scribe::loadAudioIntoPlugin(a, PluginTarget{sc, -1}, file)) return false;
    a.selectChannel(sc);
    return true;
  }
  if (act == DropAction::NewSamplerChannel) {
    const Clip clip = c ? *c : Clip{};  // (a copy: adding the channel changes the song)
    const bool fromClip = c != nullptr;
    const float gain = src->gain, pan = src->pan;
    const ObjectId output = src->mixerTrack;
    const ObjectId id = addChannelAt(a, "gl.sampler", st.data, rackInsertAt(a, DropTarget::Rack, place));
    if (id == kNoId) return false;
    a.doc.editChannel(id, "sampler from audio clip", [&](Channel& ch) {
      ch.plugin = st;
      ch.name = name;
      if (fromClip) cliptosampler::applyLevels(ch, gain, pan, a.doc.song(), clip, w);  // K-563: as loud and as placed as the clip played
      if (fromClip) cliptosampler::applyOutput(ch, a.doc.song(), output);  // and through the same mixer track
    });
    a.showNewInstrument(id);
    return true;
  }
  if (act == DropAction::ReplaceSample && place.channel != kNoId) {
    if (!loadChannelSample(a, place.channel, st.data, "replace sample")) return false;
    if (window)  // the clip's part of the file; the channel keeps its own sound settings
      a.doc.editChannel(place.channel, "replace sample", [&](Channel& ch) { cliptosampler::applyWindow(ch.plugin, w); });
    a.selectChannel(place.channel);
    return true;
  }
  return false;
}

bool performItemsImpl(App& a, const std::vector<xdrop::Item>& items, const std::vector<CarryItem>* carry, DropTarget target, const DropPlace& place,
                      const xdrop::Mods& mods) {
  for (const xdrop::Item& it : items)
    if (it.pending && !carry) {  // promised / downloading files: the drop happens once they are here
      xdragui::defer(a, items, target, place, mods);
      return true;
    }
  const xdrop::Plan p = planFor(a, items, target, place, mods);
  if (!p.unsupported.empty()) {
    std::string names;
    for (size_t k = 0; k < p.unsupported.size() && k < 3; ++k) names += (k ? ", " : "") + xdrop::displayName(items[p.unsupported[k]]);
    if (p.unsupported.size() > 3) names += ", …";
    a.notify(std::string(i18n::tr("Unsupported file type: ")) + names, true);
  }
  if (!p.accepted()) {
    if (p.unsupported.empty()) a.notify(p.label.empty() ? std::string(i18n::tr("Nothing here takes these files")) : p.label, true);
    return false;
  }
  if (p.steps.size() == 1 && p.steps[0].action == DropAction::OpenProject)
    return runAction(a, items[p.steps[0].item].path, DropAction::OpenProject, target, place, false, nullptr);
  int midi = 0;
  for (const xdrop::Step& s : p.steps) midi += s.action == DropAction::ImportMidiChannels;
  const App::AddRouteScope route(a, mixerRoute(a, target));  // K-289
  a.doc.beginGroup(p.steps.size() > 1 ? "drop files" : "drop file");
  const bool slots = target == DropTarget::Playlist && place.slotTicks > 0;
  if (slots) {  // K-112c (round 43): the clip grid: its tracks and the live area hold every clip first
    Tick end = 0;
    int last = -1;
    for (const xdrop::Step& s : p.steps)
      if (clipStep(s)) {
        end = std::max(end, (s.tick / place.slotTicks + 1) * place.slotTicks);
        last = std::max(last, s.track);
      }
    if (last >= static_cast<int>(a.doc.song().tracks.size())) a.doc.setPlaylistTrackCount(std::min(last + 1, kMaxPlaylistTracks));
    ops::extendLiveArea(a.doc, end);
    // C44-07: a clip dropped on a slot replaces the slot's clip (a slot holds one clip).
    a.doc.editSong("replace slot clip", [&](Song& sg) {
      for (const xdrop::Step& s : p.steps) {
        if (!clipStep(s)) continue;
        const Tick k0 = s.tick / place.slotTicks * place.slotTicks, k1 = k0 + place.slotTicks;
        auto& pl = sg.playlist;
        pl.erase(std::remove_if(pl.begin(), pl.end(), [&](const Clip& c) { return c.track == s.track && c.start >= k0 && c.start < k1; }), pl.end());
      }
    });
  }
  bool any = false;
  std::set<ObjectId> clips;
  Tick prevEnd = -1;
  int inserted = 0;  // J-97: new channels of a rack drop keep the drop order
  std::set<ObjectId> before;  // the channels before the drop (the new ones join the rack's display group)
  const ObjectId scribeAt = scribeTarget(a, target, place);
  if (target == DropTarget::Rack)
    for (const Channel& c : a.doc.song().channels) before.insert(c.id);
  for (const xdrop::Step& s : p.steps) {
    DropPlace pl = place;
    pl.track = s.track;
    pl.tick = s.tick;
    if (target == DropTarget::Rack && (s.action == DropAction::NewSamplerChannel || s.action == DropAction::NewChannelFromPreset)) {
      // Between rows: at the gap; extra files dropped on a row (or Shift): right below it; the free
      // space below the rows: after the last channel.
      const int row = place.channel != kNoId ? a.doc.song().channelIndex(place.channel) : -1;
      if (place.insertAt >= 0) pl.insertAt = place.insertAt + inserted++;
      else if (row >= 0) pl.insertAt = row + 1 + inserted++;
      else if (place.append) pl.insertAt = static_cast<int>(a.doc.song().channels.size());
    }
    // 0.8.0: new Scribes of a drop of several files on a Scribe go right below it, in the drop's order.
    if (scribeAt != kNoId && p.steps.size() > 1 &&
        (s.action == DropAction::NewScribeChannel || (place.newScribe && (s.action == DropAction::LoadSample || s.action == DropAction::ReplaceSample))))
      pl.insertAt = a.doc.song().channelIndex(scribeAt) + 1 + inserted++;
    // One after another: each clip starts where the one before really ends.
    if (!slots && mods.shift && prevEnd >= 0 && (s.action == DropAction::AudioClip || s.action == DropAction::MidiPatternClip)) pl.tick = prevEnd;
    ObjectId made = kNoId;
    gPlainLoopClip = mods.ctrl;  // K-161
    if (carry && s.item < carry->size())
      any = runCarry(a, (*carry)[s.item], s.action, target, pl) || any;
    else
      any = runAction(a, items[s.item].path, s.action, target, pl, midi > 1, &made) || any;
    gPlainLoopClip = false;
    if (made != kNoId) {
      clips.insert(made);
      const Song& sg = a.doc.song();
      if (const Clip* c = sg.clip(made)) prevEnd = c->start + sg.clipLength(*c);
    }
  }
  if (slots)  // N47-14 / N49-08: a dropped audio clip takes its track's colour (refs 455, 531)
    a.doc.editSong("clip colour", [&](Song& sg) {
      for (ObjectId id : clips)
        if (const Clip* c = sg.clip(id); c && c->kind == ClipKind::Audio && c->track >= 0 && c->track < static_cast<int>(sg.tracks.size()))
          if (Channel* ch = sg.channel(c->source)) ch->color = sg.tracks[static_cast<size_t>(c->track)].color;
    });
  if (target == DropTarget::Rack && place.group >= 0)  // the rack shows one display group: the new channels join it
    a.doc.editSong("group channels", [&](Song& sg) {
      if (place.group >= static_cast<int>(sg.channelGroups.size())) return;
      for (Channel& c : sg.channels)
        if (!before.count(c.id)) c.group = place.group;
    });
  a.doc.endGroup();
  if (any) cacheui::projectUsesMore(a);  // a sample in the unpacked cache stays while the project uses it
  if (!clips.empty()) a.playlist.selected = clips;
  if (any && items.size() > 1) a.notify(p.label.rfind(i18n::tr("Drop to "), 0) == 0 ? p.label.substr(std::strlen(i18n::tr("Drop to "))) : p.label);
  return any;
}

bool performItemsCarry(App& a, const std::vector<xdrop::Item>& items, const std::vector<CarryItem>& carry, DropTarget target, const DropPlace& place,
                       const xdrop::Mods& mods) {
  return performItemsImpl(a, items, &carry, target, place, mods);
}

}  // namespace

bool performItems(App& a, const std::vector<xdrop::Item>& items, DropTarget target, const DropPlace& place, const xdrop::Mods& mods) {
  return performItemsImpl(a, items, nullptr, target, place, mods);
}

// ------------------------------------------------ plugins (GL_PLUGIN, J-97)

namespace {

enum class PlugAct { None, ReplaceChannel, NewChannel, InsertChannel, FreeSlot, Slot, NewTrackInstrument, ReplaceTrackInstrument, NewAudioTrackEffect, NoteEffect };

struct PlugPlan {
  PlugAct act = PlugAct::None;
  ObjectId owner = kNoId;  // channel (ReplaceChannel, ReplaceTrackInstrument) / mixer track (FreeSlot, Slot)
  int slot = -1;
  int track = -1;          // J-208: the playlist track (NewTrackInstrument, ReplaceTrackInstrument, a track's FreeSlot)
  std::string label, why;
};

std::string fmtS(const char* f, const std::string& x) {
  char buf[512];
  std::snprintf(buf, sizeof buf, f, x.c_str());
  return buf;
}
std::string fmtSS(const char* f, const std::string& x, const std::string& y) {
  char buf[512];
  std::snprintf(buf, sizeof buf, f, x.c_str(), y.c_str());
  return buf;
}

PlugPlan planPlugin(App& a, const std::string& type, DropTarget target, const DropPlace& place) {
  PlugPlan p;
  const PluginInfo* info = findPlugin(type);
  if (!info) {
    p.why = i18n::tr("This plugin is not available");
    return p;
  }
  const Song& s = a.doc.song();
  const bool gen = info->kind == PluginKind::Generator, fx = info->kind == PluginKind::Effect;
  const char* genOnly = i18n::tr("Effects go into mixer slots");
  const char* fxOnly = i18n::tr("Instruments go into the channel rack");
  if (info->kind == PluginKind::NoteFx) {
    // K-630: onto a channel (its rack row, its window, its instrument in the Device chain, the track that plays it): it
    // joins that channel's note effects.
    ObjectId ch = target == DropTarget::Rack ? place.channel : target == DropTarget::PluginWindow && place.pluginSlot < 0 ? place.owner : kNoId;
    if (target == DropTarget::Playlist && place.track >= 0)
      if (const Channel* lc = trackmodes::linkedChannel(s, place.track)) ch = lc->id;
    const Channel* c = ch != kNoId ? s.channel(ch) : nullptr;
    if (!c) {
      p.why = i18n::tr("Note effects go in front of an instrument: drop this one on a channel, on its window or on its instrument in the Device chain");
      return p;
    }
    if (c->noteFx.size() >= static_cast<size_t>(kMaxNoteFx)) {
      p.why = packs::modulation::noteFxFullText();
      return p;
    }
    p.act = PlugAct::NoteEffect;
    p.owner = ch;
    p.label = fmtSS(i18n::tr("Drop to add %s to the note effects of %s"), info->name, c->name);
    return p;
  }
  auto slotTarget = [&](ObjectId track, int k) {
    const MixerTrack* m = s.mixerTrack(track);
    if (!fx || !m || k < 0 || k >= kMaxEffectSlots) {
      if (!fx) p.why = fxOnly;
      return;
    }
    p.act = PlugAct::Slot;
    p.owner = track;
    p.slot = k;
    const PluginInfo* cur = static_cast<size_t>(k) < m->slots.size() ? findPlugin(m->slots[static_cast<size_t>(k)].plugin.type) : nullptr;
    p.label = cur ? fmtSS(i18n::tr("Drop to replace %s with %s"), cur->name, info->name)
                  : fmtS(i18n::tr("Drop to insert %s into this slot"), info->name);
  };
  // J-208: a playlist track takes the plugin as its own: an instrument makes the track an
  // instrument track playing a new channel of it (an instrument track gets its instrument
  // replaced); an effect goes into the first free slot of the track's mixer track.
  if (target == DropTarget::Playlist && place.track >= 0) {
    const int tr = place.track;
    const PlaylistTrack* pt = tr < static_cast<int>(s.tracks.size()) ? &s.tracks[static_cast<size_t>(tr)] : nullptr;
    const std::string tname = pt && !pt->name.empty() ? pt->name : fmtS(i18n::tr("Track %s"), std::to_string(tr + 1));
    const TrackMode mode = trackmodes::modeOf(s, tr);
    if (pt && pt->locked) {
      p.why = i18n::tr("This track is locked");
      return p;
    }
    if (fx) {
      const MixerTrack* m = trackmodes::linkedMixer(s, tr);
      if (!m) {
        p.why = i18n::tr("Effects go onto instrument and audio tracks (their mixer track) or into mixer slots");
        return p;
      }
      const int k = freeSlot(*m);
      if (k < 0) {
        p.why = i18n::tr("All effect slots of this track's mixer track are in use");
        return p;
      }
      p.act = PlugAct::FreeSlot;
      p.owner = m->id;
      p.slot = k;
      p.track = tr;
      p.label = fmtSS(i18n::tr("Drop to insert %s on %s"), info->name, tname);
      return p;
    }
    if (!gen) {
      p.why = genOnly;
      return p;
    }
    if (mode == TrackMode::Audio && trackmodes::isGroupTrack(s, tr)) {  // checkpoint 52
      p.why = i18n::tr("A group track plays its tracks: drop the instrument on one of them");
      return p;
    }
    if (mode == TrackMode::Audio) {
      p.why = i18n::tr("Audio tracks hold audio: drop the instrument on another track");
      return p;
    }
    if (mode == TrackMode::Instrument) {
      if (const Channel* c = trackmodes::linkedChannel(s, tr)) {
        p.act = PlugAct::ReplaceTrackInstrument;
        p.owner = c->id;
        p.track = tr;
        p.label = fmtSS(i18n::tr("Drop to replace %s with %s"), c->name, info->name);
        return p;
      }
    }
    for (const auto& c : s.playlist)
      if (c.track == tr && c.kind != ClipKind::Pattern) {
        p.why = i18n::tr("This track holds audio or automation clips: drop the instrument on another track");
        return p;
      }
    p.act = PlugAct::NewTrackInstrument;
    p.track = tr;
    p.label = fmtSS(i18n::tr("Drop to play %s on %s"), info->name, tname);
    return p;
  }
  switch (target) {
    case DropTarget::Rack:
    case DropTarget::Playlist:
    case DropTarget::Workspace:
      if (!gen) {
        p.why = genOnly;
        return p;
      }
      if (target == DropTarget::Rack && place.channel != kNoId) {
        if (const Channel* c = s.channel(place.channel)) {
          p.act = PlugAct::ReplaceChannel;
          p.owner = c->id;
          p.label = fmtSS(i18n::tr("Drop to replace %s with %s"), c->name, info->name);
          return p;
        }
      }
      if (target == DropTarget::Rack && place.insertAt >= 0) {
        p.act = PlugAct::InsertChannel;
        p.label = fmtS(i18n::tr("Drop to insert a %s channel here"), info->name);
        return p;
      }
      p.act = PlugAct::NewChannel;
      p.label = fmtS(i18n::tr("Drop to add a %s channel"), info->name);
      return p;
    case DropTarget::MixerTrack: {
      const MixerTrack* m = s.mixerTrack(mixerOf(a, place));
      if (!fx || !m) {
        if (!fx) p.why = fxOnly;
        return p;
      }
      const int k = freeSlot(*m);
      if (k < 0) {
        p.why = i18n::tr("All effect slots are in use");
        return p;
      }
      p.act = PlugAct::FreeSlot;
      p.owner = m->id;
      p.slot = k;
      p.label = fmtS(i18n::tr("Drop to insert %s into the first free slot"), info->name);
      return p;
    }
    case DropTarget::MixerSlot:
      slotTarget(place.mixer, place.slot);
      return p;
    case DropTarget::PluginWindow:
      if (place.pluginSlot >= 0) {
        slotTarget(place.owner, place.pluginSlot);
      } else if (const Channel* c = s.channel(place.owner)) {
        if (!gen) {
          p.why = genOnly;
          return p;
        }
        p.act = PlugAct::ReplaceChannel;
        p.owner = c->id;
        p.label = fmtSS(i18n::tr("Drop to replace %s with %s"), c->name, info->name);
      }
      return p;
    case DropTarget::PianoRoll:
    case DropTarget::Browser:
      return p;
  }
  return p;
}

}  // namespace

std::string pluginDropLabel(App& a, const std::string& type, DropTarget target, const DropPlace& place, std::string* why) {
  const PlugPlan p = planPlugin(a, type, target, place);
  if (why) *why = p.why;
  return p.act == PlugAct::None ? std::string() : p.label;
}

bool performPluginDrop(App& a, const std::string& type, DropTarget target, const DropPlace& place) {
  const App::AddRouteScope route(a, mixerRoute(a, target));  // K-289
  const PlugPlan p = planPlugin(a, type, target, place);
  const PluginInfo* info = findPlugin(type);
  switch (p.act) {
    case PlugAct::None:
      if (!p.why.empty()) a.notify(p.why, true);
      return false;
    case PlugAct::ReplaceChannel:
      if (!replaceChannel(a, p.owner, type, nullptr, "", info ? info->name : type, "replace instrument")) return false;
      a.showNewInstrument(p.owner);  // K-125: a new instrument opens its editor, wherever it is dropped
      return true;
    case PlugAct::NoteEffect: return packs::modulation::addNoteFxTo(a, p.owner, type);
    case PlugAct::NewChannel: {
      const ObjectId id = a.addInstrument(type);
      a.showNewInstrument(id);
      return id != kNoId;
    }
    case PlugAct::InsertChannel: {
      const ObjectId id = addChannelAt(a, type, "", place.insertAt);
      a.showNewInstrument(id);
      return id != kNoId;
    }
    case PlugAct::NewTrackInstrument: {  // J-208: one undo step (a new channel + the track's link)
      std::string why;
      a.doc.beginGroup("new instrument track");  // N52-04: Clips' naming of the track in the same step
      const ObjectId ch = trackmodes::newInstrumentTrack(a.doc, p.track, type, &why);
      a.doc.endGroup();
      if (ch == kNoId) {
        a.notify(why.empty() ? std::string(i18n::tr("This instrument can't play on that track")) : why, true);
        return false;
      }
      a.showNewInstrument(ch);
      return true;
    }
    case PlugAct::ReplaceTrackInstrument: {
      a.doc.beginGroup("replace instrument track");
      const bool ok = replaceChannel(a, p.owner, type, nullptr, "", info ? info->name : type, "replace instrument track");
      // N46-02: an instrument taking a Clips MIDI track's note-only channel (on Main) gets a mixer
      // track of its own, as a new instrument track does.
      if (const Channel* c = a.doc.song().channel(p.owner); ok && c && (c->mixerTrack == kNoId || c->mixerTrack == a.doc.song().masterId()))
        if (const ObjectId fm = trackmodes::freeMixer(a.doc.song()); fm != kNoId) a.doc.routeChannel(p.owner, fm);
      // Checkpoint 52: a track in a group plays into the group (as it would have at grouping).
      if (const int t = trackmodes::instrumentTrackOf(a.doc.song(), p.owner); ok && t >= 0 && trackmodes::groupTrackOf(a.doc.song(), t) >= 0)
        a.doc.editSong("group routing", [t](Song& sg) { trackmodes::routeIntoItsGroup(sg, t); });
      a.doc.endGroup();
      if (!ok) return false;
      a.showNewInstrument(p.owner);
      return true;
    }
    case PlugAct::FreeSlot:
    case PlugAct::Slot:
      if (!a.doc.setSlotPlugin(p.owner, p.slot, type)) return false;
      a.selMixer = p.owner;
      return true;
    case PlugAct::NewAudioTrackEffect: {  // N52-09: one undo step (the track and its effect)
      a.doc.beginGroup("new audio track");
      const int t = trackmodes::addAudioTrack(a.doc);
      const MixerTrack* m = t >= 0 ? trackmodes::linkedMixer(a.doc.song(), t) : nullptr;
      const ObjectId mid = m ? m->id : kNoId;
      const bool ok = mid != kNoId && a.doc.setSlotPlugin(mid, 0, type);
      a.doc.endGroup();
      if (!ok) return false;
      a.selMixer = mid;
      a.playlist.trackSel = {t};
      return true;
    }
  }
  return false;
}

bool acceptPluginDrop(App& a, DropTarget target, const DropPlace& place, DropFeedback* fb) {
  const ImGuiPayload* cur = ImGui::GetDragDropPayload();
  if (!cur || !cur->IsDataType("GL_PLUGIN")) return false;
  const std::string type = payloadPath(cur);
  std::string why;
  const std::string label = pluginDropLabel(a, type, target, place, &why);
  const auto placeTip = [fb] {
    if (fb && fb->tipAt) ImGui::SetNextWindowPos(ImVec2(fb->tipX, fb->tipY), ImGuiCond_Always, ImVec2(fb->tipPivotX, fb->tipPivotY));
  };
  if (label.empty()) {
    if (!why.empty()) {
      placeTip();
      ImGui::SetTooltip("%s", why.c_str());
      a.setHint(why);
      ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
    }
    return false;
  }
  const ImRect rect = GImGui->DragDropTargetRect;
  const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GL_PLUGIN", ImGuiDragDropFlags_AcceptNoDrawDefaultRect | ImGuiDragDropFlags_AcceptBeforeDelivery);
  if (!pl) return false;
  if (!pl->Delivery) {
    // J-160: only the target that takes the drop lights up (a smaller target inside this one,
    // such as a Platter deck inside its plugin window, wins and draws its own)
    if (pl->Preview && (!fb || fb->highlight)) drawTargetHighlight(rect);
    if (fb) fb->hovering = true;
    placeTip();
    ImGui::SetTooltip("%s", label.c_str());
    a.setHint(label);
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return false;
  }
  return performPluginDrop(a, type, target, place);
}

void openFile(App& a, const std::string& path) {
  if (remotefs::isRemote(path) && opensAsProject(path)) {  // K-42: nothing here looks at the drive; the loader does
    a.guardUnsaved([&a, path] { a.openProject(path); });
    return;
  }
  if (!collabui::projectFileIn(path).empty()) {  // J-111: a collaborative project folder opens
    a.guardUnsaved([&a, path] { a.openProject(path); });
    return;
  }
  const Decoded& d = decodeItem(path);
  if (d.item.kind == Kind::DrumKit) {  // K-162: a kit file or folder: drum pad channels
    drumkitui::load(a, path);
    return;
  }
  if (safefs::isDirAt(path)) {
    addBrowserFolder(a, path);
    return;
  }
  if (!d.ok) {
    a.notify(d.error.empty() ? "Cannot open " + fs::path(path).filename().string() : d.error, true);
    return;
  }
  // J-184: pictures go to the open Pixel Tone window.
  if (d.item.kind == Kind::Image) {
    DropPlace pw;
    if (a.fxEditor.first != kNoId && a.fxEditor.second >= 0) pw.owner = a.fxEditor.first, pw.pluginSlot = a.fxEditor.second;
    else if (a.settingsChannel != kNoId) pw.owner = a.settingsChannel, pw.pluginSlot = -1;
    if (pw.owner != kNoId && dropActionFor(a, path, DropTarget::PluginWindow, pw) == DropAction::LoadPicture) {
      performDrop(a, path, DropTarget::PluginWindow, pw);
      return;
    }
    a.notify(std::string(i18n::tr("Pictures play in Pixel Tone: drop this one onto a Pixel Tone editor or channel")) + " (" +
                 fs::path(path).filename().string() + ")",
             true);
    return;
  }
  // K-144: .sfz / .sf2 load into the open Multisampler window, else a new Multisampler channel.
  if (d.item.kind == Kind::Instrument) {
    DropPlace pw;
    if (a.settingsChannel != kNoId) pw.owner = a.settingsChannel, pw.pluginSlot = -1;
    const DropAction there = pw.owner != kNoId ? dropActionFor(a, path, DropTarget::PluginWindow, pw) : DropAction::None;
    if (there == DropAction::LoadInstrumentMap || there == DropAction::LoadPatch) {  // K-333: an open Patch Player takes a patch
      performDrop(a, path, DropTarget::PluginWindow, pw);
      return;
    }
    performDrop(a, path, DropTarget::Workspace, DropPlace{});
    return;
  }
  // Presets go to the open plugin window when it shows the same plugin.
  if (d.item.kind == Kind::Preset) {
    DropPlace pw;
    if (a.fxEditor.first != kNoId && a.fxEditor.second >= 0) pw.owner = a.fxEditor.first, pw.pluginSlot = a.fxEditor.second;
    else if (a.settingsChannel != kNoId) pw.owner = a.settingsChannel, pw.pluginSlot = -1;
    if (pw.owner != kNoId && dropActionFor(a, path, DropTarget::PluginWindow, pw) == DropAction::ApplyPreset) {
      performDrop(a, path, DropTarget::PluginWindow, pw);
      return;
    }
    if (d.item.pluginKind == PluginKind::Effect) {
      performDrop(a, path, DropTarget::MixerTrack, DropPlace{});
      return;
    }
  }
  if (d.item.kind == Kind::Chain) {
    performDrop(a, path, DropTarget::MixerTrack, DropPlace{});
    return;
  }
  if (d.item.kind == Kind::Layer) {  // K-169: a new layer at the end of the rack
    performDrop(a, path, DropTarget::Rack, DropPlace{});
    return;
  }
  // 0.7.8: in the Tracker, a sample opened (a double-click, a file let go on the window) while the
  // current instrument is a Tracker Sampler goes into its selected sample entry, as the Files page loads.
  if (d.item.kind == Kind::Audio && layoutui::active() == layout::Preset::Tracker) {
    const Channel* ch = a.doc.song().channel(a.selChannel);
    if (ch && ch->plugin.type == tracker::kInstrumentType) {
      const int k = packs::trackerpack::headerLoadSample(a, a.selChannel, path);
      if (k < 0) a.notify(i18n::tr("That file holds no audio Gridline can read"), true);
      else a.notify(std::string(i18n::tr("Loaded into entry")) + " " + trk::hex2(k + 1));
      return;
    }
  }
  performDrop(a, path, DropTarget::Workspace, DropPlace{});
}

// Several files dropped where no window takes them: each the way a double
// click in the browser opens it (projects open, samples become channels, …).
void openFiles(App& a, const std::vector<xdrop::Item>& items) {
  std::vector<xdrop::Item> rest;
  for (const xdrop::Item& it : items) {
    if (it.pending) {
      xdragui::defer(a, items, DropTarget::Workspace, DropPlace{}, currentMods());
      return;
    }
    const browse::DropItem d = dropItemFor(it);
    if (d.kind == Kind::Project || d.kind == Kind::Flp || (it.dir && !collabui::projectFileIn(it.path).empty())) {
      openFile(a, it.path);
      return;
    }
    rest.push_back(it);
  }
  if (rest.size() == 1 && !rest[0].dir) {
    const Kind k = dropItemFor(rest[0]).kind;
    if (k == Kind::Other || k == Kind::Image)  // J-184: a picture let go where nothing takes it: as before
      a.notify(std::string(i18n::tr("Unsupported file type: ")) + rest[0].name, true);
    else
      openFile(a, rest[0].path);
    return;
  }
  performItems(a, rest, DropTarget::Workspace, DropPlace{}, currentMods());
}

// ----------------------------------------------------------------- preview

bool& previewSync() {
  static bool on = app().settings.getBool("browser.previewSync");
  return on;
}

int& previewQuant() {
  static int q = std::clamp(static_cast<int>(app().settings.getNumber("browser.previewStart")), 0, static_cast<int>(AudioEngine::PreviewQuant::Bar));
  return q;
}

int& previewSpeedIdx() {
  static int idx = std::clamp(static_cast<int>(app().settings.getNumber("browser.previewSpeed")), 0, 2);  // 0=x1/2, 1=x1, 2=x2
  return idx;
}

double previewSpeedMult() {
  static const double kSpeeds[3] = {0.5, 1.0, 2.0};
  return kSpeeds[std::clamp(previewSpeedIdx(), 0, 2)];
}

float& previewPitchSt() {
  static float st = 0.0f;
  return st;
}

bool& previewCarryPitch() {
  static bool carry = app().settings.getBool("browser.previewCarryPitch");
  return carry;
}

void keepPreviewChoices(App& a) {
  Settings& st = a.settings;
  if (st.getBool("browser.previewSync") != previewSync()) st.set("browser.previewSync", previewSync());
  if (static_cast<int>(st.getNumber("browser.previewStart")) != previewQuant()) st.set("browser.previewStart", previewQuant());
  if (static_cast<int>(st.getNumber("browser.previewSpeed")) != previewSpeedIdx()) st.set("browser.previewSpeed", previewSpeedIdx());
  if (st.getBool("browser.previewCarryPitch") != previewCarryPitch()) st.set("browser.previewCarryPitch", previewCarryPitch());
}

const std::string& previewActivePath(App& a) {
  return a.engine.previewInfo().path;
}

void syncPreviewControls(App& a) {
  const preview::Now n = preview::now(a);
  if (n && !n.inSong) {  // (the song's own sound keeps the song's pitch and length; an editor's take is its own)
    a.engine.setPreviewPitch(previewPitchSt());
    a.engine.setPreviewSpeed(previewSpeedMult());
  }
  a.engine.setPreviewQuant(static_cast<AudioEngine::PreviewQuant>(std::clamp(previewQuant(), 0, static_cast<int>(AudioEngine::PreviewQuant::Count) - 1)));
}

void scrubPreview(App& a, const std::string& path, double normPos) { preview::jump(a, preview::fileSource(path), "browser", std::clamp(normPos, 0.0, 0.999), 1.0, false); }

void previewFile(App& a, const std::string& path, double startNorm) { preview::play(a, preview::fileSource(path), "browser", startNorm); }

namespace {
AudioEngine::PreviewQuant quantNow() {
  return static_cast<AudioEngine::PreviewQuant>(std::clamp(previewQuant(), 0, static_cast<int>(AudioEngine::PreviewQuant::Count) - 1));
}
// K-407: a loop follows the tempo and the song's beat, a one-shot does not. `m`: what the index knows of the file.
SoundTempo tempoFrom(const std::string& path, const browse::FileMeta& m, double seconds, loopfile::Info& li, bool& hasLoopInfo) {
  SoundTempo t;
  hasLoopInfo = loopFacts(path, li);
  auto tagged = [&m](const char* w) { return std::find(m.fileTags.begin(), m.fileTags.end(), w) != m.fileTags.end(); };
  const bool says = (hasLoopInfo && (li.loop || slicedLoop(li))) || tagged("loop");
  t.bpm = hasLoopInfo && li.bpm > 0 ? li.bpm : m.bpm;
  if (t.bpm <= 0) t.bpm = browse::bpmFromName(fs::path(path).filename().string());
  t.repeats = !tagged("one-shot") && (says || seconds >= 0.9);
  t.follows = (t.repeats && t.bpm > 0) || (hasLoopInfo && slicedLoop(li) && li.beats > 0);
  if (hasLoopInfo && (li.loop || slicedLoop(li)) && li.beats > 0) t.beats = li.beats * 4.0 / (li.sigDen > 0 ? li.sigDen : 4);  // K-627: its own word on its length
  return t;
}
}  // namespace

SoundTempo soundTempo(const std::string& path, double seconds) {
  browse::FileMeta m;
  if (!index().lookup(path, m)) m = browse::Index::describe(path, false);
  loopfile::Info li;
  bool has = false;
  return tempoFrom(path, m, seconds, li, has);
}

PreviewStart previewStart(App& a, const std::string& path) {
  if (!previewSync()) return PreviewStart::SyncOff;
  static std::string known;  // (the file is read once per selection and once more when its facts are in)
  static bool knownMeta = false, follows = false;
  browse::FileMeta meta;
  const bool has = index().lookup(path, meta) && meta.analysed;
  if (known != path || knownMeta != has) known = path, knownMeta = has, follows = soundTempo(path, meta.seconds).follows;
  if (!follows) return PreviewStart::NoTempo;
  return a.engine.playing() ? PreviewStart::Waits : PreviewStart::Stopped;
}

void previewRendered(App& a, const std::string& path, SamplePtr s, const PreviewInfo& info, const Song& one, double startNorm, bool exact) {
  AudioEngine::PreviewOptions opt;
  opt.sampleBpm = one.tempo;
  opt.loopBeats = one.playlist.empty() ? 0.0 : static_cast<double>(one.playlist[0].length) / one.ppq;
  opt.synced = previewSync() && soundTempo(path, s->seconds()).repeats;
  opt.quant = quantNow();
  opt.startNorm = startNorm;
  opt.exact = exact;
  a.engine.preview(std::move(s), opt, info);
}

void previewDecoded(App& a, const std::string& path, SamplePtr s, const PreviewInfo& info, double startNorm, bool exact) {
  // Remember what we learnt (files outside the indexed folders too).
  browse::FileMeta meta;
  if (!index().lookup(path, meta) || !meta.analysed) {
    meta = browse::Index::describe(path, false);
    meta.analysed = true;
    meta.seconds = s->seconds();
    meta.rate = s->sampleRate;
    meta.channels = s->left == s->right ? 1 : 2;
    meta.peaks = browse::encodePeaks(browse::computePeaks(s->left, s->right, 64));
    if (meta.bpm <= 0) meta.bpm = browse::wavAcidTempo(path);
    if (meta.bpm <= 0) {
      auto tags = browse::autoTags(path);
      if (std::find(tags.begin(), tags.end(), "loop") != tags.end()) meta.bpm = browse::bpmFromLength(meta.seconds);
    }
    index().put(meta);
  }
  loopfile::Info li;
  bool hasLoopInfo = false;
  const SoundTempo t = tempoFrom(path, meta, s->seconds(), li, hasLoopInfo);

  // K-161: a sliced loop previews at the song tempo (with K-407 phase lock + K-417 pitch).
  if (previewSync() && hasLoopInfo && slicedLoop(li) && li.beats > 0 && a.doc.song().tempo > 0 && s->sampleRate > 0) {
    const double songBpm = a.doc.song().tempo;
    static std::string lastKey;
    static SamplePtr last;
    const std::string key = path + "@" + std::to_string(songBpm);
    if (key != lastKey || !last) {
      const double framesPerBeat = 60.0 / songBpm * 4.0 / (li.sigDen > 0 ? li.sigDen : 4) * s->sampleRate;
      const size_t total = static_cast<size_t>(std::max(1.0, li.beats * framesPerBeat));
      auto r = std::make_shared<Sample>();
      r->path = s->path;
      r->sampleRate = s->sampleRate;
      r->left.assign(total, 0.0f);
      r->right.assign(total, 0.0f);
      for (size_t k = 0; k < li.slices.size(); ++k) {
        const loopfile::Slice& sl = li.slices[k];
        if (sl.muted) continue;
        const size_t at = static_cast<size_t>(std::max(0.0, sl.beat * framesPerBeat));
        const size_t until = k + 1 < li.slices.size() ? static_cast<size_t>(std::max(0.0, li.slices[k + 1].beat * framesPerBeat)) : total;
        const size_t n = std::min({static_cast<size_t>(std::max<int64_t>(0, sl.length)), until > at ? until - at : 0, total - std::min(total, at),
                                   s->frames() - std::min(s->frames(), static_cast<size_t>(sl.start))});
        const size_t fade = std::min<size_t>(n / 2, 64);
        for (size_t i = 0; i < n; ++i) {
          const float g = i + fade >= n ? static_cast<float>(n - i) / static_cast<float>(fade + 1) : 1.0f;
          r->left[at + i] += s->left[static_cast<size_t>(sl.start) + i] * g;
          r->right[at + i] += s->right[static_cast<size_t>(sl.start) + i] * g;
        }
      }
      last = r;
      lastKey = key;
    }
    AudioEngine::PreviewOptions opt;
    opt.synced = true;
    opt.sampleBpm = songBpm;  // already rendered at songBpm; AudioEngine tracks live tempo changes + phase lock
    opt.loopBeats = t.beats;
    opt.quant = quantNow();
    opt.exact = exact;
    opt.speedMult = previewSpeedMult();
    opt.pitchSemitones = previewPitchSt();
    opt.startNorm = startNorm;
    a.engine.preview(last, opt, info);
    return;
  }

  // K-407 + K-416 + K-417: realtime stretched preview on the audio thread (zero RT allocs).
  AudioEngine::PreviewOptions opt;
  opt.synced = previewSync() && t.repeats && t.bpm > 0;
  opt.sampleBpm = opt.synced ? t.bpm : 0.0;
  opt.loopBeats = opt.synced ? t.beats : 0.0;
  opt.quant = quantNow();
  opt.exact = exact;
  opt.speedMult = previewSpeedMult();
  opt.pitchSemitones = previewPitchSt();
  opt.startNorm = startNorm;
  a.engine.preview(s, opt, info);
}

}  // namespace gl::browserui
