// Gridline - the clip grid (the Pads view's, and Clips' kept code: K-112 phase C). See ClipGridView.h.
#include "PluginIcons.h"
#include "NameFit.h"
#include "ClipGridView.h"
#include "SessionRecord.h"
#include "ClipGridShared.h"
#include "PadsView.h"
#include "AutomationEditor.h"
#include "LiveGrid.h"
#include "PixelGrid.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <set>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/EffectSlots.h"
#include "../core/I18n.h"
#include "../core/LayoutHomes.h"
#include "../core/LayoutShell.h"
#include "../core/MenuOps.h"
#include "../core/MenuParity.h"
#include "../core/Params.h"
#include "../core/PluginInfo.h"
#include "../core/RemoteFs.h"
#include "../core/Arrangements.h"
#include "../core/ClipsMeter.h"
#include "../core/ClipLoop.h"
#include "../core/ClipWindow.h"
#include "../core/TrackModes.h"
#include "../core/MixerHide.h"
#include "../core/TrackOrder.h"
#include "../engine/Chop.h"
#include "../engine/ClipOps.h"
#include "../engine/Dsp.h"
#include "MenuParityUi.h"
#include "../packs/PacksUi.h"
#include "App.h"
#include "AudioRecordUi.h"
#include "BrowserUi.h"
#include "ClipEditor.h"
#include "CollabUi.h"
#include "ContextMenus.h"
#include "CursorAnchor.h"
#include "DeviceViews.h"
#include "HostedUi.h"
#include "Keys.h"
#include "HostedBodies.h"
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "MixerMeters.h"
#include "PluginUI.h"
#include "Theme.h"
#include "TrackModeUi.h"
#include "MixerHideUi.h"
#include "Widgets.h"
#include "Windows.h"
#include "RenderSheetUi.h"
#include "HarmonyUi.h"
#include "SystemMenu.h"
#include "../core/Harmony.h"
#include "../core/ClampSafe.h"

namespace gl::livelook {

using theme::pal;

void leftFrame() {
  GImGui->ConfigNavEnableTabbing = true;  // (C44-03: tabbing as before outside Clips)
}

TrackFocus gFocus;


namespace {
void ensureNoteChannel(App& a, int t);
std::vector<ObjectId> trackChannels(const Song& s, int t);
void focusTrack(App& a, int t);
void foldedSelection(App& a, int g, bool grid);
void clearGridSel();
}  // namespace

void selectReturn(App& a, ObjectId mixer) {
  a.selMixer = mixer;
  a.playlist.trackSel.clear();  // as Main (N50-10): the return is the chosen track now
  a.playlist.selected.clear();
  trackChosen();  // 0.7.8: its chain in the detail spot
}

const char* gridName(LaunchGrid g) {
  // grid-1118: and whole bars (the 4 beats grid reads as 1 Bar, as before: the default in 4/4)
  static const char* const kNames[] = {i18n::N_("None"),   "1/16", "1/8", "1/4", "1/2", i18n::N_("1 Bar"), i18n::N_("Clip"), i18n::N_("1 Bar"),
                                       i18n::N_("2 Bars"), i18n::N_("4 Bars"), i18n::N_("8 Bars"), "1/32", "1/16T", "1/8T", "1/4T", "1/2T"};
  static_assert(sizeof kNames / sizeof kNames[0] == static_cast<size_t>(LaunchGrid::Count), "a name per launch grid");
  const int i = static_cast<int>(g);
  return i >= 0 && i < static_cast<int>(LaunchGrid::Count) ? i18n::tr(kNames[i]) : "?";
}

bool gridItems(LaunchGrid cur, LaunchGrid& picked, bool combo) {
  // grid-1118: Clips' launch grids, the coarsest first (the 4 beats grid is ticked as 1 Bar; picking 1 Bar
  // sets the bar grid, which follows the meter). `combo`: Selectables (a combo), else MenuItems.
  // grid2-1118: and 1/32 and the triplet grids (1/2T ... 1/16T).
  static const LaunchGrid kOrder[] = {LaunchGrid::Now,     LaunchGrid::EightBars, LaunchGrid::FourBars, LaunchGrid::TwoBars,    LaunchGrid::Bar,
                                      LaunchGrid::TwoBeats, LaunchGrid::Beat,     LaunchGrid::HalfBeat, LaunchGrid::Step,       LaunchGrid::ThirtySecond,
                                      LaunchGrid::HalfT,    LaunchGrid::QuarterT, LaunchGrid::EighthT,  LaunchGrid::SixteenthT};
  bool got = false;
  for (LaunchGrid g : kOrder) {
    const bool on = cur == g || (g == LaunchGrid::Bar && cur == LaunchGrid::FourBeats);
    if (combo ? ImGui::Selectable(gridName(g), on) : ImGui::MenuItem(gridName(g), nullptr, on)) {
      picked = g;
      got = true;
    }
  }
  if (cur == LaunchGrid::ClipLength) {  // set in another layout: shown, and kept until another is picked
    if (combo) {
      ImGui::Selectable(gridName(cur), true);
    } else {
      ImGui::MenuItem(gridName(cur), nullptr, true);
    }
  }
  return got;
}

void selectMain(App& a) {
  // N49-09: Main is selected and its devices show: the Master chain window (820 x 300, centred, in Clips).
  const Song& s = a.doc.song();
  if (s.mixer.empty()) return;
  a.selMixer = s.mixer[0].id;
  a.showMaster = true;
  a.playlist.trackSel.clear();  // N50-10: Main is the selected track now (no track title stays outlined)
  a.playlist.selected.clear();
  a.focusWindow = "Master chain";
  trackChosen();  // 0.7.8: the detail spot shows the device view (Main's chain docks there)
}

bool drawMode(const App& a) { return (a.editFocus == App::EditFocus::Piano ? a.piano.tool : a.playlist.tool) == Tool::Draw; }

// ------------------------------------------------------------ main view ----

bool gridView(const App& a) { return a.showLivePads && !a.showPlaylist; }

void showView(App& a, bool grid) {
  a.showLivePads = grid;
  a.showPlaylist = !grid;
  a.focusWindow = grid ? "Live pads" : "Playlist";
}

namespace {
void selectClipChannel(App& a, const Clip& c);  // (with the clip grid, below)
// The channels a track plays, in order: an instrument track's own, else those its pattern clips play
// (an audio track's are its clips' sources, which are not shown as its devices: none).
std::vector<ObjectId> trackChannels(const Song& s, int t) {
  if (const Channel* c = trackmodes::linkedChannel(s, t)) return {c->id};
  std::vector<ObjectId> v;
  if (trackmodes::modeOf(s, t) == TrackMode::Audio) return v;
  for (const Clip& c : s.playlist) {
    if (c.track != t || c.kind != ClipKind::Pattern) continue;
    const Pattern* p = s.pattern(c.pattern);
    if (!p) continue;
    auto take = [&](ObjectId id) {
      if (s.channel(id) && std::find(v.begin(), v.end(), id) == v.end()) v.push_back(id);
    };
    for (const auto& [ch, n] : p->notes)
      if (!n.empty()) take(ch);
    for (const auto& [ch, st] : p->steps)
      if (std::any_of(st.begin(), st.end(), [](uint8_t x) { return x != 0; })) take(ch);
  }
  return v;
}
// A track chosen (its title, its header or one of its slots): the device band shows its devices.
// Checkpoint 52 (N51-11): a group folded with its hidden track selected selects the group (the device
// band then shows the group's chain, not a track out of sight).
void foldedSelection(App& a, int g, bool grid) {
  const Song& s = a.doc.song();
  if (g < 0 || g >= static_cast<int>(s.tracks.size())) return;
  if (!(grid ? s.tracks[static_cast<size_t>(g)].gridFolded : s.tracks[static_cast<size_t>(g)].folded)) return;
  const int gs = s.tracks[static_cast<size_t>(g)].groupSize;
  const int cur = selectedTrack(a);
  bool hidden = cur > g && cur <= g + gs;
  for (int t : a.playlist.trackSel) hidden = hidden || (t > g && t <= g + gs);
  if (!hidden) return;
  a.playlist.trackSel = {g};
  clearGridSel();
  focusTrack(a, g);
}
void focusTrack(App& a, int t) {
  const std::vector<ObjectId> chans = trackChannels(a.doc.song(), t);
  if (!chans.empty()) {
    if (std::find(chans.begin(), chans.end(), a.selChannel) == chans.end()) a.selectChannel(chans.front());
    gFocus = {};
    return;
  }
  gFocus = {t, a.selChannel};
}
}  // namespace

namespace {
// 0.7.8: the detail view (the clip view or the device view in one spot). gDetailWant: a clip (1) or a
// track (2) chosen by a click, applied once the button is up and no menu is open (the click that
// selects also starts a drag, and the swap rebuilds the dock); gDetailFocus: the keys go with it.
int gDetailWant = 0;
bool gDetailFocus = false;
}  // namespace
int gDetailFocusFrames = 0;  // frames left for the shown view's window to take the keys
namespace {
int gDetailKeysFrame = -100;  // the frame they were handed over (the grid does not take them back just after)
}  // namespace

int tileSizeSetting(const App& a) {
  const int v = static_cast<int>(std::lround(a.settings.getNumber("clips.tileSize")));
  return v >= livegrid::kTilesCompact && v < livegrid::kTileSizes ? v : static_cast<int>(livegrid::kTilesNormal);
}
void trackChosen() { gDetailWant = 2, gDetailFocus = false; }
void clipChosen(bool focus) { gDetailWant = 1, gDetailFocus = gDetailFocus || focus; }

// -------------------------------------------------------- track headers ----

namespace {

// K-383: Clips' track meters (core/ClipsMeter.h): each mixer track's post-fader peak on a top weighted
// 0 to -60 dB scale, green to -6 dB, yellow to 0 dB, red at and over 0 dBFS, with the Clips ballistics
// (instant rise, a 20 dB/s fall, a short held peak line). The strips, the headers and the device
// chain's Out draw this one. One state per key, run once a frame whoever draws it.
struct ClipsMeterState {
  LevelMeter m = clipsmeter::makeMeter();
  int frame = -1;
};

const LevelMeter& clipsMeterRun(uint64_t key, float peakL, float peakR) {
  static std::map<uint64_t, ClipsMeterState> states;
  if (states.size() > 4096) states.clear();  // deleted tracks never pile up
  ClipsMeterState& st = states[key];
  const int frame = ImGui::GetFrameCount();
  if (st.frame != frame) {
    st.m.update(peakL, peakR, ImGui::GetIO().DeltaTime);
    st.frame = frame;
  }
  return st.m;
}

// C44-25: a track's solo is its own mixer track's solo, so the activators (the tracks' mutes) keep
// their states; a track with no mixer track of its own falls back to muting the others.
const MixerTrack* soloMixer(const Song& s, int track) {
  const MixerTrack* mx = trackmodes::playedMixer(s, track);
  return mx && !s.mixer.empty() && mx->id != s.mixer[0].id ? mx : nullptr;
}

bool soloed(const Song& s, int track) {
  if (const MixerTrack* mx = track >= 0 && track < static_cast<int>(s.tracks.size()) ? soloMixer(s, track) : nullptr) return mx->solo;
  if (track < 0 || track >= static_cast<int>(s.tracks.size()) || s.tracks[static_cast<size_t>(track)].muted || s.tracks.size() < 2) return false;
  for (size_t k = 0; k < s.tracks.size(); ++k)
    if (static_cast<int>(k) != track && !s.tracks[k].muted) return false;
  return true;
}

// The volume (or pan) drag of a header's cell (the linked mixer track's fader or pan).
struct VolDrag {
  ObjectId mixer = kNoId;
  double start = 0;
  float y0 = 0;
  bool pan = false;
} gVol;

}  // namespace

namespace {
// K-112c (round 30): Main's title is the brightest block and a return's a light grey, as the dark refs'
// headers and strips (357, 280). K-452: in a light theme they are a step darker than the panel (they were
// the text colour there: a black slab), so Light never shows a dark block; the text on them stays readable.
// clips-audit (L2): in Dark too a step lighter than the panel, not the text colour (a near-white slab, the
// brightest thing on screen, read as a selection); Main stays a step brighter than a return.
ImU32 mainFill() {
  const auto& P = pal();
  return P.dark ? theme::mix(P.surface700, P.text, 0.18f) : theme::mix(P.surface700, P.text, 0.24f);  // (light text on it: 4.5:1 and more)
}
ImU32 returnFill() {
  const auto& P = pal();
  return P.dark ? theme::mix(P.surface700, P.text, 0.10f) : theme::mix(P.surface700, P.text, 0.12f);
}
char returnLetter(const Song& s, int mixerIndex);

}  // namespace

namespace {
// Returns: mixer tracks an aux send reaches (not the master, not a bus fed by outputs), in mixer order.
// K-112c (C47): a bus (the demo's Drum Bus) is where its members' outputs go, not a return.
std::vector<size_t> returnTracks(const Song& s) { return trackmodes::returnTracks(s); }
// GitHub #58: the returns the session view shows a column and a strip for (hidden ones left out;
// each keeps its letter, so the send knobs still name it).
std::vector<size_t> shownReturns(const Song& s) {
  std::vector<size_t> out;
  for (size_t r : trackmodes::returnTracks(s))
    if (!mixhide::trackHidden(s, r)) out.push_back(r);
  return out;
}

// C47: View > Return tracks off folds their strips, titles and rows away (the sends stay on the tracks).
bool returnsShown(const App& a) { return a.settings.getBool("clips.returnTracks"); }
// A return's letter (A, B, ... by its place among the returns), or 0.
char returnLetter(const Song& s, int mixerIndex) {
  const std::vector<size_t> r = returnTracks(s);
  for (size_t i = 0; i < r.size() && i < 26; ++i)
    if (static_cast<int>(r[i]) == mixerIndex) return static_cast<char>('A' + i);
  return 0;
}
}  // namespace

// GitHub #58: "N hidden" at the right end of Main's title while some mixer strips are hidden; a click
// lists them (and Show all). Drawn after the title, whose button lets it take the hover.
static void hiddenChip(App& a, ImDrawList* dl, float x0, float x1, float y0, float h) {
  const std::string hl = mixhideui::hiddenLabel(a.doc.song());
  if (hl.empty()) return;
  const auto& P = pal();
  const float fs = theme::kFontLabel;
  const float tw = std::ceil(a.fontRegular->CalcTextSizeA(fs, 1e9f, 0, hl.c_str()).x);
  const float cw = tw + 10, cx1 = x1 - 3, cx0 = std::max(x0 + 2, cx1 - cw);
  const ImVec2 q0(cx0, y0 + 2), q1(cx1, y0 + h - 2);
  ImGui::SetCursorScreenPos(q0);
  const bool click = ImGui::InvisibleButton("##hiddenchip", ImVec2(std::max(1.0f, q1.x - q0.x), std::max(1.0f, q1.y - q0.y)));
  const bool hov = ImGui::IsItemHovered();
  devMenuItem("mixer hidden"), devNoteRect("mixhidden");
  dl->AddRectFilled(q0, q1, hov ? theme::withAlpha(P.ink, 0.45f) : theme::withAlpha(P.ink, 0.28f), 0.0f);
  theme::textEllipsis(dl, a.fontRegular, fs, ImVec2(q0.x + 5, theme::textTop(a.fontRegular, fs, q0.y, q1.y - q0.y)), q1.x - q0.x - 8,
                      theme::contrastText(mainFill()), hl.c_str());
  ui::Hint("Tracks hidden from the mixer (they still play): click to show them");
  if (click) ImGui::OpenPopup("##clipshidden");
  if (ImGui::BeginPopup("##clipshidden")) {
    mixhideui::hiddenMenu(a);
    ImGui::EndPopup();
  }
}

bool clickHeader(App& a, int track, HeaderPart part, bool right) {
  const Song& s = a.doc.song();
  if (track < 0 || track >= static_cast<int>(s.tracks.size())) return false;
  switch (part) {
    case HeaderPart::Io:
      return true;  // checkpoint 55: the In/Out column acted on the click itself
    case HeaderPart::Fold:
      if (right) return false;
      a.doc.editPlaylistTrack(track, s.tracks[static_cast<size_t>(track)].folded ? "unfold group" : "fold group", [](PlaylistTrack& t) { t.folded = !t.folded; });
      foldedSelection(a, track, false);
      return true;
    case HeaderPart::Activator:
      if (!right) {
        if (trackmodes::isGroupTrack(s, track)) {  // checkpoint 52 (N51-02): a group's activator silences all it plays
          const bool to = !s.tracks[static_cast<size_t>(track)].muted;
          a.doc.editSong(to ? "deactivate group" : "activate group", [track, to](Song& x) {
            PlaylistTrack& g = x.tracks[static_cast<size_t>(track)];
            g.muted = to;
            if (MixerTrack* m = x.mixerTrack(g.mixer)) m->muted = to;
          });
          return true;
        }
        a.doc.editPlaylistTrack(track, "mute playlist track", [](PlaylistTrack& t) { t.muted = !t.muted; });
        return true;
      }
      [[fallthrough]];  // right-click: solo, as Studio's switch
    case HeaderPart::Solo: {
      if (const MixerTrack* mx = soloMixer(s, track)) {
        ops::soloMixerTrack(a.doc, mx->id);
        return true;
      }
      const bool solo = soloed(s, track);
      a.doc.editSong(solo ? "unsolo playlist track" : "solo playlist track", [track, solo](Song& x) {
        for (size_t k = 0; k < x.tracks.size(); ++k) x.tracks[k].muted = solo ? false : static_cast<int>(k) != track;
      });
      return true;
    }
    case HeaderPart::Arm: {
      // N49-15: arming is exclusive for every track, MIDI and audio alike (Cmd keeps the others), as
      // the reference's Exclusive Arm.
      const ImGuiIO& io = ImGui::GetIO();
      const bool exclusive = !(io.KeySuper || io.KeyCtrl);
      auto otherAudioArmed = [&] {
        for (int i = 0; i < static_cast<int>(s.tracks.size()); ++i)
          if (i != track && trackmodes::modeOf(s, i) == TrackMode::Audio)
            if (const MixerTrack* m = trackmodes::linkedMixer(s, i); m && m->armed) return true;
        return false;
      };
      auto disarmOthers = [track](Song& x) {
        for (int i = 0; i < static_cast<int>(x.tracks.size()); ++i)
          if (i != track && trackmodes::modeOf(x, i) == TrackMode::Audio)
            if (const MixerTrack* m = trackmodes::linkedMixer(x, i); m && m->armed) trackmodes::setArmed(x, i, false);
      };
      if (trackmodes::modeOf(s, track) != TrackMode::Audio) {  // N47-10: a MIDI track's arm
        const bool on = !midiArmedByHand(track);
        toggleMidiArm(a, track, exclusive);
        if (on && exclusive && otherAudioArmed()) a.doc.editSong("disarm track", disarmOthers);
        return true;
      }
      const MixerTrack* mx = trackmodes::linkedMixer(s, track);
      const bool to = !(mx && mx->armed);
      a.doc.editSong(to ? "arm track" : "disarm track", [track, to, exclusive, disarmOthers](Song& x) {
        if (to && exclusive) disarmOthers(x);
        trackmodes::setArmed(x, track, to);
      });
      if (to && exclusive) gMidiArmed.clear();
      return true;
    }
    case HeaderPart::Volume:
      if (right) return false;
      if (const MixerTrack* mx = trackmodes::playedMixer(s, track)) {
        gVol.mixer = mx->id;
        gVol.start = mx->volume;
        gVol.y0 = ImGui::GetIO().MousePos.y;
      }
      return true;
    case HeaderPart::Pan:
      if (const MixerTrack* mx = trackmodes::playedMixer(s, track)) {
        if (right || ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeySuper) {  // back to the centre
          a.doc.setParam(mixerParam(mx->id, MixerParam::Pan), 0.0, false);
          return true;
        }
        gVol.mixer = mx->id;
        gVol.start = mx->pan;
        gVol.y0 = ImGui::GetIO().MousePos.y;
        gVol.pan = true;
      }
      return true;
    case HeaderPart::BackToArrangement:
      a.engine.backToArrangement(track);  // grid-1118: this track plays its arrangement clips again
      return true;
    default: return false;
  }
}

const char* headerHint(HeaderPart part) {
  switch (part) {
    case HeaderPart::Fold: return i18n::tr("Fold: shows or hides the group's tracks");
    case HeaderPart::Activator: return i18n::tr("Track on / off: click mutes or unmutes it, right-click solos it");
    case HeaderPart::Solo: return i18n::tr("Solo: only this track plays (click again for all)");
    case HeaderPart::Arm: return i18n::tr("Record arm: the track's mixer track records its input");
    case HeaderPart::Volume: return i18n::tr("Volume of the track's mixer track (dB): drag up or down, Shift for fine steps");
    case HeaderPart::Pan: return i18n::tr("Pan of the track's mixer track: drag up or down (Shift: fine), right-click centres it");
    case HeaderPart::BackToArrangement: return i18n::tr("Back to arrangement: the track stops its grid clip and plays the arrangement again");
    case HeaderPart::Name: return i18n::tr("Double-click the name to rename the track \xC2\xB7 right-click: track menu \xC2\xB7 drag to move it");
    default: return "";
  }
}

// ------------------------------------------------------------ device band ----

namespace {

// One device of the chain: the instrument (slot -1) or an insert of the mixer track.
struct Device {
  PluginTarget target;
  const PluginInfo* info = nullptr;
  std::string name, sub;
  bool enabled = true;
  int knobs = 0, cols = 0;
  float visW = 0;       // the compact view's width (DeviceViews), 0 without one
  bool hosted = false;  // an installed plugin: its own window, never redrawn here
  bool above = false;   // the picture spans the card's top, one row of knobs under it
  // 0.7.8: a sampler channel: its card holds the Audio clip window's band form (the chip row, or the
  // tab bar when the band is tall enough), as the window shows it everywhere else; no knobs.
  bool form = false;
  float formW = 0;  // the card's width (from the chain's)
  std::vector<devview::Main> mains;  // its main controls (DeviceViews); empty: its first parameters
};

// What the band remembers per device (by target key; moves keep it with the device).
struct BandUi {
  uint64_t selected = 0;        // the selected device (Delete removes it, P switches its A/B)
  std::set<uint64_t> folded;    // shown as a narrow strip
  std::set<uint64_t> shut;      // an installed plugin's parameter panel is folded away
  std::set<uint64_t> configuring;
  std::map<uint64_t, int> seen;  // Configure: the last touched parameter when it was last looked at
  uint64_t rowSel = 0;           // Configure: the selected panel entry (target key) ...
  int rowSelParam = -1;          // ... and its parameter (Delete removes it)
};
BandUi& bandUi() {
  static BandUi u;
  return u;
}

// After moveSlot(owner, from, to) the devices' memory follows them.
void followMove(ObjectId owner, int from, int to) {
  BandUi& u = bandUi();
  auto moved = [&](int sl) {
    if (sl == from) return to;
    if (from < to && sl > from && sl <= to) return sl - 1;
    if (from > to && sl >= to && sl < from) return sl + 1;
    return sl;
  };
  auto remap = [&](uint64_t k) {
    for (int sl = 0; sl < kMaxEffectSlots; ++sl)
      if (PluginTarget{owner, sl}.key() == k) return PluginTarget{owner, moved(sl)}.key();
    return k;
  };
  for (std::set<uint64_t>* s : {&u.folded, &u.shut, &u.configuring}) {
    std::set<uint64_t> n;
    for (uint64_t k : *s) n.insert(remap(k));
    *s = std::move(n);
  }
  u.selected = remap(u.selected);
  u.rowSel = remap(u.rowSel);
}

// A parameter name cut to fit under its knob (the whole name shows in the knob's tooltip and hint).
std::string fitText(ImFont* f, float fs, const std::string& name, float w) {
  if (f->CalcTextSizeA(fs, 1e9f, 0, name.c_str()).x <= w) return name;
  std::string s = name;
  while (s.size() > 1 && f->CalcTextSizeA(fs, 1e9f, 0, (s + "\xE2\x80\xA6").c_str()).x > w) {
    i18n::dropLastChar(s);  // a whole UTF-8 character
  }
  while (!s.empty() && s.back() == ' ') s.pop_back();
  return s + "\xE2\x80\xA6";
}

// The device's window: the floating one, as in Studio (the instrument and effect editors open there
// in Clips). A sampler's settings show in its card (the Audio clip window's band form) unless asked
// for in a window (`insWindow`).
bool inWindow(App& a, const BandPick& pick, const Device& d) {
  if (d.hosted) return pluginWindowShown(a, d.target);
  if (d.target.isChannel()) return (!d.form || pick.insWindow) && a.settingsChannel == d.target.owner;
  return a.fxEditor.first == d.target.owner && a.fxEditor.second == d.target.slot;
}
void toggleWindow(App& a, BandPick& pick, const Device& d) {
  if (d.hosted) {
    togglePluginWindow(a, d.target);
    return;
  }
  const bool shown = inWindow(a, pick, d);
  if (d.target.isChannel()) {
    if (d.form) pick.insWindow = !shown;
    a.settingsChannel = shown ? kNoId : d.target.owner;
    if (!shown) a.focusWindow = d.form ? "Audio clip" : "###channelsettings";
  } else {
    a.fxEditor = shown ? std::pair<ObjectId, int>{kNoId, -1} : std::pair<ObjectId, int>{d.target.owner, d.target.slot};
    if (!shown) a.focusWindow = "###fxeditor";
  }
}

// K-112: the band's device clipboard: an effect's whole state (its type, parameters and data).
PluginState devClip;

void copyDevice(App& a, const Device& d) {
  if (d.target.isChannel()) return;
  if (const PluginState* st = d.target.state(a.doc.song())) devClip = *st;
}

// A copied effect goes right after `d` (after the instrument: the first insert) on the same mixer
// track, through the first free insert, as one undo step.
void pasteDevice(App& a, const Device& d) {
  if (devClip.type.empty()) return;
  const Song& s = a.doc.song();
  ObjectId owner = d.target.owner;
  int after = d.target.slot;
  if (d.target.isChannel()) {
    const Channel* c = s.channel(d.target.owner);
    if (!c || c->mixerTrack == kNoId) return;
    owner = c->mixerTrack;
    after = -1;
  }
  const MixerTrack* mt = s.mixerTrack(owner);
  if (!mt) return;
  const int freeSlot = fxslots::firstFree(*mt, true);  // K-525: a full track grows (up to 50)
  if (freeSlot < 0) {
    a.notify(i18n::tr("No free insert on this mixer track for the pasted effect"), true);
    return;
  }
  const int to = freeSlot > after ? after + 1 : after;  // (erase-then-insert: past a freed earlier slot, one less)
  const PluginState copy = devClip;
  a.doc.beginGroup("paste effect");
  if (a.doc.setSlotPlugin(owner, freeSlot, copy.type)) {
    setPluginState(a, PluginTarget{owner, freeSlot}, copy, "paste effect");
    if (to != freeSlot && to >= 0) {
      a.doc.moveSlot(owner, freeSlot, to);
      followMove(owner, freeSlot, to);
    }
  }
  a.doc.endGroup();
}

// The device's menu (right-click on its title, or its menu button), grouped as the refs group a
// device's menu: cut, copy and paste; then removing and folding it and how its editor shows; then
// compare; then the plugin menu every window has (presets, state, replace, rename...).
void deviceMenu(App& a, BandPick& pick, const Device& d) {
  BandUi& u = bandUi();
  const uint64_t key = d.target.key();
  const bool folded = u.folded.count(key) > 0;
  const bool fx = !d.target.isChannel();
  // Checkpoint 59 (N58-06): an effect is cut, copied and duplicated; an instrument (one per track) is
  // not, so those rows are not shown for it. A copied effect pastes after any device, its own included.
  if (fx && ImGui::MenuItem(i18n::tr(C_("clipboard", "Cut")), keys::label("rack.cut"))) {
    copyDevice(a, d);
    a.doc.setSlotPlugin(d.target.owner, d.target.slot, "");
  }
  if (fx && ImGui::MenuItem(i18n::tr("Copy"), keys::label("rack.copy"))) copyDevice(a, d);
  if (ImGui::MenuItem(i18n::tr("Paste"), keys::label("rack.paste"), false, !devClip.type.empty())) pasteDevice(a, d);
  if (fx && ImGui::MenuItem(i18n::tr("Duplicate"))) {
    const PluginState keep = devClip;
    copyDevice(a, d);
    pasteDevice(a, d);
    devClip = keep;
  }
  ImGui::Separator();
  if (fx && ImGui::MenuItem(i18n::tr("Delete"), "Del")) a.doc.setSlotPlugin(d.target.owner, d.target.slot, "");
  if (ImGui::MenuItem(folded ? i18n::tr("Unfold") : i18n::tr("Fold"))) {
    if (folded) u.folded.erase(key);
    else u.folded.insert(key);
  }
  if (ImGui::MenuItem(d.hosted ? i18n::tr("Plugin window") : i18n::tr("Open in a window"), nullptr, inWindow(a, pick, d))) toggleWindow(a, pick, d);
  if (d.hosted && ImGui::MenuItem(i18n::tr("Configure"), nullptr, u.configuring.count(key) > 0)) {
    if (!u.configuring.erase(key)) {
      u.configuring.insert(key);
      u.seen[key] = hostedLastTouched(d.target);
    }
  }
  ImGui::Separator();
  if (ImGui::MenuItem(pui::compareOnB(d.target) ? i18n::tr("Compare: switch to A") : i18n::tr("Compare: switch to B"), "P")) pui::compareFlip(a, d.target);
  if (ImGui::MenuItem(i18n::tr("Compare: copy to the other side"))) pui::compareStore(a, d.target);
  ImGui::Separator();
  pluginWindowMenu(a, d.target.owner, d.target.slot, true);
  if (d.target.isChannel()) {  // K-254: the instrument's notes in the current clip to audio
    ImGui::Separator();
    renderui::channelMenu(a, d.target.owner);
  }
}

}  // namespace

void devDeviceMenu(App& a) {
  const Song& s = a.doc.song();
  const Channel* ch = s.channel(a.selChannel);
  if (!ch && !s.channels.empty()) ch = &s.channels.front();
  if (!ch) return;
  Device d;
  d.target = PluginTarget{ch->id, -1};
  d.info = findPlugin(ch->plugin.type);
  d.hosted = isHostedType(ch->plugin.type);
  d.name = d.info ? d.info->name : ch->name;
  if (const MixerTrack* mt = s.mixerTrack(ch->mixerTrack))
    for (int k = 0; k < static_cast<int>(mt->slots.size()); ++k) {
      const EffectSlot& sl = mt->slots[static_cast<size_t>(k)];
      if (sl.plugin.type.empty()) continue;
      d.target = PluginTarget{mt->id, k};
      d.info = findPlugin(sl.plugin.type);
      d.hosted = isHostedType(sl.plugin.type);
      d.name = d.info ? d.info->name : sl.plugin.type;
      d.enabled = sl.enabled;
      break;
    }
  static BandPick pick;
  deviceMenu(a, pick, d);
}

// ------------------------------------------------------------ clip column ----

ObjectId focusedAudioClip(App& a) {
  if (a.playlist.selected.size() != 1) return kNoId;
  const Clip* c = a.doc.song().clip(*a.playlist.selected.begin());
  return c && c->kind == ClipKind::Audio && a.doc.song().channel(c->source) ? c->id : kNoId;
}

// ---- grid2-1118: the edit grid as the editors worked it out (its Clips keys left with K-534 D1b) ----
namespace {
struct EditGridState {
  Tick shown = 0;        // the grid last worked out (shown in the status bar)
};
EditGridState gEdit[2];
}  // namespace

void editGrid(const App&, int which, Snap, double, Tick&, SnapGrid&, SnapGrid& effGrid) {
  EditGridState& e = gEdit[std::clamp(which, 0, 1)];
  e.shown = effGrid;
}

std::string gridLabel(const App& a, int which) {
  const EditGridState& e = gEdit[std::clamp(which, 0, 1)];
  const Song& s = a.doc.song();
  const Tick g = e.shown;
  if (g <= 1) {
    return i18n::tr("Grid off");
  }
  const Tick bar = std::max<Tick>(1, s.barTicks()), whole = std::max<Tick>(1, static_cast<Tick>(s.ppq) * 4);
  const Tick base = g;
  std::string n;
  if (base >= bar && base % bar == 0) {
    n = base == bar ? i18n::tr("1 Bar") : std::to_string(base / bar) + i18n::tr(" Bars");
  } else if (whole % base == 0) {
    n = "1/" + std::to_string(whole / base);
  } else {
    n = std::to_string(g) + i18n::tr(" ticks");
  }
  return std::string(i18n::tr("Grid ")) + n;
}

// grid2-1118: a grid clip's own launch settings (Clip::launchSet), over its track's: launch mode, launch
// quantisation ("Global": the track's grid, which the control bar sets on every track), legato, and its
// follow actions (A and B with their chances, after a time or the clip's length). Each change is one
// undo step. Nothing for an arrangement clip (it plays where it sits).
const char* followActionName(FollowAction f) {
  static const char* const kNames[] = {i18n::N_("None"), i18n::N_("Stop"),  i18n::N_("Play again"), i18n::N_("Previous"), i18n::N_("Next"),
                                       i18n::N_("First"), i18n::N_("Last"), i18n::N_("Any"),        i18n::N_("Other"),    i18n::N_("Jump")};
  const int i = static_cast<int>(f);
  return i >= 0 && i < static_cast<int>(FollowAction::Count) ? i18n::tr(kNames[i]) : "";
}
std::string clipLaunchSummary(const App& a, ObjectId id, bool follow) {
  const Song& s = a.doc.song();
  const Clip* c = s.clip(id);
  if (!c) {
    return std::string();
  }
  const ClipLaunch& l = c->launchSet;
  if (follow) {
    const FollowSpec& f = l.follow;
    if (!f.on) {
      return i18n::tr("off");
    }
    std::string out = followActionName(f.a);
    if (f.b != FollowAction::None && f.chanceB > 0) {
      out += std::string(" / ") + followActionName(f.b);
    }
    if (f.linked) {
      out += ", " + std::to_string(f.loops) + "x";
    }
    return out;
  }
  const PlaylistTrack* tr = c->track >= 0 && c->track < static_cast<int>(s.tracks.size()) ? &s.tracks[static_cast<size_t>(c->track)] : nullptr;
  const char* mode = l.mode >= 0 ? padModeName(static_cast<PadMode>(l.mode)) : tr ? padModeName(tr->pad) : "";
  std::string out = i18n::tr(mode);
  out += ", ";
  out += l.quant < 0 ? i18n::tr("Global") : gridName(static_cast<LaunchGrid>(l.quant));
  return out;
}

// -------------------------------------------------------------- clip grid ----

namespace {

}  // namespace
// The tracks the grid shows as columns: every track up to the last one in use (clips, a link or a name).
// K-112c (round 39): the arrangement's rows in Clips are the same tracks (core/TrackModes.h).
int gridColumns(const Song& s) { return trackmodes::usedTrackCount(s); }
namespace {

Rgb clipColour(const Song& s, const Clip& c) {
  if (c.kind == ClipKind::Pattern) {
    if (const Pattern* p = s.pattern(c.pattern)) return p->color;
  } else if (c.kind == ClipKind::Audio) {
    if (const Channel* ch = s.channel(c.source)) return ch->color;
  } else if (const AutomationClip* au = s.automation(c.source)) {
    return au->color;
  }
  return 0x50565E;
}

std::string clipLabel(const Song& s, const Clip& c) {
  if (c.kind == ClipKind::Pattern) {
    if (const Pattern* p = s.pattern(c.pattern)) return p->name;
  } else if (c.kind == ClipKind::Audio) {
    if (const Channel* ch = s.channel(c.source)) return ch->name;
  } else if (const AutomationClip* au = s.automation(c.source)) {
    return au->name;
  }
  return std::string();
}

// K-112c (round 44): a clip picked in the grid brings its channel along, so the piano roll's channel
// picker and the clip band name the same part: a pattern clip keeps the selected channel when it
// plays in the pattern, else takes the pattern's first channel that does; an audio clip its own.
void selectClipChannel(App& a, const Clip& c) {
  const Song& s = a.doc.song();
  if (c.kind == ClipKind::Audio) {
    if (s.channel(c.source)) a.selectChannel(c.source);
    return;
  }
  const Pattern* p = c.kind == ClipKind::Pattern ? s.pattern(c.pattern) : nullptr;
  if (!p) return;
  auto plays = [&](ObjectId ch) {
    if (auto it = p->notes.find(ch); it != p->notes.end() && !it->second.empty()) return true;
    if (auto it = p->steps.find(ch); it != p->steps.end())
      for (uint8_t v : it->second)
        if (v) return true;
    return false;
  };
  if (plays(a.selChannel)) return;
  for (const Channel& ch : s.channels)
    if (plays(ch.id)) {
      a.selectChannel(ch.id);
      return;
    }
  // N46-02: an empty clip: its track's instrument (or note-only channel), so its notes can be drawn.
  if (const Channel* lc = trackmodes::linkedChannel(s, c.track)) a.selectChannel(lc->id);
}

}  // namespace
// grid-1118: the clip grid plays over the arrangement (song mode: the arrangement plays on in the tracks
// the grid has not taken; AudioEngine::setSessionOverArrangement, set every Clips frame).
void launch(App& a, ObjectId clip) {
  if (a.engine.mode() != PlayMode::Song) a.engine.setMode(PlayMode::Song);
  a.engine.launchClip(clip);
}
namespace {
// grid2-1118: a scene launched as one by the engine (its clips on their own launch settings, its tempo,
// time signature and follow actions); a row past the stored scenes stops the tracks that keep their stop
// button in it.
void launchSceneRow(App& a, int k, int nScenes) {
  if (a.engine.mode() != PlayMode::Song) {
    a.engine.setMode(PlayMode::Song);
  }
  if (k < nScenes) {
    a.engine.launchScene(k);
    return;
  }
  const Song& s = a.doc.song();
  for (int t = 0; t < static_cast<int>(s.tracks.size()) && t < kMaxPlaylistTracks; ++t) {
    if (trackmodes::hasStopButton(s, t, k)) {
      a.engine.stopLiveTrack(t);
    }
  }
}

bool gGridAsked = false;  // K-287 (dev): the next drawn clip grid prints its slots
bool gPadsMoreAsk = false;  // c080-pads-dock (dev): the next drawn grid prints its scene column's edges and "+N" marks

}  // namespace
// ---- K-112c (C44-11, C44-12, C44-13, C44-14, C44-15): the grid's own selection and slot edits ----
// The selected slot (track, scene); a press on a clip selects it without launching it (its launch
// triangle launches), and the grid's keys work on the selected slot. Every edit is a document edit
// (one undo step, collaborators get it); the live area grows (the arrangement after it moves on,
// out of sight in Clips) when a clip lands in a row past its end.
GridSel gSel;
namespace {
// grid2-1118: the further selected slots (a rubber band, Shift-click range, Cmd-click), beside gSel (the
// keyboard slot); the slot a Shift-click range counts from.
std::set<std::pair<int, int>> gMulti;
GridSel gAnchor;
void clearGridSel() {
  gSel = {};
  gMulti.clear();
}
}  // namespace
int selectedScene() { return gSel.k; }
std::vector<ObjectId> playedChannels(const Song& s, int t) { return trackChannels(s, t); }
void tracksPlaced(const std::vector<int>& to) {
  const auto at = [&to](int t) { return trackorder::movedTrack(to, t); };
  for (GridSel* g : {&gSel, &gAnchor})
    if (g->t >= 0 && (g->t = at(g->t)) < 0) *g = {};
  std::set<std::pair<int, int>> slots;
  for (const auto& [t, k] : gMulti)
    if (const int n = at(t); n >= 0) slots.insert({n, k});
  gMulti = std::move(slots);
  std::set<int> armed;
  for (int t : gMidiArmed)
    if (const int n = at(t); n >= 0) armed.insert(n);
  gMidiArmed = std::move(armed);
  gFocus.t = at(gFocus.t);
  recordTracksPlaced(to);
}
namespace {
// Checkpoint 60 (N59-07): a scene picked by a click on its launch cell (it launches too), as the
// reference selects a scene: Cmd+R renames it while nothing else was selected since.
int gSceneSel = -1;
bool sceneSelValid(const App& a) {
  return gSceneSel >= 0 && gSel.t < 0 && gSel.k < 0 && a.playlist.selected.empty() && a.playlist.trackSel.empty();
}
int gSelFocus = 0;  // C44-12: frames the grid keeps the keyboard after a selection (the clip band appearing takes it)
std::vector<Clip> gClipboard;     // a slot's clips, copied (start relative to the scene's start)

}  // namespace
Tick sceneTicks(const Song& s) { return trackmodes::sceneTicksOf(s); }  // grid2-1118: a frozen length when the meter changed
namespace {

}  // namespace
// Playlist indices of the live clips on track t starting in scene k.
std::vector<int> slotClips(const Song& s, int t, int k) {
  std::vector<int> out;
  const Tick st = sceneTicks(s), a0 = static_cast<Tick>(k) * st, a1 = a0 + st;
  if (t < 0 || k < 0) return out;
  for (int ci : liveClips(s, t)) {
    const Clip& c = s.playlist[static_cast<size_t>(ci)];
    if (c.start >= a0 && c.start < a1) out.push_back(ci);
  }
  return out;
}
namespace {

}  // namespace
// The live area reaches the end of scene k at least.
void ensureScene(App& a, int k) { ops::extendLiveArea(a.doc, static_cast<Tick>(k + 1) * sceneTicks(a.doc.song())); }
namespace {

}  // namespace
void selectSlot(App& a, int t, int k) {
  gSel = {t, k};
  gMulti.clear();  // grid2-1118: a plain selection is one slot
  gAnchor = {t, k};
  gSelFocus = 3;
  a.playlist.trackSel = {t};  // C47: as the reference, a slot's track is the selected track
  const Song& s = a.doc.song();
  const std::vector<int> in = slotClips(s, t, k);
  if (in.empty()) {
    a.playlist.selected.clear();  // an empty slot: the clip band empties (C44-26)
    trackChosen();                // 0.7.8: and the detail spot shows the track's devices
    return;
  }
  const Clip& c = s.playlist[static_cast<size_t>(in.front())];
  a.playlist.selected = {c.id};  // the clip band shows the clip (its notes, or an audio clip's sample)
  clipChosen();                  // 0.7.8: in the detail spot, also when it was the clip selected already
  if (c.kind == ClipKind::Pattern) a.selectPattern(c.pattern);
  selectClipChannel(a, c);
}
namespace {

void copySlot(App& a, int t, int k) {
  const Song& s = a.doc.song();
  gClipboard.clear();
  const Tick at = static_cast<Tick>(k) * sceneTicks(s);
  for (int ci : slotClips(s, t, k)) {
    Clip c = s.playlist[static_cast<size_t>(ci)];
    c.start -= at;
    gClipboard.push_back(c);
  }
}

bool deleteSlot(App& a, int t, int k, const char* label = "delete clip") {
  const std::vector<int> in = slotClips(a.doc.song(), t, k);
  if (in.empty() || a.doc.song().tracks[static_cast<size_t>(t)].locked) return false;
  std::vector<ObjectId> ids;
  for (int ci : in) ids.push_back(a.doc.song().playlist[static_cast<size_t>(ci)].id);
  a.doc.beginGroup(label);
  for (ObjectId id : ids) a.doc.removeClip(id);
  a.doc.endGroup();
  a.playlist.selected.clear();
  return true;
}

// Puts copies of `clips` (starts relative to the scene) into slot (t, k), replacing what is there.
// Returns false when the track does not take them.
bool placeInSlot(App& a, const std::vector<Clip>& clips, int t, int k, const char* label) {
  const Song& s = a.doc.song();
  if (clips.empty() || t < 0 || t >= static_cast<int>(s.tracks.size()) || k < 0 || s.tracks[static_cast<size_t>(t)].locked) return false;
  for (const Clip& c : clips)
    // (hunt-clips-1119: nor a MIDI clip into an audio track's slot, or audio into a MIDI track's: N50-02)
    if (!trackmodes::clipAllowed(s, c.kind, t) || !clipFitsTrack(s, c.kind, t) || (c.kind != ClipKind::Automation && trackmodes::isGroupTrack(s, t))) {
      return false;  // checkpoint 52: never onto a group
    }
  a.doc.beginGroup(label);
  ensureScene(a, k);
  std::set<ObjectId> old;
  for (int ci : slotClips(a.doc.song(), t, k)) old.insert(a.doc.song().playlist[static_cast<size_t>(ci)].id);
  const Tick at = static_cast<Tick>(k) * sceneTicks(a.doc.song());
  std::set<ObjectId> added;
  a.doc.editSong(label, [&](Song& x) {
    x.playlist.erase(std::remove_if(x.playlist.begin(), x.playlist.end(), [&](const Clip& c) { return old.count(c.id) > 0; }), x.playlist.end());
    for (Clip c : clips) {
      c.id = x.allocateId();
      c.start = at + std::max<Tick>(0, c.start);
      c.track = t;
      c.takeGroup = kNoId, c.take = 0;
      x.playlist.push_back(c);
      added.insert(c.id);
    }
  });
  a.doc.endGroup();
  selectSlot(a, t, k);
  return true;
}

}  // namespace
// Inserts an empty scene under scene k (every clip of a later scene moves down one row).
void insertScene(App& a, int k) {
  const Tick st = sceneTicks(a.doc.song());
  a.doc.editSong("insert scene", [&](Song& x) { trackmodes::insertScene(x, k, st); });  // checkpoint 59: names move with their scenes
}
namespace {

// Duplicates slot (t, k) into the slot under it (a scene is inserted when that one holds a clip).
void duplicateSlot(App& a, int t, int k) {
  if (slotClips(a.doc.song(), t, k).empty()) return;
  std::vector<Clip> keep = gClipboard;
  copySlot(a, t, k);
  std::vector<Clip> src = gClipboard;
  gClipboard = std::move(keep);
  a.doc.beginGroup("duplicate clip");
  if (!slotClips(a.doc.song(), t, k + 1).empty()) insertScene(a, k);
  placeInSlot(a, src, t, k + 1, "duplicate clip");
  a.doc.endGroup();
}

// ---- grid2-1118: several slots selected (a rubber band, Shift-click range, Cmd-click) and their edits ----
bool slotSelected(int t, int k) { return (gSel.t == t && gSel.k == k) || gMulti.count({t, k}) > 0; }
std::vector<std::pair<int, int>> selectedSlots() {
  std::set<std::pair<int, int>> all = gMulti;
  if (gSel.t >= 0 && gSel.k >= 0) {
    all.insert({gSel.t, gSel.k});
  }
  return {all.begin(), all.end()};
}
// The clip band and the arrangement's selection: every clip of the selected slots.
void syncMultiSel(App& a) {
  const Song& s = a.doc.song();
  a.playlist.selected.clear();
  std::set<int> tracks;
  for (const auto& [t, k] : selectedSlots()) {
    tracks.insert(t);
    for (int ci : slotClips(s, t, k)) {
      a.playlist.selected.insert(s.playlist[static_cast<size_t>(ci)].id);
    }
  }
  if (!tracks.empty()) {
    a.playlist.trackSel = tracks;
  }
}
void extendSelection(App& a, int t, int k) {  // Shift-click: the rectangle from the anchor
  const GridSel from = gAnchor.t >= 0 ? gAnchor : gSel.t >= 0 ? gSel : GridSel{t, k};
  gMulti.clear();
  for (int u = std::min(from.t, t); u <= std::max(from.t, t); ++u) {
    for (int j = std::min(from.k, k); j <= std::max(from.k, k); ++j) {
      gMulti.insert({u, j});
    }
  }
  gSel = {t, k};
  gAnchor = from;
  gSelFocus = 3;
  syncMultiSel(a);
}
void toggleSelection(App& a, int t, int k) {  // Cmd-click: adds or removes the slot
  if (gSel.t >= 0 && gSel.k >= 0) {
    gMulti.insert({gSel.t, gSel.k});
  }
  if (gMulti.count({t, k})) {
    gMulti.erase({t, k});
    gSel = gMulti.empty() ? GridSel{} : GridSel{gMulti.begin()->first, gMulti.begin()->second};
  } else {
    gMulti.insert({t, k});
    gSel = {t, k};
  }
  gAnchor = gSel;
  gSelFocus = 3;
  syncMultiSel(a);
}

// Several slots copied: each clip with its slot's place from the block's top-left slot.
struct BoardClip {
  int dt = 0, dk = 0;
  Clip c;
};
std::vector<BoardClip> gBoard;
std::vector<BoardClip> boardOf(const Song& s, const std::vector<std::pair<int, int>>& sel) {
  std::vector<BoardClip> out;
  if (sel.empty()) {
    return out;
  }
  int t0 = sel.front().first, k0 = sel.front().second;
  for (const auto& [t, k] : sel) {
    t0 = std::min(t0, t), k0 = std::min(k0, k);
  }
  const Tick st = sceneTicks(s);
  for (const auto& [t, k] : sel) {
    for (int ci : slotClips(s, t, k)) {
      BoardClip b{t - t0, k - k0, s.playlist[static_cast<size_t>(ci)]};
      b.c.start -= static_cast<Tick>(k) * st;
      out.push_back(b);
    }
  }
  return out;
}
// Copy: one slot as before; several: the board (paste lands the block with its top-left slot there).
void copySlots(App& a) {
  const std::vector<std::pair<int, int>> sel = selectedSlots();
  if (sel.size() <= 1) {
    gBoard.clear();
    if (!sel.empty()) {
      copySlot(a, sel.front().first, sel.front().second);
    }
    return;
  }
  gClipboard.clear();
  gBoard = boardOf(a.doc.song(), sel);
}
bool deleteSlots(App& a, const char* label) {
  const std::vector<std::pair<int, int>> sel = selectedSlots();
  if (sel.size() <= 1) {
    return !sel.empty() && deleteSlot(a, sel.front().first, sel.front().second, label);
  }
  const Song& s = a.doc.song();
  std::vector<ObjectId> ids;
  for (const auto& [t, k] : sel) {
    if (t < static_cast<int>(s.tracks.size()) && !s.tracks[static_cast<size_t>(t)].locked) {
      for (int ci : slotClips(s, t, k)) {
        ids.push_back(s.playlist[static_cast<size_t>(ci)].id);
      }
    }
  }
  if (ids.empty()) {
    return false;
  }
  a.doc.beginGroup(label);
  for (ObjectId id : ids) {
    a.doc.removeClip(id);
  }
  a.doc.endGroup();
  a.playlist.selected.clear();
  return true;
}
// The board's block pasted with its top-left slot at (t, k): each slot replaced (one undo step); the
// slots it fills are selected.
void pasteBoardAt(App& a, const std::vector<BoardClip>& board, int t, int k, const char* label) {
  std::map<std::pair<int, int>, std::vector<Clip>> bySlot;
  for (const BoardClip& b : board) {
    bySlot[{t + b.dt, k + b.dk}].push_back(b.c);
  }
  a.doc.beginGroup(label);
  std::set<std::pair<int, int>> done;
  for (const auto& [at, clips] : bySlot) {
    if (placeInSlot(a, clips, at.first, at.second, label)) {
      done.insert(at);
    }
  }
  a.doc.endGroup();
  if (done.empty()) {
    a.notify(i18n::tr("The clips do not fit there"), true);  // hunt-clips-1119: say why nothing was pasted
  }
  if (!done.empty()) {
    gMulti = done;
    gSel = {done.begin()->first, done.begin()->second};
    gAnchor = gSel;
    syncMultiSel(a);
  }
}
void pasteSlots(App& a, int t, int k) {
  if (!gBoard.empty()) {
    pasteBoardAt(a, gBoard, t, k, "paste clips");
  } else if (!gClipboard.empty()) {
    if (!placeInSlot(a, gClipboard, t, k, "paste clip")) {
      a.notify(i18n::tr("The clips do not fit there"), true);  // hunt-clips-1119: say why nothing was pasted
    }
  }
}
// Duplicate: one slot as before; several: the block is copied into new scenes under it.
void duplicateSlots(App& a) {
  const std::vector<std::pair<int, int>> sel = selectedSlots();
  if (sel.size() <= 1) {
    if (!sel.empty()) {
      duplicateSlot(a, sel.front().first, sel.front().second);
    }
    return;
  }
  int t0 = sel.front().first, k0 = sel.front().second, k1 = k0;
  for (const auto& [t, k] : sel) {
    t0 = std::min(t0, t), k0 = std::min(k0, k), k1 = std::max(k1, k);
  }
  const std::vector<BoardClip> board = boardOf(a.doc.song(), sel);
  if (board.empty()) {
    return;
  }
  a.doc.beginGroup("duplicate clips");
  for (int j = k0; j <= k1; ++j) {
    insertScene(a, k1);
  }
  pasteBoardAt(a, board, t0, k1 + 1, "duplicate clips");
  a.doc.endGroup();
}
// The selected slots moved (or copied, Alt) by dt tracks and dk scenes: their clips land in the slots
// there, whose clips are replaced. False when a slot would leave the grid or a track does not take it.
bool moveSlots(App& a, int dt, int dk, bool copy) {
  const Song& s = a.doc.song();
  const std::vector<std::pair<int, int>> sel = selectedSlots();
  const int nTracks = static_cast<int>(s.tracks.size());
  std::set<ObjectId> ids;
  std::set<std::pair<int, int>> to;
  for (const auto& [t, k] : sel) {
    const int nt = t + dt, nk = k + dk;
    if (nt < 0 || nt >= nTracks || nk < 0 || s.tracks[static_cast<size_t>(nt)].locked || (!copy && s.tracks[static_cast<size_t>(t)].locked)) {
      return false;
    }
    for (int ci : slotClips(s, t, k)) {
      const Clip& c = s.playlist[static_cast<size_t>(ci)];
      // (hunt-clips-1119: the kinds a track takes, as a single slot's drag: N50-02)
      if (!trackmodes::clipAllowed(s, c.kind, nt) || !clipFitsTrack(s, c.kind, nt) || (c.kind != ClipKind::Automation && trackmodes::isGroupTrack(s, nt))) {
        return false;
      }
      ids.insert(c.id);
    }
    to.insert({nt, nk});
  }
  if (ids.empty() || (dt == 0 && dk == 0)) {
    return false;
  }
  if (copy) {
    int t0 = sel.front().first, k0 = sel.front().second;
    for (const auto& [t, k] : sel) {
      t0 = std::min(t0, t), k0 = std::min(k0, k);
    }
    pasteBoardAt(a, boardOf(s, sel), t0 + dt, k0 + dk, "copy clips");
    return true;
  }
  std::set<ObjectId> gone;
  int kMax = 0;
  for (const auto& [nt, nk] : to) {
    kMax = std::max(kMax, nk);
    for (int ci : slotClips(s, nt, nk)) {
      if (!ids.count(s.playlist[static_cast<size_t>(ci)].id)) {
        gone.insert(s.playlist[static_cast<size_t>(ci)].id);
      }
    }
  }
  const Tick d = static_cast<Tick>(dk) * sceneTicks(s);
  a.doc.beginGroup("move clips");
  ensureScene(a, kMax);
  for (ObjectId id : gone) {
    a.doc.removeClip(id);
  }
  a.doc.editClips("move clips", [&](std::vector<Clip>& cs) {
    for (Clip& c : cs) {
      if (ids.count(c.id)) {
        c.start += d, c.track += dt;
      }
    }
  });
  a.doc.endGroup();
  gMulti = to;
  gSel = {to.begin()->first, to.begin()->second};
  gAnchor = gSel;
  syncMultiSel(a);
  return true;
}
// Cmd+E: the selected slots' stop buttons go (or come back: all of them, when the first had none).
void toggleStopButtons(App& a) {
  const std::vector<std::pair<int, int>> sel = selectedSlots();
  if (sel.empty()) {
    return;
  }
  const bool to = !trackmodes::hasStopButton(a.doc.song(), sel.front().first, sel.front().second);
  a.doc.editSong(to ? "add stop button" : "remove stop button", [&](Song& x) {
    for (const auto& [t, k] : sel) {
      trackmodes::setStopButton(x, t, k, to);
    }
  });
}
// Cmd+A: every slot with a clip.
void selectAllSlots(App& a) {
  const Song& s = a.doc.song();
  gMulti.clear();
  const Tick st = sceneTicks(s);
  for (const Clip& c : s.playlist) {
    if (c.start < s.live.areaEnd && c.track >= 0 && c.track < static_cast<int>(s.tracks.size())) {
      gMulti.insert({c.track, static_cast<int>(c.start / st)});
    }
  }
  if (gMulti.empty()) {
    return;
  }
  gSel = {gMulti.begin()->first, gMulti.begin()->second};
  gAnchor = gSel;
  gSelFocus = 3;
  syncMultiSel(a);
}

// ---- grid2-1118: grid clips dragged onto the Arrangement ----
// A slot drag that leaves the grid upward (or Tab during it) shows the Arrangement and carries the
// clips there as a drag (GL_GRIDCLIPS): dropped, copies land at the drop position, the slots' columns
// on the tracks from the one under the pointer, the scenes one after another (each scene's row as long
// as its longest clip), as one undo step.
struct GridDragClip {
  int dt = 0;
  Tick off = 0;
  Clip c;
};
std::vector<GridDragClip> gGridDrag;
void beginGridDrag(App& a) {
  const Song& s = a.doc.song();
  const std::vector<std::pair<int, int>> sel = selectedSlots();
  gGridDrag.clear();
  if (sel.empty()) {
    return;
  }
  int t0 = sel.front().first, k0 = sel.front().second, k1 = k0;
  for (const auto& [t, k] : sel) {
    t0 = std::min(t0, t), k0 = std::min(k0, k), k1 = std::max(k1, k);
  }
  const Tick st = sceneTicks(s);
  Tick off = 0;
  for (int k = k0; k <= k1; ++k) {
    Tick rowLen = 0;
    for (const auto& [t, kk] : sel) {
      if (kk != k) {
        continue;
      }
      for (int ci : slotClips(s, t, k)) {
        GridDragClip g{t - t0, off, s.playlist[static_cast<size_t>(ci)]};
        g.c.start -= static_cast<Tick>(k) * st;
        g.off += g.c.start;
        rowLen = std::max(rowLen, g.c.start + s.clipLength(g.c));
        gGridDrag.push_back(g);
      }
    }
    if (rowLen > 0) {
      off += rowLen;
    }
  }
  if (!gGridDrag.empty()) {
    showView(a, false);
  }
}

}  // namespace
// A new empty MIDI clip (one bar) in an empty slot of a track that takes notes (`made`: its id).
bool newMidiClipIn(App& a, int t, int k, ObjectId* made) {
  const Song& s = a.doc.song();
  if (t < 0 || t >= static_cast<int>(s.tracks.size()) || s.tracks[static_cast<size_t>(t)].locked || !trackmodes::clipAllowed(s, ClipKind::Pattern, t) ||
      trackmodes::modeOf(s, t) == TrackMode::Audio ||  // an audio track's slot takes no MIDI clip
      !slotClips(s, t, k).empty())
    return false;
  a.doc.beginGroup("insert MIDI clip");
  ensureScene(a, k);
  ensureNoteChannel(a, t);
  const ObjectId p = a.doc.addPattern("");  // N47-14: an empty clip has no name until given one (refs 455, 531)
  ObjectId id = kNoId;
  if (p != kNoId) {
    const Rgb col = a.doc.song().tracks[static_cast<size_t>(t)].color;  // N46-02: the clip takes the track's colour
    a.doc.editSong("pattern colour", [&](Song& x) {
      if (Pattern* pp = x.pattern(p)) pp->color = col;
    });
    id = a.doc.addClip(p, t, static_cast<Tick>(k) * sceneTicks(a.doc.song()), std::max<Tick>(1, a.doc.song().barTicks()));
  }
  a.doc.endGroup();
  if (id == kNoId) return false;
  if (const Channel* ch = trackmodes::linkedChannel(a.doc.song(), t)) a.selectChannel(ch->id);
  else if (const std::vector<ObjectId> chs = trackChannels(a.doc.song(), t); !chs.empty()) a.selectChannel(chs.front());
  a.selectPattern(p);
  selectSlot(a, t, k);
  if (made) *made = id;
  return true;
}
namespace {

void ensureNoteChannel(App& a, int t) {
  // N46-02: notes need a channel. A MIDI track with no instrument and no notes yet gets a note-only
  // channel (MIDI Out, silent, on Main: no strip of its own), linked as its instrument, so the clip
  // opens ready to draw; an instrument dropped on the track later takes that channel's place and
  // keeps the notes (the track's ReplaceTrackInstrument drop).
  if (!trackmodes::linkedChannel(a.doc.song(), t) && trackChannels(a.doc.song(), t).empty()) {
    const PlaylistTrack& tr0 = a.doc.song().tracks[static_cast<size_t>(t)];
    const Rgb col = tr0.color;
    const ObjectId nc = a.doc.addChannel(playlistTrackName(a.doc.song(), static_cast<size_t>(t)), "gl.midiout");
    if (nc != kNoId)
      a.doc.editSong("link MIDI track", [&](Song& x) {
        if (Channel* c = x.channel(nc)) c->color = col, c->mixerTrack = kNoId;
        PlaylistTrack& tr = x.tracks[static_cast<size_t>(t)];
        tr.mode = TrackMode::Instrument, tr.channel = nc, tr.mixer = kNoId;
      });
  }
}
bool newMidiClip(App& a, int t, int k) { return newMidiClipIn(a, t, k, nullptr); }

// The clip's own edits at the head (run next frame: the grid's slot lists hold playlist indices) of its menu (C44-15), then the arrangement's clip menu.
void slotEditItems(App& a, int t, int k, bool hasClip) {
  if (hasClip) {  // grid2-1118: on every selected slot
    if (ImGui::MenuItem(i18n::tr(C_("clipboard", "Cut")))) {
      a.later([&a] { copySlots(a), deleteSlots(a, "cut clips"); });
    }
    if (ImGui::MenuItem(i18n::tr("Copy"), keys::label("playlist.copy"))) {
      copySlots(a);
    }
  }
  if (ImGui::MenuItem(i18n::tr("Paste"), keys::label("playlist.paste"), false, !gClipboard.empty() || !gBoard.empty())) {
    a.later([&a, t, k] { pasteSlots(a, t, k); });
  }
  if (hasClip) {
    if (ImGui::MenuItem(i18n::tr("Duplicate"), keys::label("playlist.duplicate"))) {
      a.later([&a] { duplicateSlots(a); });
    }
    if (ImGui::MenuItem(i18n::tr("Delete"), keys::label("playlist.delete"))) {
      a.later([&a] { deleteSlots(a, "delete clips"); });
    }
  }
  {  // grid2-1118: the slot's stop button (Cmd+E)
    const bool has = trackmodes::hasStopButton(a.doc.song(), t, k);
    if (ImGui::MenuItem(has ? i18n::tr("Remove stop button") : i18n::tr("Add stop button"), keys::shownText("Ctrl+E"))) {
      a.later([&a] { toggleStopButtons(a); });
    }
  }
  if (!hasClip) {
    const bool midi = trackmodes::clipAllowed(a.doc.song(), ClipKind::Pattern, t) && trackmodes::modeOf(a.doc.song(), t) != TrackMode::Audio;
    if (ImGui::MenuItem(i18n::tr("Insert MIDI clip"), nullptr, false, midi)) a.later([&a, t, k] { newMidiClip(a, t, k); });
  }
  if (ImGui::MenuItem(i18n::tr("Insert scene"), keys::label("playlist.insertSpace"))) a.later([&a, k] { insertScene(a, k); });
}

// Checkpoint 59 (N58-03): a scene's menu (a right-click on its launch cell), as the reference's: launch,
// rename and colour it, insert, duplicate or delete it. Each edit is one undo step; the name and colour
// are kept with the Set (Song::live.scenes). `stored`: the scene holds clips of the live area.
void renameScene(App& a, int k) {
  const SceneInfo* info = trackmodes::sceneInfo(a.doc.song(), k);
  menus::openPrompt("Rename scene", info ? info->name : std::string(), [&a, k](const std::string& n) {
    a.doc.editSong("rename scene", [&](Song& x) { trackmodes::setSceneName(x, k, n); });
  });
}

// grid2-1118: scene k's settings changed by `fn` (its name and colour stay).
void editScene(Song& x, int k, const std::function<void(SceneInfo&)>& fn) {
  const SceneInfo* si = trackmodes::sceneInfo(x, k);
  SceneInfo info = si ? *si : SceneInfo{};
  fn(info);
  trackmodes::setSceneSettings(x, k, info);
}

void sceneMenuItems(App& a, int k, bool stored) {
  const Song& s = a.doc.song();
  const SceneInfo* info = trackmodes::sceneInfo(s, k);
  const std::string label = info && !info->name.empty() ? info->name : "Scene " + std::to_string(k + 1);
  ImGui::TextDisabled("%s", label.c_str());
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Rename..."), keys::label("edit.rename"))) renameScene(a, k);  // N59-07: and Cmd+R on a selected scene
  if (ImGui::BeginMenu(i18n::tr("Colour"))) {
    uint32_t col = 0;
    if (menus::colorGrid(&col)) a.doc.editSong("scene colour", [&](Song& x) { trackmodes::setSceneColor(x, k, col); });
    if (ImGui::MenuItem(i18n::tr("No colour"), nullptr, false, info && info->color != 0))
      a.doc.editSong("scene colour", [&](Song& x) { trackmodes::setSceneColor(x, k, 0); });
    ImGui::EndMenu();
  }
  // grid2-1118: the scene's own tempo and time signature (set when it launches) and its follow actions.
  {
    const double bpm = info ? trackmodes::sceneTempo(*info) : 0.0;
    int num = 0, den = 0;
    const bool sig = info && trackmodes::sceneSignature(*info, num, den);
    char cur[48];
    std::snprintf(cur, sizeof cur, "%.2f", bpm);
    if (ImGui::MenuItem(i18n::tr("Tempo..."), bpm > 0 ? cur : nullptr)) {
      menus::openPrompt("Scene tempo (BPM; empty: none)", bpm > 0 ? std::string(cur) : std::string(), [&a, k](const std::string& v) {
        const double t = std::atof(v.c_str());
        if (!v.empty() && (t < 10 || t > 999)) {
          a.notify(i18n::tr("A scene's tempo is between 10 and 999 BPM"), true);
          return;
        }
        a.doc.editSong("scene tempo", [&](Song& x) { editScene(x, k, [&](SceneInfo& si) { si.tempo = v.empty() ? 0.0 : t; }); });
      });
    }
    char sg[24];
    std::snprintf(sg, sizeof sg, "%d/%d", num, den);
    if (ImGui::MenuItem(i18n::tr("Time signature..."), sig ? sg : nullptr)) {
      menus::openPrompt("Scene time signature (as 3/4; empty: none)", sig ? std::string(sg) : std::string(), [&a, k](const std::string& v) {
        int n = 0, d = 0;
        if (!v.empty() && (std::sscanf(v.c_str(), "%d/%d", &n, &d) != 2 || n < 1 || n > 99 || (d != 1 && d != 2 && d != 4 && d != 8 && d != 16))) {
          a.notify(i18n::tr("A time signature is written as 3/4 (1 to 99 over 1, 2, 4, 8 or 16)"), true);
          return;
        }
        a.doc.editSong("scene time signature", [&](Song& x) {
          editScene(x, k, [&](SceneInfo& si) { si.sigNum = v.empty() ? 0 : n, si.sigDen = v.empty() ? 0 : d; });
        });
      });
    }
    if (ImGui::BeginMenu(i18n::tr("Follow action"))) {
      FollowSpec f = info ? info->follow : FollowSpec{};
      const FollowSpec f0 = f;
      if (ImGui::MenuItem(i18n::tr("On"), nullptr, f.on)) {
        f.on = !f.on;
      }
      if (ImGui::BeginMenu(i18n::tr("Action A"))) {
        for (int i = 0; i < static_cast<int>(FollowAction::Count); ++i) {
          if (ImGui::MenuItem(followActionName(static_cast<FollowAction>(i)), nullptr, f.a == static_cast<FollowAction>(i))) {
            f.a = static_cast<FollowAction>(i), f.on = true;
          }
        }
        ImGui::EndMenu();
      }
      if (ImGui::BeginMenu(i18n::tr("Action B"))) {
        for (int i = 0; i < static_cast<int>(FollowAction::Count); ++i) {
          if (ImGui::MenuItem(followActionName(static_cast<FollowAction>(i)), nullptr, f.b == static_cast<FollowAction>(i))) {
            f.b = static_cast<FollowAction>(i), f.on = true;
          }
        }
        ImGui::EndMenu();
      }
      if (ImGui::BeginMenu(i18n::tr("Chance A"))) {
        for (int c : {100, 75, 50, 25, 0}) {
          const std::string l = std::to_string(c) + "%";
          if (ImGui::MenuItem(l.c_str(), nullptr, f.chanceA == c && f.chanceB == 100 - c)) {
            f.chanceA = static_cast<uint8_t>(c), f.chanceB = static_cast<uint8_t>(100 - c);
          }
        }
        ImGui::EndMenu();
      }
      if (ImGui::BeginMenu(i18n::tr("Follow time"))) {
        const Tick bar = std::max<Tick>(1, s.barTicks());
        for (int n : {1, 2, 4, 8, 16}) {
          const std::string l = i18n::plural(n, "%d bar", "%d bars");
          const Tick t = bar * n;
          if (ImGui::MenuItem(l.c_str(), nullptr, (f.time > 0 ? f.time : bar) == t)) {
            f.time = n == 1 ? 0 : t;
          }
        }
        ImGui::EndMenu();
      }
      if ((f.a == FollowAction::Jump || f.b == FollowAction::Jump) && ImGui::MenuItem(i18n::tr("Jump to scene..."))) {
        const int j = f.a == FollowAction::Jump ? f.jumpA : f.jumpB;
        menus::openPrompt("Jump to scene (its number)", std::to_string(j + 1), [&a, k](const std::string& v) {
          const int n = std::atoi(v.c_str());
          if (n < 1) {
            return;
          }
          a.doc.editSong("scene follow action", [&](Song& x) {
            editScene(x, k, [&](SceneInfo& si) {
              if (si.follow.a == FollowAction::Jump) {
                si.follow.jumpA = n - 1;
              }
              if (si.follow.b == FollowAction::Jump) {
                si.follow.jumpB = n - 1;
              }
            });
          });
        });
      }
      ImGui::EndMenu();
      if (!(f == f0)) {
        a.doc.editSong("scene follow action", [&](Song& x) { editScene(x, k, [&](SceneInfo& si) { si.follow = f; }); });
      }
    }
  }
  ImGui::Separator();
  if (ImGui::MenuItem(i18n::tr("Insert scene"), keys::label("playlist.insertSpace"))) a.later([&a, k] { insertScene(a, k); });
  // N59-06: any scene: one past the stored ones copies its name and colour (and moves the later ones down).
  if (ImGui::MenuItem(i18n::tr("Duplicate scene"), nullptr, false, stored || k < static_cast<int>(s.live.scenes.size()))) {
    a.later([&a, k] {
      const Tick st = sceneTicks(a.doc.song());
      a.doc.editSong("duplicate scene", [&](Song& x) { trackmodes::duplicateScene(x, k, st); });
    });
  }
  if (ImGui::MenuItem(i18n::tr("Delete scene"), nullptr, false, stored || info)) {
    a.later([&a, k] {
      const Tick st = sceneTicks(a.doc.song());
      a.doc.editSong("delete scene", [&](Song& x) {
        if (!trackmodes::deleteScene(x, k, st)) {  // a row past the stored scenes: its name and colour only
          trackmodes::setSceneName(x, k, "");
          trackmodes::setSceneColor(x, k, 0);
        }
      });
    });
  }
}

}  // namespace

void devGrid2State(App& a, int frame) {
  const Song& s = a.doc.song();
  std::printf("grid2 frame %d: scene %d tempo %.2f sig %d/%d songTempo %.2f songSig %d/%d sceneLen %lld follow %d sel %zu view %s\n", frame,
              a.engine.liveScene(), a.engine.sceneTempoSet(), a.engine.sceneSigNumSet(), a.engine.sceneSigDenSet(), s.tempo, s.timeSigNum,
              s.timeSigDen, static_cast<long long>(s.live.sceneLen), a.engine.followActions() ? 1 : 0, selectedSlots().size(),
              gridView(a) ? "grid" : "arrangement");
  std::printf("  editgrid arrangement \"%s\" clip \"%s\"\n", gridLabel(a, 0).c_str(), gridLabel(a, 1).c_str());
  // hunt-clips2-1119: Main chosen (its title and row ringed), as the ring is drawn
  std::printf("  mainchosen %d\n", !s.mixer.empty() && a.selMixer == s.mixer[0].id && a.showMaster ? 1 : 0);
  for (const auto& [t, k] : selectedSlots()) {
    std::printf("  selslot %d %d\n", t, k);
  }
  for (int t : gMidiArmed) std::printf("  armedmidi %d\n", t);
  for (const Clip& c : s.playlist)  // the clips of the selected scene, their notes and bars
    if (const Pattern* p = c.kind == ClipKind::Pattern ? s.pattern(c.pattern) : nullptr; p && gSel.k >= 0 && c.start == static_cast<Tick>(gSel.k) * sceneTicks(s) && c.start < s.live.areaEnd) {
      size_t n = 0;
      Tick end = 0;
      for (const auto& [ch, ns] : p->notes)
        for (const Note& note : ns) ++n, end = std::max(end, note.start + note.length);
      const Tick bar = std::max<Tick>(1, s.barTicks());
      std::printf("  gridclip %d %d notes %zu bars %d last ends in bar %d\n", c.track, gSel.k, n, static_cast<int>(s.clipLength(c) / bar), static_cast<int>((end + bar - 1) / bar));
    }
  for (const Clip& c : s.playlist)
    if (c.kind == ClipKind::Audio && c.start < s.live.areaEnd) std::printf("  gridaudio %d %d\n", c.track, static_cast<int>(c.start / std::max<Tick>(1, sceneTicks(s))));
  {
    const Clip* c = s.clip(gRec.clip);
    const Pattern* p = c ? s.pattern(c->pattern) : nullptr;
    size_t notes = 0;
    if (p)
      for (const auto& [ch, ns] : p->notes) notes += ns.size();
    int beside = 0;  // the other armed tracks' clips playing from the same moment
    for (const auto& [xt, xc] : gRec.extras)
      if (xt >= 0 && gRec.track >= 0 && a.engine.liveActive(xt) == xc && a.engine.liveOrigin(xt) == a.engine.liveOrigin(gRec.track)) ++beside;
    std::printf("  gridrec on=%d track=%d started=%d notes=%zu audio=%d audiotrack=%d pending=%d playing=%d beside=%d layer=%d\n", gRec.on ? 1 : 0, gRec.track, gRec.started ? 1 : 0, notes, gARec.on ? 1 : 0,
                gARec.track, gARec.pending ? 1 : 0, a.engine.playing() ? 1 : 0, beside, padsview::layerRecording() ? 1 : 0);
  }
  for (size_t t = 0; t < s.tracks.size(); ++t) {
    std::string ns;
    for (int k : s.tracks[t].noStop) {
      ns += (ns.empty() ? "" : ",") + std::to_string(k);
    }
    std::printf("  gtrack %zu launch %d nostop %s\n", t, static_cast<int>(s.tracks[t].launch), ns.empty() ? "-" : ns.c_str());
  }
  for (const Clip& c : s.playlist) {
    if (c.launchSet.isDefault()) {
      continue;
    }
    const FollowSpec& f = c.launchSet.follow;
    std::printf("  gclip %u mode %d quant %d legato %d follow %d a %d b %d chance %d %d time %lld linked %d\n", static_cast<unsigned>(c.id), c.launchSet.mode,
                c.launchSet.quant, c.launchSet.legato ? 1 : 0, f.on ? 1 : 0, static_cast<int>(f.a), static_cast<int>(f.b), f.chanceA, f.chanceB,
                static_cast<long long>(f.time), f.linked ? 1 : 0);
  }
  for (size_t k = 0; k < s.live.scenes.size(); ++k) {
    const SceneInfo& sc = s.live.scenes[k];
    std::printf("  gscene %zu name \"%s\" tempo %.2f sig %d/%d follow %d\n", k, sc.name.c_str(), sc.tempo, sc.sigNum, sc.sigDen, sc.follow.on ? 1 : 0);
  }
  std::fflush(stdout);
}

void devGridAsk() {
  gGridAsked = true;
  gPadsMoreAsk = true;
}
namespace {
float gSceneColX = 0;  // the scene column's centre, last drawn (dev grid report)
}
int selectedTrack(App& a) {
  const Song& s = a.doc.song();
  const int n = gridColumns(s);
  if (!a.playlist.trackSel.empty() && *a.playlist.trackSel.begin() < n) return *a.playlist.trackSel.begin();
  if (gSel.t >= 0 && gSel.t < n) return gSel.t;
  for (ObjectId id : a.playlist.selected)
    if (const Clip* c = s.clip(id); c && c->track < n) return c->track;
  return -1;
}

int newTrack(App& a, bool audio) { return newTrackAfter(a, audio, -1); }
int newTrackAfter(App& a, bool audio, int after) {
  const int t = audio ? trackmodes::addAudioTrack(a.doc, after) : trackmodes::addMidiTrack(a.doc, after);
  if (t >= 0) {
    a.playlist.trackSel = {t};
    if (gSel.t >= 0) gSel.t = t;
  }
  return t;
}
bool clipFitsTrack(const Song& s, ClipKind kind, int track) {
  if (kind == ClipKind::Automation) return true;
  if (trackmodes::isGroupTrack(s, track)) return false;
  if (trackmodes::modeOf(s, track) == TrackMode::Audio) return kind == ClipKind::Audio;
  return kind == ClipKind::Pattern;
}
// Checkpoint 52 (N51-03, N51-07): the selected tracks (or the one clicked when it is not among them).
std::vector<int> tracksFor(App& a, int track) {
  std::vector<int> sel(a.playlist.trackSel.begin(), a.playlist.trackSel.end());
  if (track >= 0 && !a.playlist.trackSel.count(track)) sel = {track};
  if (sel.empty() && selectedTrack(a) >= 0) sel = {selectedTrack(a)};
  return sel;
}
void deleteTracks(App& a, int track) {
  const std::vector<int> sel = tracksFor(a, track);
  a.later([&a, sel] {
    auto run = [&a, sel] { afterRecording(a, sel, [&a](const std::vector<int>& sel) {
      std::string why;
      if (trackmodes::deleteTracks(a.doc, sel, &why) <= 0) return a.notify(i18n::tr(why.empty() ? i18n::N_("Select the tracks to delete") : why.c_str()));
      const int n = trackmodes::usedTrackCount(a.doc.song());
      a.playlist.trackSel = {gl::clampSafe(sel.empty() ? 0 : sel.front(), 0, std::max(0, n - 1))};
    }); };
    if (sel.size() > 1) {
      a.confirm = {};
      a.confirm.open = true;
      a.confirm.title = i18n::plural(static_cast<long>(sel.size()), "Delete %d track?", "Delete %d tracks?");
      a.confirm.subtitle = i18n::tr("Their clips and unused instruments are removed. Undo brings them back.");
      a.confirm.okLabel = i18n::N_("Delete");
      a.confirm.action = std::move(run);
    } else {
      run();
    }
  });
}
void duplicateTracks(App& a, int track, bool withContent) {
  const std::vector<int> sel = tracksFor(a, track);
  a.later([&a, sel, withContent] {
    std::string why;
    const int t = trackmodes::duplicateTracks(a.doc, sel, &why, withContent);
    if (t < 0) return a.notify(i18n::tr(why.empty() ? i18n::N_("Select the tracks to duplicate") : why.c_str()));
    a.playlist.trackSel = {t};
    gSel = {};
    focusTrack(a, t);
  });
}
void backToArrangement(App& a) {
  a.engine.backToArrangement();
  if (a.engine.mode() != PlayMode::Song) a.engine.setMode(PlayMode::Song);
}

void drawClipGrid(App& a, const GridExtras* extras) {
  const auto& P = pal();
  const Song& s = a.doc.song();
  ImGui::BeginChild("##clipgrid", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
  if (gDetailFocusFrames > 0 || (gDetailWant == 1 && gDetailFocus) || ImGui::GetFrameCount() - gDetailKeysFrame < 8)
    gSelFocus = 0;  // 0.7.8: a double-click gives the keys to the clip view
  if (gSelFocus > 0) {  // C44-12: the keys stay on the grid while the clip band opens for the selected clip
    --gSelFocus;
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) ImGui::SetWindowFocus();
  }
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float dpp = pixelgrid::frameScale();  // K-276: every cell edge on a device pixel, at any interface scale
  const ImVec2 o(livegrid::snap(ImGui::GetCursorScreenPos().x, dpp), livegrid::snap(ImGui::GetCursorScreenPos().y, dpp));
  const ImVec2 av = ImGui::GetContentRegionAvail();
  const int nCols = gridColumns(s);
  const ColMap cm = colMap(s, nCols);  // checkpoint 51: folded groups' members take no column
  auto vc = [&](int t) { return t < nCols ? cm.col[static_cast<size_t>(t)] : cm.n + (t - nCols); };
  auto hiddenCol = [&](int t) { return t >= 0 && t < nCols && cm.hidden[static_cast<size_t>(t)]; };
  auto groupCol = [&](int t) { return t >= 0 && t < nCols && cm.group[static_cast<size_t>(t)]; };
  // Track columns keep one width whatever the window's (spare width stays free between the last
  // column and Main, which sits at the right edge). K-112c (round 19): one gap everywhere: kGap
  // between columns, between slot rows, under the titles and above the stop row (18 px cells).
  // (LiveGrid.h holds the geometry, so a test measures the gaps.)
  // c080-clips-c: the tile size (View > Clip tiles) sets the geometry, read once per frame.
  livegrid::tileSizeRef() = tileSizeSetting(a);
  using livegrid::kPad;
  // c080-pads-dock: the Pads window fits its columns to its width: whole columns share the room left of the
  // pinned scenes, each between about three quarters and five quarters of a tile (the scenes narrow to
  // seven tenths before a room shows no column at all), so the grid fills its panel with no hole; more
  // tracks than fit scroll a whole column at a time, with a "+N" mark at the cut edge. Clips keeps its tiles.
  static livegrid::Metrics flexM;
  struct FlexReset {
    ~FlexReset() { livegrid::metricsOverride() = nullptr; }
  } flexReset;
  bool flexNarrow = false;  // not even one column beside the scenes: they follow the columns and scroll
  bool flexNoReturns = false;  // the Pads room leaves the return columns out (see below)
  if (extras && extras->wholeColumns) {
    flexM = livegrid::metrics();
    const float minCol = std::round(flexM.colW * 0.74f), maxCol = std::round(flexM.colW * 1.25f), minMain = std::round(flexM.mainW * 0.7f);
    // the track columns' steps, left of the scenes (less 2 px: the edges snap to device pixels at any scale)
    auto room = [&](float mw) { return av.x - 2 * kPad - mw + 8 - 2; };
    // The returns pinned beside Main take whole columns of the same room: before, they were left out of the
    // count, so a Pads room of three columns (Studio at 1440 x 900 with the Browser and the Mixer open) showed
    // the three returns and no track at all, behind a "+N" pager. Up to four track columns come first: the
    // scenes narrow (to seven tenths) to make room for them, and the returns show only beside at least
    // three tracks (or every track, when there are fewer); else they stay in the Mixer.
    const int nRet = returnsShown(a) ? std::min<int>(static_cast<int>(shownReturns(s).size()), 26) : 0;
    const int nTracks = std::max(cm.n, 1);
    const int want = std::min(nTracks, 4);
    float mw = flexM.mainW;
    if (const float need = static_cast<float>(want) * minCol - room(mw); need > 0) mw = std::max(minMain, mw - need);
    const float r = room(mw);
    const int slots = static_cast<int>(r / minCol);
    flexNoReturns = nRet > 0 && slots - nRet < std::min(nTracks, 3);
    const int nRetUsed = flexNoReturns ? 0 : nRet;
    if (r >= minCol) {
      const int fit = std::max(1, std::min(nTracks + nRetUsed, slots));
      flexM.colW = std::floor(std::min(maxCol, r / static_cast<float>(fit)));
      flexM.mainW = std::floor(mw);
    } else {
      flexNarrow = true;
      flexM.colW = minCol;
      flexM.mainW = minMain;
    }
    // c080-pads-polish: the tiles grow (up to 20 px) to share the height left under the rows that fit, so the
    // grid ends at the window's foot with no band of dead space under it.
    const float footRow = extras->footH > 0 ? extras->footH + flexM.gap : 0.0f;
    const float total = av.y - 2 * kPad - flexM.titleH - flexM.gap - footRow - 2;  // the scene rows and the stop row
    const int k = static_cast<int>(total / flexM.slotH());
    if (k >= 2) flexM.cellH += std::min(20.0f, std::floor((total - static_cast<float>(k) * flexM.slotH()) / static_cast<float>(k)));
    livegrid::metricsOverride() = &flexM;
  }
  const livegrid::Metrics& G = livegrid::metrics();
  const float kTitleH = G.titleH, kGap = G.gap, kSlotH = G.slotH();
  const float kMainW = G.mainW, colW = G.colW;
  // hunt-clips2-1119: the scenes' frozen length (grid2-1118), as every slot edit uses: after a scene set 3/4 the
  // grid re-cut the live area by the new meter's bars and showed clips in the wrong rows.
  const Tick sceneT = sceneTicks(s);
  // Slots: the live area's clips by scene.
  int nScenes = s.live.areaEnd > 0 ? static_cast<int>((s.live.areaEnd + sceneT - 1) / sceneT) : 0;
  std::vector<std::vector<std::vector<int>>> slot(static_cast<size_t>(nCols));
  for (int t = 0; t < nCols; ++t) {
    slot[static_cast<size_t>(t)].resize(static_cast<size_t>(std::max(nScenes, 0)));
    for (int ci : liveClips(s, t)) {
      const int k = static_cast<int>(s.playlist[static_cast<size_t>(ci)].start / sceneT);
      if (k >= 0 && k < nScenes) slot[static_cast<size_t>(t)][static_cast<size_t>(k)].push_back(ci);
    }
  }
  // The mixer at the foot of the grid: compact strips (volume, fader and meter, pan and sends,
  // then the activator, S and arm), 110 to 260 px (round 24: about 45 % of the panel, so the sends show at 1440 as in 143, 112, 093). The slots fill the panel with
  // empty rows down to the mixer (round 25: 276, 355), every scene in use always shown.
  // K-112c (round 44): with the mixer band open under the grid (the Mixer shown in Clips) the strips
  // are drawn there only, not twice; the slots take the grid's whole height.
  // c080-clips-c: no strips under the grid: each track header carries a level meter and a volume knob (a
  // pan knob on hover), and the mixer (pans, sends, In/Out) is the detail band's third view.
  // c080-pads-dock: the Pads window's row under the stop row (its crossfader sides) takes its height off the rows.
  const float footH = extras && extras->footH > 0 ? extras->footH : 0.0f;
  const int rowsFit = std::max(1, static_cast<int>((av.y - kPad * 2 - kTitleH - kGap - kSlotH - (footH > 0 ? footH + kGap : 0.0f)) / kSlotH));  // and the stop row
  // N46-12 (C44-23 part 3): a set shows its scenes, and at least the reference new set's eight; the
  // panel under them stays clear down to the stop row (no longer as many rows as the window holds).
  // Checkpoint 58 (N57-05): and empty slot rows down to the stop row, as the reference's (no dead band
  // under the last scene on a tall window); they are drawn, not stored.
  const int rows = std::max({nScenes, 8, rowsFit});
  const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(a.now) * 8.0f);
  static ObjectId held = kNoId;
  static std::pair<int, int> dragFrom{-1, -1};  // K-287: the slot (track, scene) a press started on
  static bool keepMulti = false;                 // grid2-1118: the press kept a multi-slot selection
  static bool banding = false;                   // grid2-1118: a rubber band from an empty slot
  static ImVec2 bandFrom;
  static int titleDrag = -1;                     // K-112c (round 39): a column dragged by its title (moves the track)
  const ImVec2 m = ImGui::GetIO().MousePos;
  // N45-04: only the scene rows scroll up and down: the titles stay at the top and the stop row and
  // the mixer under them at the foot, as the reference's Session view (101, 143). `oyPin` is the
  // grid's origin with the vertical scroll taken out; the rows keep o.y.
  const float scrollY = ImGui::GetScrollY();
  const float oyPin = o.y + scrollY;
  const float y0 = livegrid::titleY(oyPin, dpp), yT1 = livegrid::titleBottom(oyPin, dpp);
  const pixelgrid::Span stopSpan = livegrid::row(oyPin, rowsFit, dpp);  // the stop row, pinned under the rows that fit
  const float slotsY0 = yT1 + kGap, slotsY1 = stopSpan.x0 - kGap;      // where scene rows show
  auto rowShown = [&](const pixelgrid::Span& rs) { return rs.x1 > slotsY0 && rs.x0 < slotsY1; };
  const float fs = theme::kFontCaption + 1;
  auto column = [&](int t) { return livegrid::columnX(o.x, vc(t), dpp); };
  // C44-19: Main (the scenes and Stop all) stands pinned at the window's right edge and the returns
  // beside it, as 101, 112 and 357; the track columns scroll under them (clipped at the returns), and
  // the content is as wide as the tracks, a free column and the pinned part, so the last track
  // scrolls into view next to them. (K-112c round 36: the shift is whole columns' worth of snapped
  // space, so each return keeps the K-276 column span and gaps.)
  const float scrollX = ImGui::GetScrollX();
  const float visX0 = o.x + scrollX;
  float retShift = 0.0f;
  int nFit = 0;
  {
    const std::vector<size_t> rets = shownReturns(s);
    nFit = returnsShown(a) && !flexNoReturns ? std::min<int>(static_cast<int>(rets.size()), 26) : 0;
  }
  // c080-clips-c: pinned at the right edge, or right after a one-column drop column when the tracks leave room.
  // c080-pads-dock (user 2026-11-30): pinned at the right edge; the columns fill from the left and scroll under it.
  float mainX = livegrid::sceneX(visX0, av.x, dpp);
  // c080-pads-dock: a Pads room too narrow for one column beside the scenes: they follow the tracks and scroll with them.
  if (flexNarrow) mainX = livegrid::columnX(o.x, cm.n + nFit, dpp);
  // c080-pads-dock: the Pads grid scrolls a whole column at a time (the way the scroll moved, once the pointer lets go).
  if (extras && extras->wholeColumns && !flexNarrow && colW > 0) {
    static float prevX = 0.0f;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      const float c = scrollX / colW;
      const float step = scrollX > prevX + 0.5f ? std::ceil(c) : scrollX < prevX - 0.5f ? std::floor(c) : std::round(c);
      const float want = std::min(step * colW, ImGui::GetScrollMaxX());
      if (std::fabs(want - scrollX) > 0.5f) ImGui::SetScrollX(want);
      prevX = want;
    } else {
      prevX = scrollX;
    }
  }
  if (nFit > 0) retShift = livegrid::snap(mainX - column(nCols + nFit), dpp);
  auto retColumn = [&](int i) { return livegrid::column(o.x + retShift, cm.n + i, dpp); };
  const float pinX0 = nFit > 0 ? retColumn(0).x0 : mainX;  // the pinned part's left edge
  const float trackClipX1 = pinX0 - kGap;                    // track columns end here
  // K-112c (round 43): the free column between the last track and the returns (or Main), where
  // files and instruments dropped make new tracks (101, 069, 375, empty02).
  const float freeX0 = column(nCols), freeX1 = trackClipX1;
  // N47-18: a column cut by the pinned part to a sliver (under half its width) is not shown at all:
  // the last whole column ends where the returns begin (455, 457).
  float gridClipX1 = trackClipX1;
  for (int t = 0; t < nCols; ++t) {
    const pixelgrid::Span cs = livegrid::column(o.x, vc(t), dpp);
    // c080-pads-dock: the Pads window shows whole columns only (a cut one scrolls into view).
    const bool whole = extras && extras->wholeColumns;
    const bool cut = whole ? cs.x1 > trackClipX1 + 1.0f : trackClipX1 - cs.x0 < cs.w() * 0.5f;  // (whole: a snapped pixel over is not a cut)
    if (cs.x0 < trackClipX1 && cs.x1 > trackClipX1 && cut) gridClipX1 = cs.x0;
  }
  // c080-clips-c: a header is two rows: the name on the track's colour, then a meter row: the mixer track's
  // level meter and its volume knob at the right; pointing at the row (or turning it) shows a pan knob
  // between them, calm at rest. Sends and In/Out stay in the Mixer view (the band's third view).
  const float nameY1 = livegrid::nameBottom(oyPin, dpp), headTopH = nameY1 - y0;
  auto meterRow = [&](const MixerTrack* hm, float x, float w, const char* volHint, int t = -1) {
    dl->AddRectFilled(ImVec2(x, nameY1), ImVec2(x + w, yT1), P.surface700, 0.0f);
    // hunt-clips4-1119 (the strips' drop, kept with them gone): a plugin dragged from the browser onto a
    // header's meter row goes where its title would put it (a track's instrument, an effect on its mixer
    // track); on a return or Main, an effect into its first free slot.
    if (ImGui::GetDragDropPayload() && (t >= 0 || hm) &&
        ImGui::BeginDragDropTargetCustom(ImRect(x, nameY1, x + w, yT1), ImGui::GetID("##meterdrop"))) {
      browserui::DropPlace place;
      if (t >= 0) {
        place.track = t;
        browserui::acceptPluginDrop(a, browse::DropTarget::Playlist, place);
      } else {
        place.mixer = hm->id;
        browserui::acceptPluginDrop(a, browse::DropTarget::MixerTrack, place);
      }
      ImGui::EndDragDropTarget();
    }
    if (!hm && t >= 0) {
      // c080-pads-polish: a track that plays into several mixer tracks (a pattern whose channels each have their
      // own) has no one fader: its row shows the loudest of their levels and, in the knob's place, a muted ring
      // with how many it reaches (the Mixer sets each), so every header's second row reads the same.
      const std::vector<ObjectId> ids = trackmodes::playedMixers(s, t);
      if (ids.empty()) return;
      const float kr = ui::kKnobMinRadius, my = std::round((nameY1 + yT1) * 0.5f);  // GitHub #91 (was 8)
      const float kx = std::round(x + w - 6 - 2 * kr);
      const float mx0 = x + 6, mx1 = kx - 8;
      dl->AddRectFilled(ImVec2(mx0, my - 4), ImVec2(mx1, my + 4), P.dark ? P.field : P.surface950, 1.0f);
      float pl = 0, pr = 0;
      for (ObjectId id : ids) {
        const mixmeters::Reading r = mixmeters::get(a, id);
        pl = std::max(pl, r.peakL), pr = std::max(pr, r.peakR);
      }
      const LevelMeter& lm = clipsMeterRun((uint64_t{1} << 60) | static_cast<uint64_t>(t), pl, pr);
      for (int c = 0; c < 2; ++c) {
        const float db = lm.levelDb(c);
        const float v = db > LevelMeter::kFloorDb ? clipsmeter::pos(db) : 0.0f;
        const float yy = my - 3 + static_cast<float>(c) * 4;
        if (v > 0)
          dl->AddRectFilled(ImVec2(mx0 + 1, yy), ImVec2(mx0 + 1 + v * (mx1 - mx0 - 2), yy + 2), db > 0 ? P.meterHigh : db > clipsmeter::kYellowDb ? P.meterMid : P.meterLow);
      }
      const ImVec2 kc(kx + kr, my);
      dl->AddCircle(kc, kr - 0.5f, P.textFaint, 20, 1.0f);
      char num[8];
      std::snprintf(num, sizeof num, "%d", static_cast<int>(std::min<size_t>(ids.size(), 99)));
      const float nfs = theme::kFontLabel;
      const ImVec2 ns = a.fontRegular->CalcTextSizeA(nfs, FLT_MAX, 0, num);
      dl->AddText(a.fontRegular, nfs, ImVec2(std::round(kc.x - ns.x * 0.5f), std::round(kc.y - ns.y * 0.5f)), P.textDim, num);
      if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(ImVec2(x, nameY1), ImVec2(x + w, yT1), false))
        ui::Hint(i18n::plural(static_cast<long>(ids.size()), "This track plays into %d mixer track: its level shows here; set it in the Mixer",
                              "This track plays into %d mixer tracks (its channels' own): the loudest shows here; set each in the Mixer").c_str());
      return;
    }
    if (!hm) return;
    static ImGuiID panHeld = 0;  // the pan knob being turned stays when the pointer leaves its row
    const float kr = ui::kKnobMinRadius, my = std::round((nameY1 + yT1) * 0.5f);  // GitHub #91 (was 8)
    const float kx = std::round(x + w - 6 - 2 * kr), px = kx - 4 - 2 * kr;
    const ImGuiID pid = ImGui::GetID("##hpan");
    const bool rowHov = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(ImVec2(x, nameY1), ImVec2(x + w, yT1), false);
    const bool panOn = (rowHov && ImGui::GetActiveID() == 0) || panHeld == pid;
    const float mx0 = x + 6, mx1 = (panOn ? px : kx) - 8;
    dl->AddRectFilled(ImVec2(mx0, my - 4), ImVec2(mx1, my + 4), P.dark ? P.field : P.surface950, 1.0f);
    const mixmeters::Reading r = mixmeters::get(a, hm->id);
    const LevelMeter& lm = clipsMeterRun((uint64_t{1} << 61) | hm->id, r.peakL, r.peakR);
    for (int c = 0; c < 2; ++c) {
      const float db = lm.levelDb(c);
      const float v = db > LevelMeter::kFloorDb ? clipsmeter::pos(db) : 0.0f;
      const float yy = my - 3 + static_cast<float>(c) * 4;
      if (v > 0)
        dl->AddRectFilled(ImVec2(mx0 + 1, yy), ImVec2(mx0 + 1 + v * (mx1 - mx0 - 2), yy + 2), db > 0 ? P.meterHigh : db > clipsmeter::kYellowDb ? P.meterMid : P.meterLow);
    }
    if (panOn) {
      ImGui::SetCursorScreenPos(ImVec2(px, my - kr));
      ui::ParamKnob("##hpan", mixerParam(hm->id, MixerParam::Pan), kr, nullptr, true);
      ui::Hint("Pan (the mixer track's pan; the Mixer view has its sends)");
      if (ImGui::IsItemActive()) panHeld = pid;
      else if (panHeld == pid) panHeld = 0;
    }
    ImGui::SetCursorScreenPos(ImVec2(kx, my - kr));
    ui::ParamKnob("##hvol", mixerParam(hm->id, MixerParam::Volume), kr, nullptr, false);
    ui::Hint(volHint);
    // A right-click on the row's free space: the mixer track's menu (as the strips under the grid had, GitHub #58).
    if (const int mi = s.mixerIndex(hm->id); mi > 0) {
      if (rowHov && !ImGui::IsAnyItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##clipsmixmenu");
      if (ImGui::BeginPopup("##clipsmixmenu")) {
        if (const int mj = a.doc.song().mixerIndex(hm->id); mj > 0) mixerTrackMenu(a, static_cast<size_t>(mj));
        ImGui::EndPopup();
      }
    }
  };
  // c080-clips-c: a tile's launch key: an inset block at its left, darker than the tile (darker still while the
  // clip plays, waits or records), the play triangle (or the record dot) on its centre, sized to the tile.
  auto launchKey = [&](ImVec2 q0, ImVec2 q1, ImU32 fill, float shade, bool rec, ImU32 col) {
    dl->AddRectFilled(ImVec2(q0.x + 2.0f, q0.y + 2.0f), ImVec2(q0.x + G.launchW - 0.5f, q1.y - 2.0f), theme::mix(fill, pal().ink, shade));
    const ImVec2 bc(std::round(q0.x + G.launchCx), std::round((q0.y + q1.y) * 0.5f));
    const float ih = std::clamp(std::round((q1.y - q0.y) * 0.35f), 8.0f, 18.0f);
    if (rec) ui::drawIconFitC(dl, ui::Icon::Record, bc, ImVec2(ih * 0.86f, ih * 0.86f), col);
    else ui::drawIconFit(dl, ui::Icon::Play, ImVec2(bc.x - std::round(ih * 0.36f), bc.y - ih * 0.5f), ImVec2(bc.x + std::round(ih * 0.43f), bc.y + ih * 0.5f), col);
  };
  // c080-pads-dock / c080-pads-polish: in the Pads grid, columns scrolled out of view show as a small "< N" / "N >"
  // mark at the right end of the name row of the first / last column in view (a click scrolls one column that
  // way). Their hit areas come before the headers' own, so a click on one never selects the track under it, and
  // the names beside them end before them.
  struct MoreChip {
    int n = 0, col = -1;
    bool right = false, hov = false;
    ImVec2 a, b;
  };
  MoreChip moreChip[2];
  std::vector<float> nameReserve(static_cast<size_t>(nCols), 0.0f);
  if (extras && extras->wholeColumns && !flexNarrow) {
    int firstVis = -1, lastVis = -1;
    for (int t = 0; t < nCols; ++t) {
      if (hiddenCol(t)) continue;
      const pixelgrid::Span cs = livegrid::column(o.x, vc(t), dpp);
      if (cs.x0 < visX0 + kPad - 0.5f) ++moreChip[0].n;
      else if (cs.x0 >= gridClipX1 - 0.5f) ++moreChip[1].n;
      else {
        if (firstVis < 0 || cs.x0 < livegrid::column(o.x, vc(firstVis), dpp).x0) firstVis = t;
        if (lastVis < 0 || cs.x0 > livegrid::column(o.x, vc(lastVis), dpp).x0) lastVis = t;
      }
    }
    const float ch = std::round(headTopH - 8), cy = std::round(y0 + (headTopH - ch) * 0.5f);
    float rightEnd[2] = {0, 0};
    for (int i = 1; i >= 0; --i) {  // the right mark first: a lone column in view carries both, "< N" left of "N >"
      MoreChip& c = moreChip[i];
      c.right = i == 1;
      c.col = c.right ? lastVis : firstVis;
      if (c.n <= 0 || c.col < 0) continue;
      char num[12];
      std::snprintf(num, sizeof num, "%d", c.n);
      const float cw = std::round(ImGui::CalcTextSize(num).x + 24);
      const pixelgrid::Span cs = livegrid::column(o.x, vc(c.col), dpp);
      const float x1 = c.right || moreChip[1].col != c.col || moreChip[1].n <= 0 ? cs.x1 - 4 : rightEnd[1] - 3;
      c.a = ImVec2(std::round(x1 - cw), cy);
      c.b = ImVec2(std::round(x1), cy + ch);
      rightEnd[i] = c.a.x;
      nameReserve[static_cast<size_t>(c.col)] = std::max(nameReserve[static_cast<size_t>(c.col)], cs.x1 - c.a.x + 2);
      ImGui::SetCursorScreenPos(c.a);
      ImGui::PushID(c.right ? "##moreR" : "##moreL");
      if (ImGui::InvisibleButton("##more", ImVec2(c.b.x - c.a.x, c.b.y - c.a.y))) ImGui::SetScrollX(std::max(0.0f, scrollX + (c.right ? colW : -colW)));
      c.hov = ImGui::IsItemHovered();
      ImGui::PopID();
      if (c.hov)
        ui::Hint(c.right ? i18n::plural(c.n, "%d more track to the right: click to scroll one column", "%d more tracks to the right: click to scroll one column").c_str()
                         : i18n::plural(c.n, "%d more track to the left: click to scroll one column", "%d more tracks to the left: click to scroll one column").c_str());
    }
  }
  ImGui::PushClipRect(ImVec2(visX0, -1e6f), ImVec2(std::max(visX0, gridClipX1), 1e6f), true);  // the track columns (popped after the stop row)
  for (int t = 0; t < nCols; ++t) {
    if (hiddenCol(t)) continue;
    const PlaylistTrack& tr = s.tracks[static_cast<size_t>(t)];
    const pixelgrid::Span cs = livegrid::column(o.x, vc(t), dpp);
    const float x = cs.x0, w = cs.w();  // K-112c: columns kGap apart, square slots, as the refs
    ImGui::PushID(t);
    // Title: the track's colour and name (a click selects the track, as a header does).
    const ImU32 tc = theme::content(tr.color);
    const bool sel = a.playlist.trackSel.count(t) > 0;
    dl->AddRectFilled(ImVec2(x, y0), ImVec2(x + w, nameY1), tc, 0.0f);
    // K-112c (round 32): a peer's pointer on this track's header (arrangement, any layout) lands on its title here.
    canchor::publishRect(canchor::PlaylistHeader, static_cast<uint32_t>(t), 0, ImVec2(x, y0), ImVec2(x + w, yT1));
    if (sel) {  // K-276: the ring stroked wholly inside the title
      const float in = pixelgrid::strokeIn(1.5f);
      dl->AddRect(ImVec2(x + in, y0 + in), ImVec2(x + w - in, yT1 - in), P.text, 0.0f, 1.5f, 0);
    }
    const std::string name = playlistTrackName(s, static_cast<size_t>(t));  // K-112c (round 30): the name alone (357, 093, 143)
    theme::textEllipsis(dl, a.fontBold ? a.fontBold : a.fontRegular, fs, ImVec2(x + 6, theme::textTop(a.fontRegular, fs, y0, headTopH)),
                        w - (groupCol(t) ? 26 : 10) - nameReserve[static_cast<size_t>(t)], theme::contrastText(tc), name.c_str());
    const bool onFold = groupCol(t) && m.x >= x + w - 18 && m.y >= y0 && m.y < nameY1;
    if (groupCol(t)) {  // checkpoint 51: the group's fold button at the name row's right end
      const float fx = x + w - 16, cy = std::round((y0 + nameY1) * 0.5f);
      const ImU32 ink = theme::withAlpha(theme::contrastText(tc), onFold ? 1.0f : 0.8f);
      // A ringed fold button (149, 172): pointing right while folded, down while open.
      ui::drawIconFitC(dl, tr.gridFolded ? ui::Icon::CircleCaretRight : ui::Icon::CircleCaretDown, ImVec2(std::round(fx + 7.5f), cy), ImVec2(13.0f, 13.0f), ink);
    }
    ImGui::SetCursorScreenPos(ImVec2(x, y0));
    if (ImGui::InvisibleButton("##title", ImVec2(w, headTopH))) {
      if (onFold) {
        const bool f = !tr.gridFolded;  // S01: the grid folds on its own, as the reference's views
        a.later([&a, t, f] {
          a.doc.editPlaylistTrack(t, f ? "fold group" : "unfold group", [f](PlaylistTrack& x) { x.gridFolded = f; });
          foldedSelection(a, t, true);
        });
      } else {
        // Checkpoint 51: Shift adds the tracks between (from the first selected), Cmd adds or takes
        // one, as the reference's titles (the selection Cmd+G groups).
        const ImGuiIO& io = ImGui::GetIO();
        static int anchor = -1;  // S06: Shift ranges from the last title clicked, as the reference's
        if (io.KeyShift && !a.playlist.trackSel.empty()) {
          const int from = a.playlist.trackSel.count(anchor) ? anchor : *a.playlist.trackSel.begin();
          a.playlist.trackSel.clear();
          for (int u = std::min(from, t); u <= std::max(from, t); ++u)
            if (!hiddenCol(u)) a.playlist.trackSel.insert(u);
          if (a.playlist.trackSel.empty()) a.playlist.trackSel = {t};
          anchor = from;
        } else if ((io.KeySuper || io.KeyCtrl) && !a.playlist.trackSel.empty()) {
          if (!a.playlist.trackSel.erase(t)) a.playlist.trackSel.insert(t);
          anchor = t;
        } else {
          a.playlist.trackSel = {t};
          anchor = t;
        }
        gSel = {};  // checkpoint 52 (N51-07): the title has the keys (Delete, Cmd+D), not a slot
        focusTrack(a, t);
        trackChosen();  // 0.7.8: the detail spot shows the track's devices
      }
    }
    if (ImGui::BeginPopupContextItem("##trlive")) {
      playlistTrackMenu(a, t);  // the track's whole menu (its launch settings under Live settings)
      if (extras && extras->titleMenu) {
        ImGui::Separator();
        extras->titleMenu(t);
      }
      ImGui::EndPopup();
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 6.0f)) titleDrag = t;  // K-112c (round 39)
    ui::Hint(onFold          ? "Fold: shows or hides the group's tracks"
             : groupCol(t) ? "The group: click selects it (its devices show below), drag to move it with its tracks, right-click: its menu"
                           : "The track: click selects it (its devices show below), drag to move it, right-click: the track's menu");
    meterRow(trackmodes::playedMixer(s, t), x, w, groupCol(t) ? i18n::N_("Volume (the group's mixer fader)") : i18n::N_("Volume (the track's mixer fader)"), t);
    if (groupCol(t)) {  // checkpoint 51: a group's slots launch its tracks' clips of the scene
      const int g1 = std::min(nCols - 1, t + tr.groupSize);
      ImGui::PushClipRect(ImVec2(visX0, slotsY0), ImVec2(std::max(visX0, trackClipX1), std::max(slotsY0, slotsY1)), true);
      for (int k = 0; k < rows; ++k) {
        const pixelgrid::Span rs = livegrid::row(o.y, k, dpp);
        if (!rowShown(rs)) continue;
        const ImVec2 q0(x, rs.x0), q1(x + w, rs.x1);
        std::vector<const Clip*> mem;
        bool any = false, anyOn = false, anyQueued = false;
        for (int u = t + 1; u <= g1; ++u) {
          const std::vector<int>* in = k < nScenes ? &slot[static_cast<size_t>(u)][static_cast<size_t>(k)] : nullptr;
          const Clip* c = in && !in->empty() ? &s.playlist[static_cast<size_t>(in->front())] : nullptr;
          mem.push_back(c);
          any = any || c;
          anyOn = anyOn || (c && a.engine.liveActive(u) == c->id);
          anyQueued = anyQueued || (c && a.engine.liveQueued(u) == c->id);
        }
        ImGui::PushID(k);
        ImGui::SetCursorScreenPos(q0);
        ImGui::InvisibleButton("##gslot", ImVec2(w, q1.y - q0.y));
        const bool hov = ImGui::IsItemHovered(), onButton = m.x < q0.x + G.launchW;
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && onButton)
          for (int u = t + 1; u <= g1; ++u) {
            const Clip* c = mem[static_cast<size_t>(u - t - 1)];
            if (c) launch(a, c->id);
            else a.engine.stopLiveTrack(u);
          }
        const float cyy = std::round((q0.y + q1.y) * 0.5f);
        if (any) {
          // As the reference's group slot (149, 172): a plain cell a shade up from an empty slot, its
          // launch button, and a small hatched square in the group's colour at the right end.
          const ImU32 base = P.surface600;
          dl->AddRectFilled(q0, q1, hov && !onButton ? theme::mix(base, P.paper, 0.08f) : base, 0.0f);
          const float ri = pixelgrid::strokeIn(2.0f);
          if (anyOn) dl->AddRect(ImVec2(q0.x + ri, q0.y + ri), ImVec2(q1.x - ri, q1.y - ri), P.launch, 0.0f, 0, 2.0f);
          else if (anyQueued) dl->AddRect(ImVec2(q0.x + ri, q0.y + ri), ImVec2(q1.x - ri, q1.y - ri), theme::withAlpha(P.launch, 0.35f + 0.65f * pulse), 0.0f, 0, 2.0f);
          {
            const float hs = std::min(16.0f, std::round(q1.y - q0.y - 6)), hx1 = std::round(q1.x - 6), hx0 = hx1 - hs, hy0 = std::round(cyy - hs * 0.5f);
            const ImU32 gc = theme::content(tr.color);
            dl->AddRectFilled(ImVec2(hx0, hy0), ImVec2(hx1, hy0 + hs), theme::mix(gc, base, 0.55f), 0.0f);
            dl->PushClipRect(ImVec2(hx0, hy0), ImVec2(hx1, hy0 + hs), true);
            for (float d = -hs; d < hs; d += 4.0f) dl->AddLine(ImVec2(hx0 + d, hy0 + hs), ImVec2(hx0 + d + hs, hy0), gc, 1.6f);
            dl->PopClipRect();
          }
          const ImU32 ink = theme::contrastText(base);
          launchKey(q0, q1, base, anyOn || anyQueued ? 0.55f : hov && onButton ? 0.30f : 0.18f, false,
                    anyOn ? P.launch : theme::withAlpha(ink, hov && onButton ? 1.0f : 0.75f));
          ui::Hint(onButton ? "Launch: plays the group's clips in this scene (its tracks with an empty slot stop)" : "Group slot: the clips of the group's tracks in this scene");
        } else {
          dl->AddRectFilled(q0, q1, hov ? P.surface700 : P.surface800, 0.0f);
          ui::drawIconFitC(dl, ui::Icon::Stop, ImVec2(std::round(q0.x + G.launchCx), cyy), ImVec2(7.0f, 7.0f), hov && onButton ? P.text : hov ? P.textDim : P.textFaint);
          ui::Hint(onButton ? "Stop: stops the group's tracks" : "Group slot: none of the group's tracks has a clip in this scene");
        }
        if (gSel.t == t && gSel.k == k) dl->AddRect(q0, q1, P.text, 0.0f, 0, 1.5f);  // S11: the selected (keyboard) slot
        ImGui::PopID();
      }
      ImGui::PopClipRect();
      ImGui::PopID();
      continue;
    }
    const ObjectId act = a.engine.liveActive(t), que = a.engine.liveQueued(t);
    const bool autoArmed = trackArmed(a, t) && !s.tracks[static_cast<size_t>(t)].locked;  // N47-10: its empty slots record
    ImGui::PushClipRect(ImVec2(visX0, slotsY0), ImVec2(std::max(visX0, trackClipX1), std::max(slotsY0, slotsY1)), true);  // N45-04
    for (int k = 0; k < rows; ++k) {
      const pixelgrid::Span rs = livegrid::row(o.y, k, dpp);
      if (!rowShown(rs)) continue;
      const float sy = rs.x0;
      const ImVec2 q0(x, sy), q1(x + w, rs.x1);
      ImGui::PushID(k);
      ImGui::SetCursorScreenPos(q0);
      ImGui::InvisibleButton("##slot", ImVec2(w, q1.y - q0.y), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
      const bool hov = ImGui::IsItemHovered(), pressed = ImGui::IsItemActive();  // K-112c (round 31): a press sinks the slot
      // C44-11: the launch triangle (or an empty slot's stop square) has a cell of its own at the left;
      // a press anywhere else selects the slot, opens its menu or starts a drag, and launches nothing.
      const bool onButton = m.x < q0.x + G.launchW;  // c080-clips-c: the tile's launch key
      const std::vector<int>* in = k < nScenes ? &slot[static_cast<size_t>(t)][static_cast<size_t>(k)] : nullptr;
      if (ImGui::IsItemActivated() || (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
        // grid2-1118: Shift-click selects the range, Cmd-click adds or removes the slot; a press on a slot
        // of a multi-slot selection keeps it (a drag moves them all; a click alone selects that slot).
        const ImGuiIO& kio = ImGui::GetIO();
        const bool right = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
        keepMulti = false;
        if (!right && !onButton && kio.KeyShift) {
          extendSelection(a, t, k);
        } else if (!right && !onButton && (kio.KeyCtrl || kio.KeySuper)) {
          toggleSelection(a, t, k);
        } else if (!gMulti.empty() && slotSelected(t, k) && !onButton && in && !in->empty()) {
          keepMulti = !right;
          gSel = {t, k};
        } else {
          selectSlot(a, t, k);
        }
        if (!right && !onButton && !kio.KeyShift && !kio.KeyCtrl && !kio.KeySuper && (!in || in->empty())) {
          bandFrom = m;  // an empty slot's body: a rubber band
          banding = true;
        }
        if (right) {
          ImGui::OpenPopup("##slotmenu");
        }
      }
      const bool selSlot = slotSelected(t, k);
      if (in && !in->empty()) {
        const Clip& c = s.playlist[static_cast<size_t>(in->front())];
        const bool recording = gRec.on && gRec.clip == c.id;  // checkpoint 48: Session record runs into it
        if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
          if (onButton && recording) {
            stopSessionRecord(a);  // as the reference: its launch button ends the recording, the clip plays on
          } else if (onButton) {
            launch(a, c.id);
            held = c.id;
          }
          dragFrom = {t, k};  // K-287: dragged onto another slot, the clip moves there
        }
        if (ImGui::BeginPopup("##slotmenu")) {  // the clip's menu: its edits, then the arrangement's clip menu
          slotEditItems(a, t, k, true);
          ImGui::Separator();
          gClipMenuFromSlot = true;  // N46-08: one edit block (the slot's)
          devArrangementClipMenu(a, c.id);
          gClipMenuFromSlot = false;
          if (extras && extras->slotMenu) {
            ImGui::Separator();
            extras->slotMenu(t, k);
          }
          ImGui::EndPopup();
        }
        const bool on = act == c.id, waiting = que == c.id;
        // C44-12: a deactivated clip (its activator key) is drawn grey.
        const ImU32 base = c.muted ? theme::mix(theme::content(clipColour(s, c)), P.surface700, 0.75f) : theme::content(clipColour(s, c));
        const ImU32 fill = pressed && !on ? theme::mix(base, pal().ink, 0.14f) : hov && !on ? theme::mix(base, P.paper, 0.12f) : base;
        dl->AddRectFilled(q0, q1, fill, 0.0f);
        // K-276: the 2 px ring stroked wholly inside the cell (centred on its edge it reached into the gap).
        const float ri = pixelgrid::strokeIn(2.0f);
        const ImVec2 r0(q0.x + ri, q0.y + ri), r1(q1.x - ri, q1.y - ri);
        if (on) dl->AddRect(r0, r1, recording ? P.arm : P.launch, 0.0f, 2.0f, 0);  // checkpoint 48: red while it records
        // K-112c (round 32): a collaborator's change to the clip flashes its slot, as the arrangement's clips.
        if (ImU32 fc = 0; const float fl = collabui::flash(a, "playlist/#" + std::to_string(c.id), &fc))
          dl->AddRect(r0, r1, theme::withAlpha(fc, fl), 0.0f, 0, 2.0f);
        if (waiting) dl->AddRect(r0, r1, theme::withAlpha(P.launch, 0.35f + 0.65f * pulse), 0.0f, 2.0f, 0);
        if (selSlot && !on && !waiting) dl->AddRect(r0, r1, P.text, 0.0f, 0, 1.5f);  // the selected slot
        const ImU32 ink = theme::contrastText(fill);
        const float cyy = (q0.y + q1.y) * 0.5f;
        // c080-clips-c ("Stage tiles"): the launch key at the left (N46-11: a playing clip's triangle turns the
        // launch green, a queued one blinks it), the clip's name in bold, and on normal and large tiles a
        // second line with its length in bars and, while it plays, a thin bar filling once per pass of the
        // clip; a compact tile is one line, its pass a hairline along its foot.
        launchKey(q0, q1, fill, on || waiting || recording ? 0.55f : hov && onButton ? 0.30f : 0.18f, recording,
                  recording ? P.arm
                  : on      ? P.launch
                  : waiting ? theme::withAlpha(P.launch, 0.35f + 0.65f * pulse)
                            : theme::withAlpha(ink, hov && onButton ? 1.0f : 0.75f));
        std::string lbl = clipLabel(s, c);
        if (in->size() > 1) lbl += " +" + std::to_string(in->size() - 1);
        const bool follows = c.launchSet.follow.on;  // grid2-1118: a clip with follow actions has a mark at its right end
        const int size = livegrid::tileSize();
        const float tx = q0.x + G.launchW + 8, tw = q1.x - tx - (follows ? 22 : 8);
        const float nameFs = size == livegrid::kTilesCompact ? theme::kFontCaption + 1 : size == livegrid::kTilesLarge ? theme::kFontCaption + 3 : theme::kFontCaption + 2;
        ImFont* bold = a.fontBold ? a.fontBold : a.fontRegular;
        const float nameY = size == livegrid::kTilesCompact ? theme::textTop(bold, nameFs, cyy, 0) : std::round(q0.y + (size == livegrid::kTilesLarge ? 8 : 5));
        theme::textEllipsis(dl, bold, nameFs, ImVec2(tx, nameY), tw, ink, lbl.c_str());
        const Tick len = std::max<Tick>(1, s.clipLength(c));
        const double pass = on ? std::fmod(std::max(0.0, a.engine.position() - static_cast<double>(a.engine.liveOrigin(t))), static_cast<double>(len)) / static_cast<double>(len) : 0.0;
        if (size == livegrid::kTilesCompact) {
          if (on) {
            const float px0 = tx, px1 = q1.x - 6, py = std::round(q1.y - 4);
            dl->AddRectFilled(ImVec2(px0, py), ImVec2(px0 + std::max(2.0f, static_cast<float>(pass) * (px1 - px0)), py + 2), theme::withAlpha(ink, 0.8f), 1.0f);
          }
        } else {
          const Tick bar = std::max<Tick>(1, s.barTicks());
          char sub[48];
          const double bars = static_cast<double>(len) / static_cast<double>(bar);
          if (std::fabs(bars - std::round(bars)) < 1e-6) std::snprintf(sub, sizeof sub, "%s", i18n::plural(std::lround(bars), "%d bar", "%d bars").c_str());
          else std::snprintf(sub, sizeof sub, "%.2f %s", bars, i18n::tr("bars"));
          const float foot = size == livegrid::kTilesLarge ? 10.0f : 7.0f;
          const float sy = std::round(q1.y - foot - theme::kFontLabel);
          dl->AddText(a.fontRegular, theme::kFontLabel, ImVec2(tx, sy), theme::withAlpha(ink, 0.72f), sub);
          // The pass through the clip: a thin bar beside the length (empty at rest).
          const float bh = size == livegrid::kTilesLarge ? 4.0f : 3.0f;
          const float px0 = tx + a.fontRegular->CalcTextSizeA(theme::kFontLabel, 1e9f, 0, sub).x + 8, px1 = q1.x - 8;
          const float py = std::round(sy + theme::kFontLabel * 0.5f - bh * 0.5f + 1);
          if (px1 - px0 > 16) {
            dl->AddRectFilled(ImVec2(px0, py), ImVec2(px1, py + bh), theme::withAlpha(ink, 0.18f), bh * 0.5f);
            if (on) dl->AddRectFilled(ImVec2(px0, py), ImVec2(px0 + std::max(3.0f, static_cast<float>(pass) * (px1 - px0)), py + bh), ink, bh * 0.5f);
          }
        }
        if (follows) {
          const float fy = size == livegrid::kTilesCompact ? std::round(cyy) : std::round(nameY + nameFs * 0.5f + 1);
          ui::drawIconFitC(dl, ui::Icon::FollowAction, ImVec2(std::round(q1.x - 12.0f), fy), ImVec2(10.0f, 9.0f), theme::withAlpha(ink, 0.75f));
        }
        ui::Hint(onButton && recording ? "Recording: click to stop recording (the clip plays on)"
                 : onButton            ? "Launch: plays the clip at the track's launch grid (Enter launches the selected slot)"
                                       : "Clip: click selects it, drag moves it, double-click shows it in the clip band, right-click: its menu");
        if (hov && !onButton && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
          if (extras && extras->clipOpened) extras->clipOpened(c.id);  // c080-pads-dock: the Pads window's own
          else clipChosen(true);  // 0.7.8: shown with the keys (once the button is up)
        }
      } else {
        // An empty slot's stop square stops the track; the rest of it selects the slot (a
        // double-click there makes a MIDI clip on a MIDI track, C44-13).
        // Checkpoint 48: the selected MIDI track is armed for notes (the reference arms the selected
        // track for its keyboard): its empty slots show a record button, which records a new clip there.
        const bool recButton = autoArmed;
        const bool stopButton = trackmodes::hasStopButton(s, t, k);  // grid2-1118: removable (Cmd+E)
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && onButton) {
          if (gARec.on && k == gARec.slot && recButton) {
            stopSessionRecord(a);  // N48-02: its button ends the recording
          } else if (recButton) {
            a.later([&a, t, k] { startSessionRecord(a, t, k); });
          } else if (stopButton) {
            a.engine.stopLiveTrack(t);
          }
        }
        if (hov && !onButton && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) a.later([&a, t, k] { newMidiClip(a, t, k); });
        if (ImGui::BeginPopup("##slotmenu")) {  // C44-14: Paste, Insert MIDI clip, Insert scene
          slotEditItems(a, t, k, false);
          if (extras && extras->slotMenu) {
            ImGui::Separator();
            extras->slotMenu(t, k);
          }
          ImGui::EndPopup();
        }
        dl->AddRectFilled(q0, q1, pressed ? P.surface600 : hov ? P.surface700 : P.surface800, 0.0f);
        if (gARec.on && k == gARec.slot && trackmodes::modeOf(s, t) == TrackMode::Audio && trackArmed(a, t)) {
          // N48-02: the take recording here shows as a clip in the track's colour with the red record
          // button from the start, as the reference's (it lands as a clip when the recording stops).
          dl->AddRectFilled(q0, q1, theme::content(tr.color), 0.0f);
          const float ri = pixelgrid::strokeIn(2.0f);
          dl->AddRect(ImVec2(q0.x + ri, q0.y + ri), ImVec2(q1.x - ri, q1.y - ri), P.arm, 0.0f, 0, 2.0f);
          const float ry = std::round((q0.y + q1.y) * 0.5f);
          launchKey(q0, q1, theme::content(tr.color), 0.55f, true, P.arm);
          const float rx = q0.x + G.launchW + 8;
          theme::textEllipsis(dl, a.fontBold ? a.fontBold : a.fontRegular, theme::kFontCaption + 1, ImVec2(rx, theme::textTop(a.fontRegular, theme::kFontCaption + 1, ry, 0)), q1.x - rx - 8,
                              theme::contrastText(theme::content(tr.color)), i18n::tr("Recording"));
          ImGui::PopID();
          continue;
        }
        if (selSlot) {
          const float ri = pixelgrid::strokeIn(1.5f);
          dl->AddRect(ImVec2(q0.x + ri, q0.y + ri), ImVec2(q1.x - ri, q1.y - ri), P.textDim, 0.0f, 0, 1.5f);
        }
        const float cyy = std::round((q0.y + q1.y) * 0.5f);
        // The stop square on the launch triangle's centre line (both centred 9 px in), so they line up down a column.
        if (recButton) {
          ui::drawIconFitC(dl, ui::Icon::Record, ImVec2(std::round(q0.x + G.launchCx), cyy), ImVec2(7.5f, 7.5f), hov && onButton ? P.arm : theme::withAlpha(P.arm, hov ? 0.7f : 0.45f));
        } else if (stopButton) {
          ui::drawIconFitC(dl, ui::Icon::Stop, ImVec2(std::round(q0.x + G.launchCx), cyy), ImVec2(7.0f, 7.0f), hov && onButton ? P.text : hov ? P.textDim : P.textFaint);
        }
        ui::Hint(onButton && recButton ? "Record: records a new clip here (the track is armed)"
                 : onButton && !stopButton ? keys::withKeys(i18n::N_("No stop button: launching this slot or its scene leaves the track playing (%s adds it back)"), {keys::fixedKey("Cmd+E")})
                 : onButton            ? keys::withKeys(i18n::N_("Stop: stops the track's clip (%s removes the button)"), {keys::fixedKey("Cmd+E")})
                                       : "Empty slot: click selects it, double-click makes a MIDI clip, right-click: paste or insert");
      }
      ImGui::PopID();
    }
    ImGui::PopClipRect();
    ImGui::PopID();
  }
  ImGui::PopClipRect();  // (the track columns' clip, C44-19)
  // Main column: scenes (launch every track's slot in the row, stop the others), Stop all.
  {
    const float x = mainX, w = pixelgrid::whole(kMainW - 8, dpp);
    dl->AddRectFilled(ImVec2(x, y0), ImVec2(x + w, nameY1), mainFill(), 0.0f);  // K-112c: square, as the track titles
    devNoteRectAt("clipsmaintitle", x, y0, x + w, nameY1);  // (dev: K-452's Light check)
    dl->AddText(a.fontBold ? a.fontBold : a.fontRegular, fs, ImVec2(x + 6, theme::textTop(a.fontRegular, fs, y0, headTopH)), theme::contrastText(mainFill()), i18n::tr("Main"));
    {  // N49-09: a click (or right-click) on Main's title selects it: its chain opens
      ImGui::SetCursorScreenPos(ImVec2(x, y0));
      ImGui::SetNextItemAllowOverlap();  // GitHub #58: the hidden count sits on it
      ImGui::InvisibleButton("##maintitle", ImVec2(w, std::max(1.0f, headTopH)), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
      if (ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right)) selectMain(a);
      ui::Hint("Main: click to show its devices");
      if (!s.mixer.empty() && a.selMixer == s.mixer[0].id && a.showMaster) {
        const float in = pixelgrid::strokeIn(1.5f);
        dl->AddRect(ImVec2(x + in, y0 + in), ImVec2(x + w - in, yT1 - in), P.hot, 0.0f, 0, 1.5f);
      }
    }
    hiddenChip(a, dl, x, x + w, y0, headTopH);  // GitHub #58: the mixer's hidden strips
    ImGui::PushID(9000);
    meterRow(s.mixer.empty() ? nullptr : &s.mixer[0], x, w, i18n::N_("Main volume"));  // c080-clips-c: as the track headers'
    ImGui::PopID();
    ImGui::PushClipRect(ImVec2(x, slotsY0), ImVec2(x + w, std::max(slotsY0, slotsY1)), true);  // N45-04
    for (int k = 0; k < rows; ++k) {
      const pixelgrid::Span rs = livegrid::row(o.y, k, dpp);
      if (!rowShown(rs)) continue;
      const float sy = rs.x0;
      const ImVec2 q0(x, sy), q1(x + w, rs.x1);
      gSceneColX = x + w * 0.5f;  // (the dev grid report's scene column)
      if (k == 0) padsview::devTarget("clips.scene.0", q0.x, q0.y, q1.x, q1.y);  // (K-489's app test: the scene menu)
      ImGui::PushID(1000 + k);
      ImGui::SetCursorScreenPos(q0);
      if (ImGui::InvisibleButton("##scene", ImVec2(w, q1.y - q0.y))) {
        // N59-07: the click selects the scene (the slot and clip selections go) as well as launching it.
        clearGridSel();
        a.playlist.selected.clear();
        a.playlist.trackSel.clear();
        gSceneSel = k;
        launchSceneRow(a, k, nScenes);
      }
      if (ImGui::BeginDragDropSource()) {  // c080: a scene dragged onto a notes page becomes a reference
        ImGui::SetDragDropPayload("GL_SCENE", &k, sizeof k);
        const SceneInfo* si = trackmodes::sceneInfo(s, k);
        if (si && !si->name.empty()) ImGui::TextUnformatted(si->name.c_str());
        else ImGui::Text("%s %d", i18n::tr("Scene"), k + 1);
        ImGui::EndDragDropSource();
      }
      const bool hov = ImGui::IsItemHovered();
      if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##scenemenu");  // checkpoint 59 (N58-03)
      if (ImGui::BeginPopup("##scenemenu")) {
        sceneMenuItems(a, k, k < nScenes);
        ImGui::Separator();  // K-102: the scene's chords
        if (ImGui::MenuItem(i18n::tr("Type chords for this scene..."))) harmonyui::openTyping(a, trackmodes::sceneTicksOf(s) * k);
        ui::Hint("Chords over the bars this scene covers (the song's chord lane); they show at the right of the scene's name");
        if (extras && extras->sceneMenu) {
          ImGui::Separator();
          extras->sceneMenu(k);
        }
        ImGui::EndPopup();
      }
      // K-112c: square scene cells, the launch triangle at the left and the scene's number at the
      // right end, as every ref draws the scene column. K-112c (round 43): in every row, an empty
      // set's too (empty01, empty02: eight numbered scenes before any clip). A row past the live
      // area is a scene of empty slots: launching it stops every track, as an empty slot does. It
      // is drawn, not stored: the song gains nothing until a clip lands in the row.
      const SceneInfo* scene = trackmodes::sceneInfo(s, k);  // checkpoint 59 (N58-03): its own colour and name
      dl->AddRectFilled(q0, q1, hov ? P.surface700 : P.surface800, 0.0f);
      if (scene && scene->color != 0) dl->AddRectFilled(q0, q1, theme::withAlpha(theme::rgb(scene->color), hov ? 0.55f : 0.42f), 0.0f);
      const float cyy = (q0.y + q1.y) * 0.5f;
      // c080-clips-c: a big launch key at the scene's left, as wide as the tiles' keys are high.
      dl->AddRectFilled(ImVec2(q0.x + 2, q0.y + 2), ImVec2(q0.x + G.sceneKeyW, q1.y - 2), hov ? theme::mix(P.surface600, P.text, 0.10f) : P.surface600, 2.0f);
      {
        const float kcx = std::round(q0.x + (2 + G.sceneKeyW) * 0.5f), ih = std::clamp(std::round((q1.y - q0.y) * 0.4f), 8.0f, 18.0f);
        ui::drawIconFit(dl, ui::Icon::Play, ImVec2(kcx - std::round(ih * 0.36f), std::round(cyy - ih * 0.5f)), ImVec2(kcx + std::round(ih * 0.43f), std::round(cyy + ih * 0.5f)),
                        hov ? P.text : P.textDim);
      }
      // c080-clips-c: a named scene shows its name in bold after the key and its number, muted, at the right
      // end; an unnamed one reads "Scene 3" in muted text in the name's place (a bare number read as a count).
      const bool named = scene && !scene->name.empty();
      const std::string sn = std::to_string(k + 1);
      const float nw = named ? theme::numFont(a)->CalcTextSizeA(theme::kFontCaption, FLT_MAX, 0.0f, sn.c_str()).x : 0.0f;
      if (named) dl->AddText(theme::numFont(a), theme::kFontCaption, ImVec2(std::round(q1.x - 7 - nw), theme::textTop(theme::numFont(a), theme::kFontCaption, cyy, 0)), P.textDim, sn.c_str());
      const float numW = named ? nw + 6 : 0.0f;  // the number and its gap
      float setW = 0;  // grid2-1118: the scene's own tempo and time signature, before its number
      if (scene) {
        const double sb = scene->tempo;
        const bool sgOn = scene->sigNum > 0 && scene->sigDen > 0;
        if (sb > 0 || sgOn) {
          char tx[40];
          if (sb > 0 && sgOn) {
            std::snprintf(tx, sizeof tx, "%.0f %d/%d", sb, scene->sigNum, scene->sigDen);
          } else if (sb > 0) {
            std::snprintf(tx, sizeof tx, "%.0f", sb);
          } else {
            std::snprintf(tx, sizeof tx, "%d/%d", scene->sigNum, scene->sigDen);
          }
          const float tw = theme::numFont(a)->CalcTextSizeA(theme::kFontCaption, FLT_MAX, 0.0f, tx).x;
          if (q1.x - q0.x > tw + numW + G.sceneKeyW + 60) {
            setW = tw + 8;
            dl->AddText(theme::numFont(a), theme::kFontCaption, ImVec2(std::round(q1.x - 7 - numW - tw), theme::textTop(theme::numFont(a), theme::kFontCaption, cyy, 0)), P.textDim, tx);
          }
        }
      }
      // K-102: the scene's chords (the chord lane's over the bars the scene covers) as small pills at the
      // right of its name, before its tempo and number; what does not fit reads "+N".
      float chordW = 0;
      if (!s.harmony.chords.empty()) {
        const Tick sl = trackmodes::sceneTicksOf(s), sc0 = sl * k, sc1 = sc0 + sl;
        std::vector<const HarmonyChord*> in;
        for (const harmony::Span& sp : harmony::resolvedChords(s.harmony))
          if (sp.start < sc1 && sp.end > sc0) in.push_back(sp.chord);
        if (!in.empty()) {
          ImFont* pf = a.fontRegular;
          const float pfs = theme::kFontCaption, ph = std::min(q1.y - q0.y - 8, std::round(pfs + 6));
          const float right = std::round(q1.x - 7 - numW - setW - 4);
          const float minName = 56;  // the name keeps this much
          const float avail = right - (q0.x + G.sceneKeyW + 10 + minName);
          float used = 0;
          size_t fit = 0;
          for (size_t i = 0; i < in.size(); ++i) {
            const float w = std::round(pf->CalcTextSizeA(pfs, FLT_MAX, 0.0f, in[i]->symbol().c_str()).x + 10);
            const float more = i + 1 < in.size() ? pf->CalcTextSizeA(pfs, FLT_MAX, 0.0f, "+00").x + 6 : 0.0f;
            if (used + w + 3 + more > avail) break;
            used += w + 3;
            ++fit;
          }
          if (fit > 0) {
            float px = right - used;
            const float py0 = std::round(cyy - ph * 0.5f);
            if (fit < in.size()) {
              char more[32];
              std::snprintf(more, sizeof more, "+%zu", in.size() - fit);
              const float mw = pf->CalcTextSizeA(pfs, FLT_MAX, 0.0f, more).x;
              px -= mw + 6;
              dl->AddText(pf, pfs, ImVec2(right - mw, theme::textTop(pf, pfs, cyy, 0)), P.textDim, more);
            }
            const float pillsX0 = px;
            for (size_t i = 0; i < fit; ++i) {
              const std::string sym = in[i]->symbol();
              const float w = std::round(pf->CalcTextSizeA(pfs, FLT_MAX, 0.0f, sym.c_str()).x + 10);
              dl->AddRectFilled(ImVec2(px, py0), ImVec2(px + w, py0 + ph), hov ? P.surface600 : theme::mix(P.surface700, P.surface800, 0.3f), 3.0f);
              dl->AddText(pf, pfs, ImVec2(px + 5, theme::textTop(pf, pfs, cyy, 0)), P.text, sym.c_str());
              px += w + 3;
            }
            chordW = right + 4 - pillsX0;
            if (gGridAsked) std::printf("livegrid scenechords %d %zu %zu\n", k, fit, in.size());
          }
        }
      }
      {  // the name (or "Scene 3") between the launch key and the number, cut to fit
        const float nx0 = q0.x + G.sceneKeyW + 10, nx1 = std::round(q1.x - 7 - numW - setW - chordW);
        if (nx1 - nx0 > 12) {
          ImFont* nf = named ? (a.fontBold ? a.fontBold : a.fontRegular) : a.fontRegular;
          const float nfs = theme::kFontCaption + (named ? 2.0f : 1.0f);
          char unnamed[48];
          std::snprintf(unnamed, sizeof unnamed, i18n::tr("Scene %d"), k + 1);
          ImGui::PushClipRect(ImVec2(nx0, q0.y), ImVec2(nx1, q1.y), true);
          const std::string shown = fitText(nf, nfs, named ? scene->name : std::string(unnamed), nx1 - nx0);
          dl->AddText(nf, nfs, ImVec2(nx0, theme::textTop(a.fontRegular, nfs, cyy, 0)), named ? P.text : P.textFaint, shown.c_str());
          ImGui::PopClipRect();
          if (gGridAsked)  // (dev) the scene's label as drawn, and whether it reads muted
            std::printf("livegrid scenelabel %d \"%s\" %s\n", k, shown.c_str(), named ? "named" : "muted");
        }
      }
      if (gSceneSel == k && sceneSelValid(a)) {  // N59-07: the selected scene
        const float in = pixelgrid::strokeIn(1.5f);
        dl->AddRect(ImVec2(q0.x + in, q0.y + in), ImVec2(q1.x - in, q1.y - in), P.hot, 0.0f, 0, 1.5f);
      }
      ui::Hint(keys::withKeys(i18n::N_("Scene: launches every track's clip in this row (tracks with an empty slot stop) and selects it (%s renames it); right-click to rename, colour, insert, duplicate or delete it"), {keys::cmdKey("edit.rename", "F2")}));
      ImGui::PopID();
    }
    ImGui::PopClipRect();
  }
  if (gGridAsked) {  // K-287 (dev): each slot's centre and its first clip (0: empty)
    gGridAsked = false;
    std::printf("livegrid cols %d scenes %d rows %d\n", nCols, nScenes, rows);
    {  // the track columns wholly in view (left of the pinned returns and Main) and the returns shown
      int shownT = 0;
      for (int t = 0; t < nCols; ++t)
        if (!hiddenCol(t) && column(t) >= visX0 + kPad - 1.0f && column(t) + colW - kGap <= trackClipX1 + 1.0f) ++shownT;
      std::printf("livegrid shown tracks %d returns %d\n", shownT, nFit);
    }
    std::printf("livegrid tiles %d col %.0f cell %.0f key %.0f slotw %.0f\n", livegrid::tileSize(), static_cast<double>(colW), static_cast<double>(G.cellH),
                static_cast<double>(G.launchCx), static_cast<double>(G.colW - G.gap));  // c080-clips-c; c080-clips-arr: the launch key's centre and a tile's width
    for (int t = 0; t < nCols; ++t)  // K-112c (round 39): each column's title: its track's name and centre
      if (!hiddenCol(t)) std::printf("livegrid title %d \"%s\" %.0f %.0f\n", t, playlistTrackName(s, static_cast<size_t>(t)).c_str(),
                  static_cast<double>(column(t) + (colW - 4) * 0.5f), static_cast<double>((y0 + nameY1) * 0.5f));  // c080-clips-c: the name row (the meter row under it)
    for (int k = 0; k < rows; ++k)  // K-112c (round 43): every slot row's centre, and the free column's
      std::printf("livegrid row %d y %.1f\n", k, static_cast<double>((livegrid::row(o.y, k, dpp).x0 + livegrid::row(o.y, k, dpp).x1) * 0.5f));
    if (gSceneColX > 0) std::printf("livegrid scene x %.0f\n", static_cast<double>(gSceneColX));  // checkpoint 59
    for (int i = 0; i < nFit; ++i)  // c080-clips-c: each return's header (its name row's centre)
      std::printf("livegrid return %d %.0f %.0f\n", i, static_cast<double>((retColumn(i).x0 + retColumn(i).x1) * 0.5f),
                  static_cast<double>((y0 + nameY1) * 0.5f));
    if (freeX1 - freeX0 >= 40.0f) std::printf("livegrid free x %.1f w %.1f\n", static_cast<double>((freeX0 + freeX1) * 0.5f), static_cast<double>(freeX1 - freeX0));
    for (int t = 0; t < nCols; ++t)
      for (int k = 0; k < nScenes && !hiddenCol(t) && !groupCol(t); ++k) {
        const livegrid::Cell q = livegrid::slot(o.x, o.y, vc(t), k, dpp);
        const std::vector<int>& in = slot[static_cast<size_t>(t)][static_cast<size_t>(k)];
        std::printf("  slot %d %d x %.1f y %.1f clip %u\n", t, k, static_cast<double>((q.x0 + q.x1) * 0.5f), static_cast<double>((q.y0 + q.y1) * 0.5f),
                    in.empty() ? 0u : static_cast<unsigned>(s.playlist[static_cast<size_t>(in.front())].id));
      }
    std::fflush(stdout);
  }
  // The stop row under the slots: a stop button per track (lit while the track plays a grid clip),
  // and Stop all under the scenes. K-112c (round 42): always, as a new set's grid in the refs (no
  // live area yet is a grid of empty slots, not a message).
  {
    const float sy = stopSpan.x0, sy1 = stopSpan.x1;  // the rows' own gap above it (N45-04: pinned)
    ImGui::PushClipRect(ImVec2(visX0, -1e6f), ImVec2(std::max(visX0, gridClipX1), 1e6f), true);  // C44-19
    for (int t = 0; t < nCols; ++t) {
      if (hiddenCol(t)) continue;
      const pixelgrid::Span cs = livegrid::column(o.x, vc(t), dpp);
      const float x = cs.x0, w = cs.w();
      const ImVec2 q0(x, sy), q1(x + w, sy1);
      // Checkpoint 51: a group's stop button stops its tracks.
      const int u1 = groupCol(t) ? std::min(nCols - 1, t + s.tracks[static_cast<size_t>(t)].groupSize) : t;
      ImGui::PushID(3000 + t);
      ImGui::SetCursorScreenPos(q0);
      if (ImGui::InvisibleButton("##stoptrack", ImVec2(w, q1.y - q0.y)))
        for (int u = t; u <= u1; ++u) a.engine.stopLiveTrack(u);
      const bool hov = ImGui::IsItemHovered();
      ui::Hint(groupCol(t) ? "Stop: the group's tracks stop" : "Stop: this track's grid clip stops");
      ImGui::PopID();
      bool live = false, stopping = false;
      for (int u = t; u <= u1; ++u) {
        live = live || a.engine.liveActive(u) != kNoId;
        stopping = stopping || a.engine.liveStopping(u);  // grid-1118: a stop waiting for its grid line blinks
      }
      // K-112c: the stop row is a row of cells like the slots, its square at the left under the
      // slots' squares (the refs line the stop buttons up with the launch column).
      dl->AddRectFilled(q0, q1, hov ? P.surface700 : P.surface800, 0.0f);
      const float cyy = (q0.y + q1.y) * 0.5f;
      dl->AddRectFilled(ImVec2(std::round(q0.x + G.launchCx) - 4, std::round(cyy) - 4), ImVec2(std::round(q0.x + G.launchCx) + 4, std::round(cyy) + 4),
                        stopping ? theme::withAlpha(P.text, 0.3f + 0.7f * pulse) : live || hov ? P.text : P.textDim, 1.0f);
      // C44-18: the playing clip's progress, a pie filling round once per pass of the clip (counted
      // from the frame the track's clip started, on the transport's free-running position).
      static std::map<int, std::pair<ObjectId, double>> started;
      const ObjectId act = live ? a.engine.liveActive(t) : kNoId;
      auto it = started.find(t);
      if (act == kNoId) {
        if (it != started.end()) started.erase(it);
      } else {
        if (it == started.end() || it->second.first != act) it = started.insert_or_assign(t, std::make_pair(act, a.engine.position())).first;
        const Clip* pc = s.clip(act);
        const double len = pc ? static_cast<double>(std::max<Tick>(1, s.clipLength(*pc))) : 1.0;
        const double f = std::fmod(std::max(0.0, a.engine.position() - it->second.second), len) / len;
        const ImVec2 pcn(std::round(q0.x + G.launchW + 12.0f), std::round(cyy));
        const float r = 5.0f;
        dl->AddCircle(pcn, r, P.launch, 20, 1.2f);
        if (f > 0.001) {
          dl->PathLineTo(pcn);
          dl->PathArcTo(pcn, r, -IM_PI * 0.5f, -IM_PI * 0.5f + static_cast<float>(f) * 2.0f * IM_PI, 20);
          dl->PathFillConvex(P.launch);
        }
      }
    }
    ImGui::PopClipRect();
    const float x = mainX, w = pixelgrid::whole(kMainW - 8, dpp);
    const ImVec2 q0(x, sy), q1(x + w, sy1);
    ImGui::SetCursorScreenPos(q0);
    if (ImGui::InvisibleButton("##stopall", ImVec2(w, q1.y - q0.y))) a.engine.stopAllLive();
    const bool hov = ImGui::IsItemHovered();
    ui::Hint("Stop all: every track's grid clip stops");
    // K-112c: Stop all is a ringed square at the left of the scene column's stop cell (no word, as the refs).
    dl->AddRectFilled(q0, q1, hov ? P.surface700 : P.surface800, 0.0f);
    // c080-clips-c: centred under the scenes' launch keys.
    const float cyy = std::round((q0.y + q1.y) * 0.5f), kcx = std::round(q0.x + (2 + G.sceneKeyW) * 0.5f);
    // (its rim is a square one px larger behind it, so the corners stay whole)
    dl->AddRectFilled(ImVec2(kcx - 6, cyy - 6), ImVec2(kcx + 6, cyy + 6), theme::withAlpha(pal().ink, pixelgrid::hairline(0.8f, 0.6f)), 2.0f);
    dl->AddRectFilled(ImVec2(kcx - 5, cyy - 5), ImVec2(kcx + 5, cyy + 5), hov ? P.text : P.textDim, 1.0f);
  }
  // c080-pads-dock: the Pads window's row under the stop row (pinned with it): a cell per track column, one under the scenes.
  if (footH > 0) {
    const float fy0 = livegrid::snap(stopSpan.x1 + kGap, dpp), fy1 = livegrid::snap(fy0 + footH, dpp);
    if (extras->footCell) {
      ImGui::PushClipRect(ImVec2(visX0, -1e6f), ImVec2(std::max(visX0, gridClipX1), 1e6f), true);
      for (int t = 0; t < nCols; ++t) {
        if (hiddenCol(t)) continue;
        const pixelgrid::Span cs = livegrid::column(o.x, vc(t), dpp);
        ImGui::PushID(3500 + t);
        extras->footCell(t, ImVec2(cs.x0, fy0), ImVec2(cs.x1, fy1));
        ImGui::PopID();
      }
      ImGui::PopClipRect();
    }
    if (extras->footMain) extras->footMain(ImVec2(mainX, fy0), ImVec2(mainX + pixelgrid::whole(kMainW - 8, dpp), fy1));
  }
  // K-112c (round 43): the free column, and files or instruments dropped onto the grid. The free
  // column is a quiet panel with its hint, as the refs' (101, 069, 375, empty02); what drops there
  // makes new tracks after the shown ones. A slot (or a title, or the stop cell: the column's first
  // empty slot) puts the files in that track's slots, one per scene from there, through the same
  // drop as the arrangement's (one undo step, collaborators see it). Dropped audio opens nothing.
  {
    const float fy0 = y0, fy1 = stopSpan.x1;
    const bool freeCol = freeX1 - std::max(freeX0, visX0) >= 40.0f;
    if (freeCol) {
      dl->AddRectFilled(ImVec2(freeX0, fy0), ImVec2(freeX1, fy1), theme::withAlpha(P.surface800, 0.55f), 0.0f);
      const char* ht = i18n::tr("Drop files and instruments here");
      const float wrapW = freeX1 - freeX0 - 16.0f;  // a narrow column wraps it, a wide one keeps one line (101 / empty02)
      const ImVec2 ts = a.fontRegular->CalcTextSizeA(theme::kFontCaption, FLT_MAX, wrapW, ht);
      const float midY = (livegrid::rowY(oyPin, 0, dpp) + livegrid::row(oyPin, std::min(rows, 8) - 1, dpp).x1) * 0.5f;
      // Each wrapped line centred on its own, as the refs set the hint.
      const char* line = ht;
      const char* htEnd = ht + std::strlen(ht);
      float ly = std::round(midY - ts.y * 0.5f);
      const float lh = a.fontRegular->CalcTextSizeA(theme::kFontCaption, FLT_MAX, 0.0f, "Ag").y;
      // Round 45: a column narrower than the longest word shows no hint (no word is cut in two).
      float widest = 0.0f;
      for (const char* w = ht; w < htEnd;) {
        const char* we = w;
        while (we < htEnd && *we != ' ') ++we;
        widest = std::max(widest, a.fontRegular->CalcTextSizeA(theme::kFontCaption, FLT_MAX, 0.0f, w, we).x);
        w = we < htEnd ? we + 1 : we;
      }
      if (widest > wrapW) line = htEnd;
      while (line < htEnd) {
        const char* end = a.fontRegular->CalcWordWrapPosition(theme::kFontCaption, line, htEnd, wrapW);
        if (end <= line) end = htEnd;
        const float lw = a.fontRegular->CalcTextSizeA(theme::kFontCaption, FLT_MAX, 0.0f, line, end).x;
        dl->AddText(a.fontRegular, theme::kFontCaption, ImVec2(std::round((freeX0 + freeX1 - lw) * 0.5f), ly), P.textFaint, line, end);
        ly += lh + 2;
        line = end;
        while (*line == ' ') ++line;
      }
    }
    const float dx1 = std::min(trackClipX1, freeCol ? freeX1 : column(nCols) - kGap);
    if (nCols > 0 && dx1 > column(0) && ImGui::BeginDragDropTargetCustom(ImRect(column(0), fy0, dx1, fy1), ImGui::GetID("##griddrop"))) {
      int tt = -1;
      for (int t = 0; t < nCols && tt < 0; ++t) {
        if (hiddenCol(t)) continue;
        const pixelgrid::Span cs = livegrid::column(o.x, vc(t), dpp);
        if (m.x >= cs.x0 && m.x < cs.x1 + kGap && m.x < trackClipX1) tt = t;
      }
      const bool onGroup = tt >= 0 && groupCol(tt);  // S09: a group takes effects (its bus), never clips
      const bool inFree = tt < 0 && freeCol && m.x >= freeX0;
      int tk = -1;
      for (int k = 0; k < rows && tk < 0; ++k) {
        const pixelgrid::Span rs = livegrid::row(o.y, k, dpp);
        if (m.y >= rs.x0 - kGap && m.y < rs.x1 && m.y >= slotsY0 && m.y < slotsY1) tk = k;
      }
      if (tt >= 0 && tk < 0 && !onGroup) {  // the title or the stop cell: the column's first empty slot
        tk = 0;
        while (tk < nScenes && !slot[static_cast<size_t>(tt)][static_cast<size_t>(tk)].empty()) ++tk;
      }
      if (inFree) tt = nCols, tk = std::max(tk, 0);
      if (tt >= 0) {
        browserui::DropPlace place;
        place.track = tt;
        place.tick = static_cast<Tick>(tk) * sceneT;
        place.slotTicks = sceneT;
        place.newTracks = inFree;
        browserui::DropFeedback fb;
        fb.highlight = false;
        if (onGroup) {
          const ImGuiPayload* pl = ImGui::GetDragDropPayload();
          if (pl && (pl->IsDataType("GL_FILE") || pl->IsDataType("GL_ITEM") || pl->IsDataType("GL_FILES"))) {
            ImGui::SetTooltip("%s", i18n::tr("A group track holds no clips: put them on one of its tracks"));
            ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
          }
          place.tick = 0;
        } else if (browserui::acceptFileDrop(a, browse::DropTarget::Playlist, place, &fb) && !inFree) {
          // hunt-clips2-1119: the slot a file is dropped in is the selected one (the selection stayed on
          // the slot chosen before). After the drop's own work (queued before this).
          a.later([&a, tt, tk] {
            if (!slotClips(a.doc.song(), tt, tk).empty()) {
              selectSlot(a, tt, tk);
            }
          });
        }
        browserui::DropFeedback pfb;
        pfb.highlight = false;
        browserui::acceptPluginDrop(a, browse::DropTarget::Playlist, place, &pfb);
        // Where it lands: the slots the files go to (in the free column, the new tracks' first
        // columns), or the whole column an instrument goes to.
        const float ri = pixelgrid::strokeIn(2.0f);
        dl->PushClipRect(ImVec2(column(0), fy0), ImVec2(std::max(dx1, column(0) + 1), fy1), true);
        if (const browserui::HoverPlan* hp = fb.hovering ? browserui::hoverPlan(browse::DropTarget::Playlist) : nullptr) {
          dl->PushClipRect(ImVec2(column(0), slotsY0), ImVec2(std::max(dx1, column(0) + 1), std::max(slotsY0, slotsY1)), true);  // N45-04
          for (const xdrop::Step& sp : hp->plan.steps) {
            if (sp.action != browse::DropAction::AudioClip && sp.action != browse::DropAction::MidiPatternClip) continue;
            const int k = static_cast<int>(sp.tick / sceneT);
            const livegrid::Cell q = livegrid::slot(o.x, o.y, sp.track, k, dpp);
            const ImU32 col = theme::rgb(sp.action == browse::DropAction::AudioClip ? theme::role::kPaint : theme::role::kDraw);
            dl->AddRectFilled(ImVec2(q.x0, q.y0), ImVec2(q.x1, q.y1), theme::withAlpha(col, 0.28f), 0.0f);
            dl->AddRect(ImVec2(q.x0 + ri, q.y0 + ri), ImVec2(q.x1 - ri, q.y1 - ri), theme::withAlpha(col, 0.95f), 0.0f, 0, 2.0f);
            if (sp.item < hp->items.size())
              theme::textEllipsis(dl, a.fontRegular, theme::kFontCaption, ImVec2(q.x0 + G.launchW + 8, theme::textTop(a.fontRegular, theme::kFontCaption, (q.y0 + q.y1) * 0.5f, 0)),
                                  q.x1 - q.x0 - G.launchW - 16, P.text, xdrop::displayName(hp->items[sp.item]).c_str());
          }
          dl->PopClipRect();
        } else if (pfb.hovering) {
          const pixelgrid::Span cs = livegrid::column(o.x, vc(tt), dpp);
          const ImU32 hot = theme::rgb(theme::role::kDraw);
          dl->AddRectFilled(ImVec2(cs.x0, fy0), ImVec2(cs.x1, fy1), theme::withAlpha(hot, 0.16f));
          dl->AddRect(ImVec2(cs.x0 + ri, fy0 + ri), ImVec2(cs.x1 - ri, fy1 - ri), theme::withAlpha(hot, 0.95f), 0.0f, 0, 2.0f);
        }
        dl->PopClipRect();
      }
      ImGui::EndDragDropTarget();
    }
  }
  // K-287: a slot's clips dragged onto an empty slot of the live area move there (that track, that
  // scene, the same place inside the scene): one undo step, as a move in the arrangement.
  // grid2-1118: a rubber band from an empty slot selects the slots it touches.
  if (banding) {
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      banding = false;
    } else if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4.0f)) {
      const float bx0 = std::min(bandFrom.x, m.x), bx1 = std::max(bandFrom.x, m.x), by0 = std::min(bandFrom.y, m.y), by1 = std::max(bandFrom.y, m.y);
      dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx1, by1), theme::withAlpha(P.hot, 0.12f));
      dl->AddRect(ImVec2(bx0, by0), ImVec2(bx1, by1), theme::withAlpha(P.hot, 0.8f), 0.0f, 0, 1.0f);
      std::set<std::pair<int, int>> band;
      for (int t = 0; t < nCols; ++t) {
        if (hiddenCol(t) || groupCol(t)) {
          continue;
        }
        const pixelgrid::Span cs = livegrid::column(o.x, vc(t), dpp);
        if (cs.x1 <= bx0 || cs.x0 >= bx1) {
          continue;
        }
        for (int k = 0; k < rows; ++k) {
          const pixelgrid::Span rs = livegrid::row(o.y, k, dpp);
          if (rs.x1 > by0 && rs.x0 < by1) {
            band.insert({t, k});
          }
        }
      }
      if (!band.empty() && band != gMulti) {
        gMulti = band;
        gSel = {band.begin()->first, band.begin()->second};
        syncMultiSel(a);
      }
    }
  }
  if (dragFrom.first >= 0) {
    const auto [ft, fk] = dragFrom;
    // grid2-1118: a slot of a multi-slot selection drags them all.
    const bool multi = !gMulti.empty() && slotSelected(ft, fk) && selectedSlots().size() > 1;
    int tt = -1, tk = -1;
    for (int t = 0; t < nCols && tt < 0; ++t) {
      if (hiddenCol(t) || groupCol(t)) continue;
      const pixelgrid::Span cs = livegrid::column(o.x, vc(t), dpp);
      if (m.x >= cs.x0 && m.x < cs.x1 && m.x < trackClipX1) tt = t;
    }
    // C44-05: any row is a target, the empty ones past the live area too (it grows to take the clip).
    for (int k = 0; k < rows && tk < 0; ++k) {
      const pixelgrid::Span rs = livegrid::row(o.y, k, dpp);
      if (m.y >= rs.x0 && m.y < rs.x1 && m.y >= slotsY0 && m.y < slotsY1) tk = k;
    }
    const bool srcOk = ft < nCols && fk < nScenes && !slot[static_cast<size_t>(ft)][static_cast<size_t>(fk)].empty();
    // grid-1118: a full slot takes the dragged clip too (its clip is replaced), as the reference's; Alt copies.
    const bool copyDrag = ImGui::GetIO().KeyAlt;
    bool ok = srcOk && tt >= 0 && tk >= 0 && (tt != ft || tk != fk) && !s.tracks[static_cast<size_t>(tt)].locked &&
              (copyDrag || !s.tracks[static_cast<size_t>(ft)].locked);
    if (ok)
      for (int ci : slot[static_cast<size_t>(ft)][static_cast<size_t>(fk)]) ok = ok && trackmodes::clipAllowed(s, s.playlist[static_cast<size_t>(ci)].kind, tt) && clipFitsTrack(s, s.playlist[static_cast<size_t>(ci)].kind, tt);  // N50-02
    const bool dragging = ImGui::IsMouseDragging(ImGuiMouseButton_Left, 4.0f);
    if (multi) {
      ok = srcOk && tt >= 0 && tk >= 0 && (tt != ft || tk != fk);
    }
    // grid2-1118: up out of the grid (over the titles' top) or Tab: the clips go on to the Arrangement.
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && dragging && srcOk && (m.y < y0 - 2.0f || ImGui::IsKeyPressed(ImGuiKey_Tab, false))) {
      if (!multi) {
        gMulti.clear();
        gSel = {ft, fk};
      }
      beginGridDrag(a);
      dragFrom = {-1, -1};
      keepMulti = false;
    } else if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      if (dragging && ok && multi) {  // the slots they would land in
        const float ri = pixelgrid::strokeIn(2.0f);
        for (const auto& [st0, sk0] : selectedSlots()) {
          const int nt = st0 + (tt - ft), nk = sk0 + (tk - fk);
          if (nt < 0 || nt >= nCols || nk < 0 || nk >= rows || hiddenCol(nt)) {
            continue;
          }
          const livegrid::Cell q = livegrid::slot(o.x, o.y, vc(nt), nk, dpp);
          dl->AddRect(ImVec2(q.x0 + ri, q.y0 + ri), ImVec2(q.x1 - ri, q.y1 - ri), P.hot, 0.0f, 0, 2.0f);
        }
        ImGui::SetMouseCursor(copyDrag ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_ResizeAll);
      } else if (dragging && ok) {  // the slot it would land in
        const livegrid::Cell q = livegrid::slot(o.x, o.y, tt, tk, dpp);
        const float ri = pixelgrid::strokeIn(2.0f);
        dl->AddRect(ImVec2(q.x0 + ri, q.y0 + ri), ImVec2(q.x1 - ri, q.y1 - ri), P.hot, 0.0f, 0, 2.0f);
        ImGui::SetMouseCursor(copyDrag ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_ResizeAll);
        if (copyDrag) {  // a plus at the target's launch cell: a copy lands there
          const float cx = std::round(q.x0 + G.launchCx), cy = std::round((q.y0 + q.y1) * 0.5f);
          dl->AddRectFilled(ImVec2(cx - 4, cy - 0.75f), ImVec2(cx + 4, cy + 0.75f), P.hot);
          dl->AddRectFilled(ImVec2(cx - 0.75f, cy - 4), ImVec2(cx + 0.75f, cy + 4), P.hot);
        }
      }
    } else {
      const bool moved = ImGui::GetIO().MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] >= 16.0f;
      if (keepMulti && !moved && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        selectSlot(a, ft, fk);  // a click alone on a slot of the selection selects that one
      }
      keepMulti = false;
      if (multi && ok && moved && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        const int mt = tt - ft, mk = tk - fk;
        a.later([&a, mt, mk, copyDrag] {
          if (!moveSlots(a, mt, mk, copyDrag)) {
            a.notify(i18n::tr("The clips do not fit there"), true);
          }
        });
      } else if (ok && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && moved) {
        if (copyDrag) {  // grid-1118: Alt+drag copies the slot (one undo step)
          std::vector<Clip> keep = gClipboard;
          copySlot(a, ft, fk);
          const std::vector<Clip> src = gClipboard;
          gClipboard = std::move(keep);
          placeInSlot(a, src, tt, tk, "copy clips");
        } else {
          std::set<ObjectId> ids, gone;
          for (int ci : slot[static_cast<size_t>(ft)][static_cast<size_t>(fk)]) ids.insert(s.playlist[static_cast<size_t>(ci)].id);
          if (tk < nScenes)
            for (int ci : slot[static_cast<size_t>(tt)][static_cast<size_t>(tk)]) gone.insert(s.playlist[static_cast<size_t>(ci)].id);
          const Tick dt = static_cast<Tick>(tk - fk) * sceneT;
          a.doc.beginGroup("move clips");
          ensureScene(a, tk);
          for (ObjectId id : gone) a.doc.removeClip(id);  // replaced
          a.doc.editClips("move clips", [&](std::vector<Clip>& cs) {
            for (Clip& c : cs)
              if (ids.count(c.id)) c.start += dt, c.track = tt;
          });
          a.doc.endGroup();
          selectSlot(a, tt, tk);
        }
      }
      dragFrom = {-1, -1};
    }
  }
  // K-112c (round 39): a title dragged along the row moves its track, as dragging an arrangement
  // header does (the same document edit: the arrangement's rows follow, and collaborators get it).
  if (titleDrag >= nCols) titleDrag = -1;
  if (titleDrag >= 0) {
    int before = nCols;  // checkpoint 51: the first shown column whose middle is right of the pointer
    for (int t = 0; t < nCols; ++t)
      if (!hiddenCol(t) && m.x < column(t) + colW * 0.5f) {
        before = t;
        break;
      }
    const float lx = before < nCols ? column(before) - 3 : column(nCols - 1) + colW - 3;
    const pixelgrid::Span ls = pixelgrid::line(lx, dpp);
    dl->AddRectFilled(ImVec2(ls.x0 - 1, y0), ImVec2(ls.x1 + 1, yT1), P.hot);
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      if (before != titleDrag && before != titleDrag + 1) {
        std::vector<int> now;
        std::vector<int> moved{titleDrag};
        if (groupCol(titleDrag))
          for (int u = titleDrag + 1; u <= std::min(nCols - 1, titleDrag + s.tracks[static_cast<size_t>(titleDrag)].groupSize); ++u) moved.push_back(u);
        a.doc.beginGroup("move tracks");
        moved = trackmodes::withLanes(s, moved);  // N53-03: its lanes go with it (nothing lands between them)
        if (trackorder::movePlaylistTracks(a.doc, moved, trackmodes::pastLanes(s, before), &now) && !now.empty()) {
          a.playlist.trackSel = {now.front()};
          trackmodes::syncGroupRouting(a.doc);  // N51-06: in or out of a group, the routing follows (the same undo step)
        }
        a.doc.endGroup();
      }
      titleDrag = -1;
    }
  }
  if (held != kNoId && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
    a.engine.releaseClip(held);
    held = kNoId;
  }
  // K-112c (round 19): the return tracks between the tracks and Main, each headed in the grid's header row
  // with its letter and name and no slots, as every ref's mixer (143, 141, 280, 093). c080-clips-c: their
  // headers carry the meter row too (the strips under the grid are gone). (Where: retShift / nFit above.)
  {
    const std::vector<size_t> rets = shownReturns(s);
    for (size_t i = 0; i < rets.size() && i < 26; ++i) {
      const pixelgrid::Span cs = retColumn(static_cast<int>(i));  // K-276: as a track's title
      const float x = cs.x0;
      if (static_cast<int>(i) >= nFit) break;  // only the returns that fit before Main
      const MixerTrack& rt = s.mixer[rets[i]];
      const char lt = returnLetter(s, static_cast<int>(rets[i]));
      dl->AddRectFilled(ImVec2(x, y0), ImVec2(cs.x1, nameY1), returnFill(), 0.0f);
      const std::string nm = std::string(1, lt) + " " + rt.name;
      theme::textEllipsis(dl, a.fontBold ? a.fontBold : a.fontRegular, fs, ImVec2(x + 6, theme::textTop(a.fontRegular, fs, y0, headTopH)), cs.w() - 10,
                          theme::contrastText(returnFill()), nm.c_str());
      ImGui::SetCursorScreenPos(ImVec2(x, y0));
      ImGui::PushID(static_cast<int>(8100 + i));
      if (ImGui::InvisibleButton("##rtitle", ImVec2(cs.w(), headTopH))) {
        selectReturn(a, rt.id);
      }
      ui::Hint("Return track: other tracks send to it (click to select it in the mixer)");
      meterRow(&rt, x, cs.w(), i18n::N_("Volume (the return track's mixer fader)"));
      ImGui::PopID();
    }
  }
  // c080-pads-dock: the Pads window's overlay (the controller ring box, its dev targets), from the grid's geometry.
  if (extras && extras->overlay) {
    GridView v;
    v.dl = dl;
    v.nScenes = nScenes;
    v.rows = rows;
    for (int t = 0; t < nCols; ++t)
      if (!hiddenCol(t)) v.cols.push_back(t);
    v.slot = [&](int t, int k) {
      const livegrid::Cell q = livegrid::slot(o.x, o.y, vc(t), k, dpp);
      return GridRect{ImVec2(q.x0, q.y0), ImVec2(q.x1, q.y1)};
    };
    v.scene = [&](int k) {
      const pixelgrid::Span rs = livegrid::row(o.y, k, dpp);
      return GridRect{ImVec2(mainX, rs.x0), ImVec2(mainX + pixelgrid::whole(kMainW - 8, dpp), rs.x1)};
    };
    v.stop = [&](int t) {
      const pixelgrid::Span cs = livegrid::column(o.x, vc(t), dpp);
      return GridRect{ImVec2(cs.x0, stopSpan.x0), ImVec2(cs.x1, stopSpan.x1)};
    };
    v.launchW = G.launchW;
    v.clip0 = ImVec2(visX0, slotsY0);
    v.clip1 = ImVec2(std::max(visX0, gridClipX1), std::max(slotsY0, slotsY1));
    v.hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    extras->overlay(v);
  }
  // c080-pads-polish: the "+N" marks drawn over the headers (their hit areas came first, above).
  for (const MoreChip& c : moreChip) {
    if (c.n <= 0) continue;
    const float ch = c.b.y - c.a.y;
    dl->AddRectFilled(c.a, c.b, theme::withAlpha(c.hov ? P.surface600 : P.surface900, c.hov ? 0.95f : 0.82f), ch * 0.5f);
    const ImU32 ink = c.hov ? P.text : P.textDim;
    char num[12];
    std::snprintf(num, sizeof num, "%d", c.n);
    const float tw = ImGui::CalcTextSize(num).x, cy = std::round((c.a.y + c.b.y) * 0.5f);
    const float ty = std::round(cy - ImGui::GetTextLineHeight() * 0.5f);
    if (c.right) {
      dl->AddText(ImVec2(c.a.x + 7, ty), ink, num);
      ui::drawIcon(dl, ui::Icon::Chevron, ImVec2(std::round(c.a.x + 7 + tw + 7), cy), 8, ink);
    } else {
      ui::drawIcon(dl, ui::Icon::ChevronLeft, ImVec2(std::round(c.a.x + 9), cy), 8, ink);
      dl->AddText(ImVec2(c.a.x + 16, ty), ink, num);
    }
    if (gPadsMoreAsk)
      std::printf("livegrid more %s %d %.0f %.0f\n", c.right ? "right" : "left", c.n, static_cast<double>((c.a.x + c.b.x) * 0.5f), static_cast<double>(cy));
  }
  if (gPadsMoreAsk) {  // c080-pads-dock (dev): the scene column's right edge and the grid area's
    std::printf("livegrid main x0 %.0f x1 %.0f area x1 %.0f col %.0f mainw %.0f\n", static_cast<double>(mainX),
                static_cast<double>(mainX + pixelgrid::whole(kMainW - 8, dpp)), static_cast<double>(ImGui::GetCurrentWindow()->InnerRect.Max.x),
                static_cast<double>(colW), static_cast<double>(kMainW));
    std::fflush(stdout);
    gPadsMoreAsk = false;
  }
  // C44-12: the grid's keys, on the selected slot while the grid has the keyboard: the arrows move
  // the selection, Enter launches its clip (an empty slot: stops the track), Delete, copy, cut, paste
  // and duplicate edit it, the activator key mutes its clip and Insert scene adds a row under it.
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() && nCols > 0) {
    if ((gSel.t < 0 || gSel.k < 0) && !a.playlist.trackSel.empty() && (keys::pressed("playlist.delete") || keys::pressed("playlist.duplicate"))) {
      // Checkpoint 52 (N51-07): Delete and Cmd+D on the selected track titles, as the reference's.
      if (keys::pressed("playlist.delete")) deleteTracks(a, -1);
      else duplicateTracks(a, -1);
    } else if ((gSel.t < 0 || gSel.k < 0) && sceneSelValid(a)) {
      // grid-1118: a selected scene, as the reference's scene column: Up / Down select the scene above or
      // below, Enter launches it and selects the next one (scenes fire top to bottom), Left goes to the
      // last track's slot of the row.
      const ImGuiIO& io = ImGui::GetIO();
      const bool plain = !io.KeyCtrl && !io.KeySuper && !io.KeyAlt && !io.KeyShift;
      int k = gSceneSel;
      if (plain && ImGui::IsKeyPressed(ImGuiKey_UpArrow)) k = std::max(0, k - 1);
      if (plain && ImGui::IsKeyPressed(ImGuiKey_DownArrow)) k = std::min(rows - 1, k + 1);
      if (k != gSceneSel) {
        gSceneSel = k;
        const pixelgrid::Span rs = livegrid::row(o.y, k, dpp);
        if (rs.x0 < slotsY0) ImGui::SetScrollY(std::max(0.0f, scrollY - (slotsY0 - rs.x0)));
        if (rs.x1 > slotsY1) ImGui::SetScrollY(scrollY + (rs.x1 - slotsY1));
      }
      if (plain && ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) {
        int t = nCols - 1;
        while (t > 0 && hiddenCol(t)) --t;
        selectSlot(a, t, gSceneSel);
      } else if (plain && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) {
        const int kk = gSceneSel;
        launchSceneRow(a, kk, nScenes);
        gSceneSel = std::min(rows - 1, kk + 1);  // select next scene on launch
      }
    } else if (gSel.t < 0 || gSel.k < 0) {
      if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) || ImGui::IsKeyPressed(ImGuiKey_DownArrow) || ImGui::IsKeyPressed(ImGuiKey_LeftArrow) ||
          ImGui::IsKeyPressed(ImGuiKey_RightArrow))
        selectSlot(a, 0, 0);
    } else {
      const ImGuiIO& io = ImGui::GetIO();
      const bool plain = !io.KeyCtrl && !io.KeySuper && !io.KeyAlt && !io.KeyShift;
      int nt = gSel.t, nk = gSel.k;
      if (plain && ImGui::IsKeyPressed(ImGuiKey_UpArrow)) nk = std::max(0, nk - 1);
      if (plain && ImGui::IsKeyPressed(ImGuiKey_DownArrow)) nk = std::min(rows - 1, nk + 1);
      if (plain && ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) nt = std::max(0, nt - 1);
      bool toScene = false;  // grid-1118: Right from the last track goes on to the row's scene
      if (plain && ImGui::IsKeyPressed(ImGuiKey_RightArrow)) {
        int r = nt + 1;
        while (r < nCols && hiddenCol(r)) ++r;
        if (r >= nCols) toScene = true;
        nt = std::min(nCols - 1, nt + 1);
      }
      nt = std::min(nt, nCols - 1);
      {  // checkpoint 51: past folded tracks (S11: a group's slots are reached too: Enter launches them)
        const int dir = nt < gSel.t ? -1 : 1;
        while (nt >= 0 && nt < nCols && hiddenCol(nt)) nt += dir;
        if (nt < 0 || nt >= nCols) nt = gSel.t;
      }
      if (toScene) {
        const int sk = gSel.k;
        clearGridSel();
        a.playlist.selected.clear();
        a.playlist.trackSel.clear();
        gSceneSel = sk;
      } else if (nt != gSel.t || nk != gSel.k) {
        selectSlot(a, nt, nk);
        const pixelgrid::Span rs = livegrid::row(o.y, nk, dpp);  // N45-04: the selected row scrolls into view
        if (rs.x0 < slotsY0) ImGui::SetScrollY(std::max(0.0f, scrollY - (slotsY0 - rs.x0)));
        if (rs.x1 > slotsY1) ImGui::SetScrollY(scrollY + (rs.x1 - slotsY1));
        // N46-05: and its column clear of the pinned returns and Main.
        const pixelgrid::Span cs = livegrid::column(o.x, vc(nt), dpp);
        if (cs.x1 > trackClipX1) ImGui::SetScrollX(scrollX + (cs.x1 - trackClipX1));
        if (cs.x0 < visX0 + kPad) ImGui::SetScrollX(std::max(0.0f, scrollX - (visX0 + kPad - cs.x0)));
      }
      const int t = std::max(0, gSel.t), k = std::max(0, gSel.k);
      const std::vector<int> here = toScene ? std::vector<int>{} : slotClips(s, t, k);
      static ObjectId keyHeld = kNoId;  // grid-1118: Enter held on a Gate or Repeat clip: its release lets go
      if (keyHeld != kNoId && !ImGui::IsKeyDown(ImGuiKey_Enter) && !ImGui::IsKeyDown(ImGuiKey_KeypadEnter)) {
        a.engine.releaseClip(keyHeld);
        keyHeld = kNoId;
      }
      const bool cmdEnter = (io.KeyCtrl || io.KeySuper) && !io.KeyShift && !io.KeyAlt &&
                            (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
      if (toScene) {
        // (the scene has the keys from the next frame)
      } else if (cmdEnter) {  // grid-1118: Cmd+Enter stops the selected slot's track, as the reference's
        if (groupCol(t)) {
          for (int u = t; u <= std::min(nCols - 1, t + s.tracks[static_cast<size_t>(t)].groupSize); ++u) a.engine.stopLiveTrack(u);
        } else {
          a.engine.stopLiveTrack(t);
        }
      } else if (plain && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) && groupCol(t)) {
        for (int u = t + 1; u <= std::min(nCols - 1, t + s.tracks[static_cast<size_t>(t)].groupSize); ++u) {
          const std::vector<int> in = slotClips(s, u, k);
          if (!in.empty()) launch(a, s.playlist[static_cast<size_t>(in.front())].id);
          else a.engine.stopLiveTrack(u);
        }
      } else if (plain && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) {
        if (!here.empty()) {
          keyHeld = s.playlist[static_cast<size_t>(here.front())].id;
          launch(a, keyHeld);
        } else {
          a.engine.stopLiveTrack(t);
        }
      }
      const bool cmd = io.KeyCtrl || io.KeySuper;
      if (!toScene) {  // (no slot edits once the selection moved to the scene)
        // grid2-1118: the edits work on every selected slot (a paste lands the copied block at this one).
        const bool many = selectedSlots().size() > 1;
        if (keys::pressed("playlist.delete")) {
          a.later([&a] { deleteSlots(a, "delete clips"); });
        }
        if (keys::pressed("playlist.copy")) {
          copySlots(a);
        }
        if (cmd && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_X, false) && (!here.empty() || many)) {
          a.later([&a] { copySlots(a), deleteSlots(a, "cut clips"); });
        }
        if (keys::pressed("playlist.paste") && (!gClipboard.empty() || !gBoard.empty()) && !groupCol(t)) {
          a.later([&a, t, k] { pasteSlots(a, t, k); });
        }
        if (keys::pressed("playlist.duplicate") && !groupCol(t)) {
          a.later([&a] { duplicateSlots(a); });
        }
        // grid2-1118: Cmd+E adds or removes the selected slots' stop buttons; Cmd+A selects every clip.
        if (cmd && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_E, false)) {
          a.later([&a] { toggleStopButtons(a); });
        }
        if (cmd && !io.KeyShift && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_A, false)) {
          selectAllSlots(a);
        }
        if (keys::pressed("playlist.insertSpace")) a.later([&a, k] { insertScene(a, k); });
        // Checkpoint 56 (N55-05): Cmd+Shift+M is the global Insert MIDI clip command (clips.insertMidiClip), which
        // takes this slot; a second handler here made the clip first and the command then said it could not.
        if (keys::pressed("playlist.mute") && !here.empty()) {
          const ObjectId id = s.playlist[static_cast<size_t>(here.front())].id;
          const bool to = !s.playlist[static_cast<size_t>(here.front())].muted;
          a.later([&a, id, to] { a.doc.editClip(id, to ? "deactivate clip" : "activate clip", [to](Clip& c) { c.muted = to; }); });
        }
      }
    }
  }
  ImGui::SetCursorScreenPos(o);
  // C44-19: as wide as the tracks, a free column and the pinned returns and Main.
  // N45-04: as tall as the window plus the scene rows that do not fit (they scroll under the titles).
  // c080-clips-c: the free column counts at least 112 px (a drop target), not a whole tile column, so a set
  // whose tracks just fit beside the pinned part does not get a scroll bar for a few pixels.
  // c080-pads-dock: the Pads grid has no drop column (its scroll ends on a column's edge).
  const float freeMin = extras && extras->wholeColumns ? 0.0f : std::min(colW, 112.0f);
  ImGui::Dummy(ImVec2(column(nCols) + freeMin - o.x + (mainX + kMainW + kPad - 8 - pinX0), av.y - 2 + static_cast<float>(std::max(0, rows - rowsFit)) * kSlotH));
  ImGui::EndChild();
  if (extras) {  // (the Pads window: no detail spot here to show a chosen track or clip in; Clips' view would later)
    gDetailWant = 0;
    gDetailFocus = false;
  }
}

namespace {
bool gCentreAsked = false;
}

void devCentreAsk() { gCentreAsked = true; }

void devCentreFrame(App& a) {
  if (!gCentreAsked) return;
  gCentreAsked = false;
  const struct { const char* name; ImFont* f; } fonts[] = {{"regular", a.fontRegular}, {"bold", a.fontBold}, {"mono", a.fontMono}};
  std::printf("CENTRE BEGIN\n");
  for (const auto& fo : fonts)
    for (float sz : {theme::kFontLabel, theme::kFontCaption, theme::kFontBody}) {
      ImFontBaked* b = fo.f ? fo.f->GetFontBaked(sz) : nullptr;
      const ImFontGlyph* cap = b ? b->FindGlyph('H') : nullptr;
      if (!cap) continue;
      for (float h : {15.0f, 16.0f, 18.0f, 20.0f, 22.0f, 24.0f}) {
        const float older = std::round(0.0f + (h - sz) * 0.5f) - 1, plain = std::round((h - sz) * 0.5f), now = theme::textTop(fo.f, sz, 0.0f, h);
        const float mid = (cap->Y0 + cap->Y1) * 0.5f;  // the cap band's middle from the pen
        std::printf("CENTRE %s %.0f box %.0f cap %.1f..%.1f older %+.1f plain %+.1f now %+.1f\n", fo.name, sz, h, cap->Y0, cap->Y1,
                    older + mid - h * 0.5f, plain + mid - h * 0.5f, now + mid - h * 0.5f);
      }
    }
  std::printf("CENTRE END\n");
  std::fflush(stdout);
}

namespace surface {
std::vector<int> columns(const App& a) {
  const Song& s = a.doc.song();
  const int n = gridColumns(s);
  const ColMap m = colMap(s, n);
  std::vector<int> out;
  for (int t = 0; t < n; ++t)
    if (!m.hidden[static_cast<size_t>(t)]) out.push_back(t);
  return out;
}
int scenes(const App& a) { return trackmodes::sceneCount(a.doc.song()); }
ObjectId slotClip(const App& a, int t, int k) {
  const Song& s = a.doc.song();
  const std::vector<int> in = slotClips(s, t, k);
  return in.empty() ? kNoId : s.playlist[static_cast<size_t>(in.front())].id;
}
void launchClip(App& a, ObjectId clip) { launch(a, clip); }
void launchScene(App& a, int k) { launchSceneRow(a, k, scenes(a)); }
}  // namespace surface

}  // namespace gl::livelook
