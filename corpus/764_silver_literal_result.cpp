// pork-args: --silver
//
// SLV-28, STN-29: a function that returns only ordinary literals returns a
// pointer to constant text in static storage; callers read it as text.

#include <string_view>

// rules: SLV-28, STN-29
// expect: silver
const char* greeting() { return "hello"; }

// rules: SLV-28, STN-170
// expect: silver
const char* answer(bool yes) { return yes ? "yes" : "longer"; }

// rules: SLV-28
// expect: silver
const char* forwarded() { return greeting(); }

// rules: SLV-28
// expect: silver
char last_letter() {
  std::string_view v = greeting();
  return v[4];
}

// rules: SLV-28
// expect: stone: not silver: precondition of 'std::string_view::operator[]'
char past_the_end() {
  std::string_view v = greeting();
  return v[5];
}

// rules: SLV-28, STN-170
// expect: stone: not silver: precondition of 'std::string_view::operator[]'
char fourth(bool yes) {
  std::string_view v = answer(yes);
  return v[3];
}

// rules: SLV-28
// expect: silver
bool same_text() {
  const char* p = forwarded();
  std::string_view s = p;
  return s.size() == 5 && p != nullptr;
}
