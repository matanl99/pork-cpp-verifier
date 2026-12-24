#include <algorithm>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

void job() {}

class Invocation {
  std::mutex m;
  int n = 0;

 public:
  int invoke() {
    auto f = [] { std::jthread t(job); return 1; };
    std::lock_guard lock(m);
    return std::invoke(f) + n;
  }
  int wrapped() {
    auto f = [] { std::jthread t(job); return 1; };
    std::lock_guard lock(m);
    return std::ref(f)() + n;
  }
  int algorithm() {
    auto f = [](int) { std::jthread t(job); };
    std::lock_guard lock(m);
    std::vector<int> xs(1);
    std::for_each(xs.begin(), xs.end(), f);
    return n;
  }
  int harmless() {
    auto f = [] { return 1; };
    std::lock_guard lock(m);
    return std::invoke(f) + n;
  }
  int outside() {
    auto f = [] { std::jthread t(job); return 1; };
    { std::lock_guard lock(m); ++n; }
    return std::invoke(f);
  }
  int both() {
    auto f = [] { std::jthread t(job); return 1; };
    std::invoke(f);
    std::lock_guard lock(m);
    return std::invoke(f) + n;
  }
};
