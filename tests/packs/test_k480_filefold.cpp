// K-480 Q6 (user decision 12-18): folding a 5.1 / 7.1 audio file down to stereo is an explicit choice, never done
// on load. This test covers the decoder half of that choice:
//  - a plain load is unchanged: a 6- or 8-channel file plays its first two channels, bit for bit (as before);
//  - a load that asks for the fold gives the ITU-R BS.775 fold-down of every speaker channel, the same
//    spatial::foldDown the surround bed uses (engine/Spatial.h order: L, R, C, LFE, then the rear / side pairs);
//  - mono, stereo and other channel counts (3, 4) load the same either way;
//  - the file's own channel count is reported (Sample::fileChannels), so the interface can say so.
// Silent; no audio device.
#include <algorithm>
#include <cmath>
#include <iterator>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "../Check.h"
#include "../../third_party/dr_libs/dr_flac.h"
#include "engine/ChannelLayout.h"
#include "engine/Export.h"
#include "engine/Sample.h"
#include "engine/Spatial.h"
#include "engine/WavPack.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

constexpr int kRate = 48000;
constexpr size_t kFrames = 4800;

// Channel c is a sine at 200 + 150 c Hz, so every channel differs.
AudioBuffer tones(int channels) {
  AudioBuffer b(static_cast<size_t>(channels), kFrames);
  for (size_t i = 0; i < kFrames; ++i)
    for (int c = 0; c < channels; ++c)
      b.at(static_cast<size_t>(c), i) =
          static_cast<float>(0.3 * std::sin(6.283185307179586 * (200.0 + 150.0 * c) * static_cast<double>(i) / kRate));
  return b;
}

std::string tmp(const std::string& name) { return (fs::temp_directory_path() / ("gl_k480_filefold_" + name)).string(); }

// The fold-down of planes `b` (6 or 8 channels) as two vectors, by spatial::foldDown.
void fold(const AudioBuffer& b, std::vector<float>& L, std::vector<float>& R) {
  std::vector<const float*> in;
  for (size_t c = 0; c < b.channels; ++c) in.push_back(b.data.data() + c * b.frames);
  L.assign(b.frames, 0.0f), R.assign(b.frames, 0.0f);
  spatial::foldDown(b.channels == 6 ? spatial::Layout::S51 : spatial::Layout::S71, in.data(), L.data(), R.data(),
                    static_cast<int>(b.frames));
}

SampleLoadOptions folded() {
  SampleLoadOptions o;
  o.foldSurround = true;
  return o;
}

void testWav(int channels) {
  const std::string tag = "wav " + std::to_string(channels) + " ch";
  const AudioBuffer src = tones(channels);
  const std::string path = tmp(std::to_string(channels) + ".wav");
  expect(writeWavFile(path, src, kRate, 32), (tag + ": written (32-bit float)").c_str());

  std::string err;
  SamplePtr plain = loadSample(path, &err);
  expect(plain && plain->frames() == kFrames, (tag + ": a plain load works").c_str());
  if (!plain) return;
  std::vector<float> ch0(src.data.begin(), src.data.begin() + kFrames);
  std::vector<float> ch1(src.data.begin() + (channels > 1 ? kFrames : 0), src.data.begin() + (channels > 1 ? 2 : 1) * kFrames);
  expect(plain->left == ch0 && plain->right.vec() == ch1, (tag + ": a plain load is the first two channels, bit for bit").c_str());
  expect(plain->fileChannels == channels, (tag + ": the file's channel count is reported").c_str());

  SamplePtr f = loadSample(path, folded(), &err);
  expect(f && f->frames() == kFrames, (tag + ": a folded load works").c_str());
  if (!f) return;
  expect(f->fileChannels == channels, (tag + ": a folded load reports the file's channels too").c_str());
  if (channels == 6 || channels == 8) {
    std::vector<float> L, R;
    fold(src, L, R);
    expect(f->left == L && f->right.vec() == R, (tag + ": a folded load is spatial::foldDown, sample for sample").c_str());
    expect(f->left != plain->left, (tag + ": and differs from the plain load (the centre and the rears are in it)").c_str());
    // The same coefficients as the lossy exports' fold (one fold-down in Gridline).
    const AudioBuffer ex = foldForFormat(src, ExportFormat::Mp3);
    expect(ex.channels == 2 && std::vector<float>(ex.data.begin(), ex.data.begin() + kFrames) == L,
           (tag + ": the same fold as an MP3 export of the bed").c_str());
  } else {
    expect(f->left == plain->left && f->right.vec() == plain->right.vec() && f->mono() == plain->mono(),
           (tag + ": other channel counts load the same either way").c_str());
  }
  fs::remove(path);
}

void testFlac(int channels) {
  const std::string tag = "flac " + std::to_string(channels) + " ch";
  const std::string path = tmp(std::to_string(channels) + ".flac");
  AudioFileOptions o;
  o.format = ExportFormat::Flac;
  o.bits = 24;
  o.dither = DitherMode::None;
  std::string err;
  expect(writeAudioFile(path, tones(channels), kRate, o, &err), (tag + ": written").c_str());
  // The decoded planes (24-bit) as the reference.
  unsigned int ch = 0, sr = 0;
  drflac_uint64 n = 0;
  float* raw = drflac_open_file_and_read_pcm_frames_f32(path.c_str(), &ch, &sr, &n, nullptr);
  expect(raw && ch == static_cast<unsigned>(channels) && n == kFrames, (tag + ": decodes in the test").c_str());
  if (!raw) return;
  AudioBuffer dec(ch, static_cast<size_t>(n));
  for (size_t i = 0; i < n; ++i)
    for (unsigned c = 0; c < ch; ++c) dec.at(c, i) = raw[i * ch + c];
  drflac_free(raw, nullptr);

  SamplePtr plain = loadSample(path, &err);
  expect(plain && plain->left == std::vector<float>(dec.data.begin(), dec.data.begin() + kFrames),
         (tag + ": a plain load is the first channel, bit for bit").c_str());
  SamplePtr f = loadSample(path, folded(), &err);
  std::vector<float> L, R;
  fold(dec, L, R);
  expect(f && f->left == L && f->right.vec() == R, (tag + ": a folded load is spatial::foldDown").c_str());
  expect(plain && f && plain->fileChannels == channels && f->fileChannels == channels,
         (tag + ": the file's channel count is reported").c_str());
  fs::remove(path);
}

// A 5.1 file whose speakers are symmetric folds to identical L and R: it shares one channel, as mono files do.
void testSymmetricFoldIsMono() {
  AudioBuffer b(6, kFrames);
  for (size_t i = 0; i < kFrames; ++i) {
    const float v = static_cast<float>(0.2 * std::sin(0.01 * static_cast<double>(i)));
    for (size_t c = 0; c < 6; ++c) b.at(c, i) = v;
  }
  const std::string path = tmp("sym.wav");
  writeWavFile(path, b, kRate, 32);
  SamplePtr f = loadSample(path, folded());
  expect(f && f->mono(), "symmetric 5.1: the fold keeps one shared channel (like a mono file)");
  fs::remove(path);
}

// Sample::fileChannels survives copy and move (constructors and assignments), with the shared mono channel.
void testCopyMove() {
  Sample a;
  a.path = "x.wav";
  a.fileChannels = 6;
  a.left = {0.1f, 0.2f};
  a.setMono();
  Sample b(a);
  Sample c;
  c = a;
  Sample d(std::move(b));
  Sample e;
  e = std::move(c);
  expect(a.fileChannels == 6 && d.fileChannels == 6 && e.fileChannels == 6, "fileChannels: kept by copy and move");
  expect(d.mono() && e.mono() && d.right.vec() == d.left, "fileChannels: copies keep the shared channel");
  Sample f;
  expect(f.fileChannels == 0, "fileChannels: 0 for a sample not read from a file");
}

// The level of `hz` in x (Goertzel over the middle of the file), 1 = full scale.
double level(const std::vector<float>& x, double hz) {
  const size_t from = x.size() / 4, n = x.size() / 2;
  double re = 0, im = 0;
  for (size_t i = 0; i < n; ++i) {
    const double w = 6.283185307179586 * hz * static_cast<double>(i) / kRate;
    const double h = 1.0 - std::cos(6.283185307179586 * static_cast<double>(i) / static_cast<double>(n));  // (Hann)
    re += h * x[from + i] * std::cos(w), im += h * x[from + i] * std::sin(w);
  }
  return 2.0 * std::sqrt(re * re + im * im) / static_cast<double>(n);
}

// An Ogg Vorbis file keeps 5.1 / 7.1 in Vorbis's own order (L, C, R, Ls, Rs, LFE; L, C, R, sides, backs, LFE: Vorbis I,
// 4.3.9), not the WAV order. tests/fixtures/k480_vorbis51.ogg and k480_vorbis71.ogg (made with FFmpeg's libvorbis):
// L 300, R 500, C 700, LFE 90, side surrounds 1100 / 1300, 7.1's backs 1500 / 1700 Hz, one level.
void testVorbisOrder(int channels, double fileLevel) {
  const std::string tag = channels == 6 ? "vorbis 5.1: " : "vorbis 7.1: ";
  const std::string path = channels == 6 ? "tests/fixtures/k480_vorbis51.ogg" : "tests/fixtures/k480_vorbis71.ogg";
  std::string err;
  const std::vector<double> all = {300, 500, 700, 90, 1100, 1300, 1500, 1700};
  const double h = std::sqrt(0.5);
  // Every tone's level in one side, against what is wanted (in units of the file's own level).
  auto side = [&](const std::vector<float>& x, const std::vector<double>& want) {
    bool ok = true;
    for (size_t i = 0; i < all.size(); ++i) {
      const double got = level(x, all[i]) / fileLevel;
      if (std::fabs(got - want[i]) >= 0.08) ok = false, std::printf("  %g Hz: %.3f, not %.3f\n", all[i], got, want[i]);
    }
    return ok;
  };
  SamplePtr plain = loadSample(path, &err);
  expect(plain && plain->fileChannels == channels && plain->sampleRate == kRate, (tag + "the file loads").c_str());
  if (!plain) return;
  expect(side(plain->left, {1, 0, 0, 0, 0, 0, 0, 0}), (tag + "a plain load's left side is the front left, clean").c_str());
  expect(side(plain->right.vec(), {0, 1, 0, 0, 0, 0, 0, 0}), (tag + "a plain load's right side is the front right (not the centre)").c_str());
  SamplePtr f = loadSample(path, folded(), &err);
  expect(f && f->fileChannels == channels, (tag + "the file loads folded").c_str());
  if (!f) return;
  const double back = channels == 8 ? h : 0;
  expect(side(f->left, {1, 0, h, 0, h, 0, back, 0}), (tag + "folded left: front left, centre and left surrounds at -3 dB, no LFE").c_str());
  expect(side(f->right.vec(), {0, 1, h, 0, 0, h, 0, back}), (tag + "folded right: front right, centre and right surrounds at -3 dB, no LFE").c_str());
}

// K-572: 3.0, 5.0 and 6.1 Ogg files keep the centre second too; a plain load plays the front pair.
void testVorbisPlain(const char* name, int channels) {
  const std::string tag = "vorbis, " + std::to_string(channels) + " channels: ";
  std::string err;
  const SamplePtr s = loadSample(std::string("tests/fixtures/k572_vorbis") + name + ".ogg", &err);
  expect(s && s->fileChannels == channels, (tag + "the file loads").c_str());
  if (!s) return;
  expect(std::fabs(level(s->left, 300) / 0.3 - 1) < 0.1 && level(s->left, 700) < 0.03, (tag + "the left side is the front left").c_str());
  expect(std::fabs(level(s->right.vec(), 500) / 0.3 - 1) < 0.1 && level(s->right.vec(), 700) < 0.03, (tag + "the right side is the front right (not the centre)").c_str());
}

// CAF and AIFF files state their channel order: as a tag, a bitmap or a list of descriptions.
// The files here hold one steady value per speaker, 16 bit, each twice another's, so no two mixes come out alike.
constexpr int kL = 1, kR = 2, kC = 3, kLfe = 4, kLs = 5, kRs = 6, kLc = 7, kRc = 8, kCs = 9;
double val(int speaker) {
  constexpr int v[10] = {0, 500, 1000, 2000, 4000, 8000, 16000, 125, 250, 62};
  return v[speaker];
}
struct Chunk {
  uint32_t tag = 0, bitmap = 0;
  std::vector<int> list;      // descriptions
  int count = -1;             // their number as written (-1: right)
  int size = -1;              // the chunk's size as written (-1: right)
  bool none = false;          // no layout chunk
};
std::string layoutFile(bool caf, const std::vector<int>& speakers, const Chunk& c) {
  constexpr int kN = 256;
  const unsigned nc = static_cast<unsigned>(speakers.size());
  std::string b, ch;
  auto be = [](std::string& o, uint64_t v, int bytes) {
    for (int k = bytes; k-- > 0;) o.push_back(static_cast<char>((v >> (8 * k)) & 0xFF));
  };
  be(ch, c.tag, 4), be(ch, c.bitmap, 4), be(ch, c.count < 0 ? c.list.size() : static_cast<uint64_t>(c.count), 4);
  for (int s : c.list) be(ch, static_cast<uint64_t>(s), 4), ch.append(16, '\0');
  const uint64_t audio = uint64_t{kN} * nc * 2, chSize = c.size < 0 ? ch.size() : static_cast<uint64_t>(c.size);
  auto layout = [&] {
    if (!c.none) b += caf ? "chan" : "CHAN", be(b, chSize, caf ? 8 : 4), b += ch;
  };
  if (caf) {
    b = std::string("caff\0\1\0\0desc", 12);
    be(b, 32, 8), be(b, 0x40E7700000000000ull, 8), b += "lpcm", be(b, 0, 4), be(b, nc * 2, 4), be(b, 1, 4), be(b, nc, 4), be(b, 16, 4);
    if (c.size < 0) layout();
    b += "data", be(b, audio + 4, 8), be(b, 0, 4);
  } else {
    b = "FORM", be(b, 0, 4), b += "AIFFCOMM", be(b, 18, 4), be(b, nc, 2), be(b, kN, 4), be(b, 16, 2), be(b, 0x400E, 2), be(b, 0xBB80000000000000ull, 8);
    if (c.size < 0) layout();
    b += "SSND", be(b, audio + 8, 4), be(b, 0, 8);
  }
  for (int i = 0; i < kN; ++i)
    for (int s : speakers) be(b, static_cast<uint64_t>(val(s)), 2);
  if (c.size >= 0) layout();  // a damaged chunk stands last, so the audio itself is whole
  if (!caf)
    for (int k = 0; k < 4; ++k) b[4 + static_cast<size_t>(k)] = static_cast<char>(((b.size() - 8) >> (8 * (3 - k))) & 0xFF);
  const std::string path = tmp(caf ? "layout.caf" : "layout.aiff");
  std::ofstream(path, std::ios::binary).write(b.data(), static_cast<std::streamsize>(b.size()));
  return path;
}

// What a file plays: the speakers `first` and `second` when plain; `left` and `right` (levels) folded.
void expectPlays(const std::string& path, const std::string& tag, int channels, int first, int second, double left, double right) {
  std::string err;
  const SamplePtr plain = loadSample(path, &err), f = loadSample(path, folded(), &err);
  auto is = [](const std::vector<float>& x, double v) {
    return x.size() >= 256 && std::all_of(x.begin(), x.begin() + 256, [&](float y) { return std::fabs(y - v / 32768) < 2e-4; });
  };
  expect(plain && f && plain->fileChannels == channels && f->fileChannels == channels, (tag + "the file loads").c_str());
  if (!plain || !f) return;
  expect(is(plain->left, val(first)) && is(plain->right.vec(), val(second)), (tag + "plain: the pair it should play").c_str());
  expect(is(f->left, left) && is(f->right.vec(), right), (tag + "folded: every speaker in its place").c_str());
}

void testLayouts() {
  const double h = std::sqrt(0.5);
  const double fl = val(kL) + h * (val(kC) + val(kLs)), fr = val(kR) + h * (val(kC) + val(kRs)), wl = fl + h * val(kLc), wr = fr + h * val(kRc);
  auto raw = [&](const std::vector<int>& s, double& l, double& r) {  // 5.1 read as the WAV order, whatever the speakers are
    l = val(s[0]) + h * (val(s[2]) + val(s[4])), r = val(s[1]) + h * (val(s[2]) + val(s[5]));
  };
  const std::vector<int> o121 = {kL, kR, kC, kLfe, kLs, kRs}, o122 = {kL, kR, kLs, kRs, kC, kLfe}, o123 = {kL, kC, kR, kLs, kRs, kLfe},
                         o124 = {kC, kL, kR, kLs, kRs, kLfe}, o126 = {kL, kR, kC, kLfe, kLs, kRs, kLc, kRc},
                         o127 = {kC, kLc, kRc, kL, kR, kLs, kRs, kLfe};
  for (bool caf : {true, false}) {
    const std::string t = caf ? "caf, " : "aiff, ";
    const std::string ext = caf ? ".caf" : ".aiff";
    // Files another program (libsndfile 1.2.2) wrote, its own channel maps choosing the tag.
    for (const char* n : {"122", "123", "124"})
      expectPlays(std::string("tests/fixtures/k572_") + n + ext, t + "libsndfile's order " + n + ": ", 6, kL, kR, fl, fr);
    auto tagged = [&](uint32_t k, const std::vector<int>& s, double l, double r) {
      Chunk c;
      c.tag = (k << 16) | static_cast<uint32_t>(s.size());
      expectPlays(layoutFile(caf, s, c), t + "tag " + std::to_string(k) + ": ", static_cast<int>(s.size()), kL, kR, l, r);
    };
    tagged(121, o121, fl, fr), tagged(122, o122, fl, fr), tagged(123, o123, fl, fr), tagged(124, o124, fl, fr);
    tagged(126, o126, wl, wr), tagged(127, o127, wl, wr);
    Chunk bits;
    bits.tag = 0x10000, bits.bitmap = 0x3F;
    expectPlays(layoutFile(caf, o121, bits), t + "bitmap 5.1: ", 6, kL, kR, fl, fr);
    bits.bitmap = 0xFF;
    expectPlays(layoutFile(caf, o126, bits), t + "bitmap 7.1: ", 8, kL, kR, wl, wr);
    // A list of descriptions (user decision 12-22): the fold follows it, and a plain load plays its front left and right.
    for (const auto& s : {o121, o122, o123, o124, o127}) {
      Chunk c;
      c.list = s;
      const bool wide = s.size() == 8;
      expectPlays(layoutFile(caf, s, c), t + "descriptions, " + std::to_string(s[0]) + std::to_string(s[1]) + std::to_string(s[2]) + ": ", static_cast<int>(s.size()), kL, kR, wide ? wl : fl, wide ? wr : fr);
    }
    // 3.0, 4.0 and 5.0 files whose tag puts the centre first or second play their front left and right too.
    for (const auto& [k, o] : std::vector<std::pair<uint32_t, std::vector<int>>>{{114, {kC, kL, kR}}, {116, {kC, kL, kR, kCs}}, {119, {kL, kC, kR, kLs, kRs}}, {120, {kC, kL, kR, kLs, kRs}}}) {
      Chunk c;
      c.tag = (k << 16) | static_cast<uint32_t>(o.size());
      expectPlays(layoutFile(caf, o, c), t + "tag " + std::to_string(k) + ": ", static_cast<int>(o.size()), kL, kR, val(kL), val(kR));
    }
    // A tag of 3 to 5 channels that already starts with the front pair, and one not known: the first two, as before.
    for (const auto& [k, o] : std::vector<std::pair<uint32_t, std::vector<int>>>{{113, {kL, kR, kC}}, {117, {kL, kR, kC, kLs, kRs}}, {118, {kL, kR, kLs, kRs, kC}}, {201, {kC, kL, kR}}}) {
      Chunk c;
      c.tag = (k << 16) | static_cast<uint32_t>(o.size());
      expectPlays(layoutFile(caf, o, c), t + "tag " + std::to_string(k) + ", as before: ", static_cast<int>(o.size()), o[0], o[1], val(o[0]), val(o[1]));
    }
    // Not known, or damaged: as if nothing was stated.
    double l = 0, r = 0;
    raw(o123, l, r);
    std::vector<std::pair<std::string, Chunk>> odd(12);
    odd[0].first = "no layout", odd[0].second.none = true;
    odd[1].first = "an unknown tag", odd[1].second.tag = (200u << 16) | 6;
    odd[2].first = "a tag for 8 channels", odd[2].second.tag = (127u << 16) | 8;
    odd[3].first = "a bitmap of 5 speakers", odd[3].second.tag = 0x10000, odd[3].second.bitmap = 0x1F;
    odd[4].first = "a speaker named twice", odd[4].second.list = {kL, kC, kR, kLs, kLs, kLfe};
    odd[5].first = "unknown speakers", odd[5].second.list = {kL, kC, kR, 200, 201, kLfe};
    odd[6].first = "more descriptions than there are", odd[6].second.list = {kL, kC}, odd[6].second.count = 6;
    odd[7].first = "a huge number of descriptions", odd[7].second.list = o123, odd[7].second.count = 0x7FFFFFFF;
    odd[8].first = "a chunk cut after the tag", odd[8].second.tag = (123u << 16) | 6, odd[8].second.size = 4;
    odd[9].first = "an empty chunk", odd[9].second.tag = (123u << 16) | 6, odd[9].second.size = 0;
    odd[10].first = "a chunk longer than the file", odd[10].second.tag = (123u << 16) | 6, odd[10].second.size = 0x7FFFFFF0;
    odd[11].first = "descriptions for 5 channels", odd[11].second.list = {kL, kC, kR, kLs, kRs};
    for (const auto& [name, c] : odd) expectPlays(layoutFile(caf, o123, c), t + name + ": ", 6, o123[0], o123[1], l, r);
    // The chunk reader alone, on every shortened copy of a file (the sanitizer build sees any read past the end).
    Chunk c;
    c.list = o123;
    std::ifstream is(layoutFile(caf, o123, c), std::ios::binary);
    const std::string whole((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
    is.close();  // Windows removes no file that is still open
    size_t known = 0;
    for (size_t n = 0; n < 400; ++n) {
      const std::vector<uint8_t> cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n));
      known += chanlayout::read(cut.data(), cut.size(), 6).speakers.empty() ? 0 : 1;
    }
    expect(known > 0 && known < 400, (t + "a file cut short anywhere is read safely").c_str());
    fs::remove(tmp(caf ? "layout.caf" : "layout.aiff"));
  }
  // The computer's own decoder (macOS, Windows) and FFmpeg, whichever are here: both must hand the channels over in the
  // WAV order. What they gave is printed: the levels are left 0.1, right 0.2, centre 0.3 ..., the tones left 400 Hz,
  // right 600, centre 900, low 60, surrounds 1300 and 1700.
  for (AacRoute route : {AacRoute::System, AacRoute::Program}) {
    const char* who = route == AacRoute::System ? "the system's decoder" : "FFmpeg";
    setAacRouteForTests(route);
    // A compressed CAF (Apple Lossless, made with ffmpeg; its tag set to 124, the order inside the stream): its decoder
    // sorts the channels, so the tag must not sort them again.
    std::string err;
    const std::string alac = "tests/fixtures/k572_alac.caf";
    const SamplePtr plain = loadSample(alac, &err), f = loadSample(alac, folded(), &err);
    if (!plain || !f) {
      std::printf("# Apple Lossless with %s: not on this computer (%s)\n", who, err.c_str());
    } else {
      const size_t mid = plain->frames() / 2;
      const double pl = static_cast<double>(plain->left[mid]), pr = static_cast<double>(plain->right.vec()[mid]);
      const double dl = static_cast<double>(f->left[mid]), dr = static_cast<double>(f->right.vec()[mid]);
      std::printf("# Apple Lossless with %s: plain %.4f %.4f, folded %.4f %.4f\n", who, pl, pr, dl, dr);
      expect(std::fabs(pl - 0.1) < 1e-3 && std::fabs(pr - 0.2) < 1e-3, "alac caf, tag 124: plain: the front pair, sorted once");
      expect(std::fabs(dl - (0.1 + h * 0.8)) < 1e-3 && std::fabs(dr - (0.2 + h * 0.9)) < 1e-3, "alac caf, tag 124: folded: sorted once");
    }
    // AAC 5.1 in an .m4a (one tone per speaker, all equally loud): the same. Made at 384 kbit/s: there the tones stay within
    // 1 % of each other wherever a decoder starts; at 160 kbit/s the centre was up to 8 % quieter than the left.
    const std::string aac = "tests/fixtures/k480_aac51.m4a";
    const SamplePtr a = loadSample(aac, &err), b = loadSample(aac, folded(), &err);
    if (!a || !b || a->fileChannels != 6) {
      std::printf("# AAC 5.1 with %s: not on this computer (%s, %d channels)\n", who, err.c_str(), a ? a->fileChannels : 0);
      continue;
    }
    const double tone[] = {400, 600, 900, 60, 1300, 1700};
    auto level = [&](const std::vector<float>& x, double hz) {
      double re = 0, im = 0;
      const size_t from = x.size() / 4, n = 9600;  // (0.2 s: whole periods of every tone)
      for (size_t i = 0; i < n && from + i < x.size(); ++i) {
        const double ph = 6.283185307179586 * hz * static_cast<double>(i) / kRate;
        re += static_cast<double>(x[from + i]) * std::cos(ph), im += static_cast<double>(x[from + i]) * std::sin(ph);
      }
      return 2 * std::hypot(re, im) / static_cast<double>(n);
    };
    double got[4][6];
    const std::vector<float>* side[4] = {&a->left, &a->right.vec(), &b->left, &b->right.vec()};
    for (int s = 0; s < 4; ++s) {
      std::printf("# AAC 5.1 with %s: %s", who, s == 0 ? "plain left " : s == 1 ? "plain right" : s == 2 ? "folded left " : "folded right");
      for (int c = 0; c < 6; ++c) got[s][c] = level(*side[s], tone[c]), std::printf(" %.4f", got[s][c]);
      std::printf("\n");
    }
    const double one = got[0][0];  // a speaker alone
    auto holds = [&](int s, std::initializer_list<double> want) {
      int c = 0;
      for (double w : want)
        if (std::fabs(got[s][c++] - w * one) > 0.05 * one) return false;
      return one > 0.05;
    };
    expect(holds(0, {1, 0, 0, 0, 0, 0}) && holds(1, {0, 1, 0, 0, 0, 0}), (std::string("aac 5.1, ") + who + ": plain: the front left and right").c_str());
    expect(holds(2, {1, 0, h, 0, h, 0}) && holds(3, {0, 1, h, 0, 0, h}), (std::string("aac 5.1, ") + who + ": folded: every speaker in its place").c_str());
  }
  setAacRouteForTests(AacRoute::Auto);
}

// The order a system decoder keeps from the stream, put in the WAV order (each channel holds its own number).
void testStreamOrder() {
  auto sorted = [](const std::vector<uint32_t>& speakers) {
    std::vector<float> x(speakers.size() * 2);
    for (size_t i = 0; i < x.size(); ++i) x[i] = static_cast<float>(speakers[i % speakers.size()]);
    chanlayout::sortDecoded(x.data(), 2, speakers);
    expect(std::equal(x.begin(), x.begin() + static_cast<std::ptrdiff_t>(speakers.size()), x.begin() + static_cast<std::ptrdiff_t>(speakers.size())),
           "stream order: every frame alike");
    return std::vector<int>(x.begin(), x.begin() + static_cast<std::ptrdiff_t>(speakers.size()));
  };
  using V = std::vector<int>;
  expect(sorted(chanlayout::streamOrder(3)) == V{kL, kR, kC}, "stream order: 3 channels");
  expect(sorted(chanlayout::streamOrder(4)) == V{kL, kR, kC, kCs}, "stream order: 4 channels");
  expect(sorted(chanlayout::streamOrder(5)) == V{kL, kR, kC, kLs, kRs}, "stream order: 5 channels");
  expect(sorted(chanlayout::streamOrder(6)) == V{kL, kR, kC, kLfe, kLs, kRs}, "stream order: 5.1");
  expect(sorted(chanlayout::streamOrder(7)) == V{kL, kR, kC, kLfe, kCs, kLs, kRs}, "stream order: 6.1");
  expect(sorted(chanlayout::streamOrder(8)) == V{kL, kR, kC, kLfe, kLc, kRc, kLs, kRs}, "stream order: 7.1");
  expect(sorted({3, 1, 2, 5, 6, 33, 34, 4}) == V{kL, kR, kC, kLfe, 33, 34, kLs, kRs}, "stream order: 7.1 with the pair behind");
  expect(sorted({1, 2, 3, 4, 5, 6}) == V{1, 2, 3, 4, 5, 6}, "stream order: the WAV order stays");
  expect(sorted({0, 0, 0}) == V{0, 0, 0} && sorted({7, 1, 9}) == V{7, 1, 9}, "stream order: without a left and a right nothing moves");
  // A layout that names a speaker twice, or with numbers Gridline does not know: no channel is lost or doubled.
  expect(!chanlayout::namesFrontPair({1, 1, 2, 5, 6, 4}) && !chanlayout::namesFrontPair({3, 1, 1}) && !chanlayout::namesFrontPair({}) &&
             chanlayout::namesFrontPair({3, 1, 2}), "stream order: two lefts, or no right, say nothing");
  expect(sorted({1, 1, 2, 5, 6, 4}) == V{1, 1, 2, 5, 6, 4}, "stream order: two lefts: nothing moves");
  expect(sorted({3, 3, 1, 2}) == V{1, 2, 3, 3} && sorted({0, 2, 99, 1, 0}) == V{1, 2, 0, 99, 0}, "stream order: every channel stays, once");
  expect(chanlayout::streamOrder(2).empty() && chanlayout::streamOrder(9).empty(), "stream order: only 3 to 8 channels");
}

void testMissing() {
  std::string err;
  SamplePtr f = loadSample(tmp("missing.wav"), folded(), &err);
  expect(!f && !err.empty(), "a missing file fails the same with the fold asked");
}

}  // namespace

int main(int argc, char** argv) {
  // k480_filefold_app's helper: "write <path> <channels>" writes a test file (channel c: a tone, 32-bit float).
  if (argc == 4 && std::string(argv[1]) == "write") return writeWavFile(argv[2], tones(std::atoi(argv[3])), kRate, 32) ? 0 : 1;
  // "rear <path>": an 8 s 5.1 file whose front pair is silent (centre and surrounds carry tones), for the preview check.
  if (argc == 3 && std::string(argv[1]) == "rear") {
    AudioBuffer b(6, 8 * kRate);  // (longer than a busy computer's slowest frame: k480_filefold_app looks while it plays)
    for (size_t i = 0; i < b.frames; ++i)
      for (int c : {2, 4, 5})
        b.at(static_cast<size_t>(c), i) =
            static_cast<float>(0.3 * std::sin(6.283185307179586 * (200.0 + 150.0 * c) * static_cast<double>(i) / kRate));
    return writeWavFile(argv[2], b, kRate, 32) ? 0 : 1;
  }
  for (int c : {1, 2, 3, 4, 6, 8}) testWav(c);
  testFlac(6);
  testFlac(8);
  testSymmetricFoldIsMono();
  testCopyMove();
  testLayouts();
  testStreamOrder();
  testVorbisPlain("30", 3);
  testVorbisPlain("50", 5);
  testVorbisPlain("61", 7);
  testVorbisOrder(6, 0.125);
  testVorbisOrder(8, 0.3);
  testMissing();
  return finish();
}
