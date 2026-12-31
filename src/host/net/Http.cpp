// Gridline - J-89: HTTPS requests for the update check (see Http.h).
// Windows: WinHTTP. Linux / BSD: the curl or wget program. macOS: HttpMac.mm.
#include "Http.h"
#include "../../core/ThreadName.h"
#include "GridlineVersion.h"
#include <cctype>
#include <cstdio>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>
#include "../../core/Platform.h"
#include "../../core/Settings.h"
#include "../ui/QuietWindows.h"

#if defined(_WIN32)
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <winhttp.h>
#elif !defined(__APPLE__)
#include <unistd.h>
#endif

namespace gl::http {

namespace fs = std::filesystem;

namespace detail {
bool loopbackTest(const std::string& url) {
  const char* t = std::getenv("GRIDLINE_UPDATE_TEST_SERVER");
  if (!t || std::strncmp(t, "http://127.0.0.1:", 17) != 0) return false;
  const std::string base = std::string(t) + "/";
  return url.rfind(base, 0) == 0;
}
bool httpsOnly(const std::string& url) { return url.rfind("https://", 0) == 0 || loopbackTest(url); }
namespace {
std::mutex gQuietRevealMu;
std::string gQuietRevealPath;
}  // namespace
void recordQuietReveal(const std::string& path) {
  std::lock_guard<std::mutex> lk(gQuietRevealMu);
  gQuietRevealPath = path;
}
int retryAfterSeconds(const std::string& value) {
  size_t a = 0, b = value.size();
  while (a < b && (value[a] == ' ' || value[a] == '\t')) ++a;
  while (b > a && (value[b - 1] == ' ' || value[b - 1] == '\t' || value[b - 1] == '\r' || value[b - 1] == '\n')) --b;
  if (a == b) return -1;
  bool digits = true;
  for (size_t i = a; i < b; ++i) digits = digits && std::isdigit(static_cast<unsigned char>(value[i]));
  if (digits) return b - a > 6 ? 999999 : std::atoi(value.substr(a, b - a).c_str());
  // An HTTP date ("Wed, 21 Oct 2026 07:28:00 GMT"): not worth a clock comparison here, a minute.
  return value.find(',') != std::string::npos || value.find("GMT") != std::string::npos ? 60 : -1;
}
}  // namespace detail

update::CondFetcher condFetcher() {
  return [](const std::string& url, const std::string& etag, int timeoutSeconds) { return getConditional(url, etag, timeoutSeconds); };
}

std::string lastQuietReveal(bool clear) {
  std::lock_guard<std::mutex> lk(detail::gQuietRevealMu);
  std::string out = detail::gQuietRevealPath;
  if (clear) detail::gQuietRevealPath.clear();
  return out;
}

int checkCommand(bool beta) {
  update::CheckResult r;
  r.current = GRIDLINE_VERSION;
  if (update::disabledByEnvironment()) {
    r.status = update::Status::Disabled;
  } else {
    Settings st;
    st.load(Settings::defaultPath());
    r = update::check(fetcher(), GRIDLINE_VERSION, beta || st.getBool("update.beta"));
  }
  std::printf("%s\n", update::describe(r).c_str());
  if (r.status == update::Status::Available) {
    if (const update::Asset* a = update::pickAsset(r.release, update::currentTarget())) std::printf("Download: %s\n", a->url.c_str());
    const std::string notes = update::notesExcerpt(r.release.body, 600);
    if (!notes.empty()) std::printf("\n%s\n", notes.c_str());
  }
  std::fflush(stdout);
  switch (r.status) {
    case update::Status::Available: return 2;
    case update::Status::UpToDate:
    case update::Status::NoRelease:
    case update::Status::Disabled: return 0;
    default: return 1;
  }
}

update::Fetcher fetcher() {
  return [](const std::string& url) { return get(url); };
}

suite::download::RangeFetcher rangeFetcher() {
  return [](const std::string& url, uint64_t offset, uint64_t length) { return getRange(url, offset, length); };
}

namespace detail {
bool parseContentRange(const std::string& value, uint64_t& first, uint64_t& total) {
  const size_t b = value.find("bytes ");
  if (b == std::string::npos) return false;
  const char* p = value.c_str() + b + 6;
  char* end = nullptr;
  const unsigned long long a = std::strtoull(p, &end, 10);
  if (end == p || *end != '-') return false;
  const char* slash = std::strchr(end, '/');
  if (!slash) return false;
  first = a;
  total = slash[1] == '*' ? 0 : std::strtoull(slash + 1, nullptr, 10);
  return true;
}
}  // namespace detail

update::Downloader downloader() {
  return [](const std::string& url, const std::string& path, const std::function<void(int64_t, int64_t)>& progress,
            const std::atomic<bool>* cancel, std::string* err) { return download(url, path, progress, cancel, err); };
}

#if defined(_WIN32)

namespace {

std::wstring widen(const std::string& s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

std::string narrow(const std::wstring& w) {
  if (w.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

struct Handle {
  HINTERNET h = nullptr;
  ~Handle() {
    if (h) WinHttpCloseHandle(h);
  }
};

bool offlineError(DWORD e) {
  return e == ERROR_WINHTTP_NAME_NOT_RESOLVED || e == ERROR_WINHTTP_CANNOT_CONNECT || e == ERROR_WINHTTP_TIMEOUT ||
         e == ERROR_WINHTTP_CONNECTION_ERROR;
}

// One GET; the body goes to `sink` (false = stop). Status in `status`. `extra`: more request
// headers ("Name: value\r\n" each); `etag` receives the answer's ETag.
bool request(const std::string& url, int timeoutMs, bool api, const std::function<bool(const char*, size_t, int64_t)>& sink, int& status,
             std::string& err, bool& offline, const std::string& extra = std::string(), std::string* etag = nullptr,
             int* retryAfter = nullptr, std::string* contentRange = nullptr) {
  status = 0;
  offline = false;
  if (!detail::httpsOnly(url)) {
    err = "not an https:// address";
    return false;
  }
  std::wstring wurl = widen(url);
  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof uc;
  wchar_t host[256] = {}, path[2048] = {};
  uc.lpszHostName = host;
  uc.dwHostNameLength = 255;
  uc.lpszUrlPath = path;
  uc.dwUrlPathLength = 2047;
  wchar_t query[2048] = {};  // the URL's "?..." part; `extra` (the parameter) is request headers
  uc.lpszExtraInfo = query;
  uc.dwExtraInfoLength = 2047;
  const bool plain = detail::loopbackTest(url);  // tests' own local server only
  if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc) || (uc.nScheme != INTERNET_SCHEME_HTTPS && !(plain && uc.nScheme == INTERNET_SCHEME_HTTP))) {
    err = "invalid address";
    return false;
  }
  const std::wstring ua = widen(update::userAgent());
  Handle session, connection, req;
  session.h = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session.h) session.h = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session.h) {
    err = "WinHTTP is not available";
    return false;
  }
  WinHttpSetTimeouts(session.h, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
  connection.h = WinHttpConnect(session.h, host, uc.nPort, 0);
  const std::wstring object = std::wstring(path) + query;
  if (connection.h)
    req.h = WinHttpOpenRequest(connection.h, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                               uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
  if (!req.h) {
    offline = offlineError(GetLastError());
    err = "could not open the connection";
    return false;
  }
  DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;  // redirects stay on HTTPS
  WinHttpSetOption(req.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof policy);
  const std::wstring headerText =
      widen((api ? std::string("Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n") : std::string()) + extra);
  if (!WinHttpSendRequest(req.h, headerText.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headerText.c_str(),
                          headerText.empty() ? 0 : static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
      !WinHttpReceiveResponse(req.h, nullptr)) {
    const DWORD e = GetLastError();
    offline = offlineError(e);
    err = offline ? "no connection" : "request failed (WinHTTP error " + std::to_string(e) + ")";
    return false;
  }
  DWORD code = 0, len = sizeof code;
  WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len,
                      WINHTTP_NO_HEADER_INDEX);
  status = static_cast<int>(code);
  if (etag) {
    wchar_t tag[512] = {};
    DWORD tagLen = sizeof tag;
    if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_ETAG, WINHTTP_HEADER_NAME_BY_INDEX, tag, &tagLen, WINHTTP_NO_HEADER_INDEX)) *etag = narrow(tag);
  }
  if (retryAfter) {
    wchar_t wait[128] = {};
    DWORD waitLen = sizeof wait;
    if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_RETRY_AFTER, WINHTTP_HEADER_NAME_BY_INDEX, wait, &waitLen, WINHTTP_NO_HEADER_INDEX))
      *retryAfter = detail::retryAfterSeconds(narrow(wait));
  }
  if (contentRange) {
    wchar_t part[128] = {};
    DWORD partLen = sizeof part;
    if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_CONTENT_RANGE, WINHTTP_HEADER_NAME_BY_INDEX, part, &partLen, WINHTTP_NO_HEADER_INDEX))
      *contentRange = narrow(part);
  }
  int64_t total = -1;
  DWORD clen = 0;
  len = sizeof clen;
  if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &clen, &len,
                          WINHTTP_NO_HEADER_INDEX))
    total = static_cast<int64_t>(clen);
  std::string buf(64 * 1024, '\0');
  for (;;) {
    DWORD avail = 0;
    if (!WinHttpQueryDataAvailable(req.h, &avail)) {
      const DWORD e = GetLastError();
      offline = offlineError(e);
      err = "the connection broke off";
      return false;
    }
    if (avail == 0) break;
    DWORD got = 0;
    if (!WinHttpReadData(req.h, buf.data(), std::min<DWORD>(avail, static_cast<DWORD>(buf.size())), &got)) {
      err = "the connection broke off";
      return false;
    }
    if (got == 0) break;
    if (!sink(buf.data(), got, total)) {
      err = "cancelled";
      return false;
    }
  }
  return true;
}

}  // namespace

update::HttpResult getConditional(const std::string& url, const std::string& etag, int timeoutSeconds) {
  update::HttpResult r;
  std::string body;
  const bool ok = request(url, timeoutSeconds * 1000, true,
                          [&body](const char* p, size_t n, int64_t) {
                            if (body.size() + n > (20u << 20)) return false;  // far beyond any release list
                            body.append(p, n);
                            return true;
                          },
                          r.status, r.error, r.offline, etag.empty() ? std::string() : "If-None-Match: " + etag + "\r\n", &r.etag);
  if (ok) r.body = std::move(body);
  else r.status = 0;  // the error says what went wrong
  return r;
}

update::HttpResult getPage(const std::string& url, int timeoutSeconds) {
  update::HttpResult r;
  std::string body;
  const bool ok = request(url, timeoutSeconds * 1000, false,
                          [&body](const char* p, size_t n, int64_t) {
                            if (body.size() + n > (8u << 20)) return false;  // far beyond any song page
                            body.append(p, n);
                            return true;
                          },
                          r.status, r.error, r.offline, std::string(), nullptr, &r.retryAfter);
  if (ok) r.body = std::move(body);
  else r.status = 0;
  return r;
}

update::HttpResult get(const std::string& url, int timeoutSeconds) { return getConditional(url, std::string(), timeoutSeconds); }

suite::download::RangeAnswer getRange(const std::string& url, uint64_t offset, uint64_t length, int timeoutSeconds) {
  suite::download::RangeAnswer a;
  if (length == 0) {
    a.error = "nothing asked for";
    return a;
  }
  a.body.reserve(static_cast<size_t>(std::min<uint64_t>(length, 64ull << 20)));
  int status = 0;
  std::string e, part;
  bool offline = false, tooMuch = false;
  const std::string range = "Range: bytes=" + std::to_string(offset) + "-" + std::to_string(offset + length - 1) + "\r\n";
  const bool ok = request(url, timeoutSeconds * 1000, false,
                          [&](const char* p, size_t n, int64_t) {
                            if (status != 206) return false;  // the whole file (200) or an error: stop at once
                            if (a.body.size() + n > length) {
                              tooMuch = true;
                              return false;
                            }
                            a.body.insert(a.body.end(), reinterpret_cast<const uint8_t*>(p), reinterpret_cast<const uint8_t*>(p) + n);
                            return true;
                          },
                          status, e, offline, range, nullptr, nullptr, &part);
  a.status = status;
  uint64_t first = 0, total = 0;
  if (detail::parseContentRange(part, first, total)) {  // (what the server says it sent, as on Linux and macOS)
    a.first = first;
    a.total = total;
  } else {
    a.first = offset;
  }
  if (status != 206) a.body.clear();
  if (tooMuch) {
    a.status = 0;
    a.error = "the server sent more than the part asked for";
  } else if (!ok && status == 206) {
    a.status = 0;
    a.error = e;
  }
  a.offline = offline;
  if (a.status == 0 && a.error.empty()) a.error = e;
  return a;
}

bool downloadContinue(const std::string& url, const std::string& path, const std::function<void(int64_t, int64_t)>& progress,
                      const std::atomic<bool>* cancel, int stallSeconds, std::string* err) {
  for (int pass = 0; pass < 2; ++pass) {
    std::error_code ec;
    int64_t have = 0;
    if (fs::exists(fs::u8path(path), ec)) have = static_cast<int64_t>(fs::file_size(fs::u8path(path), ec));
    if (ec) have = 0;
    std::ofstream out;
    int status = 0;
    bool offline = false, opened = false;
    int64_t received = have;
    std::string e;
    const bool ok = request(url, std::max(1, stallSeconds) * 1000, false,
                            [&](const char* p, size_t n, int64_t total) {
                              if (cancel && cancel->load()) return false;
                              if (!opened) {
                                if (status == 206) out.open(fs::u8path(path), std::ios::binary | std::ios::app);
                                else if (status == 200) out.open(fs::u8path(path), std::ios::binary | std::ios::trunc), received = 0;
                                else return false;
                                opened = true;
                              }
                              out.write(p, static_cast<std::streamsize>(n));
                              received += static_cast<int64_t>(n);
                              if (progress) progress(received, total >= 0 ? total + (status == 206 ? have : 0) : -1);
                              return static_cast<bool>(out);
                            },
                            status, e, offline, have > 0 ? "Range: bytes=" + std::to_string(have) + "-\r\n" : std::string());
    const bool wrote = !opened || static_cast<bool>(out);
    out.close();
    if (cancel && cancel->load()) {
      if (err) *err = "cancelled";
      return false;
    }
    if (status == 416) return true;  // already whole; the caller checks it
    if (ok && wrote && (status == 200 || status == 206)) return true;
    if (!wrote) {
      if (err) *err = "could not write the file (disk full?)";
      return false;
    }
    if (status && status != 200 && status != 206) {
      if (err) *err = "the server refused the download (HTTP " + std::to_string(status) + ")";
      return false;
    }
    if (err) *err = offline ? "no connection" : e.empty() ? std::string("the connection broke off") : e;
    if (pass == 0 && !offline) continue;
    return false;
  }
  return false;
}

bool download(const std::string& url, const std::string& path, const std::function<void(int64_t, int64_t)>& progress,
              const std::atomic<bool>* cancel, std::string* err) {
  std::ofstream out(fs::u8path(path), std::ios::binary | std::ios::trunc);
  if (!out) {
    if (err) *err = "cannot write " + path;
    return false;
  }
  int64_t received = 0;
  int status = 0;
  bool offline = false;
  std::string e;
  const bool ok = request(url, 60 * 1000, false,
                          [&](const char* p, size_t n, int64_t total) {
                            if (cancel && cancel->load()) return false;
                            if (status != 200) return false;
                            out.write(p, static_cast<std::streamsize>(n));
                            received += static_cast<int64_t>(n);
                            if (progress) progress(received, total);
                            return static_cast<bool>(out);
                          },
                          status, e, offline);
  out.close();
  if (!ok || status != 200 || !out) {
    if (err) *err = status && status != 200 ? "HTTP " + std::to_string(status) : e.empty() ? std::string("write failed") : e;
    return false;
  }
  return true;
}

std::string downloadsFolder() {
  PWSTR p = nullptr;
  std::string dir;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_CREATE, nullptr, &p)) && p) dir = narrow(p);
  if (p) CoTaskMemFree(p);
  if (dir.empty()) dir = (fs::u8path(platform::homeDir()) / "Downloads").u8string();
  std::error_code ec;
  fs::create_directories(fs::u8path(dir), ec);
  return dir;
}

bool reveal(const std::string& path) {
  if (quiet::on()) {
    detail::recordQuietReveal(path);
    return true;
  }
  const std::wstring args = L"/select,\"" + widen(fs::u8path(path).make_preferred().u8string()) + L"\"";
  return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL)) > 32;
}

bool openFolder(const std::string& folder) {
  if (quiet::on()) {
    detail::recordQuietReveal(folder);
    return true;
  }
  const std::wstring target = widen(fs::u8path(folder).make_preferred().u8string());
  return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

#elif !defined(__APPLE__)

// ---------------------------------------------------------------- Linux / BSD: curl or wget

namespace {

std::string findTool(const char* name) {
  std::string dirs = std::getenv("PATH") ? std::getenv("PATH") : "";
  dirs += ":/usr/bin:/bin:/usr/local/bin:/usr/pkg/bin";
  std::stringstream ss(dirs);
  for (std::string d; std::getline(ss, d, ':');) {
    if (d.empty()) continue;
    const std::string p = d + "/" + name;
    if (::access(p.c_str(), X_OK) == 0) return p;
  }
  return {};
}

// BusyBox's wget (Alpine, small systems): a link to the busybox program. It takes only a few of
// GNU wget's options (no --https-only, --tries, --max-redirect, --content-on-error: it stops at
// once on any of them), writes the -S headers to stderr and exits 1 on every error.
bool busyboxTool(const std::string& exe) {
  std::error_code ec;
  const fs::path real = fs::canonical(exe, ec);
  return !ec && real.filename().string().rfind("busybox", 0) == 0;
}

std::string readAll(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

// The status of the last response in a header dump / wget log ("HTTP/1.1 200 OK").
int lastStatus(const std::string& text) {
  int status = 0;
  std::stringstream ss(text);
  for (std::string line; std::getline(ss, line);) {
    const size_t at = line.find("HTTP/");
    if (at == std::string::npos || line.find_first_not_of(" \t") != at) continue;
    const size_t sp = line.find(' ', at);
    if (sp != std::string::npos) status = std::atoi(line.c_str() + sp + 1);
  }
  return status;
}

fs::path scratchBase() {
  static std::atomic<int> counter{0};
  std::error_code ec;
  fs::path dir = fs::temp_directory_path(ec);
  if (ec) dir = "/tmp";
  return dir / ("gridline-http-" + std::to_string(platform::processId()) + "-" + std::to_string(counter++));
}

// Runs a tool until it exits, `seconds` pass (killed) or `cancel` is set (killed); `tick`
// runs every 100 ms while waiting. Exit code, or -1 when killed / not started.
int run(const std::string& exe, const std::vector<std::string>& args, double seconds, const std::atomic<bool>* cancel,
        const std::function<void()>& tick, const std::string& errFile = std::string()) {
  platform::Process p;
  if (!errFile.empty()) p.redirectOutput(std::string(), errFile);
  if (!p.start(exe, args)) return -1;
  const auto t0 = std::chrono::steady_clock::now();
  while (!p.wait(0.1)) {
    if (tick) tick();
    const double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if ((cancel && cancel->load()) || (seconds > 0 && el > seconds)) {
      p.kill();
      p.wait(5);
      return -1;
    }
  }
  return p.status().crashed ? -1 : p.status().code;
}

// The ETag of the last response in a header dump ("" when none).
std::string lastEtag(const std::string& text) {
  std::string etag;
  std::stringstream ss(text);
  for (std::string line; std::getline(ss, line);) {
    line.erase(0, std::min(line.size(), line.find_first_not_of(" \t")));  // (wget -S indents the headers)
    if (line.rfind("HTTP/", 0) == 0) etag.clear();
    std::string low = line.substr(0, 5);
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (low == "etag:") {
      std::string v = line.substr(5);
      while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.erase(0, 1);
      while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
      etag = v;
    }
  }
  return etag;
}

// The Retry-After of the last response in a header dump / wget log (-1 when none).
int lastRetryAfter(const std::string& text) {
  int wait = -1;
  std::stringstream ss(text);
  for (std::string line; std::getline(ss, line);) {
    const size_t at = line.find_first_not_of(" \t");
    if (at == std::string::npos) continue;
    std::string low = line.substr(at, 12);
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (low.rfind("http/", 0) == 0) wait = -1;
    if (low == "retry-after:") wait = detail::retryAfterSeconds(line.substr(at + 12));
  }
  return wait;
}

// curl's allowed protocols: HTTPS, and plain HTTP only for tests' own local server.
std::string protos(const std::string& url) { return detail::loopbackTest(url) ? "=http,https" : "=https"; }

// The Content-Range of the last response in a header dump ("" when none).
std::string lastContentRange(const std::string& text) {
  std::string v;
  std::stringstream ss(text);
  for (std::string line; std::getline(ss, line);) {
    std::string low = line.substr(0, 14);
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (low.rfind("http/", 0) == 0) v.clear();
    if (low == "content-range:") v = line.substr(14);
  }
  return v;
}

}  // namespace

suite::download::RangeAnswer getRange(const std::string& url, uint64_t offset, uint64_t length, int timeoutSeconds) {
  suite::download::RangeAnswer a;
  if (!detail::httpsOnly(url)) {
    a.error = "not an https:// address";
    return a;
  }
  if (length == 0) {
    a.error = "nothing asked for";
    return a;
  }
  // (wget cannot be told to stop when a server answers a range with the whole file)
  const std::string curl = findTool("curl");
  if (curl.empty()) {
    a.error = "downloading single plugins needs the curl program";
    return a;
  }
  const fs::path base = scratchBase();
  const fs::path head = base.string() + ".head", body = base.string() + ".body";
  const std::string range = std::to_string(offset) + "-" + std::to_string(offset + length - 1);
  // --max-filesize: a server that ignores the range announces the whole file and curl stops before it.
  const std::vector<std::string> args = {"curl", "-sS", "-L", "--proto", protos(url), "--proto-redir", protos(url), "--max-redirs", "5",
                                         "-A", update::userAgent(), "-r", range, "--max-filesize", std::to_string(length + 65536),
                                         "--max-time", std::to_string(timeoutSeconds), "-D", head.string(), "-o", body.string(), url};
  const int code = run(curl, args, timeoutSeconds + 5, nullptr, nullptr);
  const std::string h = readAll(head);
  a.status = lastStatus(h);
  if (a.status == 206 && code == 0) {
    std::error_code ec;
    const uint64_t got = fs::exists(body, ec) ? static_cast<uint64_t>(fs::file_size(body, ec)) : 0;
    if (got <= length) {
      const std::string data = readAll(body);
      a.body.assign(data.begin(), data.end());
      uint64_t first = 0, total = 0;
      if (detail::parseContentRange(lastContentRange(h), first, total)) {
        a.first = first;
        a.total = total;
      } else {
        a.first = offset;
      }
    } else {
      a.status = 0;
      a.error = "the server sent more than the part asked for";
    }
  } else if (a.status == 206 || a.status == 0) {
    a.status = 0;
    a.offline = code == 6 || code == 7 || code == 28 || code == 35;
    a.error = a.offline ? "no connection" : "curl exited with " + std::to_string(code);
  }
  if (a.status != 206) a.body.clear();
  std::error_code ec;
  fs::remove(head, ec);
  fs::remove(body, ec);
  return a;
}

namespace {
update::HttpResult getOnce(const std::string& url, const std::string& etag, int timeoutSeconds, bool api) {
  update::HttpResult r;
  if (!detail::httpsOnly(url)) {
    r.error = "not an https:// address";
    return r;
  }
  const std::string curl = findTool("curl"), wget = curl.empty() ? findTool("wget") : std::string();
  if (curl.empty() && wget.empty()) {
    r.error = "neither curl nor wget is installed";
    return r;
  }
  const fs::path base = scratchBase();
  const fs::path body = base.string() + ".body", head = base.string() + ".head";
  const std::string ua = update::userAgent(), t = std::to_string(timeoutSeconds);
  const std::string connect = std::to_string(std::min(10, std::max(1, timeoutSeconds)));
  int code = 0;
  if (!curl.empty()) {
    std::vector<std::string> args = {"curl", "-sS", "-L", "--proto", protos(url), "--proto-redir", protos(url), "--max-redirs", "5",
                                     "--connect-timeout", connect, "--max-time", t, "--max-filesize", "20000000", "-A", ua};
    if (api) args.insert(args.end(), {"-H", "Accept: application/vnd.github+json", "-H", "X-GitHub-Api-Version: 2022-11-28"});
    if (!etag.empty()) args.insert(args.end(), {"-H", "If-None-Match: " + etag});
    args.insert(args.end(), {"-D", head.string(), "-o", body.string(), url});
    code = run(curl, args, timeoutSeconds + 5, nullptr, nullptr);
    // 6 host not resolved, 7 no connection, 28 timeout, 35 TLS handshake, 52 / 56 connection lost
    r.offline = code == 6 || code == 7 || code == 28 || code == 35 || code == 52 || code == 56 || code < 0;
    if (code != 0) r.error = r.offline ? "no connection" : "curl exited with " + std::to_string(code);
  } else if (busyboxTool(wget)) {
    // (the headers come on stderr; every error is exit 1, so an answer is told by its status line)
    std::vector<std::string> args = {"wget", "-S", "-T", t, "-U", ua, "--header", "Accept: application/vnd.github+json", "--header",
                                     "X-GitHub-Api-Version: 2022-11-28"};
    if (!etag.empty()) args.insert(args.end(), {"--header", "If-None-Match: " + etag});
    args.insert(args.end(), {"-O", body.string(), url});
    code = run(wget, args, timeoutSeconds + 5, nullptr, nullptr, head.string());
    r.offline = code != 0;  // (unless a status line below says the server answered)
    if (code != 0) r.error = "no connection";
  } else {
    std::vector<std::string> args = {"wget", "-S", "--https-only", "--tries=1", "--max-redirect=5", "--timeout=" + t, "-U", ua,
                                     "--content-on-error"};
    if (api) args.insert(args.end(), {"--header=Accept: application/vnd.github+json", "--header=X-GitHub-Api-Version: 2022-11-28"});
    if (detail::loopbackTest(url)) args.erase(args.begin() + 2);
    if (!etag.empty()) args.push_back("--header=If-None-Match: " + etag);
    args.insert(args.end(), {"-O", body.string(), "-o", head.string(), url});
    code = run(wget, args, timeoutSeconds + 5, nullptr, nullptr);
    r.offline = code == 4 || code < 0;  // 4: network failure; 8: the server answered with an error status
    if (code != 0 && code != 8) r.error = r.offline ? "no connection" : "wget exited with " + std::to_string(code);
  }
  const std::string headers = readAll(head);
  r.status = lastStatus(headers);
  if (r.status) {
    r.offline = false;
    r.error.clear();
    r.body = readAll(body);
    r.etag = lastEtag(headers);
    r.retryAfter = lastRetryAfter(headers);
  }
  std::error_code ec;
  fs::remove(body, ec);
  fs::remove(head, ec);
  return r;
}
}  // namespace

update::HttpResult getConditional(const std::string& url, const std::string& etag, int timeoutSeconds) {
  return getOnce(url, etag, timeoutSeconds, true);
}

update::HttpResult getPage(const std::string& url, int timeoutSeconds) { return getOnce(url, std::string(), timeoutSeconds, false); }

update::HttpResult get(const std::string& url, int timeoutSeconds) { return getConditional(url, std::string(), timeoutSeconds); }

bool downloadContinue(const std::string& url, const std::string& path, const std::function<void(int64_t, int64_t)>& progress,
                      const std::atomic<bool>* cancel, int stallSeconds, std::string* err) {
  if (!detail::httpsOnly(url)) {
    if (err) *err = "not an https:// address";
    return false;
  }
  const std::string curl = findTool("curl"), wget = curl.empty() ? findTool("wget") : std::string();
  if (curl.empty() && wget.empty()) {
    if (err) *err = "neither curl nor wget is installed";
    return false;
  }
  const std::string ua = update::userAgent(), stall = std::to_string(std::max(1, stallSeconds));
  const bool busybox = curl.empty() && busyboxTool(wget);
  // A stall is judged here, from the file not growing for `stallSeconds`: curl's --speed-time
  // checks a speed averaged over the last few seconds, so a stall right after a quick start goes
  // unnoticed for seconds more (6 s without a byte after 60 kB, on Linux: never), and the wget
  // programs' read timeouts differ. Before the first byte, connecting counts as stalled too.
  int64_t lastSize = -1;
  auto lastGrew = std::chrono::steady_clock::now();
  auto tick = [&]() {
    std::error_code ec;
    const auto n = fs::file_size(fs::u8path(path), ec);
    if (!ec && progress) progress(static_cast<int64_t>(n), -1);
    const int64_t now = ec ? -1 : static_cast<int64_t>(n);
    if (now != lastSize) {
      lastSize = now;
      lastGrew = std::chrono::steady_clock::now();
    }
  };
  // Runs the tool until it exits: its exit code, or -1 when it did not start or was stopped
  // (cancelled, or stalled: `wasStalled`).
  auto watch = [&](const std::string& exe, const std::vector<std::string>& args, const std::string& outFile, bool& wasStalled,
                   const std::string& errFile = std::string()) {
    wasStalled = false;
    platform::Process p;
    if (!outFile.empty() || !errFile.empty()) p.redirectOutput(outFile, errFile);
    if (!p.start(exe, args)) return -1;
    lastSize = -1;
    lastGrew = std::chrono::steady_clock::now();
    while (!p.wait(0.1)) {
      tick();
      const bool stop = cancel && cancel->load();
      const bool still = std::chrono::duration<double>(std::chrono::steady_clock::now() - lastGrew).count() > std::max(1, stallSeconds);
      if (stop || still) {
        wasStalled = !stop;
        p.kill();
        p.wait(5);
        return -1;
      }
    }
    return p.status().crashed ? -1 : p.status().code;
  };
  for (int pass = 0; pass < 2; ++pass) {
    std::error_code ec;
    const bool partial = fs::exists(fs::u8path(path), ec) && fs::file_size(fs::u8path(path), ec) > 0;
    const auto sizeNow = [&] {
      std::error_code e2;
      const auto n = fs::file_size(fs::u8path(path), e2);
      return e2 ? int64_t{0} : static_cast<int64_t>(n);
    };
    const int64_t before = sizeNow();
    int code = -1;
    bool wasStalled = false;
    std::string status, said;  // (said: what BusyBox wrote on stderr)
    if (!curl.empty()) {
      const fs::path out = scratchBase().string() + ".code";
      std::vector<std::string> args = {"curl", "-sS", "-f", "-L", "--proto", protos(url), "--proto-redir", protos(url), "--max-redirs", "5",
                                       "--connect-timeout", "15", "--speed-limit", "1", "--speed-time", stall, "-A", ua, "-w", "%{http_code}"};
      if (partial) args.insert(args.end(), {"-C", "-"});
      args.insert(args.end(), {"-o", path, url});
      code = watch(curl, args, out.string(), wasStalled);
      status = readAll(out);
      fs::remove(out, ec);
    } else if (busybox) {
      // (-c resumes with a range request; from a server that ignores it BusyBox takes the whole
      // file again from its start)
      const fs::path errText = scratchBase().string() + ".err";
      std::vector<std::string> args = {"wget", "-q", "-T", stall, "-U", ua};
      if (partial) args.push_back("-c");
      args.insert(args.end(), {"-O", path, url});
      code = watch(wget, args, std::string(), wasStalled, errText.string());
      said = readAll(errText);
      fs::remove(errText, ec);
    } else {
      std::vector<std::string> args = {"wget", "-q", "--https-only", "--tries=1", "--max-redirect=5", "--timeout=" + stall, "-U", ua};
      if (detail::loopbackTest(url)) args.erase(args.begin() + 2);
      if (partial) args.push_back("-c");
      args.insert(args.end(), {"-O", path, url});
      code = watch(wget, args, std::string(), wasStalled);
    }
    tick();
    if (cancel && cancel->load()) {
      if (err) *err = "cancelled";
      return false;
    }
    if (code == 0) return true;
    // BusyBox names the server's status in its message ("server returned error: HTTP/1.1 416 ...")
    const size_t refused = busybox ? said.find("server returned error") : std::string::npos;
    if (refused != std::string::npos) {
      const size_t at = said.find("HTTP/", refused);
      if (at != std::string::npos) status = std::to_string(lastStatus(said.substr(at)));
    }
    // 416: the part is already whole (the caller checks it); 33: the server cannot resume.
    if (status == "416") return true;
    if (!curl.empty() && code == 33 && pass == 0) {
      fs::remove(fs::u8path(path), ec);
      continue;
    }
    const bool grew = sizeNow() > before;
    std::string why = "the download failed";
    if (wasStalled) {
      why = "stalled";
    } else if (!curl.empty()) {
      if (code == 28) why = "stalled";
      else if (code == 18) why = "the connection broke off";
      else if (code == 6 || code == 7 || code == 35 || code == 52 || code == 56) why = "no connection";
      else if (code == 22) why = "the server refused the download (HTTP " + (status.empty() ? std::string("?") : status) + ")";
      else if (code == 23) why = "could not write the file (disk full?)";
    } else if (busybox) {  // (every error is exit 1: told by its message)
      if (refused != std::string::npos) why = "the server refused the download (HTTP " + (status.empty() ? std::string("?") : status) + ")";
      else if (said.find("timed out") != std::string::npos) why = "stalled";
      else if (said.find("closed prematurely") != std::string::npos || grew) why = "the connection broke off";
      else if (said.find("can't connect") != std::string::npos || said.find("bad address") != std::string::npos ||
               said.find("unreachable") != std::string::npos || said.find("refused") != std::string::npos)
        why = "no connection";
    } else {  // GNU wget: 3 file I/O, 4 network, 5 TLS, 8 an error status from the server
      if (code == 4) why = grew ? "the connection broke off" : "no connection";
      else if (code == 5) why = "no connection";
      else if (code == 8) why = "the server refused the download (HTTP ?)";
      else if (code == 3) why = "could not write the file (disk full?)";
    }
    if (err) *err = why;
    return false;
  }
  if (err) *err = "the download failed";
  return false;
}

bool download(const std::string& url, const std::string& path, const std::function<void(int64_t, int64_t)>& progress,
              const std::atomic<bool>* cancel, std::string* err) {
  if (!detail::httpsOnly(url)) {
    if (err) *err = "not an https:// address";
    return false;
  }
  const std::string curl = findTool("curl"), wget = curl.empty() ? findTool("wget") : std::string();
  if (curl.empty() && wget.empty()) {
    if (err) *err = "neither curl nor wget is installed";
    return false;
  }
  const std::string ua = update::userAgent();
  auto tick = [&]() {
    std::error_code ec;
    const auto n = fs::file_size(fs::u8path(path), ec);
    if (!ec && progress) progress(static_cast<int64_t>(n), -1);
  };
  int code;
  if (!curl.empty())
    code = run(curl,
               {"curl", "-sS", "-f", "-L", "--proto", protos(url), "--proto-redir", protos(url), "--max-redirs", "5", "--connect-timeout", "15",
                "--speed-limit", "1", "--speed-time", "60", "-A", ua, "-o", path, url},
               0, cancel, tick);
  else
    code = run(wget, {"wget", "-q", "--https-only", "--tries=1", "--max-redirect=5", "--timeout=60", "-U", ua, "-O", path, url}, 0, cancel,
               tick);
  tick();
  if (code != 0) {
    if (err) *err = cancel && cancel->load() ? "cancelled" : code == 22 || code == 8 ? "the server refused the download" : "the download failed";
    return false;
  }
  return true;
}

std::string downloadsFolder() {
  const std::string home = platform::homeDir();
  std::string dir;
  if (const char* x = std::getenv("XDG_DOWNLOAD_DIR"); x && *x) dir = x;
  if (dir.empty()) {  // xdg-user-dirs: XDG_DOWNLOAD_DIR="$HOME/Downloads"
    const char* cfg = std::getenv("XDG_CONFIG_HOME");
    const fs::path f = (cfg && *cfg ? fs::path(cfg) : fs::path(home) / ".config") / "user-dirs.dirs";
    std::stringstream ss(readAll(f));
    for (std::string line; std::getline(ss, line);) {
      if (line.rfind("XDG_DOWNLOAD_DIR=", 0) != 0) continue;
      std::string v = line.substr(17);
      if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
      if (v.rfind("$HOME", 0) == 0) v = home + v.substr(5);
      dir = v;
    }
  }
  if (dir.empty()) dir = (fs::path(home) / "Downloads").string();
  std::error_code ec;
  fs::create_directories(dir, ec);
  return fs::is_directory(dir, ec) ? dir : home;
}

bool openFolder(const std::string& folder) {
  if (quiet::on()) {
    detail::recordQuietReveal(folder);
    return true;
  }
  const std::string opener = findTool("xdg-open");
  if (opener.empty()) return false;
  std::thread([opener, folder] { gl::threads::setName("gl-http-open");  // waited for, so no zombie is left behind
    platform::Process p;
    if (p.start(opener, {"xdg-open", folder})) p.wait(60);
  }).detach();
  return true;
}

bool reveal(const std::string& path) {
  if (quiet::on()) {
    detail::recordQuietReveal(path);
    return true;
  }
  std::error_code ec;
  const fs::path p = fs::u8path(path);
  const std::string folder = fs::is_directory(p, ec) ? p.u8string() : p.parent_path().u8string();
  return openFolder(folder);
}

#endif

}  // namespace gl::http
