// Gridline - K-478 B5/B6: when and where the library listens to its sounds. Whatever stops it, every file is listed and
// found by its name; what was not heard waits and is heard by a later pass. Rebuild forgets what was heard, not the tags.
#include "../../src/core/BrowserIndex.h"
#include "../../src/core/PowerSource.h"
#include "../../src/core/WavWriter.h"
#include "../Check.h"
#include "../Hermetic.h"
#include "k478_corpus.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

using namespace gl;
using browse::Index;
namespace fs = std::filesystem;

namespace {
const fs::path kDir = fs::temp_directory_path() / "gridline_k478_listen";

void sound(const std::string& name, int seed) {
  const k478::Item it = k478::kick(seed);
  AudioBuffer b(1, it.L.size());
  for (size_t i = 0; i < it.L.size(); ++i) b.at(0, i) = it.L[i];
  const fs::path p = kDir / "lib" / name;
  fs::create_directories(p.parent_path());
  writeWav(p.string(), b, static_cast<int>(k478::kSr), 16);
}
size_t heard(const Index& ix) { return ix.status().analysed; }

void testPass() {
  sound("One/a.wav", 1), sound("One/b.wav", 2), sound("Two/c.wav", 3), sound("Two/Deep/d.wav", 4);
  Index ix;
  ix.setRoots({{(kDir / "lib").string(), true}});
  std::atomic<bool> plugged{false};
  std::atomic<int> asked{0};
  Index::Listening l;
  l.mayUsePower = [&] { ++asked; return plugged.load(); };
  ix.setListening(l);
  ix.start(), ix.waitIdle();
  Index::Status st = ix.status();
  expect(st.audio == 4 && heard(ix) == 0 && st.waiting == 4 && st.onBattery && !st.off, "on battery: every sound is listed, none is listened to, and the status says why");
  expect(ix.search(browse::parseQuery("d.wav")).size() == 1 && !ix.busy(), "on battery: a sound is found by its name, and the pass ends");
  expect(asked.load() == 1, "on battery: asked once");
  expect(ix.pending() == ix.done(), "on battery: no progress left standing");
  plugged = true;
  ix.start(), ix.waitIdle();
  st = ix.status();
  expect(heard(ix) == 4 && st.waiting == 0 && !st.onBattery, "plugged in: the next pass hears them all");

  l = {};
  l.on = false;
  sound("One/new.wav", 5);
  ix.setListening(l);
  ix.start(), ix.waitIdle();
  st = ix.status();
  expect(st.audio == 5 && heard(ix) == 4 && st.waiting == 1 && st.off, "off: a new sound is only listed; what was heard stays");

  l.on = true;
  l.quiet.hide((kDir / "lib" / "Two").string());
  sound("Two/Deep/e.wav", 6);
  ix.setListening(l);
  ix.start(), ix.waitIdle();
  st = ix.status();
  expect(st.audio == 6 && heard(ix) == 5 && st.waiting == 0 && st.quiet == 1, "a folder kept out: the sounds in and below it are only listed, and nothing waits");

  ix.setTags((kDir / "lib/One/a.wav").string(), {"mine"});
  ix.rebuild(), ix.waitIdle();
  st = ix.status();
  browse::FileMeta m;
  expect(st.audio == 6 && heard(ix) == 3 && st.quiet == 3, "rebuild: everything is listed and heard anew, the folder kept out stays out");
  expect(ix.lookup((kDir / "lib/One/a.wav").string(), m) && m.tags == std::vector<std::string>{"mine"} && m.hasLike, "rebuild: a sound's own tags stay");
  bool own = true;
  for (const auto& e : fs::recursive_directory_iterator(kDir / "lib")) own = own && (e.is_directory() || e.path().extension() == ".wav");
  expect(own, "nothing is written into the sample folders");
}

void testPower() {
  const fs::path d = kDir / "power";
  const auto say = [&](const std::string& item, const std::string& what, const std::string& value) {
    fs::create_directories(d / item);
    std::ofstream(d / item / what) << value << "\n";
  };
  const auto battery = [&] { return platform::onBatteryFrom(d.string()); };
  expect(!battery(), "power: nothing known, not on battery");
  say("hid0", "type", "Battery"), say("hid0", "scope", "Device"), say("hid0", "status", "Discharging");
  expect(!battery(), "power: a mouse's battery is not the computer's");
  say("BAT0", "type", "Battery"), say("BAT0", "status", "Discharging");
  expect(battery(), "power: a draining battery");
  say("AC", "type", "Mains"), say("AC", "online", "0");
  expect(battery(), "power: the plug is out");
  say("AC", "online", "1");
  expect(!battery(), "power: the plug is in, though the battery still drains");
  say("AC", "online", "0"), say("ucsi", "type", "USB"), say("ucsi", "online", "1");
  expect(!battery(), "power: charged over USB");
  say("ucsi", "online", "0"), say("BAT0", "status", "Not charging");
  expect(!battery(), "power: a full battery that does not drain");
  (void)platform::onBattery();  // (whatever this computer says: it does not crash)
}

// B2: "More like this" on a sound that was never analysed must not hold the window: an hour of sound.
void testLongFile() {
  const fs::path f = kDir / "long" / "mix.wav", g = kDir / "long" / "kick.wav";
  fs::create_directories(f.parent_path());
  AudioBuffer kick(2, 8000);
  for (size_t i = 0; i < 8000; ++i) kick.at(0, i) = kick.at(1, i) = 0.7f * std::exp(-static_cast<float>(i) * 0.002f) * std::sin(static_cast<float>(i) * 0.05f);
  expect(writeWav(g.string(), kick, 8000, 16), "long: a short sound is written");
  {
    AudioBuffer hour(1, 8000u * 3600u);
    for (size_t i = 0; i < hour.frames; ++i) hour.at(0, i) = kick.at(0, i % 4000);
    expect(writeWav(f.string(), hour, 8000, 16), "long: an hour of sound is written");
  }
  browse::Index ix;
  browse::FileMeta m;
  const auto t0 = std::chrono::steady_clock::now();
  const auto ms = [&] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); };
  ix.analyseSoon(f.string());
  const double held = ms();
  const bool now = ix.analysing(f.string());
  expect(held < 100, ("long: asking for an hour of sound returns at once (" + std::to_string(held) + " ms)").c_str());
  expect(now && !ix.lookup(f.string(), m), "long: it says that it is being analysed until it is there");
  ix.analyseSoon("nothing.wav"), ix.analyseSoon(g.string());  // (the second takes the first one's place)
  expect(ms() < 200 && !ix.analysing("nothing.wav") && ix.analysing(g.string()), "long: a second request waits, the latest one counts");
  while (ix.analysing(g.string()) && ms() < 120000) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  std::printf("# an hour of sound: %.0f ms on the index's thread\n", ms());
  expect(ix.lookup(f.string(), m) && m.hasLike && std::fabs(m.seconds - 3600) < 1 && !ix.analysing(f.string()), "long: then it is known");
  expect(ix.lookup(g.string(), m) && m.hasLike && !ix.lookup("nothing.wav", m), "long: and the one after it");
}
}  // namespace

int main() {
  gl::test::hermeticTestEnv("k478_listen");
  fs::remove_all(kDir);
  testPass();
  testPower();
  testLongFile();
  fs::remove_all(kDir);
  return finish();
}
