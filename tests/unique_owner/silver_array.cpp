#include <pork/annotations.hpp>
#include <cstddef>
#include <utility>
using std::size_t;

class Array {
  int* p;
  size_t len;
public:
  Array() : p(nullptr), len(0) {}
  explicit Array(size_t n) : p(nullptr), len(n) { p = new int[len]{}; }
  Array(const Array&) = delete;
  Array& operator=(const Array&) = delete;
  Array(Array&& o) noexcept : p(nullptr), len(0) {
    len = std::exchange(o.len, 0);
    p = std::exchange(o.p, nullptr);
  }
  Array& operator=(Array&& o) noexcept {
    if (&o == this) return *this;
    delete[] p;
    len = std::exchange(o.len, 0);
    p = std::exchange(o.p, nullptr);
    return *this;
  }
  ~Array() { if (p) delete[] p; }
  void resize(size_t n) {
    const size_t count = n;
    int* next = new int[count]{};
    delete[] p;
    len = n;
    p = next;
  }
  void swap(Array& o) { std::swap(p, o.p); std::swap(len, o.len); }
  void clear() { delete[] p; p = nullptr; len = 0; }
  size_t size() const { return len; }
  int& at(size_t i) { PORK_PRE(i < len); return p[i]; }
};

int last() { Array a(2); return a.at(1); }
int end() { Array a(2); return a.at(2); }
void empty() { Array a; }
void zero() { Array a(0); }
class Late {
  int* p;
  size_t len;
public:
  explicit Late(size_t n) : p(new int[n]{}), len(0) { len = n; }
  Late(const Late&) = delete;
  Late& operator=(const Late&) = delete;
  ~Late() { if (!p) return; delete[] p; }
  int read(size_t i) const { PORK_PRE(i < len); return p[i]; }
};
int lateLast() { Late a(2); return a.read(1); }
int lateEnd() { Late a(2); return a.read(2); }

size_t cleared() {
  PORK_POST(size_t r, r == 0);
  Array a(2);
  a.clear();
  a.clear();
  return a.size();
}
size_t wrongClear() {
  PORK_POST(size_t r, r == 2);
  Array a(2);
  a.clear();
  return a.size();
}

int replaced() {
  PORK_POST(int r, r == 0);
  Array a(2);
  a.at(0) = 9;
  a.resize(1);
  return a.at(0);
}
int resizedEnd() { Array a(2); a.resize(1); return a.at(1); }
int grown() { Array a; a.resize(3); return a.at(2); }

int swapped() {
  PORK_POST(int r, r == 7);
  Array a(2);
  Array b(1);
  a.at(1) = 7;
  a.swap(b);
  return b.at(1);
}
int swappedEnd() { Array a(2); Array b(1); a.swap(b); return a.at(1); }
int selfSwap() { Array a(1); a.swap(a); return a.at(0); }

int constructed() {
  PORK_POST(int r, r == 9);
  Array a(2);
  a.at(1) = 9;
  Array b(std::move(a));
  return b.at(1);
}
int assigned() {
  PORK_POST(int r, r == 7);
  Array a(2);
  a.at(1) = 7;
  Array b(1);
  b = std::move(a);
  return b.at(1);
}
int assignedEnd() { Array a(1); Array b(2); b = std::move(a); return b.at(1); }

struct SwapMove {
private:
  int* p;
  std::size_t n;
public:
  explicit SwapMove(std::size_t k) : p(new int[k]{}), n(k) {}
  SwapMove(const SwapMove&) = delete;
  SwapMove& operator=(const SwapMove&) = delete;
  ~SwapMove() { delete[] p; }
  SwapMove& operator=(SwapMove&& o) noexcept {
    std::swap(n, o.n);
    std::swap(p, o.p);
    return *this;
  }
  int& at(std::size_t i) { PORK_PRE(i < n); return p[i]; }
};
int oldTarget() {
  PORK_POST(int r, r == 11);
  SwapMove a(1);
  SwapMove b(2);
  b.at(1) = 11;
  b = std::move(a);
  return a.at(1);
}
int shortTarget() { SwapMove a(1); SwapMove b(2); b = std::move(a); return b.at(1); }

int selfMove() {
  PORK_POST(int r, r == 13);
  Array a(2);
  a.at(1) = 13;
  a = std::move(a);
  return a.at(1);
}
int selfMoveSwap() {
  PORK_POST(int r, r == 17);
  SwapMove a(1);
  a.at(0) = 17;
  a = std::move(a);
  return a.at(0);
}
int selfMoveEnd() { Array a(1); a = std::move(a); return a.at(1); }

class Bounded {
  int* p;
  size_t len;
public:
  explicit Bounded(size_t n) : p(new int[n]{}), len(n) { PORK_PRE(n <= 8); }
  Bounded(const Bounded&) = delete;
  Bounded& operator=(const Bounded&) = delete;
  ~Bounded() { delete[] p; }
  void resize(size_t n) {
    PORK_PRE(n < 9);
    int* next = new int[n]{};
    delete[] p;
    p = next;
    len = n;
  }
  int read(size_t i) const { PORK_PRE(i < len); return p[i]; }
};
int boundary() { Bounded a(0); a.resize(8); return a.read(7); }
int overConstructor() { Bounded a(9); return a.read(0); }
int overResize() { Bounded a(1); a.resize(9); return a.read(0); }

class Drain {
  int* p;
  size_t len;
public:
  explicit Drain(size_t n) : p(new int[n]{}), len(n) {}
  Drain(const Drain&) = delete;
  Drain& operator=(const Drain&) = delete;
  ~Drain() { delete[] p; }
  Drain& operator=(Drain&& o) noexcept {
    delete[] p;
    if (this == &o) {
      p = nullptr;
      len = 0;
    } else {
      p = std::exchange(o.p, nullptr);
      len = std::exchange(o.len, 0);
    }
    return *this;
  }
  size_t size() const { return len; }
  int& at(size_t i) { PORK_PRE(i < len); return p[i]; }
};
size_t drained() {
  PORK_POST(size_t r, r == 0);
  Drain a(2);
  a = std::move(a);
  return a.size();
}
size_t wrongDrain() {
  PORK_POST(size_t r, r == 2);
  Drain a(2);
  a = std::move(a);
  return a.size();
}
int readDrained() { Drain a(1); a = std::move(a); return a.at(0); }
int staleDrain() { Drain a(1); int& r = a.at(0); a = std::move(a); return r; }
