class Box {
  int* ptr = nullptr;
public:
  Box() {}
  Box(const Box&) = delete;
  Box& operator=(const Box&) = delete;
  Box(Box&&) = delete;
  Box& operator=(Box&&) = delete;
  void clear() noexcept { delete ptr; ptr = nullptr; }
  void allocate(int x) { clear(); ptr = new int(x); }
  ~Box() { clear(); }
};
void repeat() {
  Box x;
  x.clear();
  x.allocate(2);
  x.allocate(3);
  x.clear();
  x.clear();
}
class Overwrite {
  int* ptr = nullptr;
public:
  Overwrite() {}
  Overwrite(const Overwrite&) = delete;
  Overwrite& operator=(const Overwrite&) = delete;
  Overwrite(Overwrite&&) = delete;
  Overwrite& operator=(Overwrite&&) = delete;
  void clear() noexcept { delete ptr; ptr = nullptr; }
  void allocate(int x) { ptr = new int(x); }
  ~Overwrite() { clear(); }
};
class Leak {
  int* ptr = nullptr;
public:
  Leak() {}
  Leak(const Leak&) = delete;
  Leak& operator=(const Leak&) = delete;
  Leak(Leak&&) = delete;
  Leak& operator=(Leak&&) = delete;
  void clear() noexcept { delete ptr; ptr = nullptr; }
  void allocate(int x) { clear(); ptr = new int(x); }
  ~Leak() { }
};
void overwrite() { Overwrite x; x.allocate(3); }
void leaks() { Leak x; x.allocate(3); }
