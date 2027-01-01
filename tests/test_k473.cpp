// Gridline K-473: plugin safety, the parts with no app around them.
//   S1: which plugin a thread is calling (PluginScope), the report lines and reading them back.
//   S2: the decision, the health record, the settings (old and new files), a plugin turned off.
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "Check.h"
#include "core/Crash.h"
#include "host/HostedPlugins.h"
#include "host/PluginHealth.h"
#include "host/PluginPrefs.h"
#include "host/PluginReport.h"
#include "host/PluginScan.h"
#include "host/SafeMode.h"
#include "core/Demo.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "engine/Program.h"
#include "core/Song.h"

using namespace gl;
namespace fs = std::filesystem;
namespace health = gl::host::health;

namespace {

void testScope() {
  expect(crash::pluginNow().empty(), "scope: nothing before a call");
  {
    crash::PluginScope s("clap:org.example.a", "Alpha", crash::PluginCall::Process);
    expect(crash::pluginNow() == "plugin: clap:org.example.a (Alpha) during process\n", "scope: the call is named");
    {
      crash::PluginScope inner("vst3:0011", "Beta (VST3)", crash::PluginCall::EditorOpen, true);
      expect(crash::pluginNow() == "plugin: vst3:0011 (Beta (VST3)) during editor-open ara\n", "scope: the innermost call, ARA said");
    }
    expect(crash::pluginNow() == "plugin: clap:org.example.a (Alpha) during process\n", "scope: the outer call again after the inner ended");
  }
  expect(crash::pluginNow().empty(), "scope: nothing after the call");
  { crash::PluginScope none(nullptr, "Sandboxed", crash::PluginCall::Process); expect(crash::pluginNow().empty(), "scope: no type, nothing recorded"); }
  {
    crash::PluginScope a("t:1", "One", crash::PluginCall::Frame);
    crash::PluginScope b("t:2", "Two", crash::PluginCall::Param);
    crash::PluginScope c("t:3", "Three", crash::PluginCall::Program);
    crash::PluginScope d("t:4", "Four", crash::PluginCall::Preset);  // deeper than kept
    expect(crash::pluginNow() == "plugin: t:3 (Three) during program\n", "scope: past the kept depth, the deepest kept one");
  }
  expect(crash::pluginNow().empty(), "scope: deep nesting unwinds to nothing");
  {
    crash::PluginScope s("clap:x", "Line\nbreak", crash::PluginCall::GetState);
    expect(crash::pluginNow() == "plugin: clap:x (Line break) during get-state\n", "scope: a name stays on one line");
  }
}

void testThreads() {
  // Each thread sees only its own call; more threads than slots are simply not recorded.
  std::atomic<int> right{0}, unrecorded{0}, wrong{0};
  std::atomic<int> inside{0};
  std::atomic<bool> go{false};
  std::vector<std::thread> ts;
  constexpr int kThreads = 40;
  for (int i = 0; i < kThreads; ++i)
    ts.emplace_back([&, i] {
      const std::string type = "clap:t" + std::to_string(i);
      crash::PluginScope s(type.c_str(), "T", crash::PluginCall::Process);
      ++inside;
      while (!go.load()) std::this_thread::yield();
      const std::string line = crash::pluginNow();
      if (line == "plugin: " + type + " (T) during process\n") ++right;
      else if (line.empty()) ++unrecorded;
      else ++wrong;
    });
  while (inside.load() < kThreads) std::this_thread::yield();
  go = true;
  for (auto& t : ts) t.join();
  expect(wrong.load() == 0, "threads: no thread sees another's call");
  expect(right.load() == 32 && unrecorded.load() == kThreads - 32, "threads: 32 slots, the rest unrecorded");
  // Every slot is free again: 32 new threads all get one.
  std::atomic<int> again{0};
  std::vector<std::thread> t2;
  for (int i = 0; i < 32; ++i)
    t2.emplace_back([&] {
      crash::PluginScope s("clap:z", "Z", crash::PluginCall::Load);
      if (!crash::pluginNow().empty()) ++again;
    });
  for (auto& t : t2) t.join();
  expect(again.load() == 32, "threads: slots are given back when the call ends");
}

void testWords() {
  for (int i = 1; i <= static_cast<int>(crash::PluginCall::Close); ++i) {
    const auto c = static_cast<crash::PluginCall>(i);
    if (crash::pluginCallFromWord(crash::pluginCallWord(c)) != c) {
      expect(false, "words: every call reads back");
      return;
    }
  }
  expect(true, "words: every call reads back");
  expect(crash::pluginCallFromWord("dancing") == crash::PluginCall::None, "words: an unknown word is no call");
}

void testRead() {
  const std::string report =
      "GRIDLINE CRASH CODE 1\nid: GL-1\nkind: crash\nthread: audio\n"
      "plugin: vst3:ABCD (Big Synth (x64)) during process ara\n"
      "plugin module: vst3:ABCD (BigSynth)\nplugin module: clap:com.big.synth (BigSynth)\n"
      "time: x\nstack:\n  0 BigSynth+0x10\nplugin: not:this (No) during close\nEND GRIDLINE CRASH CODE\n";
  const crash::PluginBlame b = crash::readPluginBlame(report);
  expect(b.type == "vst3:ABCD" && b.name == "Big Synth (x64)" && b.what == crash::PluginCall::Process && b.ara, "read: the plugin line");
  expect(b.moduleTypes.size() == 2 && b.moduleTypes[0] == "vst3:ABCD" && b.moduleTypes[1] == "clap:com.big.synth" && b.module == "BigSynth",
         "read: every type of the module");
  const crash::PluginBlame old = crash::readPluginBlame("GRIDLINE CRASH CODE 1\nid: GL-2\nkind: crash\nstack:\n  0 gridline-app+0x1\n");
  expect(old.type.empty() && old.moduleTypes.empty() && old.what == crash::PluginCall::None, "read: an older report names nothing");
  const crash::PluginBlame bad = crash::readPluginBlame("kind: crash\nplugin: garbage\nstack:\n");
  expect(bad.type.empty(), "read: a broken line names nothing");
  // The crash window's sentence.
  expect(health::blameSentence(report) == "It happened inside the plugin Big Synth (x64), while processing audio.", "window: names the plugin and what it did");
  expect(health::blameSentence("kind: crash\nplugin module: clap:only.one (Only)\nstack:\n") == "It happened inside the plugin clap:only.one.",
         "window: a module of one plugin names it");
  expect(health::blameSentence("kind: crash\nplugin module: a (M)\nplugin module: b (M)\nstack:\n").empty(), "window: a shared module names nobody");
  expect(health::blameSentence("kind: crash\nstack:\n  0 gridline-app+0x1\n").empty(), "window: Gridline's own crash names no plugin");
}

// ---- S2: the decision table (T-B2) ----
void testDecide() {
  using health::Action;
  using health::AskWhy;
  using health::Signal;
  auto run = [](Signal s, health::Facts f, AskWhy* why = nullptr) { return health::decide(s, f, why); };
  health::Facts plain;
  AskWhy why = AskWhy::None;
  expect(run(Signal::Certain, plain, &why) == Action::Auto && why == AskWhy::None, "decide: certain, nothing in the way: moved");
  expect(run(Signal::SingleModule, plain) == Action::Auto, "decide: one plugin's module: moved");
  expect(run(Signal::MultiModule, plain, &why) == Action::Ask && why == AskWhy::Shared, "decide: a shared module: asked");
  expect(run(Signal::ModuleName, plain, &why) == Action::Ask && why == AskWhy::Unsure, "decide: an older report's file name: asked");
  expect(run(Signal::None, plain) == Action::Nothing, "decide: no plugin named: nothing");
  struct Case {
    const char* name;
    void (*set)(health::Facts&);
    Action want;
    AskWhy whyWant;
  };
  const Case cases[] = {
      {"decide: Gridline's own plugin: nothing", [](health::Facts& f) { f.builtIn = true; }, Action::Nothing, AskWhy::None},
      {"decide: Gridline inside another program: nothing", [](health::Facts& f) { f.embedded = true; }, Action::Nothing, AskWhy::None},
      {"decide: already in its own process (or the bridge): nothing", [](health::Facts& f) { f.inOwnProcess = true; }, Action::Nothing, AskWhy::None},
      {"decide: turned off already: nothing", [](health::Facts& f) { f.disabled = true; }, Action::Nothing, AskWhy::None},
      {"decide: a freeze: asked", [](health::Facts& f) { f.freeze = true; }, Action::Ask, AskWhy::Freeze},
      {"decide: ARA: asked", [](health::Facts& f) { f.ara = true; }, Action::Ask, AskWhy::Ara},
      {"decide: no own window from another process (Windows, BSD): asked", [](health::Facts& f) { f.ownWindowFromSandbox = false; }, Action::Ask,
       AskWhy::NoOwnWindow},
      {"decide: kept inside by the user before: asked", [](health::Facts& f) { f.keepInside = true; }, Action::Ask, AskWhy::KeptInside},
  };
  for (const Case& c : cases) {
    health::Facts f;
    c.set(f);
    AskWhy w = AskWhy::None;
    const Action a = run(Signal::Certain, f, &w);
    expect(a == c.want && w == c.whyWant, c.name);
  }
  health::Facts araShared;
  araShared.ara = true;
  expect(run(Signal::MultiModule, araShared, &why) == Action::Ask, "decide: shared and ARA: asked");
  health::Facts araGl;
  araGl.ara = true;
  araGl.builtIn = true;
  expect(run(Signal::Certain, araGl) == Action::Nothing, "decide: Gridline's own wins over everything");
#if defined(__APPLE__) || defined(__linux__)
  expect(health::ownWindowFromSandbox(), "decide: this system shows a plugin's own window from its own process");
#else
  expect(!health::ownWindowFromSandbox(), "decide: this system cannot show a plugin's own window from its own process yet");
#endif
}

std::string report(const std::string& kind, const std::string& lines, const std::string& stack = "  0 gridline-app+0x10\n") {
  return "GRIDLINE CRASH CODE 1\nid: GL-12345678\nkind: " + kind + "\nthread: audio\n" + lines + "time: 2026-12-07T10:00:00Z\nversion: 0.8.0\nstack:\n" + stack +
         "modules:\nrecent actions:\nEND GRIDLINE CRASH CODE\n";
}

fs::path freshDir(const std::string& name) {
  const fs::path d = fs::temp_directory_path() / ("gl-k473-" + name + "-" + std::to_string(crash::ownPid()));
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d / "crash-reports", ec);
  return d;
}

void writeText(const fs::path& p, const std::string& t) { std::ofstream(p, std::ios::binary) << t; }

std::string readText(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

void testReports() {
  // Where a plugin in its own process cannot show its own window yet (Windows, the BSDs), nothing is moved: it asks.
  const bool moves = health::ownWindowFromSandbox();
  const health::Action act = moves ? health::Action::Auto : health::Action::Ask;
  const fs::path dir = freshDir("reports");
  host::loadPluginPrefs(dir.u8string());
  health::load(dir.u8string());
  // Each kind of report, judged on its own.
  {
    const health::Decision d = health::decideReport(report("crash", "plugin: clap:org.example.crashy (Crashy) during process\n"), "crash", false);
    expect(d.action == act && d.types.size() == 1 && d.types[0] == "clap:org.example.crashy" && d.what == crash::PluginCall::Process,
           "report: a plugin line moves it");
  }
  {
    const health::Decision d = health::decideReport(report("crash", "plugin: clap:org.example.crashy (Crashy) during editor-open ara\n"), "crash", false);
    expect(d.action == health::Action::Ask && d.why == health::AskWhy::Ara, "report: ARA from the line itself (class not installed): asked");
  }
  {
    const health::Decision d = health::decideReport(report("freeze", "plugin: vst3:FFEE (Slow One) during editor-open\n"), "freeze", false);
    expect(d.action == health::Action::Ask && d.why == health::AskWhy::Freeze, "report: a freeze in a plugin: asked");
  }
  {
    const health::Decision d =
        health::decideReport(report("crash", "plugin module: vst3:AA (Shell)\nplugin module: vst3:BB (Shell)\n", "  0 Shell+0x10\n"), "crash", false);
    expect(d.action == health::Action::Ask && d.why == health::AskWhy::Shared && d.types.size() == 2, "report: a shared module: asked about both");
  }
  {
    const health::Decision d = health::decideReport(report("crash", "plugin module: clap:only.one (Single)\n", "  0 Single+0x10\n"), "crash", false);
    expect(d.action == act && d.types.size() == 1, "report: one plugin's module: moved");
  }
  {
    const health::Decision d = health::decideReport(report("crash", ""), "crash", false);
    expect(d.action == health::Action::Nothing && d.types.empty(), "report: a crash in Gridline's code names nothing (T-A4)");
  }
  {
    const health::Decision d = health::decideReport(report("crash", "plugin: gl.synth (Synth) during process\n"), "crash", false);
    expect(d.action == health::Action::Nothing, "report: Gridline's own plugin is never moved");
  }
  {
    const health::Decision d = health::decideReport(report("crash", "plugin: clap:x (X) during process\n"), "crash", true);
    expect(d.action == health::Action::Nothing, "report: inside another program: nothing");
  }
  {
    const health::Decision d = health::decideReport(report("exception", "plugin: clap:x (X) during process\n"), "exception", false);
    expect(d.types.empty(), "report: a caught exception is no crash");
  }
  // The start: each report once, the move saved, the record kept (T-B3 without the app).
  writeText(dir / "crash-reports" / "crash-20261207-100000-11.txt", report("crash", "plugin: clap:org.example.crashy (Crashy) during process\n"));
  writeText(dir / "crash-reports" / "crash-20261207-100001-12.txt", report("crash", ""));
  writeText(dir / "crash-reports" / "ended-20261207-100002-13.txt", report("ended", "plugin: clap:org.example.other (Other) during process\n"));
  const std::vector<health::Decision> first = health::processReports(dir.u8string(), false);
  expect(first.size() == 1 && first[0].action == act && first[0].types[0] == "clap:org.example.crashy", "start: one notice, the plugin moved");
  expect(host::runsInSandbox("clap:org.example.crashy") == moves, "start: it runs in its own process now");
  expect(!host::runsInSandbox("clap:org.example.other"), "start: an ended report moves nothing");
  const std::string prefsText = readText(dir / "plugin-manager.json");
  expect((prefsText.find("\"autoSandbox\"") != std::string::npos && prefsText.find("clap:org.example.crashy") != std::string::npos) == moves,
         "start: saved in the plugin manager settings");
  const health::Record r = health::record("clap:org.example.crashy");
  expect(r.events.size() == 1 && r.events[0].what == "process" && r.events[0].report == "crash-20261207-100000-11.txt" && (r.movedSince > 0) == moves,
         "start: the event and the move are recorded");
  expect(health::processReports(dir.u8string(), false).empty(), "start: a report is read once");
  health::load(dir.u8string());
  expect(health::processReports(dir.u8string(), false).empty() && health::record("clap:org.example.crashy").events.size() == 1,
         "start: once also across restarts (plugin-health.json)");
  if (!moves) host::setAutoSandbox("clap:org.example.crashy", true);  // (as if asked and answered)
  // A second crash of the same plugin, now in its own process: nothing more to do.
  writeText(dir / "crash-reports" / "crash-20261207-100100-14.txt", report("crash", "plugin: clap:org.example.crashy (Crashy) during process\n"));
  expect(health::processReports(dir.u8string(), false).empty(), "start: already in its own process: no second notice");
  // Undo: back inside, kept inside: a later crash asks.
  host::setAutoSandbox("clap:org.example.crashy", false);
  health::clearMoved("clap:org.example.crashy");
  expect(!host::runsInSandbox("clap:org.example.crashy") && host::pluginPrefs().keepInside.count("clap:org.example.crashy") == 1, "undo: back inside, kept there");
  writeText(dir / "crash-reports" / "crash-20261207-100200-15.txt", report("crash", "plugin: clap:org.example.crashy (Crashy) during process\n"));
  const std::vector<health::Decision> again = health::processReports(dir.u8string(), false);
  expect(again.size() == 1 && again[0].action == health::Action::Ask && again[0].why == (moves ? health::AskWhy::KeptInside : health::AskWhy::NoOwnWindow), "undo: the next crash asks first");
  // Two reports about one plugin at one start: one notice.
  writeText(dir / "crash-reports" / "crash-20261207-100300-16.txt", report("crash", "plugin: vst3:DUP (Dup) during process\n"));
  writeText(dir / "crash-reports" / "crash-20261207-100301-17.txt", report("crash", "plugin: vst3:DUP (Dup) during set-state\n"));
  expect(health::processReports(dir.u8string(), false).size() == 1, "start: two reports of one plugin, one notice");
  // An old report (the first start of a build with plugin safety finds them all): history only.
  {
    const fs::path old = dir / "crash-reports" / "crash-20260901-100000-18.txt";
    writeText(old, report("crash", "plugin: clap:org.example.stale (Stale) during process\n"));
    std::error_code e1;
    fs::last_write_time(old, fs::file_time_type::clock::now() - std::chrono::hours(24 * 30), e1);
    const std::vector<health::Decision> st = health::processReports(dir.u8string(), false);
    expect(st.empty() && !host::runsInSandbox("clap:org.example.stale"), "start: a report older than 14 days moves nothing and asks nothing");
    expect(health::record("clap:org.example.stale").events.size() == 1, "start: ... but it is kept in the plugin's history");
  }
  std::error_code ec;
  fs::remove_all(dir, ec);
}

// ---- S2: settings old and new (T-O2) ----
void testPrefsFile() {
  const fs::path dir = freshDir("prefs");
  // A file from 0.7.9: no new keys. Everything as it was, nothing moved.
  writeText(dir / "plugin-manager.json", "{\"version\":1,\"sandbox\":[\"vst3:OLD\"],\"favourites\":[\"gl.synth\"],\"categories\":{}}");
  host::loadPluginPrefs(dir.u8string());
  host::PluginPrefs p = host::pluginPrefs();
  expect(p.sandbox.count("vst3:OLD") && p.autoSandbox.empty() && p.keepInside.empty() && p.disabled.empty(), "settings: an older file loads as it was");
  expect(host::runsInSandbox("vst3:OLD") && !host::pluginDisabled("vst3:OLD"), "settings: its sandbox choice stands");
  host::setAutoSandbox("clap:a", true);
  host::setPluginDisabled("clap:b", true);
  host::setAutoSandbox("clap:c", false);
  host::loadPluginPrefs(dir.u8string());
  p = host::pluginPrefs();
  expect(p.autoSandbox.count("clap:a") && p.disabled.count("clap:b") && p.keepInside.count("clap:c") && p.sandbox.count("vst3:OLD"),
         "settings: the new keys come back after a restart");
  expect(host::pluginDisabled("clap:b") && host::runsInSandbox("clap:a") && !host::runsInSandbox("clap:c"), "settings: what they mean");
  // A file with keys this build does not know: read, and they cost nothing.
  writeText(dir / "plugin-manager.json", "{\"version\":1,\"sandbox\":[],\"autoSandbox\":[\"clap:a\"],\"someday\":{\"x\":1}}");
  host::loadPluginPrefs(dir.u8string());
  expect(host::pluginPrefs().autoSandbox.count("clap:a") == 1, "settings: unknown keys beside them are ignored");
  host::setPluginDisabled("clap:b", false);
  std::error_code ec;
  fs::remove_all(dir, ec);
}

// ---- S2: a plugin turned off loads as a placeholder (T-B6 part) ----
void testDisabledLoad() {
#ifdef GRIDLINE_CLAP_TESTPLUG
  const fs::path dir = freshDir("off");
  host::loadPluginPrefs(dir.u8string());
  const host::Format* f = host::findFormat("clap");
  const host::ScanResult r = f ? f->scanInProcess(GRIDLINE_CLAP_TESTPLUG) : host::ScanResult{};
  expect(r.ok, "off: the CLAP test plugin scans");
  if (!r.ok) return;
  host::registerScanResult(r);
  const std::string type = "clap:org.gridline.test.gain";
  expect(host::createHostedEffect(type) != nullptr, "off: it loads while on");
  host::setPluginDisabled(type, true);
  expect(host::createHostedEffect(type) == nullptr && host::lastError().find("turned off after a crash") != std::string::npos, "off: not loaded, said why");
  host::setPluginDisabled(type, false);
  expect(host::createHostedEffect(type) != nullptr, "off: loads again when turned back on");
  std::error_code ec;
  fs::remove_all(dir, ec);
#endif
}

// ---- S4: the plugin report (T-D1, T-D2) ----
void setFault(const char* f) {
#ifdef _WIN32
  _putenv_s("GRIDLINE_TEST_PLUGIN_FAULT", f ? f : "");
#else
  if (f) setenv("GRIDLINE_TEST_PLUGIN_FAULT", f, 1);
  else unsetenv("GRIDLINE_TEST_PLUGIN_FAULT");
#endif
}

void testReport() {
  Song song = makeDemoTrack();
  expect(song.mixer.size() > 1, "report: the demo has mixer tracks");
  if (song.mixer.size() < 2) return;
  song.mixer[1].slots[0].plugin = defaultPluginState("gl.reverb");
#ifdef GRIDLINE_CLAP_TESTPLUG
  const std::string clap = "clap:org.gridline.test.gain";
  const bool haveClap = host::hostedClass(clap) != nullptr;  // registered by testDisabledLoad
  if (haveClap) song.mixer[0].slots[1].plugin = defaultPluginState(clap);
#else
  const bool haveClap = false;
#endif
  host::report::Report r;
  std::string err;
  expect(host::report::measure(song, 2.0, 48000, r, err), ("report: measured (" + err + ")").c_str());
  const host::report::Row* reverb = nullptr;
  const host::report::Row* gain = nullptr;
  bool channelRow = false;
  for (const auto& x : r.rows) {
    if (x.type == "gl.reverb" && x.mixer == 1 && x.slot == 0) reverb = &x;
    if (x.type.rfind("clap:", 0) == 0 && x.mixer == 0 && x.slot == 1) gain = &x;
    channelRow = channelRow || (x.channel != kNoId && x.where.rfind("Channel: ", 0) == 0);
  }
  expect(channelRow, "report: instruments are listed with their channel");
  expect(reverb && reverb->format == "Gridline" && reverb->runs == host::report::Row::Inside && !reverb->hosted, "report: a built-in effect, inside Gridline");
  expect(reverb && reverb->cpuAvg >= 0 && reverb->cpuPeak >= reverb->cpuAvg, "report: CPU measured (peak at least the average)");
  expect(reverb && reverb->where.find("slot 1") != std::string::npos, "report: where (track and slot)");
  expect(r.seconds > 1.9 && r.seconds < 2.1, "report: two seconds measured");
  const std::string text = host::report::toText(r);
  expect(text.find("Delay to the output") != std::string::npos && text.find(reverb ? reverb->name : "?") != std::string::npos, "report: the text table");
  const Json j = host::report::toJson(r);
  const Json* rows = j.find("plugins");
  expect(rows && rows->array.size() == r.rows.size() && j.find("totalLatencySamples"), "report: the JSON");
  if (haveClap) {
    expect(gain && gain->format == "CLAP" && gain->hosted && gain->runs == host::report::Row::Inside, "report: a hosted plugin, its format, inside");
    const float quiet = gain ? gain->cpuAvg : -1;
    // The test plugin made slow: 3 ms of each call it gets (at least 28 % of one core).
    setFault("slow:3000");
    host::report::Report slow;
    expect(host::report::measure(song, 1.0, 48000, slow, err), "report: measured the slow one");
    setFault(nullptr);
    float slowAvg = -1, slowPeak = -1;
    for (const auto& x : slow.rows)
      if (x.type == clap) slowAvg = x.cpuAvg, slowPeak = x.cpuPeak;
    expect(slowAvg > 0.2f && slowAvg > quiet * 5, ("report: a slow plugin CPU shows (" + std::to_string(slowAvg) + ")").c_str());
    expect(slowPeak >= slowAvg, "report: its peak too");
  }
  // Health words (the app test runs a moved plugin in its own process for real).
  host::report::Row h;
  expect(host::report::healthText(h).empty(), "report: nothing happened, nothing said");
  h.crashes = 1;
  expect(host::report::healthText(h) == "Closed Gridline once in 90 days", "report: one crash, said plainly");
  h.crashes = 2;
  expect(host::report::healthText(h).find("2 times") != std::string::npos, "report: crashes counted");
  h.movedAuto = true;
  expect(host::report::healthText(h).find("own process") != std::string::npos, "report: moved after a crash");
  h.crashed = true;
  expect(host::report::healthText(h).find("ended") != std::string::npos, "report: its process ended");
}

// ---- S5: safe mode (T-S2, T-S5) ----
void testSafeMode() {
  namespace sm = host::safemode;
  expect(sm::shiftHeld(0x0001) && sm::shiftHeld(0x0002) && !sm::shiftHeld(0) && !sm::shiftHeld(0x0040) && !sm::shiftHeld(0x0100),
         "safe mode: Shift (left or right) and nothing else");
  using S = sm::Session;
  expect(sm::crashLoop({S{1, true, 5}, S{2, true, 40}}), "crash loop: two starts that died within a minute");
  expect(!sm::crashLoop({S{1, true, 5}}), "crash loop: one is not a loop");
  expect(!sm::crashLoop({S{1, true, 5}, S{2, false, -1}, S{3, true, 3}}), "crash loop: a good start between breaks it");
  expect(!sm::crashLoop({S{1, true, 5}, S{2, true, 61}}), "crash loop: one ran longer than a minute");
  expect(!sm::crashLoop({S{1, true, -1}, S{2, true, 5}}), "crash loop: an unknown uptime is no loop");
  expect(sm::crashLoop({S{1, true, 100}, S{2, true, 100}}, 120), "crash loop: the span is a parameter");
  // From the files: the session starts and the reports with their uptime.
  const fs::path dir = freshDir("safemode");
  sm::noteStart(dir.u8string(), 101);
  sm::noteStart(dir.u8string(), 102);
  sm::noteStart(dir.u8string(), 103);
  auto rep = [](const char* kind, int up) {
    return "GRIDLINE CRASH CODE 1\nkind: " + std::string(kind) + "\ntime: 2026-12-07T10:00:00Z\nuptime: " + std::to_string(up) + " s\nstack:\n";
  };
  writeText(dir / "crash-reports" / "crash-20261207-100000-102.txt", rep("crash", 12));
  writeText(dir / "crash-reports" / "freeze-20261207-100100-103.txt", rep("freeze", 20));
  std::vector<S> s = sm::recentSessions(dir.u8string());
  expect(s.size() == 3 && s[0].pid == 103 && s[0].died && s[0].uptime == 20 && s[1].pid == 102 && s[1].uptime == 12 && !s[2].died,
         "crash loop: sessions read newest first with their reports");
  expect(sm::crashLoop(s), "crash loop: found from the files");
  sm::noteStart(dir.u8string(), 104);  // this start went well (no report)
  expect(!sm::crashLoop(sm::recentSessions(dir.u8string())), "crash loop: a start that went well ends it");
  for (int p = 200; p < 220; ++p) sm::noteStart(dir.u8string(), p);
  expect(sm::recentSessions(dir.u8string()).size() == 8, "crash loop: the last eight starts are kept");
  std::error_code ec;
  fs::remove_all(dir, ec);
#ifdef GRIDLINE_CLAP_TESTPLUG
  // makeCore: off in safe mode, with the reason; known still (no stand-in), loads again after.
  const std::string clap = "clap:org.gridline.test.gain";
  if (host::hostedClass(clap)) {
    sm::set(true);
    expect(host::createHostedEffect(clap) == nullptr && host::lastError().find("safe mode") != std::string::npos, "safe mode: a plugin is not loaded, said why");
    expect(host::hostedClass(clap) != nullptr, "safe mode: still known (no stand-in takes its place)");
    sm::set(false);
    expect(host::createHostedEffect(clap) != nullptr, "safe mode: loads again outside it");
    // A project with the plugin (its own settings, parameters and a state no parameter explains) opened,
    // played and saved in safe mode: the file comes out byte for byte as it went in.
    Song song = makeDemoTrack();
    PluginState st = defaultPluginState(clap);
    st.data = "clap-state:K473-safe-mode-keeps-this-byte-for-byte:\x01\x02";
    if (!st.params.empty()) st.params[0] = 0.37f;  // (a stepped parameter would be snapped on any load)
    song.mixer[1].slots[2].plugin = st;
    song.channels[0].plugin = defaultPluginState("clap:org.gridline.test.synth");
    song.channels[0].plugin.data = "synth-state:keep";
    expect(!song.channels[0].plugin.params.empty(), "safe mode: (the test synth is known)");
    const std::string text1 = projectToText(song);
    sm::set(true);
    Song opened;
    expect(loadProjectText(text1, "", opened), "safe mode: the project opens");
    {
      ProgramBuilder b;
      b.setSampleRate(48000);
      const auto prog = b.build(opened);
      bool loaded = false;
      if (prog)
        for (const auto& m : prog->mixer)
          for (const auto& sl : m.slots) loaded = loaded || (sl.rt && sl.rt->fx && host::hostedInstance(sl.rt->fx.get()));
      expect(prog && !loaded, "safe mode: the program runs without the plugin");
    }
    const std::string text2 = projectToText(opened);
    sm::set(false);
    expect(text1 == text2, "safe mode: a slot that is not loaded saves byte for byte (the whole project file is identical)");
    expect(text2.find("K473-safe-mode-keeps-this-byte-for-byte") != std::string::npos && text2.find("synth-state:keep") != std::string::npos,
           "safe mode: the plugins' own states are in the saved file");
  }
#endif
}

}  // namespace

// S6: crashes in its own process (counted per session, never closing Gridline, nothing turned off by
// itself) and a plugin updated since it was moved (asked once per version).
void testRepeatAndUpdate() {
  const fs::path dir = freshDir("repeat");
  host::loadPluginPrefs(dir.u8string());
  health::load(dir.u8string());
  const std::string t = "clap:org.example.wobbly";
  expect(health::noteSandboxCrash(t, "Wobbly", "1.2", "") == 1 && !health::offerTurnOff(t), "repeat: one crash in its own process, nothing offered");
  expect(health::noteSandboxCrash(t, "Wobbly", "1.2", "") == 2 && !health::offerTurnOff(t), "repeat: two, nothing offered");
  expect(health::noteSandboxCrash(t, "Wobbly", "1.2", "") == 3 && health::offerTurnOff(t), "repeat: the third offers to turn it off");
  expect(!host::pluginDisabled(t), "repeat: nothing is turned off by itself");
  const health::Record r = health::record(t);
  int own = 0, closed = 0;
  for (const auto& e : r.events) own += e.kind == "sandbox-crash" && e.inOwnProcess, closed += e.kind == "crash";
  expect(own == 3 && closed == 0, "repeat: recorded as crashes in its own process, not as closing Gridline");
  expect(health::noteSandboxCrash("gl.synth", "Synth", "", "") == 0 && health::sessionCrashes("gl.synth") == 0 && !health::offerTurnOff("gl.synth"),
         "repeat: Gridline's own plugins are not counted");
  // Updated since it was moved.
  health::Record m;
  expect(!health::offerTryInside(m, "2.0"), "update: never moved, nothing to ask");
  m.movedSince = 1765000000;
  m.movedVersion = "1.0";
  expect(!health::offerTryInside(m, "1.0"), "update: the same version, nothing to ask");
  expect(!health::offerTryInside(m, ""), "update: no installed version known, nothing to ask");
  expect(health::offerTryInside(m, "1.1"), "update: another version installed: asked");
  m.updateAsked = "1.1";
  expect(!health::offerTryInside(m, "1.1"), "update: asked once for that version");
  expect(health::offerTryInside(m, "1.2"), "update: a newer one again");
  m.movedVersion.clear();
  expect(!health::offerTryInside(m, "1.2"), "update: moved without a known version: nothing to ask");
  // The asked version is kept with the record, and goes when the move is undone.
  health::noteMoved(t, "1.2", "process");
  health::noteUpdateAsked(t, "1.3");
  health::load(dir.u8string());
  expect(health::record(t).updateAsked == "1.3" && health::record(t).movedVersion == "1.2", "update: the asked version is saved");
  health::clearMoved(t);
  expect(health::record(t).updateAsked.empty(), "update: undoing the move clears it");
}

int main() {
  testScope();
  testThreads();
  testWords();
  testRead();
  testDecide();
  testReports();
  testPrefsFile();
  testDisabledLoad();
  testReport();
  testSafeMode();
  testRepeatAndUpdate();
  return finish();
}
