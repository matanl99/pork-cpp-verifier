// std-trust: builtin
#include <algorithm>
#include <iterator>
#include <random>
#include <string>
#include <string_view>
#include <vector>

// rules: STN-77
// expect: stone: assuming
std::vector<int> common(const std::vector<int>& a, const std::vector<int>& b) {
  std::vector<int> out;
  std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(out));
  return out;
}

// rules: STN-77
// expect: stone: assuming
void evens_first(std::vector<int>& v) {
  std::partition(v.begin(), v.end(), [](int x) { return x % 2 == 0; });
}

// rules: STN-77
// expect: stone: assuming
void as_heap(std::vector<int>& v) { std::make_heap(v.begin(), v.end()); }

// rules: STN-77
// expect: stone: assuming
bool before(const std::vector<int>& a, const std::vector<int>& b) {
  return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end());
}
using V = std::vector<int>;

// rules: STN-77
// expect: stone: assuming
void stable(V& v) {
  std::stable_partition(v.begin(), v.end(), [](int x) { return x < 0; });
}

// rules: STN-77
// expect: stone: assuming
void push(V& v) { std::push_heap(v.begin(), v.end()); }

// rules: STN-77
// expect: stone: assuming
void pop(V& v) { std::pop_heap(v.begin(), v.end()); }

// rules: STN-77
// expect: stone: assuming
void mix(V& v, unsigned seed) {
  std::mt19937 g(seed);
  std::shuffle(v.begin(), v.end(), g);
}

// rules: STN-77
// expect: stone: assuming
bool subset(const V& a, const V& b) { return std::includes(a.begin(), a.end(), b.begin(), b.end()); }

// rules: STN-77
// expect: stone: assuming
void united(const V& a, const V& b, V& out) {
  std::set_union(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(out));
}

// rules: STN-77
// expect: stone: assuming
void minus_set(const V& a, const V& b, V& out) {
  std::set_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(out));
}

// rules: STN-77
// expect: stone: assuming
void filtered(const V& a, V& out) {
  std::remove_copy_if(a.begin(), a.end(), std::back_inserter(out), [](int x) { return x < 0; });
}

// rules: STN-77
// expect: stone: assuming
void dedup(const V& a, V& out) { std::unique_copy(a.begin(), a.end(), std::back_inserter(out)); }

// rules: STN-77
// expect: not-stone: loans: the range (first, last)
void mixed(V& a, V& b) { std::make_heap(a.begin(), b.end()); }

// rules: STN-77
// expect: not-stone: loans: the range (first, last)
bool crossed(const V& a, const V& b) { return std::includes(a.begin(), a.end(), b.begin(), a.end()); }

// rules: STN-77
// expect: not-stone: loans: iterator arguments 1 and 3
void alias_out(V& a) { std::unique_copy(a.begin(), a.end(), a.begin()); }

// rules: STN-77
// expect: not-stone: loans: iterator arguments 1 and 5
void alias_set(V& a, const V& b) { std::set_union(a.begin(), a.end(), b.begin(), b.end(), a.begin()); }

// rules: STN-77
// expect: not-stone: loans: operands
void overlap(V& a) { std::unique_copy(a.begin(), a.end(), std::back_inserter(a)); }

// rules: STN-77
// expect: stone: assuming
bool self_compare(const V& a) { return std::lexicographical_compare(a.begin(), a.end(), a.begin(), a.end()); }

// rules: STN-77
// expect: not-stone: loans: iterator arguments 3 and 5
void second_out(const V& a, V& b) { std::set_difference(a.begin(), a.end(), b.begin(), b.end(), b.begin()); }

// rules: STN-77
// expect: stone: assuming
bool output_end(const V& a, V& out) {
  auto it = std::unique_copy(a.begin(), a.end(), out.begin());
  return it == out.end();
}

// rules: STN-77
// expect: not-stone: loans: compares 'out[*]' with 'a[*]'
bool wrong_end(const V& a, V& out) {
  auto it = std::unique_copy(a.begin(), a.end(), out.begin());
  return it == a.end();
}

// rules: STN-77
// expect: not-stone: loans: changes 'out'
bool lost_output(const V& a, V& out) {
  auto it = std::unique_copy(a.begin(), a.end(), out.begin());
  out.clear();
  return it == out.end();
}

// STN-117, STN-134. The inserted views must retain the loan of text.
// Const iterators isolate the input from any possible write through it.
using Views = std::vector<std::string_view>;

// rules: STN-117, STN-134
// expect: not-stone: loans: returns a loan of 'text[*]'
Views dangling_unique_copy() {
  std::string text = "abcd";
  Views src;
  src.push_back(std::string_view(text));
  Views dst;
  std::unique_copy(src.cbegin(), src.cend(), std::back_inserter(dst));
  return dst;
}

// rules: STN-117, STN-134
// expect: not-stone: loans: returns a loan of 'text[*]'
Views dangling_remove_copy_if() {
  std::string text = "abcd";
  Views src;
  src.push_back(std::string_view(text));
  Views dst;
  std::remove_copy_if(src.cbegin(), src.cend(), std::back_inserter(dst), [](std::string_view v) { return v.empty(); });
  return dst;
}

// rules: STN-117, STN-134
// expect: not-stone: loans: returns a loan of 'text[*]'
Views dangling_set_intersection() {
  std::string text = "abcd";
  Views src;
  src.push_back(std::string_view(text));
  Views dst;
  std::set_intersection(src.cbegin(), src.cend(), src.cbegin(), src.cend(), std::back_inserter(dst));
  return dst;
}

// rules: STN-117, STN-134
// expect: not-stone: loans: returns a loan of 'text[*]'
Views dangling_set_union() {
  std::string text = "abcd";
  Views src;
  src.push_back(std::string_view(text));
  Views dst;
  std::set_union(src.cbegin(), src.cend(), src.cbegin(), src.cend(), std::back_inserter(dst));
  return dst;
}

// rules: STN-117, STN-134
// expect: not-stone: loans: returns a loan of 'text[*]'
Views dangling_set_difference() {
  std::string text = "abcd";
  Views src;
  src.push_back(std::string_view(text));
  Views dst;
  std::set_difference(src.cbegin(), src.cend(), src.cend(), src.cend(), std::back_inserter(dst));
  return dst;
}

// rules: STN-117, STN-134
// expect: stone: assuming
Views static_text() {
  Views src;
  src.push_back(std::string_view("abcd"));
  Views dst;
  std::unique_copy(src.cbegin(), src.cend(), std::back_inserter(dst));
  return dst;
}
