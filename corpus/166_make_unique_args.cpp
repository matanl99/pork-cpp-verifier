// std::make_unique<T>(x) i ett uttryck (STN-25): argumentet läses, utom när
// T:s konstruktor kan skriva det.

#include <memory>
#include <utility>
#include <vector>

struct Agg {
  std::unique_ptr<int> value;
};

struct Taker {
  int n;
  // rules: STN-25
  // expect: stone
  explicit Taker(int& r) : n(r) { r = 0; }
};

struct Reader {
  int n;
  // rules: STN-25
  // expect: stone
  explicit Reader(const int& r) : n(r) {}
};

// rules: STN-25
// expect: stone: assuming
int in_aggregate(int v) {
  Agg s{std::make_unique<int>(v)};
  return *s.value;
}

// rules: STN-25
// expect: stone: assuming
int in_push_back(int x) {
  std::vector<std::unique_ptr<int>> v;
  v.push_back(std::make_unique<int>(x));
  return static_cast<int>(v.size());
}

// rules: STN-25
// expect: stone: assuming
int with_reader(int x) { return std::make_unique<Reader>(x)->n + x; }

// rules: STN-25
// expect: not-stone: side effect inside expression: call to 'std::make_unique<Taker, int &>' modifies its arguments
int with_taker(int x) { return std::make_unique<Taker>(x)->n + x; }
