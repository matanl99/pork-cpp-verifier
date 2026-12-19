// STN-192: a std::async call pushed into a local std::vector<std::future<R>>
// may lend its task what it only reads. The vector holds those loans until
// its end, whose destructor waits for every task, also when get() throws.
// std-trust: builtin
#include <functional>
#include <future>
#include <span>
#include <stdexcept>
#include <vector>

// rules: STN-192
// expect: stone: assuming
long count_from(const std::vector<int>& in, std::size_t begin, std::size_t end) {
  long n = 0;
  for (std::size_t i = begin; i < end && i < in.size(); ++i)
    if (in[i] > 0) ++n;
  return n;
}

// rules: STN-192
// expect: stone: assuming
long checked_count(std::span<const int> part) {
  long n = 0;
  for (int x : part) {
    if (x < 0) throw std::out_of_range("negative sample");
    n += x > 0 ? 1 : 0;
  }
  return n;
}

// rules: STN-192, STN-190
// expect: stone: assuming
long count_in_parts(const std::vector<int>& in, unsigned workers) {
  std::vector<std::future<long>> pending;
  pending.reserve(workers);
  for (unsigned i = 0; i < workers; ++i)
    pending.push_back(std::async(std::launch::async, count_from, std::cref(in), in.size() * i / workers,
                                 in.size() * (i + 1) / workers));
  long total = 0;
  for (std::future<long>& f : pending) total += f.get();
  return total;
}

// A throw from one get() destroys the vector, whose futures wait.
// rules: STN-192, STN-190
// expect: stone: assuming
long checked_in_parts(const std::vector<int>& in) {
  std::vector<std::future<long>> pending;
  std::span<const int> all(in);
  pending.push_back(std::async(std::launch::async, checked_count, all.first(all.size() / 2)));
  pending.push_back(std::async(std::launch::async, checked_count, all.subspan(all.size() / 2)));
  long total = 0;
  for (std::future<long>& f : pending) total += f.get();
  return total;
}

// The input may change again once the vector has ended.
// rules: STN-192
// expect: stone: assuming
long change_after(std::vector<int> in) {
  long total = 0;
  {
    std::vector<std::future<long>> pending;
    pending.push_back(std::async(std::launch::async, count_from, std::cref(in), 0, in.size()));
    for (std::future<long>& f : pending) total += f.get();
  }
  in.push_back(1);
  return total + static_cast<long>(in.size());
}

// --- rejected ---

// rules: STN-192
// expect: not-stone: changes 'in' while the task of 'pending' may read 'in' (STN-192)
long change_while_reading(std::vector<int> in) {
  std::vector<std::future<long>> pending;
  pending.push_back(std::async(std::launch::async, count_from, std::cref(in), 0, in.size()));
  in.push_back(1);
  long total = 0;
  for (std::future<long>& f : pending) total += f.get();
  return total;
}

// The loans last until the vector ends, not until the loop: conservative.
// rules: STN-192
// expect: not-stone: changes 'in' while the task of 'pending' may read 'in' (STN-192)
long change_after_loop(std::vector<int> in) {
  std::vector<std::future<long>> pending;
  pending.push_back(std::async(std::launch::async, count_from, std::cref(in), 0, in.size()));
  long total = 0;
  for (std::future<long>& f : pending) total += f.get();
  in.push_back(1);
  return total;
}

// rules: STN-192
// expect: not-stone: 'pending' lends its task 'in', which is declared after 'pending' and so is destroyed before 'pending' waits for the task (STN-192)
long declared_after() {
  std::vector<std::future<long>> pending;
  std::vector<int> in(4, 1);
  pending.push_back(std::async(std::launch::async, count_from, std::cref(in), 0, in.size()));
  long total = 0;
  for (std::future<long>& f : pending) total += f.get();
  return total;
}

// rules: STN-192, STN-208
// expect: not-stone: calls std::async with the argument std::ref(n), which lends the task what it borrows
long writer_in_vector(int n) {
  std::vector<std::future<long>> pending;
  pending.push_back(std::async(std::launch::async, [](int& x) { x = x > 100 ? 0 : x + 1; return 0L; }, std::ref(n)));
  for (std::future<long>& f : pending) (void)f.get();
  return n;
}

// rules: STN-192
// expect: stone
int read_one(const int& v) { return v; }

// std::cref of what a T& parameter refers to lends only reading, though the
// function itself may write it.
// rules: STN-192, STN-190
// expect: stone: assuming
int twice_through_reference(int& v) {
  std::vector<std::future<int>> jobs;
  jobs.reserve(2);
  jobs.push_back(std::async(std::launch::async, read_one, std::cref(v)));
  jobs.push_back(std::async(std::launch::async, read_one, std::cref(v)));
  int total = 0;
  for (std::future<int>& f : jobs) total += f.get();
  return total;
}

// rules: STN-192
// expect: stone: assuming
int two_futures_through_reference(int& v) {
  auto a = std::async(std::launch::async, read_one, std::cref(v));
  auto b = std::async(std::launch::async, read_one, std::cref(v));
  int x = a.get();
  return x + b.get();
}

// rules: STN-192, STN-190
// expect: not-stone: changes 'v' while the task of 'jobs' may read 'v' (STN-192)
void change_through_reference(int& v) {
  std::vector<std::future<int>> jobs;
  jobs.push_back(std::async(std::launch::async, read_one, std::cref(v)));
  v = 7;
  for (std::future<int>& f : jobs) (void)f.get();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"count_in_parts", [] { std::vector<int> in(64, 1); return count_in_parts(in, 4) == 64 ? 0 : 1; }},
               {"checked_in_parts", [] { std::vector<int> in(64, 1); return checked_in_parts(in) == 64 ? 0 : 1; }},
               {"change_after", [] { return change_after(std::vector<int>(8, 1)) == 17 ? 0 : 1; }},
               {"change_while_reading", [] { return change_while_reading(std::vector<int>(8, 1)) >= 0 ? 0 : 1; }},
               {"twice_through_reference", [] { int v = 4; return twice_through_reference(v) == 8 ? 0 : 1; }},
               {"two_futures_through_reference", [] { int v = 4; return two_futures_through_reference(v) == 8 ? 0 : 1; }},
               {"change_through_reference", [] { int v = 4; change_through_reference(v); return v == 7 ? 0 : 1; }})
#endif
