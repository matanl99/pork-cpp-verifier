// Standardinitiering genom std-aggregat (STN-15, STN-75): en std-typ
// initierar sig själv bara om den har en egen standardkonstruktor (vector,
// string, pair). std::array, std::div_t och std::timespec är aggregat: utan
// initierare får deras skalärer obestämda värden, som i en egen struct.
// Hittat i en granskning (testsamlingen, false_stone_std_array_uninit).
#include <array>
#include <cstdlib>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

struct Pt {
  unsigned x;
  unsigned y;
};
struct T1 {
  std::array<unsigned, 2> a;
  unsigned k = 1;
};
struct T4 {
  std::string s;
  unsigned n;
};
template <class T>
struct W {
  T v;
  unsigned k = 1;
};
struct D {
  std::div_t d;
  unsigned k = 1;
};
struct TS {
  std::timespec t;
  unsigned k = 1;
};
struct Owns {
  std::vector<unsigned> v;
  std::string s;
  std::pair<unsigned, unsigned> p;
  std::array<std::string, 2> names;
  unsigned k = 1;
};
struct Ctor {
  std::array<unsigned, 2> a;
  // rules: STN-66
  // expect: not-stone: default-initialized std::array<unsigned int, 2> (fields not initialized)
  Ctor() {}
};

// rules: STN-15
// expect: not-stone: field 'a' of T1 is not initialized
unsigned array_field() {
  T1 t;
  return t.a[0];
}

// rules: STN-15
// expect: not-stone: field 'v' of W<std::array<unsigned int, 2>> is not initialized
unsigned array_field_in_template() {
  W<std::array<unsigned, 2>> w;
  return w.v[0];
}

// rules: STN-15, STN-75
// expect: not-stone: field 'a' of T1 is not initialized
unsigned array_of_struct_with_array_field() {
  std::array<T1, 1> a;
  return a[0].a[1];
}

// rules: STN-15, STN-75
// expect: not-stone: field 'n' of T4 is not initialized
unsigned array_of_struct_with_string() {
  std::array<T4, 1> a;
  return a[0].n;
}

// rules: STN-15
// expect: not-stone: field 'd' of D is not initialized
int div_t_field() {
  D x;
  return x.d.quot;
}

// rules: STN-15
// expect: not-stone: field 't' of TS is not initialized
long timespec_field() {
  TS x;
  return x.t.tv_sec;
}

// rules: STN-15
// expect: not-stone: local variable 'd' is not initialized
int div_t_local() {
  std::div_t d;
  return d.quot;
}

// --- Godkänns ---

// std-typer med egen standardkonstruktor initierar sig själva.
// rules: STN-15
// expect: stone: assuming
unsigned owns() {
  const Owns o;
  return o.k + static_cast<unsigned>(o.v.size() + o.s.size() + o.names[0].size()) + o.p.first;
}

// rules: STN-15
// expect: stone: assuming
unsigned array_field_braced() {
  const T1 t{};
  return t.a[0];
}

// rules: STN-15, STN-75
// expect: stone: assuming
unsigned array_of_string_struct_braced() {
  const std::array<T4, 1> a{};
  return a[0].n;
}

// rules: STN-15
// expect: stone
int div_t_braced() {
  const D x{};
  return x.d.quot;
}

// rules: STN-15, STN-75
// expect: stone: assuming
std::size_t array_of_strings() {
  const std::array<std::string, 2> a;
  return a[0].size();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"array_field", [] { return static_cast<int>(array_field() > 100u); }},
    {"array_field_in_template", [] { return static_cast<int>(array_field_in_template() > 100u); }},
    {"array_of_struct_with_array_field",
     [] { return static_cast<int>(array_of_struct_with_array_field() > 100u); }},
    {"array_of_struct_with_string", [] { return static_cast<int>(array_of_struct_with_string() > 100u); }},
    {"owns", [] { return static_cast<int>(owns() != 1u); }},
    {"array_field_braced", [] { return array_field_braced() == 0u ? 0 : 1; }},
    {"array_of_string_struct_braced", [] { return array_of_string_struct_braced() == 0u ? 0 : 1; }},
    {"div_t_braced", [] { return div_t_braced() == 0 ? 0 : 1; }},
    {"array_of_strings", [] { return array_of_strings() == 0u ? 0 : 1; }})
#endif
