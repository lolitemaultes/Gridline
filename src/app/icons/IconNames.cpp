// Gridline — Q-13: which SVG (assets/icons/ui/<stem>.svg) draws each ui::Icon.
// Lucide (ISC) and Tabler (MIT) geometry, two Gridline originals on the same
// grid (slip, detune); sources and customisations in assets/icons/ui/NOTICE.md.
#include "../Widgets.h"

namespace gl::ui {

const char* iconSvgName(Icon icon) {
  switch (icon) {
    case Icon::Shield: return "shield";    // K-472 V4
    case Icon::Warning: return "warning";  // K-472 V4
    case Icon::NoteWhole: return "note-whole";  // K-560
    case Icon::NoteHalf: return "note-half";  // K-560
    case Icon::NoteQuarter: return "note-quarter";  // K-560
    case Icon::NoteEighth: return "note-eighth";  // K-560
    case Icon::NoteSixteenth: return "note-sixteenth";  // K-560
    case Icon::NoteDotted: return "note-dotted";  // K-560
    case Icon::NoteTriplet: return "note-triplet";  // K-560
    case Icon::NoteSharp: return "note-sharp";  // K-560
    case Icon::NoteFlat: return "note-flat";  // K-560
    case Icon::NoteNatural: return "note-natural";  // K-560
    case Icon::Play: return "play-filled";
    case Icon::Pause: return "pause-filled";
    case Icon::Stop: return "stop-filled";
    case Icon::Record: return "record-filled";
    case Icon::Plus: return "plus";
    case Icon::Minus: return "minus";
    case Icon::Close: return "x";
    case Icon::CloseThin: return "x-thin";
    case Icon::Pattern: return "layout-grid";
    case Icon::Song: return "list-music";
    case Icon::Draw: return "pencil";
    case Icon::Paint: return "paintbrush-vertical";
    case Icon::Erase: return "eraser";
    case Icon::Select: return "square-dashed-mouse-pointer";
    case Icon::Slice: return "scissors";
    case Icon::Mute: return "volume-x";
    case Icon::Metronome: return "metronome";
    case Icon::Loop: return "repeat";
    case Icon::Undo: return "undo-2";
    case Icon::Redo: return "redo-2";
    case Icon::Save: return "save";
    case Icon::Open: return "folder-open";
    case Icon::NewFile: return "file-plus";
    case Icon::FolderPlus: return "folder-plus";
    case Icon::Keyboard: return "keyboard";
    case Icon::Browser: return "folder-tree";
    case Icon::Rack: return "grid-3x3";
    case Icon::Piano: return "piano";
    case Icon::Playlist: return "chart-gantt";
    case Icon::Mixer: return "sliders-vertical";
    case Icon::Settings: return "settings";
    case Icon::Folder: return "folder";
    case Icon::File: return "file";
    case Icon::Audio: return "audio-waveform";
    case Icon::Plug: return "plug";
    case Icon::Up: return "caret-up";
    case Icon::Down: return "caret-down";
    case Icon::Left: return "caret-left";
    case Icon::Right: return "caret-right";
    case Icon::Magnet: return "magnet";
    case Icon::Menu: return "menu";
    case Icon::Zoom: return "zoom-in";
    case Icon::Help: return "circle-help";
    case Icon::Wave: return "audio-waveform";
    case Icon::Clone: return "copy";
    case Icon::Trash: return "trash-2";
    case Icon::More: return "ellipsis";
    case Icon::Search: return "search";
    case Icon::Chevron: return "chevron-right";
    case Icon::ChevronDown: return "chevron-down";
    case Icon::Slip: return "slip";
    case Icon::Detune: return "detune";
    case Icon::Stamp: return "stamp";
    case Icon::Lock: return "lock";
    case Icon::Eye: return "eye";
    case Icon::EyeOff: return "eye-off";
    case Icon::ToolDraw: return "pencil";
    case Icon::ToolPaint: return "paintbrush-vertical";
    case Icon::ToolDelete: return "eraser";
    case Icon::ToolMute: return "volume-x";
    case Icon::ToolSlip: return "slip";
    case Icon::ToolSlice: return "scissors";
    case Icon::ToolSelect: return "square-dashed-mouse-pointer";
    case Icon::ToolZoom: return "zoom-in";
    case Icon::ToolPlay: return "step-forward";
    case Icon::ToolDetune: return "detune";
    case Icon::ToolBend: return "pitch-bend";  // K-25
    case Icon::ToolSnap: return "magnet";
    case Icon::StretchMode: return "move-horizontal";
    case Icon::FadeHandles: return "fade-handles";
    case Icon::ZeroCross: return "zero-crossing";
    case Icon::StepEdit: return "stairs";
    case Icon::LinkSlots: return "link-slots";
    case Icon::CurveSmooth: return "curve-smooth";
    case Icon::CurveStraight: return "curve-straight";
    case Icon::ChevronLeft: return "chevron-left";
    case Icon::ChevronUp: return "chevron-up";
    case Icon::Check: return "check";
    case Icon::Slash: return "slash";
    case Icon::Ring: return "ring";
    case Icon::Power: return "power";
    case Icon::Question: return "question";
    case Icon::Info: return "info";
    case Icon::PlusMinus: return "plus-minus";
    case Icon::ListBullets: return "list-bullets";
    case Icon::ListRows: return "list-rows";
    case Icon::GripDots: return "grip-dots";
    case Icon::Star: return "star";
    case Icon::StarFilled: return "star-filled";
    case Icon::WindowPopout: return "window-popout";
    case Icon::WindowDockin: return "window-dockin";
    case Icon::Speaker: return "speaker";
    case Icon::SpeakerWaves: return "speaker-waves";
    case Icon::InputJack: return "input-jack";
    case Icon::LoopArrows: return "loop-arrows";
    case Icon::ClipAutomation: return "clip-automation";
    case Icon::ClipPattern: return "clip-pattern";
    case Icon::TrackKick: return "track-kick";
    case Icon::TrackSnare: return "track-snare";
    case Icon::TrackHats: return "track-hats";
    case Icon::TrackPercussion: return "track-percussion";
    case Icon::TrackBass: return "track-bass";
    case Icon::TrackKeys: return "track-keys";
    case Icon::TrackSynth: return "track-synth";
    case Icon::TrackPad: return "track-pad";
    case Icon::TrackGuitar: return "track-guitar";
    case Icon::TrackVocal: return "track-vocal";
    case Icon::TrackEffects: return "track-effects";
    case Icon::TrackReverb: return "track-reverb";
    case Icon::TrackDelay: return "track-delay";
    case Icon::TrackBus: return "track-bus";
    case Icon::TrackSidechain: return "track-sidechain";
    case Icon::TrackOutput: return "track-output";
    case Icon::CatSynth: return "cat-synth";
    case Icon::CatDrums: return "cat-drums";
    case Icon::CatSampler: return "cat-sampler";
    case Icon::CatController: return "cat-controller";
    case Icon::CatMidi: return "cat-midi";
    case Icon::CatDelay: return "cat-delay";
    case Icon::CatDynamics: return "cat-dynamics";
    case Icon::CatFilter: return "cat-filter";
    case Icon::CatEq: return "cat-eq";
    case Icon::CatDistortion: return "cat-distortion";
    case Icon::CatModulation: return "cat-modulation";
    case Icon::CatSpectral: return "cat-spectral";
    case Icon::CatStereo: return "cat-stereo";
    case Icon::CatPitch: return "cat-pitch";
    case Icon::CatUtility: return "cat-utility";
    case Icon::StoreTray: return "store-tray";
    case Icon::SwapArrows: return "swap-arrows";
    case Icon::DisplayBar: return "display-bar";
    case Icon::DisplayPeaks: return "display-peaks";
    case Icon::DisplayEnvelope: return "display-envelope";
    case Icon::DisplayLevels: return "display-levels";
    case Icon::DisplayDots: return "display-dots";
    case Icon::OrderUp: return "order-up";
    case Icon::OrderDown: return "order-down";
    case Icon::OrderBothWays: return "order-both-ways";
    case Icon::OrderAsPlayed: return "order-as-played";
    case Icon::OrderRandom: return "order-random";
    case Icon::DisplayBars: return "display-bars";
    case Icon::DisplayLine: return "display-line";
    case Icon::ViewPage: return "view-page";
    case Icon::Snowflake: return "snowflake";
    case Icon::SlideArrow: return "slide-arrow";
    case Icon::Sine: return "sine";
    case Icon::DiceTwo: return "dice-two";
    case Icon::CirclesApart: return "circles-apart";
    case Icon::CirclesMerged: return "circles-merged";
    case Icon::EdisonLoopSet: return "edison-loop-set";
    case Icon::EdisonLoop: return "edison-loop";
    case Icon::Flag: return "flag";
    case Icon::Trim: return "trim";
    case Icon::SliceWave: return "slice-wave";
    case Icon::FadeIn: return "fade-in";
    case Icon::FadeOut: return "fade-out";
    case Icon::Normalize: return "normalize";
    case Icon::ReverbTail: return "reverb-tail";
    case Icon::Blur: return "blur";
    case Icon::EqCurve: return "eq-curve";
    case Icon::EnvelopePoints: return "envelope-points";
    case Icon::Stretch: return "stretch";
    case Icon::Denoise: return "denoise";
    case Icon::SendOut: return "send-out";
    case Icon::Scrub: return "scrub";
    case Icon::Follow: return "follow";
    case Icon::SpeakerSmall: return "speaker-small";
    case Icon::SpeakerSmallOff: return "speaker-small-off";
    case Icon::ScrollTo: return "scroll-to";
    case Icon::Headphones: return "headphones";
    case Icon::Heart: return "heart";
    case Icon::HeartFilled: return "heart-filled";
    case Icon::People: return "people";
    case Icon::RouteFree: return "route-free";
    case Icon::TapTempo: return "tap-tempo";
    case Icon::Groove: return "groove";
    case Icon::Moon: return "moon";
    case Icon::Stage: return "stage";
    case Icon::Drive: return "drive";
    case Icon::DriveUsb: return "drive-usb";
    case Icon::DriveNetwork: return "drive-network";
    case Icon::Home: return "house";
    case Icon::Monitor: return "monitor";
    case Icon::Download: return "download";
    case Icon::Disc: return "track-disc";
    case Icon::Clock: return "track-clock";
    case Icon::ProjectFile: return "track-project";
    case Icon::ChordStamp: return "chord-stamp";
    case Icon::CollapseAll: return "collapse-all";
    case Icon::SkipBack: return "skip-back-filled";
    case Icon::Rewind: return "rewind-filled";
    case Icon::FastForward: return "fast-forward-filled";
    case Icon::InspectorSwitches: return "inspector-switches";
    case Icon::LibraryStack: return "library-stack";
    case Icon::ZoomVertical: return "move-vertical";
    case Icon::ChevronsUpDown: return "chevrons-up-down";
    case Icon::MetroBeatRight: return "metronome-beat-right";
    case Icon::MetroBeatLeft: return "metronome-beat-left";
    case Icon::RecordArmed: return "record-armed";
    case Icon::SessionRecordFrame: return "session-record-frame";
    case Icon::CircleCaretRight: return "circle-caret-right";
    case Icon::CircleCaretDown: return "circle-caret-down";
    case Icon::FollowAction: return "follow-action";
    case Icon::Globe: return "globe";
    case Icon::GlobeOff: return "globe-off";
    case Icon::ClipTiles: return "clip-tiles";
    case Icon::ArrangementLanes: return "arrangement-lanes";
    case Icon::ViewPitchGraph: return "view-pitch-graph";
    case Icon::ViewTunerNeedle: return "view-tuner-needle";
    case Icon::ArpUp: return "arp-up";
    case Icon::ArpDown: return "arp-down";
    case Icon::ArpUpDown: return "arp-up-down";
    case Icon::ArpDownUp: return "arp-down-up";
    case Icon::ArpRandom: return "arp-random";
    case Icon::ArpPlayed: return "arp-played";
    case Icon::ArpChord: return "arp-chord";
    case Icon::Count: break;
  }
  return nullptr;
}

}  // namespace gl::ui
