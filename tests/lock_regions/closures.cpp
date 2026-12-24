#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <thread>
#include <vector>

void job() {}
struct Cleanup {
  ~Cleanup() { std::jthread worker(job); }
};
int indirect(int (*f)()) { return f(); }
int forwardCall(int (*f)()) { return indirect(f); }

class Counter {
  std::mutex m;
  int n = 0;
public:
  int viaLambda(std::span<const int> s) {
    auto f = [&s]() { return s[0]; };
    { std::lock_guard lock(m); s = {&n, 1}; }
    return f();
  }
  int nestedCapture(std::span<const int> s) {
    auto f = [&s]() { return s[0]; };
    auto g = [f]() { return f(); };
    { std::lock_guard lock(m); s = {&n, 1}; }
    return g();
  }
  int caughtCapture(std::span<const int> s) {
    auto f = [&s]() { return s[0]; };
    try { std::lock_guard lock(m); s = {&n, 1}; throw 1; }
    catch (...) { return f(); }
  }
  int readCapture(std::span<const int> s) {
    auto f = [&s]() { return s[0]; };
    int x;
    { std::lock_guard lock(m); x = n; }
    return x + f();
  }
  int wrapped() {
    std::lock_guard lock(m);
    std::optional<Cleanup> x(std::in_place);
    return n;
  }
  int emplaced() {
    std::lock_guard lock(m);
    std::optional<Cleanup> x;
    x.emplace();
    return n;
  }
  int vectorCase() {
    std::lock_guard lock(m);
    std::vector<Cleanup> x(1);
    return n;
  }
  int outside() {
    std::optional<Cleanup> x(std::in_place);
    std::lock_guard lock(m);
    return n;
  }
  int pass(int (*const f)()) { std::lock_guard lock(m); return indirect(f); }
  int forwarded(int (*const f)()) { std::lock_guard lock(m); return forwardCall(f); }
  int read(const std::span<const int>& s) { std::lock_guard lock(m); return n + s[0]; }
  int length(const std::string_view& s) { std::lock_guard lock(m); return n + s.size(); }
  int simpleLambda(int x) {
    std::lock_guard lock(m);
    auto f = [x]() { return x; };
    return f() + n;
  }
  int lateCall() {
    auto f = []() { std::jthread worker(job); return 1; };
    std::lock_guard lock(m);
    return f() + n;
  }
};
