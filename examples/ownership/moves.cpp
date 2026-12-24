#include <utility>
class Box {
  int* ptr = nullptr;
public:
  Box() {}
  Box(const Box&) = delete;
  Box& operator=(const Box&) = delete;
  Box(Box&& other) noexcept : ptr(other.ptr) { other.ptr = nullptr; }
  Box& operator=(Box&& other) noexcept {
    if (this != &other) {
      clear();
      ptr = other.ptr;
      other.ptr = nullptr;
    }
    return *this;
  }
  void clear() noexcept { delete ptr; ptr = nullptr; }
  void allocate(int x) { clear(); ptr = new int(x); }
  const int& value() const { return *ptr; }
  ~Box() { clear(); }
};
void filled() {
  Box x;
  x.allocate(2);
  Box y;
  y.allocate(3);
  y = std::move(x);
}
void self() {
  Box x;
  x.allocate(2);
  x = std::move(x);
}
void construct() {
  Box x;
  x.allocate(1);
  Box y(std::move(x));
}
int moved_from() {
  Box x;
  x.allocate(1);
  Box y(std::move(x));
  return x.value();
}
int borrowed() {
  Box x;
  x.allocate(1);
  const int& r = x.value();
  Box y(std::move(x));
  return r;
}
class Lost {
  int* ptr = nullptr;
public:
  Lost() {}
  Lost(const Lost&) = delete;
  Lost& operator=(const Lost&) = delete;
  Lost(Lost&& other) noexcept : ptr(other.ptr) { other.ptr = nullptr; }
  Lost& operator=(Lost&& other) noexcept {
    if (this != &other) {

      ptr = other.ptr;
      other.ptr = nullptr;
    }
    return *this;
  }
  void clear() noexcept { delete ptr; ptr = nullptr; }
  void allocate(int x) { clear(); ptr = new int(x); }
  const int& value() const { return *ptr; }
  ~Lost() { clear(); }
};
class Shared {
  int* ptr = nullptr;
public:
  Shared() {}
  Shared(const Shared&) = delete;
  Shared& operator=(const Shared&) = delete;
  Shared(Shared&& other) noexcept : ptr(other.ptr) { other.ptr = nullptr; }
  Shared& operator=(Shared&& other) noexcept {
    if (this != &other) {
      clear();
      ptr = other.ptr;

    }
    return *this;
  }
  void clear() noexcept { delete ptr; ptr = nullptr; }
  void allocate(int x) { clear(); ptr = new int(x); }
  const int& value() const { return *ptr; }
  ~Shared() { clear(); }
};
void lost() { Lost x; }
void shared() { Shared x; }
int target() {
  Box x;
  x.allocate(2);
  Box y;
  y.allocate(3);
  y = std::move(x);
  return y.value();
}
int source() {
  Box x;
  x.allocate(2);
  Box y;
  y = std::move(x);
  return x.value();
}
void from_empty() {
  Box x;
  Box y(std::move(x));
}
void assign_empty() {
  Box x;
  Box y;
  y.allocate(3);
  y = std::move(x);
}
int read_empty_assignment() {
  Box x;
  Box y;
  y.allocate(3);
  y = std::move(x);
  return y.value();
}
void repeat_constructor() {
  Box x;
  x.allocate(2);
  Box y(std::move(x));
  Box z(std::move(x));
}
void repeat_assignment() {
  Box x;
  x.allocate(2);
  Box y;
  y = std::move(x);
  Box z;
  z = std::move(x);
}
int read_empty_constructor() {
  Box x;
  Box y(std::move(x));
  return y.value();
}
