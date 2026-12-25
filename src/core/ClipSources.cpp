// Gridline — J-82: clip source usage and deletion (see ClipSources.h).
#include "ClipSources.h"
#include <algorithm>
#include "ClipLock.h"
#include "NameMatch.h"
#include <set>

namespace gl::ops {

namespace {

bool clipOf(const Clip& c, ClipKind kind, ObjectId source) {
  if (kind == ClipKind::Pattern) return c.kind == ClipKind::Pattern && c.pattern == source;
  return c.kind == kind && c.source == source;
}

}  // namespace

bool channelHasPatternData(const Song& s, ObjectId channel) {
  for (const auto& p : s.patterns) {
    if (auto it = p.notes.find(channel); it != p.notes.end() && !it->second.empty()) return true;
    if (auto it = p.steps.find(channel); it != p.steps.end())
      for (uint8_t v : it->second)
        if (v) return true;
  }
  return false;
}

bool isAudioClipSource(const Channel& ch) {
  return ch.plugin.type == "gl.sampler" && !ch.plugin.data.empty();
}

std::set<ObjectId> audioClipChannels(const Song& s) {
  std::set<ObjectId> out;
  auto take = [&](const std::vector<Clip>& v) {
    for (const auto& c : v)
      if (c.kind == ClipKind::Audio && s.channel(c.source)) out.insert(c.source);
  };
  take(s.playlist);
  for (int i = 0; i < static_cast<int>(s.arrangements.size()); ++i)
    if (i != s.currentArrangement) take(s.arrangements[static_cast<size_t>(i)].playlist);  // the current one is `playlist`
  for (const auto& ch : s.channels)
    if (ch.audioClip) out.insert(ch.id);
  return out;
}

int clipSourceUses(const Song& s, ClipKind kind, ObjectId source) {
  int n = 0;
  for (const auto& c : s.playlist) n += clipOf(c, kind, source) ? 1 : 0;
  for (int i = 0; i < static_cast<int>(s.arrangements.size()); ++i) {
    if (i == s.currentArrangement) continue;  // its content is `playlist`
    for (const auto& c : s.arrangements[static_cast<size_t>(i)].playlist) n += clipOf(c, kind, source) ? 1 : 0;
  }
  return n;
}

std::vector<ObjectId> unusedClipSources(const Song& s, ClipKind kind) {
  std::vector<ObjectId> out;
  if (kind == ClipKind::Pattern) {
    for (const auto& p : s.patterns)
      if (!clipSourceUses(s, kind, p.id)) out.push_back(p.id);
  } else if (kind == ClipKind::Audio) {
    for (const auto& ch : s.channels)
      if (isAudioClipSource(ch) && !clipSourceUses(s, kind, ch.id) && !channelHasPatternData(s, ch.id)) out.push_back(ch.id);
  } else {
    for (const auto& a : s.automations)
      if (!clipSourceUses(s, kind, a.id)) out.push_back(a.id);
  }
  return out;
}

bool clipSourceMatches(const Song& s, ClipKind kind, ObjectId source, const std::string& query) {
  if (kind == ClipKind::Pattern) {
    const Pattern* p = s.pattern(source);
    return p && namematch::hasWords(p->name, query);
  }
  if (kind == ClipKind::Audio) {
    const Channel* c = s.channel(source);
    if (!c) return false;
    const std::string& file = c->plugin.data;  // a word may be in the channel's name, another in the file's
    const size_t cut = file.find_last_of("/\\");
    return namematch::hasWords(c->name + "\n" + (cut == std::string::npos ? file : file.substr(cut + 1)), query);
  }
  const AutomationClip* ac = s.automation(source);
  return ac && namematch::hasWords(ac->name, query);
}

int deleteClipSources(Document& d, ClipKind kind, const std::vector<ObjectId>& sources) {
  int n = 0;
  d.beginGroup("delete clip sources");
  std::set<ObjectId> seen;
  for (ObjectId id : sources) {
    if (!seen.insert(id).second) continue;
    if (kind == ClipKind::Pattern) {
      if (d.song().patterns.size() > 1 && d.removePattern(id)) ++n;
    } else if (kind == ClipKind::Audio) {
      if (d.removeChannel(id)) ++n;
    } else if (const AutomationClip* ac = d.song().automation(id)) {
      if (const cliplock::Held h = cliplock::holder(d.song(), ClipKind::Automation, id)) {  // K-581: a clip of it is on a locked track
        d.refuseLocked(h.track, ac->name, h.arrangement);
        continue;
      }
      d.editSong("delete automation clip", [id](Song& s) {
        s.automations.erase(std::remove_if(s.automations.begin(), s.automations.end(), [id](const AutomationClip& a) { return a.id == id; }),
                            s.automations.end());
        auto drop = [id](std::vector<Clip>& v) {
          v.erase(std::remove_if(v.begin(), v.end(), [id](const Clip& c) { return clipOf(c, ClipKind::Automation, id); }), v.end());
        };
        drop(s.playlist);
        for (auto& a : s.arrangements) drop(a.playlist);
      });
      ++n;
    }
  }
  d.endGroup();
  return n;
}

}  // namespace gl::ops
