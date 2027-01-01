// Gridline - GSF G1 (K-530): the value a GSF control edits. One shape for every control: a document parameter
// (undo, automation, links, MIDI learn and help reach it through its ParamId) or a piece of UI state with a
// description (a view option, an editor setting: no undo, the caller owns the value). Core only: no ImGui, so the
// value model is tested headless; the controls that draw it are in app/GsfControls.h.
#pragma once
#include <optional>
#include <string>
#include "Params.h"

namespace gl {
class Document;
namespace gsf {

class Binding {
 public:
  // A document parameter: edits go through Document::setParam (clamped, undoable, recorded by automation).
  static Binding param(ParamId pid) {
    Binding b;
    b.pid_ = pid;
    return b;
  }
  // UI state with a description (`*v` is read and written directly; the description gives range, kind, choices
  // and the display text). The value outlives the call; nothing is undoable.
  static Binding ref(double* v, const ParamDesc& d) {
    Binding b;
    b.ref_ = v;
    b.desc_ = d;
    return b;
  }

  bool isParam() const { return ref_ == nullptr && pid_.owner != kNoId; }
  ParamId pid() const { return isParam() ? pid_ : ParamId{}; }
  bool valid(const Song& s) const { return describe(s).has_value(); }

  std::optional<ParamDesc> describe(const Song& s) const;
  std::optional<double> get(const Song& s) const;
  // The value as text, in the description's units ("Saw", "-6.0 dB", "On"); "" when unresolved.
  std::string text(const Song& s) const;
  // Sets `v` (clamped by the description). merge: drag-like edits fold into one undo step until endGesture;
  // false: one step of its own (a click, a choice, a reset). Returns true when the value changed.
  bool set(Document& doc, double v, bool merge = false) const;
  void endGesture(Document& doc) const;

  // Toggle / choice helpers: on = the value reads as its upper half (Toggle 1, Choice > 0, Continuous above the middle);
  // flip sets min or max (one step); index is a Choice's chosen index (rounded, clamped), count its number of choices.
  bool on(const Song& s) const;
  bool flip(Document& doc) const;
  int index(const Song& s) const;
  int count(const Song& s) const;
  bool choose(Document& doc, int i) const;

 private:
  ParamId pid_{};
  double* ref_ = nullptr;
  ParamDesc desc_{};
};

}  // namespace gsf
}  // namespace gl
