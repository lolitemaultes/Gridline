// Gridline — K-91: the project's ARA 2 documents (one per ARA plug-in the song uses; Song::ara).
//
// Song::ara says which playlist audio clips are edited in which ARA plug-in and holds that plug-in's
// archive. The Session keeps a live ARA document (host/ara/AraHost.h) for each of them, in step with the
// song: the song's tempo map, meters and keys become the musical context, playlist tracks the region
// sequences, the clips' sample data the audio sources (read by the plug-in through Gridline's audio
// readers), each edited clip an audio modification of its own and a playback region (one per loop pass).
//
// Playback: every edited clip gets a plug-in instance bound as its playback renderer. The engine leaves
// these clips out (engine/ExternalClips.h) and adds what the plug-in renders, with the clip's gain, pan
// and fades applied by Gridline (ARA has no region gain), so the clip sounds as an unedited one would,
// plus the plug-in's edits. Offline renders (export, freeze, Print to audio) get instances of their own.
//
// Honest status: a clip plays the plug-in's edits only while that plug-in really hosts it here
// (DocState::Ready). Missing plug-in, a sandboxed class (ARA cannot cross the sandbox's process
// boundary), an ARA API the plug-in refuses, a collaborator's archive still arriving: the clip plays
// unedited from its source, the song keeps the archive untouched, and info() says why.
//
// Threads: the UI thread (update, the song edits, the editor). Builds on a render worker reach it through
// host::callOnUiThreadForRender. Rendering happens on the audio thread / the render's worker.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include "../../core/Song.h"
#include "../../engine/ExternalClips.h"
#include "AraHost.h"

namespace gl::host {
struct HostedClass;
}

namespace gl::host::ara {

enum class DocState {
  Off,        // not started yet
  Ready,      // the plug-in hosts the document: its clips play its edits
  Missing,    // the plug-in is not installed here
  Sandboxed,  // the class runs in the sandbox (ARA needs the plug-in inside Gridline)
  NotAra,     // installed, but this build of it offers no ARA 2
  Failed,     // the plug-in refused the document or its archive (message)
  Waiting,    // a collaborator's archive is still arriving
};
const char* docStateName(DocState s);

struct DocInfo {
  std::string type, name;
  DocState state = DocState::Off;
  std::string message;  // why it is not Ready (English; i18n by the caller)
  int clips = 0;        // linked clips in the arrangement
  bool analysing = false;
  float progress = 0;   // analysis progress 0..1 (any source)
};

// ARA-capable classes registered (installed) here, by name.
std::vector<std::shared_ptr<const HostedClass>> araClasses();
// Empty when class `type` can host ARA documents here; else the reason (not installed, sandbox, ...).
std::string classBlocker(const std::string& type);
// Empty when audio clip `clip` can be edited in an ARA plug-in; else the reason (reversed, warped, ...).
std::string clipBlocker(const Song& song, ObjectId clip);

// Song edits (the caller makes them undoable). link: the clip is edited in class `type` from now on
// (a new audio modification of its own; `cloneOf` another linked clip: a copy of its edits). unlink: the
// clip plays its source again (the plug-in's edits of it are dropped with the next archive).
bool linkClip(Song& song, ObjectId clip, const HostedClass& cls, ObjectId cloneOf = kNoId);
bool unlinkClip(Song& song, ObjectId clip);
// Links whose clip no longer exists anywhere (playlist, other arrangements) are dropped; documents with
// no links left go. True when something changed.
bool pruneLinks(Song& song);

// Song -> ARA model (also used by the tests): the musical context, sequences, sources, modifications and
// regions of the clips linked to document `doc` (regions only for clips that can play through ARA).
// `blocked` receives the linked clips left out and why. `waitForAudio`: decode samples not decoded yet
// (renders); else such clips wait (the next build, once decoded, adds them).
Model makeModel(const Song& song, const AraDoc& doc, bool timestretch, std::map<ObjectId, std::string>* blocked = nullptr,
                bool waitForAudio = false);
// K-102: the song's chord track (Song::harmony) as ARA sheet chords, in time order: each chord from its
// start (quarter notes), an "undefined chord" (no intervals) where a gap follows, names with the flat
// and sharp signs ARA asks for. Empty when the song has no chord (the content is then not available).
// The session uses it as its chord source unless another one is set.
std::vector<ChordEvent> songChords(const Song& song);
// The persistent id of a sample's audio source (from its content: the same audio has the same id on
// every computer).
std::string sourceIdOf(const SamplePtr& s);
// The region id of a clip's loop pass.
std::string regionIdOf(ObjectId clip, int pass);

// Encoded archives as Song::AraDoc::archive keeps them ("ara1:<base64>").
std::string encodeArchive(const std::string& bytes);
bool decodeArchive(const std::string& text, std::string& bytes);

class Session : public ExternalClipProvider {
 public:
  static Session& instance();
  // Makes builds ask this session about edited clips (engine/ExternalClips.h); uninstall: they stop.
  void install();
  void uninstall();
  // Chords for the musical context (the song's harmony, when Gridline has one): unset = not available.
  void setChordSource(std::function<std::vector<ChordEvent>(const Song&)> fn);
  // Called (UI thread) just before a document's editor instance goes (undo rebuilt the document, its last
  // clip left, another project): the window showing that editor closes first.
  void setEditorCloseHook(std::function<void(const std::string& type)> fn);

  // Once per UI frame with the current song (and after loading one): starts, syncs, restores and
  // stops documents, lets plug-ins send their notifications, captures changed archives. The returned
  // archives (by type) belong in the song (the caller writes them as an edit).
  struct ArchiveUpdate {
    std::string type, archive;
    // K-465: the first archive since the document was made (or rebuilt): the plug-in's own analysis of
    // what it was given, not an edit of the person's. The caller folds it into the newest undo step, or
    // leaves the song as it is (a step of its own would rebuild the document when undone, analyse again,
    // come back and cut off the redo).
    bool settling = false;
  };
  std::vector<ArchiveUpdate> update(const Song& song, double now);
  // Every document's archive now, where the plug-in changed it since the last capture (before a save).
  std::vector<ArchiveUpdate> flush();
  // Drops every document and instance (closing the project, leaving the app). Programs that still
  // hold renderers keep them silent until they are released.
  void reset();

  std::vector<DocInfo> infos() const;
  DocInfo info(const std::string& type) const;
  // The state of an edited clip (its document's, or a clip-specific reason such as "reversed").
  DocInfo clipInfo(const Song& song, ObjectId clip) const;
  // Changes whenever what plays through ARA changes (a document became ready, was rebuilt): rebuild.
  uint64_t generation() const;

  // The plug-in's editor for document `type` (an instance bound with the editor roles); nullptr + err when
  // it cannot be shown. The clips in `select` are shown as selected there.
  Backend* editorFor(const std::string& type, const std::vector<ObjectId>& select, std::string* err);
  // The live document of `type` (tests; nullptr when not Ready).
  Document* document(const std::string& type);
  // Instances made so far (tests): playback renderers, of them offline.
  int instancesMade() const { return made_; }
  int offlineInstancesMade() const { return madeOffline_; }
  int liveInstances() const;

  // ExternalClipProvider
  void beginBuild(const Song& song, bool offline) override;
  bool rendersClip(const Song& song, ObjectId clip) override;
  std::shared_ptr<ExternalClipRenderer> rendererFor(const Song& song, ObjectId channel, const std::vector<ObjectId>& clips, double sampleRate,
                                                    int maxBlock, bool offline) override;

  struct Entry;
  struct Box;

 private:
  Session() = default;
  void updateOne(const Song& song, const AraDoc& d, double now, std::vector<ArchiveUpdate>& out);
  void startEntry(const Song& song, const AraDoc& d, Entry& e, bool waitForAudio);
  void syncEntry(const Song& song, const AraDoc& d, Entry& e, bool merge);
  std::shared_ptr<Box> playbackBox(Entry& e, const std::shared_ptr<Entry>& keep, ObjectId clip, const std::vector<std::string>& regions,
                                   double sr, int maxBlock, bool offline);
  void collect();

  mutable std::recursive_mutex mu_;  // the maps below (builds on a worker read them; never the audio thread)
  std::map<std::string, std::shared_ptr<Entry>> entries_;
  std::function<std::vector<ChordEvent>(const Song&)> chords_;
  uint64_t gen_ = 1;
  int made_ = 0, madeOffline_ = 0;
  bool installed_ = false;
};

}  // namespace gl::host::ara
