// STN-175: try-block med hanterare för std:s undantag. Hanteraren nås från
// varje punkt i try-blocket med tillståndet där (flytt, lån, tomhet,
// liveness), try-blockets lokala variabler förstörs före hanteraren, och
// undantagsobjektet används bara som e.what().

// std-trust: builtin

#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Stone i dag (STN-83): kastar en <stdexcept>-typ med en literal.
// rules: STN-83
// expect: stone: assuming std::basic_string::empty, std::basic_string::size, throws std::invalid_argument, type std::allocator, type std::basic_string, type std::char_traits
int parse(const std::string& s) {
  if (s.empty()) throw std::invalid_argument("tomt");
  return static_cast<int>(s.size());
}

// ---- ska bli Stone
// rules: STN-175
// expect: stone: assuming dispatch std::exception::~exception, std::basic_string::empty, std::basic_string::size, throws std::invalid_argument, type std::allocator, type std::basic_string, type std::char_traits
int catch_one(const std::string& s) {
  try {
    return parse(s);
  } catch (const std::invalid_argument&) {
    return -1;
  }
}
// rules: STN-175
// expect: stone: assuming dispatch std::exception::what, dispatch std::exception::~exception, std::allocator::allocator, std::basic_string::basic_string, std::basic_string::empty, std::basic_string::size, std::operator+, std::to_string, throws std::invalid_argument, type std::allocator, type std::basic_string, type std::char_traits
std::string catch_what(const std::string& s) {
  try {
    return std::to_string(parse(s));
  } catch (const std::exception& e) {
    return std::string("fel: ") + e.what();
  }
}
// rules: STN-175
// expect: stone: assuming dispatch std::exception::~exception, std::basic_string::empty, std::basic_string::size, throws std::invalid_argument, type std::allocator, type std::basic_string, type std::char_traits
int catch_all(const std::string& s) {
  try {
    return parse(s);
  } catch (...) {
    return -1;
  }
}
// rules: STN-175
// expect: stone: assuming dispatch std::exception::~exception, std::basic_string::empty, std::basic_string::size, throws std::invalid_argument, type std::allocator, type std::basic_string, type std::char_traits
int several_handlers(const std::string& s) {
  try {
    return parse(s);
  } catch (const std::invalid_argument&) {
    return -1;
  } catch (const std::exception&) {
    return -2;
  }
}
// v har ett värde innan try, så det har ett värde efteråt på båda vägarna.
// rules: STN-175
// expect: stone: assuming dispatch std::exception::~exception, std::basic_string::empty, std::basic_string::size, throws std::invalid_argument, type std::allocator, type std::basic_string, type std::char_traits
int assigned_before(const std::string& s) {
  int v = 0;
  try {
    v = parse(s);
  } catch (...) {
  }
  return v;
}
// En loop där hanteraren returnerar.
// rules: STN-175
// expect: stone: assuming dispatch std::exception::what, dispatch std::exception::~exception, std::basic_string::empty, std::basic_string::size, throws std::invalid_argument, type std::allocator, type std::basic_string, type std::basic_string_view, type std::char_traits, type std::vector
int sum_lines(const std::vector<std::string>& lines) {
  int sum = 0;
  for (const std::string& l : lines) {
    try {
      sum += parse(l);
    } catch (const std::exception& e) {
      return -static_cast<int>(std::string_view(e.what()).size());
    }
  }
  return sum;
}
// Kasta en ny <stdexcept> i hanteraren (STN-83).
// rules: STN-175
// expect: stone: assuming dispatch std::exception::~exception, std::basic_string::empty, std::basic_string::size, throws std::invalid_argument, throws std::runtime_error, type std::allocator, type std::basic_string, type std::char_traits
int translate(const std::string& s) {
  try {
    return parse(s);
  } catch (const std::invalid_argument&) {
    throw std::runtime_error("kunde inte tolka");
  }
}
// Nästlade.
// rules: STN-175
// expect: stone: assuming dispatch std::exception::~exception, std::basic_string::empty, std::basic_string::size, throws std::invalid_argument, type std::allocator, type std::basic_string, type std::char_traits
int nested(const std::string& a, const std::string& b) {
  try {
    int x = 0;
    try {
      x = parse(a);
    } catch (const std::invalid_argument&) {
      x = 1;
    }
    return x + parse(b);
  } catch (...) {
    return -1;
  }
}

// ---- ska underkännas
// v tilldelas bara om parse returnerar: kanske otilldelad efter hanteraren.
// rules: STN-175
// expect: not-stone: local variable 'v' may be read before it is assigned: it is assigned in the try block at line 120, and an exception may come first (STN-17, STN-175)
int uninit_in_try(const std::string& s) {
  int v;
  try {
    v = parse(s);
  } catch (...) {
  }
  return v;
}
// what() lånar undantagsobjektet, som dör när hanteraren slutar.
// rules: STN-175
// expect: not-stone: loans: 'w' borrows 'e[*]', which goes out of scope at line 135 while 'w' is used at line 136
std::size_t what_escapes(const std::string& s) {
  std::string_view w;
  try {
    parse(s);
  } catch (const std::exception& e) {
    w = e.what();
  }
  return w.size();
}
// Hanteraren kan nås efter push_back (bad_alloc), när it kan vara ogiltig.
// rules: STN-175
// expect: not-stone: loans: changes 'v' while 'it' borrows 'v[*]' and is used later (changed at line 144, used at line 146)
int loan_across(std::vector<int>& v, const std::string& s) {
  auto it = v.begin();
  try {
    v.push_back(parse(s));
  } catch (...) {
    return v.empty() ? 0 : *it;
  }
  return 0;
}
// Fånga per värde: en kopia av en polymorf typ (slicing).
// rules: STN-175
// expect: not-stone: catches std::exception by value (STN-175: catch (const E&) or catch (...))
int catch_by_value(const std::string& s) {
  try {
    return parse(s);
  } catch (std::exception e) {
    return -1;
  }
}
// Fånga per icke-const referens: kan ändra undantaget.
// rules: STN-175
// expect: not-stone: catches std::exception by non-const reference (STN-175: catch (const E&) or catch (...))
int catch_nonconst(const std::string& s) {
  try {
    return parse(s);
  } catch (std::exception& e) {
    return -1;
  }
}
struct MyError { int code; };
// En egen typ: kan bara kastas av kod utanför Stone.
// rules: STN-175
// expect: not-stone: catches MyError (STN-175: only std::exception, the <stdexcept> types, std::bad_alloc, the vocabulary types' exceptions and classes derived from them)
int catch_own_type(const std::string& s) {
  try {
    return parse(s);
  } catch (const MyError& e) {
    return e.code;
  }
}
// Kasta vidare.
// rules: STN-175
// expect: not-stone: rethrow (throw;) (STN-175: a handler may throw a <stdexcept> type, not rethrow)
int rethrow(const std::string& s) {
  try {
    return parse(s);
  } catch (...) {
    throw;
  }
}
// Function-try-block: a try block around the body, the handler sees the parameters.
// rules: STN-175
// expect: stone: assuming
int function_try(const std::string& s, int fallback) try {
  return parse(s);
} catch (...) {
  return fallback;
}


// ---- vägarna från try-blocket
// rules: STN-83
// expect: stone: assuming throws std::invalid_argument
int g(int x) {
  if (x < 0) throw std::invalid_argument("neg");
  return x;
}
// lån som skapas och tas bort mitt i blocket, med en konstruktor emellan
// rules: STN-175
// expect: not-stone: loans: changes 's' while 'w' borrows 's[*]' and is used later (changed at line 219, used at line 220)
std::size_t mid_block(std::string s, const std::string& a, int x) {
  std::string_view w = a;
  try {
    w = s;
    std::string t(static_cast<std::size_t>(x), 'x');
    w = a;
    g(x);
  } catch (...) {
    s.append(100, 'y');
    return w.size();
  }
  return w.size();
}
// lån av en lokal i try-blocket, kvar i hanteraren
// rules: STN-175
// expect: not-stone: loans: 'w' borrows 't[*]', which goes out of scope at line 234 while 'w' is used at line 235
std::size_t local_dies(const std::string& a, int x) {
  std::string_view w = a;
  try {
    std::string t(static_cast<std::size_t>(x), 'x');
    w = t;
    g(x);
    w = a;
  } catch (...) {
    return w.size();
  }
  return w.size();
}
// flytt i try, används i hanteraren
// rules: STN-175
// expect: not-stone: 's' is used after std::move(s)
std::size_t moved_in_try(std::string s, int x) {
  try {
    std::string t = std::move(s);
    g(x);
    s = t;
  } catch (...) {
    return s.size();
  }
  return s.size();
}
// vyn används bara i hanteraren; ändring i try
// rules: STN-175
// expect: not-stone: loans: changes 's' while 'w' borrows 's[*]' and is used later (changed at line 258, used at line 261)
std::size_t live_in_handler(std::string s, int x) {
  std::string_view w = s;
  try {
    s.append(100, 'y');
    g(x);
  } catch (...) {
    return w.size();
  }
  return 0;
}
// unique_ptr tom i hanteraren
// rules: STN-175
// expect: not-stone: loans: dereferences 'p', which may be empty (line 275)
int empty_in_handler(int x) {
  std::unique_ptr<int> p = std::make_unique<int>(1);
  try {
    std::unique_ptr<int> q = std::move(p);
    g(x);
    p = std::move(q);
  } catch (...) {
    return *p;
  }
  return *p;
}
// e som argument
int take(const std::exception& e);
// rules: STN-175
// expect: not-stone: uses the caught exception 'e' other than in e.what() (STN-175)
int pass_e(int x) {
  try {
    return g(x);
  } catch (const std::exception& e) {
    return take(e);
  }
}
// hanteraren fortsätter loopen
// rules: STN-175
// expect: stone: assuming dispatch std::exception::~exception, throws std::invalid_argument, type std::allocator, type std::vector
int loop_continue(const std::vector<int>& v) {
  int sum = 0;
  for (int x : v) {
    try {
      sum += g(x);
    } catch (const std::invalid_argument&) {
      continue;
    }
  }
  return sum;
}
// inre hanterare som kastar vidare till den yttre
// rules: STN-175
// expect: stone: assuming dispatch std::exception::what, dispatch std::exception::~exception, throws std::invalid_argument, throws std::runtime_error, type std::basic_string_view, type std::char_traits
int inner_to_outer(int x) {
  try {
    try {
      return g(x);
    } catch (const std::invalid_argument&) {
      throw std::runtime_error("inner");
    }
  } catch (const std::runtime_error& e) {
    return static_cast<int>(std::string_view(e.what()).size());
  }
}
// kontroll: samma som moved_in_try utan try
// rules: STN-96
// expect: stone: assuming std::basic_string::basic_string, std::basic_string::operator=, std::basic_string::size, throws std::invalid_argument, type std::allocator, type std::basic_string, type std::char_traits
std::size_t moved_no_try(std::string s, int x) {
  std::string t = std::move(s);
  g(x);
  s = t;
  return s.size();
}
// kontroll: local_dies utan att hanteraren använder w
// rules: STN-175
// expect: stone: assuming dispatch std::exception::~exception, std::allocator::allocator, std::basic_string::basic_string, std::basic_string::operator basic_string_view, throws std::invalid_argument, type std::allocator, type std::basic_string, type std::basic_string_view, type std::char_traits
std::size_t local_dies_unused(const std::string& a, int x) {
  std::string_view w = a;
  try {
    std::string t(static_cast<std::size_t>(x), 'x');
    w = t;
    g(x);
    w = a;
  } catch (...) {
    return 0;
  }
  return w.size();
}

// v = 0; as a whole statement before the try, in the same block: v has a
// value on every path into the try block.
// rules: STN-175
// expect: stone: assuming dispatch std::exception::~exception, throws std::invalid_argument
int assigned_by_statement(int x) {
  int v;
  v = 0;
  try {
    v = g(x);
  } catch (...) {
  }
  return v;
}
// A case label between the assignment and the try: a jump to it skips
// v = 0;, so v may be unassigned after the try.
// rules: STN-175
// expect: not-stone: local variable 'v' may be read before it is assigned
int case_between(int x, int k) {
  int v;
  switch (k) {
    case 0:;
      v = 0;
      [[fallthrough]];
    case 1:;
      try {
        v = g(x);
      } catch (...) {
      }
      return v;
    default:
      return 0;
  }
}
// The assignment before the try is to another variable.
// rules: STN-175
// expect: not-stone: local variable 'v' may be read before it is assigned
int other_assigned(int x) {
  int v;
  int w;
  w = 0;
  try {
    v = g(x);
  } catch (...) {
  }
  return v + w;
}

// ---- function-try-block (not of a constructor or destructor)

// The handler runs with the state after a move in the try block.
// rules: STN-175, STN-17
// expect: not-stone: 's' is used after std::move(s)
void function_try_moved(std::string s, std::vector<std::string>& out) try {
  out.push_back(std::move(s));
  static_cast<void>(parse(out.back()));
} catch (...) {
  out.push_back(s);
}

// Flowing off the handler is flowing off the function ([except.handle]).
// rules: STN-175
// expect: not-stone: the end of the function can be reached without a return
int function_try_falls_off(const std::string& s) try {
  return parse(s);
} catch (...) {
  static_cast<void>(s);
}

// A constructor's handler rethrows when it ends: still rejected.
struct FromText {
  int value;
  // rules: STN-175
  // expect: not-stone: a function-try-block (STN-175: only a try block in the body)
  explicit FromText(const std::string& s) try : value(parse(s)) {
  } catch (...) {
  }
};
