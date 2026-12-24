// pork-args: --silver
// std-trust: builtin
//
// The forms in the quick start's section "Tasks and threads": two
// std::jthread that write disjoint halves of an array, two std::async tasks
// that read it, and a caller whose assertions Silver proves. Then the three
// mistakes the section shows: overlapping parts, touching the array while a
// thread may write it, and an assertion that the threads do not make true.
// When a rule changes one of these, change the page too.

#include <array>
#include <cassert>
#include <cstddef>
#include <future>
#include <span>
#include <thread>

using Row = std::array<int, 8>;

// rules: SLV-159
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
void fill_part(std::span<int> part, int value) {
  for (int& c : part) c = value;
}

// rules: SLV-159
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size, type std::span
std::size_t count_of(std::span<const int> part, int value) {
  std::size_t n = 0;
  for (int c : part)
    if (c == value) ++n;
  return n;
}

// rules: STN-205, STN-206, SLV-159
// expect: silver: assuming type std::array, type std::jthread
void fill_halves(Row& row) {
  std::span<int> all(row);
  std::jthread left(fill_part, all.first(4), 1);
  std::jthread right(fill_part, all.last(4), 2);
}

// rules: STN-192, SLV-159
// expect: silver: assuming std::async, std::future::get
std::size_t count_ones(const Row& row) {
  std::span<const int> all(row);
  auto left = std::async(std::launch::async, count_of, all.first(4), 1);
  auto right = std::async(std::launch::async, count_of, all.last(4), 1);
  std::size_t n = left.get();
  n += right.get();
  return n;
}

// rules: SLV-159
// expect: silver: assuming std::array::operator[], std::async, std::future::get
void check() {
  Row row{};
  fill_halves(row);
  assert(row[0] == 1 && row[7] == 2);
  assert(count_ones(row) == 4);
}

// rules: STN-205
// expect: not-stone: starts a std::jthread with all.last(4) and all.first(5), parts [4, 8) and [0, 5) of 'row' that overlap: two tasks may write the same elements (STN-205)
void overlapping(Row& row) {
  std::span<int> all(row);
  std::jthread left(fill_part, all.first(5), 1);
  std::jthread right(fill_part, all.last(4), 2);
}

// rules: STN-206
// expect: not-stone: loans: uses 'row' while the task of 'left' may write 'row[*]' (STN-206)
void touches_while_running(Row& row) {
  std::span<int> all(row);
  std::jthread left(fill_part, all.first(4), 1);
  row[7] = 3;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'row[4] == 1'
void wrong_value() {
  Row row{};
  {
    std::span<int> all(row);
    std::jthread left(fill_part, all.first(4), 1);
  }
  assert(row[4] == 1);
}
