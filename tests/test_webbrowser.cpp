// Gridline: the Web Browser panel's transport (src/webbrowser/common), without CEF or a window:
//   the audio ring (transfer with underrun fades, overflow drops, a new stream flushes,
//   concurrent producer / consumer stays uncorrupted, monotonic indices), the shared-memory
//   mapping across "two processes" (two mappings of one region), the video frame hand-over,
//   the ad blocker (suffix matching, hosts list), the media URL choice and the music analysis
//   (a 120 BPM click track, C major and A minor chords, silence).
// Ported from BrowserVST3's Tests/.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <thread>
#include <vector>

#include "Check.h"
#include "AdBlocker.h"
#include "Ipc.h"
#include "MediaUrl.h"
#include "MusicAnalysis.h"
#include "SampleRecorder.h"
#include "SharedAudio.h"
#include "SharedMemory.h"
#include "SharedVideo.h"
#include "engine/Sample.h"
#include "packs/edison/edison.h"

namespace fs = std::filesystem;
using namespace gl::web;

namespace {

void testRingTransfer() {
  auto ring = std::make_unique<SharedAudio>();
  AudioRingProducer producer(*ring);
  AudioRingConsumer consumer(*ring);

  std::vector<float> input(512 * 2);
  for (int i = 0; i < 512; ++i) {
    input[static_cast<std::size_t>(i) * 2] = static_cast<float>(i);
    input[static_cast<std::size_t>(i) * 2 + 1] = -static_cast<float>(i);
  }
  producer.pushInterleaved(input.data(), 512);

  std::vector<float> left(600, -1.0f), right(600, -1.0f);
  consumer.pull(left.data(), right.data(), 600);

  // The last 128 available frames are faded out on underrun to avoid a click;
  // everything before that is bit-exact.
  constexpr int fade = 128;
  bool exact = true, faded = true, silent = true;
  for (int i = 0; i < 512 - fade; ++i) exact = exact && left[static_cast<std::size_t>(i)] == static_cast<float>(i) &&
                                             right[static_cast<std::size_t>(i)] == -static_cast<float>(i);
  for (int i = 512 - fade; i < 512; ++i) faded = faded && std::abs(left[static_cast<std::size_t>(i)]) <= std::abs(static_cast<float>(i)) + 1.0e-6f;
  for (int i = 512; i < 600; ++i) silent = silent && left[static_cast<std::size_t>(i)] == 0.0f && right[static_cast<std::size_t>(i)] == 0.0f;

  expect(exact, "ring: frames arrive bit-exact");
  expect(faded && left[511] == 0.0f, "ring: underrun tail fades to zero");
  expect(silent, "ring: underrun is silence");
  expect(consumer.getUnderrunFrames() == 88, "ring: underrun frames counted");
  expect(producer.getDroppedFrames() == 0, "ring: nothing dropped");
}

void testRingOverflow() {
  auto ring = std::make_unique<SharedAudio>();
  AudioRingProducer producer(*ring);
  AudioRingConsumer consumer(*ring);

  std::vector<float> chunk(1000 * 2, 0.25f);
  for (int pushed = 0; pushed < static_cast<int>(kAudioRingFrames) + 5000; pushed += 1000) producer.pushInterleaved(chunk.data(), 1000);
  expect(producer.getDroppedFrames() > 0, "ring: overflow drops frames");

  std::vector<float> left(1024), right(1024);
  bool intact = true;
  for (int received = 0; received < static_cast<int>(kAudioRingFrames); received += 1024) {
    consumer.pull(left.data(), right.data(), 1024);
    for (int i = 0; i < 1024; ++i) intact = intact && left[static_cast<std::size_t>(i)] == 0.25f;
  }
  expect(intact, "ring: what was written arrives in order");
}

void testRingGenerationFlush() {
  auto ring = std::make_unique<SharedAudio>();
  AudioRingProducer producer(*ring);
  AudioRingConsumer consumer(*ring);

  std::vector<float> left(64), right(64);
  consumer.pull(left.data(), right.data(), 64);  // initialise generation tracking

  std::vector<float> input(128 * 2, 0.5f);
  producer.pushInterleaved(input.data(), 128);
  producer.streamStarted(48000.0, 2);

  consumer.pull(left.data(), right.data(), 64);
  bool flushed = true;
  for (int i = 0; i < 64; ++i) flushed = flushed && left[static_cast<std::size_t>(i)] == 0.0f;
  expect(flushed, "ring: a new stream drops the old stream's frames");
}

void testRingConcurrent() {
  auto ring = std::make_unique<SharedAudio>();
  AudioRingProducer producer(*ring);
  AudioRingConsumer consumer(*ring);

  constexpr int totalFrames = 2000000;
  std::atomic<bool> producerDone{false};
  std::atomic<bool> corrupted{false};
  std::atomic<int> consumed{0};

  std::thread producerThread([&] {
    std::vector<float> buffer(512 * 2);
    int frame = 0;
    while (frame < totalFrames) {
      const int count = std::min(512, totalFrames - frame);
      for (int i = 0; i < count; ++i) {
        const float value = static_cast<float>((frame + i) % 1000);
        buffer[static_cast<std::size_t>(i) * 2] = value;
        buffer[static_cast<std::size_t>(i) * 2 + 1] = value;
      }
      producer.pushInterleaved(buffer.data(), count);
      frame += count;
      if ((frame % 20000) == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    producerDone.store(true);
  });

  std::thread consumerThread([&] {
    std::vector<float> left(333), right(333);
    while (!producerDone.load() || consumed.load() < totalFrames) {
      consumer.pull(left.data(), right.data(), 333);
      for (int i = 0; i < 333; ++i) {
        if (left[static_cast<std::size_t>(i)] != right[static_cast<std::size_t>(i)] || !std::isfinite(left[static_cast<std::size_t>(i)])) corrupted.store(true);
      }
      consumed.fetch_add(333);
    }
  });

  producerThread.join();
  consumerThread.join();
  expect(!corrupted.load(), "ring: concurrent producer and consumer stay uncorrupted");

  // Monotonic indices.
  std::vector<float> input(256 * 2, 0.1f);
  std::vector<float> left(256), right(256);
  for (int block = 0; block < 2000; ++block) {
    producer.pushInterleaved(input.data(), 256);
    consumer.pull(left.data(), right.data(), 256);
  }
  expect(atomicLoadRelaxed(ring->header.writeIndex) >= 2000ull * 256ull &&
             atomicLoadRelaxed(ring->header.readIndex) <= atomicLoadRelaxed(ring->header.writeIndex),
         "ring: indices stay monotonic");
}

void testSharedMemory() {
  SharedMemoryRegion region;
  expect(region.create("T", 4096), "shm: a region is made");
  const std::string name = region.name();
  expect(!name.empty() && region.size() == 4096, "shm: it has a name and its size");

  auto* bytes = static_cast<unsigned char*>(region.data());
  bytes[0] = 42;
  bytes[4095] = 7;

  {
    SharedMemoryRegion other;
    expect(other.attach(name, 4096), "shm: a second mapping attaches (the other process)");
    const auto* seen = static_cast<const unsigned char*>(other.data());
    expect(seen[0] == 42 && seen[4095] == 7, "shm: both mappings see the same memory");
    seen = nullptr;
    other.close();
  }

  region.unlink();
  {
    SharedMemoryRegion gone;
    expect(!gone.attach(name, 4096), "shm: the name is gone once unlinked");
  }
}

void testVideoHandover() {
  SharedVideoBuffer buffer;
  expect(buffer.create(), "video: the shared buffer is made");

  VideoFrameWriter writer(*buffer.get());
  VideoFrameReader reader(*buffer.get());

  int width = 0, height = 0;
  std::uint32_t sequence = 0;
  expect(reader.beginFrame(width, height, sequence) == nullptr, "video: nothing before the first paint");

  std::uint8_t* frame = writer.beginFrame();
  expect(frame != nullptr, "video: the writer takes a buffer");
  for (int i = 0; i < 64 * 32 * 4; ++i) frame[i] = static_cast<std::uint8_t>(i & 0xff);
  writer.publish(64, 32);

  const std::uint8_t* read = reader.beginFrame(width, height, sequence);
  expect(read != nullptr && width == 64 && height == 32, "video: the frame arrives with its size");
  bool same = read != nullptr;
  for (int i = 0; same && i < 64 * 32 * 4; ++i) same = read[i] == static_cast<std::uint8_t>(i & 0xff);
  expect(same, "video: the pixels arrive unchanged");

  std::uint8_t* second = writer.beginFrame();
  expect(second != nullptr && second != frame, "video: a second buffer while the reader holds the first");
  writer.cancelFrame();
  reader.endFrame();

  expect(writer.beginFrame() != nullptr, "video: the buffers are free after endFrame");
}

void testAdBlocker() {
  AdBlocker blocker;
  expect(blocker.isBlockedUrl("https://ads.doubleclick.net/pixel"), "ads: a blocked subdomain");
  expect(blocker.isBlockedUrl("https://doubleclick.net/"), "ads: the domain itself");
  expect(blocker.isBlockedUrl("https://www.googletagmanager.com/gtm.js?id=x"), "ads: tag manager");
  expect(!blocker.isBlockedUrl("https://doubleclick.net.evil.com/x"), "ads: suffix boundary kept");
  expect(!blocker.isBlockedUrl("https://notdoubleclick.net/x"), "ads: not a subdomain");
  expect(!blocker.isBlockedUrl("https://googlevideo.com/videoplayback"), "ads: media host allowed");
  expect(AdBlocker::hostFromUrl("https://User:pass@Ads.DoubleClick.NET:443/path") == "ads.doubleclick.net", "ads: host parsing");
  expect(blocker.isBlockedUrl("https://www.youtube.com/pagead/adview?x=1"), "ads: a YouTube ad endpoint");
  expect(!blocker.isBlockedUrl("https://www.youtube.com/watch?v=abc"), "ads: YouTube playback allowed");

  const std::size_t builtIn = blocker.getNumDomains();
  const fs::path hosts = fs::temp_directory_path() / "gridline-web-adblock-test-hosts.txt";
  {
    std::ofstream out(hosts);
    out << "# test list\ncustom-ad.example\n\n  tracker.example  \n";
  }
  expect(blocker.loadHostsFile(hosts.string()), "ads: a hosts list loads");
  expect(blocker.getNumDomains() == builtIn + 2, "ads: its entries are added");
  expect(blocker.isBlockedUrl("https://sub.custom-ad.example/asset.js"), "ads: a loaded domain blocks subdomains");
  expect(!blocker.isBlockedUrl("https://custom-ad.example.evil.com/x"), "ads: a loaded domain keeps its boundary");
  fs::remove(hosts);
  expect(!blocker.loadHostsFile((fs::temp_directory_path() / "gridline-web-no-such-hosts").string()), "ads: a missing list fails");
}

void testMediaUrl() {
  expect(youtubeWatchUrl("https://www.youtube.com/embed/abcdefghijk?enablejsapi=1") == "https://www.youtube.com/watch?v=abcdefghijk", "media: an embed URL");
  expect(youtubeWatchUrl("https://youtube.com/shorts/shortid") == "https://www.youtube.com/watch?v=shortid", "media: a shorts URL");
  expect(youtubeWatchUrl("HTTPS://WWW.YOUTUBE.COM/embed/UPper") == "https://www.youtube.com/watch?v=UPper", "media: case and host kept");
  expect(youtubeWatchUrl("https://vimeo.com/123456").empty(), "media: not YouTube");
  expect(youtubeWatchUrl("https://youtube.com.evil.com/embed/abc").empty(), "media: a look-alike host");
  expect(extractYouTubeUrl("look at https://youtu.be/xyz?si=1 now") == "https://youtu.be/xyz?si=1", "media: a link in text");
  expect(extractYouTubeUrl("(https://youtube.com/shorts/abc).") == "https://youtube.com/shorts/abc", "media: punctuation trimmed");
  expect(extractYouTubeUrl("https://example.com/youtube.com/watch?v=abc").empty(), "media: not a YouTube link");

  expect(chooseDownloadUrl("https://samplette.io/1", "https://www.youtube.com/watch?v=second", "https://www.youtube.com/watch?v=first", false) ==
             "https://www.youtube.com/watch?v=second",
         "media: a clipboard link beats an unverified player");
  expect(chooseDownloadUrl("https://samplette.io/1", "https://www.youtube.com/watch?v=old", "https://www.youtube.com/watch?v=current", true) ==
             "https://www.youtube.com/watch?v=current",
         "media: a verified player beats an old clipboard link");
  expect(chooseDownloadUrl("https://www.youtube.com/watch?v=current", "https://www.youtube.com/watch?v=old", "", false) ==
             "https://www.youtube.com/watch?v=current",
         "media: a YouTube page wins");
  expect(chooseDownloadUrl("https://example.com", "", "", false) == "https://example.com", "media: the page itself");
}

std::vector<float> makeClickTrack(double bpm, double seconds) {
  constexpr double pi = 3.14159265358979323846;
  constexpr double rate = 44100.0;
  const int samples = static_cast<int>(rate * seconds);
  std::vector<float> buffer(static_cast<std::size_t>(samples), 0.0f);
  const double interval = 60.0 / bpm;
  const int clickSamples = static_cast<int>(rate * 0.005);
  int next = 0, beat = 0;
  while (next < samples) {
    for (int i = 0; i < clickSamples && next + i < samples; ++i) {
      const double envelope = std::exp(-i / (rate * 0.0012));
      buffer[static_cast<std::size_t>(next + i)] += static_cast<float>(0.8 * envelope * std::sin(2.0 * pi * 180.0 * i / rate));
    }
    next = static_cast<int>((++beat) * interval * rate);
  }
  return buffer;
}

std::vector<float> makeChord(const std::vector<double>& frequencies, double seconds) {
  constexpr double pi = 3.14159265358979323846;
  constexpr double rate = 44100.0;
  const int samples = static_cast<int>(rate * seconds);
  std::vector<float> buffer(static_cast<std::size_t>(samples), 0.0f);
  for (const double frequency : frequencies)
    for (int i = 0; i < samples; ++i) buffer[static_cast<std::size_t>(i)] += static_cast<float>(0.15 * std::sin(2.0 * pi * frequency * i / rate));
  return buffer;
}

void testMusicAnalysis() {
  const auto click = makeClickTrack(120.0, 8.0);
  const auto clickResult = analyseMusic(click.data(), static_cast<int>(click.size()), 44100.0);
  expect(std::abs(clickResult.bpm - 120.0) < 3.0, "analysis: a 120 BPM click track reads 120");

  const auto cMajor = makeChord({261.63, 329.63, 392.00}, 4.0);
  const auto cResult = analyseMusic(cMajor.data(), static_cast<int>(cMajor.size()), 44100.0);
  expect(cResult.keyRoot == 0 && !cResult.keyMinor, "analysis: a C major chord is C major");

  const auto aMinor = makeChord({110.0, 220.0, 261.63, 329.63}, 4.0);
  const auto aResult = analyseMusic(aMinor.data(), static_cast<int>(aMinor.size()), 44100.0);
  expect(aResult.keyRoot == 9 && aResult.keyMinor, "analysis: an A minor chord is A minor");

  std::vector<float> silence(static_cast<std::size_t>(44100 * 4), 0.0f);
  const auto silenceResult = analyseMusic(silence.data(), static_cast<int>(silence.size()), 44100.0);
  expect(silenceResult.keyRoot == -1 && silenceResult.bpm == 0.0, "analysis: silence has no key or tempo");
}

void testIpc() {
  const fs::path socket = fs::temp_directory_path() / "gridline-web-ipc-test.sock";
  IpcChannel server, client;
  expect(server.listen(socket.string()), "ipc: the listening side is made");

  bool connected = false;
  std::thread connector([&] {
    connected = client.connect(socket.string(), 2000);
    const char text[] = "hello helper";
    client.send(7, text, sizeof(text));
  });

  expect(server.accept(5000), "ipc: the connection is accepted");
  connector.join();
  expect(connected, "ipc: the other side connects");

  std::uint16_t type = 0;
  std::vector<std::uint8_t> payload;
  expect(server.receive(type, payload) && type == 7 && std::string(reinterpret_cast<const char*>(payload.data())) == "hello helper",
         "ipc: a framed message arrives whole");

  server.shutdown();
  expect(!server.receive(type, payload), "ipc: shutting down unblocks the reader");
  server.close();
  client.close();
  fs::remove(socket);
}

void testSampleRecorder() {
  packs::edison::CaptureRing ring;
  const fs::path wav = fs::temp_directory_path() / "gridline-web-recorder-test.wav";
  fs::remove(wav);

  SampleRecorder recorder;
  expect(recorder.start(wav.string(), 44100.0, ring), "recorder: starts a WAV");

  std::vector<float> left(256, 0.5f), right(256, -0.25f);
  for (int i = 0; i < 8; ++i) ring.write(left.data(), right.data(), 256, true);
  recorder.pump();
  recorder.stop();

  const SamplePtr sample = sampleCache().get(wav.string());
  expect(sample != nullptr && sample->frames() == 8 * 256, "recorder: every captured frame is in the file");
  expect(sample != nullptr && sample->sampleRate == 44100.0, "recorder: the file keeps the sample rate");
  bool values = sample != nullptr && sample->frames() > 1200;
  if (values)
    for (int i = 1000; i < 1100; ++i) values = std::abs(sample->left[static_cast<std::size_t>(i)] - 0.5f) < 1e-6f && std::abs(sample->right.vec()[static_cast<std::size_t>(i)] + 0.25f) < 1e-6f;
  expect(values, "recorder: the samples arrive unchanged (32-bit float)");

  sampleCache().forget(wav.string());
  fs::remove(wav);
}

}  // namespace

int main() {
  testRingTransfer();
  testRingOverflow();
  testRingGenerationFlush();
  testRingConcurrent();
  testSharedMemory();
  testVideoHandover();
  testAdBlocker();
  testMediaUrl();
  testMusicAnalysis();
  testIpc();
  testSampleRecorder();
  return finish();
}
