// Gridline — visual theme from the logo guide v1.0: a monochrome interface
// on the approved surfaces (950/900/800 dark, 100 light), Inter for text and
// JetBrains Mono for numbers. Colour comes from user content (channel,
// pattern and clip colours); the interface itself stays Ink/Paper and greys.
// The accent (#3D63DD) is reserved for focus, selection and value arcs.
//
// ---------------------------------------------------------------------------
// Design system (all sizes are logical pixels; the whole UI is scaled as one
// by the interface-scale setting / display DPI in main.cpp):
//
//   Spacing   4 · 8 · 12 · 16 · 24        theme::kS1 … kS6
//   Radius    4 small (steps, chips) · 6 controls · 8 panels/windows
//   Heights   24 control (buttons, fields, combos, tabs, toolbar icons)
//             20 small control (inline icon buttons, row widgets)
//             36 window toolbar strip      26 status bar      48 top bar
//             (top-bar panels 36, top-bar icon buttons 28)
//   Type      Title   Inter SemiBold 16    (dialog titles, inspector heads)
//             Body    Inter Regular 14     (everything else)
//             Caption Inter Regular 12     (secondary text, knob labels)
//             Label   JetBrains Mono 11, upper case (section labels)
//             Number  JetBrains Mono 12/13 (values), Bold 18 (LCD readouts)
//   Lines     `line` for separators/borders, `lineStrong` for emphasis
//   States    hover = one surface step up, pressed = two steps,
//             active/on = Paper fill + Ink text (or accent where it means
//             "running"/"selected"), focus = 2 px accent ring
//   Brand     Mark 28 px as the main-menu button (hover 0.8), empty states
//             80 px at 0.5, lockup only in splash/about (56 px, Paper on 950)
// ---------------------------------------------------------------------------
#pragma once
#include <cstdint>
#include <initializer_list>
#include <string>
#include "../../third_party/imgui/imgui.h"

namespace gl {
class App;
}

namespace gl::theme {

// ---- spacing scale ----
constexpr float kS1 = 4.0f, kS2 = 8.0f, kS3 = 12.0f, kS4 = 16.0f, kS6 = 24.0f;
// ---- radii ----
// Tight radii (studio look: square-ish buttons, slightly rounded panels): the base values.
constexpr float kRadiusSmBase = 2.0f, kRadiusBase = 3.0f, kRadiusLgBase = 4.0f;
// K-499 (#93 item 7): the radii in effect: the base values times the corner factor, which is the person's
// Corners setting (Settings > Appearance: Square / Default / Round = x0 / x1 / x2, "ui.cornerScale") in
// Studio, Clips and Smooth (layout::cornerFactor; the Tracker keeps its own look: 1).
// Plugin editors keep their own look: inside a BaseStyleScope (app/LayoutStyleUi.h) the factor is 1.
inline float gCornerFactor = 1.0f;  // (set once per frame by layoutui::beginStyleFrame)
inline float cornerFactor() { return gCornerFactor; }
inline void setCornerFactor(float f) { gCornerFactor = f < 0.0f ? 0.0f : f; }
inline float radiusSm() { return kRadiusSmBase * gCornerFactor; }
inline float radius() { return kRadiusBase * gCornerFactor; }
inline float radiusLg() { return kRadiusLgBase * gCornerFactor; }
// ---- heights ----
constexpr float kControlH = 24.0f;   // buttons, fields, combos, tabs, toolbar icon buttons
constexpr float kControlSmH = 20.0f; // inline icon buttons
constexpr float kToolbarH = 36.0f;   // per-window toolbar strip
constexpr float kTopBarH = 48.0f;
constexpr float kStatusBarH = 26.0f;
constexpr float kIconBtn = 28.0f;    // top-bar icon button edge
// ---- type scale ----
constexpr float kFontTitle = 16.0f, kFontBody = 14.0f, kFontCaption = 12.0f, kFontLabel = 11.0f;
constexpr float kFontNumber = 12.0f, kFontLcd = 18.0f;

struct Palette {
  ImU32 surface950, surface900, surface800, surface700, surface600;
  ImU32 line, lineStrong;
  ImU32 text, textDim, textFaint;
  ImU32 paper, ink;        // logo / strongest contrast
  ImU32 accent;            // selection & focus (#3D63DD)
  ImU32 danger;            // record, clipping, destructive (#E5484D)
  ImU32 stepOff, stepOffAlt, stepOn;
  ImU32 gridBar, gridBeat, gridStep;
  ImU32 playhead;
  ImU32 meterLow, meterMid, meterHigh;
  ImU32 logo;              // Paper on dark surfaces, Ink on light (guide §03)
  ImU32 chrome;            // top/status bar and dock background (approved logo surface)
  // Studio colour roles (J-13): the main windows follow the reference DAW's
  // role scheme — slate panels, a lit-glyph orange, green LEDs, light knob rings.
  ImU32 hot;               // lit glyphs, active toggles, pressed knob rings
  ImU32 led;               // LED "on" (mute lamps, select lamps, effect enable)
  ImU32 well;              // recessed editors: playlist / piano-roll grids, step wells
  ImU32 field;             // input fields, LCDs, combo boxes, number boxes
  ImU32 knobFill;          // knob value ring at rest
  ImU32 keyWhite, keyBlack;  // piano-roll keyboard
  // K-79 roles, derived from the palette's own colours (solo = hot, mute
  // lamp = led, arm = danger, ...), so they follow the theme and the user's tweaks.
  ImU32 solo;              // solo buttons and lamps
  ImU32 muteLamp;          // a muted track or strip
  ImU32 arm;               // record arm
  ImU32 loopStrip;         // the loop range in a ruler
  ImU32 monitor;           // input monitoring
  ImU32 launch;            // launched / playing clips
  ImU32 selection;         // selected slots, clips and time range (has alpha)
  // K-177: clip content (waveforms, notes, curves) is the clip colour moved this far toward
  // `clipInk` (paper on dark faces, ink on light ones); white text pushes it further.
  ImU32 clipInk;
  float clipInkAmount;
  bool dark;               // the faces are dark (dark mode, or light mode taken down to near black)
  bool whiteGlyphs;        // K-177: idle glyphs and kind tints drawn in the text colour (white text option)
  // K-475 A3: the keyboard focus outline's colour (the accent in Dark and Light; in high contrast a
  // colour kept for focus alone), and whether this is a high-contrast palette.
  ImU32 focus;
  bool high;
};

// Per-tool glyph colours (the reference editors give each tool its own lit
// colour). Used as IconButton activeCol for the editors' tool strips.
namespace role {
constexpr uint32_t kDraw = 0xFFBC40, kPaint = 0x77C5F2, kDelete = 0xFF5B53, kMute = 0xFF53A9, kSlip = 0xFFA04A,
                   kSlice = 0x80ACFF, kSelect = 0xFFAB60, kZoom = 0x80ACFF, kPlay = 0xB1E758, kSnap = 0x7AE4A3,
                   kStamp = 0xD963F1, kLoop = 0xA8E44A, kGraph = 0x4ECCFF, kMenu = 0xFF9637, kView = 0xFB9244,
                   kGhost = 0x80ACFF, kWarp = 0x52D6C2;  // K-85: warp markers
// K-247: the LFO board's eight colours (SongLfo::colour), drawn with litRole() so the light theme
// deepens them.
inline constexpr uint32_t kLfo[8] = {0xD673EA, 0x4FCFE0, 0xF2C451, 0x86E0C2, 0xFF6F5E, 0x62AEF5, 0x9BD65A, 0xF58BB8};
// K-476: the other modulation sources' colours (mod::ColourFamily), drawn with litRole() like the board's:
// macros warm, controller plugins' outputs green, MIDI links grey-blue, envelopes rose, a plugin's own
// sources (Local) its board-like set.
inline constexpr uint32_t kModMacro[8] = {0xFFB454, 0xFF9E5A, 0xE8C066, 0xFFC98A, 0xF0A040, 0xFFD27A, 0xE89A5A, 0xFFBF66};
inline constexpr uint32_t kModCtl[4] = {0x5FD6A4, 0x7FE0B8, 0x4CC79A, 0x9BE8C9};
inline constexpr uint32_t kModMidi = 0xB8C2D0, kModEnv = 0xFF8FA3;
// K-598: the second colours of the plugin families (familyPartner picks one and fits it to the theme).
inline constexpr uint32_t kPartnerWarm = 0xFFE08A, kPartnerCool = 0xA9DDFF, kPartnerPurple = 0xE583F7,
                          kPartnerWarmLight = 0xE8A200, kPartnerCoolLight = 0x3C96F0;  // (deeper hues for light faces: a pale one turns grey)
}  // namespace role

// GSF G2 (K-530): the plugin families, one theme role each: a plugin's accent (its wordmark tile, section bars,
// selected tabs, arcs) is its family's role, deepened on light faces by the standard rule (lit). The table is the
// one tools/wordmarks/plugins.py draws the tiles from (test_gsf_g2_family holds the two together).
enum class Family : uint8_t { None, Synth, Sample, Space, Dynamics, Tone, Voice, Structure };
inline constexpr int kFamilies = 8;  // (with None)
struct FamilyRole {
  Family family;
  const char* id;      // "tone" (the wordmark table's key, and the GSF name)
  uint32_t rrggbb;     // the colour on dark faces
  const char* role;    // the tool role it shares ("kMute")
  const char* what;    // "Filters, EQ, drive"
};
// The role of a family (None: an empty row, colour 0).
const FamilyRole& familyRole(Family f);
// The family whose colour is `rrggbb` exactly (None when no family has it).
Family familyFromColour(uint32_t rrggbb);
// The family's accent for the current palette (lit: deepened on light faces); None: the palette's hot accent.
ImU32 familyAccent(Family f, float alpha = 1.0f);
// K-598: the family's one second colour, for two things that share a graph or a list: another hue, at least 3:1 on
// every field and card, and a clear step lighter or darker than the accent, so that it is told apart without seeing
// the hue. Never the only sign: another line style, a mark or a name goes with it.
ImU32 familyPartner(Family f, float alpha = 1.0f);

const Palette& pal();
// Menu / combo / tooltip panel colour for a palette (ImGuiCol_PopupBg).
ImU32 popupBg(const Palette& p);
// Temporarily replaces the palette (plugin editor skins); pops restore it. Nestable.
void pushPalette(const Palette& p);
void popPalette();
// K-395: clears any stray pushed palettes back to the canonical base palette (frame boundary guard).
void resetPaletteStack();
// K-395: monotonic counter incremented whenever apply() changes the theme / palette.
uint64_t generation();
// K-395: applies the current canonical base palette's ImGui style to the active ImGui context.
void applyImGuiStyle();
void apply(bool dark);  // sets ImGui style + palette (with the current tweaks)
bool isDark();
// K-475 A3: the high-contrast palettes (Settings > Appearance > Theme > High contrast, dark or light
// variant). They meet WCAG 2.2: every text role 7:1 on every surface, every line and state role 3:1;
// the person's colour tweaks are not applied to them (they would undo the guarantee).
void setHighContrast(bool high);  // re-applies the current theme
void setHighContrastQuiet(bool high);  // only notes it (the next apply uses it)
bool isHighContrast();

// J-55: user adjustments on top of the dark / light palette (Settings > Theme).
// Colour overrides are 0xRRGGBB, kKeep = the theme's own role colour.
struct Tweaks {
  static constexpr uint32_t kKeep = 0xFFFFFFFFu;
  uint32_t accent = kKeep;    // selection, focus, value arcs
  uint32_t hot = kKeep;       // lit glyphs, active toggles, tab marks
  uint32_t led = kKeep;       // LEDs (mute / select lamps, effect enable)
  uint32_t playhead = kKeep;  // song position line
  float contrast = 0.0f;      // -1 .. 1: text and lines against the panels
  float brightness = 0.0f;    // -1 .. 1: panels and fields lighter / darker; -1 = pitch black (K-177)
  bool whiteText = false;     // K-177: pure white text and glyphs on dark faces
  // K-104: the panels' tint (hue turn, -1 .. 1 = -180 .. 180 degrees; saturation -1 grey .. 1 coloured)
  // and the step sequencer's two off colours (kKeep = the theme's).
  float hue = 0.0f;
  float saturation = 0.0f;
  uint32_t stepEven = kKeep;
  uint32_t stepOdd = kKeep;
  bool operator==(const Tweaks& o) const {
    return accent == o.accent && hot == o.hot && led == o.led && playhead == o.playhead && contrast == o.contrast &&
           brightness == o.brightness && whiteText == o.whiteText && hue == o.hue && saturation == o.saturation &&
           stepEven == o.stepEven && stepOdd == o.stepOdd;
  }
  bool operator!=(const Tweaks& o) const { return !(*this == o); }
};
// Stores the tweaks and re-applies the current theme with them.
void setTweaks(const Tweaks& t);
// Applies mode and tweaks in one step (no intermediate apply with mixed mode/tweaks).
void applyWithTweaks(bool dark, const Tweaks& t);
const Tweaks& tweaks();
// The dark / light base palette with `t` applied (no global state touched).
Palette makePalette(bool dark, const Tweaks& t);
// K-475 A3: the same, or the high-contrast variant when `high` (tweaks then ignored).
Palette makePalette(bool dark, const Tweaks& t, bool high);
// K-177: the current theme's dark faces: pal() when its faces are dark, else the dark palette
// with the same tweaks. For parts that stay dark in both modes (plugin window bars, wrapper
// strips), so they still follow brightness, contrast, white text and the role colours.
const Palette& darkFaces();
// K-177: how far a brightness setting moves the panels: > 0 toward white (at most 0.22 of the
// way), < 0 toward the near-black faces (gentle near 0, 1 = pitch black at -1).
float brightnessAmount(float brightness);
// WCAG contrast ratio of two opaque colours (1 .. 21).
float contrastRatio(ImU32 a, ImU32 b);
// K-626, a role: the cap of a flat knob on a panel, or on a selected strip's lighter face. Both stand out from what they
// stand on by at least kKnobCapContrast, in every palette.
inline constexpr float kKnobCapContrast = 1.18f;
ImU32 selectedStrip(const Palette& p);  // the face of a selected mixer strip
struct KnobSeat {  // what a flat knob stands on: a strip or card, a selected strip, or a face of its own
  bool selected = false;
  ImU32 ground = 0;
  KnobSeat(bool sel = false, ImU32 face = 0) : selected(sel), ground(face) {}
};
ImU32 knobGround(const Palette& p, const KnobSeat& seat);
// The disc: on a face of its own it is as on a strip where that stands out, else as on the other strip, else a step away.
ImU32 knobCap(const Palette& p, const KnobSeat& seat);
// Pointed at or dragged: a step toward the text's colour; in Light a disc paler than its face goes toward white instead
// (darker, it would sink into the face); one that is white already goes darker than the face.
ImU32 knobCapHot(const Palette& p, const KnobSeat& seat);
// The label colour on a primary (filled, lit) face: black or white, whichever reads better by WCAG
// contrast (the Light theme's orange takes black: 6.0:1 where white gives 3.5:1). Every primary face
// (PrimaryButton, the control styles' primary, a notice's primary action) takes its text from here.
ImU32 primaryFaceText(ImU32 face);
// A primary face in a state (0 rest, 1 hovered, 2 held): hovered and held move the lit colour away from
// its label (lighter under black text, darker under white), so the label reads at least as well as at rest.
ImU32 primaryFace(ImU32 hot, int state);

ImU32 withAlpha(ImU32 c, float a);
ImU32 mix(ImU32 a, ImU32 b, float t);
ImU32 rgb(uint32_t rrggbb, float alpha = 1.0f);
ImVec4 vec(ImU32 c);
// A role colour (lit glyph, tool colour, LED) as it should be drawn on the
// current theme's faces: unchanged on dark slate, deepened on the light variant.
ImU32 lit(ImU32 role);
ImU32 litRole(uint32_t rrggbb, float alpha = 1.0f);
// GSF G2b: the piano roll's chord-tone shading (harmony track), defined by contrast against the grid well in both
// themes: the row fill a visible step from the grid (1.25:1, the root row 1.6:1, as composited), the mark at the
// chord's start a 3:1 graphic.
ImU32 chordToneFill(bool root);
ImU32 chordToneMark(bool root);
// A user content colour (channel / track / insert colour) as drawn on chrome:
// unchanged on dark slate; on the light variant neutral dark greys (the
// default "no colour" tracks and inserts) are lifted so headers don't read heavy.
ImU32 content(uint32_t rrggbb, float alpha = 1.0f);
// Readable text colour (ink/paper) on a given background.
ImU32 contrastText(ImU32 bg);
// K-491: `col` moved toward paper or ink (whichever reads better on `bg`) only as far as needed for
// a WCAG contrast of `ratio` against the opaque `bg`.
ImU32 readableOn(ImU32 col, ImU32 bg, float ratio = 4.5f);
// K-492: `col` readable on every one of `faces` (a label whose face varies: rest, hover, held, a layout style's own):
// moved toward white or black, whichever reads better on the worst of them, only as far as it must.
ImU32 readableOnEach(ImU32 col, std::initializer_list<ImU32> faces, float ratio = 4.5f);
// K-492: a colour an editor draws its disabled words in, named for this frame (a few at most; forgotten on the next):
// the Light text pass and the ink audit keep such words quiet (3:1 on their face), as the theme's faint colour.
void quietInk(ImU32 col);
bool isQuietInk(ImU32 col);
int quietInks(ImU32* out, int max);  // this frame's, for a report

// K-491: the one law for flat bar buttons (toolbars, card buttons, filter chips). An Action never looks
// on; a Toggle shows on (K-542: the soft accent tint with the label in the accent, a neutral edge, no
// underline) and off (a plain face, its label at full strength: off is not disabled); a Primary (a bar's main action) is a lighter raised face with a
// strong edge, never the lit colour. Every enabled label reads at WCAG AA (4.5:1) on its face in
// every state; a disabled one is drawn faint on a flat face (and never reacts).
enum class ButtonKind { Action, Toggle, Primary };
struct ButtonLook {
  ImU32 face, edge, text;
  float edgeW;
  bool underline;  // K-542: always false now (the old toggle-on mark along the bottom); kept for the callers
};
// G2b / HUNT-1119: a disabled label's colour on `face`: halfway from the enabled ink to the face, a clear step quieter
// than an enabled label (disabled text is exempt from AA; never textFaint, which G2b keeps at AA).
ImU32 disabledInk(const Palette& p, ImU32 face);
ButtonLook buttonLook(const Palette& p, ButtonKind kind, bool on, bool hovered, bool held, bool disabled = false);
// K-542 (user 2026-12-17): one button style everywhere. No lit box, no coloured underline, no lit border.
// A choice row (one of N) is one track (trackFill, a hairline trackEdge on light faces) with its segments inset
// 2 px; the chosen segment is filled with the accent at a soft tint and its label is in the accent (lightened on
// dark faces, darkened on light ones, AA on the tint); the others are textDim (text when hovered) on the track,
// with a quiet lift on hover. An on/off switch (or an icon toggle) has the same tinted face when on and a plain
// raised face when off, a neutral hairline edge either way; off is not disabled (its label stays at full
// strength). `accent` 0 = the theme's lit colour (hot); a section's own colour tints that section's controls.
// Every enabled label reads at WCAG AA (4.5:1) on its face; disabled ones are faint on a flat face.
struct FaceLook {
  ImU32 face;  // the fill; 0 = none (a segment at rest shows its track)
  ImU32 edge;  // a neutral hairline (0 = none: segments inside a track have no edge)
  ImU32 text;  // the label (or the glyph of an icon toggle)
  ImU32 ring = 0;  // high contrast only: what is lit has a 2 px line in the accent, so it differs by more than its colour
};
ImU32 trackFill(const Palette& p);
ImU32 trackEdge(const Palette& p);  // 0 on dark faces (high contrast: a line on both)
ImU32 onTint(const Palette& p, ImU32 accent, ImU32 under);  // the chosen face: `accent` softly over `under`
ImU32 shownTab(const Palette& p);     // the shown tab of a row of tabs: the lit buttons' tint, no bar beside it
ImU32 shownTabInk(const Palette& p);  // ... and its label
ImU32 accentInk(const Palette& p, ImU32 accent, std::initializer_list<ImU32> faces);  // the accent as a label, AA on each face
FaceLook segmentLook(const Palette& p, bool on, bool hovered, bool held, bool disabled = false, ImU32 accent = 0);
FaceLook switchLook(const Palette& p, bool on, bool hovered, bool held, bool disabled = false, ImU32 accent = 0);
// K-536 (user 2026-12-23): a value field on `ground`: the colour of its level (weaker than a chosen segment, a step
// stronger while pointed at or dragged; half as strong when the setting does not apply now) and its two text colours, the
// same in every field: a quiet name, a plain value. Both read at 4.5:1 on the ground and on the level.
struct BarLook { ImU32 fill, name, value; };
BarLook barLook(const Palette& p, ImU32 ground, ImU32 accent, bool hovered, bool held, bool quiet, ImU32 rest = 0);  // `rest`: the field's ground while not pointed at (0: `ground`)
// K-628: one family of button faces, flat, with one hairline: a push or on/off button, and a window's main action.
FaceLook buttonLook(const Palette& p, bool on, bool hovered, bool held, bool disabled = false, ImU32 accent = 0);
FaceLook mainLook(const Palette& p, bool hovered, bool held, bool disabled, ImU32 accent = 0);
// K-177: a decorative idle tint (browser kind colours, folder glyphs, idle tool glyphs): the
// role colour as lit() draws it, or the text colour when the white text option is on.
ImU32 tint(ImU32 role);
// K-475 (K-477 H2 review): the piano roll's chord-tone rows. Their wash (the snap role at 10%, 20% on the root) is
// decoration; each row also gets a solid mark at the chord's left edge in this colour, at least 3:1 on every row
// background the roll draws (the well, a black key's row, an out-of-scale row). `faces` receives those backgrounds
// (3) when not null.
ImU32 chordToneMark(const Palette& p, ImU32* faces = nullptr);
// The wash as the roll draws it on the plain well (for the contrast table).
ImU32 chordToneWash(const Palette& p, bool root);
ImU32 tintRole(uint32_t rrggbb, float alpha = 1.0f);
// K-177: the content colour (waveform, notes, curve) of a clip / block in colour `base`.
// muted: drawn quieter.
ImU32 clipInk(ImU32 base, bool muted = false);

// K-177 dev and tests: drawing code notes the colour it used for a named element ("topbar",
// "folder", "wave", ...); devUsed() reads it back (0 = not drawn). Cheap; no allocation.
void devNote(const char* element, ImU32 c);
ImU32 devUsed(const char* element);
// One line "key=#RRGGBB ..." with the palette roles and every noted element.
void devDump(char* out, int outSize);

// Optional provider of rasterised marks (white, true transparent holes) at an
// exact pixel size, installed by main.cpp once the GL context exists. Without
// it the mark is drawn as vectors (holes painted with `bg`).
using MarkTextureFn = ImTextureID (*)(int pixels);
void setMarkTextureProvider(MarkTextureFn fn);
// The Tile mark (guide §05), size = edge length in px. `bg` is the colour
// behind the mark (only used by the vector fallback). opacity per guide §04.
void drawMark(ImDrawList* dl, ImVec2 pos, float size, ImU32 fg, ImU32 bg, float opacity = 1.0f);
// Horizontal lockup (guide §01, master SVG proportions): mark + "gridline" set
// in Inter Bold, height = mark size. Returns width used. Pass the Inter Bold font.
float drawLockup(ImDrawList* dl, ImVec2 pos, float height, ImU32 fg, ImU32 bg, ImFont* font, float opacity = 1.0f);
float lockupWidth(float height, ImFont* font);

// K-545 (dev): told of every text cut to its width from now on (combofit's "cut" rows).
void watchCutTexts(void (*seen)(const char* text, float width, float need));
// Text that never spills: drawn clipped to maxW with a trailing ellipsis.
void textEllipsis(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, float maxW, ImU32 col, const char* text);
// K-112: centring by the font's real metrics. textTop: the pen's y that puts the band from the capital
// height to the baseline in the middle of a box (top, h): every label in a row shares one baseline,
// whatever its letters. inkX: the ink's left and right edges of `text` from the pen (side bearings
// left out). centreText draws `text` centred both ways in [a, b] (ellipsized to fit).
float textTop(ImFont* font, float size, float top, float h);
// The baseline (screen px) of text drawn with its line top at `lineTop`: where the capitals stand (K-544 row checks).
float baselineOf(ImFont* font, float size, float lineTop);
void inkX(ImFont* font, float size, const char* text, float* x0, float* x1);
void centreText(ImDrawList* dl, ImFont* font, float size, ImVec2 a, ImVec2 b, ImU32 col, const char* text);
// Ellipsised copy of `text` that fits maxW at the current font.
const char* fitText(const char* text, float maxW);
// fitText with the font and the pixel size given: exactly the string textEllipsis draws for these arguments (a caller
// that both draws and reports a cut fits once and uses the one string for both).
std::string fitTextAt(ImFont* font, float size, const char* text, float maxW);
// Same with the ellipsis in the middle (paths: the start and the end stay).
const char* fitTextMiddle(const char* text, float maxW);

// K-112c: the face numbers are set in (rulers, readouts): the monospaced one.
ImFont* numFont(const App& a);

}  // namespace gl::theme
