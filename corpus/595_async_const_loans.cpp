// STN-192: std::async may lend its task loans that only read: std::cref,
// std::span<const T>, a string view or const T*. The future holds them until
// get() returns or the future ends (its destructor waits for the task), and
// meanwhile nothing may change what the task reads, since it reads in
// another thread. The future may only be waited for, and the call must
// initialize a local future or be waited for right away.
// std-trust: builtin
#include <functional>
#include <future>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct Gauge {
  int level;
  mutable int reads;
};

// rules: STN-192
// expect: stone: assuming
long weight(std::span<const int> parts) {
  long w = 0;
  for (int p : parts) w += p % 1000;
  return w;
}
// rules: STN-192
// expect: stone: assuming
long weight_all(const std::vector<int>& parts) {
  long w = 0;
  for (int p : parts) w += p % 1000;
  return w;
}
// rules: STN-192
// expect: stone: assuming
long vowels(std::string_view word) {
  long n = 0;
  for (char c : word) n += c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' ? 1 : 0;
  return n;
}
// rules: STN-192
// expect: stone
long head_of(const int* p) { return p == nullptr ? 0 : *p % 1000; }

// --- allowed ------------------------------------------------------------------

// rules: STN-192
// expect: stone: assuming std::async
long split_weight(const std::vector<int>& parts) {
  auto f = std::async(std::launch::async, weight, std::span<const int>(parts));
  long here = weight(std::span<const int>(parts));
  return f.get() + here;
}
// rules: STN-192
// expect: stone: assuming std::async, std::cref
long weigh_then_grow(std::vector<int> parts) {
  auto f = std::async(weight_all, std::cref(parts));
  long w = f.get();
  parts.push_back(1);
  return w + static_cast<long>(parts.size());
}
// rules: STN-192
// expect: stone: assuming std::async
long count_vowels(const std::string& word) { return std::async(vowels, std::string_view(word)).get(); }
// rules: STN-192
// expect: stone: assuming std::async
long head_in_task(const int& x) {
  auto f = std::async(head_of, &x);
  return f.get();
}
// rules: STN-192
// expect: stone: assuming std::async
long two_tasks(const std::vector<int>& parts) {
  auto f = std::async(weight, std::span<const int>(parts));
  auto g = std::async(weight, std::span<const int>(parts));
  long a = f.get();
  return a + g.get();
}
// rules: STN-192
// expect: stone: assuming std::async
long each_round(std::vector<int> parts, int rounds) {
  long w = 0;
  for (int i = 0; i < rounds; ++i) {
    auto f = std::async(weight, std::span<const int>(parts));
    w += f.get();
    parts[0] = i;
  }
  return w;
}

// --- a change while the task reads ---------------------------------------------

// rules: STN-192
// expect: not-stone: loans: changes 'parts[*]' while the task of 'f' may read 'parts[*]' (STN-192)
long write_element(std::vector<int> parts) {
  auto f = std::async(weight, std::span<const int>(parts));
  parts[0] = 1;
  return f.get();
}
// The future's destructor waits: without get() the task reads to the end.
// rules: STN-192
// expect: not-stone: loans: changes 'parts' while the task of 'f' may read 'parts[*]' (STN-192)
long never_got(std::vector<int> parts) {
  auto f = std::async(weight, std::span<const int>(parts));
  parts.push_back(1);
  return 0;
}
// rules: STN-192
// expect: not-stone: loans: changes 'parts[*]' while the task of 'f' may read 'parts[*]' (STN-192)
long got_on_one_path(std::vector<int> parts, bool now) {
  auto f = std::async(weight, std::span<const int>(parts));
  long w = now ? f.get() : 0;
  parts[0] = 2;
  return w;
}
// rules: STN-192
// expect: not-stone: loans: changes 'parts' while the task of 'f' may read 'parts[*]' (STN-192)
long move_source(std::vector<int> parts) {
  auto f = std::async(weight, std::span<const int>(parts));
  std::vector<int> other = std::move(parts);
  long w = f.get();
  return w;
}
// rules: STN-192
// expect: not-stone: loans: changes 'parts[*]' while the task of 'f' may read 'parts[*]' (STN-192)
long write_through_alias(std::vector<int>& parts) {
  int& first = parts[0];
  auto f = std::async(weight, std::span<const int>(parts));
  first = 5;
  return f.get();
}
// rules: STN-192
// expect: not-stone: loans: changes 'parts' while the task of 'f' may read 'parts' (STN-192)
long cref_then_grow(std::vector<int> parts) {
  auto f = std::async(weight_all, std::cref(parts));
  parts.push_back(1);
  return f.get();
}

// --- the future may only be waited for ----------------------------------------

// rules: STN-192
// expect: not-stone: loans: 'f' holds loans of its task, so it may only be waited for with get() or wait() (STN-192)
long wait_then_grow(std::vector<int> parts) {
  auto f = std::async(weight, std::span<const int>(parts));
  f.wait();
  parts.push_back(1);
  return f.get();
}
// rules: STN-192
// expect: not-stone: loans: 'f' holds loans of its task, so it may only be waited for with get() or wait() (STN-192)
std::future<long> hand_out(const std::vector<int>& parts) {
  auto f = std::async(weight, std::span<const int>(parts));
  return f;
}
// rules: STN-192
// expect: not-stone: loans: 'f' holds loans of its task, so it may only be waited for with get() or wait() (STN-192)
long move_future(std::vector<int> parts) {
  auto f = std::async(weight, std::span<const int>(parts));
  auto g = std::move(f);
  return g.get();
}

// --- what may not be lent, or not held so -----------------------------------------

// rules: STN-192
// expect: not-stone: loans: 'f' borrows a temporary for its task, which may still read it after the full-expression
long lend_temporary() {
  auto f = std::async(weight, std::span<const int>(std::vector<int>{1, 2}));
  return f.get();
}
// rules: STN-192
// expect: not-stone: calls std::async with the argument std::span<const int>(parts), which lends the task what it borrows: only a local std::future initialized by the call, or get() or wait() on the call, may hold the task (STN-192)
long in_a_vector(const std::vector<int>& parts) {
  std::vector<std::future<long>> fs;
  fs.push_back(std::async(weight, std::span<const int>(parts)));
  long w = 0;
  for (std::future<long>& f : fs) w += f.get();
  return w;
}
// rules: STN-192
// expect: not-stone: calls std::async with the argument std::span<const int>(parts), which lends the task what it borrows
long bound_to_reference(const std::vector<int>& parts) {
  const auto& f = std::async(weight, std::span<const int>(parts));
  return f.valid() ? 1 : 0;
}
// rules: STN-192
// A type with a mutable member is no value type, so it is rejected already.
// expect: not-stone: (field 'reads' of Gauge is mutable)
long lend_mutable() {
  std::vector<Gauge> gs{{1, 0}, {2, 0}};
  auto f = std::async([](std::span<const Gauge> s) { return s.size(); }, std::span<const Gauge>(gs));
  return static_cast<long>(f.get());
}
// std::ref lends the task 'parts' to write until get() (STN-208).
// rules: STN-190, STN-192, STN-208
// expect: stone: assuming std::async, std::future::get, std::ref
long lend_writable(std::vector<int> parts) {
  auto f = std::async(weight_all, std::ref(parts));
  return f.get();
}
// rules: STN-190, STN-192, STN-205
// expect: not-stone: a std::span that the task may write through
long lend_writable_span(std::vector<int> parts) {
  auto f = std::async([](std::span<int> s) { return s.size(); }, std::span<int>(parts));
  return static_cast<long>(f.get());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"split_weight", [] { std::vector<int> p{1, 2, 3}; return split_weight(p) == 12 ? 0 : 1; }},
               {"weigh_then_grow", [] { return weigh_then_grow({4, 5}) == 12 ? 0 : 1; }},
               {"count_vowels", [] { return count_vowels("aeroplane") == 5 ? 0 : 1; }},
               {"head_in_task", [] { int x = 7; return head_in_task(x) == 7 ? 0 : 1; }},
               {"two_tasks", [] { std::vector<int> p{1, 1}; return two_tasks(p) == 4 ? 0 : 1; }},
               {"each_round", [] { return each_round({3, 4}, 3) == 7 + 4 + 5 ? 0 : 1; }})
#endif
