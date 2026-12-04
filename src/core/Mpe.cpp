// Gridline — K-99: Full MPE (MIDI Polyphonic Expression) zone configuration & decoder.
#include "Mpe.h"
#include <algorithm>

namespace gl {

void MpeZoneConfig::setMode(MpeZoneMode m, int lowerSplit) {
  mode = m;
  if (m == MpeZoneMode::Lower) {
    lowerMembers = 15;
    upperMembers = 0;
  } else if (m == MpeZoneMode::Upper) {
    lowerMembers = 0;
    upperMembers = 15;
  } else {
    lowerMembers = std::clamp(lowerSplit, 1, 13);
    upperMembers = 14 - lowerMembers;
  }
  normalize();
}

void MpeZoneConfig::normalize() {
  lowerMembers = std::clamp(lowerMembers, 0, 15);
  upperMembers = std::clamp(upperMembers, 0, 15);
  if (lowerMembers == 15) upperMembers = 0;
  else if (upperMembers == 15) lowerMembers = 0;
  else if (lowerMembers > 0 && upperMembers > 0 && lowerMembers + upperMembers > 14) {
    upperMembers = std::max(0, 14 - lowerMembers);
  }
  lowerBendRange = std::clamp(lowerBendRange, 1.0f, 96.0f);
  upperBendRange = std::clamp(upperBendRange, 1.0f, 96.0f);
  masterBendRange = std::clamp(masterBendRange, 1.0f, 96.0f);
  if (lowerMembers > 0 && upperMembers > 0) mode = MpeZoneMode::Both;
  else if (upperMembers > 0) mode = MpeZoneMode::Upper;
  else mode = MpeZoneMode::Lower;
}

void MpeDecoder::setConfig(const MpeZoneConfig& cfg) {
  cfg_ = cfg;
  cfg_.normalize();
}

void MpeDecoder::reset() {
  for (auto& c : channels_) {
    c = MpeChannelState{};
  }
  rpnMsb_.fill(0x7F);
  rpnLsb_.fill(0x7F);
  dataMsb_.fill(0);
}

int MpeDecoder::activeNoteCount() const {
  int count = 0;
  for (const auto& c : channels_) {
    if (c.noteId != 0 && c.key >= 0) ++count;
  }
  return count;
}

void MpeDecoder::applyMcm(int masterCh, int memberCount) {
  memberCount = std::clamp(memberCount, 0, 15);
  if (masterCh == 0) {
    cfg_.lowerMembers = memberCount;
    if (memberCount == 15) {
      cfg_.upperMembers = 0;
    } else if (memberCount > 0 && cfg_.upperMembers > 0 && cfg_.lowerMembers + cfg_.upperMembers > 14) {
      cfg_.upperMembers = std::max(0, 14 - cfg_.lowerMembers);
    }
  } else if (masterCh == 15) {
    cfg_.upperMembers = memberCount;
    if (memberCount == 15) {
      cfg_.lowerMembers = 0;
    } else if (memberCount > 0 && cfg_.lowerMembers > 0 && cfg_.lowerMembers + cfg_.upperMembers > 14) {
      cfg_.lowerMembers = std::max(0, 14 - cfg_.upperMembers);
    }
  }
  cfg_.enabled = (cfg_.lowerMembers > 0 || cfg_.upperMembers > 0);
  if (cfg_.lowerMembers > 0 && cfg_.upperMembers > 0) cfg_.mode = MpeZoneMode::Both;
  else if (cfg_.upperMembers > 0) cfg_.mode = MpeZoneMode::Upper;
  else cfg_.mode = MpeZoneMode::Lower;

  // Release any lingering notes on channels no longer belonging to a member zone.
  for (int ch = 0; ch < 16; ++ch) {
    if (!cfg_.isMember(ch)) {
      channels_[static_cast<size_t>(ch)].noteId = 0;
      channels_[static_cast<size_t>(ch)].key = -1;
    }
  }
}

void MpeDecoder::applyBendSensitivity(int ch, int semis, int cents) {
  const float range = std::clamp(static_cast<float>(semis) + static_cast<float>(cents) / 100.0f, 1.0f, 96.0f);
  if (cfg_.isLowerMaster(ch) || cfg_.isUpperMaster(ch)) {
    cfg_.masterBendRange = range;
  } else if (cfg_.isLowerMember(ch)) {
    cfg_.lowerBendRange = range;
  } else if (cfg_.isUpperMember(ch)) {
    cfg_.upperBendRange = range;
  }
}

int MpeDecoder::processMessage(uint8_t status, uint8_t d1, uint8_t d2, MpeEvent* out, int maxOut) {
  const int kind = status & 0xF0;
  const int ch = status & 0x0F;
  if (ch < 0 || ch >= 16) return 0;

  int count = 0;
  auto emit = [&](MpeEvent::Type type, int8_t key, uint32_t noteId, float val) {
    if (!out || count >= maxOut) return;
    MpeEvent& e = out[count++];
    e.type = type;
    e.channel = static_cast<int8_t>(ch);
    e.key = key;
    e.noteId = noteId;
    e.value = val;
  };

  // Handle RPN (CC 101/100/6/38) on any channel — MCM (RPN 0x0006) works even before enabled=true!
  if (kind == 0xB0) {
    const uint8_t cc = d1 & 0x7F;
    const uint8_t val = d2 & 0x7F;
    const size_t ci = static_cast<size_t>(ch);
    if (cc == 101) {
      rpnMsb_[ci] = val;
      return 0;
    }
    if (cc == 100) {
      rpnLsb_[ci] = val;
      return 0;
    }
    if (cc == 6) {
      dataMsb_[ci] = val;
      if (rpnMsb_[ci] == 0 && rpnLsb_[ci] == 6 && (ch == 0 || ch == 15)) {
        applyMcm(ch, static_cast<int>(val));
        emit(MpeEvent::Type::ZoneChanged, -1, 0, static_cast<float>(val));
        return count;
      }
      if (rpnMsb_[ci] == 0 && rpnLsb_[ci] == 0) {
        applyBendSensitivity(ch, static_cast<int>(val), 0);
        return 0;
      }
      return 0;
    }
    if (cc == 38) {
      if (rpnMsb_[ci] == 0 && rpnLsb_[ci] == 0) {
        applyBendSensitivity(ch, static_cast<int>(dataMsb_[ci]), static_cast<int>(val));
      }
      return 0;
    }
  }

  if (!cfg_.enabled) return 0;

  MpeChannelState& cs = channels_[static_cast<size_t>(ch)];
  const bool master = cfg_.isMaster(ch);
  const bool member = cfg_.isMember(ch);

  if (master) {
    if (kind == 0xE0) {
      const int raw = (d1 & 0x7F) | ((d2 & 0x7F) << 7);
      const float semis = static_cast<float>(raw - 8192) / 8192.0f * cfg_.masterBendRange;
      cs.pitchBendSemis = semis;
      emit(MpeEvent::Type::MasterPitchBend, -1, 0, semis);
    }
    return count;
  }

  if (!member) return 0;

  switch (kind) {
    case 0x90: {
      const int8_t key = static_cast<int8_t>(d1 & 0x7F);
      const uint8_t vel = d2 & 0x7F;
      if (vel > 0) {
        // If a previous note was still lingering on this member channel, close it cleanly first.
        if (cs.noteId != 0 && cs.key >= 0) {
          emit(MpeEvent::Type::NoteOff, cs.key, cs.noteId, 0.0f);
        }
        const uint32_t id = nextNoteId_++;
        if (nextNoteId_ == 0) nextNoteId_ = 1;
        cs.noteId = id;
        cs.key = key;
        emit(MpeEvent::Type::NoteOn, key, id, static_cast<float>(vel) / 127.0f);
        if (cs.pitchBendSemis != 0.0f) emit(MpeEvent::Type::PitchBend, key, id, cs.pitchBendSemis);
        if (cs.pressure != 0.0f) emit(MpeEvent::Type::Pressure, key, id, cs.pressure);
        if (cs.timbre != 0.5f) emit(MpeEvent::Type::Timbre, key, id, cs.timbre);
        return count;
      }
      [[fallthrough]];
    }
    case 0x80: {
      const int8_t key = static_cast<int8_t>(d1 & 0x7F);
      const uint8_t relVel = kind == 0x80 ? (d2 & 0x7F) : 0;
      if (cs.noteId != 0 && (cs.key == key || cs.key < 0)) {
        const uint32_t id = cs.noteId;
        const int8_t oldKey = cs.key >= 0 ? cs.key : key;
        cs.noteId = 0;
        cs.key = -1;
        cs.pitchBendSemis = 0.0f;
        cs.pressure = 0.0f;
        cs.timbre = 0.5f;
        emit(MpeEvent::Type::NoteOff, oldKey, id, static_cast<float>(relVel) / 127.0f);
      }
      return count;
    }
    case 0xE0: {
      const int raw = (d1 & 0x7F) | ((d2 & 0x7F) << 7);
      const float semis = static_cast<float>(raw - 8192) / 8192.0f * cfg_.memberBendRange(ch);
      cs.pitchBendSemis = semis;
      if (cs.noteId != 0 && cs.key >= 0) {
        emit(MpeEvent::Type::PitchBend, cs.key, cs.noteId, semis);
      }
      return count;
    }
    case 0xD0: {
      const float p = static_cast<float>(d1 & 0x7F) / 127.0f;
      cs.pressure = p;
      if (cs.noteId != 0 && cs.key >= 0) {
        emit(MpeEvent::Type::Pressure, cs.key, cs.noteId, p);
      }
      return count;
    }
    case 0xB0: {
      if ((d1 & 0x7F) == 74) {
        const float t = static_cast<float>(d2 & 0x7F) / 127.0f;
        cs.timbre = t;
        if (cs.noteId != 0 && cs.key >= 0) {
          emit(MpeEvent::Type::Timbre, cs.key, cs.noteId, t);
        }
      }
      return count;
    }
    default: return 0;
  }
}

const char* mpeZoneModeId(MpeZoneMode m) {
  switch (m) {
    case MpeZoneMode::Lower: return "lower";
    case MpeZoneMode::Upper: return "upper";
    case MpeZoneMode::Both: return "both";
  }
  return "lower";
}

MpeZoneMode mpeZoneModeFromId(const std::string& id) {
  if (id == "upper") return MpeZoneMode::Upper;
  if (id == "both") return MpeZoneMode::Both;
  return MpeZoneMode::Lower;
}

}  // namespace gl
