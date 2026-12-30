#include "SampleRecorder.h"

#include "packs/edison/edison.h"

#include <algorithm>
#include <cstring>

namespace gl::web {
namespace {
constexpr int kChunk = 4096;

void put32(std::ofstream& out, std::uint32_t v) {
  const unsigned char bytes[4] = {static_cast<unsigned char>(v & 0xff), static_cast<unsigned char>((v >> 8) & 0xff),
                                  static_cast<unsigned char>((v >> 16) & 0xff), static_cast<unsigned char>((v >> 24) & 0xff)};
  out.write(reinterpret_cast<const char*>(bytes), 4);
}
void put16(std::ofstream& out, std::uint16_t v) {
  const unsigned char bytes[2] = {static_cast<unsigned char>(v & 0xff), static_cast<unsigned char>((v >> 8) & 0xff)};
  out.write(reinterpret_cast<const char*>(bytes), 2);
}
}  // namespace

SampleRecorder::SampleRecorder() = default;

SampleRecorder::~SampleRecorder() {
  if (recording_) stop();
}

bool SampleRecorder::start(const std::string& path, double sampleRate, packs::edison::CaptureRing& ring) {
  if (recording_) stop();
  if (sampleRate <= 0.0) return false;

  out_.open(path, std::ios::binary | std::ios::trunc);
  if (!out_) return false;

  path_ = path;
  ring_ = &ring;
  readPos_ = ring.written();
  framesWritten_ = 0;
  sampleRate_ = sampleRate;
  left_.resize(kChunk);
  right_.resize(kChunk);
  interleaved_.resize(static_cast<std::size_t>(kChunk) * 2);

  writeHeader(0);
  recording_ = true;
  return true;
}

bool SampleRecorder::writeHeader(std::uint32_t dataBytes) {
  const auto rate = static_cast<std::uint32_t>(sampleRate_ + 0.5);
  out_.seekp(0);
  out_.write("RIFF", 4);
  put32(out_, 36 + dataBytes);
  out_.write("WAVE", 4);
  out_.write("fmt ", 4);
  put32(out_, 16);
  put16(out_, 3);  // IEEE float
  put16(out_, 2);  // stereo
  put32(out_, rate);
  put32(out_, rate * 2 * 4);
  put16(out_, 2 * 4);
  put16(out_, 32);
  out_.write("data", 4);
  put32(out_, dataBytes);
  out_.seekp(0, std::ios::end);
  return out_.good();
}

void SampleRecorder::writeFrames(const float* L, const float* R, int n) {
  const auto maxFrames = static_cast<std::uint64_t>(kMaxSeconds * sampleRate_);
  const std::uint64_t remaining = maxFrames > framesWritten_ ? maxFrames - framesWritten_ : 0;
  n = static_cast<int>(std::min<std::uint64_t>(static_cast<std::uint64_t>(std::max(0, n)), remaining));
  if (n <= 0) return;

  for (int i = 0; i < n; ++i) interleaved_[static_cast<std::size_t>(i) * 2] = L[i], interleaved_[static_cast<std::size_t>(i) * 2 + 1] = R[i];
  out_.write(reinterpret_cast<const char*>(interleaved_.data()), static_cast<std::streamsize>(sizeof(float) * 2 * static_cast<std::size_t>(n)));
  framesWritten_ += static_cast<std::uint64_t>(n);
}

void SampleRecorder::pump() {
  if (!recording_ || !ring_) return;

  const auto maxFrames = static_cast<std::uint64_t>(kMaxSeconds * sampleRate_);
  while (framesWritten_ < maxFrames) {
    const std::size_t got = ring_->read(readPos_, kChunk, left_.data(), right_.data(), nullptr);
    if (got == 0) break;
    writeFrames(left_.data(), right_.data(), static_cast<int>(got));
  }

  if (framesWritten_ >= maxFrames) stop();
}

void SampleRecorder::stop() {
  if (!recording_) return;
  recording_ = false;

  const auto dataBytes = static_cast<std::uint32_t>(framesWritten_ * 2 * 4);
  writeHeader(dataBytes);
  out_.flush();
  out_.close();
  ring_ = nullptr;
}

}  // namespace gl::web
