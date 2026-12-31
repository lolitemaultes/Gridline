// Gridline - the plugin report (K-473 S4). See PluginReport.h.
#include "PluginReport.h"
#include <algorithm>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <memory>
#include "../core/I18n.h"
#include "../core/PluginInfo.h"
#include "../core/Song.h"
#include "../engine/AudioEngine.h"
#include "../engine/Effects.h"
#include "../engine/Generators.h"
#include "HostedPlugins.h"
#include "PluginHealth.h"
#include "PluginPrefs.h"
#include "SafeMode.h"

namespace gl::host::report {

namespace {

std::string pluginName(const std::string& type) {
  if (const PluginInfo* info = findPlugin(type)) return info->name;
  return type;
}

// Format, where it runs and its health, from the running instance (null: built in) and the settings.
void describe(Row& r, HostedInstance* hi) {
  r.hosted = hi != nullptr;
  const std::shared_ptr<const HostedClass> cls = hostedClass(r.type);
  r.format = cls ? cls->formatLabel() : "Gridline";
  if (hi) {
    r.runs = hi->hostedClass().needsBridge32 ? Row::Bridge : hi->sandboxed() ? Row::OwnProcess : Row::Inside;
    r.crashed = hi->crashed();
    Backend::SandboxStats st;
    if (const Backend* b = hi->backend(); b && b->sandboxStats(st)) r.lateBlocks = static_cast<int>(st.missed);
    r.droppedChanges = static_cast<int>(std::min<uint64_t>(hi->droppedChanges(), INT32_MAX));
    if (const Backend* b = hi->backend(); b && !hi->crashed()) r.outChannels = b->mainOutputChannels();  // K-547 c-ii
  } else if (cls && cls->needsBridge32) {
    r.runs = Row::Bridge;
  }
  const PluginPrefs& prefs = pluginPrefs();
  r.movedAuto = prefs.autoSandbox.count(r.type) > 0;
  r.disabled = prefs.disabled.count(r.type) > 0;
  const health::Record rec = health::record(r.type);
  for (const auto& e : rec.events) r.crashes += e.kind == "crash";
}

std::string pct(float v) {
  if (v < 0) return "--";
  char b[32];
  std::snprintf(b, sizeof b, "%.1f%%", static_cast<double>(v) * 100.0);
  return b;
}

}  // namespace

const char* runsWord(Row::Runs r) {
  switch (r) {
    case Row::OwnProcess: return i18n::N_("Own process");
    case Row::Bridge: return i18n::N_("32-bit bridge");
    case Row::NotLoaded: return i18n::N_("Not loaded");
    default: return i18n::N_("Inside Gridline");
  }
}

std::string healthText(const Row& r) {
  char b[160];
  if (r.crashed) return i18n::tr("Stopped: its process ended");
  if (r.runs == Row::NotLoaded) {
    if (r.disabled) return i18n::tr("Turned off after a crash");
    if (safemode::on() && r.hosted) return i18n::tr("Off in safe mode");
  }
  if (r.movedAuto) return i18n::tr("Moved to its own process after a crash");
  if (r.crashes > 0) {
    if (r.crashes == 1) return i18n::tr("Closed Gridline once in 90 days");
    std::snprintf(b, sizeof b, "%s", i18n::plural(r.crashes, "Closed Gridline %d time in 90 days", "Closed Gridline %d times in 90 days").c_str());
    return b;
  }
  if (r.lateBlocks > 0) {  // K-473 S3
    if (r.lateBlocks == 1) return i18n::tr("Too slow once: silent for one block");
    std::snprintf(b, sizeof b, "%s", i18n::plural(r.lateBlocks, "Too slow %d time: silent for that block", "Too slow %d times: silent for those blocks").c_str());
    return b;
  }
  if (r.droppedChanges > 0)  // K-546 fix 7
    return i18n::plural(r.droppedChanges, "Refused %d parameter change: it was lost", "Refused %d parameter changes: they were lost");
  if (r.monoOutput()) return i18n::tr("Mono output: both sides play the same");  // K-547 c-ii
  return {};
}

Report collect(const Song& song, const Program& prog, double sampleRate) {
  Report out;
  out.sampleRate = sampleRate > 0 ? sampleRate : 48000;
  out.pdc = prog.pdc;
  out.totalLatency = std::max(0, prog.outputLatency);
  for (const auto& c : prog.channels) {
    if (!c.rt || !c.rt->gen || c.plugin.type.empty()) continue;
    Row r;
    r.type = c.plugin.type;
    r.name = pluginName(r.type);
    r.channel = c.id;
    const Channel* ch = song.channel(c.id);
    r.where = std::string(i18n::tr("Channel")) + ": " + (ch ? ch->name : r.name);
    HostedInstance* hi = hostedInstance(c.rt->gen.get());
    describe(r, hi);
    r.latency = hi ? hi->totalLatency() : std::max(0, c.rt->gen->latencyFor(c.plugin, out.sampleRate));
    r.counter = &c.rt->cpu;
    out.rows.push_back(std::move(r));
  }
  for (const auto& m : prog.mixer) {
    const int mi = song.mixerIndex(m.id);
    if (mi < 0) continue;
    for (size_t k = 0; k < m.slots.size(); ++k) {
      const ProgSlot& s = m.slots[k];
      if (!s.rt || !s.rt->fx || s.plugin.type.empty()) continue;
      Row r;
      r.type = s.plugin.type;
      r.name = pluginName(r.type);
      r.mixer = mi;
      r.slot = static_cast<int>(k);
      char b[64];
      std::snprintf(b, sizeof b, i18n::tr("slot %d"), static_cast<int>(k) + 1);
      r.where = mixerTrackName(song, static_cast<size_t>(mi)) + " \xE2\x80\xBA " + b;
      HostedInstance* hi = hostedInstance(s.rt->fx.get());
      describe(r, hi);
      r.latency = std::max(0, s.latency);
      r.counter = &s.rt->cpu;
      out.rows.push_back(std::move(r));
    }
  }
  // The project's plugins that do not run (safe mode, turned off, not installed): listed, not loaded.
  auto running = [&](ObjectId ch, int mi, int slot) {
    for (const Row& r : out.rows)
      if (r.channel == ch && r.mixer == mi && r.slot == slot) return true;
    return false;
  };
  auto notLoaded = [&](const std::string& type, std::string where, ObjectId ch, int mi, int slot) {
    Row r;
    r.type = type;
    r.name = pluginName(type);
    r.where = std::move(where);
    r.channel = ch, r.mixer = mi, r.slot = slot;
    describe(r, nullptr);
    r.hosted = hostedClass(type) != nullptr || type.rfind("gl.", 0) != 0;
    r.runs = Row::NotLoaded;
    out.rows.push_back(std::move(r));
  };
  for (const auto& c : song.channels)
    if (!c.plugin.type.empty() && !running(c.id, -1, -1)) notLoaded(c.plugin.type, std::string(i18n::tr("Channel")) + ": " + c.name, c.id, -1, -1);
  for (size_t mi = 0; mi < song.mixer.size(); ++mi)
    for (size_t k = 0; k < song.mixer[mi].slots.size(); ++k) {
      const auto& sl = song.mixer[mi].slots[k];
      if (sl.plugin.type.empty() || running(kNoId, static_cast<int>(mi), static_cast<int>(k))) continue;
      char b[64];
      std::snprintf(b, sizeof b, i18n::tr("slot %d"), static_cast<int>(k) + 1);
      notLoaded(sl.plugin.type, mixerTrackName(song, mi) + " \xE2\x80\xBA " + b, kNoId, static_cast<int>(mi), static_cast<int>(k));
    }
  return out;
}

std::string toText(const Report& r) {
  size_t wName = 6, wWhere = 5, wFmt = 6, wRuns = 7;
  for (const Row& x : r.rows) {
    wName = std::max(wName, x.name.size());
    wWhere = std::max(wWhere, x.where.size());
    wFmt = std::max(wFmt, x.format.size());
    wRuns = std::max(wRuns, std::string(i18n::tr(runsWord(x.runs))).size());
  }
  wName = std::min<size_t>(wName, 40), wWhere = std::min<size_t>(wWhere, 44);
  std::string t;
  char b[512];
  std::snprintf(b, sizeof b, "%-*s  %-*s  %-*s  %-*s  %8s  %8s  %9s  %8s  %s\n", static_cast<int>(wName), i18n::tr("Plugin"), static_cast<int>(wWhere),
                i18n::tr("Where"), static_cast<int>(wFmt), i18n::tr("Format"), static_cast<int>(wRuns), i18n::tr("Runs in"), i18n::tr("CPU"),
                i18n::tr("Peak"), i18n::tr("Latency"), "ms", i18n::tr("Health"));
  t += b;
  for (const Row& x : r.rows) {
    std::snprintf(b, sizeof b, "%-*.*s  %-*.*s  %-*s  %-*s  %8s  %8s  %9d  %8.2f  %s\n", static_cast<int>(wName), static_cast<int>(wName), x.name.c_str(),
                  static_cast<int>(wWhere), static_cast<int>(wWhere), x.where.c_str(), static_cast<int>(wFmt), x.format.c_str(), static_cast<int>(wRuns),
                  i18n::tr(runsWord(x.runs)), pct(x.cpuAvg).c_str(), pct(x.cpuPeak).c_str(), x.latency, 1000.0 * x.latency / r.sampleRate,
                  healthText(x).c_str());
    t += b;
  }
  const std::string delay = i18n::pluralf(r.totalLatency, "Delay to the output: %d sample (%.1f ms) at %.0f Hz, compensation %s.",
                                          "Delay to the output: %d samples (%.1f ms) at %.0f Hz, compensation %s.", r.totalLatency, 1000.0 * r.totalLatency / r.sampleRate,
                                          r.sampleRate, r.pdc ? i18n::tr("on") : i18n::tr("off"));
  std::snprintf(b, sizeof b, "%s %s", i18n::plural(static_cast<long>(r.rows.size()), "%d plugin.", "%d plugins.").c_str(), delay.c_str());
  t += b;
  t += "\n";
  return t;
}

std::vector<std::string> monoInstruments(const Song& song, const Program& prog, const std::vector<ObjectId>& channels) {
  std::vector<std::string> out;
  const Report r = collect(song, prog, 48000);
  for (const Row& x : r.rows)
    if (x.channel != kNoId && x.monoOutput() && std::find(channels.begin(), channels.end(), x.channel) != channels.end()) {
      const Channel* ch = song.channel(x.channel);
      out.push_back(ch ? ch->name : x.name);
    }
  return out;
}

Json toJson(const Report& r) {
  auto num = [](double v) { return Json::makeNumber(std::round(v * 10000.0) / 10000.0); };
  auto boolean = [](bool v) {
    Json j;
    j.type = Json::Type::Bool;
    j.boolean = v;
    return j;
  };
  Json o = Json::makeObject();
  o.object["sampleRate"] = num(r.sampleRate);
  o.object["delayCompensation"] = boolean(r.pdc);
  o.object["totalLatencySamples"] = num(r.totalLatency);
  o.object["totalLatencyMs"] = num(1000.0 * r.totalLatency / r.sampleRate);
  if (r.seconds > 0) o.object["secondsMeasured"] = num(r.seconds);
  Json rows = Json::makeArray();
  for (const Row& x : r.rows) {
    Json j = Json::makeObject();
    j.object["type"] = Json::makeString(x.type);
    j.object["name"] = Json::makeString(x.name);
    j.object["format"] = Json::makeString(x.format);
    j.object["where"] = Json::makeString(x.where);
    if (x.mixer >= 0) {
      j.object["mixer"] = num(x.mixer);
      j.object["slot"] = num(x.slot + 1);
    }
    j.object["runsIn"] = Json::makeString(x.runs == Row::OwnProcess ? "own process" : x.runs == Row::Bridge ? "32-bit bridge" : x.runs == Row::NotLoaded ? "not loaded" : "inside");
    j.object["hosted"] = boolean(x.hosted);
    if (x.cpuAvg >= 0) j.object["cpuAverage"] = num(x.cpuAvg);
    if (x.cpuPeak >= 0) j.object["cpuPeak"] = num(x.cpuPeak);
    j.object["latencySamples"] = num(x.latency);
    j.object["latencyMs"] = num(1000.0 * x.latency / r.sampleRate);
    j.object["crashed"] = boolean(x.crashed);
    j.object["movedAfterCrash"] = boolean(x.movedAuto);
    j.object["crashesIn90Days"] = num(x.crashes);
    j.object["lateBlocks"] = num(x.lateBlocks);
    j.object["droppedChanges"] = num(x.droppedChanges);
    if (x.outChannels > 0) j.object["outputChannels"] = num(x.outChannels);
    rows.array.push_back(std::move(j));
  }
  o.object["plugins"] = std::move(rows);
  return o;
}

bool measure(const Song& song, double seconds, double sampleRate, Report& out, std::string& err) {
  ProgramBuilder builder;
  builder.setSampleRate(sampleRate);
  std::shared_ptr<const Program> prog;
  {
    const OfflineBuildScope offlineBuild;  // hosted plugins report the latency they render with
    prog = builder.build(song);
  }
  if (!prog) {
    err = "the project could not be built";
    return false;
  }
  out = collect(song, *prog, sampleRate);
  const auto engine = std::make_unique<AudioEngine>(sampleRate);
  AudioEngine& eng = *engine;
  eng.setProgram(prog);
  eng.setLooping(prog->songEnd <= 0);
  eng.setOffline(true);
  eng.setFixedBlock(AudioEngine::kOfflineBlock);
  if (prog->songEnd > 0) {
    eng.setMode(PlayMode::Song);
  } else {
    if (song.patterns.empty()) {
      err = "the project plays nothing (no clips, no patterns)";
      return false;
    }
    eng.setMode(PlayMode::Pattern);
    eng.setPattern(song.patterns.front().id);
  }
  eng.setThreads(1);  // one thread: each reading is the plugin's own time
  eng.setProfiling(true);
  eng.play();
  const int bs = AudioEngine::kOfflineBlock;
  const int64_t total = std::max<int64_t>(bs, static_cast<int64_t>(seconds * sampleRate));
  std::vector<float> L(static_cast<size_t>(bs)), R(static_cast<size_t>(bs));
  const size_t n = out.rows.size();
  std::vector<uint64_t> start(n), last(n);
  std::vector<double> peak(n, 0.0);
  for (size_t i = 0; i < n; ++i) start[i] = last[i] = out.rows[i].counter ? out.rows[i].counter->load() : 0;
  const double blockNs = 1e9 * bs / sampleRate;
  int64_t done = 0;
  for (; done < total; done += bs) {
    eng.process(L.data(), R.data(), bs);
    for (size_t i = 0; i < n; ++i) {
      if (!out.rows[i].counter) continue;
      const uint64_t v = out.rows[i].counter->load();
      if (v >= last[i]) peak[i] = std::max(peak[i], static_cast<double>(v - last[i]) / blockNs);
      last[i] = v;
    }
  }
  const double ns = 1e9 * static_cast<double>(done) / sampleRate;
  for (size_t i = 0; i < n; ++i) {
    Row& r = out.rows[i];
    if (!r.counter) continue;
    r.cpuAvg = last[i] >= start[i] ? static_cast<float>(static_cast<double>(last[i] - start[i]) / ns) : 0.0f;
    r.cpuPeak = static_cast<float>(peak[i]);
  }
  for (Row& r : out.rows) r.counter = nullptr;  // the program goes away with this function
  out.seconds = static_cast<double>(done) / sampleRate;
  return true;
}

}  // namespace gl::host::report
