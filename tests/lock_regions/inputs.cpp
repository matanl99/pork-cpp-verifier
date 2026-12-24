#include <mutex>
#include <span>
#include <string_view>
#include <vector>

class Box {
  mutable std::mutex m;
  int n = 0;
  const int& ref() const { return n; }
  int& mut() { return n; }

public:
  int read() { std::lock_guard lock(m); return ref(); }
  void increment() { std::lock_guard lock(m); ++mut(); }
  int span(std::span<int> s) { std::lock_guard lock(m); return n + s[0]; }
  int spanConst(const std::span<int>& s) { std::lock_guard lock(m); return n + s[0]; }
  int viewRef(std::string_view& s) { std::lock_guard lock(m); return n + s.size(); }
  int spanRef(std::span<const int>& s) { std::lock_guard lock(m); return n + s.size(); }
  int ptr(const int* p) { std::lock_guard lock(m); return n + *p; }
  int vec(const std::vector<int>& v) { std::lock_guard lock(m); return n + v.size(); }
  int viewOut(std::span<const int>& s) {
    std::lock_guard lock(m);
    s = {&n, 1};
    return n;
  }
  void helperOut(std::span<const int>& s) {
    std::lock_guard lock(m);
    s = {&ref(), 1};
  }
  const int& escaped() const { std::lock_guard lock(m); return ref(); }
  int late(std::span<const int> s) {
    { std::lock_guard lock(m); s = {&ref(), 1}; }
    return s[0];
  }
  int lateMutable(std::span<int> s) {
    { std::lock_guard lock(m); int& r = mut(); s = {&r, 1}; }
    return s[0];
  }
  int unlocked() { return ref(); }
};

class ViewCopies {
  std::mutex m;
  int n = 0;

public:
  int copyView(std::span<int>& s) {
    std::lock_guard lock(m);
    auto a = s;
    return n + a.size();
  }
  int copyString(std::string_view& s) {
    std::lock_guard lock(m);
    auto a = s;
    return n + a.size();
  }
  int readView(std::span<const int>& s) {
    std::lock_guard lock(m);
    auto a = s;
    return n + a[0];
  }
  int readString(std::string_view& s) {
    std::lock_guard lock(m);
    auto a = s;
    return n + a[0];
  }
  int copyRef(std::span<const int>& s) {
    std::lock_guard lock(m);
    const auto& a = s;
    return n + a[0];
  }
  void rebindAlias(std::span<const int>& s) {
    std::lock_guard lock(m);
    auto& a = s;
    a = {&n, 1};
  }
  void rebindAfterCopy(std::span<const int>& s) {
    std::lock_guard lock(m);
    auto a = s;
    s = {&n, 1};
    n += a.size();
  }
};

using View = std::span<const int>;
int byValue(View s) { return s.size(); }
int byConstRef(const View& s) { return s.size(); }
void rebind(View& s, const int& x) { s = {&x, 1}; }

class ViewUses {
  std::mutex m;
  int n = 0;

public:
  int refBraces(View& s) {
    std::lock_guard lock(m);
    const View& a{s};
    return n + a.size();
  }
  int stringBraces(std::string_view& s) {
    std::lock_guard lock(m);
    const std::string_view& a{s};
    return n + a.size();
  }
  int forward(View& s) { std::lock_guard lock(m); return n + byValue(s); }
  int forwardRef(View& s) { std::lock_guard lock(m); return n + byConstRef(s); }
  int copyAssign(View& s) {
    std::lock_guard lock(m);
    View a;
    a = s;
    return n + a.size();
  }
  void escape(View& s) { std::lock_guard lock(m); rebind(s, n); }
  void escapeCopy(View& s) {
    std::lock_guard lock(m);
    auto a = s;
    a = {&n, 1};
    s = a;
  }
  void alias(View& s) {
    std::lock_guard lock(m);
    View& a{s};
    a = {&n, 1};
  }
};
