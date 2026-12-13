// pork-args: --silver
//
// SLV-45: a std::string_view, or a std::span of const elements, inside an
// input (an element of a vector or a span, a member of a pair, a field) has
// data of its own, as a view that is a parameter has. A view with a size
// then points at characters: front() after a check of empty() is safe.

// std-trust: builtin
#include <pork/annotations.hpp>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace viewsin {

struct Samples {
  std::span<const float> values;
};

struct Named {
  std::string_view name;
  int count;
};

// rules: SLV-45
// expect: silver: assuming
char first_word(const std::vector<std::string_view>& words) {
  if (words.empty() || words[0].empty()) return 0;
  return words[0].front();
}

// rules: SLV-45
// expect: silver: assuming
char first_of_pair(std::pair<std::string_view, int> p) {
  return p.first.empty() ? 0 : p.first.front();
}

// rules: SLV-45
// expect: silver: assuming
char first_of_field(const Named& n) {
  return n.name.empty() ? 0 : n.name.back();
}

// rules: SLV-45
// expect: silver: assuming
int first_value(const std::vector<std::span<const int>>& rows) {
  if (rows.empty() || rows[0].empty()) return 0;
  return rows[0].front();
}

// rules: SLV-45
// expect: silver: assuming
char first_in_span(std::span<const std::string_view> words) {
  if (words.empty() || words[0].empty()) return 0;
  return words[0][0];
}

// rules: SLV-45
// expect: silver: assuming
std::size_t total_length(const std::vector<std::string_view>& words) {
  std::size_t n = 0;
  for (std::string_view w : words) n += w.size();
  return n;
}

// The checks are still there: front() of a view that may be empty.
// rules: SLV-45
// expect: stone: not silver: precondition of 'std::string_view::front': !empty()
char unchecked(const std::vector<std::string_view>& words) {
  return words.empty() ? 0 : words[0].front();
}

// A float element may still be the largest one.
// rules: SLV-45
// expect: stone: not silver: arithmetic overflow on floating-point multiplication
float doubled(const Samples& s) {
  return s.values.empty() ? 0.0f : s.values.front() * 2.0f;
}

// A view in the value of a contract has data too.
// rules: SLV-45
// expect: silver: assuming
Named named(int count) {
  PORK_POST(const Named& r, r.count == count);
  return Named{"one", count};
}
// rules: SLV-45
// expect: silver: assuming
char name_start(int count) {
  const Named n = named(count);
  return n.name.empty() ? 0 : n.name.front();
}

}  // namespace viewsin
