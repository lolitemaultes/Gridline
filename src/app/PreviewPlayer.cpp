#include "PreviewPlayer.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <map>
#include <mutex>
#include <thread>
#include "../core/BrowserIndex.h"
#include "../core/RemoteFs.h"
#include "../core/ThreadName.h"
#include "../engine/PreviewRender.h"
#include "App.h"
#include "BrowserUi.h"
#include "../core/I18n.h"

namespace fs = std::filesystem;

namespace gl::preview {
namespace {

// Files up to this size are read at once, longer ones in the background (the window must not wait for them).
constexpr uintmax_t kAtOnce = 2u << 20;

bool shownFrom(const std::string& from) {
  return from == "browser" || from == "file dialog" || from == "playlist";
}

struct Load {
  enum Kind { None, File, Render, Note } kind = None;
  Source source;
  std::string from, path;
  uint64_t ask = 0;
  double start = -1, since = 0;
  bool exact = false;
};

struct State {
  Load load;
  Elsewhere other;
  uint64_t otherAsk = 0, dismissed = 0;
  Source used;        // whose uses are being stepped through
  size_t nextUse = 0;
  struct Look {
    double at = -1;
    bool gone = false;
  };
  std::map<std::string, Look> looked;  // missing()
};
State& S() {
  static State s;
  return s;
}

// One worker renders; the newest request wins and stops the one before.
struct Renderer {
  std::mutex mu;
  Song want, done;
  bool has = false, busy = false, ready = false;
  int rate = 44100;
  uint64_t ask = 0, doneAsk = 0;
  std::atomic<bool> cancel{false};
  SamplePtr out;
};
Renderer& R() {
  static Renderer& r = *new Renderer;  // (never destroyed: the worker may still run at the end)
  return r;
}

void renderInBackground(Song&& one, int rate, uint64_t ask) {
  Renderer& r = R();
  std::lock_guard<std::mutex> lk(r.mu);
  r.want = std::move(one), r.rate = rate, r.ask = ask, r.has = true;
  r.cancel = true;
  if (r.busy) return;
  r.busy = true;
  std::thread([] {
    threads::setName("gl-preview");
    Renderer& q = R();
    for (;;) {
      Song song;
      int rate = 0;
      uint64_t ask = 0;
      {
        std::lock_guard<std::mutex> lk(q.mu);
        if (!q.has) {
          q.busy = false;
          return;
        }
        song = std::move(q.want), rate = q.rate, ask = q.ask, q.has = false;
        q.cancel = false;
      }
      SamplePtr s = renderPreview(song, rate, &q.cancel);
      std::lock_guard<std::mutex> lk(q.mu);
      if (!q.has) q.out = std::move(s), q.done = std::move(song), q.doneAsk = ask, q.ready = true;
    }
  }).detach();
}

const Clip* clipOf(const Song& s, ObjectId id) {
  for (const Clip& c : s.playlist)
    if (c.id == id) return &c;
  return nullptr;
}

ObjectId channelOf(App& a, const Source& s) {
  if (s.kind == Source::Kind::Channel) return s.id;
  const Clip* c = s.kind == Source::Kind::Clip ? clipOf(a.doc.song(), s.id) : nullptr;
  return c ? c->source : kNoId;
}

PreviewInfo infoOf(App& a, const Source& s, const std::string& from, const std::string& path, bool song) {
  PreviewInfo i{from, path, channelOf(a, s)};
  if (s.kind == Source::Kind::Clip) i.clip = s.id;
  i.inSong = song;
  return i;
}

void sound(App& a, const Load& l, SamplePtr s) {
  a.engine.setPreviewVolume(volume(a));
  browserui::previewDecoded(a, l.path, std::move(s), infoOf(a, l.source, l.from, l.path, false), l.start, l.exact);
}

void cannot(App& a, const std::string& path) { a.notify("Cannot decode " + fs::u8path(path).filename().u8string(), true); }

}  // namespace

void play(App& a, const Source& s, const std::string& from, double startNorm, bool exact) {
  State& st = S();
  Load l;
  l.source = s, l.from = from, l.start = startNorm, l.exact = exact, l.since = ImGui::GetTime();
  l.path = pathOf(a, s);
  st.load = {};
  if (l.path.empty()) return stop(a);
  // What sounds gives way at once, also to a sound that is still read or made.
  auto wait = [&](Load::Kind kind) {
    a.stopPreview();
    l.kind = kind, l.ask = a.engine.askPreview();
    st.load = l;
  };
  if (s.kind == Source::Kind::File && browse::kindOf(l.path) == browse::Kind::Instrument && !remotefs::isRemote(l.path)) {
    a.engine.setPreviewVolume(volume(a));
    wait(Load::Note);
    return browserui::previewInstrument(l.path, l.ask, from);
  }
  Song one;
  if (s.ofSong() && inSong(a) && previewSong(a.doc.song(), s.kind == Source::Kind::Channel ? s.id : kNoId, s.kind == Source::Kind::Clip ? s.id : kNoId, one)) {
    wait(Load::Render);
    return renderInBackground(std::move(one), std::max(8000, static_cast<int>(a.engine.sampleRate())), l.ask);
  }
  std::error_code ec;
  const bool later = remotefs::isRemote(l.path) || (l.path.rfind("builtin:", 0) != 0 && fs::file_size(fs::u8path(l.path), ec) > kAtOnce && !ec);
  if (SamplePtr there = later ? sampleCache().request(l.path) : sampleCache().get(l.path)) return sound(a, l, std::move(there));
  if (later) return wait(Load::File);
  stop(a);
  cannot(a, l.path);
}

void stop(App& a) {
  S().load = {};
  a.stopPreview();
}

void toggle(App& a, const Source& s, const std::string& from) {
  if (plays(a, s)) stop(a);
  else play(a, s, from);
}

void jump(App& a, const Source& s, const std::string& from, double frame, double frames, bool exact) {
  const Now n = now(a);
  const double norm = std::clamp(frames > 0 ? frame / frames : 0.0, 0.0, 0.9999);
  if (n.source != s) return play(a, s, from, norm, exact);
  if (n.loading) S().load.start = norm, S().load.exact = exact;
  else if (const Sample* p = a.engine.previewSamplePtr()) a.engine.jumpPreview(norm * static_cast<double>(p->frames()), exact);
}

bool escape(App& a) {
  if (!now(a)) return false;
  if (a.engine.previewing() && a.engine.previewQueue().queued) a.engine.cancelPreviewJump();
  else stop(a);
  return true;
}

static void tickDescriber();
void tick(App& a) {
  tickDescriber();
  State& st = S();
  if (st.load.kind != Load::None && !a.engine.previewAsked(st.load.ask)) st.load = {};  // something newer, or Stop
  if (st.load.kind == Load::File) {
    const Load l = st.load;
    SampleCache& c = sampleCache();
    SamplePtr s = c.request(l.path);
    if (!s && !c.isPending(l.path)) {
      s = c.request(l.path);  // (finished between the two)
      if (!s && !c.isPending(l.path)) {
        st.load = {};
        cannot(a, l.path);
      }
    }
    if (s) {
      st.load = {};
      sound(a, l, std::move(s));
    }
  } else if (st.load.kind == Load::Render) {
    SamplePtr s;
    Song one;
    bool got = false;
    {
      Renderer& r = R();
      std::lock_guard<std::mutex> lk(r.mu);
      if (r.ready) got = r.doneAsk == st.load.ask, s = std::move(r.out), one = std::move(r.done), r.ready = false;
    }
    if (got) {
      const Load l = st.load;
      st.load = {};
      a.engine.setPreviewVolume(volume(a));
      if (s) browserui::previewRendered(a, l.path, std::move(s), infoOf(a, l.source, l.from, l.path, true), one, l.start, l.exact);
      else if (!missing(a, l.source)) a.notify(std::string(i18n::tr("Nothing to hear in ")) + nameOf(a, l.source));
    }
  }
  // Which sound the Browser shows: one started elsewhere, until the Browser starts its own or the user goes back. Playing the shown one
  // again from its panel is not another sound.
  const Now n = now(a);
  const uint64_t ask = a.engine.previewSerial();
  if (n && ask != st.otherAsk && ask != st.dismissed) {
    if (n.from == "browser") {
      if (n.source != st.other.source) st.other = {};
    } else if (n.from != "file dialog") {
      st.other = Elsewhere{n.source, n.from};
    }
    if (!n.loading) st.otherAsk = ask;
  }
  if (st.other.source && pathOf(a, st.other.source).empty()) st.other = {};  // its channel or clip was deleted
}

Now now(App& a, bool editors) {
  Now n;
  const Load& l = S().load;
  if (l.kind != Load::None && a.engine.previewAsked(l.ask)) {
    n.source = l.source, n.from = l.from, n.loading = true, n.inSong = l.kind == Load::Render;
    n.waited = ImGui::GetTime() - l.since;
    return n;
  }
  const PreviewInfo& i = a.engine.previewInfo();
  if (!shownFrom(i.from)) {
    if (!editors || i.path.empty() || !a.engine.previewing()) return n;
    n.source = fileSource(i.path), n.from = i.from;
    return n;
  }
  n.source = i.clip != kNoId ? clipSource(i.clip) : i.channel != kNoId ? channelSource(i.channel) : fileSource(i.path);
  n.from = i.from, n.inSong = i.inSong;
  return n;
}

bool plays(App& a, const Source& s) { return s && now(a, true).source == s; }

const Elsewhere& elsewhere() { return S().other; }

void backToSelected(App& a) {
  S().other = {};
  S().dismissed = a.engine.previewSerial();
}

void failed(App& a, uint64_t ask) {
  (void)a;
  if (S().load.ask == ask) S().load = {};
}

std::string pathOf(App& a, const Source& s) {
  if (s.kind == Source::Kind::File) return s.path;
  const Channel* c = a.doc.song().channel(channelOf(a, s));
  return c ? c->plugin.data : std::string();
}

std::string nameOf(App& a, const Source& s) {
  if (s.kind != Source::Kind::File)
    if (const Channel* c = a.doc.song().channel(channelOf(a, s)); c && !c->name.empty()) return c->name;
  std::string file;
  int bank = 0, program = 0;
  const std::string p = pathOf(a, s);
  return fs::u8path(browse::splitPatchItem(p, file, bank, program) ? file : p).filename().u8string();
}

bool missing(App& a, const Source& s) {
  State& st = S();
  std::string p = pathOf(a, s), file;
  int bank = 0, program = 0;
  if (browse::splitPatchItem(p, file, bank, program)) p = file;
  if (p.empty() || p.rfind("builtin:", 0) == 0 || remotefs::isRemote(p)) return false;
  const double t = ImGui::GetTime();
  if (st.looked.size() > 2000) st.looked.clear();
  State::Look& k = st.looked[p];
  if (k.at < 0 || t - k.at > 1.0) {
    std::error_code ec;
    k.at = t, k.gone = !fs::exists(fs::u8path(p), ec);
  }
  return k.gone;
}

Uses usesOf(App& a, const Source& s) {
  Uses u;
  const Song& song = a.doc.song();
  const ObjectId ch = channelOf(a, s);
  for (size_t i = 0; i < song.channels.size(); ++i)
    if (song.channels[i].id == ch) u.channel = static_cast<int>(i) + 1;
  std::vector<const Clip*> v;
  for (const Clip& c : song.playlist)
    if (c.kind == ClipKind::Audio && c.source == ch) v.push_back(&c);
  std::stable_sort(v.begin(), v.end(), [](const Clip* x, const Clip* y) { return x->start < y->start; });
  for (const Clip* c : v) u.clips.push_back(c->id);
  return u;
}

namespace {
struct Describer {
  std::mutex mu;
  bool busy = false, ready = false, facts = false;
  std::string path;
  browse::FileMeta done;
  Fine fine;
  std::map<std::string, Fine> known;  // (UI thread; an empty one: it could not be read)
};
Describer& describer() {
  static Describer& d = *new Describer;  // (never destroyed: the worker may still run at the end)
  return d;
}
}  // namespace
const Fine* describe(const std::string& path, bool facts) {
  Describer& d = describer();
  if (path.empty() || remotefs::isRemote(path)) return nullptr;
  if (const auto it = d.known.find(path); it != d.known.end()) return it->second.peaks.empty() ? nullptr : &it->second;
  {
    const std::lock_guard<std::mutex> l(d.mu);
    if (d.busy || d.ready) return nullptr;  // (one at a time; asked again next frame)
    d.busy = true;
  }
  std::thread([&d, path, facts] {
    threads::setName("gl-sound-facts");
    browse::FileMeta m;
    Fine f;
    try {
      if (facts) m = browse::Index::describe(path, true);
      std::error_code ec;
      if (const auto size = fs::file_size(fs::u8path(path), ec); !ec && size < 200u * 1024 * 1024)  // (a long recording keeps the index's waveform)
        if (const SamplePtr s = loadSample(path); s && s->frames() > 0)
          f = Fine{static_cast<double>(s->frames()), static_cast<double>(s->sampleRate), browse::computePeaks(s->left, s->right, 1024)};
    } catch (...) {  // (an unreadable file: it stays as it is)
      m = {}, f = {};
    }
    const std::lock_guard<std::mutex> l(d.mu);
    d.busy = false, d.ready = true, d.path = path, d.facts = facts && !m.path.empty(), d.done = std::move(m), d.fine = std::move(f);
  }).detach();
  return nullptr;
}
static void tickDescriber() {
  Describer& d = describer();
  const std::lock_guard<std::mutex> l(d.mu);
  if (!d.ready) return;
  d.ready = false;
  if (d.known.size() > 200) d.known.clear();
  d.known[d.path] = std::move(d.fine);
  if (!d.facts) return;
  d.done.tags = browserui::index().tagsOf(d.done.path);
  browserui::index().put(d.done);
}

void showNextUse(App& a, const Source& s) {
  State& st = S();
  const Uses u = usesOf(a, s);
  if (u.clips.empty()) return;
  if (st.used != s) st.used = s, st.nextUse = 0;
  const Clip* c = clipOf(a.doc.song(), u.clips[st.nextUse % u.clips.size()]);
  st.nextUse = (st.nextUse + 1) % u.clips.size();
  if (!c) return;
  a.showPlaylist = true;
  a.focusWindow = "Playlist";
  a.playlist.selected = {c->id};
  a.playlist.scrollX = std::max(0.0f, static_cast<float>(c->start) * a.playlist.pxPerTick - 120.0f);
}

bool inSong(App& a) { return a.settings.getBool("preview.inSong"); }

void setInSong(App& a, bool on) {
  if (on == inSong(a)) return;
  a.settings.set("preview.inSong", on);
  const Now n = now(a);
  if (n && n.source.ofSong()) play(a, n.source, n.from);  // what is heard changes with the switch
}

double volume(App& a) { return std::clamp(a.settings.getNumber("preview.volume"), 0.0, 1.0); }

void setVolume(App& a, double v) {
  a.settings.set("preview.volume", std::clamp(std::round(v * 100) / 100, 0.0, 1.0));
  a.engine.setPreviewVolume(volume(a));
}

bool command(App& a, const std::string& what, const std::string& key) {
  const Source s = sourceOf(key);
  const char* const from = s.ofSong() ? "playlist" : "browser";  // (the Browser's panel shows it either way)
  if (what == "stop") return stop(a), true;
  if (what == "play" && s) return play(a, s, from), true;
  if (what == "toggle" && s) return toggle(a, s, from), true;
  return false;
}

}  // namespace gl::preview
