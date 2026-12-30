#include "WebBrowserUi.h"

#include "AudioFileAnalysis.h"
#include "MusicLabels.h"
#include "RealtimeAnalyzer.h"
#include "SampleDownloader.h"
#include "SampleLibrary.h"
#include "SampleRecorder.h"
#include "WebAudio.h"
#include "WebBrowserHost.h"

#include "app/App.h"
#include "app/BrowserUi.h"
#include "app/PluginUI.h"
#include "core/BrowserIndex.h"
#include "core/ExternalDrop.h"
#include "app/GlEpoch.h"
#include "app/LayoutShellUi.h"
#include "app/Theme.h"
#include "app/Widgets.h"
#include "common/BrowserDefaults.h"
#include "common/MediaUrl.h"
#include "core/FileOps.h"
#include "core/I18n.h"
#include "core/Json.h"
#include "core/Platform.h"
#include "core/UrlImport.h"
#include "packs/PacksUi.h"
#include "engine/Sample.h"
#include "engine/Export.h"

#include <SDL_opengl.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace gl::webbrowserui {
namespace {

const char* const kWindow = "Web Browser";

// ------------------------------------------------------------------ input ----

std::uint32_t cefModifiers(int heldButtons) {
  ImGuiIO& io = ImGui::GetIO();
  std::uint32_t m = 0;
  if (io.KeyShift) m |= 1u << 1;
  if (io.KeyCtrl) m |= 1u << 2;
  if (io.KeyAlt) m |= 1u << 3;
  if (heldButtons & 1) m |= 1u << 4;
  if (heldButtons & 2) m |= 1u << 5;
  if (heldButtons & 4) m |= 1u << 6;
  if (io.KeySuper) m |= 1u << 7;
  return m;
}

// ImGui key -> Windows virtual-key code (what CEF's keyboard events carry).
int vkForImGuiKey(ImGuiKey key) {
  if (key >= ImGuiKey_A && key <= ImGuiKey_Z) return 'A' + (key - ImGuiKey_A);
  if (key >= ImGuiKey_0 && key <= ImGuiKey_9) return '0' + (key - ImGuiKey_0);
  if (key >= ImGuiKey_F1 && key <= ImGuiKey_F24) return 0x70 + (key - ImGuiKey_F1);

  switch (key) {
    case ImGuiKey_Space: return 0x20;
    case ImGuiKey_Escape: return 0x1b;
    case ImGuiKey_Enter:
    case ImGuiKey_KeypadEnter: return 0x0d;
    case ImGuiKey_Tab: return 0x09;
    case ImGuiKey_Backspace: return 0x08;
    case ImGuiKey_Delete: return 0x2e;
    case ImGuiKey_Insert: return 0x2d;
    case ImGuiKey_UpArrow: return 0x26;
    case ImGuiKey_DownArrow: return 0x28;
    case ImGuiKey_LeftArrow: return 0x25;
    case ImGuiKey_RightArrow: return 0x27;
    case ImGuiKey_PageUp: return 0x21;
    case ImGuiKey_PageDown: return 0x22;
    case ImGuiKey_Home: return 0x24;
    case ImGuiKey_End: return 0x23;
    case ImGuiKey_Semicolon: return 0xba;
    case ImGuiKey_Equal: return 0xbb;
    case ImGuiKey_Comma: return 0xbc;
    case ImGuiKey_Minus: return 0xbd;
    case ImGuiKey_Period: return 0xbe;
    case ImGuiKey_Slash: return 0xbf;
    case ImGuiKey_GraveAccent: return 0xc0;
    case ImGuiKey_LeftBracket: return 0xdb;
    case ImGuiKey_Backslash: return 0xdc;
    case ImGuiKey_RightBracket: return 0xdd;
    case ImGuiKey_Apostrophe: return 0xde;
    case ImGuiKey_KeypadDecimal: return 0x6e;
    case ImGuiKey_KeypadDivide: return 0x6f;
    case ImGuiKey_KeypadMultiply: return 0x6a;
    case ImGuiKey_KeypadSubtract: return 0x6d;
    case ImGuiKey_KeypadAdd: return 0x6b;
    default: break;
  }
  if (key >= ImGuiKey_Keypad0 && key <= ImGuiKey_Keypad9) return 0x60 + (key - ImGuiKey_Keypad0);
  return 0;
}

ImGuiMouseCursor cursorForCefType(int type) {
  switch (type) {
    case 1: case 32: return ImGuiMouseCursor_ResizeAll;  // crosshair
    case 2: case 31: case 33: return ImGuiMouseCursor_Hand;
    case 3: case 30: return ImGuiMouseCursor_TextInput;
    case 4: return ImGuiMouseCursor_Arrow;
    case 6: case 13: case 14: case 15: return ImGuiMouseCursor_ResizeEW;
    case 7: case 12: case 18: case 19: return ImGuiMouseCursor_ResizeNS;
    case 8: case 11: case 16: case 17: return ImGuiMouseCursor_ResizeNESW;
    case 9: case 10: return ImGuiMouseCursor_ResizeNWSE;
    case 20: case 21: case 22: case 23: case 24: case 25: case 26: case 27: case 28: case 29:
      return ImGuiMouseCursor_ResizeAll;
    case 36: case 38: case 39: return ImGuiMouseCursor_NotAllowed;
    case 37: return ImGuiMouseCursor_Hand;
    default: return ImGuiMouseCursor_Arrow;
  }
}

// ---------------------------------------------------------------- strings ----

std::string trim(const std::string& text) {
  const auto begin = text.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) return {};
  const auto end = text.find_last_not_of(" \t\r\n");
  return text.substr(begin, end - begin + 1);
}

bool startsWithNoCase(const std::string& text, const char* prefix) {
  const std::size_t n = std::strlen(prefix);
  if (text.size() < n) return false;
  for (std::size_t i = 0; i < n; ++i)
    if (std::tolower(static_cast<unsigned char>(text[i])) != std::tolower(static_cast<unsigned char>(prefix[i]))) return false;
  return true;
}

std::string percentEncode(const std::string& text) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (const unsigned char c : text) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += static_cast<char>(c);
    } else if (c == ' ') {
      out += '+';
    } else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 15];
    }
  }
  return out;
}

// What the URL bar opens: a URL as typed, a domain without a scheme, or a web search.
std::string normaliseUrl(const std::string& raw) {
  const std::string text = trim(raw);
  if (text.empty()) return {};

  if (startsWithNoCase(text, "http://") || startsWithNoCase(text, "https://") || startsWithNoCase(text, "file://") ||
      startsWithNoCase(text, "about:") || startsWithNoCase(text, "data:"))
    return text;

  if (text.find_first_of(" \t") == std::string::npos && text.find('.') != std::string::npos) return "https://" + text;

  return std::string(web::kSearchUrlPrefix) + percentEncode(text);
}

std::string hostOf(const std::string& url) {
  const auto scheme = url.find("://");
  const std::size_t start = scheme == std::string::npos ? 0 : scheme + 3;
  const auto end = url.find_first_of("/?#", start);
  std::string host = url.substr(start, end == std::string::npos ? std::string::npos : end - start);
  if (const auto at = host.rfind('@'); at != std::string::npos) host.erase(0, at + 1);
  return host;
}

bool isAudioPath(const std::string& path) { return isAudioFile(path); }

// ImGui labels end their id text at "###": a page or bookmark title keeps none.
std::string labelSafe(const std::string& text) {
  std::string out = text;
  out.erase(std::remove(out.begin(), out.end(), '#'), out.end());
  return out;
}

// ------------------------------------------------------------------ state ----

struct Bookmark {
  std::string url, title;
};

std::string jsonStringList(const std::vector<std::string>& items) {
  Json array = Json::makeArray();
  for (const auto& item : items) array.array.push_back(Json::makeString(item));
  return jsonCompact(array);
}

std::vector<std::string> parseStringList(const std::string& text) {
  std::vector<std::string> out;
  Json json;
  if (!jsonParse(text, json) || !json.is(Json::Type::Array)) return out;
  for (const auto& item : json.array)
    if (item.is(Json::Type::String) && !item.str.empty()) out.push_back(item.str);
  return out;
}

std::string bookmarksJson(const std::vector<Bookmark>& bookmarks) {
  Json array = Json::makeArray();
  for (const auto& bookmark : bookmarks) {
    Json entry = Json::makeObject();
    entry.object["url"] = Json::makeString(bookmark.url);
    entry.object["title"] = Json::makeString(bookmark.title);
    array.array.push_back(std::move(entry));
  }
  return jsonCompact(array);
}

std::vector<Bookmark> parseBookmarks(const std::string& text) {
  std::vector<Bookmark> out;
  Json json;
  if (!jsonParse(text, json) || !json.is(Json::Type::Array)) return out;
  for (const auto& item : json.array) {
    if (!item.is(Json::Type::Object)) continue;
    Bookmark bookmark;
    bookmark.url = item.text("url");
    bookmark.title = item.text("title");
    if (bookmark.title.empty()) bookmark.title = bookmark.url;
    if (!bookmark.url.empty()) out.push_back(std::move(bookmark));
  }
  return out;
}

}  // namespace

// ---------------------------------------------------------------------------
// The panel
// ---------------------------------------------------------------------------

struct Panel::Impl {
  explicit Impl(App& app) : a(app) {
    startUrl = a.settings.getString("webBrowser.url");
    if (startUrl.empty()) startUrl = web::kHomeUrl;
    bookmarks = parseBookmarks(a.settings.getString("webBrowser.bookmarks"));
    folders = parseStringList(a.settings.getString("webBrowser.folders"));
    activeFolder = a.settings.getString("webBrowser.activeFolder");
    bottomHeight = static_cast<float>(a.settings.getNumber("webBrowser.bottomHeight"));
    if (bottomHeight < 80.0f) bottomHeight = 200.0f;
    bottomMinimized = a.settings.getBool("webBrowser.bottomMinimized");
    panelDock = std::clamp(static_cast<int>(a.settings.getNumber("webBrowser.panelDock")), 0, 3);
    recordAuto = a.settings.getBool("webBrowser.recordAuto");

    if (folders.empty()) folders.push_back((fs::path(platform::homeDir()) / "Music" / "Gridline Web Samples").string());
    if (activeFolder.empty()) activeFolder = folders.front();

    library.setFolders(foldersPath());
    std::snprintf(urlText, sizeof(urlText), "%s", startUrl.c_str());
    startBrowser(); // prewarm helper/CEF so first page loads faster
  }

  ~Impl() { stopBrowser(); }

  // ------------------------------------------------------------- settings --

  void saveBookmarks() { a.settings.set("webBrowser.bookmarks", bookmarksJson(bookmarks)); }
  void saveFolders() {
    a.settings.set("webBrowser.folders", jsonStringList(folders));
    a.settings.set("webBrowser.activeFolder", activeFolder);
  }

  std::vector<fs::path> foldersPath() const {
    std::vector<fs::path> out;
    for (const auto& folder : folders) out.push_back(fs::u8path(folder));
    return out;
  }

  fs::path activeFolderPath() const { return fs::u8path(activeFolder); }

  // --------------------------------------------------------------- browser --

  void startBrowser() {
    if (starting || startThread.joinable()) return;
    if (host && host->isRunning()) return;
    starting = true;
    startError.clear();

    if (!a.webAudio->ensure()) {
      status = "Could not create the browser's shared memory";
      starting = false;
      return;
    }
    a.webAudio->setTargetSampleRate(a.engine.sampleRate());
    a.webAudio->setMuted(false);

    const int w = viewWidth > 0 ? viewWidth : 900;
    const int h = viewHeight > 0 ? viewHeight : 600;
    const double sc = viewScale > 0 ? viewScale : 1.0;
    const std::string url = startUrl;
    const double sr = a.engine.sampleRate();
    auto* audioBuf = a.webAudio->audioBuffer();
    auto* ring = a.webAudio->analysisRing();

    startThread = std::thread([this, w, h, sc, url, sr, audioBuf, ring]() {
      auto newHost = std::make_unique<web::WebBrowserHost>(audioBuf);
      newHost->start(w, h, sc, url);
      std::unique_ptr<web::RealtimeAnalyzer> newAnalyzer;
      if (newHost->isRunning() && ring) {
        newAnalyzer = std::make_unique<web::RealtimeAnalyzer>(*ring);
        newAnalyzer->setSampleRate(sr);
        newAnalyzer->start();
      }
      std::lock_guard<std::mutex> lk(startMutex);
      pendingHost = std::move(newHost);
      pendingAnalyzer = std::move(newAnalyzer);
      startReady = true;
    });
  }

  void collectStartResult() {
    std::unique_ptr<web::WebBrowserHost> newHost;
    std::unique_ptr<web::RealtimeAnalyzer> newAnalyzer;
    {
      std::lock_guard<std::mutex> lk(startMutex);
      if (!startReady) return;
      newHost = std::move(pendingHost);
      newAnalyzer = std::move(pendingAnalyzer);
      startReady = false;
    }
    if (startThread.joinable()) startThread.join();

    if (analyzer) analyzer->stop();
    analyzer = std::move(newAnalyzer);
    host = std::move(newHost);

    sentWidth = viewWidth;
    sentHeight = viewHeight;
    sentScale = viewScale;
    lastSizeSend = -1.0;
    starting = false;
  }

  void stopBrowser() {
    if (recording) stopRecording();
    a.webAudio->setMuted(true);  // the ring drains instead of playing on

    // If a background start is in flight, wait for it so we can clean up safely.
    if (startThread.joinable()) {
      startThread.join();
    }
    {
      std::lock_guard<std::mutex> lk(startMutex);
      if (pendingAnalyzer) { pendingAnalyzer->stop(); pendingAnalyzer.reset(); }
      if (pendingHost) { pendingHost->stop(); pendingHost.reset(); }
      startReady = false;
    }
    starting = false;

    if (host) {
      const std::string url = host->getUrl();
      if (!url.empty()) {
        startUrl = url;
        a.settings.set("webBrowser.url", url);
      }
      host->stop();
      host.reset();
    }
    if (analyzer) {
      analyzer->stop();
      analyzer.reset();
    }
    if (downloader) downloader->cancel();

    pageKeysActive = false;
    pageWantsKeys = false;
    heldKeys.clear();
    texture = 0;
    lastSequence = 0;
  }

  bool browserUp() const { return host && host->isRunning(); }

  void syncTabs() {
    if (!host) return;
    const std::uint32_t generation = host->getTabGeneration();
    if (generation == tabsGeneration) return;
    tabsGeneration = generation;
    tabs = host->getTabs();
    activeTab = host->getActiveTabId();
  }

  void syncUrlText() {
    if (!host || urlEditing) return;
    const std::string url = host->getUrl();
    if (url.empty() || url == lastUrl) return;
    lastUrl = url;
    std::snprintf(urlText, sizeof(urlText), "%s", url.c_str());
  }

  // ---------------------------------------------------------------- drawing --

  void draw() {
    collectStartResult();
    if (!host && !starting) startBrowser();
    syncTabs();
    syncUrlText();

    framePeak = a.webAudio->takePeak();

    drawTabs();
    drawToolbar();
    drawBookmarks();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const bool vertical = (panelDock == 0 || panelDock == 1); // bottom/top

    if (bottomMinimized) {
      const float barHeight = ImGui::GetFrameHeight() + theme::kS2 * 1.5f;
      if (vertical) {
        const float pageHeight = std::max(80.0f, avail.y - barHeight);
        if (panelDock == 1) {
          ImGui::SetCursorScreenPos(start);
          drawCollapsedBottomBar(ImVec2(avail.x, barHeight));
          ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + barHeight));
          drawPage(ImVec2(avail.x, pageHeight));
        } else {
          drawPage(ImVec2(avail.x, pageHeight));
          ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + pageHeight));
          drawCollapsedBottomBar(ImVec2(avail.x, barHeight));
        }
      } else {
        const float maxPanel = std::max(160.0f, avail.x - 200.0f);
        bottomHeight = std::clamp(bottomHeight, 160.0f, maxPanel);
        const float panelW = (panelDock == 3) ? 96.0f : bottomHeight; // right collapsed = compact vertical column
        const float pageW = std::max(120.0f, avail.x - panelW);
        if (panelDock == 2) { // left
          ImGui::SetCursorScreenPos(start);
          drawBottomPanel(ImVec2(panelW, avail.y), true);
          ImGui::SetCursorScreenPos(ImVec2(start.x + panelW, start.y));
          drawPage(ImVec2(pageW, avail.y));
        } else { // right
          drawPage(ImVec2(pageW, avail.y));
          ImGui::SetCursorScreenPos(ImVec2(start.x + pageW, start.y));
          drawBottomPanel(ImVec2(panelW, avail.y), true);
        }
      }
    } else {
      const float handle = 6.0f;
      if (vertical) {
        const float maxPanel = std::max(80.0f, avail.y - 160.0f);
        bottomHeight = std::clamp(bottomHeight, 80.0f, maxPanel);
        const float pageHeight = std::max(80.0f, avail.y - bottomHeight - handle);
        if (panelDock == 1) { // top
          ImGui::SetCursorScreenPos(start);
          drawBottomPanel(ImVec2(avail.x, bottomHeight), false);
          ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + bottomHeight));
          drawSplitter(handle, true);
          ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + bottomHeight + handle));
          drawPage(ImVec2(avail.x, pageHeight));
        } else { // bottom
          drawPage(ImVec2(avail.x, pageHeight));
          ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + pageHeight));
          drawSplitter(handle, true);
          ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + pageHeight + handle));
          drawBottomPanel(ImVec2(avail.x, bottomHeight), false);
        }
      } else {
        const float maxPanel = std::max(160.0f, avail.x - 200.0f);
        bottomHeight = std::clamp(bottomHeight, 160.0f, maxPanel);
        const float pageWidth = std::max(120.0f, avail.x - bottomHeight - handle);
        if (panelDock == 2) { // left
          ImGui::SetCursorScreenPos(start);
          drawBottomPanel(ImVec2(bottomHeight, avail.y), false);
          ImGui::SetCursorScreenPos(ImVec2(start.x + bottomHeight, start.y));
          drawSplitter(handle, false);
          ImGui::SetCursorScreenPos(ImVec2(start.x + bottomHeight + handle, start.y));
          drawPage(ImVec2(pageWidth, avail.y));
        } else { // right
          drawPage(ImVec2(pageWidth, avail.y));
          ImGui::SetCursorScreenPos(ImVec2(start.x + pageWidth, start.y));
          drawSplitter(handle, false);
          ImGui::SetCursorScreenPos(ImVec2(start.x + pageWidth + handle, start.y));
          drawBottomPanel(ImVec2(bottomHeight, avail.y), false);
        }
      }
    }
  }

  void drawTabs() {
    if (!ImGui::BeginTabBar("##webtabs", ImGuiTabBarFlags_AutoSelectNewTabs | ImGuiTabBarFlags_FittingPolicyScroll)) return;

    int closeRequest = -1;
    for (const auto& tab : tabs) {
      std::string title = tab.title.empty() ? hostOf(tab.url) : tab.title;
      if (title.empty()) title = "New tab";
      char label[640];
      std::snprintf(label, sizeof(label), "%s###tab%d", theme::fitText(labelSafe(title).c_str(), 160.0f), tab.id);
      bool open = true;
      if (ImGui::BeginTabItem(label, &open, 0)) {
        if (host && tab.id != activeTab) host->selectTab(tab.id);
        ImGui::EndTabItem();
      }
      if (!open && host) closeRequest = tab.id;
    }
    if (ImGui::TabItemButton("+", ImGuiTabItemFlags_Trailing) && host) host->newTab();
    ImGui::EndTabBar();

    if (closeRequest >= 0 && host) host->closeTab(closeRequest);
  }

  void drawToolbar() {
    const bool up = browserUp();

    ImGui::BeginDisabled(!up || !host->canGoBack());
    if (ui::IconButton("##back", ui::Icon::Left, false, 24.0f, "Back") && host) host->goBack();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!up || !host->canGoForward());
    if (ui::IconButton("##forward", ui::Icon::Right, false, 24.0f, "Forward") && host) host->goForward();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!up);
    if (ui::IconButton("##reload", ui::Icon::Loop, false, 24.0f, "Reload") && host) host->reload();
    ImGui::SameLine();
    if (ui::IconButton("##home", ui::Icon::Home, false, 24.0f, "Home")) navigateNow(web::kHomeUrl);
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::BeginDisabled(!up);
    if (ui::IconButton("##zoomOut", ui::Icon::Minus, false, 22.0f, "Zoom out") && host) host->zoomOut();
    ImGui::SameLine();
    const int percent = static_cast<int>(std::lround(std::pow(1.2, host ? host->getZoomLevel() : 0.0) * 100.0));
    char zoom[16];
    std::snprintf(zoom, sizeof(zoom), "%d%%", percent);
    if (ui::TextButton(zoom, false, 48.0f, "Reset zoom") && host) host->resetZoom();
    ImGui::SameLine();
    if (ui::IconButton("##zoomIn", ui::Icon::Plus, false, 22.0f, "Zoom in") && host) host->zoomIn();
    ImGui::EndDisabled();

    // The URL bar takes what is left, less the bookmark star.
    ImGui::SameLine();
    const float starWidth = 26.0f;
    const float urlWidth = std::max(80.0f, ImGui::GetContentRegionAvail().x - starWidth - theme::kS2);
    ImGui::SetNextItemWidth(urlWidth);
    const bool entered = ImGui::InputText("##url", urlText, sizeof(urlText), ImGuiInputTextFlags_EnterReturnsTrue);
    urlEditing = ImGui::IsItemActive();
    if (entered) {
      const std::string url = normaliseUrl(urlText);
      if (!url.empty()) navigateNow(url);
    }
    ImGui::SameLine();

    const std::string current = host ? host->getUrl() : std::string();
    const bool saved = isBookmarked(current);
    if (ui::IconButton("##bookmark", saved ? ui::Icon::StarFilled : ui::Icon::Star, saved, starWidth,
                       saved ? "Remove bookmark" : "Bookmark this page"))
      toggleBookmark();

    drawStatusLine();
  }

  void drawStatusLine() {
    const bool loading = starting || (host && host->isRunning() && (host->isLoading() || texture == 0));
    std::string message = !status.empty() ? status : (host ? host->getStatusMessage() : std::string());
    if (loading && (message.empty() || message == "Browser ready"))
      message = starting ? "Starting browser..." : "Loading...";

    if (loading) {
      const ImVec2 p = ImGui::GetCursorScreenPos();
      const float w = ImGui::GetContentRegionAvail().x;
      const float h = 3.0f;
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), theme::pal().surface700, 2.0f);
      const float t = static_cast<float>(ImGui::GetTime());
      const float phase = t * 0.8f - std::floor(t * 0.8f);
      const float bw = w * 0.25f;
      const float x0 = p.x + (w + bw) * phase - bw;
      const float cx0 = std::max(p.x, x0);
      const float cx1 = std::min(p.x + w, x0 + bw);
      if (cx1 > cx0) dl->AddRectFilled(ImVec2(cx0, p.y), ImVec2(cx1, p.y + h), theme::pal().accent, 2.0f);
      ImGui::Dummy(ImVec2(w, h + 2.0f));
    }

    if (message.empty() || message == "Browser ready") return;
    ImGui::TextColored(theme::vec(theme::pal().textFaint), "%s", message.c_str());
  }

  void drawBookmarks() {
    if (bookmarks.empty()) return;

    int remove = -1;
    for (std::size_t i = 0; i < bookmarks.size(); ++i) {
      if (i > 0) ImGui::SameLine();
      ImGui::PushID(static_cast<int>(i));
      const std::string label = theme::fitText(labelSafe(bookmarks[i].title).c_str(), 120.0f);
      if (ImGui::SmallButton(label.empty() ? "?" : label.c_str())) navigateNow(bookmarks[i].url);
      if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##bookmarkmenu");
      if (ImGui::BeginPopup("##bookmarkmenu")) {
        if (ImGui::MenuItem(i18n::tr("Open"))) navigateNow(bookmarks[i].url);
        if (ImGui::MenuItem(i18n::tr("Remove bookmark"))) remove = static_cast<int>(i);
        ImGui::EndPopup();
      }
      ImGui::PopID();
    }

    if (remove >= 0) {
      bookmarks.erase(bookmarks.begin() + remove);
      saveBookmarks();
    }
  }

  void drawPage(ImVec2 size) {
    if (size.x < 1.0f || size.y < 1.0f) return;
    const ImVec2 origin = ImGui::GetCursorScreenPos();

    viewWidth = static_cast<int>(size.x);
    viewHeight = static_cast<int>(size.y);
    const ImGuiViewport* viewport = ImGui::GetWindowViewport();
    viewScale = viewport && viewport->DpiScale > 0.0f ? viewport->DpiScale : 1.0;

    if (browserUp()) {
      const double now = ImGui::GetTime();
      if ((std::abs(viewWidth - sentWidth) > 1 || std::abs(viewHeight - sentHeight) > 1 || viewScale != sentScale) &&
          (now - lastSizeSend > 0.08 || lastSizeSend < 0)) {
        sentWidth = viewWidth;
        sentHeight = viewHeight;
        sentScale = viewScale;
        lastSizeSend = now;
        const int maxW = static_cast<int>(static_cast<double>(web::kMaxVideoWidth) / viewScale);
        const int maxH = static_cast<int>(static_cast<double>(web::kMaxVideoHeight) / viewScale);
        host->setViewSize(std::clamp(viewWidth, 1, maxW), std::clamp(viewHeight, 1, maxH), viewScale);
      }
    }

    uploadFrame();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 end(origin.x + size.x, origin.y + size.y);
    dl->AddRectFilled(origin, end, theme::pal().surface900);

    if (texture != 0) {
      ImGui::SetCursorScreenPos(origin);
      ImGui::Image(ImTextureRef(static_cast<ImTextureID>(static_cast<size_t>(texture))), size);
    } else {
      ImGui::Dummy(size);
      std::string message;
      if (!host) {
        message = starting ? "Starting browser..." : "Starting the browser...";
      } else {
        const std::string hs = host->getStatusMessage();
        if (host->isLoading() || hs.empty() || hs == "Browser ready")
          message = "Loading...";
        else
          message = hs;
      }
      const ImVec2 textSize = ImGui::CalcTextSize(message.c_str());
      dl->AddText(ImVec2(origin.x + (size.x - textSize.x) * 0.5f, origin.y + size.y * 0.5f), theme::pal().textDim,
                  message.c_str());
    }

    ImGui::SetCursorScreenPos(origin);
    ImGui::InvisibleButton("##page", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                                             ImGuiButtonFlags_MouseButtonMiddle);
    const bool active = ImGui::IsItemActive();
    const ImVec2 mpos = ImGui::GetIO().MousePos;
    const bool inRect = (mpos.x >= origin.x && mpos.x < origin.x + size.x && mpos.y >= origin.y && mpos.y < origin.y + size.y);
    const bool hovered = (ImGui::IsItemHovered() || (inRect && ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows)))
                         && !ImGui::IsPopupOpen("##webctx");

    if (ImGui::IsItemActivated()) {
      pageWantsKeys = true;
      if (!pageKeysActive) setPageKeys(true);
    }
    if (pageKeysActive && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !hovered && !ImGui::IsPopupOpen("##webctx")) {
      pageWantsKeys = false;
      setPageKeys(false);
    }

    if (browserUp()) forwardMouse(origin, hovered, active || heldButtons != 0);

    if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) ImGui::OpenPopup("##webctx");
    if (ImGui::BeginPopup("##webctx")) {
      if (ImGui::MenuItem(i18n::tr("Cut"))) { if (host) host->editCommand(web::proto::EditCommand::Cut); }
      if (ImGui::MenuItem(i18n::tr("Copy"))) { if (host) host->editCommand(web::proto::EditCommand::Copy); }
      if (ImGui::MenuItem(i18n::tr("Paste"))) { if (host) host->editCommand(web::proto::EditCommand::Paste); }
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Select all"))) { if (host) host->editCommand(web::proto::EditCommand::SelectAll); }
      ImGui::EndPopup();
    }

    drawHiddenTextInput(origin);

    if (host) ImGui::SetMouseCursor(cursorForCefType(host->getCursorType()));
  }

  void forwardMouse(ImVec2 origin, bool hovered, bool active) {
    ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;
    const float x = mouse.x - origin.x;
    const float y = mouse.y - origin.y;

    if (hovered || active) {
      if (mouse.x != lastMouseX || mouse.y != lastMouseY || heldButtons != lastHeldButtons) {
        host->mouseMove(x, y, cefModifiers(heldButtons));
        lastMouseX = mouse.x;
        lastMouseY = mouse.y;
        lastHeldButtons = heldButtons;
      }
    } else if (wasHovered) {
      host->mouseLeave();
    }
    wasHovered = hovered;

    for (int button = 0; button < 3; ++button) {
      const ImGuiMouseButton imguiButton = button == 0 ? ImGuiMouseButton_Left
                                           : button == 1 ? ImGuiMouseButton_Middle
                                                         : ImGuiMouseButton_Right;
      const int bit = 1 << button;

      if (hovered && ImGui::IsMouseClicked(imguiButton)) {
        heldButtons |= bit;
        lastButton = button;
        host->mouseMove(x, y, cefModifiers(heldButtons));
        host->mouseDown(x, y, cefModifiers(heldButtons), button, std::max(1, ImGui::GetMouseClickedCount(imguiButton)));
      }
      if (lastButton == button && ImGui::IsMouseReleased(imguiButton)) {
        heldButtons &= ~bit;
        host->mouseUp(x, y, cefModifiers(heldButtons), button, 1);
        lastButton = -1;
      }
    }

    if ((hovered || active) && (io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f)) {
      // ImGui: positive = scroll up. Host converts to CEF pixels and handles direction/remainder.
      const float absY = std::abs(io.MouseWheel);
      const float absX = std::abs(io.MouseWheelH);
      const bool isNotch = (absY >= 1.0f && std::abs(absY - std::round(absY)) < 0.01f)
                        || (absX >= 1.0f && std::abs(absX - std::round(absX)) < 0.01f);
      const float damp = isNotch ? 0.2f : 0.12f; // trackpad/mouse wheel sensitivity
      host->mouseWheel(x, y, cefModifiers(heldButtons), io.MouseWheelH * damp, io.MouseWheel * damp, !isNotch);
    }
  }

  // An invisible text field under the page takes the keyboard while the page is
  // focused: ImGui then reports text input wanted, so Gridline's shortcuts leave
  // the keys alone (the same rule as any text field), and every key and
  // character it receives is forwarded to CEF.
  void drawHiddenTextInput(ImVec2 origin) {
    (void)origin;
    if (!pageWantsKeys) return;
    if (pageKeysActive && !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::IsPopupOpen("##webctx")) {
      setPageKeys(false);
      pageWantsKeys = false;
      return;
    }
    if (!pageKeysActive) return;

    ImGuiIO& io = ImGui::GetIO();
    io.WantCaptureKeyboard = true;
    io.WantTextInput = true;

    // Forward typed chars directly to CEF.
    const bool cmd = io.KeyCtrl || io.KeySuper;
    if (!cmd && !io.KeyAlt) {
      for (int n = 0; n < io.InputQueueCharacters.Size; ++n) {
        const ImWchar c = io.InputQueueCharacters[n];
        if (c >= 0x20)
          host->keyEvent(web::proto::KeyEventType::Char, 0, 0, cefModifiers(heldButtons),
                         static_cast<char16_t>(c), static_cast<char16_t>(c));
      }
      io.InputQueueCharacters.resize(0);
    }

    struct K { ImGuiKey imgui; int vk; };
    static constexpr K keys[] = {
        {ImGuiKey_Enter, 13},      {ImGuiKey_KeypadEnter, 13}, {ImGuiKey_Tab, 9},
        {ImGuiKey_Backspace, 8},   {ImGuiKey_Escape, 27},       {ImGuiKey_Delete, 46},
        {ImGuiKey_LeftArrow, 37},  {ImGuiKey_RightArrow, 39},   {ImGuiKey_UpArrow, 38},
        {ImGuiKey_DownArrow, 40},  {ImGuiKey_Home, 36},         {ImGuiKey_End, 35},
        {ImGuiKey_PageUp, 33},     {ImGuiKey_PageDown, 34},
    };
    for (const auto& k : keys) {
      if (ImGui::IsKeyPressed(k.imgui, true)) {
        const std::uint32_t mods = cefModifiers(heldButtons);
        const char16_t ch = (k.vk == 13) ? u'\r' : (k.vk == 9) ? u'\t' : char16_t(0);
        host->keyEvent(web::proto::KeyEventType::KeyDown, k.vk, 0, mods, ch, ch);
        if (ch != 0)
          host->keyEvent(web::proto::KeyEventType::Char, k.vk, 0, mods, ch, ch);
        host->keyEvent(web::proto::KeyEventType::KeyUp, k.vk, 0, mods, 0, 0);
      }
    }
  }

  bool isClipboardKey(ImGuiKey key) const {
    ImGuiIO& io = ImGui::GetIO();
    const bool cmd = io.KeySuper || io.KeyCtrl;
    if (!cmd || io.KeyAlt) return false;
    return key == ImGuiKey_A || key == ImGuiKey_C || key == ImGuiKey_X || key == ImGuiKey_V;
  }

  void setPageKeys(bool on) {
    if (on == pageKeysActive) return;
    pageKeysActive = on;
    if (host) host->setFocus(on);
    if (!on) releaseHeldKeys();
  }

  void sendKeyDown(ImGuiKey imguiKey, int vk) {
    if (!host) return;
    host->keyEvent(web::proto::KeyEventType::KeyDown, vk, 0, cefModifiers(heldButtons), 0, 0);
    heldKeys.push_back({imguiKey, vk});
  }

  void sendChar(char16_t c) {
    if (!host) return;
    host->keyEvent(web::proto::KeyEventType::Char, 0, 0, cefModifiers(heldButtons), c, c);
  }

  void releaseHeldKeys() {
    if (host)
      for (const auto& key : heldKeys) host->keyEvent(web::proto::KeyEventType::KeyUp, key.second, 0, 0, 0, 0);
    heldKeys.clear();
  }

  // Key releases arrive without a text event: poll the keys sent down.
  void pollKeyReleases() {
    if (!pageKeysActive && heldKeys.empty()) return;
    for (auto it = heldKeys.begin(); it != heldKeys.end();) {
      if (ImGui::IsKeyReleased(it->first)) {
        if (host) host->keyEvent(web::proto::KeyEventType::KeyUp, it->second, 0, cefModifiers(heldButtons), 0, 0);
        it = heldKeys.erase(it);
      } else {
        ++it;
      }
    }
  }

  void pollClipboardShortcuts() {
    if (!pageKeysActive || !host) return;
    ImGuiIO& io = ImGui::GetIO();
    const bool cmd = io.KeySuper || io.KeyCtrl;
    if (!cmd || io.KeyAlt) return;
    if (ImGui::IsKeyPressed(ImGuiKey_A)) host->editCommand(web::proto::EditCommand::SelectAll);
    if (ImGui::IsKeyPressed(ImGuiKey_C)) host->editCommand(web::proto::EditCommand::Copy);
    if (ImGui::IsKeyPressed(ImGuiKey_X)) host->editCommand(web::proto::EditCommand::Cut);
    if (ImGui::IsKeyPressed(ImGuiKey_V)) host->editCommand(web::proto::EditCommand::Paste);
  }

  // The OSR frame goes into one OpenGL texture (BGRA in, as CEF paints).
  void uploadFrame() {
    if (!browserUp()) return;

    if (texture != 0 && textureEpoch != glepoch::current()) {
      texture = 0;
      textureWidth = textureHeight = 0;
    }

    int width = 0, height = 0;
    std::uint32_t sequence = 0;
    const std::uint8_t* pixels = host->beginFrame(width, height, sequence);
    if (pixels == nullptr) return;

    if (sequence == lastSequence && texture != 0) {
      host->endFrame();
      return;
    }
    lastSequence = sequence;

    GLint lastTexture = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &lastTexture);
    if (texture == 0) {
      GLuint t = 0;
      glGenTextures(1, &t);
      texture = t;
      textureEpoch = glepoch::current();
      textureWidth = textureHeight = 0;
    }
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    if (textureWidth == width && textureHeight == height)
      glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_BGRA, GL_UNSIGNED_BYTE, pixels);
    else
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_BGRA, GL_UNSIGNED_BYTE, pixels);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(lastTexture));
    textureWidth = width;
    textureHeight = height;

    host->endFrame();
  }

  void drawSplitter(float thickness, bool verticalSplit) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    if (verticalSplit) {
      const float width = ImGui::GetContentRegionAvail().x;
      ImGui::InvisibleButton("##split", ImVec2(width, thickness));
      if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
      if (ImGui::IsItemActive()) {
        if (panelDock == 1) bottomHeight += ImGui::GetIO().MouseDelta.y;
        else bottomHeight -= ImGui::GetIO().MouseDelta.y;
      }
      ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, p.y + thickness * 0.5f), ImVec2(p.x + width, p.y + thickness * 0.5f),
                                         theme::pal().line);
    } else {
      const float height = ImGui::GetContentRegionAvail().y;
      ImGui::InvisibleButton("##splitv", ImVec2(thickness, height));
      if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
      if (ImGui::IsItemActive()) {
        if (panelDock == 2) bottomHeight += ImGui::GetIO().MouseDelta.x;
        else bottomHeight -= ImGui::GetIO().MouseDelta.x;
      }
      ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x + thickness * 0.5f, p.y), ImVec2(p.x + thickness * 0.5f, p.y + height),
                                         theme::pal().line);
    }
    if (ImGui::IsItemDeactivated()) a.settings.set("webBrowser.bottomHeight", static_cast<double>(bottomHeight));
  }

  void drawDockPicker() {
    if (ImGui::BeginPopup("##dockpos")) {
      ImGui::TextDisabled("%s", i18n::tr("Panel position"));
      const float s = 28.0f;
      auto cell = [&](const char* id, const char* label, int dock, int col) {
        if (col > 0) ImGui::SameLine();
        const bool sel = (panelDock == dock);
        if (sel) ImGui::PushStyleColor(ImGuiCol_Button, theme::vec(theme::pal().hot));
        if (ImGui::Button(label, ImVec2(s, s))) {
          panelDock = dock;
          a.settings.set("webBrowser.panelDock", static_cast<double>(panelDock));
          ImGui::CloseCurrentPopup();
        }
        if (sel) ImGui::PopStyleColor();
        const char* names[] = {"Bottom","Top","Left","Right"};
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", i18n::tr(names[dock]));
      };
      // 2x2 grid: (row0,col0)=Top, (row0,col1)=Right, (row1,col0)=Left, (row1,col1)=Bottom
      cell("##d_t","^",1,0); cell("##d_r",">",3,1);
      cell("##d_l","<",2,0); cell("##d_b","v",0,1);
      ImGui::EndPopup();
    }
  }

  void drawBottomPanel(ImVec2 size, bool minimizedOnly) {
    if (!ImGui::BeginChild("##webbottom", size, ImGuiChildFlags_AlwaysUseWindowPadding)) {
      ImGui::EndChild();
      return;
    }

    if (minimizedOnly) {
      drawTopToolsRow(); // draws collapse+dock only when minimized
      ImGui::EndChild();
      return;
    }

    // Scrollable content so wrapped controls remain accessible at any panel size.
    if (ImGui::BeginChild("##webbottom_scroll", ImVec2(0, 0), ImGuiChildFlags_None)) {
      drawTopToolsRow();
      ImGui::Separator();
      drawAudioPlayer();
      ImGui::Separator();
      drawSampleList();
    }
    ImGui::EndChild();

    ImGui::EndChild();
  }

  void drawDockGrip() {
    // Dock panel position (click to choose, or drag toward an edge).
    const bool narrow = ImGui::GetContentRegionAvail().x < 50.0f;
    const char* lbl = narrow ? "D" : i18n::tr("Dock");
    if (ui::TextButton(lbl, false, 0.0f, "Dock panel position (click to choose)")) ImGui::OpenPopup("##docktargets");
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) ImGui::OpenPopup("##docktargets");
    if (ImGui::BeginPopup("##docktargets")) {
      ImGui::TextDisabled("%s", i18n::tr("Dock panel"));
      const float s = 28.0f;
      auto cell = [&](const char* label, int dock, int col) {
        if (col > 0) ImGui::SameLine();
        const bool sel = (panelDock == dock);
        if (sel) ImGui::PushStyleColor(ImGuiCol_Button, theme::vec(theme::pal().hot));
        if (ImGui::Button(label, ImVec2(s, s))) {
          panelDock = dock; a.settings.set("webBrowser.panelDock", static_cast<double>(panelDock)); ImGui::CloseCurrentPopup();
        }
        if (sel) ImGui::PopStyleColor();
        const char* names[] = {"Bottom","Top","Left","Right"};
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", i18n::tr(names[dock]));
      };
      cell("^",1,0); cell(">",3,1);
      cell("<",2,0); cell("v",0,1);
      ImGui::EndPopup();
    }
  }

  bool narrowLayout() const { return (panelDock == 2 || panelDock == 3) && ImGui::GetContentRegionAvail().x < 520.0f; }

  void drawTopToolsRow() {
    const bool side = (panelDock == 2 || panelDock == 3);
    const bool collapsedRight = bottomMinimized && panelDock == 3;
    const ui::Icon collapseIcon = side
        ? (bottomMinimized ? (panelDock == 2 ? ui::Icon::Right : ui::Icon::Left)
                           : (panelDock == 2 ? ui::Icon::Left : ui::Icon::Right))
        : (bottomMinimized ? ui::Icon::ChevronUp : ui::Icon::ChevronDown);

    const bool toggle = ui::IconButton("##webBottomToggle", collapseIcon, false, 22.0f,
                                       bottomMinimized ? i18n::tr("Show browser tools") : i18n::tr("Hide browser tools"));
    if (toggle) { bottomMinimized = !bottomMinimized; a.settings.set("webBrowser.bottomMinimized", bottomMinimized); }
    ImGui::SameLine();
    if (ui::IconButton("##dockright", ui::Icon::Right, panelDock == 3, 22.0f, "Dock panel to right side")) {
      panelDock = (panelDock == 3) ? 0 : 3;
      a.settings.set("webBrowser.panelDock", static_cast<double>(panelDock));
    }

    auto sameLineIfFits = [&](float need) {
      if (collapsedRight) return;
      const float avail = ImGui::GetContentRegionAvail().x;
      if (avail > need) ImGui::SameLine();
    };
    auto btnW = [&](float preferred) -> float {
      const float avail = ImGui::GetContentRegionAvail().x;
      if (collapsedRight) return std::max(40.0f, avail);
      return avail < preferred + 20.0f ? avail : 0.0f;
    };

    if (!collapsedRight) sameLineIfFits(90.0f);
    const web::MusicAnalysisResult analysis = analyzer ? analyzer->getLatest() : web::MusicAnalysisResult{};
    ImGui::TextUnformatted(web::bpmText(analysis.bpm).c_str());
    if (collapsedRight) {
      ImGui::TextColored(theme::vec(theme::pal().textDim), "%s", web::keyName(analysis).c_str());
    } else {
      sameLineIfFits(50.0f);
      ImGui::TextColored(theme::vec(theme::pal().textDim), "%s", web::keyName(analysis).c_str());
    }
    if (!collapsedRight) sameLineIfFits(60.0f);
    drawLevelBar(std::min(1.0f, framePeak));

    if (recording) {
      if (!collapsedRight) sameLineIfFits(70.0f);
      ImGui::TextColored(theme::vec(theme::pal().danger), "%s", i18n::tr("Rec"));
      ImGui::SameLine();
      ImGui::Text("%.1fs", recorder.seconds());
    }

    if (downloader) {
      downloader->poll();
      if (downloader->takeFinished()) {
        library.refresh();
        status = downloader->error().empty() ? downloader->status() : downloader->error();
      }
    }
    const bool busy = downloader && downloader->busy();
    if (!collapsedRight) sameLineIfFits(100.0f);
    ImGui::BeginDisabled(busy || !browserUp());
    if (collapsedRight) {
      if (ui::IconButton("##dl", ui::Icon::Download, false, 22.0f, "Download")) startDownload();
    } else {
      if (ui::PrimaryButton(i18n::tr("Download"), btnW(100.0f), "Download the page's audio into the samples folder")) startDownload();
    }
    ImGui::EndDisabled();
    if (!collapsedRight) sameLineIfFits(80.0f);
    ImGui::BeginDisabled(!browserUp());
    if (recording) {
      if (collapsedRight) {
        if (ui::IconButton("##recstop", ui::Icon::Stop, true, 22.0f, "Stop recording")) stopRecording();
      } else {
        if (ui::DangerButton(i18n::tr("Stop"), true, btnW(70.0f))) stopRecording();
      }
    } else {
      if (collapsedRight) {
        if (ui::IconButton("##rec", ui::Icon::Record, false, 22.0f, "Record")) startRecording();
      } else {
        if (ui::TextButton(i18n::tr("Record"), false, btnW(80.0f))) startRecording();
      }
    }
    ImGui::EndDisabled();
    if (!collapsedRight) sameLineIfFits(70.0f);
    if (ImGui::Checkbox(i18n::tr("Auto"), &recordAuto)) a.settings.set("webBrowser.recordAuto", recordAuto);

    if (!collapsedRight) sameLineIfFits(120.0f);
    const std::string fname = fs::path(activeFolder).filename().string();
    if (collapsedRight) {
      if (ui::IconButton("##folderbtn", ui::Icon::Folder, false, 22.0f, fname.empty() ? "Sample folder" : fname.c_str())) ImGui::OpenPopup("##folderpopup");
      ImGui::SameLine(0, 1);
      ImGui::TextDisabled("%s", "v");
      if (ImGui::BeginPopup("##folderpopup")) {
        for (std::size_t i = 0; i < folders.size(); ++i) {
          ImGui::PushID(static_cast<int>(i));
          const bool selected = folders[i] == activeFolder;
          const std::string label = fs::path(folders[i]).filename().string();
          if (ImGui::Selectable(label.c_str(), selected, ImGuiSelectableFlags_AllowDoubleClick)) {
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
              browserui::revealInFileManager(a, folders[i]);
            } else {
              activeFolder = folders[i];
              saveFolders();
              library.setFolders(foldersPath());
            }
          }
          if (ImGui::IsItemHovered()) ui::Hint(folders[i]);
          ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - 28.0f);
          ImGui::BeginDisabled(folders.size() <= 1);
          if (ImGui::SmallButton("X")) {
            folders.erase(folders.begin() + i);
            if (std::find(folders.begin(), folders.end(), activeFolder) == folders.end() && !folders.empty()) activeFolder = folders.front();
            saveFolders();
            library.setFolders(foldersPath());
            ImGui::PopID();
            ImGui::EndDisabled();
            break;
          }
          ImGui::EndDisabled();
          if (selected) ImGui::SetItemDefaultFocus();
          ImGui::PopID();
        }
        ImGui::Separator();
        if (ImGui::Selectable("+  New folder")) { ImGui::CloseCurrentPopup(); addFolderPending_ = true; }
        ImGui::EndPopup();
      }
    } else {
      const float availW = ImGui::GetContentRegionAvail().x;
      const float folderW = std::max(50.0f, availW - 30.0f);
      ImGui::SetNextItemWidth(std::min(folderW, availW));
      if (ImGui::BeginCombo("##folder", fname.empty() ? activeFolder.c_str() : fname.c_str())) {
        for (std::size_t i = 0; i < folders.size(); ++i) {
          ImGui::PushID(static_cast<int>(i));
          const bool selected = folders[i] == activeFolder;
          const std::string label = fs::path(folders[i]).filename().string();
          if (ImGui::Selectable(label.c_str(), selected, ImGuiSelectableFlags_AllowDoubleClick)) {
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
              browserui::revealInFileManager(a, folders[i]);
            } else {
              activeFolder = folders[i];
              saveFolders();
              library.setFolders(foldersPath());
            }
          }
          if (ImGui::IsItemHovered()) ui::Hint(folders[i]);
          ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - 28.0f);
          ImGui::BeginDisabled(folders.size() <= 1);
          if (ImGui::SmallButton("X")) {
            folders.erase(folders.begin() + i);
            if (std::find(folders.begin(), folders.end(), activeFolder) == folders.end() && !folders.empty()) activeFolder = folders.front();
            saveFolders();
            library.setFolders(foldersPath());
            ImGui::PopID();
            ImGui::EndDisabled();
            break;
          }
          ImGui::EndDisabled();
          if (selected) ImGui::SetItemDefaultFocus();
          ImGui::PopID();
        }
        ImGui::Separator();
        if (ImGui::Selectable("+  New folder")) { ImGui::CloseCurrentPopup(); addFolderPending_ = true; }
        ImGui::EndCombo();
      }
    }
    if (!collapsedRight) sameLineIfFits(28.0f);
    if (ui::IconButton("##refreshlib", ui::Icon::Loop, false, 22.0f, "Refresh samples")) library.refresh();
    if (addFolderPending_) { addFolderPending_ = false; addFolder(); }

    // In collapsed-right mode, keep the dock toggle visible at bottom of column too? it's already at top.
    if (busy) {
      const double progress = downloader->progress();
      if (!collapsedRight) sameLineIfFits(100.0f);
      ImGui::TextColored(theme::vec(theme::pal().textDim), "%s", theme::fitText(downloader->status().c_str(), std::max(40.0f, ImGui::GetContentRegionAvail().x - 10.0f)));
      const float bw = std::max(40.0f, ImGui::GetContentRegionAvail().x);
      ImGui::ProgressBar(static_cast<float>(progress >= 0.0 ? progress : 0.0f), ImVec2(bw, 0.0f));
    } else if (downloader && !downloader->status().empty()) {
      if (!collapsedRight) sameLineIfFits(100.0f);
      ImGui::TextColored(theme::vec(theme::pal().textDim), "%s", theme::fitText(downloader->status().c_str(), std::max(40.0f, ImGui::GetContentRegionAvail().x - 10.0f)));
    }
  }

  void drawCollapsedBottomBar(ImVec2 size) {
    if (!ImGui::BeginChild("##webcollapsed", size, ImGuiChildFlags_None)) { ImGui::EndChild(); return; }
    ImGui::Separator();
    drawTopToolsRow();
    ImGui::EndChild();
  }

  void drawLevelBar(float level) {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetFrameHeight() * 0.5f;
    const float w = std::clamp(ImGui::GetContentRegionAvail().x, 30.0f, 90.0f);
    ImGui::Dummy(ImVec2(w, h));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), theme::pal().surface700);
    dl->AddRectFilled(p, ImVec2(p.x + w * std::clamp(level, 0.0f, 1.0f), p.y + h),
                      level > 0.9f ? theme::pal().danger : theme::pal().meterLow);
  }

  void ensureWaveSample(const std::string& path) {
    if (path.empty()) return;
    if (wavePath == path && waveSample) return;
    std::string err;
    SamplePtr s = loadSample(path, &err);
    if (!s) { status = err.empty() ? std::string("Could not load sample") : err; return; }
    waveSample = std::move(s);
    wavePath = path;
    waveCursor = 0;
    waveSelA = waveSelB = 0;
    waveMarkers.clear();
    waveViewStart = 0.0;
    waveViewLen = 1.0;
    dragMarker = -1;
    waveBpm = 0.0;
    for (const auto& e : library.getEntries()) {
      if (e.file.string() == path && e.bpm > 0.0) { waveBpm = e.bpm; break; }
    }
  }

  int64_t waveFrameAtX(float x, float x0, float w) const {
    if (!waveSample || waveSample->frames() <= 0 || w <= 1.0f) return 0;
    const double t = waveViewStart + (static_cast<double>((x - x0) / w)) * waveViewLen;
    const double f = std::clamp(t, 0.0, 1.0) * static_cast<double>(waveSample->frames() - 1);
    return static_cast<int64_t>(std::llround(f));
  }

  float waveXForFrame(int64_t frame, float x0, float w) const {
    if (!waveSample || waveSample->frames() <= 1) return x0;
    const double t = static_cast<double>(frame) / static_cast<double>(waveSample->frames() - 1);
    const double n = (t - waveViewStart) / std::max(1e-9, waveViewLen);
    return x0 + static_cast<float>(n) * w;
  }

  std::string exportSelectionTemp() {
    if (!waveSample || waveSelA == waveSelB) return {};
    const int64_t a = std::clamp(std::min(waveSelA, waveSelB), (int64_t)0, (int64_t)waveSample->frames());
    const int64_t b = std::clamp(std::max(waveSelA, waveSelB), (int64_t)0, (int64_t)waveSample->frames());
    if (b <= a) return {};
    const uint32_t ch = waveSample->mono() ? 1u : 2u;
    AudioBuffer out(ch, static_cast<size_t>(b - a));
    for (uint32_t c = 0; c < ch; ++c) {
      const float* src = (c == 0 ? waveSample->left.data() : waveSample->right.data());
      float* dst = out.plane(c);
      if (!src || !dst) continue;
      std::memcpy(dst, src + a, static_cast<size_t>(b - a) * sizeof(float));
    }
    const fs::path tmp = fs::temp_directory_path() / "gridline-webbrowser";
    std::error_code ec; fs::create_directories(tmp, ec);
    const fs::path outPath = tmp / (fs::path(wavePath).stem().string() + "_selection.wav");
    std::string err;
    if (!writeWavFile(outPath.string(), out, static_cast<int>(waveSample->sampleRate), 24, {}, &err)) {
      status = err.empty() ? std::string("Could not export selection") : err;
      return {};
    }
    return outPath.string();
  }

  void applyWaveEdit(const std::string& label, int64_t ea, int64_t eb, bool /*keepSelection*/) {
    if (!waveSample) return;
    ea = std::clamp(ea, (int64_t)0, (int64_t)waveSample->frames());
    eb = std::clamp(eb, (int64_t)0, (int64_t)waveSample->frames());
    if (eb < ea) std::swap(ea, eb);
    if (eb <= ea) return;
    const uint32_t ch = waveSample->mono() ? 1u : 2u;
    const size_t keep = static_cast<size_t>(ea) + static_cast<size_t>(waveSample->frames() - eb);
    AudioBuffer out(ch, keep);
    for (uint32_t c = 0; c < ch; ++c) {
      const float* src = (c == 0 ? waveSample->left.data() : waveSample->right.data());
      float* dst = out.plane(c);
      if (!src || !dst) continue;
      if (ea > 0) std::memcpy(dst, src, static_cast<size_t>(ea) * sizeof(float));
      if (eb < (int64_t)waveSample->frames()) std::memcpy(dst + ea, src + eb, static_cast<size_t>(waveSample->frames() - eb) * sizeof(float));
    }
    std::string err;
    if (!writeWavFile(wavePath, out, static_cast<int>(waveSample->sampleRate), 24, {}, &err)) {
      status = err.empty() ? std::string("Could not edit sample") : err;
      return;
    }
    // fix markers
    std::vector<int64_t> nm;
    for (int64_t m : waveMarkers) {
      if (m < ea) nm.push_back(m);
      else if (m > eb) nm.push_back(m - (eb - ea));
    }
    waveMarkers.swap(nm);
    waveCursor = std::clamp(ea, (int64_t)0, (int64_t)out.frames);
    waveSelA = waveSelB = 0;
    waveLoopSelection = false;
    waveDragPath.clear();
    // reload
    SamplePtr ns = loadSample(wavePath, &err);
    if (ns) {
      waveSample = std::move(ns);
      library.refresh();
      status = label;
      // if previewing this file, restart at cursor
      const Sample* playing = a.engine.previewing() ? a.engine.previewSamplePtr() : nullptr;
      if (playing && playing->path == wavePath) {
        a.previewSample(wavePath);
        const double pos = waveSample->frames() > 1 ? double(waveCursor) / double(waveSample->frames() - 1) : 0.0;
        a.engine.seekPreview(pos);
      }
    }
  }

  void trimSilenceFromStart() {
    if (!waveSample) return;
    const size_t frames = waveSample->frames();
    if (frames == 0) return;
    const uint32_t chs = waveSample->mono() ? 1u : 2u;
    const float thr = 0.01f; // -40dB-ish
    size_t first = 0;
    for (size_t i = 0; i < frames; ++i) {
      float v = std::fabs(waveSample->left[i]);
      if (chs > 1) v = std::max(v, std::fabs(waveSample->right[i]));
      if (v > thr) { first = (i > 64 ? i - 64 : 0); break; }
      if (i == frames - 1) return;
    }
    if (first == 0) { status = "No leading silence found"; return; }
    applyWaveEdit("Trimmed silence from start", 0, static_cast<int64_t>(first), false);
  }

  void quantizeSelectionToGrid() {
    if (!waveSample || waveBpm <= 0.0 || waveSelA == waveSelB) return;
    const double sr = waveSample->sampleRate > 0 ? waveSample->sampleRate : 44100.0;
    const double beatFrames = sr * 60.0 / waveBpm;
    const double barFrames = beatFrames * 4.0;
    const double step = (waveGridBars >= 4) ? barFrames : ((waveGridBars == 2) ? beatFrames * 2.0 : beatFrames);
    auto snap = [&](int64_t f) -> int64_t {
      return static_cast<int64_t>(std::llround(std::round((double)f / step) * step));
    };
    int64_t a = std::min(waveSelA, waveSelB);
    int64_t b = std::max(waveSelA, waveSelB);
    a = std::clamp(snap(a), (int64_t)0, (int64_t)waveSample->frames());
    b = std::clamp(snap(b), (int64_t)0, (int64_t)waveSample->frames());
    if (b <= a) b = std::min<int64_t>((int64_t)waveSample->frames(), a + (int64_t)step);
    waveSelA = a; waveSelB = b;
  }

  void drawWaveToolbar() {
    auto sameLineIfFits = [&](float need) { if (ImGui::GetContentRegionAvail().x > need) ImGui::SameLine(); };
    // File name in waveform toolbar (so it's visible while editing).
    const std::string wname = fs::path(wavePath).filename().string();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
    ImGui::TextUnformatted(wname.c_str());
    ImGui::PopTextWrapPos();
    sameLineIfFits(60.0f); ImGui::TextDisabled("|"); sameLineIfFits(30.0f);
    if (ui::IconButton("##waddm", ui::Icon::Plus, false, 22.0f, "Add marker at playhead/cursor")) {
      waveMarkers.push_back(waveCursor);
      std::sort(waveMarkers.begin(), waveMarkers.end());
    }
    sameLineIfFits(30.0f);
    if (ui::IconButton("##wdelm", ui::Icon::Minus, false, 22.0f, "Delete nearest marker")) {
      if (!waveMarkers.empty()) {
        int64_t best = 0; size_t bi = 0; int64_t bd = INT64_MAX;
        for (size_t i = 0; i < waveMarkers.size(); ++i) { int64_t d = std::llabs(waveMarkers[i]-waveCursor); if (d < bd) { bd=d; bi=i; } }
        (void)best; waveMarkers.erase(waveMarkers.begin() + bi);
      }
    }
    sameLineIfFits(30.0f);
    if (ui::IconButton("##wdelsel", ui::Icon::Trash, false, 22.0f, "Delete selection")) {
      if (waveSelA != waveSelB) applyWaveEdit("Deleted selection", std::min(waveSelA,waveSelB), std::max(waveSelA,waveSelB), false);
    }
    sameLineIfFits(100.0f);
    {
      const float aw = ImGui::GetContentRegionAvail().x;
      const float bw = aw < 110.0f ? aw : 0.0f;
      if (ui::TextButton(i18n::tr("Trim silence"), false, bw, "Trim silence from beginning of sample")) trimSilenceFromStart();
    }
    sameLineIfFits(90.0f);
    {
      const float aw = ImGui::GetContentRegionAvail().x;
      const float bw = aw < 100.0f ? aw : 0.0f;
      if (ui::TextButton(i18n::tr("Warp/Grid"), false, bw, "Warping and grid options")) ImGui::OpenPopup("##warpopt");
    }

    if (ImGui::BeginPopup("##warpopt")) {
      ImGui::TextDisabled("%s", i18n::tr("Warp / Grid"));
      ImGui::Checkbox(i18n::tr("Show BPM grid"), &waveGrid);
      ImGui::Checkbox(i18n::tr("Snap selection to grid"), &waveSnap);
      float bpm = static_cast<float>(waveBpm);
      ImGui::SetNextItemWidth(120.0f);
      if (ImGui::InputFloat("BPM", &bpm, 0.1f, 1.0f, "%.2f")) waveBpm = std::clamp((double)bpm, 0.0, 999.0);
      const char* units[] = {"1 beat","2 beats","1 bar (4 beats)"};
      int ui = (waveGridBars >= 4) ? 2 : (waveGridBars == 2 ? 1 : 0);
      ImGui::SetNextItemWidth(140.0f);
      if (ImGui::Combo("Grid", &ui, units, 3)) waveGridBars = (ui == 2 ? 4 : (ui == 1 ? 2 : 1));
      if (ImGui::MenuItem(i18n::tr("Quantize selection to grid"), nullptr, false, waveBpm > 0.0 && waveSelA != waveSelB)) quantizeSelectionToGrid();
      if (ImGui::MenuItem(i18n::tr("Set selection as loop (quantized)"), nullptr, false, waveBpm > 0.0 && waveSelA != waveSelB)) {
        quantizeSelectionToGrid();
        status = "Selection quantized to grid (drag it out as a loop)";
      }
      if (ImGui::MenuItem(i18n::tr("Detect BPM from file"))) {
        if (!wavePath.empty()) {
          const web::MusicAnalysisResult r = web::analyseAudioFile(wavePath);
          if (r.bpm > 0.0) { waveBpm = r.bpm; status = "Detected BPM: " + web::bpmText(waveBpm); }
          else status = "Could not detect BPM";
        }
      }
      ImGui::EndPopup();
    }

    sameLineIfFits(60.0f);
    ImGui::Checkbox("Grid", &waveGrid);
    sameLineIfFits(80.0f);
    ImGui::TextColored(theme::vec(theme::pal().textFaint), "BPM:%s", web::bpmText(waveBpm).c_str());
  }

  void drawAudioPlayer() {
    if (!waveSample) {
      ui::Label(i18n::tr("Select or play a downloaded sample to edit it"));
      return;
    }

    // Player row
    const std::string name = fs::path(wavePath).filename().string();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
    ImGui::TextUnformatted(name.c_str());
    ImGui::PopTextWrapPos();
    const Sample* playing = a.engine.previewing() ? a.engine.previewSamplePtr() : nullptr;
    const bool isPlaying = playing && playing->path == wavePath;
    const bool isPaused = !isPlaying && !pausedPreviewPath.empty() && pausedPreviewPath == wavePath;

    if (isPlaying) {
      if (ui::IconButton("##p_pause", ui::Icon::Pause, true, 24.0f, "Pause")) {
        pausedPreviewPath = wavePath; pausedPreviewPos = (double)std::clamp(a.engine.previewPosition(),0.0f,1.0f); a.stopPreview();
      }
    } else {
      if (ui::IconButton("##p_play", ui::Icon::Play, isPaused, 24.0f, isPaused ? "Resume" : "Play")) {
        if (isPaused) { a.previewSample(wavePath); a.engine.seekPreview(pausedPreviewPos); }
        else { pausedPreviewPath.clear(); pausedPreviewPos=0.0; a.previewSample(wavePath); }
      }
    }
    ImGui::SameLine();
    if (ui::IconButton("##p_stop", ui::Icon::Stop, false, 24.0f, "Stop")) { a.stopPreview(); pausedPreviewPath.clear(); pausedPreviewPos=0.0; }
    if (panelDock == 2 || panelDock == 3) { /* new line for scrub on side dock */ } else { ImGui::SameLine(); }

    const int64_t frames = (int64_t)waveSample->frames();
    double pos = 0.0;
    if (isPlaying) pos = (double)std::clamp(a.engine.previewPosition(),0.0f,1.0f);
    else if (isPaused) pos = pausedPreviewPos;
    else pos = frames > 1 ? (double)waveCursor / (double)(frames-1) : 0.0;
    float pf = (float)pos;
    ImGui::SetNextItemWidth(std::max(80.0f, ImGui::GetContentRegionAvail().x - 90.0f));
    if (ImGui::SliderFloat("##p_scrub", &pf, 0.0f, 1.0f, "")) {
      const double np = std::clamp((double)pf, 0.0, 1.0);
      waveCursor = (int64_t)std::llround(np * (double)std::max<int64_t>(0, frames-1));
      if (isPlaying) a.engine.seekPreview(np);
      else if (isPaused) { pausedPreviewPos = np; a.previewSample(wavePath); a.engine.seekPreview(np); }
    }
    if (ImGui::GetContentRegionAvail().x > 90.0f) ImGui::SameLine();
    const double sec = waveSample->sampleRate > 0 ? (double)frames / waveSample->sampleRate : 0.0;
    const double curSec = pos * sec;
    ImGui::TextDisabled("%d:%02d / %d:%02d", (int)curSec/60, (int)curSec%60, (int)sec/60, (int)sec%60);

    if (ImGui::GetContentRegionAvail().x > 30.0f) ImGui::SameLine();
    if (ui::IconButton("##wexp", waveExpanded ? ui::Icon::ChevronDown : ui::Icon::Right, waveExpanded, 22.0f, waveExpanded ? "Hide waveform" : "Show waveform"))
      waveExpanded = !waveExpanded;

    if (!waveExpanded) return;

    ImGui::Separator();
    drawWaveToolbar();
    drawWaveform();
  }

  void drawWaveform() {
    if (!waveSample || waveSample->frames() <= 0) return;
    const float h = 120.0f;
    const ImVec2 avail = ImVec2(ImGui::GetContentRegionAvail().x, h);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1 = ImVec2(p0.x + avail.x, p0.y + avail.y);
    ImGui::InvisibleButton("##wave", avail);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, p1, theme::pal().surface900);
    dl->PushClipRect(p0, p1, true);

    const int64_t frames = static_cast<int64_t>(waveSample->frames());
    const int64_t visA = std::clamp(static_cast<int64_t>(waveViewStart * frames), (int64_t)0, frames - 1);
    const int64_t visB = std::clamp(static_cast<int64_t>((waveViewStart + waveViewLen) * frames), visA + 1, frames);
    const int64_t visLen = std::max<int64_t>(1, visB - visA);

    // BPM grid (detected tempo)
    if (waveGrid && waveBpm > 0.0 && waveSample->sampleRate > 0) {
      const double sr = waveSample->sampleRate;
      const double beatFrames = sr * 60.0 / waveBpm;
      const int64_t startF = std::clamp((int64_t)std::llround(waveViewStart * frames), (int64_t)0, frames);
      const int64_t endF = std::clamp((int64_t)std::llround((waveViewStart + waveViewLen) * frames), (int64_t)0, frames);
      const double step = beatFrames;
      const int64_t first = (int64_t)std::floor((double)startF / step) * (int64_t)std::llround(step);
      for (double f = (double)first; f <= (double)endF + step; f += step) {
        if (f < 0 || f >= (double)frames) continue;
        const int beatIdx = (int)std::llround(f / beatFrames);
        const bool isBar = (beatIdx % 4) == 0;
        const float gx = waveXForFrame((int64_t)std::llround(f), p0.x, avail.x);
        if (gx < p0.x || gx > p1.x) continue;
        dl->AddLine(ImVec2(gx, p0.y), ImVec2(gx, p1.y), isBar ? (theme::pal().accent & 0x00FFFFFFu) | 0x88000000u : (theme::pal().line & 0x00FFFFFFu) | 0x66000000u, isBar ? 1.5f : 1.0f);
        if (isBar) {
          char b[16]; std::snprintf(b, sizeof(b), "%d", (beatIdx/4) + 1);
          dl->AddText(ImVec2(gx + 2, p0.y + 2), theme::pal().textFaint, b);
        }
      }
    }

    // selection
    if (waveSelA != waveSelB) {
      float sx0 = waveXForFrame(std::min(waveSelA, waveSelB), p0.x, avail.x);
      float sx1 = waveXForFrame(std::max(waveSelA, waveSelB), p0.x, avail.x);
      sx0 = std::clamp(sx0, p0.x, p1.x); sx1 = std::clamp(sx1, p0.x, p1.x);
      dl->AddRectFilled(ImVec2(sx0, p0.y), ImVec2(sx1, p1.y), (theme::pal().accent & 0x00FFFFFFu) | 0x44000000u);
      dl->AddLine(ImVec2(sx0, p0.y), ImVec2(sx0, p1.y), theme::pal().hot, 1.0f);
      dl->AddLine(ImVec2(sx1, p0.y), ImVec2(sx1, p1.y), theme::pal().hot, 1.0f);
    }

    // waveform
    const uint32_t chs = waveSample->mono() ? 1u : 2u;
    const float mid = (p0.y + p1.y) * 0.5f;
    const float amp = (avail.y * 0.45f);
    const int cols = std::max(1, static_cast<int>(avail.x));
    for (int x = 0; x < cols; ++x) {
      const int64_t fa = visA + (int64_t)((double)x / (double)cols * (double)visLen);
      const int64_t fb = visA + (int64_t)((double)(x + 1) / (double)cols * (double)visLen);
      float mn = 1.0f, mx = -1.0f;
      for (int64_t f = fa; f < std::max(fa + 1, fb) && f < frames; f += std::max<int64_t>(1, (fb - fa) / 8)) {
        for (uint32_t c = 0; c < chs; ++c) {
          const float* src = (c == 0 ? waveSample->left.data() : waveSample->right.data());
          const float v = src[static_cast<size_t>(f)];
          mn = std::min(mn, v); mx = std::max(mx, v);
        }
      }
      if (mn > mx) { mn = 0; mx = 0; }
      const float xx = p0.x + (float)x;
      dl->AddLine(ImVec2(xx, mid - mx * amp), ImVec2(xx, mid - mn * amp), theme::pal().textDim, 1.0f);
    }
    dl->AddLine(ImVec2(p0.x, mid), ImVec2(p1.x, mid), theme::pal().line, 1.0f);

    // markers
    for (size_t i = 0; i < waveMarkers.size(); ++i) {
      const float mx = waveXForFrame(waveMarkers[i], p0.x, avail.x);
      if (mx < p0.x - 2 || mx > p1.x + 2) continue;
      dl->AddLine(ImVec2(mx, p0.y), ImVec2(mx, p1.y), theme::pal().hot, 1.0f);
      dl->AddTriangleFilled(ImVec2(mx - 4, p0.y), ImVec2(mx + 4, p0.y), ImVec2(mx, p0.y + 6), theme::pal().hot);
    }

    // playhead
    const Sample* playing = a.engine.previewing() ? a.engine.previewSamplePtr() : nullptr;
    const bool isPlaying = playing && playing->path == wavePath;
    int64_t ph = waveCursor;
    if (isPlaying) ph = std::clamp((int64_t)std::llround((double)a.engine.previewPosition() * (double)(frames - 1)), (int64_t)0, frames - 1);
    const float px = waveXForFrame(ph, p0.x, avail.x);
    if (px >= p0.x && px <= p1.x) dl->AddLine(ImVec2(px, p0.y), ImVec2(px, p1.y), theme::pal().playhead, 1.5f);

    dl->PopClipRect();
    dl->AddRect(p0, p1, theme::pal().line);

    // interaction
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const bool inSel = (waveSelA != waveSelB) && mouse.x >= std::min(waveXForFrame(std::min(waveSelA,waveSelB), p0.x, avail.x), waveXForFrame(std::max(waveSelA,waveSelB), p0.x, avail.x)) && mouse.x <= std::max(waveXForFrame(std::min(waveSelA,waveSelB), p0.x, avail.x), waveXForFrame(std::max(waveSelA,waveSelB), p0.x, avail.x));
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      // marker hit?
      dragMarker = -1;
      for (size_t i = 0; i < waveMarkers.size(); ++i) {
        const float mx = waveXForFrame(waveMarkers[i], p0.x, avail.x);
        if (std::fabs(mouse.x - mx) < 6.0f && std::fabs(mouse.y - p0.y) < 12.0f) { dragMarker = (int)i; break; }
      }
      if (dragMarker < 0) {
        // If clicking inside selection, don't start a new selection (allow drag-out). Otherwise start selection.
        if (inSel) {
          waveSelecting = false;
        } else {
          auto snapF = [&](int64_t f)->int64_t {
            if (!waveSnap || waveBpm <= 0.0 || waveSample->sampleRate <= 0) return f;
            const double step = (waveSample->sampleRate * 60.0 / waveBpm) * (waveGridBars >= 4 ? 4.0 : (waveGridBars==2?2.0:1.0));
            return std::clamp((int64_t)std::llround(std::round((double)f / step) * step), (int64_t)0, (int64_t)waveSample->frames());
          };
          waveSelecting = true;
          waveSelA = waveSelB = snapF(waveFrameAtX(mouse.x, p0.x, avail.x));
          waveCursor = waveSelA;
        }
      }
    }
    if (active && dragMarker >= 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      waveMarkers[(size_t)dragMarker] = waveFrameAtX(mouse.x, p0.x, avail.x);
    }
    if (active && waveSelecting && dragMarker < 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      int64_t f = waveFrameAtX(mouse.x, p0.x, avail.x);
      if (waveSnap && waveBpm > 0.0 && waveSample->sampleRate > 0) {
        const double step = (waveSample->sampleRate * 60.0 / waveBpm) * (waveGridBars >= 4 ? 4.0 : (waveGridBars==2?2.0:1.0));
        f = std::clamp((int64_t)std::llround(std::round((double)f / step) * step), (int64_t)0, (int64_t)waveSample->frames());
      }
      waveSelB = f;
      waveCursor = waveSelB;
    }
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
      if (waveSelecting && std::llabs(waveSelB - waveSelA) < 3) {
        // click -> seek
        waveSelA = waveSelB = 0;
        waveLoopSelection = false;
        const double pos = frames > 1 ? double(waveCursor) / double(frames - 1) : 0.0;
        if (isPlaying) a.engine.seekPreview(pos);
        else if (!pausedPreviewPath.empty() && pausedPreviewPath == wavePath) { pausedPreviewPos = pos; a.previewSample(wavePath); a.engine.seekPreview(pausedPreviewPos); }
        else { ensureWaveSample(wavePath); a.previewSample(wavePath); a.engine.seekPreview(pos); }
      } else if (waveSelecting && std::llabs(waveSelB - waveSelA) >= 3) {
        // Selection made: move playhead to start and play/loop the selection.
        const int64_t sa = std::min(waveSelA, waveSelB);
        const int64_t sb = std::max(waveSelA, waveSelB);
        waveSelA = sa; waveSelB = sb;
        waveCursor = sa;
        waveLoopSelection = true;
        const double pos = frames > 1 ? double(sa) / double(frames - 1) : 0.0;
        ensureWaveSample(wavePath);
        a.previewSample(wavePath);
        a.engine.seekPreview(pos);
        pausedPreviewPath.clear();
        pausedPreviewPos = 0.0;
      }
      if (dragMarker >= 0) { /* marker moved */ }
      waveSelecting = false;
      dragMarker = -1;
    }

    // Drag source: when a selection exists, drag exports the selected audio as a file.
    if (waveSelA != waveSelB && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
      std::string payloadPath = wavePath;
      std::string label = fs::path(wavePath).filename().string() + " (selection)";
      waveDragPath = exportSelectionTemp();
      if (!waveDragPath.empty()) payloadPath = waveDragPath;
      ImGui::SetDragDropPayload(isAudioPath(payloadPath) ? "GL_FILE" : "GL_ITEM", payloadPath.data(), payloadPath.size());
      ImGui::TextUnformatted(label.c_str());
      ImGui::EndDragDropSource();
    }

    // context menu
    if (ImGui::BeginPopupContextItem("##wavectx")) {
      const int64_t at = waveFrameAtX(mouse.x, p0.x, avail.x);
      if (ImGui::MenuItem(i18n::tr("Add marker here"))) waveMarkers.push_back(at);
      if (ImGui::MenuItem(i18n::tr("Clear selection"), nullptr, false, waveSelA != waveSelB)) { waveSelA = waveSelB = 0; waveLoopSelection = false; }
      ImGui::Separator();
      const bool hasSel = waveSelA != waveSelB;
      if (ImGui::MenuItem(i18n::tr("Crop to selection"), nullptr, false, hasSel)) {
        const int64_t ca = std::min(waveSelA, waveSelB);
        const int64_t cb = std::max(waveSelA, waveSelB);
        if (waveSample && cb > ca) {
          const uint32_t ch = waveSample->mono() ? 1u : 2u;
          AudioBuffer out(ch, static_cast<size_t>(cb - ca));
          for (uint32_t c = 0; c < ch; ++c) {
            const float* src = (c == 0 ? waveSample->left.data() : waveSample->right.data());
            float* dst = out.plane(c);
            if (!src || !dst) continue;
            std::memcpy(dst, src + ca, static_cast<size_t>(cb - ca) * sizeof(float));
          }
          std::string err;
          if (writeWavFile(wavePath, out, static_cast<int>(waveSample->sampleRate), 24, {}, &err)) {
            waveMarkers.clear(); waveSelA = waveSelB = 0; waveLoopSelection = false; waveCursor = 0;
            SamplePtr ns = loadSample(wavePath, &err); if (ns) waveSample = std::move(ns);
            library.refresh(); status = "Cropped to selection";
          } else status = err;
        }
      }
      if (ImGui::MenuItem(i18n::tr("Delete selection"), nullptr, false, hasSel)) {
        applyWaveEdit("Deleted selection", std::min(waveSelA,waveSelB), std::max(waveSelA,waveSelB), false);
      }
      ImGui::Separator();
      if (ImGui::MenuItem(i18n::tr("Edit in Loupe"))) packs::openFileInLoupe(a, wavePath);
      ImGui::EndPopup();
    }

    // small help / info
    ImGui::TextColored(theme::vec(theme::pal().textFaint), "%s", i18n::tr("Click to seek. Drag to select. Drag selection out. Right-click for edits/markers."));
  }

  void drawSampleList() {
    const std::vector<web::SampleEntry> entries = library.getEntries();
    if (entries.empty()) {
      ui::Label(i18n::tr("Downloaded and recorded samples appear here"));
      return;
    }

    const Sample* playing = a.engine.previewing() ? a.engine.previewSamplePtr() : nullptr;
    if (playing != nullptr && !pausedPreviewPath.empty() && playing->path != pausedPreviewPath) {
      pausedPreviewPath.clear();
      pausedPreviewPos = 0.0;
    }

    // Draw samples directly (outer panel scrolls) so wrapped tool controls remain visible.
    int deleteIndex = -1;
    for (std::size_t i = 0; i < entries.size(); ++i) {
      const web::SampleEntry& entry = entries[i];
      ImGui::PushID(static_cast<int>(i));

      const std::string ps = entry.file.string();
      const bool isPlaying = playing != nullptr && playing->path == ps;
      const bool isPaused = !isPlaying && !pausedPreviewPath.empty() && pausedPreviewPath == ps;
      const bool isActive = (ps == wavePath);

      // Single click: load into player panel and play.
      std::string row = entry.title.empty() ? fs::path(entry.file).filename().string() : entry.title;
      if (ImGui::Selectable(row.c_str(), isActive || isPlaying || isPaused, ImGuiSelectableFlags_AllowDoubleClick)) {
        ensureWaveSample(ps);
        pausedPreviewPath.clear();
        pausedPreviewPos = 0.0;
        a.previewSample(ps);
      }
      // Drag audio out / into Gridline.
      if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
        ImGui::SetDragDropPayload(isAudioPath(ps) ? "GL_FILE" : "GL_ITEM", ps.data(), ps.size());
        ImGui::TextUnformatted(row.c_str());
        ImGui::EndDragDropSource();
      }
      // Context menu.
      if (ImGui::BeginPopupContextItem("##sctx")) {
        if (ImGui::MenuItem(i18n::tr("Play"))) { ensureWaveSample(ps); pausedPreviewPath.clear(); pausedPreviewPos=0.0; a.previewSample(ps); }
        if (ImGui::MenuItem(i18n::tr("Stop"))) { pausedPreviewPath.clear(); pausedPreviewPos=0.0; a.stopPreview(); }
        ImGui::Separator();
        if (ImGui::MenuItem(i18n::tr("Add to playlist as audio clip"))) {
          browserui::DropPlace pl;
          pl.tick = a.engine.position() > 0 ? static_cast<Tick>(a.engine.position()) : 0;
          browserui::performDrop(a, ps, browse::DropTarget::Playlist, pl);
        }
        if (ImGui::BeginMenu(i18n::tr("Open in"))) {
          if (ImGui::MenuItem(i18n::tr("New Sampler channel"))) browserui::performDrop(a, ps, browse::DropTarget::Rack, {});
          if (ImGui::MenuItem(i18n::tr("New Seltmann channel"))) a.openChannelWindow(a.addInstrument("gl.seltmann", ps));
          if (ImGui::MenuItem(i18n::tr("New Slicer channel"))) a.openChannelWindow(a.addInstrument("gl.slicer", ps));
          if (ImGui::MenuItem(i18n::tr("New Granular channel"))) a.openChannelWindow(a.addInstrument("gl.granular", ps));

          bool anyCh = false;
          for (const auto& ch : a.doc.song().channels) {
            const PluginInfo* pi = findPlugin(ch.plugin.type);
            const bool takes = pi && (pi->usesSample || xdrop::sampleSlot(ch.plugin.type) != xdrop::SampleSlot::None);
            if (!takes) continue;
            if (!anyCh) { ImGui::Separator(); ImGui::TextDisabled("%s", i18n::tr("Channels")); anyCh = true; }
            ImGui::PushID(static_cast<int>(ch.id));
            std::string label = ch.name.empty() ? (pi ? pi->name : ch.plugin.type) : ch.name;
            if (ch.id == a.selChannel) label += "  (" + std::string(i18n::tr("selected")) + ")";
            if (ImGui::MenuItem(label.c_str())) { browserui::DropPlace pl; pl.channel = ch.id; browserui::performDrop(a, ps, browse::DropTarget::Rack, pl); }
            ImGui::PopID();
          }

          const auto targets = samplePluginWindowTargets();
          if (!targets.empty()) {
            ImGui::Separator(); ImGui::TextDisabled("%s", i18n::tr("Plugin windows"));
            for (const auto& t : targets) {
              ImGui::PushID(static_cast<int>(t.target.key()));
              if (ImGui::MenuItem(t.name.c_str())) {
                browserui::DropPlace pl; pl.owner = t.target.owner; pl.pluginSlot = t.target.slot;
                browserui::performDrop(a, ps, browse::DropTarget::PluginWindow, pl);
              }
              ImGui::PopID();
            }
          }
          ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem(i18n::tr("Reveal in file browser"))) browserui::revealInFileManager(a, ps);
        if (ImGui::MenuItem(i18n::tr("Move to the trash"))) deleteIndex = static_cast<int>(i);
        ImGui::EndPopup();
      }

      // Compact metadata (wraps when narrow).
      std::string meta;
      if (!entry.artist.empty()) meta += entry.artist;
      if (entry.bpm > 0.0) { if (!meta.empty()) meta += " · "; meta += web::bpmText(entry.bpm); }
      if (!entry.keyName.empty()) { if (!meta.empty()) meta += " · "; meta += entry.keyName; }
      const std::string fn = fs::path(entry.file).filename().string();
      if (meta.empty() || meta != fn) { if (!meta.empty()) meta += " · "; meta += fn; }
      ImGui::Indent(8.0f);
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
      ImGui::TextColored(theme::vec(theme::pal().textFaint), "%s", meta.c_str());
      ImGui::PopTextWrapPos();
      ImGui::Unindent(8.0f);

      ImGui::PopID();
    }
    if (deleteIndex >= 0) {
      const web::SampleEntry& entry = entries[static_cast<std::size_t>(deleteIndex)];
      const std::string ps = entry.file.string();
      if ((playing != nullptr && playing->path == ps) || pausedPreviewPath == ps) {
        a.stopPreview();
        pausedPreviewPath.clear();
        pausedPreviewPos = 0.0;
      }
      if (wavePath == ps) { waveSample.reset(); wavePath.clear(); waveMarkers.clear(); waveSelA = waveSelB = 0; waveLoopSelection = false; }
      fileops::moveToTrash(entry.file.string());
      fileops::moveToTrash(web::SampleLibrary::sidecarFor(entry.file).string());
      library.refresh();
    }
  }

  void navigateNow(const std::string& url) {
    if (!host) return;
    const std::string normalised = normaliseUrl(url);
    if (normalised.empty()) return;
    host->navigate(normalised);
    std::snprintf(urlText, sizeof(urlText), "%s", normalised.c_str());
    pageWantsKeys = true;
    focusInputNext = true;
  }

  bool isBookmarked(const std::string& url) const {
    if (url.empty()) return false;
    for (const auto& bookmark : bookmarks)
      if (bookmark.url == url) return true;
    return false;
  }

  void toggleBookmark() {
    const std::string url = host ? host->getUrl() : std::string();
    if (url.empty()) return;

    for (auto it = bookmarks.begin(); it != bookmarks.end(); ++it) {
      if (it->url == url) {
        bookmarks.erase(it);
        saveBookmarks();
        return;
      }
    }

    std::string title = host ? host->getTitle() : std::string();
    if (title.empty()) title = hostOf(url);
    bookmarks.push_back({url, title});
    saveBookmarks();
  }

  void addFolder() {
    a.fileDialog = {};
    a.fileDialog.open = true;
    a.fileDialog.save = false;
    a.fileDialog.title = i18n::N_("Add a samples folder");
    const char* home = platform::homeEnv();
    a.fileDialog.dir = home ? home : ".";
    a.fileDialog.exts = {"/"};  // folder mode
    a.fileDialog.onOk = [this](const std::string& path) {
      if (std::find(folders.begin(), folders.end(), path) == folders.end()) folders.push_back(path);
      activeFolder = path;
      saveFolders();
      library.setFolders(foldersPath());
    };
  }

  void removeFolder() {
    const auto it = std::find(folders.begin(), folders.end(), activeFolder);
    if (it == folders.end() || folders.size() <= 1) return;
    folders.erase(it);
    activeFolder = folders.front();
    saveFolders();
    library.setFolders(foldersPath());
  }

  std::string downloadUrl() const {
    if (!host) return {};
    const char* clipboard = ImGui::GetClipboardText();
    return web::chooseDownloadUrl(host->getUrl(), clipboard ? clipboard : "", host->getMediaUrl(),
                                  host->isMediaUrlAuthoritative());
  }

  void startDownload() {
    if (!downloader) downloader = std::make_unique<web::SampleDownloader>();
    std::error_code ec;
    fs::create_directories(activeFolderPath(), ec);
    downloader->start(downloadUrl(), activeFolderPath(), host ? host->getTitle() : std::string());
    status.clear();
  }

  void startRecording() {
    if (recording || !a.webAudio->captureRing()) return;
    std::error_code ec;
    fs::create_directories(activeFolderPath(), ec);

    std::string title = host ? host->getTitle() : std::string();
    if (title.empty() && host) title = hostOf(host->getUrl());
    if (title.empty()) title = "Recording";
    const std::string path = urlimport::uniquePath(activeFolder, urlimport::safeFileName(title + " (recording)"), ".wav");

    if (!recorder.start(path, a.engine.sampleRate(), *a.webAudio->captureRing())) {
      status = "Could not start the recording";
      return;
    }
    a.webAudio->setRecording(true);
    recording = true;
  }

  void stopRecording() {
    if (!recording) return;
    recording = false;
    a.webAudio->setRecording(false);
    recorder.stop();

    const std::string path = recorder.path();
    web::SampleEntry entry;
    entry.file = fs::u8path(path);
    entry.title = entry.file.stem().string();
    entry.sourceUrl = host ? host->getUrl() : std::string();
    const web::MusicAnalysisResult analysis = web::analyseAudioFile(path);
    if (analysis.bpm > 0.0) entry.bpm = analysis.bpm;
    if (analysis.keyRoot >= 0) entry.keyName = web::keyName(analysis);
    entry.analysed = true;
    entry.analysisVersion = 2;
    web::SampleLibrary::writeSidecar(entry);
    library.refresh();
    status = "Recorded: " + entry.title;
  }

  void pumpJobs() {
    collectStartResult();
    pollKeyReleases();
    pollClipboardShortcuts();

    if (recorder.recording()) {
      recorder.pump();
      if (!recorder.recording()) {  // the ten minutes ran out
        recording = false;
        a.webAudio->setRecording(false);
        library.refresh();
      }
    }

    // Loop selection playback in waveform.
    if (waveLoopSelection && waveSelA != waveSelB && waveSample && !wavePath.empty()) {
      const Sample* playing = a.engine.previewing() ? a.engine.previewSamplePtr() : nullptr;
      if (playing && playing->path == wavePath) {
        const int64_t frames = (int64_t)waveSample->frames();
        if (frames > 1) {
          const int64_t ph = (int64_t)std::llround((double)a.engine.previewPosition() * (double)(frames - 1));
          const int64_t sa = std::min(waveSelA, waveSelB);
          const int64_t sb = std::max(waveSelA, waveSelB);
          if (ph >= sb - 1 || ph < sa) {
            const double pos = (double)sa / (double)(frames - 1);
            a.engine.seekPreview(pos);
          }
        }
      }
    }

    if (recordAuto && !recording && browserUp() && framePeak > 0.02f) startRecording();
  }

  // --------------------------------------------------------------- members --

  App& a;

  std::unique_ptr<web::WebBrowserHost> host;
  std::unique_ptr<web::RealtimeAnalyzer> analyzer;
  web::SampleLibrary library;
  std::unique_ptr<web::SampleDownloader> downloader;
  web::SampleRecorder recorder;

  std::string startUrl;
  std::string lastUrl;
  std::string status;

  std::vector<Bookmark> bookmarks;
  std::vector<std::string> folders;
  std::string activeFolder;

  std::vector<web::WebBrowserHost::Tab> tabs;
  int activeTab = 0;
  std::uint32_t tabsGeneration = 0;

  char urlText[2048] = {};
  bool urlEditing = false;

  float bottomHeight = 200.0f;
  bool bottomMinimized = false;
  int panelDock = 0; // 0=bottom, 1=top, 2=left, 3=right
  float framePeak = 0.0f;

  // Sample preview pause (browser-only).
  std::string pausedPreviewPath;
  double pausedPreviewPos = 0.0;

  // Waveform view / selection / markers for the selected browser sample.
  SamplePtr waveSample;
  std::string wavePath;
  int64_t waveCursor = 0;
  int64_t waveSelA = 0, waveSelB = 0;
  bool waveSelecting = false;
  std::vector<int64_t> waveMarkers;
  int dragMarker = -1;
  double waveViewStart = 0.0; // normalized
  double waveViewLen = 1.0;   // normalized
  bool waveDragArmed = false;
  std::string waveDragPath;
  bool waveDragSelection = false;
  bool waveExpanded = true;
  double waveBpm = 0.0;      // detected BPM for grid
  bool waveGrid = true;
  int waveGridBars = 4;       // snap unit in beats? 4=bar
  bool waveSnap = true;
  bool waveLoopSelection = false;
  bool addFolderPending_ = false;

  // Page view.
  unsigned int texture = 0;
  std::uint64_t textureEpoch = 0;
  int textureWidth = 0, textureHeight = 0;
  std::uint32_t lastSequence = 0;
  int viewWidth = 0, viewHeight = 0;
  double viewScale = 1.0;
  int sentWidth = 0, sentHeight = 0;
  double sentScale = 0.0;
  double lastSizeSend = -1.0;
  float lastMouseX = -1.0f, lastMouseY = -1.0f;
  int heldButtons = 0, lastHeldButtons = 0;
  int lastButton = -1;
  bool wasHovered = false;

  // Page keyboard.
  char keyBuffer[64] = {};
  bool pageWantsKeys = false;
  bool pageKeysActive = false;
  int focusInputFrames = 0;
  bool focusInputNext = false;
  std::vector<std::pair<ImGuiKey, int>> heldKeys;

  // Recording.
  bool recording = false;
  bool recordAuto = false;

  bool starting = false;
  std::thread startThread;
  std::mutex startMutex;
  std::unique_ptr<web::WebBrowserHost> pendingHost;
  std::unique_ptr<web::RealtimeAnalyzer> pendingAnalyzer;
  bool startReady = false;
  std::string startError;
};

// ---------------------------------------------------------------------------
// Panel and the part entry
// ---------------------------------------------------------------------------

Panel::Panel(App& a) : impl_(std::make_unique<Impl>(a)) {}
Panel::~Panel() = default;
void Panel::draw() { impl_->draw(); }
void Panel::pump() { impl_->pumpJobs(); }
void Panel::close() { impl_->stopBrowser(); }

void draw(App& a) {
  if (!a.webBrowser) a.webBrowser = std::make_unique<Panel>(a);
  a.webBrowser->draw();
}

void pump(App& a) {
  bool open = false;
  if (bool* flag = layoutui::windowOpenFlag(a, kWindow)) open = *flag;

  // Start only when opened; fully shut down when closed.
  if (open) {
    if (!a.webBrowser) a.webBrowser = std::make_unique<Panel>(a);
    if (a.webAudio) a.webAudio->setMuted(false);
    a.webBrowser->pump();
  } else {
    if (a.webBrowser) {
      a.webBrowser->close();
      a.webBrowser.reset();
    }
    if (a.webAudio) a.webAudio->setMuted(true);
  }
}

}  // namespace gl::webbrowserui
