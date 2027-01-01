// Gridline - K-536 tests: the plugin editor guideline check (LookLint.h) on made-up editors. Each rule has a drawing
// that breaks it and one that keeps it.
#include <string>
#include <vector>
#include "../src/app/LookLint.h"
#include "Check.h"

using namespace gl;
using align::Box;
using look::Face;

namespace {
constexpr uint32_t kGrey = 0xC8CCD2, kBlue = 0x4FA8FF;
Box box(float x, float y, float w, float h) { return Box{x, y, x + w, y + h}; }
look::Run text(const std::string& s, float x, float y, float w = 30, Face f = Face::Sans, uint32_t rgb = kGrey) { return look::Run{box(x, y, w, 12), s, 12, f, rgb}; }
int count(const look::Input& in, const std::string& rule) {
  int n = 0;
  for (const auto& f : look::check(in)) n += f.rule == rule;
  return n;
}
look::Input editor(float w = 400, float h = 300) {
  look::Input in;
  in.editor = box(0, 0, w, h);
  return in;
}
// a dial of size d centred on cx, its name and value under it
void knob(look::Input& in, float cx, float y, float d, const std::string& name, const std::string& value, uint32_t rgb = kGrey, Face f = Face::Sans) {
  in.knobs.push_back(box(cx - d / 2, y, d, d));
  in.texts.push_back(text(name, cx - 15, y + d + 2, 30, Face::Sans, rgb));
  in.texts.push_back(text(value, cx - 15, y + d + 16, 30, f));
}
}  // namespace

int main() {
  {  // H1 to H4
    look::Input in = editor();
    in.header.drawn = true;
    in.header.items = {{"wordmark", box(0, 0, 80, 28)}, {"on", box(90, 0, 44, 28)}, {"mix", box(136, 0, 28, 28)}};
    expect(count(in, "H1") == 1, "a wordmark picture as the name: H1");
    expect(count(in, "H2") == 1, "a wide On block: H2");
    expect(count(in, "H3") == 1, "an unnamed mix knob: H3");
    expect(count(in, "H4") == 1, "two items 2 px apart: H4");
    in.header.nameAsText = in.header.mixNamed = true;
    in.header.items = {{"wordmark", box(0, 0, 80, 28)}, {"on", box(90, 0, 28, 28)}, {"mix", box(126, 0, 28, 28)}};
    expect(look::check(in).empty(), "a named header with a power button and even gaps passes");
  }
  {  // T1
    look::Input in = editor();
    in.sections = {box(10, 10, 380, 200)};
    in.texts = {text("Response", 22, 20, 60), text("dB / Hz", 340, 20, 40)};
    expect(count(in, "T1") == 1, "a note at the right of a title line: T1");
    in.controls = {box(330, 14, 56, 24)};
    expect(count(in, "T1") == 0, "a button's own word on the title line passes");
  }
  {  // T2 and Y1
    look::Input in = editor();
    in.graphs = {{box(10, 10, 300, 100), box(10, 20, 300, 80)}};
    in.texts = {text("TOTAL 4 OP", 20, 20, 60, Face::Mono), text("-12 dB", 20, 60, 30, Face::Mono), text("10k", 200, 90, 20)};
    expect(count(in, "T2") == 1, "words in a graph: T2, axis numbers pass");
    expect(count(in, "Y1") == 0, "mono axis numbers inside a graph pass");
    in.graphText = {"TOTAL 4 OP"};
    expect(count(in, "T2") == 0, "a reviewed word passes");
    in.texts = {text("2.31", 20, 200, 30, Face::Mono)};
    expect(count(in, "Y1") == 1, "a mono value outside a graph: Y1");
  }
  {  // T3
    look::Input in = editor();
    in.texts = {text("Fdbk", 20, 20), text("Feedback", 20, 40), text("Velocity", 20, 60)};
    expect(count(in, "T3") == 1, "a short form: T3, whole words pass");
  }
  {  // T6
    look::Input in = editor();
    in.sections = {box(0, 0, 200, 200)};
    knob(in, 60, 40, 30, "Level", "80 %");
    in.texts.push_back(text("Level 80 %", 100, 180, 60));
    expect(count(in, "T6") == 1, "a knob's value again in its section: T6");
    in.texts.back().str = "Output";
    expect(count(in, "T6") == 0, "a word without the value passes");
    knob(in, 120, 40, 30, "Pan", "80 %");
    expect(count(in, "T6") == 0, "two knobs with the same value pass");
  }
  {  // K1
    look::Input in = editor();
    knob(in, 40, 40, 22, "A", "1"), knob(in, 90, 40, 26, "B", "1");
    expect(count(in, "K1") == 0, "two knob sizes pass");
    knob(in, 150, 40, 34, "C", "1");
    expect(count(in, "K1") == 1, "three knob sizes: K1");
    in.ticked = {in.knobs[0]};
    expect(count(in, "K1") == 2, "ticks on one knob of three: K1 again");
    in.ticked = in.knobs;
    expect(count(in, "K1") == 1, "ticks on all pass");
  }
  {  // K2
    look::Input in = editor();
    knob(in, 40, 40, 30, "Level", "80 %", kBlue);
    expect(count(in, "K2") == 1, "a coloured name at rest: K2");
    in = editor();
    knob(in, 40, 40, 30, "Level", "80 %", kGrey, Face::SansBold);
    expect(count(in, "K2") == 1, "a bold value at rest: K2");
    in = editor();
    knob(in, 40, 40, 30, "Level", "80 %");
    expect(count(in, "K2") == 0, "grey words pass");
  }
  {  // K6
    look::Input in = editor();
    for (int i = 0; i < 3; ++i) knob(in, 40.0f + 52.0f * static_cast<float>(i), 40, 26, "A", "1");
    look::Input off = in;
    for (int i = 0; i < 3; ++i) knob(off, 50.0f + 68.0f * static_cast<float>(i), 110, 26, "B", "1");
    expect(count(off, "K6") == 1, "a second row off the columns: K6");
    for (int i = 0; i < 3; ++i) knob(in, 40.0f + 52.0f * static_cast<float>(i), 110, 26, "B", "1");
    expect(count(in, "K6") == 0, "a second row on the columns passes");
    in.controls = {box(71, 170, 80, 24)};
    expect(count(in, "K6") == 1, "an option row off the dials: K6");
    in.controls = {box(27, 170, 80, 24)};
    expect(count(in, "K6") == 0, "an option row on the first dial's edge passes");
  }
  {  // G1, G6
    look::Input in = editor();
    in.graphs = {{box(10, 10, 300, 100), box(100, 20, 100, 80)}};
    expect(count(in, "G1") == 1, "a curve on a third of its box: G1");
    in.graphs[0].ink = box(12, 12, 296, 96);
    expect(look::check(in).empty() || (count(in, "G1") == 0 && count(in, "G6") == 0), "a curve that fills its box passes");
    in.graphs[0].ink = box(12, 12, 310, 96);
    expect(count(in, "G6") == 1, "ink past the right edge: G6");
  }
  {  // G3
    look::Input in = editor();
    in.sections = {box(0, 0, 400, 280)};
    in.graphs = {{box(10, 60, 180, 80), Box{}}, {box(200, 60, 180, 80), Box{}}};
    expect(count(in, "G3") == 2, "two unnamed graphs in a section: G3 twice");
    in.texts = {text("Wave", 10, 44), text("Envelope", 206, 64)};
    in.graphText = {"Envelope"};
    expect(count(in, "G3") == 0, "a name above and a name in the corner pass");
    in.graphs.pop_back(), in.texts.clear();
    expect(count(in, "G3") == 0, "a graph alone in its section is named by the title");
  }
  {  // S2, S3
    look::Input in = editor();
    in.sections = {box(0, 0, 400, 290)};
    for (float y : {10.0f, 30.0f, 50.0f, 70.0f, 250.0f}) in.texts.push_back(text("row", 10, y));
    expect(count(in, "S2") == 1, "a 168 px strip between 8 px gaps: S2");
    expect(count(in, "S3") == 0, "a card down to the bottom margin: no S3");
    in.sections = {box(0, 0, 400, 200)}, in.texts.pop_back();
    expect(count(in, "S3") == 1, "100 px free under the last card: S3");
  }
  {  // what a look at 15 editors showed to be no fault
    look::Input in = editor();
    in.graphs = {{box(10, 10, 380, 60), Box{}}};
    in.texts = {text("C2", 20, 50), text("C3", 120, 50), text("\xC2\xB7", 200, 50)};
    expect(count(in, "T2") == 0, "key names on a keyboard and a lone dot pass");
    in.texts.push_back(text("100", 220, 50));
    expect(count(in, "T2") == 2, "note names beside a scale of numbers: T2");
    in.texts = {text("Output", 40, 20)};
    expect(count(in, "T2") == 1, "a word in a graph: T2");
    in.legends = {box(20, 20, 60, 12)};
    expect(count(in, "T2") == 0, "the same word as a legend's entry passes");
    in = editor();
    in.sections = {box(0, 0, 300, 200)};
    knob(in, 60, 40, 30, "Offset", "+0.00");
    in.texts.push_back(text("+0.00 V", 240, 10, 50));
    expect(count(in, "T6") == 0, "a zero that is alike by chance passes");
    in = editor();
    knob(in, 60, 40, 30, "A", "1"), knob(in, 140, 40, 30, "B", "1");
    in.controls = {box(24, 110, 35, 24), box(59, 110, 37, 24)};
    in.tracks = {box(24, 110, 72, 24)};
    expect(count(in, "K6") == 0, "a switch centred under a knob passes");
    in = editor();
    in.graphs = {{box(10, 10, 300, 100), box(250, 10, 2, 90)}};
    expect(count(in, "G1") == 0, "a grey curve with one coloured line: not judged");
    in = editor();
    in.texts = {text("Drop audio here", 100, 140)};
    expect(count(in, "S3") == 0, "a page centred in its window passes");
    in = editor();
    in.sections = {box(0, 0, 100, 290), box(110, 0, 280, 290)};
    in.texts = {text("a", 10, 20), text("b", 10, 40), text("c", 10, 60), text("d", 10, 200), text("e", 120, 80), text("f", 120, 200), text("g", 120, 60), text("h", 120, 40)};
    expect(count(in, "S2") == 1, "a row kept level with the card beside it passes; that card's own strip does not");
  }
  {  // Y3
    look::Input in = editor();
    in.texts = {text("a", 10, 10), text("b", 10, 30), text("c", 10, 50)};
    expect(count(in, "Y3") == 0, "12 px passes");
    in.texts[0].size = in.texts[1].size = 9.5f, in.texts[2].size = 13;
    expect(count(in, "Y3") == 2, "two odd sizes: two findings");
  }
  {  // S1
    look::Input in = editor();
    in.controls = {box(10, 10, 40, 24), box(50, 10, 40, 24), box(91, 10, 60, 24)};
    in.tracks = {box(10, 10, 80, 24)};
    expect(count(in, "S1") == 1, "a button 1 px beside a switch: S1; the switch's own sides pass");
    in.controls[2] = box(98, 10, 60, 24);
    expect(count(in, "S1") == 0, "8 px apart passes");
  }
  {  // L1: a row of one 24 px strip (its words 12 px, on the middle) and words beside it
    auto word = [](const std::string& str, float x, float baseline, float w = 60, float size = 12) {
      align::Text t;
      t.str = str, t.size = size, t.baseline = baseline, t.r = Box{x, baseline - size * 0.93f, x + w, baseline + size * 0.07f};
      return t;
    };
    auto strip = [](float x, float y, float w, float h, align::Kind k = align::kButton) { return align::Ctl{box(x, y, w, h), {}, static_cast<uint8_t>(k), "strip"}; };
    align::Scene sc;
    sc.frames = {{box(0, 0, 400, 200), "section"}};
    sc.ctls = {strip(20, 50, 120, 24)};
    const float line = 62 + 0.364f * 12;
    sc.texts = {word("Own key", 40, line), word("plays its own Root", 200, line)};
    expect(look::offLines(sc).empty(), "words on the baseline of the strip beside them pass");
    sc.texts[1] = word("plays its own Root", 200, line - 3);
    auto f = look::offLines(sc);
    expect(f.size() == 1 && std::fabs(f[0].off + 3) < 0.01f && f[0].beside == "Own key", "3 px above: L1, beside the strip's words");
    sc.texts[1] = word("plays its own Root", 200, line - 0.9f);
    expect(look::offLines(sc).empty(), "under 1 px off passes");
    sc.texts[1] = word("12 st", 200, 62 + 0.364f * 9, 60, 9);
    expect(look::offLines(sc).empty(), "smaller words on the strip's middle pass");
    sc.texts[1] = word("Root", 22, 47, 26);
    expect(look::offLines(sc).empty(), "the caption over a control is not beside it");
    sc.texts[1] = word("plays its own Root", 200, line - 3), sc.frames.push_back({box(180, 40, 200, 60), "section"});
    expect(look::offLines(sc).empty(), "words in another section are not in its row");
    sc.frames.pop_back();
    sc.ctls = {strip(20, 50, 14, 14, align::kOther)}, sc.texts = {word("Legato", 40, 57 + 0.364f * 12 + 2)};
    f = look::offLines(sc);
    expect(f.size() == 1 && std::fabs(f[0].off - 2) < 0.01f, "a word 2 px below its tick box: L1");
    sc.texts = {word("Legato", 40, 57 + 0.364f * 12)};
    expect(look::offLines(sc).empty(), "a word on its tick box's middle passes");
    sc.ctls = {strip(100, 50, 34, 34, align::kKnob), strip(20, 80, 60, 24)}, sc.texts = {word("Drive", 102, 96, 30)};
    expect(look::offLines(sc).empty(), "a knob's name under it is not beside the button next to it");
    sc.ctls = {strip(100, 50, 80, 20), strip(20, 76, 60, 18)}, sc.texts = {word("Rate", 20, 60 + 0.364f * 12 + 2.8f, 26)};
    f = look::offLines(sc);
    expect(f.size() == 1 && std::fabs(f[0].off - 2.8f) < 0.01f, "a name in a field's row counts, also right above another control's left edge");
    const float cap = 0.364f * 12;
    sc.ctls = {strip(200, 50, 60, 24)}, sc.texts = {word("Hold notes", 20, 62 - 7 + cap), word("each note stays", 20, 62 + 7 + cap, 100)};
    expect(look::offLines(sc).empty(), "two lines whose middle is the control's middle pass");
    sc.texts = {word("LFO rates", 20, 62 + cap), word("rates, not times", 20, 62 + 14 + cap, 100)};
    expect(look::offLines(sc).empty(), "a first line level with the control and its description under it pass");
    sc.texts = {word("Hold notes", 20, 62 - 10 + cap), word("each note stays", 20, 62 + 4 + cap, 100)};
    f = look::offLines(sc);
    expect(f.size() == 1 && std::fabs(f[0].off + 3) < 0.01f && f[0].text == "Hold notes", "two lines 3 px too high: one finding");
    sc.texts = {word("C4", 170, 62 + cap + 3, 14)};
    expect(look::offLines(sc).empty(), "a key's name on a keyboard is no label");
  }
  return finish();
}
