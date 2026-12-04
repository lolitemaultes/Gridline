// Gridline - "scribe" pack, interface side (K-84 phase 5): the clip link ("Edit notes" in every
// layout's audio clip menu, its "Note edits" submenu and its window), the plugin's editor, and the
// tick that feeds the background service (engine/pitch/ScribeLink.h) and writes its results back.
//
// Both windows host the note canvas (scribe_canvas.h, K-84 phase 6): the clip window from "Edit notes"
// and the gl.scribe plugin's editor show the same editor.
#include "scribe_ui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include "../../app/App.h"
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
#include "../../core/HeldFeatures.h"
#include "../../core/ClipRate.h"
#include "../../core/I18n.h"
#include "../../core/MidiFile.h"
#include "../../core/Platform.h"
#include "../../engine/ClipSource.h"
#include "../../engine/pitch/ScribeLink.h"
#include "../PacksUi.h"
#include "../spacefx/k401fx_ui.h"
#include "scribe.h"
#include "scribe_canvas.h"

namespace fs = std::filesystem;

namespace gl::packs::scribe {

namespace {

namespace lk = pitch::link;
namespace sm = pitch::scribe;

namespace lg = dusk::lg;
constexpr float kCardH = 34.f + 64.f + 12.f;  // the Playback card: title, the row (knob with its label and value), margin
// cleanup-079: the note canvas at its smallest: two octaves (14 px a semitone) under the ruler, header, options
// and status rows (126 px), a few px spare.
constexpr float kMinCanvasH = 126.f + 24.f * 14.f + 8.f;

std::set<ObjectId> gOpenClips;  // clips whose Scribe window is open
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

// One undo step on a clip's model (mergeKey folds a drag).
bool editClipModel(App& a, ObjectId id, const std::string& label, const std::function<bool(sm::Model&)>& fn, uint64_t mergeKey = 0) {
  const Clip* c = audioClip(a.doc.song(), id);
  lk::ClipLink l;
  sm::Model m;
  if (!c || !lk::parseClipLink(c->scribe, l) || !sm::fromJson(l.model, m)) return false;
  if (!fn(m)) return false;
  if (!lk::modelFits(m)) {
    a.notify(i18n::tr("Scribe: too many edits on this clip to keep (over 2 MB); the last one was not made"), true);
    return false;
  }
  const std::string text = lk::clipLinkText(l, m);
  if (text == c->scribe) return false;
  return a.doc.editClip(id, label, [&](Clip& x) { x.scribe = text; }, mergeKey);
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

// Source seconds <-> song ticks for a clip (as the MIDI export maps them) or the plugin (its start beat).
struct TimeMap {
  std::shared_ptr<TempoMap> map;
  double startTick = 0, sourceStart = 0, speed = 1;
  double tickOf(double sec) const { return map->tickAtSeconds(map->secondsAt(startTick) + (sec - sourceStart) / speed); }
  double secOf(double tick) const { return sourceStart + (map->secondsAt(tick) - map->secondsAt(startTick)) * speed; }
};
void setTime(CanvasHost& h, const TimeMap& tm) {
  h.tickOfSec = [tm](double sec) { return tm.tickOf(sec); };
  h.secOfTick = [tm](double tick) { return tm.secOf(tick); };
}

// The window of one linked clip: the note canvas.
void drawClipWindow(App& a, ObjectId id, bool& open) {
  const Song& s = a.doc.song();
  const Clip* c = audioClip(s, id);
  if (!c || c->scribe.empty()) {
    open = false;
    return;
  }
  lk::ClipLink l;
  CanvasHost h;
  if (!lk::parseClipLink(c->scribe, l) || !sm::fromJson(l.model, h.model)) {
    open = false;
    return;
  }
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
  h.edit = [&a, id](const char* label, const std::function<bool(sm::Model&)>& fn, uint64_t merge) { return editClipModel(a, id, label, fn, merge); };
  h.setBypass = [&a, id](bool on) { setClipBypass(a, id, on); };
  h.exportMidi = [&a, id](bool bends) { exportClipMidi(a, id, bends); };
  h.bounce = [&a, id] { a.later([&a, id] { bounceClipEdits(a, id); }); };
  if (ch) {
    TimeMap tm;
    tm.map = std::make_shared<TempoMap>();
    tm.map->build(s);
    tm.startTick = static_cast<double>(c->start);
    tm.sourceStart = c->audioStart;
    const ClipRate r = clipRate(*ch, *c);
    tm.speed = c->syncBpm > 0 ? 1.0 : (r.speed > 1e-6 ? r.speed : 1.0);
    setTime(h, tm);
  }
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
    if (!svc.update(lk::pluginOwner(ch->plugin.data), sampleCache().request(ch->plugin.data), m, &wb)) {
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
  a.doc.editSong("bounce note edits", [&](Song& x) {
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
  });
  // (the clip's window closes itself on the next frame: drawWindows may be iterating gOpenClips now)
  if (nid != kNoId) a.notify(i18n::tr("Note edits bounced: the clip plays the edited take (undo brings the edits back)"));
  return nid != kNoId;
}

bool sendClipToScribe(App& a, ObjectId id) {
  if (!held::scribe()) return false;
  const Song& s = a.doc.song();
  const Clip* c = audioClip(s, id);
  const Channel* ch = c ? s.channel(c->source) : nullptr;
  if (!ch || ch->plugin.data.empty()) return false;
  sm::Model m;
  const bool linked = lk::clipModel(c->scribe, m);
  const std::string model = linked ? jsonCompact(sm::toJson(m)) : std::string();
  const std::string path = ch->plugin.data, name = ch->name;
  const double beat = static_cast<double>(c->start) / std::max(1, s.ppq), offset = c->audioStart;
  a.doc.beginGroup("send to Scribe");
  const ObjectId nch = a.addInstrument(kType, path);
  a.doc.editChannel(nch, "send to Scribe", [&](Channel& x) {
    x.name = name + " (Scribe)";
    x.plugin.data = path;
    x.plugin.model = model;
    if (x.plugin.params.size() < static_cast<size_t>(PCount)) x.plugin.params.resize(PCount, 0.f);
    x.plugin.params[PStartBeat] = static_cast<float>(beat);
    x.plugin.params[POffset] = static_cast<float>(offset);
  });
  a.doc.editClip(id, "send to Scribe", [](Clip& x) { x.muted = true; });
  a.doc.endGroup();
  a.notify(i18n::tr("Sent to Scribe: it plays the clip's audio in time with the song (the clip is muted)"));
  return true;
}

bool clipMenuItems(App& a, ObjectId id) {
  if (!held::scribe()) return false;  // held for 0.8.0: no Note edits rows (a clip's saved edits stay as they are)
  const Song& s = a.doc.song();
  const Clip* c = audioClip(s, id);
  if (!c) return false;
  const Channel* ch = s.channel(c->source);
  const bool hasFile = ch && !ch->plugin.data.empty();
  const bool linked = !c->scribe.empty();
  // One row at the top level (K-456 keeps the clip menus short): the submenu opens with Edit notes.
  if (!ImGui::BeginMenu(i18n::tr("Note edits"))) {
    ui::Hint("Scribe: the clip's sung or played notes one by one (pitch, timing, level); the original file is kept");
    return false;
  }
  bool done = false;
  if (ImGui::MenuItem(i18n::tr("Edit notes"), nullptr, false, hasFile)) done = editClipNotes(a, id);
  ui::Hint("Opens the clip's notes in the Scribe window; the original file is kept");
  ImGui::Separator();
  lk::ClipLink l;
  sm::Model m;
  const bool parsed = linked && lk::parseClipLink(c->scribe, l) && sm::fromJson(l.model, m);
  const lk::Status st = linked ? lk::Service::get().status(lk::clipOwner(id)) : lk::Status{};
  if (!done && ImGui::MenuItem(i18n::tr("Bypass note edits"), nullptr, parsed && l.bypass, parsed)) done = setClipBypass(a, id, !l.bypass);
  ui::Hint("Plays the original audio; the edits are kept");
  if (!done && ImGui::MenuItem(i18n::tr("Bounce note edits"), nullptr, false, parsed && st.takeReady && !l.bypass)) done = bounceClipEdits(a, id);
  ui::Hint("The clip plays the edited take as a new audio file (undoable)");
  if (!done && ImGui::MenuItem(i18n::tr("Remove note edits"), nullptr, false, linked)) done = removeClipLink(a, id);
  ImGui::Separator();
  if (!done && ImGui::MenuItem(i18n::tr("Export notes as MIDI..."), nullptr, false, parsed && !m.notes.empty())) exportClipMidi(a, id, false);
  if (!done && ImGui::MenuItem(i18n::tr("Send to Scribe"), nullptr, false, hasFile)) done = sendClipToScribe(a, id);
  ui::Hint("A Scribe instrument with this clip's audio and notes, in time with the song");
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
  // the gl.scribe instruments: the audio each one finds its notes in, and the notes found so far
  for (const Channel& ch : s.channels) {
    if (ch.plugin.type != kType) continue;
    sm::Model m;
    Json j;
    const bool ok = !ch.plugin.model.empty() && jsonParse(ch.plugin.model, j) && sm::fromJson(j, m);
    const lk::Status st = ch.plugin.data.empty() ? lk::Status{} : lk::Service::get().status(lk::pluginOwner(ch.plugin.data));
    std::printf("scribe plugin %u notes %d phase %s audio %s\n", ch.id, ok ? static_cast<int>(m.notes.size()) : 0, lk::phaseName(st.phase),
                ch.plugin.data.empty() ? "(none)" : ch.plugin.data.c_str());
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
  setPluginState(a, t, st, "load audio into Scribe");
  return true;
}

// cleanup-079: a Playback knob whose value reads at the card's control text size (the regular face, as its label),
// not the smaller mono value of the shared knob.
static void knobV(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float cx, float y, float diam, const char* label, float cellW,
                  ImU32 tint, const std::function<std::string(double)>& fmt) {
  std::string vs;
  lg::knob(a, t, cv, param, cx, y, diam, label, cellW, tint, [&](double v) {
    vs = fmt(v);
    return std::string();
  });
  if (vs.empty()) return;
  const float cw = cv.d(cellW), lx0 = cv.p(cx, 0).x - cw * 0.5f;
  const ImVec2 lp = cv.p(cx - cellW * 0.5f, y + diam + 4.0f);
  ImGui::PushFont(nullptr, cv.font(lg::kFLabel));
  const ImVec2 sz = ImGui::CalcTextSize(vs.c_str());
  cv.dl->AddText(ImVec2(std::round(lx0 + std::max(0.0f, (cw - sz.x) * 0.5f)), lp.y + cv.d(15.0f)), cv.c.text, vs.c_str());
  ImGui::PopFont();
}

bool drawEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp || sp->type != kType || !held::scribe()) return false;
  const PluginState st0 = *sp;
  const float w = std::max(1.f, width);  // the width given (the window keeps it at 780 or more)
  // The title band and the Playback card (one row on the card's grid: load, URL, the file, bypass,
  // follow, then the Level / Start beat / Offset knobs, each centred in an equal column and on the
  // row's centre line). Below 900 px the band and card scale down as one.
  const PluginTarget tc = t;
  {
    const float kW = std::max(900.f, w), kH = 54.f + kCardH + 10.f;
    const dusk::Canvas cv = dusk::begin(w, kW, kH);
    lg::traceCanvas(cv);
    const ImU32 fam = k401fx::familyColour(kType);
    k401fx::titleBand(a, cv, kType, kW);
    constexpr float x0 = 12.f, y0 = 54.f, in = 14.f, gap = 8.f, cellW = 80.f, kd = 34.f;
    const float cw = kW - 2 * x0;
    lg::card(cv, "playback", x0, y0, cw, kCardH, "Playback");
    const float ct = y0 + 34.f, mid = ct + kd * 0.5f, by = mid - lg::kCtl * 0.5f;
    const float kx = x0 + cw - in - 3 * cellW;  // the knobs' columns
    float x = x0 + in;
    if (lg::button(cv, "##scload", x, by, 100, lg::kCtl, "Load audio...", false, "The audio Scribe finds the notes in (or drop a file on this window)"))
      menus::fileDialog(a, i18n::tr("Load audio into Scribe"), false, audioFileExtensions(), "",
                        [&a, tc](const std::string& path) { loadAudioIntoPlugin(a, tc, path); });
    x += 100 + gap;
    // Import from URL, the same load as the button beside it (one undo step, found afresh)
    if (lg::button(cv, "##scurl", x, by, 100, lg::kCtl, "From URL...", false, "Import from URL: a web link's audio, its notes found"))
      urlimportui::openForPlugin(a, tc, 0);
    x += 100 + gap;
    constexpr float tw = 116.f;
    const float fw = kx - 16.f - 2 * (tw + gap) - x;
    const std::string file = st0.data.empty() ? std::string(i18n::tr("No audio loaded")) : fs::path(st0.data).filename().string();
    lg::field(cv, "##scfile", x, by, fw, lg::kCtl, file.c_str(), false, st0.data.empty() ? cv.c.textDim : cv.c.text,
              st0.data.empty() ? nullptr : st0.data.c_str(), lg::kFTitle);  // (cleanup-079: mono at the card's text size)
    x += fw + gap;
    lg::toggle(a, t, cv, PBypass, x, by, tw, lg::kCtl, "Bypass edits", fam);
    x += tw + gap;
    lg::toggle(a, t, cv, PFollow, x, by, tw, lg::kCtl, "Follow song", fam);
    knobV(a, t, cv, PLevel, kx + cellW * 0.5f, ct, kd, "Level", cellW, fam, [](double v) {
      char b[32];
      std::snprintf(b, sizeof b, std::fabs(v) < 0.05 ? "0.0 dB" : "%+.1f dB", v);
      return std::string(b);
    });
    knobV(a, t, cv, PStartBeat, kx + cellW * 1.5f, ct, kd, "Start beat", cellW, fam, [](double v) {
      char b[32];
      std::snprintf(b, sizeof b, "%.0f", v);
      return std::string(b);
    });
    knobV(a, t, cv, POffset, kx + cellW * 2.5f, ct, kd, "Offset", cellW, fam, [](double v) {
      char b[32];
      if (v < 1.0) std::snprintf(b, sizeof b, "%.0f ms", v * 1000.0);
      else std::snprintf(b, sizeof b, "%.2f s", v);
      return std::string(b);
    });
    dusk::end(cv);
  }
  // the note canvas
  CanvasHost h;
  Json j;
  h.parsed = !st0.model.empty() && jsonParse(st0.model, j) && sm::fromJson(j, h.model);
  if (!h.parsed) h.model = sm::Model();
  h.key = "chan:" + std::to_string(t.owner);
  h.owner = st0.data.empty() ? std::string() : lk::pluginOwner(st0.data);
  h.object = t.owner;
  h.isClip = false;
  const Channel* ch = a.doc.song().channel(t.owner);
  h.title = ch ? ch->name : std::string("Scribe");
  h.source = st0.data.empty() ? nullptr : sampleCache().request(st0.data);
  h.bypass = pui::paramValue(a, t, PBypass) >= 0.5;
  h.status = st0.data.empty() ? lk::Status{} : lk::Service::get().status(h.owner);
  h.edit = [&a, tc](const char* label, const std::function<bool(sm::Model&)>& fn, uint64_t merge) {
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
    setPluginState(a, tc, st, label, merge);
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
      auto ana = bends ? lk::Service::get().analysis(lk::pluginOwner(cur->data)) : nullptr;
      const MidiFileData d = lk::modelToMidi(m, map, s.ppq, start, pui::paramValue(a, tc, POffset), 1.0, "Scribe", ana.get());
      std::string err;
      if (writeMidiFile(path, d, &err)) a.notify(i18n::tr("Notes exported as MIDI"));
      else a.notify(std::string(i18n::tr("Could not write the MIDI file: ")) + err, true);
    });
  };
  {
    TimeMap tm;
    tm.map = std::make_shared<TempoMap>();
    tm.map->build(a.doc.song());
    tm.startTick = pui::paramValue(a, t, PStartBeat) * a.doc.song().ppq;
    tm.sourceStart = pui::paramValue(a, t, POffset);
    setTime(h, tm);
  }
  ImGui::Dummy(ImVec2(1, 4));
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
