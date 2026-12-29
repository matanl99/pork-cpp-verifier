// std-trust: builtin
#include <thread>
#include <utility>
#include <vector>

// rules: STN-169
// expect: stone
void task() noexcept {}

// A single named owner has a join obligation that can be discharged.
// rules: STN-249
// expect: stone: assuming
void named_worker() {
  std::thread worker(task);
  worker.join();
}

// Automatic joining covers partial startup in this case.
// rules: STN-210
// expect: stone: assuming
void automatic_cleanup() {
  std::vector<std::jthread> pool;
  pool.emplace_back(task);
  pool.emplace_back(task);
  for (auto& worker : pool) worker.join();
}

// Reservation avoids vector growth but the second start can still throw.
// rules: STN-169, STN-249
// expect: not-stone: threads are not supported
void partial_start() {
  std::vector<std::thread> pool;
  pool.reserve(2);
  pool.emplace_back(task);
  pool.emplace_back(task);
  for (auto& worker : pool) worker.join();
}

// The first element is still joinable when reserve throws.
// rules: STN-169
// expect: not-stone: threads are not supported
void grow() {
  std::vector<std::thread> pool;
  pool.emplace_back(task);
  pool.reserve(64);
  for (auto& worker : pool) worker.join();
}

// rules: STN-169
// expect: not-stone: threads are not supported
void early_clear() {
  std::vector<std::thread> pool;
  pool.emplace_back(task);
  pool.clear();
}

// rules: STN-169
// expect: not-stone: threads are not supported
void skip(bool stop) {
  std::vector<std::thread> pool;
  pool.emplace_back(task);
  if (stop) return;
  for (auto& worker : pool) worker.join();
}

// The join loop runs over the moved-from vector.
// rules: STN-169
// expect: not-stone: threads are not supported
void transfer() {
  std::vector<std::thread> pool;
  pool.emplace_back(task);
  auto other = std::move(pool);
  for (auto& worker : pool) worker.join();
}

// Unwinding would destroy a joinable element.
// rules: STN-169
// expect: not-stone: threads are not supported
void exceptional(bool stop) {
  std::vector<std::thread> pool;
  pool.emplace_back(task);
  if (stop) throw 1;
  for (auto& worker : pool) worker.join();
}

// A later join does not order the writes of the two workers.
// rules: STN-169, STN-206
// expect: not-stone: threads are not supported
void concurrent_writes() {
  int value = 0;
  std::vector<std::thread> pool;
  pool.emplace_back([&value] { value = 1; });
  pool.emplace_back([&value] { value = 2; });
  for (auto& worker : pool) worker.join();
}

// Even this restricted form has no per-element proof today.
// rules: STN-169, STN-249
// expect: not-stone: threads are not supported
void one_element() {
  std::vector<std::thread> pool;
  pool.emplace_back(task);
  for (auto& worker : pool) worker.join();
}
