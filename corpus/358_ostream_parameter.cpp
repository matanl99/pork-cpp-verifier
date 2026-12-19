// STN-170: en std::ostream&-parameter som utström och egna inserterare.

#include <iostream>
#include <string>
#include <vector>

struct Age {
  int value;
};
struct Person {
  std::string name;
  Age age;
};

// rules: STN-170
// expect: stone: assuming output std::ostream&
std::ostream& operator<<(std::ostream& out, const Age& a) { return out << a.value << " år"; }

// rules: STN-170
// expect: stone: assuming output std::ostream&
std::ostream& operator<<(std::ostream& out, const Person& p) {
  out << p.name << ' ';
  return out << p.age;
}

// rules: STN-170
// expect: stone: assuming output std::ostream&
void to_stream(std::ostream& out, const Person& p) { out << p << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout, output std::ostream&
void print_age(const Age& a) { std::cout << a << '\n'; }

// --- underkänns ---

struct Other {
  int v;
};
// En inserterare som returnerar en annan ström.
// rules: STN-170
// expect: not-stone: an inserter may only return its stream parameter (STN-170)
std::ostream& operator<<(std::ostream& out, const Other& o) { return std::cout << o.v; }

inline int g_calls = 0;
struct Noisy {
  int v;
};
// rules: STN-170
// expect: not-stone: uses variable 'g_calls' with static storage
std::ostream& operator<<(std::ostream& out, const Noisy& n) {
  ++g_calls;
  return out << n.v;
}
// rules: STN-170
// expect: not-stone: calls non-stone 'operator<<'
void print_noisy(const Noisy& n) { std::cout << n << '\n'; }

struct Counted {
  int v;
};
// Ett icke-const argument: ingen inserterare enligt STN-170.
// rules: STN-170
// expect: not-stone: return type std::ostream &
std::ostream& operator<<(std::ostream& out, Counted& c) {
  ++c.v;
  return out << c.v;
}

// Strömmen får bara vara vänstra led i en kedja.
// rules: STN-170
// expect: stone: assuming output std::ostream&
void sink(std::ostream& o) { o << 0; }
// rules: STN-170
// expect: not-stone: uses the stream parameter 'out' other than as the stream of <<, put, flush or a state query (STN-170): std::cout, std::cerr, std::clog or a local stream may be passed on
void pass_on(std::ostream& out) { sink(out); }

// flush() as a statement writes out the stream's buffer (STN-170).
// rules: STN-170
// expect: stone: assuming output std::ostream&
void flush_it(std::ostream& out) { out.flush(); }

// rules: STN-170
// expect: not-stone: loans: changes 'v' while 'r' borrows
void dangling(std::vector<Age>& v) {
  const Age& r = v[0];
  v.push_back(Age{1});
  std::cout << r;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"to_stream", [] { to_stream(std::cout, Person{"Ada", {36}}); return 0; }},
    {"print_age", [] { print_age(Age{36}); return 0; }},
    {"dangling", [] { std::vector<Age> v{Age{1}}; dangling(v); return 0; }})
#endif
