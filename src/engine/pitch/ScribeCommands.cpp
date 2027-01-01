// Gridline - Scribe edits as commands (K-84 phase 6). See ScribeCommands.h.
#include "ScribeCommands.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <random>
#include "../../core/Automation.h"
#include "../../core/ClipRate.h"
#include "../../core/Document.h"
#include "../../core/Song.h"
#include "../Sample.h"
#include "CurveRender.h"
#include "PolyAnalysis.h"
#include "ScribeEngine.h"
#include "ScribeLink.h"
#include "ScribeOps.h"

namespace gl::pitch::scribe::cmd {

namespace {

namespace ed = edit;

Result failed(const std::string& e) {
  Result r;
  r.error = e;
  return r;
}

bool flag(const Json& a, const char* key, bool dflt) {
  const Json* v = a.find(key);
  if (!v) return dflt;
  if (v->is(Json::Type::Bool)) return v->boolean;
  if (v->is(Json::Type::Number)) return v->number != 0;
  return dflt;
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// The site this process mints split ids with (not collaborating here: a random one, as the canvas does).
uint64_t site() {
  static const uint64_t s = [] {
    std::random_device rd;
    return ((static_cast<uint64_t>(rd()) << 16) ^ static_cast<uint64_t>(rd())) | 1ull;
  }();
  return s;
}

bool parseKey(const Json& j, int& key) {
  if (j.is(Json::Type::Number)) {
    key = std::clamp(static_cast<int>(std::lround(j.number)), 0, 11);
    return std::isfinite(j.number);
  }
  if (!j.is(Json::Type::String) || j.str.empty()) return false;
  static const int base[] = {9, 11, 0, 2, 4, 5, 7};  // A..G
  const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(j.str[0])));
  if (c < 'A' || c > 'G') return false;
  int k = base[c - 'A'];
  if (j.str.size() > 1 && (j.str[1] == '#' || j.str[1] == 's')) ++k;
  if (j.str.size() > 1 && j.str[1] == 'b') --k;
  key = (k % 12 + 12) % 12;
  return true;
}

// The notes the call names (ids, in model order); `err` when one does not exist.
bool pick(const Model& m, const Json* notes, std::vector<std::string>& out, std::string& err) {
  out.clear();
  if (!notes || notes->is(Json::Type::Null)) return true;
  std::vector<Json> list = notes->is(Json::Type::Array) ? notes->array : std::vector<Json>{*notes};
  for (const Json& n : list) {
    if (n.is(Json::Type::Number)) {
      const long long i = std::isfinite(n.number) ? std::llround(n.number) : 0;
      if (i < 1 || i > static_cast<long long>(m.notes.size())) {
        err = "no note " + std::to_string(i) + " (the clip has " + std::to_string(m.notes.size()) + ")";
        return false;
      }
      out.push_back(m.notes[static_cast<size_t>(i - 1)].id);
    } else if (n.is(Json::Type::String) && m.index(n.str) >= 0) {
      out.push_back(n.str);
    } else {
      err = "no note " + (n.is(Json::Type::String) ? "\"" + n.str + "\"" : std::string("of that kind"));
      return false;
    }
  }
  return true;
}

Json numJ(double v) { return Json::makeNumber(std::round(v * 1000.0) / 1000.0); }
Json boolJ(bool b) {
  Json j;
  j.type = Json::Type::Bool;
  j.boolean = b;
  return j;
}

// K-470 K6: what the analysis knows about a note (its voice in chords and parts, how sure it is, a doubled part).
void addAnalysisFields(Json& o, const NoteEdit& n, const MelodicAnalysis* ana) {
  if (!ana) return;
  const Note* an = analysisNote(*ana, n);
  if (!an) return;
  o.object["confidence"] = numJ(an->confidence);
  if (ana->mode == 1) {
    o.object["voice"] = Json::makeNumber(an->voice);
    o.object["doubled"] = boolJ(an->doubled);
  }
  static const char* doubts[] = {"", "breathy", "two pitches", "short", "unsteady"};
  if (an->doubt > 0 && an->doubt < 5) o.object["doubt"] = Json::makeString(doubts[an->doubt]);
}

Json notesJson(const Model& m, const MelodicAnalysis* ana) {
  const double sr = m.src.sampleRate > 0 ? m.src.sampleRate : 48000.0;
  Json arr = Json::makeArray();
  for (size_t i = 0; i < m.notes.size(); ++i) {
    const NoteEdit& n = m.notes[i];
    if (n.noise) continue;
    Json o = Json::makeObject();
    auto num = [](double v) { return Json::makeNumber(std::round(v * 1000.0) / 1000.0); };
    o.object["number"] = Json::makeNumber(static_cast<double>(i + 1));
    o.object["id"] = Json::makeString(n.id);
    Json on;
    on.type = Json::Type::Bool;
    on.boolean = n.on;
    o.object["on"] = on;
    o.object["pitch"] = num(n.pitch);
    o.object["orig"] = num(n.orig);
    o.object["name"] = Json::makeString(ed::pitchName(targetCentre(m, n)));
    o.object["start"] = num(ed::outStart(n) / sr);
    o.object["end"] = num(ed::outEnd(n) / sr);
    o.object["drift"] = num(n.drift);
    o.object["vibrato"] = num(n.vib);
    o.object["level"] = num(n.gainDb);
    o.object["formant"] = num(n.formant);
    addAnalysisFields(o, n, ana);
    arr.array.push_back(std::move(o));
  }
  return arr;
}

}  // namespace

Result run(Document& d, const Json& a) {
  const Song& s = d.song();
  // the owner: a linked clip or a Scribe channel
  ObjectId clipId = kNoId, chanId = kNoId;
  Model m;
  std::string owner, sourcePath;  // K-470 K6: the link's owner and its sound (the analysis, the hint, an engine update)
  if (const Json* c = a.find("clip"); c && c->is(Json::Type::Number)) {
    clipId = jsonInt<ObjectId>(c->number);
    const Clip* k = s.clip(clipId);
    if (!k || k->kind != ClipKind::Audio) return failed("no audio clip with id " + std::to_string(clipId) + " (get_playlist lists them)");
    if (k->scribe.empty()) return failed("the clip's notes are not open: use its menu's Note edits > Edit notes first");
    if (!link::clipModel(k->scribe, m)) return failed("the clip's note edits do not parse");
    owner = link::clipOwner(clipId);
    if (const Channel* src = s.channel(k->source)) sourcePath = src->plugin.data;
  } else if (const Json* ch = a.find("channel"); ch && ch->is(Json::Type::Number)) {
    const long long n = std::isfinite(ch->number) ? std::llround(ch->number) : 0;
    if (n < 1 || n > static_cast<long long>(s.channels.size())) return failed("no channel " + std::to_string(n));
    const Channel& c = s.channels[static_cast<size_t>(n - 1)];
    if (c.plugin.type != "gl.scribe") return failed("channel " + std::to_string(n) + " is not a Scribe instrument");
    chanId = c.id;
    owner = link::pluginOwner(c.plugin.data, c.id);
    sourcePath = c.plugin.data;
    Json j;
    if (!c.plugin.model.empty() && (!jsonParse(c.plugin.model, j) || !fromJson(j, m))) return failed("the channel's notes do not parse");
  } else {
    return failed("give a clip (its id) or a channel (its number)");
  }
  const std::string op = lower(a.text("op", "list"));
  link::Service& svc = link::Service::get();
  const std::shared_ptr<const MelodicAnalysis> ana = owner.empty() ? nullptr : svc.analysis(owner);
  auto write = [&](const Model& x, const std::string& label) {
    if (clipId != kNoId) {
      link::ClipLink l;
      link::parseClipLink(s.clip(clipId)->scribe, l);
      const std::string text = link::clipLinkText(l, x);
      d.editClip(clipId, label, [&](Clip& c) { c.scribe = text; });
    } else {
      const std::string text = jsonCompact(toJson(x));
      d.editChannel(chanId, label, [&](Channel& c) { c.plugin.model = text; });
    }
  };
  auto engineJson = [&](Json& o, const Model& x) {
    o.object["mode"] = Json::makeString(x.ana.mode == "polyphonic" ? "chords" : "melody");
    o.object["analyser"] = Json::makeNumber(x.ana.version);
    o.object["renderer"] = Json::makeNumber(rendererFor(x));
    o.object["engine_outdated"] = boolJ(engineOutdated(x));
  };
  // K-470 K6: Analyse as (melody or chords and parts), the note engine update, the state of the work
  if (op == "analyse" || op == "analyze") {
    const std::string mode = lower(a.text("mode"));
    if (mode != "melody" && mode != "chords") return failed("mode is melody or chords");
    Model x = m;
    const bool changed = link::ops::setAnalyseMode(x, mode == "chords");
    if (changed) write(x, mode == "chords" ? "scribe: analyse as chords and parts" : "scribe: analyse as melody");
    Result r;
    r.ok = true;
    r.data = Json::makeObject();
    engineJson(r.data, x);
    r.data.object["changed"] = Json::makeNumber(changed ? 1 : 0);
    r.summary = changed ? "analysing the sound again as " + std::string(mode == "chords" ? "chords and parts" : "a melody") + " (scribe_status shows how far)"
                        : "already analysed as " + std::string(mode == "chords" ? "chords and parts" : "a melody");
    return r;
  }
  if (op == "update_engine") {
    if (m.notes.empty()) return failed("no notes yet: Scribe is still finding them (try again in a moment)");
    if (!engineOutdated(m)) return failed("this Scribe already uses the newest note engine");
    if (!svc.engineUpdatePending(owner)) {  // not started yet: start it
      const SamplePtr src = sourcePath.empty() ? nullptr : sampleCache().request(sourcePath);
      if (!src || !svc.startEngineUpdate(owner, src, m)) return failed("the sound is not loaded yet (try again in a moment)");
    }
    EngineUpdate up;
    std::string e;
    const int st = svc.pollEngineUpdate(owner, &up, &e);
    Result r;
    r.ok = true;
    r.data = Json::makeObject();
    if (st == 1) {  // finished: one undo step
      write(up.model, "scribe: update the note engine");
      engineJson(r.data, up.model);
      r.data.object["state"] = Json::makeString("done");
      Json lost = Json::makeArray();
      for (const std::string& id : up.unmapped) lost.array.push_back(Json::makeString(id));
      r.data.object["unmapped"] = lost;
      r.data.object["mapped"] = Json::makeNumber(up.mapped);
      r.summary = up.unmapped.empty() ? "the note engine is updated; every edit was carried over"
                                      : "the note engine is updated; " + std::to_string(up.unmapped.size()) + " edited notes found no note (undo brings them back)";
      return r;
    }
    if (st < 0) return failed("the note engine could not be updated: " + e);
    engineJson(r.data, m);
    r.data.object["state"] = Json::makeString("analysing");
    r.summary = "updating the note engine: call scribe_update_engine again to apply it when it is done (scribe_status shows how far)";
    return r;
  }
  if (op == "status") {
    const link::Status st = owner.empty() ? link::Status{} : svc.status(owner);
    Result r;
    r.ok = true;
    r.data = Json::makeObject();
    r.data.object["phase"] = Json::makeString(link::phaseName(st.phase));
    r.data.object["percent"] = Json::makeNumber(std::round(std::clamp(st.progress, 0.f, 1.f) * 100.0));
    r.data.object["notes"] = Json::makeNumber(static_cast<double>(m.notes.size()));
    r.data.object["edited"] = boolJ(st.edited);
    r.data.object["take_ready"] = boolJ(st.takeReady);
    if (!st.error.empty()) r.data.object["error"] = Json::makeString(st.error);
    engineJson(r.data, m);
    const SamplePtr src = sourcePath.empty() ? nullptr : sampleCache().request(sourcePath);
    const link::Service::ChordHint h = svc.chordHint(owner, src, m);
    if (h.applies) {
      Json hint = Json::makeObject();
      hint.object["ready"] = boolJ(h.ready);
      hint.object["sounds_like_chords"] = boolJ(h.show);
      hint.object["share"] = numJ(h.share);
      r.data.object["chords_hint"] = hint;
    }
    r.summary = std::string(link::phaseName(st.phase)) + (st.phase == link::Phase::Analysing || st.phase == link::Phase::Rendering
                                                               ? " " + std::to_string(static_cast<int>(std::lround(std::clamp(st.progress, 0.f, 1.f) * 100.0))) + " %"
                                                               : std::string());
    return r;
  }
  if (m.notes.empty() && op != "list") return failed("no notes yet: Scribe is still finding them (try again in a moment)");
  std::vector<std::string> ids;
  std::string err;
  if (!pick(m, a.find("notes"), ids, err)) return failed(err);
  ed::Snap snap = ed::Snap::Off;
  if (const std::string sn = lower(a.text("snap")); !sn.empty() && !ed::parseSnap(sn, snap)) return failed("snap is off, scale, semitone or chord");
  // the op on a copy
  Model x = m;
  std::string label = "scribe: " + op;
  int changed = 0;
  if (op == "list") {
  } else if (op == "set_pitch") {
    const Json* v = a.find("value");
    if (!v || !v->is(Json::Type::Number)) return failed("set_pitch needs value (a MIDI pitch)");
    changed = ed::setPitch(x, ids, v->number);
  } else if (op == "move_pitch") {
    const double st = a.num("semitones", NAN);
    if (!std::isfinite(st)) return failed("move_pitch needs semitones");
    changed = ed::dragPitch(x, ids.empty() ? ed::existing(x, {}) : ids, {}, st, snap);
  } else if (op == "correct") {
    ed::CorrectOpts co;
    co.centre = std::clamp(a.num("amount", 1.0), 0.0, 1.0);
    co.drift = std::clamp(a.num("drift", 0.0), 0.0, 1.0);
    co.snap = snap == ed::Snap::Off ? ed::Snap::Scale : snap;
    co.skipEdited = flag(a, "skip_edited", false);
    changed = ed::correct(x, ids, co);
  } else if (op == "centre" || op == "center") {
    changed = ed::centre(x, ids, snap == ed::Snap::Off ? ed::Snap::Semitone : snap);
  } else if (op == "quantize") {
    if (clipId == kNoId) return failed("quantize works on a clip's notes (the song's grid is where the clip plays)");
    const Clip* k = s.clip(clipId);
    const Channel* ch = s.channel(k->source);
    if (!ch) return failed("the clip has no channel");
    const std::string g = lower(a.text("grid", "1/8"));
    double step = 0;  // ticks
    const double ppq = static_cast<double>(s.ppq);
    if (g == "bar") step = ppq * 4;
    else if (g == "beat" || g == "1/4") step = ppq;
    else if (g == "1/8") step = ppq / 2;
    else if (g == "1/16") step = ppq / 4;
    else if (g == "1/8t") step = ppq / 3;
    else if (g == "1/16t") step = ppq / 6;
    else return failed("grid is bar, beat, 1/8, 1/16, 1/8t or 1/16t");
    auto map = std::make_shared<TempoMap>();
    map->build(s);
    const ClipRate cr = clipRate(*ch, *k);
    const double speed = k->syncBpm > 0 ? 1.0 : (cr.speed > 1e-6 ? cr.speed : 1.0);
    const double startTick = static_cast<double>(k->start), srcStart = k->audioStart, rate = x.src.sampleRate > 0 ? x.src.sampleRate : 48000.0;
    auto grid = [&](double sample) {
      const double sec = sample / rate;
      const double tick = map->tickAtSeconds(map->secondsAt(startTick) + (sec - srcStart) / speed);
      const double t = std::round(tick / step) * step;
      return (srcStart + (map->secondsAt(t) - map->secondsAt(startTick)) * speed) * rate;
    };
    changed = ed::quantize(x, ids, grid, std::clamp(a.num("strength", 1.0), 0.0, 1.0), flag(a, "keep_joined", true));
  } else if (op == "even_levels") {
    std::shared_ptr<const MelodicAnalysis> an = link::Service::get().analysis(clipId != kNoId ? link::clipOwner(clipId) : std::string());
    if (!an) return failed("even_levels needs the clip's analysis (open its notes once so it is read)");
    changed = ed::evenLevels(x, ids, std::clamp(a.num("amount", 0.5), 0.0, 1.0), [&](const NoteEdit& n) { return ed::noteLevelDb(*an, n); });
  } else if (op == "humanize") {
    changed = ed::humanize(x, ids, std::clamp(a.num("cents", 10.0), 0.0, 100.0), std::clamp(a.num("ms", 10.0), 0.0, 100.0),
                           static_cast<uint64_t>(std::max(0.0, a.num("seed", 1.0))));
  } else if (op == "transition") {
    if (ids.empty()) return failed("transition needs notes (the first of the two)");
    const std::string nx = ed::nextNote(x, ids[0]);
    if (nx.empty()) return failed("there is no next note");
    changed = ed::setTransition(x, ids[0], nx, static_cast<float>(std::clamp(a.num("seconds", 0.0), 0.0, 1.0)));
  } else if (op == "border") {
    if (ids.empty()) return failed("border needs notes (the first of the two)");
    const std::string nx = ed::nextNote(x, ids[0]);
    const double at = a.num("time", NAN);
    if (nx.empty() || !std::isfinite(at)) return failed("border needs a next note that touches it and time (seconds of the source)");
    const double rate = x.src.sampleRate > 0 ? x.src.sampleRate : 48000.0;
    if (!ed::moveBorder(x, ids[0], nx, static_cast<int64_t>(std::llround(at * rate)))) return failed("the two notes do not touch, or the border cannot go there");
    changed = 1;
  } else if (op == "copy_edits") {
    const Json* from = a.find("from");
    std::vector<std::string> src;
    if (!from || !pick(x, from, src, err) || src.empty()) return failed(err.empty() ? "copy_edits needs from (the note to copy from)" : err);
    changed = ed::pasteEdits(x, ids, ed::copyEdits(x.notes[static_cast<size_t>(x.index(src[0]))]));
  } else if (op == "set_reference") {
    const double hz = a.num("hz", NAN);
    if (!std::isfinite(hz)) return failed("set_reference needs hz (400..480)");
    changed = ed::setReference(x, hz) ? 1 : 0;
  } else if (op == "set") {
    ed::Field f;
    if (!ed::parseField(a.text("field"), f)) return failed("set needs field (drift, vibrato, transition_in, transition_out, level, formant, ...)");
    const double v = a.num("value", NAN);
    if (!std::isfinite(v)) return failed("set needs value");
    changed = ed::setField(x, ids, f, static_cast<float>(v));
    label = std::string("scribe: note ") + ed::fieldName(f);
  } else if (op == "split") {
    if (ids.empty()) return failed("split needs notes (the note to cut)");
    const NoteEdit& n = x.notes[static_cast<size_t>(x.index(ids[0]))];
    const double u = std::clamp(a.num("at", 0.5), 0.0, 1.0);
    const int64_t at = n.t0 + static_cast<int64_t>(std::llround(u * static_cast<double>(n.t1 - n.t0)));
    if (!ed::split(x, ids[0], at, ed::mintId(x, site()))) return failed("the note cannot be split there (a part would be under 20 ms, or it is locked)");
    changed = 1;
  } else if (op == "join") {
    if (ids.empty()) return failed("join needs notes (the first of the two)");
    const std::string nx = ed::nextNote(x, ids[0]);
    if (nx.empty() || !ed::join(x, ids[0], nx)) return failed("there is no next note to join");
    changed = 1;
  } else if (op == "delete" || op == "restore") {
    changed = ed::setOn(x, ids, op == "restore");
  } else if (op == "reset") {
    ed::Aspect asp = ed::Aspect::All;
    if (const std::string as = lower(a.text("aspect")); !as.empty() && !ed::parseAspect(as, asp)) return failed("aspect is pitch, timing, level, formant or all");
    changed = ed::resetAspect(x, ids, asp);
  } else if (op == "set_scale") {
    int key = x.g.key;
    if (const Json* k = a.find("key"); k && !parseKey(*k, key)) return failed("key is 0..11 or a note name");
    const ed::ScaleDef* def = nullptr;
    const std::string want = lower(a.text("scale"));
    for (const ed::ScaleDef& sd : ed::scales())
      if (lower(sd.name) == want) def = &sd;
    if (!want.empty() && !def) return failed("unknown scale \"" + want + "\"");
    const uint16_t mask = def ? def->mask : x.g.mask;
    const bool minor = def ? def->minor : x.g.minor;
    changed = (key != x.g.key || mask != x.g.mask || minor != x.g.minor) ? 1 : 0;
    ed::setScale(x, key, minor, mask);
  } else {
    return failed("unknown op \"" + op + "\"");
  }
  if (changed > 0) {
    normalize(x);
    if (!link::modelFits(x)) return failed("too many edits to keep (over 2 MB)");
    write(x, label);
  }
  Result r;
  r.ok = true;
  r.data = Json::makeObject();
  r.data.object["notes"] = notesJson(x, ana.get());
  engineJson(r.data, x);
  r.data.object["changed"] = Json::makeNumber(changed);
  r.data.object["key"] = Json::makeNumber(x.g.key);
  const int si = ed::scaleIndex(x.g.mask);
  r.data.object["scale"] = Json::makeString(si >= 0 ? ed::scales()[static_cast<size_t>(si)].name : "custom");
  char b[160];
  std::snprintf(b, sizeof b, "%s: %d note%s changed, %d notes", op.c_str(), changed, changed == 1 ? "" : "s", static_cast<int>(x.notes.size()));
  r.summary = b;
  return r;
}

}  // namespace gl::pitch::scribe::cmd
