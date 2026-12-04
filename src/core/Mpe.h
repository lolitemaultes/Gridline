// Gridline — K-99: Full MPE (MIDI Polyphonic Expression) zone configuration & decoder.
// Clean-room implementation of MPE Lower/Upper Zones, MCM (RPN 0x0006), RPN 0x0000
// pitch bend sensitivity, and per-member-channel live expression state.
// Strictly zero heap allocations — safe for direct use on the audio thread.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include "Types.h"

namespace gl {

// Active MPE zone layout.
enum class MpeZoneMode : int {
  Lower = 0,  // Master ch 1 (idx 0), members ch 2..N (idx 1..lowerMembers)
  Upper = 1,  // Master ch 16 (idx 15), members ch 15..16-M (idx 15-upperMembers..14)
  Both = 2,   // Lower + Upper non-overlapping zones simultaneously
};

struct MpeZoneConfig {
  bool enabled = false;
  MpeZoneMode mode = MpeZoneMode::Lower;
  int lowerMembers = 15;        // 0..15 (MIDI ch 2..1+lowerMembers)
  int upperMembers = 0;         // 0..15 (MIDI ch 15..16-upperMembers)
  float lowerBendRange = 48.0f; // ±12 / ±24 / ±48 semitones (default ±48)
  float upperBendRange = 48.0f;
  float masterBendRange = 2.0f;
  bool rawPassthrough = true;   // hosted plugins: the member channels' raw bend, pressure and CC 74 (off: note expressions)

  bool hasLowerZone() const { return enabled && lowerMembers > 0; }
  bool hasUpperZone() const { return enabled && upperMembers > 0; }

  bool isLowerMaster(int ch) const { return hasLowerZone() && ch == 0; }
  bool isUpperMaster(int ch) const { return hasUpperZone() && ch == 15; }
  bool isMaster(int ch) const { return isLowerMaster(ch) || isUpperMaster(ch); }

  bool isLowerMember(int ch) const { return hasLowerZone() && ch >= 1 && ch <= lowerMembers; }
  bool isUpperMember(int ch) const { return hasUpperZone() && ch >= 15 - upperMembers && ch <= 14; }
  bool isMember(int ch) const { return isLowerMember(ch) || isUpperMember(ch); }

  float memberBendRange(int ch) const {
    if (isLowerMember(ch)) return lowerBendRange;
    if (isUpperMember(ch)) return upperBendRange;
    return masterBendRange;
  }

  // Applies a zone preset mode cleanly (keeping member counts non-overlapping).
  void setMode(MpeZoneMode m, int lowerSplit = 7);
  // Clamps ranges and resolves any overlap between Lower and Upper zones.
  void normalize();

  bool operator==(const MpeZoneConfig& o) const {
    return enabled == o.enabled && mode == o.mode && lowerMembers == o.lowerMembers && upperMembers == o.upperMembers &&
           lowerBendRange == o.lowerBendRange && upperBendRange == o.upperBendRange &&
           masterBendRange == o.masterBendRange && rawPassthrough == o.rawPassthrough;
  }
  bool operator!=(const MpeZoneConfig& o) const { return !(*this == o); }
};

// Per-member-channel live expression state (POD, zero heap allocations).
struct MpeChannelState {
  uint32_t noteId = 0;         // 0 = no note active on this channel
  int8_t key = -1;             // 0..127 MIDI key, -1 = idle
  float pitchBendSemis = 0.0f; // semitones relative to note key
  float timbre = 0.5f;         // CC 74 normalized 0..1 (0.5 = neutral)
  float pressure = 0.0f;       // channel aftertouch normalized 0..1 (0 = neutral)
};

// Decoded event emitted by MpeDecoder::processMessage (POD, zero allocations).
struct MpeEvent {
  enum class Type : uint8_t {
    None = 0,
    NoteOn,
    NoteOff,
    PitchBend,        // per-note pitch bend in semitones (value)
    Timbre,           // per-note timbre CC 74 in 0..1 (value)
    Pressure,         // per-note channel pressure in 0..1 (value)
    MasterPitchBend,  // master channel global pitch bend in semitones (value)
    ZoneChanged,      // MCM RPN 0x0006 updated Lower/Upper zone configuration
  };
  Type type = Type::None;
  int8_t channel = 0;     // 0..15
  int8_t key = -1;        // 0..127 or -1
  uint32_t noteId = 0;    // unique active note id for member-channel events
  float value = 0.0f;     // velocity (NoteOn/Off), semitones (PitchBend), 0..1 (Timbre/Pressure)
};

// Clean-room, allocation-free MPE MIDI stream state machine.
class MpeDecoder {
 public:
  MpeDecoder() { reset(); }

  void setConfig(const MpeZoneConfig& cfg);
  const MpeZoneConfig& config() const { return cfg_; }

  // Resets all active voices, channel expression states, and RPN latches (keeps config).
  void reset();

  // Processes a 3-byte MIDI channel message; writes up to `maxOut` decoded events and returns count.
  // Allocation-free, lock-free, audio-thread safe.
  int processMessage(uint8_t status, uint8_t d1, uint8_t d2, MpeEvent* out, int maxOut);

  const MpeChannelState& channelState(int ch) const {
    return channels_[static_cast<size_t>((ch >= 0 && ch < 16) ? ch : 0)];
  }
  int activeNoteCount() const;

 private:
  void applyMcm(int masterCh, int memberCount);
  void applyBendSensitivity(int ch, int semis, int cents);

  MpeZoneConfig cfg_;
  std::array<MpeChannelState, 16> channels_{};
  std::array<uint8_t, 16> rpnMsb_{};
  std::array<uint8_t, 16> rpnLsb_{};
  std::array<uint8_t, 16> dataMsb_{};
  uint32_t nextNoteId_ = 1;
};

const char* mpeZoneModeId(MpeZoneMode m);
MpeZoneMode mpeZoneModeFromId(const std::string& id);

}  // namespace gl
