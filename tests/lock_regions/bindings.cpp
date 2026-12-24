#include <functional>
#include <mutex>
#include <span>
#include <stdexcept>

using View = std::span<const int>;
int invokeHelper(int (*f)()) { return std::invoke(f); }

class Bindings {
  std::mutex m;
  int n = 0;
public:
  int aliasCapture(View s) {
    auto& a = s;
    auto f = [&a] { return a[0]; };
    { std::lock_guard lock(m); s = {&n, 1}; }
    return f();
  }
  int chain(View s) {
    auto& a = s;
    auto& b = a;
    auto f = [&b] { return b[0]; };
    { std::lock_guard lock(m); s = {&n, 1}; }
    return f();
  }
  int initCapture(View s) {
    auto f = [&a = s] { return a[0]; };
    { std::lock_guard lock(m); s = {&n, 1}; }
    return f();
  }
  int caughtInit(View s) {
    auto f = [&a = s] { return a[0]; };
    try {
      std::lock_guard lock(m);
      s = {&n, 1};
      throw std::invalid_argument("x");
    } catch (...) { return f(); }
  }
  int erasedCapture(View s) {
    std::function<int()> f = [&s] { return s[0]; };
    { std::lock_guard lock(m); s = {&n, 1}; }
    return f();
  }
  int erasedAlias(View s) {
    auto& a = s;
    auto f = [&a] { return a[0]; };
    std::function<int()> g = f;
    { std::lock_guard lock(m); s = {&n, 1}; }
    return g();
  }
  int erasedAssign(View s) {
    std::function<int()> f;
    f = [&s] { return s[0]; };
    { std::lock_guard lock(m); s = {&n, 1}; }
    return f();
  }
  int erasedCopy(View s) {
    std::function<int()> f = [s] { return s[0]; };
    { std::lock_guard lock(m); s = {&n, 1}; }
    return f();
  }
  int directAlias(View s) {
    std::lock_guard lock(m);
    auto& a = s;
    auto f = [&a] { return a[0]; };
    s = {&n, 1};
    return f();
  }
  int unchanged(View s) {
    auto f = [&a = s] { return a[0]; };
    int x;
    { std::lock_guard lock(m); x = n; }
    return x + f();
  }
  int invoke(int (*const f)()) { std::lock_guard lock(m); return std::invoke(f); }
  int delegated(int (*const f)()) { std::lock_guard lock(m); return invokeHelper(f); }
  int viaRef(int (*const f)()) {
    std::lock_guard lock(m);
    auto g = std::ref(f);
    return g();
  }
  int outside(int (*const f)()) {
    { std::lock_guard lock(m); ++n; }
    return std::invoke(f);
  }
};
