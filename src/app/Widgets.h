// Gridline — custom controls: knobs, faders, meters, icon buttons, and the
// design-system building blocks shared by every window (see Theme.h).
#pragma once
#include <functional>
#include <string>
#include "../../third_party/imgui/imgui.h"
#include "../core/I18n.h"
#include "../core/Params.h"
#include "DialogLayout.h"  // DialogFooter, DialogFooterHeight, form columns, fitted text (J-54)

namespace gl::ui {

enum class Icon {
  Play, Pause, Stop, Record, Plus, Minus, Close, Pattern, Song, Draw, Paint, Erase, Select, Slice, Mute,
  Metronome, Loop, Undo, Redo, Save, Open, NewFile, FolderPlus, Keyboard, Browser, Rack, Piano, Playlist, Mixer, Settings,
  Folder, File, Audio, Plug, Up, Down, Left, Right, Magnet, Menu, Zoom, Help, Wave, Clone, Trash, More, Search,
  Chevron, ChevronDown,
  Slip, Detune, Stamp, Lock,  // J-11 tool glyphs
  Eye, EyeOff,                // Q-6: window shown / hidden
  // Q-12: editing tool family (Q-13: SVG icons, see iconSvgName):
  // playlist / piano roll / automation editor tool strips.
  ToolDraw, ToolPaint, ToolDelete, ToolMute, ToolSlip, ToolSlice, ToolSelect, ToolZoom, ToolPlay, ToolDetune, ToolBend, ToolSnap,
  // J-79: playlist audio clip editing toggles.
  StretchMode, FadeHandles, ZeroCross,
  // J-100: Shuttle envelope toolbar (step editing, linked slots).
  StepEdit, LinkSlots,
  // J-106: Convolver curve mode (smooth curve / straight segments).
  CurveSmooth, CurveStraight,
  // Gridline originals replacing hand-drawn glyphs (assets/icons/ui, NOTICE.md):
  // generic, windows, track header, playlist, mixer track icons, plugin
  // categories, plugin editor glyphs, Edison.
  ChevronLeft, ChevronUp, Check, Slash, Ring, Power, Question, Info, PlusMinus, ListBullets, GripDots, Star,
  StarFilled, WindowPopout, WindowDockin, Speaker, SpeakerWaves, InputJack, LoopArrows, ClipAutomation, ClipPattern,
  TrackKick, TrackSnare, TrackHats, TrackPercussion, TrackBass, TrackKeys, TrackSynth, TrackPad, TrackGuitar,
  TrackVocal, TrackEffects, TrackReverb, TrackDelay, TrackBus, TrackSidechain, TrackOutput, CatSynth, CatDrums,
  CatSampler, CatController, CatMidi, CatDelay, CatDynamics, CatFilter, CatEq, CatDistortion, CatModulation,
  CatSpectral, CatStereo, CatPitch, CatUtility, StoreTray, SwapArrows, DisplayBar, DisplayPeaks, DisplayEnvelope,
  DisplayLevels, DisplayDots, DisplayBars, DisplayLine, OrderUp, OrderDown, OrderBothWays, OrderAsPlayed, OrderRandom, ViewPage, Snowflake, SlideArrow, Sine, DiceTwo, CirclesApart,
  CirclesMerged, EdisonLoopSet, EdisonLoop, Flag, Trim, SliceWave, FadeIn, FadeOut, Normalize, ReverbTail, Blur,
  EqCurve, ListRows, EnvelopePoints, Stretch, Denoise, SendOut, Scrub, Follow, SpeakerSmall, SpeakerSmallOff, ScrollTo,
  Headphones,
  Heart, HeartFilled,  // J-148: favourite projects (welcome screen)
  People,  // J-146: collaborators (the welcome screen's Collaborative view)
  RouteFree,  // J-195: route a channel to a free mixer track
  TapTempo,   // K-48: tap the tempo (top bar)
  Groove,     // K-151: swing presets and the groove editor
  Moon,       // K-87: a hibernating plugin
  Stage,      // the Stage: mixer tracks placed in a room
  Drive, DriveUsb, DriveNetwork, Home, Monitor, Download, Disc, Clock, ProjectFile,  // the file dialog's drives, places and files
  ChordStamp,   // the piano roll's chord stamp button
  CollapseAll,  // the browser's Collapse all folders button
  // K-402: crisp SVG icons replacing primitive glyphs in Clips and Smooth.
  SkipBack, Rewind, FastForward, InspectorSwitches, LibraryStack, ZoomVertical, ChevronsUpDown,
  MetroBeatRight, MetroBeatLeft, RecordArmed, SessionRecordFrame, CircleCaretRight, CircleCaretDown, FollowAction,
  Globe, GlobeOff,  // K-437: a plugin's internet access (allowed / blocked)
  ClipTiles, ArrangementLanes,  // c080-clips-c: the Clips view switch (Grid / Arrangement)
  ViewPitchGraph, ViewTunerNeedle,  // Autox's view switch (Graph / Needle)
  Shield, Warning,  // K-472 V4: versions (a version kept before a change, the protection glyph; found after a crash, a failed write)
  ArpUp, ArpDown, ArpUpDown, ArpDownUp, ArpRandom, ArpPlayed, ArpChord,  // K-600: the Arpeggiator's directions
  NoteWhole, NoteHalf, NoteQuarter, NoteEighth, NoteSixteenth, NoteDotted, NoteTriplet, NoteSharp, NoteFlat, NoteNatural,  // K-560: the Score window's note values
  CloseThin,  // K-478: the x of a small chip, as thin as the letters beside it
  Count  // number of icons (not an icon)
};
// Q-12: true for the tool family (playlist / piano roll / automation editor strips).
inline bool isToolIcon(Icon i) { return i >= Icon::ToolDraw && i <= Icon::ToolSnap; }

// Before BeginPopup(id): the popup opens below the item just drawn, their left edges in line, 4 px apart; with no room there it
// flips over the item or lines up with its right edge, and with too little on both sides it scrolls (core/PickerPlace.h) and ends
// between two rows. Wherever the click, a key or a script opened it.
void hangFromItem(const char* id);

// Q-13: every icon is an SVG on the 24-unit grid (assets/icons/ui/<name>.svg,
// Lucide / Tabler geometry, see NOTICE.md there), rasterised once per size into
// the icon atlas (src/app/icons) and drawn as a tinted, pixel-snapped quad.
// File stem of the icon's SVG (nullptr only for Icon::Count).
const char* iconSvgName(Icon icon);
// `size`: the glyph's visible box (the SVG box is 1.2x, snapped to 10/12/14/16/20/24/... px).
void drawIcon(ImDrawList* dl, Icon icon, ImVec2 center, float size, ImU32 col);
// Same, `box` = the SVG's 24-unit box (snapped to a standard size).
void drawIconBox(ImDrawList* dl, Icon icon, ImVec2 center, float box, ImU32 col);
// The icon fitted to an older glyph's footprint: drawn as large as its ink (the
// pixels it covers, stroke included) fits in `inkMin`..`inkMax`, the ink centred
// there. Where an SVG replaced a hand-drawn glyph, pass the old glyph's ink
// bounds, so the icon never draws bigger than the glyph it replaced.
void drawIconFit(ImDrawList* dl, Icon icon, ImVec2 inkMin, ImVec2 inkMax, ImU32 col);
// Same, the ink box given by its centre and size.
inline void drawIconFitC(ImDrawList* dl, Icon icon, ImVec2 c, ImVec2 ink, ImU32 col) {
  drawIconFit(dl, icon, ImVec2(c.x - ink.x * 0.5f, c.y - ink.y * 0.5f), ImVec2(c.x + ink.x * 0.5f, c.y + ink.y * 0.5f), col);
}
// An icon drawn on an older glyph's unit grid (icons::drawGlyph): one old unit
// of `unitPx` logical px is 10 SVG units around the centre `c`; fitted to the
// old glyph's ink (its geometry plus half `oldStroke`), never bigger.
void drawIconGlyph(ImDrawList* dl, Icon icon, ImVec2 c, float unitPx, float oldStroke, ImU32 col);
// The headphones button's face (the channel rack's rows, the Stage's rooms): on (soft green), muted
// (grey) or soloed (amber), with hover and pressed states and a glow from `level` (0..1) while it plays.
void PhonesFace(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float level, bool muted, bool soloed, bool hovered, bool pressed);
// Icon labels: a text button caption that is an icon. GL_ICON_LABEL("chevron-left", "<")
// is the SVG chevron-left, laid out and sized like the text "<" in the button's font
// (it fits the character's ink bounds). Button helpers that draw a caption take
// these: they measure labelText(s) and draw it with drawLabel().
#define GL_ICON_LABEL(svg, text) "\x1b" svg "\x1f" text
// The text an icon label stands for ("<" above), or `s` itself.
const char* labelText(const char* s);
// J-128: size of `s` in the current font without ImGui::CalcTextSize's rounding
// up of the width (which pulls every centred label up to half a pixel left):
// for centring text on a control.
ImVec2 TextSizeExact(const char* s);
// Draws the caption `s` at `pos` (as ImDrawList::AddText with `font` / `size`):
// an icon label draws its SVG over the ink of its text, anything else draws as text.
void drawLabel(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* s);
// Same with the current font and size.
void drawLabel(ImDrawList* dl, ImVec2 pos, ImU32 col, const char* s);
// Installs the current ImGui context's glyph hook (ImGui's own arrows, check
// marks, close crosses and step buttons as SVG icons); call once per context.
void installGlyphHook();
// Square icon button; `active` draws it highlighted (Paper fill, or activeCol).
// Dark theme: the active glyph lights in `activeCol` (tool role colour) or the
// lit-glyph orange; `idleCol` tints the glyph at rest (e.g. menu buttons).
// `onPress`: acts when the button goes down (transport, J-91), not on release.
bool IconButton(const char* id, Icon icon, bool active = false, float size = 26.0f, const char* hint = nullptr,
                ImU32 activeCol = 0, ImU32 idleCol = 0, bool onPress = false);
// K-452: Studio's icon button as parts, for bars that place and draw their own buttons (Smooth's and Clips'
// control bars): the face (nothing at rest, a lift on hover, a tinted inset while on) and the glyph colour
// (lit while on, the text on hover, dim at rest; `idleCol` tints it at rest). The same drawing as IconButton.
void IconFace(ImDrawList* dl, ImVec2 p0, ImVec2 p1, bool hovered, bool held, bool on, ImU32 activeCol = 0);
ImU32 IconInk(bool hovered, bool on, ImU32 activeCol = 0, ImU32 idleCol = 0);
// Icon toggle for "show/enable" states: quiet when off, bright icon + accent
// underline when on (window toggles, metronome, typing keyboard).
// `mirror` scales the glyph horizontally about its centre (-1 .. 1: the
// metronome's tick-tock: +1 / -1, J-91 / J-97).
bool ToggleIcon(const char* id, Icon icon, bool on, float size = 28.0f, const char* hint = nullptr, float mirror = 1.0f);
// Q-6: show / hide toggle for a plugin's window: an open eye while the window
// is shown (lit), an eye with a slash while it is hidden; the tooltip says
// what a click does. Returns true when clicked.
inline Icon eyeIcon(bool shown) { return shown ? Icon::Eye : Icon::EyeOff; }
// English (i18n::N_), translated by the tooltip: what a click does.
inline const char* eyeHint(bool shown) { return shown ? i18n::N_("Hide the plugin's window") : i18n::N_("Show the plugin's window"); }
bool EyeToggle(const char* id, bool shown, float size = 22.0f);
// Q-12: a tool strip button. The glyph is the SVG icon (Q-13, 20 px box in a
// 24 px control, pixel-snapped), lit in `roleCol` when active (FL-style lit glyph on a
// tinted face with an underline), hover / pressed faces from the theme. The
// tooltip reads "Name (key): description" with the key from the keymap
// command `keyId` (no key part when unbound). English name / description
// (i18n::N_ literals) are translated here. Returns true when clicked.
bool ToolButton(const char* id, Icon icon, bool active, float size, const char* name, const char* desc, const char* keyId, ImU32 roleCol = 0);
// Tooltip text of a tool button (translated, key from the keymap).
std::string toolTip(const char* name, const char* desc, const char* keyId);
// Q-12: call once a frame per tool strip with the active tool: for a moment
// after the tool changes (click or shortcut) the status hint names it.
void noteActiveTool(const char* strip, int tool, const char* name, const char* keyId);
// Text button with fixed width (0 = fit). `active` is the toggle-on look (a lit
// inset): only for buttons that switch something on and off. A window's main
// action is a PrimaryButton (K-172).
// Before a word that stands beside a TextButton on one line: both on the same baseline, in every layout style.
void AlignTextToButton();
bool TextButton(const char* label, bool active = false, float width = 0.0f, const char* hint = nullptr);
// K-492: what a face just drawn shows under its label. Take a mark before drawing the face; after it,
// drawnAt(mark, p, base) is the colour of what was drawn since at `p` (composited in order over `base`).
// Labels then use theme::readableOnEach(ink, {drawnAt(...), ...}): read at AA on the face as drawn, whatever
// draws it (a layout style's bevels and gradients, a lit tint, a veil).
struct FaceMark {
  ImDrawList* dl = nullptr;
  int vtx = 0, idx = 0;
  unsigned cur = 0;
};
FaceMark markFace(ImDrawList* dl);
ImU32 drawnAt(const FaceMark& m, ImVec2 p, ImU32 base);
// The face's middle and its upper and lower thirds across [p0, p1], in `ink` readable on all three.
ImU32 inkOnDrawn(const FaceMark& m, ImVec2 p0, ImVec2 p1, ImU32 ink, ImU32 base, float ratio = 4.5f);
// K-172: the main action of a window or dialog (Start, OK, Save, Create...):
// a raised face filled with the lit colour, pressed only while held. One per
// window. Same size and translation rules as TextButton; `enabled` false draws
// it disabled and never returns true.
bool PrimaryButton(const char* label, float width = 0.0f, const char* hint = nullptr, bool enabled = true);
// Destructive action (leave, stop sharing, reset): the label in the danger
// colour on the normal face; `armed` (the confirming click) fills the face with
// the danger colour. Same size and translation rules as TextButton.
bool DangerButton(const char* label, bool armed = false, float width = 0.0f, const char* hint = nullptr);
// Width a TextButton / DangerButton with this English label takes (0 = fit).
float TextButtonWidth(const char* label);
// Small status lamp (8 px) on the text line, then SameLine: "online", "offline" rows.
void StatusDot(ImU32 col, bool pulse = false);
void SetNextSegmentedNames(const std::string& base, ParamId pid = {});  // GSF: the next Segmented names its segments base[#option:k] (base/option[#option:k] when base ends in a key); "" keeps <id>[#option:k]
void SetNextSegmentedJoined();  // K-542: the next Segmented as one joined switch (the shared track and tint, ButtonFace.h)
void SetNextSegmentedOwnNames();  // K-628: the next Segmented names each segment after its own English label, as a TextButton is
// K-112b checkpoint 35: a settings option (one of n values, such as the sample rate or buffer size). One
// joined switch (K-628), or in the Smooth layout (flat faces) a pop-up menu of `menuW` px, as its preferences draw
// every such choice. `labels` are shown as given (translate them first); `hints` per option may be null.
// Returns true when *index changed by a click.
bool OptionRow(const char* id, const char* const* labels, int count, int* index, float menuW, const char* const* hints = nullptr);
// Dev (--menu buttonrow): a plain, a main and a red button in one row, with a word and with an icon label,
// and a joined switch with a width for each segment; print: where
// each label's last quad stands from its button's top, to stdout.
void DevButtonRow(bool print);
// True when settings options draw as pop-up menus (the Smooth layout).
bool OptionsAsMenus();
void SetNextSegmentedWidth(float total);  // the next Segmented is this wide in all, its segments on whole device pixels
void SetNextSegmentedWidths(const float* widths, int count);  // the next Segmented: each segment its own width (copied); ignored when count differs
// Segmented control (one of n). Returns true when *index changed.
// Its parts are equally wide. After FitNextSegmented() they share the width by their words where equal parts are wider
// than the room to the panel's edge (longer words in another language); for panels of a set width, not self-sizing windows.
void FitNextSegmented();
bool Segmented(const char* id, const char* const* labels, int count, int* index, float segWidth = 0.0f,
               float height = 0.0f, const char* const* hints = nullptr);

// Checkpoint 60 (N59-01): the mark of a control whose automation is overridden by hand.
void OverrideMark(ImDrawList* dl, ImVec2 centre, float radius = 3.5f);

// GitHub #91: the smallest knob anywhere in the app: 22 px across at 100 % (the plugin kit's small
// knob and the Wide mixer strip's). Knob, ParamKnob and the plugin kit's knobs never draw smaller
// (a smaller radius asked for is raised to it); layouts give a knob at least KnobMinSize() of room.
inline constexpr float kKnobMinRadius = 11.0f;
inline constexpr float KnobRadius(float wanted) { return wanted < kKnobMinRadius ? kKnobMinRadius : wanted; }
inline constexpr float KnobMinSize() { return 2.0f * kKnobMinRadius; }

// Knob bound to a document parameter: drag vertically (Shift = fine), wheel,
// double-click resets (types at the default, J-136), Alt+click types, right-click
// menu (reset, type, links, automation). One undo step per gesture.
bool ParamKnob(const char* id, ParamId pid, float radius = 14.0f, const char* label = nullptr, bool bipolar = false);
// Vertical fader bound to a parameter.
bool ParamFader(const char* id, ParamId pid, ImVec2 size);
// R07-08: the value a control shows now (automation playing, a Read curve when stopped), false: its stored one.
bool shownParamValue(ParamId pid, double& v);
// K-446: automated controls move. ShowsLiveValue: the control `item` may show the moving value
// (it is not held, or held but not moved yet: the user's grab wins once it moves). NoteHeldEdit:
// the held control `item` has changed its value (call it where a drag writes). LiveParamValue: both
// together, the value `pid`'s control shows now (false: its stored one).
bool ShowsLiveValue(ImGuiID item);
void NoteHeldEdit(ImGuiID item);
bool LiveParamValue(ImGuiID item, ParamId pid, double& v);
// J-83: wheel routing (core/WheelRoute.h). Inside a scope whose pane scrolls
// (the thin mixer, or Settings > Interface "Mouse wheel over mixer controls:
// scroll") the plain wheel over a knob / fader / slot scrolls the pane; the
// control takes it with the wheel-adjust modifier (Ctrl / Cmd, fine steps) or
// after a click on it (wheel focus); a press while the pane is being scrolled
// starts no drag. Outside a scope, or in a pane that adjusts, nothing changes.
// K-848: `shiftSideways`: Shift + wheel scrolls this pane sideways (the wide
// mixer's strips, the channel rack's steps), over its controls too: they leave
// it alone, with or without room to scroll. Knobs keep it as their fine step.
class WheelPolicyScope {
 public:
  explicit WheelPolicyScope(bool paneScrolls, bool shiftSideways = false);
  ~WheelPolicyScope();
  WheelPolicyScope(const WheelPolicyScope&) = delete;
  WheelPolicyScope& operator=(const WheelPolicyScope&) = delete;

 private:
  bool prev_, prevShift_;
};
// The innermost scope scrolls its pane with the plain wheel.
bool wheelPaneScrolls();
// A pane scroll gesture (or its momentum) is running.
bool wheelScrolling();
// A control has wheel focus and the pointer is on it.
bool wheelFocusActive();
// The wheel-adjust modifier (keymap "mixer.wheelAdjust") is held.
bool wheelModifierHeld();
// A control used this frame's wheel (the gesture is not a pane scroll).
void wheelClaim();
// A control took this frame's wheel (its gate gave it a scale), in any pane.
bool wheelTaken();
// A pane that routes the wheel itself scrolled: until the gesture ends, the
// controls passing under the pointer leave the wheel alone.
void wheelPaneScrolled();
// Per wheel-sensitive control, right after its item. `takesWheel`: the
// control's own rule in an adjusting pane (e.g. a modifier). `scale` > 0: the
// control applies this frame's wheel times `scale`; `dragOk`: a drag may move
// it; `hint`: the wheel scrolls the pane here (show "Drag to change, ...").
struct WheelGate {
  float scale = 0;
  bool dragOk = true;
  bool hint = false;
};
// `shiftFine`: Shift is the control's fine step on the wheel (the knobs), so it
// keeps Shift + wheel in a pane that scrolls sideways with it.
WheelGate wheelGate(bool takesWheel = true, bool shiftFine = false);
// K-848: Shift is held and Shift + wheel belongs to the pane being drawn.
bool wheelShiftSideways();
// Translated "Drag to change, Ctrl+wheel to fine-tune".
const char* wheelHintText();
// Around every frame (after ImGui::NewFrame / before ImGui::Render).
void wheelFrameBegin();
void wheelFrameEnd();

// Free knob over a value with descriptor (no document); returns true while changing.
// A drag follows the pointer pixel by pixel from where it was grabbed, whatever
// the caller does with the value between frames (rounds it, stores it in a whole
// number or a float), so a slow drag always adds up.
bool Knob(const char* id, double* value, const ParamDesc& d, float radius, const char* label, bool bipolar,
          bool* released = nullptr, const std::function<void()>& extraMenu = nullptr);
// The step of the next Knob (1: whole numbers): its value lands on min + k * step
// and a wheel notch moves one step (choice knobs always step by one choice).
void SetNextKnobStep(double step);
// K-112D: the next Knob draws its face with `fn` instead of the style's (the control, its menus and
// gestures stay the same). fn gets the centre, radius, the normalized value, bipolar, hovered and held.
using KnobFaceFn = void (*)(ImDrawList* dl, ImVec2 c, float radius, float norm, bool bipolar, bool hov, bool act);
void SetNextKnobFace(KnobFaceFn fn);
// The one drag path of every knob (Knob, ParamFader and the editors' own dials):
// right after the control's item, KnobDragPos(norm) gives where the drag has got
// to while that item is dragged (normalized, unrounded, from where it was grabbed),
// else `norm`; KnobDragMove(delta) moves it and returns the new position;
// KnobDragSet(norm) puts it somewhere else mid-drag (a reset).
double KnobDragPos(double norm);
double KnobDragMove(double delta);
void KnobDragSet(double norm);

// Development check (dev command "knobs"): every Knob and plugin editor
// parameter control drawn in the last frame, its window, id, value and centre.
void devKnobsEnable(bool on);
// On for a run driven by a dev-input script (--dev-input turns the knob records on).
bool devKnobsEnabled();
std::string devKnobReport();
// A plugin editor control (PluginUI dragParam) for the report.
void devKnobRecord(const char* kind, const std::string& id, const ParamDesc& d, double value, ImVec2 min, ImVec2 max, double stepNorm = 0,
                   ParamId pid = ParamId{});  // K-446: the parameter it shows (reported as "pid <owner> <index>")
// The centre of the control with this item id in the last frame ("atknob"), and its window.
bool devKnobCentre(unsigned item, ImVec2& out, std::string* window = nullptr);

// ---- J-136: reset and type-in, the same on every parameter knob and slider ----
// Double-click: back to the default when the value differs from it (one undo
// step), else the type-in popup. Right-click menu: "Reset to default" first,
// greyed when the value already is the default. Ctrl+click reset stays.
//
// The value when the last item's double-click began: call right after the
// control's item, before the control changes the value this frame (a press
// that nudges the value does not turn the double-click into a reset).
double ValueAtPress(double current);
// The double-click on the last item: Reset (when `pressed` differs from the
// default) or Type (when it is the default); false without a double-click.
bool DoubleClicked(const ParamDesc& d, double pressed, ParamDoubleClick* action);
// "Reset to default" for a control's right-click menu (greyed at the default).
// `selection`: the reset covers the selected mixer tracks (says so, and stays
// enabled because one of them is away from its default).
bool ResetMenuItem(const ParamDesc& d, double value, bool selection = false);
// The next Knob is the parameter `pid`: a reset on it may cover the selected
// mixer tracks (ParamKnob does this; for a free Knob over a mixer parameter).
void SetNextKnobParam(ParamId pid);
// The last Knob's change this frame was a reset (double-click or menu).
bool LastKnobWasReset();
// Bound to a document parameter: the double-click resets pid (one undo step;
// returns true, `val` = the default) or opens the popup "##type" (false).
bool ParamDoubleClickReset(ParamId pid, const ParamDesc& d, double& val, double pressed);
// The menu item above for pid; true (and `val` = default) when chosen.
bool ParamResetMenuItem(ParamId pid, const ParamDesc& d, double& val);
// The type-in popup "##type" for pid (open it with ImGui::OpenPopup("##type")).
void ParamTypePopup(ParamId pid, const ParamDesc& d);
// The same popup over a free value: true when a value was entered.
bool ValueTypePopup(const ParamDesc& d, double* value);
// Hint text of the mouse gestures of a parameter control.
const char* ParamControlHint();

// Stereo peak meter with hold; `key` keeps the per-meter decay state. `spoken`: what a screen reader calls it ("" for
// none); its value says an over.
void Meter(ImGuiID key, float peakL, float peakR, ImVec2 size, bool vertical = true, const std::string& spoken = {});
std::string meterName(const std::string& track);  // "Level of <track>"

// J-137: the drawing alone of Knob / ParamKnob, ParamFader and Meter, in the
// control style in use (a ControlStyleScope picks another). The Theme page's
// style previews draw with these, so a preview is the real control.
void DrawKnob(ImDrawList* dl, ImVec2 centre, float radius, float norm, bool bipolar, bool hov, bool act);
void DrawFader(ImDrawList* dl, ImVec2 p, ImVec2 size, float norm, float defNorm, bool hov, bool act);
// K-112b (checkpoint 25): the next faders draw their ruler ticks at these normalised positions (the
// strip's dB marks) instead of every eighth of the travel; nullptr or count 0 restores the eighths.
void setFaderTicks(const float* norms, int count);
// c080 (Smooth's channel card): the next ParamFader call (that one only) lies horizontally: dragged left and
// right, its travel the width less 12 px, drawn by `face` (the same value, gesture, reset and menu rules).
using FaderFace = void (*)(ImDrawList* dl, ImVec2 p, ImVec2 size, float norm, float defNorm, bool hov, bool act);
void SetNextFaderHorizontal(FaderFace face);
// R09-03: the cap's centre y for a value (0..1) of a fader drawn at p with this size, in the style in use
// (Classic, a control style, or the pointer). A dB scale beside a fader marks its levels here.
float FaderCapY(ImVec2 p, ImVec2 size, float norm);
// R09-03: the normalised position of a volume fader (dB law with `unity` at 0 dB) for a level in dB.
float FaderNormForDb(const ParamDesc& d, double db, double unity);
void DrawMeter(ImDrawList* dl, ImVec2 p, ImVec2 size, float gainL, float gainR, float holdL, float holdR, bool vertical = true);

// Small coloured swatch that opens a palette popup; returns true when changed.
bool ColorSwatch(const char* id, uint32_t* rgb, ImVec2 size);

// Sets the hint bar text when the last item is hovered. The const char*
// overload builds no string unless the item is hovered (cheap per frame).
void Hint(const std::string& text);
void Hint(const char* text);
// True when the last item is hovered for hint purposes: guard hints whose
// text is concatenated, so the string is built only when it is shown.
bool HintHovered();
// Section label in small caps (mono).
void Label(const char* text);
// Delayed tooltip for the last item (design-system tooltip style).
void Tooltip(const char* text);
// The Beta tag of a layout still being finished (layout::isBeta: Clips, Smooth): a small calm pill in
// theme roles (an accent tint, its outline, the label in the label face), the one drawing every place
// uses (chooser cards, the setup cards, the layout settings, the layouts' own bars). Its top-left at `p`,
// `h` tall (16 in a card or a list; a bar passes its own row's). Pointing at it puts its plain words in
// the hint bar and, after the usual delay, a tooltip; it takes no click. Returns its width.
// BetaBadgeWidth measures it without drawing. Local interface only (nothing synced or saved).
float BetaBadgeWidth(float h = 16.0f);
float BetaBadge(ImDrawList* dl, ImVec2 p, float h = 16.0f);
// 1.5 px accent focus ring around the last item while it is active/focused.
void FocusRing();

// Combo box with a slim chevron instead of the square arrow button. Same
// contract as ImGui::BeginCombo (call ImGui::EndCombo when it returns true).
// K-544: the next BeginCombo draws its value on a button label's baseline (in a layout style), for a list in a row of buttons
void SetNextComboButtonBaseline();
bool BeginCombo(const char* id, const char* preview, float width);
// K-547: ImGui::Combo / ImGui::BeginCombo with the fit audit: each value (every item for FitCombo, the shown
// one for FitBeginCombo) plus the frame padding on both sides and the arrow box must fit the width it is
// drawn at; one that does not is recorded (combofit). Same contract as the ImGui calls.
bool FitCombo(const char* label, int* current, const char* const* items, int count, int popupMaxItems = -1);
bool FitBeginCombo(const char* label, const char* preview, int flags = 0);
namespace combofit {
// A dropdown drawn `width` px wide whose value `text` needs `need` px (recorded when it does not fit).
void note(const char* id, float width, float need, const char* text);
// The dropdowns seen since the start (or the last clear), each at its tightest: "window | id | width need |
// widest value | ok|MISS" lines; only those that did not fit unless `all`.
std::string report(bool all = false);
void clear();
// K-545: a worded button of a fixed width, once "combofit buttons" (dev input) asked for them: its text and 3 px at each side. Also every text cut with an ellipsis ("cut <text>").
void button(const char* text, float width);
void watchButtons();
}  // namespace combofit

// ---- floating windows ----
// Fixed-width floating editor (instrument / effect windows): the height grows
// with the content up to the space between the top bar and the status bar,
// then the window scrolls. J-158: a window wider than that space is capped to
// it too, and its content scrolls sideways. Call before Begin() and add the
// returned flags (a horizontal scrollbar when capped) to Begin's.
int NextFloatingWindowSize(float width);
// J-158: the room a plugin editor window has in the main window (the work area
// between the top bar and the status bar, less a kS2 margin all round).
ImVec2 EditorArea();
// Call right after Begin(): pulls the window back inside the work area if a
// resize (of the window or the app) left it partly off screen.
void KeepWindowInViewport();

// ---- layout building blocks ----
// Dock window with zero outer padding (toolbars run edge to edge). Always call
// EndDockWindow() (even when it returns false).
// `name` is the English title: the visible title is its translation, the
// ImGui id stays the English name ("Mixer" -> "Mischpult###Mixer", J-61), so
// saved layouts, DockBuilderDockWindow / FindWindowByName / SetWindowFocus
// with the English name keep working in every language.
bool BeginDockWindow(const char* name, bool* open, ImVec2 firstSize);
void EndDockWindow();
// "<translated title>###<english title>" for ImGui::Begin (J-61).
std::string windowTitle(const char* english);
// The stable part of a window name: after "###" when present (compare this,
// not ImGuiWindow::Name, with the English title).
const char* stableWindowName(const char* name);
// Full-width toolbar strip (theme::kToolbarH) with a hairline under it. Controls
// are vertically centred; text should use ImGui::AlignTextToFramePadding().
void BeginToolbar(const char* id);
// K-112c (round 24): a toolbar `height` px tall (the Live clip view's slim one).
void BeginToolbar(const char* id, float height);
void EndToolbar();
// Thin vertical divider between toolbar groups.
void ToolbarDivider();
// Empty state: muted 80 px mark (guide §08 C) with a title and one line of
// help, centred in [min, max]; shrinks gracefully (mark hides when cramped).
// A shortcut as keycaps ("Ctrl" "K"), right-aligned at `right`, centred on `cy`; returns the left edge used. The
// command palette's rows and the Help window share it. KeycapsWidth measures without drawing (as does a null `dl`).
float Keycaps(ImDrawList* dl, const std::string& shortcut, float right, float cy, bool dim = false);
float KeycapsWidth(const std::string& shortcut);
void EmptyState(ImDrawList* dl, ImVec2 min, ImVec2 max, const char* title, const char* body);
// A table with shaded rows: its outer columns are inset as the inner ones, so no text stands flush on the shading's edge (K-570).
bool BeginRowTable(const char* id, int columns, ImGuiTableFlags flags = 0, ImVec2 size = ImVec2(0, 0), float innerWidth = 0.0f);
// Dialog group panel (studio forms group their controls in recessed boxes with
// a small caption): contents are laid out inside with kS2 padding. `width` 0 =
// the remaining width of the window. Nestable; always pair with EndSection().
void BeginSection(const char* caption, float width = 0.0f);
// While on, a boxed section's caption is a bold heading in sentence case at the body size (the
// Export audio dialog), not the small capitals caption. Clips and Smooth keep their own headings.
void SetSectionBoldCaptions(bool on);
// K-112 (Live): inside a group of settings a switch is an On / Off field kToggleFieldW wide, lit
// while on (check boxes become one through ImGui's hook). toggleFields(): such a field is wanted here.
constexpr float kToggleFieldW = 48.0f;
void drawToggleField(ImDrawList* dl, ImVec2 a, ImVec2 b, int state, bool hovered, bool held);
bool toggleFields();
// K-112c (round 28): a switch on a row of its own. Inside a Live group of settings the label is at
// the left and the On / Off field at the group's right edge, as the refs' render and settings
// pages set a switch (134, 135, 427); everywhere else it is ImGui::Checkbox(label, v).
bool ToggleRow(const char* label, bool* v);
// K-112b: the rest of the current section uses the whole width (a table, cards), not the
// Logic layout's form column.
void SectionFullWidth();
// K-112b: while the Logic layout's form column is set, a section's caption is a bold heading in
// sentence case ("INPUT / OUTPUT" reads "Input / output"; known abbreviations stay capitals), and
// each section is noted with its heading and its y in the window's content (for a jump bar).
struct SectionMark {
  std::string heading;
  float y = 0;
};
std::string SectionHeading(const char* caption);
void SectionMarksReset();
const std::vector<SectionMark>& SectionMarks();
void EndSection();
// Studio tab strip (settings / channel windows): text tabs on a baseline, the
// selected one raised with a lit-orange overline. Returns true when changed.
// underline: the line under the tabs; false where a frame follows at once (its own edge is the line).
bool TabStrip(const char* id, const char* const* labels, int count, int* index, const char* const* hints = nullptr, bool underline = true);
// The rows the last TabStrip took (its tabs wrap when they do not fit on one); tests and dev checks.
int TabStripRows();
// Drag-and-drop preview chip (call between BeginDragDropSource/End): a tint
// bar (content colour, or the lit orange), the kind icon and the item name.
// K-450: `pluginType` (a plugin being dragged): its own icon instead of `icon` when it has one.
void DragPreview(Icon icon, const char* text, ImU32 tint = 0, const char* pluginType = nullptr);
// Round LED (mute/enable lamps). `level` 0..1 brightens it.
void Led(ImDrawList* dl, ImVec2 center, float radius, bool on, float level = 0.0f);
// An unlit lamp's lens, for any lamp (the LED's, a clip lamp's): a dark lens tinted with the lamp's own colour
// `hue`, and its thin rim. Led's off state, so every unlit lamp reads alike in both themes.
ImU32 UnlitLampFill(ImU32 hue);
ImU32 LampRim();
// 0.7.8: a small turning arc (something loading), `radius` px around `center`.
void Spinner(ImDrawList* dl, ImVec2 center, float radius, ImU32 col);
// Step button (channel rack): rounded pad with a top bevel; `alt` = the
// alternate 4-step group tint; `on` lights it (tinted by `tint`), `vel` 0..1.
void StepPad(ImDrawList* dl, ImVec2 a, ImVec2 b, bool on, bool alt, bool hovered, ImU32 tint, float vel);
// J-137: the song-position outline of a step pad (the step playing now), drawn
// inside the pad's own rectangle: the step viewport's clip and the controls
// beside the first step never cut or cover it.
void StepPlayOutline(ImDrawList* dl, ImVec2 a, ImVec2 b);
// Number LCD (tempo, song position): mono bold, centred in a sunken field.
void Lcd(ImDrawList* dl, ImVec2 pos, ImVec2 size, const char* text, bool hovered, bool active);
// The x of the left edge of character `index` of `text` as Lcd centres it (monospace; index = length: the right end).
float LcdCharX(ImVec2 pos, ImVec2 size, const char* text, int index);
// K-452: the LCD's well and digit colours as Lcd draws them (the control style's, or the classic field
// and text), for a display that sets several numbers in one well.
ImU32 LcdWell();
ImU32 LcdInk();

const uint32_t* contentPalette(int* count);  // colours offered for channels/patterns/clips

}  // namespace gl::ui
