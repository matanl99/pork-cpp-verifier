#include <mutex>
#include <span>
#include <string_view>
#include <thread>

void job() {}
struct Cleanup {
  ~Cleanup() { std::jthread worker(job); }
};
struct Final final {
  virtual int value() const { return 7; }
};
struct Output {
  mutable int* p;
};
class Counter {
  std::mutex m;
  int n = 0;
  int read() const { return n; }
public:
  static int unlocked(const Counter& other) { return other.read(); }
  static int safe(Counter& other) { return other.get(); }
  int get() { std::lock_guard lock(m); return read(); }
  int foreign(const Counter& other) { std::lock_guard lock(m); return other.read(); }
  int finalCall(const Final& f) { std::scoped_lock lock(m); return f.value() + n; }
  int span(std::span<const int> xs) { std::scoped_lock lock(m); return n + xs[0]; }
  int view(std::string_view s) { std::scoped_lock lock(m); return n + s.size(); }
  int cleanup() { std::scoped_lock lock(m); Cleanup c{}; return n; }
  int temporary() { std::lock_guard lock(m); Cleanup{}; return n; }
  int outside() { Cleanup c{}; std::scoped_lock lock(m); return n; }
  int lateGuard() {
    Cleanup c{};
    { std::lock_guard lock(m); ++n; }
    return 0;
  }
  void twoSteps() { indirect(); }
  void via() { std::jthread worker(job); }
  void indirect() { std::lock_guard lock(m); via(); }
  void after() { { std::lock_guard lock(m); ++n; } via(); }
  int callback(int (*f)()) { return f(); }
  int call(int (*const f)()) { std::lock_guard lock(m); return callback(f); }
  void leak(const Output& out) { std::lock_guard lock(m); out.p = &n; }
  void leak2(int** const out) { std::lock_guard lock(m); *out = &n; }
};
