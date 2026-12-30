#include "WebBrowserHost.h"

#include "common/BrowserDefaults.h"
#include "core/Platform.h"
#include "core/ThreadJoin.h"
#include "core/ThreadName.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>
#include <thread>

#include <signal.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace gl::web {
namespace {

constexpr int kMaxViewWidth = static_cast<int>(kMaxVideoWidth);
constexpr int kMaxViewHeight = static_cast<int>(kMaxVideoHeight);

std::string makeSessionToken() {
  static const std::uint32_t token = [] {
    std::random_device rd;
    return static_cast<std::uint32_t>(rd() & 0xffffffu);
  }();
  char buffer[16];
  std::snprintf(buffer, sizeof(buffer), "%06x", token);
  return buffer;
}

// The helper .app: beside the program in the build tree, or inside the app
// bundle (Contents/Frameworks) in a packaged Gridline.
fs::path findHelperApp() {
  const fs::path exe = fs::u8path(platform::executablePath());
  if (exe.empty()) return {};
  const fs::path dir = exe.parent_path();

  const fs::path candidates[] = {
      dir / "GridlineWebHelper.app",
      dir / ".." / "Frameworks" / "GridlineWebHelper.app",
      dir / ".." / "Resources" / "GridlineWebHelper.app",
  };
  for (const fs::path& candidate : candidates) {
    std::error_code ec;
    if (fs::is_regular_file(candidate / "Contents" / "MacOS" / "GridlineWebHelper", ec)) return fs::weakly_canonical(candidate, ec);
  }
  return {};
}

bool copyTree(const fs::path& from, const fs::path& to) {
  std::error_code ec;
  fs::remove_all(to, ec);
  fs::create_directories(to.parent_path(), ec);

  // APFS clone (cheap: the CEF framework is shared on disk), then a plain
  // copy, then the standard library.
  for (const std::vector<std::string>& args : {std::vector<std::string>{"/bin/cp", "-cR"}, std::vector<std::string>{"/bin/cp", "-R"}}) {
    std::vector<std::string> argv = args;
    argv.push_back(from.string());
    argv.push_back(to.string());
    platform::Process p;
    if (p.start(argv[0], argv, platform::Process::kQuiet) && p.wait(120) && p.status().exited && p.status().code == 0) return true;
  }

  fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing | fs::copy_options::copy_symlinks, ec);
  return !ec;
}

// CEF refuses to run its browser process from an app nested inside another
// app bundle (it resolves resources against the outermost bundle). The helper
// is therefore cloned into a top-level cache location before launch; the
// cache is keyed by the helper binary so an update makes a fresh clone.
fs::path prepareRuntimeHelper(const fs::path& bundledApp) {
  const fs::path bundledExe = bundledApp / "Contents" / "MacOS" / "GridlineWebHelper";
  std::error_code ec;
  if (!fs::is_regular_file(bundledExe, ec)) return {};

  const fs::path cacheRoot = fs::u8path(platform::cacheRoot()) / "gridline" / "WebHelper";
  fs::create_directories(cacheRoot, ec);

  const auto size = static_cast<long long>(fs::file_size(bundledExe, ec));
  const auto stamp = static_cast<long long>(fs::last_write_time(bundledExe, ec).time_since_epoch().count());
  const auto adblock = static_cast<long long>(fs::file_size(bundledApp / "Contents" / "Resources" / "adblock_hosts.txt", ec));
  char key[64];
  std::snprintf(key, sizeof(key), "Helper-%llx-%llx-%llx", size, stamp, adblock);

  const fs::path versionDir = cacheRoot / key;
  const fs::path runtimeApp = versionDir / "GridlineWebHelper.app";
  const fs::path runtimeExe = runtimeApp / "Contents" / "MacOS" / "GridlineWebHelper";

  // One process clones at a time (two Gridline instances may open the panel at once).
  platform::FileLock lock;
  const fs::path lockPath = cacheRoot / "runtime.lock";
  for (int i = 0; i < 600 && !lock.held(); ++i) {
    if (!lock.tryLock(lockPath.string(), platform::FileLock::Mode::Exclusive))
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  if (!lock.held()) return {};  // another instance is taking too long: try again next time

  if (fs::is_regular_file(runtimeExe, ec)) return runtimeApp;

  // Old helper versions go after a week (one still in use by another running
  // instance keeps playing: its files are open and its clone is untouched).
  const auto now = fs::file_time_type::clock::now();
  for (fs::directory_iterator it(cacheRoot, ec), end; !ec && it != end; it.increment(ec)) {
    if (!it->is_directory(ec) || it->path() == versionDir) continue;
    const auto name = it->path().filename().string();
    if (name.rfind("Helper-", 0) != 0) continue;
    if (now - fs::last_write_time(it->path(), ec) > std::chrono::hours(24 * 7)) fs::remove_all(it->path(), ec);
  }

  fs::remove_all(versionDir, ec);
  fs::create_directories(versionDir.parent_path(), ec);

  if (!copyTree(bundledApp, runtimeApp)) {
    fs::remove_all(versionDir, ec);
    return {};
  }

  fs::permissions(runtimeExe, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                  fs::perm_options::add, ec);

  if (!fs::is_regular_file(runtimeExe, ec)) {
    fs::remove_all(versionDir, ec);
    return {};
  }
  return runtimeApp;
}

std::string fromBuffer(const char* text, std::size_t capacity) {
  return proto::readString(text, capacity);
}

}  // namespace

WebBrowserHost::WebBrowserHost(SharedAudioBuffer* audioBuffer) : audio_(audioBuffer) {}

WebBrowserHost::~WebBrowserHost() { stop(); }

void WebBrowserHost::start(int widthDip, int heightDip, double scale, const std::string& initialUrl) {
  if (audio_ == nullptr || audio_->get() == nullptr) {
    setStatus("Audio shared memory unavailable");
    return;
  }

  // A previous helper may have died without stop() being called.
  if (!running_.load(std::memory_order_acquire) && (ipcThread_.joinable() || childProcess_ != nullptr)) stop();

  {
    std::lock_guard<std::mutex> guard(viewMutex_);
    view_.width = std::clamp(widthDip, 1, kMaxViewWidth);
    view_.height = std::clamp(heightDip, 1, kMaxViewHeight);
    view_.scale = std::clamp(scale, 1.0, 2.0);

    if (running_.load(std::memory_order_acquire)) {
      proto::SetViewSizeMsg message{view_.width, view_.height, static_cast<float>(view_.scale)};
      if (connected_.load(std::memory_order_acquire)) send(proto::Type::SetViewSize, &message, sizeof(message));
      return;
    }
  }

  const fs::path bundledHelper = findHelperApp();
  if (bundledHelper.empty()) {
    setStatus("Browser helper not found");
    return;
  }

  const fs::path runtimeHelper = prepareRuntimeHelper(bundledHelper);
  if (runtimeHelper.empty()) {
    setStatus("Could not prepare browser helper");
    return;
  }

  const fs::path helper = runtimeHelper / "Contents" / "MacOS" / "GridlineWebHelper";

  stopRequested_.store(false, std::memory_order_release);
  lastFrameSequence_ = 0;
  zoomLevel_ = 0.0;
  wheelRemainderX_ = 0.0f;
  wheelRemainderY_ = 0.0f;

  {
    std::lock_guard<std::mutex> guard(stateMutex_);
    url_ = initialUrl.empty() ? std::string(kHomeUrl) : initialUrl;
    mediaUrl_.clear();
    mediaUrlAuthoritative_ = false;
    title_.clear();
    tabs_.clear();
    activeTabId_ = 0;
  }
  tabGeneration_.fetch_add(1, std::memory_order_release);

  video_ = std::make_unique<SharedVideoBuffer>();
  if (!video_->create()) {
    video_.reset();
    setStatus("Could not create video shared memory");
    return;
  }
  frameReader_ = std::make_unique<VideoFrameReader>(*video_->get());

  const std::string token = makeSessionToken();
  std::error_code ec;
  const fs::path temp = fs::temp_directory_path(ec);

  fs::path socketFile = temp / ("glwb-" + std::to_string(platform::processId()) + "-" + token + ".sock");
  if (socketFile.string().size() > 90) socketFile = fs::path("/tmp") / socketFile.filename();
  socketPath_ = socketFile.string();

  // Sockets left behind by crashed instances.
  for (fs::directory_iterator it(socketFile.parent_path(), ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();
    if (name.rfind("glwb-", 0) != 0 || it->path().extension() != ".sock") continue;
    const std::string rest = name.substr(5);
    const auto dash = rest.find('-');
    if (dash == std::string::npos) continue;
    const auto pid = std::strtoll(rest.substr(0, dash).c_str(), nullptr, 10);
    if (pid > 0 && !platform::processRunning(pid)) fs::remove(it->path(), ec);
  }

  if (!ipc_.listen(socketPath_)) {
    frameReader_.reset();
    video_.reset();
    setStatus("Could not create browser IPC socket");
    return;
  }

  // Persistent browser profile (cookies, local storage, cache) so logins survive restarts.
  const fs::path cacheBase = fs::path(platform::homeDir()) / "Library" / "Caches" / "Gridline" / "WebBrowser";
  fs::create_directories(cacheBase, ec);
  cachePath_ = cacheBase.string();

  ViewState view;
  {
    std::lock_guard<std::mutex> guard(viewMutex_);
    view = view_;
  }

  const std::string url = initialUrl.empty() ? std::string(kHomeUrl) : initialUrl;
  std::vector<std::string> argv{helper.string(),
                               "--socket=" + socketPath_,
                               "--audio-shm=" + audio_->name(),
                               "--video-shm=" + video_->name(),
                               "--cache=" + cachePath_,
                               "--width=" + std::to_string(view.width),
                               "--height=" + std::to_string(view.height),
                               "--scale=" + platform::formatDouble("%.3f", view.scale),
                               "--url=" + url};

  childProcess_ = std::make_unique<platform::Process>();
  if (!childProcess_->start(argv[0], argv, platform::Process::kQuiet)) {
    childProcess_.reset();
    ipc_.close();
    frameReader_.reset();
    video_.reset();
    setStatus("Could not launch browser helper");
    return;
  }

  running_.store(true, std::memory_order_release);
  setStatus("Starting browser...");
  ipcThread_ = std::thread([this] {
    threads::setName("gl-web-ipc");
    run();
  });
}

void WebBrowserHost::stop() {
  stopRequested_.store(true, std::memory_order_release);

  if (ipcThread_.joinable()) {
    if (connected_.load(std::memory_order_acquire)) send(proto::Type::Shutdown, nullptr, 0);

    // Give CEF a moment to close cleanly, then force the socket closed.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    while (std::chrono::steady_clock::now() < deadline && childProcess_ && childProcess_->running())
      std::this_thread::sleep_for(std::chrono::milliseconds(10));

    ipc_.shutdown();
    threads::safeJoin(ipcThread_);
  }

  if (childProcess_) {
    if (childProcess_->running() && !childProcess_->wait(1.0)) childProcess_->kill();
    childProcess_.reset();
  }

  ipc_.close();
  connected_.store(false, std::memory_order_release);
  running_.store(false, std::memory_order_release);

  frameReader_.reset();
  video_.reset();

  // Keep cachePath_ (persistent profile) so cookies/logins survive restarts.
  cachePath_.clear();

  socketPath_.clear();
  setStatus("Browser stopped");
}

void WebBrowserHost::run() {
  if (!ipc_.accept(10000)) {
    setStatus("Browser helper did not connect");
    running_.store(false, std::memory_order_release);
    return;
  }

  {
    std::lock_guard<std::mutex> guard(viewMutex_);
    proto::HelloMsg hello{proto::kVersion, 0};
    send(proto::Type::Hello, &hello, sizeof(hello));

    proto::SetViewSizeMsg size{view_.width, view_.height, static_cast<float>(view_.scale)};
    send(proto::Type::SetViewSize, &size, sizeof(size));

    proto::SetZoomMsg zoom{zoomLevel_};
    send(proto::Type::SetZoom, &zoom, sizeof(zoom));
    connected_.store(true, std::memory_order_release);
  }

  while (!stopRequested_.load(std::memory_order_acquire)) {
    std::uint16_t type = 0;
    std::vector<std::uint8_t> payload;
    if (!ipc_.receive(type, payload)) break;
    handleMessage(type, payload);
  }

  connected_.store(false, std::memory_order_release);
  running_.store(false, std::memory_order_release);
}

void WebBrowserHost::handleMessage(std::uint16_t rawType, const std::vector<std::uint8_t>& payload) {
  switch (static_cast<proto::Type>(rawType)) {
    case proto::Type::Ready:
      setStatus("Browser ready");
      break;

    case proto::Type::Error: {
      if (payload.size() >= sizeof(proto::ErrorMsg)) {
        proto::ErrorMsg message{};
        std::memcpy(&message, payload.data(), sizeof(message));
        setStatus(fromBuffer(message.message, sizeof(message.message)));
      }
      break;
    }

    case proto::Type::UrlChanged: {
      if (payload.size() < sizeof(proto::UrlChangedMsg)) break;
      proto::UrlChangedMsg message{};
      std::memcpy(&message, payload.data(), sizeof(message));
      std::lock_guard<std::mutex> guard(stateMutex_);
      url_ = fromBuffer(message.url, sizeof(message.url));
      break;
    }

    case proto::Type::TitleChanged: {
      if (payload.size() < sizeof(proto::TitleChangedMsg)) break;
      proto::TitleChangedMsg message{};
      std::memcpy(&message, payload.data(), sizeof(message));
      std::lock_guard<std::mutex> guard(stateMutex_);
      title_ = fromBuffer(message.title, sizeof(message.title));
      break;
    }

    case proto::Type::MediaUrlChanged: {
      if (payload.size() < sizeof(proto::MediaUrlChangedMsg)) break;
      proto::MediaUrlChangedMsg message{};
      std::memcpy(&message, payload.data(), sizeof(message));
      std::lock_guard<std::mutex> guard(stateMutex_);
      mediaUrl_ = fromBuffer(message.url, sizeof(message.url));
      mediaUrlAuthoritative_ = message.authoritative != 0;
      break;
    }

    case proto::Type::LoadingState: {
      if (payload.size() < sizeof(proto::LoadingStateMsg)) break;
      proto::LoadingStateMsg message{};
      std::memcpy(&message, payload.data(), sizeof(message));
      isLoading_.store(message.isLoading != 0, std::memory_order_relaxed);
      canGoBack_.store(message.canGoBack != 0, std::memory_order_relaxed);
      canGoForward_.store(message.canGoForward != 0, std::memory_order_relaxed);
      break;
    }

    case proto::Type::CursorChanged: {
      if (payload.size() < sizeof(proto::CursorChangedMsg)) break;
      proto::CursorChangedMsg message{};
      std::memcpy(&message, payload.data(), sizeof(message));
      cursorType_.store(message.cursorType, std::memory_order_relaxed);
      break;
    }

    case proto::Type::TabList: {
      if (payload.size() < sizeof(proto::TabListMsg)) break;
      proto::TabListMsg message{};
      std::memcpy(&message, payload.data(), sizeof(message));

      std::lock_guard<std::mutex> guard(stateMutex_);
      std::vector<Tab> updated;
      const int count = std::clamp(static_cast<int>(message.count), 0, static_cast<int>(proto::kMaxTabs));
      for (int i = 0; i < count; ++i) {
        Tab tab;
        tab.id = message.ids[i];
        for (const auto& existing : tabs_)
          if (existing.id == tab.id) {
            tab = existing;
            break;
          }
        updated.push_back(std::move(tab));
      }

      tabs_ = std::move(updated);
      activeTabId_ = message.activeId;

      for (const auto& tab : tabs_) {
        if (tab.id != activeTabId_) continue;
        if (!tab.url.empty()) url_ = tab.url;
        isLoading_.store(tab.loading, std::memory_order_relaxed);
        canGoBack_.store(tab.canGoBack, std::memory_order_relaxed);
        canGoForward_.store(tab.canGoForward, std::memory_order_relaxed);
      }

      tabGeneration_.fetch_add(1, std::memory_order_release);
      break;
    }

    case proto::Type::TabState: {
      if (payload.size() < sizeof(proto::TabStateMsg)) break;
      proto::TabStateMsg message{};
      std::memcpy(&message, payload.data(), sizeof(message));

      std::lock_guard<std::mutex> guard(stateMutex_);
      Tab* tab = nullptr;
      for (auto& existing : tabs_)
        if (existing.id == message.tab.id) {
          tab = &existing;
          break;
        }

      if (tab == nullptr) {
        tabs_.push_back({});
        tab = &tabs_.back();
        tab->id = message.tab.id;
      }

      tab->loading = message.tab.loading != 0;
      tab->canGoBack = message.tab.canGoBack != 0;
      tab->canGoForward = message.tab.canGoForward != 0;
      tab->title = fromBuffer(message.tab.title, sizeof(message.tab.title));
      tab->url = fromBuffer(message.tab.url, sizeof(message.tab.url));

      if (tab->id == activeTabId_) {
        if (!tab->url.empty()) url_ = tab->url;
        isLoading_.store(tab->loading, std::memory_order_relaxed);
        canGoBack_.store(tab->canGoBack, std::memory_order_relaxed);
        canGoForward_.store(tab->canGoForward, std::memory_order_relaxed);
      }

      tabGeneration_.fetch_add(1, std::memory_order_release);
      break;
    }

    default:
      break;
  }
}

void WebBrowserHost::send(proto::Type type, const void* payload, std::size_t size) {
  ipc_.send(static_cast<std::uint16_t>(type), payload, static_cast<std::uint32_t>(size));
}

void WebBrowserHost::setStatus(const std::string& status) {
  std::lock_guard<std::mutex> guard(stateMutex_);
  statusMessage_ = status;
}

void WebBrowserHost::setViewSize(int widthDip, int heightDip, double scale) {
  std::lock_guard<std::mutex> guard(viewMutex_);
  view_.width = std::clamp(widthDip, 1, kMaxViewWidth);
  view_.height = std::clamp(heightDip, 1, kMaxViewHeight);
  view_.scale = std::clamp(scale, 1.0, 2.0);

  if (connected_.load(std::memory_order_acquire)) {
    proto::SetViewSizeMsg message{view_.width, view_.height, static_cast<float>(view_.scale)};
    send(proto::Type::SetViewSize, &message, sizeof(message));
  }
}

void WebBrowserHost::navigate(const std::string& url) {
  proto::NavigateMsg message{};
  proto::copyString(message.url, sizeof(message.url), url);
  send(proto::Type::Navigate, &message, sizeof(message));
}

void WebBrowserHost::goBack() { send(proto::Type::Back, nullptr, 0); }
void WebBrowserHost::goForward() { send(proto::Type::Forward, nullptr, 0); }
void WebBrowserHost::reload() { send(proto::Type::Reload, nullptr, 0); }

void WebBrowserHost::setFocus(bool focused) {
  proto::FocusMsg message{};
  message.focused = focused ? 1 : 0;
  send(proto::Type::Focus, &message, sizeof(message));
}

void WebBrowserHost::newTab() {
  proto::NewTabMsg message{};
  proto::copyString(message.url, sizeof(message.url), kHomeUrl);
  send(proto::Type::NewTab, &message, sizeof(message));
}

void WebBrowserHost::closeTab(int id) {
  proto::CloseTabMsg message{id};
  send(proto::Type::CloseTab, &message, sizeof(message));
}

void WebBrowserHost::selectTab(int id) {
  proto::SelectTabMsg message{id};
  send(proto::Type::SelectTab, &message, sizeof(message));
}

void WebBrowserHost::mouseMove(float x, float y, std::uint32_t modifiers) {
  proto::MouseMoveMsg message{x, y, modifiers};
  send(proto::Type::MouseMove, &message, sizeof(message));
}

void WebBrowserHost::mouseDown(float x, float y, std::uint32_t modifiers, int button, int clickCount) {
  proto::MouseButtonMsg message{};
  message.x = x;
  message.y = y;
  message.modifiers = modifiers;
  message.button = button;
  message.mouseUp = 0;
  message.clickCount = static_cast<std::uint8_t>(std::clamp(clickCount, 1, 3));
  send(proto::Type::MouseButton, &message, sizeof(message));
}

void WebBrowserHost::mouseUp(float x, float y, std::uint32_t modifiers, int button, int clickCount) {
  proto::MouseButtonMsg message{};
  message.x = x;
  message.y = y;
  message.modifiers = modifiers;
  message.button = button;
  message.mouseUp = 1;
  message.clickCount = static_cast<std::uint8_t>(std::clamp(clickCount, 1, 3));
  send(proto::Type::MouseButton, &message, sizeof(message));
}

void WebBrowserHost::mouseWheel(float x, float y, std::uint32_t modifiers, float deltaX, float deltaY, bool isSmooth) {
  // The UI reports positive deltas for scrolling up/left. CEF's legacy message
  // is in DOM (down/right positive) pixels. Precise trackpad deltas are
  // NSEvent pixels / 512; a classic wheel notch is 10/256 per tick.
  const float pixelsPerUnit = isSmooth ? 512.0f : 1024.0f;

  const float dx = -deltaX * pixelsPerUnit + wheelRemainderX_;
  const float dy = -deltaY * pixelsPerUnit + wheelRemainderY_;

  proto::MouseWheelMsg message{};
  message.x = x;
  message.y = y;
  message.modifiers = modifiers;
  message.deltaX = static_cast<int>(dx);
  message.deltaY = static_cast<int>(dy);

  wheelRemainderX_ = dx - static_cast<float>(message.deltaX);
  wheelRemainderY_ = dy - static_cast<float>(message.deltaY);

  send(proto::Type::MouseWheel, &message, sizeof(message));
}

void WebBrowserHost::mouseLeave() { send(proto::Type::MouseLeave, nullptr, 0); }

void WebBrowserHost::keyEvent(proto::KeyEventType type, int windowsKeyCode, int nativeKeyCode,
                              std::uint32_t modifiers, char16_t unmodifiedChar, char16_t character) {
  proto::KeyEventMsg message{};
  message.type = static_cast<std::int32_t>(type);
  message.windowsKeyCode = windowsKeyCode;
  message.nativeKeyCode = nativeKeyCode;
  message.modifiers = modifiers;
  message.unmodifiedChar = static_cast<std::uint16_t>(unmodifiedChar);
  message.character = static_cast<std::uint16_t>(character);
  message.focusOnEditableField = 0;
  send(proto::Type::KeyEvent, &message, sizeof(message));
}

void WebBrowserHost::editCommand(proto::EditCommand command) {
  proto::EditCommandMsg message{};
  message.command = static_cast<std::int32_t>(command);
  send(proto::Type::EditCommand, &message, sizeof(message));
}

void WebBrowserHost::zoomIn() {
  const double level = std::clamp(zoomLevel_ + 0.5, -3.0, 5.0);
  if (level != zoomLevel_) {
    zoomLevel_ = level;
    proto::SetZoomMsg message{zoomLevel_};
    send(proto::Type::SetZoom, &message, sizeof(message));
  }
}

void WebBrowserHost::zoomOut() {
  const double level = std::clamp(zoomLevel_ - 0.5, -3.0, 5.0);
  if (level != zoomLevel_) {
    zoomLevel_ = level;
    proto::SetZoomMsg message{zoomLevel_};
    send(proto::Type::SetZoom, &message, sizeof(message));
  }
}

void WebBrowserHost::resetZoom() {
  if (zoomLevel_ != 0.0) {
    zoomLevel_ = 0.0;
    proto::SetZoomMsg message{0.0};
    send(proto::Type::SetZoom, &message, sizeof(message));
  }
}

const std::uint8_t* WebBrowserHost::beginFrame(int& width, int& height, std::uint32_t& sequence) {
  if (!frameReader_) return nullptr;
  const std::uint8_t* pixels = frameReader_->beginFrame(width, height, sequence);
  if (pixels) lastFrameSequence_ = sequence;
  return pixels;
}

void WebBrowserHost::endFrame() {
  if (frameReader_) frameReader_->endFrame();
}

std::string WebBrowserHost::getUrl() const {
  std::lock_guard<std::mutex> guard(stateMutex_);
  return url_;
}

std::vector<WebBrowserHost::Tab> WebBrowserHost::getTabs() const {
  std::lock_guard<std::mutex> guard(stateMutex_);
  return tabs_;
}

int WebBrowserHost::getActiveTabId() const {
  std::lock_guard<std::mutex> guard(stateMutex_);
  return activeTabId_;
}

std::string WebBrowserHost::getMediaUrl() const {
  std::lock_guard<std::mutex> guard(stateMutex_);
  return mediaUrl_;
}

bool WebBrowserHost::isMediaUrlAuthoritative() const {
  std::lock_guard<std::mutex> guard(stateMutex_);
  return mediaUrlAuthoritative_;
}

std::string WebBrowserHost::getTitle() const {
  std::lock_guard<std::mutex> guard(stateMutex_);
  return title_;
}

std::string WebBrowserHost::getStatusMessage() const {
  std::lock_guard<std::mutex> guard(stateMutex_);
  return statusMessage_;
}

}  // namespace gl::web
