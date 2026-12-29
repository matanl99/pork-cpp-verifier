// std-trust: builtin
#include <initializer_list>
using Items = std::initializer_list<int>;

// rules: STN-71
// expect: stone: assuming
int read(Items xs) { return static_cast<int>(xs.size()); }

// rules: STN-71
// expect: stone: assuming
int explicit_list(int x) {
  Items xs{x, 7};
  auto it = xs.begin();
  return *it;
}

// rules: STN-71
// expect: stone: assuming
int loop() {
  auto xs = {1, 2, 3};
  int sum = 0;
  for (int v : xs) sum += v;
  return sum;
}

// rules: STN-71
// expect: stone: assuming
int copy_list() {
  auto xs = {1, 2};
  auto copy = xs;
  return read(copy);
}

// rules: STN-71
// expect: stone: assuming
bool empty_list() {
  Items xs{};
  return xs.size() == 0;
}

// rules: STN-71
// expect: not-stone: may be null
int empty_read() {
  Items xs{};
  return *xs.begin();
}

// rules: STN-71
// expect: not-stone: read-only local
int replace() {
  auto xs = {8};
  xs = {4};
  return *xs.begin();
}

// rules: STN-71
// expect: not-stone: read-only local
int alias() {
  auto xs = {8};
  auto& alias = xs;
  alias = {4};
  return *xs.begin();
}

// rules: STN-71
// expect: not-stone: read-only local
int capture() {
  auto xs = {8};
  auto get = [&xs] { return xs.size(); };
  return static_cast<int>(get());
}

// rules: STN-71
// expect: not-stone: return type
Items escape_list() {
  auto xs = {5};
  return xs;
}

// rules: STN-71
// expect: not-stone: keeps alive only until
int stale_copy() {
  const int* p = nullptr;
  {
    auto xs = {5, 6};
    auto copy = xs;
    p = copy.begin();
  }
  return p ? *p : 0;
}
