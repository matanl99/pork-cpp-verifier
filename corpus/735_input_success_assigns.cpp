// STN-171: a local without initializer may be the target of a formatted
// input that is a branch condition, when it is used only where it is
// assigned on every path: a read that succeeded assigned it, std's
// std::num_get stores the value it reads ([facet.num.get.virtuals]), and the
// verdict says so (`std::num_get`). A read that fails may leave it as it was
// ([istream::sentry]: a stream already failed extracts nothing), so a use
// on a path where the read may have failed is rejected, and so is a read
// that is not a condition.
// std-trust: builtin
#include <iostream>
#include <sstream>
#include <string>

// rules: STN-171
// expect: stone: assuming input std::istream&, std::num_get
int return_on_failure(std::istream& in) {
  int n;
  if (!(in >> n)) return 0;
  return n;
}

// rules: STN-171
// expect: stone: assuming input std::istream&, std::num_get
int use_on_success(std::istream& in) {
  int n;
  if (in >> n) return n * 2 > 100 ? 100 : n;
  return -1;
}

// rules: STN-171
// expect: stone: assuming input std::istream&, std::num_get
long sum_while_reading(std::istream& in) {
  long sum = 0;
  int x;
  while (in >> x) sum = x > 0 && sum < 1000000 ? sum + x : sum;
  return sum;
}

// rules: STN-171
// expect: stone: assuming input std::istream&, std::num_get
int two_targets(std::istream& in) {
  int a;
  int b;
  if (!(in >> a >> b)) return 0;
  return a > b ? a : b;
}

// rules: STN-171
// expect: stone: assuming input std::istream&, std::num_get
double later_operand(std::istream& in) {
  double d;
  if ((in >> d) && d > 0.0) return d;
  return 0.0;
}

// rules: STN-171
// expect: stone: assuming input std::istream&, std::num_get
int either_fails(std::istream& in) {
  int a;
  int b;
  if (!(in >> a) || !(in >> b)) return 0;
  return a < b ? a : b;
}

// An assignment on the failure path is an assignment too.
// rules: STN-171
// expect: stone: assuming input std::istream&, std::num_get
int fallback_assigned(std::istream& in) {
  int n;
  if (!(in >> n)) n = 7;
  return n;
}

// rules: STN-171
// expect: stone: assuming std::num_get
int from_string(const std::string& text) {
  std::istringstream in(text);
  int n;
  if (!(in >> n)) return -1;
  return n;
}

// rules: STN-171
// expect: not-stone: local variable 'n' is read into before it is assigned, and used where the read may have failed
int used_after_failure(std::istream& in) {
  int n;
  if (!(in >> n)) return n;
  return 0;
}

// The read as a statement, tested right after: as the read in the condition.
// rules: STN-171
// expect: stone: assuming input std::istream&
int read_as_statement(std::istream& in) {
  int n;
  in >> n;
  if (in.fail()) return 0;
  return n;
}

// rules: STN-171
// expect: not-stone: local variable 'n' is read into before it is assigned, and used where the read may have failed
int read_unchecked(std::istream& in) {
  int n;
  in >> n;
  return n;
}

// After the loop the last read failed.
// rules: STN-171
// expect: not-stone: local variable 'x' is read into before it is assigned, and used where the read may have failed
int last_after_loop(std::istream& in) {
  int x;
  while (in >> x) {
  }
  return x;
}

// rules: STN-171
// expect: not-stone: local variable 'b' may be read before it is assigned
int either_read(std::istream& in) {
  int a = 0;
  int b;
  if ((in >> a) || (in >> b)) return a + (b > 0 ? 1 : 0);
  return 0;
}

// rules: STN-171
// expect: not-stone: local variable 'n' is read into before it is assigned, and used where the read may have failed
int captured_after_failure(std::istream& in) {
  int n;
  in >> n;
  auto f = [n] { return n; };
  return f();
}

// A new n each iteration: the one read before does not count.
// rules: STN-171
// expect: not-stone: local variable 'n' may be read before it is assigned
int per_iteration(std::istream& in) {
  int last = 0;
  for (int i = 0; i < 2; ++i) {
    int n;
    if (i == 0 && !(in >> n)) return 0;
    last = n;
  }
  return last;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"return_on_failure", [] { std::istringstream s("x"); return return_on_failure(s) == 0 ? 0 : 1; }},
               {"use_on_success", [] { std::istringstream s("21"); return use_on_success(s) == 21 ? 0 : 1; }},
               {"sum_while_reading", [] { std::istringstream s("1 2 3 x"); return sum_while_reading(s) == 6 ? 0 : 1; }},
               {"two_targets", [] { std::istringstream s("4 x"); return two_targets(s) == 0 ? 0 : 1; }},
               {"later_operand", [] { std::istringstream s("x"); return later_operand(s) == 0.0 ? 0 : 1; }},
               {"either_fails", [] { std::istringstream s("3 x"); return either_fails(s) == 0 ? 0 : 1; }},
               {"fallback_assigned", [] { std::istringstream s("x"); return fallback_assigned(s) == 7 ? 0 : 1; }},
               {"from_string", [] { return from_string("12") == 12 ? 0 : 1; }},
               {"used_after_failure", [] { std::istringstream s; s.setstate(std::ios::failbit); return used_after_failure(s) >= 0 ? 0 : 1; }},
               {"read_as_statement", [] { std::istringstream s; s.setstate(std::ios::failbit); return read_as_statement(s) >= 0 ? 0 : 1; }},
               {"last_after_loop", [] { std::istringstream s("x"); return last_after_loop(s) >= 0 ? 0 : 1; }},
               {"either_read", [] { std::istringstream s("1"); return either_read(s) >= 0 ? 0 : 1; }},
               {"captured_after_failure", [] { std::istringstream s; s.setstate(std::ios::failbit); return captured_after_failure(s) >= 0 ? 0 : 1; }},
               {"per_iteration", [] { std::istringstream s("5"); return per_iteration(s) >= 0 ? 0 : 1; }})
#endif
