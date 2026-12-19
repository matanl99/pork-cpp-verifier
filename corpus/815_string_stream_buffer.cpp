// std-trust: builtin
//
// str(s) replaces the buffer of a local string stream and view() borrows
// it (STN-230); str() is a copy.

#include <sstream>
#include <string>
#include <string_view>

// rules: STN-230
// expect: stone: assuming
int replaced_then_read() {
  std::stringstream s;
  s.str("42");
  int y = 0;
  s >> y;
  return y;
}

// rules: STN-230
// expect: stone: assuming
bool viewed_while_alive() {
  std::stringstream s("abc");
  auto v = s.view();
  return v.empty();
}

// rules: STN-230, STN-10
// expect: not-stone: loans: returns a loan of 's[*]', which does not outlive the function
std::string_view view_outlives_stream() {
  std::stringstream s("abc");
  return s.view();
}

// rules: STN-230, STN-62
// expect: not-stone: loans: changes 's' while 'v' borrows 's[*]' and is used later
bool view_after_replace() {
  std::stringstream s("abc");
  auto v = s.view();
  s.str("xyz");
  return v[0] == 'a';
}

// rules: STN-230, STN-62
// expect: not-stone: loans: changes 's' while 'v' borrows 's[*]' and is used later
int view_after_write() {
  std::ostringstream s;
  s << 4;
  auto v = s.view();
  s << 5;
  return static_cast<int>(v.size());
}

// The view is not used after the change.
// rules: STN-230
// expect: stone: assuming
bool replaced_after_last_use() {
  std::stringstream s("abc");
  auto v = s.view();
  bool empty = v.empty();
  s.str("xyz");
  return empty;
}

// str() is a copy, which outlives the change.
// rules: STN-230
// expect: stone: assuming
int copy_after_replace() {
  std::stringstream s("abc");
  std::string c = s.str();
  s.str("xyz");
  return c[0];
}

// The stream keeps no loan of the string it gets.
// rules: STN-230
// expect: stone: assuming
int replaced_from_inner_string() {
  std::istringstream s;
  {
    std::string t = "12";
    s.str(t);
  }
  int y = 0;
  s >> y;
  return y + static_cast<int>(s.view().size());
}

// Unsequenced with the view.
// rules: STN-230
// expect: not-stone: side effect inside expression
std::size_t replaced_inside_expression() {
  std::ostringstream s;
  return s.view().size() + (s.str("1"), 0u);
}
