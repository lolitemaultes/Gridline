// Gridline — "platter" pack: catalogue entry for Platter (gl.platter): two
// decks (A keeps J-150's parameter ids, B is appended) and the mixer.
#include "../Packs.h"
#include "platter.h"

namespace gl::packs::platter {

namespace {

ParamDesc lin(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
// J-160: a DJ mixer knob: 0 dB at the centre detent (12 o'clock), cuts below, boosts above.
ParamDesc det(const std::string& n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Detent, {}};
}
ParamDesc tog(const std::string& n, double d) { return ParamDesc{n, "", 0, 1, d, ParamKind::Toggle, ParamScale::Linear, {}}; }
ParamDesc ch(const std::string& n, std::vector<std::string> c, double d) {
  const double mx = static_cast<double>(c.size() - 1);
  return ParamDesc{n, "", 0, mx, d, ParamKind::Choice, ParamScale::Linear, std::move(c)};
}

}  // namespace

void appendInfos(std::vector<PluginInfo>& v) {
  PluginInfo p{kType, "Platter", "Sampler", PluginKind::Generator, {}, true, {}};
  p.params.resize(PCount);
  for (int d = 0; d < kDecks; ++d) {
    const std::string k = d == 0 ? "A " : "B ";
    auto at = [&](int dp) -> ParamDesc& { return p.params[static_cast<size_t>(deckParam(d, dp))]; };
    at(DVolume) = lin(k + "channel fader", "%", 0, 1, 1);
    at(DTrim) = lin(k + "trim", "dB", -12, 12, 0);
    at(DEqHigh) = det(k + "EQ high", "dB", kEqKillDb, 6, 0);
    at(DEqMid) = det(k + "EQ mid", "dB", kEqKillDb, 6, 0);
    at(DEqLow) = det(k + "EQ low", "dB", kEqKillDb, 6, 0);
    at(DFilter) = lin(k + "filter", "", -1, 1, 0);
    at(DFilterRes) = lin(k + "filter resonance", "%", 0, 1, 0.25);
    // c080-tempo: a tempo fader, as on a DDJ-200: the top (-1) plays slowest, the bottom fastest
    at(DPitch) = lin(k + "tempo fader", "", -1, 1, 0);
    at(DPitchRange) = ch(k + "old tempo range", {"4%", "8%", "16%", "50%"}, Range8);  // (projects saved before the ranges below)
    at(DTempoRange) = ch(k + "tempo range", {"Old range", "6%", "10%", "16%", "Wide"}, Tr10);
    at(DSync) = tog(k + "tempo sync", 0);  // (c080: off, as a plain turntable; turn it on per deck)
    at(DKeyLock) = tog(k + "key lock", 0);  // (c080: off, as a plain turntable; turn it on per deck)
    at(DQuantize) = tog(k + "quantize", 1);
    at(DSlip) = tog(k + "slip", 0);
    at(DVinyl) = tog(k + "vinyl mode", 1);
    at(DStartTime) = lin(k + "start time", "s", 0, 3, 0.08);
    at(DStopTime) = lin(k + "stop time", "s", 0, 3, 0.2);
    at(DFeel) = lin(k + "hand feel", "%", 0, 1, 0.5);
    at(DXfSide) = ch(k + "crossfader side", {"Thru", "A", "B"}, d == 0 ? XfA : XfB);
    at(DLoopSize) = ch(k + "loop size", {"1/8", "1/4", "1/2", "1", "2", "4", "8", "16", "32"}, 5);
    at(DJog) = lin(k + "jog sensitivity", "times", 0.25, 2, kJogSensDefault);
    // J-159: what a recorded pass plays besides the controls (the hand's travel, nudges; the
    // seek lane of passes recorded before J-163)
    at(DPos) = lin(k + "seek", "", 0, 1, 0);
    at(DMouse) = lin(k + "mouse travel", "turns", -kTravelTurns, kTravelTurns, 0);
    at(DWheel) = lin(k + "wheel", "turns", -kTravelTurns, kTravelTurns, 0);
    at(DNudge) = lin(k + "nudge", "ticks", -kNudgeSpan, kNudgeSpan, 0);
    // J-163: a recorded pass's deck state (the deck follows these lanes while they play)
    at(DTrack) = lin(k + "position", "%", 0, 1, 0);
    at(DPlay) = tog(k + "play", 0);
    at(DTouch) = tog(k + "wheel touch", 0);
    at(DHand) = tog(k + "mouse hand", 0);
    at(DLoop) = tog(k + "loop", 0);
    at(DLoopIn) = lin(k + "loop in", "%", 0, 1, 0);
    at(DLoopOut) = lin(k + "loop out", "%", 0, 1, 0);
    at(DReverse) = tog(k + "reverse", 0);
    at(DBend) = ch(k + "pitch bend", {"Down", "Off", "Up"}, BendOff);
  }
  p.params[PXfader] = lin("Crossfader", "", 0, 1, 0.5);
  p.params[PXfCurve] = lin("Crossfader curve", "%", 0, 1, 0.5);
  p.params[PFaderCurve] = ch("Fader curve", {"Smooth", "Linear", "Sharp"}, FcSmooth);
  p.params[PNoteMode] = ch("Note mode", {"Gate", "Trigger"}, NoteGate);
  p.params[PSyncTo] = ch("Sync to", {"Project", "Other deck"}, SyncProject);
  p.params[PMaster] = det("Master level", "dB", kMasterOffDb, 6, 0);
  p.params[PXfCut] = tog("Crossfader cut", 0);
  p.params[PXfReverse] = tog("Crossfader reverse", 0);
  // c080-tempo: a project saved before the tempo ranges keeps its old range (4 / 8 / 16 / 50 %)
  p.legacyDefaults = {{PTempoRangeA, static_cast<float>(TrOld)}, {PTempoRangeB, static_cast<float>(TrOld)}};
  p.editorWidth = 1240;
  p.editorMinWidth = 940;  // reflows in a narrower window
  p.noteFxPanel = false;  // a DJ setup: notes trigger cues and takes, no note processors
  p.keyNames.resize(128);
  for (int k = 0; k < 128; ++k) p.keyNames[static_cast<size_t>(k)] = keyName(k);

  // Factory set-ups (original).
  const int bXf = deckParam(1, DXfSide);
  // (c080: the decks start as plain turntables, key lock and sync off; Club Mix turns both on)
  p.presets.push_back({"Club Mix", {{PSync, 1.f}, {PKeyLock, 1.f}, {deckParam(1, DSync), 1.f}, {deckParam(1, DKeyLock), 1.f}}});
  p.presets.push_back({"Scratch Setup", {{PXfCurve, 1.0f}, {PXfCut, 1.f}, {PFaderCurve, FcSharp}, {PStartTime, 0.02f}, {PStopTime, 0.08f},
                                         {PFeel, 0.75f}, {PKeyLock, 0.f}, {deckParam(1, DStartTime), 0.02f}, {deckParam(1, DStopTime), 0.08f},
                                         {deckParam(1, DFeel), 0.75f}, {deckParam(1, DKeyLock), 0.f}}});
  p.presets.push_back({"Vinyl Feel", {{PStartTime, 0.7f}, {PStopTime, 1.2f}, {PKeyLock, 0.f}, {PFeel, 0.4f}, {deckParam(1, DStartTime), 0.7f},
                                      {deckParam(1, DStopTime), 1.2f}, {deckParam(1, DKeyLock), 0.f}, {deckParam(1, DFeel), 0.4f}}});
  p.presets.push_back({"Free Tempo", {{PSync, 0.f}, {PKeyLock, 0.f}, {PTempoRangeA, Tr16}, {deckParam(1, DSync), 0.f},
                                      {deckParam(1, DKeyLock), 0.f}, {PTempoRangeB, Tr16}}});
  p.presets.push_back({"Deck to Deck", {{PSyncTo, SyncDeck}, {PSync, 0.f}, {deckParam(1, DSync), 1.f}}});
  p.presets.push_back({"Trigger Pads", {{PNoteMode, NoteTrigger}, {PXfSide, XfThru}, {bXf, XfThru}}});
  // K-481 batch 10 (2026-12-15): four more set-ups, each with its own tone on both decks.
  auto both = [](std::vector<std::pair<int, float>> d) {
    std::vector<std::pair<int, float>> v;
    for (int k = 0; k < kDecks; ++k)
      for (const auto& [dp, x] : d) v.push_back({deckParam(k, dp), x});
    return v;
  };
  p.presets.push_back({"Warm Booth", both({{DEqHigh, -7.f}, {DEqLow, 3.f}, {DStartTime, 0.3f}, {DStopTime, 0.5f}})});
  p.presets.push_back({"Low Pass Decks", both({{DFilter, -0.45f}, {DFilterRes, 0.4f}})});
  p.presets.push_back({"High Pass Decks", both({{DFilter, 0.4f}, {DFilterRes, 0.3f}})});
  p.presets.push_back({"Mid Scoop", both({{DEqMid, -9.f}, {DEqHigh, 2.f}, {DTempoRange, static_cast<float>(TrWide)}})});
  // K-481 (2026-12-16): six more (target 16).
  p.presets.push_back({"Bass Boost Decks", both({{DEqLow, 5.f}, {DEqHigh, -1.f}})});
  p.presets.push_back({"Bright Decks", both({{DEqHigh, 4.f}, {DEqLow, -2.f}})});
  p.presets.push_back({"Resonant Low Pass", both({{DFilter, -0.3f}, {DFilterRes, 0.8f}})});
  p.presets.push_back({"Slow Brake", both({{DStartTime, 1.2f}, {DStopTime, 2.5f}, {DEqHigh, -2.f}})});
  p.presets.push_back({"Thin Telephone", both({{DFilter, 0.4f}, {DEqLow, -8.f}})});
  p.presets.push_back({"Quick Hands", both({{DFeel, 0.9f}, {DStartTime, 0.05f}, {DStopTime, 0.15f}, {DEqLow, -2.f}})});
  v.push_back(std::move(p));
}

}  // namespace gl::packs::platter
