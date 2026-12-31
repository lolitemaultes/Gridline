// Gridline - K-321: "Measure what is heard" with an installed plugin in the project. It renders on several threads;
// the calls of a plugin that belong to the interface thread (made, activated, closed) must reach it from every one of
// them, as they do in an export (host::UiThreadRenderScope). The in-tree CLAP test plugin counts the ones that do not.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include "Hermetic.h"
#include "core/WorkerWatch.h"
#include "engine/Render.h"
#include "clap/Probe.h"
#include "engine/TrackReceiptHeard.h"
#include "host/Dylib.h"
#include "host/HostedPlugins.h"
#include "host/PluginPrefs.h"
#include "host/PluginScan.h"
#include "packs/track_receipt_projects.h"

using namespace prj;

namespace {

std::string clapBinary() {
#if defined(__APPLE__)
  return std::string(GRIDLINE_CLAP_TESTPLUG) + "/Contents/MacOS/GridlineTest";
#else
  return GRIDLINE_CLAP_TESTPLUG;
#endif
}
GridlineClapProbe* clapProbe() {
  void* h = host::dl::loaded(clapBinary());
  if (!h) h = host::dl::open(clapBinary(), nullptr, true);
  void* f = h ? host::dl::sym(h, "gridline_clap_probe") : nullptr;
  return f ? host::toFunction<GridlineClapProbe* (*)()>(f)() : nullptr;
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k321_heard_plugins");
  GridlineClapProbe* probe = clapProbe();
  const host::ScanResult scanned = host::findFormat("clap")->scanInProcess(GRIDLINE_CLAP_TESTPLUG);
  host::registerScanResult(scanned);
  expect(probe != nullptr && scanned.ok, "the test plugin loads");
  if (!probe) return finish();

  const std::string dir = (std::filesystem::temp_directory_path() / "gridline_k321_heard_plugins").string();
  std::filesystem::remove_all(dir);
  // Two songs' files and the installed instrument: the mix twice, and the mix without each song.
  Song s = base();
  addClip(s, audioChannel(s, writeFile(dir, "Artist-One-Master--120.00bpm-Am-[Clearance Required].wav")), 0.0, 4.0, 0.0, 0);
  addClip(s, audioChannel(s, writeFile(dir, "Artist-Two-Master--120.00bpm-Am-[Clearance Required].wav")), 0.0, 4.0, 4.0, 2);
  addNotes(s, addChannel(s, "clap:org.gridline.test.synth", "", "plug"), {{0.0, 1.0}, {4.0, 1.0}});
  PassOptions po;
  po.sampleRate = kRate;
  Measurement m = measure(s, po);
  const Report read = build(m, {}, "test");

  probe->uiThread = std::this_thread::get_id();
  probe->made = 0;
  probe->offUiThread = 0;
  std::atomic<bool> running{true};
  bool ran = false;
  std::thread worker([&] {  // as the Track Receipt window does
    host::UiThreadRenderScope scope;
    HeardOptions o;
    o.sampleRate = kRate;
    o.threads = 2;
    o.windows = HeardWindows::Full;
    ran = measureHeard(s, m, read, o);
    running = false;
  });
  host::serveUiThreadTasksWhile(running);
  worker.join();
  std::printf("# instances made %d, calls off the interface thread %d\n", probe->made.load(), probe->offUiThread.load());
  expect(ran && m.heard.songs.size() == 2, "Heard ran on both songs");
  expect(probe->made.load() >= 4, "every render made the plugin");
  expect(probe->offUiThread.load() == 0, "the plugin is made, activated and closed on the interface thread, from every rendering thread");
  // An export at the same time: both hand their plugin's calls to the interface thread. Both finish, and the export is
  // the one made without Heard running, to the bit.
  RenderJob job;
  job.sampleRate = kRate;
  auto exported = [&](bool withHeard) {
    std::atomic<int> left{withHeard ? 2 : 1};
    std::atomic<bool> busy{true};
    RenderResult out;
    bool heard = !withHeard;
    std::thread other;
    if (withHeard)
      other = std::thread([&] {
        host::UiThreadRenderScope scope;
        HeardOptions o;
        o.sampleRate = kRate;
        o.threads = 2;
        Measurement copy = m;
        heard = measureHeard(s, copy, read, o);
        if (--left == 0) busy = false;
      });
    std::thread exporter([&] {
      host::UiThreadRenderScope scope;
      out = renderAudio(s, job);
      if (--left == 0) busy = false;
    });
    host::serveUiThreadTasksWhile(busy);
    exporter.join();
    if (other.joinable()) other.join();
    expect(heard && out.error.empty() && out.audio.frames > 0, withHeard ? "an export and Heard at the same time both finish" : "an export alone");
    return out;
  };
  probe->offUiThread = 0;
  const RenderResult alone = exported(false);
  bool same = true;
  for (int k = 0; k < 3; ++k) same = same && exported(true).audio.data == alone.audio.data;
  expect(same, "an export made while Heard runs is the same to the bit");
  expect(probe->offUiThread.load() == 0, "and every call of the plugin reached the interface thread");

  // The watch for hanging workers: quiet while the renders move on, however long they take; a plugin that never returns
  // is still reported (90 s in the app; a second here).
  expect(StallWatch().limitMs() == 90000, "the app's watch waits 90 s");
  {
    const auto t0 = std::chrono::steady_clock::now();
    auto now = [&] { return static_cast<int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count()); };
    WorkerBeat beat;
    StallWatch watch(1000);
    watch.start(0, beat.count());
    std::atomic<bool> busy{true};
    std::atomic<double> at{0};
    bool done = false;
    std::thread hung([&] {
      host::UiThreadRenderScope scope;
      HeardOptions o;
      o.sampleRate = kRate;
      o.threads = 2;
      o.windows = HeardWindows::Full;
      o.progress = [&](double f) { beat.beat(), at = f; };
      done = measureHeard(s, m, read, o);
      busy = false;
    });
    bool stalled = false, moving = false;
    int64_t since = -1;
    while (busy) {
      host::runUiThreadTasks();
      if (at > 0.1 && !stalled && since < 0) probe->hold = true, since = now();
      const StallWatch::Event e = watch.update(now(), beat.count());
      if (e == StallWatch::Event::Stalled && since >= 0) stalled = true, probe->hold = false;
      if (e == StallWatch::Event::Moving) moving = true;
      if (since >= 0 && now() - since > 60000) probe->hold = false;  // (never hang the test)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    host::runUiThreadTasks();
    hung.join();
    expect(stalled, "a plugin that does not return is reported by the watch");
    expect(moving && done, "and the run goes on when it does");
  }

  // On the interface thread itself (an assistant's request with installed plugins runs there), nothing could take the
  // calls of another thread: the renders run one after the other.
  probe->made = 0;
  probe->offUiThread = 0;
  HeardOptions here;
  here.sampleRate = kRate;
  here.threads = 2;
  here.windows = HeardWindows::Full;
  const bool ranHere = measureHeard(s, m, read, here);
  std::printf("# on the interface thread: instances made %d, calls off it %d\n", probe->made.load(), probe->offUiThread.load());
  expect(ranHere && probe->made.load() >= 4, "Heard runs on the interface thread too");
  expect(probe->offUiThread.load() == 0, "there every render stays on the interface thread");
  probe->uiThread = {};
  // Which songs that holds for.
  Song plain = base();
  addChannel(plain, "gl.sampler", "", "s");
  Song fx = plain, inside = plain, insideFx = plain;
  fx.mixer.front().slots.front().plugin.type = "clap:org.gridline.test.gain";
  addChannel(inside, "gl.patcher", "", "j");
  insideFx.mixer.front().slots.front().plugin.type = "gl.patcherfx";
  expect(!host::mayMakeHosted(plain) && host::mayMakeHosted(s) && host::mayMakeHosted(fx), "a song with an installed plugin is known");
  expect(host::mayMakeHosted(inside) && host::mayMakeHosted(insideFx), "one that may sit inside a Junction counts");
  std::filesystem::remove_all(dir);
  return finish();
}
