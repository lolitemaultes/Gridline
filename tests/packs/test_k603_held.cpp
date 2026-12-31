// K-603: words on notes over MCP. They are written under the notes in the Score, so set_notes takes them as get_pattern gives them.
// How a word is sung ("sounds", the song's "ownWords") waits for Voice (core/HeldFeatures.h): offered nowhere, kept where a song has it.
#include <cstring>
#include <string>
#include "../Check.h"
#include "core/Document.h"
#include "core/HeldFeatures.h"
#include "core/Mcp.h"
#include "core/Project.h"
#include "core/ProjectScript.h"
#include "../fixtures/TestSong.h"

using namespace gl;
using namespace gl::mcp;

namespace {

Document doc;
script::SimpleProjectHost host{doc};
Environment env{doc, host};
Session session{env};

std::string rpc(const std::string& method, const std::string& params) {
  return session.handle("{\"jsonrpc\": \"2.0\", \"id\": 1, \"method\": \"" + method + "\", \"params\": " + params + "}");
}
std::string call(const std::string& tool, const std::string& args) { return rpc("tools/call", "{\"name\": \"" + tool + "\", \"arguments\": " + args + "}"); }
bool has(const std::string& s, const char* what) { return s.find(what) != std::string::npos; }
bool refused(const std::string& r) { return has(r, "\"isError\":true") || has(r, "\"error\":"); }  // (an argument no tool takes is a protocol error)

}  // namespace

int main() {
  if (held::voice()) return finish();  // (released, or offered by the environment: nothing is held back)
  doc.reset(makeTestSong());
  rpc("initialize", "{\"protocolVersion\": \"2025-06-18\", \"clientInfo\": {\"name\": \"k603\"}}");

  const std::string tools = rpc("tools/list", "{}");
  expect(has(tools, "set_notes") && has(tools, "\"timbre\""), "the tools are listed, set_notes with its note properties");
  expect(has(tools, "\"word\"") && has(tools, "\"goesOn\"") && has(tools, "under the note in the Score"), "set_notes offers the word under a note");
  for (const char* k : {"\"sounds\"", "ARPABET", "that sings", "word is sung"}) expect(!has(tools, k), (std::string("no tool offers ") + k).c_str());
  const std::string fields = call("help", "{\"topic\": \"song\"}");
  expect(has(fields, "masterPitch") && !has(fields, "ownWords"), "help lists the song's fields without its sung words");

  const ObjectId pat = doc.song().patterns[0].id, ch = doc.song().channels[5].id;
  std::string before = projectToText(doc.song());
  std::string r = call("set_notes", "{\"pattern\": 1, \"channel\": 6, \"notes\": [{\"start\": 0, \"pitch\": 60, \"sounds\": \"R IH1\"}]}");
  expect(refused(r) && has(r, "unknown argument \\\"sounds\\\""), "set_notes refuses how a word is sung and names it");
  r = call("patch", "{\"path\": \"song\", \"set\": {\"ownWords\": [{\"word\": \"river\", \"split\": \"riv-er\"}]}}");
  expect(refused(r) && has(r, "no instrument that sings words"), "patch refuses the song's sung words");
  expect(projectToText(doc.song()) == before, "neither changed the song");

  // Words typed in the Score: what get_pattern gives, set_notes takes back.
  const auto notes = [&]() -> const std::vector<Note>& { return doc.song().pattern(pat)->notes.at(ch); };
  const auto write = [&](const std::string& list) { return call("set_notes", "{\"pattern\": 1, \"channel\": 6, \"notes\": " + list + "}"); };
  const auto read = [&] {
    Json j;
    parse(call("get_pattern", "{\"pattern\": 1, \"channel\": 6}"), j);
    return dump(*j.find("result")->find("structuredContent")->find("channels")->array.at(0).find("notes"));
  };
  const auto note = [](Tick start, int pitch, NoteWord w) {
    Note n(start, 96, pitch, 100);
    n.word = std::move(w);
    return n;
  };
  doc.setNotes(pat, ch, {note(0, 60, {"ri", "", true}), note(0, 64, {}), note(96, 62, {"ver", "", false}), note(192, 62, {"-", "", false})}, "words");
  before = projectToText(doc.song());
  std::string list = read();
  expect(has(list, "\"word\":\"ri\"") && has(list, "\"goesOn\":true") && has(list, "\"word\":\"-\""), "get_pattern gives the words");
  r = write(list);
  expect(!refused(r) && projectToText(doc.song()) == before, "the same notes back through set_notes leave the song as it was");

  // A note written again keeps the word that is not named; "" takes it away.
  r = write("[{\"start\": 0, \"pitch\": 60, \"velocity\": 40}, {\"start\": 0, \"pitch\": 64}, {\"start\": 1, \"pitch\": 62, \"word\": \"\"}, {\"start\": 3, \"pitch\": 62}]");
  expect(!refused(r) && notes().size() == 4 && notes()[0].velocity == 40 && notes()[0].word == NoteWord{"ri", "", true}, "a note written again without its word keeps it");
  expect(notes()[1].word.empty() && notes()[3].word.empty(), "a note that had none, and one at a new place, get none");
  expect(notes()[2].word == NoteWord{}, "an empty word takes it away");
  doc.undo();
  expect(projectToText(doc.song()) == before, "undo gives the notes back, words and all");

  // Of two notes at the same start and pitch only one has a word: it stays with that one.
  doc.setNotes(pat, ch, {note(0, 60, {}), note(0, 60, {"high", "", false})}, "words");
  before = projectToText(doc.song());
  r = write(read());
  expect(!refused(r) && projectToText(doc.song()) == before, "two notes at one place keep their own words");

  // How a word is sung, from a development build: not shown, not lost while the word is the same.
  doc.setNotes(pat, ch, {note(0, 60, {"ri", "R IH1", true}), note(96, 62, {"ver", "V ER0", false})}, "words");
  before = projectToText(doc.song());
  list = read();
  expect(!has(list, "sounds") && !has(list, "R IH1"), "get_pattern leaves out how a word is sung");
  r = write(list);
  expect(!refused(r) && projectToText(doc.song()) == before, "set_notes keeps it while the word is unchanged");
  r = write("[{\"start\": 0, \"pitch\": 60, \"word\": \"high\"}, {\"start\": 1, \"pitch\": 62, \"word\": \"\"}]");
  expect(!refused(r) && notes()[0].word == NoteWord{"high", "", false} && notes()[1].word == NoteWord{}, "a new word, or none, does not keep the old one's");
  doc.setNotes(pat, ch, {note(0, 60, {"", "R IH1", false})}, "words");
  r = write("[{\"start\": 0, \"pitch\": 60}]");
  const bool kept = notes()[0].word.sounds == "R IH1";
  r = write("[{\"start\": 0, \"pitch\": 60, \"word\": \"\"}]");
  expect(kept && notes()[0].word == NoteWord{}, "a note with sounds alone keeps them until its word is taken away");
  return finish();
}
