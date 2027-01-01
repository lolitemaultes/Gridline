// K-487 phase 6: a voice as one line of text (the Speech window's remembered voice, the comment in its files). A line from
// before the new voice names no engine: it is the first voice, to the bit.
#include <string>

#include "../Check.h"
#include "core/Speech.h"

using namespace gl::speech;

int main() {
  const std::string text = "Hello(2), I am Gridline. Put your hands up(5), everybody!";
  // As Gridline 0.7.9 wrote them, with and without the style.
  Voice robot;
  bool engine = true;
  expect(voiceFromLine("Robot;104;0.1;0.9;1.05;0.02;0;0.7;55;sing", robot, &engine), "an old line is read");
  expect(!engine && robot.engine == 1, "an old line names no engine: the first voice");
  Voice want = *findVoice("Robot");
  want.pitch = 104, want.intonation = 0.1f, want.speed = 0.9f, want.formant = 1.05f, want.breath = 0.02f, want.vibrato = 0, want.robot = 0.7f, want.ring = 55, want.style = Style::Sing;
  const Rendered a = renderWords(text, robot), b = renderWords(text, want);
  expect(!a.samples.empty() && a.samples == b.samples && a.wordStarts == b.wordStarts, "an old line sounds as it did, to the bit");
  Voice early;
  expect(voiceFromLine("Deep;82;0.5;0.9;0.86;0.04;0;0;50", early) && early.engine == 1 && early.style == Style::Natural, "a line from before the styles: Natural, the first voice");
  // Every voice comes back whole, with both engines.
  bool same = true;
  for (const Voice& base : voices())
    for (int e : {1, 2}) {
      Voice v = base, back;
      v.engine = e, v.age = 0.25f, v.rough = 0.5f, v.ringRatio = 1.5f, v.style = Style::Random;
      bool has = false;
      same &= voiceFromLine(voiceLine(v), back, &has) && has && back.name == v.name && back.engine == e && back.pitch == v.pitch && back.intonation == v.intonation &&
              back.speed == v.speed && back.formant == v.formant && back.breath == v.breath && back.vibrato == v.vibrato && back.robot == v.robot && back.ring == v.ring &&
              back.style == v.style && back.age == v.age && back.rough == v.rough && back.ringRatio == v.ringRatio;
    }
  expect(same, "a written voice is read back whole");
  // Damaged lines.
  Voice left;
  left.pitch = 77;
  expect(!voiceFromLine("", left) && !voiceFromLine("Narrator", left) && left.pitch == 77, "no line, no voice");
  Voice odd;
  expect(voiceFromLine("Nobody;nan;x;1e9;;-3;;;;loud;7;inf;2;-1", odd) && odd.engine == 1 && odd.speed <= 4 && odd.breath >= 0 && odd.age <= 1 && odd.rough <= 1 && odd.ringRatio >= 0 &&
             odd.style == Style::Natural,
         "a damaged line is held to what the voice can say");
  // A channel's suggested name: whole words of the text, 32 bytes at most; only a word longer than that is cut.
  expect(nameFromText("Hello(2), I am Gridline. Put your hands up(5), everybody!") == "Hello I am Gridline Put your", "a name ends with a whole word");
  expect(nameFromText("Several words that go on for a while(2), several words") == "Several words that go on for a", "and does so in another text");
  expect(nameFromText("We are the robots(3)") == "We are the robots", "a short text is its own name");
  expect(nameFromText("abcdefgh abcdefgh abcdefgh abcde more") == "abcdefgh abcdefgh abcdefgh abcde", "32 letters fit");
  expect(nameFromText("abcdefgh abcdefgh abcdefgh abcdef more") == "abcdefgh abcdefgh abcdefgh", "33 do not");
  expect(nameFromText("Pneumonoultramicroscopicsilicovolcanoconiosis hurts") == "Pneumonoultramicroscopicsilicovo", "one word longer than that is cut");
  expect(nameFromText("") == "Speech" && nameFromText(" ... ") == "Speech", "no words: Speech");
  return finish();
}
