#include <mutex>
#include <string>
#include <string_view>
#include <vector>

class Counter {
  std::mutex m;
  int n = 0;
  int read() { return n; }
  int badHelper() { std::scoped_lock lock(m); return n; }
public:
  int basic() { std::scoped_lock lock(m); return n; }
  int choose(int x) {
    std::scoped_lock lock(m);
    switch (x) { case 1: return n; default: return 0; }
  }
  int checked(int x) { if (x < 0) return 0; std::lock_guard lock(m); return n + x; }
  int unique() { std::unique_lock lock(m); return n; }
  int copy() { int x; { std::scoped_lock lock(m); x = n; } return x + 1; }
  int twice() {
    { std::lock_guard lock(m); ++n; }
    { std::scoped_lock lock(m); return n; }
  }
  int helper() { std::scoped_lock lock(m); return read(); }
  int before() { int x = n; std::scoped_lock lock(m); return x; }
  int after() { { std::scoped_lock lock(m); ++n; } return n; }
  int unlocked() { return read(); }
  int indirect() { std::scoped_lock lock(m); return badHelper(); }
  int early() { std::unique_lock lock(m); lock.unlock(); return n; }
  int deferred() { std::unique_lock lock(m, std::defer_lock); return n; }
  int raw() { m.lock(); int x = n; m.unlock(); return x; }
  int lambda() { std::scoped_lock lock(m); return [this] { return n; }(); }
  int& reference() { std::scoped_lock lock(m); return n; }
  int pointer() { int* p; { std::scoped_lock lock(m); p = &n; } return *p; }
  void output(int*& out) { std::lock_guard lock(m); out = &n; }
  void thrown() { std::lock_guard lock(m); throw &n; }
  int localBorrow() { std::lock_guard lock(m); int& r = n; return r; }
  int nested() { std::scoped_lock lock(m); return basic(); }
  int separate() { { std::scoped_lock lock(m); ++n; } return basic(); }
  int callback(int (*f)()) { int x = f(); std::scoped_lock lock(m); return n + x; }
  int blocked(int (*f)()) { std::scoped_lock lock(m); return f(); }
  int handler() {
    try { std::scoped_lock lock(m); throw 1; }
    catch (...) { return n; }
  }
  int reacquire() {
    try { std::scoped_lock lock(m); throw 1; }
    catch (...) { std::scoped_lock lock(m); return n; }
  }
};

class Queue {
  std::mutex m;
  std::vector<int> items;
  std::string name;
public:
  void push(int x) { std::lock_guard lock(m); items.push_back(x); }
  int first() { int x; { std::unique_lock lock(m); x = items.front(); } return x; }
  int iterator() {
    std::vector<int>::iterator it;
    { std::scoped_lock lock(m); it = items.begin(); }
    return *it;
  }
  char view() {
    std::string_view s;
    { std::scoped_lock lock(m); s = name; }
    return s.front();
  }
};
