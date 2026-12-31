// Gridline: K-472 V1, the versions worker (see VersionKeeper.h).
#include "VersionKeeper.h"
#include <cerrno>
#include <filesystem>
#include <utility>
#include "Log.h"
#include "Project.h"
#include "ProjectInterop.h"
#include "ThreadName.h"

namespace gl::versions {

namespace fs = std::filesystem;

namespace {
constexpr int64_t kThinAllEvery = 600;  // the global budget is checked at most every 10 minutes (and when the disk is low)
}

Keeper::Keeper(std::string root, Limits limits) : root_(std::move(root)), s_(std::make_shared<Shared>()) {
  s_->root = root_;
  s_->limits = limits;
  worker_.post([] { gl::threads::setName("gl-versions"); });
}

Keeper::~Keeper() { worker_.drain(5000); }

void Keeper::setLimits(const Limits& l) {
  std::lock_guard<std::mutex> lk(s_->mu);
  s_->limits = l;
}

Limits Keeper::limits() const {
  std::lock_guard<std::mutex> lk(s_->mu);
  return s_->limits;
}

uint64_t Keeper::setProject(const std::string& storeDir, const Manifest& mIn, const std::string& claimPath, const std::string& indexPath) {
  uint64_t serial = 0;
  {
    std::lock_guard<std::mutex> lk(s_->mu);
    serial = ++s_->st.project;
    s_->st.storeDir = storeDir;
    s_->st.uid = mIn.uid;
    s_->st.parent.clear();
    s_->man = mIn;
    s_->list.clear();
    s_->st.storeBytes = -1;
    ++s_->st.serial;
  }
  std::shared_ptr<Shared> s = s_;
  worker_.post([s, serial, storeDir, mIn, claimPath, indexPath] {
    Manifest m = mIn;
    std::string dir = storeDir;
    const bool rooted = !s->root.empty() && dir == storeDirFor(s->root, m.uid);
    // An older project (no id in its file): the id it was given before, by its path.
    if (rooted && !indexPath.empty()) {
      const std::string known = uidForPath(s->root, indexPath, true, m.uid);
      if (validUid(known) && known != m.uid) {
        m.uid = known;
        dir = storeDirFor(s->root, known);
      }
    }
    // A copy of another project (same id, the original still where the store last saw it): its own
    // id and store from now on, linked back to the original's.
    if (rooted && !claimPath.empty()) {
      const Claim c = claim(s->root, m.uid, claimPath);
      if (c.forked) {
        m.parent = c.parent;
        m.uid = c.uid;
        dir = storeDirFor(s->root, c.uid);
        logging::info("versions", "a copy of another project: its versions start fresh (" + c.uid + ", from " + c.parent + ")");
      }
    }
    Store st(dir);
    const Manifest old = st.manifest();
    if (m.parent.empty()) m.parent = old.parent;
    if (m.title.empty()) m.title = old.title;
    std::error_code ec;
    if (fs::exists(fs::u8path(dir), ec)) {  // a store is made with its first version; until then only remembered
      st.quarantine();
      st.sweepTemps();
      st.saveManifest(m);
    }
    {
      std::lock_guard<std::mutex> lk(s->mu);
      if (s->st.project != serial) return;  // another project took over meanwhile
      if (!m.parent.empty() && m.parent != old.parent) ++s->st.forks;
      s->st.parent = m.parent;
      s->st.storeDir = dir;
      s->st.uid = m.uid;
      s->man = m;
      ++s->st.serial;
    }
    relist(*s, 0, true);
  });
  return serial;
}

void Keeper::write(Shared& s, WriteRequest r, int64_t now) {
  std::string dir, uid;
  Limits limits;
  Manifest man;
  {
    std::lock_guard<std::mutex> lk(s.mu);
    dir = s.st.storeDir;
    uid = s.st.uid;
    limits = s.limits;
    man = s.man;
  }
  if (dir.empty()) return;
  Store st(dir);
  std::error_code ec;
  const bool fresh = !fs::exists(fs::u8path(dir), ec);
  const WriteResult res = st.write(r, now, limits);
  if (res.ok && fresh) {  // the store's first version: what the store is
    Manifest m = man;
    if (m.uid.empty()) m.uid = uid;
    m.title = r.title;
    st.saveManifest(m);
  }
  {
    std::lock_guard<std::mutex> lk(s.mu);
    if (s.st.storeDir == dir) {
      if (res.ok) {
        s.st.failures = 0;
        s.st.error.clear();
        s.st.lowDisk = false;
        s.st.lastVersionTime = now;
        s.st.lastVersionId = res.id;
        s.st.lastVersionRevision = r.revision;
      } else {
        ++s.st.failures;
        s.st.lastFailure = now;
        s.st.error = res.error;
        s.st.lowDisk = res.lowDisk;
      }
      ++s.st.serial;
    }
  }
  if (!res.ok) logging::warning("versions", "no version written: " + res.error);
  bool all = false;
  {
    std::lock_guard<std::mutex> lk(s.mu);
    all = res.lowDisk || res.errnum == ENOSPC || now - s.lastThinAll >= kThinAllEvery;
    if (all) s.lastThinAll = now;
  }
  if (all && !s.root.empty()) thinAll(s.root, now, limits);
  relist(s, now, all);
}

void Keeper::relist(Shared& s, int64_t /*now*/, bool measureRoot) {
  std::string dir;
  {
    std::lock_guard<std::mutex> lk(s.mu);
    dir = s.st.storeDir;
  }
  if (dir.empty()) return;
  Store st(dir);
  std::vector<Version> v = st.list();
  const int64_t bytes = st.bytes();
  const int64_t rb = measureRoot && !s.root.empty() ? rootBytes(s.root) : -1;
  std::lock_guard<std::mutex> lk(s.mu);
  if (s.st.storeDir != dir) return;
  s.list = std::move(v);
  s.st.storeBytes = bytes;
  if (rb >= 0) s.st.rootBytes = rb;
  ++s.st.serial;
}

void Keeper::post(Song song, WriteRequest r, int64_t now) {
  std::shared_ptr<Shared> s = s_;
  worker_.post([s, song = std::move(song), r = std::move(r), now]() mutable {
    {
      std::lock_guard<std::mutex> lk(s->mu);
      if (!s->st.uid.empty()) song.info.uid = s->st.uid;  // the version names its own store
    }
    r.text = projectToText(song);
    r.files = stampFiles(referencedFiles(song));  // K-472 V6: what the version refers to, as it is now (here, off the interface)
    r.listFiles = true;
    write(*s, std::move(r), now);
  });
}

void Keeper::postText(WriteRequest r, int64_t now) {
  std::shared_ptr<Shared> s = s_;
  worker_.post([s, r = std::move(r), now]() mutable { write(*s, std::move(r), now); });
}

bool Keeper::postLive(Song song, std::string path, uint64_t revision, int64_t now, std::function<void(bool ok)> done) {
  if (s_->liveBusy.exchange(true)) return false;
  std::shared_ptr<Shared> s = s_;
  worker_.post([s, song = std::move(song), path = std::move(path), revision, now, done = std::move(done)]() mutable {
    {
      std::lock_guard<std::mutex> lk(s->mu);
      if (!s->st.uid.empty()) song.info.uid = s->st.uid;
    }
    std::string err;
    const bool ok = writeLiveCopy(path, projectToText(song), &err);
    {
      std::lock_guard<std::mutex> lk(s->mu);
      if (ok) {
        s->st.lastLivePath = path;
        s->st.lastLiveTime = now;
        s->st.lastLiveRevision = revision;
        s->st.liveError.clear();
      } else {
        s->st.liveError = err;
      }
      ++s->st.serial;
    }
    if (!ok) logging::warning("versions", "the recovery copy was not written: " + err);
    if (done) done(ok);
    s->liveBusy.store(false);
  });
  return true;
}

void Keeper::pin(const std::string& id, bool on, int64_t until) {
  std::shared_ptr<Shared> s = s_;
  worker_.post([s, id, on, until] {
    std::string dir;
    {
      std::lock_guard<std::mutex> lk(s->mu);
      dir = s->st.storeDir;
    }
    Store(dir).setPinned(id, on, until);
    relist(*s, 0, false);
  });
}

void Keeper::remove(const std::string& id) {
  std::shared_ptr<Shared> s = s_;
  worker_.post([s, id] {
    std::string dir;
    {
      std::lock_guard<std::mutex> lk(s->mu);
      dir = s->st.storeDir;
    }
    Store(dir).remove(id);
    relist(*s, 0, false);
  });
}

void Keeper::markDamaged(const std::string& sha) {
  std::shared_ptr<Shared> s = s_;
  worker_.post([s, sha] {
    std::string dir;
    {
      std::lock_guard<std::mutex> lk(s->mu);
      dir = s->st.storeDir;
    }
    if (!dir.empty()) Store(dir).markBlobDamaged(sha);
    relist(*s, 0, false);
  });
}

void Keeper::removeStore() {
  std::shared_ptr<Shared> s = s_;
  worker_.post([s] {
    std::string dir;
    {
      std::lock_guard<std::mutex> lk(s->mu);
      dir = s->st.storeDir;
    }
    if (!dir.empty()) Store(dir).removeAll();
    {
      std::lock_guard<std::mutex> lk(s->mu);
      s->list.clear();
      s->st.storeBytes = 0;
      s->st.lastVersionId.clear();
      s->st.lastVersionTime = 0;
      ++s->st.serial;
    }
    if (!s->root.empty()) {
      const int64_t rb = rootBytes(s->root);
      std::lock_guard<std::mutex> lk(s->mu);
      s->st.rootBytes = rb;
    }
  });
}

void Keeper::refresh() {
  std::shared_ptr<Shared> s = s_;
  worker_.post([s] { relist(*s, 0, true); });
}

Keeper::Status Keeper::status() const {
  std::lock_guard<std::mutex> lk(s_->mu);
  return s_->st;
}

std::vector<Version> Keeper::versions() const {
  std::lock_guard<std::mutex> lk(s_->mu);
  return s_->list;
}

bool Keeper::mayTry(int64_t now) const {
  std::lock_guard<std::mutex> lk(s_->mu);
  return s_->st.failures == 0 || now - s_->st.lastFailure >= retryDelaySeconds(s_->st.failures);
}

}  // namespace gl::versions
