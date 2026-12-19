// STN-195: std::inplace_vector<T, N> (C++26) is a trusted value type and an
// owner in the loan model, with the rules of std::vector. Its elements live
// inside the object, so a swap or a move does not carry them to the other
// object; both are changes, so no loan follows them.
// std: c++26
// std-trust: builtin
#include <algorithm>
#include <inplace_vector>
#include <memory>
#include <span>
#include <string>
#include <string_view>

using Row = std::inplace_vector<int, 8>;

struct Box {
  Row items;
  int n = 0;
};

// rules: STN-195
// expect: stone: assuming
int sum(const Row& v) {
  int s = 0;
  for (int x : v) s += x;
  return s;
}

// rules: STN-195
// expect: stone: assuming
int first(const Row& v) { return v.empty() ? 0 : v[0]; }

// rules: STN-195
// expect: stone: assuming
void add(Row& v, int x) {
  if (v.size() < v.capacity()) v.push_back(x);
}

// rules: STN-195
// expect: stone: assuming
Row make() {
  Row v;
  v.push_back(1);
  v.push_back(2);
  return v;
}

// rules: STN-195
// expect: stone: assuming
void fill(Box& b) {
  b.items.clear();
  for (int i = 0; i < 4; ++i) b.items.push_back(i);
  b.n = static_cast<int>(b.items.size());
}

// A change of another field leaves the loan of an element alone.
// rules: STN-195
// expect: stone: assuming
int other_field(Box& b) {
  if (b.items.empty()) return 0;
  int& r = b.items[0];
  b.n = 3;
  return r;
}

// rules: STN-195
// expect: stone: assuming
int rows(const std::inplace_vector<Row, 4>& m) {
  int s = 0;
  for (const Row& row : m)
    for (int x : row) s += x;
  return s;
}

// rules: STN-195
// expect: stone: assuming
void tidy(Row& v) {
  std::sort(v.begin(), v.end());
  v.erase(std::remove(v.begin(), v.end(), 0), v.end());
}

// rules: STN-195
// expect: stone: assuming
int copy_survives(Row& v) {
  Row w = v;
  v.clear();
  return w.empty() ? 0 : w[0];
}

// rules: STN-195
// expect: stone: assuming
int view_of_param(const std::string& s) {
  std::inplace_vector<std::string_view, 4> v;
  v.push_back(s);
  return static_cast<int>(v[0].size());
}

// rules: STN-195
// expect: stone: assuming
int owners(const std::inplace_vector<std::unique_ptr<int>, 4>& v) {
  int s = 0;
  for (const auto& p : v)
    if (p) s += *p;
  return s;
}

// insert and emplace at a position have the summaries of std::vector.
// rules: STN-195
// expect: stone: assuming
void insert_at(Row& v, int x) {
  if (v.size() + 2 <= v.capacity()) {
    v.insert(v.begin(), x);
    v.emplace(v.end(), x);
  }
}

// rules: STN-195
// expect: not-stone: loans: changes 'v' while 'r' borrows
int after_pop(Row& v) {
  if (v.empty()) return 0;
  int& r = v.back();
  v.pop_back();
  return r;
}

// rules: STN-195
// expect: not-stone: loans: changes 'v' while 'it' borrows
int after_erase(Row& v) {
  if (v.size() < 2) return 0;
  auto it = v.begin() + 1;
  v.erase(v.begin());
  return *it;
}

// push_back moves nothing in an inplace_vector, but the model stays as
// cautious as for std::vector.
// rules: STN-195
// expect: not-stone: loans: changes 'v' while 'r' borrows
int after_push(Row& v) {
  if (v.empty() || v.size() == v.capacity()) return 0;
  int& r = v[0];
  v.push_back(1);
  return r;
}

// The elements stay in a: after the swap s would see a's storage, which
// ends with the block.
// rules: STN-195
// expect: not-stone: loans: changes 'a' while 's' borrows
int after_swap(Row& b) {
  std::span<int> s;
  {
    Row a{1, 2};
    s = a;
    a.swap(b);
  }
  return s.empty() ? 0 : s[0];
}

// rules: STN-195
// expect: not-stone: loans: changes 'a' while 's' borrows
int after_move(Row& b) {
  std::span<int> s;
  {
    Row a{1, 2};
    s = a;
    b = std::move(a);
  }
  return s.empty() ? 0 : s[0];
}

// rules: STN-195
// expect: not-stone: loans: 's' borrows 'a[*]', which goes out of scope
int out_of_scope() {
  std::span<int> s;
  {
    Row a{1, 2};
    s = a;
  }
  return s.empty() ? 0 : s[0];
}

// rules: STN-195
// expect: not-stone: loans: 'v' borrows 's[*]', which goes out of scope
int view_outlives() {
  std::inplace_vector<std::string_view, 4> v;
  {
    std::string s = "abc";
    v.push_back(s);
  }
  return v.empty() ? 0 : static_cast<int>(v[0].size());
}

// rules: STN-195
// expect: not-stone: loans: dereferences 'v[*]', which may be empty
int moved_owner(std::inplace_vector<std::unique_ptr<int>, 4>& v) {
  if (v.empty()) return 0;
  auto p = std::move(v[0]);
  return *v[0];
}

// rules: STN-195
// expect: not-stone: may be the same object and one is changed
void insert_self(Row& v) {
  if (!v.empty()) v.insert(v.begin(), v.begin(), v.end());
}

// rules: STN-195
// expect: not-stone: loans: changes 'm' while 'r' borrows
int nested_clear(std::inplace_vector<Row, 4>& m) {
  if (m.empty() || m[0].empty()) return 0;
  int& r = m[0][0];
  m.clear();
  return r;
}

// rules: STN-195, STN-240
// expect: stone: assuming
bool try_add(Row& v, int x) { return v.try_push_back(x).has_value(); }

// rules: STN-195, STN-240
// expect: not-stone: std::optional<int &>
int try_add_kept(Row& v, int x) { return *v.try_push_back(x); }
