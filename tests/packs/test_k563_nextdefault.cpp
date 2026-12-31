// K-563: a knob's own default (app/NextDefault.h) reaches only the parameter it was set for.
#include "../Check.h"
#include "app/NextDefault.h"

using namespace gl;

int main() {
  const ParamId a{7, 3}, b{7, 4}, c{8, 3};
  pui::NextDefault d;
  expect(!d.take(a), "nothing set, nothing taken");
  d.set(a, 0.25);
  const auto own = d.take(a);
  expect(own && *own == 0.25, "the parameter it was set for gets it");
  expect(!d.take(a), "once");
  d.set(a, 0.25);  // a's knob is skipped (no such parameter, or a dead knob)
  expect(!d.take(b), "the next knob does not get another parameter's default");
  expect(!d.take(a), "and it is gone after that");
  d.set(a, 0.25);
  expect(!d.take(c), "nor does the same parameter of another plugin");
  d.set(a, 0.25);
  d.set(b, 0.5);
  const auto last = d.take(b);
  expect(last && *last == 0.5, "the last one set counts");
  return finish();
}
