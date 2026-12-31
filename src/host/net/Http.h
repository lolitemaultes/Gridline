// Gridline - J-89: the few HTTPS requests the update check makes, with the
// system's own network stack (no extra library):
//   macOS          NSURLSession (HttpMac.mm)
//   Windows        WinHTTP (Http.cpp)
//   Linux / BSD    the curl or wget program (Http.cpp), whichever is installed
// HTTPS only (redirects too), with timeouts and the User-Agent "Gridline/<version>";
// nothing else identifies the computer or the user. Blocking: call from a worker thread.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include "../../core/SuiteDownload.h"
#include "../../core/Update.h"

namespace gl::http {

// GET `url` (GitHub API headers added). `timeoutSeconds` bounds the whole request.
update::HttpResult get(const std::string& url, int timeoutSeconds = 15);
// Writes `url` to `path`. progress(received, total) is called from this thread (total < 0:
// unknown); `cancel` is polled. A download that stalls for a minute fails.
bool download(const std::string& url, const std::string& path, const std::function<void(int64_t, int64_t)>& progress,
              const std::atomic<bool>* cancel, std::string* err);
update::Fetcher fetcher();
update::Downloader downloader();
// A public web page (the Track Receipt's song pages): a plain GET without the GitHub API headers,
// no cookies, the answer's Retry-After in HttpResult::retryAfter. Same User-Agent, HTTPS only.
update::HttpResult getPage(const std::string& url, int timeoutSeconds);

namespace detail {
// "120" -> 120; an HTTP date -> 60; "" or nonsense -> -1.
int retryAfterSeconds(const std::string& value);
}

// Automatic updates: a GET with If-None-Match (`etag`, "" for none); a 304 answer has status 304
// and no body. The answer's ETag is in HttpResult::etag.
update::HttpResult getConditional(const std::string& url, const std::string& etag, int timeoutSeconds);
update::CondFetcher condFetcher();
// Like download(), but continues a partial `path` with a Range request (a server that ignores it
// sends the whole file, which then replaces the part). A download that receives nothing for
// `stallSeconds` fails with "stalled". progress(received, total) counts the whole file.
bool downloadContinue(const std::string& url, const std::string& path, const std::function<void(int64_t, int64_t)>& progress,
                      const std::atomic<bool>* cancel, int stallSeconds, std::string* err);

// K-484: bytes [offset, offset + length) of `url` ("Range: bytes=a-b"), for downloading single
// plugins out of the release's zips. Never takes in more than `length` bytes: an answer other than 206
// (a server that ignores Range sends the whole file with 200) stops at once, with that status and no
// body. Linux and BSD: needs the curl program. Blocking: call from a worker thread.
suite::download::RangeAnswer getRange(const std::string& url, uint64_t offset, uint64_t length, int timeoutSeconds = 120);
suite::download::RangeFetcher rangeFetcher();

// The user's Downloads folder (created when missing; the home folder when there is none).
std::string downloadsFolder();
// Shows `path` selected in Finder / Explorer, or opens its folder in the file manager.
// No-op (records path) when GRIDLINE_QUIET_WINDOWS is active.
bool reveal(const std::string& path);
// Opens `folder` directly in the OS file manager (Finder / Explorer / xdg-open).
// No-op (records path) when GRIDLINE_QUIET_WINDOWS is active.
bool openFolder(const std::string& folder);
// Tests: returns the path passed to the most recent reveal() / openFolder() in quiet mode.
std::string lastQuietReveal(bool clear = false);

// `gridline --check-updates` / `gridline-app --check-updates`: one check (settings' beta
// choice, or `beta`), the result on stdout. Exit code: 0 up to date / no release /
// turned off, 1 failed, 2 an update is available.
int checkCommand(bool beta);

namespace detail {  // shared by the platform files
// HTTPS only. Tests' own server: plain http://127.0.0.1:<port>/ when GRIDLINE_UPDATE_TEST_SERVER
// names that same address (never any other host).
bool httpsOnly(const std::string& url);
bool loopbackTest(const std::string& url);
void recordQuietReveal(const std::string& path);
// "bytes 100-199/1000" -> first 100, total 1000 ("*" total: 0). False when it is not that form.
bool parseContentRange(const std::string& value, uint64_t& first, uint64_t& total);
}

}  // namespace gl::http
