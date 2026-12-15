// pork-args: --silver
//
// SLV-147: std::inplace_vector<T, N> has the sequence model of std::vector
// with room for N elements. Past N it throws std::bad_alloc (or breaks the
// precondition of unchecked_push_back), which is a finding.
// std: c++26
// std-trust: builtin
#include <inplace_vector>
#include <vector>

using Row = std::inplace_vector<int, 4>;
using Wide = std::inplace_vector<int, 64>;

struct Point {
  int x;
  int y;
};

// rules: SLV-147
// expect: silver: assuming
int first_or_zero(const Row& v) { return v.empty() ? 0 : v[0]; }

// rules: SLV-147
// expect: silver: assuming
void add_if_room(Row& v, int x) {
  if (v.size() < v.capacity()) v.push_back(x);
}

// rules: SLV-147
// expect: silver: assuming
int local_pair() {
  Row v;
  v.push_back(1);
  v.emplace_back(2);
  return v[0] + v[1];
}

// rules: SLV-147
// expect: silver: assuming
int full_list() {
  Row v{1, 2, 3, 4};
  return v.back();
}

// rules: SLV-147
// expect: silver: assuming
int first_x(const std::inplace_vector<Point, 3>& v) { return v.empty() ? 0 : v.front().x % 10; }

// rules: SLV-147
// expect: silver: assuming
void fill_up(Row& v) { v.resize(4); }

// rules: SLV-147
// expect: silver: assuming
int room() { return static_cast<int>(Row::capacity()); }

// rules: SLV-147
// expect: silver: assuming
void copy_small(Row& v, const std::inplace_vector<int, 3>& src) { v.assign(src.begin(), src.end()); }

// rules: SLV-147
// expect: silver: assuming
void take_while_room(Row& v, const std::vector<int>& src) {
  for (int x : src)
    if (v.size() < v.capacity()) v.push_back(x);
}

// A capacity above --vector-bound: the input is bounded as for std::vector.
// rules: SLV-147
// expect: silver: assuming std::inplace_vector size <= 16
int wide_first(const Wide& v) { return v.empty() ? 0 : v[0]; }

// rules: SLV-147
// expect: stone: not silver: precondition of 'std::inplace_vector::operator[]': index < size()
int first(const Row& v) { return v[0]; }

// rules: SLV-147
// expect: stone: not silver: std::inplace_vector::push_back throws std::bad_alloc: size() == capacity()
void add(Row& v, int x) { v.push_back(x); }

// rules: SLV-147
// expect: stone: not silver: precondition of 'std::inplace_vector::unchecked_push_back': size() < capacity()
void add_unchecked(Row& v, int x) { v.unchecked_push_back(x); }

// rules: SLV-147
// expect: stone: not silver: std::inplace_vector::emplace_back throws std::bad_alloc: size() == capacity()
void add_default(Row& v) { v.emplace_back(); }

// rules: SLV-147
// expect: stone: not silver: std::inplace_vector::push_back throws std::bad_alloc: size() == capacity()
int five() {
  Row v;
  for (int i = 0; i < 5; ++i) v.push_back(i);
  return v[0];
}

// rules: SLV-147
// expect: stone: not silver: std::inplace_vector of 5 elements throws std::bad_alloc: more than 4
int long_list() {
  Row v{1, 2, 3, 4, 5};
  return v[0];
}

// rules: SLV-147
// expect: stone: not silver: std::inplace_vector::resize throws std::bad_alloc: n > capacity()
void grow(Row& v) { v.resize(5); }

// rules: SLV-147
// expect: stone: not silver: std::inplace_vector::reserve throws std::bad_alloc: n > capacity()
void reserve_more(Row& v) { v.reserve(5); }

// rules: SLV-147
// expect: stone: not silver: std::inplace_vector::inplace_vector throws std::bad_alloc: n > capacity()
Row five_ones() { return Row(5, 1); }

// rules: SLV-147
// expect: stone: not silver: std::inplace_vector::assign throws std::bad_alloc: n > capacity()
void five_twos(Row& v) { v.assign(5, 2); }

// rules: SLV-147
// expect: stone: not silver: std::inplace_vector::insert throws std::bad_alloc: more than capacity() elements
void insert_front(Row& v, int x) { v.insert(v.begin(), x); }

// rules: SLV-147
// expect: stone: not silver: std::inplace_vector::assign throws std::bad_alloc: more than capacity() elements
void copy_any(Row& v, const std::vector<int>& src) { v.assign(src.begin(), src.end()); }

// rules: SLV-147
// expect: stone: not silver: std::inplace_vector::inplace_vector throws std::bad_alloc: more than capacity() elements
Row from_any(const std::vector<int>& src) { return Row(src.begin(), src.end()); }
