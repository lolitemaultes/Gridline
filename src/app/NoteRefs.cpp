// Gridline — c080 notes: references to anything in the project (see NoteRefs.h).
#include "NoteRefs.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>

#include "../core/Harmony.h"
#include "../core/I18n.h"
#include "../core/PluginInfo.h"
#include "../core/SemanticAnchor.h"
#include "../core/StageRoomOps.h"
#include "../core/StepNotes.h"
#include "../core/TrackModes.h"
#include "App.h"
#include "BrowserUi.h"
#include "CollabUi.h"
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "LfoUi.h"
#include "ClipGridView.h"
#include "PluginUI.h"
#include "WorkspacesUi.h"
#include "Theme.h"

namespace gl::noteref {

namespace fs = std::filesystem;
using nt::Ref;
using nt::RefKind;

namespace {

// ---- page rects (drawn last frame) and carried references ----
struct PageRect {
  ImVec2 p0, p1;
  int frame = 0;
};
std::vector<PageRect> gPages;
Ref gCarried;           // handed over by a view on its release
int gCarriedFrame = -10;
Ref gHover;             // a view's own drag over a page (drop caret)
int gHoverFrame = -10;
// plugin-internal drags: the editor they started in
PluginTarget gOrigin;
int gOriginFrame = -10;

int frameNo() { return ImGui::GetFrameCount(); }

ImU32 rgbCol(Rgb c) { return theme::content(c); }

std::string num(uint64_t v) { return std::to_string(v); }
ObjectId idOf(const std::vector<std::string>& p, size_t i) {
  return i < p.size() ? static_cast<ObjectId>(std::strtoull(p[i].c_str(), nullptr, 10)) : kNoId;
}
int intOf(const std::vector<std::string>& p, size_t i) { return i < p.size() ? std::atoi(p[i].c_str()) : -1; }
Tick tickOf(const std::vector<std::string>& p, size_t i) { return i < p.size() ? static_cast<Tick>(std::strtoll(p[i].c_str(), nullptr, 10)) : 0; }

const HarmonyChord* chordById(const Song& s, ObjectId id) {
  for (const HarmonyChord& c : s.harmony.chords)
    if (id != kNoId && c.id == id) return &c;
  return nullptr;
}
// "bar 5" (1-based) of a song tick.
std::string barLabel(const Song& s, Tick t) {
  char b[48];
  std::snprintf(b, sizeof b, "%s %d", i18n::tr("bar"), static_cast<int>(t / std::max<Tick>(1, s.barTicks())) + 1);
  return b;
}
// Workspace names may hold '/': kept whole in the target.
std::string wsTarget(const std::string& name) {
  std::string e = nt::encodeTarget(name), o;
  for (char c : e) o += c == '/' ? std::string("%2F") : std::string(1, c);
  return "gl:ws/" + o;
}
int workspaceIndex(App& a, const std::string& name) {
  const std::vector<workspacesui::Info> l = workspacesui::list(a, layoutui::active());
  for (size_t i = 0; i < l.size(); ++i)
    if (l[i].name == name) return static_cast<int>(i);
  return -1;
}

std::string mixerName(const Song& s, ObjectId id) {
  for (size_t i = 0; i < s.mixer.size(); ++i)
    if (s.mixer[i].id == id) {
      if (!s.mixer[i].name.empty()) return s.mixer[i].name;
      if (i == 0) return i18n::tr("Master");
      char b[32];
      std::snprintf(b, sizeof b, "%s %zu", i18n::tr("Insert"), i);
      return b;
    }
  return {};
}
std::string trackName(const Song& s, int i) {
  if (i < 0 || i >= static_cast<int>(s.tracks.size())) return {};
  if (!s.tracks[static_cast<size_t>(i)].name.empty()) return s.tracks[static_cast<size_t>(i)].name;
  char b[32];
  std::snprintf(b, sizeof b, "%s %d", i18n::tr("Track"), i + 1);
  return b;
}
std::string sceneName(const Song& s, int k) {
  const SceneInfo* sc = trackmodes::sceneInfo(s, k);
  if (sc && !sc->name.empty()) return sc->name;
  char b[32];
  std::snprintf(b, sizeof b, "%s %d", i18n::tr("Scene"), k + 1);
  return b;
}
int trackIndexById(const Song& s, ObjectId id) {
  for (size_t i = 0; i < s.tracks.size(); ++i)
    if (id != kNoId && s.tracks[i].id == id) return static_cast<int>(i);
  return -1;
}
int markerIndexById(const Song& s, ObjectId id) {
  for (size_t i = 0; i < s.markers.size(); ++i)
    if (id != kNoId && s.markers[i].id == id) return static_cast<int>(i);
  return -1;
}
int sceneIndexById(const Song& s, ObjectId id) {
  for (size_t i = 0; i < s.live.scenes.size(); ++i)
    if (id != kNoId && s.live.scenes[i].id == id) return static_cast<int>(i);
  return -1;
}
std::string pluginName(const Song& s, ObjectId owner, int slot) {
  const PluginTarget t{owner, slot};
  if (const PluginInfo* in = t.info(s)) return in->name;
  if (const PluginState* st = t.state(s)) return st->type;
  return {};
}
std::string clipName(const Song& s, const Clip& c) {
  if (c.kind == ClipKind::Pattern) {
    if (const Pattern* p = s.pattern(c.pattern)) return p->name;
  } else if (c.kind == ClipKind::Audio) {
    if (const Channel* ch = s.channel(c.source)) return ch->name;
  } else if (const AutomationClip* au = s.automation(c.source)) {
    return au->name;
  }
  return i18n::tr("Clip");
}
Rgb clipColour(const Song& s, const Clip& c) {
  if (c.kind == ClipKind::Pattern) {
    if (const Pattern* p = s.pattern(c.pattern)) return p->color;
  } else if (c.kind == ClipKind::Audio) {
    if (const Channel* ch = s.channel(c.source)) return ch->color;
  }
  return 0;
}

// Files: whether they exist, checked at most every few seconds per path (chips are drawn every frame).
bool fileThere(const std::string& path) {
  static std::map<std::string, std::pair<bool, double>> cache;
  const double now = ImGui::GetTime();
  auto it = cache.find(path);
  if (it != cache.end() && now - it->second.second < 3.0) return it->second.first;
  std::error_code ec;
  const bool there = fs::exists(fs::u8path(path), ec);
  if (cache.size() > 512) cache.clear();
  cache[path] = {there, now};
  return there;
}
std::string baseName(const std::string& path) {
  const size_t p = path.find_last_of("/\\");
  return p == std::string::npos ? path : path.substr(p + 1);
}

void openPlugin(App& a, ObjectId owner, int slot) {
  if (slot < 0) a.settingsChannel = owner;
  else a.fxEditor = {owner, slot};
}

const char* kPluginPayloads[] = {"PLASMA_SRC", "PLASMA_PART", "PLASMA_FX", "GL_TERRACE_SRC", "GL_SELT_SLICE"};
const char* pluginItemWhat(const char* type) {
  if (!std::strcmp(type, "PLASMA_PART")) return "part";
  if (!std::strcmp(type, "PLASMA_FX")) return "fx";
  if (!std::strcmp(type, "GL_SELT_SLICE")) return "slice";
  return "src";
}

}  // namespace

// ---- resolve ----

noteedit::ChipView chip(App& a, const Ref& r) {
  noteedit::ChipView v;
  const Song& s = a.doc.song();
  const std::vector<std::string> p = nt::targetParts(r.target);
  auto gone = [&](const char* what) {
    v.gone = true;
    v.tip = std::string(what) + " " + i18n::tr("deleted");
  };
  switch (r.kind) {
    case RefKind::Channel:
      if (const Channel* c = s.channel(idOf(p, 0))) {
        v.label = c->name;
        v.colour = rgbCol(c->color);
        v.tip = std::string(i18n::tr("Channel")) + " \xC2\xB7 " + c->name;
      } else {
        gone(i18n::tr("Channel"));
      }
      break;
    case RefKind::Pattern:
      if (const Pattern* pt = s.pattern(idOf(p, 0))) {
        v.label = pt->name;
        v.colour = rgbCol(pt->color);
        v.tip = std::string(i18n::tr("Pattern")) + " \xC2\xB7 " + pt->name;
      } else {
        gone(i18n::tr("Pattern"));
      }
      break;
    case RefKind::Mixer:
      if (const MixerTrack* m = s.mixerTrack(idOf(p, 0))) {
        v.label = mixerName(s, m->id);
        v.colour = rgbCol(m->color);
        v.tip = std::string(i18n::tr("Mixer")) + " \xC2\xB7 " + v.label;
      } else {
        gone(i18n::tr("Mixer track"));
      }
      break;
    case RefKind::Marker:
      if (const int i = markerIndexById(s, idOf(p, 0)); i >= 0) {
        const Marker& m = s.markers[static_cast<size_t>(i)];
        v.label = m.name.empty() ? i18n::tr("Marker") : m.name;
        char b[64];
        std::snprintf(b, sizeof b, " \xC2\xB7 %s %d", i18n::tr("bar"), static_cast<int>(livelook::songTickOf(a, m.pos) / std::max<Tick>(1, s.barTicks())) + 1);  // K-489
        v.tip = std::string(i18n::tr("Marker")) + " \xC2\xB7 " + v.label + b;
      } else {
        gone(i18n::tr("Marker"));
      }
      break;
    case RefKind::Track:
      if (const int i = trackIndexById(s, idOf(p, 0)); i >= 0) {
        v.label = trackName(s, i);
        v.colour = rgbCol(s.tracks[static_cast<size_t>(i)].color);
        v.tip = std::string(i18n::tr("Track")) + " \xC2\xB7 " + v.label;
      } else {
        gone(i18n::tr("Track"));
      }
      break;
    case RefKind::Clip:
      if (const Clip* c = s.clip(idOf(p, 0))) {
        v.label = clipName(s, *c);
        if (const Rgb col = clipColour(s, *c)) v.colour = rgbCol(col);
        char b[96];
        std::snprintf(b, sizeof b, " \xC2\xB7 %s %d \xC2\xB7 %s", i18n::tr("bar"), static_cast<int>(c->start / std::max<Tick>(1, s.barTicks())) + 1,
                      trackName(s, c->track).c_str());
        v.tip = v.label + b;
      } else {
        gone(i18n::tr("Clip"));
      }
      break;
    case RefKind::Automation:
      if (const AutomationClip* au = s.automation(idOf(p, 0))) {
        v.label = au->name;
        v.tip = std::string(i18n::tr("Automation")) + " \xC2\xB7 " + au->name;
      } else {
        gone(i18n::tr("Automation"));
      }
      break;
    case RefKind::Slot:
    case RefKind::PItem: {
      const std::string pn = pluginName(s, idOf(p, 0), intOf(p, 1));
      if (pn.empty()) {
        gone(i18n::tr("Plugin"));
      } else {
        if (r.kind == RefKind::Slot) v.label = pn;
        v.tip = pn;
        if (const MixerTrack* m = s.mixerTrack(idOf(p, 0))) v.colour = rgbCol(m->color), v.tip += " \xC2\xB7 " + mixerName(s, m->id);
        else if (const Channel* c = s.channel(idOf(p, 0))) v.colour = rgbCol(c->color), v.tip += " \xC2\xB7 " + c->name;
      }
      break;
    }
    case RefKind::Param:
      if (p.size() >= 2 && describeParam(s, ParamId{idOf(p, 0), static_cast<uint32_t>(idOf(p, 1))})) {
        v.label = paramDisplayName(s, ParamId{idOf(p, 0), static_cast<uint32_t>(idOf(p, 1))});
        v.tip = v.label;
      } else {
        gone(i18n::tr("Control"));
      }
      break;
    case RefKind::Plugin:
      if (const PluginInfo* in = findPlugin(p.empty() ? std::string() : p[0])) {
        v.label = in->name;
        v.tip = in->name + " \xC2\xB7 " + in->category;
      } else {
        v.gone = true;
        v.tip = i18n::tr("Not installed");
      }
      break;
    case RefKind::File:
    case RefKind::Folder:
      if (!p.empty()) {
        v.tip = p[0];
        if (!fileThere(p[0])) v.gone = true, v.tip += std::string(" \xC2\xB7 ") + i18n::tr("missing");
      }
      break;
    case RefKind::Lfo:
      if (const SongLfo* l = s.lfo(idOf(p, 0))) {
        if (!l->name.empty()) v.label = l->name;
        v.tip = std::string(i18n::tr("LFO")) + " \xC2\xB7 " + (l->name.empty() ? r.label : l->name);
      } else {
        gone(i18n::tr("LFO"));
      }
      break;
    case RefKind::Room:
      if (const int i = roomops::roomIndex(s, idOf(p, 0)); i >= 0) {
        v.label = roomops::roomName(s, i);
        v.tip = std::string(i18n::tr("Stage room")) + " \xC2\xB7 " + v.label;
      } else {
        gone(i18n::tr("Stage room"));
      }
      break;
    case RefKind::Scene:
      if (const int k = sceneIndexById(s, idOf(p, 0)); k >= 0) {
        v.label = sceneName(s, k);
        if (s.live.scenes[static_cast<size_t>(k)].color) v.colour = rgbCol(s.live.scenes[static_cast<size_t>(k)].color);
        v.tip = std::string(i18n::tr("Scene")) + " \xC2\xB7 " + v.label;
      } else {
        gone(i18n::tr("Scene"));
      }
      break;
    case RefKind::Cell: {
      const int ti = trackIndexById(s, idOf(p, 0)), k = sceneIndexById(s, idOf(p, 1));
      if (ti >= 0 && k >= 0) {
        v.label = trackName(s, ti) + " \xC2\xB7 " + sceneName(s, k);
        v.colour = rgbCol(s.tracks[static_cast<size_t>(ti)].color);
        v.tip = std::string(i18n::tr("Empty slot")) + " \xC2\xB7 " + v.label;
      } else {
        gone(i18n::tr("Slot"));
      }
      break;
    }
    case RefKind::Chord:
      if (const HarmonyChord* c = chordById(s, idOf(p, 0))) {
        v.label = c->symbol();
        v.tip = std::string(i18n::tr("Chord")) + " \xC2\xB7 " + v.label + " \xC2\xB7 " + barLabel(s, c->start);
      } else {
        gone(i18n::tr("Chord"));
      }
      break;
    case RefKind::Region: {
      const Pattern* pt = s.pattern(idOf(p, 0));
      const Channel* c = s.channel(idOf(p, 1));
      if (!pt || !c) {
        gone(i18n::tr(C_("musical notes", "Notes")));
      } else {
        v.colour = rgbCol(c->color);
        v.tip = r.label + " \xC2\xB7 " + pt->name + " \xC2\xB7 " + c->name;
      }
      break;
    }
    case RefKind::Workspace: {
      const std::string name = p.empty() ? std::string() : p[0];
      if (workspaceIndex(a, name) < 0) {
        v.gone = true;
        v.tip = i18n::tr("Not a workspace of this layout on this computer");
      } else {
        v.label = name;
        v.tip = std::string(i18n::tr("Workspace")) + " \xC2\xB7 " + name;
      }
      break;
    }
    default: break;
  }
  return v;
}

// ---- open ----

void open(App& a, const Ref& r, int clicks) {
  const Song& s = a.doc.song();
  const std::vector<std::string> p = nt::targetParts(r.target);
  const noteedit::ChipView v = chip(a, r);
  if (v.gone && r.kind != RefKind::Url && r.kind != RefKind::Time) {
    a.setHint(v.tip.empty() ? std::string(i18n::tr("This item is gone")) : v.tip);
    return;
  }
  auto reveal = [&](anchor::Kind k, uint32_t id, uint32_t sub = 0) {
    if (!layoutui::reveal(a, anchor::Target{k, id, sub})) a.setHint(i18n::tr("Could not show it in this layout"));
  };
  switch (r.kind) {
    case RefKind::Url:
      if (!collabui::openUrl(r.target)) a.setHint(i18n::tr("Could not open the link"));
      return;
    case RefKind::Time: {
      if (p.empty()) return;
      a.engine.setPosition(static_cast<Tick>(std::strtoll(p[0].c_str(), nullptr, 10)));
      if (clicks >= 2 && !a.engine.playing()) a.startPlayback();
      return;
    }
    case RefKind::Marker: {
      const int i = markerIndexById(s, idOf(p, 0));
      if (i < 0) return;
      a.engine.setPosition(s.markers[static_cast<size_t>(i)].pos);
      if (clicks >= 2 && !a.engine.playing()) a.startPlayback();
      return;
    }
    case RefKind::Channel:
      reveal(anchor::Kind::Channel, idOf(p, 0));
      if (clicks >= 2) a.settingsChannel = idOf(p, 0);
      return;
    case RefKind::Pattern: reveal(anchor::Kind::Pattern, idOf(p, 0)); return;
    case RefKind::Mixer: reveal(anchor::Kind::MixerTrack, idOf(p, 0)); return;
    case RefKind::Track: reveal(anchor::Kind::PlaylistTrack, static_cast<uint32_t>(std::max(0, trackIndexById(s, idOf(p, 0))))); return;
    case RefKind::Clip: reveal(anchor::Kind::Clip, idOf(p, 0)); return;
    case RefKind::Automation:
      for (const Clip& c : s.playlist)
        if (c.kind == ClipKind::Automation && c.source == idOf(p, 0)) return reveal(anchor::Kind::Clip, c.id);
      a.setHint(i18n::tr("This automation is not in the arrangement"));
      return;
    case RefKind::Slot:
    case RefKind::PItem: openPlugin(a, idOf(p, 0), intOf(p, 1)); return;
    case RefKind::Param: {
      const ParamId pid{idOf(p, 0), static_cast<uint32_t>(idOf(p, 1))};
      if (pid.index >= kSlotBase && s.mixerTrack(pid.owner)) openPlugin(a, pid.owner, static_cast<int>((pid.index - kSlotBase) / kSlotStride));
      else if (s.channel(pid.owner)) a.settingsChannel = pid.owner;
      else if (s.mixerTrack(pid.owner)) reveal(anchor::Kind::MixerTrack, pid.owner);
      return;
    }
    case RefKind::File:
    case RefKind::Folder:
      if (!p.empty() && !browserui::revealInFileManager(a, p[0])) a.setHint(i18n::tr("Could not show the file"));
      return;
    case RefKind::Lfo:
      lfoui::select(a, idOf(p, 0));
      a.showLfoDetail = true;
      return;
    case RefKind::Scene:
    case RefKind::Cell: {
      const int k = sceneIndexById(s, idOf(p, r.kind == RefKind::Scene ? 0 : 1));
      if (k < 0) return;
      a.engine.setPosition(static_cast<Tick>(k) * trackmodes::sceneTicksOf(s));
      if (r.kind == RefKind::Cell) reveal(anchor::Kind::PlaylistTrack, static_cast<uint32_t>(std::max(0, trackIndexById(s, idOf(p, 0)))));
      return;
    }
    case RefKind::Plugin: a.setHint(i18n::tr("Add it from the plugin picker or the browser")); return;
    case RefKind::Chord:
      if (const HarmonyChord* c = chordById(s, idOf(p, 0))) {
        a.engine.setPosition(c->start);
        if (clicks >= 2 && !a.engine.playing()) a.startPlayback();
      }
      return;
    case RefKind::Region: {  // the piano roll on that pattern and channel, the range selected
      reveal(anchor::Kind::Pattern, idOf(p, 0), idOf(p, 1));
      const Tick t0 = tickOf(p, 2), t1 = tickOf(p, 3);
      if (const Pattern* pt = s.pattern(idOf(p, 0))) {
        a.piano.selPattern = idOf(p, 0);
        a.piano.selChannel = idOf(p, 1);
        a.piano.selected = stepnotes::placesWhere(stepnotes::view(s, *pt, idOf(p, 1)),  // K-560: the piano roll's list
                                                  [&](const Note& n) { return n.start >= t0 && n.start < t1; });
      }
      return;
    }
    case RefKind::Workspace: {
      const int i = workspaceIndex(a, p.empty() ? std::string() : p[0]);
      if (i >= 0) workspacesui::select(a, i);
      return;
    }
    default: a.setHint(r.label); return;
  }
}

// ---- "@" ----

std::vector<Ref> mentions(App& a, const std::string& filter) {
  const Song& s = a.doc.song();
  std::string f = filter;
  std::transform(f.begin(), f.end(), f.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  std::vector<Ref> out;
  auto add = [&](const std::string& label, const std::string& target, RefKind k) {
    if (label.empty() || out.size() >= 40) return;
    std::string l = label;
    std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (!f.empty() && l.find(f) == std::string::npos) return;
    out.push_back(Ref{target, label, k, true});
  };
  for (const Channel& c : s.channels) add(c.name, "gl:ch/" + num(c.id), RefKind::Channel);
  for (const Pattern& pt : s.patterns) add(pt.name, "gl:pat/" + num(pt.id), RefKind::Pattern);
  for (size_t i = 1; i < s.mixer.size(); ++i)
    if (!s.mixer[i].name.empty()) add(s.mixer[i].name, "gl:mix/" + num(s.mixer[i].id), RefKind::Mixer);
  for (size_t i = 0; i < s.markers.size(); ++i)
    if (!s.markers[i].name.empty())
      add(s.markers[i].name, s.markers[i].id != kNoId ? "gl:marker/" + num(s.markers[i].id) : "gl:marker/+" + num(i), RefKind::Marker);
  for (size_t i = 0; i < s.tracks.size(); ++i)
    if (!s.tracks[i].name.empty()) add(s.tracks[i].name, s.tracks[i].id != kNoId ? "gl:track/" + num(s.tracks[i].id) : "gl:track/+" + num(i), RefKind::Track);
  for (size_t i = 0; i < s.live.scenes.size(); ++i)
    if (!s.live.scenes[i].name.empty())
      add(s.live.scenes[i].name, s.live.scenes[i].id != kNoId ? "gl:scene/" + num(s.live.scenes[i].id) : "gl:scene/+" + num(i), RefKind::Scene);
  for (const SongLfo& l : s.lfos) add(l.name, "gl:lfo/" + num(l.id), RefKind::Lfo);
  for (const HarmonyChord& c : s.harmony.chords) {  // the chord lane: "Am7 · bar 5"
    const size_t before = out.size();
    add(c.symbol() + " \xC2\xB7 " + barLabel(s, c.start), "gl:chord/" + num(c.id), RefKind::Chord);
    if (out.size() > before) out.back().label = c.symbol();
  }
  for (const workspacesui::Info& w : workspacesui::list(a, layoutui::active())) add(w.name, wsTarget(w.name), RefKind::Workspace);
  return out;
}

// ---- ids on first use ----

nt::Ref materialize(App& a, const Ref& r) {
  const std::string body = r.target.substr(std::min(r.target.size(), r.target.find('/') + 1));
  if (body.empty() || body[0] != '+') return r;
  const std::vector<std::string> p = nt::targetParts(r.target);
  Ref out = r;
  const int i = std::atoi(body.c_str() + 1);
  const Song& s = a.doc.song();
  ObjectId id = kNoId;
  if (r.kind == RefKind::Marker && i >= 0 && i < static_cast<int>(s.markers.size())) {
    id = s.markers[static_cast<size_t>(i)].id;
    if (id == kNoId)
      a.doc.editSong(i18n::tr("Refer to a marker in notes"), [&](Song& x) { id = x.markers[static_cast<size_t>(i)].id = x.allocateId(); });
  } else if (r.kind == RefKind::Track && i >= 0 && i < static_cast<int>(s.tracks.size())) {
    id = s.tracks[static_cast<size_t>(i)].id;
    if (id == kNoId)
      a.doc.editSong(i18n::tr("Refer to a track in notes"), [&](Song& x) { id = x.tracks[static_cast<size_t>(i)].id = x.allocateId(); });
  } else if (r.kind == RefKind::Scene && i >= 0) {
    id = i < static_cast<int>(s.live.scenes.size()) ? s.live.scenes[static_cast<size_t>(i)].id : kNoId;
    if (id == kNoId)
      a.doc.editSong(i18n::tr("Refer to a scene in notes"), [&](Song& x) {
        if (static_cast<int>(x.live.scenes.size()) <= i) x.live.scenes.resize(static_cast<size_t>(i) + 1);
        id = x.live.scenes[static_cast<size_t>(i)].id = x.allocateId();
      });
  } else if (r.kind == RefKind::Cell && p.size() >= 2) {  // "gl:cell/+<track index>/<scene index>"
    const int ti = std::atoi(p[0].c_str() + (p[0].empty() ? 0 : 1)), k = std::atoi(p[1].c_str());
    if (ti < 0 || ti >= static_cast<int>(s.tracks.size()) || k < 0) return r;
    ObjectId tid = s.tracks[static_cast<size_t>(ti)].id, sid = k < static_cast<int>(s.live.scenes.size()) ? s.live.scenes[static_cast<size_t>(k)].id : kNoId;
    if (tid == kNoId || sid == kNoId)
      a.doc.editSong(i18n::tr("Refer to a slot in notes"), [&](Song& x) {
        if (x.tracks[static_cast<size_t>(ti)].id == kNoId) x.tracks[static_cast<size_t>(ti)].id = x.allocateId();
        if (static_cast<int>(x.live.scenes.size()) <= k) x.live.scenes.resize(static_cast<size_t>(k) + 1);
        if (x.live.scenes[static_cast<size_t>(k)].id == kNoId) x.live.scenes[static_cast<size_t>(k)].id = x.allocateId();
        tid = x.tracks[static_cast<size_t>(ti)].id;
        sid = x.live.scenes[static_cast<size_t>(k)].id;
      });
    out.target = "gl:cell/" + num(tid) + "/" + num(sid);
    return out;
  } else {
    return r;
  }
  out.target = std::string(nt::refScheme(r.kind)) + num(id);
  return out;
}

// ---- the app's own drags ----

bool overPage(ImVec2 m) {
  const int f = frameNo();
  for (const PageRect& r : gPages)
    if (r.frame >= f - 1 && m.x >= r.p0.x && m.x < r.p1.x && m.y >= r.p0.y && m.y < r.p1.y) return true;
  return false;
}
void carry(const Ref& r) {
  gCarried = r;
  gCarriedFrame = frameNo();
}
void hoverCarry(const Ref& r) {
  gHover = r;
  gHoverFrame = frameNo();
}

nt::Ref clipRef(App& a, ObjectId clip) {
  const Song& s = a.doc.song();
  const Clip* c = s.clip(clip);
  return Ref{"gl:clip/" + num(clip), c ? clipName(s, *c) : std::string(i18n::tr("Clip")), RefKind::Clip, true};
}
nt::Ref trackRef(App& a, int i) {
  const Song& s = a.doc.song();
  if (i < 0 || i >= static_cast<int>(s.tracks.size())) return {};
  const ObjectId id = s.tracks[static_cast<size_t>(i)].id;
  return Ref{id != kNoId ? "gl:track/" + num(id) : "gl:track/+" + num(static_cast<uint64_t>(i)), trackName(s, i), RefKind::Track, true};
}
nt::Ref regionRef(App& a, ObjectId pattern, ObjectId channel, Tick t0, Tick t1, int count) {
  const Song& s = a.doc.song();
  const Pattern* pt = s.pattern(pattern);
  char lab[160];
  std::snprintf(lab, sizeof lab, "%s \xC2\xB7 %s", i18n::plural(count, "%d note", "%d notes").c_str(), pt ? pt->name.c_str() : "");
  return Ref{"gl:region/" + num(pattern) + "/" + num(channel) + "/" + std::to_string(t0) + "/" + std::to_string(t1), lab, RefKind::Region, true};
}
nt::Ref chordRef(App& a, ObjectId chord) {
  const HarmonyChord* c = chordById(a.doc.song(), chord);
  return Ref{"gl:chord/" + num(chord), c ? c->symbol() : std::string(i18n::tr("Chord")), RefKind::Chord, true};
}
nt::Ref mixerRef(App& a, ObjectId track) { return Ref{"gl:mix/" + num(track), mixerName(a.doc.song(), track), RefKind::Mixer, true}; }
nt::Ref markerRef(App& a, int i) {
  const Song& s = a.doc.song();
  if (i < 0 || i >= static_cast<int>(s.markers.size())) return {};
  const Marker& m = s.markers[static_cast<size_t>(i)];
  return Ref{m.id != kNoId ? "gl:marker/" + num(m.id) : "gl:marker/+" + num(static_cast<uint64_t>(i)), m.name.empty() ? std::string(i18n::tr("Marker")) : m.name,
             RefKind::Marker, true};
}

// ---- drops ----

noteedit::DropInfo drop(App& a, ImVec2 p0, ImVec2 p1, bool target) {
  noteedit::DropInfo di;
  const int f = frameNo();
  {  // this page's rect, for the views' own drags
    bool found = false;
    for (PageRect& r : gPages)
      if (r.p0.x == p0.x && r.p0.y == p0.y) r.p1 = p1, r.frame = f, found = true;
    if (!found) gPages.push_back(PageRect{p0, p1, f});
    gPages.erase(std::remove_if(gPages.begin(), gPages.end(), [f](const PageRect& r) { return r.frame < f - 2; }), gPages.end());
  }
  const ImVec2 m = ImGui::GetIO().MousePos;
  const bool over = m.x >= p0.x && m.x < p1.x && m.y >= p0.y && m.y < p1.y;
  if (over && gCarriedFrame >= f - 2 && !gCarried.target.empty()) {  // a view handed an item over on its release
    di.deliver = true;
    di.refs.push_back(gCarried);
    gCarried = Ref{};
    gCarriedFrame = -10;
    return di;
  }
  if (over && gHoverFrame >= f - 1 && !gHover.target.empty()) {
    di.show = true;
    di.refs.push_back(gHover);
    return di;
  }
  if (!target) return di;
  const ImGuiPayload* pl = ImGui::GetDragDropPayload();
  if (!pl || !pl->Data) return di;
  const Song& s = a.doc.song();
  const ImGuiDragDropFlags fl = ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect;
  auto take = [&](const char* type) -> const ImGuiPayload* {
    if (!pl->IsDataType(type)) return nullptr;
    di.show = true;
    const ImGuiPayload* got = ImGui::AcceptDragDropPayload(type, fl);
    if (got && got->IsDelivery()) di.deliver = true;
    return got;
  };
  auto str = [](const ImGuiPayload* g) { return std::string(static_cast<const char*>(g->Data), static_cast<size_t>(g->DataSize)); };
  auto cstr = [](const ImGuiPayload* g) {
    std::string v(static_cast<const char*>(g->Data), static_cast<size_t>(g->DataSize));
    if (!v.empty() && v.back() == '\0') v.pop_back();
    return v;
  };
  auto fileRef = [&](const std::string& path, RefKind k) {
    const std::string scheme = k == RefKind::Folder ? "gl:folder/" : "gl:file/";
    di.refs.push_back(Ref{scheme + nt::encodeTarget(path), baseName(path), k, true});
  };
  struct OwnerSlot {
    ObjectId owner;
    int slot;
  };
  if (const ImGuiPayload* g = take("GL_CHANNEL"); g && g->DataSize >= static_cast<int>(sizeof(ObjectId))) {
    const ObjectId id = *static_cast<const ObjectId*>(g->Data);
    const Channel* c = s.channel(id);
    di.refs.push_back(Ref{"gl:ch/" + num(id), c ? c->name : std::string(), RefKind::Channel, true});
  } else if (const ImGuiPayload* g2 = take("GL_PATTERN"); g2 && g2->DataSize >= static_cast<int>(sizeof(ObjectId))) {
    const ObjectId id = *static_cast<const ObjectId*>(g2->Data);
    const Pattern* pt = s.pattern(id);
    di.refs.push_back(Ref{"gl:pat/" + num(id), pt ? pt->name : std::string(), RefKind::Pattern, true});
  } else if (const ImGuiPayload* g3 = take("GL_CLIPSRC"); g3 && g3->DataSize >= static_cast<int>(sizeof(browserui::ClipSrcPayload))) {
    const browserui::ClipSrcPayload cs = *static_cast<const browserui::ClipSrcPayload*>(g3->Data);
    if (cs.kind == static_cast<int>(ClipKind::Pattern)) {
      const Pattern* pt = s.pattern(cs.id);
      di.refs.push_back(Ref{"gl:pat/" + num(cs.id), pt ? pt->name : std::string(), RefKind::Pattern, true});
    } else if (cs.kind == static_cast<int>(ClipKind::Audio)) {
      const Channel* c = s.channel(cs.id);
      di.refs.push_back(Ref{"gl:ch/" + num(cs.id), c ? c->name : std::string(), RefKind::Channel, true});
    } else {
      const AutomationClip* au = s.automation(cs.id);
      di.refs.push_back(Ref{"gl:auto/" + num(cs.id), au ? au->name : std::string(), RefKind::Automation, true});
    }
  } else if (const ImGuiPayload* g4 = pl->IsDataType("GL_SLOT") ? take("GL_SLOT") : pl->IsDataType("GL_STUDIODEV") ? take("GL_STUDIODEV") : take("GL_LIVEDEV");
             g4 && g4->DataSize >= static_cast<int>(sizeof(OwnerSlot))) {
    const OwnerSlot os = *static_cast<const OwnerSlot*>(g4->Data);
    di.refs.push_back(Ref{"gl:slot/" + num(os.owner) + "/" + std::to_string(os.slot), pluginName(s, os.owner, os.slot), RefKind::Slot, true});
  } else if (const ImGuiPayload* g5 = take("GL_PLUGIN")) {
    const std::string type = str(g5);
    const PluginInfo* in = findPlugin(type);
    di.refs.push_back(Ref{"gl:plugin/" + nt::encodeTarget(type), in ? in->name : type, RefKind::Plugin, true});
  } else if (const ImGuiPayload* g6 = pl->IsDataType("GL_FILE") ? take("GL_FILE") : pl->IsDataType("GL_ITEM") ? take("GL_ITEM") : take("GL_SWING")) {
    fileRef(str(g6), RefKind::File);
  } else if (const ImGuiPayload* g7 = take("GL_BFOLDER")) {
    fileRef(str(g7), RefKind::Folder);
  } else if (const ImGuiPayload* g8 = take("GL_FILES")) {
    di.text = str(g8);  // display names only (the paths are not in the payload)
    std::replace(di.text.begin(), di.text.end(), '\n', ' ');
  } else if (const ImGuiPayload* g9 = take("GL_LFO"); g9 && g9->DataSize >= static_cast<int>(sizeof(ObjectId))) {
    const ObjectId id = *static_cast<const ObjectId*>(g9->Data);
    const SongLfo* l = s.lfo(id);
    di.refs.push_back(Ref{"gl:lfo/" + num(id), l && !l->name.empty() ? l->name : std::string(i18n::tr("LFO")), RefKind::Lfo, true});
  } else if (const ImGuiPayload* g10 = take("GL_STAGE_ROOM"); g10 && g10->DataSize >= static_cast<int>(sizeof(int))) {
    const int i = *static_cast<const int*>(g10->Data);
    if (i >= 0 && i < roomops::roomCount(s))
      di.refs.push_back(Ref{"gl:room/" + num(roomops::roomIdAt(s, i)), roomops::roomName(s, i), RefKind::Room, true});
  } else if (const ImGuiPayload* g11 = take("GL_SCENE"); g11 && g11->DataSize >= static_cast<int>(sizeof(int))) {
    const int k = *static_cast<const int*>(g11->Data);
    const ObjectId id = k >= 0 && k < static_cast<int>(s.live.scenes.size()) ? s.live.scenes[static_cast<size_t>(k)].id : kNoId;
    di.refs.push_back(Ref{id != kNoId ? "gl:scene/" + num(id) : "gl:scene/+" + std::to_string(k), sceneName(s, k), RefKind::Scene, true});
  } else if (const ImGuiPayload* g13 = take("GL_CHORD"); g13 && g13->DataSize >= static_cast<int>(sizeof(ObjectId))) {
    di.refs.push_back(chordRef(a, *static_cast<const ObjectId*>(g13->Data)));
  } else if (const ImGuiPayload* g14 = take("GL_WORKSPACE"); g14 && g14->DataSize >= static_cast<int>(sizeof(int))) {
    const int i = *static_cast<const int*>(g14->Data);
    const std::vector<workspacesui::Info> l = workspacesui::list(a, layoutui::active());
    if (i >= 0 && i < static_cast<int>(l.size())) di.refs.push_back(Ref{wsTarget(l[static_cast<size_t>(i)].name), l[static_cast<size_t>(i)].name, RefKind::Workspace, true});
  } else if (const ImGuiPayload* g12 = take("GL_PANETAB")) {
    const std::string pane = cstr(g12);
    di.refs.push_back(Ref{"gl:view/" + nt::encodeTarget(pane), pane, RefKind::View, true});
  } else {
    for (const char* type : kPluginPayloads) {
      if (!pl->IsDataType(type)) continue;
      if (gOriginFrame < f - 2 || gOrigin.owner == kNoId) break;  // no editor seen starting it
      const ImGuiPayload* g = take(type);
      if (g && g->DataSize >= static_cast<int>(sizeof(int))) {
        const int n = *static_cast<const int*>(g->Data);
        const std::string pn = pluginName(s, gOrigin.owner, gOrigin.slot);
        char lab[160];
        std::snprintf(lab, sizeof lab, "%s %s %d", pn.c_str(), pluginItemWhat(type), n + 1);
        di.refs.push_back(Ref{"gl:pitem/" + num(gOrigin.owner) + "/" + std::to_string(gOrigin.slot) + "/" + pluginItemWhat(type) + "/" + std::to_string(n), lab,
                              RefKind::PItem, true});
      }
      break;
    }
  }
  if (!di.show && over)
    for (const char* t : {"GL_LAYERKID", "GL_LIVEPRM", "GL_BARPIN"})
      if (pl->IsDataType(t)) a.setHint(i18n::tr("This can't be referenced in a note"));
  if (!di.deliver) di.refs.resize(std::min<size_t>(di.refs.size(), 1));
  return di;
}

void hook(App& a, noteedit::Host& h) {
  h.chip = [&a](const Ref& r) { return chip(a, r); };
  h.open = [&a](const Ref& r, int clicks) { open(a, r, clicks); };
  h.mentions = [&a](const std::string& f) { return mentions(a, f); };
  h.materialize = [&a](const Ref& r) { return materialize(a, r); };
  h.drop = [&a](ImVec2 p0, ImVec2 p1, bool target) { return drop(a, p0, p1, target); };
}

// ---- plugin editors ----

void editorDrawn(const PluginTarget& t) {
  const ImGuiPayload* pl = ImGui::GetDragDropPayload();
  if (!pl || pl->DataFrameCount != ImGui::GetFrameCount()) return;
  for (const char* type : kPluginPayloads)
    if (pl->IsDataType(type)) {
      gOrigin = t;
      gOriginFrame = frameNo();
      return;
    }
}

std::string copyParamRef(App& a, ParamId pid) {
  const Song& s = a.doc.song();
  const Ref r{"gl:param/" + num(pid.owner) + "/" + std::to_string(pid.index), paramDisplayName(s, pid), RefKind::Param, true};
  const std::string text = nt::refMarkup(r);
  ImGui::SetClipboardText(text.c_str());
  a.notify(std::string(i18n::tr("Copied a note reference: ")) + r.label);
  return text;
}

}  // namespace gl::noteref
