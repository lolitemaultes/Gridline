// Gridline — K-560: the Sheet music window (SheetMusicUi.h).
#include "SheetMusicUi.h"
#include <SDL_opengl.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iterator>
#include "../../third_party/imgui/imgui.h"
#include "../core/HeldFeatures.h"
#include "../core/I18n.h"
#include "../core/MusicXml.h"
#include "../core/Project.h"
#include "../core/ProjectFiles.h"
#include "../core/ScorePart.h"
#include "../core/SheetPaper.h"
#include "../core/SheetSong.h"
#include "../engine/Export.h"
#include "A11yTree.h"
#include "App.h"
#include "CollabUi.h"
#include "ContextMenus.h"
#include "DialogLayout.h"
#include "GlEpoch.h"
#include "HarmonyUi.h"
#include "Keys.h"
#include "PixelGrid.h"
#include "Theme.h"
#include "Widgets.h"
#include "WrittenFor.h"

namespace gl::sheetmusicui {
namespace fs = std::filesystem;

namespace {

struct Dlg {
  bool open = false, front = false;
  int one = 0;                 // one part, not the whole song
  ObjectId channel = kNoId;
  int written = -1000;         // the part's instrument; -1000: the channel's own
  char title[256] = {}, composer[256] = {};
  std::string titleWas, composerWas;  // what the song said when they were filled in
  size_t page = 0;
  float wheel = 0;
} gDlg;

struct FontFiles {
  std::string folder;
  const unsigned char* more = nullptr;
  size_t moreSize = 0;
  bool tried = false;
  sheet::Fonts fonts;
} gFonts;

bool gLetterRegion = false;

// The pages as they are shown, made again when anything they show changes.
struct Made {
  // The song as it was last read. An edit is waited out (kPause): a long song takes a while to write.
  bool read = false;
  uint64_t revision = 0, seen = 0;
  Tick patternAt = 0, seenAt = 0;
  ObjectId pattern = kNoId;
  double since = 0;                 // when `seen` was first seen
  std::vector<ObjectId> channels;   // those with something to write
  std::string key;                  // what the window asked for
  bool stale = true;                // the song was read again since
  sheet::Sheet sheet;
  sheet::Paper paper;
  size_t picturePage = 0;
  float pictureScale = 0;
  GLuint tex = 0;
  uint64_t epoch = 0;
  int texW = 0, texH = 0;
  int made = 0, painted = 0, listed = 0;  // (dev: how often)
} gMade;

void keep(char* to, size_t size, const std::string& s) {
  size_t n = std::min(s.size(), size - 1);
  while (n < s.size() && n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;  // never half a letter
  std::memcpy(to, s.data(), n);
  to[n] = 0;
}

std::string songTitle(const App& a) {
  if (std::string shared = collabui::projectTitle(a); !shared.empty()) return shared;
  const std::string& t = a.doc.song().info.title;
  if (!t.empty() && t != "Untitled") return t;
  return a.projectFile().empty() ? std::string() : projectStemOf(a.projectFile());
}

bool letterPaper(const App& a) {
  const std::string kept = a.settings.getString("sheet.paper");
  return kept.empty() ? gLetterRegion : kept == "letter";
}

bool asMusicXml(const App& a) { return a.settings.getString("sheet.format") == "musicxml"; }

const sheet::Fonts& fonts() {
  if (!gFonts.tried && !gFonts.folder.empty()) {
    gFonts.fonts.music.load((fs::u8path(gFonts.folder) / "Bravura.otf").u8string());
    gFonts.fonts.regular.load((fs::u8path(gFonts.folder) / "Inter-Regular.ttf").u8string());
    gFonts.fonts.bold.load((fs::u8path(gFonts.folder) / "Inter-Bold.ttf").u8string());
    if (gFonts.more) gFonts.fonts.more.use(gFonts.more, gFonts.moreSize);
  }
  gFonts.tried = true;
  return gFonts.fonts;
}

const WrittenFor* writtenFor(int semitones) {
  for (const auto& w : kWrittenFor)
    if (w.semitones == semitones) return &w;
  return nullptr;
}

const Channel* channelOf(const App& a) { return a.doc.song().channel(gDlg.channel); }
int writtenNow(const App& a) {
  const Channel* const c = channelOf(a);
  return gDlg.written != -1000 ? gDlg.written : c ? c->scoreWritten : 0;
}

// "Clarinet in B flat", unless its name says so itself.
std::string partName(const App& a) {
  const Channel* const c = channelOf(a);
  if (!c) return {};
  const auto* const w = writtenFor(writtenNow(a));
  if (!w || !*w->title) return c->name;
  char suffix[64];
  std::snprintf(suffix, sizeof suffix, i18n::tr(w->title), "");
  std::string plain = suffix;
  if (const size_t flat = plain.find("\xE2\x99\xAD"); flat != std::string::npos) plain.replace(flat, 3, "b");
  auto ends = [&](const std::string& s) { return !s.empty() && c->name.size() > s.size() && c->name.compare(c->name.size() - s.size(), s.size(), s) == 0; };
  if (ends(suffix) || ends(plain)) return c->name;
  char b[512];
  std::snprintf(b, sizeof b, i18n::tr(w->title), c->name.c_str());
  return b;
}

// Reads the song again once it has changed and the edits pause, or `now`.
constexpr double kPause = 0.25;
void read(App& a, bool now) {
  Made& m = gMade;
  const uint64_t revision = a.doc.shapeRevision();  // (a knob's turn writes no other notes)
  const Tick at = harmonyui::patternOrigin(a, a.curPattern);
  if (revision != m.seen || at != m.seenAt) m.seen = revision, m.seenAt = at, m.since = ImGui::GetTime();
  if (m.read && m.pattern == a.curPattern) {
    if (m.revision == revision && m.patternAt == at) return;
    if (!now && ImGui::GetTime() - m.since < kPause) return;
  }
  m.read = m.stale = true;
  m.revision = revision, m.patternAt = at, m.pattern = a.curPattern;
  m.channels = sheet::channelsWithNotes(a.doc.song(), a.curPattern);
  ++m.listed;
}

// The pages for what is chosen now.
void make(App& a) {
  const Song& s = a.doc.song();
  const std::vector<ObjectId>& channels = gMade.channels;
  sheet::Choice c;
  if (gDlg.one) {
    if (std::find(channels.begin(), channels.end(), gDlg.channel) == channels.end()) {
      gDlg.channel = std::find(channels.begin(), channels.end(), a.selChannel) != channels.end() ? a.selChannel : channels.empty() ? kNoId : channels[0];
      gDlg.written = -1000;
    }
    c.channel = gDlg.channel, c.written = writtenNow(a);
  }
  c.pattern = gMade.pattern;
  c.patternAt = gMade.patternAt;
  c.keyRoot = a.piano.scaleRoot, c.keyScale = a.piano.scale;
  sheet::Look look;
  if (letterPaper(a)) look.width = sheet::kLetterWide, look.height = sheet::kLetterHigh;
  look.title = gDlg.title, look.composer = gDlg.composer;
  if (gDlg.one) look.part = partName(a);
  look.tempo = a.settings.getBool("sheet.tempo"), look.chords = a.settings.getBool("sheet.chords");
  look.words = a.settings.getBool("sheet.words"), look.barNumbers = a.settings.getBool("sheet.barNumbers");
  std::string key;
  for (const long long v : {static_cast<long long>(gDlg.one), static_cast<long long>(c.channel), static_cast<long long>(c.written), static_cast<long long>(c.keyRoot), static_cast<long long>(c.keyScale),
                            static_cast<long long>(look.width), static_cast<long long>(look.tempo), static_cast<long long>(look.chords), static_cast<long long>(look.words),
                            static_cast<long long>(look.barNumbers)})
    key += std::to_string(v) + " ";
  key += look.title + "\n" + look.composer + "\n" + look.part;
  if (key == gMade.key && !gMade.stale) return;
  if (key != gMade.key) {  // another choice does not wait, and shows the song as it is
    gMade.key = key;
    const int was = gMade.listed;
    read(a, true);
    if (gMade.listed != was) return make(a);  // (its channels may be others now)
  }
  gMade.stale = false;
  gMade.sheet = gDlg.one && c.channel == kNoId ? sheet::Sheet{} : sheet::write(s, c);
  gMade.paper = gMade.sheet.empty() || !fonts().ok() ? sheet::Paper{} : sheet::paper(gMade.sheet, look, fonts());
  gMade.pictureScale = 0;
  ++gMade.made;
}

// Something to save: a MusicXML file needs no font.
bool canSave(bool xml) { return xml ? !gMade.sheet.empty() : !gMade.paper.pages.empty(); }

// The page's picture, one of its pixels to each of the screen's.
ImTextureID picture(float scale) {
  if (gMade.tex && gMade.epoch != glepoch::current()) gMade.tex = 0, gMade.pictureScale = 0;
  if (gMade.pictureScale == scale && gMade.picturePage == gDlg.page && gMade.tex) return static_cast<ImTextureID>(gMade.tex);
  const outline::Coverage pic = sheet::picture(gMade.paper, gDlg.page, scale);
  if (pic.width <= 0 || pic.height <= 0) return ImTextureID_Invalid;
  std::vector<uint8_t> rgba(pic.px.size() * 4, 255);
  for (size_t i = 0; i < pic.px.size(); ++i) rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = static_cast<uint8_t>(255 - pic.px[i]);
  GLint last = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &last);
  if (!gMade.tex) glGenTextures(1, &gMade.tex);
  glBindTexture(GL_TEXTURE_2D, gMade.tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, pic.width, pic.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(last));
  gMade.texW = pic.width, gMade.texH = pic.height;
  gMade.epoch = glepoch::current(), gMade.pictureScale = scale, gMade.picturePage = gDlg.page;
  ++gMade.painted;
  return static_cast<ImTextureID>(gMade.tex);
}

void close() {
  gDlg.open = false;
  if (gMade.tex && gMade.epoch == glepoch::current()) glDeleteTextures(1, &gMade.tex);
  const int made = gMade.made, painted = gMade.painted, listed = gMade.listed;
  gMade = Made{};
  gMade.made = made, gMade.painted = painted, gMade.listed = listed;
}

std::string fileName(const App& a) {
  std::string n = gDlg.title;
  if (n.empty()) n = songTitle(a);
  if (n.empty()) n = "Untitled";
  if (const Channel* const c = channelOf(a); gDlg.one && c && !c->name.empty()) n += " - " + c->name;
  return safeFileName(n);
}

bool save(App& a, const std::string& path, bool xml) {
  read(a, true);  // (an edit that was just made is in the file)
  make(a);
  if (!canSave(xml)) return false;
  const std::string title = gDlg.title[0] ? std::string(gDlg.title) : songTitle(a);
  std::string err;
  std::string file;
  if (xml) {
    musicxml::About about;
    about.title = gDlg.title, about.composer = gDlg.composer;
    if (gDlg.one) about.part = partName(a);
    about.tempo = a.settings.getBool("sheet.tempo"), about.chords = a.settings.getBool("sheet.chords"), about.words = a.settings.getBool("sheet.words");
    file = musicxml::write(gMade.sheet, about);
  } else file = sheet::pdf(gMade.paper, title);
  if (!writeFileAtomic(path, file, &err)) {
    a.notify(std::string(i18n::tr("The sheet music could not be saved")) + ": " + err, true);
    return false;
  }
  char b[512];
  std::snprintf(b, sizeof b, i18n::tr("Saved %s"), fs::u8path(path).filename().u8string().c_str());
  a.notify(b, false, path);
  a.uiSound(uisound::Event::Export);
  return true;
}

void askAndSave(App& a) {
  const bool xml = asMusicXml(a);  // (the choice may change while the dialog is open)
  const std::string kind = xml ? ".musicxml" : ".pdf";
  menus::fileDialog(a, i18n::tr("Save sheet music"), true, {kind}, fileName(a) + kind, [&a, kind, xml](const std::string& chosen) {
    std::string path = chosen, ext = fs::u8path(chosen).extension().u8string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext != kind && !(kind == ".musicxml" && ext == ".xml")) path += kind;
    if (gDlg.open && save(a, path, xml)) close();
  });
}

constexpr float kFieldW = 176.0f;
const char* const kWrite[] = {i18n::N_("Whole song"), i18n::N_("One part")};
const char* const kFormat[] = {"PDF", "MusicXML"};  // (names of file kinds: the same in every language)
const char* const kPaper[] = {i18n::N_("A4"), i18n::N_("Letter")};

float fieldWidth() {
  float w = kFieldW;
  const float pad = ImGui::GetStyle().FramePadding.x * 2;
  for (const auto* const both : {kWrite, kFormat, kPaper})
    for (int i = 0; i < 2; ++i) w = std::max(w, 2 * (ImGui::CalcTextSize(i18n::tr(both[i])).x + pad) + 4);
  for (const auto& f : kWrittenFor) w = std::max(w, ImGui::CalcTextSize(i18n::tr(f.brief)).x + theme::kS2 * 2 + 14);
  return std::ceil(w);
}

// What was drawn since looks as every control does that cannot be used now (a switch does not see to it itself).
// WORKAROUND, only for the paper switch: take it out as soon as ui::Segmented greys itself, or it is greyed twice.
void fadeFrom(int vertex) {
  auto& all = ImGui::GetWindowDrawList()->VtxBuffer;
  for (int i = vertex; i < all.Size; ++i) {
    const ImU32 c = all[i].col, alpha = static_cast<ImU32>(static_cast<float>(c >> IM_COL32_A_SHIFT) * ImGui::GetStyle().DisabledAlpha);
    all[i].col = (c & ~IM_COL32_A_MASK) | (alpha << IM_COL32_A_SHIFT);
  }
}

void channelRow(App& a, const std::vector<ObjectId>& channels, float x, float w) {
  const Song& s = a.doc.song();
  const ImU32 dim = theme::pal().textDim;
  ui::FormLabelFit(i18n::tr("Channel"), x, dim);
  const Channel* const now = channelOf(a);
  if (ui::BeginCombo("##channel", now ? now->name.c_str() : "", w)) {
    for (const ObjectId id : channels) {
      const Channel* const c = s.channel(id);
      if (!c) continue;
      ImGui::PushID(static_cast<int>(id));
      const ImVec2 at = ImGui::GetCursorScreenPos();
      const float wide = ImGui::CalcTextSize(c->name.c_str()).x;
      if (ImGui::Selectable("##row", id == gDlg.channel, 0, ImVec2(std::max(wide, ImGui::GetContentRegionAvail().x), 0)) && id != gDlg.channel) gDlg.channel = id, gDlg.written = -1000, gDlg.page = 0;
      if (a11ytree::collecting()) a11ytree::node(a11y::Role::ListItem, c->name);
      ImGui::GetWindowDrawList()->AddText(at, theme::pal().text, c->name.c_str());
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  ui::FormLabelFit(i18n::tr("Written for"), x, dim);
  const int by = writtenNow(a);
  const auto* const w0 = writtenFor(by);
  char other[64];
  std::snprintf(other, sizeof other, i18n::tr("%+.0f semitones"), static_cast<double>(by));
  ImGui::SetNextWindowSizeConstraints(ImVec2(w, 0), ImVec2(FLT_MAX, FLT_MAX));  // (all of them, without a scroll bar)
  if (ui::BeginCombo("##writtenFor", w0 ? i18n::tr(w0->brief) : other, w)) {
    size_t i = 0;
    for (const auto& f : kWrittenFor) {
      if (i == 1 || i == 6) ImGui::Separator();
      if (ImGui::Selectable(i18n::tr(f.name), f.semitones == by)) gDlg.written = f.semitones;
      ++i;
    }
    ImGui::EndCombo();
  }
  ui::Hint("The instrument that plays this part: its notes, key and chords are written as its player reads them. The song does not change.");
}

void choices(App& a, const std::vector<ObjectId>& channels, float x, float w) {
  const ImU32 dim = theme::pal().textDim;
  const float gap = theme::kS2;
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, gap));
  ui::FormLabelFit(i18n::tr("Write"), x, dim);
  int one = gDlg.one;
  ui::SetNextSegmentedNames("write");
  ui::SetNextSegmentedWidth(w);
  if (ui::Segmented("##write", kWrite, 2, &one)) gDlg.one = one, gDlg.page = 0;
  if (gDlg.one) channelRow(a, channels, x, w);
  const bool xml = asMusicXml(a);
  ImGui::BeginDisabled(xml);  // (the program that opens the file lays out its pages)
  ui::FormLabelFit(i18n::tr("Paper"), x, dim);
  int paper = letterPaper(a) ? 1 : 0;
  const int from = ImGui::GetWindowDrawList()->VtxBuffer.Size;
  ui::SetNextSegmentedNames("paper");
  ui::SetNextSegmentedWidth(w);
  if (ui::Segmented("##paper", kPaper, 2, &paper)) a.settings.set("sheet.paper", std::string(paper ? "letter" : "a4"));
  if (xml) fadeFrom(from);
  ImGui::EndDisabled();
  ui::FormLabelFit(i18n::tr("Format"), x, dim);
  int format = xml ? 1 : 0;
  ui::SetNextSegmentedNames("format");
  ui::SetNextSegmentedWidth(w);
  if (ui::Segmented("##format", kFormat, 2, &format)) a.settings.set("sheet.format", std::string(format ? "musicxml" : "pdf"));
  ui::Hint("PDF is for printing and reading. MusicXML opens in notation programs, where the music can be changed.");
  ImGui::Dummy(ImVec2(0, theme::kS2));
  ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(dim));
  ImGui::TextUnformatted(i18n::tr("On the page"));
  ImGui::PopStyleColor();
  const ImVec2 line = ImGui::GetCursorScreenPos();
  ImGui::GetWindowDrawList()->AddLine(ImVec2(line.x, line.y - gap * 0.5f), ImVec2(line.x + x + w, line.y - gap * 0.5f), theme::pal().line);
  ImGui::Dummy(ImVec2(0, 0));
  ui::FormLabelFit(i18n::tr("Title"), x, dim);
  ImGui::SetNextItemWidth(w);
  ImGui::InputText("##title", gDlg.title, sizeof gDlg.title);
  ui::FormLabelFit(i18n::tr("Composer"), x, dim);
  ImGui::SetNextItemWidth(w);
  ImGui::InputText("##composer", gDlg.composer, sizeof gDlg.composer);
  struct Tick {
    const char* name;
    const char* key;
  };
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0));
  for (const Tick& t : {Tick{i18n::N_("Tempo"), "sheet.tempo"}, Tick{i18n::N_("Chord names"), "sheet.chords"}, Tick{i18n::N_("Words"), "sheet.words"}, Tick{i18n::N_("Bar numbers"), "sheet.barNumbers"}}) {
    bool on = a.settings.getBool(t.key);
    ImGui::BeginDisabled(xml && std::strcmp(t.key, "sheet.barNumbers") == 0);
    if (ImGui::Checkbox(i18n::tr(t.name), &on)) a.settings.set(t.key, on);
    ImGui::EndDisabled();
  }
  ImGui::PopStyleVar();
  ImGui::PopStyleVar();
}

// The page on its grey ground, and which one it is.
void preview(App& a, ImVec2 size) {
  const auto& P = theme::pal();
  ImDrawList* const dl = ImGui::GetWindowDrawList();
  const float dpp = pixelgrid::frameScale(), rowH = ImGui::GetFrameHeight();
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const ImVec2 p1(p0.x + size.x, p0.y + std::max(40.0f, size.y - rowH - theme::kS2));
  ImGui::InvisibleButton("##pages", ImVec2(p1.x - p0.x, p1.y - p0.y));
  const bool over = ImGui::IsItemHovered();
  dl->AddRectFilled(p0, p1, theme::mix(P.surface700, P.ink, 0.12f), theme::radiusSm());
  dl->AddRect(p0, p1, P.line, theme::radiusSm());
  const size_t pages = gMade.paper.pages.size();
  if (pages == 0) {
    const char* const why = i18n::tr(!fonts().ok() ? i18n::N_("The music font is missing from Gridline's folder.") : i18n::N_("There are no notes to write."));
    if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, why);
    const float wrap = std::max(80.0f, size.x - 4 * theme::kS4);
    const ImVec2 ts = ImGui::CalcTextSize(why, nullptr, false, wrap);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(std::round((p0.x + p1.x - ts.x) * 0.5f), std::round((p0.y + p1.y - ts.y) * 0.5f)),
                theme::readableOn(P.text, theme::mix(P.surface700, P.ink, 0.12f)), why, nullptr, wrap);
    ImGui::Dummy(ImVec2(size.x, rowH));
    return;
  }
  gDlg.page = std::min(gDlg.page, pages - 1);
  char b[96];
  std::snprintf(b, sizeof b, i18n::tr("Page %d of %d"), static_cast<int>(gDlg.page) + 1, static_cast<int>(pages));  // count-ok: a place, not a count
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Image, b);
  if (over && pages > 1) {  // the wheel turns the pages
    gDlg.wheel += ImGui::GetIO().MouseWheel;
    if (gDlg.wheel <= -1 && gDlg.page + 1 < pages) ++gDlg.page;
    if (gDlg.wheel >= 1 && gDlg.page > 0) --gDlg.page;
    if (std::fabs(gDlg.wheel) >= 1) gDlg.wheel = 0;
  } else gDlg.wheel = 0;
  const float room = theme::kS3, w = p1.x - p0.x - 2 * room, h = p1.y - p0.y - 2 * room;
  const float scale = std::max(0.05f, std::min(w / gMade.paper.width, h / gMade.paper.height)) * dpp;  // device pixels a point
  if (const ImTextureID tex = picture(scale); tex != ImTextureID_Invalid) {
    const ImVec2 px(static_cast<float>(gMade.texW) / dpp, static_cast<float>(gMade.texH) / dpp);
    const ImVec2 at(pixelgrid::edge((p0.x + p1.x - px.x) * 0.5f, dpp), pixelgrid::edge((p0.y + p1.y - px.y) * 0.5f, dpp));
    dl->AddImage(tex, at, ImVec2(at.x + px.x, at.y + px.y));
  }
  char widest[96];
  std::snprintf(widest, sizeof widest, i18n::tr("Page %d of %d"), static_cast<int>(pages), static_cast<int>(pages));  // count-ok: a place, not a count
  std::snprintf(b, sizeof b, i18n::tr("Page %d of %d"), static_cast<int>(gDlg.page) + 1, static_cast<int>(pages));  // count-ok: a place, not a count (the wheel may have turned it)
  const float tw = std::ceil(ImGui::CalcTextSize(widest).x), now = ImGui::CalcTextSize(b).x;
  const float all = pages > 1 ? tw + 2 * (rowH + theme::kS2) : tw, x0 = std::round((p0.x + p1.x - all) * 0.5f), y = p1.y + theme::kS2;
  float x = x0;
  if (pages > 1) {
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::BeginDisabled(gDlg.page == 0);
    if (ui::IconButton("pageBack", ui::Icon::ChevronLeft, false, rowH, "The page before")) --gDlg.page;
    ImGui::EndDisabled();
    x += rowH + theme::kS2;
    ImGui::SetCursorScreenPos(ImVec2(x + tw + theme::kS2, y));
    ImGui::BeginDisabled(gDlg.page + 1 >= pages);
    if (ui::IconButton("pageOn", ui::Icon::Chevron, false, rowH, "The next page")) ++gDlg.page;
    ImGui::EndDisabled();
  }
  ImGui::SetCursorScreenPos(ImVec2(x + std::round((tw - now) * 0.5f), y));
  ImGui::AlignTextToFramePadding();
  ImGui::PushStyleColor(ImGuiCol_Text, theme::vec(P.textDim));
  ImGui::TextUnformatted(b);
  ImGui::PopStyleColor();
  (void)a;
}

}  // namespace

void setFonts(const std::string& folder, const unsigned char* more, size_t moreSize) {
  gFonts.folder = folder, gFonts.more = more, gFonts.moreSize = moreSize;
}

void setCountry(const std::string& code) {
  for (const char* const c : {"US", "CA", "MX", "PH", "CL", "CO", "CR", "GT", "NI", "PA", "PR", "SV", "VE"}) gLetterRegion = gLetterRegion || code == c;
}

void open(App& a) {
  if (!held::score()) return;
  if (!gDlg.open) {
    const Song& s = a.doc.song();
    if (const std::string t = songTitle(a); t != gDlg.titleWas || !gDlg.title[0]) keep(gDlg.title, sizeof gDlg.title, t), gDlg.titleWas = t;
    if (s.info.author != gDlg.composerWas || !gDlg.composer[0]) keep(gDlg.composer, sizeof gDlg.composer, s.info.author), gDlg.composerWas = s.info.author;
    gDlg.channel = kNoId, gDlg.written = -1000, gDlg.page = 0;  // (one part: the chosen channel's)
  }
  // (Gridline as a plugin sets no folder: its own files have the same fonts)
  if (gFonts.folder.empty() && !a.assetsDir.empty()) gFonts.folder = (fs::u8path(a.assetsDir) / "fonts").u8string(), gFonts.tried = false;
  gDlg.open = gDlg.front = true;
}

size_t pages() { return gMade.paper.pages.size(); }

void draw(App& a) {
  if (!gDlg.open) return;
  const float btnW = 104.0f;
  ui::PlaceNextDialog(ImVec2(860, 640), ImGuiCond_Appearing, ImVec2(640, 470));
  if (gDlg.front) ImGui::SetNextWindowFocus();
  gDlg.front = false;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(theme::kS4, theme::kS4));
  const std::string title = std::string(i18n::tr("Sheet music")) + "###sheetmusic";
  bool stay = true;
  const bool vis = ImGui::Begin(title.c_str(), &stay, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  if (vis) {
    ui::TrackWindowInViewport();
    read(a, false);
    const char* const labels[] = {i18n::tr("Write"), i18n::tr("Channel"), i18n::tr("Written for"), i18n::tr("Format"), i18n::tr("Paper"), i18n::tr("Title"), i18n::tr("Composer")};
    const float x = ui::FormColumn(labels, static_cast<int>(std::size(labels)), 92.0f, 160.0f), fieldW = fieldWidth();
    const ImVec2 room(ImGui::GetContentRegionAvail().x, ImGui::GetContentRegionAvail().y - ui::DialogFooterHeight(1));
    if (ImGui::BeginChild("##choices", ImVec2(x + fieldW + ImGui::GetStyle().ScrollbarSize, room.y))) choices(a, gMade.channels, x, fieldW);
    ImGui::EndChild();
    make(a);
    ImGui::SameLine(0, theme::kS1);
    if (ImGui::BeginChild("##preview", ImVec2(0, room.y), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) preview(a, ImGui::GetContentRegionAvail());
    ImGui::EndChild();
    ui::DialogFooter(ui::ButtonRowWidth(2, btnW));
    if (ui::PrimaryButton("Save...", btnW, nullptr, canSave(asMusicXml(a)))) askAndSave(a);
    ImGui::SameLine(0, theme::kS2);
    if (ui::TextButton("Cancel", false, btnW)) stay = false;
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && ::gl::keys::escapePressed()) stay = false;
  }
  ImGui::End();
  if (!stay) close();
}

bool devCommand(App& a, const std::vector<std::string>& args) {
  if (args.empty()) return false;
  const std::string& c = args[0];
  const std::string v = args.size() > 1 ? args[1] : std::string();
  if (c == "open") open(a);
  else if (c == "close") close();
  else if (c == "song") gDlg.one = 0;
  else if (c == "part") gDlg.one = 1, gDlg.channel = static_cast<ObjectId>(std::atoi(v.c_str())), gDlg.written = -1000;
  else if (c == "written") gDlg.written = std::atoi(v.c_str());
  else if (c == "format") a.settings.set("sheet.format", v);
  else if (c == "page") gDlg.page = static_cast<size_t>(std::max(1, std::atoi(v.c_str())) - 1);
  else if (c == "title") keep(gDlg.title, sizeof gDlg.title, v);
  else if (c == "composer") keep(gDlg.composer, sizeof gDlg.composer, v);
  else if (c == "save") std::printf("sheet saved %d\n", gDlg.open && save(a, v, asMusicXml(a)) ? 1 : 0);
  else if (c == "state") {
    size_t heads = 0, words = 0, chords = 0;
    for (const auto& p : gMade.paper.pages) {
      heads += p.heads.size();
      for (const auto& t : p.texts) words += t.kind == sheet::Text::Kind::Word, chords += t.kind == sheet::Text::Kind::Chord;
    }
    std::printf("sheet open %d one %d channel %d written %d parts %zu pages %zu page %zu heads %zu words %zu chords %zu paper %.0fx%.0f title \"%s\" composer \"%s\" name \"%s\" file \"%s\" made %d painted %d listed %d\n", gDlg.open ? 1 : 0,
                gDlg.one, static_cast<int>(gDlg.one ? gDlg.channel : kNoId), gDlg.one ? writtenNow(a) : 0, gMade.sheet.parts.size(), gMade.paper.pages.size(), gDlg.page + 1, heads, words, chords, static_cast<double>(gMade.paper.width), static_cast<double>(gMade.paper.height),
                gDlg.title, gDlg.composer, gDlg.one ? partName(a).c_str() : "", fileName(a).c_str(), gMade.made, gMade.painted, gMade.listed);
  } else return false;
  return true;
}

}  // namespace gl::sheetmusicui
