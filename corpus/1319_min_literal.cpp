// std-trust: builtin
#include <algorithm>
#include <cstdio>
#include <iostream>

// rules: STN-170
// expect: stone: assuming output std::cout, strict weak order 'lambda at line 10', std::min
void least_initial() {
  std::cout << std::min({"peach", "fig", "plum"},
                        [](const char* a, const char* b) { return *a < *b; });
}

// rules: STN-170
// expect: stone: assuming output puts, strict weak order 'lambda at line 16', std::min
void single() {
  std::puts(std::min({""}, [](const char* a, const char* b) { return *a < *b; }));
}

// rules: STN-170
// expect: not-stone
void empty() {
  std::cout << std::min<const char*>({}, [](const char* a, const char* b) { return *a < *b; });
}

// rules: STN-170
// expect: not-stone
void unknown(const char* p) {
  std::cout << std::min({"ok", p}, [](const char* a, const char* b) { return *a < *b; });
}

// rules: STN-170
// expect: not-stone
void changed() {
  const char* p = "old";
  p = nullptr;
  std::cout << std::min({p, "new"}, [](const char* a, const char* b) { return *a < *b; });
}

// rules: STN-170
// expect: not-stone
void not_strict() {
  std::cout << std::min({"a", "b"}, [](const char* a, const char* b) { return *a <= *b; });
}

// rules: STN-170
// expect: not-stone
void writes(int& counter) {
  std::cout << std::min({"a", "b"}, [&](const char* a, const char* b) { ++counter; return *a < *b; });
}

// rules: STN-170
// expect: not-stone
void too_far() {
  std::cout << std::min({"a", ""}, [](const char* a, const char* b) { return a[2] < b[2]; });
}

namespace other {
const char* min(std::initializer_list<const char*>, bool (*)(const char*, const char*));
}

// rules: STN-170
// expect: not-stone
void foreign() {
  std::cout << other::min({"a", "b"}, [](const char* a, const char* b) { return *a < *b; });
}

// rules: STN-170
// expect: not-stone
const char* const& dangling() {
  return std::min({"a", "b"}, [](const char* a, const char* b) { return *a < *b; });
}

// rules: STN-170
// expect: not-stone
void overwritten() {
  const char* p = std::min({"row", "col"}, [](const char* a, const char* b) { return *a < *b; });
  p = nullptr;
  std::puts(p);
}

// rules: STN-170
// expect: not-stone
void addresses() {
  std::cout << std::min({"a", "b"}, [](const char* a, const char* b) { return a < b; });
}
