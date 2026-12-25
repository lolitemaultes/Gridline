// Gridline - "scribe" pack, interface side (K-84 phase 5): the clip link ("Edit notes" in every
// layout's audio clip menu, its "Note edits" submenu and its window), the plugin's editor, and the
// tick that feeds the background service (engine/pitch/ScribeLink.h) and writes its results back.
//
// Both windows host the note canvas (scribe_canvas.h, K-84 phase 6): the clip window from "Edit notes"
// and the gl.scribe plugin's editor show the same editor.
#include "scribe_ui.h"
#include "../../../third_party/imgui/imgui_internal.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <limits>
#include <set>
#include <string>
#include "../../app/App.h"
#include "../../core/ClipLock.h"
#include "../../core/SongTools.h"
#include "../../app/AudioRecordUi.h"
#include "../../app/ContextMenus.h"
#include "../../app/DuskGridUi.h"
#include "../../app/DevSignal.h"
#include "../../app/EditorZoomUi.h"
#include "../../app/PluginUI.h"
#include "../../app/Theme.h"
#include "../../app/UrlImportUi.h"
#include "../../app/Widgets.h"
#include "../../core/Automation.h"
#include "../../core/MenuOps.h"
#include "../../core/HeldFeatures.h"
#include "../../core/ClipRate.h"
#include "../../core/I18n.h"
#include "../../core/MidiFile.h"
#include "../../core/Platform.h"
#include "../../engine/ClipOps.h"
#include "../../engine/ClipSource.h"
#include "../../engine/pitch/ScribeLink.h"
#include "../../engine/pitch/ScribePool.h"
#include "../PacksUi.h"
#include "../spacefx/k401fx_ui.h"
#include "scribe.h"
#include "scribe_canvas.h"
#include "scribe_song.h"
#include "scribe_take.h"

namespace fs = std::filesystem;

namespace gl::packs::scribe {

namespace {

namespace lk = pitch::link;
namespace sm = pitch::scribe;

namespace lg = dusk::lg;
// cleanup-079: the note canvas at its smallest: two octaves (14 px a semitone) under the ruler, header, options
// and status rows (126 px), a few px spare.
constexpr float kMinCanvasH = 126.f + 24.f * 14.f + 8.f;

std::set<ObjectId> gOpenClips;  // clips whose Scribe window is open
// 0.8.0 (phase C): where each Scribe instrument's editor was drawn last frame (a clip dragged out of the playlist
// over it becomes a drop on it).
struct WinArea {
  ImVec2 a, b;
  const void* root = nullptr;
  int frame = -10;
};
std::map<ObjectId, WinArea> gWinAreas;
// (dev, "scribe strip"): the source strip's row and controls as last drawn (screen px), and its file menu
struct StripGeo {
  int frame = -10;
  ImVec4 row{0, 0, 0, 0};
  bool captions = true, popup = false;
  ImVec4 popRect{0, 0, 0, 0};
  std::vector<std::pair<std::string, ImVec4>> items;
  void add(const char* name, ImVec2 a0, ImVec2 a1) {
    const ImVec2 p = edzoomui::toScreenHere(a0), q = edzoomui::toScreenHere(a1);
    items.push_back({name, ImVec4(p.x, p.y, q.x, q.y)});
  }
};
std::map<ObjectId, StripGeo> gStrip;
int gTick = 0;

const Clip* audioClip(const Song& s, ObjectId id) {
  const Clip* c = s.clip(id);
  return c && c->kind == ClipKind::Audio ? c : nullptr;
}

std::string clipTitle(const Song& s, const Clip& c) {
  if (!c.name.empty()) return c.name;
  const Channel* ch = s.channel(c.source);
  return ch ? ch->name : std::string("Audio clip");
}

int gParses = 0;  // (dev) clip models read from their text

// A clip's notes as last read from its text: read again only when the text changed (an undo, a collaborator,
// the service), so a drag does not parse and re-write the whole model twice a frame.
struct ClipRead {
  std::string text;
  lk::ClipLink link;  // (its model left empty: `model` holds it)
  sm::Model model;
};
std::map<ObjectId, ClipRead> gClipReads;
const ClipRead* readClip(ObjectId id, const std::string& text) {
  auto it = gClipReads.find(id);
  if (it != gClipReads.end() && it->second.text == text) return &it->second;
  ++gParses;
  ClipRead r;
  if (!lk::parseClipLink(text, r.link) || !sm::fromJson(r.link.model, r.model)) {
    gClipReads.erase(id);
    return nullptr;
  }
  r.link.model = Json();
  r.text = text;
  ClipRead& slot = gClipReads[id];
  slot = std::move(r);
  return &slot;
}

// One undo step on a clip's model (mergeKey folds a drag).
// `made`: the model as edited (the canvas draws it the same frame, not a frame late).
bool editClipModel(App& a, ObjectId id, const std::string& label, const std::function<bool(sm::Model&)>& fn, uint64_t mergeKey = 0,
                   sm::Model* made = nullptr) {
  const Clip* c = audioClip(a.doc.song(), id);
  const ClipRead* r = c ? readClip(id, c->scribe) : nullptr;
  if (!r) return false;
  const lk::ClipLink l = r->link;
  sm::Model m = r->model;
  if (!fn(m)) return false;
  if (!lk::modelFits(m)) {
    a.notify(i18n::tr("Scribe: too many edits on this clip to keep (over 2 MB); the last one was not made"), true);
    return false;
  }
  const std::string text = lk::clipLinkText(l, m);
  if (text == c->scribe) return false;
  if (!a.doc.editClip(id, label, [&](Clip& x) { x.scribe = text; }, mergeKey)) return false;
  if (const Clip* c2 = audioClip(a.doc.song(), id); c2 && c2->scribe == text) {
    ClipRead& slot = gClipReads[id];  // what was written is what the next frame reads
    slot.text = text, slot.link = l, slot.model = m;
  }
  if (made) *made = std::move(m);
  return true;
}

bool setClipBypass(App& a, ObjectId id, bool on) {
  const Clip* c = audioClip(a.doc.song(), id);
  lk::ClipLink l;
  if (!c || !lk::parseClipLink(c->scribe, l) || l.bypass == on) return false;
  l.bypass = on;
  const std::string text = lk::clipLinkText(l);
  return a.doc.editClip(id, on ? "bypass note edits" : "play note edits", [&](Clip& x) { x.scribe = text; });
}

bool removeClipLink(App& a, ObjectId id) {
  const Clip* c = audioClip(a.doc.song(), id);
  if (!c || c->scribe.empty()) return false;
  return a.doc.editClip(id, "remove note edits", [](Clip& x) { x.scribe.clear(); });
}

void exportClipMidi(App& a, ObjectId id, bool bends) {
  const Clip* c = audioClip(a.doc.song(), id);
  if (!c) return;
  const std::string name = clipTitle(a.doc.song(), *c) + " notes.mid";
  menus::fileDialog(a, i18n::tr("Export notes as MIDI"), true, {".mid"}, name, [&a, id, bends](const std::string& path) {
    const Clip* k = audioClip(a.doc.song(), id);
    MidiFileData d;
    auto ana = bends && k ? lk::Service::get().analysis(lk::clipOwner(k->id)) : nullptr;
    if (!k || !lk::clipNotesToMidi(a.doc.song(), *k, d, ana.get())) {
      a.notify(i18n::tr("Scribe: no notes to export yet"), true);
      return;
    }
    std::string err;
    if (writeMidiFile(path, d, &err)) a.notify(i18n::tr("Notes exported as MIDI"));
    else a.notify(std::string(i18n::tr("Could not write the MIDI file: ")) + err, true);
  });
}

// Source seconds <-> song ticks for a clip (as the engine plays it) or the plugin (its start beat): scribe_song.h.
void setTime(CanvasHost& h, SongTime tm) {
  auto t = std::make_shared<const SongTime>(std::move(tm));
  h.tickOfSec = [t](double sec) { return t->tickOf(sec); };
  h.secOfTick = [t](double tick) { return t->secOf(tick); };
}

// The window of one linked clip: the note canvas.
void drawClipWindow(App& a, ObjectId id, bool& open) {
  const Song& s = a.doc.song();
  const Clip* c = audioClip(s, id);
  if (!c || c->scribe.empty()) {
    open = false;
    return;
  }
  CanvasHost h;
  const ClipRead* rd = readClip(id, c->scribe);
  if (!rd) {
    open = false;
    return;
  }
  h.model = rd->model;
  {  // K-477 H5: a take on the song's key: the key where the clip starts
    const auto keys = ops::harmonyTimeline(s, std::numeric_limits<int32_t>::max());
    sm::applySongKey(h.model, keys.data(), static_cast<int>(keys.size()), static_cast<double>(c->start));
  }
  const lk::ClipLink& l = rd->link;
  const Channel* ch = s.channel(c->source);
  h.key = "clip:" + std::to_string(id);
  h.owner = lk::clipOwner(id);
  h.object = id;
  h.isClip = true;
  h.title = clipTitle(s, *c);
  h.source = ch && !ch->plugin.data.empty() ? sampleCache().request(ch->plugin.data) : nullptr;
  h.parsed = true;
  h.bypass = l.bypass;
  h.status = lk::Service::get().status(h.owner);
  // (the edited model is drawn this frame: `h` lives for the frame, as long as the canvas calls this)
  h.edit = [&a, &h, id](const char* label, const std::function<bool(sm::Model&)>& fn, uint64_t merge) {
    sm::Model made;
    if (!editClipModel(a, id, label, fn, merge, &made)) return false;
    h.made = std::move(made), h.hasMade = true;
    return true;
  };
  h.setBypass = [&a, id](bool on) { setClipBypass(a, id, on); };
  h.exportMidi = [&a, id](bool bends) { exportClipMidi(a, id, bends); };
  h.bounce = [&a, id] { a.later([&a, id] { bounceClipEdits(a, id); }); };
  if (ch) setTime(h, clipTime(s, *c));
  const std::string title = std::string(i18n::tr("Scribe")) + ": " + h.title + "###scribeclip" + std::to_string(id);
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  const ImVec2 want(std::min(1180.f, vp->WorkSize.x - 40), std::min(720.f, vp->WorkSize.y - 40));
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + (vp->WorkSize.x - want.x) * 0.5f, vp->WorkPos.y + (vp->WorkSize.y - want.y) * 0.5f), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize(want, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(760.f, want.x), std::min(480.f, want.y)), ImVec2(FLT_MAX, FLT_MAX));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  const bool vis = ImGui::Begin(title.c_str(), &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  if (vis) drawCanvas(a, h, ImGui::GetContentRegionAvail());
  ImGui::End();
}

// Writes a seeded model back (not an undo step: it is derived from the analysis).
void writeClipModel(App& a, ObjectId id, const std::string& before, const lk::ClipLink& l, const sm::Model& m) {
  const std::string text = lk::clipLinkText(l, m);
  a.doc.patchSong([&](Song& s) {
    if (Clip* c = s.clip(id); c && c->scribe == before) c->scribe = text;
  });
}

void tickService(App& a) {
  pitch::ScribePool::get().setQuiet(a.engine.playing());  // one Scribe thread while the song plays or records
  if (++gTick % 3 != 0) return;
  lk::Service& svc = lk::Service::get();
  svc.setFolders(a.projectPath.empty() ? std::string() : fs::path(a.projectPath).parent_path().string(), (fs::path(platform::cacheRoot()) / "scribe").string());
  const Song& s = a.doc.song();
  std::vector<std::pair<ObjectId, std::string>> clips;
  for (const Clip& c : s.playlist)
    if (c.kind == ClipKind::Audio && !c.scribe.empty()) clips.push_back({c.id, c.scribe});
  for (const auto& [id, text] : clips) {
    const Song& cur = a.doc.song();
    const Clip* c = audioClip(cur, id);
    const Channel* ch = c ? cur.channel(c->source) : nullptr;
    lk::ClipLink l;
    sm::Model m;
    if (!ch || ch->plugin.data.empty() || !lk::parseClipLink(text, l) || !sm::fromJson(l.model, m)) continue;
    sm::Model wb;
    if (svc.update(lk::clipOwner(id), sampleCache().request(ch->plugin.data), m, &wb)) writeClipModel(a, id, text, l, wb);
    const lk::Status st = svc.status(lk::clipOwner(id));
    if (!m.notes.empty()) devsig::reach("scribe-seeded:" + std::to_string(id));
    const Song& now = a.doc.song();  // the write above may have replaced the song
    c = audioClip(now, id);
    ch = c ? now.channel(c->source) : nullptr;
    if (c && ch && st.takeReady && !l.bypass) {
      const ClipSource cs = clipSourceIfReady(*ch, *c);
      if (cs.sample && cs.sample->path.find("takes") != std::string::npos) devsig::reach("scribe-take:" + std::to_string(id));
    }
  }
  std::vector<std::pair<ObjectId, std::string>> plugs;
  for (const Channel& ch : a.doc.song().channels)  // the writes above may have replaced the song
    if (ch.plugin.type == kType && !ch.plugin.data.empty()) plugs.push_back({ch.id, ch.plugin.model});
  for (const auto& plug : plugs) {
    const ObjectId id = plug.first;
    const std::string& text = plug.second;
    const Channel* ch = a.doc.song().channel(id);
    if (!ch) continue;
    sm::Model m;
    Json j;
    if (!text.empty() && (!jsonParse(text, j) || !sm::fromJson(j, m))) continue;
    sm::Model wb;
    if (!svc.update(lk::pluginOwner(ch->plugin.data, id), sampleCache().request(ch->plugin.data), m, &wb)) {
      if (!m.notes.empty()) devsig::reach("scribe-plugin-seeded:" + std::to_string(id));
      continue;
    }
    const std::string out = jsonCompact(sm::toJson(wb));
    const std::string before = text;
    a.doc.patchSong([&](Song& x) {
      if (Channel* k = x.channel(id); k && k->plugin.model == before) k->plugin.model = out;
    });
    if (!wb.notes.empty()) devsig::reach("scribe-plugin-seeded:" + std::to_string(id));
  }
}

}  // namespace

int devParseCount() { return gParses; }

ObjectId windowAt(const App& a, float x, float y) {
  const ImVec2 m(x, y);
  if (!held::scribe()) return kNoId;
  const int now = ImGui::GetFrameCount();
  const ImGuiWindow* h = GImGui->HoveredWindow;
  for (const auto& [id, w] : gWinAreas) {
    if (w.frame < now - 1 || m.x < w.a.x || m.x >= w.b.x || m.y < w.a.y || m.y >= w.b.y) continue;
    if (h && h->RootWindow != w.root) continue;  // (another window in front of it)
    const Channel* c = a.doc.song().channel(id);
    if (c && c->plugin.type == kType) return id;
  }
  return kNoId;
}

bool editClipNotes(App& a, ObjectId id) {
  if (!held::scribe()) return false;  // held for 0.8.0 (core/HeldFeatures.h)
  const Song& s = a.doc.song();
  const Clip* c = audioClip(s, id);
  const Channel* ch = c ? s.channel(c->source) : nullptr;
  if (!ch || ch->plugin.data.empty()) return false;
  gOpenClips.insert(id);
  if (!c->scribe.empty()) return false;
  const std::string text = lk::newClipLinkText();
  return a.doc.editClip(id, "edit notes", [&](Clip& x) { x.scribe = text; });
}

bool bounceClipEdits(App& a, ObjectId id) {
  if (!held::scribe()) return false;
  const Song& s = a.doc.song();
  const Clip* c = audioClip(s, id);
  const Channel* ch = c ? s.channel(c->source) : nullptr;
  if (!ch || c->scribe.empty() || ch->plugin.data.empty()) return false;
  const SamplePtr raw = sampleCache().get(ch->plugin.data);
  const SamplePtr take = raw ? lk::Service::get().takeForLink(lk::clipOwner(id), c->scribe, raw, false) : nullptr;
  if (!take || take->path.empty()) {
    a.notify(i18n::tr("Scribe: the edits are still rendering (or there are none); bounce once the edited take plays"), true);
    return false;
  }
  const std::string dir = renderedDir(a);
  std::error_code ec;
  fs::create_directories(dir, ec);
  std::string base = ch->name.empty() ? std::string("Audio") : ch->name;
  for (char& k : base)
    if (k == '/' || k == '\\' || k == ':') k = '_';
  const std::string dest = (fs::path(dir) / (base + " (notes) " + fs::path(take->path).stem().string().substr(0, 8) + ".wav")).string();
  fs::copy_file(take->path, dest, fs::copy_options::skip_existing, ec);
  if (ec && !fs::exists(dest)) {
    a.notify(std::string(i18n::tr("Could not write the bounced file: ")) + ec.message(), true);
    return false;
  }
  const ObjectId srcCh = ch->id;
  ObjectId nid = kNoId;
  if (!a.doc.editSong("bounce note edits", [&](Song& x) {
    const int idx = x.channelIndex(srcCh);
    Clip* k = x.clip(id);
    if (idx < 0 || !k) return;
    Channel copy = x.channels[static_cast<size_t>(idx)];
    nid = x.allocateId();
    copy.id = nid;
    copy.name += " (notes)";
    copy.layer.clear();
    copy.plugin.data = dest;
    x.channels.insert(x.channels.begin() + idx + 1, copy);
    k->source = nid;
    k->scribe.clear();
  })) return false;
  // (the clip's window closes itself on the next frame: drawWindows may be iterating gOpenClips now)
  if (nid != kNoId) a.notify(i18n::tr("Note edits bounced: the clip plays the edited take (undo brings the edits back)"));
  return nid != kNoId;
}

// 0.8.0: a clip's audio, trims, fades, gain, place and notes into a Scribe (scribe_take.h: sendClip).
ObjectId clipIntoScribeImpl(App& a, ObjectId id, ObjectId scribe, int insertAt, const char*) {
  std::string why;
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 44100.0;
  const ObjectId made = take::sendClip(a.doc, id, scribe, insertAt, renderedDir(a), sr, &why,
                                       [&a](Document&, const std::string& type, const std::string& data) { return a.addInstrument(type, data); });
  if (made == kNoId && !why.empty()) a.notify(std::string(i18n::tr("Scribe: ")) + why, true);
  return made;
}

bool sendClipToScribe(App& a, ObjectId id) {
  if (clipIntoScribeImpl(a, id, kNoId, -1, "send to Scribe") == kNoId) return false;
  a.notify(i18n::tr("Sent to Scribe: it plays the clip's audio in time with the song (the clip is muted)"));
  return true;
}

ObjectId clipIntoScribe(App& a, ObjectId clip, ObjectId scribe, int insertAt) {
  return clipIntoScribeImpl(a, clip, scribe, insertAt, scribe == kNoId ? "new Scribe from clip" : "clip into Scribe");
}

bool clipMenuItems(App& a, ObjectId id) {
  if (!held::scribe()) return false;  // held for 0.8.0: no Note edits rows (a clip's saved edits stay as they are)
  const Song& s = a.doc.song();
  const Clip* c = audioClip(s, id);
  if (!c) return false;
  const Channel* ch = s.channel(c->source);
  const bool hasFile = ch && !ch->plugin.data.empty();
  const bool linked = !c->scribe.empty(), locked = cliplock::locked(s, id);  // K-581
  // One row at the top level (K-456 keeps the clip menus short): the submenu opens with Edit notes.
  if (!ImGui::BeginMenu(i18n::tr("Note edits"))) {
    ui::Hint("Scribe: the clip's sung or played notes one by one (pitch, timing, level); the original file is kept");
    return false;
  }
  bool done = false;
  if (ImGui::MenuItem(i18n::tr("Edit notes"), nullptr, false, hasFile && (linked || !locked))) done = editClipNotes(a, id);
  ui::Hint(locked && !linked ? "Track locked" : "Opens the clip's notes in the Scribe window; the original file is kept");
  ImGui::Separator();
  lk::ClipLink l;
  sm::Model m;
  const bool parsed = linked && lk::parseClipLink(c->scribe, l) && sm::fromJson(l.model, m);
  const lk::Status st = linked ? lk::Service::get().status(lk::clipOwner(id)) : lk::Status{};
  if (!done && ImGui::MenuItem(i18n::tr("Bypass note edits"), nullptr, parsed && l.bypass, parsed && !locked)) done = setClipBypass(a, id, !l.bypass);
  ui::Hint("Plays the original audio; the edits are kept");
  if (!done && ImGui::MenuItem(i18n::tr("Bounce note edits"), nullptr, false, parsed && st.takeReady && !l.bypass && !locked)) done = bounceClipEdits(a, id);
  ui::Hint("The clip plays the edited take as a new audio file (undoable)");
  if (!done && ImGui::MenuItem(i18n::tr("Remove note edits"), nullptr, false, linked && !locked)) done = removeClipLink(a, id);
  ImGui::Separator();
  if (!done && ImGui::MenuItem(i18n::tr("Export notes as MIDI..."), nullptr, false, parsed && !m.notes.empty())) exportClipMidi(a, id, false);
  if (!done && ImGui::MenuItem(i18n::tr("Send to Scribe"), nullptr, false, hasFile && !locked)) done = sendClipToScribe(a, id);  // (it mutes the clip)
  ui::Hint(locked ? "Track locked" : "A Scribe instrument with this clip's audio and notes, in time with the song");
  ImGui::EndMenu();
  return done;
}

void drawWindows(App& a) {
  if (!held::scribe()) return;  // held for 0.8.0: no service, no windows
  tickService(a);
  for (auto it = gOpenClips.begin(); it != gOpenClips.end();) {
    bool open = true;
    drawClipWindow(a, *it, open);
    it = open ? std::next(it) : gOpenClips.erase(it);
  }
}

bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args) {
  if (cmd != "scribe" || !held::scribe()) return false;
  if (canvasDevCommand(a, args)) return true;
  if (!args.empty() && args[0] == "strip") {
    // "strip [tag]": the source strip of each open Scribe editor (screen px x0 y0 x1 y1): its row, every control, its
    // file menu when open, and whether the value fields show their captions
    const char* tag = args.size() > 1 ? args[1].c_str() : "-";
    for (const auto& [id, g] : gStrip) {
      if (g.frame < ImGui::GetFrameCount() - 3) continue;
      auto pr = [tag, id = id](const std::string& what, ImVec4 r) {
        std::printf("scribe strip %s %llu %s %.0f %.0f %.0f %.0f\n", tag, static_cast<unsigned long long>(id), what.c_str(), static_cast<double>(r.x),
                    static_cast<double>(r.y), static_cast<double>(r.z), static_cast<double>(r.w));
      };
      pr("row", g.row);
      for (const auto& [n, r] : g.items) pr("item " + n, r);
      if (g.popup) pr("menu", g.popRect);
      std::printf("scribe strip %s %llu captions %d\n", tag, static_cast<unsigned long long>(id), g.captions ? 1 : 0);
    }
    std::fflush(stdout);
    return true;
  }
  if (args.size() > 1 && args[0] == "cost") {
    // "cost <clip>": what one frame of a drag on the clip costs in reading and writing its notes' text: a full
    // read (link + model), a write, and the copy of an already-read model (ms, the mean of 5)
    const Clip* c = audioClip(a.doc.song(), static_cast<ObjectId>(std::strtoull(args[1].c_str(), nullptr, 10)));
    if (!c || c->scribe.empty()) {
      std::printf("scribe cost: no linked clip %s\n", args[1].c_str());
    } else {
      using clk = std::chrono::steady_clock;
      auto ms = [](clk::time_point t) { return std::chrono::duration<double, std::milli>(clk::now() - t).count() / 5.0; };
      lk::ClipLink l;
      sm::Model m;
      clk::time_point t = clk::now();
      for (int i = 0; i < 5; ++i) lk::parseClipLink(c->scribe, l), sm::fromJson(l.model, m);
      const double read = ms(t);
      t = clk::now();
      std::string text;
      for (int i = 0; i < 5; ++i) text = lk::clipLinkText(l, m);
      const double write = ms(t);
      t = clk::now();
      size_t keep = 0;
      for (int i = 0; i < 5; ++i) {
        const sm::Model copy = m;
        keep += copy.notes.size();
      }
      const double copy = ms(t);
      std::printf("scribe cost clip %s notes %d text %zu bytes read %.2f ms write %.2f ms copy %.3f ms (%zu)\n", args[1].c_str(),
                  static_cast<int>(m.notes.size()), c->scribe.size(), read, write, copy, keep / 5);
    }
    std::fflush(stdout);
    return true;
  }
  // 0.8.0 (phases D, E): "record <channel id> on|off", "recfilter on|off", "export <channel id> <path>",
  // "render <channel id>", "place <channel id>", "topattern <channel id>", "loadtake <channel id> <clip id>"
  if (!args.empty() && args.size() >= 2 && (args[0] == "record" || args[0] == "recfilter" || args[0] == "export" || args[0] == "render" ||
                                            args[0] == "place" || args[0] == "topattern" || args[0] == "loadtake")) {
    const ObjectId ch = static_cast<ObjectId>(std::strtoull(args[1].c_str(), nullptr, 10));
    bool ok = false;
    std::string why;
    if (args[0] == "record") ok = setRecord(a, ch, args.size() < 3 || args[2] != "off");
    else if (args[0] == "recfilter") ok = (setRecordThenEditNotes(args[1] != "off"), true);
    else if (args[0] == "export" && args.size() >= 3) ok = take::writeSpan(a.doc.song(), ch, args[2], &why);
    else if (args[0] == "render") ok = renderTakeInPlace(a, ch);
    else if (args[0] == "place") ok = placeTakeOnPlaylist(a, ch);
    else if (args[0] == "topattern") ok = notesToPattern(a, ch);
    else if (args[0] == "loadtake" && args.size() >= 3) ok = take::loadTake(a.doc, ch, static_cast<ObjectId>(std::strtoull(args[2].c_str(), nullptr, 10)));
    std::printf("scribe %s %s: %s %s\n", args[0].c_str(), args[1].c_str(), ok ? "ok" : "failed", why.c_str());
    std::fflush(stdout);
    return true;
  }
  std::printf("scribe state %s\n", args.empty() ? "" : args[0].c_str());
  const Song& s = a.doc.song();
  for (const Clip& c : s.playlist) {
    if (c.kind != ClipKind::Audio || (c.scribe.empty() && !gOpenClips.count(c.id))) continue;
    const Channel* ch = s.channel(c.source);
    lk::ClipLink l;
    sm::Model m;
    const bool ok = lk::parseClipLink(c.scribe, l) && sm::fromJson(l.model, m);
    const lk::Status st = lk::Service::get().status(lk::clipOwner(c.id));
    const ClipSource cs = ch ? clipSourceIfReady(*ch, c) : ClipSource{};
    std::printf("scribe clip %u linked %d bypass %d notes %d phase %s edited %d take %d plays %s window %d\n", c.id, ok ? 1 : 0, l.bypass ? 1 : 0,
                static_cast<int>(m.notes.size()), lk::phaseName(st.phase), st.edited ? 1 : 0, st.takeReady ? 1 : 0,
                cs.sample ? cs.sample->path.c_str() : "(none)", gOpenClips.count(c.id) ? 1 : 0);
    // K-84 phase 6: each note (1-based, model order) as the canvas draws it
    for (size_t i = 0; ok && i < m.notes.size(); ++i) {
      const sm::NoteEdit& n = m.notes[i];
      std::printf("scribe clip %u note %d %s on %d pitch %.3f orig %.3f t %lld %lld o %lld %lld gain %.2f drift %.2f vib %.2f\n", c.id, static_cast<int>(i + 1), n.id.c_str(),
                  n.on ? 1 : 0, static_cast<double>(n.pitch), static_cast<double>(n.orig), static_cast<long long>(n.t0), static_cast<long long>(n.t1),
                  static_cast<long long>(n.o0), static_cast<long long>(n.o1), static_cast<double>(n.gainDb), static_cast<double>(n.drift), static_cast<double>(n.vib));
    }
    std::printf("scribe clip %u key %d mask %d ref %.1f off %.3f\n", c.id, m.g.key, static_cast<int>(m.g.mask), m.g.ref, 12.0 * std::log2(std::max(1.0, m.g.ref) / 440.0));
  }
  for (const Clip& c : s.playlist)
    if (c.kind == ClipKind::Audio && c.scribe.empty())
      if (const Channel* ch = s.channel(c.source)) std::printf("scribe plain clip %u plays %s\n", c.id, ch->plugin.data.c_str());
  for (const Clip& c : s.playlist)  // 0.8.0: every audio clip's place, trims, mute and take
    if (c.kind == ClipKind::Audio)
      std::printf("scribe clip more %u muted %d start %lld length %lld from %.4f to %.4f take %d group %u linked %d\n", c.id, c.muted ? 1 : 0,
                  static_cast<long long>(c.start), static_cast<long long>(c.length), c.audioStart, c.audioEnd, c.take, c.takeGroup, c.scribe.empty() ? 0 : 1);
  // the gl.scribe instruments: the audio each one finds its notes in, and the notes found so far
  for (const Channel& ch : s.channels) {
    if (ch.plugin.type != kType) continue;
    sm::Model m;
    Json j;
    const bool ok = !ch.plugin.model.empty() && jsonParse(ch.plugin.model, j) && sm::fromJson(j, m);
    const lk::Status st = ch.plugin.data.empty() ? lk::Status{} : lk::Service::get().status(lk::pluginOwner(ch.plugin.data, ch.id));
    std::printf("scribe plugin %u notes %d phase %s audio %s\n", ch.id, ok ? static_cast<int>(m.notes.size()) : 0, lk::phaseName(st.phase),
                ch.plugin.data.empty() ? "(none)" : ch.plugin.data.c_str());
    {  // 0.8.0: where and how it plays, its takes, recording
      take::Plugin p;
      take::read(s, ch.id, p);
      const MixerTrack* mt = s.mixerTrack(ch.mixerTrack);
      ObjectId cur = kNoId;
      const size_t takes = take::takesOf(s, ch.id, &cur).size();
      std::printf("scribe plugin more %u muted %d start %.4f offset %.4f end %.4f fadein %.1f fadeout %.1f level %.2f mixer %d armed %d record %d takes %zu current %u\n",
                  ch.id, ch.muted ? 1 : 0, p.startBeat, p.offset, p.end, p.fadeIn * 1000.0, p.fadeOut * 1000.0, p.levelDb, s.mixerIndex(ch.mixerTrack),
                  mt && mt->armed ? 1 : 0, recordArmed(a, ch.id) ? 1 : 0, takes, cur);
    }
  }
  std::printf("scribe undo %zu\n", a.doc.history().position());
  std::fflush(stdout);
  return true;
}

bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp || sp->type != kType || !t.isChannel() || !held::scribe()) return false;
  PluginState st = *sp;
  st.data = path;
  st.model.clear();  // a new take: found afresh
  if (sp->data != path) {  // 0.8.0: another file plays whole (a trim made for the last one means nothing here)
    if (st.params.size() < static_cast<size_t>(PCount)) st.params.resize(PCount, 0.f);
    for (int k : {static_cast<int>(POffset), static_cast<int>(PEnd), static_cast<int>(PFadeIn), static_cast<int>(PFadeOut)}) st.params[static_cast<size_t>(k)] = 0.f;
  }
  setPluginState(a, t, st, "load audio into Scribe");
  return true;
}

bool dropOffersNew(const App& a, ObjectId channel) {
  if (!held::scribe()) return false;
  const Channel* ch = a.doc.song().channel(channel);
  if (!ch || ch->plugin.type != kType || ch->plugin.data.empty() || ch->plugin.model.empty()) return false;
  sm::Model m;
  Json j;
  return jsonParse(ch->plugin.model, j) && sm::fromJson(j, m) && !lk::modelNeutral(m);  // (seeded but untouched: nothing to lose)
}

ObjectId newScribeAt(App& a, ObjectId beside, const std::string& path, int insertAt, bool open) {
  const Channel* ch = a.doc.song().channel(beside);
  if (!ch || path.empty() || !held::scribe()) return kNoId;
  const ObjectId mixer = ch->mixerTrack;
  const int group = ch->group;
  a.doc.beginGroup("new Scribe");
  const ObjectId id = a.addInstrument(kType, path);
  if (id != kNoId) {
    a.doc.editChannel(id, "new Scribe", [&](Channel& x) {
      x.plugin.data = path;
      x.mixerTrack = mixer;  // (beside the Scribe it was dropped on, on its mixer track and in its display group)
      x.group = group;
    });
    const int at = insertAt >= 0 ? insertAt : a.doc.song().channelIndex(beside) + 1;
    if (at >= 0) a.doc.moveChannel(id, std::min(at, static_cast<int>(a.doc.song().channels.size()) - 1));
  }
  a.doc.endGroup();
  if (id != kNoId && open) {
    a.selectChannel(id);
    a.openChannelWindow(id);  // (its notes are found there)
  } else if (id != kNoId) {
    a.selectChannel(beside);  // (one of several: the Scribe dropped on stays the one shown, in every layout)
  }
  return id;
}

ObjectId newScribeBelow(App& a, ObjectId channel, const std::string& path) { return newScribeAt(a, channel, path, -1, true); }

std::string dropLabel(const App& a, ObjectId channel, const std::string& file, bool makeNew, int more) {
  const Channel* ch = a.doc.song().channel(channel);
  const std::string name = ch ? ch->name : std::string("Scribe");
  char b[640];
  if (makeNew && more > 0)
    std::snprintf(b, sizeof b, "%s", i18n::plural(more + 1, "Drop to make %d new Scribe below %s", "Drop to make %d new Scribes below %s, one for each file", name).c_str());
  else if (makeNew)
    std::snprintf(b, sizeof b, i18n::tr("Drop to make a new Scribe below %s with %s"), name.c_str(), file.c_str());
  else if (dropOffersNew(a, channel))
    std::snprintf(b, sizeof b, i18n::tr("Drop to replace the audio of %s with %s (its note edits go; undo brings them back)"), name.c_str(), file.c_str());
  else
    std::snprintf(b, sizeof b, i18n::tr("Drop to load %s into %s"), file.c_str(), name.c_str());
  std::string out = b;
  if (!makeNew && more == 1) {
    out += i18n::tr(", and make a new Scribe below it with the other file");
  } else if (!makeNew && more > 1) {
    std::snprintf(b, sizeof b, "%s", i18n::plural(more, ", and make %d new Scribe below it with the other file", ", and make %d new Scribes below it with the other files").c_str());
    out += b;
  }
  return out;
}

std::string refusedLabel(const std::string& file, bool folder) {
  char b[512];
  if (folder) std::snprintf(b, sizeof b, i18n::tr("Scribe takes audio files, not folders: drop the files from %s"), file.c_str());
  else std::snprintf(b, sizeof b, i18n::tr("Scribe finds notes in audio files: %s is not one"), file.c_str());
  return b;
}

std::string dropZoneText(bool makeNew, int files, bool edits) {
  char b[160];
  if (!edits) {
    if (files <= 1) return i18n::tr("Load into Scribe");
    if (files == 2) return i18n::tr("Load the first, a new Scribe below");
    std::snprintf(b, sizeof b, "%s", i18n::plural(files - 1, "Load the first, %d new Scribe below", "Load the first, %d new Scribes below").c_str());
    return b;
  }
  if (makeNew) {
    if (files <= 1) return i18n::tr("New Scribe with this audio");
    std::snprintf(b, sizeof b, "%s", i18n::plural(files, "%d new Scribe", "%d new Scribes").c_str());
    return b;
  }
  if (files <= 1) return i18n::tr("Replace the audio");
  if (files == 2) return i18n::tr("Replace the audio, a new Scribe below");
  std::snprintf(b, sizeof b, "%s", i18n::plural(files - 1, "Replace the audio, %d new below", "Replace the audio, %d new below").c_str());
  return b;
}


// ---------------------------------------------------------------- 0.8.0: recording into Scribe (phase D)
namespace {
bool gRecThenEdit = false;  // the record filter's "Audio, then edit notes"
// What a take may become, the app's way of making a channel (mixer routing, instrument tracks per layout).
ObjectId appChannel(App& a, Document&, const std::string& type, const std::string& data) { return a.addInstrument(type, data); }
}  // namespace

bool recordArmed(const App& a, ObjectId channel) {
  if (!held::scribe() || !take::recordTargets().count(channel)) return false;
  const Song& s = a.doc.song();
  const Channel* ch = s.channel(channel);
  const MixerTrack* m = ch ? s.mixerTrack(ch->mixerTrack) : nullptr;
  return ch && ch->plugin.type == kType && m && m->armed;
}

bool setRecord(App& a, ObjectId channel, bool on) {
  std::string why;
  if (!take::armRecord(a.doc, channel, on, &why)) {
    if (!why.empty()) a.notify(std::string(i18n::tr("Scribe: ")) + why, true);
    return false;
  }
  if (on) a.recAudio = true;  // (the record filter records audio)
  return true;
}

void recordFilterItem(App& a) {
  if (!held::scribe()) return;
  (void)a;
  ImGui::MenuItem(i18n::tr("Audio, then edit notes (armed tracks)"), nullptr, &gRecThenEdit);
  if (ImGui::IsItemHovered()) ui::Hint(i18n::tr("Each take lands on the playlist as usual and opens in Scribe when recording stops"));
}

bool recordThenEditNotes() { return gRecThenEdit; }
void setRecordThenEditNotes(bool on) { gRecThenEdit = on; }

void afterRecord(App& a, const std::vector<ObjectId>& clips) {
  if (!held::scribe() || clips.empty()) return;
  const uint64_t serial = a.doc.history().stateSerial();
  std::set<ObjectId> used;
  ObjectId open = kNoId;
  a.doc.amendStep(serial, [&] {
    // Scribes armed to record: the newest take on their mixer track (the last loop pass) loads in.
    for (ObjectId sc : std::vector<ObjectId>(take::recordTargets().begin(), take::recordTargets().end())) {
      const Song& s = a.doc.song();
      const Channel* ch = s.channel(sc);
      if (!ch || ch->plugin.type != kType) continue;
      const Clip* best = nullptr;
      for (ObjectId id : clips) {
        const Clip* c = s.clip(id);
        const Channel* src = c ? s.channel(c->source) : nullptr;
        if (!src || src->mixerTrack != ch->mixerTrack) continue;
        if (!best || c->take > best->take || (c->take == best->take && c->start > best->start)) best = c;
      }
      if (!best) continue;
      const ObjectId id = best->id;
      if (const Clip* c = s.clip(id); c && c->takeGroup != kNoId)  // (every pass is kept: muted, in its take lane)
        for (ObjectId other : clips)
          if (const Clip* o = a.doc.song().clip(other); o && o->takeGroup == c->takeGroup) used.insert(other);
      used.insert(id);
      take::loadTake(a.doc, sc, id);
      if (const Clip* c = a.doc.song().clip(id); c && c->takeGroup != kNoId) {
        const ObjectId g = c->takeGroup;
        a.doc.editSong("record into Scribe", [g](Song& x) {
          for (Clip& k : x.playlist)
            if (k.takeGroup == g) k.muted = true;
        });
      }
    }
    // The record filter's "Audio, then edit notes": every other take gets its notes (the clip link).
    if (gRecThenEdit)
      for (ObjectId id : clips) {
        const Clip* c = a.doc.song().clip(id);
        if (!c || c->kind != ClipKind::Audio || used.count(id) || !c->scribe.empty()) continue;
        const std::string text = lk::newClipLinkText();
        a.doc.editClip(id, "edit notes", [&](Clip& x) { x.scribe = text; });
        open = id;
      }
  });
  if (open != kNoId) gOpenClips.insert(open);  // the last take's window (its notes are found there)
  for (ObjectId sc : take::recordTargets())
    if (const Channel* ch = a.doc.song().channel(sc); ch && ch->plugin.type == kType) a.openChannelWindow(sc);
}

// ---------------------------------------------------------------- 0.8.0: what the take becomes (phase E)
bool exportTakeAudio(App& a, ObjectId channel) {
  take::Plugin p;
  if (!held::scribe() || !take::read(a.doc.song(), channel, p) || p.data.empty()) return false;
  menus::fileDialog(a, i18n::tr("Export the take as audio"), true, {".wav"}, p.name + " (take).wav", [&a, channel](const std::string& path) {
    std::string why;
    if (take::writeSpan(a.doc.song(), channel, path, &why)) a.notify(i18n::tr("Take exported as audio"));
    else a.notify(std::string(i18n::tr("Scribe: could not export the take: ")) + why, true);
  });
  return true;
}

bool renderTakeInPlace(App& a, ObjectId channel) {
  std::string why;
  const ObjectId clip = take::renderInPlace(a.doc, channel, renderedDir(a), &why);
  if (clip == kNoId) {
    a.notify(std::string(i18n::tr("Scribe: could not render in place: ")) + why, true);
    return false;
  }
  a.playlist.selected = {clip};
  a.notify(i18n::tr("Rendered in place: the take plays as an audio clip; Scribe is muted (undo brings it back)"));
  return true;
}

bool placeTakeOnPlaylist(App& a, ObjectId channel) {
  std::string why;
  const ObjectId clip = take::placeOnPlaylist(a.doc, channel, &why);
  if (clip == kNoId) {
    a.notify(std::string(i18n::tr("Scribe: could not place it on the playlist: ")) + why, true);
    return false;
  }
  a.playlist.selected = {clip};
  a.notify(i18n::tr("Placed on the playlist: the clip keeps the notes (Note edits on its menu); Scribe is muted"));
  return true;
}

bool notesToPattern(App& a, ObjectId channel) {
  std::string why;
  const ObjectId ch = take::notesToPattern(a.doc, channel, "gl.synth", &why,
                                           [&a](Document& d, const std::string& type, const std::string& data) { return appChannel(a, d, type, data); });
  if (ch == kNoId) {
    a.notify(std::string(i18n::tr("Scribe: no pattern made: ")) + why, true);
    return false;
  }
  a.selectChannel(ch);
  a.notify(i18n::tr("The notes are in a pattern on a new channel (swap its instrument as you like)"));
  return true;
}

void takeMenuItems(App& a, ObjectId channel) {
  take::Plugin p;
  const bool ok = held::scribe() && take::read(a.doc.song(), channel, p) && !p.data.empty();
  sm::Model m;
  Json j;
  const bool notes = ok && !p.model.empty() && jsonParse(p.model, j) && sm::fromJson(j, m) && !m.notes.empty();
  if (ImGui::MenuItem(i18n::tr("Export audio..."), nullptr, false, ok)) exportTakeAudio(a, channel);
  if (ImGui::IsItemHovered()) ui::Hint(i18n::tr("The edited take as a WAV file (the part Scribe plays)"));
  if (ImGui::MenuItem(i18n::tr("Render in place"), nullptr, false, ok)) a.later([&a, channel] { renderTakeInPlace(a, channel); });
  if (ImGui::IsItemHovered()) ui::Hint(i18n::tr("The edited take as an audio clip where Scribe plays it; Scribe is muted"));
  if (ImGui::MenuItem(i18n::tr("Place on the playlist"), nullptr, false, ok)) a.later([&a, channel] { placeTakeOnPlaylist(a, channel); });
  if (ImGui::IsItemHovered()) ui::Hint(i18n::tr("The audio as a clip that keeps its notes (Note edits on its menu); Scribe is muted"));
  if (ImGui::MenuItem(i18n::tr("Notes to a pattern"), nullptr, false, notes)) a.later([&a, channel] { notesToPattern(a, channel); });
  if (ImGui::IsItemHovered()) ui::Hint(i18n::tr("A new channel playing the notes from a pattern, where they are sung"));
}

// The take as a file to drag out (the plugin editor's header): written to Rendered once per drag.
std::string dragTakeFile(App& a, ObjectId channel) {
  take::Plugin p;
  if (!take::read(a.doc.song(), channel, p) || p.data.empty()) return std::string();
  std::string name = p.name.empty() ? std::string("Scribe") : p.name;
  for (char& k : name)
    if (k == '/' || k == '\\' || k == ':') k = '_';
  const std::string path = (fs::path(renderedDir(a)) / (name + " (take).wav")).string();
  std::string why;
  return take::writeSpan(a.doc.song(), channel, path, &why) ? path : std::string();
}

// 0.8.0: a Playback parameter as a value field of the source strip: its caption inside (dim), the value at the right
// (mono). It drags, wheels and types as a knob does (pui::dragParamItem: the same range, undo, reset and the
// automation menu on a right-click).
static void valueField(App& a, const PluginTarget& t, int param, const char* id, const char* caption, ImVec2 p, float w,
                       const std::function<std::string(double)>& fmt, StripGeo& geo) {
  const auto& P = theme::pal();
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  const auto d = describeParam(s, pid);
  const auto cur = getParam(s, pid);
  if (!d || !cur) return;
  double val = *cur;
  ImGui::SetCursorScreenPos(p);
  ImGui::InvisibleButton(id, ImVec2(w, tb::kRow));
  {
    ImGuiContext& g = *ImGui::GetCurrentContext();
    IMGUI_TEST_ENGINE_ITEM_INFO(g.LastItemData.ID, i18n::tr(caption), g.LastItemData.StatusFlags);
  }
  pui::devItemHere(pid);  // (the dev "atparam" aims at it)
  const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
  pui::dragParamItem(a, pid, *d, val, 160.f, true);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 q(p.x + w, p.y + tb::kRow);
  dl->AddRectFilled(p, q, ImGui::GetColorU32(hov || act ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg), theme::kRadiusBase);
  dl->AddRect(p, q, act ? P.hot : P.line, theme::kRadiusBase);
  const float fs = ImGui::GetFontSize();
  const std::string vs = fmt(val);
  ImFont* mono = a.fontMono ? a.fontMono : ImGui::GetFont();
  const float ms = fs * 0.92f;
  const float vw = mono->CalcTextSizeA(ms, 1e9f, 0, vs.c_str()).x;
  dl->PushClipRect(p, q, true);
  // K-539: the caption only where it fits beside the value (a long value ran over it: "Offs1850.00 s")
  if (geo.captions && p.x + 8 + ImGui::CalcTextSize(i18n::tr(caption)).x + 6 <= q.x - 8 - vw)
    dl->AddText(ImVec2(p.x + 8, std::floor(p.y + (tb::kRow - fs) * 0.5f)), P.textDim, i18n::tr(caption));
  dl->AddText(mono, ms, ImVec2(q.x - 8 - vw, std::floor(p.y + (tb::kRow - ms) * 0.5f)), P.text, vs.c_str());
  dl->PopClipRect();
  geo.add(id + 4, p, q);  // ("##sclevel": "level")
}

// 0.8.0: the source strip of the plugin editor: Load audio..., From URL, the take's handle and file (its menu: the
// recorded takes, what the take can become), Record | Bypass edits, Follow song | Level, Start, Offset, End. When the
// width runs short the file field narrows first, then the value fields drop their captions, then Load audio...
// and the switches shorten theirs.
static void drawSourceStrip(App& a, const PluginTarget& t, const PluginState& st0, float w) {
  const auto& P = theme::pal();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 o = ImGui::GetCursorScreenPos();
  constexpr float H = 40, pad = 8, gap = 8;
  StripGeo& geo = gStrip[t.owner];
  geo.items.clear();
  geo.frame = ImGui::GetFrameCount();
  geo.popup = false;
  {
    const ImVec2 r0 = edzoomui::toScreenHere(o), r1 = edzoomui::toScreenHere(ImVec2(o.x + w, o.y + H));
    geo.row = ImVec4(r0.x, r0.y, r1.x, r1.y);
  }
  dl->AddRectFilled(o, ImVec2(o.x + w, o.y + H), P.surface800);
  dl->AddLine(ImVec2(o.x, o.y + H - 0.5f), ImVec2(o.x + w, o.y + H - 0.5f), P.line);
  const float y = o.y + (H - tb::kRow) * 0.5f;
  const bool rec = t.isChannel() && recordArmed(a, t.owner);
  const char* recLabel = a.engine.recordingOn() && rec ? i18n::N_("Recording") : i18n::N_("Record");
  // the widths, folded as the room asks
  struct Fit {
    bool caps, longSwitch, longLoad;
  };
  auto widths = [&](const Fit& f, float& fixed) {
    const float loadW = tb::buttonW(f.longLoad ? i18n::N_("Load audio...") : i18n::N_("Load..."));
    const float byW = tb::buttonW(f.longSwitch ? i18n::N_("Bypass edits") : i18n::N_("Bypass"), 1);
    const float foW = tb::buttonW(f.longSwitch ? i18n::N_("Follow song") : i18n::N_("Follow"), 1);
    const float vals = f.caps ? 96 + 64 + 88 + 104 : 72 + 48 + 72 + 80;
    fixed = pad + loadW + gap + tb::kRow + gap + tb::kRow + gap + /*file*/ gap + tb::buttonW(recLabel, 3) + gap + 1 + gap + byW + gap + foW + gap + 1 + gap +
            vals + gap * 3 + pad;
    return std::array<float, 3>{loadW, byW, foW};
  };
  constexpr float fileMin = 144;
  Fit fit{true, true, true};
  float fixed = 0;
  widths(fit, fixed);
  if (w - fixed < fileMin) fit.caps = false, widths(fit, fixed);
  if (w - fixed < fileMin) fit.longLoad = false, fit.longSwitch = false, widths(fit, fixed);
  const auto ws = widths(fit, fixed);
  geo.captions = fit.caps;
  const float fileW = std::max(96.f, w - fixed);
  float x = o.x + pad;
  // Load audio..., From URL
  if (tb::button(a, "##scload", fit.longLoad ? i18n::N_("Load audio...") : i18n::N_("Load..."), ImVec2(x, y), ws[0], false,
                 i18n::N_("The audio Scribe finds the notes in (or drop a file on this window)")))
    menus::fileDialog(a, i18n::tr("Load audio into Scribe"), false, audioFileExtensions(), "",
                      [&a, t](const std::string& path) { loadAudioIntoPlugin(a, t, path); });
  geo.add("load", ImVec2(x, y), ImVec2(x + ws[0], y + tb::kRow));
  x += ws[0] + gap;
  if (tb::icon(a, "##scurl", "link", ImVec2(x, y), false, i18n::N_("From URL...: a web link's audio, its notes found"), true, "From URL..."))
    urlimportui::openForPlugin(a, t, 0);
  geo.add("url", ImVec2(x, y), ImVec2(x + tb::kRow, y + tb::kRow));
  x += tb::kRow + gap;
  // the take's handle: drag the edited take out (the playlist, a sampler, a file manager)
  {
    static std::string dragPath;  // (written once per drag)
    const bool can = t.isChannel() && !st0.data.empty();
    tb::icon(a, "##sctakedrag", "audio-waveform", ImVec2(x, y), false, i18n::N_("Drag the edited take out: onto the playlist, a sampler or a file manager"), can);
    if (can && ImGui::BeginDragDropSource()) {
      if (dragPath.empty()) dragPath = dragTakeFile(a, t.owner);
      if (!dragPath.empty()) {
        ImGui::SetDragDropPayload("GL_FILE", dragPath.data(), dragPath.size());
        ui::DragPreview(ui::Icon::Wave, fs::path(dragPath).filename().string().c_str(), theme::rgb(theme::role::kPaint));
      } else {
        ImGui::TextUnformatted(i18n::tr("No take to drag yet"));
      }
      ImGui::EndDragDropSource();
    } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      dragPath.clear();
    }
    geo.add("handle", ImVec2(x, y), ImVec2(x + tb::kRow, y + tb::kRow));
    x += tb::kRow + gap;
  }
  // the file: its menu holds the recorded takes and what the take can become
  {
    ObjectId curTake = kNoId;
    const std::vector<ObjectId> takes = t.isChannel() ? take::takesOf(a.doc.song(), t.owner, &curTake) : std::vector<ObjectId>{};
    const std::string file = st0.data.empty() ? std::string(i18n::tr("No audio loaded")) : fs::path(st0.data).filename().string();
    const bool menu = t.isChannel() && !st0.data.empty();
    if (tb::field(a, "##scfile", file.c_str(), ImVec2(x, y), fileW, st0.data.empty() ? nullptr : i18n::N_("The take: its recorded takes and what it can become"),
                  menu, false, true, 0, "Scribe file") &&
        menu)
      ImGui::OpenPopup("##sctakes");
    if (!st0.data.empty()) {  // the length, right in the field before its chevron
      SamplePtr src = sampleCache().request(st0.data);
      if (src && src->sampleRate > 0) {
        const double sec = static_cast<double>(src->frames()) / src->sampleRate;
        char b[32];
        std::snprintf(b, sizeof b, "%d:%04.1f", static_cast<int>(sec / 60), std::fmod(sec, 60.0));
        ImFont* mono = a.fontMono ? a.fontMono : ImGui::GetFont();
        const float ms = ImGui::GetFontSize() * 0.92f, bw = mono->CalcTextSizeA(ms, 1e9f, 0, b).x;
        const float bx = x + fileW - (menu ? 22.f : 8.f) - bw;
        const float nameEnd = x + 8 + ImGui::CalcTextSize(file.c_str()).x + 12;
        if (bx > nameEnd) dl->AddText(mono, ms, ImVec2(bx, std::floor(y + (tb::kRow - ms) * 0.5f)), P.textDim, b);
      }
    }
    geo.add("file", ImVec2(x, y), ImVec2(x + fileW, y + tb::kRow));
    tb::menuUnder();
    if (ImGui::BeginPopup("##sctakes")) {
      geo.popup = true;
      const ImGuiWindow* pw = ImGui::GetCurrentWindow();
      geo.popRect = ImVec4(pw->Pos.x, pw->Pos.y, pw->Pos.x + pw->Size.x, pw->Pos.y + pw->Size.y);
      if (takes.size() > 1) {
        ImGui::TextDisabled("%s", i18n::tr("Takes"));
        const Song& s = a.doc.song();
        for (ObjectId id : takes) {
          const Clip* c = s.clip(id);
          if (!c) continue;
          char lab[96];
          std::snprintf(lab, sizeof lab, i18n::tr("Take %d"), c->take + 1);
          if (ImGui::MenuItem(lab, nullptr, id == curTake) && id != curTake) a.later([&a, t, id] { take::loadTake(a.doc, t.owner, id); });
        }
        ImGui::Separator();
      }
      ImGui::TextDisabled("%s", i18n::tr("Use the take"));
      takeMenuItems(a, t.owner);
      ImGui::EndPopup();
    }
    x += fileW + gap;
  }
  // Record
  {
    const float rw = tb::buttonW(recLabel, 3);
    if (tb::button(a, "##screc", recLabel, ImVec2(x, y), rw, rec, i18n::N_("Records into Scribe: arms the mixer track it plays on; when recording stops the newest take loads here"),
                   t.isChannel(), 3) &&
        t.isChannel())
      a.later([&a, t, rec] { setRecord(a, t.owner, !rec); });
    geo.add("record", ImVec2(x, y), ImVec2(x + rw, y + tb::kRow));
    x += rw + gap;
  }
  tb::divider(ImVec2(x, y));
  x += 1 + gap;
  // Bypass edits, Follow song (parameters: a click toggles, a right-click has the automation menu)
  auto toggle = [&](int param, const char* id, const char* label, const char* hint, float bw, const char* name) {
    const bool on = pui::paramValue(a, t, param) >= 0.5;
    if (tb::button(a, id, label, ImVec2(x, y), bw, on, hint, true, on ? 2 : 1)) pui::setParamValue(a, t, param, on ? 0.0 : 1.0);
    pui::devItemHere(t.pid(param));
    pui::paramMenuItem(a, t.pid(param));
    geo.add(name, ImVec2(x, y), ImVec2(x + bw, y + tb::kRow));
    x += bw + gap;
  };
  toggle(PBypass, "##scbyp", fit.longSwitch ? i18n::N_("Bypass edits") : i18n::N_("Bypass"), i18n::N_("Plays the audio as it is, without the note edits"), ws[1], "bypass");
  toggle(PFollow, "##scfol", fit.longSwitch ? i18n::N_("Follow song") : i18n::N_("Follow"), i18n::N_("Plays along with the song from its start beat"), ws[2], "follow");
  tb::divider(ImVec2(x, y));
  x += 1 + gap;
  // Level, Start, Offset, End (right-aligned at the strip's end)
  const float vw[4] = {fit.caps ? 96.f : 72.f, fit.caps ? 64.f : 48.f, fit.caps ? 88.f : 72.f, fit.caps ? 104.f : 80.f};
  x = o.x + w - pad - (vw[0] + vw[1] + vw[2] + vw[3] + gap * 3);
  valueField(a, t, PLevel, "##sclevel", i18n::N_("Level"), ImVec2(x, y), vw[0], [](double v) {
    char b[32];
    std::snprintf(b, sizeof b, std::fabs(v) < 0.05 ? "0.0 dB" : "%+.1f dB", v);
    return std::string(b);
  }, geo);
  x += vw[0] + gap;
  valueField(a, t, PStartBeat, "##scstart", C_("start position", "Start"), ImVec2(x, y), vw[1], [](double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.0f", v);
    return std::string(b);
  }, geo);
  x += vw[1] + gap;
  valueField(a, t, POffset, "##scoffset", i18n::N_("Offset"), ImVec2(x, y), vw[2], [](double v) {
    char b[32];
    if (v < 1.0) std::snprintf(b, sizeof b, "%.0f ms", v * 1000.0);
    else std::snprintf(b, sizeof b, "%.2f s", v);
    return std::string(b);
  }, geo);
  x += vw[2] + gap;
  valueField(a, t, PEnd, "##scend", i18n::N_("End"), ImVec2(x, y), vw[3], [](double v) {  // where the audio stops; 0 plays to the file's end
    char b[32];
    if (v <= 0.0) std::snprintf(b, sizeof b, "%s", i18n::tr("File end"));
    else if (v < 1.0) std::snprintf(b, sizeof b, "%.0f ms", v * 1000.0);
    else std::snprintf(b, sizeof b, "%.2f s", v);
    return std::string(b);
  }, geo);
  ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + H));  // (the canvas follows right under it: its toolbar is the next row)
}

bool drawEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp || sp->type != kType || !held::scribe()) return false;
  const PluginState st0 = *sp;
  const float w = std::max(1.f, width);  // the width given (the window keeps it at 780 or more)
  if (t.isChannel())
    if (ImGuiWindow* win = ImGui::GetCurrentWindow())
      gWinAreas[t.owner] = WinArea{win->Rect().Min, win->Rect().Max, win->RootWindow, ImGui::GetFrameCount()};
  // The title band, then the source strip (0.8.0): one 40 px row on the 8 px grid, one control height (tb::kRow)
  const PluginTarget tc = t;
  const ImVec2 top = ImGui::GetCursorScreenPos();
  {
    const float kW = std::max(900.f, w), kH = 40.f;  // (the band alone: the plugin header names it, so the host crops all of it)
    const dusk::Canvas cv = dusk::begin(w, kW, kH);
    lg::traceCanvas(cv);
    k401fx::titleBand(a, cv, kType, kW);
    dusk::end(cv);
  }
  if (pui::hostShowsName()) ImGui::SetCursorScreenPos(top);  // (the host cropped the whole band: the strip sits right under its header)
  drawSourceStrip(a, tc, st0, w);
  // the note canvas
  CanvasHost h;
  Json j;
  h.parsed = !st0.model.empty() && jsonParse(st0.model, j) && sm::fromJson(j, h.model);
  if (!h.parsed) h.model = sm::Model();
  if (st0.params.size() > static_cast<size_t>(PFollow) && st0.params[PFollow] >= 0.5f && st0.params.size() > static_cast<size_t>(PStartBeat)) {
    const Song& song = a.doc.song();  // K-477 H5: the key where its take starts (Start beat)
    const auto keys = ops::harmonyTimeline(song, std::numeric_limits<int32_t>::max());
    sm::applySongKey(h.model, keys.data(), static_cast<int>(keys.size()), static_cast<double>(st0.params[PStartBeat]) * song.ppq);
  }
  h.key = "chan:" + std::to_string(t.owner);
  h.owner = st0.data.empty() ? std::string() : lk::pluginOwner(st0.data, t.owner);
  h.object = t.owner;
  h.isClip = false;
  const Channel* ch = a.doc.song().channel(t.owner);
  h.title = ch ? ch->name : std::string("Scribe");
  h.source = st0.data.empty() ? nullptr : sampleCache().request(st0.data);
  h.bypass = pui::paramValue(a, t, PBypass) >= 0.5;
  h.status = st0.data.empty() ? lk::Status{} : lk::Service::get().status(h.owner);
  h.edit = [&a, &h, tc](const char* label, const std::function<bool(sm::Model&)>& fn, uint64_t merge) {
    const PluginState* cur = tc.state(a.doc.song());
    if (!cur) return false;
    sm::Model m;
    Json jj;
    if (cur->model.empty() || !jsonParse(cur->model, jj) || !sm::fromJson(jj, m) || !fn(m)) return false;
    PluginState st = *cur;
    st.model = jsonCompact(sm::toJson(m));
    if (st.model == cur->model) return false;
    if (st.model.size() > lk::kMaxModelBytes) {
      a.notify(i18n::tr("Scribe: too many edits on this clip to keep (over 2 MB); the last one was not made"), true);
      return false;
    }
    // 0.8.0: the service hears of the new model before the program is built again, so this instrument's last take
    // plays while the new one renders (ScribeLink: take, the instrument rendering the model).
    sm::Model next;
    Json nj;
    if (!st.data.empty() && jsonParse(st.model, nj) && sm::fromJson(nj, next)) {
      sm::Model wb;
      lk::Service::get().update(lk::pluginOwner(st.data, tc.owner), sampleCache().request(st.data), next, &wb);
    }
    setPluginState(a, tc, st, label, merge);
    h.made = std::move(m), h.hasMade = true;  // drawn this frame (not a frame late)
    return true;
  };
  h.setBypass = [&a, tc](bool on) { pui::setParamValue(a, tc, PBypass, on ? 1.0 : 0.0); };
  h.exportMidi = [&a, tc, title = h.title](bool bends) {
    menus::fileDialog(a, i18n::tr("Export notes as MIDI"), true, {".mid"}, title + " notes.mid", [&a, tc, bends](const std::string& path) {
      const PluginState* cur = tc.state(a.doc.song());
      sm::Model m;
      Json jj;
      if (!cur || cur->model.empty() || !jsonParse(cur->model, jj) || !sm::fromJson(jj, m) || m.notes.empty()) {
        a.notify(i18n::tr("Scribe: no notes to export yet"), true);
        return;
      }
      TempoMap map;
      map.build(a.doc.song());
      const Song& s = a.doc.song();
      const double start = pui::paramValue(a, tc, PStartBeat) * s.ppq;
      auto ana = bends ? lk::Service::get().analysis(lk::pluginOwner(cur->data, tc.owner)) : nullptr;
      const MidiFileData d = lk::modelToMidi(m, map, s.ppq, start, pui::paramValue(a, tc, POffset), 1.0, "Scribe", ana.get());
      std::string err;
      if (writeMidiFile(path, d, &err)) a.notify(i18n::tr("Notes exported as MIDI"));
      else a.notify(std::string(i18n::tr("Could not write the MIDI file: ")) + err, true);
    });
  };
  setTime(h, pluginTime(a.doc.song(), pui::paramValue(a, t, PStartBeat), pui::paramValue(a, t, POffset)));
  if (t.isChannel() && !st0.data.empty()) h.dragFile = [&a, tc] { return dragTakeFile(a, tc.owner); };
  // cleanup-079: the note canvas takes the height the plugin window has room for (the window opens as tall as
  // the screen allows, docked it fills the dock), never less than two octaves of notes under its ruler, its
  // toolbars and its status line; outside a plugin window it keeps its earlier 600 px.
  const float room = edzoomui::roomBelow();
  // (round 2: in a dock too short for it the canvas keeps its smallest size and the window scrolls, still drawn at a
  // readable size)
  const bool inWindow = edzoomui::inEditorWindow();
  const float canvasH = room > 0 ? std::max(kMinCanvasH, std::floor(room - 2.0f)) : inWindow ? kMinCanvasH : 600.0f;
  if (inWindow) edzoomui::stretched(canvasH - kMinCanvasH);  // the window's zoom is fitted to the smallest canvas
  drawCanvas(a, h, ImVec2(w, canvasH));
  return true;
}

}  // namespace gl::packs::scribe
