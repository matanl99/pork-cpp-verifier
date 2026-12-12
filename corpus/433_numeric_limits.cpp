// std::numeric_limits<T> for a built-in arithmetic T: constexpr members
// without arguments or side effects, trusted as std contracts (the built-in
// std trust has the lines; the corpus runs without it, so the trust file
// here has them). For another T the name keeps its argument: the primary
// template returns T(), which runs a constructor of the program's own.

#include <limits>

// rules: STN-4
// expect: stone: assuming std::numeric_limits
int imax() { return std::numeric_limits<int>::max(); }
// rules: STN-4
// expect: stone: assuming std::numeric_limits
double inf() { return std::numeric_limits<double>::infinity(); }
// rules: STN-4
// expect: stone: assuming std::numeric_limits
bool fits_add(int a, int b) { return b <= 0 || a <= std::numeric_limits<int>::max() - b; }
// rules: STN-4
// expect: stone: assuming std::numeric_limits
bool top(bool) { return std::numeric_limits<bool>::max(); }

int g_built = 0;
struct Counted {
  // rules: STN-4
  // expect: not-stone: uses variable 'g_built' with static storage
  Counted() { ++g_built; }
  int v = 0;
};

// The primary template for a class: Counted() writes a global.
// rules: STN-4
// expect: not-stone: calls 'std::numeric_limits<Counted>::max' with no definition in the analysed sources (trust it with 'std::numeric_limits<Counted>::max' in a trust file)
int counted_max() { return std::numeric_limits<Counted>::max().v; }

enum class Level { low, high };
// rules: STN-4
// expect: not-stone: calls 'std::numeric_limits<Level>::max' with no definition in the analysed sources (trust it with 'std::numeric_limits<Level>::max' in a trust file)
Level level_max() { return std::numeric_limits<Level>::max(); }

struct Custom {
  int v;
};
// A specialization of the program's own has a definition and is analysed.
template <>
struct std::numeric_limits<Custom> {
  // rules: STN-4
  // expect: not-stone: uses variable 'g_built' with static storage
  static Custom max() {
    ++g_built;
    return {1};
  }
};
// rules: STN-4
// expect: not-stone: calls non-stone 'std::numeric_limits<Custom>::max'
int custom_max() { return std::numeric_limits<Custom>::max().v; }
