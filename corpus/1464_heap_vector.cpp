// SLV-259, SLV-260: the ghost capacity of a std::vector of scalars.
// push_back and emplace_back grow it by libstdc++'s rule (s + max(s, 1)
// elements, then the old buffer is released), and reserve(n) requests
// exactly n when n is more than the capacity. With CBMC each case gets
// its least bound. ESBMC's trace gives no peak, so its search doubles b
// (expect-heap[esbmc]). The destruction of a vector releases nothing yet,
// so a bound can only be larger.
// pork-args: --silver --heap
// std-trust: builtin
#include <pork/annotations.hpp>
#include <cstddef>
#include <string>
#include <vector>

// 4, then 8 while the 4 are still held, then 16 while the 8 are: 24.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 24 bytes (requested, up to 16 elements)
// expect-heap[esbmc]: heap <= 32 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int three_pushes() {
  std::vector<int> v;
  v.push_back(1); v.push_back(2); v.push_back(3);
  return v[2];
}

// reserve(2) requests 8; the third element grows it to 4 (16 more).
// rules: SLV-259, SLV-260
// expect-heap: heap <= 24 bytes (requested, up to 16 elements)
// expect-heap[esbmc]: heap <= 32 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int reserved_then_filled(int n) {
  PORK_PRE(n >= 0 && n <= 3);
  std::vector<int> v;
  v.reserve(2);
  for (int i = 0; i < n; ++i) v.push_back(i);
  return static_cast<int>(v.size());
}

// Enough reserved: only the reserve requests.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 16 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int reserved_enough() {
  std::vector<int> v;
  v.reserve(4);
  v.push_back(1); v.push_back(2); v.push_back(3);
  return v[0];
}

// pop_back keeps the capacity, so the second push requests nothing.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 4 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int popped() {
  std::vector<int> v;
  v.push_back(1); v.pop_back(); v.push_back(2);
  return v[0];
}

// emplace_back of 8-byte elements: 8, then 16 while the 8 are held.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 24 bytes (requested, up to 16 elements)
// expect-heap[esbmc]: heap <= 32 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int emplaced(int n) {
  PORK_PRE(n >= 1 && n <= 2);
  std::vector<long> v;
  for (int i = 0; i < n; ++i) v.emplace_back(i);
  return static_cast<int>(v.size());
}

// An input's capacity is any value from its size up: with three
// elements and no room, one push requests 6 elements.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 24 bytes (requested, up to 16 elements)
// expect-heap[esbmc]: heap <= 32 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int grow_input(std::vector<int>& v) {
  PORK_PRE(v.size() < 4);
  v.push_back(1);
  return 0;
}

// The capacity goes with the vector into a callee. Alone, with at most
// one element and no room, add requests 2 elements.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 8 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
void add(std::vector<int>& v, int x) {
  PORK_PRE(v.size() < 2);
  v.push_back(x);
}

// rules: SLV-259, SLV-260
// expect-heap: heap <= 12 bytes (requested, up to 16 elements)
// expect-heap[esbmc]: heap <= 16 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int via_callee() {
  std::vector<int> v;
  add(v, 1);
  add(v, 2);
  return static_cast<int>(v.size());
}

// std::vector<bool> keeps words of bits.
// rules: SLV-259
// expect-heap: heap unknown (std::vector<bool> is not counted yet)
// expect: silver: assuming
int bits() {
  std::vector<bool> v;
  v.push_back(true);
  return v.size() == 1 ? 1 : 0;
}

// Elements that allocate themselves.
// rules: SLV-259
// expect-heap: heap unknown (the elements of std::vector<std::string> are not counted yet)
// expect: silver: assuming
int strings() {
  std::vector<std::string> v;
  v.reserve(1);
  return static_cast<int>(v.size());
}

// An operation without a line in summaries/heap.txt.
// rules: SLV-259
// expect-heap: heap unknown (std::vector::resize at
// expect: silver: assuming
int resized(int n) {
  PORK_PRE(n >= 0 && n <= 3);
  std::vector<int> v;
  v.resize(static_cast<std::size_t>(n));
  return 0;
}
