#include <array>
#include <vector>
struct Point {
  int x;
  int y;
  int sum() const { return (x & 15) + (y & 15); }
  void shift(int d) {
    x = (x & 7) + (d & 7);
    y = (y & 7) + (d & 7);
  }
};
struct Box {
  Point lo;
  Point hi;
  int width() const { return (hi.x & 7) - (lo.x & 7); }
};
int by_value(Point p) { return 100 / (p.sum() - 3); }
int by_ref(const Box& b) { return 7 / (b.width() - 1); }
int mutate(Point p) {
  p.shift(2);
  return 9 / (p.x - 5);
}
int returned(int a) {
  Point p{a, 1};
  Point q = p;
  q.shift(1);
  return 4 / (q.sum() - 9);
}
int vec_index(const std::vector<int>& v, unsigned i) {
  if (i > v.size()) return 0;
  return v[i];
}
int vec_sum(const std::vector<int>& v) {
  int s = 0;
  for (int x : v) s += x & 3;
  return 8 / (s - 2);
}
int vec_push(unsigned n) {
  std::vector<int> v;
  for (unsigned i = 0; i < (n & 3u); ++i) v.push_back(int(i));
  return 6 / (int(v.size()) - 3);
}
int vec_back(const std::vector<int>& v) { return v.back(); }
struct Stack {
  std::vector<int> items;
  int top() const { return items[items.size() - 1]; }
};
int stack_top(const Stack& s) { return s.top(); }
int arr_member(const std::array<int, 3>& a, unsigned i) { return a[i % 4u]; }
int safe_struct(Point p) { return (p.x & 7) + (p.y & 7); }
