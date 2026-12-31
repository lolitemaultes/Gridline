// Gridline - the track model's pure questions. See TrackModel.h.
#include "TrackModel.h"

#include <algorithm>
#include <vector>
#include "Automation.h"
#include "TrackModes.h"

namespace gl::trackmodel {

const Channel* trackSound(const Song& s, int track, const Clip* clip) {
  if (track < 0 || track >= static_cast<int>(s.tracks.size())) return nullptr;
  if (const Channel* c = trackmodes::linkedChannel(s, track)) return c;
  auto soundOf = [&s](const Clip& k) -> const Channel* {
    if (k.kind == ClipKind::Audio) return s.channel(k.source);
    if (k.kind == ClipKind::Pattern)
      if (const Pattern* p = s.pattern(k.pattern))
        for (const Channel& c : s.channels)
          if (p->notes.count(c.id) || p->steps.count(c.id)) return &c;
    return nullptr;
  };
  if (clip && clip->track == track)
    if (const Channel* c = soundOf(*clip)) return c;
  const Clip* first = nullptr;
  for (const Clip& k : s.playlist)
    if (k.track == track && (!first || k.start < first->start) && soundOf(k)) first = &k;
  if (first) return soundOf(*first);
  return s.channel(s.tracks[static_cast<size_t>(track)].sound);  // R08-07: the sound it kept
}

const MixerTrack* trackStrip(const Song& s, int track, ObjectId busHint) {
  if (track < 0 || track >= static_cast<int>(s.tracks.size()) || s.mixer.empty()) return nullptr;
  const ObjectId master = s.mixer[0].id;
  if (const MixerTrack* mt = trackmodes::linkedMixer(s, track); mt && mt->id != master) return mt;
  std::vector<ObjectId> outs;  // the mixer tracks the track's sounds play into, in order
  auto add = [&](const Channel* c) {
    if (c && c->mixerTrack != master && s.mixerTrack(c->mixerTrack) && std::find(outs.begin(), outs.end(), c->mixerTrack) == outs.end()) outs.push_back(c->mixerTrack);
  };
  if (const Channel* c = trackmodes::linkedChannel(s, track)) add(c);
  if (outs.empty()) {
    // K-142 (0.7.8): a pattern met again adds nothing new (its channels' mixer tracks are in the
    // list already, in the place they first came), so each is looked at once: a large project's
    // track repeats a few patterns hundreds of times, and Smooth asks this every frame.
    static thread_local std::vector<ObjectId> seenPatterns;  // (a short list, looked through, kept: no allocation per call)
    seenPatterns.clear();
    for (const Clip& k : s.playlist) {
      if (k.track != track) continue;
      if (k.kind == ClipKind::Audio) add(s.channel(k.source));
      else if (k.kind == ClipKind::Pattern && std::find(seenPatterns.begin(), seenPatterns.end(), k.pattern) == seenPatterns.end() &&
               (seenPatterns.push_back(k.pattern), true))
        if (const Pattern* p = s.pattern(k.pattern))
          for (const Channel& c : s.channels)
            if (p->notes.count(c.id) || p->steps.count(c.id)) add(&c);
    }
  }
  if (outs.empty()) add(s.channel(s.tracks[static_cast<size_t>(track)].sound));  // R08-07: the sound it kept
  if (outs.empty()) {  // checkpoint 48: a bus track (automation of a bus) shows the bus's strip
    if (busHint != kNoId) {
      const ObjectId bus = busHint;
      bool theirs = false;  // (the view is from this song: the track holds that bus's automation)
      for (const Clip& k : s.playlist)
        if (k.track == track && k.kind == ClipKind::Automation)
          if (const AutomationClip* ac = s.automation(k.source); ac && ac->owner == bus) theirs = true;
      if (theirs) return s.mixerTrack(bus);
    }
    return nullptr;
  }
  if (outs.size() == 1) return s.mixerTrack(outs.front());
  // Several: the first mixer track (not the master) every one of them sends its sound into.
  const MixerTrack* first = s.mixerTrack(outs.front());
  for (const Send& sd : first->sends) {
    if (sd.sidechain || sd.to == master) continue;
    bool all = true;
    for (const ObjectId o : outs) {
      const MixerTrack* m = s.mixerTrack(o);
      bool sends = false;
      for (const Send& q : m->sends) sends = sends || (q.to == sd.to && !q.sidechain);
      all = all && sends;
    }
    if (all)
      if (const MixerTrack* bus = s.mixerTrack(sd.to)) return bus;
  }
  return first;
}

bool laneSetClip(const Song& s, const Clip& c) {
  return c.kind == ClipKind::Automation && c.track >= 0 && static_cast<size_t>(c.track) < s.tracks.size() && s.tracks[static_cast<size_t>(c.track)].laneSet;
}

}  // namespace gl::trackmodel
