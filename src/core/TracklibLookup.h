// Gridline - Track Receipt: the licence details of Tracklib samples, read from each song's public
// page while Calculate runs (the app starts it on a background thread: never the audio thread,
// never the interface thread).
//
// Only files named like Tracklib downloads (parseName(...).tracklib) are looked up; every other
// file is skipped. Each song's page is
//   https://www.tracklib.com/songs/artists/<artist>/<title>
// with the artist and title as slugs (slug()): a few spellings are tried in order (candidates()),
// and the first page whose artist and title match the file is taken. Nothing else on the site is
// ever asked for (its robots.txt keeps /api and /licenses out; pageUrl() only makes song pages).
//
// Requests: one at a time, at least kMinGap seconds apart, a short timeout (the app's fetcher), one
// more try after a failed request, a 429 answer waits its Retry-After (a long wait stops the run).
// No connection stops the run quietly. Results are cached (cachePath) for kCacheDays, so
// calculating again does not ask again. A page that is missing, renamed or laid out differently
// is skipped with a short note: never an error dialog.
//
// What a page gave goes into the project's receipt (apply()): the licence fills the song's
// category only when the user has not chosen one (marked SongFields::categoryFrom "online").
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>
#include "TrackReceipt.h"
#include "Update.h"

namespace gl::receipt::online {

inline constexpr const char* kSongPages = "https://www.tracklib.com/songs/artists/";
inline constexpr double kMinGap = 1.0;            // seconds between two requests
inline constexpr int kTimeoutSeconds = 10;        // one request (the app's fetcher)
inline constexpr int kMaxTries = 6;               // spellings tried per song
inline constexpr int kMaxRetryAfter = 30;         // a longer Retry-After stops the run
inline constexpr int64_t kCacheDays = 30;         // a page found
inline constexpr int64_t kMissingCacheDays = 7;   // no page for the song

// "Stormdance Pt. 1" -> "stormdance-pt-1": lower case ASCII, accents folded, other non-ASCII
// letters dropped, punctuation removed, spaces and hyphens to one "-", no "-" at the ends.
std::string slug(const std::string& text);

// A song to look up: its receipt key and the artist / title pairs to try, as written (the typed
// fields first, then the file name's split, then its other possible splits).
struct Query {
  std::string key;
  std::vector<std::pair<std::string, std::string>> names;
};
// The songs of a report that have a file named like a Tracklib download (the others are skipped).
std::vector<Query> queriesFor(const Report& r);

// The pages to try for a query, in order, at most kMaxTries: (artist slug, title slug).
std::vector<std::pair<std::string, std::string>> candidates(const Query& q);
// The song page of a candidate; "" when either slug is empty or not a plain slug.
std::string pageUrl(const std::string& artistSlug, const std::string& titleSlug);

// The visible fields of a song page. Tolerant: anything it cannot read stays empty.
struct Page {
  std::string title, artist, artistSlug;
  std::string licence, year, key, label, region;
  std::vector<std::string> genres;
  bool readable() const { return !title.empty() && !licence.empty(); }
};
Page parsePage(const std::string& html);
// The page is the song of `q` (its artist and title match one of the names, loosely).
bool matches(const Page& p, const Query& q);

struct Options {
  // GET a page (app: http::getPage with kTimeoutSeconds; tests: a stand-in). Must be set.
  std::function<update::HttpResult(const std::string& url)> fetch;
  bool enabled = true;      // Settings: "Look up Tracklib licence details online"
  bool networkOff = false;  // no requests (cached results are still used)
  std::string cachePath;    // "" = no cache
  int64_t now = 0;          // seconds since 1970 (0 = the clock)
  const std::atomic<bool>* cancel = nullptr;
  // Waiting and the clock (tests replace them so nothing sleeps); seconds.
  std::function<void(double)> sleep;
  std::function<double()> clock;
};
struct Result {
  std::string key;
  OnlineInfo info;  // state "found" / "missing"; "" = not looked up this time (offline, stopped)
  bool cached = false;
};
struct Run {
  std::vector<Result> results;    // one per query, in order
  std::vector<std::string> urls;  // every request made, in order
  bool offline = false;           // no connection: the rest was not looked up
  bool limited = false;           // the site asked to wait too long: the rest was not looked up
  bool cancelled = false;
};
Run lookup(const std::vector<Query>& queries, const Options& o);

// Puts the results into the receipt's fields: each song's OnlineInfo, and its category when the
// user has none (marked categoryFrom "online"; a later page with another licence updates a fetched
// one, never a chosen one). A song found earlier keeps its details when the page is gone now.
// True when anything changed.
bool apply(Saved& s, const std::vector<Result>& results);

// The cache file in the user's cache folder ("<cache>/gridline/tracklib-songs.json").
std::string defaultCachePath();
// "YYYY-MM-DD" of seconds since 1970 (UTC).
std::string dateText(int64_t unixSeconds);

}  // namespace gl::receipt::online
