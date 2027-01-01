// Gridline - J-219: Track Receipt. Which parts of which original songs a
// project samples, so the user can fill in a sample license (for example a
// Tracklib license) and share the right splits when releasing.
//
// What counts is the time of the ORIGINAL that is used: a 2 s part looped for
// 4 minutes counts 2 s; chopped parts add up; the same section taken from
// several stems of one song counts once. One license per original song,
// chosen by length tier (up to 2 s, 15 s or 60 s; more than 60 s from one song
// cannot be licensed).
//
// This module is pure logic (no audio): file-name parsing, range arithmetic,
// the derived-file origin sidecar, the user's saved fields (Song::trackReceipt)
// and the report built from a measurement. The measurement itself (an offline
// render with the sample coverage tap, engine/SampleTap.h) is
// engine/TrackReceiptPass.h; the spreadsheet and PDF writers are
// core/TrackReceiptXml.cpp and core/TrackReceiptPdf.cpp.
//
// A helper, not legal advice: the category and fee come from the user's license and
// are typed in. The share follows from the category and tier (shareRate) unless typed.
#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "Types.h"

namespace gl::receipt {

// ---- file names --------------------------------------------------------------
// Tracklib downloads are named
//   <Artist>-<Title>-<Stem>--<bpm>bpm-<Key>-[Clearance Required][ - Part_N].<ext>
// (the key may be empty). Artist and title may contain hyphens, so the split
// between them (first hyphen) is a best guess the user can correct.
struct NameInfo {
  bool tracklib = false;  // carries the "[Clearance Required]" tag
  std::string song;       // song identity: everything before the last "-<Stem>"
  std::string artist, title, stem, key;
  double bpm = 0;
  int part = 0;           // Part_N (0 = none)
  // A loop cut from the song ("<Stem>--<start>-<end>--<bpm>bpm..."): the
  // original's seconds it holds (loopEnd > loopStart); its uses map onto them.
  double loopStart = 0, loopEnd = 0;
  bool ambiguous = false;    // more than one hyphen before the stem: the artist / title split is a guess
  bool artistKnown = false;  // resplit() matched an artist seen on another file
};
NameInfo parseName(const std::string& pathOrName);
// A better guess for an ambiguous name: the split whose artist is already
// known (lower case) from another file of the project; else unchanged (first hyphen).
NameInfo resplit(NameInfo n, const std::set<std::string>& knownArtists);
std::string lowerText(std::string s);
// File name without folders ("a/b/c.wav" -> "c.wav").
std::string baseName(const std::string& path);
// K-321o: accents composed (a Latin letter + combining marks -> the precomposed letter, as NFC does
// for them), so a name a Mac gave back decomposed reads as the same name (ReceiptNfc.cpp).
std::string composeAccents(const std::string& s);

// ---- song identity of other file names (ReceiptSongNames.cpp) ----------------------
// Sample files that are not named like store downloads still often carry the song they come
// from inside a lot of noise: "VOCALS_86BPM_GMinor_VBV3_bless_ya_life.wav". The identity is
// what is left of the name once that noise is taken out, so stems of one song group together
// and different songs stay apart:
//   1. the extension and folders go; the name is split into words at anything that is not a
//      letter, a digit or "#" (a "." between digits stays: "98.00bpm");
//   2. these words are left out: tempo ("86bpm", "bpm 98", "98.00bpm"), keys ("GMinor",
//      "Dmaj", "C#min", "G minor"; short keys such as "Bm" or "F#" only next to a tempo or the
//      word "key"), stems and sections ("vocals", "drums", "master", "chorus", ...), takes and
//      versions ("take 2", "v3"), part numbers ("part 2": kept as the part, a timeline of its
//      own), store notes ("clearance required", "royalty free") and pack codes (up to four
//      letters then up to three digits: "VBV3", "SP404");
//   3. the words left, in order, are the song: two names group only when these are the same.
//      Fewer than two words left (and no single word of five letters or more): no identity,
//      the file stays on its own as before.
// Two titles that differ in any word ("bless ya life", "mike ransom world wide") never group.
struct SongIdentity {
  std::string key;      // lower case words joined by spaces ("bless ya life"); "" = none
  std::string title;    // the same words as written in the name ("bless ya life")
  // The words left out, as written, with why: "tempo", "key", "stem", "version", "part", "note", "code".
  std::vector<std::pair<std::string, std::string>> dropped;
  bool clearance = false;  // the name says "clearance required" (in any spelling)
  int part = 0;            // "part 2", "pt2": a part of a long song (its own timeline); 0 = none
};
SongIdentity songIdentity(const std::string& pathOrName);

// ---- ranges (seconds) ----------------------------------------------------------
struct Range {
  double a = 0, b = 0;  // [a, b)
  bool operator==(const Range& o) const { return a == o.a && b == o.b; }
};
using Ranges = std::vector<Range>;
// Sorted, merged (ranges closer than `join` seconds become one).
Ranges unite(Ranges r, double join = 0.0005);
double total(const Ranges& r);
// "1:05.3" (minutes, seconds to 0.1 s).
std::string timeText(double seconds);
// A time range as every Track Receipt page writes it: "0:01.0–0:12.0" (an en dash, no spaces).
std::string rangeText(double a, double b);
// "0:01.0-0:03.0, 0:10.5-0:12.0"; "" when empty.
std::string rangesText(const Ranges& r);
// Seconds as "12.3".
std::string secondsText(double seconds);
// Parses ranges typed as "m:ss.s-m:ss.s" or "s-s", separated by commas; false on a syntax error.
bool parseRanges(const std::string& text, Ranges& out);

// ---- tiers -------------------------------------------------------------------
inline constexpr double kMaxLicensable = 60.0;
// A voice's cue block (what it reads in its block before it jumps to where it plays: a deck
// cueing, a slice retrigger) is not counted when shorter than this (seconds). K-321: the tap
// flags cue blocks, so other short reads count (a stutter, grains far apart); uses made without
// the tap (Use::measured false) still leave out every read shorter than this.
inline constexpr double kMinHeard = 0.01;
// The tier to choose: 2, 15 or 60 (seconds); 0 when over 60 s (not licensable).
// Rounded to 0.1 s first, like the figures shown.
int tierFor(double seconds);
// The revenue share in percent of a license of category "A", "B" or "C" at tier 2, 15 or 60;
// -1 for anything else.
double shareRate(const std::string& category, int tier);

// ---- derived files: origin sidecar ("<file>.origin.json") -------------------------
// Written when Gridline makes a file from another one (an edit, a separated
// stem, a slice, a render), so uses of the new file map back to the original.
struct Origin {
  std::string source;      // the original file
  double start = 0;        // where the derived file's first second sits in the source (seconds)
  double end = -1;         // end of the source part (seconds); -1 = start + derived length x speed
  double speed = 1;        // source seconds per derived second
  bool reverse = false;    // the derived file plays the part backwards
  bool rangeKnown = true;  // false: made from the source, but which part is not known (renders)
  std::string kind;        // "edit", "stem", "slice", "render", ... (shown)
  std::vector<std::string> sources;  // renders: every file that went into it
};
std::string originPath(const std::string& file);
bool writeOrigin(const std::string& file, const Origin& o);
bool readOrigin(const std::string& file, Origin& o);

// ---- what the user typed (saved in Song::trackReceipt) ----------------------------
// What the song's public page on the store says (TracklibLookup.h fills it while Calculate runs).
struct OnlineInfo {
  std::string state;     // "found", "missing" (no page for the song) or "" (not looked up)
  std::string url;       // the song page ("https://www.tracklib.com/songs/artists/<artist>/<title>")
  std::string licence;   // the licence category on the page ("C")
  std::string year, genres, key, label, region;  // as shown (genres joined with ", ")
  std::string date;      // when it was read (YYYY-MM-DD)
  std::string note;      // "missing": why, in a few words ("no song page", "the page looks different")
  bool operator==(const OnlineInfo& o) const {
    return state == o.state && url == o.url && licence == o.licence && year == o.year && genres == o.genres && key == o.key &&
           label == o.label && region == o.region && date == o.date && note == o.note;
  }
};
struct SongFields {
  std::string artist, title;   // empty = from the file name
  std::string category;        // "A", "B", "C" or ""
  std::string share;           // revenue share in percent, as typed ("10")
  std::string fee;             // license fee, as typed
  std::string tier;            // tier the user chose ("" = the suggested one)
  std::string holders;         // rights holders (master / publishing), free text
  // K-321: what the licence of this song is counted on: "" = what is read, "heard" = what is heard.
  std::string basis;
  // "online": `category` was filled from the song page (not typed); choosing a category clears it.
  std::string categoryFrom;
  OnlineInfo online;  // what the song page says (never typed)
  bool operator==(const SongFields& o) const {
    return artist == o.artist && title == o.title && category == o.category && share == o.share && fee == o.fee && tier == o.tier &&
           holders == o.holders && basis == o.basis && categoryFrom == o.categoryFrom && online == o.online;
  }
};
struct FileFields {
  int ticked = -1;   // -1 automatic (Tracklib names), 0 no, 1 yes
  std::string song;  // song key this file belongs to ("" = automatic)
  // Parts of the file the user says are used ("0:01.0-0:03.0, 0:10-0:12"): replaces the
  // estimate of uses Gridline cannot measure (inside third-party plugins). "" = the estimate.
  std::string ranges;
  // K-321: a length the user says is used, when the parts are not known ("4.5"; "" = none), and
  // what the user entered per use the receipt cannot measure, by "<owner>:<slot>" (parts as in
  // `ranges`, or seconds). The per-file `ranges` above stays as it was.
  std::string seconds;
  std::map<std::string, std::string> uses;
  bool operator==(const FileFields& o) const {
    return ticked == o.ticked && song == o.song && ranges == o.ranges && seconds == o.seconds && uses == o.uses;
  }
};
struct Writer {
  std::string name, role, pro, ipi, share;  // share: percent of your part, as typed
  bool operator==(const Writer& o) const { return name == o.name && role == o.role && pro == o.pro && ipi == o.ipi && share == o.share; }
};
struct Release {
  std::string title, performer, licensee, isrc, date, distributor;  // date: YYYY-MM-DD
  bool operator==(const Release& o) const {
    return title == o.title && performer == o.performer && licensee == o.licensee && isrc == o.isrc && date == o.date &&
           distributor == o.distributor;
  }
};
struct Saved {
  std::map<std::string, SongFields> songs;  // by song key
  std::map<std::string, FileFields> files;  // by file path
  // Songs the user merged: song key -> the song key it is counted with (chains are followed).
  // A file kept on its own has FileFields::song "file:<path>" (kOwnSong).
  std::map<std::string, std::string> merges;
  Release release;
  std::vector<Writer> writers;
  // K-322: the keys this version does not know (a newer Gridline's), kept so an edit here never
  // erases them: compact JSON of the saved object without the known keys ("" = none). The top
  // level, each song, each file and the release keep theirs (a writer's own unknown keys are not
  // kept: writers are a list that is edited by position).
  std::string unknown;
  // K-321: the project's own trail, by SHA-256 of the file's bytes (the key collab names its
  // copies by): the original file name of a file (Tracklib names survive a rename to the hash),
  // and the origin of a derived file (compact JSON as in the sidecar, sources as "sha256:<hex>"
  // where known), used when the sidecar is missing.
  std::map<std::string, std::string> names, origins;
  // K-321: the Heard settings ("" = default: the floor in dBFS as typed, "-60") and the kept
  // receipt versions (compact JSON each, the newest last).
  std::string heardFloor;
  std::vector<std::string> snapshots;
  // K-321i: what a project file sounds like, by its SHA-256 (compact JSON each, ReceiptMatch.h): a
  // match proposed, used (then also an origin of kind "match" above) or turned down.
  std::map<std::string, std::string> matches;
  bool operator==(const Saved& o) const {
    return songs == o.songs && files == o.files && merges == o.merges && release == o.release && writers == o.writers &&
           unknown == o.unknown && names == o.names && origins == o.origins && heardFloor == o.heardFloor && snapshots == o.snapshots &&
           matches == o.matches;
  }
  bool empty() const;
};
std::string savedToJson(const Saved& s);  // compact; "" when empty
Saved savedFromJson(const std::string& json);
// (K-322: savedToJson(savedFromJson(j)) == j for any j savedToJson wrote, unknown keys included.)
// The fields of a file, matched by path, else (K-321) by "sha256:<hash>" when the hash is
// known, else by file name.
FileFields fileFields(const Saved& s, const std::string& path, const std::string& hash = {});
// The same to change: the file's own entry, which starts from what fileFields() finds. A collab session's
// file ("Audio/<hash>.wav") goes by its hash, so the others in the session never get this computer's folder.
FileFields& fileFieldsFor(Saved& s, const std::string& path, const std::string& hash = {});
// The song key of a file the user keeps on its own ("file:<path>"; a session's file: "file:sha256:<hash>").
inline constexpr const char* kOwnSong = "file:";
std::string ownSongKey(const std::string& path);
// `key` after the user's merges (a merge loop stops where it would repeat).
std::string mergedSong(const Saved& s, const std::string& key);
// The user counts song `from` with song `into` (a merge on the way back from `into` to `from`
// is undone first, so there is never a loop).
void mergeSong(Saved& s, const std::string& from, const std::string& into);
// Undoes every merge into `key`.
void unmergeInto(Saved& s, const std::string& key);
// The user keeps the files of song `key` apart: each is a song of its own, and the merges into
// and out of `key` are undone.
void keepApart(Saved& s, const std::string& key, const std::vector<std::string>& paths);

// ---- measurement (engine/TrackReceiptPass.h fills it) -------------------------------
struct Use {
  std::string file;        // path
  ObjectId owner = kNoId;  // channel / clip / mixer track
  std::string where;       // "Channel 3 'Chops' (Sampler)", "Playlist track 2, audio clip"
  int64_t plays = 0;       // starts (notes, clips)
  double bar0 = 0, bar1 = 0;  // first / last bar heard (1-based; 0 = unknown)
  Ranges ranges;           // file seconds read
  bool muted = false;      // not counted: muted or silent
  bool estimated = false;  // counted from the settings, not measured (whole file for analysers)
  std::string note;
  bool measured = false;   // K-321: ranges from the tap, cue blocks already left out (see kMinHeard)
  // K-321f: how its figure is known: measured, not measurable (inside a third-party plugin, a file
  // an effect reads whole: the whole file counts), or what the user entered for it (parts, or a
  // length without a place). Not measured uses carry hints for the entry, and their place in the
  // plugin ("<owner>:<slot>", ReceiptEntered.h: the key FileFields::uses keeps entries by).
  enum class Source { Measured, NotMeasured, EnteredRanges, EnteredSeconds };
  Source source = Source::Measured;
  int slot = -1;  // the plugin's slot on its owner (-1: the channel's instrument)
  struct Hint {
    int64_t notes = 0;        // notes its channel plays (song mode: as placed; patterns: once each)
    double noteSeconds = 0;   // their total length, song seconds
    double upperBound = 0;    // at most this much of the file at its own speed (0 = not known)
    std::string standIn;      // the plugin a stand-in plays for ("" = none)
  };
  Hint hint;
  // (K-321g fills these:)
  double playSeconds = 0;  // song seconds it sounded while reading (every play counted)
  struct Detail {
    int pitched = 0;                       // pitch reports (0 = pitch not known)
    double semisMin = 0, semisMax = 0;     // pitch in semitones
    double speedMin = 0, speedMax = 0;     // source seconds per song second (0 = not known)
    double reversed = 0;                   // share of the reads played backwards (0..1)
    int chops = 0;                         // jumps inside a voice
    double avgRead = 0;                    // seconds per read between jumps
    std::vector<std::string> effects;      // effect categories on the way to the output
    int recognisable = -1;                 // 0..100 (-1 = not scored)
    std::vector<std::string> reasons;      // what the score took off (English, N_: translate to show)
    std::vector<int> reasonPoints;         // and how much each took off
  };
  Detail detail;
  // When in the song it read (song seconds from the arrangement's start), for the marker areas:
  // `timed` from the tap's segments (song seconds a..b read the file from srcA to srcB; srcB <
  // srcA: backwards); else `spans`, the song seconds it sounded, only roughly (first to last
  // read, or where its channel's patterns play). Neither: not known (it counts in every area).
  struct Timed {
    double a = 0, b = 0, srcA = 0, srcB = 0;
  };
  std::vector<Timed> timed;
  Ranges spans;
  // K-321h: the file seconds heard in the mix (a part of `ranges`), when known (heardKnown).
  Ranges heard;
  bool heardKnown = false;
};
// A marker area of the arrangement (core/MarkerAreas.h), in song seconds [a, b).
struct Area {
  std::string name;   // the marker's name ("" = before the first marker, or unnamed)
  double a = 0, b = 0;
  int bar0 = 0, bar1 = 0;  // first and last bar (1-based)
  bool beforeFirst = false;  // the stretch before the first marker
};
struct FileIn {
  std::string path;
  double seconds = 0;  // decoded length (0 = unknown)
  bool exists = true;
  bool derived = false;       // an origin sidecar was found
  std::vector<Origin> chain;  // file -> its source -> ... (chain.back().source is the original)
  // K-321: SHA-256 of the file ("" = not hashed), and the trail by version 2 maps: every
  // origin on it, by file (empty when no file on the trail has maps: the chain above is used).
  std::string hash;
  std::map<std::string, std::string> trail;  // file -> its origin (compact JSON, ReceiptOrigin.h)
};
// The origin chain of `file` (an edit of a stem of X: [edit -> stem, stem -> X]).
// Empty when the file has no sidecar.
std::vector<Origin> originChain(const std::string& file);
// Maps file seconds through an origin chain onto the original; false when a
// step's range is not known. `fileSeconds` is the length of the first file.
bool mapThrough(const std::vector<Origin>& chain, double fileSeconds, Ranges& r);
struct Measurement {
  std::vector<FileIn> files;
  std::vector<Use> uses;
  std::vector<std::string> warnings;
  bool cancelled = false;
  std::string mode;  // "song", "patterns"
  std::vector<Area> areas;  // the arrangement's marker areas (song mode); empty = no markers
  // K-321h: the Heard pass (engine/TrackReceiptHeard.h), when it ran.
  struct Heard {
    bool ran = false;
    double floorDb = -60;     // the floor used (dBFS)
    double nullDb = -200;     // the mix against itself (the loudest window)
    bool raised = false;      // the mix did not null: the floor was raised to nullDb + 6 dB
    std::vector<std::string> songs;       // song keys measured
    std::vector<std::string> unsilenced;  // songs whose files could not be silenced (Heard = Read)
  } heard;
};

// ---- the report ------------------------------------------------------------------
struct FileRow {
  std::string path, name;
  NameInfo info;
  bool ticked = false, autoTicked = false;
  std::string song;          // song key ("" = none)
  double seconds = 0;
  bool exists = true;
  Ranges used;               // file seconds used (counted uses)
  double usedSeconds = 0;
  bool derived = false;      // has an origin sidecar
  Origin origin;
  std::string originNote;    // "derived from X" / "derived from X, range unknown"
  int part = 0;              // the song timeline this file maps onto
  bool unknownRange = false; // derived, part of the original not known
  bool estimated = false;    // some use is not measured (third-party plugin, analyser): whole file unless typed
  bool manual = false;       // the user typed the ranges (FileFields::ranges)
  std::vector<Use> uses, muted;
  SongIdentity identity;     // the song its name names (other names than store downloads)
  std::string songTitle;     // how its song is shown (also when nothing of it is counted)
  std::string autoSong;      // its song before the user's merges (`song` is after them)
  bool ownSong = false;      // the user keeps it on its own
  // K-321f: lengths the user entered for its uses (counted without a place), and whether some use
  // still counts the whole file (not measured, nothing entered).
  double enteredSeconds = 0;
  bool wholeFile = false;
  std::vector<std::string> badEntries;  // where an entry is neither parts nor a length (Use::where)
  std::string hash;  // K-321j: SHA-256 of the file ("" = not hashed), as FileIn::hash
};
struct RangeFrom {
  Range r;                        // a merged range of the original
  std::vector<std::string> from;  // the uses it came from ("Playlist track 2 (Master)", ...)
  bool estimated = false;         // some of it is not measured (third-party plugin, analyser)
  // K-321f: how it is known (the least certain of its uses: Not measured, then entered, then measured).
  Use::Source source = Use::Source::Measured;
  std::vector<ObjectId> owners;   // K-321m: the clips / channels / mixer tracks of its uses (to go to them)
};
struct Timeline {
  int part = 0;        // Part_N; -1 = derived files of unknown range
  double length = 0;   // longest known file on it (seconds)
  Ranges used;         // seconds of the original used
  std::vector<RangeFrom> parts;  // `used` with where each range came from
  double seconds = 0;
  // K-321 (filled by later stages): what of `used` is heard, and lengths the user entered.
  Ranges heard;
  double heardSeconds = 0;
  bool heardKnown = false;
  double enteredSeconds = 0;
  std::string wave;  // K-321m: the file whose waveform is drawn under it (its longest original, "" = none)
  bool operator==(const Timeline& o) const { return part == o.part && length == o.length && used == o.used && seconds == o.seconds; }
};
struct SongRow {
  std::string key, artist, title;
  std::string sourceName;          // an original file name of this song (to find it again on the store)
  bool checkName = false;          // the artist / title split is a guess: check it
  std::vector<std::string> stems;  // stems used (names)
  std::vector<std::string> files;  // paths of the files counted
  std::vector<Timeline> timelines;
  double seconds = 0;   // licensed amount: sum over timelines, to 0.1 s
  int tier = 0;         // suggested tier (2 / 15 / 60; 0 = over the limit)
  bool over = false;    // more than 60 s: not licensable
  SongFields fields;
  double share = -1;    // the share in force: fields.share, else autoShare (-1 = none yet)
  double autoShare = -1;  // the share the category and tier give (-1 = no category, nothing played or over 60 s)
  int64_t plays = 0;
  // K-321g: "Plays in your song", beside the licence figure `seconds` ("Used from the original",
  // unchanged): the song seconds its measured uses sound (every play counted), the song seconds two
  // or more of its files sound at once, and how it is transformed (its measured uses together).
  double playSeconds = 0;
  double overlap = 0;
  Use::Detail detail;
  bool playPartial = false;  // some counted use is not measured: its plays are not in playSeconds
  std::vector<std::string> warnings;
  // K-321h: what is heard of it in the mix (-1: not measured), and whether its licence figure
  // (`seconds`, tier, share) is counted on what is heard (SongFields::basis "heard").
  double heardSeconds = -1;
  bool heardBasis = false;
  double readSeconds = -1;   // with heardBasis: what is read (`seconds` is then what is heard)
  bool heardUnsure = false;  // its files could not be silenced: heard counts what is read
  bool grouped = false;  // files with different names counted as this one song (by their names)
  bool merged = false;   // the user merged another song into this one
};
// What of each song one marker area uses.
struct AreaFile {
  std::string path, name;
  double seconds = 0;      // seconds of the file used in the area
  double playSeconds = 0;  // song seconds it sounds in the area
};
struct AreaSong {
  std::string key, artist, title;
  double seconds = 0;      // seconds of the original used in the area, to 0.1 s (as SongRow::seconds)
  double playSeconds = 0;  // song seconds some file of it sounds in the area
  int tier = 0;
  bool over = false;
  bool rough = false;      // when some of it plays is only known roughly: counted in each area it may play in
  bool estimated = false;  // some of it is not measured (inside a plugin): whole file
  std::vector<AreaFile> files;
};
struct AreaRow {
  Area area;
  std::vector<AreaSong> songs;  // in the order of Report::songs; only songs used in the area
};
struct Report {
  std::string project;
  std::vector<FileRow> files;  // every audio file the project uses
  std::vector<SongRow> songs;  // ticked files grouped by original song
  Saved saved;
  double totalShare = 0;       // sum of the shares filled in
  bool sharesComplete = false; // every song has a share
  std::vector<std::string> warnings;
  std::string mode;
  std::vector<AreaRow> areas;  // one per marker area; empty without markers (the whole song is one section)
};
Report build(const Measurement& m, const Saved& saved, const std::string& projectName);

// Report dates: every 6 months from the release date (YYYY-MM-DD), `count` of them;
// empty when the date does not parse.
std::vector<std::string> reportDates(const std::string& releaseDate, int count);
// A share typed by the user ("10", "10 %", "12.5") as a number; -1 when empty or not a number.
double parseShare(const std::string& s);

// An area's name in the outputs: its marker's name, "Before the first marker" or "Area N"
// (index from 0); its bars ("bars 1-16", "bar 3").
std::string areaName(const Area& a, size_t index);
std::string areaBars(const Area& a);

// ---- outputs --------------------------------------------------------------------
// "<projectname>_trackreceipt.xml"
std::string receiptFileName(const std::string& projectName);
std::string resultsFileName(const std::string& projectName);  // "<projectname>_trackreceipt.pdf"
struct Diff;  // ReceiptSnapshot.h
// K-321k: what an export holds beyond the licence figures. The defaults give the same bytes as the
// one-argument writers (the 0.7.9 spreadsheet and PDF, the 0.8.0 CSV).
struct ExportOptions {
  // How each sample is used: plays, heard, what the licence is based on, how the uses are known,
  // pitch, speed, reversed, chops, effects, recognisable (columns appended after the old ones), a
  // "Not measured" sheet / section, and with `changes` a "Changes" sheet / page.
  bool detail = false;
  const Diff* changes = nullptr;  // with detail: the open comparison (nullptr = none)
  std::string changesFrom;        // what it compares with ("2026-12-18 15:30", a file's name)
  std::string date;               // the PDF's date, YYYY-MM-DD ("" = today)
};
// SpreadsheetML 2003 (opens in Excel and LibreOffice): Licences, Usage, Areas (with markers), Release, Splits;
// with detail: Not measured, Changes.
std::string spreadsheetXml(const Report& r);
std::string spreadsheetXml(const Report& r, const ExportOptions& o);
// The styled results document (PDF 1.4, vector only, standard fonts).
std::string resultsPdf(const Report& r);
std::string resultsPdf(const Report& r, const ExportOptions& o);
// One line of the Usage sheet (and of the CSV's file section): a use of a file, or the file alone
// when it never plays. Text as shown; `starts` 0 = blank.
struct UsageLine {
  std::string song, file, stem, where, bars, filePart, originalPart, counted;
  int64_t starts = 0;
};
std::vector<UsageLine> usageLines(const Report& r);
// K-321k: "<projectname>_trackreceipt.csv"
std::string csvFileName(const std::string& projectName);
// K-321k: the receipt as CSV (RFC 4180, UTF-8 with a byte order mark, CRLF rows): a title, the format,
// one row per song and range of its original, then one row per file use (as the Usage sheet).
// A text cell that starts like a formula (= + - @) gets a leading apostrophe, so it stays text.
std::string receiptCsv(const Report& r);
std::string receiptCsv(const Report& r, const ExportOptions& o);
// K-321k: one song's detail as the exports write it (English, as every export's text). Numbers are
// -1 when not known; texts "" when there is nothing to say.
struct DetailCells {
  double plays = -1;          // seconds it sounds in the song (-1: nothing played)
  bool playsPartial = false;  // some use is not measured: its plays are not in `plays`
  double heard = -1;          // seconds heard in the mix (-1: not measured)
  std::string basis;          // "What is heard" / "What is read"
  std::string source;         // "Measured", "Not measured", "Entered" (several joined with ", ")
  std::string pitch, speed;   // "+2.0 st", "-1.0 to +3.0 st"; "x1.25", "x0.90 to x1.10" ("" = its own)
  double reversed = -1;       // percent of the reads played backwards
  int chops = -1, recognisable = -1;
  std::string effects;        // ", " joined
};
DetailCells detailCells(const Report& r, const SongRow& s);
// K-321k: each use that is not measured (a third-party plugin, an analyser), with its hint and what is entered.
struct NotMeasuredLine {
  std::string song, file, where, standIn, entered;
  int notes = 0;
  double noteSeconds = 0, atMost = 0;  // atMost 0 = not known
};
std::vector<NotMeasuredLine> notMeasuredLines(const Report& r);
// K-321k: an open comparison as rows: what changed, for which song or file, before, after.
struct ChangeLine {
  std::string change, item, what, before, after;
};
std::vector<ChangeLine> changeLines(const Diff& d);
// K-321k: the format of the spreadsheet and CSV. 2 = 0.8.0 (columns are only ever appended).
constexpr int kReceiptFormat = 2;

}  // namespace gl::receipt
