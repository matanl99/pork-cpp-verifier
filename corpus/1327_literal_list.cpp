// pork-args: --silver --silver-eva=false --silver-hunt=0 --silver-fuzz-reach=false
// std-trust: builtin
#include <cassert>
#include <initializer_list>
#include <iostream>
#include <string>
#include <pork/annotations.hpp>

using Names = std::initializer_list<const char*>;

// rules: STN-35, STN-71, STN-170, SLV-187
// expect: silver: assuming output std::cout
int labels() {
  int count = 0;
  for (const char* word : {"low", "", "high"}) {
    std::cout << word;
    ++count;
  }
  assert(count == 3);
  return count;
}

// rules: STN-35, STN-71, STN-170, SLV-187
// expect: silver: assuming output std::cerr
int by_ref() {
  int n = 0;
  for (const auto& text : {"red", "grey"}) {
    std::cerr << text;
    ++n;
  }
  assert(n == 2);
  return n;
}

// rules: STN-35, STN-71, SLV-52, SLV-187
// expect: stone: not silver: line 39 is never reached in the proof
int none() {
  int total = 0;
  for ([[maybe_unused]] auto p : Names{}) ++total;
  assert(total == 0);
  return total;
}

// rules: STN-35, STN-71, STN-170, BRZ-2, SLV-187
// expect: silver: assuming
int copied() {
  PORK_DEPENDS_RESULT();
  int n = 0;
  for (std::string value : Names{"a\0ignored", "bbb"}) n += static_cast<int>(value.size());
  assert(n == 4);
  return n;
}

// rules: STN-35, STN-71, STN-170, BRZ-2, SLV-187
// expect: silver: assuming
int direct_copy(int base) {
  PORK_DEPENDS_RESULT(base);
  int n = 0;
  for (const auto& text : {"xy", "z"}) {
    std::string s(text);
    n += static_cast<int>(s.size());
  }
  assert(n == 3);
  return n ^ base;
}

// rules: STN-35, STN-71, SLV-187
// expect: silver: assuming
int first_only() {
  int n = 0;
  for (std::string value : {"x", "a long string that would exceed the default capacity of the model"}) {
    n = static_cast<int>(value.size());
    break;
  }
  assert(n == 1);
  return n;
}

// rules: STN-35, STN-71, STN-170
// expect: not-stone
void nullable() {
  for (auto s : Names{"a", nullptr}) std::cout << s;
}

// rules: STN-35, STN-71, STN-170
// expect: not-stone
void changed() {
  for (auto s : {"a", "b"}) {
    s = nullptr;
    std::cout << s;
  }
}

// rules: STN-35, STN-71, STN-170
// expect: not-stone
void expired(std::string& value) {
  for (auto p : Names{value.c_str()}) {
    value.clear();
    std::cout << p;
  }
}

// rules: STN-35, STN-71
// expect: not-stone
const char* const* escaped() {
  const char* const* it = nullptr;
  for (const auto& p : {"a", "b"}) it = &p;
  return it;
}

// rules: STN-35, STN-71
// expect: not-stone: a pointer from a list of literals
void slot() {
  for (const auto& p : {"a", "b"}) {
    const auto* it = &p;
    std::cout << *it;
  }
}

struct Label {
  Label(const char*);
};

// rules: STN-35, STN-71
// expect: not-stone
void conversion() {
  for ([[maybe_unused]] Label value : {"a", "b"}) {}
}

// rules: STN-35, STN-71
// expect: not-stone
bool same_pointer(const char* other) {
  for (auto p : {"a", "a"})
    if (p == other) return true;
  return false;
}

// rules: STN-35, STN-71, STN-170
// expect: not-stone
void writable_source() {
  char name[] = "on";
  for (const char* p : Names{name}) {
    name[2] = 'x';
    std::cout << p;
  }
}

// rules: STN-35, STN-71, STN-170, SLV-187
// expect: stone: not silver: assertion
void wrong_length() {
  int total = 0;
  for (std::string value : {"two", "four"})
    total += static_cast<int>(value.size());
  assert(total == 6);
}
