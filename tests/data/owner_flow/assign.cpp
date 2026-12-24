#include <pork/annotations.hpp>
#include <utility>

class Owner {
 public:
  explicit Owner(int v) : p_(new int(v)) {}
  ~Owner() { delete p_; }
  Owner(const Owner&) = delete;
  Owner& operator=(const Owner&) = delete;
  Owner(Owner&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  Owner& operator=(Owner&& o) noexcept {
    if (this != &o) {
      delete p_;
      p_ = std::exchange(o.p_, nullptr);
    }
    return *this;
  }
  bool has_value() const { return p_ != nullptr; }
  int value() const { PORK_PRE(has_value()); const int x = *p_; return x; }
  int value_or(int fallback) const {
    if (p_ == nullptr) return fallback;
    const int v = *p_;
    return v;
  }

 private:
  int* p_;
};

int assigned(int x, int y) {
  PORK_DEPENDS_RESULT(x);
  PORK_POST(int r, r == x);
  Owner a(x);
  Owner b(y);
  b = std::move(a);
  return b.value_or(0);
}
int self(int x) {
  PORK_DEPENDS_RESULT(x);
  PORK_POST(int r, r == x);
  Owner a(x);
  a = std::move(a);
  return a.value_or(0);
}
int expired(int x) {
  Owner a(x);
  Owner b(0);
  b = std::move(a);
  return a.value();
}
int emptied(int x) {
  PORK_POST(int r, r == -1);
  Owner a(x);
  Owner b(0);
  b = std::move(a);
  return a.value_or(-1);
}
int through_alias(int x) {
  Owner a(x);
  Owner& same = a;
  a = std::move(same);
  return a.value_or(0);
}
int empty_self(int x) {
  Owner a(x);
  Owner b(std::move(a));
  a = std::move(a);
  return a.value();
}
int wrong_source(int x, int y) {
  PORK_DEPENDS_RESULT(x);
  Owner a(x);
  Owner b(y);
  a = std::move(b);
  return a.value_or(0);
}
