#pragma once
#include <utility>
struct Point {
  int x, y;
};
template <class T> class UniquePtr {
  T *p;

public:
  UniquePtr() : p(nullptr) {}
  explicit UniquePtr(T v) : p(new T(v)) {}
  ~UniquePtr() { delete p; }
  UniquePtr(const UniquePtr &) = delete;
  UniquePtr &operator=(const UniquePtr &) = delete;
  UniquePtr(UniquePtr &&o) noexcept : p(std::exchange(o.p, nullptr)) {}
  T read() const {
    const T v = *p;
    return v;
  }
};
using Owner = UniquePtr<Point>;
int by_ref(const Owner &a);
int consume(Owner a);
Owner make_point(int x);
Owner make_empty();
