// pork-args: --silver
// std-trust: builtin
//
// SLV-159: a task of std::async or a std::jthread outside the translated
// form (744, 745, 776-778), or another thread, is not translated, and the reason
// names it (not the std::shared_ptr inside a std::future). The functions
// the tasks run are proved on their own.

#include <future>
#include <thread>
#include <utility>
#include <vector>

// rules: SLV-159
// expect: silver
int half(int base) { return base / 2; }

// rules: SLV-159
// expect: silver
void raise(int& price) { price = 120; }

// rules: SLV-159
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
long count_all(const std::vector<int>& values) { return static_cast<long>(values.size()); }

// rules: SLV-159
// expect: stone: not silver: cannot translate to C: std::async with a generic lambda is not translated yet (SLV-159)
int computed() {
  auto task = std::async([](auto amount) { return amount; }, 3);
  return task.get();
}

// rules: SLV-159
// expect: stone: not silver: cannot translate to C: a task of std::async (std::future, STN-192) is not translated yet (SLV-159)
int handed_on() {
  auto task = std::async(half, 8);
  auto other = std::move(task);
  return other.get();
}

// rules: SLV-159
// expect: stone: not silver: cannot translate to C: a task of std::async (std::future, STN-192) is not translated yet (SLV-159)
std::future<int> started() { return std::async(half, 8); }

// rules: SLV-159
// expect: stone: not silver: cannot translate to C: a std::jthread with a generic lambda is not translated yet (SLV-159)
void joined() {
  int price = 0;
  std::jthread worker([&price](auto amount) { price = amount; }, 120);
  worker.join();
}

// rules: SLV-159
// expect: stone: not silver: cannot translate to C: std::async with a copied argument for parameter 'values' is not translated yet (SLV-159)
long workers(std::vector<int> values) {
  auto task = std::async(count_all, values);
  return task.get();
}
