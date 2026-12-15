// [unique.ptr.runtime]: std::unique_ptr<T[]> owns an array of T on the heap,
// as std::unique_ptr<T> owns one T. operator[] needs a non-empty pointer,
// like operator* (STN-89); the index is Silver's. The rules of
// std::unique_ptr<T> hold: const is shallow, so a const owner is only read,
// and ownership of a raw pointer is not taken (make_unique<T[]>(n) builds and
// value-initialises the elements).
// std-trust: builtin
#include <cstddef>
#include <memory>
#include <utility>

// rules: STN-4, STN-89
// expect: stone: assuming
int squares(std::size_t count) {
  if (count == 0) return 0;
  auto table = std::make_unique<long[]>(count);
  for (std::size_t k = 0; k < count && k < 8; ++k) table[k] = static_cast<long>(k * k);
  return static_cast<int>(table[0]);
}

// rules: STN-4, STN-89
// expect: stone: assuming
double first_of(const std::unique_ptr<double[]>& cells) { return cells[0]; }

// rules: STN-4
// expect: stone: assuming
std::unique_ptr<char[]> buffer(std::size_t size) { return std::make_unique<char[]>(size == 0 ? 1 : size); }

// rules: STN-89
// expect: not-stone: loans: dereferences 'none', which may be empty
int from_empty() {
  std::unique_ptr<int[]> none;
  return none[0];
}

// rules: STN-89
// expect: not-stone: loans: dereferences 'from', which may be empty
int after_move(int x) {
  auto from = std::make_unique<int[]>(3);
  auto to = std::move(from);
  to[1] = x;
  return from[1];
}

// An element reference ends when the array is replaced.
// rules: STN-62
// expect: not-stone: loans
int after_reset() {
  auto cells = std::make_unique<int[]>(2);
  const int& c = cells[1];
  cells.reset();
  return c;
}

// const is shallow: a const owner is only read.
// rules: STN-4
// expect: not-stone: writable access through a const
int through_const(int x) {
  const auto cells = std::make_unique<int[]>(2);
  cells[0] = x;
  return cells[0];
}

// Ownership of a raw pointer is not taken.
// rules: STN-4
// expect: not-stone: takes ownership of a raw pointer
int from_new(int x) {
  std::unique_ptr<int[]> cells(new int[2]{});
  cells[0] = x;
  return cells[0];
}

// release() and get() give raw pointers.
// rules: STN-4
// expect: not-stone: releases ownership to a raw pointer
int* handed_out(std::size_t n) {
  auto cells = std::make_unique<int[]>(n == 0 ? 1 : n);
  return cells.release();
}
