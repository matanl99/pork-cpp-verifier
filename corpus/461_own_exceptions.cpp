// STN-83, STN-175: an exception class of the program's own, derived publicly
// and singly (step by step) from std::exception or a <stdexcept> type, may be
// thrown and caught. Its fields are value types; its constructor, destructor
// and what() are calls of the thrower, so it is Stone only if they are. An
// inherited <stdexcept> constructor takes a literal or a std::string. A
// handler may read the class's own fields.
// std-trust: builtin
#include <stdexcept>
#include <string>
#include <string_view>

int raised = 0;

struct ParseFailure : std::runtime_error {
  int column;
  // rules: STN-83
  // expect: stone: assuming
  ParseFailure(const std::string& why, int at) : std::runtime_error(why), column(at) {}
};

struct Overdrawn : std::logic_error {
  using std::logic_error::logic_error;
};

// Two steps down from std::runtime_error.
struct DeepFailure : ParseFailure {
  // rules: STN-83
  // expect: stone: assuming
  explicit DeepFailure(int at) : ParseFailure("deep", at) {}
};

// rules: STN-83
// expect: stone: throws ParseFailure
int parse_digit(char c, int at) {
  if (c < '0' || c > '9') throw ParseFailure("not a digit", at);
  return c - '0';
}

// rules: STN-175
// expect: stone: assuming
int column_of_error(char c) {
  try {
    return parse_digit(c, 4);
  } catch (const ParseFailure& e) {
    return -e.column;
  }
}

// rules: STN-83, STN-175
// expect: stone: assuming
int withdraw(int balance, int amount) {
  try {
    if (amount > balance) throw Overdrawn("overdrawn");
    return balance - amount;
  } catch (const Overdrawn&) {
    return balance;
  }
}

// rules: STN-83
// expect: stone: throws DeepFailure
int deep(int x) {
  if (x < 0) throw DeepFailure(x);
  return x;
}

// Counter cases.

struct Plain {
  int v;
};

// rules: STN-83
// expect: not-stone: throws something other than a <stdexcept> type
int throw_plain(int x) {
  if (x < 0) throw Plain{x};
  return x;
}

struct Counted : std::runtime_error {
  // rules: STN-17
  // expect: not-stone: uses variable 'raised' with static storage
  Counted() : std::runtime_error("counted") { ++raised; }
};

// rules: STN-83
// expect: not-stone: calls non-stone 'Counted::Counted'
int throw_counted(int x) {
  if (x < 0) throw Counted();
  return x;
}

struct Pointing : std::runtime_error {
  const int* where;
  // rules: STN-4
  // expect: not-stone: member of non-object type Pointing
  explicit Pointing(const int* p) : std::runtime_error("pointing"), where(p) {}
};

// rules: STN-83
// expect: not-stone: whose field 'where' is not a value type
int throw_pointing(const int& x) {
  if (x < 0) throw Pointing(&x);
  return x;
}

struct Viewing : std::runtime_error {
  std::string_view text;
  // rules: STN-4
  // expect: stone: assuming
  explicit Viewing(std::string_view t) : std::runtime_error("viewing"), text(t) {}
};

// A view in the exception would outlive what it borrows.
// rules: STN-62
// expect: not-stone
int throw_viewing(const std::string& s) {
  if (s.empty()) throw Viewing(s);
  return 0;
}

struct Hidden : private std::runtime_error {
  // rules: STN-4
  // expect: stone: assuming
  Hidden() : std::runtime_error("hidden") {}
};

// rules: STN-83
// expect: not-stone: throws something other than a <stdexcept> type
int throw_hidden(int x) {
  if (x < 0) throw Hidden();
  return x;
}

// rules: STN-83
// expect: not-stone: the argument of Overdrawn must be a string literal or a std::string
int throw_pointer_message(int x, const char* why) {
  if (x < 0) throw Overdrawn(why);
  return x;
}

// rules: STN-175
// expect: not-stone: catches ParseFailure by value
int by_value(char c) {
  try {
    return parse_digit(c, 1);
  } catch (ParseFailure e) {
    return 0;
  }
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"column_of_error", [] { return column_of_error('x') == -4 && column_of_error('7') == 7 ? 0 : 1; }},
    {"withdraw", [] { return withdraw(10, 3) == 7 && withdraw(10, 30) == 10 ? 0 : 1; }},
    {"deep", [] {
       try { deep(-2); } catch (const ParseFailure& e) { return e.column == -2 ? 0 : 1; }
       return 1;
     }});
#endif

struct DirectError : std::exception {
  int code;
  // rules: STN-83
  // expect: stone: assuming
  explicit DirectError(int n) : code(n) {}
  // rules: STN-83
  // expect: stone: assuming
  DirectError(const DirectError& other, int n) : std::exception(other), code(n) {}
};

// rules: STN-83
// expect: stone: assuming
void throw_direct(int code) {
  if (code) throw DirectError(code);
}
