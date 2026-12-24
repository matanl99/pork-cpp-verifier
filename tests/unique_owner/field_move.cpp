// The second transfer must not overwrite the first one's summary.
#include <utility>

class Pair {
  int* a;
  int* b;
public:
  Pair() : a(new int(1)), b(new int(2)) {}
  explicit Pair(int v) : a(nullptr), b(new int(v)) {}
  ~Pair() { delete a; delete b; }
  Pair& operator=(Pair&& o) noexcept {
    if (this != &o) {
      delete a;
      a = std::exchange(o.a, nullptr);
      delete b;
      b = std::exchange(o.b, nullptr);
    }
    return *this;
  }
  int left() const { return *a; }
  int right() const { return *b; }
};

int full() { Pair a, b; a = std::move(b); return a.left() + a.right(); }
int firstSource() { Pair a, b; a = std::move(b); return b.left(); }
int secondSource() { Pair a, b; a = std::move(b); return b.right(); }
int firstEmpty() { Pair a, b(2); a = std::move(b); return a.left(); }
int secondFull() { Pair a, b(2); a = std::move(b); return a.right(); }
int samePair() { Pair a; a = std::move(a); return a.right(); }

class Cross {
  int* a;
  int* b;
public:
  Cross() : a(new int(1)), b(new int(2)) {}
  ~Cross() { delete a; delete b; }
  Cross& operator=(Cross&& o) noexcept {
    if (this != &o) {
      delete a;
      a = std::exchange(o.b, nullptr);
      delete b;
      b = std::exchange(o.a, nullptr);
    }
    return *this;
  }
};
