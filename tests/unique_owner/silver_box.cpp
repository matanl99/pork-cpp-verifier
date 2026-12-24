#include <utility>
#include <pork/annotations.hpp>

template<class T>
class Box {
  T* p;
public:
  Box() : p(nullptr) {}
  explicit Box(T v) : p(new T(v)) {}
  Box(const Box&) = delete;
  Box& operator=(const Box&) = delete;
  ~Box() { delete p; }
  Box(Box&& o) noexcept : p(std::exchange(o.p, nullptr)) {}
  Box& operator=(Box&& o) noexcept {
    if (this != &o) {
      delete p;
      p = std::exchange(o.p, nullptr);
    }
    return *this;
  }
  explicit operator bool() const { return p != nullptr; }
  T read() const { PORK_PRE(p != nullptr); const T v = *p; return v; }
  void set(T v) { PORK_PRE(p != nullptr); *p = v; }
  void reset(T v) { T* next = new T(v); delete p; p = next; }
};

template class Box<int>;
int guarded(const Box<int>& a) { return a ? a.read() : 0; }
int emptyMove() {
  Box<int> a;
  Box<int> b(std::move(a));
  return guarded(b);
}
int assigned(int v) {
  Box<int> a(v);
  Box<int> b;
  b = std::move(a);
  b.set(3);
  return b.read();
}
int moved(int v) {
  Box<int> a(v);
  Box<int> b(std::move(a));
  return a.read();
}


template class Box<double>;
double readDouble() {
  PORK_POST(double r, r == 1.5);
  Box<double> a(1.5);
  return a.read();
}
int resetValue(int x) {
  PORK_POST(int r, r == x);
  Box<int> a;
  a.reset(x);
  return a.read();
}
int wrongValue() {
  PORK_POST(int r, r == 1);
  Box<int> a(1);
  a.reset(3);
  return a.read();
}
