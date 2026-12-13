// view() på en strängström ([ostringstream.members], [stringbuf.members])
// ger en vy in i strömmens egen buffert. Strömmen är varken gsl::Owner eller
// gsl::Pointer men äger bufferten genom egna pekarfält, så vyn lånar
// strömmens ägda lagring (STN-132). När strömmen växer eller försvinner
// dinglar vyn.
// pork-args: --no-warnings
#include <sstream>
#include <string_view>

// --- godtas -------------------------------------------------------------------

// rules: STN-132
// expect: stone: assuming
int view_before_change() {
  std::ostringstream os;
  os << "abc";
  const std::string_view v = os.view();
  const int n = static_cast<int>(v.size());
  os << "def";
  return n;
}

// --- avvisas ------------------------------------------------------------------

// rules: STN-132, STN-62
// expect: not-stone: loans: changes 'os' while 'v' borrows 'os[*]' and is used later
int view_then_grow() {
  std::ostringstream os;
  os << "abcdefghijklmnopqrstuvwxyz0123456789";
  const std::string_view v = os.view();
  for (int i = 0; i < 100; ++i) os << "0123456789";
  return v[0] == 'a' ? 12345 : 0;
}

// rules: STN-132, STN-62
// expect: not-stone: loans: 'v' borrows 'os[*]', which goes out of scope at line 43 while 'v' is used at line 44
int view_outlives() {
  std::string_view v;
  {
    std::ostringstream os;
    os << "abcdefghijklmnopqrstuvwxyz0123456789";
    v = os.view();
  }
  return v[0] == 'a' ? 12345 : 0;
}

// rules: STN-132, STN-62
// expect: not-stone: loans: changes 'sb' while 'v' borrows 'sb[*]' and is used later
int stringbuf_view() {
  std::stringbuf sb;
  sb.sputn("abcdefghijklmnopqrstuvwxyz0123456789", 36);
  const std::string_view v = sb.view();
  for (int i = 0; i < 100; ++i) sb.sputn("0123456789", 10);
  return v[0] == 'a' ? 12345 : 0;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"view_before_change", [] { return view_before_change() == 3 ? 0 : 1; }},
    {"view_then_grow", [] { return view_then_grow() == 12345 ? 1 : 0; }},
    {"view_outlives", [] { return view_outlives() == 12345 ? 1 : 0; }},
    {"stringbuf_view", [] { return stringbuf_view() == 12345 ? 1 : 0; }})
#endif
