#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

struct Pair {
  int a;
  int b;
};
const Pair& pick(const Pair& p) { return p; }
// A temporary that lives to the end of the full expression.
int temporary(int x) { return 10 / (pick(Pair{x, 2}).a - 7); }

std::size_t length(const char* p) {
  if (p == nullptr) return 0;
  const std::string_view s{p};
  return s.size();
}
// A string literal as a value: its bytes and the zero after them.
int literal(int x) { return 10 / (static_cast<int>(length("abc")) - x); }

// A pointer parameter may be null: the harness makes that choice.
int through_pointer(const int* p, int x) {
  if (p == nullptr) return 0;
  return 10 / (x - 5);
}

// SLV-2: Silver must decline an x87 long double input before the search.
int wide(long double d, int x) { return d < 1 ? 10 / (x - 9) : 0; }

// The way into a handler is a jump forward.
int caught(const std::vector<int>& v, std::size_t i, int x) {
  try {
    return v.at(i);
  } catch (const std::out_of_range&) {
    return 10 / (x - 4);
  }
}

// The stream is a variable with static storage that the program writes.
int printed(int x) {
  std::cout << x << '\n';
  return 10 / (x - 6);
}

// The loop is proved for every size, so the vector's storage has the size
// that the input says.
int tired(std::vector<int>& v, int x) {
  for (int& s : v) s = s > 0 ? s - 1 : 0;
  return 10 / (x - 8);
}

// What a loop over a span may have written is free afterwards.
int cleared(std::span<unsigned char> out, int x) {
  for (unsigned char& c : out) c = 0;
  return 10 / (x - 12);
}

struct Header {
  std::uint16_t kind;
  std::uint16_t length;
};
// The bytes of an array read as the numbers of a struct.
int framed(const std::uint8_t (&raw)[4]) {
  Header h;
  std::memcpy(&h, raw, sizeof h);
  return 1000 / (h.length - 0x3030);
}

// An array of more elements than the search gives cells runs with its
// first ones.
int big(const std::array<int, 1000>& a, int x) { return a[0] / (x - 13); }

int safe_forms(int x) { return static_cast<int>(length("abc")) + pick(Pair{x, 2}).b; }
