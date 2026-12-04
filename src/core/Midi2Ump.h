// Gridline — MIDI 2.0 Universal MIDI Packet (UMP) Foundation (K-215).
//
// Clean-room, zero-allocation UMP framing, exact MIDI 1.0 <-> MIDI 2.0 bit-scaling
// translation per MIDI 2.0 specification, Type 0 / Type 2 / Type 4 encode/decode,
// stateful multi-packet stream parser, high-resolution normalized event bridge,
// and platform UMP capability reporting.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>

namespace gl::midi2 {

// UMP Message Types (4-bit nibble in bits 31..28 of word 0).
enum class MessageType : uint8_t {
  Utility = 0x0,        // 32-bit: NOOP, JR Clock, JR Timestamp
  System = 0x1,         // 32-bit: System Real Time / System Common
  Midi1Channel = 0x2,   // 32-bit: MIDI 1.0 Channel Voice in UMP
  Data64 = 0x3,         // 64-bit: SysEx7
  Midi2Channel = 0x4,   // 64-bit: MIDI 2.0 Channel Voice
  Data128 = 0x5,        // 128-bit: SysEx8 / Mixed Data Set
  Reserved6 = 0x6,      // 32-bit
  Reserved7 = 0x7,      // 32-bit
  Reserved8 = 0x8,      // 64-bit
  Reserved9 = 0x9,      // 64-bit
  ReservedA = 0xA,      // 64-bit
  ReservedB = 0xB,      // 96-bit
  ReservedC = 0xC,      // 96-bit
  FlexData = 0xD,       // 128-bit
  ReservedE = 0xE,      // 128-bit
  UmpStream = 0xF       // 128-bit
};

// Utility status nibbles (MT 0x0, bits 23..20 of word 0).
enum class UtilityStatus : uint8_t {
  Noop = 0x0,
  JrClock = 0x1,
  JrTimestamp = 0x2
};

// MIDI 2.0 Channel Voice opcodes (MT 0x4, bits 23..20 of word 0).
enum class Midi2Opcode : uint8_t {
  RegisteredPerNoteCtrl = 0x0,
  AssignablePerNoteCtrl = 0x1,
  RegisteredCtrl = 0x2,
  AssignableCtrl = 0x3,
  RelRegisteredCtrl = 0x4,
  RelAssignableCtrl = 0x5,
  PerNotePitchBend = 0x6,
  NoteOff = 0x8,
  NoteOn = 0x9,
  PolyPressure = 0xA,
  ControlChange = 0xB,
  ProgramChange = 0xC,
  ChannelPressure = 0xD,
  PitchBend = 0xE,
  PerNoteManagement = 0xF
};

// Word count (1..4 32-bit words) defined by the UMP specification for every Message Type.
inline constexpr uint8_t wordCountForType(uint8_t mt) noexcept {
  switch (mt & 0x0F) {
    case 0x0:
    case 0x1:
    case 0x2:
    case 0x6:
    case 0x7: return 1;
    case 0x3:
    case 0x4:
    case 0x8:
    case 0x9:
    case 0xA: return 2;
    case 0xB:
    case 0xC: return 3;
    case 0x5:
    case 0xD:
    case 0xE:
    case 0xF: return 4;
    default: return 1;
  }
}

// Fixed-size, trivially copyable, zero-allocation UMP packet (up to 128 bits / 4 words).
struct UmpPacket {
  uint32_t words[4] = {0, 0, 0, 0};

  MessageType messageType() const noexcept {
    return static_cast<MessageType>((words[0] >> 28) & 0x0Fu);
  }
  uint8_t rawMessageType() const noexcept {
    return static_cast<uint8_t>((words[0] >> 28) & 0x0Fu);
  }
  uint8_t wordCount() const noexcept {
    return wordCountForType(rawMessageType());
  }
  uint8_t group() const noexcept {
    return static_cast<uint8_t>((words[0] >> 24) & 0x0Fu);
  }
  uint8_t statusByte() const noexcept {
    return static_cast<uint8_t>((words[0] >> 16) & 0xFFu);
  }
  uint8_t opcode() const noexcept {
    return static_cast<uint8_t>((words[0] >> 20) & 0x0Fu);
  }
  uint8_t channel() const noexcept {
    return static_cast<uint8_t>((words[0] >> 16) & 0x0Fu);
  }
  bool operator==(const UmpPacket& o) const noexcept {
    const uint8_t n = wordCount();
    if (n != o.wordCount()) return false;
    for (uint8_t i = 0; i < n; ++i)
      if (words[i] != o.words[i]) return false;
    return true;
  }
  bool operator!=(const UmpPacket& o) const noexcept { return !(*this == o); }
};

// ---- Exact MIDI 1.0 <-> MIDI 2.0 Bit-Scaling Translation ----
// Min 0 -> 0; center 0x40 / 0x2000 -> exact 0x8000 / 0x80000000; max 0x7F / 0x3FFF -> exact 0xFFFF / 0xFFFFFFFF.

inline constexpr uint16_t upscale7to16(uint8_t v) noexcept {
  const uint16_t s = static_cast<uint16_t>(v & 0x7Fu);
  const uint16_t shifted = static_cast<uint16_t>(s << 9);
  if (s <= 0x40u) return shifted;
  const uint16_t rep = static_cast<uint16_t>(s & 0x3Fu);  // 6 bits repeated across lower 9 bits
  return static_cast<uint16_t>(shifted | (rep << 3) | (rep >> 3));
}

inline constexpr uint32_t upscale7to32(uint8_t v) noexcept {
  const uint32_t s = static_cast<uint32_t>(v & 0x7Fu);
  const uint32_t shifted = s << 25;
  if (s <= 0x40u) return shifted;
  const uint32_t rep = s & 0x3Fu;  // 6 bits repeated across lower 25 bits
  return shifted | (rep << 19) | (rep << 13) | (rep << 7) | (rep << 1) | (rep >> 5);
}

inline constexpr uint32_t upscale14to32(uint16_t v) noexcept {
  const uint32_t s = static_cast<uint32_t>(v & 0x3FFFu);
  const uint32_t shifted = s << 18;
  if (s <= 0x2000u) return shifted;
  const uint32_t rep = s & 0x1FFFu;  // 13 bits repeated across lower 18 bits
  return shifted | (rep << 5) | (rep >> 8);
}

inline constexpr uint8_t downscale16to7(uint16_t v) noexcept {
  return static_cast<uint8_t>(v >> 9);
}

// MIDI 2.0 Note-On velocity downscale: any nonzero 16-bit velocity maps to at least 1 (never Note-Off).
inline constexpr uint8_t downscaleVelocity16to7(uint16_t v) noexcept {
  if (v == 0u) return 0u;
  const uint8_t d = static_cast<uint8_t>(v >> 9);
  return d == 0u ? 1u : d;
}

inline constexpr uint8_t downscale32to7(uint32_t v) noexcept {
  return static_cast<uint8_t>(v >> 25);
}

inline constexpr uint16_t downscale32to14(uint32_t v) noexcept {
  return static_cast<uint16_t>(v >> 18);
}

// Normalized conversions without 7-bit quantization loss.
inline constexpr double norm16(uint16_t v) noexcept {
  return static_cast<double>(v) / 65535.0;
}
inline constexpr double norm32(uint32_t v) noexcept {
  return static_cast<double>(v) / 4294967295.0;
}
// Pitch bend 32-bit: 0x00000000 -> -1.0, 0x80000000 -> 0.0 (exact!), 0xFFFFFFFF -> +1.0.
inline constexpr double bend32ToBipolar(uint32_t v) noexcept {
  if (v == 0x80000000u) return 0.0;
  if (v > 0x80000000u) return static_cast<double>(v - 0x80000000u) / 2147483647.0;
  return -static_cast<double>(0x80000000u - v) / 2147483648.0;
}
inline constexpr uint32_t bipolarToBend32(double b) noexcept {
  if (b <= -1.0) return 0x00000000u;
  if (b >= 1.0) return 0xFFFFFFFFu;
  if (b == 0.0) return 0x80000000u;
  if (b > 0.0) return 0x80000000u + static_cast<uint32_t>(b * 2147483647.0 + 0.5);
  return 0x80000000u - static_cast<uint32_t>((-b) * 2147483648.0 + 0.5);
}

// ---- Message Type 0x0: Utility Encoders (32-bit) ----
UmpPacket makeNoop() noexcept;
UmpPacket makeJrClock(uint16_t clock16) noexcept;
UmpPacket makeJrTimestamp(uint16_t timestamp16) noexcept;

// ---- Message Type 0x2: MIDI 1.0 Channel Voice in UMP (32-bit) ----
UmpPacket makeMidi1ChannelVoice(uint8_t group, uint8_t status, uint8_t d1, uint8_t d2) noexcept;
UmpPacket makeMidi1NoteOn(uint8_t group, uint8_t channel, uint8_t note, uint8_t vel7) noexcept;
UmpPacket makeMidi1NoteOff(uint8_t group, uint8_t channel, uint8_t note, uint8_t vel7) noexcept;
UmpPacket makeMidi1CC(uint8_t group, uint8_t channel, uint8_t cc, uint8_t val7) noexcept;
UmpPacket makeMidi1PitchBend(uint8_t group, uint8_t channel, uint16_t bend14) noexcept;

// ---- Message Type 0x4: MIDI 2.0 Channel Voice Encoders (64-bit) ----
UmpPacket makeMidi2NoteOn(uint8_t group, uint8_t channel, uint8_t note, uint16_t vel16,
                          uint8_t attrType = 0, uint16_t attrData = 0) noexcept;
UmpPacket makeMidi2NoteOff(uint8_t group, uint8_t channel, uint8_t note, uint16_t vel16,
                           uint8_t attrType = 0, uint16_t attrData = 0) noexcept;
UmpPacket makeMidi2PolyPressure(uint8_t group, uint8_t channel, uint8_t note, uint32_t data32) noexcept;
UmpPacket makeMidi2RegisteredPerNoteCtrl(uint8_t group, uint8_t channel, uint8_t note, uint8_t index, uint32_t data32) noexcept;
UmpPacket makeMidi2AssignablePerNoteCtrl(uint8_t group, uint8_t channel, uint8_t note, uint8_t index, uint32_t data32) noexcept;
UmpPacket makeMidi2CC(uint8_t group, uint8_t channel, uint8_t index, uint32_t data32) noexcept;
UmpPacket makeMidi2ProgramChange(uint8_t group, uint8_t channel, uint8_t program,
                                 bool bankValid = false, uint8_t bankMsb = 0, uint8_t bankLsb = 0) noexcept;
UmpPacket makeMidi2ChannelPressure(uint8_t group, uint8_t channel, uint32_t data32) noexcept;
UmpPacket makeMidi2PitchBend(uint8_t group, uint8_t channel, uint32_t data32) noexcept;
UmpPacket makeMidi2PerNotePitchBend(uint8_t group, uint8_t channel, uint8_t note, uint32_t data32) noexcept;
UmpPacket makeMidi2PerNoteManagement(uint8_t group, uint8_t channel, uint8_t note, bool detach, bool reset) noexcept;

// ---- Protocol Translation (MIDI 1.0 UMP <-> MIDI 2.0 UMP) ----
bool translateMidi1ToMidi2(const UmpPacket& in, UmpPacket& out) noexcept;
bool translateMidi2ToMidi1(const UmpPacket& in, UmpPacket& out) noexcept;

// ---- High-Resolution Normalized Event Bridge ----
struct HighResMidiEvent {
  enum class Kind : uint8_t {
    None = 0,
    UtilityNoop,
    UtilityJrClock,
    UtilityJrTimestamp,
    NoteOff,
    NoteOn,
    PolyPressure,
    RegisteredPerNoteCtrl,
    AssignablePerNoteCtrl,
    ControlChange,
    ProgramChange,
    ChannelPressure,
    PitchBend,
    PerNotePitchBend,
    PerNoteManagement
  };
  Kind kind = Kind::None;
  bool isMidi2 = false;
  uint8_t group = 0;
  uint8_t channel = 0;
  uint8_t note = 0;
  uint8_t controller = 0;   // CC index, per-note controller index, or program number
  uint8_t attrType = 0;     // Note-On/Off attribute type
  uint16_t velocity16 = 0;  // 16-bit velocity (upscaled for MIDI 1.0)
  uint16_t attrData = 0;    // Note-On/Off attribute data or JR utility 16-bit value
  uint32_t value32 = 0;     // 32-bit CC / pressure / pitch bend / per-note value
  uint8_t bankMsb = 0;
  uint8_t bankLsb = 0;
  bool bankValid = false;
  bool detach = false;
  bool resetNote = false;
  double normalized = 0.0;  // 0..1 for vel/CC/pressure, -1..+1 for pitch bend
  // MIDI 1.0 fallback bytes (0 if no direct 1.0 equivalent).
  uint8_t status7 = 0;
  uint8_t data1_7 = 0;
  uint8_t data2_7 = 0;
};

// Decodes Type 0, Type 2, and Type 4 UMP packets into HighResMidiEvent without heap allocation.
bool decodePacket(const UmpPacket& pkt, HighResMidiEvent& out) noexcept;

// ---- Zero-Allocation Multi-Packet UMP Stream Parser ----
// Handles mixed 32-bit, 64-bit, 96-bit, and 128-bit UMP streams safely across arbitrary chunk boundaries.
class UmpStreamParser {
 public:
  void reset() noexcept {
    have_ = 0;
    need_ = 0;
    buf_ = UmpPacket{};
  }
  bool feedWord(uint32_t word, UmpPacket& out) noexcept {
    if (have_ == 0) {
      const uint8_t mt = static_cast<uint8_t>((word >> 28) & 0x0Fu);
      need_ = wordCountForType(mt);
      buf_ = UmpPacket{};
    }
    if (have_ < 4) buf_.words[have_++] = word;
    if (have_ >= need_) {
      out = buf_;
      have_ = 0;
      need_ = 0;
      return true;
    }
    return false;
  }
  template <typename Fn>
  size_t parse(const uint32_t* words, size_t count, Fn&& onPacket) {
    if (!words || count == 0) return 0;
    size_t packets = 0;
    UmpPacket pkt;
    for (size_t i = 0; i < count; ++i) {
      if (feedWord(words[i], pkt)) {
        onPacket(pkt);
        ++packets;
      }
    }
    return packets;
  }
  bool hasPending() const noexcept { return have_ > 0; }
  uint8_t pendingWords() const noexcept { return have_; }
  uint8_t expectedWords() const noexcept { return need_; }

 private:
  UmpPacket buf_;
  uint8_t have_ = 0;
  uint8_t need_ = 0;
};

// ---- Platform UMP Backend Capability ----
struct PlatformCapability {
  const char* backend = "";
  const char* detail = "";
  bool nativeUmpSupported = false;
};

PlatformCapability platformCapability() noexcept;

}  // namespace gl::midi2
