// Gridline — "modulation" pack: controllers, note processors, patch host,
// sidechain and send utilities. Parameter indices shared by the catalogue
// (modulation_info.cpp), the runtimes (*_dsp.cpp) and the editors (modulation_ui.cpp).
#pragma once
#include <string>
#include <vector>

namespace gl::packs::modulation {

// ------------------------------------------------------------- controllers
// "gl.peakctl" — Peak Follower (mixer effect). Outputs (J-42: the reference's
// order): Peak + LFO (clamped sum), Peak, LFO.
// J-42 reference model (PkModel = 1): the stored integers PkR* drive a block
// peak (instant attack) with a linear per-tick decay, a tempo-locked 32-bit
// phase LFO, the exponential amount / tension laws and a 1/8-per-tick ramp.
enum PeakCtl {
  PkBase, PkAmount, PkTension, PkAttack, PkDecay,
  LfBase, LfAmount, LfTension, LfShape, LfSync, LfRate, LfSyncRate, LfPhase,
  PkRamp, PkMute,
  PkModel,                                    // 0 legacy follower, 1 reference (older states: legacy)
  PkRBase, PkRAmount, PkRTension, PkRDecay,   // 0..65536, −256..256, −128..128, 5..128
  LfRBase, LfRAmount, LfRTension, LfRSpeed,   // 0..65536, −256..256, −128..128, 200..65536
  LfRPhase,                                   // 0..65535
  PkCount
};
// "gl.xyctl" — X-Y Pad (mixer effect). Outputs: X, Y.
enum XyCtl { XyX, XyY, XyXMin, XyXMax, XyXTension, XyYMin, XyYMax, XyYTension, XySmooth, XyInvertY, XyCount };
// "gl.xyzctl" — X-Y-Z Pad (mixer effect). Outputs: X, Y, Z.
enum XyzCtl { XzX, XzY, XzZ, XzXMin, XzXMax, XzYMin, XzYMax, XzZMin, XzZMax, XzSmooth, XzCount };
// "gl.formulactl" — Formula Controller (mixer effect). data = formula. Output: Out.
enum FormulaCtl { FmA, FmB, FmC, FmSmooth, FmCount };
// "gl.envctl" — Envelope Controller (instrument). Four note-triggered
// articulators (envelope + LFO), one output each.
inline constexpr int kEnvArts = 4;
inline constexpr int kEnvPoints = 6;
enum EnvArtField {
  EaBase, EaEnvAmt, EaLfoAmt, EaMode, EaNumPoints, EaSustain, EaLoop,
  EaLfoShape, EaLfoSync, EaLfoRate, EaLfoSyncRate, EaLfoDelay,
  EaKeyLow, EaKeyHigh, EaVelAmt, EaRetrig,
  EaPoints,  // then kEnvPoints x (time, level)
  EaFields = EaPoints + kEnvPoints * 2
};
inline constexpr int envParam(int art, int field) { return art * EaFields + field; }
inline constexpr int envPointTime(int art, int pt) { return art * EaFields + EaPoints + pt * 2; }
inline constexpr int envPointLevel(int art, int pt) { return art * EaFields + EaPoints + pt * 2 + 1; }
inline constexpr int EcContinuous = kEnvArts * EaFields;
// J-41: engine model. 0 = the four-envelope simple model (the parameters
// above), 1 = the articulator model: eight articulators, each an envelope +
// LFO + five mapping curves (keyboard, velocity, mod X, mod Y, random) run at
// the tick rate, whose point lists live in PluginState::data (envctlText);
// the knobs below are its automatable parameters (FL Envelope Controller
// parameter k = EcArt + k). Pre-model states keep model 0.
inline constexpr int EcModel = EcContinuous + 1;
inline constexpr int kArts = 8;
enum ArtField {
  AfBase,        // 0..1
  AfEnvAmt,      // -1..1
  AfLfoAmt,      // -1..1
  AfAttack,      // attack time scale 0..2 (×)
  AfDecay,       // decay time scale 0..2
  AfSustain,     // sustain level offset -1..1
  AfRelease,     // release time scale 0..2
  AfLfoSpeed,    // 0..1 (stored speed / 65536)
  AfLfoTension,  // -1..1
  AfLfoSkew,     // -0.5..0.5
  AfLfoPw,       // 0..1
  AfFields
};
inline constexpr int EcArt = EcModel + 1;
inline constexpr int artParam(int art, int field) { return EcArt + art * AfFields + field; }
inline constexpr int EcModX = EcArt + kArts * AfFields;
inline constexpr int EcModY = EcModX + 1;
inline constexpr int EcCount = EcModY + 1;
// "gl.keyctl" — Keyboard Controller (instrument). data = 128 key values.
// Outputs: Value, Velocity, Gate, Note.
enum KeyCtl { KcAttack, KcRelease, KcNoteOff, KcNoteOffValue, KcCount };
// "gl.cvctl" — Voltage Out (instrument): DC control voltages on the audio
// outputs from the notes it plays. Outputs: Pitch, Gate, Velocity.
// K-170 (appended; their defaults give the output of older states exactly): output mode (through
// the mixer / straight to a device output pair), the interface's full-scale voltage, fine trims per
// side, a linkable value source per side, and whether this computer's calibration applies.
enum CvCtl {
  CvEnable, CvLeftSrc, CvRightSrc, CvLeftOfs, CvRightOfs, CvLeftScale, CvRightScale, CvLeftBipolar, CvRightBipolar,
  CvPitchScale, CvRange, CvClockPpq, CvPulse, CvGlide,
  CvOutMode, CvOutPair, CvFullScale, CvLeftTrim, CvRightTrim, CvLeftFine, CvRightFine, CvLeftValue, CvRightValue, CvUseCal,
  CvCount
};
inline constexpr int CvCountV1 = CvOutMode;  // states saved before K-170
// Value: the side's Value parameter (link a controller to it) across the voltage range. Run: high
// while the transport plays. Reset: a pulse when playback starts or jumps.
enum CvSource { CvsOff, CvsPitch, CvsGate, CvsVelocity, CvsClock, CvsTrigger, CvsValue, CvsRun, CvsReset };
enum CvOutMode { CvmMixer, CvmDirect };
// "gl.surface" — Control Surface (mixer effect): 16 user controls; data =
// one "type label" line per control. Outputs: the 16 control values.
inline constexpr int kSurfaceControls = 16;
inline constexpr int SfSmooth = kSurfaceControls;
inline constexpr int SfCount = kSurfaceControls + 1;
// J-41: up to 64 controls (FL surfaces in patches); controls 17..64 follow
// the smoothing parameter. Smoothing at its minimum = immediate (FL).
inline constexpr int kSurfaceMax = 64;
inline constexpr int surfaceParam(int k) { return k < kSurfaceControls ? k : SfCount + (k - kSurfaceControls); }
inline constexpr int SfCountV2 = SfCount + (kSurfaceMax - kSurfaceControls);
// Surface data: one "kind label" line per control; a trailing "#fl <hex>"
// line keeps an imported FL surface (layout, looks) for export.
inline int surfaceControlCount(const std::string& data) {
  int n = 0;
  for (size_t p = 0; p < data.size();) {
    const size_t e = data.find('\n', p);
    if (data[p] != '#') ++n;
    if (e == std::string::npos) break;
    p = e + 1;
  }
  return n;
}
enum SurfaceKind { SkKnob, SkSlider, SkButton, SkToggle, SkPadX, SkPadY };

// --------------------------------------------------------- note processors
// "gl.arp" — Arpeggiator.
// K-477 H4: ArNotesFrom (appended; the default plays the held keys, as before).
enum Arp { ArDirection, ArRange, ArRate, ArGate, ArRepeat, ArSwing, ArVelMode, ArVelocity, ArLatch, ArTranspose, ArNotesFrom, ArCount };
enum ArpDirection { AdUp, AdDown, AdUpDown, AdDownUp, AdRandom, AdOrder, AdChord };
// K-477 H4: where the arp's notes come from. Lane choices play the song's chord tones (song mode, where the
// lane has a chord; the held keys otherwise) over the held keys' octaves, or exactly the held range.
enum ArpNotesFrom { AnHeld, AnLane, AnLaneRange };
// "gl.chord" — Chord Generator.
enum Chord { ChType, ChInversion, ChSpread, ChStrum, ChStrumDir, ChVelSpread, ChTranspose, ChBass, ChCount };
// K-477 H4: the ChType after the shapes: the chord lane's chord, voiced from the held key (bass at or below it).
inline constexpr int kChLaneChord = 18;
// "gl.notesq" — Note Sequencer (16-step grid over held notes).
inline constexpr int kSeqSteps = 16;
enum SeqStepField { SqOn, SqNote, SqOctave, SqVelocity, SqGate, SqTie, SqFields };
inline constexpr int seqParam(int step, int field) { return step * SqFields + field; }
inline constexpr int SqLength = kSeqSteps * SqFields;
inline constexpr int SqRate = SqLength + 1, SqSwing = SqLength + 2, SqTranspose = SqLength + 3, SqThru = SqLength + 4;
// J-138: how step velocity meets the played velocity. Appended; states saved before it load as SvStep.
inline constexpr int SqVelMode = SqLength + 5;
enum SeqVelMode { SvScale, SvStep };  // step x played velocity, or the step velocity alone
inline constexpr int SqCount = SqLength + 6;
// "gl.keymap" — Key Mapper (per pitch class offset, scale snap, transpose).
inline constexpr int KmMap = 0;  // 12 offsets (-13 = muted .. +12)
// K-477 H4: KmSource (appended; Own key by default, as before).
enum KeyMap { KmRoot = 12, KmScale, KmSnap, KmTranspose, KmOctave, KmMulti, KmSource, KmCount };
// K-477 H4: the key Key Remap snaps to: its own Root and Scale, the song's key, or the lane's chord tones
// (song mode; its own key where the song has none). Snap Off snaps to the nearest with a song source.
enum KeyMapSource { KsOwn, KsSongKey, KsChordTones };
// "gl.split" — Key Splitter: four zones, each routed to this or another channel.
inline constexpr int kSplitZones = 4;
enum SplitField { SpOn, SpLow, SpHigh, SpTranspose, SpVelLow, SpVelHigh, SpFields };
inline constexpr int splitParam(int zone, int field) { return zone * SpFields + field; }
inline constexpr int SpMode = kSplitZones * SpFields;  // first match / all matches
inline constexpr int SpCount = SpMode + 1;
// "gl.velscale" — Level Scaler (velocity / pitch curve + humanize).
// J-45 reference model (VsModel = 1): six targets scaled at once (velocity,
// release, fine pitch, pan, mod X, mod Y), each with centre, multiply,
// offset, tension, humanize and humanize mode (vsRef(target, field)).
enum VelScale { VsTarget, VsCenter, VsMultiply, VsOffset, VsTension, VsHumanize, VsHumanMode, VsMin, VsMax,
                VsModel, VsEdit, VsRef0, VsCount = VsRef0 + 36 };
enum VelScaleField { VfCenter, VfMultiply, VfOffset, VfTension, VfHumanize, VfMode, VfCount };
inline constexpr int kVsTargets = 6;
inline constexpr int vsRef(int target, int field) { return VsRef0 + target * VfCount + field; }
// Reference curve: the value's distance from the centre, scaled to its side
// (M = max(c, 1 - c)), bent by the tension and multiplied, plus the offset;
// x, c, the result 0..1.
double vsRefCurve(double x, double c, double m, double o, double tension);
// "gl.colormap" — Colour Router: colour group → output (this or another channel).
inline constexpr int kColorGroups = 16;
inline constexpr int CmMap = 0;  // 16 x target (0 = this channel, 1..8 = target slot, 9 = mute)
enum ColorMap { CmSource = kColorGroups, CmCount };
enum ColorSource { CsNoteColour, CsVelocity, CsPitchClass, CsOctave };
// "gl.notescript" — Note Script: per-note formulas (data = 3 lines: pitch,
// velocity, gate). Knobs a, b, c are formula variables.
// Knobs d..h (Note Script 2) are appended after Enabled; saves with four values get them at 0.5.
enum NoteScript { NsA, NsB, NsC, NsEnable, NsD, NsE, NsF, NsG, NsH, NsCount };

// --------------------------------------------------------------- utilities
// "gl.patcher" / "gl.patcherfx" — Patch Host. data = JSON graph; 8 macros.
inline constexpr int kMacros = 8;
inline constexpr int PhMix = kMacros, PhGain = kMacros + 1, PhCount = kMacros + 2;
// J-41: host Param slots of version-2 graphs (FL Patcher patches): slot k
// drives the patch parameter graph "slots"[k] (patchv2.h).
inline constexpr int kPatchMaps = 128;
inline constexpr int PhMap0 = PhCount;
inline constexpr int PhCountV2 = PhMap0 + kPatchMaps;
// K-7: the effect version's track outputs: mixer track of Outputs port k + 1 (-1 = none).
inline constexpr int PhSend0 = PhCountV2;
inline constexpr int PhCountV3 = PhSend0 + 4;
inline constexpr int kPatchNodes = 8;
// "gl.send" — Mixer Send (send from this point of the chain to a track).
// SnRoute (J-45): 0 = SnTarget is a mixer index, 1 = an FL route index of the
// hosting track (PluginInfo::routeModeParam), with FL's send pan matrix.
enum MixSend { SnTarget, SnLevel, SnPan, SnDry, SnRoute, SnCount };
// "gl.bussend" / "gl.busreturn" — named audio buses.
enum BusSend { BsBus, BsLevel, BsDry, BsCount };
enum BusReturn { BrBus, BrLevel, BrDry, BrCount };
// "gl.scduck" — Sidechain Ducker (compressor keyed by the track's sidechain input).
enum ScDuck { SdThreshold, SdRatio, SdAttack, SdRelease, SdDepth, SdSource, SdListen, SdCount };

// Tempo-synced rates (note values), shared by LFOs, the arpeggiator and the sequencer.
inline constexpr int kRateCount = 12;
inline constexpr const char* kRateNames[kRateCount] = {"1/1", "1/2", "1/4", "1/8", "1/16", "1/32",
                                                        "1/4 T", "1/8 T", "1/16 T", "1/4 D", "1/8 D", "1/16 D"};
inline constexpr double kRateBeats[kRateCount] = {4, 2, 1, 0.5, 0.25, 0.125, 2.0 / 3, 1.0 / 3, 1.0 / 6, 1.5, 0.75, 0.375};
inline double rateBeats(double v) {
  int i = static_cast<int>(v + 0.5);
  return kRateBeats[i < 0 ? 0 : (i >= kRateCount ? kRateCount - 1 : i)];
}

// Chord shapes (semitones from the root), shared by the chord generator and its editor.
struct ChordShape {
  const char* name;
  int notes[6];
  int count;
};
const std::vector<ChordShape>& chordShapes();
// Scale masks (bit i = pitch class i in the scale), shared by key mapper / editors.
struct ScaleDef {
  const char* name;
  unsigned mask;
};
const std::vector<ScaleDef>& scales();

// Default formula of the formula controller.
inline constexpr const char* kDefaultFormula = "a";

}  // namespace gl::packs::modulation
