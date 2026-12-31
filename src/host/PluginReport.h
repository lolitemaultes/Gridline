// Gridline - the plugin report (K-473 S4): every plugin a project runs, where it runs (inside
// Gridline, in its own process, through the 32-bit bridge), what it costs (CPU, average and peak, as
// a share of one core's real time) and the delay it adds (samples and ms), with its crash history.
// One model for three readers: the Performance window's Plugins tab, `gridline plugin-report` and the
// MCP tool plugin_report.
#pragma once
#include <string>
#include <vector>
#include "../core/Json.h"
#include "../engine/Program.h"

namespace gl {
struct Song;
namespace host::report {

struct Row {
  std::string type, name;
  std::string format;  // "Gridline", "VST3", "CLAP", "VST2", "AU", "LV2"
  std::string where;   // "Channel: Kick", "Insert 3 (Drums) > slot 1", "Master > slot 2"
  ObjectId channel = kNoId;  // an instrument: its channel
  int mixer = -1, slot = -1;  // an effect: its mixer track and slot (0-based)
  bool hosted = false;
  enum Runs : int { Inside, OwnProcess, Bridge, NotLoaded } runs = Inside;  // NotLoaded: a placeholder (safe mode, turned off, missing)
  bool crashed = false;    // its own process ended (it is silent until reloaded)
  bool movedAuto = false;  // moved to its own process after it closed Gridline
  bool disabled = false;   // turned off after a crash
  int crashes = 0;         // times it closed Gridline in the last 90 days (the health record)
  int lateBlocks = 0;      // K-473 S3: blocks its own process answered too late (it was silent for them)
  int droppedChanges = 0;  // K-546 fix 7: parameter changes it took in no block (lost)
  int latency = 0;         // samples it adds (the engine compensates them)
  int outChannels = 0;     // K-547 c-ii: channels of its main output as the plugin set it up (0: not hosted or not loaded)
  bool monoOutput() const { return hosted && runs != NotLoaded && outChannels == 1; }
  float cpuAvg = -1, cpuPeak = -1;  // share of one core's real time; < 0: not measured
  const CpuStat* counter = nullptr;  // (the counter the readings come from; not in the text or JSON)
};

struct Report {
  double sampleRate = 48000;
  bool pdc = true;
  int totalLatency = 0;     // samples from the transport to the master output
  double seconds = 0;       // audio measured (the CLI), 0: live readings
  std::vector<Row> rows;    // instruments in channel order, then effects by mixer track and slot
};

// The rows of a built program: names, places, formats, where they run, latency, health. No CPU.
Report collect(const Song& song, const Program& prog, double sampleRate);
// Words for a row's place to run and its health ("" when nothing happened).
const char* runsWord(Row::Runs r);
std::string healthText(const Row& r);
// K-547 c-ii: the names of the hosted instruments among `channels` whose main output is one channel in the
// running program (their sound reaches both sides of the mixer the same: a render of them is "stereo,
// both sides identical"). Empty when none.
std::vector<std::string> monoInstruments(const Song& song, const Program& prog, const std::vector<ObjectId>& channels);
// Plain text (aligned columns) and JSON.
std::string toText(const Report& r);
Json toJson(const Report& r);
// Renders `seconds` of the song offline with the engine's per-object CPU counters on (one thread,
// fixed blocks) and fills the CPU columns: average over the whole render, peak of any block.
// False + err when the song plays nothing.
bool measure(const Song& song, double seconds, double sampleRate, Report& out, std::string& err);

}  // namespace host::report
}  // namespace gl
