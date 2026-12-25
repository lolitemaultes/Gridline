// Gridline - K-559: audio clips moved out of the playlist into another window (DragOut.h). No window system here.
//
// A move of clips offers them each frame. Let go over a window that takes files, their sound is written off the
// interface thread, where the project keeps its rendered audio (a project not saved yet: Gridline's own Rendered folder); a plugin
// may keep the path, so the file stays there for good; a file already there is used as it is.
#include <algorithm>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <thread>
#include <utility>
#include "../../third_party/imgui/imgui_internal.h"
#include "../core/ThreadName.h"
#include "../core/TrackReceipt.h"
#include "../engine/ClipTools.h"
#include "../core/I18n.h"
#include "App.h"
#include "AudioRecordUi.h"
#include "DragOut.h"

namespace gl::dragout {
namespace {

struct Job {
  std::vector<std::pair<cliptools::Target, std::string>> work;  // each clip and its file
  Ready ready = std::make_shared<std::atomic<int>>(0);
  std::atomic<bool> stop{false}, over{false};
  std::mutex m;
  std::vector<std::string> made;
  bool unwanted = false;
  std::string error;
  std::thread thread;

  void removeMade() {  // (m held)
    std::error_code ec;
    for (const std::string& f : made)
      for (const std::string& p : {receipt::originPath(f), f}) std::filesystem::remove(std::filesystem::u8path(p), ec);
    made.clear();
  }
  void run() {
    threads::setName("gl-drag-clip");
    bool ok = true;
    for (const auto& [t, path] : work) {
      if (stop || !ok) break;
      bool isNew = false;
      std::string why;
      ok = cliptools::writeClipFile(t, path, &isNew, &why);
      std::lock_guard<std::mutex> lock(m);
      if (isNew) made.push_back(path);
      if (!ok) error = why;
    }
    std::lock_guard<std::mutex> lock(m);
    if (unwanted || !ok) removeMade();
    *ready = ok && !stop ? 1 : -1;
    over = true;
  }
  ~Job() {
    stop = true;
    if (thread.joinable()) thread.join();
  }
};

struct State {
  std::vector<ObjectId> ids;  // as offered
  int frame = -10;            // ... in this frame
  std::vector<std::string> files;
  std::unique_ptr<Job> job;                // this move's
  std::vector<std::unique_ptr<Job>> past;  // earlier ones still at work, or not told of yet
  int letGo = -10;  // ... in this frame
  int looked = -10;  // the last frame in which pump() asked (never, where Gridline runs as a plugin)
} g;

bool gOutside = false;

}  // namespace

bool outside() { return gOutside; }
void setOutside(bool on) { gOutside = on; }

void offerClips(App& a, const std::vector<ObjectId>& clips) {
  if (g.looked < ImGui::GetFrameCount() - 1) return;  // nobody would ever take or clear them
  g.frame = ImGui::GetFrameCount();
  if (clips == g.ids && g.job) return;
  dropClips(false);
  g.frame = ImGui::GetFrameCount();
  g.ids = clips;
  g.job = std::make_unique<Job>();
  const Song& s = a.doc.song();
  const std::string dir = renderedDir(a);
  for (const ObjectId id : clips) {
    const Clip* c = s.clip(id);
    cliptools::Target t;
    if (!c || c->kind != ClipKind::Audio || !cliptools::target(s, id, t)) continue;
    std::string path = cliptools::clipFilePath(t, dir);
    if (std::find(g.files.begin(), g.files.end(), path) != g.files.end()) continue;  // (two clips that sound the same)
    g.files.push_back(path);
    g.job->work.emplace_back(std::move(t), std::move(path));
  }
}

size_t clipsOffered() { return g.ids.size(); }

const std::vector<std::string>& clipFiles() {
  static const std::vector<std::string> none;
  return g.frame >= ImGui::GetFrameCount() - 1 && g.frame >= 0 ? g.files : none;
}

Ready writeClips() {
  if (!g.job) return nullptr;
  if (!g.job->thread.joinable()) g.job->thread = std::thread([j = g.job.get()] { j->run(); });
  return g.job->ready;
}

void dropClips(bool taken, bool letGo) {
  if (g.job) {
    if (!taken) {
      g.job->stop = true;
      std::lock_guard<std::mutex> lock(g.job->m);
      g.job->unwanted = true;
      if (g.job->over) g.job->removeMade();
    }
    if (g.job->thread.joinable()) g.past.push_back(std::move(g.job));
    g.job.reset();
  }
  g.ids.clear(), g.files.clear();
  g.frame = -10;
  g.letGo = letGo ? ImGui::GetFrameCount() : -10;
}

bool clipsLetGo() { return std::exchange(g.letGo, -10) >= ImGui::GetFrameCount() - 1; }

void clipsFrame(App& a) {
  g.looked = ImGui::GetFrameCount();
  if (g.job && g.frame < ImGui::GetFrameCount() - 1) dropClips(false);  // the move is over, in Gridline
  for (auto it = g.past.begin(); it != g.past.end();) {
    Job& j = **it;
    if (!j.over) {
      ++it;
      continue;
    }
    j.thread.join();
    if (!j.unwanted && !j.error.empty()) a.setHint(std::string(i18n::tr("The clip could not be written to a file")) + ": " + j.error);
    it = g.past.erase(it);
  }
}

void clipsShutdown() { dropClips(false), g.past.clear(); }

}  // namespace gl::dragout
