#include <mutex>
#include <stdexcept>

class Exits {
  std::mutex m;
  int n = 0;
public:
  int reacquire() {
    try {
      std::scoped_lock lock(m);
      throw std::invalid_argument("retry");
    } catch (const std::invalid_argument&) {
      std::lock_guard lock(m);
      return n;
    }
  }
  int unlocked() {
    try {
      std::scoped_lock lock(m);
      throw std::invalid_argument("retry");
    } catch (const std::invalid_argument&) {
      return n;
    }
  }
  int before() {
    auto f = [] { return 1; };
    int x = f();
    std::lock_guard lock(m);
    return x + n;
  }
};
