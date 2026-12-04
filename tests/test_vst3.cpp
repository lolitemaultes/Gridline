// Gridline — VST3 hosting tests. Uses only the in-tree test plugin
// (GridlineTest.vst3, built from tests/vst3/TestPlugin.cpp).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "core/Document.h"
#include "core/Project.h"
#include "engine/AudioEngine.h"
#include "engine/Render.h"
#include "core/MidiRecord.h"
#include "engine/Program.h"
#include "host/Dylib.h"
#include "host/HostedPlugins.h"
#include "host/KeyForward.h"
#include "host/PluginPrefs.h"
#include "vst3/Probe.h"
#ifdef _WIN32
namespace {
[[maybe_unused]] int setenv(const char* n, const char* v, int) { return _putenv_s(n, v); }
[[maybe_unused]] int unsetenv(const char* n) { return _putenv_s(n, ""); }
}  // namespace
#endif
#include "host/vst3/Vst3HostObjects.h"
#include "host/vst3/Vst3Module.h"
#include "host/vst3/Vst3Plugin.h"
#include "host/vst3/Vst3Scan.h"
#include "packs/modulation/modulation.h"

namespace fs = std::filesystem;
using namespace gl;
namespace sv = Steinberg::Vst;

namespace {

const std::string kBundle = GRIDLINE_TESTPLUG_BUNDLE;
// Class ids of the test plugin (see TestPlugin.cpp).
const std::string kSynth = "vst3:47524944" "4C494E45" "54535931" "00000001";
const std::string kGain = "vst3:47524944" "4C494E45" "54535931" "00000003";

int firstNonZero(const std::vector<float>& v) {
  for (size_t i = 0; i < v.size(); ++i)
    if (std::fabs(v[i]) > 1e-7f) return static_cast<int>(i);
  return -1;
}
float peak(const std::vector<float>& v, size_t from = 0, size_t to = SIZE_MAX) {
  float p = 0;
  for (size_t i = from; i < v.size() && i < to; ++i) p = std::max(p, std::fabs(v[i]));
  return p;
}
int crossings(const std::vector<float>& v, size_t from, size_t to) {
  int c = 0;
  for (size_t i = from + 1; i < to && i < v.size(); ++i) c += (v[i - 1] < 0) != (v[i] < 0);
  return c;
}

ProcessContext ctx48() {
  ProcessContext c;
  c.sampleRate = 48000;
  c.tempo = 120;
  return c;
}

// Renders n frames of an instrument in blocks of `block`.
void runGen(Generator& g, const PluginState& st, std::vector<float>& L, std::vector<float>& R, int n, int block = 256) {
  ChannelAux aux;
  ProcessContext c = ctx48();
  size_t base = L.size();
  L.resize(base + static_cast<size_t>(n), 0.0f);
  R.resize(base + static_cast<size_t>(n), 0.0f);
  for (int pos = 0; pos < n; pos += block) {
    int len = std::min(block, n - pos);
    g.process(st, aux, c, L.data() + base + pos, R.data() + base + pos, len);
  }
}

void testHostObjects() {
  // Event list: kept in sample-offset order, stable for equal offsets.
  vst3::EventList ev;
  int offsets[] = {40, 5, 40, 0, 17};
  for (int i = 0; i < 5; ++i) {
    sv::Event e{};
    e.sampleOffset = offsets[i];
    e.type = sv::Event::kNoteOnEvent;
    e.noteOn.noteId = i;
    ev.addEvent(e);
  }
  bool ordered = ev.getEventCount() == 5;
  int prev = -1, ids[5] = {};
  for (int i = 0; i < ev.getEventCount(); ++i) {
    sv::Event e{};
    ev.getEvent(i, e);
    ordered = ordered && e.sampleOffset >= prev;
    prev = e.sampleOffset;
    ids[i] = e.noteOn.noteId;
  }
  expect(ordered, "event list is ordered by sample offset");
  expect(ids[0] == 3 && ids[1] == 1 && ids[2] == 4 && ids[3] == 0 && ids[4] == 2, "event list keeps insertion order at equal offsets");
  sv::Event bad{};
  expect(ev.getEvent(9, bad) != Steinberg::kResultOk, "event list rejects out-of-range reads");

  // Parameter queues: ordered points, same offset replaces, fixed capacity.
  vst3::ParameterChanges pc(2);
  Steinberg::int32 idx = 0;
  auto* q = pc.addParameterData(7, idx);
  expect(q && idx == 0, "parameter queue added");
  q->addPoint(100, 0.5, idx);
  q->addPoint(10, 0.25, idx);
  q->addPoint(100, 0.75, idx);
  Steinberg::int32 off = 0;
  sv::ParamValue v = 0;
  q->getPoint(0, off, v);
  bool first = off == 10 && v == 0.25;
  q->getPoint(1, off, v);
  expect(first && off == 100 && v == 0.75 && q->getPointCount() == 2, "queue points ordered, same offset replaced");
  expect(pc.addParameterData(7, idx) == q && pc.getParameterCount() == 1, "same parameter reuses its queue");
  pc.addParameterData(8, idx);
  expect(pc.addParameterData(9, idx) == nullptr, "parameter changes respect capacity (no allocation)");
  pc.clear();
  expect(pc.getParameterCount() == 0, "parameter changes clear");

  // Streams.
  vst3::MemoryStream ms;
  int32_t a = 1234, b = 0;
  ms.write(&a, 4, nullptr);
  ms.seek(0, Steinberg::IBStream::kIBSeekSet, nullptr);
  Steinberg::int32 got = 0;
  ms.read(&b, 4, &got);
  expect(b == 1234 && got == 4, "memory stream round trip");
  ms.read(&b, 4, &got);
  expect(got == 0, "memory stream read past end returns 0 bytes");

  // Base64 and state chunks.
  std::string bin;
  for (int i = 0; i < 300; ++i) bin += static_cast<char>(i * 37);
  std::string dec;
  expect(vst3::base64Decode(vst3::base64Encode(bin), dec) && dec == bin, "base64 round trip (binary)");
  expect(vst3::base64Encode("ab") == "YWI=" && vst3::base64Encode("abc") == "YWJj", "base64 known vectors");
  std::string c1, c2;
  expect(host::decodeState(host::encodeState(bin, "ctrl"), c1, c2) && c1 == bin && c2 == "ctrl", "state chunk encode/decode");
  expect(!host::decodeState("garbage", c1, c2), "foreign state data rejected");

  Steinberg::TUID uid;
  expect(vst3::hexToUid("00112233445566778899AABBCCDDEEFF", uid) && vst3::uidToHex(uid) == "00112233445566778899AABBCCDDEEFF",
         "class id hex round trip");

  // UTF-16 conversion.
  sv::String128 s16;
  vst3::toUtf16("Grünes \xF0\x9F\x8E\xB9", s16, 128);
  expect(vst3::toUtf8(s16) == "Grünes \xF0\x9F\x8E\xB9", "UTF-8/UTF-16 round trip incl. surrogates");
}

void testModuleAndScan() {
  std::string err;
  auto m = vst3::Module::load(kBundle, &err);
  expect(m != nullptr, ("test bundle loads " + err).c_str());
  if (!m) return;
  expect(m->classes().size() == 3, "factory lists 3 classes");
  int audio = 0, inst = 0;
  for (const auto& c : m->classes()) {
    audio += c.isAudioModule();
    inst += c.isAudioModule() && c.isInstrument();
  }
  expect(audio == 2 && inst == 1, "audio module classes: 1 instrument, 1 effect");
  expect(m->factoryVendor() == "Gridline Tests", "factory vendor");

  vst3::ScanResult r = vst3::scanBundleInProcess(kBundle);
  expect(r.ok && r.classes.size() == 2, "in-process scan finds 2 classes");
  const vst3::ScannedClass* synth = nullptr;
  const vst3::ScannedClass* gain = nullptr;
  for (const auto& c : r.classes) (c.instrument ? synth : gain) = &c;
  expect(synth && synth->eventInput && synth->outputChannels == 2 && synth->params.size() == 3,
         "synth: events, stereo out, 3 usable params (read-only/hidden skipped)");
  expect(gain && gain->sidechainChannels == 2 && gain->inputChannels == 2 && gain->latency == 32, "effect: sidechain bus, latency 32");
  if (synth) {
    const auto& mode = synth->params[2];
    expect(mode.title == "Mode" && mode.labels.size() == 3 && mode.labels[2] == "Fold", "discrete parameter labels scanned");
  }

  // JSON round trip of the scan result.
  vst3::ScanResult back;
  expect(vst3::fromJson(vst3::toJson(r), back) && back.classes.size() == 2 && back.classes[0].params.size() == r.classes[0].params.size(),
         "scan result JSON round trip");

  // Isolated scan through the CLI executable.
  vst3::ScanResult iso = vst3::scanBundleIsolated(GRIDLINE_CLI_EXE, kBundle, 30);
  expect(iso.ok && iso.classes.size() == 2, ("isolated scan (child process) " + iso.error).c_str());

  // A broken bundle fails in the child and is reported, not fatal.
  fs::path tmp = fs::temp_directory_path() / "gridline-vst3-test";
  fs::remove_all(tmp);
  fs::path broken = tmp / "Broken.vst3";
  fs::create_directories(fs::path(vst3::bundleBinaryPath(broken.string())).parent_path());
  { std::ofstream(vst3::bundleBinaryPath(broken.string())) << "not a binary"; }
  vst3::ScanResult bad = vst3::scanBundleIsolated(GRIDLINE_CLI_EXE, broken.string(), 30);
  expect(!bad.ok && !bad.error.empty(), ("broken bundle blacklisted: " + bad.error).c_str());

  // Cache: save/load, stale detection.
  vst3::ScanCache cache((tmp / "vst3-cache.json").string());
  cache.put(r);
  cache.put(bad);
  expect(cache.save(), "cache saved");
  vst3::ScanCache loaded((tmp / "vst3-cache.json").string());
  expect(loaded.load() && loaded.entries().size() == 2, "cache loaded");
  expect(loaded.stale({kBundle, broken.string()}).empty(), "unchanged bundles are not rescanned");
  expect(loaded.stale({(tmp / "New.vst3").string()}).size() == 1, "new bundles are scanned");
  const vst3::ScanResult* bl = loaded.find(broken.string());
  expect(bl && !bl->ok, "failed bundle stays blacklisted in the cache");
  fs::remove_all(tmp);

  // Bundle discovery.
  auto found = vst3::findBundles({fs::path(kBundle).parent_path().string()});
  expect(found.size() == 1 && found[0] == kBundle, "bundle discovery finds the test bundle");

  host::registerScanResult(r);
}

void testCatalogue() {
  const PluginInfo* s = findPlugin(kSynth);
  const PluginInfo* g = findPlugin(kGain);
  expect(s && s->kind == PluginKind::Generator && s->name == "Gridline Test Synth", "synth registered as instrument type");
  expect(g && g->kind == PluginKind::Effect && g->category == "Gridline Tests", "effect registered, grouped by vendor");
  if (!s || !g) return;
  // Read-only, hidden and bypass parameters are not exposed.
  expect(s->params.size() == 3 && s->params[0].name == "Gain" && s->params[1].kind == ParamKind::Toggle &&
             s->params[2].kind == ParamKind::Choice && s->params[2].choices.size() == 3,
         "synth parameters: Gain, toggle, 3-way choice");
  expect(g->params.size() == 3 && g->params[0].name == "Level" && g->params[2].name == "Linear", "effect parameters: bypass excluded");
  PluginState d = defaultPluginState(kSynth);
  expect(d.params.size() == 3 && std::fabs(d.params[0] - 0.5f) < 1e-6f, "default state uses scanned defaults");
  expect(isHostedType(kSynth) && !isHostedType("gl.synth"), "hosted type prefix");
  bool listed = false;
  for (const PluginInfo* p : dynamicPlugins()) listed |= p->type == kSynth;
  expect(listed, "dynamic plugins listed");
  // Parameters are addressable as ParamIds (automation, MIDI learn, links).
  Document doc(makeEmptySong());
  ObjectId ch = doc.addChannel("vst", kSynth);
  auto desc = describeParam(doc.song(), channelPluginParam(ch, 2));
  expect(desc && desc->kind == ParamKind::Choice, "hosted parameter resolves as ParamId");
  expect(doc.setParam(channelPluginParam(ch, 0), 0.9) && std::fabs(*getParam(doc.song(), channelPluginParam(ch, 0)) - 0.9) < 1e-6,
         "hosted parameter set through ParamId");
}

void testInstrument() {
  auto g = createGenerator(kSynth);
  expect(g != nullptr, ("hosted instrument instantiates " + host::lastError()).c_str());
  if (!g) return;
  host::HostedInstance* hi = host::hostedInstance(g.get());
  expect(hi && vst3::pluginOf(hi->backend()), "hosted instance reachable from the generator");
  PluginState st = defaultPluginState(kSynth);
  g->prepareHost(st, 48000);
  expect(vst3::pluginOf(hi->backend())->active() && vst3::pluginOf(hi->backend())->sampleRate() == 48000, "prepared and active at 48 kHz");
  expect(std::fabs(vst3::pluginOf(hi->backend())->paramNormalized(2) - 0.42) < 1e-9, "connection points + host messages reach the controller");

  host::UiUpdate u;
  hi->pumpUi(u);
  expect(u.readback && u.values.size() == 3 && std::fabs(u.values[0] - 0.5f) < 1e-6f, "initial parameter readback");

  std::vector<float> L, R;
  runGen(*g, st, L, R, 512);
  expect(peak(L) == 0.0f, "silence without notes");

  // Sample-accurate note on at offset 100 of a block, note off at 300.
  L.clear();
  R.clear();
  g->noteOn(1, 69.0, 1.0f, 100);
  g->noteOff(1, 300);
  runGen(*g, st, L, R, 512, 512);
  expect(firstNonZero(L) == 100, "note starts on its sample offset");
  expect(peak(L, 301) == 0.0f && peak(L, 100, 300) > 0.4f, "note stops on its sample offset");

  // Parameter changes: Gain 0.5 → 1.0 doubles the level.
  float before = peak(L, 100, 300);
  st.params[0] = 1.0f;
  L.clear();
  R.clear();
  g->noteOn(2, 69.0, 1.0f, 0);
  runGen(*g, st, L, R, 512);
  expect(std::fabs(peak(L) - 2 * before) < 0.02f, "parameter change reaches the processor");
  // ...and the controller learns the engine's value on the next UI pump.
  st.params[2] = 2.0f;  // Mode: choice index 2 → normalized 1.0
  runGen(*g, st, L, R, 256);
  u = host::UiUpdate{};
  hi->pumpUi(u);
  expect(std::fabs(vst3::pluginOf(hi->backend())->paramNormalized(3) - 1.0) < 1e-9 && std::fabs(vst3::pluginOf(hi->backend())->paramNormalized(0) - 1.0) < 1e-9,
         "controller follows engine-side parameter values");

  // Fractional pitch → note tuning; glide via tuning note expression.
  expect(g->supportsGlide(), "glide supported through tuning note expression");
  L.clear();
  R.clear();
  g->noteOff(2, 0);
  g->noteOn(3, 60.0, 1.0f, 0);
  runGen(*g, st, L, R, 9600);
  g->glide(3, 72.0, 0.01, 0);
  runGen(*g, st, L, R, 9600 * 2);
  int lo = crossings(L, 0, 9600), hi2 = crossings(L, 9600 * 2, 9600 * 3);
  expect(lo > 0 && std::abs(hi2 - 2 * lo) <= 4, "glide up an octave doubles the frequency");

  // Edits made in the plugin's own editor come back as song edits.
  vst3::pluginOf(hi->backend())->setParamNormalized(5, 0.8);  // test hook: the controller performs an edit of Gain
  u = host::UiUpdate{};
  hi->pumpUi(u);
  expect(u.edits.size() == 1 && u.edits[0].index == 0 && std::fabs(u.edits[0].value - 0.8f) < 1e-6f && u.gestureEnd,
         "performEdit becomes a parameter edit + gesture end");
  {  // K-168: an edit made in the plugin's interface stays there while the engine catches up
    vst3::Plugin* pl = vst3::pluginOf(hi->backend());
    expect(std::fabs(pl->paramNormalized(0) - 0.8) < 1e-9, "the plugin's own edit is not reset by the engine's older value (same pump)");
    u = host::UiUpdate{};
    hi->pumpUi(u);  // the song has not sent it yet: the engine still holds 1.0
    expect(std::fabs(pl->paramNormalized(0) - 0.8) < 1e-9, "the plugin's own edit is not reset while the song catches up");
    // A drag: the next step comes in while the engine sends the step before it.
    pl->setParamNormalized(5, 0.6);
    u = host::UiUpdate{};
    hi->pumpUi(u);
    st.params[0] = 0.8f;  // the song sends the previous step
    runGen(*g, st, L, R, 256);
    u = host::UiUpdate{};
    hi->pumpUi(u);
    expect(std::fabs(pl->paramNormalized(0) - 0.6) < 1e-9, "a drag in the plugin's interface is not pulled back to its previous step");
    st.params[0] = 0.6f;  // caught up
    runGen(*g, st, L, R, 256);
    u = host::UiUpdate{};
    hi->pumpUi(u);
    expect(std::fabs(pl->paramNormalized(0) - 0.6) < 1e-9 && u.edits.empty(), "the song's copy of the edit changes nothing in the plugin");
    st.params[0] = 0.3f;  // automation, a link or a Gridline knob: still reaches the interface
    runGen(*g, st, L, R, 256);
    u = host::UiUpdate{};
    hi->pumpUi(u);
    expect(std::fabs(pl->paramNormalized(0) - 0.3) < 1e-6, "engine-side values still reach the plugin's interface after its own edit");
    // An edit the song never sends as such (rounded, refused): the song's value wins after a while.
    pl->setParamNormalized(5, 0.7);
    u = host::UiUpdate{};
    hi->pumpUi(u);
    st.params[0] = 0.65f;
    runGen(*g, st, L, R, 256);
    for (int i = 0; i < 4; ++i) {
      u = host::UiUpdate{};
      hi->pumpUi(u);
    }
    expect(std::fabs(pl->paramNormalized(0) - 0.7) < 1e-9, "the plugin's edit holds while the song may still send it");
    for (int i = 0; i < 70; ++i) {
      u = host::UiUpdate{};
      hi->pumpUi(u);
    }
    expect(std::fabs(pl->paramNormalized(0) - 0.65) < 1e-6, "a song value that never matches the edit reaches the plugin in the end");
    st.params[0] = 1.0f;  // back to the value the state round trip below expects
    runGen(*g, st, L, R, 256);
    u = host::UiUpdate{};
    hi->pumpUi(u);
  }

  // State round trip: component (incl. notes played) + controller state.
  std::string data;
  expect(hi->captureState(data) && data.compare(0, 7, "vst3s1:") == 0, "state captured");
  auto g2 = createGenerator(kSynth);
  host::HostedInstance* h2 = host::hostedInstance(g2.get());
  PluginState st2 = defaultPluginState(kSynth);
  st2.data = data;
  g2->prepareHost(st2, 48000);
  u = host::UiUpdate{};
  h2->pumpUi(u);
  expect(u.readback && std::fabs(u.values[0] - 1.0f) < 1e-6f && std::fabs(u.values[2] - 2.0f) < 1e-6f,
         "restored state reads back into the parameters");
  std::string data2;
  h2->captureState(data2);
  std::string a1, b1, a2, b2;
  host::decodeState(data, a1, b1);
  host::decodeState(data2, a2, b2);
  expect(a1 == a2 && b1 == b2 && !b1.empty(), "component + controller state survive save/restore");
  // Same data again: no reload (prepareHost is cheap on every program build).
  g2->prepareHost(st2, 48000);
  u = host::UiUpdate{};
  h2->pumpUi(u);
  expect(!u.readback, "unchanged state is not reloaded");
}

void testEffect() {
  auto fx = createEffect(kGain);
  expect(fx != nullptr, "hosted effect instantiates");
  if (!fx) return;
  PluginState st = defaultPluginState(kGain);
  fx->prepareHost(st, 48000);
  expect(fx->latencySamples() == 32, "latency reported for compensation");
  const int n = 256;
  std::vector<float> L(n), R(n), scL(n, 0.25f), scR(n, -0.25f);
  for (int i = 0; i < n; ++i) L[static_cast<size_t>(i)] = R[static_cast<size_t>(i)] = std::sin(i * 0.05f) * 0.5f;
  std::vector<float> in = L;
  ProcessContext c = ctx48();
  fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), n);
  bool unity = true;
  for (int i = 0; i < n; ++i) unity = unity && std::fabs(L[static_cast<size_t>(i)] - in[static_cast<size_t>(i)]) < 1e-6f;
  expect(unity, "effect at default level passes audio");
  st.params[0] = 1.0f;
  L = in;
  R = in;
  fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), n);
  expect(std::fabs(L[40] - 2 * in[40]) < 1e-5f, "effect parameter change applied");
  // Sidechain bus: Level 0, Sidechain 1 → output is the sidechain signal.
  st.params[0] = 0.0f;
  st.params[1] = 1.0f;
  SideIo io;
  io.scL = scL.data();
  io.scR = scR.data();
  fx->setSideIo(io);
  L = in;
  R = in;
  fx->processAux(st, ChannelAux{}, c, L.data(), R.data(), n);
  expect(std::fabs(L[10] - 0.25f) < 1e-6f && std::fabs(R[10] + 0.25f) < 1e-6f, "sidechain input reaches the plugin");
  // Sample-rate change re-prepares the instance.
  fx->prepareHost(st, 44100);
  expect(vst3::pluginOf(host::hostedInstance(fx.get())->backend())->sampleRate() == 44100, "sample-rate change re-prepares");
}

void testProjectAndRender() {
  Document d(makeEmptySong());
  d.setParam(songParam(SongParam::Tempo), 120.0, false);
  ObjectId pat = d.song().patterns[0].id;
  ObjectId ch = d.addChannel("vst", kSynth);
  d.addNote(pat, ch, {0, 96, 69, 127});
  d.addClip(pat, 0, 0);
  ObjectId track = d.song().mixer[1].id;
  expect(d.setSlotPlugin(track, 0, kGain), "hosted effect inserted into a mixer slot");
  d.routeChannel(ch, track);
  RenderOptions o;
  o.blockSize = 333;
  AudioBuffer out = renderSong(d.song(), o);
  expect(out.peak() > 0.3f, "hosted instrument + effect render offline");

  // Project round trip keeps the hosted state; a missing plugin's slot is kept.
  Song s = d.song();
  s.channels.back().plugin.data = host::encodeState("abc", "def");
  s.mixer[1].slots[1].plugin = PluginState{"vst3:00000000000000000000000000000000", {0.3f}, "vst3s1:YQ==:", {}, {}, {}, {}, {}};
  Json j = songToJson(s);
  Song back;
  std::string err;
  expect(songFromJson(j, back, &err), ("project with hosted plugins loads " + err).c_str());
  expect(back.channels.back().plugin == s.channels.back().plugin, "hosted instrument state survives the project round trip");
  expect(back.mixer[1].slots[1].plugin.type == "vst3:00000000000000000000000000000000" && back.mixer[1].slots[1].plugin.data == "vst3s1:YQ==:",
         "missing hosted plugin keeps its state");
  expect(createEffect("vst3:00000000000000000000000000000000") == nullptr && !host::lastError().empty(),
         "missing plugin: no instance, error reported");
}

// "Link to controller" on a hosted plugin's parameter: an X-Y pad's X output drives the test effect's
// Level (0.5 = unity, 1 = double), so the linked render is twice as loud; undo removes the link and
// redo brings it back.
void testControllerLink() {
  namespace mod = gl::packs::modulation;
  Document d(makeEmptySong());
  d.setParam(songParam(SongParam::Tempo), 120.0, false);
  ObjectId pat = d.song().patterns[0].id;
  ObjectId ch = d.addChannel("vst", kSynth);
  d.addNote(pat, ch, {0, 96, 69, 127});
  d.addClip(pat, 0, 0);
  ObjectId track = d.song().mixer[1].id;
  d.routeChannel(ch, track);
  expect(d.setSlotPlugin(track, 0, "gl.xyctl") && d.setSlotPlugin(track, 1, kGain), "X-Y pad and hosted effect in one track");
  d.setParam(slotParam(track, 0, mod::XyX), 1.0, false);
  d.setParam(slotParam(track, 0, mod::XySmooth), 0.0, false);
  const ParamId level = slotParam(track, 1, 0);
  expect(describeParam(d.song(), level).has_value(), "the hosted Level parameter is described");
  RenderOptions o;
  o.blockSize = 256;
  const float plain = renderSong(d.song(), o).peak();
  expect(plain > 0.05f, "the hosted chain plays");

  ModLink l;
  l.sourceOwner = track, l.sourceSlot = 0, l.sourceOutput = 0, l.owner = level.owner, l.index = level.index;
  expect(d.setModLink(l), "a hosted parameter accepts a controller link");
  expect(isModulated(d.song(), level), "the hosted parameter shows as linked");
  const float linked = renderSong(d.song(), o).peak();
  std::printf("# peak plain %.5f linked %.5f\n", static_cast<double>(plain), static_cast<double>(linked));
  expect(std::fabs(linked - 2 * plain) < 0.02f * plain, "the link moves the hosted parameter (Level 1 = twice as loud)");
  ProgramBuilder b;
  AudioEngine eng{48000.0};
  eng.setProgram(b.build(d.song()));
  std::vector<float> L(512), R(512);
  for (int k = 0; k < 4; ++k) eng.process(L.data(), R.data(), 512);
  double v = 0;
  expect(b.modulatedValue(level, v) && std::fabs(v - 1.0) < 1e-3, "the engine reports the hosted parameter at the pad's X");

  expect(d.undo() && !isModulated(d.song(), level) && d.song().modLinks.empty(), "undo removes the controller link");
  expect(std::fabs(renderSong(d.song(), o).peak() - plain) < 1e-4f, "after undo the hosted parameter is back at its own value");
  expect(d.redo() && isModulated(d.song(), level), "redo brings the link back");
  expect(std::fabs(renderSong(d.song(), o).peak() - linked) < 1e-4f, "after redo the link drives the parameter again");
}

// GitHub #87: slide notes glide a hosted instrument's note velocity. A plugin that lists the volume
// note expression gets the glide per note; one that does not has its output scaled instead. Both
// fade a held A4 out to silence over the slide, and fade a 0% note in to full level.
double rmsIn(const AudioBuffer& b, double t0, double t1, double sr) {
  const size_t a = static_cast<size_t>(t0 * sr), e = std::min(b.frames, static_cast<size_t>(t1 * sr));
  double sum = 0;
  for (size_t i = a; i < e; ++i) sum += 0.5 * (b.at(0, i) * b.at(0, i) + b.at(1, i) * b.at(1, i));
  return e > a ? std::sqrt(sum / static_cast<double>(e - a)) : 0.0;
}
void testSlideVelocity() {
  for (int perNote = 1; perNote >= 0; --perNote) {
    setenv("GRIDLINE_TEST_NOTE_VOLUME", perNote ? "1" : "0", 1);
    const std::string how = perNote ? "per-note volume: " : "output scaled: ";
    auto song = [&](int baseVel, int slideVel) {
      Document d(makeEmptySong());
      d.setParam(songParam(SongParam::Tempo), 120.0, false);
      const ObjectId pat = d.song().patterns[0].id;
      const ObjectId ch = d.addChannel("vst", kSynth);
      Note base(0, 384, 69, baseVel), slide(96, 96, 69, slideVel);
      slide.slide = true;
      d.setNotes(pat, ch, {base, slide}, "notes");
      d.addClip(pat, 0, 0);
      return d.song();
    };
    RenderOptions o;
    o.blockSize = 256;
    o.tail = 0;
    const double sr = o.sampleRate;
    const AudioBuffer plain = renderSong(song(127, 127), o);
    const AudioBuffer out = renderSong(song(127, 0), o);
    const double full = rmsIn(plain, 0.2, 0.45, sr), before = rmsIn(out, 0.2, 0.45, sr), mid = rmsIn(out, 0.7, 0.8, sr), after = rmsIn(out, 1.1, 1.4, sr);
    std::printf("# %s fade out: plain %.4f, before %.4f, mid %.4f, after %.6f\n", how.c_str(), full, before, mid, after);
    expect(full > 0.05 && std::fabs(before - full) < 1e-6, (how + "before the slide the note plays as it is").c_str());
    expect(mid > 0.3 * full && mid < 0.7 * full, (how + "halfway through the slide it is about half as loud").c_str());
    expect(after < 1e-4 * full, (how + "a slide to 0% fades the hosted note out to silence").c_str());
    const AudioBuffer in = renderSong(song(0, 127), o);
    const double inBefore = rmsIn(in, 0.05, 0.45, sr), inAfter = rmsIn(in, 1.1, 1.4, sr);
    std::printf("# %s fade in: before %.6f, after %.4f (plain %.4f)\n", how.c_str(), inBefore, inAfter, rmsIn(plain, 1.1, 1.4, sr));
    expect(inBefore < 1e-4 * full, (how + "a 0% note is silent before its slide").c_str());
    expect(std::fabs(inAfter - rmsIn(plain, 1.1, 1.4, sr)) < 0.02 * full, (how + "a slide to 100% fades it in to full level").c_str());
  }
  unsetenv("GRIDLINE_TEST_NOTE_VOLUME");
}

// GitHub #90: a preset changed inside the plugin's own interface (the plugin asks the host to reload
// the component and reread its values), a state loaded through the host and a program change leave
// the instrument playing the typing keyboard's notes typed while the interface has the keyboard (the
// keys it gets are copied to Gridline: host/KeyForward.h KeyCopies, as the Windows hook and the X11
// watcher use it).
void testPresetKeepsTypedNotes() {
  auto g = createGenerator(kSynth);
  expect(g != nullptr, "GitHub #90: the instrument instantiates");
  if (!g) return;
  host::HostedInstance* hi = host::hostedInstance(g.get());
  vst3::Plugin* pl = hi ? vst3::pluginOf(hi->backend()) : nullptr;
  expect(pl != nullptr, "GitHub #90: the VST3 plugin is reachable");
  if (!pl) return;
  PluginState st = defaultPluginState(kSynth);
  g->prepareHost(st, 48000);
  host::UiUpdate u;
  hi->pumpUi(u);

  TypingKeyboard typing;
  host::KeyCopies copies;
  int noteId = 100;
  // One key typed while the interface's own (non-text) view has the keyboard: the copy reaches the
  // typing keyboard, whose note goes to the instrument. The peak while held and after the release.
  auto typeKey = [&](int usage) {
    std::vector<float> L, R;
    if (copies.copy(usage, 0, true, false, true))
      for (int note : typing.press(usage)) g->noteOn(++noteId, note, 1.0f, 0);
    runGen(*g, st, L, R, 2048);
    const float held = peak(L);
    if (copies.copy(usage, 0, false, false, true) && !typing.release(usage).empty()) g->noteOff(noteId, 0);
    L.clear();
    R.clear();
    runGen(*g, st, L, R, 2048);
    return std::make_pair(held, peak(L, 1024));
  };

  const auto before = typeKey(29);  // Z
  expect(before.first > 0.1f && before.second == 0.0f, "GitHub #90: a typed key plays the instrument and its release ends the note");

  // A preset picked in the plugin's interface: restartComponent(kReloadComponent | kParamValuesChanged).
  pl->setParamNormalized(4, 0.9);
  u = host::UiUpdate{};
  hi->pumpUi(u);
  expect(pl->active() && pl->hasEventInput(), "GitHub #90: the reload after a preset leaves the plugin active with its note input");
  expect(u.captureState, "GitHub #90: the preset's state is taken into the song");
  std::string data;
  expect(hi->captureState(data) && !data.empty(), "GitHub #90: the state after the preset is read");
  const auto afterPreset = typeKey(6);  // C
  expect(afterPreset.first > 0.1f && afterPreset.second == 0.0f, "GitHub #90: typed keys still play after a preset picked in the plugin's interface");

  // A preset (state) loaded through the host: the song's state changes and the plugin takes it.
  std::string other;
  {
    auto g2 = createGenerator(kSynth);
    host::HostedInstance* h2 = g2 ? host::hostedInstance(g2.get()) : nullptr;
    if (g2) g2->prepareHost(defaultPluginState(kSynth), 48000);
    if (h2) h2->captureState(other);
  }
  expect(!other.empty() && other != data, "GitHub #90: a second, different state to load");
  st.data = other;
  g->prepareHost(st, 48000);
  expect(pl->active(), "GitHub #90: the plugin stays active after a state load");
  const auto afterLoad = typeKey(25);  // V
  expect(afterLoad.first > 0.1f && afterLoad.second == 0.0f, "GitHub #90: typed keys still play after a state loaded through the host");

  // A program from Gridline's list, then the plugin asks for a reload again.
  if (hi->programCount() > 2) {
    expect(hi->selectProgram(2), "GitHub #90: a program is selected");
    u = host::UiUpdate{};
    hi->pumpUi(u);
  }
  pl->setParamNormalized(4, 0.4);
  u = host::UiUpdate{};
  hi->pumpUi(u);
  const auto afterProgram = typeKey(5);  // B
  expect(afterProgram.first > 0.1f && afterProgram.second == 0.0f, "GitHub #90: typed keys still play after a program change and a second reload");

  // Typed into one of the interface's text fields: the key stays there and nothing plays.
  expect(!copies.copy(29, 0, true, true, true), "GitHub #90: a key typed into the interface's text field is not copied");
  std::vector<float> L, R;
  runGen(*g, st, L, R, 1024);
  expect(peak(L, 512) == 0.0f, "GitHub #90: a key kept by a text field plays nothing");
}

}  // namespace

// GitHub #92: an export lines the tracks up as playback does with plugins whose latency follows their
// state (a lookahead or oversampling setting) or their offline mode. The test effect's state can hold
// two latencies (realtime, offline: added to its fixed 32) that it really delays its output by, and
// it announces a change with restartComponent. Before the fix an export's fresh instance was
// measured before it took its state (and before it went offline), so the file came out late.
std::string latentGainState(int32_t extra, int32_t extraOffline) {
  std::string c;
  auto put = [&c](const void* p, size_t n) { c.append(static_cast<const char*>(p), n); };
  const double g = 0.5, sc = 0.0;  // unity level, no sidechain
  put(&g, sizeof g);
  put(&sc, sizeof sc);
  put(&extra, sizeof extra);
  put(&extraOffline, sizeof extraOffline);
  return host::encodeState(c, "");
}

void testExportCompensatesStateLatency() {
  auto song = [](const std::string& data) {
    Document d(makeEmptySong());
    d.setParam(songParam(SongParam::Tempo), 120.0, false);
    ObjectId pat = d.song().patterns[0].id;
    ObjectId ch = d.addChannel("vst", kSynth);
    d.addNote(pat, ch, {0, 96, 69, 127});
    d.addNote(pat, ch, {192, 96, 72, 100});
    d.addClip(pat, 0, 0);
    ObjectId track = d.song().mixer[1].id;
    d.setSlotPlugin(track, 0, kGain);
    d.routeChannel(ch, track);
    Song s = d.song();
    s.mixer[1].slots[0].plugin.data = data;
    return s;
  };
  // Where the first sound starts in a render (the onset), and the largest difference to `ref`.
  auto onset = [](const AudioBuffer& b) {
    for (size_t i = 0; i < b.frames; ++i)
      if (std::fabs(b.plane(0)[i]) > 1e-4f) return static_cast<long>(i);
    return -1L;
  };
  auto diff = [](const AudioBuffer& a, const AudioBuffer& b) {
    if (a.frames != b.frames) return 1e9f;
    float m = 0;
    for (size_t i = 0; i < a.frames; ++i) m = std::max(m, std::fabs(a.plane(0)[i] - b.plane(0)[i]));
    return m;
  };
  for (const TailMode tail : {TailMode::Cut, TailMode::Leave}) {
    RenderJob job;
    job.sampleRate = 48000;
    job.tail = tail;
    const char* tn = tail == TailMode::Cut ? " (cut)" : " (tail)";
    const RenderResult ref = renderAudio(song(latentGainState(0, 0)), job);
    const Song stSong = song(latentGainState(300, 300));  // (the same in both modes)
    const ObjectId tid = stSong.mixer[1].id;
    const RenderResult st = renderAudio(stSong, job);
    const RenderResult off = renderAudio(song(latentGainState(0, 500)), job);
    const long r0 = onset(ref.audio);
    expect(ref.error.empty() && r0 >= 0 && ref.audio.peak() > 0.1f, (std::string("GitHub #92: the reference export sounds") + tn).c_str());
    expect(onset(st.audio) == r0, (std::string("GitHub #92: a latency the plugin's state brings is compensated in the export") + tn).c_str());
    expect(diff(ref.audio, st.audio) < 1e-5f, (std::string("GitHub #92: the export equals the latency-free one, sample for sample") + tn).c_str());
    expect(onset(off.audio) == r0, (std::string("GitHub #92: a latency the plugin's offline mode brings is compensated") + tn).c_str());
    expect(diff(ref.audio, off.audio) < 1e-5f, (std::string("GitHub #92: the offline-mode export equals the latency-free one") + tn).c_str());
    expect(st.trackLatency.count(tid) == 1 && st.trackLatency.at(tid) == 332,
           (std::string("GitHub #92: the track reports the plugin's latency after its state (332)") + tn).c_str());
  }
  // With compensation off the export is as late as the plugin (what playback without it does too).
  RenderJob raw;
  raw.sampleRate = 48000;
  raw.pdc = false;
  const RenderResult a = renderAudio(song(latentGainState(0, 0)), raw);
  const RenderResult b = renderAudio(song(latentGainState(300, 300)), raw);
  expect(onset(b.audio) == onset(a.audio) + 300, "GitHub #92: compensation off: the export is 300 samples later");
  // The live (realtime) instance keeps its realtime latency and still takes the state's restart.
  auto fx = createEffect(kGain);
  expect(fx != nullptr, "GitHub #92: the effect instantiates");
  if (!fx) return;
  PluginState ps = defaultPluginState(kGain);
  ps.data = latentGainState(300, 500);
  fx->prepareHost(ps, 48000);
  host::HostedInstance* hi = host::hostedInstance(fx.get());
  host::UiUpdate u;
  if (hi) hi->pumpUi(u);
  expect(fx->latencySamples() == 332, "GitHub #92: a playback instance reports its realtime latency once its restart is made");
}

// ---- GitHub #92 (follow-up, 2026-11-30): a latency switched while playing (a linear phase mode),
// plugins that tell such a change late or never, and what a plugin recording to disk needs.

GridlineVst3Probe* probe() {
  const std::string bin = vst3::bundleBinaryPath(kBundle);
  void* h = host::dl::loaded(bin);
  if (!h) h = host::dl::open(bin, nullptr, true);
  void* f = h ? host::dl::sym(h, "gridline_vst3_probe") : nullptr;
  return f ? host::toFunction<GridlineVst3Probe* (*)()>(f)() : nullptr;
}

// The gain's state with its optional values (see TestPlugin.cpp): flags 1 = infinite tail, 2 = latency
// changes never announced, 4 = Linear on.
std::string gainStateFlags(int32_t flags) {
  std::string c;
  auto put = [&c](const void* p, size_t n) { c.append(static_cast<const char*>(p), n); };
  const double g = 0.5, sc = 0.0;
  const int32_t zero = 0;
  put(&g, sizeof g);
  put(&sc, sizeof sc);
  put(&zero, sizeof zero);
  put(&zero, sizeof zero);
  put(&flags, sizeof flags);
  return host::encodeState(c, "");
}

int gainParam(const char* name) {
  const PluginInfo* pi = findPlugin(kGain);
  if (!pi) return -1;
  for (size_t k = 0; k < pi->params.size(); ++k)
    if (pi->params[k].name == name) return static_cast<int>(k);
  return -1;
}

long onsetOf(const std::vector<float>& v, float level = 1e-4f) {
  for (size_t i = 0; i < v.size(); ++i)
    if (std::fabs(v[i]) > level) return static_cast<long>(i);
  return -1;
}

// Where the hosted gain sits, the three ways a track gets an effect's signal (GitHub #92):
//   Insert: synth A -> track 1 (gain in slot 0) -> master; synth B -> track 2 -> master;
//   Send:   synth A -> track 1 -> master, and track 1 sends to track 3 (the gain) -> master;
//   Bus:    synths A and B -> track 1 and 2, both routed into track 3 (the gain), which goes to master,
//           and synth C -> track 4 -> master (the path compensated against the bus).
enum class Place { Insert, Send, Bus };
const char* placeName(Place p) { return p == Place::Insert ? "insert" : p == Place::Send ? "send" : "bus"; }

struct LatencyRig {
  Document d{makeEmptySong()};
  ObjectId pat = kNoId, fxTrack = kNoId;
  ProgramBuilder b;
  std::shared_ptr<const Program> prog;
  std::unique_ptr<AudioEngine> e;
  explicit LatencyRig(Place place) {
    d.setParam(songParam(SongParam::Tempo), 120.0, false);
    pat = d.song().patterns[0].id;
    const ObjectId t1 = d.song().mixer[1].id, t2 = d.song().mixer[2].id, t3 = d.song().mixer[3].id, t4 = d.song().mixer[4].id;
    auto synth = [&](ObjectId track) {
      ObjectId ch = d.addChannel("vst", kSynth);
      d.addNote(pat, ch, {0, 96 * 16, 69, 127});
      d.routeChannel(ch, track);
    };
    synth(t1);
    synth(t2);
    if (place == Place::Insert) {
      fxTrack = t1;
    } else if (place == Place::Send) {
      fxTrack = t3;
      d.setSend(t1, t3, 1.0f);
    } else {
      fxTrack = t3;
      synth(t4);
      d.setSend(t1, t3, 1.0f);
      d.setSend(t2, t3, 1.0f);
    }
    d.addClip(pat, 0, 0);
    d.setSlotPlugin(fxTrack, 0, kGain);
    // (a state with the optional values: its 32 samples are a real delay, as a plugin's latency is)
    d.editMixerTrack(fxTrack, "state", [&](MixerTrack& m) { m.slots[0].plugin.data = gainStateFlags(0); });
    b.setSampleRate(48000);
    b.setPdc(true);
    rebuild();
  }
  void rebuild() {
    prog = b.build(d.song());
    if (!e) {
      e = std::make_unique<AudioEngine>(48000);
      e->setRestInstruments(false);
      e->setLooping(false);
      e->setMode(PlayMode::Pattern);
      e->setPattern(pat);
    }
    e->setProgram(prog);
  }
  host::HostedInstance* gain() const {
    auto rt = b.effectRuntime(fxTrack, 0);
    return rt && rt->fx ? host::hostedInstance(rt->fx.get()) : nullptr;
  }
  // One interface frame for the hosted plugins (pumpHostedPlugins).
  void frame() {
    if (host::HostedInstance* hi = gain()) {
      host::UiUpdate u;
      hi->pumpUi(u);
      for (const auto& ed : u.edits) d.setParam(slotParam(fxTrack, 0, ed.index), ed.value, true);
    }
  }
  void run(std::vector<float>& L, int frames) {
    std::vector<float> R(static_cast<size_t>(frames));
    L.assign(static_cast<size_t>(frames), 0.f);
    for (int at = 0; at < frames; at += 256) e->process(L.data() + at, R.data() + at, std::min(256, frames - at));
  }
  // Plays the pattern from its start for `frames` after the lines held their history out (stopped).
  std::vector<float> measure(int frames) {
    std::vector<float> L;
    e->stop();
    run(L, 60000);  // (longer than any line: what it held comes out while stopped, unheard here)
    e->setPosition(0);
    e->play();
    run(L, frames);
    return L;
  }
};

void testLiveLatencySwitch() {
  const int linear = gainParam("Linear");
  expect(linear >= 0, "GitHub #92: the test gain has its Linear switch");
  GridlineVst3Probe* pr = probe();
  expect(pr != nullptr, "GitHub #92: the test plugin's probe");
  if (linear < 0 || !pr) return;
  for (const Place place : {Place::Insert, Place::Send, Place::Bus})
    for (const bool fromAudio : {false, true}) {
      const std::string tag = std::string(" (") + placeName(place) + (fromAudio ? ", switched on the audio thread)" : ", switched in its interface)");
      LatencyRig rig(place);
      host::HostedInstance* hi = rig.gain();
      expect(hi != nullptr && rig.prog->outputLatency == 32, ("GitHub #92: the gain plays, 32 samples compensated" + tag).c_str());
      if (!hi) continue;
      const std::vector<float> before = rig.measure(96000);
      const long ref = onsetOf(before);
      const float refPeak = peak(before);
      // Playing: Linear goes on.
      std::vector<float> L;
      rig.e->play();
      rig.run(L, 12000);
      const int restarts = pr->latencyRestarts[fromAudio ? 0 : 1];
      if (fromAudio) {  // automation, a link or a knob in Gridline: the engine sends it, the plugin switches in process()
        rig.d.setParam(slotParam(rig.fxTrack, 0, linear), 1.0, false);
        rig.rebuild();
        rig.run(L, 512);
      } else {  // its own interface: the edit, the switch and the announcement on the interface thread
        hi->backend()->setParamNormalized(14, 1.0);
      }
      expect(pr->latencyRestarts[fromAudio ? 0 : 1] == restarts + 1, ("GitHub #92: the plugin announced its new latency" + tag).c_str());
      rig.frame();  // the next interface frame makes the restart
      expect(rig.b.latencyChanged(), ("GitHub #92: the playing program sees the new latency at the next frame" + tag).c_str());
      rig.rebuild();
      expect(rig.prog->outputLatency == 48032, ("GitHub #92: the rebuilt program compensates the whole second (48032 samples)" + tag).c_str());
      expect(!rig.b.latencyChanged(), ("GitHub #92: and stays built (no rebuild every frame)" + tag).c_str());
      rig.frame();
      rig.frame();
      expect(!rig.b.latencyChanged() && hi->backend()->latency() == 48032, ("GitHub #92: no further restarts" + tag).c_str());
      const std::vector<float> after = rig.measure(96000);
      const long on = onsetOf(after);
      std::printf("GitHub #92 %s: onset %ld -> %ld, peak %.3f -> %.3f\n", tag.c_str(), ref, on, static_cast<double>(refPeak),
                  static_cast<double>(peak(after)));
      expect(ref >= 0 && on == ref + 48000, ("GitHub #92: everything arrives one second later, together" + tag).c_str());
      // Lined up: the paths add up at full level from the first sample (a late path would leave the
      // first second at the level of one path only).
      expect(std::fabs(peak(after, static_cast<size_t>(on), static_cast<size_t>(on) + 4800) - peak(before, static_cast<size_t>(ref), static_cast<size_t>(ref) + 4800)) < 1e-3f,
             ("GitHub #92: the paths are lined up as before the switch" + tag).c_str());
      expect(std::fabs(peak(after) - refPeak) < 1e-3f, ("GitHub #92: the same level as before the switch" + tag).c_str());
      // And off again.
      if (fromAudio) {
        rig.d.setParam(slotParam(rig.fxTrack, 0, linear), 0.0, false);
        rig.rebuild();
        rig.run(L, 512);
      } else {
        hi->backend()->setParamNormalized(14, 0.0);
      }
      rig.frame();
      expect(rig.b.latencyChanged(), ("GitHub #92: Linear off is seen too" + tag).c_str());
      rig.rebuild();
      expect(rig.prog->outputLatency == 32 && onsetOf(rig.measure(96000)) == ref, ("GitHub #92: back to 32 samples, the same onset" + tag).c_str());
      // An export straight after the switch (its interface: the state the app captures first).
      if (place == Place::Insert && !fromAudio) {
        hi->backend()->setParamNormalized(14, 1.0);
        rig.frame();
        std::string data;
        expect(hi->captureState(data), "GitHub #92: the state after the switch is captured");
        Song s = rig.d.song();
        s.mixer[1].slots[0].plugin.data = data;
        Song r = rig.d.song();
        r.mixer[1].slots[0].plugin.data = gainStateFlags(0);
        RenderJob job;
        job.sampleRate = 48000;
        const RenderResult got = renderAudio(s, job), want = renderAudio(r, job);
        float worst = got.audio.frames == want.audio.frames ? 0.f : 1e9f;
        for (size_t i = 0; i < got.audio.frames && i < want.audio.frames; ++i)
          worst = std::max(worst, std::fabs(got.audio.plane(0)[i] - want.audio.plane(0)[i]));
        std::printf("GitHub #92: export after the switch: %zu frames, worst difference %g, track latency %d\n", got.audio.frames,
                    static_cast<double>(worst), got.trackLatency.count(s.mixer[1].id) ? got.trackLatency.at(s.mixer[1].id) : -1);
        expect(got.error.empty() && worst < 1e-5f, "GitHub #92: an export straight after the switch equals the latency-free one");
      }
    }
}

// A plugin that changes its latency and tells nobody (or tells later, from its own thread): a state
// that brings it (a preset, an undo, an export's fresh instance) and a switch made in its interface.
void testUnannouncedLatency() {
  const int linear = gainParam("Linear");
  if (linear < 0) return;
  // An export of a state whose latency is never announced: compensated all the same.
  {
    LatencyRig rig(Place::Insert);
    Song quiet = rig.d.song(), ref = rig.d.song();
    quiet.mixer[1].slots[0].plugin.data = gainStateFlags(2 | 4);  // Linear on, never announced
    quiet.mixer[1].slots[0].plugin.params[static_cast<size_t>(linear)] = 1.0f;
    ref.mixer[1].slots[0].plugin.data = gainStateFlags(0);
    RenderJob job;
    job.sampleRate = 48000;
    const RenderResult got = renderAudio(quiet, job), want = renderAudio(ref, job);
    float worst = got.audio.frames == want.audio.frames ? 0.f : 1e9f;
    for (size_t i = 0; i < got.audio.frames && i < want.audio.frames; ++i)
      worst = std::max(worst, std::fabs(got.audio.plane(0)[i] - want.audio.plane(0)[i]));
    const auto tl = got.trackLatency.find(quiet.mixer[1].id);
    std::printf("GitHub #92: unannounced state latency export: worst %g, track latency %d\n", static_cast<double>(worst),
                tl == got.trackLatency.end() ? -1 : tl->second);
    expect(got.error.empty() && worst < 1e-5f && tl != got.trackLatency.end() && tl->second == 48032,
           "GitHub #92: an export of a state whose latency is never announced is compensated (48032 samples)");
  }
  auto setSlot = [](LatencyRig& rig, const PluginState& st) {
    rig.d.editMixerTrack(rig.fxTrack, "state", [&](MixerTrack& m) { m.slots[0].plugin = st; });
  };
  // Playback: the same state loaded into the playing instance (a preset, an undo).
  {
    LatencyRig rig(Place::Insert);
    PluginState st = rig.d.song().mixer[1].slots[0].plugin;
    st.data = gainStateFlags(2 | 4);
    st.params[static_cast<size_t>(linear)] = 1.0f;
    setSlot(rig, st);
    rig.rebuild();
    expect(rig.prog->outputLatency == 48032, "GitHub #92: a state loaded while playing brings its latency at once, announced or not");
  }
  // Its interface switches (no announcement): found by the next looks at its latency.
  {
    LatencyRig rig(Place::Insert);
    PluginState st = rig.d.song().mixer[1].slots[0].plugin;
    st.data = gainStateFlags(2);  // quiet, Linear off
    setSlot(rig, st);
    rig.rebuild();
    host::HostedInstance* hi = rig.gain();
    if (!hi) return;
    hi->backend()->setParamNormalized(14, 1.0);
    int frames = 0;
    while (!rig.b.latencyChanged() && frames < 60) rig.frame(), ++frames;
    rig.rebuild();
    std::printf("GitHub #92: an unannounced switch was found after %d frames\n", frames);
    expect(frames <= 20 && rig.prog->outputLatency == 48032, "GitHub #92: an unannounced switch in its interface is found within a third of a second");
  }
  // A hosted instrument (on a channel) whose state brings a latency it never announces.
  {
    LatencyRig rig(Place::Insert);
    const ObjectId ch = rig.d.song().channels[1].id;
    PluginState st = rig.d.song().channels[1].plugin;
    std::string comp, ctrl;
    host::decodeState(st.data, comp, ctrl);
    if (comp.empty()) {
      host::HostedInstance* syn = host::hostedInstance(rig.b.channelRuntime(ch)->gen.get());
      std::string data;
      if (syn && syn->captureState(data)) host::decodeState(data, comp, ctrl);
    }
    const double la = 6000;
    comp.resize(std::min<size_t>(comp.size(), 2 * sizeof(double) + sizeof(int32_t) + sizeof(double)));
    comp.append(reinterpret_cast<const char*>(&la), sizeof la);
    st.data = host::encodeState(comp, ctrl);
    rig.d.editChannel(ch, "state", [&](Channel& c) { c.plugin = st; });
    rig.rebuild();
    std::printf("GitHub #92: instrument latency: output latency %d\n", rig.prog->outputLatency);
    // (track 1's path: the gain's 32; track 2's: the instrument's 6000, the larger)
    expect(rig.prog->outputLatency == 6000, "GitHub #92: an instrument's unannounced latency from its state is compensated (on a channel)");
  }
}

// GitHub #92 (MRecorder): what a plugin that records to disk needs from its host.
void testRecorderNeeds() {
  GridlineVst3Probe* pr = probe();
  if (!pr) return;
  Document d(makeEmptySong());
  const ObjectId track = d.song().mixer[1].id;
  d.setSlotPlugin(track, 0, kGain);
  auto runStopped = [&](const std::string& data, bool keepRunning, int seconds) {
    Song s = d.song();
    s.mixer[1].slots[0].plugin.data = data;
    host::HostOptions o = host::hostOptions(kGain);
    o.keepRunning = keepRunning;
    host::setHostOptions(kGain, o);
    ProgramBuilder b;
    b.setSampleRate(48000);
    AudioEngine e(48000);
    e.setRestInstruments(true);  // the default (Rest silent instruments)
    e.setProgram(b.build(s));
    std::vector<float> L(256), R(256);
    const int32_t from = pr->gainBlocks;
    int lastCall = -1;
    for (int at = 0; at < seconds * 48000; at += 256) {
      const int32_t was = pr->gainBlocks;
      e.process(L.data(), R.data(), 256);
      if (pr->gainBlocks != was) lastCall = at;
    }
    host::setHostOptions(kGain, host::HostOptions{});
    return std::make_pair(pr->gainBlocks - from, lastCall);
  };
  const auto rests = runStopped(gainStateFlags(0), false, 10);
  std::printf("GitHub #92: stopped, silence in: %d blocks, last call at %.2f s\n", rests.first, rests.second / 48000.0);
  expect(rests.second < 6 * 48000, "GitHub #92: (an ordinary effect fed silence with the transport stopped rests, GitHub #66)");
  const auto kept = runStopped(gainStateFlags(0), true, 10);
  expect(kept.second >= 10 * 48000 - 512, "GitHub #92: Keep processing in silence: called every block, the transport stopped, silence in");
  const auto tail = runStopped(gainStateFlags(1), false, 10);
  expect(tail.second >= 10 * 48000 - 512, "GitHub #92: an effect asking for an infinite tail is called every block (VST3 kInfiniteTail)");

  // The transport as the plugin sees it: stopped, playing, recording; the rate; realtime or offline.
  Song s = d.song();
  ProgramBuilder b;
  b.setSampleRate(48000);
  AudioEngine e(48000);
  e.setRestInstruments(false);
  e.setProgram(b.build(s));
  e.setLooping(false);
  e.setMode(PlayMode::Pattern);
  e.setPattern(s.patterns[0].id);
  std::vector<float> L(256), R(256);
  e.process(L.data(), R.data(), 256);
  const sv::ProcessContext stopped = pr->gainContext;
  expect(pr->gainMode == sv::kRealtime && pr->setupRate == 48000 && pr->setupMode == sv::kRealtime, "GitHub #92: realtime processing at the project's rate");
  expect(!(stopped.state & sv::ProcessContext::kPlaying) && stopped.sampleRate == 48000, "GitHub #92: stopped: not playing, the rate in the context");
  e.process(L.data(), R.data(), 256);
  expect(pr->gainContext.projectTimeSamples == stopped.projectTimeSamples, "GitHub #92: stopped: the position stands");
  e.play();
  e.process(L.data(), R.data(), 256);
  const sv::ProcessContext p1 = pr->gainContext;
  e.process(L.data(), R.data(), 256);
  const sv::ProcessContext p2 = pr->gainContext;
  expect((p2.state & sv::ProcessContext::kPlaying) && !(p2.state & sv::ProcessContext::kRecording), "GitHub #92: playing: kPlaying, not recording");
  std::printf("GitHub #92: playing: project time %lld -> %lld, continuous %lld -> %lld\n", static_cast<long long>(p1.projectTimeSamples),
              static_cast<long long>(p2.projectTimeSamples), static_cast<long long>(p1.continousTimeSamples), static_cast<long long>(p2.continousTimeSamples));
  expect(std::llabs(p2.projectTimeSamples - p1.projectTimeSamples - 256) <= 1 && p2.continousTimeSamples - p1.continousTimeSamples == 256,
         "GitHub #92: playing: the position moves by the block, sample for sample");
  e.setRecording(true);
  e.process(L.data(), R.data(), 256);
  expect((pr->gainContext.state & sv::ProcessContext::kRecording) != 0, "GitHub #92: recording: kRecording");
  e.setRecording(false);
  e.stop();
  // An export: the offline mode (Notify about rendering mode, on by default).
  RenderJob job;
  job.sampleRate = 44100;
  Document d2(d.song());
  const ObjectId ch = d2.addChannel("vst", kSynth);
  d2.addNote(d2.song().patterns[0].id, ch, {0, 96, 69, 127});
  d2.addClip(d2.song().patterns[0].id, 0, 0);
  d2.routeChannel(ch, d2.song().mixer[1].id);
  const RenderResult r = renderAudio(d2.song(), job);
  expect(r.error.empty() && pr->gainMode == sv::kOffline && pr->setupMode == sv::kOffline && pr->setupRate == 44100,
         "GitHub #92: an export runs it offline, at the export's rate");
}

int main() {
  gl::test::hermeticTestEnv("vst3");
  testHostObjects();
  testModuleAndScan();
  testCatalogue();
  testInstrument();
  testEffect();
  testProjectAndRender();
  testControllerLink();
  testSlideVelocity();
  testPresetKeepsTypedNotes();
  testExportCompensatesStateLatency();
  testLiveLatencySwitch();
  testUnannouncedLatency();
  testRecorderNeeds();
  return finish();
}
