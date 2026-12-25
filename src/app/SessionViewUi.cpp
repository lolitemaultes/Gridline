// Gridline - K-472 V3: the live copy's view sidecar, app side (SessionViewUi.h).
#include "SessionViewUi.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include "App.h"
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "HostedUi.h"
#include "TrackerView.h"
#include "../core/LayoutPreset.h"

namespace gl::sessionviewui {

namespace sv = sessionview;

sv::SessionView capture(App& a, int64_t nowUtc, const sv::SessionView* last, bool forRescue) {
  sv::SessionView v;
  if (last) v = *last;  // (the rescue keeps the parts it cannot read)
  v.written = nowUtc;
  v.layout = layout::id(layoutui::active());
  if (!forRescue) {
    v.windows.clear();
    for (const layoutui::WindowFlag& f : layoutui::windowFlags(a))
      if (f.open && *f.open) v.windows.push_back(f.window);
    v.trackerPage.clear();
    if (layoutui::active() == layout::Preset::Tracker) {
      const std::vector<std::string> fronts = layoutui::frontWindows(a);
      if (!fronts.empty()) v.trackerPage = fronts.front();
    }
  }
  v.curPattern = a.curPattern, v.selChannel = a.selChannel, v.selMixer = a.selMixer;
  v.selChannels.assign(a.selChannels.begin(), a.selChannels.end());
  v.clips.assign(a.playlist.selected.begin(), a.playlist.selected.end());
  v.plPxPerTick = a.playlist.pxPerTick, v.plTrackHeight = a.playlist.trackHeight;
  v.plScrollX = a.playlist.scrollX, v.plScrollY = a.playlist.scrollY;
  v.plSelStart = a.playlist.selStart, v.plSelEnd = a.playlist.selEnd;
  v.prPxPerTick = a.piano.pxPerTick, v.prRowHeight = a.piano.rowHeight;
  v.prScrollX = a.piano.scrollX, v.prScrollY = a.piano.scrollY;
  v.prPattern = a.piano.selPattern, v.prChannel = a.piano.selChannel;
  v.prNotes.clear();
  for (size_t n : a.piano.selected) v.prNotes.push_back(static_cast<int>(n));
  v.trackerTrack = trackerview::cursorTrack(), v.trackerRow = trackerview::cursorRow();
  v.playMode = static_cast<int>(a.engine.mode());
  v.position = a.engine.position();
  v.looping = a.playlist.selEnd > a.playlist.selStart;
  v.loopStart = static_cast<double>(a.playlist.selStart), v.loopEnd = static_cast<double>(a.playlist.selEnd);
  const UndoStack& h = a.doc.history();
  v.steps.clear();
  for (int i = 0; i < static_cast<int>(h.size()); ++i) v.steps.push_back({h.labelAt(static_cast<size_t>(i)), h.timestampAt(static_cast<size_t>(i))});
  v.undoPos = static_cast<int>(h.position());
  v.stalePlugins.clear();
  for (const StaleState& s : staleHostedStates(a)) v.stalePlugins.push_back({s.name, s.since});
  return v;
}

void apply(App& a, const sv::SessionView& v) {
  const Song& s = a.doc.song();
  // The layout (a retired one opens Studio, as everywhere else).
  const layout::Preset want = layout::fromId(v.layout);
  if (!v.layout.empty() && want != layoutui::active()) layoutui::choose(a, want, layout::linkedFromSettings(a.settings));
  // The windows: as they were (only those this build has).
  if (!v.windows.empty()) {
    const std::set<std::string> open(v.windows.begin(), v.windows.end());
    for (const layoutui::WindowFlag& f : layoutui::windowFlags(a))
      if (f.open) *f.open = open.count(f.window) != 0;
  }
  if (v.curPattern != kNoId && s.pattern(v.curPattern)) a.selectPattern(v.curPattern);
  if (v.selChannel != kNoId && s.channel(v.selChannel)) a.selChannel = v.selChannel;
  if (v.selMixer != kNoId && s.mixerTrack(v.selMixer)) a.selMixer = v.selMixer;
  a.selChannels.clear();
  for (uint32_t id : v.selChannels)
    if (s.channel(id)) a.selChannels.insert(id);
  a.playlist.selected.clear();
  for (uint32_t id : v.clips)
    if (s.clip(id)) a.playlist.selected.insert(id);
  if (v.plPxPerTick > 0) a.playlist.pxPerTick = static_cast<float>(v.plPxPerTick);
  if (v.plTrackHeight > 0) a.playlist.trackHeight = static_cast<float>(v.plTrackHeight);
  a.playlist.scrollX = static_cast<float>(std::max(0.0, v.plScrollX)), a.playlist.scrollY = static_cast<float>(std::max(0.0, v.plScrollY));
  a.playlist.selStart = static_cast<Tick>(v.plSelStart), a.playlist.selEnd = static_cast<Tick>(v.plSelEnd);
  if (v.prPxPerTick > 0) a.piano.pxPerTick = static_cast<float>(v.prPxPerTick);
  if (v.prRowHeight > 0) a.piano.rowHeight = static_cast<float>(v.prRowHeight);
  a.piano.scrollX = static_cast<float>(v.prScrollX), a.piano.scrollY = static_cast<float>(v.prScrollY);
  a.piano.centred = true;  // (the scroll is the one put back, not a first-open centring)
  if (v.prPattern != kNoId && s.pattern(v.prPattern)) a.piano.selPattern = v.prPattern;
  if (v.prChannel != kNoId && s.channel(v.prChannel)) a.piano.selChannel = v.prChannel;
  a.piano.selected.clear();
  for (int n : v.prNotes)
    if (n >= 0) a.piano.selected.insert(static_cast<size_t>(n));
  if (layoutui::active() == layout::Preset::Tracker) {
    if (!v.trackerPage.empty()) trackerview::showPage(a, v.trackerPage.c_str());
    trackerview::setCursor(v.trackerTrack, v.trackerRow);
  }
  if (v.playMode >= 0 && v.playMode <= static_cast<int>(PlayMode::Live)) a.engine.setMode(static_cast<PlayMode>(v.playMode));
  if (v.position >= 0) a.engine.setPosition(static_cast<Tick>(std::llround(v.position)));
}

}  // namespace gl::sessionviewui
