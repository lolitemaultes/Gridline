// Gridline — K-358 R3: record setups. See RecordSetups.h.
#include "RecordSetups.h"
#include <algorithm>
#include "Document.h"

namespace gl::recsets {

namespace {
bool valid(const Song& s, int index) { return index >= 0 && index < static_cast<int>(s.recordSetups.size()); }
}  // namespace

RecSet capture(const Song& s, const std::string& name) {
  RecSet r;
  r.name = name;
  for (const MixerTrack& m : s.mixer) {
    if (m.id == s.masterId() || !(m.armed || m.input >= 0)) continue;
    RecSet::Track t;
    t.track = m.id;
    t.armed = m.armed;
    t.input = m.input;
    t.inputStereo = m.inputStereo;
    t.monitor = m.monitor;
    t.recPoint = m.recPoint;
    t.inputTrim = m.inputTrim;
    t.inputInvert = m.inputInvert;
    r.tracks.push_back(t);
  }
  return r;
}

std::string newName(const Song& s) {
  for (int k = 1;; ++k) {
    const std::string n = "Setup " + std::to_string(k);
    if (std::none_of(s.recordSetups.begin(), s.recordSetups.end(), [&](const RecSet& r) { return r.name == n; })) return n;
  }
}

int save(Document& d, const std::string& name) {
  if (name.empty()) return -1;
  const RecSet setup = capture(d.song(), name);
  int at = -1;
  d.editSong("save record setup", [&](Song& s) {
    for (size_t i = 0; i < s.recordSetups.size(); ++i)
      if (s.recordSetups[i].name == name) at = static_cast<int>(i);
    if (at >= 0)
      s.recordSetups[static_cast<size_t>(at)] = setup;
    else
      at = static_cast<int>(s.recordSetups.size()), s.recordSetups.push_back(setup);
  });
  return at;
}

bool rename(Document& d, int index, const std::string& name) {
  if (!valid(d.song(), index) || name.empty()) return false;
  for (const RecSet& r : d.song().recordSetups)
    if (r.name == name) return false;  // in use (also: the same name again)
  d.editSong("rename record setup", [&](Song& s) { s.recordSetups[static_cast<size_t>(index)].name = name; });
  return true;
}

bool remove(Document& d, int index) {
  if (!valid(d.song(), index)) return false;
  d.editSong("delete record setup", [&](Song& s) { s.recordSetups.erase(s.recordSetups.begin() + index); });
  return true;
}

RecallResult recall(Document& d, int index) {
  RecallResult r;
  const Song& s0 = d.song();
  if (!valid(s0, index)) return r;
  r.found = true;
  const RecSet setup = s0.recordSetups[static_cast<size_t>(index)];
  for (const RecSet::Track& t : setup.tracks) {
    const MixerTrack* m = s0.mixerTrack(t.track);
    if (!m) ++r.missing;
    else if (t.armed && m->recordSafe) r.skippedSafe.push_back(t.track);
  }
  const Song before = s0;
  d.editSong("recall record setup", [&](Song& s) {
    for (MixerTrack& m : s.mixer) {
      if (m.id == s.masterId()) continue;
      const RecSet::Track* t = nullptr;
      for (const RecSet::Track& x : setup.tracks)
        if (x.track == m.id) t = &x;
      if (!t) {
        m.armed = false;  // not in the setup: it does not record
        continue;
      }
      m.armed = t->armed && !m.recordSafe;
      m.input = t->input;
      m.inputStereo = t->inputStereo;
      m.monitor = t->monitor;
      m.recPoint = t->recPoint;
      m.inputTrim = t->inputTrim;
      m.inputInvert = t->inputInvert;
    }
  });
  r.changed = !(d.song() == before);
  return r;
}

}  // namespace gl::recsets
