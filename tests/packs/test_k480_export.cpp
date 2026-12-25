// Gridline K-480 S7: surround export. A 5.1 / 7.1 song renders to 6 / 8 planes (the bed in WAVE_FORMAT_EXTENSIBLE
// order); WAV files above two channels carry the extensible header and channel mask (5.1 0x60F, 7.1 0x63F);
// FLAC carries 6 / 8 independent channels; Headphones and the stereo fold-down render two planes; every
// stereo export stays byte-identical to before (digests pinned from the code before S7).
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>
#include "../Check.h"
#include "../../third_party/dr_libs/dr_flac.h"
#include "core/Project.h"
#include "core/Song.h"
#include "core/flp/FlpExport.h"
#include "engine/Effects.h"
#include "engine/Export.h"
#include "engine/ExportJob.h"
#include "engine/Render.h"
#include "engine/Spatial.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

uint64_t fnv(const void* p, size_t n, uint64_t h = 1469598103934665603ull) {
  const auto* b = static_cast<const uint8_t*>(p);
  for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  return h;
}
std::vector<uint8_t> readAll(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
std::string tmp(const std::string& name) { return (fs::temp_directory_path() / ("gl_k480_export_" + name)).string(); }

// Stereo: the demo song's export render and its WAV / FLAC files, byte for byte as before S7.
constexpr uint64_t kStereoRender = 10905899574641588308ull, kStereoWav24 = 4915557107130457358ull, kStereoWav32 = 796309779975635835ull,
                   kStereoFlac = 11912603140265164892ull;

void testStereoUnchanged() {
  Song s;
  std::string err;
  if (!loadProject("tests/fixtures/test_song.gridline.json", s, &err)) {
    expect(false, ("the demo song loads: " + err).c_str());
    return;
  }
  RenderJob job;
  job.sampleRate = 44100;
  const RenderResult r = renderAudio(s, job);
  expect(r.error.empty() && r.audio.channels == 2 && r.audio.frames > 0, "stereo: the demo song renders two planes");
  const uint64_t hr = fnv(r.audio.data.data(), r.audio.data.size() * sizeof(float));
  uint64_t hw24 = 0, hw32 = 0, hf = 0;
  for (int k = 0; k < 3; ++k) {
    AudioFileOptions o;
    o.format = k == 2 ? ExportFormat::Flac : ExportFormat::Wav;
    o.bits = k == 1 ? 32 : 24;
    const std::string p = tmp(k == 2 ? "st.flac" : k == 1 ? "st32.wav" : "st24.wav");
    expect(writeAudioFile(p, r.audio, 44100, o, &err), ("stereo: writes " + p).c_str());
    const std::vector<uint8_t> b = readAll(p);
    (k == 0 ? hw24 : k == 1 ? hw32 : hf) = fnv(b.data(), b.size());
    fs::remove(p);
  }
  std::printf("# stereo digests: render %llu wav24 %llu wav32 %llu flac %llu\n", static_cast<unsigned long long>(hr),
              static_cast<unsigned long long>(hw24), static_cast<unsigned long long>(hw32), static_cast<unsigned long long>(hf));
  expect(hr == kStereoRender, "stereo: the export render is byte-identical to before");
  expect(hw24 == kStereoWav24, "stereo: the 24-bit WAV is byte-identical to before");
  expect(hw32 == kStereoWav32, "stereo: the 32-bit float WAV is byte-identical to before");
  expect(hf == kStereoFlac, "stereo: the FLAC is byte-identical to before");
}

constexpr int kRate = 48000;

// The test effect: a steady 300 Hz sine (0.25 peak) on insert 1.
class TestSine final : public Effect {
 public:
  void process(const PluginState&, const ProcessContext&, float* L, float* R, int n) override {
    for (int i = 0; i < n; ++i, ++t_) L[i] = R[i] = static_cast<float>(0.25 * std::sin(6.283185307179586 * 300.0 * static_cast<double>(t_) / kRate));
  }
  void reset() override { t_ = 0; }

 private:
  long t_ = 0;
};
std::unique_ptr<Effect> testFactory(const std::string& type) {
  if (type == "test.sine") return std::make_unique<TestSine>();
  return nullptr;
}
Song sineSong(SurroundLayout layout, double az) {
  Song s = makeEmptySong();
  s.mixer[1].slots[0].plugin.type = "test.sine";
  s.mixer[1].slots[0].plugin.params = {300.0f, 0.0f};
  s.surround.layout = layout;
  s.mixer[1].az = static_cast<float>(az);
  s.mixer[1].placed = true;
  s.mixer[1].spread = 0.0f;  // a point source: one speaker (or one pair) only
  return s;
}
RenderResult renderPattern(const Song& s, int channels, spatial::ListenOn listen = spatial::ListenOn::Speakers) {
  RenderJob job;
  job.sampleRate = kRate;
  job.scope = RenderScope::Pattern;
  job.pattern = s.patterns[0].id;
  job.channels = channels;
  job.listen = listen;
  return renderAudio(s, job);
}
double peak(const AudioBuffer& a, size_t ch) {
  double p = 0;
  for (size_t i = 0; i < a.frames; ++i) p = std::max(p, static_cast<double>(std::fabs(a.plane(ch)[i])));
  return p;
}

// The export render fills one plane per bed channel, in WAVE_FORMAT_EXTENSIBLE order.
void testBedRender() {
  const RenderResult a = renderPattern(sineSong(SurroundLayout::S51, -110), 6);
  expect(a.error.empty() && a.audio.channels == 6 && a.audio.frames > 0, "5.1: the export render has six planes");
  expect(peak(a.audio, spatial::kBackL) > 0.1 && peak(a.audio, spatial::kL) < 1e-4 && peak(a.audio, spatial::kR) < 1e-4 &&
             peak(a.audio, spatial::kBackR) < 1e-4,
         "5.1: a track at -110 plays in Ls alone (front L is the bed's, not the fold-down)");
  const RenderResult b = renderPattern(sineSong(SurroundLayout::S71, -150), 8);
  expect(b.audio.channels == 8 && peak(b.audio, spatial::kBackL) > 0.1 && peak(b.audio, spatial::kSideL) < 1e-4,
         "7.1: eight planes, a track at -150 plays in Lb (channel 5)");
  std::printf("# 7.1 at -150: ch %zu, peaks", b.audio.channels);
  for (size_t c = 0; c < b.audio.channels; ++c) std::printf(" %.4f", peak(b.audio, c));
  std::printf("\n");
  const RenderResult c = renderPattern(sineSong(SurroundLayout::S71, 90), 8);
  expect(peak(c.audio, spatial::kSideR) > 0.1 && peak(c.audio, spatial::kL) < 1e-4, "7.1: a track at 90 plays in Rs (channel 8)");
  // The fold-down render: two planes, the bed folded (ITU-R BS.775) exactly as the six-plane render folds.
  const RenderResult f = renderPattern(sineSong(SurroundLayout::S51, -110), 2, spatial::ListenOn::StereoFold);
  std::vector<float> fl(a.audio.frames), fr(a.audio.frames);
  const float* in[spatial::kMaxBed] = {};
  for (size_t ch = 0; ch < 6; ++ch) in[ch] = a.audio.plane(ch);
  spatial::foldDown(spatial::Layout::S51, in, fl.data(), fr.data(), static_cast<int>(a.audio.frames));
  double d = 0;
  for (size_t i = 0; i < std::min(fl.size(), f.audio.frames); ++i) d = std::max(d, static_cast<double>(std::fabs(fl[i] - f.audio.plane(0)[i])));
  expect(f.audio.channels == 2 && f.audio.frames == a.audio.frames && d < 1e-5, "fold-down render: two planes, the six folded");
  const RenderResult h = renderPattern(sineSong(SurroundLayout::S51, -110), 2, spatial::ListenOn::Headphones);
  std::printf("# headphones: ch %zu L %.4f R %.4f\n", h.audio.channels, peak(h.audio, 0), peak(h.audio, 1));
  // The ears, not the fold-down: the fold puts a source at -110 in L alone, the far ear still hears it
  // (at 300 Hz the head shadows only about 1 dB), the near ear louder.
  expect(h.audio.channels == 2 && peak(f.audio, 1) < 1e-4 && peak(h.audio, 1) > 0.05 && peak(h.audio, 0) > peak(h.audio, 1),
         "headphones render: two ears, both hear a source at -110, the left louder");
  const RenderResult st = renderPattern(sineSong(SurroundLayout::Off, 0), 6);
  expect(st.audio.channels == 6 && peak(st.audio, 2) == 0 && peak(st.audio, 0) > 0.1, "surround off, six planes asked: stereo in L/R, the rest silent");
}

uint16_t le16(const std::vector<uint8_t>& b, size_t at) { return static_cast<uint16_t>(b[at] | b[at + 1] << 8); }
uint32_t le32(const std::vector<uint8_t>& b, size_t at) {
  return static_cast<uint32_t>(b[at]) | static_cast<uint32_t>(b[at + 1]) << 8 | static_cast<uint32_t>(b[at + 2]) << 16 | static_cast<uint32_t>(b[at + 3]) << 24;
}

// WAV above two channels: WAVE_FORMAT_EXTENSIBLE with the channel mask; stereo keeps the plain header.
void testWavExtensible() {
  const uint8_t kGuidTail[14] = {0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
  for (int k = 0; k < 2; ++k) {
    const int ch = k == 0 ? 6 : 8, bits = k == 0 ? 24 : 32;
    const RenderResult r = renderPattern(sineSong(k == 0 ? SurroundLayout::S51 : SurroundLayout::S71, 30), ch);
    AudioFileOptions o;
    o.bits = bits;
    std::string err;
    const std::string p = tmp(std::to_string(ch) + ".wav");
    expect(writeAudioFile(p, r.audio, kRate, o, &err), ("writes the " + std::to_string(ch) + "-channel WAV").c_str());
    const std::vector<uint8_t> b = readAll(p);
    fs::remove(p);
    const std::string what = std::to_string(ch) + " channels, " + std::to_string(bits) + "-bit: ";
    expect(b.size() > 80 && std::memcmp(b.data() + 12, "fmt ", 4) == 0 && le32(b, 16) == 40, (what + "a 40-byte fmt chunk").c_str());
    if (b.size() <= 80) continue;
    expect(le16(b, 20) == 0xFFFE && le16(b, 22) == ch && le16(b, 36) == 22, (what + "WAVE_FORMAT_EXTENSIBLE, cbSize 22").c_str());
    expect(le16(b, 34) == bits && le16(b, 38) == bits, (what + "container and valid bits").c_str());
    expect(le32(b, 40) == (ch == 6 ? 0x60Fu : 0x63Fu), (what + "the channel mask (5.1 0x60F, 7.1 0x63F)").c_str());
    expect(le16(b, 44) == (bits == 32 ? 3 : 1) && std::memcmp(b.data() + 46, kGuidTail, 14) == 0,
           (what + "the PCM / float sub-format GUID").c_str());
    size_t at = 60;  // after the 40-byte fmt chunk
    while (at + 8 <= b.size() && std::memcmp(b.data() + at, "data", 4) != 0) at += 8 + le32(b, at + 4) + (le32(b, at + 4) & 1);
    expect(at + 8 <= b.size() && le32(b, at + 4) == r.audio.frames * static_cast<size_t>(ch) * static_cast<size_t>(bits / 8),
           (what + "every frame's channels in the data").c_str());
  }
}

// FLAC with 6 / 8 independent channels: decodes to the same quantised planes.
void testFlacChannels() {
  for (int ch : {6, 8}) {
    const RenderResult r = renderPattern(sineSong(ch == 6 ? SurroundLayout::S51 : SurroundLayout::S71, ch == 6 ? -110 : -150), ch);
    AudioFileOptions o;
    o.format = ExportFormat::Flac;
    o.bits = 24;
    o.dither = DitherMode::None;
    std::string err;
    const std::string p = tmp(std::to_string(ch) + ".flac");
    expect(writeAudioFile(p, r.audio, kRate, o, &err), ("writes the " + std::to_string(ch) + "-channel FLAC").c_str());
    unsigned int dch = 0, drate = 0;
    drflac_uint64 dframes = 0;
    float* d = drflac_open_file_and_read_pcm_frames_f32(p.c_str(), &dch, &drate, &dframes, nullptr);
    fs::remove(p);
    expect(d && dch == static_cast<unsigned>(ch) && drate == kRate && dframes == r.audio.frames,
           ("FLAC " + std::to_string(ch) + ": channels, rate and length read back").c_str());
    double e = 0;
    for (size_t i = 0; d && i < r.audio.frames; ++i)
      for (int c = 0; c < ch; ++c) e = std::max(e, static_cast<double>(std::fabs(d[i * static_cast<size_t>(ch) + static_cast<size_t>(c)] - r.audio.plane(static_cast<size_t>(c))[i])));
    expect(d && e < 2.0 / 8388608.0, ("FLAC " + std::to_string(ch) + ": every channel decodes to its plane (24-bit)").c_str());
    drflac_free(d, nullptr);
  }
}

// The export job: a 5.1 song exported with six channels writes a six-channel WAV; a lossy format gets the
// stereo fold-down (no multichannel MP3 / Ogg / AAC / Opus yet).
void testExportJob() {
  const Song s = sineSong(SurroundLayout::S51, -110);
  ExportSettings e;
  e.render.sampleRate = kRate;
  e.render.scope = RenderScope::Pattern;
  e.render.pattern = s.patterns[0].id;
  e.render.channels = 6;
  e.folder = tmp("job");
  e.baseName = "bed";
  e.tempoInfo = false;
  e.markers = false;
  fs::remove_all(e.folder);
  const ExportOutcome out = runExport(s, e);
  const std::vector<uint8_t> b = readAll((fs::path(e.folder) / "bed.wav").string());
  expect(out.errors.empty() && b.size() > 48 && le16(b, 22) == 6 && le32(b, 40) == 0x60F, "export job: a six-channel WAV of the 5.1 song");
  fs::remove_all(e.folder);
  AudioBuffer six(6, 64);
  for (size_t c = 0; c < 6; ++c)
    for (size_t i = 0; i < 64; ++i) six.plane(c)[i] = 0.1f * static_cast<float>(c + 1);
  const AudioBuffer two = foldForFormat(six, ExportFormat::Mp3);
  const AudioBuffer same = foldForFormat(six, ExportFormat::Flac);
  float fl = 0, fr = 0;
  const float* in[spatial::kMaxBed] = {six.plane(0), six.plane(1), six.plane(2), six.plane(3), six.plane(4), six.plane(5)};
  spatial::foldDown(spatial::Layout::S51, in, &fl, &fr, 1);
  expect(two.channels == 2 && std::fabs(two.plane(0)[0] - fl) < 1e-6f && std::fabs(two.plane(1)[0] - fr) < 1e-6f,
         "a lossy format gets the 5.1 bed folded to stereo");
  expect(same.channels == 6 && same.data == six.data, "WAV / FLAC keep every channel");
}

// The FL project export: FL has no surround, so placed tracks are reported (their stereo pan is written as is).
void testFlReport() {
  Song s = sineSong(SurroundLayout::S71, -150);
  s.mixer[2].placed = true;
  s.mixer[2].az = 60;
  const float pan = s.mixer[1].pan;
  flp::Bytes out;
  flp::ExportReport rep;
  expect(flp::exportFlp(s, out, rep, flp::ExportOptions{}) && !out.empty(), "FL export: the 7.1 song writes");
  const auto it = rep.counts.find("mixer: surround positions not exported (each track's stereo pan is kept)");
  expect(it != rep.counts.end() && it->second == 2, "FL export: reports the two placed tracks");
  expect(s.mixer[1].pan == pan, "FL export: the song's own pan is untouched");
  flp::ExportReport off;
  flp::exportFlp(sineSong(SurroundLayout::Off, -150), out, off, flp::ExportOptions{});
  bool any = false;
  for (const auto& c : off.counts) any = any || c.first.find("surround") != std::string::npos;
  expect(!any, "FL export: surround off, no surround line");
}

}  // namespace

int main() {
  setTestEffectFactory(&testFactory);
  testStereoUnchanged();
  testBedRender();
  testWavExtensible();
  testFlacChannels();
  testExportJob();
  testFlReport();
  return finish();
}
