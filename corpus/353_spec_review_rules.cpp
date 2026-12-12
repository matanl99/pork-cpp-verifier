// Beteenden som en granskning (2026-12-05) fann utan regeltext, nu
// beskrivna i specen: lambdor som returnerar en pekare eller referens
// (STN-40), std-medlemmar utan rad i summaries/std.txt (STN-74, splice),
// std::array-iteratorer som pekare (STN-39, STN-62), andra spanparametrar
// (STN-41), och Bronze: läsning genom en pekare i en behållare (BRZ-3) och
// en anropare till en funktion som inte är Bronze (BRZ-4).

#include <pork/annotations.hpp>

#include <array>
#include <list>
#include <span>
#include <vector>

struct Item {
  int n;
};

// rules: STN-40
// expect: not-stone: in lambda 'f': lambda returns const Item *
int lambda_pointer(const Item& it) {
  const auto f = [&it] { return &it; };
  return f()->n;
}

// rules: STN-40
// expect: not-stone: in lambda 'f': returns a reference to 'i'
int lambda_reference() {
  const Item i{1};
  const auto f = [&i]() -> const Item& { return i; };
  return f().n;
}

// rules: STN-40
// expect: stone
int lambda_reference_parameter(int& a) {
  int t = 1;
  const auto f = [&a, &t] { return a + t; };
  return f();
}

// The position points into a (std.txt describes splice); a and b
// may not be the same list, which the caller is held to.
// rules: STN-74
// expect: stone: assuming
void splice_all(std::list<int>& a, std::list<int>& b) {
  a.splice(a.begin(), b);
}

// rules: STN-74
// expect: not-stone: loans: operands 'a' and 'a' of the call to 'splice_all' may be the same object and one is changed (line 53)
void splice_into_itself(std::list<int>& a) {
  splice_all(a, a);
}

// rules: STN-62
// expect: stone: assuming
bool array_iterators_of_two(const std::array<int, 3>& a, const std::array<int, 3>& b) {
  return a.begin() == b.begin();
}

// rules: STN-39, STN-112
// expect: stone: requires non-null 'it'
int array_iterator_parameter(std::array<int, 4>::const_iterator it) {
  return *(it + 1);
}

// rules: STN-41
// expect: stone: assuming
int fixed_span(std::span<const int, 4> s) {
  return s[0];
}

// rules: STN-41
// expect: stone: assuming
void writable_span(std::span<int> s, int x) {
  if (!s.empty()) s[0] = x;
}

// rules: BRZ-3
// expect: stone: not bronze: flow not computed: read through a pointer
// expect-violation
int pointers_in_vector(const std::vector<const int*>& v) {
  PORK_DEPENDS_RESULT(v);
  int s = 0;
  for (const int* p : v)
    if (p != nullptr) s += *p;
  return s;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
// expect-violation
int wrong_requirement(int a, int b) {
  PORK_DEPENDS_RESULT(a);
  static_cast<void>(a);
  return b;
}

// rules: BRZ-4
// expect: bronze
int caller_of_wrong(int a, int b) {
  PORK_DEPENDS_RESULT(b);
  return wrong_requirement(a, b);
}
