// The library: add, drain and send_first are Stone, remember is not.
#include "tally.hpp"

#include <array>
#include <sstream>
#include <stdexcept>

namespace tally {

int add(int a, int b) { return a / 2 + b / 2; }

int drain(std::vector<int>& v, const int& keep) {
  v.clear();
  return keep;
}

int send_first(Sink& s, const std::vector<int>& v) {
  if (v.empty()) return 0;
  int first = v[0];
  s.put(first);
  return first;
}

int first_of(int a, int b) {
  (void)b;
  return a;
}

void split(int x, int& hi, int& lo) {
  hi = x / 100;
  lo = x % 100;
}

int read_at(const int* p) { return *p; }

// Uses std inside only: a program that does not trust std cannot rely on it.
int sum_to(int n) {
  std::array<int, 4> parts{1, 2, 3, 4};
  return n > 0 && n < 100 ? n + parts[0] : parts[1];
}

// STN-191: the last step reaches exactly one past the end.
int alternating() {
  const int a[4] = {1, 2, 3, 4};
  int sum = 0;
  for (const int* p = a; p < a + 4; p += 2) sum += *p;
  return sum;
}

int apply(Op op, int x) {
  int r = op(x);
  return r;
}
int halve(int x) { return x / 2; }
int checked(int x) {
  if (x < 0) throw std::invalid_argument("negative");
  return x;
}

Box::Box(const std::vector<int>& x) : v(x) {}
int Box::first() const { return v.empty() ? 0 : v[0]; }

namespace {
struct Shape {
  virtual ~Shape() = default;
  virtual int area() const = 0;
};
struct Square : Shape {
  int side = 3;
  int area() const override { return side * side; }
};
}  // namespace

int square_area() {
  const Square q;
  const Shape& s = q;
  return s.area();
}

// A local string stream: its assumption comes from pork's own rule
// (STN-171), not from a trust list, so every run accepts it.
int first_number(const std::string& text) {
  std::istringstream in(text);
  int x = 0;
  in >> x;
  return x;
}

Feeder::Feeder(Sink& s) : sink_(s) {}
void Feeder::feed(int x) { sink_.put(x); }
Starter::Starter(Sink& s) : sink_(s) { s.put(0); }
void Starter::feed(int x) { sink_.put(x); }

static const int* kept = nullptr;
int remember(const int& x) {
  kept = &x;
  return x;
}

}  // namespace tally
