class Box {
  int* ptr = nullptr;
public:
  Box() {}
  Box(const Box& other) {
    if (other.ptr) allocate(*other.ptr);
  }
  Box& operator=(const Box& other) {
    if (this != &other) {
      clear();
      if (other.ptr) allocate(*other.ptr);
    }
    return *this;
  }
  Box(Box&&) = delete;
  Box& operator=(Box&&) = delete;
  void clear() noexcept { delete ptr; ptr = nullptr; }
  void allocate(int x) { clear(); ptr = new int(x); }
  const int& value() const { return *ptr; }
  ~Box() { clear(); }
};
void copy_empty() {
  Box x;
  Box y(x);
  y = x;
}
int independent() {
  Box x;
  x.allocate(2);
  Box y(x);
  y.clear();
  return x.value();
}
void assign() {
  Box x;
  x.allocate(1);
  Box y;
  y.allocate(2);
  y = x;
}
int self_copy() {
  Box x;
  x.allocate(2);
  x = x;
  return x.value();
}
class Shallow {
  int* ptr = nullptr;
public:
  Shallow() {}
  Shallow(const Shallow&) = default;
  Shallow& operator=(const Shallow& other) {
    if (this != &other) {
      clear();
      if (other.ptr) allocate(*other.ptr);
    }
    return *this;
  }
  Shallow(Shallow&&) = delete;
  Shallow& operator=(Shallow&&) = delete;
  void clear() noexcept { delete ptr; ptr = nullptr; }
  void allocate(int x) { clear(); ptr = new int(x); }
  const int& value() const { return *ptr; }
  ~Shallow() { clear(); }
};
class Unsafe {
  int* ptr = nullptr;
public:
  Unsafe() {}
  Unsafe(const Unsafe& other) {
    if (other.ptr) allocate(*other.ptr);
  }
  Unsafe& operator=(const Unsafe& other) {
    if (this != &other) {
      delete ptr;
      if (other.ptr) allocate(*other.ptr);
    }
    return *this;
  }
  Unsafe(Unsafe&&) = delete;
  Unsafe& operator=(Unsafe&&) = delete;
  void clear() noexcept { delete ptr; ptr = nullptr; }
  void allocate(int x) { clear(); ptr = new int(x); }
  const int& value() const { return *ptr; }
  ~Unsafe() { clear(); }
};
void shallow() { Shallow x; Shallow y(x); }
void unsafe_copy() { Unsafe x; Unsafe y; y = x; }
int copy_empty_read() {
  Box x;
  Box y(x);
  return y.value();
}
int assign_empty_read() {
  Box x;
  Box y;
  y.allocate(2);
  y = x;
  return y.value();
}
int copy_read() {
  Box x;
  x.allocate(1);
  Box y(x);
  x.clear();
  return y.value();
}
int assign_read() {
  Box x;
  x.allocate(1);
  Box y;
  y = x;
  x.clear();
  return y.value();
}
int maybe_copy(bool fill) {
  Box x;
  if (fill) x.allocate(1);
  Box y(x);
  return y.value();
}
int maybe_assign(bool fill) {
  Box x;
  if (fill) x.allocate(1);
  Box y;
  y.allocate(2);
  y = x;
  return y.value();
}
int copy_handler() {
  Box x;
  x.allocate(2);
  Box y;
  try { y = x; } catch (...) { return y.value(); }
  return 0;
}
int after_handler() {
  Box x;
  x.allocate(2);
  Box y;
  try { y = x; } catch (...) {}
  return y.value();
}
int empty_self() {
  Box x;
  x = x;
  return x.value();
}
