#include <pork/annotations.hpp>
#include <utility>

class Owner {
 public:
  explicit Owner(int v) : p_(new int(v)) {}
  ~Owner() { delete p_; }
  Owner(const Owner&) = delete;
  Owner& operator=(const Owner&) = delete;
  Owner(Owner&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  Owner& operator=(Owner&&) = delete;
  int value_or(int fallback) const {
    if (p_ == nullptr) return fallback;
    const int v = *p_;
    return v;
  }

 private:
  int* p_;
};

// Silver and Gold without the requirement; the requirement holds.
int stored(int x) {
  PORK_DEPENDS_RESULT(x);
  const Owner u(x);
  return u.value_or(0);
}

int moved(int x) {
  PORK_DEPENDS_RESULT(x);
  Owner a(x);
  const Owner b(std::move(a));
  return b.value_or(0);
}
int wrong(int x, int y) {
  PORK_DEPENDS_RESULT(x);
  Owner a(y);
  const Owner b(std::move(a));
  return b.value_or(0);
}
int wrong_fallback(int x, int y) {
  PORK_DEPENDS_RESULT(x);
  Owner a(x);
  const Owner b(std::move(a));
  return a.value_or(y);
}
