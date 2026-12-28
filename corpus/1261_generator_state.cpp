// std-trust: builtin
#include <algorithm>
#include <array>
#include <execution>
#include <span>
#include <vector>

// rules: STN-40, STN-20, STN-219
// expect: stone: assuming
void number(std::vector<unsigned>& slots) {
  std::generate(slots.begin(), slots.end(), [next = 7u]() mutable { return next++; });
}

// rules: STN-40, STN-20, STN-191
// expect: stone: assuming
void advance(unsigned seed) {
  std::array<unsigned, 4> slots{};
  std::generate_n(slots.begin(), 4, [seed]() mutable { return ++seed; });
}

// rules: STN-40
// expect: stone: assuming
void stride(std::vector<unsigned>& out, unsigned step) {
  std::generate_n(out.begin(), out.size(), [step, x = 1u]() mutable {
    x += step;
    return x;
  });
}

// rules: STN-191
// expect: not-stone: may reach 3 positions
void too_far() {
  std::array<unsigned, 2> slots{};
  std::generate_n(slots.begin(), 3, [k = 1u]() mutable { return k++; });
}

// rules: STN-40
// expect: not-stone: mutable lambda
void mixed(std::vector<unsigned>& out, unsigned& calls) {
  std::generate(out.begin(), out.end(), [k = 0u, &calls]() mutable {
    ++calls;
    return k++;
  });
}

// rules: STN-40
// expect: not-stone: mutable lambda
void view(std::vector<unsigned>& out, std::span<unsigned> state) {
  std::generate_n(out.begin(), out.size(), [state]() mutable { return ++state[0]; });
}

// rules: STN-40
// expect: not-stone: mutable lambda
void stored(std::vector<unsigned>& out) {
  auto f = [k = 0u]() mutable { return k++; };
  std::generate(out.begin(), out.end(), f);
}

// rules: STN-40
// expect: not-stone: mutable lambda
void other(std::vector<unsigned>& out) {
  std::for_each(out.begin(), out.end(), [k = 0u](unsigned& x) mutable { x = k++; });
}

// rules: STN-40
// expect: not-stone: mutable lambda
void ranges_call(std::vector<unsigned>& out) {
  std::ranges::generate(out, [k = 0u]() mutable { return k++; });
}

// rules: STN-79
// expect: not-stone: STN-79
void parallel(std::vector<unsigned>& out) {
  std::generate(std::execution::par, out.begin(), out.end(), [k = 0u]() mutable { return k++; });
}

unsigned external_state;

// rules: STN-40
// expect: not-stone: static storage
void outside(std::vector<unsigned>& out) {
  std::generate(out.begin(), out.end(), [k = 0u]() mutable { return external_state + k++; });
}

// rules: STN-20
// expect: not-stone: borrowed
void borrowed(std::vector<unsigned>& out) {
  std::generate(out.begin(), out.end(), [k = 0u]() mutable {
    const auto& alias = k;
    if (alias > 9u) return 0u;
    return k++;
  });
}
