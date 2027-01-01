#include "Sample.h"
#include "Spatial.h"
#include "../core/ThreadJoin.h"
#include "../core/ThreadName.h"
#include <chrono>
#include <filesystem>
#include <thread>
#include <set>
#include <atomic>
#include "../core/Crash.h"
#include "../core/PluginParams.h"
#include "../core/RemoteFs.h"
#include "Generators.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include "WavPack.h"
#include "Caf.h"
#include "ChannelLayout.h"
#include "Rex2.h"

#define DR_WAV_IMPLEMENTATION
#define DR_FLAC_IMPLEMENTATION
#define DR_MP3_IMPLEMENTATION
#include "../../third_party/dr_libs/dr_flac.h"
#include "../../third_party/dr_libs/dr_mp3.h"
#include "../../third_party/dr_libs/dr_wav.h"

namespace gl {

namespace {
std::string lowerExt(const std::string& path) {
  auto dot = path.find_last_of('.');
  if (dot == std::string::npos) return "";
  std::string e = path.substr(dot);
  std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return e;
}

// K-480 Q6: a 5.1 / 7.1 file folded to stereo (ITU-R BS.775, the bed's own spatial::foldDown), only when asked.
SamplePtr foldedInterleaved(const std::string& path, const float* data, uint64_t frames, unsigned channels, unsigned rate) {
  auto s = std::make_shared<Sample>();
  s->path = path;
  s->sampleRate = rate;
  s->fileChannels = static_cast<int>(channels);
  const auto layout = spatial::layoutOfFileChannels(static_cast<int>(channels));
  std::vector<float> planes(static_cast<size_t>(frames) * channels);
  std::vector<const float*> in(channels);
  for (unsigned c = 0; c < channels; ++c) {
    float* p = planes.data() + static_cast<size_t>(c) * frames;
    for (uint64_t i = 0; i < frames; ++i) p[i] = data[i * channels + c];
    in[c] = p;
  }
  std::vector<float> L(static_cast<size_t>(frames)), R(static_cast<size_t>(frames));
  spatial::foldDown(layout, in.data(), L.data(), R.data(), static_cast<int>(frames));
  s->left = std::move(L);
  if (s->left == R) {  // J-30: identical sides keep one copy
    s->setMono();
  } else {
    s->right.mut() = std::move(R);
  }
  return s;
}

SamplePtr fromInterleaved(const std::string& path, float* data, uint64_t frames, unsigned channels, unsigned rate, bool fold = false) {
  if (fold && (channels == 6 || channels == 8) && frames > 0 && frames <= static_cast<uint64_t>(INT32_MAX))
    return foldedInterleaved(path, data, frames, channels, rate);
  auto s = std::make_shared<Sample>();
  s->path = path;
  s->sampleRate = rate;
  s->fileChannels = static_cast<int>(channels);
  s->left.resize(frames);
  for (uint64_t i = 0; i < frames; ++i) s->left[i] = data[i * channels];
  // J-30: mono files — and stereo files whose two channels are identical —
  // keep one copy (the right channel shares the left one).
  bool dual = channels <= 1;
  if (!dual) {
    dual = true;
    for (uint64_t i = 0; i < frames && dual; ++i) dual = data[i * channels + 1] == data[i * channels];
  }
  if (dual) {
    s->setMono();
  } else {
    std::vector<float>& r = s->right.mut();
    r.resize(frames);
    for (uint64_t i = 0; i < frames; ++i) r[i] = data[i * channels + 1];
  }
  return s;
}
}  // namespace

bool isAudioFile(const std::string& path) {
  std::string e = lowerExt(path);
  return e == ".wav" || e == ".wave" || e == ".flac" || e == ".mp3" || e == ".ogg" || e == ".wv" || e == ".aif" || e == ".aiff" || e == ".aifc" ||
         e == ".m4a" || e == ".aac" ||  // K-51
         e == ".rx2" || e == ".rex" || e == ".rcy" || e == ".caf";  // K-161: sliced and tagged loops
}

const std::vector<std::string>& audioFileExtensions() {
  static const std::vector<std::string> v = {".wav", ".wave", ".flac", ".mp3", ".ogg", ".wv", ".aif", ".aiff", ".aifc",
                                             ".m4a", ".aac", ".caf", ".rx2", ".rex", ".rcy"};
  return v;
}

namespace {
SamplePtr fromDecoded(const std::string& path, DecodedAudio& d, bool fold = false) {
  if (d.channels <= 0 || d.sampleRate <= 0) return nullptr;
  return fromInterleaved(path, d.interleaved.data(), d.frames(), static_cast<unsigned>(d.channels), static_cast<unsigned>(d.sampleRate), fold);
}

// Vorbis has its own channel orders (Vorbis I, 4.3.9): the centre stands second. Put in the WAV order, the front pair
// is the first two channels, which is what a plain load plays; 5.1 and 7.1 then fold right too (user decisions 12-21:
// 5.1 and 7.1, 12-22: 3.0, 5.0 and 6.1).
void vorbisToWavOrder(DecodedAudio& d) {
  static constexpr int k30[] = {0, 2, 1}, k50[] = {0, 2, 1, 3, 4}, k51[] = {0, 2, 1, 5, 3, 4}, k61[] = {0, 2, 1, 6, 5, 3, 4},
                       k71[] = {0, 2, 1, 7, 5, 6, 3, 4};
  const int* from = d.channels == 3 ? k30 : d.channels == 5 ? k50 : d.channels == 6 ? k51 : d.channels == 7 ? k61 : d.channels == 8 ? k71 : nullptr;
  if (from) chanlayout::reorder(d.interleaved.data(), d.frames(), static_cast<unsigned>(d.channels), from);
}

// RIFF/WAVE whose "fmt " tag says Ogg Vorbis (0x674f…0x6771): the data chunk
// holds a plain Ogg stream. Returns the stream, or {nullptr, 0}.
std::pair<const uint8_t*, size_t> riffVorbisPayload(const std::vector<uint8_t>& b) {
  if (b.size() < 12 || std::memcmp(b.data(), "RIFF", 4) != 0 || std::memcmp(b.data() + 8, "WAVE", 4) != 0) return {nullptr, 0};
  size_t i = 12;
  bool vorbis = false;
  while (i + 8 <= b.size()) {
    uint32_t sz = b[i + 4] | (b[i + 5] << 8) | (b[i + 6] << 16) | (static_cast<uint32_t>(b[i + 7]) << 24);
    if (std::memcmp(b.data() + i, "fmt ", 4) == 0 && i + 10 <= b.size()) {
      unsigned tag = b[i + 8] | (b[i + 9] << 8);
      vorbis = (tag >= 0x674f && tag <= 0x6751) || (tag >= 0x676f && tag <= 0x6771);
    } else if (std::memcmp(b.data() + i, "data", 4) == 0) {
      size_t n = std::min<size_t>(sz, b.size() - (i + 8));
      if (vorbis && n >= 4 && std::memcmp(b.data() + i + 8, "OggS", 4) == 0) return {b.data() + i + 8, n};
      return {nullptr, 0};
    }
    i += 8 + static_cast<size_t>(sz) + (sz & 1u);
  }
  return {nullptr, 0};
}
}  // namespace

namespace {
thread_local const std::atomic<bool>* tCancel = nullptr;

// J-51: cancellable decodes (a DecodeCancelScope is alive): dr_libs streams
// decoded block by block, the flag checked between blocks. The same frames
// as the one-call readers below.
constexpr uint64_t kBlockFrames = 1 << 16;
float* cancellableWav(const std::vector<uint8_t>& bytes, unsigned& ch, unsigned& sr, uint64_t& n) {
  drwav w;
  if (!drwav_init_memory(&w, bytes.data(), bytes.size(), nullptr)) return nullptr;
  float* out = nullptr;
  const uint64_t total = w.totalPCMFrameCount;
  if (w.channels > 0 && total <= (static_cast<uint64_t>(SIZE_MAX) / w.channels / sizeof(float))) {
    out = static_cast<float*>(std::malloc(static_cast<size_t>(total * w.channels * sizeof(float))));
    uint64_t done = 0;
    while (out && done < total && !decodeCancelled()) {
      const uint64_t got = drwav_read_pcm_frames_f32(&w, std::min(kBlockFrames, total - done), out + done * w.channels);
      if (got == 0) break;
      done += got;
    }
    if (out && done != total) drwav_free(out, nullptr), out = nullptr;
    ch = w.channels, sr = w.sampleRate, n = total;
  }
  drwav_uninit(&w);
  return out;
}
// K-94: a plain WAV read straight into its channels, block by block: the file and its samples are never held beside each
// other (an hour of a film's sound needs what it needs, not twice that and more while it loads). The same samples as the
// readers below, which take over (nullptr) for every other format and every file that is not whole.
SamplePtr plainWav(const std::string& path, std::ifstream& is, bool fold) {
  char m[12] = {};
  if (!is.read(m, sizeof m) || (std::memcmp(m, "RIFF", 4) != 0 && std::memcmp(m, "RF64", 4) != 0) || std::memcmp(m + 8, "WAVE", 4) != 0) return nullptr;
  is.clear(), is.seekg(0);
  drwav w;
  const auto read = [](void* f, void* out, size_t n) -> size_t {
    auto& in = *static_cast<std::ifstream*>(f);
    in.read(static_cast<char*>(out), static_cast<std::streamsize>(n));
    const auto got = static_cast<size_t>(in.gcount());
    if (!in) in.clear();  // (its end is no reason to refuse a later seek)
    return got;
  };
  const auto seek = [](void* f, int to, drwav_seek_origin from) -> drwav_bool32 {
    auto& in = *static_cast<std::ifstream*>(f);
    return static_cast<bool>(in.seekg(to, from == DRWAV_SEEK_SET ? std::ios::beg : from == DRWAV_SEEK_CUR ? std::ios::cur : std::ios::end));
  };
  const auto tell = [](void* f, drwav_int64* at) -> drwav_bool32 { return (*at = static_cast<std::ifstream*>(f)->tellg()) >= 0; };
  if (!drwav_init(&w, read, seek, tell, &is, nullptr)) return nullptr;
  const uint64_t total = w.totalPCMFrameCount;
  const unsigned ch = w.channels;
  SamplePtr done;
  if ((w.translatedFormatTag == DR_WAVE_FORMAT_PCM || w.translatedFormatTag == DR_WAVE_FORMAT_IEEE_FLOAT) && ch > 0 && ch <= 64 && w.sampleRate > 0 && total > 0 &&
      total <= SIZE_MAX / sizeof(float)) {
    const bool folds = fold && (ch == 6 || ch == 8) && total <= static_cast<uint64_t>(INT32_MAX);
    auto s = std::make_shared<Sample>();
    s->path = path, s->sampleRate = w.sampleRate, s->fileChannels = static_cast<int>(ch);
    std::vector<float>& L = s->left;
    std::vector<float> R, block(static_cast<size_t>(kBlockFrames) * ch), planes(folds ? block.size() : 0), side(folds ? static_cast<size_t>(kBlockFrames) : 0);
    L.resize(static_cast<size_t>(total));
    std::vector<const float*> in(ch);
    uint64_t at = 0;
    while (at < total && !decodeCancelled()) {
      const uint64_t got = drwav_read_pcm_frames_f32(&w, std::min(kBlockFrames, total - at), block.data());
      if (got == 0) break;
      const size_t n = static_cast<size_t>(got), o = static_cast<size_t>(at);
      if (folds) {
        for (unsigned c = 0; c < ch; ++c) {
          float* p = planes.data() + c * static_cast<size_t>(kBlockFrames);
          for (size_t i = 0; i < n; ++i) p[i] = block[i * ch + c];
          in[c] = p;
        }
        spatial::foldDown(spatial::layoutOfFileChannels(static_cast<int>(ch)), in.data(), L.data() + o, side.data(), static_cast<int>(n));
      } else {
        for (size_t i = 0; i < n; ++i) L[o + i] = block[i * ch];
      }
      if (ch > 1) {  // J-30: the right side gets memory of its own from its first difference on
        const auto right = [&](size_t i) { return folds ? side[i] : block[i * ch + 1]; };
        size_t i = 0;
        if (R.empty()) {
          while (i < n && right(i) == L[o + i]) ++i;
          if (i < n) R.resize(static_cast<size_t>(total)), std::copy_n(L.begin(), o + i, R.begin());
        }
        for (; i < n; ++i) R[o + i] = right(i);
      }
      at += got;
    }
    if (at == total) {
      if (R.empty()) s->setMono();
      else s->right.mut() = std::move(R);
      done = s;
    }
  }
  drwav_uninit(&w);
  return done;
}
// FLAC / MP3: frames appended block by block until the stream ends.
template <class Read>
float* cancellableStream(unsigned channels, Read read, uint64_t& n) {
  std::vector<float> all;
  std::vector<float> block(static_cast<size_t>(kBlockFrames) * std::max(1u, channels));
  while (!decodeCancelled()) {
    const uint64_t got = read(block.data(), kBlockFrames);
    if (got == 0) break;
    all.insert(all.end(), block.begin(), block.begin() + static_cast<std::ptrdiff_t>(got * channels));
  }
  if (decodeCancelled() || all.empty() || channels == 0) return nullptr;
  n = all.size() / channels;
  float* out = static_cast<float*>(std::malloc(all.size() * sizeof(float)));
  if (out) std::memcpy(out, all.data(), all.size() * sizeof(float));
  return out;
}
}  // namespace

DecodeCancelScope::DecodeCancelScope(const std::atomic<bool>* flag) : prev_(tCancel) { tCancel = flag; }
DecodeCancelScope::~DecodeCancelScope() { tCancel = prev_; }
bool decodeCancelled() { return tCancel && tCancel->load(std::memory_order_relaxed); }

bool mustNotReadNow(const std::string& path) {
  if (path.empty() || path.rfind("builtin:", 0) == 0) {
    return false;
  }
  return readsDeferredHere() && remotefs::isRemote(path);
}

bool readsDeferredHere() { return SampleCache::NonBlocking::active() || crash::onUiThread(); }

namespace {
std::mutex& gBackgroundMu = *new std::mutex;  // never destroyed: a reader may end during exit
std::set<std::string>& gBackgroundKeys = *new std::set<std::string>;
}  // namespace

void readInBackground(const std::string& key, std::function<void()> job) {
  {
    std::lock_guard<std::mutex> lk(gBackgroundMu);
    if (!gBackgroundKeys.insert(key).second) {
      return;
    }
  }
  // Detached: a reader stuck on a drive that stopped answering must keep nobody waiting, not
  // even the app on its way out.
  std::thread([key, job = std::move(job)] { gl::threads::setName("gl-sample-load");
    try {
      job();
    } catch (...) {  // a file too big or unreadable: what it would have made stays missing
    }
    {
      std::lock_guard<std::mutex> lk(gBackgroundMu);
      gBackgroundKeys.erase(key);
    }
    sampleCache().bumpGeneration();
  }).detach();
}

int backgroundReadsRunning() {
  std::lock_guard<std::mutex> lk(gBackgroundMu);
  return static_cast<int>(gBackgroundKeys.size());
}

SamplePtr loadSample(const std::string& path, std::string* err) { return loadSample(path, SampleLoadOptions{}, err); }

SamplePtr loadSample(const std::string& path, const SampleLoadOptions& how, std::string* err) {
  const bool fold = how.foldSurround;
  if (fold && mustNotReadNow(path)) {  // the background reader keeps plain loads only
    if (err) *err = "not read yet (a web or network drive)";
    return nullptr;
  }
  if (mustNotReadNow(path)) {  // FRZ-1118: a background decoder reads it; a rebuild picks it up
    SamplePtr s = sampleCache().request(path);
    if (!s && err) {
      *err = "not read yet (a web or network drive)";
    }
    return s;
  }
  // Formats are recognised by content first (FL Studio content often stores
  // Ogg Vorbis under a .wav name, or inside a RIFF wrapper), then by extension.
  const bool cancellable = tCancel != nullptr;
  auto cancelled = [&] {
    if (err) *err = "cancelled";
    return nullptr;
  };
  std::vector<uint8_t> bytes;
  {
    std::ifstream is(path, std::ios::binary);
    if (!is) {
      if (err) *err = "cannot open " + path;
      return nullptr;
    }
    if (SamplePtr s = plainWav(path, is, fold)) return s;
    if (decodeCancelled()) return cancelled();
    is.clear(), is.seekg(0);
    if (!cancellable) {
      bytes.assign(std::istreambuf_iterator<char>(is), std::istreambuf_iterator<char>());
    } else {  // in blocks, the flag checked between them
      constexpr size_t kBlock = 4u << 20;
      for (;;) {
        if (decodeCancelled()) return cancelled();
        const size_t at = bytes.size();
        bytes.resize(at + kBlock);
        is.read(reinterpret_cast<char*>(bytes.data() + at), static_cast<std::streamsize>(kBlock));
        bytes.resize(at + static_cast<size_t>(is.gcount()));
        if (!is) break;
      }
    }
  }
  auto magic = [&](const char* m) { return bytes.size() >= 4 && std::memcmp(bytes.data(), m, 4) == 0; };
  std::string e = lowerExt(path);
  unsigned channels = 0, rate = 0;
  uint64_t frames = 0;
  float* data = nullptr;
  SamplePtr out;
  std::string why;
  if (rex::looksLikeRex2(bytes.data(), bytes.size())) {  // K-161: sliced loop
    DecodedAudio d;
    if (rex::decode(bytes.data(), bytes.size(), d, nullptr, &why)) out = fromDecoded(path, d, fold);
  } else if (caf::looksLikeCaf(bytes.data(), bytes.size())) {  // K-161: CAF (tagged loops)
    DecodedAudio d;
    if (caf::decode(path, bytes.data(), bytes.size(), d, &why)) {
      if (const unsigned nc = static_cast<unsigned>(std::max(0, d.channels)); nc > 2)
        chanlayout::toWavOrder(d.interleaved.data(), d.frames(), nc, chanlayout::read(bytes.data(), bytes.size(), nc), fold);
      out = fromDecoded(path, d, fold);
    }
  } else if (magic("wvpk")) {
    DecodedAudio d;
    if (decodeWavPack(bytes.data(), bytes.size(), d, &why)) out = fromDecoded(path, d, fold);
  } else if (magic("OggS")) {
    DecodedAudio d;
    if (decodeOggVorbis(bytes.data(), bytes.size(), d, &why)) {
      vorbisToWavOrder(d);
      out = fromDecoded(path, d, fold);
    }
  } else if (auto vorb = riffVorbisPayload(bytes); vorb.first) {
    DecodedAudio d;
    if (decodeOggVorbis(vorb.first, vorb.second, d, &why)) {
      vorbisToWavOrder(d);
      out = fromDecoded(path, d, fold);
    }
  } else if (magic("RIFF") || magic("RF64") || magic("RIFX") || magic("FORM") || e == ".wav" || e == ".wave") {  // K-49: FORM is AIFF
    unsigned int ch = 0, sr = 0;
    drwav_uint64 n = 0;
    if (cancellable) {
      uint64_t nn = 0;
      data = cancellableWav(bytes, ch, sr, nn);
      n = nn;
    } else {
      data = drwav_open_memory_and_read_pcm_frames_f32(bytes.data(), bytes.size(), &ch, &sr, &n, nullptr);
    }
    channels = ch, rate = sr, frames = n;
    if (data && channels > 2) chanlayout::toWavOrder(data, frames, channels, chanlayout::read(bytes.data(), bytes.size(), channels), fold);
    if (data) out = fromInterleaved(path, data, frames, channels, rate, fold);
    drwav_free(data, nullptr);
  } else if (magic("fLaC") || e == ".flac") {
    unsigned int ch = 0, sr = 0;
    drflac_uint64 n = 0;
    if (cancellable) {
      if (drflac* f = drflac_open_memory(bytes.data(), bytes.size(), nullptr)) {
        uint64_t nn = 0;
        data = cancellableStream(f->channels, [f](float* out, uint64_t k) { return drflac_read_pcm_frames_f32(f, k, out); }, nn);
        ch = f->channels, sr = f->sampleRate, n = nn;
        drflac_close(f);
      }
    } else {
      data = drflac_open_memory_and_read_pcm_frames_f32(bytes.data(), bytes.size(), &ch, &sr, &n, nullptr);
    }
    channels = ch, rate = sr, frames = n;
    if (data) out = fromInterleaved(path, data, frames, channels, rate, fold);
    drflac_free(data, nullptr);
  } else if (looksLikeAacFile(bytes.data(), bytes.size()) || isAacExtension(e)) {  // K-51 (ADTS before MP3: both start 0xFFF)
    DecodedAudio d;
    if (decodeAacFile(path, d, &why)) out = fromDecoded(path, d, fold);
  } else if (e == ".mp3" || (bytes.size() > 2 && bytes[0] == 0xFF && (bytes[1] & 0xE0) == 0xE0) ||
             (bytes.size() > 3 && std::memcmp(bytes.data(), "ID3", 3) == 0)) {
    drmp3_config cfg{};
    drmp3_uint64 n = 0;
    if (cancellable) {
      drmp3 m;
      if (drmp3_init_memory(&m, bytes.data(), bytes.size(), nullptr)) {
        uint64_t nn = 0;
        data = cancellableStream(m.channels, [&m](float* out, uint64_t k) { return drmp3_read_pcm_frames_f32(&m, k, out); }, nn);
        cfg.channels = m.channels, cfg.sampleRate = m.sampleRate, n = nn;
        drmp3_uninit(&m);
      }
    } else {
      data = drmp3_open_memory_and_read_pcm_frames_f32(bytes.data(), bytes.size(), &cfg, &n, nullptr);
    }
    channels = cfg.channels, rate = cfg.sampleRate, frames = n;
    if (data) out = fromInterleaved(path, data, frames, channels, rate, fold);
    drmp3_free(data, nullptr);
  } else {
    if (err) *err = "unsupported audio format: " + path;
    return nullptr;
  }
  if (cancellable && decodeCancelled()) return cancelled();
  if (!out || out->sampleRate <= 0) {
    if (err) *err = "cannot decode " + path + (why.empty() ? "" : ": " + why);
    return nullptr;
  }
  return out;
}

// Renders one of the built-in drum sounds with Gridline's own drum synths.
static SamplePtr renderBuiltin(const std::string& name) {
  struct Spec { const char* type; std::vector<std::pair<int, float>> params; double pitch; double seconds; };
  using namespace pp;
  Spec sp;
  if (name == "kick") sp = {"gl.kick", {}, 60, 0.9};
  else if (name == "snare") sp = {"gl.snare", {}, 60, 0.6};
  else if (name == "clap") sp = {"gl.clap", {}, 60, 0.7};
  else if (name == "hat") sp = {"gl.hat", {}, 60, 0.25};
  else if (name == "openhat") sp = {"gl.hat", {{HatOpen, 1.f}, {HatDecay, 0.12f}}, 60, 1.0};
  else if (name == "tomlo") sp = {"gl.kick", {{KickPitch, 260.f}, {KickEndPitch, 95.f}, {KickSweep, 0.12f}, {KickDecay, 0.6f}, {KickClick, 0.1f}}, 60, 0.9};
  else if (name == "tomhi") sp = {"gl.kick", {{KickPitch, 380.f}, {KickEndPitch, 160.f}, {KickSweep, 0.1f}, {KickDecay, 0.45f}, {KickClick, 0.1f}}, 60, 0.7};
  else if (name == "rim") sp = {"gl.snare", {{SnSnappy, 0.15f}, {SnDecay, 0.03f}, {SnNoiseDecay, 0.02f}, {SnTune, 380.f}}, 60, 0.2};
  else return nullptr;
  // K-484: the drum synths and their default settings directly (not through the registry and the
  // catalogue): a single-plugin file that loads samples renders these without the built-in plugins.
  auto gen = createBuiltinDrum(sp.type);
  if (!gen) return nullptr;
  static const std::vector<PluginInfo> drums = [] {
    std::vector<PluginInfo> v;
    appendDrumInfos(v);
    return v;
  }();
  PluginState st;
  st.type = sp.type;
  for (const PluginInfo& p : drums)
    if (p.type == sp.type) {
      for (const auto& d : p.params) st.params.push_back(static_cast<float>(d.def));
      st.data = p.defaultData;
    }
  for (auto [k, v] : sp.params) st.params[static_cast<size_t>(k)] = v;
  const double sr = 44100;
  size_t n = static_cast<size_t>(sp.seconds * sr);
  auto s = std::make_shared<Sample>();
  s->path = "builtin:" + name;
  s->sampleRate = sr;
  s->left.assign(n, 0.f);
  s->right.assign(n, 0.f);
  ChannelAux aux;
  ProcessContext ctx;
  ctx.sampleRate = sr;
  gen->noteOn(1, sp.pitch, 1.0f, 0);
  for (size_t pos = 0; pos < n; pos += 512) {
    int len = static_cast<int>(std::min<size_t>(512, n - pos));
    gen->process(st, aux, ctx, s->left.data() + pos, s->right.data() + pos, len);
  }
  return s;
}

namespace {
thread_local bool tNonBlocking = false;  // see SampleCache::NonBlocking
}

SampleCache::NonBlocking::NonBlocking() : prev_(tNonBlocking) { tNonBlocking = true; }
SampleCache::NonBlocking::~NonBlocking() { tNonBlocking = prev_; }
bool SampleCache::NonBlocking::active() { return tNonBlocking; }

SampleCache::~SampleCache() { shutdown(); }

bool SampleCache::shutdown(int waitMs) {
  std::vector<std::thread> workers;
  {
    std::lock_guard<std::mutex> lk(mu_);
    stop_ = true;
    queue_.clear();
    workers.swap(workers_);
  }
  work_.notify_all();
  done_.notify_all();
  if (waitMs >= 0 && !workers.empty()) {
    // FRZ-1118 (0.7.8): a decoder stuck reading a drive that stopped answering never returns; quitting waits
    // `waitMs` for the decoders, then leaves the stuck ones behind (the caller then skips static
    // destruction, which they would run into).
    std::unique_lock<std::mutex> lk(mu_);
    const bool all = done_.wait_for(lk, std::chrono::milliseconds(waitMs), [&] { return running_ == 0; });
    lk.unlock();
    if (!all) {
      for (auto& t : workers) t.detach();
      abandoned_ = true;
      return false;
    }
  }
  for (auto& t : workers) gl::threads::safeJoin(t);
  return true;
}

namespace {
thread_local const std::set<std::string>* tFold = nullptr;  // K-480 Q6 (SampleCache::FoldScope)
constexpr char kFoldMark = '\x01';                           // ends the key of a folded reading (no path ends in it)
bool foldedKey(const std::string& key) { return !key.empty() && key.back() == kFoldMark; }
std::string pathOfKey(const std::string& key) { return foldedKey(key) ? key.substr(0, key.size() - 1) : key; }
}  // namespace

SampleCache::FoldScope::FoldScope(const std::vector<std::string>& foldFiles) : files_(foldFiles.begin(), foldFiles.end()), prev_(tFold) { tFold = &files_; }
SampleCache::FoldScope::~FoldScope() { tFold = prev_; }

std::string SampleCache::keyLocked(const std::string& path) const {
  const std::set<std::string>& files = tFold ? *tFold : folded_;
  return !path.empty() && files.count(path) ? path + kFoldMark : path;
}

// Decodes `key`'s file on this thread (mu_ held on entry and exit; released while decoding).
SamplePtr SampleCache::decodeLocked(std::unique_lock<std::mutex>& lk, const std::string& key) {
  inflight_.insert(key);
  const std::string path = pathOfKey(key);
  SampleLoadOptions how;
  how.foldSurround = foldedKey(key);  // K-480 Q6
  lk.unlock();
  SamplePtr s;
  try {  // a background decoder: a file too big for memory is a sample that failed, not the end of the app
    s = loadSample(path, how);
  } catch (const std::exception&) {
  }
  const FailStamp st = s ? FailStamp{} : stampOf(path);  // (this thread reads the file anyway)
  lk.lock();
  inflight_.erase(key);
  if (s)
    cache_[key] = s;
  else
    failed_[key] = st;
  done_.notify_all();
  return s;
}

void SampleCache::enqueueLocked(const std::string& key) {
  if (stop_) return;  // J-103: shut down: no background decoder starts again
  if (inflight_.count(key) || std::find(queue_.begin(), queue_.end(), key) != queue_.end()) return;
  queue_.push_back(key);
  if (workers_.empty()) {  // background decoders start with the first request
    const int n = static_cast<int>(std::clamp(std::thread::hardware_concurrency() / 4, 1u, 4u));
    for (int i = 0; i < n; ++i) workers_.emplace_back([this] { gl::threads::setName("gl-sample-strm"); worker(); });
  }
  work_.notify_one();
}

void SampleCache::worker() {
  std::unique_lock<std::mutex> lk(mu_);
  ++running_;
  struct Leave {  // (mu_ held when the loop returns)
    SampleCache* c;
    ~Leave() {
      --c->running_;
      c->done_.notify_all();
    }
  } leave{this};
  for (;;) {
    work_.wait(lk, [&] { return stop_ || (!paused_ && !queue_.empty()); });
    gl::threads::woke();  // K-142: CPU report
    if (stop_) return;
    const std::string key = queue_.front();
    queue_.pop_front();
    if (cache_.count(key) || failed_.count(key) || inflight_.count(key)) {
      done_.notify_all();  // (waitIdle re-checks the queue)
      continue;
    }
    decodeLocked(lk, key);
    gen_.fetch_add(1, std::memory_order_acq_rel);
  }
}

namespace {
thread_local const std::map<std::string, SamplePtr>* tOverride = nullptr;  // K-321h (SampleCache::Override)
const SamplePtr* overridden(const std::string& path) {
  if (!tOverride) return nullptr;
  auto it = tOverride->find(path);
  return it == tOverride->end() ? nullptr : &it->second;
}
}  // namespace

SampleCache::Override::Override(const std::map<std::string, SamplePtr>* samples) : prev_(tOverride) { tOverride = samples; }
SampleCache::Override::~Override() { tOverride = prev_; }

SamplePtr SampleCache::get(const std::string& path) {
  if (path.empty()) return nullptr;
  if (const SamplePtr* o = overridden(path)) return *o;
  if (path.rfind("builtin:", 0) == 0) {
    {
      std::lock_guard<std::mutex> lk(mu_);
      if (auto it = cache_.find(path); it != cache_.end()) return it->second;
    }
    // Rendered without the lock: the loader's reading thread does this while the interface uses the cache.
    // Two threads at once make the same sound twice; the first one stored is the one everybody gets.
    SamplePtr s = renderBuiltin(path.substr(8));
    if (!s) return nullptr;
    std::lock_guard<std::mutex> lk(mu_);
    return cache_.emplace(path, s).first->second;
  }
  if (tNonBlocking) return request(path);
  // The interface never reads or waits for a file on a web or network drive (RemoteFs.h): a mount
  // that stops answering holds the reading thread in the kernel, for minutes. There get() is a
  // request(): the editor draws the sample once a background decoder has it.
  if (crash::onUiThread()) {
    {
      std::lock_guard<std::mutex> lk(mu_);
      const std::string key = keyLocked(path);
      if (auto it = cache_.find(key); it != cache_.end()) {
        return it->second;
      }
      if (failed_.count(key)) {
        return nullptr;
      }
    }
    if (remotefs::isRemote(path)) {
      return request(path);
    }
  }
  std::unique_lock<std::mutex> lk(mu_);
  const std::string key = keyLocked(path);
  // A background decode of this file is running: wait for it instead of decoding twice.
  done_.wait(lk, [&] { return !inflight_.count(key); });
  if (auto it = cache_.find(key); it != cache_.end()) return it->second;
  if (failed_.count(key)) return nullptr;
  if (auto q = std::find(queue_.begin(), queue_.end(), key); q != queue_.end()) queue_.erase(q);  // decode it here, now
  SamplePtr s = decodeLocked(lk, key);
  gen_.fetch_add(1, std::memory_order_acq_rel);  // (a build that found it missing and queued it must hear of it)
  return s;
}

bool SampleCache::setFolded(const std::vector<std::string>& paths) {
  std::set<std::string> next(paths.begin(), paths.end());
  next.erase(std::string());
  std::lock_guard<std::mutex> lk(mu_);
  if (next == folded_) return false;
  folded_ = std::move(next);
  gen_.fetch_add(1, std::memory_order_acq_rel);
  return true;
}

std::string SampleCache::readingKey(const std::string& path) const {
  std::lock_guard<std::mutex> lk(mu_);
  return keyLocked(path);
}

std::string SampleCache::foldKey() const {
  std::lock_guard<std::mutex> lk(mu_);
  std::string k;
  for (const std::string& p : tFold ? *tFold : folded_) k += kFoldMark + p;
  return k;
}

bool SampleCache::folded(const std::string& path) const {
  std::lock_guard<std::mutex> lk(mu_);
  return foldedKey(keyLocked(path));
}

void SampleCache::forget(const std::string& path) {
  {
    std::lock_guard<std::mutex> lk(mu_);
    for (const std::string& key : {path, path + kFoldMark}) failed_.erase(key), cache_.erase(key);
  }
  gen_.fetch_add(1, std::memory_order_acq_rel);
}

SampleCache::FailStamp SampleCache::stampOf(const std::string& path) {
  FailStamp st;
  if (path.empty() || path.rfind("builtin:", 0) == 0 || remotefs::isRemote(path)) return st;
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path p = fs::u8path(path);
  st.known = true;
  st.exists = fs::is_regular_file(p, ec);
  if (st.exists) {
    st.size = static_cast<unsigned long long>(fs::file_size(p, ec));
    if (ec) st.size = 0;
    const auto t = fs::last_write_time(p, ec);
    st.mtime = ec ? 0 : static_cast<long long>(t.time_since_epoch().count());
  }
  return st;
}

int SampleCache::recheckFailed(double minInterval) {
  const long long nowMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
  std::vector<std::pair<std::string, FailStamp>> look;
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (failed_.empty()) return 0;
    if (recheckedAtMs_ >= 0 && nowMs >= recheckedAtMs_ && static_cast<double>(nowMs - recheckedAtMs_) < minInterval * 1000.0) return 0;
    recheckedAtMs_ = nowMs;
    constexpr size_t kMaxLooks = 512;  // (a project with thousands of missing files: the first of them)
    for (const auto& [key, st] : failed_) {
      if (!st.known) continue;
      look.emplace_back(key, st);
      if (look.size() >= kMaxLooks) break;
    }
  }
  std::vector<std::string> changed;
  for (const auto& [key, st] : look)  // (outside the lock: file status may take a moment)
    if (!(stampOf(pathOfKey(key)) == st)) changed.push_back(key);
  if (changed.empty()) return 0;
  {
    std::lock_guard<std::mutex> lk(mu_);
    for (const auto& p : changed) failed_.erase(p);
  }
  gen_.fetch_add(1, std::memory_order_acq_rel);
  return static_cast<int>(changed.size());
}

SamplePtr SampleCache::request(const std::string& path) {
  if (path.empty()) return nullptr;
  if (const SamplePtr* o = overridden(path)) return *o;
  if (path.rfind("builtin:", 0) == 0) {
    struct Off {  // built-in drums render in microseconds: synchronous
      bool prev = tNonBlocking;
      Off() { tNonBlocking = false; }
      ~Off() { tNonBlocking = prev; }
    } off;
    return get(path);
  }
  std::lock_guard<std::mutex> lk(mu_);
  const std::string key = keyLocked(path);
  if (auto it = cache_.find(key); it != cache_.end()) return it->second;
  if (failed_.count(key)) return nullptr;
  enqueueLocked(key);
  return nullptr;
}

int SampleCache::pending() const {
  std::lock_guard<std::mutex> lk(mu_);
  return static_cast<int>(queue_.size() + inflight_.size());
}

bool SampleCache::isPending(const std::string& path) const {
  std::lock_guard<std::mutex> lk(mu_);
  const std::string key = keyLocked(path);
  return inflight_.count(key) || std::find(queue_.begin(), queue_.end(), key) != queue_.end();
}

void SampleCache::dropQueued(const std::vector<std::string>& paths) {
  std::lock_guard<std::mutex> lk(mu_);
  for (const auto& p : paths)
    for (const std::string& key : {p, p + kFoldMark})
      if (auto q = std::find(queue_.begin(), queue_.end(), key); q != queue_.end()) queue_.erase(q);
}

void SampleCache::pauseBackground(bool paused) {
  {
    std::lock_guard<std::mutex> lk(mu_);
    paused_ = paused;
  }
  work_.notify_all();
}

void SampleCache::waitIdle() {
  std::unique_lock<std::mutex> lk(mu_);
  done_.wait(lk, [&] { return queue_.empty() && inflight_.empty(); });
}

size_t SampleCache::bytes(size_t* count) const {
  std::lock_guard<std::mutex> lk(mu_);
  size_t n = 0;
  for (const auto& kv : cache_)
    if (kv.second) n += kv.second->left.capacity() * sizeof(float) * (kv.second->mono() ? 1 : 2);
  if (count) *count = cache_.size();
  return n;
}

size_t SampleCache::trim() {
  std::lock_guard<std::mutex> lk(mu_);
  size_t n = 0;
  for (auto it = cache_.begin(); it != cache_.end();)
    if (it->second.use_count() == 1) {
      it = cache_.erase(it);
      ++n;
    } else {
      ++it;
    }
  return n;
}

void SampleCache::prefetch(const std::vector<std::string>& paths, int threads) {
  std::vector<std::string> todo;
  {
    std::lock_guard<std::mutex> lk(mu_);
    std::set<std::string> seen;
    for (const auto& p : paths)
      if (!p.empty() && p.rfind("builtin:", 0) != 0 && !cache_.count(keyLocked(p)) && !failed_.count(keyLocked(p)) && seen.insert(p).second) todo.push_back(p);
  }
  if (todo.empty()) return;
  if (threads <= 0) threads = static_cast<int>(std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u));
  threads = std::min<int>(threads, static_cast<int>(todo.size()));
  if (threads <= 1) {
    for (const auto& p : todo) get(p);
    return;
  }
  std::atomic<size_t> next{0};
  const std::set<std::string>* fold = tFold;  // the helpers read as this thread does (it waits for them)
  auto work = [&, fold] {
    tFold = fold;
    for (size_t i; (i = next.fetch_add(1)) < todo.size();) get(todo[i]);
  };
  std::vector<std::thread> pool;
  for (int t = 1; t < threads; ++t) pool.emplace_back(work);
  work();
  for (auto& t : pool) t.join();
}

void SampleCache::clear() {
  std::lock_guard<std::mutex> lk(mu_);
  cache_.clear();
  failed_.clear();
}

SampleCache& sampleCache() {
  static SampleCache c;
  return c;
}

}  // namespace gl
