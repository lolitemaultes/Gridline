// Gridline - K-471: a stable sort for large elements, as std::stable_sort by `key` (smallest first).
//
// A note event is a large thing to move (note settings, four shared pointers), and std::stable_sort moves
// every element once per merge level: for a long song that was over a third of the time a program took to
// build. Here only (key, index) pairs are sorted; each element then moves once, and a list that is already
// in order, the usual case for a pattern, is left alone. Keys need `<` and no NaN.
#pragma once
#include <algorithm>
#include <cstddef>
#include <type_traits>
#include <utility>
#include <vector>

namespace gl {

template <class T, class Key>
void stableOrder(std::vector<T>& v, Key key) {
  if (std::is_sorted(v.begin(), v.end(), [&](const T& a, const T& b) { return key(a) < key(b); })) return;
  using K = std::decay_t<decltype(key(v.front()))>;
  std::vector<std::pair<K, size_t>> order;
  order.reserve(v.size());
  for (size_t i = 0; i < v.size(); ++i) order.emplace_back(key(v[i]), i);
  std::sort(order.begin(), order.end());  // (equal keys by index: stable)
  std::vector<T> out;
  out.reserve(v.size());
  for (const auto& o : order) out.push_back(std::move(v[o.second]));
  v = std::move(out);
}

}  // namespace gl
