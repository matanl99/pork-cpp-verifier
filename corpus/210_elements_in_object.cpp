// Element som ligger i objektet (STN-129). En std::array eller en inbyggd
// array T[N] äger ingen lagring utanför sig själv: elementen lever lika
// länge som arrayen. fill, =, swap tilldelar elementen, som a[0] = x gör,
// så ett lån av ett element lever vidare. Det ett element äger (en vector i
// arrayen) kan däremot omallokeras.
#include <array>
#include <memory>
#include <span>
#include <utility>
#include <vector>

using A = std::array<int, 2>;

// --- godtas -------------------------------------------------------------------

// rules: STN-129
// expect: stone: assuming
int ref_across_fill(A& v) {
  int& r = v[0];
  v.fill(5);
  return r;
}

// rules: STN-129
// expect: stone: assuming
int ref_across_assign(A& v) {
  const int& r = v.back();
  v = A{7, 8};
  return r;
}

// rules: STN-129
// expect: stone: assuming
int iterator_across_swap(A& v, A& w) {
  auto it = v.begin();
  std::swap(v, w);
  return *it;
}

// rules: STN-129
// expect: stone: assuming
int span_across_member_swap(A& v) {
  std::span<int> s = v;
  A w{3, 4};
  v.swap(w);
  return s[1];
}

// rules: STN-129
// expect: stone: assuming
int pointer_across_fill(A& v) {
  int& first = v.front();
  int* p = &first;
  v.fill(1);
  return *p;
}

// Nästlade arrayer: v[1] = ... skriver bara element.
// rules: STN-129
// expect: stone: assuming
int nested_across_assign(std::array<A, 2>& v) {
  int& r = v[0][0];
  v[1] = A{1, 2};
  const int b = v[1][1];
  v = std::array<A, 2>{};
  return r + b;
}

// En inbyggd array i en struct.
struct C {
  int a[2];
  int n;
};

// rules: STN-129
// expect: stone
int c_array_field_across_assign(C& s, const C& t) {
  int& r = s.a[0];
  s = t;
  return r;
}

struct SA {
  A a;
  int n;
};

// rules: STN-129
// expect: stone: assuming
int array_field_across_assign(SA& s, const SA& t) {
  int& r = s.a[1];
  s = t;
  return r;
}

// Lokal array: samma sak.
// rules: STN-129
// expect: stone: assuming
int local_array(const A& w) {
  A v{1, 2};
  int& r = v[1];
  const int a = v[0];
  v = w;
  return r + a;
}

// Den anropade skriver arrayen: hos anroparen är det en skrivning av elementen.
// rules: STN-129
// expect: stone: assuming
void refill(A& v) { v.fill(9); }

// rules: STN-129
// expect: stone: assuming
int ref_across_call(A& v) {
  int& r = v[0];
  refill(v);
  return r;
}

// --- avvisas ------------------------------------------------------------------

// Det ett element äger omallokeras.
// rules: STN-129
// expect: not-stone: loans: changes 'v[*]' while 'r' borrows 'v[*][*]'
int owned_by_element_across_assign(std::array<std::vector<int>, 2>& v) {
  int& r = v[0][0];
  v = std::array<std::vector<int>, 2>{std::vector<int>(100, 1), std::vector<int>(100, 2)};
  return r;
}

// rules: STN-129
// expect: not-stone: loans: changes 'v[*]' while 'r' borrows 'v[*][*]'
int owned_by_element_across_fill(std::array<std::vector<int>, 2>& v) {
  int& r = v[0][0];
  v.fill(std::vector<int>(100, 3));
  return r;
}

struct SV {
  A a;
  std::vector<int> items;
};

// rules: STN-129
// expect: not-stone: loans: changes 's.items' while 'r' borrows 's.items[*]'
int vector_field_across_assign(SV& s, const SV& t) {
  int& r = s.items[0];
  s = t;
  return r;
}

// Efter swap har elementen den andra operandens tomhet.
// rules: STN-129, STN-89
// expect: not-stone: loans: dereferences 'v[*]', which may be empty
int empty_after_swap(std::array<std::unique_ptr<int>, 1>& v) {
  if (!v[0]) return 0;
  std::array<std::unique_ptr<int>, 1> w;
  std::swap(v, w);
  return *v[0];
}

// Det unique_ptr-elementet äger förstörs vid tilldelningen.
// rules: STN-129
// expect: not-stone: loans: changes 'v[*]' while 'r' borrows 'v[*][*]'
int owned_by_unique_element_across_assign(std::array<std::unique_ptr<int>, 1>& v) {
  if (!v[0]) return 0;
  int& r = *v[0];
  v = std::array<std::unique_ptr<int>, 1>{std::make_unique<int>(2)};
  return r;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"ref_across_fill", [] { A v{1, 2}; return ref_across_fill(v) == 5 ? 0 : 1; }},
    {"ref_across_assign", [] { A v{1, 2}; return ref_across_assign(v) == 8 ? 0 : 1; }},
    {"iterator_across_swap", [] { A v{1, 2}; A w{3, 4}; return iterator_across_swap(v, w) == 3 ? 0 : 1; }},
    {"span_across_member_swap", [] { A v{1, 2}; return span_across_member_swap(v) == 4 ? 0 : 1; }},
    {"pointer_across_fill", [] { A v{1, 2}; return pointer_across_fill(v) == 1 ? 0 : 1; }},
    {"nested_across_assign", [] { std::array<A, 2> v{A{5, 6}, A{7, 8}}; return nested_across_assign(v) == 2 ? 0 : 1; }},
    {"c_array_field_across_assign", [] {
       C s{{1, 2}, 0};
       const C t{{3, 4}, 0};
       return c_array_field_across_assign(s, t) == 3 ? 0 : 1;
     }},
    {"array_field_across_assign", [] {
       SA s{{1, 2}, 0};
       const SA t{{3, 4}, 0};
       return array_field_across_assign(s, t) == 4 ? 0 : 1;
     }},
    {"local_array", [] { return local_array(A{3, 4}) == 5 ? 0 : 1; }},
    {"ref_across_call", [] { A v{1, 2}; return ref_across_call(v) == 9 ? 0 : 1; }},
    {"owned_by_element_across_assign", [] {
       std::array<std::vector<int>, 2> v{std::vector<int>{1}, std::vector<int>{2}};
       return owned_by_element_across_assign(v) == 1 ? 0 : 1;
     }},
    {"owned_by_element_across_fill", [] {
       std::array<std::vector<int>, 2> v{std::vector<int>{1}, std::vector<int>{2}};
       return owned_by_element_across_fill(v) == 1 ? 0 : 1;
     }},
    {"vector_field_across_assign", [] {
       SV s{{1, 2}, {1}};
       const SV t{{3, 4}, std::vector<int>(100, 5)};
       return vector_field_across_assign(s, t) == 1 ? 0 : 1;
     }},
    {"empty_after_swap", [] {
       std::array<std::unique_ptr<int>, 1> v{std::make_unique<int>(1)};
       return empty_after_swap(v) == 1 ? 0 : 1;
     }},
    {"owned_by_unique_element_across_assign", [] {
       std::array<std::unique_ptr<int>, 1> v{std::make_unique<int>(1)};
       return owned_by_unique_element_across_assign(v) == 1 ? 0 : 1;
     }})
#endif
