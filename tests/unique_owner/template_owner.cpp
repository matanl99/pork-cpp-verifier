#include <utility>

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
  T read() const { const T v = *p; return v; }
  void set(T v) { *p = v; }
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

// Instantiating Box<int> cannot supply the missing methods of Box<long>.
long partial(long v) { Box<long> a(v); return a.read(); }

template<class T>
class Escape {
  T* p;
public:
  Escape() : p(new T(1)) {}
  Escape(const Escape&) = delete;
  Escape& operator=(const Escape&) = delete;
  ~Escape() { delete p; }
  T* get() const { return p; }
};
int* escaping() { Escape<int> a; return a.get(); }

template<class T>
class Lazy {
  T* p;
public:
  Lazy() : p(nullptr) {}
  Lazy(const Lazy&) = delete;
  Lazy& operator=(const Lazy&) = delete;
  ~Lazy() { delete p; }
  void clear(T* q = nullptr) { delete p; p = nullptr; }
};
template class Lazy<int>;
void defaults() { Lazy<int> a; a.clear(); }

template<class T>
class Static {
  T* p;
  static inline T* saved = nullptr;
public:
  Static() : p(nullptr) {}
  Static(const Static&) = delete;
  Static& operator=(const Static&) = delete;
  ~Static() { delete p; }
};
void statics() { Static<int> a; }

struct Point { int x, y; };
template class Box<Point>;
int pointCopy() {
  Box<Point> a(Point{1, 2});
  const Point v = a.read();
  a.set(Point{3, 4});
  a.reset(Point{5, 6});
  return v.x;
}
int emptyPoint() { Box<Point> a; return a.read().x; }

struct Custom {
  int x;
  Custom(int v) : x(v) {}
  Custom(const Custom& o) : x(o.x) {}
};
template class Box<Custom>;
int customCopy() { Box<Custom> a(Custom(1)); return a.read().x; }
