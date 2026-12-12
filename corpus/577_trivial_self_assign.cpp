// STN-86: the object and the argument of a trivial copy or move
// assignment may be the same object. It copies the object representation,
// so `a = a` leaves a struct unchanged, as `x = x` does for an int. A
// user-provided or non-trivial operator= is still checked.
// std-trust: builtin
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

struct Root {
  std::uint64_t freq;
  std::uint16_t tie;
  std::int16_t node;
};

struct Roots {
  Root roots[8];
  int ints[8];
};

struct Defaulted {
  int a;
  int b;
  // rules: STN-72
  // expect: stone
  Defaulted& operator=(const Defaulted&) = default;
};

struct Own {
  int a;
  // rules: STN-72
  // expect: stone
  Own& operator=(const Own& o) {
    a = o.a;
    return *this;
  }
};

struct Named {
  std::string name;
  int n;
};

struct HoldsOwn {
  Own inner;
};

struct Window {
  std::span<const int> items;
  std::size_t at;
};

// rules: STN-86
// expect: stone
void move_int(Roots& s, int i, int j) { s.ints[i & 7] = s.ints[j & 7]; }

// rules: STN-86
// expect: stone
void move_root(Roots& s, int i, int j) { s.roots[i & 7] = s.roots[j & 7]; }

// rules: STN-86
// expect: stone: assuming
void move_root_vector(std::vector<Root>& v, std::size_t i, std::size_t j) {
  if (i < v.size() && j < v.size()) v[i] = v[j];
}

// rules: STN-86
// expect: stone: assuming
void move_rows(std::vector<std::array<int, 4>>& v, std::size_t i, std::size_t j) {
  if (i < v.size() && j < v.size()) v[i] = v[j];
}

// rules: STN-86
// expect: stone
void same_root(Root& a) { a = a; }

// Window::operator= is trivial (see corpus 115), and the span of int cannot
// point into a Window, which holds no int: storing it in an object that may
// be the source is no self-reference (STN-92).
// rules: STN-62, STN-92
// expect: stone: assuming
void same_window(Window& w) { w = w; }

// rules: STN-62, STN-92
// expect: stone: assuming
void move_window(std::vector<Window>& v, std::size_t i, std::size_t j) {
  if (i < v.size() && j < v.size()) v[i] = v[j];
}

// A Tally holds an int, so its span may point into a Tally (itself).
struct Tally {
  std::span<const int> seen;
  int total;
};

// rules: STN-92
// expect: not-stone: which may be the same object (a copy would borrow the original)
void same_tally(Tally& t) { t = t; }

// rules: STN-92
// expect: not-stone: which may be the same object (a copy would borrow the original)
void move_tally(std::vector<Tally>& v, std::size_t i, std::size_t j) {
  if (i < v.size() && j < v.size()) v[i] = v[j];
}

// rules: STN-86
// expect: stone: assuming
void move_defaulted(std::vector<Defaulted>& v, std::size_t i, std::size_t j) {
  if (i < v.size() && j < v.size()) v[i] = v[j];
}

// rules: STN-86
// expect: not-stone: may be the same object and one is changed
void move_own(std::vector<Own>& v, std::size_t i, std::size_t j) {
  if (i < v.size() && j < v.size()) v[i] = v[j];
}

// rules: STN-86
// expect: not-stone: may be the same object and one is changed
void move_holds_own(std::vector<HoldsOwn>& v, std::size_t i, std::size_t j) {
  if (i < v.size() && j < v.size()) v[i] = v[j];
}

// rules: STN-86
// expect: not-stone: may be the same object and one is changed
void move_named(std::vector<Named>& v, std::size_t i, std::size_t j) {
  if (i < v.size() && j < v.size()) v[i] = v[j];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"move_root", [] {
                  Roots s{};
                  s.roots[1].freq = 7;
                  move_root(s, 0, 1);
                  move_root(s, 2, 2);
                  return s.roots[0].freq == 7 ? 0 : 1;
                }},
               {"move_root_vector", [] {
                  std::vector<Root> v{{1, 2, 3}, {4, 5, 6}};
                  move_root_vector(v, 0, 0);
                  move_root_vector(v, 0, 1);
                  return v[0].freq == 4 && v[1].node == 6 ? 0 : 1;
                }},
               {"same_root", [] {
                  Root r{9, 8, 7};
                  same_root(r);
                  return r.freq == 9 && r.tie == 8 && r.node == 7 ? 0 : 1;
                }},
               {"move_window", [] {
                  const int xs[3] = {1, 2, 3};
                  std::vector<Window> v{{std::span<const int>(xs), 0}, {std::span<const int>(xs).subspan(1), 1}};
                  move_window(v, 0, 1);
                  same_window(v[1]);
                  return v[0].items.size() == 2 && v[0].at == 1 ? 0 : 1;
                }})
#endif
