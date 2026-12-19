// STN-158: a reference, pointer or view field read from a temporary
// aggregate is at most what the whole temporary holds. What it refers to
// may outlive the statement; a temporary inside it does not.
// std-trust: builtin

#include <span>
#include <string>
#include <string_view>
#include <vector>

struct Holder {
  const int& r;
};
struct Outer {
  Holder h;
  int n;
};
struct View {
  std::string_view v;
};
struct Pointer {
  const int* p;
};
struct Owner {
  std::vector<int> v;
};

// rules: STN-158
// expect: stone
Holder make(const int& x) { return Holder{x}; }

// ---- allowed

// The field refers to x, which the caller keeps alive.
// rules: STN-158, STN-62
// expect: stone
int field_of_temporary(const int& x) {
  const int& r = Holder{x}.r;
  return r;
}
// rules: STN-158, STN-62
// expect: stone
int nested_field(const int& x) {
  const int& r = Outer{Holder{x}, 1}.h.r;
  return r;
}
// rules: STN-158, STN-62
// expect: stone
int field_of_result(const int& x) {
  const int& r = make(x).r;
  return r;
}
// rules: STN-158, STN-62
// expect: stone: assuming std::basic_string::operator basic_string_view, type std::allocator, type std::basic_string, type std::basic_string_view, type std::char_traits
std::string_view view_field(const std::string& s) { return View{s}.v; }
// rules: STN-158, STN-62
// expect: stone
const int* pointer_field(const int& x) { return Pointer{&x}.p; }

// ---- rejected

// The 42 lives until the end of the statement only.
// rules: STN-158, STN-62
// expect: not-stone: loans: 'r' borrows a temporary that is destroyed at the end of the full-expression: '42'
int field_of_literal() {
  const int& r = Holder{42}.r;
  return r;
}
// rules: STN-158, STN-62
// expect: not-stone: loans: 'r' borrows a temporary that is destroyed at the end of the full-expression: '7'
int nested_literal() {
  const int& r = Outer{Holder{7}, 1}.h.r;
  return r;
}
// rules: STN-158, STN-62
// expect: not-stone: loans: 'r' borrows a temporary that is destroyed at the end of the full-expression: '5'
int result_of_literal() {
  const int& r = make(5).r;
  return r;
}
// rules: STN-158, STN-62
// expect: not-stone: loans: 'w' borrows a temporary that is destroyed at the end of the full-expression: 'std::string("abc")'
int view_of_temporary_string() {
  std::string_view w = View{std::string("abc")}.v;
  return static_cast<int>(w.size());
}
// rules: STN-158, STN-62
// expect: not-stone: loans: returns a loan of 'z', which does not outlive the function
const int* pointer_to_local() {
  int z = 0;
  return Pointer{&z}.p;
}
// What the temporary owns dies with it.
// rules: STN-158, STN-62
// expect: not-stone: loans: 's' borrows a temporary that is destroyed at the end of the full-expression
int owned_by_temporary() {
  std::span<const int> s = Owner{{1, 2}}.v;
  return s.empty() ? 0 : s[0];
}
