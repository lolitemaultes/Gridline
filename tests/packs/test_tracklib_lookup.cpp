// Gridline - Track Receipt: the licence details of Tracklib samples, read from their song pages
// (core/TracklibLookup.h). No network: a stand-in fetch serves sample pages written for these tests
// (minimal HTML with only the field structure of a song page; made-up values).
//
//   gridline_test_tracklib_lookup                       the checks
//   gridline_test_tracklib_lookup --fixture <dir>       writes the app test's project, audio files and
//                                                        stand-in pages into <dir> (k458_tracklib_app)
#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include "../../src/core/TracklibLookup.h"
#include "../../src/host/net/Http.h"
#include "track_receipt_projects.h"

namespace {

using namespace gl;
using namespace gl::receipt;
namespace on = gl::receipt::online;
namespace fs = std::filesystem;

// ---- sample pages ----------------------------------------------------------------

struct PageData {
  std::string title, artist, artistSlug, licence, year, key, label, region;
  std::vector<std::string> genres;
};

// A song page with the fields a store page shows (title, "by <artist>", a list of labelled values).
std::string pageHtml(const PageData& p) {
  std::string h = "<!doctype html><html><head><meta charset=\"utf-8\"><title>" + p.title + " by " + p.artist +
                  " | Sample store</title></head><body><main><header><h1 class=\"t\"><span>" + p.title +
                  "</span></h1><p class=\"by\">by<!-- --> <a class=\"a\" href=\"/songs/artists/" + p.artistSlug + "\">" + p.artist +
                  "</a></p></header><dl class=\"facts\">";
  auto field = [&](const char* label, const std::vector<std::string>& vals) {
    if (vals.empty() || vals.front().empty()) return;
    h += "<div class=\"f\"><dt class=\"l\">" + std::string(label) + "</dt><dd class=\"v\">";
    for (const auto& v : vals) h += "<a class=\"chip\" href=\"/songs?q=1\">" + v + "</a>";
    if (vals.size() > 1) h += "<button type=\"button\">+1</button>";
    h += "</dd></div>";
  };
  field("Release year", {p.year});
  field("Genres", p.genres);
  field("Key", {p.key});
  field("Label", {p.label});
  field("Region", {p.region});
  if (!p.licence.empty())
    h += "<div class=\"f\"><dt class=\"l\">License</dt><dd class=\"v\"><a class=\"chip\" href=\"/songs?license_category__in=1\">" + p.licence +
         "</a></dd></div>";
  h += "</dl></main></body></html>";
  return h;
}

const PageData kFelt{"Look At The Sun", "Felt", "felt", "C", "1987", "A minor", "Paper Moon Records", "Europe", {"Indie Pop", "Jangle"}};
const PageData kHafiz{"Haf\xC4\xB1z - Excerpt", "Hassan Boussou Ensemble", "hassan-boussou-ensemble", "B", "1979", "D minor",
                      "Desert Tapes", "Africa", {"Gnawa"}};
const PageData kStorm{"Stormdance Pt. 1", "Rainbird", "rainbird", "A", "1994", "C minor", "Cloud Cover", "North America", {"Ambient"}};
const PageData kIgres{"Yellow Green", "I:Gres", "i-gres", "C", "2003", "", "Small Hours", "Europe", {"Electronic", "IDM"}};

const std::string kFeltFile = "/media/Felt-Look At The Sun-Drums--98bpm-Am-[Clearance Required].wav";
const std::string kHafizFile = "/media/Hassan Boussou Ensemble-Haf\xE2\x88\x9A\xCE\xA0z - Excerpt-Vocals--100bpm--[Clearance Required].wav";
const std::string kStormFile = "/media/Rainbird-Stormdance Pt. 1-Bass--120bpm-Cm-[Clearance Required].wav";
const std::string kLostFile = "/media/Nobody Known-Lost Tune-Keys--90bpm-Dm-[Clearance Required].wav";
const std::string kOtherFile = "/media/VOCALS_86BPM_GMinor_bless_ya_life.wav";

// A stand-in site: answers by address, records every request.
struct Site {
  std::map<std::string, update::HttpResult> pages;  // by URL
  std::vector<std::string> asked;
  std::map<std::string, std::vector<update::HttpResult>> sequence;  // answers in turn (then `pages`)
  bool offline = false;
  void page(const std::string& artistSlug, const std::string& titleSlug, const std::string& html, int status = 200) {
    update::HttpResult r;
    r.status = status;
    r.body = html;
    pages[on::pageUrl(artistSlug, titleSlug)] = r;
  }
  update::HttpResult fetch(const std::string& url) {
    asked.push_back(url);
    update::HttpResult r;
    if (offline) {
      r.offline = true;
      r.error = "no connection";
      return r;
    }
    if (auto s = sequence.find(url); s != sequence.end() && !s->second.empty()) {
      r = s->second.front();
      s->second.erase(s->second.begin());
      return r;
    }
    if (auto it = pages.find(url); it != pages.end()) return it->second;
    r.status = 404;
    r.body = "<html><body>Not found</body></html>";
    return r;
  }
};

// Options with the stand-in, a fake clock (waiting moves it on; nothing sleeps) and a cache file.
struct Harness {
  Site site;
  double now = 1000.0;
  std::vector<double> waits;
  std::vector<double> requestTimes;
  on::Options opts(const std::string& cache, int64_t unixNow = 1795000000) {
    on::Options o;
    o.fetch = [this](const std::string& url) {
      requestTimes.push_back(now);
      return site.fetch(url);
    };
    o.cachePath = cache;
    o.now = unixNow;
    o.clock = [this]() { return now; };
    o.sleep = [this](double s) {
      waits.push_back(s);
      now += s;
    };
    return o;
  }
};

std::string scratch(const std::string& name) {
  const fs::path d = fs::temp_directory_path() / ("gl_tracklib_" + name);
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d);
  return d.string();
}

Measurement measurementOf(const std::vector<std::string>& files) {
  Measurement m;
  for (const auto& f : files) {
    m.files.push_back(FileIn{f, 30, true, false, {}});
    Use u;
    u.file = f;
    u.where = "Playlist track 1, audio clip";
    u.ranges.assign(1, decltype(u.ranges)::value_type{1, 3});
    u.plays = 1;
    m.uses.push_back(u);
  }
  return m;
}

const on::Result* resultOf(const on::Run& run, const std::string& key) {
  for (const auto& r : run.results)
    if (r.key == key) return &r;
  return nullptr;
}

// ---- checks ----------------------------------------------------------------------

void testSlugs() {
  expect(on::slug("Stormdance Pt. 1") == "stormdance-pt-1", "slug: \"Stormdance Pt. 1\" -> stormdance-pt-1");
  expect(on::slug("Look At The Sun") == "look-at-the-sun", "slug: spaces to single hyphens, lower case");
  expect(on::slug("Haf\xE2\x88\x9A\xCE\xA0z - Excerpt") == "hafz-excerpt", "slug: other non-ASCII dropped (Haf..z - Excerpt -> hafz-excerpt)");
  expect(on::slug("Haf\xC4\xB1z - Excerpt") == "hafz-excerpt", "slug: a dotless i is dropped as the store does");
  expect(on::slug("Caf\xC3\xA9 Noir") == "cafe-noir", "slug: accents folded (precomposed)");
  expect(on::slug("Cafe\xCC\x81 Noir") == "cafe-noir", "slug: accents folded (decomposed, as macOS names files)");
  expect(on::slug("  --A & B--  ") == "a-b", "slug: punctuation removed, separators joined, trimmed");
  expect(on::slug("Don't Stop (Live)") == "dont-stop-live", "slug: apostrophes and brackets removed");
  expect(on::slug("\xC3\x85ngstr\xC3\xB6m \xE2\x80\x93 Dub") == "angstrom-dub", "slug: an en dash is a separator");
}

void testUrls() {
  expect(on::pageUrl("felt", "look-at-the-sun") == "https://www.tracklib.com/songs/artists/felt/look-at-the-sun",
         "url: the song page under /songs/artists/");
  expect(on::pageUrl("", "x").empty() && on::pageUrl("felt", "").empty(), "url: empty slugs make no address");
  expect(on::pageUrl("..", "api").empty() && on::pageUrl("felt/../../api", "x").empty() && on::pageUrl("Felt", "x").empty(),
         "url: anything but a plain slug makes no address (never /api or /licenses)");
  expect(gl::http::detail::retryAfterSeconds(" 7 ") == 7 && gl::http::detail::retryAfterSeconds("Wed, 21 Oct 2026 07:28:00 GMT") == 60 &&
             gl::http::detail::retryAfterSeconds("") == -1 && gl::http::detail::retryAfterSeconds("soon") == -1,
         "http: Retry-After as seconds, a date as a minute, nonsense as none");
}

void testQueries() {
  const Report r = build(measurementOf({kFeltFile, kHafizFile, kOtherFile}), {}, "q");
  const auto qs = on::queriesFor(r);
  bool felt = false, hafiz = false, other = false;
  for (const auto& q : qs) {
    felt = felt || q.key == "Felt-Look At The Sun";
    hafiz = hafiz || q.key.find("Hassan Boussou Ensemble") == 0;
    other = other || q.key.find("bless") != std::string::npos;
  }
  expect(felt && hafiz, "queries: the songs of files named like Tracklib downloads");
  expect(!other && qs.size() == 2, "queries: a file not named like a Tracklib download is skipped");
  // Typed artist / title come first.
  Saved typed;
  typed.songs["Felt-Look At The Sun"].title = "Look at the Sun (Remaster)";
  const auto q2 = on::queriesFor(build(measurementOf({kFeltFile}), typed, "q"));
  expect(q2.size() == 1 && q2[0].names.front().second == "Look at the Sun (Remaster)" && q2[0].names.size() >= 2,
         "queries: the typed title is tried first, the file name's after it");
  // An ambiguous name: each split is a candidate, the first hyphen first.
  on::Query amb;
  amb.key = "k";
  amb.names = {{"Sly", "Robbie-Night Train"}, {"Sly-Robbie", "Night Train"}};
  const auto c = on::candidates(amb);
  expect(c.size() >= 2 && c[0] == std::make_pair(std::string("sly"), std::string("robbie-night-train")) &&
             c[1] == std::make_pair(std::string("sly-robbie"), std::string("night-train")),
         "candidates: every split of an ambiguous name, in order");
  expect(static_cast<int>(c.size()) <= on::kMaxTries, "candidates: at most a few per song");
  on::Query hq;
  hq.names = {{"Hassan Boussou Ensemble", "Haf\xE2\x88\x9A\xCE\xA0z - Excerpt"}};
  const auto hc = on::candidates(hq);
  expect(!hc.empty() && hc[0].first == "hassan-boussou-ensemble" && hc[0].second == "hafz-excerpt", "candidates: the non-ASCII title's slug");
}

void testParse() {
  const on::Page p = on::parsePage(pageHtml(kFelt));
  expect(p.title == "Look At The Sun" && p.artist == "Felt" && p.artistSlug == "felt", "page: title and artist");
  expect(p.licence == "C" && p.year == "1987" && p.key == "A minor" && p.label == "Paper Moon Records" && p.region == "Europe",
         "page: licence, release year, key, label, region");
  expect(p.genres.size() == 2 && p.genres[0] == "Indie Pop" && p.genres[1] == "Jangle", "page: every genre (not the +1 button)");
  const on::Page h = on::parsePage(pageHtml(kHafiz));
  expect(h.title == "Haf\xC4\xB1z - Excerpt" && h.licence == "B", "page: a non-ASCII title");
  // Entities and a page without the heading (title from <title>).
  const on::Page e = on::parsePage("<html><head><title>Rock &amp; Roll by The &quot;Band&quot; | x</title></head><body>"
                                   "<dl><dt>License</dt><dd>A</dd></dl></body></html>");
  expect(e.title == "Rock & Roll" && e.artist == "The \"Band\"" && e.licence == "A", "page: entities read, title from the document title");
  expect(!on::parsePage("<html><body><div>Something else</div></body></html>").readable(), "page: a page laid out differently does not read");
}

void testFound() {
  Harness t;
  t.site.page("felt", "look-at-the-sun", pageHtml(kFelt));
  const Report r = build(measurementOf({kFeltFile, kOtherFile}), {}, "found");
  const on::Run run = on::lookup(on::queriesFor(r), t.opts(scratch("found") + "/cache.json"));
  const on::Result* f = resultOf(run, "Felt-Look At The Sun");
  expect(f && f->info.state == "found" && f->info.licence == "C" && f->info.url == "https://www.tracklib.com/songs/artists/felt/look-at-the-sun",
         "found: the licence and the page");
  expect(f && f->info.year == "1987" && f->info.genres == "Indie Pop, Jangle" && f->info.label == "Paper Moon Records" &&
             f->info.key == "A minor" && f->info.region == "Europe" && f->info.date == on::dateText(1795000000),
         "found: the song's details and when they were read");
  expect(run.urls.size() == 1 && t.site.asked.size() == 1, "found: one request (the first spelling was the page)");
  bool onlySongs = true;
  for (const auto& u : t.site.asked)
    onlySongs = onlySongs && u.rfind(on::kSongPages, 0) == 0 && u.find("/api") == std::string::npos && u.find("/licenses") == std::string::npos;
  expect(onlySongs, "found: only song pages are asked for (robots.txt: never /api or /licenses)");
  // Into the receipt: the category filled, marked as from the page; the report follows.
  Saved s;
  expect(on::apply(s, run.results), "apply: the results change the receipt");
  const SongFields& sf = s.songs["Felt-Look At The Sun"];
  expect(sf.category == "C" && sf.categoryFrom == "online" && sf.online.licence == "C", "apply: an empty category is filled from the page");
  const Report after = build(measurementOf({kFeltFile}), s, "found");
  expect(!after.songs.empty() && after.songs[0].fields.online.state == "found" && after.songs[0].autoShare == 2,
         "apply: the report shows it and the share follows the category (C, up to 2 s: 2%)");
  // Saved and read back.
  const Saved back = savedFromJson(savedToJson(s));
  expect(back == s && back.songs.at("Felt-Look At The Sun").online.url == sf.online.url, "saved: the page's details survive saving");
  expect(savedToJson(savedFromJson(savedToJson(s))) == savedToJson(s), "saved: written the same way twice");
}

void testTypedKept() {
  on::Result r;
  r.key = "song";
  r.info.state = "found", r.info.licence = "C", r.info.url = on::pageUrl("a", "b");
  Saved typed;
  typed.songs["song"].category = "A";  // typed by hand (an older project: no categoryFrom)
  typed.songs["song"].share = "12";
  on::apply(typed, {r});
  expect(typed.songs["song"].category == "A" && typed.songs["song"].share == "12" && typed.songs["song"].categoryFrom.empty() &&
             typed.songs["song"].online.licence == "C",
         "apply: a typed category and share are never overwritten (the page's licence is kept beside them)");
  Saved cleared;
  cleared.songs["song"].categoryFrom = "you";  // the user chose "-"
  on::apply(cleared, {r});
  expect(cleared.songs["song"].category.empty(), "apply: a category the user cleared stays clear");
  Saved fetched;
  on::apply(fetched, {r});
  on::Result r2 = r;
  r2.info.licence = "B";
  on::apply(fetched, {r2});
  expect(fetched.songs["song"].category == "B" && fetched.songs["song"].categoryFrom == "online",
         "apply: a category that came from the page follows the page");
  on::Result gone = r;
  gone.info = OnlineInfo{};
  gone.info.state = "missing";
  on::apply(fetched, {gone});
  expect(fetched.songs["song"].online.state == "found" && fetched.songs["song"].category == "B",
         "apply: a song found before keeps its details when its page is gone");
  Saved none;
  on::Result skipped;
  skipped.key = "song";
  expect(!on::apply(none, {skipped}) && none.songs.empty(), "apply: a song not looked up changes nothing");
}

void testNotFound() {
  Harness t;
  const std::string cache = scratch("missing") + "/cache.json";
  const Report r = build(measurementOf({kLostFile}), {}, "missing");
  const auto qs = on::queriesFor(r);
  const on::Run run = on::lookup(qs, t.opts(cache));
  const on::Result* m = resultOf(run, "Nobody Known-Lost Tune");
  expect(m && m->info.state == "missing" && m->info.note == "no song page", "not found: every spelling 404, a quiet note");
  expect(run.urls.size() == on::candidates(qs[0]).size() && !run.offline && !run.limited, "not found: each spelling asked once, then skipped");
  Saved s;
  on::apply(s, run.results);
  expect(s.songs["Nobody Known-Lost Tune"].category.empty() && s.songs["Nobody Known-Lost Tune"].online.state == "missing",
         "not found: nothing filled, the note kept");
  // Cached for a week: asked again after it.
  Harness t2;
  const on::Run again = on::lookup(qs, t2.opts(cache, 1795000000 + 3 * 86400));
  expect(again.urls.empty() && resultOf(again, "Nobody Known-Lost Tune")->cached, "not found: cached, not asked again within days");
  Harness t3;
  const on::Run later = on::lookup(qs, t3.opts(cache, 1795000000 + 8 * 86400));
  expect(!later.urls.empty(), "not found: asked again after a week");
}

void testLayoutChanged() {
  Harness t;
  const std::string cache = scratch("layout") + "/cache.json";
  t.site.page("felt", "look-at-the-sun", "<html><head><title>Store</title></head><body><div id=\"app\"></div></body></html>");
  const auto qs = on::queriesFor(build(measurementOf({kFeltFile}), {}, "layout"));
  const on::Run run = on::lookup(qs, t.opts(cache));
  const on::Result* f = resultOf(run, "Felt-Look At The Sun");
  expect(f && f->info.state == "missing" && f->info.note == "the page looks different", "layout changed: skipped with a quiet note");
  Harness t2;
  t2.site.page("felt", "look-at-the-sun", pageHtml(kFelt));
  const on::Run fixed = on::lookup(qs, t2.opts(cache));
  expect(!fixed.urls.empty() && resultOf(fixed, "Felt-Look At The Sun")->info.state == "found",
         "layout changed: not cached, so a later run reads the page");
  // A page that is another song at that address is not taken.
  Harness t3;
  PageData other = kFelt;
  other.title = "Something Else Entirely";
  t3.site.page("felt", "look-at-the-sun", pageHtml(other));
  const on::Run wrong = on::lookup(qs, t3.opts(scratch("wrong") + "/cache.json"));
  expect(resultOf(wrong, "Felt-Look At The Sun")->info.state == "missing", "match: a page of another song is not taken");
}

void testVariants() {
  Harness t;
  // Only the spelling with punctuation as a separator exists ("i-gres", not "igres").
  t.site.page("i-gres", "yellow-green", pageHtml(kIgres));
  // Only "part" exists, not "pt".
  PageData part = kStorm;
  part.title = "Stormdance Part 1";
  t.site.page("rainbird", "stormdance-part-1", pageHtml(part));
  on::Query ig{"I:Gres-Yellow Green", {{"I:Gres", "Yellow Green"}}};
  on::Query st{"Rainbird-Stormdance Pt. 1", {{"Rainbird", "Stormdance Pt. 1"}}};
  const on::Run run = on::lookup({ig, st}, t.opts(scratch("variants") + "/cache.json"));
  expect(resultOf(run, ig.key)->info.state == "found" && resultOf(run, ig.key)->info.url == on::pageUrl("i-gres", "yellow-green"),
         "variants: punctuation as a separator (I:Gres -> i-gres) after the first spelling");
  expect(resultOf(run, st.key)->info.state == "found" && resultOf(run, st.key)->info.licence == "A",
         "variants: \"Pt.\" also tried as \"part\"");
  expect(t.site.asked.size() >= 4 && t.site.asked[0] == on::pageUrl("igres", "yellow-green"),
         "variants: the first spelling first, stopping at the page that matches");
  // The non-ASCII title (the file's name and the page's title both drop it).
  Harness h;
  h.site.page("hassan-boussou-ensemble", "hafz-excerpt", pageHtml(kHafiz));
  const on::Run hr = on::lookup(on::queriesFor(build(measurementOf({kHafizFile}), {}, "h")), h.opts(scratch("hafiz") + "/cache.json"));
  expect(hr.results.size() == 1 && hr.results[0].info.state == "found" && hr.results[0].info.licence == "B" && h.site.asked.size() == 1,
         "non-ASCII: Haf..z - Excerpt is found at hafz-excerpt and matches its page");
}

void testRateLimit() {
  {  // one request at a time, a second apart
    Harness t;
    const auto qs = on::queriesFor(build(measurementOf({kLostFile, kFeltFile}), {}, "gap"));
    t.site.page("felt", "look-at-the-sun", pageHtml(kFelt));
    on::lookup(qs, t.opts(scratch("gap") + "/cache.json"));
    bool spaced = t.requestTimes.size() >= 2;
    for (size_t i = 1; i < t.requestTimes.size(); ++i) spaced = spaced && t.requestTimes[i] - t.requestTimes[i - 1] >= on::kMinGap - 1e-9;
    expect(spaced, "rate: requests at least a second apart");
  }
  {  // 429 with a short Retry-After: waited, then the page
    Harness t;
    t.site.page("felt", "look-at-the-sun", pageHtml(kFelt));
    update::HttpResult busy;
    busy.status = 429;
    busy.retryAfter = 3;
    t.site.sequence[on::pageUrl("felt", "look-at-the-sun")] = {busy};
    const on::Run run = on::lookup(on::queriesFor(build(measurementOf({kFeltFile}), {}, "429")), t.opts(scratch("429") + "/cache.json"));
    bool waited = false;
    for (double w : t.waits) waited = waited || w >= 3.0;
    expect(waited && run.results[0].info.state == "found" && run.urls.size() == 2 && !run.limited,
           "rate limit: a 429 waits its Retry-After and asks again");
  }
  {  // 429 asking for a long wait: the run stops quietly, the rest not looked up
    Harness t;
    update::HttpResult busy;
    busy.status = 429;
    busy.retryAfter = 600;
    t.site.page("felt", "look-at-the-sun", pageHtml(kFelt));
    t.site.sequence[on::pageUrl("felt", "look-at-the-sun")] = {busy};
    const auto qs = on::queriesFor(build(measurementOf({kFeltFile, kStormFile}), {}, "429b"));
    const on::Run run = on::lookup(qs, t.opts(scratch("429b") + "/cache.json"));
    bool none = true;
    for (const auto& r : run.results) none = none && r.info.state.empty();
    double longest = 0;
    for (double w : t.waits) longest = std::max(longest, w);
    expect(run.limited && none && run.urls.size() == 1 && longest < 600, "rate limit: a long Retry-After stops the run, nothing waits for it");
    Saved s;
    expect(!on::apply(s, run.results), "rate limit: nothing is written for songs not looked up");
  }
  {  // a failing request is tried once more
    Harness t;
    update::HttpResult fail;
    fail.status = 503;
    t.site.page("felt", "look-at-the-sun", pageHtml(kFelt));
    t.site.sequence[on::pageUrl("felt", "look-at-the-sun")] = {fail};
    const on::Run run = on::lookup(on::queriesFor(build(measurementOf({kFeltFile}), {}, "retry")), t.opts(scratch("retry") + "/cache.json"));
    expect(run.results[0].info.state == "found" && run.urls.size() == 2, "retry: one more try after a failed request");
  }
}

void testOfflineAndSwitch() {
  const auto qs = on::queriesFor(build(measurementOf({kFeltFile, kStormFile}), {}, "off"));
  {
    Harness t;
    t.site.offline = true;
    const on::Run run = on::lookup(qs, t.opts(scratch("offline") + "/cache.json"));
    bool none = true;
    for (const auto& r : run.results) none = none && r.info.state.empty();
    expect(run.offline && run.urls.size() == 1 && none, "offline: one try, then the run stops quietly; nothing is recorded");
  }
  {
    Harness t;
    t.site.page("felt", "look-at-the-sun", pageHtml(kFelt));
    on::Options o = t.opts(scratch("netoff") + "/cache.json");
    o.networkOff = true;
    const on::Run run = on::lookup(qs, o);
    expect(t.site.asked.empty() && run.results.size() == 2 && run.results[0].info.state.empty(), "no network: nothing is asked for");
  }
  {
    Harness t;
    t.site.page("felt", "look-at-the-sun", pageHtml(kFelt));
    on::Options o = t.opts(scratch("switch") + "/cache.json");
    o.enabled = false;
    const on::Run run = on::lookup(qs, o);
    bool none = true;
    for (const auto& r : run.results) none = none && r.info.state.empty();
    expect(t.site.asked.empty() && none, "switch off: nothing is asked for and nothing recorded");
  }
  {
    Harness t;
    std::atomic<bool> cancel{true};
    on::Options o = t.opts(scratch("cancel") + "/cache.json");
    o.cancel = &cancel;
    const on::Run run = on::lookup(qs, o);
    expect(t.site.asked.empty() && run.cancelled, "cancel: a cancelled run asks for nothing more");
  }
}

void testCache() {
  const std::string cache = scratch("cache") + "/sub/cache.json";
  const auto qs = on::queriesFor(build(measurementOf({kFeltFile}), {}, "cache"));
  Harness t;
  t.site.page("felt", "look-at-the-sun", pageHtml(kFelt));
  on::lookup(qs, t.opts(cache));
  expect(fs::exists(cache), "cache: written in the cache folder (made when missing)");
  Harness t2;  // a site that would answer nothing: the cache answers
  const on::Run hit = on::lookup(qs, t2.opts(cache, 1795000000 + 29 * 86400));
  expect(t2.site.asked.empty() && hit.results[0].cached && hit.results[0].info.licence == "C" && hit.results[0].info.date == on::dateText(1795000000),
         "cache hit: recalculating within 30 days does not ask again (and keeps the date it was read)");
  Harness t3;
  t3.site.offline = true;
  const on::Run offline = on::lookup(qs, t3.opts(cache, 1795000000 + 86400));
  expect(offline.results[0].info.state == "found" && t3.site.asked.empty(), "cache hit: works offline too");
  Harness t4;
  t4.site.page("felt", "look-at-the-sun", pageHtml(kFelt));
  const on::Run stale = on::lookup(qs, t4.opts(cache, 1795000000 + 31 * 86400));
  expect(t4.site.asked.size() == 1 && !stale.results[0].cached, "cache: after 30 days the page is read again");
  expect(on::defaultCachePath().find("tracklib-songs.json") != std::string::npos, "cache: in the user's cache folder");
  expect(on::dateText(0) == "1970-01-01" && on::dateText(1795000000) == "2026-11-18", "dates: YYYY-MM-DD");
}

void testOutputs() {
  Saved s;
  on::Result r;
  r.key = "Felt-Look At The Sun";
  r.info.state = "found", r.info.licence = "C", r.info.url = on::pageUrl("felt", "look-at-the-sun"), r.info.year = "1987";
  r.info.label = "Paper Moon Records", r.info.genres = "Indie Pop, Jangle", r.info.date = "2026-11-28";
  on::Result m;
  m.key = "Nobody Known-Lost Tune";
  m.info.state = "missing", m.info.note = "no song page";
  on::apply(s, {r, m});
  const Report rep = build(measurementOf({kFeltFile, kLostFile}), s, "outputs");
  const std::string xml = spreadsheetXml(rep);
  expect(xml.find("Licence (song page)") != std::string::npos && xml.find(r.info.url) != std::string::npos &&
             xml.find("Paper Moon Records") != std::string::npos,
         "spreadsheet: the licence, the page and the details");
  expect(xml.find("Category from the Tracklib song page.") != std::string::npos && xml.find(">not found<") != std::string::npos,
         "spreadsheet: a fetched category is marked, a missing page says not found");
  const std::string pdf = resultsPdf(rep);
  expect(pdf.find("(Licence: C)") != std::string::npos && pdf.find("/URI (" + r.info.url + ")") != std::string::npos,
         "PDF: \"Licence: C\" with a link to the page");
  expect(pdf.find("Licence details: not found online.") != std::string::npos, "PDF: a missing page is a quiet note");
}

// ---- the app test's fixture ---------------------------------------------------------

int writeFixture(const std::string& dir) {
  fs::create_directories(dir);
  const std::string media = (fs::path(dir) / "media").string();
  using namespace prj;
  Song s = base();
  const std::vector<std::string> names = {baseName(kFeltFile), baseName(kHafizFile), baseName(kStormFile), baseName(kLostFile),
                                          baseName(kOtherFile)};
  int track = 0;
  for (const auto& n : names) {
    const std::string path = writeFile(media, n, 6.0);
    const ObjectId c = audioChannel(s, path, n.substr(0, 12));
    addClip(s, c, 1.0, 2.5, 0.0, track++);
  }
  std::string err;
  if (!saveProject((fs::path(dir) / "tracklib.gridline.json").string(), s, &err)) {
    std::fprintf(stderr, "could not save: %s\n", err.c_str());
    return 1;
  }
  // The stand-in site: <pages>/<artist>/<title>.html (the app's GRIDLINE_TRACKLIB_STANDIN).
  const fs::path pages = fs::path(dir) / "pages";
  auto put = [&](const std::string& a, const std::string& t, const PageData& p) {
    fs::create_directories(pages / a);
    std::ofstream(pages / a / (t + ".html"), std::ios::binary) << pageHtml(p);
  };
  put("felt", "look-at-the-sun", kFelt);
  put("hassan-boussou-ensemble", "hafz-excerpt", kHafiz);
  put("rainbird", "stormdance-pt-1", kStorm);
  std::printf("fixture written to %s\n", dir.c_str());
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 3 && std::strcmp(argv[1], "--fixture") == 0) return writeFixture(argv[2]);
  if (argc >= 3 && std::strcmp(argv[1], "--pdf") == 0) {  // (the results PDF with a found and a missing song, to look at)
    Saved s;
    on::Result r;
    r.key = "Felt-Look At The Sun";
    r.info.state = "found", r.info.licence = "C", r.info.url = on::pageUrl("felt", "look-at-the-sun"), r.info.year = "1987";
    r.info.label = "Paper Moon Records", r.info.genres = "Indie Pop, Jangle", r.info.key = "A minor", r.info.region = "Europe";
    r.info.date = "2026-11-28";
    on::Result m;
    m.key = "Nobody Known-Lost Tune";
    m.info.state = "missing", m.info.note = "no song page";
    on::apply(s, {r, m});
    std::ofstream(argv[2], std::ios::binary) << resultsPdf(build(measurementOf({kFeltFile, kLostFile}), s, "Tracklib example"));
    return 0;
  }
  if (argc >= 3 && std::strcmp(argv[1], "--parse") == 0) {  // (a saved page: what the parser reads from it)
    std::ifstream f(argv[2], std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    const on::Page p = on::parsePage(ss.str());
    std::string genres;
    for (const auto& g : p.genres) genres += (genres.empty() ? "" : ", ") + g;
    std::printf("title: %s\nartist: %s (%s)\nlicence: %s\nyear: %s\ngenres: %s\nkey: %s\nlabel: %s\nregion: %s\n", p.title.c_str(),
                p.artist.c_str(), p.artistSlug.c_str(), p.licence.c_str(), p.year.c_str(), genres.c_str(), p.key.c_str(), p.label.c_str(),
                p.region.c_str());
    return p.readable() ? 0 : 1;
  }
  testSlugs();
  testUrls();
  testQueries();
  testParse();
  testFound();
  testTypedKept();
  testNotFound();
  testLayoutChanged();
  testVariants();
  testRateLimit();
  testOfflineAndSwitch();
  testCache();
  testOutputs();
  return finish();
}
