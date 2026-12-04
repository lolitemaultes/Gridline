// Gridline: "platter" pack tests: the mouse on the platter, measured against a reference turntable
// scratch loop (c080 round 4).
//
// Export mode (scratch tooling): GL_PMIX_TRACES=<dir of hand traces> GL_PMIX_OUT=<dir>
//   [GL_PMIX_CMDS=<dir of <trace>.cmds: the commands a real app run sent>]
//   [GL_PMIX_PERFRAME=1: the frame's last pointer place only, as the editor read it before c080 round 4]
//   [GL_PMIX_TRACK=<wav>] [GL_PMIX_FPS=60] [GL_PMIX_JITTER_MS=0] [GL_PMIX_BLOCK=256] [GL_PMIX_TAG=x]
// renders every trace through Platter's real DSP, with the pointer read the way the editor reads it
// (the frame's last pointer place, through PlatterGrip, stamped with the frame's time), and writes
// <out>/<trace>_<tag>.f32 (stereo float). GL_PMIX_WRITE_TRACES=<dir> writes the test's own hand traces.
//
// Test mode (no env): six hand gestures, made here (the hand at 70 px from the centre of a 200 px
// platter, a pointer report every 8 ms), go through the editor's way of reading the pointer (every
// place of a 60 fps frame) into Platter's DSP, and the record's travel since the press is compared
// with a reference: the travel the reference turntable scratch loop (an engine with 1024-frame
// callbacks at 44.1 kHz, a P 0.3 position loop with a 0.4 smoothing, the motion ramped linearly
// across each callback) gave for the same gestures, every 10 ms (frames; scratch tooling
// pmix/tools/mkref.py made the table). Checked: the best time shift (the editor's frame and the
// period grid put the hand 0..35 ms later), the travel error after that shift, and where the record
// comes to rest.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "core/WavWriter.h"
#include "engine/Generators.h"
#include "engine/Sample.h"
#include "packs/Packs.h"
#include "packs/platter/platter.h"

using namespace gl;
namespace pl = gl::packs::platter;
namespace fs = std::filesystem;

namespace {

constexpr double kSr = 44100;
constexpr double kPi = 3.14159265358979323846;

struct Ev {
  double ms = 0;
  int x = 0, y = 0, btn = 0;
};
struct Trace {
  int size = 200, play = 0;
  double durMs = 3000;
  std::vector<Ev> ev;
};

bool readTrace(const std::string& path, Trace& t) {
  FILE* f = std::fopen(path.c_str(), "r");
  if (!f) return false;
  char line[256];
  while (std::fgets(line, sizeof line, f)) {
    Ev e;
    if (std::sscanf(line, "size %d", &t.size) == 1) continue;
    if (std::sscanf(line, "play %d", &t.play) == 1) continue;
    if (std::sscanf(line, "dur %lf", &t.durMs) == 1) continue;
    if (std::sscanf(line, "%lf %d %d %d", &e.ms, &e.x, &e.y, &e.btn) == 4) t.ev.push_back(e);
  }
  std::fclose(f);
  return true;
}

int64_t gNs = 0;
int64_t fakeNow() { return gNs; }
int64_t nsOfMs(double ms) { return 1000000000LL + static_cast<int64_t>(std::llround(ms * 1e6)); }

struct Rng {
  uint64_t s;
  double u() {
    s = s * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<double>(s >> 11) * (1.0 / 9007199254740992.0);
  }
};

// The editor's commands for a trace: once a frame, the frame's last pointer place.
struct UiCmd {
  double ms;
  pl::CmdKind kind;
  double v;
  double w = 0;  // (the editor's hand delay, s: its UI frame)
};
std::vector<UiCmd> editorCommands(const Trace& tr, double fps, double jitterMs, uint64_t seed, bool perFrame) {
  std::vector<UiCmd> out;
  Rng rng{seed};
  pl::PlatterGrip grip;
  const double c = tr.size / 2;
  size_t next = 0;
  int held = 0;
  Ev cur;
  bool drag = false;
  const double frame = 1000.0 / fps;
  double prevT = 0;
  for (double ft = 0; ft < tr.durMs; ft += frame) {
    const double t = ft + jitterMs * rng.u();
    const double D = std::clamp((t - prevT) * 1e-3, 0.004, 0.034);
    bool press = false, release = false;
    // (ImGui's input queue: the pointer's moves up to the frame, a press or release ends the frame's events)
    std::vector<Ev> moves;
    while (next < tr.ev.size() && tr.ev[next].ms <= t) {
      const Ev& e = tr.ev[next];
      if (e.btn != held) {
        cur = e;
        ++next;
        if (e.btn) press = true;
        else release = true;
        held = e.btn;
        break;
      }
      cur = e;
      moves.push_back(e);
      ++next;
    }
    if (press && !drag) {
      drag = true;
      grip.down(cur.x - c, cur.y - c);
      out.push_back({t, pl::CmdHandDown, 0, perFrame ? 0.0 : D});
    } else if (drag) {
      if (perFrame) {
        if (!release) out.push_back({t, pl::CmdHandMove, grip.move(cur.x - c, cur.y - c)});
      } else {  // every place of the frame, spread over the time since the last frame
        if (moves.empty()) moves.push_back(cur);
        const auto n = static_cast<double>(moves.size());
        for (size_t i = 0; i < moves.size(); ++i)  // (stamped with the frame, heard D after the place came)
          out.push_back({t, pl::CmdHandMove, grip.move(moves[i].x - c, moves[i].y - c), D * (1.0 - (n - 1 - static_cast<double>(i)) / n)});
      }
      if (release) {
        drag = false;
        out.push_back({t, pl::CmdHandUp, 0, perFrame ? 0.0 : D});
      }
    }
    prevT = t;
  }
  return out;
}

std::vector<float> render(const std::string& track, const Trace& tr, const std::vector<UiCmd>& cmds, int B) {
  SamplePtr src = sampleCache().get(track);
  pl::Model m;
  pl::DeckModel dm = pl::deckModel(*src, gl::packs::seltmann::flatGrid(*src, 120), true);
  dm.cue = std::floor(10.0 * kSr);
  pl::loadTrack(m, 0, track, dm);
  PluginState st = defaultPluginState(pl::kType);
  st.params[pl::PSync] = 0;
  st.params[pl::PKeyLock] = 0;
  st.data = pl::formatData(track, m);
  ChannelAux aux;
  packs::prepareAux(st, aux);
  auto g = createGenerator(pl::kType);
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  ctx.tempo = 120;
  ctx.ppq = 96;
  ctx.offline = false;
  pl::hub::setClock(fakeNow);
  pl::hub::setTapped(false);
  std::vector<float> out;
  std::vector<float> bl(static_cast<size_t>(B)), br(static_cast<size_t>(B));
  size_t next = 0;
  bool played = tr.play == 0;
  const auto total = static_cast<int64_t>(tr.durMs * 1e-3 * kSr);
  for (int64_t s = 0; s < total; s += B) {
    const double wall = static_cast<double>(s) / kSr * 1000.0;
    if (!played) {
      gNs = nsOfMs(wall);
      pl::Cmd k;
      k.kind = pl::CmdButton, k.a = pl::CtlPlay, k.v = 1;
      pl::command(g.get(), k);
      k.v = 0;
      pl::command(g.get(), k);
      played = true;
    }
    for (; next < cmds.size() && cmds[next].ms <= wall; ++next) {
      gNs = nsOfMs(cmds[next].ms);
      pl::Cmd k;
      k.kind = cmds[next].kind;
      k.v = cmds[next].v;
      k.w = cmds[next].w;
      pl::command(g.get(), k);
    }
    gNs = nsOfMs(wall);
    std::fill(bl.begin(), bl.end(), 0.f);
    std::fill(br.begin(), br.end(), 0.f);
    ctx.tick = static_cast<double>(s) / kSr * ctx.tempo / 60.0 * ctx.ppq;
    ctx.jumped = s == 0;
    g->process(st, aux, ctx, bl.data(), br.data(), B);
    for (int i = 0; i < B; ++i) out.push_back(bl[static_cast<size_t>(i)]), out.push_back(br[static_cast<size_t>(i)]);
  }
  pl::hub::setClock(nullptr);
  return out;
}

// ---- the test's hand gestures (no jitter)
constexpr double kTps = 1.0 / 1.8;  // turns per second at 1x
double raised(double u) { return 0.5 * (1 - std::cos(kPi * std::clamp(u, 0.0, 1.0))); }
struct Gesture {
  const char* name;
  double holdMs, afterMs, startDeg;
  int play;
  double (*hand)(double ms);  // turns since the press
};
double gHold(double) { return 0; }
double gDrag(double t) { return kTps * t / 1000.0; }
double gBaby(double t) {
  const double a = 60.0 / 360.0, k = t / 250.0;
  if (k >= 6) return 0;
  const int i = static_cast<int>(k);
  const double u = raised(k - i);
  return i % 2 == 0 ? a * u : a * (1 - u);
}
double gPushPull(double t) {
  const double hz = 1.5, depth = 0.5;
  return kTps * (t / 1000.0 + depth * (1 - std::cos(2 * kPi * hz * t / 1000.0)) / (2 * kPi * hz));
}
double gThrow(double t) { return kTps * 4.0 * (t / 1000.0) * (t / 1000.0) / (2 * 0.3); }
double gBack(double t) { return -0.5 * kTps * t / 1000.0; }
const Gesture kGestures[] = {
    {"hold_playing", 1500, 1200, 90, 1, gHold},      {"drag_stopped_1x", 1000, 700, 300, 0, gDrag},
    {"baby_scratch", 1500, 700, 330, 0, gBaby},       {"push_pull_playing", 2000, 1200, 330, 1, gPushPull},
    {"release_to_play", 600, 1200, 90, 1, gBack},     {"throw_4x", 300, 1500, 300, 0, gThrow},
};
constexpr double kPressMs = 500;
Trace makeTrace(const Gesture& g) {
  Trace t;
  t.size = 200, t.play = g.play, t.durMs = kPressMs + g.holdMs + g.afterMs;
  auto px = [&](double turns, int& x, int& y) {
    const double th = g.startDeg * kPi / 180.0 + 2 * kPi * turns;
    x = static_cast<int>(std::lround(100 + 70 * std::sin(th)));
    y = static_cast<int>(std::lround(100 - 70 * std::cos(th)));
  };
  Ev e;
  px(0, e.x, e.y);
  e.ms = kPressMs, e.btn = 1;
  t.ev.push_back(e);
  for (double ms = kPressMs + 8; ms < kPressMs + g.holdMs; ms += 8) {
    Ev m;
    px(g.hand(ms - kPressMs), m.x, m.y);
    m.ms = ms, m.btn = 1;
    if (m.x != t.ev.back().x || m.y != t.ev.back().y) t.ev.push_back(m);  // (a move only when the pointer moved)
  }
  Ev r = t.ev.back();
  r.ms = kPressMs + g.holdMs, r.btn = 0;
  t.ev.push_back(r);
  return t;
}
void writeTrace(const std::string& path, const Trace& t) {
  FILE* f = std::fopen(path.c_str(), "w");
  if (!f) return;
  std::fprintf(f, "size %d\nplay %d\ndur %d\n", t.size, t.play, static_cast<int>(t.durMs));
  for (const Ev& e : t.ev) std::fprintf(f, "%.3f %d %d %d\n", e.ms, e.x, e.y, e.btn);
  std::fclose(f);
}

// The reference's travel since the press (frames), every 10 ms from the press to the release +
// 500 ms (pmix/tools/mkref.py from the reference loop's render of these very traces).
struct Ref {
  const char* name;
  std::vector<double> travel;
};
// clang-format off
const Ref kRefs[] = {
    {"hold_playing",
     {
       0, 441, 882, 1323, 1764, 2205, 2639, 2934, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038,
       3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038,
       3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038,
       3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038,
       3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038,
       3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038,
       3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038,
       3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038,
       3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038,
       3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3038, 3131, 3413, 3843, 4284, 4725, 5166, 5607,
       6048, 6489, 6930, 7371, 7812, 8253, 8694, 9135, 9576, 10017, 10458, 10899, 11340, 11781, 12222, 12663,
       13104, 13545, 13986, 14427, 14868, 15309, 15750, 16191, 16632, 17073, 17514, 17955, 18396, 18837, 19278, 19719,
       20160, 20601, 21042, 21483, 21924, 22365, 22806, 23247, 23688}},
    {"drag_stopped_1x",
     {
       0, 0, 0, 0, 4, 32, 86, 172, 291, 446, 639, 868, 1128, 1419, 1740, 2091,
       2470, 2873, 3299, 3744, 4205, 4677, 5159, 5648, 6144, 6644, 7144, 7642, 8139, 8633, 9124, 9608,
       10088, 10567, 11043, 11499, 11932, 12355, 12780, 13205, 13629, 14053, 14479, 14908, 15338, 15770, 16205, 16645,
       17089, 17538, 17991, 18445, 18902, 19360, 19822, 20286, 20751, 21217, 21677, 22129, 22571, 23005, 23431, 23857,
       24284, 24712, 25139, 25566, 25993, 26420, 26850, 27283, 27720, 28160, 28605, 29055, 29507, 29959, 30411, 30863,
       31315, 31768, 32222, 32674, 33111, 33534, 33955, 34377, 34800, 35225, 35650, 36077, 36506, 36940, 37380, 37823,
       38267, 38713, 39163, 39615, 40070, 40526, 40982, 41439, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552,
       41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552,
       41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552, 41552,
       41552, 41552, 41552, 41552, 41552, 41552, 41552}},
    {"baby_scratch",
     {
       0, 0, 0, 0, 2, 16, 43, 94, 173, 290, 455, 669, 929, 1236, 1599, 2021,
       2502, 3043, 3642, 4291, 4990, 5723, 6485, 7263, 8043, 8810, 9515, 10158, 10789, 11419, 11930, 12223,
       12345, 12415, 12443, 12445, 12381, 12239, 12025, 11739, 11379, 10945, 10441, 9865, 9228, 8535, 7793, 7021,
       6223, 5420, 4619, 3870, 3202, 2623, 2143, 1765, 1495, 1334, 1282, 1330, 1444, 1585, 1755, 1971,
       2237, 2561, 2948, 3396, 3908, 4482, 5106, 5781, 6490, 7227, 7979, 8729, 9460, 10107, 10661, 11114,
       11461, 11706, 11853, 11911, 11917, 11908, 11853, 11742, 11568, 11322, 11004, 10612, 10144, 9609, 9008, 8350,
       7643, 6895, 6126, 5342, 4582, 3857, 3197, 2625, 2147, 1779, 1518, 1345, 1258, 1232, 1244, 1294,
       1404, 1577, 1823, 2145, 2542, 3016, 3563, 4174, 4846, 5563, 6319, 7096, 7883, 8657, 9378, 10052,
       10719, 11383, 11907, 12229, 12360, 12354, 12294, 12197, 12062, 11876, 11632, 11327, 10958, 10525, 10027, 9465,
       8845, 8172, 7456, 6710, 5940, 5167, 4396, 3682, 3043, 2444, 1844, 1646, 1646, 1646, 1646, 1646,
       1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646,
       1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646,
       1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646, 1646}},
    {"push_pull_playing",
     {
       0, 441, 882, 1323, 1764, 2208, 2654, 3105, 3562, 4025, 4497, 4978, 5464, 5956, 6457, 6967,
       7491, 8032, 8588, 9160, 9746, 10348, 10969, 11603, 12249, 12906, 13572, 14248, 14928, 15610, 16286, 16950,
       17598, 18224, 18827, 19401, 19944, 20463, 20962, 21442, 21907, 22355, 22785, 23195, 23591, 23977, 24350, 24705,
       25040, 25359, 25661, 25951, 26231, 26504, 26769, 27028, 27285, 27540, 27794, 28046, 28296, 28543, 28789, 29036,
       29285, 29538, 29795, 30061, 30341, 30634, 30942, 31266, 31610, 31977, 32366, 32777, 33211, 33670, 34153, 34659,
       35189, 35740, 36312, 36903, 37501, 38105, 38717, 39336, 39964, 40600, 41244, 41896, 42554, 43217, 43883, 44551,
       45219, 45884, 46533, 47167, 47787, 48395, 48981, 49538, 50072, 50593, 51098, 51572, 52011, 52425, 52824, 53207,
       53568, 53910, 54239, 54557, 54863, 55159, 55443, 55717, 55980, 56242, 56505, 56766, 57025, 57283, 57540, 57797,
       58052, 58305, 58557, 58809, 59063, 59324, 59592, 59870, 60159, 60464, 60788, 61132, 61498, 61886, 62295, 62726,
       63180, 63659, 64162, 64687, 65236, 65808, 66402, 67015, 67644, 68289, 68950, 69620, 70284, 70941, 71596, 72251,
       72906, 73562, 74216, 74859, 75490, 76109, 76717, 77310, 77888, 78452, 79004, 79544, 80060, 80550, 81021, 81481,
       81926, 82346, 82742, 83106, 83438, 83757, 84073, 84385, 84684, 84970, 85238, 85487, 85728, 85968, 86208, 86446,
       86683, 86924, 87168, 87416, 87671, 87931, 88198, 88472, 88756, 89052, 89394, 89798, 90239, 90680, 91121, 91562,
       92003, 92444, 92885, 93326, 93767, 94208, 94649, 95090, 95531, 95972, 96413, 96854, 97295, 97736, 98177, 98618,
       99059, 99500, 99941, 100382, 100823, 101264, 101705, 102146, 102587, 103028, 103469, 103910, 104351, 104792, 105233, 105674,
       106115, 106556, 106997, 107438, 107879, 108320, 108761, 109202, 109643, 110084, 110525}},
    {"release_to_play",
     {
       0, 441, 882, 1323, 1749, 2095, 2354, 2536, 2644, 2685, 2673, 2623, 2563, 2494, 2413, 2317,
       2207, 2086, 1952, 1805, 1643, 1469, 1280, 1080, 868, 646, 418, 186, -51, -291, -536, -786,
       -1038, -1289, -1538, -1778, -2005, -2227, -2448, -2669, -2893, -3118, -3343, -3566, -3788, -4009, -4230, -4449,
       -4668, -4886, -5104, -5323, -5546, -5771, -5997, -6225, -6454, -6683, -6914, -7149, -7380, -7600, -7784, -7790,
       -7464, -7023, -6582, -6141, -5700, -5259, -4818, -4377, -3936, -3495, -3054, -2613, -2172, -1731, -1290, -849,
       -408, 33, 474, 915, 1356, 1797, 2238, 2679, 3120, 3561, 4002, 4443, 4884, 5325, 5766, 6207,
       6648, 7089, 7530, 7971, 8412, 8853, 9294, 9735, 10176, 10617, 11058, 11499, 11940, 12381, 12822}},
    {"throw_4x",
     {
       0, 0, 0, 0, 1, 7, 19, 45, 89, 156, 256, 388, 551, 746, 983, 1264,
       1595, 1984, 2431, 2939, 3510, 4149, 4856, 5635, 6485, 7406, 8398, 9459, 10591, 11793, 13065, 14409,
       15805, 17204, 18593, 19886, 21063, 22138, 23119, 24011, 24828, 25570, 26249, 26867, 27431, 27945, 28414, 28842,
       29232, 29588, 29912, 30208, 30478, 30724, 30949, 31153, 31340, 31511, 31666, 31808, 31937, 32055, 32162, 32260,
       32349, 32431, 32505, 32573, 32635, 32691, 32743, 32790, 32832, 32871, 32907, 32939, 32969, 32996, 33021, 33043,
       33064}},
};
// clang-format on

// Gridline's record travel since the press, every 10 ms: read back from the sound (the place
// track's left is sin, right cos of the place, 8192 frames a turn), as the reference's was.
std::vector<double> glTravel(const std::string& track, const Gesture& g) {
  const Trace tr = makeTrace(g);
  const auto cmds = editorCommands(tr, 60, 0, 11, false);
  const auto audio = render(track, tr, cmds, 256);
  const size_t n = audio.size() / 2;
  std::vector<double> pos(n);
  double last = std::floor(10.0 * kSr);
  for (size_t i = 0; i < n; ++i) {
    const double l = audio[2 * i], r = audio[2 * i + 1];
    if (std::fabs(l) + std::fabs(r) > 2e-4) {
      double f = std::atan2(l, r) / (2 * kPi) * 8192.0;
      f += 8192.0 * std::round((last - f) / 8192.0);
      last = f;
    }
    pos[i] = last;
  }
  std::vector<double> out;  // (every 1 ms: the shift is found to the millisecond)
  const double end = kPressMs + g.holdMs + 500 + 60;
  for (double ms = kPressMs; ms <= end + 1e-9; ms += 1) {
    const auto i = std::min(n - 1, static_cast<size_t>(std::llround(ms * kSr / 1000.0)));
    out.push_back(pos[i]);
  }
  const double p0 = out.front();
  for (double& v : out) v -= p0;
  return out;
}

double envNum(const char* k, double d) {
  const char* v = std::getenv(k);
  return v && *v ? std::atof(v) : d;
}

}  // namespace

int main() {
  if (const char* wd = std::getenv("GL_PMIX_WRITE_TRACES")) {
    for (const Gesture& g : kGestures) writeTrace(std::string(wd) + "/" + g.name + ".txt", makeTrace(g));
    return 0;
  }
  const char* dir = std::getenv("GL_PMIX_TRACES");
  const char* outDir = std::getenv("GL_PMIX_OUT");
  if (dir && outDir) {
    const char* trk = std::getenv("GL_PMIX_TRACK");
    const char* tagE = std::getenv("GL_PMIX_TAG");
    const std::string tag = tagE ? tagE : "gl";
    const double fps = envNum("GL_PMIX_FPS", 60), jit = envNum("GL_PMIX_JITTER_MS", 0);
    const int B = static_cast<int>(envNum("GL_PMIX_BLOCK", 256));
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(dir))
      if (e.path().extension() == ".txt") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (const auto& p : files) {
      Trace tr;
      if (!readTrace(p.string(), tr)) continue;
      auto cmds = editorCommands(tr, fps, jit, 11, std::getenv("GL_PMIX_PERFRAME") != nullptr);
      if (const char* cd = std::getenv("GL_PMIX_CMDS")) {  // (the commands a real app run sent)
        cmds.clear();
        FILE* cf = std::fopen((std::string(cd) + "/" + p.stem().string() + ".cmds").c_str(), "r");
        if (!cf) continue;
        double ms = 0, v = 0;
        int k = 0;
        while (std::fscanf(cf, "%lf %d %lf", &ms, &k, &v) == 3)
          cmds.push_back({ms, k == 1 ? pl::CmdHandDown : k == 2 ? pl::CmdHandMove : pl::CmdHandUp, v});
        std::fclose(cf);
      }
      for (const char* which : {"place", "music"}) {
        const std::string track = trk ? std::string(trk) + "/" + which + ".wav" : std::string();
        if (track.empty()) continue;
        const auto out = render(track, tr, cmds, B);
        const std::string o = std::string(outDir) + "/" + p.stem().string() + "_" + which + "_" + tag + ".f32";
        FILE* f = std::fopen(o.c_str(), "wb");
        if (f) {
          std::fwrite(out.data(), sizeof(float), out.size(), f);
          std::fclose(f);
        }
      }
      std::printf("%s: %zu commands\n", p.stem().string().c_str(), cmds.size());
    }
    return 0;
  }
  // ---- test mode
  const fs::path tmp = fs::temp_directory_path() / "gl_platter_mixxx_test";
  std::error_code ec;
  fs::create_directories(tmp, ec);
  const std::string track = (tmp / "place.wav").string();
  {
    const auto n = static_cast<size_t>(30 * kSr);
    AudioBuffer b(2, n);
    for (size_t i = 0; i < n; ++i) {
      const double ph = 2 * kPi * static_cast<double>(i) / 8192.0;
      b.data[i] = static_cast<float>(0.5 * std::sin(ph));
      b.data[n + i] = static_cast<float>(0.5 * std::cos(ph));
    }
    writeWav(track, b, static_cast<int>(kSr), 24);
  }
  for (const Ref& r : kRefs) {
    const Gesture* g = nullptr;
    for (const Gesture& k : kGestures)
      if (std::strcmp(k.name, r.name) == 0) g = &k;
    if (!g) continue;
    const auto gl = glTravel(track, *g);
    const size_t n = std::min(gl.size() / 10, r.travel.size());
    if (const char* dmp = std::getenv("GL_PMIX_DUMP"); dmp && std::strcmp(dmp, r.name) == 0)  // (scratch tooling)
      for (size_t k = 0; k < n; ++k) std::printf("dump %zu %.0f %.0f\n", k * 10, gl[k * 10], r.travel[k]);
    // best shift (Gridline later by -20..60 ms, 1 ms steps), travel error after it (ms of record)
    double best = 1e300;
    int shift = 0;
    for (int sh = -20; sh <= 60; ++sh) {  // (ms)
      double e = 0;
      int m = 0;
      for (size_t k = 0; k < n; ++k) {
        const auto j = static_cast<long>(k) * 10 + sh;
        if (j < 0 || j >= static_cast<long>(gl.size())) continue;
        e += (gl[static_cast<size_t>(j)] - r.travel[k]) * (gl[static_cast<size_t>(j)] - r.travel[k]);
        ++m;
      }
      e = m ? std::sqrt(e / m) / kSr * 1000.0 : 1e300;
      if (e < best) best = e, shift = sh;
    }
    const double restGl = gl[(n - 1) * 10], restRef = r.travel[n - 1];
    const bool playing = g->play != 0;
    // (where it ends: within 600 frames (a playing deck 1100: it runs on), or within the travel of
    // 30 ms at the speed the reference had when the hand let go: the lag the editor's frame adds to
    // a record let go while it moves)
    const auto kr = static_cast<size_t>(std::lround(g->holdMs / 10.0));
    const double atRelease = kr >= 1 && kr < n ? std::fabs(r.travel[kr] - r.travel[kr - 1]) * 3.0 : 0.0;
    // (c080 round 5: a steady hand on a playing record is followed along its path a frame and an
    // audio block back, so it lets go up to about 40 ms of record behind the reference: 1800)
    const double restTol = std::max({playing ? 1800.0 : 600.0, atRelease});
    std::printf("%-18s shift %3d ms  rms after shift %6.2f ms  rest %9.1f vs %9.1f frames\n", r.name, shift, best, restGl, restRef);
    expect(shift >= 0 && shift <= 40, (std::string("mouse vs reference loop: the record follows the hand 0..40 ms later: ") + r.name).c_str());
    // (a hand held still grabs, stops and lets go of a playing record exactly as the reference does)
    const double tol = std::strcmp(r.name, "hold_playing") == 0 ? 1.0 : 14.0;
    expect(best < tol, (std::string("mouse vs reference loop: the travel matches after the shift: ") + r.name).c_str());
    expect(std::fabs(restGl - restRef) <= restTol, (std::string("mouse vs reference loop: the record ends where the reference's does: ") + r.name).c_str());
  }
  fs::remove_all(tmp, ec);
  return finish();
}
