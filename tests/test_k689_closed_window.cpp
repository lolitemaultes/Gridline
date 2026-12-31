// Gridline — K-689: a sound that finishes loading after the host gave Gridline its state plays, with Gridline's window
// closed and no parameter asked for. The plugin's VST3 and CLAP entries are built into this test, so it can hold the
// sound decoder back until the state is loaded and the plugin is active: a slow disk, the same on every run.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "clap/clap.h"
#include "core/Document.h"
#include "core/Json.h"
#include "core/PluginSuite.h"
#include "core/Project.h"
#include "engine/Export.h"
#include "engine/Sample.h"
#include "host/vst3/Vst3HostObjects.h"

extern "C" {
Steinberg::IPluginFactory* PLUGIN_API GetPluginFactory();
Steinberg::IPluginFactory* PLUGIN_API GetSuitePluginFactory();
extern const clap_plugin_entry_t clap_entry;
}

using namespace gl;
using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

constexpr double kSr = 48000.0;
constexpr int kBlock = 480;

// ---- a host ----

// The host's run loop: timers run when the test says so.
class RunLoop final : public vst3::HostObject<Linux::IRunLoop> {
 public:
  tresult PLUGIN_API registerEventHandler(Linux::IEventHandler*, Linux::FileDescriptor) override { return kResultFalse; }
  tresult PLUGIN_API unregisterEventHandler(Linux::IEventHandler*) override { return kResultFalse; }
  tresult PLUGIN_API registerTimer(Linux::ITimerHandler* h, Linux::TimerInterval) override {
    timers.push_back(h);
    ++registered;
    return kResultOk;
  }
  tresult PLUGIN_API unregisterTimer(Linux::ITimerHandler* h) override {
    for (size_t k = 0; k < timers.size(); ++k)
      if (timers[k] == h) {
        timers.erase(timers.begin() + static_cast<std::ptrdiff_t>(k));
        return kResultOk;
      }
    return kResultFalse;
  }
  void fire() {
    const std::vector<Linux::ITimerHandler*> now = timers;
    for (Linux::ITimerHandler* h : now) h->onTimer();
  }
  std::vector<Linux::ITimerHandler*> timers;
  int registered = 0;
};

// What a host gives at initialize() or to the factory: its name, and its run loop if it has one there.
class Context final : public vst3::HostObject<IHostApplication> {
 public:
  explicit Context(RunLoop* l) : loop_(l) {}
  tresult PLUGIN_API getName(String128 name) override {
    name[0] = 0;
    return kResultOk;
  }
  tresult PLUGIN_API createInstance(TUID, TUID, void** obj) override {
    *obj = nullptr;
    return kNoInterface;
  }

 protected:
  tresult queryExtra(const TUID iid, void** obj) override {
    return loop_ ? loop_->queryInterface(iid, obj) : vst3::HostObject<IHostApplication>::queryExtra(iid, obj);
  }

 private:
  RunLoop* loop_;
};

class Handler final : public vst3::HostObject<IComponentHandler> {
 public:
  tresult PLUGIN_API beginEdit(ParamID) override { return kResultOk; }
  tresult PLUGIN_API performEdit(ParamID, ParamValue) override { return kResultOk; }
  tresult PLUGIN_API endEdit(ParamID) override { return kResultOk; }
  tresult PLUGIN_API restartComponent(int32 flags) override {
    if (flags & kLatencyChanged) ++latency;
    return kResultOk;
  }
  int latency = 0;
};

enum class Loop { None, Factory, Initialize };

struct Vst3 {
  RunLoop loop;
  Context with{&loop}, without{nullptr};
  Handler handler;
  IPluginFactory* factory = nullptr;
  IComponent* comp = nullptr;
  IAudioProcessor* proc = nullptr;
  IEditController* ctrl = nullptr;
  int32 processMode = kRealtime;

  // `type`: a Gridline Suite plugin ("" = Gridline itself).
  Vst3(const std::string& type, Loop where) {
    factory = type.empty() ? GetPluginFactory() : GetSuitePluginFactory();
    IPluginFactory3* f3 = nullptr;
    if (factory->queryInterface(IPluginFactory3::iid.toTUID(), reinterpret_cast<void**>(&f3)) == kResultOk && f3) {
      f3->setHostContext(where == Loop::Factory ? static_cast<IHostApplication*>(&with) : &without);
      f3->release();
    }
    const suite::Member* m = type.empty() ? nullptr : suite::findMember(type);
    for (int32 k = 0; k < factory->countClasses(); ++k) {
      PClassInfo ci;
      factory->getClassInfo(k, &ci);
      if (std::string(ci.name) == (type.empty() ? "Gridline" : m ? m->name : "?"))
        factory->createInstance(ci.cid, IComponent::iid.toTUID(), reinterpret_cast<void**>(&comp));
    }
    if (!comp) return;
    comp->initialize(where == Loop::Initialize ? static_cast<IHostApplication*>(&with) : &without);
    comp->queryInterface(IAudioProcessor::iid.toTUID(), reinterpret_cast<void**>(&proc));
    comp->queryInterface(IEditController::iid.toTUID(), reinterpret_cast<void**>(&ctrl));
    ctrl->setComponentHandler(&handler);
  }
  ~Vst3() { close(); }
  void close() {
    if (comp) {
      comp->setActive(false);
      ctrl->setComponentHandler(nullptr);
      ctrl->release();
      proc->release();
      comp->terminate();
      comp->release();
      comp = nullptr;
    }
    if (factory) factory->release();
    factory = nullptr;
  }
  void setup(int32 mode) {
    ProcessSetup s{mode, kSample32, kBlock, kSr};
    proc->setupProcessing(s);
    processMode = mode;
  }
  bool load(const std::string& state) {
    vst3::MemoryStream s(state);
    return comp->setState(&s) == kResultOk;
  }
  // One block; its peak. `note`: a note starts in it. `param`: a value for the parameter with that number of the list.
  float block(bool note, int param = -1, double value = 0) {
    std::vector<float> buf(static_cast<size_t>(kBlock) * 2 * 32), in(static_cast<size_t>(kBlock) * 2);
    std::vector<AudioBusBuffers> outs(static_cast<size_t>(comp->getBusCount(kAudio, kOutput)));
    std::vector<float*> ch(outs.size() * 2);
    for (size_t b = 0; b < outs.size(); ++b) {
      for (size_t c = 0; c < 2; ++c) ch[b * 2 + c] = buf.data() + (b * 2 + c) * kBlock;
      outs[b].numChannels = 2;
      outs[b].channelBuffers32 = &ch[b * 2];
    }
    float* inCh[2] = {in.data(), in.data() + kBlock};
    std::vector<AudioBusBuffers> ins(static_cast<size_t>(comp->getBusCount(kAudio, kInput)));
    for (auto& b : ins) b.numChannels = 2, b.channelBuffers32 = inCh;
    vst3::EventList ev;
    if (note) {
      Event e{};
      e.type = Event::kNoteOnEvent;
      e.noteOn.pitch = 60;
      e.noteOn.velocity = 1.f;
      e.noteOn.noteId = -1;
      ev.addEvent(e);
    }
    vst3::ParameterChanges pc(4);
    if (param >= 0) {
      ParameterInfo pi{};
      ctrl->getParameterInfo(param, pi);
      int32 at = 0;
      if (auto* q = pc.queueFor(pi.id)) q->addPoint(0, value, at);
    }
    ProcessData d;
    d.processMode = processMode;
    d.symbolicSampleSize = kSample32;
    d.numSamples = kBlock;
    d.numInputs = static_cast<int32>(ins.size());
    d.numOutputs = static_cast<int32>(outs.size());
    d.inputs = ins.data();
    d.outputs = outs.data();
    d.inputEvents = &ev;
    d.inputParameterChanges = &pc;
    proc->process(d);
    float p = 0;
    for (int k = 0; k < kBlock * 2; ++k) p = std::max(p, std::fabs(buf[static_cast<size_t>(k)]));
    return p;
  }
};

// ---- the states ----

int files = 0;
std::string wav(const std::string& dir) {  // half a second, a new file each time: never decoded before
  AudioBuffer b(2, 24000);
  for (size_t k = 0; k < 24000; ++k) b.data[k] = b.data[24000 + k] = 0.5f * std::sin(static_cast<float>(k) * 0.05f);
  const std::string p = dir + "/slow" + std::to_string(++files) + ".wav";
  writeWavFile(p, b, 48000, 16);
  return p;
}

std::string gridlineState(const std::string& file) {
  Document doc(makeEmptySong());
  const ObjectId id = doc.addChannel("Slow", "gl.sampler");
  doc.editChannel(id, "", [&](Channel& c) { c.plugin.data = file; });
  Json j = Json::makeObject(), set = Json::makeObject();
  j.object["format"] = Json::makeString("gridline-plugin");
  j.object["version"] = Json::makeNumber(1);
  j.object["project"] = songToJson(doc.song());
  set.object["channel"] = Json::makeNumber(id);
  j.object["settings"] = std::move(set);
  return jsonStringify(j, 0);
}

std::string stateFor(const std::string& type, const std::string& file) {
  if (type.empty()) return gridlineState(file);
  PluginState st = defaultPluginState(type);
  st.data = file;
  return jsonStringify(pluginStateToJson(st), 0);
}

SampleCache& cache() { return sampleCache(); }
void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
bool decoded() {
  cache().pauseBackground(false);
  for (int k = 0; k < 500 && cache().pending() > 0; ++k) sleepMs(10);
  return cache().pending() == 0;
}

// Notes for up to two seconds, `between` after each block: the loudest.
float play(Vst3& h, const std::function<void()>& between) {
  float p = 0;
  for (int k = 0; k < 40 && p < 0.01f; ++k) {
    p = std::max(p, h.block(k % 4 == 0));
    if (between) between();
    sleepMs(50);
  }
  return p;
}

// ---- the checks ----

void late(const std::string& dir, const std::string& type, Loop where, const std::string& name,
          const std::function<void(Vst3&)>& between) {
  Vst3 h(type, where);
  expect(h.comp != nullptr, (name + ": the plugin opens").c_str());
  if (!h.comp) return;
  h.setup(kRealtime);
  cache().pauseBackground(true);
  expect(h.load(stateFor(type, wav(dir))), (name + ": its state loads").c_str());
  h.comp->setActive(true);
  h.proc->setProcessing(true);
  const bool held = cache().pending() == 1 && h.block(true) == 0.f;
  expect(held && decoded(), (name + ": the sound is decoded after the state is in").c_str());
  sleepMs(120);
  expect(play(h, [&] { between(h); }) > 0.01f, (name + ": it is heard, the window closed and no parameter asked for").c_str());
}

const char* label(const std::string& type) {
  static std::map<std::string, std::string> n;
  if (type.empty()) return "Gridline";
  const suite::Member* m = suite::findMember(type);
  return (n[type] = m ? m->name : type).c_str();
}

void vst3Timers(const std::string& dir) {
  for (const char* type : {"", "gl.sampler", "gl.multisampler", "gl.slicer"})
    late(dir, type, Loop::Factory, std::string("vst3 ") + label(type) + ", run loop from the factory", [](Vst3& h) { h.loop.fire(); });
  late(dir, "", Loop::Initialize, "vst3 Gridline, run loop at initialize", [](Vst3& h) { h.loop.fire(); });

  // Two in one host, one of them closed.
  {
    Vst3 a("", Loop::Factory), b("gl.sampler", Loop::Factory);
    expect(a.loop.timers.size() == 1 && b.loop.timers.size() == 1, "vst3: each open plugin has one timer");
    Linux::ITimerHandler* gone = a.loop.timers.empty() ? nullptr : a.loop.timers[0];
    if (gone) gone->addRef();
    a.close();
    expect(a.loop.registered == 1 && a.loop.timers.empty(), "vst3: a closed plugin's timer is gone");
    if (gone) {
      gone->onTimer();  // (a host that had it in hand already)
      gone->release();
    }
    b.loop.fire();
    expect(gone && b.loop.timers.size() == 1, "vst3: ... a late call of it does nothing, and the other plugin's goes on");
  }
}

void vst3NoTimer(const std::string& dir) {
  const auto saves = [](Vst3& h) {
    vst3::MemoryStream s;
    h.comp->getState(&s);
  };
  late(dir, "", Loop::None, "vst3, no run loop, the host saves", saves);
  late(dir, "gl.sampler", Loop::None, "vst3 Sampler, no run loop, the host saves", saves);
  late(dir, "", Loop::None, "vst3, no run loop, the host asks for the latency", [](Vst3& h) { h.proc->getLatencySamples(); });
  late(dir, "", Loop::None, "vst3, no run loop, playback starts again", [](Vst3& h) {
    h.proc->setProcessing(false);
    h.proc->setProcessing(true);
  });
  // A host that only loads and plays: the state is in once its sounds are, if that takes no longer than three seconds.
  for (const char* type : {"", "gl.sampler"}) {
    Vst3 h(type, Loop::None);
    h.setup(kRealtime);
    cache().pauseBackground(true);
    const std::string st = stateFor(type, wav(dir));
    std::thread disk([] {
      sleepMs(400);
      cache().pauseBackground(false);
    });
    h.comp->setActive(true);  // (before the state: activating would look at the sounds once more)
    h.load(st);
    disk.join();
    const bool ready = decoded();
    expect(ready && play(h, nullptr) > 0.01f, (std::string("vst3 ") + label(type) + ", no run loop, the host only plays: it is heard").c_str());
  }
  {  // a disk that does not answer: the host gets on with it
    Vst3 h("", Loop::None);
    h.setup(kRealtime);
    cache().pauseBackground(true);
    const auto t0 = std::chrono::steady_clock::now();
    h.load(stateFor("", wav(dir)));
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    expect(took < 10, "vst3, no run loop: a sound that never comes holds the host only for a moment");
    cache().pauseBackground(false);
  }
  {  // with a run loop the host waits for nothing
    Vst3 h("", Loop::Factory);
    cache().pauseBackground(true);
    const auto t0 = std::chrono::steady_clock::now();
    h.load(stateFor("", wav(dir)));
    expect(std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < 2.5, "vst3: with a run loop the host never waits for sounds");
    cache().pauseBackground(false);
  }
  {  // setProcessing on another thread (hosts call it on the audio thread): no work there
    Vst3 h("", Loop::None);
    h.setup(kRealtime);
    cache().pauseBackground(true);
    h.load(stateFor("", wav(dir)));
    h.comp->setActive(true);
    const bool ready = decoded();
    sleepMs(120);
    float p = 0;
    std::thread([&] {
      for (int k = 0; k < 6; ++k) {
        h.proc->setProcessing(true);
        h.proc->getLatencySamples();
        p = std::max(p, h.block(k == 0));
        sleepMs(30);
      }
    }).join();
    expect(ready && p == 0.f, "vst3: the audio thread does none of that work");
  }
}

// A host value that changes the latency (Bank EQ's Oversample), only through process().
void vst3Latency() {
  for (const Loop where : {Loop::Factory, Loop::None}) {
    Vst3 h("gl.bankeq", where);
    if (!h.comp) {
      expect(false, "vst3 latency: the plugin opens");
      continue;
    }
    h.setup(kRealtime);
    h.comp->setActive(true);
    int over = -1;
    for (int32 k = 0; k < h.ctrl->getParameterCount(); ++k) {
      ParameterInfo pi{};
      h.ctrl->getParameterInfo(k, pi);
      if (pi.title[0] == u'O' && pi.title[1] == u'v') over = k;
    }
    const uint32 before = h.proc->getLatencySamples();
    h.block(false, over, 1.0);
    sleepMs(120);
    if (where == Loop::Factory) {
      h.loop.fire();
      expect(over >= 0 && h.handler.latency == 1, "vst3: automation that changes the latency tells the host, the window closed");
    }
    const uint32 now = h.proc->getLatencySamples();
    expect(over >= 0 && now > before, where == Loop::Factory ? "vst3: ... and it reads the new latency" : "vst3, no run loop: the host that asks gets the new latency");
  }
}

void vst3Offline(const std::string& dir) {
  for (const bool stateFirst : {true, false})
    for (const char* type : {"", "gl.sampler"}) {
      Vst3 h(type, Loop::None);
      cache().pauseBackground(true);
      const std::string st = stateFor(type, wav(dir));
      if (stateFirst) h.load(st);
      h.setup(kOffline);
      if (!stateFirst) h.load(st);
      h.comp->setActive(true);
      const float p = h.block(true);
      expect(p > 0.01f, (std::string("vst3 ") + label(type) + (stateFirst ? ", loaded, then set to render: " : ", set to render, then loaded: ") +
                         "the first block has the sound").c_str());
      cache().pauseBackground(false);
    }
}

// ---- CLAP ----

struct Clap {
  bool asked = false;
  clap_host_t host{};
  const clap_plugin_t* p = nullptr;
  Clap() {
    host.clap_version = CLAP_VERSION;
    host.host_data = this;
    host.name = host.vendor = host.url = host.version = "test";
    host.get_extension = [](const clap_host_t*, const char*) -> const void* { return nullptr; };
    host.request_restart = [](const clap_host_t*) {};
    host.request_process = [](const clap_host_t*) {};
    host.request_callback = [](const clap_host_t* h) { static_cast<Clap*>(h->host_data)->asked = true; };
    const auto* f = static_cast<const clap_plugin_factory_t*>(clap_entry.get_factory(CLAP_PLUGIN_FACTORY_ID));
    p = f->create_plugin(f, &host, f->get_plugin_descriptor(f, 0)->id);
    p->init(p);
  }
  ~Clap() {
    p->deactivate(p);
    p->destroy(p);
  }
  void load(const std::string& s) {
    struct In {
      const std::string* s;
      size_t at = 0;
    } in{&s};
    const clap_istream_t st{&in, [](const clap_istream_t* t, void* to, uint64_t n) -> int64_t {
                              In& i = *static_cast<In*>(t->ctx);
                              n = std::min<uint64_t>(n, i.s->size() - i.at);
                              std::memcpy(to, i.s->data() + i.at, static_cast<size_t>(n));
                              i.at += static_cast<size_t>(n);
                              return static_cast<int64_t>(n);
                            }};
    static_cast<const clap_plugin_state_t*>(p->get_extension(p, CLAP_EXT_STATE))->load(p, &st);
  }
  void render(bool offline) {
    static_cast<const clap_plugin_render_t*>(p->get_extension(p, CLAP_EXT_RENDER))->set(p, offline ? CLAP_RENDER_OFFLINE : CLAP_RENDER_REALTIME);
  }
  float block(bool note) {
    std::vector<float> buf(static_cast<size_t>(kBlock) * 32);
    std::vector<clap_audio_buffer_t> outs(16);
    std::vector<float*> ch(32);
    for (size_t b = 0; b < 16; ++b) {
      ch[b * 2] = buf.data() + b * 2 * kBlock;
      ch[b * 2 + 1] = ch[b * 2] + kBlock;
      outs[b].channel_count = 2;
      outs[b].data32 = &ch[b * 2];
    }
    static clap_event_note_t on;
    on = {};
    on.header = {sizeof on, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_ON, 0};
    on.note_id = -1;
    on.key = 60;
    on.velocity = 1;
    const clap_input_events_t in{note ? this : nullptr, [](const clap_input_events_t* l) -> uint32_t { return l->ctx ? 1u : 0u; },
                                 [](const clap_input_events_t*, uint32_t) -> const clap_event_header_t* { return &on.header; }};
    const clap_output_events_t out{nullptr, [](const clap_output_events_t*, const clap_event_header_t*) { return true; }};
    clap_process_t pr{};
    pr.steady_time = -1;
    pr.frames_count = kBlock;
    pr.audio_outputs = outs.data();
    pr.audio_outputs_count = 16;
    pr.in_events = &in;
    pr.out_events = &out;
    p->process(p, &pr);
    float m = 0;
    for (int k = 0; k < kBlock * 2; ++k) m = std::max(m, std::fabs(buf[static_cast<size_t>(k)]));
    return m;
  }
};

void clapToo(const std::string& dir) {
  {
    Clap c;
    cache().pauseBackground(true);
    c.load(stateFor("", wav(dir)));
    c.p->activate(c.p, kSr, 1, kBlock);
    const bool held = c.block(true) == 0.f && decoded();
    float p = 0;
    for (int k = 0; k < 40 && p < 0.01f; ++k) {
      p = std::max(p, c.block(k % 4 == 0));
      if (c.asked) c.p->on_main_thread(c.p);
      c.asked = false;
      sleepMs(20);
    }
    expect(held && p > 0.01f, "clap: a sound decoded after the state is in is heard, the window closed");
  }
  for (int order = 0; order < 3; ++order) {
    Clap c;
    cache().pauseBackground(true);
    const std::string st = stateFor("", wav(dir));
    if (order == 0) c.render(true);
    c.load(st);
    if (order == 1) c.render(true);
    c.p->activate(c.p, kSr, 1, kBlock);
    if (order == 2) c.render(true);
    const float p = c.block(true);
    expect(p > 0.01f, order == 0   ? "clap, set to render, then loaded: the first block has the sound"
                      : order == 1 ? "clap, loaded, then set to render: the first block has the sound"
                                   : "clap, set to render while active: the first block has the sound");
    cache().pauseBackground(false);
  }
}

}  // namespace

int main() {
  const std::string dir = test::hermeticTestEnv("k689");
  vst3Timers(dir);
  vst3NoTimer(dir);
  vst3Latency();
  vst3Offline(dir);
  clapToo(dir);
  return finish();
}
