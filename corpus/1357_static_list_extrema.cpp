// pork-args: --silver --no-warnings
// std-trust: builtin
#include <algorithm>
#include <cassert>
#include <initializer_list>
#include <pork/annotations.hpp>

// rules: STN-71, STN-64, SLV-187
// expect: silver
int bounds(int x) {
  PORK_DEPENDS_RESULT(x);
  static constexpr auto data = {7, -4, 12, 12};
  constexpr auto pair = std::ranges::minmax(data);
  static_assert(pair.max == 12 && pair.min == -4);
  return x;
}

// rules: STN-71, STN-64, SLV-187
// expect: silver
int positions() {
  static constexpr std::initializer_list<unsigned> items{10, 4, 6};
  constexpr auto ends = std::ranges::minmax_element(items);
  static_assert(*ends.min == 4u);
  static_assert(*ends.max == 10u);
  return 3;
}

// rules: STN-71
// expect: not-stone
int runtime() {
  static constexpr auto data = {6, 8};
  constexpr auto pair = std::ranges::minmax(data);
  return pair.max;
}

// rules: STN-71
// expect: not-stone
int escapes() {
  static constexpr auto data = {6, 8};
  constexpr auto pair = std::ranges::minmax_element(data);
  const int* p = pair.max;
  return *p;
}

// rules: STN-71
// expect: not-stone
int identity() {
  static constexpr auto data = {6, 8};
  constexpr auto pair = std::ranges::minmax_element(data);
  static_assert(pair.min != pair.max);
  return 1;
}

// rules: STN-71
// expect: not-stone
int computed() {
  static constexpr auto data = {6, 8};
  auto pair = std::ranges::minmax(data);
  return pair.min;
}

// rules: STN-71
// expect: not-stone
int projected() {
  static constexpr auto data = {6, 8};
  constexpr auto pair = std::ranges::minmax(data, {}, [](int x) { return -x; });
  static_assert(pair.min == 8);
  return 0;
}

// rules: STN-71
// expect: not-stone
int custom_order() {
  static constexpr auto data = {6, 8};
  constexpr auto pair = std::ranges::minmax_element(data, [](int a, int b) { return a > b; });
  static_assert(*pair.min == 8);
  return 0;
}

// rules: STN-71
// expect: not-stone
int empty() {
  static constexpr std::initializer_list<int> data{};
  constexpr auto pair = std::ranges::minmax_element(data);
  static_assert(pair.min == pair.max);
  return 0;
}

// rules: STN-71
// expect: not-stone
int pointer_math() {
  static constexpr auto data = {7, 5};
  constexpr auto pair = std::ranges::minmax_element(data);
  static_assert(*(pair.max + 1) == 5);
  return 0;
}

// rules: STN-71
// expect: not-stone
int repeated_use() {
  static constexpr auto data = {7, 5};
  constexpr auto pair = std::ranges::minmax_element(data);
  static_assert(*pair.min == 5);
  return *pair.max;
}

// rules: STN-71
// expect: not-stone
int hidden_copy() {
  static constexpr auto data = {7, 5};
  constexpr auto pair = std::ranges::minmax_element(data);
  constexpr auto copy = pair.min;
  static_assert(*pair.max == 7);
  return *copy;
}

// rules: STN-71
// expect: not-stone
int order_effect() {
  static constexpr auto data = {8, 2};
  int calls = 0;
  auto pair = std::ranges::minmax(data, [&calls](int a, int b) {
    ++calls;
    return a < b;
  });
  return calls + pair.min;
}

// rules: STN-71, BRZ-2
// expect: stone: not bronze: the result depends on n
// expect-violation
int bad_flow(int n) {
  PORK_DEPENDS_RESULT();
  static constexpr auto data = {8, 3};
  constexpr auto pair = std::ranges::minmax(data);
  static_assert(pair.min == 3);
  return n;
}

// rules: STN-71, STN-64, SLV-187
// expect: silver
int extremes(int x) {
  static constexpr auto values = {0.5, 0.125, 0.5};
  constexpr auto vals = std::ranges::minmax(values);
  constexpr auto where = std::ranges::minmax_element(values);
  static_assert(vals.min == *where.min && *where.max == 0.5);
  return x;
}

// rules: STN-71
// expect: not-stone
int captured() {
  static constexpr auto data = {7, 5};
  constexpr auto pair = std::ranges::minmax(data);
  static_assert(pair.max == 7);
  return [pair] { return pair.min; }();
}

int opaque(const int*);

// rules: STN-71
// expect: not-stone
int passed_on() {
  static constexpr auto data = {7, 5};
  constexpr auto pair = std::ranges::minmax_element(data);
  static_assert(*pair.min == 5);
  return opaque(pair.max);
}

// rules: STN-71, SLV-187
// expect: stone: not silver (error): assertion
int bad_run(int x) {
  static constexpr auto data = {7, 5};
  constexpr auto pair = std::ranges::minmax(data);
  static_assert(pair.max == 7);
  assert(x != 4);
  return x;
}
