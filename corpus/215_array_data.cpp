// data() på en std::array<T, N> med N > 0 är aldrig null (STN-112,
// [array.overview]): elementen ligger i objektet. Det säger inget om
// elementen är initierade; en array utan initierare underkänns för sig.
#include <array>
#include <vector>

using A = std::array<int, 2>;

// --- godtas -------------------------------------------------------------------

// rules: STN-112
// expect: stone: assuming
int read_data(A& v) {
  int* p = v.data();
  return *p;
}

// rules: STN-112
// expect: stone: assuming
int write_data(A& v) {
  int* p = v.data();
  *p = 4;
  return v[0];
}

// rules: STN-112
// expect: stone: assuming
int const_data(const A& v) {
  const int* p = v.data();
  return *p;
}

// --- avvisas ------------------------------------------------------------------

// N = 0: inga element.
// rules: STN-112
// expect: not-stone: loans: dereferences 'p', which may be null
int empty_array(std::array<int, 0>& v) {
  int* p = v.data();
  return *p;
}

// rules: STN-112
// expect: not-stone: loans: dereferences 'p', which may be null
int vector_data(std::vector<int>& v) {
  int* p = v.data();
  return *p;
}

// Inte null, men oinitierad: underkänns ändå.
// rules: STN-15
// expect: not-stone: local variable 'a' is not initialized
int uninitialized() {
  std::array<int, 2> a;
  const int* p = a.data();
  return *p;
}

struct Holder {
  A a;
};

// rules: STN-15
// expect: not-stone: local variable 'h' is not initialized
int uninitialized_field() {
  Holder h;
  const int* p = h.a.data();
  return *p;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"read_data", [] { A v{1, 2}; return read_data(v) == 1 ? 0 : 1; }},
    {"write_data", [] { A v{1, 2}; return write_data(v) == 4 ? 0 : 1; }},
    {"const_data", [] { const A v{3, 2}; return const_data(v) == 3 ? 0 : 1; }},
    {"vector_data", [] { std::vector<int> v; return vector_data(v) == 0 ? 0 : 1; }},
    {"uninitialized", [] { return uninitialized() == 12345 ? 1 : 0; }},
    {"uninitialized_field", [] { return uninitialized_field() == 12345 ? 1 : 0; }})
#endif
