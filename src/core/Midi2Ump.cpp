// Gridline — MIDI 2.0 Universal MIDI Packet (UMP) implementation (K-215).
#include "Midi2Ump.h"

namespace gl::midi2 {

// ---- Message Type 0x0: Utility (32-bit) ----

UmpPacket makeNoop() noexcept {
  UmpPacket p;
  p.words[0] = 0x00000000u;
  return p;
}

UmpPacket makeJrClock(uint16_t clock16) noexcept {
  UmpPacket p;
  p.words[0] = (0x0u << 28) | (static_cast<uint32_t>(UtilityStatus::JrClock) << 20) | static_cast<uint32_t>(clock16);
  return p;
}

UmpPacket makeJrTimestamp(uint16_t timestamp16) noexcept {
  UmpPacket p;
  p.words[0] = (0x0u << 28) | (static_cast<uint32_t>(UtilityStatus::JrTimestamp) << 20) | static_cast<uint32_t>(timestamp16);
  return p;
}

// ---- Message Type 0x2: MIDI 1.0 Channel Voice (32-bit) ----

UmpPacket makeMidi1ChannelVoice(uint8_t group, uint8_t status, uint8_t d1, uint8_t d2) noexcept {
  UmpPacket p;
  const uint32_t g = static_cast<uint32_t>(group & 0x0Fu);
  const uint32_t s = static_cast<uint32_t>(status & 0xFFu);
  const uint32_t b1 = static_cast<uint32_t>(d1 & 0x7Fu);
  const uint32_t b2 = static_cast<uint32_t>(d2 & 0x7Fu);
  p.words[0] = (0x2u << 28) | (g << 24) | (s << 16) | (b1 << 8) | b2;
  return p;
}

UmpPacket makeMidi1NoteOn(uint8_t group, uint8_t channel, uint8_t note, uint8_t vel7) noexcept {
  return makeMidi1ChannelVoice(group, static_cast<uint8_t>(0x90u | (channel & 0x0Fu)), note, vel7);
}

UmpPacket makeMidi1NoteOff(uint8_t group, uint8_t channel, uint8_t note, uint8_t vel7) noexcept {
  return makeMidi1ChannelVoice(group, static_cast<uint8_t>(0x80u | (channel & 0x0Fu)), note, vel7);
}

UmpPacket makeMidi1CC(uint8_t group, uint8_t channel, uint8_t cc, uint8_t val7) noexcept {
  return makeMidi1ChannelVoice(group, static_cast<uint8_t>(0xB0u | (channel & 0x0Fu)), cc, val7);
}

UmpPacket makeMidi1PitchBend(uint8_t group, uint8_t channel, uint16_t bend14) noexcept {
  const uint8_t lsb = static_cast<uint8_t>(bend14 & 0x7Fu);
  const uint8_t msb = static_cast<uint8_t>((bend14 >> 7) & 0x7Fu);
  return makeMidi1ChannelVoice(group, static_cast<uint8_t>(0xE0u | (channel & 0x0Fu)), lsb, msb);
}

// ---- Message Type 0x4: MIDI 2.0 Channel Voice (64-bit) ----

static inline uint32_t m2Head(uint8_t group, Midi2Opcode op, uint8_t channel, uint8_t index, uint8_t byte4) noexcept {
  return (0x4u << 28) | (static_cast<uint32_t>(group & 0x0Fu) << 24) |
         (static_cast<uint32_t>(static_cast<uint8_t>(op) & 0x0Fu) << 20) |
         (static_cast<uint32_t>(channel & 0x0Fu) << 16) |
         (static_cast<uint32_t>(index) << 8) | static_cast<uint32_t>(byte4);
}

UmpPacket makeMidi2NoteOn(uint8_t group, uint8_t channel, uint8_t note, uint16_t vel16,
                          uint8_t attrType, uint16_t attrData) noexcept {
  UmpPacket p;
  p.words[0] = m2Head(group, Midi2Opcode::NoteOn, channel, static_cast<uint8_t>(note & 0x7Fu), attrType);
  p.words[1] = (static_cast<uint32_t>(vel16) << 16) | static_cast<uint32_t>(attrData);
  return p;
}

UmpPacket makeMidi2NoteOff(uint8_t group, uint8_t channel, uint8_t note, uint16_t vel16,
                           uint8_t attrType, uint16_t attrData) noexcept {
  UmpPacket p;
  p.words[0] = m2Head(group, Midi2Opcode::NoteOff, channel, static_cast<uint8_t>(note & 0x7Fu), attrType);
  p.words[1] = (static_cast<uint32_t>(vel16) << 16) | static_cast<uint32_t>(attrData);
  return p;
}

UmpPacket makeMidi2PolyPressure(uint8_t group, uint8_t channel, uint8_t note, uint32_t data32) noexcept {
  UmpPacket p;
  p.words[0] = m2Head(group, Midi2Opcode::PolyPressure, channel, static_cast<uint8_t>(note & 0x7Fu), 0);
  p.words[1] = data32;
  return p;
}

UmpPacket makeMidi2RegisteredPerNoteCtrl(uint8_t group, uint8_t channel, uint8_t note, uint8_t index, uint32_t data32) noexcept {
  UmpPacket p;
  p.words[0] = m2Head(group, Midi2Opcode::RegisteredPerNoteCtrl, channel, static_cast<uint8_t>(note & 0x7Fu), index);
  p.words[1] = data32;
  return p;
}

UmpPacket makeMidi2AssignablePerNoteCtrl(uint8_t group, uint8_t channel, uint8_t note, uint8_t index, uint32_t data32) noexcept {
  UmpPacket p;
  p.words[0] = m2Head(group, Midi2Opcode::AssignablePerNoteCtrl, channel, static_cast<uint8_t>(note & 0x7Fu), index);
  p.words[1] = data32;
  return p;
}

UmpPacket makeMidi2CC(uint8_t group, uint8_t channel, uint8_t index, uint32_t data32) noexcept {
  UmpPacket p;
  p.words[0] = m2Head(group, Midi2Opcode::ControlChange, channel, static_cast<uint8_t>(index & 0x7Fu), 0);
  p.words[1] = data32;
  return p;
}

UmpPacket makeMidi2ProgramChange(uint8_t group, uint8_t channel, uint8_t program,
                                 bool bankValid, uint8_t bankMsb, uint8_t bankLsb) noexcept {
  UmpPacket p;
  p.words[0] = m2Head(group, Midi2Opcode::ProgramChange, channel, 0, bankValid ? 0x01u : 0x00u);
  p.words[1] = (static_cast<uint32_t>(program & 0x7Fu) << 24) |
               (bankValid ? ((static_cast<uint32_t>(bankMsb & 0x7Fu) << 8) | static_cast<uint32_t>(bankLsb & 0x7Fu)) : 0u);
  return p;
}

UmpPacket makeMidi2ChannelPressure(uint8_t group, uint8_t channel, uint32_t data32) noexcept {
  UmpPacket p;
  p.words[0] = m2Head(group, Midi2Opcode::ChannelPressure, channel, 0, 0);
  p.words[1] = data32;
  return p;
}

UmpPacket makeMidi2PitchBend(uint8_t group, uint8_t channel, uint32_t data32) noexcept {
  UmpPacket p;
  p.words[0] = m2Head(group, Midi2Opcode::PitchBend, channel, 0, 0);
  p.words[1] = data32;
  return p;
}

UmpPacket makeMidi2PerNotePitchBend(uint8_t group, uint8_t channel, uint8_t note, uint32_t data32) noexcept {
  UmpPacket p;
  p.words[0] = m2Head(group, Midi2Opcode::PerNotePitchBend, channel, static_cast<uint8_t>(note & 0x7Fu), 0);
  p.words[1] = data32;
  return p;
}

UmpPacket makeMidi2PerNoteManagement(uint8_t group, uint8_t channel, uint8_t note, bool detach, bool reset) noexcept {
  UmpPacket p;
  const uint8_t flags = static_cast<uint8_t>((detach ? 0x02u : 0x00u) | (reset ? 0x01u : 0x00u));
  p.words[0] = m2Head(group, Midi2Opcode::PerNoteManagement, channel, static_cast<uint8_t>(note & 0x7Fu), flags);
  p.words[1] = 0;
  return p;
}

// ---- Protocol Translation ----

bool translateMidi1ToMidi2(const UmpPacket& in, UmpPacket& out) noexcept {
  if (in.messageType() != MessageType::Midi1Channel) return false;
  const uint8_t group = in.group();
  const uint8_t op = in.opcode();
  const uint8_t ch = in.channel();
  const uint8_t d1 = static_cast<uint8_t>((in.words[0] >> 8) & 0x7Fu);
  const uint8_t d2 = static_cast<uint8_t>(in.words[0] & 0x7Fu);
  switch (op) {
    case 0x8:
      out = makeMidi2NoteOff(group, ch, d1, upscale7to16(d2));
      return true;
    case 0x9:
      if (d2 == 0)
        out = makeMidi2NoteOff(group, ch, d1, 0);
      else
        out = makeMidi2NoteOn(group, ch, d1, upscale7to16(d2));
      return true;
    case 0xA:
      out = makeMidi2PolyPressure(group, ch, d1, upscale7to32(d2));
      return true;
    case 0xB:
      out = makeMidi2CC(group, ch, d1, upscale7to32(d2));
      return true;
    case 0xC:
      out = makeMidi2ProgramChange(group, ch, d1, false, 0, 0);
      return true;
    case 0xD:
      out = makeMidi2ChannelPressure(group, ch, upscale7to32(d1));
      return true;
    case 0xE: {
      const uint16_t b14 = static_cast<uint16_t>(d1 | (static_cast<uint16_t>(d2) << 7));
      out = makeMidi2PitchBend(group, ch, upscale14to32(b14));
      return true;
    }
    default: return false;
  }
}

bool translateMidi2ToMidi1(const UmpPacket& in, UmpPacket& out) noexcept {
  if (in.messageType() != MessageType::Midi2Channel) return false;
  const uint8_t group = in.group();
  const uint8_t op = in.opcode();
  const uint8_t ch = in.channel();
  const uint8_t idx = static_cast<uint8_t>((in.words[0] >> 8) & 0x7Fu);
  switch (static_cast<Midi2Opcode>(op)) {
    case Midi2Opcode::NoteOff:
      out = makeMidi1NoteOff(group, ch, idx, downscale16to7(static_cast<uint16_t>(in.words[1] >> 16)));
      return true;
    case Midi2Opcode::NoteOn:
      out = makeMidi1NoteOn(group, ch, idx, downscaleVelocity16to7(static_cast<uint16_t>(in.words[1] >> 16)));
      return true;
    case Midi2Opcode::PolyPressure:
      out = makeMidi1ChannelVoice(group, static_cast<uint8_t>(0xA0u | ch), idx, downscale32to7(in.words[1]));
      return true;
    case Midi2Opcode::ControlChange:
      out = makeMidi1CC(group, ch, idx, downscale32to7(in.words[1]));
      return true;
    case Midi2Opcode::ProgramChange: {
      const uint8_t prog = static_cast<uint8_t>((in.words[1] >> 24) & 0x7Fu);
      out = makeMidi1ChannelVoice(group, static_cast<uint8_t>(0xC0u | ch), prog, 0);
      return true;
    }
    case Midi2Opcode::ChannelPressure:
      out = makeMidi1ChannelVoice(group, static_cast<uint8_t>(0xD0u | ch), downscale32to7(in.words[1]), 0);
      return true;
    case Midi2Opcode::PitchBend:
      out = makeMidi1PitchBend(group, ch, downscale32to14(in.words[1]));
      return true;
    default: return false;  // Per-note controllers / per-note bend have no single MIDI 1.0 packet
  }
}

// ---- High-Resolution Event Bridge ----

bool decodePacket(const UmpPacket& pkt, HighResMidiEvent& out) noexcept {
  out = HighResMidiEvent{};
  out.group = pkt.group();
  const MessageType mt = pkt.messageType();
  if (mt == MessageType::Utility) {
    const uint8_t st = static_cast<uint8_t>((pkt.words[0] >> 20) & 0x0Fu);
    out.attrData = static_cast<uint16_t>(pkt.words[0] & 0xFFFFu);
    switch (static_cast<UtilityStatus>(st)) {
      case UtilityStatus::Noop: out.kind = HighResMidiEvent::Kind::UtilityNoop; return true;
      case UtilityStatus::JrClock: out.kind = HighResMidiEvent::Kind::UtilityJrClock; return true;
      case UtilityStatus::JrTimestamp: out.kind = HighResMidiEvent::Kind::UtilityJrTimestamp; return true;
      default: return false;
    }
  }
  if (mt == MessageType::Midi1Channel) {
    const uint8_t op = pkt.opcode();
    const uint8_t ch = pkt.channel();
    const uint8_t d1 = static_cast<uint8_t>((pkt.words[0] >> 8) & 0x7Fu);
    const uint8_t d2 = static_cast<uint8_t>(pkt.words[0] & 0x7Fu);
    out.isMidi2 = false;
    out.channel = ch;
    out.status7 = pkt.statusByte();
    out.data1_7 = d1;
    out.data2_7 = d2;
    switch (op) {
      case 0x8:
        out.kind = HighResMidiEvent::Kind::NoteOff;
        out.note = d1;
        out.velocity16 = upscale7to16(d2);
        out.normalized = norm16(out.velocity16);
        return true;
      case 0x9:
        out.note = d1;
        if (d2 == 0) {
          out.kind = HighResMidiEvent::Kind::NoteOff;
          out.velocity16 = 0;
          out.normalized = 0.0;
        } else {
          out.kind = HighResMidiEvent::Kind::NoteOn;
          out.velocity16 = upscale7to16(d2);
          out.normalized = norm16(out.velocity16);
        }
        return true;
      case 0xA:
        out.kind = HighResMidiEvent::Kind::PolyPressure;
        out.note = d1;
        out.value32 = upscale7to32(d2);
        out.normalized = norm32(out.value32);
        return true;
      case 0xB:
        out.kind = HighResMidiEvent::Kind::ControlChange;
        out.controller = d1;
        out.value32 = upscale7to32(d2);
        out.normalized = norm32(out.value32);
        return true;
      case 0xC:
        out.kind = HighResMidiEvent::Kind::ProgramChange;
        out.controller = d1;
        return true;
      case 0xD:
        out.kind = HighResMidiEvent::Kind::ChannelPressure;
        out.value32 = upscale7to32(d1);
        out.normalized = norm32(out.value32);
        return true;
      case 0xE: {
        out.kind = HighResMidiEvent::Kind::PitchBend;
        const uint16_t b14 = static_cast<uint16_t>(d1 | (static_cast<uint16_t>(d2) << 7));
        out.value32 = upscale14to32(b14);
        out.normalized = bend32ToBipolar(out.value32);
        return true;
      }
      default: return false;
    }
  }
  if (mt == MessageType::Midi2Channel) {
    const uint8_t op = pkt.opcode();
    const uint8_t ch = pkt.channel();
    const uint8_t b3 = static_cast<uint8_t>((pkt.words[0] >> 8) & 0xFFu);
    const uint8_t b4 = static_cast<uint8_t>(pkt.words[0] & 0xFFu);
    const uint32_t w1 = pkt.words[1];
    out.isMidi2 = true;
    out.channel = ch;
    switch (static_cast<Midi2Opcode>(op)) {
      case Midi2Opcode::NoteOff:
        out.kind = HighResMidiEvent::Kind::NoteOff;
        out.note = static_cast<uint8_t>(b3 & 0x7Fu);
        out.attrType = b4;
        out.velocity16 = static_cast<uint16_t>(w1 >> 16);
        out.attrData = static_cast<uint16_t>(w1 & 0xFFFFu);
        out.normalized = norm16(out.velocity16);
        out.status7 = static_cast<uint8_t>(0x80u | ch);
        out.data1_7 = out.note;
        out.data2_7 = downscale16to7(out.velocity16);
        return true;
      case Midi2Opcode::NoteOn:
        out.kind = HighResMidiEvent::Kind::NoteOn;
        out.note = static_cast<uint8_t>(b3 & 0x7Fu);
        out.attrType = b4;
        out.velocity16 = static_cast<uint16_t>(w1 >> 16);
        out.attrData = static_cast<uint16_t>(w1 & 0xFFFFu);
        out.normalized = norm16(out.velocity16);
        out.status7 = static_cast<uint8_t>(0x90u | ch);
        out.data1_7 = out.note;
        out.data2_7 = downscaleVelocity16to7(out.velocity16);
        return true;
      case Midi2Opcode::PolyPressure:
        out.kind = HighResMidiEvent::Kind::PolyPressure;
        out.note = static_cast<uint8_t>(b3 & 0x7Fu);
        out.value32 = w1;
        out.normalized = norm32(w1);
        out.status7 = static_cast<uint8_t>(0xA0u | ch);
        out.data1_7 = out.note;
        out.data2_7 = downscale32to7(w1);
        return true;
      case Midi2Opcode::RegisteredPerNoteCtrl:
        out.kind = HighResMidiEvent::Kind::RegisteredPerNoteCtrl;
        out.note = static_cast<uint8_t>(b3 & 0x7Fu);
        out.controller = b4;
        out.value32 = w1;
        out.normalized = norm32(w1);
        return true;
      case Midi2Opcode::AssignablePerNoteCtrl:
        out.kind = HighResMidiEvent::Kind::AssignablePerNoteCtrl;
        out.note = static_cast<uint8_t>(b3 & 0x7Fu);
        out.controller = b4;
        out.value32 = w1;
        out.normalized = norm32(w1);
        return true;
      case Midi2Opcode::ControlChange:
        out.kind = HighResMidiEvent::Kind::ControlChange;
        out.controller = static_cast<uint8_t>(b3 & 0x7Fu);
        out.value32 = w1;
        out.normalized = norm32(w1);
        out.status7 = static_cast<uint8_t>(0xB0u | ch);
        out.data1_7 = out.controller;
        out.data2_7 = downscale32to7(w1);
        return true;
      case Midi2Opcode::ProgramChange:
        out.kind = HighResMidiEvent::Kind::ProgramChange;
        out.bankValid = (b4 & 0x01u) != 0;
        out.controller = static_cast<uint8_t>((w1 >> 24) & 0x7Fu);
        out.bankMsb = static_cast<uint8_t>((w1 >> 8) & 0x7Fu);
        out.bankLsb = static_cast<uint8_t>(w1 & 0x7Fu);
        out.status7 = static_cast<uint8_t>(0xC0u | ch);
        out.data1_7 = out.controller;
        return true;
      case Midi2Opcode::ChannelPressure:
        out.kind = HighResMidiEvent::Kind::ChannelPressure;
        out.value32 = w1;
        out.normalized = norm32(w1);
        out.status7 = static_cast<uint8_t>(0xD0u | ch);
        out.data1_7 = downscale32to7(w1);
        return true;
      case Midi2Opcode::PitchBend: {
        out.kind = HighResMidiEvent::Kind::PitchBend;
        out.value32 = w1;
        out.normalized = bend32ToBipolar(w1);
        const uint16_t b14 = downscale32to14(w1);
        out.status7 = static_cast<uint8_t>(0xE0u | ch);
        out.data1_7 = static_cast<uint8_t>(b14 & 0x7Fu);
        out.data2_7 = static_cast<uint8_t>((b14 >> 7) & 0x7Fu);
        return true;
      }
      case Midi2Opcode::PerNotePitchBend:
        out.kind = HighResMidiEvent::Kind::PerNotePitchBend;
        out.note = static_cast<uint8_t>(b3 & 0x7Fu);
        out.value32 = w1;
        out.normalized = bend32ToBipolar(w1);
        return true;
      case Midi2Opcode::PerNoteManagement:
        out.kind = HighResMidiEvent::Kind::PerNoteManagement;
        out.note = static_cast<uint8_t>(b3 & 0x7Fu);
        out.detach = (b4 & 0x02u) != 0;
        out.resetNote = (b4 & 0x01u) != 0;
        return true;
      default: return false;
    }
  }
  return false;
}

PlatformCapability platformCapability() noexcept {
#if defined(__APPLE__)
  return {"CoreMIDI UMP", "macOS CoreMIDI Universal MIDI Packet (macOS 11+)", true};
#elif defined(__linux__)
  return {"ALSA UMP", "Linux ALSA Sequencer UMP (kernel 6.5+)", true};
#elif defined(_WIN32)
  return {"Windows MIDI Services", "Windows MIDI Services UMP endpoint bridge", true};
#else
  return {"Software UMP", "Clean-room UMP packet engine", true};
#endif
}

}  // namespace gl::midi2
