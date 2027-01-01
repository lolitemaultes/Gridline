// Gridline - K-541 Furrow: what its window shows is what sounds. The notch map's marks are held against the effect's own
// answer to a click, in Glide and Shift, with layers and at two sample rates; the running picture against pure tones.
#include <algorithm>
#include <cmath>
#include <complex>
#include <memory>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "core/Song.h"
#include "engine/Effects.h"
#include "packs/furrow/furrow.h"
#include "packs/furrow/furrow_view.h"

using namespace gl;
namespace fw = gl::packs::furrow;
namespace gl::packs::furrow {
bool liveView(const Effect* fx, Live& out);
bool hitsView(const Effect* fx, Hits& out);
}

namespace {

void check(bool ok, const std::string& what) { expect(ok, what.c_str()); }

using Sets = std::vector<std::pair<int, float>>;
PluginState state(const Sets& sets) {
  PluginState st;
  st.type = "gl.furrow";
  normalizePluginState(st);
  for (const auto& [p, v] : sets) st.params[static_cast<size_t>(p)] = v;
  return st;
}

void run(Effect& fx, const PluginState& st, std::vector<float>& l, std::vector<float>& r, double fs) {
  ProcessContext ctx;
  ctx.sampleRate = fs, ctx.tempo = 120;
  for (size_t i = 0; i < l.size(); i += 256) fx.process(st, ctx, l.data() + i, r.data() + i, static_cast<int>(std::min<size_t>(256, l.size() - i)));
}

void notches(const std::string& name, Sets sets, double fs) {
  sets.push_back({fw::FwAuto, 0});
  const PluginState st = state(sets);
  const auto fx = createEffect("gl.furrow");
  fw::Live live;
  check(!fw::liveView(fx.get(), live), name + ": nothing to show before it has run");
  // The motion runs for a second and stops; then the answer to one click.
  std::vector<float> a(static_cast<size_t>(fs)), b = a;
  run(*fx, st, a, b, fs);
  PluginState still = st;
  still.params[fw::FwRate] = 0;
  a.assign(a.size(), 0), b = a;
  run(*fx, still, a, b, fs);
  std::fill(a.begin(), a.end(), 0.0f), b = a;
  a[0] = b[0] = 1;
  run(*fx, still, a, b, fs);
  check(fw::liveView(fx.get(), live), name + ": the effect says where it stands");
  fw::NotchView view;
  view.work(live);
  auto level = [&](double hz) {
    std::complex<double> sum = 0;
    const std::complex<double> step = std::polar(1.0, -2 * fw::kPi * hz / fs);
    std::complex<double> w = 1;
    for (const float x : a) sum += static_cast<double>(x) * w, w *= step;
    return std::abs(sum);
  };
  // As many marks as the sound has quiet places, each where the sound has one, as deep as it is there.
  constexpr int kN = fw::NotchView::kPoints;
  std::vector<double> heard(kN);
  for (int i = 0; i < kN; ++i) heard[static_cast<size_t>(i)] = level(fw::axisHz((i + 0.5) / kN));
  std::vector<double> places;
  for (int i = 1; i + 1 < kN; ++i)
    if (heard[static_cast<size_t>(i)] < heard[static_cast<size_t>(i - 1)] && heard[static_cast<size_t>(i)] <= heard[static_cast<size_t>(i + 1)] && heard[static_cast<size_t>(i)] <= 0.7) places.push_back((i + 0.5) / kN);
  check(view.count > 0 && std::abs(view.count - static_cast<int>(places.size())) <= 0, name + ": " + std::to_string(view.count) + " marks, " + std::to_string(places.size()) + " heard");
  double off = 0, deep = 0;
  for (int i = 0; i < view.count; ++i) {
    double nearest = 1;
    for (const double p : places) nearest = std::min(nearest, std::fabs(p - static_cast<double>(view.at[i])));
    off = std::max(off, nearest);
    deep = std::max(deep, std::fabs(1 - static_cast<double>(view.depth[i]) - heard[static_cast<size_t>(std::clamp(static_cast<int>(view.at[i] * kN), 0, kN - 1))]));
  }
  check(off < 1.5 / kN, name + ": every mark stands where the sound is quietest (off by " + std::to_string(off * kN) + " points)");
  check(deep < 0.02, name + ": as deep as it sounds (off by " + std::to_string(deep) + ")");
}

void picture() {
  auto place = [](double hz, double fs) {
    ScopeTap tap;
    std::vector<float> x(16384);
    for (size_t i = 0; i < x.size(); ++i) x[i] = 0.25f * static_cast<float>(std::sin(2 * fw::kPi * hz * static_cast<double>(i) / fs));
    tap.write(x.data(), x.data(), static_cast<int>(x.size()));
    fw::SpectrumRow row;
    std::vector<uint8_t> out(fw::SpectrumRow::kColumns);
    check(row.work(tap, fs, out.data()), "a line of the picture");
    const auto top = *std::max_element(out.begin(), out.end());
    const auto first = std::find(out.begin(), out.end(), top), last = std::find(out.rbegin(), out.rend(), top).base();
    return std::pair<double, int>(fw::axisHz((0.5 * static_cast<double>((first - out.begin()) + (last - out.begin()))) / fw::SpectrumRow::kColumns), top);
  };
  for (const double fs : {44100.0, 96000.0})
    for (const double hz : {55.0, 440.0, 1000.0, 9000.0}) {
      const auto [at, top] = place(hz, fs);
      check(std::fabs(std::log2(at / hz)) < (hz < 100 ? 0.12 : 0.03), "a tone of " + std::to_string(static_cast<int>(hz)) + " Hz stands at " + std::to_string(at) + " Hz");
      check(top > 120, "and is bright (" + std::to_string(top) + ")");
    }
  ScopeTap silent;
  std::vector<float> none(16384);
  silent.write(none.data(), none.data(), 16384);
  fw::SpectrumRow row;
  std::vector<uint8_t> out(fw::SpectrumRow::kColumns, 9);
  check(row.work(silent, 48000, out.data()) && *std::max_element(out.begin(), out.end()) == 0, "silence is dark");
}

// Clicks every half second: the trigger's picture shows each at its time, above the threshold, whether or not anything
// restarts on them; and looking changes nothing in the sound.
void trigger(double fs, bool used) {
  const PluginState st = state({{fw::FwRate, 0.5f}, {fw::FwRestart, used ? static_cast<float>(fw::RestartHits) : 0.0f}});
  const auto fx = createEffect("gl.furrow"), alone = createEffect("gl.furrow");
  const std::string name = std::to_string(static_cast<int>(fs)) + (used ? " Hz, used: " : " Hz, only looked at: ");
  fw::Hits h;
  size_t at = 0;
  bool same = true;
  const size_t half = static_cast<size_t>(fs / 2);
  for (int turn = 0; turn < 70; ++turn) {  // 3.5 s, looked at 20 times a second
    std::vector<float> l(static_cast<size_t>(fs / 20)), r;
    for (float& v : l) v = 0.4f * static_cast<float>(std::exp(-static_cast<double>(at % half) / (0.02 * fs))) * (at % 2 ? 1.0f : -1.0f), ++at;
    r = l;
    std::vector<float> l2 = l, r2 = r;
    fw::hitsView(fx.get(), h);
    run(*fx, st, l, r, fs), run(*alone, st, l2, r2, fs);
    same = same && l == l2 && r == r2;
  }
  fw::hitsView(fx.get(), h);
  std::string where;
  int marks = 0;
  double off = 0;
  bool above = true;
  for (int i = 0; i < fw::Hits::kColumns; ++i)
    if (h.hit[static_cast<size_t>(i)]) {
      ++marks;
      const double ago = (fw::Hits::kColumns - i) * fw::Hits::kSeconds / fw::Hits::kColumns, step = std::fabs(ago / 0.5 - std::round(ago / 0.5)) * 0.5;
      off = std::max(off, step), where += " " + std::to_string(ago);
      above = above && static_cast<double>(*std::max_element(h.db.begin() + std::max(0, i - 1), h.db.begin() + std::min(fw::Hits::kColumns, i + 2))) >= fw::hitThreshold(0.5) - 0.01;
    }
  check(marks == 6 || marks == 7, name + "three seconds show " + std::to_string(marks) + " hits:" + where);
  check(off < 0.012, name + "each at its time (off by " + std::to_string(off) + " s)");
  check(above, name + "each above the threshold");
  check(same, name + "looking changes nothing in the sound");
}

// Span's bands and the LFOs, as the pages show them.
void lives() {
  PluginState st = state({{fw::FwSpOn, 1}});
  const auto fx = createEffect("gl.furrow");
  std::vector<float> l(48000);
  for (size_t i = 0; i < l.size(); ++i) l[i] = 0.5f * static_cast<float>(std::sin(2 * fw::kPi * 60 * static_cast<double>(i) / 48000));
  std::vector<float> r = l;
  run(*fx, st, l, r, 48000);
  fw::Live live;
  fw::liveView(fx.get(), live);
  check(std::fabs(live.spanDb[0] + 6) < 3 && live.spanDb[1] < live.spanDb[0] - 12, "a low tone fills Span's low band (" + std::to_string(live.spanDb[0]) + ", " + std::to_string(live.spanDb[1]) + " dB)");
  check(live.spanGain[0] < -1, "which tames it (" + std::to_string(live.spanGain[0]) + " dB)");
  check(live.lfoAt[0] < 0 && live.key < 0, "no LFO moves anything, no note yet");
}

}  // namespace

// The line at Focus rises with Pinch at every Spacing: the window's ring sits on it and is lifted by Pinch.
void lineAtFocus() {
  fw::NotchView view;
  bool rises = true, whole = true;
  double low = 1, high = 0;
  for (const double spacing : {0.0, 0.3, 0.6, 1.0})
    for (const double focus : {20.0, 40.0, 300.0, 900.0, 8000.0, 16000.0, 20000.0}) {
      double was = -1;
      for (double pinch = -1; pinch <= 1.001; pinch += 0.1) {
        view.line({8, focus, pinch, 1.6, spacing, 0}, 48000);
        const double now = static_cast<double>(view.lineAt(fw::axisAt(focus)));
        rises = rises && now > was - 1e-4, was = now, whole = whole && view.lineY(fw::axisAt(focus), 44) >= fw::NotchView::kRing && view.lineY(fw::axisAt(focus), 44) <= 44 - fw::NotchView::kRing, low = std::min(low, now), high = std::max(high, now);
      }
    }
  std::printf("# the line at Focus: %.2f to %.2f\n", low, high);
  check(rises && low >= 0 && high < 1, "the line at Focus rises with Pinch, at every Spacing");
  view.line({8, 900, 0, 1.6, 0, 0}, 48000);
  check(std::fabs(view.lineAt(0) - view.lineAt(0.5)) < 0.01f && std::fabs(view.lineAt(1) - view.lineAt(0.5)) < 0.01f, "evenly spread notches: a level line from end to end");
  check(whole, "the ring on it stays whole inside the map, at the lowest and the highest Pinch");
}

int main() {
  lineAtFocus();
  notches("Glide", {{fw::FwRate, 0.31f}}, 48000);
  notches("Glide, pinched and skewed", {{fw::FwRate, -0.4f}, {fw::FwPinch, 0.6f}, {fw::FwFocus, 700}, {fw::FwSkew, 60}, {fw::FwSpacing, 0.2f}}, 44100);
  notches("two layers, spread", {{fw::FwRate, 0.2f}, {fw::FwLayers, 1}, {fw::FwSpread, 0.5f}}, 48000);
  notches("Shift", {{fw::FwMode, 1}, {fw::FwRate, 0.37f}}, 48000);
  notches("Shift at 96 kHz", {{fw::FwMode, 1}, {fw::FwRate, -0.21f}, {fw::FwCount, 6}}, 96000);
  picture();
  for (const double fs : {44100.0, 96000.0})
    for (const bool used : {false, true}) trigger(fs, used);
  lives();
  // How far an LFO moves Offset: which sound comes later is said first and once, the unit once.
  check(gl::packs::furrow::offsetRange(0, 0.14, "Wet", "Dry") == "Wet 0.00 \xE2\x80\x93 0.14 ms", "Offset's range on the wet side");
  check(gl::packs::furrow::offsetRange(-0.14, 0, "Wet", "Dry") == "Dry 0.14 \xE2\x80\x93 0.00 ms", "Offset's range on the dry side");
  check(gl::packs::furrow::offsetRange(-0.1, 0.14, "Wet", "Dry") == "Dry 0.10 \xE2\x80\x93 Wet 0.14 ms", "Offset's range across zero");
  check(gl::packs::furrow::offsetRange(0.1, 0.3, "Wet", "Dry") == "Wet 0.10 \xE2\x80\x93 0.30 ms", "Offset's range away from zero");
  check(gl::packs::furrow::offsetRange(0, 0, "Wet", "Dry") == "0.00 \xE2\x80\x93 0.00 ms", "Offset's range of nothing");
  check(gl::packs::furrow::offsetRange(-10, 10, "Wet", "Dry", 1) == "Dry 10.0 \xE2\x80\x93 Wet 10.0 ms", "Offset's range where there is little room");
  return finish();
}
