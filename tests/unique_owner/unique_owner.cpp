// Integration test: a hand-written unique owner of one int, through the
// whole chain (Stone, Bronze, Silver, Gold). Every function below is
// expected at the level named in its `// expect:` comment.
#include <pork/annotations.hpp>
#include <utility>

class UniqueInt {
 public:
  // expect: gold
  UniqueInt() : p_(nullptr) { PORK_POST(void, !has_value()); }
  // expect: gold
  explicit UniqueInt(int v) : p_(new int(v)) { PORK_POST(void, has_value() && value() == v); }
  // expect: silver
  ~UniqueInt() { delete p_; }
  UniqueInt(const UniqueInt&) = delete;
  UniqueInt& operator=(const UniqueInt&) = delete;
  // expect: silver
  UniqueInt(UniqueInt&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  // expect: gold
  UniqueInt& operator=(UniqueInt&& o) noexcept {
    PORK_POST(UniqueInt& r, &o == this || (!o.has_value() && has_value() == PORK_OLD(o.has_value()) &&
                                           (!has_value() || value() == PORK_OLD(o.has_value() ? o.value() : 0))));
    if (this != &o) {
      delete p_;
      p_ = std::exchange(o.p_, nullptr);
    }
    return *this;
  }

  // expect: silver
  bool has_value() const { return p_ != nullptr; }
  // expect: silver
  int value() const {
    PORK_PRE(has_value());
    const int v = *p_;
    return v;
  }
  // expect: silver
  void reset() {
    delete p_;
    p_ = nullptr;
  }
  // expect: silver
  const int& operator*() const {
    PORK_PRE(has_value());
    return *p_;
  }
  // expect: silver
  static UniqueInt make(int v) { return UniqueInt(v); }
  // expect: silver
  static int consume(UniqueInt u) { return u.value_or(0); }
  // expect: gold
  int value_or(int fallback) const {
    PORK_POST(int r, has_value() ? r == value() : r == fallback);
    if (p_ == nullptr) return fallback;
    const int v = *p_;
    return v;
  }

 private:
  int* p_;
};

// Clients: flow requirements and postconditions over construction, move
// construction, move assignment and the empty state.

// expect: gold
int stored(int x) {
  PORK_DEPENDS_RESULT(x);
  PORK_POST(int r, r == x);
  const UniqueInt u(x);
  return u.value_or(0);
}

// expect: gold
int moved(int x) {
  PORK_DEPENDS_RESULT(x);
  PORK_POST(int r, r == x);
  UniqueInt a(x);
  const UniqueInt b(std::move(a));
  return b.value_or(0);
}

// expect: gold
bool moved_from_is_empty(int x) {
  PORK_DEPENDS_RESULT(x);
  PORK_POST(bool r, r);
  UniqueInt a(x);
  const UniqueInt b(std::move(a));
  return !a.has_value() && b.value_or(0) == x;
}

// expect: gold
int assigned(int x, int y) {
  PORK_DEPENDS_RESULT(x);
  PORK_POST(int r, r == x);
  UniqueInt a(x);
  UniqueInt b(y);
  b = std::move(a);
  return b.value_or(0);
}

// expect: gold
bool empty_by_default() {
  PORK_DEPENDS_RESULT();
  PORK_POST(bool r, !r);
  const UniqueInt u;
  return u.has_value();
}

// expect: gold
bool reset_is_empty(int x) {
  PORK_DEPENDS_RESULT();
  PORK_POST(bool r, !r);
  UniqueInt a(x);
  a.reset();
  return a.has_value();
}

// expect: gold
int read_through_reference(int x) {
  PORK_DEPENDS_RESULT(x);
  PORK_POST(int r, r == x);
  const UniqueInt a(x);
  return *a;
}

// expect: gold
int made(int x) {
  PORK_DEPENDS_RESULT(x);
  PORK_POST(int r, r == x);
  const UniqueInt a = UniqueInt::make(x);
  return a.value_or(0);
}

// Bronze does not yet follow an owner moved into a parameter by value.
// expect: stone: not bronze: flow not computed: call of 'UniqueInt::consume'
int consumed(int x) {
  PORK_DEPENDS_RESULT(x);
  PORK_POST(int r, r == x);
  UniqueInt a(x);
  return UniqueInt::consume(std::move(a));
}

// Negative cases: these shall be rejected.

// expect: not-stone: loans
int reference_after_reset(int x) {
  UniqueInt a(x);
  const int& v = *a;
  a.reset();
  return v;
}

// expect: not-stone: loans
int read_after_move(int x) {
  UniqueInt a(x);
  const UniqueInt b(std::move(a));
  return a.value();
}

// Self-assignment through a reference is an alias in one call (Stone's
// aliasing rule); the guard in operator= is checked by its own Gold.
// expect: not-stone: 'a' is used in the same call as std::move(same)
int self_assigned(int x) {
  UniqueInt a(x);
  UniqueInt& same = a;
  a = std::move(same);
  return a.value_or(0);
}

// expect: stone: not bronze
int depends_on_the_other(int x, int y) {
  PORK_DEPENDS_RESULT(x);
  UniqueInt a(x);
  UniqueInt b(y);
  a = std::move(b);
  return a.value_or(0);
}
