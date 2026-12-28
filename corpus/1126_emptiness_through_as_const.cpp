// std::as_const(x) is x itself as a const lvalue ([utility.as.const]): a
// test of x's emptiness holds for a read through std::as_const(x), and a
// test through std::as_const(x) holds for x (STN-89).
// std-trust: builtin
#include <span>
#include <string_view>
#include <utility>
#include <vector>

struct Holder {
  std::string_view v;
};

// rules: STN-89
// expect: stone: assuming
char read_through(std::string_view& s) {
  if (s.empty()) return 0;
  return *std::as_const(s).data();
}

// rules: STN-89
// expect: stone: assuming
char begin_through(std::string_view& s) {
  if (s.size() == 0) return 0;
  return *std::as_const(s).begin();
}

// rules: STN-89
// expect: stone: assuming
int span_through(std::span<const int>& s) {
  if (s.empty()) return 0;
  return *std::as_const(s).data();
}

// rules: STN-89
// expect: stone: assuming
int vector_through(std::vector<int>& v) {
  if (v.empty()) return 0;
  return *std::as_const(v).data();
}

// rules: STN-89
// expect: stone: assuming
char field_through(Holder& h) {
  if (h.v.empty()) return 0;
  return *std::as_const(h.v).data();
}

// rules: STN-89
// expect: stone: assuming
char test_through(std::string_view& s) {
  if (std::as_const(s).empty()) return 0;
  return *s.data();
}

// --- Still rejected ---

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
char no_test(std::string_view& s) { return *std::as_const(s).data(); }

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
char emptied_between(std::string_view& s) {
  if (s.empty()) return 0;
  s = {};
  return *std::as_const(s).data();
}

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
char other_view(std::string_view& s, std::string_view& t) {
  if (s.empty()) return 0;
  return *std::as_const(t).data();
}
