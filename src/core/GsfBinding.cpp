// Gridline - GSF G1 (K-530): see GsfBinding.h.
#include "GsfBinding.h"
#include <cmath>
#include "Document.h"

namespace gl::gsf {

std::optional<ParamDesc> Binding::describe(const Song& s) const {
  if (ref_) return desc_;
  if (pid_.owner == kNoId) return std::nullopt;
  return describeParam(s, pid_);
}

std::optional<double> Binding::get(const Song& s) const {
  if (ref_) return desc_.clamp(*ref_);
  if (pid_.owner == kNoId) return std::nullopt;
  return getParam(s, pid_);
}

std::string Binding::text(const Song& s) const {
  const auto d = describe(s);
  const auto v = get(s);
  return d && v ? d->format(*v) : std::string();
}

bool Binding::set(Document& doc, double v, bool merge) const {
  const auto d = describe(doc.song());
  const auto before = get(doc.song());
  if (!d || !before) return false;
  const double after = d->clamp(v);
  if (after == *before) return false;
  if (ref_) {
    *ref_ = after;
    return true;
  }
  return doc.setParam(pid_, after, merge);
}

void Binding::endGesture(Document& doc) const {
  if (isParam()) doc.endGesture();
}

bool Binding::on(const Song& s) const {
  const auto d = describe(s);
  const auto v = get(s);
  if (!d || !v) return false;
  if (d->kind == ParamKind::Toggle) return *v >= 0.5;
  if (d->kind == ParamKind::Choice) return *v >= 0.5;
  return d->toNormalized(*v) >= 0.5;
}

bool Binding::flip(Document& doc) const {
  const auto d = describe(doc.song());
  if (!d) return false;
  const bool now = on(doc.song());
  double target = 0;
  if (d->kind == ParamKind::Toggle) target = now ? 0.0 : 1.0;
  else if (d->kind == ParamKind::Choice) target = now ? 0.0 : static_cast<double>(std::max(1, count(doc.song()) - 1));
  else target = now ? d->min : d->max;
  return set(doc, target, false);
}

int Binding::count(const Song& s) const {
  const auto d = describe(s);
  if (!d) return 0;
  if (d->kind == ParamKind::Toggle) return 2;
  if (d->kind != ParamKind::Choice) return 0;
  if (!d->choices.empty()) return static_cast<int>(d->choices.size());
  return static_cast<int>(std::lround(d->max)) + 1;
}

int Binding::index(const Song& s) const {
  const auto d = describe(s);
  const auto v = get(s);
  if (!d || !v) return -1;
  return static_cast<int>(std::lround(d->clamp(*v)));
}

bool Binding::choose(Document& doc, int i) const {
  const int n = count(doc.song());
  if (n <= 0 || i < 0 || i >= n) return false;
  return set(doc, static_cast<double>(i), false);
}

}  // namespace gl::gsf
