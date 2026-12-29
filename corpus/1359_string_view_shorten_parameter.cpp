// std-trust: builtin
// STN-62: std::basic_string_view's remove_prefix and remove_suffix change
// only the view's bounds ([string.view.modifiers]), so a callee that
// shortens its by-value view changes nothing the caller can see, also
// while a range-for borrows the literals the views point into.
#include <cstddef>
#include <string_view>
#include <vector>

// rules: STN-62
// expect: stone: assuming precondition std::basic_string_view::remove_prefix
std::size_t rest_after_first(std::string_view text) {
  text.remove_prefix(1);
  return text.size();
}

// rules: STN-62
// expect: stone: assuming precondition std::basic_string_view::remove_prefix
std::size_t total_rest() {
  std::size_t total = 0;
  for (auto word : {"one", "two", "three"}) total += rest_after_first(word);
  return total;
}

// The same through a lambda.
// rules: STN-62
// expect: stone: assuming precondition std::basic_string_view::remove_suffix
std::size_t total_without_last() {
  auto drop_last = [](std::string_view text) {
    text.remove_suffix(1);
    return text.size();
  };
  std::size_t total = 0;
  for (auto word : {"ab", "cde"}) total += drop_last(word);
  return total;
}

// A view shortened through a reference is the caller's own view.
// rules: STN-62
// expect: stone: assuming precondition std::basic_string_view::remove_prefix
std::size_t shorten_in_place(std::string_view& text) {
  text.remove_prefix(1);
  return text.size();
}

// rules: STN-62
// expect: stone: assuming precondition std::basic_string_view::remove_prefix
std::size_t total_in_place() {
  std::size_t total = 0;
  for (auto word : {"xy", "zw"}) {
    std::string_view view = word;
    total += shorten_in_place(view);
  }
  return total;
}

// --- Rejected ---

// A real change of the range under the loop.
// rules: STN-62
// expect: not-stone: loans: changes 'letters' while the range-for iterator borrows 'letters[*]'
std::size_t grows(std::vector<char>& letters) {
  std::size_t total = 0;
  for (char c : letters) {
    total += static_cast<std::size_t>(c);
    letters.push_back('a');
  }
  return total;
}
