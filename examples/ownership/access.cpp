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
  const int& value() const { return *ptr; }
  ~Box() { clear(); }
};
int read_before() {
  Box x;
  x.allocate(2);
  const int& r = x.value();
  int result = r;
  x.clear();
  return result;
}
int empty() {
  Box x;
  return x.value();
}
int emptied() {
  Box x;
  x.allocate(2);
  x.clear();
  return x.value();
}
int old() {
  Box x;
  x.allocate(2);
  const int& r = x.value();
  x.clear();
  return r;
}
int replaced() {
  Box x;
  x.allocate(2);
  const int& r = x.value();
  x.allocate(3);
  return r;
}
const int& escaped() {
  Box x;
  x.allocate(2);
  return x.value();
}
int after_failure() {
  Box x;
  x.allocate(2);
  try {
    x.allocate(3);
  } catch (...) {
    return x.value();
  }
  return 0;
}
