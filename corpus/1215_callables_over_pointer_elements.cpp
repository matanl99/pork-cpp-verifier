// std-trust: builtin
#include <algorithm>
#include <span>
#include <vector>

// STN-117: sort and replace_if call their comparator or predicate, they do
// not store it: a lambda capturing a local by reference brings no loan into
// pointer elements. The value written by replace_if still does.

// rules: STN-117
// expect: stone: assuming
void sort_span_capturing(std::span<int*> s) {
  int k = 0;
  std::sort(s.begin(), s.end(), [&k](int* a, int* b) { return a == nullptr && b != nullptr && k == 0; });
}

// rules: STN-117
// expect: stone: assuming
void ranges_sort_vector_capturing(std::vector<int*>& v) {
  int k = 0;
  std::ranges::sort(v, [&k](int* a, int* b) { return a == nullptr && b != nullptr && k == 0; });
}

// rules: STN-117
// expect: stone: assuming
void stable_sort_vector_capturing(std::vector<int*>& v) {
  int k = 0;
  std::stable_sort(v.begin(), v.end(), [&k](int* a, int* b) { return a == nullptr && b != nullptr && k == 0; });
}

// rules: STN-117
// expect: stone: assuming
void replace_if_span_capturing(std::span<int*> s) {
  int k = 0;
  std::replace_if(s.begin(), s.end(), [&k](int* a) { return a == nullptr && k == 0; }, nullptr);
}

// rules: STN-117
// expect: stone: assuming
void ranges_replace_if_span_capturing(std::span<int*> s) {
  int k = 0;
  std::ranges::replace_if(s, [&k](int* a) { return a == nullptr && k == 0; }, nullptr);
}

// The std::ranges iterator form, with its default comparison and projection.
// rules: STN-117
// expect: stone: assuming
void ranges_sort_iterators(std::span<int*> s) { std::ranges::sort(s.begin(), s.end()); }

// rules: STN-117
// expect: stone: assuming
void ranges_sort_greater(std::vector<int*>& v) { std::ranges::sort(v.begin(), v.end(), std::ranges::greater{}); }

// The new value still counts.
// rules: STN-117
// expect: not-stone: loans: may store a loan of 'k'
void replace_if_with_local_address(std::span<int*> s) {
  int k = 0;
  std::replace_if(s.begin(), s.end(), [](int* a) { return a == nullptr; }, &k);
}

// rules: STN-117
// expect: not-stone: loans: may store a loan of 'k'
void ranges_replace_with_local_address(std::span<int*> s) {
  int k = 0;
  std::ranges::replace(s.begin(), s.end(), nullptr, &k);
}
