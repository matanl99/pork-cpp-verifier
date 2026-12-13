// pork-args: --silver
//
// SLV-23: o->m(args) on a std::optional is (*o).m(args): the check of
// has_value() at the call, then the call on the value itself, also when the
// value is a modelled std type (a std::string, a std::vector, a std::span or
// a view) and the call writes to it.

// std-trust: builtin
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace arrowcalls {

// rules: SLV-23
// expect: silver: assuming
std::size_t name_length(const std::optional<std::string>& name) {
  return name ? name->size() : 0;
}

// rules: SLV-23
// expect: silver: assuming
bool has_dash(const std::optional<std::string>& name) {
  return name && name->find('-') != std::string::npos;
}

// rules: SLV-23
// expect: silver: assuming
int first_score(const std::optional<std::vector<int>>& scores) {
  return scores && !scores->empty() ? scores->front() : 0;
}

// A write through -> changes the vector in the optional.
// rules: SLV-23
// expect: silver: assuming
int after_push(void) {
  std::optional<std::vector<int>> scores = std::vector<int>{};
  scores->push_back(7);
  return scores->front();
}

// rules: SLV-23
// expect: stone: not silver: precondition of 'std::vector::front': !empty()
int after_clear(void) {
  std::optional<std::vector<int>> scores = std::vector<int>{};
  scores->push_back(7);
  scores->clear();
  return scores->front();
}

// rules: SLV-23
// expect: silver: assuming
void add_one(std::optional<std::vector<int>>& scores) {
  if (scores && scores->size() < 4) scores->push_back(1);
}

// rules: SLV-23
// expect: silver: assuming
char word_start(std::string_view text) {
  std::optional<std::string_view> word = text;
  return word->empty() ? 0 : word->front();
}

// rules: SLV-23
// expect: silver: assuming
bool word_is_ab(std::string_view text) {
  std::optional<std::string_view> word = text;
  return word->starts_with("ab");
}

// rules: SLV-23
// expect: silver: assuming
int second_value(std::span<const int> values) {
  std::optional<std::span<const int>> part = values;
  return part->size() < 2 ? 0 : part->first(2)[1];
}

// The check of has_value() is still there.
// rules: SLV-23
// expect: stone: not silver: precondition of 'std::optional::operator->': has_value()
char unchecked_start(const std::optional<std::string>& name) {
  return name->empty() ? 0 : name->front();
}

}  // namespace arrowcalls
