// Gridline - K-472 V7: recording spill (core/RecordSpill.h). A take's file grows spill by spill and reads back
// sample-exact up to its last spill (also when the crash came between the frames and the header); 24 / 16-bit files
// hold what Stop's writer would; the worker spills, counts whole spills and removes or keeps the files; a full disk
// (the fault switch, a quota) or too little free space stops it for good with one reason; the versions store's size
// never counts a recording in progress (its thinning would otherwise delete versions for it); and the cost of a spill
// on the interface thread for 16 tracks at 48 kHz, 24-bit.
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
#if defined(_WIN32)
#include <windows.h>
#include <winioctl.h>
#else
#include <csignal>
#include <sys/resource.h>
#include <time.h>
#endif
#include "Check.h"
#include "OtherProcess.h"
#include "core/Platform.h"
#include "core/Crash.h"
#include "core/Project.h"
#include "core/RecordSpill.h"
#include "core/Versions.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

void expect(bool ok, const std::string& name) { ::expect(ok, name.c_str()); }

// A file whose holes take no room (Windows: marked so; elsewhere the file system does it by itself, or not at all).
void allowHoles([[maybe_unused]] const fs::path& file) {
#if defined(_WIN32)
  if (HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr); h != INVALID_HANDLE_VALUE) {
    DWORD got = 0;
    DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &got, nullptr);
    CloseHandle(h);
  }
#endif
}

// Can `dir` hold a file of `bytes` bytes that is nearly all holes? Tried with a plain file, not through Gridline's code
// (NetBSD's /tmp in memory cannot: no space for the holes, and a largest file size under 4 GB).
bool holdsLongFile(const fs::path& dir, int64_t bytes, std::string& why) {
  std::error_code ec;
  fs::create_directories(dir, ec);
  const fs::path file = dir / "holes";
  { std::ofstream make(file, std::ios::binary); }
  allowHoles(file);
  bool ok = false;
  {
    std::fstream f(file, std::ios::binary | std::ios::in | std::ios::out);
    errno = 0;
    ok = static_cast<bool>(f.seekp(static_cast<std::streamoff>(bytes - 4))) && static_cast<bool>(f.write("end.", 4)) && static_cast<bool>(f.flush());
    if (!ok) why = dir.u8string() + ": " + std::strerror(errno);
  }
  ok = ok && static_cast<int64_t>(fs::file_size(file, ec)) == bytes;
  fs::remove(file, ec);
  return ok;
}

std::vector<float> wave(int64_t n, int64_t from, double f, float amp) {
  std::vector<float> v(static_cast<size_t>(n));
  for (int64_t i = 0; i < n; ++i) v[static_cast<size_t>(i)] = amp * static_cast<float>(std::sin(0.001 * f * static_cast<double>(from + i)));
  return v;
}

bool same(const std::vector<float>& a, const std::vector<float>& b) {
  return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}

void append(std::vector<float>& to, const std::vector<float>& v) { to.insert(to.end(), v.begin(), v.end()); }

recspill::TakeInfo info(int channels, int bits) {
  recspill::TakeInfo t;
  t.mixer = 42;
  t.startTick = 384.25;
  t.pass = 1;
  t.channels = channels;
  t.sampleRate = 48000;
  t.bits = bits;
  t.name = "Lead vocal = take";
  return t;
}

// The calling thread's CPU time, in seconds. A frame's cost is measured this way: wall time also counts the time the
// thread waited while descheduled (another process, or the spill worker holding a lock the scheduler put to sleep),
// which a busy test machine adds at random and the interface's own work does not cost.
double threadCpuSeconds() {
#if defined(_WIN32)
  // K-772: GetThreadTimes moves in the scheduler's ticks of 15.6 ms, too coarse for a bound of 4 ms. The thread's cycle
  // counter is exact; its rate is measured once: the most cycles a busy 5 ms had (one that was descheduled has fewer).
  const auto cycles = [] {
    ULONG64 n = 0;
    QueryThreadCycleTime(GetCurrentThread(), &n);
    return static_cast<double>(n);
  };
  static const double perSecond = [&] {
    double most = 1;
    for (int i = 0; i < 20; ++i) {
      const auto t0 = std::chrono::steady_clock::now();
      const double c0 = cycles();
      double wall = 0;
      while (wall < 0.005) wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      most = std::max(most, (cycles() - c0) / wall);
    }
    return most;
  }();
  return cycles() / perSecond;
#else
  timespec ts{};
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
  return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
#endif
}

// One interface frame's cost: wall time (printed, for information) and the thread's CPU time (what the 4 ms bound checks).
struct FrameCost {
  double wall = 0, cpu = 0;
};
template <class F>
FrameCost measureFrame(F&& frame) {
  const auto w0 = std::chrono::steady_clock::now();
  const double c0 = threadCpuSeconds();
  frame();
  FrameCost c;
  c.cpu = threadCpuSeconds() - c0;
  c.wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - w0).count();
  return c;
}
constexpr double kFrameBudget = 0.004;
bool overBudget(const FrameCost& c) { return c.cpu >= kFrameBudget; }

int64_t fileBytes(const fs::path& p) {
  std::error_code ec;
  return static_cast<int64_t>(fs::file_size(p, ec));
}

}  // namespace

int main(int argc, char** argv) {
  if (testproc::waitIfOther()) return 0;
  // --perf: only the interface-cost check, run on its own (k538_record_spill_perf, RUN_SERIAL: a timing bound must not
  // share the machine with other tests); without it, everything else.
  const bool perfOnly = argc > 1 && std::string(argv[1]) == "--perf";
  // The tests that start a spill must not depend on this machine's free space (a disk a little under the 5 % floor
  // refused every spill): a stand-in reading with room to spare, except where the floor itself is tested.
  constexpr int64_t kHostGB = int64_t{1} << 30;
  const auto plenty = [](const std::string&) { return recspill::Space{500 * kHostGB, 1000 * kHostGB}; };
  recspill::setSpaceProbeForTests(plenty);
  const fs::path base = fs::temp_directory_path() / ("k538_record_spill_" + std::to_string(static_cast<long>(platform::processId())));
  std::error_code ec;
  fs::remove_all(base, ec);
  fs::create_directories(base, ec);

  const std::string sid = "1800000000-4242";  // (the worker section's session; the perf spill names its folder after it)
  if (!perfOnly) {
    // ---- the versions store never counts a recording in progress
    {
      const fs::path store = base / "versions" / "ffeeddccbbaa0099";
      fs::create_directories(store / "v", ec);
      std::ofstream(store / "v" / "a.gridline") << std::string(1000, 'x');
      fs::create_directories(store / "recording" / "1-2", ec);
      std::ofstream(store / "recording" / "1-2" / "1-0.wav") << std::string(500000, 'w');
      const int64_t b = versions::Store(store.u8string()).bytes();
      std::printf("# store bytes %lld\n", static_cast<long long>(b));
      expect(b == 1000, "a store's size leaves out its recording folder (thinning never deletes versions for a take)");
      expect(versions::rootBytes((base / "versions").u8string()) == 1000, "so does the whole versions folder's");
      // V7 follow-up 2: "Delete all versions" never removes a recording (in progress, or kept after a crash).
      expect(versions::Store(store.u8string()).removeAll(), "delete all versions");
      expect(!fs::exists(store / "v") && fs::exists(store / "recording" / "1-2" / "1-0.wav"), "deleting all versions keeps the recording folder");
      fs::remove_all(store / "recording", ec);
      expect(versions::Store(store.u8string()).removeAll() && !fs::exists(store), "with no recording the whole store goes");
    }

    // ---- info
    {
      recspill::TakeInfo t = info(1, 24), u;
      t.punchIn = true, t.punchInTick = 768, t.padBefore = 120, t.done = true;
      expect(recspill::parseInfo(recspill::infoText(t), u) && u.mixer == 42 && u.startTick == 384.25 && u.pass == 1 && u.channels == 1 &&
                 u.bits == 24 && u.sampleRate == 48000 && u.name == "Lead vocal = take" && u.punchIn && u.punchInTick == 768 &&
                 u.padBefore == 120 && u.done,
             "a take's info reads back whole (a name with '=' too)");
      expect(!recspill::parseInfo("mixer=1\n", u) && !recspill::parseInfo("gridline-recording-take 1\nmixer=1\nbits=12\n", u),
             "a foreign or damaged info is refused");
    }

    // ---- a take's file, 32-bit stereo: sample-exact, spill by spill
    {
      const fs::path wav = base / "f32" / "1-0.wav";
      fs::create_directories(wav.parent_path(), ec);
      recspill::TakeFile tf;
      int e = 0;
      std::string err;
      expect(tf.create(wav.u8string(), info(2, 32), &e, &err), "a take's file is made");
      expect(fileBytes(wav) == 44 && fs::exists(recspill::infoPathOf(wav.u8string())), "with no frames yet and its info beside it");
      bool noTemp = true;
      for (const auto& d : fs::directory_iterator(wav.parent_path())) noTemp = noTemp && d.path().u8string().find(".tmp.") == std::string::npos;
      expect(noTemp, "its temp name is gone after the rename");
      std::vector<float> L, R;
      uint64_t h = recspill::kHashSeed;
      for (int k = 0; k < 3; ++k) {
        const std::vector<float> l = wave(4800 + k, static_cast<int64_t>(L.size()), 3.0, 0.5f), r = wave(4800 + k, static_cast<int64_t>(L.size()), 5.0, -0.25f);
        expect(tf.append(l.data(), r.data(), static_cast<int64_t>(l.size()), &e, &err), "spill " + std::to_string(k) + " written");
        h = recspill::hashFrames(l.data(), r.data(), static_cast<int64_t>(l.size()), 2, h);
        append(L, l), append(R, r);
      }
      tf.close();
      const auto back = recspill::readFolder(wav.parent_path().u8string());
      expect(back.size() == 1 && same(back[0].L, L) && same(back[0].R, R), "the take reads back sample-exact");
      expect(back.size() == 1 && recspill::hashFrames(back[0].L.data(), back[0].R.data(), back[0].frames(), 2, recspill::kHashSeed) == h,
             "and hashes as the frames fed");
      // A crash after the frames reached the disk, before the header counted them: the take ends at the last spill.
      {
        std::ofstream out(wav, std::ios::binary | std::ios::app);
        out << std::string(8 * 999, '\x7f');
      }
      const auto cut = recspill::readFolder(wav.parent_path().u8string());
      expect(cut.size() == 1 && same(cut[0].L, L) && same(cut[0].R, R), "frames past the header's count are left out (the last spill)");
    }

    // ---- 24 and 16-bit mono: what Stop's writer holds
    for (int bits : {24, 16}) {
      const fs::path dir = base / ("pcm" + std::to_string(bits));
      fs::create_directories(dir, ec);
      recspill::TakeFile tf;
      int e = 0;
      expect(tf.create((dir / "1-3.wav").u8string(), info(1, bits), &e, nullptr), std::to_string(bits) + "-bit take made");
      std::vector<float> l = wave(5000, 0, 2.0, 0.9f);
      l[10] = 1.5f, l[11] = -1.5f;  // clipped, as Stop clips
      expect(tf.append(l.data(), nullptr, 5000, &e, nullptr), std::to_string(bits) + "-bit frames written");
      tf.close();
      expect(fileBytes(dir / "1-3.wav") == 44 + 5000 * (bits / 8), std::to_string(bits) + "-bit mono size");
      const auto back = recspill::readFolder(dir.u8string());
      bool exact = back.size() == 1 && back[0].R.empty() && back[0].frames() == 5000;
      const double full = static_cast<double>(1 << (bits - 1));
      for (int64_t i = 0; exact && i < 5000; ++i) {
        const double q = std::clamp(std::nearbyint(static_cast<double>(l[static_cast<size_t>(i)]) * full), -full, full - 1);
        exact = back[0].L[static_cast<size_t>(i)] == static_cast<float>(q / full);
      }
      expect(exact, std::to_string(bits) + "-bit samples are Stop's rounding, exactly");
    }

    // ---- the worker: batches, hashes, finish
    const fs::path cfg = base / "cfg" / "recovery";
    fs::create_directories(cfg, ec);
    const fs::path dir = base / "versions" / "00112233aabbccdd" / "recording" / sid;
    const std::string pointer = (cfg / (sid + ".recording")).u8string();
    fs::create_directories(base / "versions" / "00112233aabbccdd" / "v", ec);
    std::ofstream(base / "versions" / "00112233aabbccdd" / "v" / "a.gridline") << "version";
    {
      recspill::Spiller sp;
      std::string why;
      sp.setHashing(true);
      const bool started = sp.start(dir.u8string(), pointer, "/songs/My song.gridline", 1, 1000000, &why);  // (before the name reads why)
      expect(started, "a spill starts (" + why + ")");
      recspill::Pointer pt;
      expect(recspill::readPointer(pointer, pt) && pt.dir == dir.u8string() && pt.project == "/songs/My song.gridline",
             "its pointer names the folder and the project");
      std::vector<float> L0, R0, L1;
      for (int k = 0; k < 4; ++k) {
        std::vector<float> l = wave(4800, static_cast<int64_t>(L0.size()), 7.0, 0.3f), r = wave(4800, static_cast<int64_t>(L0.size()), 11.0, 0.2f);
        std::vector<float> m = wave(4800, static_cast<int64_t>(L1.size()), 13.0, 0.7f);
        append(L0, l), append(R0, r), append(L1, m);
        recspill::TakeInfo a = info(2, 32), b = info(1, 32);
        b.mixer = 43, b.pass = 0;
        sp.feed(0, a, std::move(l), std::move(r));
        sp.feed(1, b, std::move(m), {});
        sp.endBatch();
      }
      sp.wait();
      expect(sp.spills() == 4 && !sp.stopped(), "four whole spills written");
      const auto back = recspill::readFolder(dir.u8string());
      expect(back.size() == 2 && same(back[0].L, L0) && same(back[0].R, R0) && back[1].R.empty() && same(back[1].L, L1),
             "both takes read back sample-exact (stereo and mono)");
      expect(back.size() == 2 && back[0].info.mixer == 42 && back[1].info.mixer == 43 && recspill::countTakes(dir.u8string()) == 2,
             "with their tracks");
      expect(sp.fedFrames(0) == 19200 && sp.fedHash(0) == recspill::hashFrames(L0.data(), R0.data(), 19200, 2, recspill::kHashSeed),
             "the fed frames' running hash is the file's");
      // The take closes: its info says so (the punch pads), no frames needed.
      recspill::TakeInfo done = info(2, 32);
      done.done = true, done.padAfter = 77;
      sp.feed(0, done, {}, {});
      sp.endBatch();
      sp.wait();
      const auto closed = recspill::readFolder(dir.u8string());
      expect(closed.size() == 2 && closed[0].info.done && closed[0].info.padAfter == 77 && closed[0].frames() == 19200, "a closed take's info is rewritten");
      sp.finish(false);
      expect(recspill::countTakes(dir.u8string()) == 2 && fs::exists(pointer), "finish keeping: the files stay for a recovery");
      // A second recording of this run: its own files; a normal Stop removes only them, then the folder and pointer.
      recspill::Spiller sp2;
      expect(sp2.start(dir.u8string(), pointer, "/songs/My song.gridline", 2, 1000, &why), "a second recording spills beside it");
      sp2.feed(0, info(2, 32), wave(480, 0, 1, 0.1f), wave(480, 0, 1, 0.1f));
      sp2.endBatch();
      sp2.wait();
      expect(recspill::countTakes(dir.u8string()) == 3, "three takes in the folder");
      sp2.finish(true);
      expect(recspill::countTakes(dir.u8string()) == 2 && fs::exists(pointer), "a normal Stop removes its own takes only");
      expect(recspill::isSpillFolder(dir.u8string(), sid) && !recspill::isSpillFolder((base / "versions").u8string(), sid) &&
                 !recspill::isSpillFolder("recording/" + sid, sid),
             "only a .../recording/<session> folder counts as a spill folder");
      recspill::removeSpill(pointer, sid);
      expect(!fs::exists(dir) && !fs::exists(dir.parent_path()) && !fs::exists(pointer), "removing a spill takes the folder and the pointer");
      expect(fs::exists(base / "versions" / "00112233aabbccdd" / "v" / "a.gridline"), "and nothing else of the store");
    }
    {
      recspill::Spiller sp;
      std::string why;
      expect(sp.start(dir.u8string(), pointer, "", 3, 1000, &why), "a third spill starts");
      sp.feed(0, info(2, 32), wave(480, 0, 1, 0.1f), wave(480, 0, 1, 0.1f));
      sp.endBatch();
      sp.wait();
      sp.finish(true);
      expect(!fs::exists(dir) && !fs::exists(pointer), "a normal Stop of the only recording leaves no spill file, folder or pointer");
    }

    // ---- a full disk: the spill stops for good, once, with why; what was spilled stays readable
    {
      recspill::Spiller sp;
      std::string why;
      expect(sp.start(dir.u8string(), pointer, "", 4, 1000, &why), "a spill starts before the disk fills");
      std::vector<float> fedL;
      // Synced writes: the pointer (start, already done), take 0's info, its create, then one per append.
      setWriteFaultForTests(ENOSPC, 5);
      for (int k = 0; k < 5; ++k) {
        std::vector<float> l = wave(4800, static_cast<int64_t>(k) * 4800, 5.0, 0.4f);
        if (k < 2) append(fedL, l);
        sp.feed(0, info(1, 32), std::move(l), {});
        sp.endBatch();
        sp.wait();
      }
      setWriteFaultForTests(0);
      expect(sp.stopped() && sp.stopErrno() == ENOSPC && !sp.stopReason().empty(), "the spill stopped with ENOSPC (" + sp.stopReason() + ")");
      expect(sp.spills() == 2, "after the two spills that made it (" + std::to_string(sp.spills()) + ")");
      const auto back = recspill::readFolder(dir.u8string());
      expect(back.size() == 1 && same(back[0].L, fedL), "the take reads back up to the last good spill");
      sp.finish(true);
    }

    // ---- free space: 2 GB, or 5 % of the drive when that is more, after twice the bytes
    {
      constexpr int64_t GB = int64_t{1} << 30;
      expect(recspill::floorBytes({10 * GB, 100 * GB}) == 5 * GB && recspill::floorBytes({1 * GB, 20 * GB}) == 2 * GB, "the floor");
      expect(recspill::roomFor({3 * GB, 20 * GB}, GB / 2) && !recspill::roomFor({3 * GB, 20 * GB}, GB / 2 + 1), "twice the bytes above it");
      expect(recspill::roomFor({}, 100 * GB), "an unknown drive has room");
      recspill::setSpaceProbeForTests([](const std::string&) { return recspill::Space{6 * GB, 200 * GB}; });
      recspill::Spiller sp;
      std::string why;
      expect(!sp.start(dir.u8string(), pointer, "", 5, 1, &why) && sp.stopped() && !fs::exists(dir), "no room: the spill does not start");
      // the reason says how far under the floor: 6 GB free against 10 GB (5 % of 200 GB) plus twice the 1 byte
      expect(why == "free space below the floor: 6.00 GB < 10.00 GB" && sp.stopReason().find(why) != std::string::npos, "no room: it says why, in numbers (" + why + ")");
      int64_t avail = 20 * GB;
      recspill::setSpaceProbeForTests([&avail](const std::string&) { return recspill::Space{avail, 200 * GB}; });
      recspill::Spiller sp2;
      expect(sp2.start(dir.u8string(), pointer, "", 6, GB, &why), "room: it starts");
      sp2.feed(0, info(2, 32), wave(480, 0, 1, 0.1f), wave(480, 0, 1, 0.1f));
      sp2.endBatch();
      sp2.wait();
      avail = 10 * GB;  // under the 5 % floor
      sp2.feed(0, info(2, 32), wave(480, 0, 1, 0.1f), wave(480, 0, 1, 0.1f));
      sp2.endBatch();
      sp2.wait();
      expect(sp2.stopped() && sp2.stopErrno() == ENOSPC && sp2.spills() == 1, "the disk filling up mid-take stops it before the floor");
      sp2.finish(true);
      recspill::setSpaceProbeForTests(nullptr);
      expect(recspill::spaceOf(base.u8string()).available > 0, "the real probe reads this disk's free space");
      recspill::setSpaceProbeForTests(plenty);
    }

    // ---- K-779: a long take. Past 2 GB (stereo, 32-bit, 48 kHz: 93 minutes) and up to the 4 GB a WAV file can count, the
    // frames go where they belong. The file has a hole instead of the first hours, so it takes no room.
    // (the temp folder, else the build folder, where ctest runs this; the checks are left out where neither can, and the output says so)
    constexpr int64_t kFullFile = 44 + 0xFFFFFFF0ll;
    const fs::path beside = fs::current_path(ec) / base.filename();
    fs::path longDir = base / "long";
    std::string cannot, cannot2;
    if (!holdsLongFile(longDir, kFullFile, cannot)) {
      longDir = holdsLongFile(beside, kFullFile, cannot2) ? beside : fs::path();
      std::printf("note: no file of 4 GB with holes in %s; %s\n", cannot.c_str(),
                  longDir.empty() ? ("nor in " + cannot2 + ": SKIPPED the 6 checks of a take's file past 2 GB").c_str() : "the build folder is used");
    }
    if (!longDir.empty()) {
      const fs::path lf = longDir / "1-0.wav";
      fs::create_directories(lf.parent_path(), ec);
      recspill::TakeFile t;
      std::string why;
      int e = 0;
      expect(t.create(lf.u8string(), info(2, 32), &e, &why), "a long take's file");
      allowHoles(lf);
      auto u32At = [&](int64_t at) {
        std::ifstream in(lf, std::ios::binary);
        uint8_t b[4] = {};
        in.seekg(at);
        in.read(reinterpret_cast<char*>(b), 4);
        return in ? uint32_t{b[0]} | uint32_t{b[1]} << 8 | uint32_t{b[2]} << 16 | uint32_t{b[3]} << 24 : 0u;
      };
      auto floatAt = [&](int64_t at) {
        const uint32_t u = u32At(at);
        float x;
        std::memcpy(&x, &u, 4);
        return x;
      };
      constexpr int64_t kMost = 0xFFFFFFF0ll / 8;  // frames a WAV file holds
      for (const int64_t before : {int64_t{100}, int64_t{300'000'000}, kMost - 2}) {
        t.assumeFrames(before);
        const float l[2] = {0.25f, -0.5f}, r[2] = {0.75f, -1.0f};
        e = 0;
        const bool ok = t.append(l, r, 2, &e, &why);
        const int64_t at = 44 + before * 8;
        expect(ok && t.frames() == before + 2 && fileBytes(lf) == at + 16 && floatAt(at) == 0.25f && floatAt(at + 4) == 0.75f && floatAt(at + 8) == -0.5f &&
                   floatAt(at + 12) == -1.0f && u32At(40) == static_cast<uint32_t>((before + 2) * 8),
               "frames behind the first " + std::to_string(before) + " are at their place and counted" + (ok ? "" : " (errno " + std::to_string(e) + ")"));
      }
      expect(u32At(4) == 0xFFFFFFFFu, "a full file's size field holds its most, not a small number");
      const float one = 0.5f;
      e = 0;
      expect(!t.append(&one, &one, 1, &e, &why) && e == EFBIG && u32At(40) == 0xFFFFFFF0u && fileBytes(lf) == 44 + 0xFFFFFFF0ll,
             "one frame more than a WAV file holds is refused, the file stays whole");
      t.close();
      fs::remove_all(longDir, ec);
    }
    fs::remove_all(beside, ec);
#if !defined(_WIN32)
    // ---- the system itself refuses a write in the middle of a spill (EFBIG: the largest file size a process may write, set
    // low for a moment): the spill stops and says so, the frames of the spills before it read back exactly
    {
      const fs::path d = base / "refused";
      recspill::Spiller sp;
      std::string why;
      expect(sp.start(d.u8string(), (base / "refused.recording").u8string(), "", 8, 1, &why), "a spill starts before the system refuses a write");
      const std::vector<float> l = wave(30'000, 0, 1, 0.5f), r = wave(30'000, 7, 2, 0.25f);
      auto feed = [&](size_t from, size_t to) {
        const auto at = [](const std::vector<float>& v, size_t i) { return v.begin() + static_cast<std::ptrdiff_t>(i); };
        sp.feed(0, info(2, 32), std::vector<float>(at(l, from), at(l, to)), std::vector<float>(at(r, from), at(r, to)));
        sp.endBatch();
        sp.wait();
      };
      feed(0, 10'000);
      const auto old = std::signal(SIGXFSZ, SIG_IGN);  // (else the system ends the process instead of refusing)
      rlimit was{};
      const bool limited = getrlimit(RLIMIT_FSIZE, &was) == 0;
      rlimit low = was;
      low.rlim_cur = 44 + 15'000 * 8;  // in the middle of the second spill
      const bool set = limited && setrlimit(RLIMIT_FSIZE, &low) == 0;
      feed(10'000, 20'000);
      feed(20'000, 30'000);
      if (set) setrlimit(RLIMIT_FSIZE, &was);
      std::signal(SIGXFSZ, old);
      expect(set && sp.stopped() && sp.stopErrno() == EFBIG && !sp.stopReason().empty() && sp.spills() == 1,
             "a write the system refuses in the middle of a spill stops it (" + sp.stopReason() + ")");
      sp.finish(false);
      const std::vector<recspill::Take> got = recspill::readFolder(d.u8string(), &why);
      expect(got.size() == 1 && same(got[0].L, std::vector<float>(l.begin(), l.begin() + 10'000)) &&
                 same(got[0].R, std::vector<float>(r.begin(), r.begin() + 10'000)),
             "the spill before it reads back exactly, nothing of the cut one");
      fs::remove_all(d, ec);
    }
#endif
    // (K-779: a take is read back in pieces of 262 144 frames)
    for (const int ch : {1, 2}) {
      const fs::path d = base / "pieces", pf = d / "1-0.wav";
      fs::create_directories(d, ec);
      const std::vector<float> l = wave(600'001, 0, 1, 0.5f), r = wave(600'001, 7, 2, 0.25f);
      recspill::TakeFile t;
      std::string why;
      int e = 0;
      const bool wrote = t.create(pf.u8string(), info(ch, 32), &e, &why) && t.append(l.data(), ch == 2 ? r.data() : nullptr, 600'001, &e, &why);
      t.close();
      const std::vector<recspill::Take> got = recspill::readFolder(d.u8string(), &why);
      expect(wrote && got.size() == 1 && same(got[0].L, l) && (ch == 2 ? same(got[0].R, r) : got[0].R.empty()),
             "a take longer than a piece reads back exactly (" + std::to_string(ch) + " channel)");
      fs::remove_all(d, ec);
    }

    // ---- the next start: a crashed session's report names its spilled recording; it goes with the copy (discard) or
    // after 30 days (sweep), never a folder that is not a spill folder
    {
      const fs::path config = base / "config";
      const fs::path rec = fs::u8path(crash::recoveryDir(config.u8string()));
      fs::create_directories(rec, ec);
      fs::create_directories(fs::u8path(crash::reportsDir(config.u8string())), ec);
      auto spillFor = [&](const std::string& s2) {
        const fs::path d = base / "store2" / "recording" / s2;
        recspill::Spiller sp;
        std::string why;
        expect(sp.start(d.u8string(), (rec / (s2 + ".recording")).u8string(), "/p.gridline", 1, 1, &why), "spill for " + s2);
        sp.feed(0, info(2, 32), wave(4800, 0, 1, 0.1f), wave(4800, 0, 1, 0.1f));
        sp.finish(false);
        return d;
      };
      // (the sessions' process ids, 20 190 0xx, are above every system's largest: Linux 4 194 304, macOS 99 999; a real
      // process with one of them would count as a running Gridline and turn these checks)
      const fs::path d1 = spillFor("1700000000-20190011"), d2 = spillFor("1700000000-20190022");
      const fs::path report = fs::u8path(crash::reportsDir(config.u8string())) / "crash-1.txt";
      std::ofstream(report, std::ios::binary) << "id: GL-00000000\nkind: crash\nsession: 1700000000-20190011\n";
      const crash::PendingReport r = crash::readReport(config.u8string(), report.u8string());
      expect(r.recordingDir == d1.u8string() && r.recordingTakes == 1, "the report names the session's spilled recording (" + r.recordingDir + ")");
      // A pointer naming a folder that is not a spill folder is ignored, and never removed.
      const fs::path other = base / "precious";
      fs::create_directories(other, ec);
      std::ofstream(other / "keep.wav") << "x";
      writeFileSynced((rec / "1700000000-20190033.recording").u8string(), recspill::pointerText({other.u8string(), ""}));
      std::ofstream(report, std::ios::binary) << "id: GL-00000000\nkind: crash\nsession: 1700000000-20190033\n";
      expect(crash::readReport(config.u8string(), report.u8string()).recordingDir.empty(), "a pointer to another folder is ignored");
      crash::discardRecovery(config.u8string(), "1700000000-20190033");
      expect(fs::exists(other / "keep.wav"), "and discarding never touches that folder");
      // V7 follow-up 1: the recording outlives the session's copy (saving the recovered project without Recover recording
      // never drops the takes): it stays until it is recovered and saved, discarded on its own, or 30 days old.
      std::ofstream(rec / "1700000000-20190011.gridline") << "{}";
      crash::discardRecovery(config.u8string(), "1700000000-20190011");
      expect(!fs::exists(rec / "1700000000-20190011.gridline") && fs::exists(d1) && fs::exists(rec / "1700000000-20190011.recording") && fs::exists(d2),
             "discarding a session's copy keeps its recording and pointer");
      {
        std::vector<crash::PendingSpill> p = crash::pendingSpills(config.u8string(), "");
        std::string got;
        for (const auto& x : p) got += x.sessionId + ":" + std::to_string(x.takes) + " ";
        expect(p.size() == 2 && p[0].sessionId == "1700000000-20190011" && p[0].dir == d1.u8string() && p[0].takes == 1 &&
                   p[0].pointer == (rec / "1700000000-20190011.recording").u8string() && p[1].sessionId == "1700000000-20190022",
               "both recordings are pending, oldest first, the other folder's pointer not (" + got + ")");
        // This session's own recording and another running Gridline's (OtherProcess.h stands in) are not pending.
        spillFor("1700000000-20190044");
        const testproc::Other second;
        expect(second.pid() != "0" && crash::processAlive(std::stoll(second.pid())), "a second process runs");
        const std::string running = "1700000000-" + second.pid();
        spillFor(running);
        expect(crash::pendingSpills(config.u8string(), "1700000000-20190044").size() == 2, "this session's own and a running one's recordings are not pending");
        expect(crash::pendingSpills(config.u8string(), "").size() == 3, "(the own one is pending to another session)");
        recspill::removeSpill((rec / "1700000000-20190044.recording").u8string(), "1700000000-20190044");
        recspill::removeSpill((rec / (running + ".recording")).u8string(), running);
      }
      recspill::removeSpill((rec / "1700000000-20190011.recording").u8string(), "1700000000-20190011");  // Discard recording
      expect(!fs::exists(d1) && !fs::exists(rec / "1700000000-20190011.recording") && fs::exists(d2), "discarding the recording removes it and its pointer");
      expect(crash::pendingSpills(config.u8string(), "").size() == 1, "one left pending");
      crash::sweep(config.u8string());
      expect(fs::exists(d2), "the sweep keeps a recording younger than 30 days");
      fs::last_write_time(rec / "1700000000-20190022.recording", fs::file_time_type::clock::now() - std::chrono::hours(24 * 31), ec);
      crash::sweep(config.u8string());
      expect(!fs::exists(d2) && !fs::exists(rec / "1700000000-20190022.recording"), "and removes one older than 30 days with its pointer");
    }

  }  // (!perfOnly)

  // ---- cost on the interface thread: 16 tracks, 48 kHz, 24-bit stereo, fed every frame (60 a second), spilled each
  // second; the worst interface frame (the thread's CPU time; wall time is printed too) and the worker's slowest spill.
  if (perfOnly) {
    // The measure first: a frame that is descheduled (here it sleeps) is over the budget on the wall clock, while its
    // CPU time, the interface's own cost, is not.
    const FrameCost slept = measureFrame([] { std::this_thread::sleep_for(std::chrono::milliseconds(6)); });
    expect(slept.wall >= kFrameBudget && slept.cpu < kFrameBudget && !overBudget(slept),
           "a frame descheduled for 6 ms is over the budget on the wall clock but not by its CPU time");
    // K-772: and a frame that works for 6 ms is over it by its CPU time (a clock that stands still or moves in coarse steps
    // is found here; the best of ten, as a busy machine may take the processor away).
    double busy = 0;
    for (int i = 0; i < 10; ++i)
      busy = std::max(busy, measureFrame([] {
                              for (const auto t0 = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(6);) {}
                            }).cpu);
    expect(busy >= kFrameBudget && busy < 0.009, "a frame that works for 6 ms is over the budget by its CPU time (" + std::to_string(busy * 1000) + " ms)");
    recspill::Spiller sp;
    std::string why;
    const fs::path pdir = base / "perf" / "recording" / sid;
    expect(sp.start(pdir.u8string(), "", "", 7, 1, &why), "perf spill starts");
    const std::vector<float> src = wave(48000 * 10, 0, 3, 0.5f);
    FrameCost worst;
    double totalWall = 0, totalCpu = 0;
    int frames = 0, wallOver = 0;
    for (int s = 0; s < 10; ++s) {
      for (int f = 0; f < 60; ++f) {
        const FrameCost c = measureFrame([&] {
          const size_t at = static_cast<size_t>(s) * 48000 + static_cast<size_t>(f) * 800;
          for (int k = 0; k < 16; ++k) {
            std::vector<float> l(src.begin() + static_cast<std::ptrdiff_t>(at), src.begin() + static_cast<std::ptrdiff_t>(at + 800));
            std::vector<float> r = l;
            recspill::TakeInfo ti = info(2, 24);
            ti.mixer = static_cast<uint64_t>(k + 1);
            sp.feed(k, ti, std::move(l), std::move(r));
          }
          if (f == 59) sp.endBatch();
        });
        worst.wall = std::max(worst.wall, c.wall), worst.cpu = std::max(worst.cpu, c.cpu);
        totalWall += c.wall, totalCpu += c.cpu, ++frames;
        if (c.wall >= kFrameBudget) ++wallOver;
      }
    }
    sp.wait();
    std::printf("# perf: 16 tracks 48 kHz 24-bit stereo: interface %.3f ms worst frame CPU time, %.3f ms mean; "
                "wall time (information) %.3f ms worst, %.3f ms mean, %d of %d frames at 4 ms or more; worker %.1f ms worst spill\n",
                worst.cpu * 1000, totalCpu * 1000 / frames, worst.wall * 1000, totalWall * 1000 / frames, wallOver, frames,
                sp.worstBatchSeconds() * 1000);
    expect(sp.spills() == 10 && !sp.stopped(), "ten perf spills written");
    expect(!overBudget(worst), "the interface's worst frame stays under 4 ms of CPU time");
    sp.finish(true);
  }

  fs::remove_all(base, ec);
  return finish();
}
