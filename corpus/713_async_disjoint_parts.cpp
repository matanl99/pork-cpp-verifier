// STN-205: std::async may lend each task a part of an array to write, as a
// std::span<T> made with first, last or subspan and constant bounds, when the
// parts are pairwise disjoint. The calling thread then uses nothing of the
// array until the tasks are waited for with get().
// std-trust: builtin
#include <array>
#include <future>
#include <span>
#include <vector>

// rules: STN-205
// expect: stone: assuming
void fill(std::span<int> s, int k) {
  for (int& x : s) x = k;
}

// rules: STN-205
// expect: stone: assuming
void copy_first(std::span<int> s, std::span<const int> from) {
  if (!s.empty() && !from.empty()) s[0] = from[0];
}

// Two halves, waited for, then read.
// rules: STN-205
// expect: stone: assuming
int halves(std::array<int, 64>& a) {
  std::span<int> s(a);
  auto f1 = std::async(std::launch::async, fill, s.first(32), 1);
  auto f2 = std::async(std::launch::async, fill, s.last(32), 2);
  f2.get();
  f1.get();
  return a[0] + a[63];
}

// Three parts of a local array.
// rules: STN-205
// expect: stone: assuming
int thirds() {
  std::array<int, 48> a{};
  std::span<int> s(a);
  auto f1 = std::async(std::launch::async, fill, s.subspan(0, 16), 1);
  auto f2 = std::async(std::launch::async, fill, s.subspan(16, 16), 2);
  auto f3 = std::async(std::launch::async, fill, s.subspan(32), 3);
  f1.get();
  f2.get();
  f3.get();
  return a[0] + a[16] + a[47];
}

// A built-in array, by reference.
// rules: STN-205
// expect: stone: assuming
int quarters(int (&a)[8]) {
  std::span<int> s(a);
  auto f1 = std::async(std::launch::async, fill, s.first(4), 1);
  auto f2 = std::async(std::launch::async, fill, s.last(4), 2);
  f1.get();
  f2.get();
  return a[0] + a[7];
}

// A task per round, each waited for before the next.
// rules: STN-205
// expect: stone: assuming
int rounds(std::array<int, 8>& a) {
  std::span<int> s(a);
  for (int i = 0; i < 3; ++i) {
    auto f = std::async(std::launch::async, fill, s.first(4), i);
    f.get();
  }
  return a[0];
}

// rules: STN-205
// expect: not-stone: parts [32, 64) and [0, 33) of 'a' that overlap: two tasks may write the same elements (STN-205)
void overlap(std::array<int, 64>& a) {
  std::span<int> s(a);
  auto f1 = std::async(std::launch::async, fill, s.subspan(0, 33), 1);
  auto f2 = std::async(std::launch::async, fill, s.subspan(32, 32), 2);
  f1.get();
  f2.get();
}

// rules: STN-205
// expect: not-stone: parts [31, 64) and [0, 32) of 'a' that overlap
void two_spans(std::array<int, 64>& a) {
  std::span<int> s(a), t(a);
  auto f1 = std::async(std::launch::async, fill, s.first(32), 1);
  auto f2 = std::async(std::launch::async, fill, t.last(33), 2);
  f1.get();
  f2.get();
}

// a and b may be the same array.
// rules: STN-205
// expect: not-stone: parts of 'b' and 'a', which may be the same array (STN-205)
void two_refs(std::array<int, 64>& a, std::array<int, 64>& b) {
  std::span<int> s(a), t(b);
  auto f1 = std::async(std::launch::async, fill, s.first(32), 1);
  auto f2 = std::async(std::launch::async, fill, t.first(32), 2);
  f1.get();
  f2.get();
}

// rules: STN-205
// expect: not-stone: a part past the end of the 64 elements of 'a' (STN-205, [span.sub])
void past_end(std::array<int, 64>& a) {
  std::span<int> s(a);
  auto f = std::async(std::launch::async, fill, s.subspan(60, 8), 1);
  f.get();
}

// The element the caller reads is not in the task's part, but the loans do
// not tell elements apart.
// rules: STN-205
// expect: not-stone: uses 'a' while the task of 'f' may write 'a[*]' (STN-205)
int read_while_writing(std::array<int, 64>& a) {
  std::span<int> s(a);
  auto f = std::async(std::launch::async, fill, s.first(32), 1);
  int x = a[40];
  f.get();
  return x;
}

// One task is done, the other still writes.
// rules: STN-205
// expect: not-stone: uses 'a' while the task of 'f2' may write 'a[*]' (STN-205)
int read_between(std::array<int, 64>& a) {
  std::span<int> s(a);
  auto f1 = std::async(std::launch::async, fill, s.first(32), 1);
  auto f2 = std::async(std::launch::async, fill, s.last(32), 2);
  f1.get();
  int x = a[0];
  f2.get();
  return x;
}

// A view of the array made before the task.
// rules: STN-205
// expect: not-stone: uses 'a[*]' while the task of 'f' may write 'a[*]' (STN-205)
int read_through_view(std::array<int, 64>& a) {
  std::span<int> s(a);
  std::span<const int> c(a);
  auto f = std::async(std::launch::async, fill, s.first(32), 1);
  int x = c[0];
  f.get();
  return x;
}

// A lambda that captures the array.
// rules: STN-205
// expect: not-stone: uses 'a' while the task of 'f' may write 'a[*]' (STN-205)
int read_through_lambda(std::array<int, 64>& a) {
  std::span<int> s(a);
  auto g = [&a]() { return a[50]; };
  auto f = std::async(std::launch::async, fill, s.first(32), 1);
  int x = g();
  f.get();
  return x;
}

// The span is written through, so its parts are not known.
// rules: STN-205
// expect: not-stone: a std::span that the task may write through: only a constant part (first, last, subspan) of a span of a std::array or array, made from it and only read (STN-205)
void write_through_span(std::array<int, 64>& a) {
  std::span<int> s(a);
  auto f = std::async(std::launch::async, fill, s.first(32), 1);
  s[40] = 2;
  f.get();
}

// rules: STN-205
// expect: not-stone: a std::span that the task may write through
void vector_part(std::vector<int>& v) {
  std::span<int> s(v);
  auto f = std::async(std::launch::async, fill, s.first(2), 1);
  f.get();
}

// rules: STN-205
// expect: not-stone: beside a part of an array that the task may write: only that part may be borrowed (STN-205)
void beside(std::array<int, 64>& a) {
  std::span<int> s(a);
  auto f = std::async(std::launch::async, copy_first, s.first(32), std::span<const int>(a));
  f.get();
}

// rules: STN-205
// expect: not-stone: the part is given as a template argument (STN-205)
void template_part(std::array<int, 64>& a) {
  std::span<int> s(a);
  auto f = std::async(std::launch::async, fill, s.first<32>(), 1);
  f.get();
}

// A local reference is the array it is bound to: disjoint parts of it and
// of the array are allowed, overlapping ones rejected.
// rules: STN-205
// expect: stone: assuming
int halves_via_reference() {
  std::array<int, 4> a{};
  std::array<int, 4>& b = a;
  std::span<int> s(a);
  std::span<int> t(b);
  auto f = std::async(std::launch::async, fill, s.first(2), 1);
  auto g = std::async(std::launch::async, fill, t.last(2), 2);
  f.get();
  g.get();
  return a[0] + a[3];
}

// rules: STN-205
// expect: not-stone: parts [0, 2) and [0, 2) of 'a' that overlap: two tasks may write the same elements (STN-205)
int overlap_via_reference() {
  std::array<int, 4> a{};
  std::array<int, 4>& b = a;
  std::array<int, 4>& c = b;
  std::span<int> s(a);
  std::span<int> t(c);
  auto f = std::async(std::launch::async, fill, s.first(2), 1);
  auto g = std::async(std::launch::async, fill, t.first(2), 2);
  f.get();
  g.get();
  return a[0];
}

// rules: STN-205
// expect: stone: assuming
std::array<int, 4>& same(std::array<int, 4>& a) {
  return a;
}

// A reference bound to anything but a variable may be any array.
// rules: STN-205
// expect: not-stone: parts of 'b' and 'a', which may be the same array (STN-205)
int overlap_via_call() {
  std::array<int, 4> a{};
  std::array<int, 4>& b = same(a);
  std::span<int> s(a);
  std::span<int> t(b);
  auto f = std::async(std::launch::async, fill, s.first(2), 1);
  auto g = std::async(std::launch::async, fill, t.last(2), 2);
  f.get();
  g.get();
  return a[0];
}

// The same for an array of the language.
// rules: STN-205
// expect: not-stone: parts [0, 2) and [0, 2) of 'a' that overlap
int overlap_via_array_reference() {
  int a[4] = {};
  int (&b)[4] = a;
  std::span<int> s(a);
  std::span<int> t(b);
  auto f = std::async(std::launch::async, fill, s.first(2), 1);
  auto g = std::async(std::launch::async, fill, t.first(2), 2);
  f.get();
  g.get();
  return a[0];
}

// The whole array to one task, a part of it to another.
// rules: STN-205, STN-208
// expect: stone: assuming
void all_nine(std::array<int, 4>& a) {
  for (int& x : a) x = 9;
}
// rules: STN-205, STN-208
// expect: not-stone: changes 'a' while 's' borrows 'a[*]' and is used later
int whole_beside_part() {
  std::array<int, 4> a{};
  std::span<int> s(a);
  auto f = std::async(std::launch::async, all_nine, std::ref(a));
  auto g = std::async(std::launch::async, fill, s.first(2), 1);
  f.get();
  g.get();
  return a[0];
}

// A cut at a variable k: [0, k) and [k, 64), after a guard that keeps k in
// the 64 elements.
// rules: STN-205
// expect: stone: assuming
int cut_at(std::array<int, 64>& a, unsigned k) {
  if (k > 64) return -1;
  std::span<int> s(a);
  auto f1 = std::async(std::launch::async, fill, s.first(k), 1);
  auto f2 = std::async(std::launch::async, fill, s.subspan(k), 2);
  f1.get();
  f2.get();
  int total = 0;
  for (int x : a) total += x;
  return total;
}

// A variable part beside a constant one past the guard's bound.
// rules: STN-205
// expect: stone: assuming
void cut_below_half(std::array<int, 64>& a, std::size_t k) {
  if (k >= 33) return;
  std::span<int> s(a);
  auto f1 = std::async(std::launch::async, fill, s.first(k), 1);
  auto f2 = std::async(std::launch::async, fill, s.subspan(32), 2);
  f1.get();
  f2.get();
}

// rules: STN-205
// expect: not-stone: whose part is not a constant, nor first(k) or subspan(k) with k an unsigned variable that is only read, after a guard
void cut_unguarded(std::array<int, 64>& a, unsigned k) {
  std::span<int> s(a);
  auto f1 = std::async(std::launch::async, fill, s.first(k), 1);
  auto f2 = std::async(std::launch::async, fill, s.subspan(k), 2);
  f1.get();
  f2.get();
}

// rules: STN-205
// expect: not-stone: whose part may pass the end of the 64 elements of 'a': the guard leaves 'k' up to 65 (STN-205, [span.sub])
void cut_past_end(std::array<int, 64>& a, unsigned k) {
  if (k > 65) return;
  std::span<int> s(a);
  auto f1 = std::async(std::launch::async, fill, s.first(k), 1);
  f1.get();
}

// The cut moves between the two parts.
// rules: STN-205
// expect: not-stone: whose part is not a constant, nor first(k) or subspan(k)
void cut_moved(std::array<int, 64>& a, unsigned k) {
  if (k > 64) return;
  std::span<int> s(a);
  auto f1 = std::async(std::launch::async, fill, s.first(k), 1);
  k = k / 2;
  auto f2 = std::async(std::launch::async, fill, s.subspan(k), 2);
  f1.get();
  f2.get();
}

// rules: STN-205
// expect: not-stone: parts [m, 64) and [0, k) of 'a' that may overlap
void two_cuts(std::array<int, 64>& a, unsigned k, unsigned m) {
  if (k > 64) return;
  if (m > 64) return;
  std::span<int> s(a);
  auto f1 = std::async(std::launch::async, fill, s.first(k), 1);
  auto f2 = std::async(std::launch::async, fill, s.subspan(m), 2);
  f1.get();
  f2.get();
}

// rules: STN-205
// expect: not-stone: parts [32, 64) and [0, k) of 'a' that may overlap
void cut_over_half(std::array<int, 64>& a, unsigned k) {
  if (k > 33) return;
  std::span<int> s(a);
  auto f1 = std::async(std::launch::async, fill, s.first(k), 1);
  auto f2 = std::async(std::launch::async, fill, s.subspan(32), 2);
  f1.get();
  f2.get();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"halves", [] { std::array<int, 64> a{}; return halves(a) == 3 ? 0 : 1; }},
               {"thirds", [] { return thirds() == 6 ? 0 : 1; }},
               {"quarters", [] { int a[8] = {}; return quarters(a) == 3 ? 0 : 1; }},
               {"rounds", [] { std::array<int, 8> a{}; return rounds(a) == 2 ? 0 : 1; }},
               {"halves_via_reference", [] { return halves_via_reference() == 3 ? 0 : 1; }},
               {"overlap_via_reference", [] { return overlap_via_reference() >= 0 ? 0 : 1; }},
               {"cut_at", [] {
                  for (unsigned k = 0; k <= 64; ++k) {
                    std::array<int, 64> a{};
                    if (cut_at(a, k) != static_cast<int>(k + 2 * (64 - k))) return 1;
                  }
                  return 0;
                }},
               {"cut_below_half", [] { std::array<int, 64> a{}; cut_below_half(a, 32); return a[31] + a[32] == 3 ? 0 : 1; }},
               {"cut_over_half", [] { std::array<int, 64> a{}; cut_over_half(a, 33); return 0; }})
#endif
