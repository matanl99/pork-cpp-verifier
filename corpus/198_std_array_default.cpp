// Standardinitierat std::array (STN-121): std::array<T, N> har alltid N
// element, och `std::array<P, 2> a;` standardinitierar dem. En unique_ptr blir
// tom, en egen RAII-ägare får sin standardkonstruktors tillstånd. Undantaget
// "en standardkonstruerad behållare har inga element" gäller bara behållare
// vars storlek inte är fast i typen.
// Hittat i en granskning (testsamlingen, false_stone_std_array_default).
#include <array>
#include <memory>
#include <utility>
#include <vector>

struct Item {
  unsigned n;
};
using P = std::unique_ptr<Item>;

struct HasP {
  P p;
  unsigned k = 0;
};

class Box {
 public:
  // rules: STN-106
  // expect: stone
  Box() : r_(nullptr) {}
  // rules: STN-106
  // expect: stone: assuming operator delete, operator new
  explicit Box(int v) : r_(new Item{static_cast<unsigned>(v)}) {}
  // rules: STN-106
  // expect: stone: assuming operator delete
  ~Box() { delete r_; }
  Box(const Box&) = delete;
  Box& operator=(const Box&) = delete;
  // rules: STN-106
  // expect: stone: assuming std::exchange; requires non-empty 'o.r_'
  Box(Box&& o) noexcept : r_(std::exchange(o.r_, nullptr)) {}
  // rules: STN-106
  // expect: stone: requires non-empty 'this->r_'
  unsigned get() const { return r_->n; }

 private:
  Item* r_;
};

// rules: STN-121, STN-89
// expect: not-stone: loans: dereferences 'a[*]', which may be empty
unsigned default_array() {
  std::array<P, 2> a;
  return a[0]->n;
}

// rules: STN-121, STN-89
// expect: not-stone: loans: dereferences 'a[*]', which may be empty
unsigned default_array_const() {
  const std::array<P, 2> a;
  return a[1]->n;
}

// rules: STN-121, STN-89
// expect: not-stone: loans: dereferences
unsigned range_for() {
  const std::array<P, 2> a;
  unsigned s = 0;
  for (const P& p : a) s = s + p->n;
  return s;
}

// rules: STN-121, STN-89
// expect: not-stone: loans: dereferences
unsigned nested() {
  const std::array<std::array<P, 1>, 1> a;
  return a[0][0]->n;
}

// rules: STN-121, STN-89
// expect: not-stone: loans: dereferences
unsigned of_struct() {
  const std::array<HasP, 1> a;
  return a[0].p->n;
}

// rules: STN-121, STN-89
// expect: not-stone: loans: dereferences
unsigned of_pair() {
  const std::array<std::pair<P, unsigned>, 1> a;
  return a[0].first->n;
}

// rules: STN-89
// expect: stone: assuming
unsigned deref_first(const std::array<P, 1>& a) {
  return a[0]->n;
}

// rules: STN-121, STN-89
// expect: not-stone: loans: passes 'e[*]', which may be empty, to 'deref_first'
unsigned passed_to_requirement() {
  const std::array<P, 1> e;
  return deref_first(e);
}

// rules: STN-121, STN-106
// expect: not-stone: loans:
unsigned of_box() {
  const std::array<Box, 2> a;
  return a[0].get();
}

// En behållare vars storlek inte är fast har inga element efter
// standardkonstruktion.
// rules: STN-121
// expect: stone: assuming
unsigned empty_vector() {
  const std::vector<P> v;
  return static_cast<unsigned>(v.size());
}

// rules: STN-121
// expect: stone: assuming
unsigned zero_array() {
  const std::array<P, 0> a{};
  return static_cast<unsigned>(a.size());
}

// Alla element är samma plats a[*] (STN-89): förlorad precision, sund dom
// (notes S7).
// rules: STN-121, STN-89
// expect: not-stone: loans: dereferences 'a[*]', which may be empty
unsigned filled() {
  const std::array<P, 1> a{std::make_unique<Item>(Item{3})};
  return a[0]->n;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"default_array", [] { return static_cast<int>(default_array()); }},
    {"default_array_const", [] { return static_cast<int>(default_array_const()); }},
    {"range_for", [] { return static_cast<int>(range_for()); }},
    {"nested", [] { return static_cast<int>(nested()); }},
    {"of_struct", [] { return static_cast<int>(of_struct()); }},
    {"of_pair", [] { return static_cast<int>(of_pair()); }},
    {"passed_to_requirement", [] { return static_cast<int>(passed_to_requirement()); }},
    {"of_box", [] { return static_cast<int>(of_box()); }},
    {"empty_vector", [] { return static_cast<int>(empty_vector()); }},
    {"zero_array", [] { return static_cast<int>(zero_array()); }},
    {"filled", [] { return static_cast<int>(filled() != 3u); }})
#endif
