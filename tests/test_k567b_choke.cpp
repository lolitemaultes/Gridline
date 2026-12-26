// Gridline - K-567 b: a CLAP host chokes and lets go notes of Gridline's own instruments, through the plugin's entry.
// Every instrument of the suite: two notes (one key let go, one held); a choke for every key ends all of it within
// 10 ms, one for a single key ends that key's note, let go already or held, and leaves the other; a note on the choke's
// own sample plays. A note-off for every key lets go and does not cut.
#include <dlfcn.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <set>
#include <string>
#include <vector>
#include <clap/clap.h>
#include "Check.h"
#include "Hermetic.h"

namespace {

constexpr double kSr = 48000;
constexpr int kBlock = 480;  // 10 ms

struct Events {
  std::vector<clap_event_note_t> ev;
  static uint32_t size(const clap_input_events_t* l) { return static_cast<uint32_t>(static_cast<Events*>(l->ctx)->ev.size()); }
  static const clap_event_header_t* get(const clap_input_events_t* l, uint32_t i) { return &static_cast<Events*>(l->ctx)->ev[i].header; }
};
bool noOut(const clap_output_events_t*, const clap_event_header_t*) { return true; }
const void* noExt(const clap_host_t*, const char*) { return nullptr; }
void nothing(const clap_host_t*) {}
const clap_host_t kHost = {CLAP_VERSION_INIT, nullptr, "test", "test", "", "1", noExt, nothing, nothing, nothing};

struct Synth {
  const clap_plugin_t* p = nullptr;
  Events next;
  std::vector<float> l, r;  // all heard so far (the main output)
  int64_t at = 0;
  Synth(const clap_plugin_factory_t* f, const char* id) {
    p = f->create_plugin(f, &kHost, id);
    if (!p || !p->init(p) || !p->activate(p, kSr, 1, kBlock) || !p->start_processing(p)) p = nullptr;
    for (int k = 0; p && k < 20; ++k) run(1), p->on_main_thread(p);  // (tables are built here)
    l.clear(), r.clear();
  }
  ~Synth() {
    if (p) p->stop_processing(p), p->deactivate(p), p->destroy(p);
  }
  void note(int type, int key, int channel = 0, int when = 0, int id = -1) {
    clap_event_note_t e{};
    e.header = {sizeof e, static_cast<uint32_t>(when), CLAP_CORE_EVENT_SPACE_ID, static_cast<uint16_t>(type), 0};
    e.note_id = id, e.port_index = key < 0 ? static_cast<int16_t>(-1) : static_cast<int16_t>(0);
    e.channel = static_cast<int16_t>(channel), e.key = static_cast<int16_t>(key), e.velocity = 0.9;
    next.ev.push_back(e);
  }
  void run(int blocks) {
    const clap_plugin_audio_ports_t* ap = static_cast<const clap_plugin_audio_ports_t*>(p->get_extension(p, CLAP_EXT_AUDIO_PORTS));
    const uint32_t outs = ap ? ap->count(p, false) : 1;
    for (int b = 0; b < blocks; ++b) {
      std::vector<std::vector<float>> buf(2 * outs, std::vector<float>(kBlock));
      std::vector<float*> ch;
      for (auto& x : buf) ch.push_back(x.data());
      std::vector<clap_audio_buffer_t> ab(outs);
      for (uint32_t o = 0; o < outs; ++o) ab[o].data32 = &ch[2 * o], ab[o].channel_count = 2;
      clap_input_events_t in{&next, Events::size, Events::get};
      clap_output_events_t out{nullptr, noOut};
      clap_process_t pr{};
      pr.steady_time = at, pr.frames_count = kBlock, pr.audio_outputs = ab.data(), pr.audio_outputs_count = outs;
      pr.in_events = &in, pr.out_events = &out;
      p->process(p, &pr);
      at += kBlock, next.ev.clear();
      l.insert(l.end(), buf[0].begin(), buf[0].end()), r.insert(r.end(), buf[1].begin(), buf[1].end());
    }
  }
  float loud(int fromBlock) const {  // from a block on
    float m = 0;
    for (size_t i = static_cast<size_t>(fromBlock) * kBlock; i < l.size(); ++i) m = std::max({m, std::fabs(l[i]), std::fabs(r[i])});
    return m;
  }
  int blocks() const { return static_cast<int>(l.size()) / kBlock; }
};

// How far apart two takes are from a block on, relative to how loud the first is.
float apart(const Synth& a, const Synth& b, int from) {
  float d = 0;
  for (size_t i = static_cast<size_t>(from) * kBlock; i < std::min(a.l.size(), b.l.size()); ++i) d = std::max(d, std::fabs(a.l[i] - b.l[i]));
  return d / std::max(1e-9f, a.loud(from));
}

std::string list(const std::vector<std::string>& v) {
  std::string s;
  for (const auto& x : v) s += (s.empty() ? "" : ", ") + x;
  return s.empty() ? "none" : s;
}

// The file a CLAP's code is in: on a Mac the .clap is a folder.
std::string codeOf(const std::string& clap) {
  namespace fs = std::filesystem;
  return fs::is_directory(clap) ? (fs::path(clap) / "Contents" / "MacOS" / fs::path(clap).stem()).string() : clap;
}

// One instrument in detail: which notes a choke reaches, on the sample it is given at.
void testWhich(const clap_plugin_factory_t* f, const char* id) {
  auto name = [&](const char* s) { return std::string(id + std::strlen("org.gridline.suite.")) + ": " + s; };
  auto play = [&](Synth& s, bool a, bool b) {  // 60 on channel 0 (note id 5) and 67 on channel 2 (note id 6), held
    if (a) s.note(CLAP_EVENT_NOTE_ON, 60, 0, 0, 5);
    if (b) s.note(CLAP_EVENT_NOTE_ON, 67, 2, 0, 6);
    s.run(20);
  };
  Synth low(f, id), high(f, id), chord(f, id);
  play(low, true, false), play(high, false, true), play(chord, true, true);
  const int c = chord.blocks();
  low.run(20), high.run(20), chord.run(20);
  const float both = apart(high, chord, c + 1);
  expect(high.loud(c + 1) > 0.01f && low.loud(c + 1) > 0.01f && both > 0.3f, name("two held notes sound together").c_str());
  auto after = [&](int type, int key, int channel, int noteId, const Synth& left, const char* what) {
    Synth s(f, id);
    play(s, true, true);
    s.note(type, key, channel, 100, noteId), s.run(20);
    const float d = apart(left, s, c + 1);
    if (d > 0.02f) std::printf("# %g\n", static_cast<double>(d));
    expect(d < 0.02f, name(what).c_str());
  };
  after(CLAP_EVENT_NOTE_CHOKE, 60, 0, -1, high, "a choke of one key of a held chord leaves the other alone");
  after(CLAP_EVENT_NOTE_CHOKE, 60, -1, -1, high, "... with any channel");
  after(CLAP_EVENT_NOTE_CHOKE, 60, 2, -1, chord, "... not on another channel");
  after(CLAP_EVENT_NOTE_CHOKE, -1, 2, -1, low, "a choke of a channel leaves the others");
  after(CLAP_EVENT_NOTE_CHOKE, -1, -1, 6, low, "a note named by its id alone");
  after(CLAP_EVENT_NOTE_CHOKE, -1, -1, 9, chord, "... an id that plays nothing");
  Synth again(f, id);  // the same key again beside a held note, while the choked voice still fades
  play(again, true, true);
  again.note(CLAP_EVENT_NOTE_CHOKE, 60, 0, 0), again.note(CLAP_EVENT_NOTE_ON, 60, 0, 0), again.run(20);
  expect(apart(high, again, c + 1) > 0.3f, name("a choked key plays again at once").c_str());
  Synth cut(f, id);
  play(cut, true, true);
  cut.note(CLAP_EVENT_NOTE_CHOKE, -1, -1, 137), cut.run(2);
  float step = 0, was = 0;
  for (size_t i = 1; i < cut.l.size(); ++i) {
    float& m = i < static_cast<size_t>(c) * kBlock + 137 ? was : step;
    m = std::max(m, std::fabs(cut.l[i] - cut.l[i - 1]));
  }
  float before = 0;
  for (size_t i = 0; i < static_cast<size_t>(c) * kBlock + 137; ++i) before = std::max(before, std::fabs(cut.l[i] - chord.l[i]));
  expect(before == 0.0f, name("nothing changes before the choke's sample").c_str());
  expect(step <= 1.2f * was, name("the choke does not click").c_str());
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k567b");
  void* lib = dlopen(codeOf(GRIDLINE_SUITE_CLAP).c_str(), RTLD_NOW | RTLD_LOCAL);
  const auto* entry = lib ? static_cast<const clap_plugin_entry_t*>(dlsym(lib, "clap_entry")) : nullptr;
  if (!lib) std::printf("# %s\n", dlerror());
  expect(entry && entry->init(GRIDLINE_SUITE_CLAP), "the suite loads");
  if (!entry) return finish();
  const auto* f = static_cast<const clap_plugin_factory_t*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
  const char* only = std::getenv("GRIDLINE_SUITE_ONLY");  // debugging one: a part of its id
  std::vector<std::string> rings, keyRings, keyGone, mute, cutByOff, offKept, clicks;
  int played = 0, together = 0;
  for (uint32_t i = 0; i < f->get_plugin_count(f); ++i) {
    const clap_plugin_descriptor_t* d = f->get_plugin_descriptor(f, i);
    bool inst = false;
    for (const char* const* x = d->features; x && *x; ++x) inst = inst || std::strcmp(*x, CLAP_PLUGIN_FEATURE_INSTRUMENT) == 0;
    if (!inst || (only && !std::strstr(d->id, only))) continue;
    // One key let go and one held, then everything choked, and later a new note.
    auto start = [&](Synth& s, bool both) {
      s.note(CLAP_EVENT_NOTE_ON, 60), s.run(8);
      if (both) s.note(CLAP_EVENT_NOTE_ON, 67), s.run(6);
      else s.run(6);
      s.note(CLAP_EVENT_NOTE_OFF, 60), s.run(1);
    };
    Synth ring(f, d->id), all(f, d->id);
    if (!ring.p || !all.p) continue;
    start(ring, true), start(all, true);
    const float before = all.loud(0);
    const int c = all.blocks();
    ring.run(30);
    all.note(CLAP_EVENT_NOTE_CHOKE, -1, -1), all.run(30);
    if (before < 1e-4f) continue;  // (needs a sample or a sequence: no sound of its own)
    ++played;
    if (std::getenv("K567B_VERBOSE")) std::printf("# %s: %g, 10 ms after a choke %g, 100 ms %g\n", d->name, static_cast<double>(before), static_cast<double>(all.loud(c + 1)), static_cast<double>(all.loud(c + 10)));
    if (all.loud(c + 1) > 1e-4f * std::max(1.0f, before)) rings.push_back(d->name);
    all.note(CLAP_EVENT_NOTE_CHOKE, -1, -1), all.note(CLAP_EVENT_NOTE_ON, 60);
    const int n = all.blocks();
    all.run(20);
    if (all.loud(n) < 0.05f * before) mute.push_back(d->name);
    // One key, let go already: what is left is the other note alone.
    Synth one(f, d->id);
    one.note(CLAP_EVENT_NOTE_ON, 60), one.run(8);
    one.note(CLAP_EVENT_NOTE_OFF, 60), one.run(1);
    const int o = one.blocks();
    one.note(CLAP_EVENT_NOTE_CHOKE, 60), one.run(30);
    if (one.loud(o + 1) > 1e-4f * std::max(1.0f, before)) keyRings.push_back(d->name);
    // The other key goes on (where it still sounds by itself).
    Synth other(f, d->id), same(f, d->id);
    start(other, true);
    same.run(8), same.note(CLAP_EVENT_NOTE_ON, 67), same.run(7);
    const int t = other.blocks();
    other.note(CLAP_EVENT_NOTE_CHOKE, 60), other.run(30), same.run(30);
    if (same.loud(t + 1) > 1e-3f) {
      ++together;
      if (other.loud(t + 1) < 0.02f * same.loud(t + 1)) keyGone.push_back(d->name);
    }
    // A note-off for every key: let go as key by key.
    Synth each(f, d->id), wild(f, d->id), held(f, d->id);
    for (Synth* s : {&each, &wild, &held}) s->note(CLAP_EVENT_NOTE_ON, 60), s->run(10);
    const int w = each.blocks();
    each.note(CLAP_EVENT_NOTE_OFF, 60), wild.note(CLAP_EVENT_NOTE_OFF, -1, -1);
    each.run(100), wild.run(100), held.run(100);
    const float want = apart(held, each, w), got = apart(held, wild, w), noise = apart(each, wild, w);
    if (want > 0.05f && noise > 0.05f && got < 0.01f) offKept.push_back(d->name);
    if (each.loud(w) > 1e-3f && wild.loud(w) < 0.3f * each.loud(w)) cutByOff.push_back(d->name);
  }
  std::printf("# %d instruments heard, %d with a second note beside\n", played, together);
  auto none = [&](const std::vector<std::string>& v, const std::string& what) { expect(v.empty(), (what + " (not: " + list(v) + ")").c_str()); };
  expect(only || played > 25, "the suite's instruments sound");
  none(rings, "a choke for every key: silent within 10 ms");
  none(mute, "... a note on the choke's own sample plays");
  none(keyRings, "a choke for one key ends its note, let go before");
  none(keyGone, "... and leaves the others");
  none(offKept, "a note-off for every key lets go");
  none(cutByOff, "... and cuts nothing");
  if (!only) testWhich(f, "org.gridline.suite.synth");
  return finish();
}
