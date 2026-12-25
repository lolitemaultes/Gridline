// Gridline K-473: a small program with the crash handler installed that fails on purpose inside (or
// outside) a call into a plugin, so the report it leaves can be checked for which plugin it names.
//   k473_probe <config folder> scope-crash      a crash while a PluginScope (process) is alive
//              <config folder> gridline-crash   a crash in Gridline's own code (no plugin named)
//              <config folder> left-crash       a scope entered and left, then a crash (no plugin named)
//              <config folder> scope-freeze     the interface thread frozen inside a scope (editor-open)
//              <config folder> hosted <clap bundle> <fault>   the CLAP test gain loaded through Gridline's
//                  hosting with GRIDLINE_TEST_PLUGIN_FAULT=<fault> (process, state, thread)
// The report lands in <config folder>/crash-reports; the test (k473_attribution.cmake) reads it.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>
#include "core/Crash.h"
#include "core/PluginInfo.h"
#include "host/HostedPlugins.h"
#include "host/PluginScan.h"

using namespace gl;

namespace {

void setEnv(const char* k, const char* v) {
#if defined(_WIN32)
  _putenv_s(k, v);
#else
  setenv(k, v, 1);
#endif
}

void waitSeconds(int s) { std::this_thread::sleep_for(std::chrono::seconds(s)); }

int hosted(const std::string& bundle, const std::string& fault) {
  const host::Format* f = host::findFormat("clap");
  const host::ScanResult r = f ? f->scanInProcess(bundle) : host::ScanResult{};
  if (!r.ok) {
    std::fprintf(stderr, "scan failed: %s\n", r.error.c_str());
    return 3;
  }
  host::registerScanResult(r);
  const std::string type = "clap:org.gridline.test.gain";
  PluginState st = defaultPluginState(type);
  if (fault == "state") {  // a saved state first, so the next instance is given one to take
    auto first = host::createHostedEffect(type);
    if (!first) return 4;
    first->prepareHost(st, 48000);
    host::HostedInstance* hi = host::hostedInstance(first.get());
    std::string data;
    if (!hi || !hi->captureState(data)) return 5;
    st.data = data;
  }
  setEnv("GRIDLINE_TEST_PLUGIN_FAULT", fault.c_str());
  auto fx = host::createHostedEffect(type);
  if (!fx) {
    std::fprintf(stderr, "no instance: %s\n", host::lastError().c_str());
    return 6;
  }
  fx->prepareHost(st, 48000);
  ProcessContext ctx;
  ctx.sampleRate = 48000;
  ctx.playing = true;
  std::vector<float> L(256, 0.25f), R(256, 0.25f);
  for (int i = 0; i < 200; ++i) {  // (the "thread" fault comes from the plugin's own thread meanwhile)
    fx->process(st, ctx, L.data(), R.data(), 256);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  std::puts("not reached");
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) return 2;
  const std::string cmd = argv[2];
  crash::Config c;
  c.configDir = argv[1];
  c.sentinel = false;
  c.watchdog = cmd == "scope-freeze";
  c.frozenAfterSeconds = 2;
  crash::install(c);
  crash::crumb("k473 probe", cmd.c_str());
  if (cmd == "scope-crash") {
    crash::PluginScope outer("vst3:5A1B2C3D", "Probe Host Call", crash::PluginCall::SetState);
    crash::PluginScope scope("clap:org.example.probe", "Probe Synth (CLAP)", crash::PluginCall::Process, true);
    crash::crashNowForTest();
  } else if (cmd == "gridline-crash") {
    crash::crashNowForTest();
  } else if (cmd == "left-crash") {
    { crash::PluginScope scope("clap:org.example.probe", "Probe Synth", crash::PluginCall::Process); }
    crash::crashNowForTest();
  } else if (cmd == "scope-freeze") {
    crash::armWatchdog();
    crash::PluginScope scope("vst3:ABCDEF0123456789", "Probe Editor", crash::PluginCall::EditorOpen);
    waitSeconds(5);
    std::fflush(nullptr);
    std::_Exit(0);
  } else if (cmd == "hosted" && argc > 4) {
    return hosted(argv[3], argv[4]);
  }
  crash::markCleanExit();
  return 0;
}
